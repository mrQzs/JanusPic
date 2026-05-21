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
    for (const auto& f : formats) out << QString::fromLatin1(f).toLower();
    return out;
}

}  // namespace janus::core
