#include "QtImageSource.h"

#include <QFileInfo>
#include <QImageReader>

#include <atomic>

namespace janus::core {

namespace {

// R1/T4.2:分配上限存储(MB)。atomic:解码在 worker 线程,ForTest 在主线程。
std::atomic<int> s_allocLimitMb{512};

}  // namespace

void QtImageSource::setAllocationLimitMbForTest(int mb) {
    s_allocLimitMb.store(mb, std::memory_order_relaxed);
}

namespace {

class QtImageStream final : public IImageStream {
public:
    explicit QtImageStream(QImage image) : m_image(std::move(image)) {}

    QSize  size() const noexcept override { return m_image.size(); }
    int    frameCount() const noexcept override { return 1; }
    QImage readFrame(int /*index*/) override { return m_image; }

private:
    QImage m_image;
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
        QByteArray::fromHex("49492A00"),         // TIFF LE
        QByteArray::fromHex("4D4D002A"),         // TIFF BE
    };
    for (const auto& m : kMagics)
        if (magic.startsWith(m)) return true;
    return false;
}

std::unique_ptr<IImageStream> QtImageSource::open(const QString& filePath) {
    QImageReader reader(filePath);
    reader.setAutoTransform(true);
    reader.setAllocationLimit(s_allocLimitMb.load(std::memory_order_relaxed));   // R1/T4.2
    QImage image = reader.read();
    if (image.isNull()) return nullptr;
    return std::make_unique<QtImageStream>(std::move(image));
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
        out << ext;
    }
    return out;
}

}  // namespace janus::core
