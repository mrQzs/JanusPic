#include "MattingEngine.h"

#include <QByteArray>
#include <QColorSpace>
#include <QRgb>
#include <QRgba64>
#include <QVector>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <new>

namespace matting {

namespace {

constexpr qint64 kAccountingOverhead = 1024 * 1024;

bool cancelled(const std::atomic_bool* flag) noexcept {
    return flag && flag->load(std::memory_order_relaxed);
}

bool isDeepColor(const QImage& image) noexcept {
    switch (image.format()) {
    case QImage::Format_Grayscale16:
    case QImage::Format_RGBX64:
    case QImage::Format_RGBA64:
    case QImage::Format_RGBA64_Premultiplied:
    case QImage::Format_RGBX16FPx4:
    case QImage::Format_RGBA16FPx4:
    case QImage::Format_RGBA16FPx4_Premultiplied:
    case QImage::Format_RGBX32FPx4:
    case QImage::Format_RGBA32FPx4:
    case QImage::Format_RGBA32FPx4_Premultiplied:
        return true;
    default:
        return false;
    }
}

struct Pixel16 {
    int r = 0;
    int g = 0;
    int b = 0;
    int a = 0;
};

Pixel16 readPixel(const QImage& image, int index) noexcept {
    const int y = index / image.width();
    const int x = index - y * image.width();
    if (image.format() == QImage::Format_RGBA64) {
        const auto* row = reinterpret_cast<const QRgba64*>(image.constScanLine(y));
        const QRgba64 p = row[x];
        return {int(p.red()), int(p.green()), int(p.blue()), int(p.alpha())};
    }

    const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
    const QRgb p = row[x];
    return {qRed(p) * 257, qGreen(p) * 257, qBlue(p) * 257, qAlpha(p) * 257};
}

void writeRgb(QImage& image, int index, const Pixel16& pixel) noexcept {
    const int y = index / image.width();
    const int x = index - y * image.width();
    if (image.format() == QImage::Format_RGBA64) {
        auto* row = reinterpret_cast<QRgba64*>(image.scanLine(y));
        const QRgba64 old = row[x];
        row[x] = qRgba64(quint16(pixel.r), quint16(pixel.g), quint16(pixel.b),
                         old.alpha());
        return;
    }

    auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
    const int alpha = qAlpha(row[x]);
    row[x] = qRgba((pixel.r + 128) / 257, (pixel.g + 128) / 257,
                   (pixel.b + 128) / 257, alpha);
}

int toByte(int value16) noexcept {
    return (value16 + 128) / 257;
}

Pixel16 colorToPixel16(const QColor& color) noexcept {
    const auto channel = [](qreal value) {
        return std::clamp(int(std::lround(value * 65535.0)), 0, 65535);
    };
    return {channel(color.redF()), channel(color.greenF()),
            channel(color.blueF()), channel(color.alphaF())};
}

template <typename Visitor>
bool visitBoundary(const QImage& image, const std::atomic_bool* cancel,
                   Visitor&& visitor) {
    const int w = image.width();
    const int h = image.height();
    if (w <= 0 || h <= 0) return true;

    for (int x = 0; x < w; ++x) {
        visitor(x);
        if (h > 1) visitor((h - 1) * w + x);
        if ((x & 0x3fff) == 0 && cancelled(cancel)) return false;
    }
    for (int y = 1; y + 1 < h; ++y) {
        visitor(y * w);
        if (w > 1) visitor(y * w + w - 1);
        if ((y & 0x3ff) == 0 && cancelled(cancel)) return false;
    }
    return !cancelled(cancel);
}

int quantizedBin(const Pixel16& pixel) noexcept {
    return ((toByte(pixel.r) >> 4) << 8)
         | ((toByte(pixel.g) >> 4) << 4)
         |  (toByte(pixel.b) >> 4);
}

QColor estimateBoundaryColorFromWorking(const QImage& image,
                                        const std::atomic_bool* cancel) {
    std::array<int, 4096> counts{};
    if (!visitBoundary(image, cancel, [&](int index) {
            const Pixel16 p = readPixel(image, index);
            if (p.a != 0) ++counts[size_t(quantizedBin(p))];
        })) {
        return {};
    }

    int bestBin = -1;
    int bestCount = 0;
    for (int i = 0; i < int(counts.size()); ++i) {
        if (counts[size_t(i)] > bestCount) {
            bestCount = counts[size_t(i)];
            bestBin = i;
        }
    }
    if (bestBin < 0) return QColor(0, 0, 0, 0);

    qint64 sumR = 0;
    qint64 sumG = 0;
    qint64 sumB = 0;
    qint64 samples = 0;
    if (!visitBoundary(image, cancel, [&](int index) {
            const Pixel16 p = readPixel(image, index);
            if (p.a != 0 && quantizedBin(p) == bestBin) {
                sumR += toByte(p.r);
                sumG += toByte(p.g);
                sumB += toByte(p.b);
                ++samples;
            }
        })) {
        return {};
    }
    if (samples == 0) return {};

    return QColor(int((sumR + samples / 2) / samples),
                  int((sumG + samples / 2) / samples),
                  int((sumB + samples / 2) / samples));
}

QByteArray featherMask(const QByteArray& hardMask, int width, int height,
                       int radius, const std::atomic_bool* cancel) {
    if (cancelled(cancel)) return {};
    if (radius <= 0) return hardMask;

    const qsizetype count = hardMask.size();
    QByteArray horizontal(count, char(0));
    QByteArray result(count, char(0));

    for (int y = 0; y < height; ++y) {
        const qsizetype row = qsizetype(y) * width;
        quint32 sum = 0;
        for (int x = 0; x <= std::min(width - 1, radius); ++x)
            sum += static_cast<uchar>(hardMask.at(row + x));

        for (int x = 0; x < width; ++x) {
            const int left = std::max(0, x - radius);
            const int right = std::min(width - 1, x + radius);
            const int sampleCount = right - left + 1;
            horizontal[row + x] = char((sum + quint32(sampleCount / 2))
                                        / quint32(sampleCount));

            const int removeX = x - radius;
            const int addX = x + radius + 1;
            if (removeX >= 0)
                sum -= static_cast<uchar>(hardMask.at(row + removeX));
            if (addX < width)
                sum += static_cast<uchar>(hardMask.at(row + addX));
        }
        if ((y & 0x3f) == 0 && cancelled(cancel)) return {};
    }

    for (int x = 0; x < width; ++x) {
        quint32 sum = 0;
        for (int y = 0; y <= std::min(height - 1, radius); ++y)
            sum += static_cast<uchar>(horizontal.at(qsizetype(y) * width + x));

        for (int y = 0; y < height; ++y) {
            const int top = std::max(0, y - radius);
            const int bottom = std::min(height - 1, y + radius);
            const int sampleCount = bottom - top + 1;
            result[qsizetype(y) * width + x] =
                char((sum + quint32(sampleCount / 2)) / quint32(sampleCount));

            const int removeY = y - radius;
            const int addY = y + radius + 1;
            if (removeY >= 0)
                sum -= static_cast<uchar>(
                    horizontal.at(qsizetype(removeY) * width + x));
            if (addY < height)
                sum += static_cast<uchar>(
                    horizontal.at(qsizetype(addY) * width + x));
        }
        if ((x & 0x3f) == 0 && cancelled(cancel)) return {};
    }
    return cancelled(cancel) ? QByteArray{} : result;
}

Pixel16 unmixedEdgePixel(const Pixel16& source, const Pixel16& background,
                         int matte) noexcept {
    if (matte <= 0 || matte >= 255) return source;
    const double alpha = matte / 255.0;
    const auto unmix = [alpha](int value, int bg) {
        const double foreground = (value - (1.0 - alpha) * bg) / alpha;
        return std::clamp(int(std::lround(foreground)), 0, 65535);
    };
    return {unmix(source.r, background.r), unmix(source.g, background.g),
            unmix(source.b, background.b), source.a};
}

bool decontaminateEdges(QImage& image, QByteArray& hardMask,
                        const QByteArray& softMask, const QColor& sample,
                        QVector<int>& queue, const std::atomic_bool* cancel) {
    const int width = image.width();
    const int height = image.height();
    const int count = width * height;
    const Pixel16 background = colorToPixel16(sample);

    // First remove the estimated background contribution on the kept side of
    // the feather.  This handles the common antialiased foreground edge.
    for (int index = 0; index < count; ++index) {
        const int soft = static_cast<uchar>(softMask.at(index));
        if (static_cast<uchar>(hardMask.at(index)) == 255
            && soft > 0 && soft < 255) {
            writeRgb(image, index,
                     unmixedEdgePixel(readPixel(image, index), background, soft));
        }
        if ((index & 0x3fff) == 0 && cancelled(cancel)) return false;
    }

    // A blurred matte also extends slightly into pixels which were hard
    // background.  Propagate the nearest kept-side RGB through that narrow band
    // so those pixels do not retain a bright colour-key halo.
    int head = 0;
    int tail = 0;
    const auto seed = [&](int from, int to) {
        if (static_cast<uchar>(hardMask.at(to)) != 0
            || static_cast<uchar>(softMask.at(to)) == 0) {
            return;
        }
        writeRgb(image, to, readPixel(image, from));
        hardMask[to] = char(1);  // visited background-band pixel
        queue[tail++] = to;
    };

    for (int index = 0; index < count; ++index) {
        if (static_cast<uchar>(hardMask.at(index)) != 255) continue;
        const int x = index % width;
        const int y = index / width;
        if (x > 0) seed(index, index - 1);
        if (x + 1 < width) seed(index, index + 1);
        if (y > 0) seed(index, index - width);
        if (y + 1 < height) seed(index, index + width);
        if ((index & 0x3fff) == 0 && cancelled(cancel)) return false;
    }

    while (head < tail) {
        const int index = queue[head++];
        const int x = index % width;
        const int y = index / width;
        if (x > 0) seed(index, index - 1);
        if (x + 1 < width) seed(index, index + 1);
        if (y > 0) seed(index, index - width);
        if (y + 1 < height) seed(index, index + width);
        if ((head & 0x3fff) == 0 && cancelled(cancel)) return false;
    }
    return !cancelled(cancel);
}

int multiplyAlpha(int alpha, int matte) noexcept {
    return int((qint64(alpha) * matte + 127) / 255);
}

Pixel16 compositeOver(Pixel16 source, const Pixel16& background) noexcept {
    constexpr int maximum = 65535;
    const qint64 backgroundAlpha =
        (qint64(background.a) * (maximum - source.a) + maximum / 2) / maximum;
    const int outputAlpha = source.a + int(backgroundAlpha);
    if (outputAlpha <= 0) return {};

    const auto channel = [&](int foreground, int bg) {
        const qint64 premultiplied =
            qint64(foreground) * source.a + qint64(bg) * backgroundAlpha;
        return std::clamp(int((premultiplied + outputAlpha / 2) / outputAlpha),
                          0, maximum);
    };
    return {channel(source.r, background.r), channel(source.g, background.g),
            channel(source.b, background.b), outputAlpha};
}

bool applyMatte(QImage& image, const QByteArray& mask, bool invert,
                OutputMode outputMode, const QColor& requestedBackground,
                const std::atomic_bool* cancel) {
    const int width = image.width();
    const int height = image.height();
    QColor backgroundColor = requestedBackground;
    if (!backgroundColor.isValid()) backgroundColor = Qt::white;
    const Pixel16 background = colorToPixel16(backgroundColor);

    for (int y = 0; y < height; ++y) {
        if (image.format() == QImage::Format_RGBA64) {
            auto* row = reinterpret_cast<QRgba64*>(image.scanLine(y));
            for (int x = 0; x < width; ++x) {
                int matte = static_cast<uchar>(mask.at(qsizetype(y) * width + x));
                if (invert) matte = 255 - matte;
                const QRgba64 original = row[x];
                Pixel16 pixel{int(original.red()), int(original.green()),
                              int(original.blue()),
                              multiplyAlpha(original.alpha(), matte)};
                if (outputMode == OutputMode::SolidColor)
                    pixel = compositeOver(pixel, background);
                row[x] = qRgba64(quint16(pixel.r), quint16(pixel.g),
                                 quint16(pixel.b), quint16(pixel.a));
            }
        } else {
            auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < width; ++x) {
                int matte = static_cast<uchar>(mask.at(qsizetype(y) * width + x));
                if (invert) matte = 255 - matte;
                const QRgb original = row[x];
                Pixel16 pixel{qRed(original) * 257, qGreen(original) * 257,
                              qBlue(original) * 257,
                              multiplyAlpha(qAlpha(original), matte) * 257};
                if (outputMode == OutputMode::SolidColor)
                    pixel = compositeOver(pixel, background);
                row[x] = qRgba((pixel.r + 128) / 257, (pixel.g + 128) / 257,
                               (pixel.b + 128) / 257, (pixel.a + 128) / 257);
            }
        }
        if ((y & 0x3f) == 0 && cancelled(cancel)) return false;
    }
    return !cancelled(cancel);
}

}  // namespace

