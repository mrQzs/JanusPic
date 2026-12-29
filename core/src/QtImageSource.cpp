#include "QtImageSource.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ImageAttributes.h"

#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QSet>
#include <QThread>

#include <atomic>
#include <utility>

namespace janus::core {

namespace {

// R1/T4.2:分配上限存储(MB)。atomic:解码在 worker 线程,ForTest 在主线程。
std::atomic<int> s_allocLimitMb{512};

int allocationLimitMb() { return s_allocLimitMb.load(std::memory_order_relaxed); }

struct CachedExtensions {
    QStringList list;
    QSet<QString> set;
};

const CachedExtensions& cachedSupportedExtensions() {
    static const CachedExtensions cached = [] {
        CachedExtensions result;
        const auto formats = QImageReader::supportedImageFormats();
        result.list.reserve(formats.size());
        result.set.reserve(formats.size());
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
            result.list << ext;
            result.set.insert(ext);
        }
        // Qt's built-in qpng decodes the static first frame of .apng while ApngDecoder
        // assembles full APNG frames, yet QImageReader::supportedImageFormats() omits "apng".
        if (result.set.contains(QStringLiteral("png")) &&
            !result.set.contains(QStringLiteral("apng"))) {
            result.list << QStringLiteral("apng");
            result.set.insert(QStringLiteral("apng"));
        }
        return result;
    }();
    return cached;
}

}  // namespace

void QtImageSource::setAllocationLimitMbForTest(int mb) {
    s_allocLimitMb.store(mb, std::memory_order_relaxed);
}

namespace {

// R1/T2.2(设计门一轮高级项落地):读头化——open() 仅探格式与尺寸,
// 保留 primed QFile + QImageReader 供同线程首次 readFrame/readFrameScaled
// 直接继续解码(省去重复打开文件与二次读头),首次读取返回前立即关闭句柄;
// 同一 stream 的后续重复读取或跨线程读取自动退回新建 QImageReader(m_filePath)。
class QtImageStream final : public IImageStream {
public:
    QtImageStream(QString filePath, QSize size, bool exifTransposed,
                  std::unique_ptr<QFile> primedFile,
                  std::unique_ptr<QImageReader> primedReader,
                  Qt::HANDLE primedThread)
        : m_filePath(std::move(filePath)), m_size(size),
          m_exifTransposed(exifTransposed),
          m_primedThread(primedThread),
          m_primedFile(std::move(primedFile)),
          m_primedReader(std::move(primedReader)) {}

    QSize  size() const noexcept override { return m_size; }
    int    frameCount() const noexcept override { return 1; }
    QImage readFrame(int /*index*/) override {
        janus::base::HeavyWorkPermit permit;
        std::unique_ptr<QFile> primedFile;
        std::unique_ptr<QImageReader> primedReader;
        if (takePrimed(primedFile, primedReader)) {
            primedReader->setAllocationLimit(allocationLimitMb());
            return primedReader->read();
        }
        QImageReader reader(m_filePath);
        reader.setAutoTransform(true);
        reader.setAllocationLimit(allocationLimitMb());
        return reader.read();
    }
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
            if (m_exifTransposed) bounded.transpose();
        }
        std::unique_ptr<QFile> primedFile;
        std::unique_ptr<QImageReader> primedReader;
        if (takePrimed(primedFile, primedReader)) {
            primedReader->setAllocationLimit(allocationLimitMb());
            primedReader->setScaledSize(bounded);
            return primedReader->read();
        }
        QImageReader reader(m_filePath);
        reader.setAutoTransform(true);
        reader.setAllocationLimit(allocationLimitMb());
        reader.setScaledSize(bounded);
        return reader.read();
    }

private:
    bool takePrimed(std::unique_ptr<QFile>& outFile,
                    std::unique_ptr<QImageReader>& outReader) {
        if (m_primedClaimed.exchange(true, std::memory_order_acq_rel))
            return false;
        auto reader = std::move(m_primedReader);
        auto file = std::move(m_primedFile);
        if (!reader || !file || QThread::currentThreadId() != m_primedThread) {
            reader.reset();
            file.reset();
            return false;
        }
        outFile = std::move(file);
        outReader = std::move(reader);
        return true;
    }

    QString m_filePath;
    QSize   m_size;
    bool    m_exifTransposed = false;
    Qt::HANDLE m_primedThread = nullptr;
    std::atomic_bool m_primedClaimed{false};
    // Destruction order matters: m_primedReader must be destroyed before m_primedFile.
    std::unique_ptr<QFile> m_primedFile;
    std::unique_ptr<QImageReader> m_primedReader;
};

}  // namespace

bool QtImageSource::canHandle(const QByteArray& magic,
                              const QString& filePath) const {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (cachedSupportedExtensions().set.contains(ext)) return true;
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

std::unique_ptr<IImageStream> QtImageSource::openWithFile(
    const QString& filePath, std::unique_ptr<QFile>& file) {
    if (!file || !file->isOpen() || !file->seek(0)) {
        return open(filePath);
    }
    auto reader = std::make_unique<QImageReader>(file.get());
    reader->setAutoTransform(true);
    if (!reader->canRead()) {
        reader.reset();
        file->seek(0);
        return nullptr;
    }
    QSize size = reader->size();
    const auto t = reader->transformation();
    const bool transposed =
        (t & (QImageIOHandler::TransformationRotate90 |
              QImageIOHandler::TransformationRotate270)) != 0;
    if (size.isValid() && transposed) size.transpose();
    auto adoptedFile = std::move(file);
    return std::make_unique<QtImageStream>(
        filePath, size, transposed, std::move(adoptedFile), std::move(reader),
        QThread::currentThreadId());
}

std::unique_ptr<IImageStream> QtImageSource::open(const QString& filePath) {
    if (filePath.isEmpty()) return nullptr;
    auto file = std::make_unique<QFile>(filePath);
    if (!file->open(QIODevice::ReadOnly)) return nullptr;
    return openWithFile(filePath, file);
}

QStringList QtImageSource::supportedExtensions() const {
    return cachedSupportedExtensions().list;
}

}  // namespace janus::core
