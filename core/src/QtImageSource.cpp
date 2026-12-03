#include "QtImageSource.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ImageAttributes.h"

#include <QFileInfo>
#include <QImageReader>

#include <atomic>

namespace janus::core {

namespace {

// R1/T4.2:分配上限存储(MB)。atomic:解码在 worker 线程,ForTest 在主线程。
std::atomic<int> s_allocLimitMb{512};

int allocationLimitMb() { return s_allocLimitMb.load(std::memory_order_relaxed); }

}  // namespace

void QtImageSource::setAllocationLimitMbForTest(int mb) {
    s_allocLimitMb.store(mb, std::memory_order_relaxed);
}

namespace {

// R1/T2.2(设计门一轮高级项落地):读头化——open() 仅探格式与尺寸,
// readFrame 才新建 reader 解码。此前 open 即全尺寸 read(),降采样接口
// (T2.3 readFrameScaled 经 setScaledSize 直达 libjpeg DCT)在旧结构上
// 落不了地;顺带 open 变轻(ms 级),多消费点不再隐式全解。
// 回退语义变化(设计显式取舍):读头失败→open null(回退保持);读头
// 成功而解码失败→readFrame 空图→kDocumentError(不再回退——Qt 能读头
// 却解不了的属损坏/截断档,负缓存兜底;为其保留回退需 registry 缓存全部
// 候选源,复杂度不成比例)。
class QtImageStream final : public IImageStream {
public:
    QtImageStream(QString filePath, QSize size, bool exifTransposed)
        : m_filePath(std::move(filePath)), m_size(size),
          m_exifTransposed(exifTransposed) {}

