#include "OpenCvImageSource.h"

// Debug 配置经 janus::opencv 门控无 OpenCV(仅 Release 库,混链是 UB):
// 本翻译单元整体空编译,CoreContext 的注册点同样被 #if 掉。
#if JANUS_HAS_OPENCV

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <QFileInfo>
#include <QImage>
#include <QFile>

#include <limits>

namespace janus::core {

namespace {

class OpenCvImageStream final : public IImageStream {
public:
    explicit OpenCvImageStream(QImage image) : m_image(std::move(image)) {}

    QSize  size() const noexcept override { return m_image.size(); }
    int    frameCount() const noexcept override { return 1; }
    QImage readFrame(int /*index*/) override { return m_image; }

private:
    QImage m_image;
};

bool hasMagic(const QByteArray& magic, std::initializer_list<QByteArray> prefixes) {
    for (const QByteArray& prefix : prefixes) {
        if (magic.startsWith(prefix)) return true;
    }
    return false;
}

QImage matToImage(const cv::Mat& mat) {
    if (mat.empty()) return {};

    cv::Mat converted;
    switch (mat.type()) {
    case CV_8UC1:
        return QImage(mat.data, mat.cols, mat.rows, int(mat.step), QImage::Format_Grayscale8).copy();
    case CV_8UC3:
        cv::cvtColor(mat, converted, cv::COLOR_BGR2RGB);
        return QImage(converted.data, converted.cols, converted.rows, int(converted.step),
                      QImage::Format_RGB888).copy();
    case CV_8UC4:
        cv::cvtColor(mat, converted, cv::COLOR_BGRA2RGBA);
        return QImage(converted.data, converted.cols, converted.rows, int(converted.step),
                      QImage::Format_RGBA8888).copy();
    case CV_16UC1:
        return QImage(mat.data, mat.cols, mat.rows, int(mat.step), QImage::Format_Grayscale16).copy();
    default:
        break;
    }

    cv::Mat normalized;
    mat.convertTo(normalized, CV_8U);
    if (normalized.channels() == 1) {
        return QImage(normalized.data, normalized.cols, normalized.rows, int(normalized.step),
                      QImage::Format_Grayscale8).copy();
    }
    if (normalized.channels() == 3) {
        cv::cvtColor(normalized, converted, cv::COLOR_BGR2RGB);
        return QImage(converted.data, converted.cols, converted.rows, int(converted.step),
                      QImage::Format_RGB888).copy();
    }
    if (normalized.channels() == 4) {
        cv::cvtColor(normalized, converted, cv::COLOR_BGRA2RGBA);
        return QImage(converted.data, converted.cols, converted.rows, int(converted.step),
                      QImage::Format_RGBA8888).copy();
    }
    return {};
}

}  // namespace

bool OpenCvImageSource::canHandle(const QByteArray& magic, const QString& filePath) const {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (supportedExtensions().contains(ext)) return true;

    return hasMagic(magic, {
        QByteArray::fromHex("89504E470D0A1A0A"), // PNG
        QByteArray::fromHex("FFD8FF"),           // JPEG
        QByteArray("BM"),                        // BMP
        QByteArray("RIFF"),                      // WebP container, validated by imread
        QByteArray::fromHex("49492A00"),         // TIFF little-endian
        QByteArray::fromHex("4D4D002A")          // TIFF big-endian
    });
}

std::unique_ptr<IImageStream> OpenCvImageSource::open(const QString& filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) return nullptr;
    const QByteArray bytes = file.readAll();
    if (bytes.isEmpty()) return nullptr;
    if (bytes.size() > std::numeric_limits<int>::max()) return nullptr;

    const cv::Mat encoded(1, static_cast<int>(bytes.size()), CV_8UC1,
                          const_cast<char*>(bytes.constData()));
    cv::Mat mat = cv::imdecode(encoded, cv::IMREAD_UNCHANGED);
    QImage image = matToImage(mat);
    if (image.isNull()) return nullptr;
    return std::make_unique<OpenCvImageStream>(std::move(image));
}

QStringList OpenCvImageSource::supportedExtensions() const {
    return {
        QStringLiteral("png"),
        QStringLiteral("jpg"),
        QStringLiteral("jpeg"),
        QStringLiteral("bmp"),
        QStringLiteral("dib"),
        QStringLiteral("webp"),
        QStringLiteral("pbm"),
        QStringLiteral("pgm"),
        QStringLiteral("ppm"),
        QStringLiteral("tif"),
        QStringLiteral("tiff"),
    };
}

}  // namespace janus::core

#endif  // JANUS_HAS_OPENCV
