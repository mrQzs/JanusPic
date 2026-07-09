#include "OpenCvImageSource.h"

// Debug 配置经 janus::opencv 门控无 OpenCV(仅 Release 库,混链是 UB):
// 本翻译单元整体空编译,CoreContext 的注册点同样被 #if 掉。
#if JANUS_HAS_OPENCV

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <QFileInfo>
#include <QImage>
#include <QFile>

#include <atomic>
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

// 无直通格式的高位深源折算到 8-bit:16U 按位深缩放(65535→255);浮点按
// 值域归一——[0,1] 约定映射绝对亮度,任意值域(科研数据)min/max 拉伸,
// 常数图正值置白、非正置黑。裸 convertTo(alpha=1)会把 16U/浮点截断成
// 全白/全黑,这里保证「能看」。
cv::Mat foldTo8U(const cv::Mat& mat) {
    cv::Mat src = mat;
    double alpha = 1.0, beta = 0.0;
    if (mat.depth() == CV_16U) {
        alpha = 1.0 / 257.0;
    } else if (mat.depth() == CV_32F || mat.depth() == CV_64F) {
        // minMaxIdx 仅收单通道;reshape 要求内存连续(imdecode 产物均连续)。
        // 科研浮点常含 NaN/±Inf(nodata):仅有限值参与统计,否则一个 Inf
        // 就把 alpha 拉成 0、整图糊死。
        const cv::Mat continuous = mat.isContinuous() ? mat : mat.clone();
        const cv::Mat flat = continuous.reshape(1);
        const double bound = mat.depth() == CV_32F
                                 ? double(std::numeric_limits<float>::max())
                                 : std::numeric_limits<double>::max();
        cv::Mat finite;
        cv::inRange(flat, cv::Scalar(-bound), cv::Scalar(bound), finite);  // NaN/±Inf 落 0
        const int finiteCount = cv::countNonZero(finite);
        if (finiteCount == 0)
            return cv::Mat::zeros(mat.rows, mat.cols, CV_MAKETYPE(CV_8U, mat.channels()));
        double minVal = 0.0, maxVal = 0.0;
        cv::minMaxIdx(flat, &minVal, &maxVal, nullptr, nullptr, finite);
        if (size_t(finiteCount) != flat.total()) {
            // 非有限值显式夹到有效值域:NaN/-Inf → minVal,+Inf → maxVal。
            // convertTo 对非有限值的饱和方向是实现细节(x86 向量转换可把
            // +Inf/NaN 产出 INT_MIN,「超亮」反直觉变黑),不可依赖。
            cv::Mat work = continuous.clone();
            cv::Mat workFlat = work.reshape(1);
            const cv::Mat posInf = workFlat > bound;
            cv::Mat nonFinite;
            cv::bitwise_not(finite, nonFinite);
            workFlat.setTo(minVal, nonFinite);
            workFlat.setTo(maxVal, posInf);
            src = work;
        }
        if (minVal >= 0.0 && maxVal <= 1.0) {
            alpha = 255.0;
        } else if (maxVal > minVal) {
            alpha = 255.0 / (maxVal - minVal);
            beta  = -minVal * alpha;
        } else {
            alpha = 0.0;
            beta  = minVal > 0.0 ? 255.0 : 0.0;
        }
    }
    cv::Mat folded;
    src.convertTo(folded, CV_8U, alpha, beta);
    return folded;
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
    case CV_16UC3:
        // 16-bit 彩色直通高位深(convert 冲洗管线已有 Format_RGBX64 先例);
        // cvtColor 补的 alpha 通道按 16U 满量程填 65535,恰合 RGBX64 约定。
        cv::cvtColor(mat, converted, cv::COLOR_BGR2RGBA);
        return QImage(converted.data, converted.cols, converted.rows, int(converted.step),
                      QImage::Format_RGBX64).copy();
    case CV_16UC4:
        cv::cvtColor(mat, converted, cv::COLOR_BGRA2RGBA);
        return QImage(converted.data, converted.cols, converted.rows, int(converted.step),
                      QImage::Format_RGBA64).copy();
    default:
        break;
    }

    const cv::Mat normalized = foldTo8U(mat);
    if (normalized.channels() == 1) {
        return QImage(normalized.data, normalized.cols, normalized.rows, int(normalized.step),
                      QImage::Format_Grayscale8).copy();
    }
    if (normalized.channels() == 2) {
        // 灰度+alpha(TIFF GA 等):灰铺 RGB 三通道、第二通道作 alpha。
        cv::Mat planes[2];
        cv::split(normalized, planes);
        const cv::Mat rgba[4] = {planes[0], planes[0], planes[0], planes[1]};
        cv::merge(rgba, 4, converted);
        return QImage(converted.data, converted.cols, converted.rows, int(converted.step),
                      QImage::Format_RGBA8888).copy();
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

namespace {
// R1/T4.2:输入字节上限存储。atomic:解码在 worker,ForTest 在主线程。
std::atomic<qint64> s_maxInputBytes{512LL * 1024 * 1024};
}  // namespace

void OpenCvImageSource::setMaxInputBytesForTest(qint64 bytes) {
    s_maxInputBytes.store(bytes, std::memory_order_relaxed);
}

std::unique_ptr<IImageStream> OpenCvImageSource::open(const QString& filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) return nullptr;
    if (file.size() > s_maxInputBytes.load(std::memory_order_relaxed))
        return nullptr;   // R1/T4.2:readAll 前拦截,防文件级大分配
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