qint64 estimatedWorkingBytes(const QImage& source) noexcept {
    if (source.isNull() || source.width() <= 0 || source.height() <= 0) return -1;
    const qint64 width = source.width();
    const qint64 height = source.height();
    if (width > std::numeric_limits<qint64>::max() / height) return -1;
    const qint64 pixels = width * height;

    // Working conversion + output, byte hard/soft/temporary masks and a 32-bit
    // flood queue. The caller-owned source is charged separately because it
    // remains resident throughout processing (and can be 16 B/px float input).
    const qint64 additionalBytesPerPixel = (isDeepColor(source) ? 16 : 8) + 7;
    const qsizetype sourceStorage = source.sizeInBytes();
    if (sourceStorage < 0) return -1;
    const qint64 sourceBytes = qint64(sourceStorage);
    if (sourceBytes > std::numeric_limits<qint64>::max() - kAccountingOverhead) {
        return -1;
    }
    const qint64 remaining = std::numeric_limits<qint64>::max()
                           - kAccountingOverhead - sourceBytes;
    if (pixels > remaining / additionalBytesPerPixel) return -1;
    return sourceBytes + pixels * additionalBytesPerPixel + kAccountingOverhead;
}

bool canProcess(const QImage& source) noexcept {
    if (source.isNull()) return false;
    const qint64 pixels = qint64(source.width()) * source.height();
    const qint64 bytes = estimatedWorkingBytes(source);
    return pixels > 0 && pixels <= kMaxPixels && bytes >= 0
        && bytes <= kMaxWorkingBytes;
}