    QSize  size() const noexcept override { return m_size; }
    int    frameCount() const noexcept override { return 1; }
    QImage readFrame(int /*index*/) override {
        janus::base::HeavyWorkPermit permit;
        QImageReader reader(m_filePath);
        reader.setAutoTransform(true);
        reader.setAllocationLimit(allocationLimitMb());
        return reader.read();
    }
    // R1/T2.3:原生降采样——setScaledSize 让 JPEG 直达 libjpeg DCT
    // 1/8..1/2 缩放(不分配全图);其余格式 Qt 内部解后缩,与默认实现
    // 语义等价但省一次中间拷贝。autoTransform 与 scaledSize 组合由 Qt
    // 处理朝向后尺寸。
    // R1/T6.2(设计门二审采纳):三分支契约收口到实现内——setScaledSize
    // 本身不保比例也不禁放大,此前靠「调用方传保比例 target」的自觉;
    // 现按接口默认实现语义 bounding(空/不小于原图→等价 readFrame,
    // 缩小→KeepAspectRatio)。读头尺寸不可得的个别格式维持直喂旧行为。
    QImage readFrameScaled(int /*index*/, const QSize& targetSize) override {
        janus::base::HeavyWorkPermit permit;
        if (targetSize.isEmpty()) return readFrame(0);
        QSize bounded = targetSize;
        if (m_size.isValid()) {
            if (targetSize.width() >= m_size.width() &&
                targetSize.height() >= m_size.height())
                return readFrame(0);
            bounded = m_size.scaled(targetSize, Qt::KeepAspectRatio)
                          .boundedTo(m_size);
            if (bounded.width() < 1) bounded.setWidth(1);
            if (bounded.height() < 1) bounded.setHeight(1);
            // T6.2 Codex 复核(中):setScaledSize 在 handler 解码阶段生效,
            // autoTransform 在 read() 末尾才旋转——期望的是**变换前**轴向。
            // bounded 按显示轴向(m_size 已朝向修正)算好后,90/270 源须
            // 转回原始轴向再喂,否则输出被旋成 target 的转置。
            if (m_exifTransposed) bounded.transpose();
        }
        QImageReader reader(m_filePath);
        reader.setAutoTransform(true);
        reader.setAllocationLimit(allocationLimitMb());
        reader.setScaledSize(bounded);
        return reader.read();
    }

private:
    QString m_filePath;
    QSize   m_size;
    bool    m_exifTransposed = false;
};

}  // namespace

bool QtImageSource::canHandle(const QByteArray& magic,
                              const QString& filePath) const {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (supportedExtensions().contains(ext)) return true;
    // R1/T4.2:扩展名不识别时按常见容器魔数认领(错后缀/无后缀图)——
    // 此兜底原由 OpenCvImageSource 魔数嗅探承担,其按门禁禁用注册后由
    // 主源接住;QImageReader 对这些格式自带内容探测,认领即可解。
    // (SVG/XML 不在魔数列表,SvgImageSource 权威处理语义不变。)
    if (magic.size() < 4) return false;
    static const QList<QByteArray> kMagics{
        QByteArray("\x89PNG", 4),
        QByteArray("\xFF\xD8\xFF", 3),           // JPEG
        QByteArray("GIF8", 4),
        QByteArray("BM", 2),
        QByteArray("RIFF", 4),                   // WebP 容器
    };
    for (const auto& m : kMagics)
        if (magic.startsWith(m)) return true;
    if (!isRawExtension(ext)) {
        static const QList<QByteArray> kTiffMagics{
            QByteArray::fromHex("49492A00"),     // TIFF LE
            QByteArray::fromHex("4D4D002A"),     // TIFF BE
        };
        for (const auto& m : kTiffMagics)
            if (magic.startsWith(m)) return true;
    }
    return false;
}

std::unique_ptr<IImageStream> QtImageSource::open(const QString& filePath) {
    // R1/T2.2:仅读头——canRead 探格式(含内容嗅探),size 取声明尺寸,
    // 不触发像素解码。读头失败 → null → registry 回退语义保持。
    QImageReader reader(filePath);
    reader.setAutoTransform(true);
    if (!reader.canRead()) return nullptr;
    QSize size = reader.size();   // 个别格式读头不报尺寸(-1):流仍可解
    // R1/T2.3 Codex 复核(中):size() 是未变换尺寸,而 readFrame 开
    // autoTransform 输出 EXIF 朝向后的图——orientation 90/270 时宽高互换,
    // 否则 chooseTarget/fullSize 用错轴选错降采样目标。
    const auto t = reader.transformation();
    const bool transposed =
        (t & (QImageIOHandler::TransformationRotate90 |
              QImageIOHandler::TransformationRotate270)) != 0;
    if (size.isValid() && transposed) size.transpose();
    return std::make_unique<QtImageStream>(filePath, size, transposed);
}

QStringList QtImageSource::supportedExtensions() const {
    QStringList out;
    const auto formats = QImageReader::supportedImageFormats();
    out.reserve(formats.size());
    for (const auto& f : formats) {
        const QString ext = QString::fromLatin1(f).toLower();
        // SVG/SVGZ 由专用 SvgImageSource 权威处理(带安全护栏)。此处排除:
        // 否则 SvgImageSource 因安全拒绝(超限/净化/坏档)返回 null 后,registry
        // 会回退到本源,经 Qt qsvg 插件用原始文件无护栏重开(P37 高危回退绕过)。
        if (ext == QStringLiteral("svg") || ext == QStringLiteral("svgz")) continue;
        // F19 §3.3 同款防御:HEIF/AVIF 由 HeifImageSource、JXL 由
        // JxlImageSource(F20 §3.4)权威处理(像素门禁/文件上限)。当前
        // Qt 无对应 imageformat 插件、本就不报——防将来装了插件后回退
        // 绕护栏(先例 P37 svg;tQtImageSource 锁契约)。
        if (ext == QStringLiteral("heic") || ext == QStringLiteral("heif") ||
            ext == QStringLiteral("hif") || ext == QStringLiteral("avif") ||
            ext == QStringLiteral("jxl") || ext == QStringLiteral("tga") ||
            isRawExtension(ext))
            continue;
        out << ext;
    }
    return out;
}

}  // namespace janus::core
