#include "QtImageSource.h"

#include <QFileInfo>
#include <QImageReader>

namespace janus::core {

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

bool QtImageSource::canHandle(const QByteArray& /*magic*/,
                              const QString& filePath) const {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    return supportedExtensions().contains(ext);
}

std::unique_ptr<IImageStream> QtImageSource::open(const QString& filePath) {
    QImageReader reader(filePath);
    reader.setAutoTransform(true);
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