QColor estimateBoundaryColor(const QImage& source,
                             const std::atomic_bool* cancel) {
    if (!canProcess(source) || cancelled(cancel)) return {};
    try {
        const QImage working = source.convertToFormat(
            isDeepColor(source) ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
        if (working.isNull() || cancelled(cancel)) return {};
        return estimateBoundaryColorFromWorking(working, cancel);
    } catch (const std::bad_alloc&) {
        return {};
    }
}

QImage apply(const QImage& source, const Options& options,
             const std::atomic_bool* cancel) {
    if (!canProcess(source) || cancelled(cancel)) return {};
    if (options.sampleMode == SampleMode::Manual
        && !options.backgroundSample.isValid()) {
        return {};
    }

    try {
        const bool deep = isDeepColor(source);
        const QImage working = source.convertToFormat(
            deep ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
        if (working.isNull() || cancelled(cancel)) return {};

        QColor sample = options.backgroundSample;
        if (options.sampleMode == SampleMode::Boundary)
            sample = estimateBoundaryColorFromWorking(working, cancel);
        if (!sample.isValid() || cancelled(cancel)) return {};

        const int width = working.width();
        const int height = working.height();
        const int count = width * height;  // guarded to <=64 Mi pixels
        QByteArray hardMask(count, char(0));  // 0 unknown, 1 background, 2 rejected
        QVector<int> queue(count);
        int head = 0;
        int tail = 0;

        const int tolerance = std::clamp(options.colorTolerance, 0, 255);
        const qint64 thresholdSquared = qint64(3) * tolerance * tolerance;
        const int sampleR = sample.red();
        const int sampleG = sample.green();
        const int sampleB = sample.blue();
        const bool transparentOnlySample = sample.alpha() == 0;

        const auto visit = [&](int index) {
            if (hardMask.at(index) != char(0)) return;
            const Pixel16 p = readPixel(working, index);
            const qint64 dr = toByte(p.r) - sampleR;
            const qint64 dg = toByte(p.g) - sampleG;
            const qint64 db = toByte(p.b) - sampleB;
            const bool matches = p.a == 0
                || (!transparentOnlySample
                    && dr * dr + dg * dg + db * db <= thresholdSquared);
            hardMask[index] = matches ? char(1) : char(2);
            if (matches) queue[tail++] = index;
        };

        for (int x = 0; x < width; ++x) {
            visit(x);
            if (height > 1) visit((height - 1) * width + x);
            if ((x & 0x3fff) == 0 && cancelled(cancel)) return {};
        }
        for (int y = 1; y + 1 < height; ++y) {
            visit(y * width);
            if (width > 1) visit(y * width + width - 1);
            if ((y & 0x3fff) == 0 && cancelled(cancel)) return {};
        }

        while (head < tail) {
            const int index = queue[head++];
            const int x = index % width;
            const int y = index / width;
            if (x > 0) visit(index - 1);
            if (x + 1 < width) visit(index + 1);
            if (y > 0) visit(index - width);
            if (y + 1 < height) visit(index + width);
            // Eight-neighbour connectivity intentionally removes a diagonally
            // connected background thread instead of leaving one-pixel islands.
            if (x > 0 && y > 0) visit(index - width - 1);
            if (x + 1 < width && y > 0) visit(index - width + 1);
            if (x > 0 && y + 1 < height) visit(index + width - 1);
            if (x + 1 < width && y + 1 < height) visit(index + width + 1);
            if ((head & 0x3fff) == 0 && cancelled(cancel)) return {};
        }
        if (cancelled(cancel)) return {};

        for (int i = 0; i < count; ++i)
            hardMask[i] = hardMask.at(i) == char(1) ? char(0) : char(-1);

        const int radius = std::clamp(options.featherRadius, 0, kMaxFeatherRadius);
        const QByteArray softMask =
            featherMask(hardMask, width, height, radius, cancel);
        if (softMask.size() != count || cancelled(cancel)) return {};

        QImage output = working.copy();
        if (output.isNull() || cancelled(cancel)) return {};

        if (options.decontaminateEdges && !options.invert && radius > 0) {
            if (!decontaminateEdges(output, hardMask, softMask, sample, queue,
                                    cancel)) {
                return {};
            }
        }

        if (!applyMatte(output, softMask, options.invert, options.outputMode,
                        options.backgroundColor, cancel)) {
            return {};
        }
        output.setColorSpace(source.colorSpace());
        return output;
    } catch (const std::bad_alloc&) {
        return {};
    }
}

}  // namespace matting
