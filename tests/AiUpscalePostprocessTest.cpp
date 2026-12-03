#include "../libs/ai/worker/HalfLanczos.h"

#include <QtTest>
#include <QRect>
#include <cstring>

namespace {
using Pixel = std::array<float, 4>;

std::array<float, 8> referenceWeights() {
    constexpr double pi = 3.14159265358979323846;
    std::array<float, 8> weights{};
    double sum = 0;
    for (int i = 0; i < 8; ++i) {
        const double distance = 3.5 - i;
        const double value = std::sin(pi * distance) / (pi * distance)
            * std::sin(pi * distance / 4) / (pi * distance / 4);
        weights[i] = static_cast<float>(value);
        sum += value;
    }
    for (float& weight : weights) weight = static_cast<float>(weight / sum);
    return weights;
}

// Frozen full-intermediate reference from the original worker. The production
// kernel is compared before quantization, not merely within an 8-bit tolerance.
std::vector<Pixel> reference(int width, int height, const QRect& region,
                            const std::vector<Pixel>& input) {
    const auto weights = referenceWeights();
    const int halfWidth = width / 2;
    std::vector<Pixel> horizontal(size_t(halfWidth) * height), row(size_t(width), Pixel{});
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            row[x] = input[size_t(y) * width + x];
            for (int c = 0; c < 3; ++c) row[x][c] *= row[x][3];
        }
        for (int x = 0; x < halfWidth; ++x) {
            Pixel value{};
            for (int tap = 0; tap < 8; ++tap) {
                const auto& sample = row[std::clamp(x * 2 - 3 + tap, 0, width - 1)];
                for (int c = 0; c < 4; ++c) value[c] += sample[c] * weights[tap];
            }
            horizontal[size_t(y) * halfWidth + x] = value;
        }
    }
    std::vector<Pixel> output(size_t(region.width()) * region.height());
    for (int y = 0; y < region.height(); ++y) for (int x = 0; x < region.width(); ++x) {
        Pixel value{};
        for (int tap = 0; tap < 8; ++tap) {
            const int iy = std::clamp((region.y() + y) * 2 - 3 + tap, 0, height - 1);
            const auto& sample = horizontal[size_t(iy) * halfWidth + region.x() + x];
            for (int c = 0; c < 4; ++c) value[c] += sample[c] * weights[tap];
        }
        if (value[3] > 1e-8f) for (int c = 0; c < 3; ++c) value[c] /= value[3];
        else value[0] = value[1] = value[2] = 0;
        output[size_t(y) * region.width() + x] = value;
    }
    return output;
}
}

class AiUpscalePostprocessTest final : public QObject {
    Q_OBJECT
private slots:
    void ringMatchesFullIntermediate_data() {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<QRect>("region");
        QTest::newRow("tiny-clamped") << QSize(4, 4) << QRect(0, 0, 2, 2);
        QTest::newRow("narrow-tall") << QSize(4, 1328) << QRect(0, 0, 2, 664);
        QTest::newRow("wide-short") << QSize(1328, 4) << QRect(0, 0, 664, 2);
        QTest::newRow("odd-half") << QSize(14, 18) << QRect(0, 0, 7, 9);
        QTest::newRow("tile-all") << QSize(176, 148) << QRect(0, 0, 88, 74);
        QTest::newRow("halo-crop") << QSize(1328, 1328) << QRect(76, 76, 512, 512);
        QTest::newRow("edge-crop") << QSize(240, 188) << QRect(76, 52, 44, 42);
    }
    void ringMatchesFullIntermediate() {
        QFETCH(QSize, size);
        QFETCH(QRect, region);
        std::vector<Pixel> input(size_t(size.width()) * size.height());
        quint32 state = 0x13579bdu;
        for (size_t i = 0; i < input.size(); ++i) {
            for (float& channel : input[i]) {
                state ^= state << 13; state ^= state >> 17; state ^= state << 5;
                channel = (state & 65535) / 65535.0f;
            }
            if (i % 7 == 0) input[i][3] = 0; // Nonzero hidden RGB.
            if (i % 11 == 0) input[i][3] = 1e-10f;
        }
        const auto expected = reference(size.width(), size.height(), region, input);
        std::vector<Pixel> actual(expected.size());
        std::vector<int> reads(size_t(size.height()));
        janus::ai::detail::halfLanczosRegion(size.width(), size.height(),
            region.x(), region.y(), region.width(), region.height(),
            [&](int x, int y) { if (x == 0) ++reads[y]; return input[size_t(y) * size.width() + x]; },
            [&](int x, int y, Pixel value) { actual[size_t(y) * region.width() + x] = value; });
        QCOMPARE(actual.size(), expected.size());
        QCOMPARE(std::memcmp(actual.data(), expected.data(), actual.size() * sizeof(Pixel)), 0);
        for (int count : reads) QVERIFY(count <= 1); // Sliding rows are reused.
    }
};
#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(AiUpscalePostprocess, AiUpscalePostprocessTest)
#include "AiUpscalePostprocessTest.moc"
