#include "PsdImageSource.h"
#include "ExrImageSource.h"
#include "janus/core/ExrDisplay.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"
#include "janus/ui/MainWindow.h"
#include <QHash>
#include "ImageView.h"

#include <QtTest>
#include <QComboBox>
#include <QFile>
#include <QFrame>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QRgb>
#include <QRgba64>
#include <QSlider>
#include <QTemporaryDir>

#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

using namespace janus;

namespace {

class MemoryConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

void appendBe16(QByteArray& out, quint16 v) {
    out.append(char((v >> 8) & 0xFFU));
    out.append(char(v & 0xFFU));
}

void appendBe32(QByteArray& out, quint32 v) {
    out.append(char((v >> 24) & 0xFFU));
    out.append(char((v >> 16) & 0xFFU));
    out.append(char((v >> 8) & 0xFFU));
    out.append(char(v & 0xFFU));
}

void appendBe64(QByteArray& out, quint64 v) {
    for (int shift = 56; shift >= 0; shift -= 8)
        out.append(char((v >> shift) & 0xFFU));
}

void appendLe16(QByteArray& out, quint16 v) {
    out.append(char(v & 0xFFU));
    out.append(char((v >> 8) & 0xFFU));
}

void appendLe32(QByteArray& out, quint32 v) {
    out.append(char(v & 0xFFU));
    out.append(char((v >> 8) & 0xFFU));
    out.append(char((v >> 16) & 0xFFU));
    out.append(char((v >> 24) & 0xFFU));
}

void appendLe64(QByteArray& out, quint64 v) {
    for (int shift = 0; shift < 64; shift += 8)
        out.append(char((v >> shift) & 0xFFU));
}

QByteArray packBitsEncodeRow(const QByteArray& row) {
    QByteArray out;
    int i = 0;
    const int n = int(row.size());
    while (i < n) {
        const int run = std::min(128, n - i);
        out.append(char(run - 1));
        out.append(row.constData() + i, run);
        i += run;
    }
    return out;
}

struct PsdSpec {
    quint16 version = 1;
    quint16 channels = 3;
    quint32 width = 4;
    quint32 height = 2;
    quint16 depth = 8;
    quint16 colorMode = 3; // RGB
    quint16 compression = 0; // 0=raw, 1=RLE
    bool includeVersionInfo = true;
    bool hasRealMergedData = true;
    qint16 layerCount = 2;
    QList<QByteArray> planes; // channel planar data
};

QByteArray buildPsdBytes(const PsdSpec& spec) {
    QByteArray out;
    out.append("8BPS", 4);
    appendBe16(out, spec.version);
    out.append(QByteArray(6, '\0'));
    appendBe16(out, spec.channels);
    appendBe32(out, spec.height);
    appendBe32(out, spec.width);
    appendBe16(out, spec.depth);
    appendBe16(out, spec.colorMode);

    // Section 2: Color Mode Data (empty)
    appendBe32(out, 0);

    // Section 3: Image Resources
    QByteArray resources;
    if (spec.includeVersionInfo) {
        resources.append("8BIM", 4);
        appendBe16(resources, 0x0421);
        resources.append('\0');
        resources.append('\0'); // empty Pascal string padded to 2 bytes
        QByteArray verPayload;
        appendBe32(verPayload, 1);
        verPayload.append(char(spec.hasRealMergedData ? 1 : 0));
        appendBe32(verPayload, 0); // writer len
        appendBe32(verPayload, 0); // reader len
        appendBe32(verPayload, 1); // file version
        appendBe32(resources, quint32(verPayload.size()));
        resources.append(verPayload);
        if (verPayload.size() & 1) resources.append('\0');
    }
    appendBe32(out, quint32(resources.size()));
    out.append(resources);

    // Section 4: Layer & Mask Information
    QByteArray layerSection;
    if (spec.layerCount != 0) {
        QByteArray layerInfo;
        appendBe16(layerInfo, quint16(spec.layerCount));
        if (spec.version == 2) appendBe64(layerSection, quint64(layerInfo.size()));
        else appendBe32(layerSection, quint32(layerInfo.size()));
        layerSection.append(layerInfo);
    }
    if (spec.version == 2) appendBe64(out, quint64(layerSection.size()));
    else appendBe32(out, quint32(layerSection.size()));
    out.append(layerSection);

    // Section 5: Image Data
    appendBe16(out, spec.compression);
    const int rowBytes = int(spec.width) * (spec.depth == 16 ? 2 : 1);
    if (spec.compression == 0) {
        for (const QByteArray& plane : spec.planes) out.append(plane);
    } else if (spec.compression == 1) {
        QList<QByteArray> packedRows;
        for (const QByteArray& plane : spec.planes) {
            for (quint32 y = 0; y < spec.height; ++y) {
                packedRows.append(packBitsEncodeRow(plane.mid(int(y) * rowBytes, rowBytes)));
            }
        }
        for (const QByteArray& r : packedRows) {
            if (spec.version == 2) appendBe32(out, quint32(r.size()));
            else appendBe16(out, quint16(r.size()));
        }
        for (const QByteArray& r : packedRows) out.append(r);
    }
    return out;
}

quint16 floatToHalfBits(float f) {
    if (std::isnan(f)) return 0x7E00U;
    if (std::isinf(f)) return f > 0.0f ? 0x7C00U : 0xFC00U;
    quint32 x = 0;
    std::memcpy(&x, &f, sizeof(x));
    const quint16 sign = quint16((x >> 16) & 0x8000U);
    int exp = int((x >> 23) & 0xFFU) - 127 + 15;
    quint32 mant = x & 0x007FFFFFU;
    if (exp <= 0) return sign;
    if (exp >= 31) return quint16(sign | 0x7C00U);
    return quint16(sign | (quint16(exp) << 10) | quint16(mant >> 13));
}

QByteArray exrApplyInterleaveAndPredictor(const QByteArray& raw) {
    const int n = int(raw.size());
    QByteArray split(n, '\0');
    const int half = (n + 1) / 2;
    int t1 = 0;
    int t2 = half;
    for (int s = 0; s < n; ++s) {
        if ((s & 1) == 0) split[t1++] = raw[s];
        else split[t2++] = raw[s];
    }
    QByteArray pred = split;
    for (int i = n - 1; i >= 1; --i) {
        const int d = int(quint8(split[i])) - int(quint8(split[i - 1])) + 128;
        pred[i] = char(d & 0xFF);
    }
    return pred;
}

QByteArray exrEncodeRle(const QByteArray& raw) {
    const QByteArray pred = exrApplyInterleaveAndPredictor(raw);
    QByteArray out;
    int i = 0;
    const int n = int(pred.size());
    while (i < n) {
        const int chunk = std::min(127, n - i);
        out.append(char(-chunk));
        out.append(pred.constData() + i, chunk);
        i += chunk;
    }
    return out;
}

QByteArray exrEncodeZlib(const QByteArray& raw) {
    const QByteArray pred = exrApplyInterleaveAndPredictor(raw);
    // qCompress prepends a 4-byte BE length header; stripping it yields a pure RFC 1950 zlib stream.
    const QByteArray qtCompressed = qCompress(pred, 6);
    return qtCompressed.mid(4);
}

void appendExrAttr(QByteArray& out, const char* name, const char* type, const QByteArray& val) {
    out.append(name, qstrlen(name) + 1);
    out.append(type, qstrlen(type) + 1);
    appendLe32(out, quint32(val.size()));
    out.append(val);
}

struct ExrChannelSpec {
    QByteArray name;
    qint32 pixelType = 1; // 0=UINT, 1=HALF, 2=FLOAT
    std::vector<float> samples; // w * h
};

QByteArray buildExrBytes(int w, int h, quint8 compression,
                         const std::vector<ExrChannelSpec>& channels,
                         bool tiled = false, quint32 tileW = 0, quint32 tileH = 0,
                         quint32 extraFlags = 0, qint32 xMin = 0, qint32 yMin = 0) {
    QByteArray out;
    appendLe32(out, 0x01312F76U);
    quint32 ver = 2U | extraFlags;
    if (tiled) ver |= 0x200U;
    appendLe32(out, ver);

    QByteArray chlist;
    for (const auto& ch : channels) {
        chlist.append(ch.name);
        chlist.append('\0');
        appendLe32(chlist, quint32(ch.pixelType));
        chlist.append(QByteArray(4, '\0'));
        appendLe32(chlist, 1);
        appendLe32(chlist, 1);
    }
    chlist.append('\0');
    appendExrAttr(out, "channels", "chlist", chlist);

    appendExrAttr(out, "compression", "compression", QByteArray(1, char(compression)));

    QByteArray box;
    appendLe32(box, quint32(xMin));
    appendLe32(box, quint32(yMin));
    appendLe32(box, quint32(xMin + w - 1));
    appendLe32(box, quint32(yMin + h - 1));
    appendExrAttr(out, "dataWindow", "box2i", box);
    appendExrAttr(out, "displayWindow", "box2i", box);

    if (tiled) {
        QByteArray td;
        appendLe32(td, tileW);
        appendLe32(td, tileH);
        td.append('\0'); // ONE_LEVEL
        appendExrAttr(out, "tiles", "tiledesc", td);
    }

    out.append('\0'); // End of header

    const auto packRegion = [&](int x0, int y0, int bw, int bh) {
        QByteArray raw;
        for (int row = 0; row < bh; ++row) {
            const int y = y0 + row;
            for (const auto& ch : channels) {
                for (int col = 0; col < bw; ++col) {
                    const float v = ch.samples[size_t(y * w + (x0 + col))];
                    if (ch.pixelType == 1) {
                        appendLe16(raw, floatToHalfBits(v));
                    } else if (ch.pixelType == 2) {
                        quint32 bits = 0;
                        std::memcpy(&bits, &v, sizeof(bits));
                        appendLe32(raw, bits);
                    } else {
                        appendLe32(raw, quint32(std::clamp(double(v), 0.0, 1.0) * 4294967295.0));
                    }
                }
            }
        }
        if (compression == 1) return exrEncodeRle(raw);
        if (compression == 2 || compression == 3) return exrEncodeZlib(raw);
        return raw;
    };

    if (!tiled) {
        const int linesPerBlock = (compression == 3) ? 16 : 1;
        const int blockCount = (h + linesPerBlock - 1) / linesPerBlock;
        QList<QByteArray> chunks;
        for (int bi = 0; bi < blockCount; ++bi) {
            const int y0 = bi * linesPerBlock;
            const int bh = std::min(linesPerBlock, h - y0);
            const QByteArray payload = packRegion(0, y0, w, bh);
            QByteArray chunk;
            appendLe32(chunk, quint32(yMin + y0));
            appendLe32(chunk, quint32(payload.size()));
            chunk.append(payload);
            chunks.append(chunk);
        }
        quint64 offset = quint64(out.size()) + quint64(blockCount) * 8ULL;
        for (const QByteArray& chunk : chunks) {
            appendLe64(out, offset);
            offset += quint64(chunk.size());
        }
        for (const QByteArray& chunk : chunks) out.append(chunk);
    } else {
        const int nx = (w + int(tileW) - 1) / int(tileW);
        const int ny = (h + int(tileH) - 1) / int(tileH);
        QList<QByteArray> chunks;
        for (int ty = 0; ty < ny; ++ty) {
            for (int tx = 0; tx < nx; ++tx) {
                const int x0 = tx * int(tileW);
                const int y0 = ty * int(tileH);
                const int bw = std::min(int(tileW), w - x0);
                const int bh = std::min(int(tileH), h - y0);
                const QByteArray payload = packRegion(x0, y0, bw, bh);
                QByteArray chunk;
                appendLe32(chunk, quint32(tx));
                appendLe32(chunk, quint32(ty));
                appendLe32(chunk, 0);
                appendLe32(chunk, 0);
                appendLe32(chunk, quint32(payload.size()));
                chunk.append(payload);
                chunks.append(chunk);
            }
        }
        quint64 offset = quint64(out.size()) + quint64(chunks.size()) * 8ULL;
        for (const QByteArray& chunk : chunks) {
            appendLe64(out, offset);
            offset += quint64(chunk.size());
        }
        for (const QByteArray& chunk : chunks) out.append(chunk);
    }
    return out;
}

QString writeFile(const QTemporaryDir& dir, const QString& name, const QByteArray& bytes) {
    const QString path = dir.filePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {};
    if (f.write(bytes) != bytes.size()) return {};
    f.close();
    return path;
}

}  // namespace

class ProFormatPreviewTest final : public QObject {
    Q_OBJECT
private slots:
    void psdPositiveVariantsAndMetadata();
    void psdNegativeFailurePaths();
    void exrPositiveScanlineTiledAndCompressions();
    void exrNegativeFailurePaths();
    void exrDisplayChannelAndExposureMapping();
    void mainWindowProFormatBarForPsdAndExr();
};

void ProFormatPreviewTest::psdPositiveVariantsAndMetadata() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    core::PsdImageSource src;

    // 1. PSD v1 RGB 8-bit Raw
    {
        PsdSpec spec;
        spec.width = 2; spec.height = 2; spec.channels = 3; spec.depth = 8; spec.colorMode = 3;
        spec.compression = 0; spec.layerCount = 4;
        spec.planes = {QByteArray::fromHex("FF000080"), QByteArray::fromHex("00FF0040"),
                       QByteArray::fromHex("0000FF20")};
        const QString path = writeFile(temp, QStringLiteral("rgb8.psd"), buildPsdBytes(spec));
        auto stream = src.open(path);
        QVERIFY(stream);
        QCOMPARE(stream->size(), QSize(2, 2));
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.format(), QImage::Format_ARGB32);
        QCOMPARE(img.pixelColor(0, 0), QColor(255, 0, 0, 255));
        QCOMPARE(img.pixelColor(1, 0), QColor(0, 255, 0, 255));
        QCOMPARE(img.pixelColor(0, 1), QColor(0, 0, 255, 255));
        QCOMPARE(img.pixelColor(1, 1), QColor(128, 64, 32, 255));
        QCOMPARE(img.text(QStringLiteral("janus:proFormat")), QStringLiteral("PSD"));
        QCOMPARE(img.text(QStringLiteral("janus:psdComposite")), QStringLiteral("true"));
        QCOMPARE(img.text(QStringLiteral("janus:psdColorMode")), QStringLiteral("RGB"));
        QCOMPARE(img.text(QStringLiteral("janus:psdDepth")), QStringLiteral("8"));
        QCOMPARE(img.text(QStringLiteral("janus:psdLayerCount")), QStringLiteral("4"));
    }

    // 2. PSD v1 RGBA 16-bit PackBits RLE (negative layerCount -> merged alpha)
    {
        PsdSpec spec;
        spec.width = 2; spec.height = 1; spec.channels = 4; spec.depth = 16; spec.colorMode = 3;
        spec.compression = 1; spec.layerCount = -3;
        QByteArray r, g, b, a;
        appendBe16(r, 65535); appendBe16(r, 0);
        appendBe16(g, 32768); appendBe16(g, 65535);
        appendBe16(b, 0);     appendBe16(b, 16384);
        appendBe16(a, 65535); appendBe16(a, 32768);
        spec.planes = {r, g, b, a};
        const QString path = writeFile(temp, QStringLiteral("rgba16.psd"), buildPsdBytes(spec));
        auto stream = src.open(path);
        QVERIFY(stream);
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.format(), QImage::Format_RGBA64);
        const auto* row = reinterpret_cast<const QRgba64*>(img.constScanLine(0));
        QCOMPARE(row[0].red(), quint16(65535));
        QCOMPARE(row[0].green(), quint16(32768));
        QCOMPARE(row[1].alpha(), quint16(32768));
        QCOMPARE(img.text(QStringLiteral("janus:psdDepth")), QStringLiteral("16"));
        QCOMPARE(img.text(QStringLiteral("janus:psdLayerCount")), QStringLiteral("3"));
    }

    // 3. PSD v1 CMYK 8-bit & Grayscale 8-bit
    {
        PsdSpec spec;
        spec.width = 1; spec.height = 1; spec.channels = 4; spec.depth = 8; spec.colorMode = 4;
        // Inverted CMYK: C=255(0% cyan), M=0(100% magenta), Y=0(100% yellow), K=255(0% black) -> Red (255,0,0)
        spec.planes = {QByteArray(1, '\xFF'), QByteArray(1, '\x00'),
                       QByteArray(1, '\x00'), QByteArray(1, '\xFF')};
        const QString path = writeFile(temp, QStringLiteral("cmyk.psd"), buildPsdBytes(spec));
        auto stream = src.open(path);
        QVERIFY(stream);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.pixelColor(0, 0), QColor(255, 0, 0, 255));
        QCOMPARE(img.text(QStringLiteral("janus:psdColorMode")), QStringLiteral("CMYK"));
    }

    // 4. PSB v2 RGB 8-bit PackBits RLE (64-bit layer lengths, 32-bit RLE byte counts)
    {
        PsdSpec spec;
        spec.version = 2; spec.width = 2; spec.height = 1; spec.channels = 3; spec.depth = 8;
        spec.colorMode = 3; spec.compression = 1; spec.layerCount = 2;
        spec.planes = {QByteArray::fromHex("1020"), QByteArray::fromHex("3040"),
                       QByteArray::fromHex("5060")};
        const QString path = writeFile(temp, QStringLiteral("big.psb"), buildPsdBytes(spec));
        auto stream = src.open(path);
        QVERIFY(stream);
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.pixelColor(0, 0), QColor(0x10, 0x30, 0x50, 255));
        QCOMPARE(img.pixelColor(1, 0), QColor(0x20, 0x40, 0x60, 255));
        QCOMPARE(img.text(QStringLiteral("janus:proFormat")), QStringLiteral("PSB"));
    }
}

void ProFormatPreviewTest::psdNegativeFailurePaths() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    core::PsdImageSource src;

    const auto expectDiagFailure = [&](const QString& name, const QByteArray& bytes,
                                       const QString& expectedSub = {}) {
        const QString path = writeFile(temp, name, bytes);
        auto stream = src.open(path);
        QVERIFY2(stream, qPrintable(name));
        const QImage img = stream->readFrame(0);
        QVERIFY2(img.isNull(), qPrintable(name));
        auto* diag = dynamic_cast<core::IDiagnosticImageStream*>(stream.get());
        QVERIFY2(diag && !diag->lastError().isEmpty(), qPrintable(name));
        if (!expectedSub.isEmpty())
            QVERIFY2(diag->lastError().contains(expectedSub), qPrintable(diag->lastError()));
    };

    // 1. Truncated header
    expectDiagFailure(QStringLiteral("trunc.psd"), QByteArray("8BPS\x00\x01", 6));

    // 2. Unsupported version 3
    {
        PsdSpec s; s.version = 3;
        expectDiagFailure(QStringLiteral("v3.psd"), buildPsdBytes(s));
    }

    // 3. Oversized dimensions exceeding working set budget
    {
        QByteArray b;
        b.append("8BPS", 4);
        appendBe16(b, 2);
        b.append(QByteArray(6, '\0'));
        appendBe16(b, 4);
        appendBe32(b, 40000);
        appendBe32(b, 40000);
        appendBe16(b, 16);
        appendBe16(b, 3);
        appendBe32(b, 0);
        expectDiagFailure(QStringLiteral("huge.psb"), b, QStringLiteral("内存预算"));
    }

    // 4. Unsupported depth (32-bit)
    {
        PsdSpec s; s.depth = 32;
        expectDiagFailure(QStringLiteral("d32.psd"), buildPsdBytes(s), QStringLiteral("32"));
    }

    // 5. Unsupported color mode (Lab = 9)
    {
        PsdSpec s; s.colorMode = 9;
        expectDiagFailure(QStringLiteral("lab.psd"), buildPsdBytes(s), QStringLiteral("颜色模式"));
    }

    // 6. Saved WITHOUT Maximize Compatibility (hasRealMergedData == 0)
    {
        PsdSpec s;
        s.hasRealMergedData = false;
        s.planes = {QByteArray(8, '\0'), QByteArray(8, '\0'), QByteArray(8, '\0')};
        expectDiagFailure(QStringLiteral("nomax.psd"), buildPsdBytes(s), QStringLiteral("最大兼容"));
    }

    // 7. Unsupported compression (ZIP = 2)
    {
        PsdSpec s;
        s.compression = 2;
        s.planes = {QByteArray(8, '\0'), QByteArray(8, '\0'), QByteArray(8, '\0')};
        expectDiagFailure(QStringLiteral("zip.psd"), buildPsdBytes(s), QStringLiteral("ZIP"));
    }

    // 8. Corrupt PackBits RLE overrun
    {
        PsdSpec s;
        s.width = 2; s.height = 1; s.channels = 3; s.compression = 0;
        s.planes = {};
        QByteArray b = buildPsdBytes(s);
        // Overwrite compression to 1 (RLE), write 3 row counts = 2, and a bogus RLE packet claiming 10 bytes.
        b.chop(2);
        appendBe16(b, 1);
        appendBe16(b, 2); appendBe16(b, 2); appendBe16(b, 2);
        b.append(char(9)); b.append('X'); // literal count=10 > rowBytes=2
        b.append(char(1)); b.append('Y');
        b.append(char(1)); b.append('Z');
        expectDiagFailure(QStringLiteral("badrle.psd"), b);
    }

    // 9. Renamed PNG with .psd extension falls through to QtImageSource
    {
        QImage png(4, 4, QImage::Format_ARGB32);
        png.fill(QColor(12, 34, 56));
        const QString fakePath = temp.filePath(QStringLiteral("actually-png.psd"));
        QVERIFY(png.save(fakePath, "PNG"));
        QFile f(fakePath);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray magic = f.read(16);
        QVERIFY(!src.canHandle(magic, fakePath));
    }
}

void ProFormatPreviewTest::exrPositiveScanlineTiledAndCompressions() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    core::ExrImageSource src;

    // 1. Scanline HALF NONE with HDR (>1.0) and non-finite (NaN / +Inf / -Inf)
    {
        const float nanVal = std::numeric_limits<float>::quiet_NaN();
        const float infVal = std::numeric_limits<float>::infinity();
        std::vector<ExrChannelSpec> chs = {
            {"A", 1, {0.5f, 1.0f, 1.0f, 1.0f}},
            {"B", 1, {0.25f, nanVal, -infVal, 0.1f}},
            {"G", 1, {1.0f, infVal, 0.5f, 0.2f}},
            {"R", 1, {4.0f, 2.0f, -1.0f, 0.8f}},
        };
        const QString path = writeFile(temp, QStringLiteral("hdr.exr"), buildExrBytes(2, 2, 0, chs));
        auto stream = src.open(path);
        QVERIFY(stream);
        QCOMPARE(stream->size(), QSize(2, 2));
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.format(), QImage::Format_RGBA32FPx4);
        const auto* row0 = reinterpret_cast<const float*>(img.constScanLine(0));
        // Pixel (0,0): R=4.0 preserved WITHOUT silent clamping to [0,1]!
        QVERIFY(std::abs(row0[0] - 4.0f) < 0.01f);
        QVERIFY(std::abs(row0[1] - 1.0f) < 0.01f);
        QVERIFY(std::abs(row0[2] - 0.25f) < 0.01f);
        QVERIFY(std::abs(row0[3] - 0.5f) < 0.01f);
        // Pixel (1,0): G=+Inf sanitized finite, B=NaN -> 0.0
        QVERIFY(std::isfinite(row0[5]) && row0[5] > 1000.0f);
        QCOMPARE(row0[6], 0.0f);
        const auto* row1 = reinterpret_cast<const float*>(img.constScanLine(1));
        QCOMPARE(row1[2], 0.0f); // -Inf -> 0.0
        QCOMPARE(img.text(QStringLiteral("janus:proFormat")), QStringLiteral("EXR"));
        QCOMPARE(img.text(QStringLiteral("janus:hdrLinear")), QStringLiteral("true"));
    }

    // 2. Scanline FLOAT with RLE, ZIPS, and ZIP (16-line block) compressions
    for (const quint8 comp : {quint8(1), quint8(2), quint8(3)}) {
        const int w = 5, h = 18;
        const size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
        std::vector<float> rv(pixelCount), gv(pixelCount), bv(pixelCount);
        for (int i = 0; i < w * h; ++i) {
            rv[size_t(i)] = float(i) * 0.25f;
            gv[size_t(i)] = 0.5f;
            bv[size_t(i)] = 0.125f;
        }
        std::vector<ExrChannelSpec> chs = {{"B", 2, bv}, {"G", 2, gv}, {"R", 2, rv}};
        const QString path = writeFile(temp, QStringLiteral("comp-%1.exr").arg(comp),
                                       buildExrBytes(w, h, comp, chs));
        auto stream = src.open(path);
        QVERIFY(stream);
        const QImage img = stream->readFrame(0);
        QVERIFY2(!img.isNull(), qPrintable(QString::number(comp)));
        const auto* lastRow = reinterpret_cast<const float*>(img.constScanLine(h - 1));
        const float expectedLastR = float((h - 1) * w + (w - 1)) * 0.25f;
        QVERIFY(std::abs(lastRow[(w - 1) * 4 + 0] - expectedLastR) < 1e-4f);
        QVERIFY(std::abs(lastRow[(w - 1) * 4 + 1] - 0.5f) < 1e-4f);
    }

    // 3. Tiled HALF EXR with partial edge tiles (10x6, tile 4x4)
    {
        const int w = 10, h = 6;
        const size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
        std::vector<float> rv(pixelCount, 0.25f), gv(pixelCount, 0.5f), bv(pixelCount, 0.75f);
        rv[size_t(5 * w + 9)] = 8.0f; // bottom-right corner inside partial tile
        std::vector<ExrChannelSpec> chs = {{"B", 1, bv}, {"G", 1, gv}, {"R", 1, rv}};
        const QString path = writeFile(temp, QStringLiteral("tiled.exr"),
                                       buildExrBytes(w, h, 0, chs, true, 4, 4));
        auto stream = src.open(path);
        QVERIFY(stream);
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        const auto* row5 = reinterpret_cast<const float*>(img.constScanLine(5));
        QVERIFY(std::abs(row5[9 * 4 + 0] - 8.0f) < 0.01f);
        QVERIFY(std::abs(row5[0 * 4 + 2] - 0.75f) < 0.01f);
    }

    // 4. Y-channel grayscale EXR
    {
        std::vector<ExrChannelSpec> yCh = {{"Y", 1, {0.25f, 1.5f, 0.0f, 3.0f}}};
        const QString path = writeFile(temp, QStringLiteral("gray-y.exr"), buildExrBytes(2, 2, 0, yCh));
        auto stream = src.open(path);
        QVERIFY(stream);
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        const auto* row0 = reinterpret_cast<const float*>(img.constScanLine(0));
        QVERIFY(std::abs(row0[0] - 0.25f) < 0.01f);
        QVERIFY(std::abs(row0[1] - 0.25f) < 0.01f);
        QVERIFY(std::abs(row0[2] - 0.25f) < 0.01f);
        QCOMPARE(row0[3], 1.0f);
        QVERIFY(std::abs(row0[4] - 1.5f) < 0.01f);
        QCOMPARE(img.text(QStringLiteral("janus:exrChannels")), QStringLiteral("Y"));
        QCOMPARE(img.text(QStringLiteral("janus:exrHasAlpha")), QStringLiteral("false"));
        QVERIFY(stream->readFrame(1).isNull());
    }

    // 5. UINT-channel EXR
    {
        std::vector<ExrChannelSpec> uintCh = {
            {"B", 0, {0.0f, 1.0f}},
            {"G", 0, {0.5f, 0.25f}},
            {"R", 0, {1.0f, 0.0f}},
        };
        const QString path = writeFile(temp, QStringLiteral("uint.exr"), buildExrBytes(2, 1, 0, uintCh));
        auto stream = src.open(path);
        QVERIFY(stream);
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        const auto* row0 = reinterpret_cast<const float*>(img.constScanLine(0));
        QVERIFY(std::abs(row0[0] - 1.0f) < 1e-4f);
        QVERIFY(std::abs(row0[1] - 0.5f) < 1e-4f);
        QVERIFY(std::abs(row0[2] - 0.0f) < 1e-4f);
        QVERIFY(std::abs(row0[4] - 0.0f) < 1e-4f);
        QVERIFY(std::abs(row0[5] - 0.25f) < 1e-4f);
        QVERIFY(std::abs(row0[6] - 1.0f) < 1e-4f);
        QCOMPARE(img.text(QStringLiteral("janus:exrPixelType")), QStringLiteral("UINT"));
    }

    // 6. ZIP-compressed tiled EXR (5x5, tile 3x3)
    {
        const int w = 5, h = 5;
        const size_t n = size_t(w) * size_t(h);
        std::vector<float> rv(n, 0.1f), gv(n, 0.2f), bv(n, 0.3f);
        rv[size_t(4 * w + 4)] = 5.5f;
        std::vector<ExrChannelSpec> chs = {{"B", 2, bv}, {"G", 2, gv}, {"R", 2, rv}};
        const QString path = writeFile(temp, QStringLiteral("tiled-zip.exr"),
                                       buildExrBytes(w, h, 3, chs, true, 3, 3));
        auto stream = src.open(path);
        QVERIFY(stream);
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        const auto* row4 = reinterpret_cast<const float*>(img.constScanLine(4));
        QVERIFY(std::abs(row4[4 * 4 + 0] - 5.5f) < 1e-4f);
        QVERIFY(std::abs(row4[4 * 4 + 1] - 0.2f) < 1e-4f);
        QCOMPARE(img.text(QStringLiteral("janus:exrCompression")), QStringLiteral("ZIP"));
    }

    // 7. Non-zero dataWindow origin (xMin=4, yMin=8)
    {
        std::vector<ExrChannelSpec> chs = {
            {"B", 2, {0.1f, 0.2f, 0.3f, 0.4f}},
            {"G", 2, {0.5f, 0.6f, 0.7f, 0.8f}},
            {"R", 2, {1.2f, 2.3f, 3.4f, 4.5f}},
        };
        const QString path = writeFile(temp, QStringLiteral("offset-origin.exr"),
                                       buildExrBytes(2, 2, 0, chs, false, 0, 0, 0, 4, 8));
        auto stream = src.open(path);
        QVERIFY(stream);
        QCOMPARE(stream->size(), QSize(2, 2));
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        const auto* row0 = reinterpret_cast<const float*>(img.constScanLine(0));
        const auto* row1 = reinterpret_cast<const float*>(img.constScanLine(1));
        QVERIFY(std::abs(row0[0] - 1.2f) < 1e-4f);
        QVERIFY(std::abs(row1[4] - 4.5f) < 1e-4f);
    }
}

void ProFormatPreviewTest::exrNegativeFailurePaths() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    core::ExrImageSource src;

    const auto expectFail = [&](const QString& name, const QByteArray& bytes,
                                const QString& expectedSub = {}) {
        const QString path = writeFile(temp, name, bytes);
        auto stream = src.open(path);
        QVERIFY2(stream, qPrintable(name));
        const QImage img = stream->readFrame(0);
        QVERIFY2(img.isNull(), qPrintable(name));
        auto* diag = dynamic_cast<core::IDiagnosticImageStream*>(stream.get());
        QVERIFY2(diag && !diag->lastError().isEmpty(), qPrintable(name));
        if (!expectedSub.isEmpty())
            QVERIFY2(diag->lastError().contains(expectedSub), qPrintable(diag->lastError()));
    };

    // 1. Bad magic
    expectFail(QStringLiteral("badmagic.exr"), QByteArray("NOT_AN_EXR_FILE_HEADER"));

    // 2. Deep data flag & Multi-part flag
    std::vector<ExrChannelSpec> tiny = {{"R", 1, {1.0f}}};
    expectFail(QStringLiteral("deep.exr"), buildExrBytes(1, 1, 0, tiny, false, 0, 0, 0x800U),
               QStringLiteral("Deep"));
    expectFail(QStringLiteral("multipart.exr"), buildExrBytes(1, 1, 0, tiny, false, 0, 0, 0x1000U),
               QStringLiteral("Multi-Part"));

    // 3. Unsupported compression (PIZ = 4)
    expectFail(QStringLiteral("piz.exr"), buildExrBytes(1, 1, 4, tiny), QStringLiteral("压缩"));

    // 4. Truncated zlib scanline block
    {
        QByteArray valid = buildExrBytes(4, 4, 2, {{"R", 1, std::vector<float>(16, 1.0f)}});
        valid.chop(8);
        expectFail(QStringLiteral("trunc-zips.exr"), valid);
    }

    // 5. Oversized EXR exceeding working-set budget
    {
        QByteArray b;
        appendLe32(b, 0x01312F76U);
        appendLe32(b, 2U);
        QByteArray ch;
        ch.append("R\0", 2); appendLe32(ch, 2); ch.append(QByteArray(4, '\0'));
        appendLe32(ch, 1); appendLe32(ch, 1); ch.append('\0');
        appendExrAttr(b, "channels", "chlist", ch);
        appendExrAttr(b, "compression", "compression", QByteArray(1, '\0'));
        QByteArray box;
        appendLe32(box, 0); appendLe32(box, 0);
        appendLe32(box, 16383); appendLe32(box, 16383); // 16384x16384 * 16B = 4GiB > 1GiB
        appendExrAttr(b, "dataWindow", "box2i", box);
        b.append('\0');
        expectFail(QStringLiteral("huge.exr"), b, QStringLiteral("内存预算"));
    }

    // 6. Out-of-bounds scanline offset table entry
    {
        QByteArray scan = buildExrBytes(2, 2, 0, {{"R", 1, std::vector<float>(4, 1.0f)}});
        const int firstChunkOffsetPos = int(scan.size()) - (2 * (8 + 4)) - (2 * 8);
        // Replace first 64-bit scanline offset with out-of-bounds value (>= fileSize)
        const quint64 badOff = quint64(scan.size()) + 128ULL;
        for (int i = 0; i < 8; ++i)
            scan[firstChunkOffsetPos + i] = char((badOff >> (8 * i)) & 0xFFU);
        expectFail(QStringLiteral("oob-scan-off.exr"), scan, QStringLiteral("偏移表"));
    }

    // 7. Out-of-bounds tile offset table entry
    {
        QByteArray tiled = buildExrBytes(4, 4, 0, {{"R", 1, std::vector<float>(16, 1.0f)}}, true, 2, 2);
        // 4 tiles -> each tile chunk is 20B header + 8B data = 28B; 4 offsets (32B) immediately precede chunks
        const int firstTileOffPos = int(tiled.size()) - (4 * 28) - (4 * 8);
        const quint64 badOff = quint64(tiled.size()) + 64ULL;
        for (int i = 0; i < 8; ++i)
            tiled[firstTileOffPos + i] = char((badOff >> (8 * i)) & 0xFFU);
        expectFail(QStringLiteral("oob-tile-off.exr"), tiled, QStringLiteral("偏移表"));
    }

    // 8. Truncated tile payload
    {
        QByteArray tiled = buildExrBytes(4, 4, 0, {{"R", 1, std::vector<float>(16, 1.0f)}}, true, 4, 4);
        tiled.chop(6);
        expectFail(QStringLiteral("trunc-tile.exr"), tiled);
    }
}

void ProFormatPreviewTest::exrDisplayChannelAndExposureMapping() {
    QImage hdr(2, 1, QImage::Format_RGBA32FPx4);
    auto* row = reinterpret_cast<float*>(hdr.scanLine(0));
    // Pixel 0: moderate HDR (1.0, 0.25, 0.05, 0.4)
    row[0] = 1.0f; row[1] = 0.25f; row[2] = 0.05f; row[3] = 0.4f;
    // Pixel 1: bright HDR highlight (6.0, 0.25, 0.05, 1.0)
    row[4] = 6.0f; row[5] = 0.25f; row[6] = 0.05f; row[7] = 1.0f;

    const QImage aces0 = core::renderFloatPreview(hdr, {core::PreviewChannel::Rgb, 0.0f, core::ToneMapMode::Aces});
    // Highlights 6.0 and 1.0 stay distinctly separated under ACES (no silent flat clipping at 1.0).
    QVERIFY(qRed(aces0.pixel(1, 0)) > qRed(aces0.pixel(0, 0)));

    const QImage evPlus = core::renderFloatPreview(hdr, {core::PreviewChannel::Rgb, +2.0f, core::ToneMapMode::Aces});
    const QImage evMinus = core::renderFloatPreview(hdr, {core::PreviewChannel::Rgb, -2.0f, core::ToneMapMode::Aces});
    QVERIFY(qGreen(evPlus.pixel(0, 0)) > qGreen(aces0.pixel(0, 0)));
    QVERIFY(qGreen(evMinus.pixel(0, 0)) < qGreen(aces0.pixel(0, 0)));

    // Channel isolation: Red, Alpha, Luminance
    const QImage redOnly = core::renderFloatPreview(hdr, {core::PreviewChannel::Red, 0.0f, core::ToneMapMode::Reinhard});
    QCOMPARE(qRed(redOnly.pixel(0, 0)), qBlue(redOnly.pixel(0, 0)));
    QCOMPARE(qAlpha(redOnly.pixel(0, 0)), 255);

    const QImage alphaOnly = core::renderFloatPreview(hdr, {core::PreviewChannel::Alpha, +4.0f, core::ToneMapMode::Aces});
    // Alpha = 0.4 -> ~102, unaffected by +4 EV exposure shift!
    QVERIFY(std::abs(qRed(alphaOnly.pixel(0, 0)) - 102) <= 2);
    QCOMPARE(qRed(alphaOnly.pixel(1, 0)), 255);
}

void ProFormatPreviewTest::mainWindowProFormatBarForPsdAndExr() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    // Prepare PSD, unmaximized PSD, EXR, and normal PNG
    PsdSpec okPsd;
    okPsd.width = 4; okPsd.height = 4; okPsd.channels = 3; okPsd.depth = 8; okPsd.layerCount = 5;
    okPsd.planes = {QByteArray(16, '\xC0'), QByteArray(16, '\x60'), QByteArray(16, '\x30')};
    const QString psdPath = writeFile(temp, QStringLiteral("design.psd"), buildPsdBytes(okPsd));

    PsdSpec noMaxPsd = okPsd;
    noMaxPsd.hasRealMergedData = false;
    const QString noMaxPath = writeFile(temp, QStringLiteral("nomax.psd"), buildPsdBytes(noMaxPsd));

    std::vector<ExrChannelSpec> exrCh = {
        {"A", 1, std::vector<float>(16, 0.5f)},
        {"B", 1, std::vector<float>(16, 0.05f)},
        {"G", 1, std::vector<float>(16, 0.20f)},
        {"R", 1, std::vector<float>(16, 0.40f)},
    };
    const QString exrPath = writeFile(temp, QStringLiteral("scene.exr"), buildExrBytes(4, 4, 2, exrCh));

    QImage png(4, 4, QImage::Format_ARGB32);
    png.fill(QColor(80, 120, 160));
    const QString pngPath = temp.filePath(QStringLiteral("plain.png"));
    QVERIFY(png.save(pngPath));

    MemoryConfig cfg;
    cfg.set(QStringLiteral("ui/usageModeOnboardingDone"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    QString lastDocError;
    ctx.eventBus()->subscribe(QString::fromUtf8(core::topics::kDocumentError),
                              [&](const QVariantMap& payload) {
                                  lastDocError = payload.value(QStringLiteral("message")).toString();
                              });

    ui::MainWindow window(&ctx);
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* bar = window.findChild<QFrame*>(QStringLiteral("proFormatBar"));
    auto* label = window.findChild<QLabel*>(QStringLiteral("proFormatLabel"));
    auto* combo = window.findChild<QComboBox*>(QStringLiteral("proFormatChannelCombo"));
    auto* slider = window.findChild<QSlider*>(QStringLiteral("proFormatExposureSlider"));
    auto* resetBtn = window.findChild<QPushButton*>(QStringLiteral("proFormatResetButton"));
    auto* view = window.findChild<ui::ImageView*>();
    QVERIFY(bar && label && combo && slider && resetBtn && view);

    // 1. Open PSD -> shows composite preview notice, hides EXR controls
    window.openImage(psdPath);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), psdPath, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(bar->isVisible(), 2000);
    QVERIFY(label->text().contains(QStringLiteral("PSD 合成预览")));
    QVERIFY(label->text().contains(QStringLiteral("5 图层")));
    QVERIFY(!combo->isVisible());
    QVERIFY(!slider->isVisible());

    // 2. Open unmaximized PSD -> fails with explicit diagnostic error & hides bar
    lastDocError.clear();
    window.openImage(noMaxPath);
    QTRY_VERIFY_WITH_TIMEOUT(!lastDocError.isEmpty(), 5000);
    QVERIFY2(lastDocError.contains(QStringLiteral("最大兼容")), qPrintable(lastDocError));
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 2000);

    // 3. Open EXR -> shows EXR channel/EV controls and updates rendered pixels live
    window.openImage(exrPath);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), exrPath, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(bar->isVisible(), 2000);
    QVERIFY(combo->isVisible());
    QVERIFY(slider->isVisible());
    QCOMPARE(view->currentSourceImage().format(), QImage::Format_RGBA32FPx4);
    const int baseRed = qRed(view->displayedImageForTest().pixel(0, 0));

    slider->setValue(30); // +3.0 EV
    QTRY_VERIFY_WITH_TIMEOUT(qRed(view->displayedImageForTest().pixel(0, 0)) > baseRed, 2000);
    QCOMPARE(view->currentSourceImage().format(), QImage::Format_RGBA32FPx4);

    // Switch to Alpha channel (index 4 = A, 0.5 -> ~128 gray)
    combo->setCurrentIndex(4);
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(qRed(view->displayedImageForTest().pixel(0, 0)) - 128) <= 3, 2000);

    resetBtn->click();
    QCOMPARE(combo->currentIndex(), 0);
    QCOMPARE(slider->value(), 0);
    QCOMPARE(qRed(view->displayedImageForTest().pixel(0, 0)), baseRed);

    // 4. Open plain PNG -> bar hides automatically
    window.openImage(pngPath);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), pngPath, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 2000);

    // 5. Regression: EXR extreme finite float highlights (1e20f, 1e38f at +6 EV) and +Inf saturate
    //    to white (255), NEVER overflowing Inf/Inf=NaN to black (0).
    QImage extremeFloat(3, 1, QImage::Format_RGBA32FPx4);
    auto* frow = reinterpret_cast<float*>(extremeFloat.scanLine(0));
    frow[0] = 2e19f; frow[1] = 2e19f; frow[2] = 2e19f; frow[3] = 1.0f;
    frow[4] = 1e38f; frow[5] = 1e38f; frow[6] = 1e38f; frow[7] = 1.0f;
    frow[8] = std::numeric_limits<float>::infinity();
    frow[9] = std::numeric_limits<float>::infinity();
    frow[10] = std::numeric_limits<float>::infinity();
    frow[11] = 1.0f;
    core::FloatPreviewOptions hiEv;
    hiEv.exposureEv = 6.0f;
    hiEv.toneMap = core::ToneMapMode::Aces;
    const QImage renderedHi = core::renderFloatPreview(extremeFloat, hiEv);
    QCOMPARE(qRed(renderedHi.pixel(0, 0)), 255);
    QCOMPARE(qRed(renderedHi.pixel(1, 0)), 255);
    QCOMPARE(qRed(renderedHi.pixel(2, 0)), 255);

    // 6. Regression: crafted tiled EXR with huge tileXSize (0x7FFFFFFF / 0xFFFFFFFF) is rejected
    //    cleanly at header validation without signed-int overflow UB.
    QByteArray badTileExr;
    appendLe32(badTileExr, 0x01312F76U);
    appendLe32(badTileExr, 2U | 0x200U);
    QByteArray ch;
    ch.append("R", 2); appendLe32(ch, 2); ch.append(QByteArray(4, '\0')); appendLe32(ch, 1); appendLe32(ch, 1); ch.append('\0');
    appendExrAttr(badTileExr, "channels", "chlist", ch);
    appendExrAttr(badTileExr, "compression", "compression", QByteArray(1, '\0'));
    QByteArray dw; appendLe32(dw, 0); appendLe32(dw, 0); appendLe32(dw, 1); appendLe32(dw, 1);
    appendExrAttr(badTileExr, "dataWindow", "box2i", dw);
    QByteArray td; appendLe32(td, 0x7FFFFFFFU); appendLe32(td, 0x7FFFFFFFU); td.append('\0');
    appendExrAttr(badTileExr, "tiles", "tiledesc", td);
    badTileExr.append('\0');
    const QString badTilePath = writeFile(temp, QStringLiteral("crafted_tile.exr"), badTileExr);
    core::ExrImageSource exrSrc;
    auto badTileStream = exrSrc.open(badTilePath);
    QVERIFY(badTileStream != nullptr);
    QVERIFY(badTileStream->readFrame(0).isNull());

    // 7. Regression: readFrameScaled override on EXR & PSD preserves format and metadata cleanly.
    auto okExrStream = exrSrc.open(exrPath);
    QVERIFY(okExrStream != nullptr);
    const QImage scaledExr = okExrStream->readFrameScaled(0, QSize(2, 2));
    QCOMPARE(scaledExr.size(), QSize(2, 2));
    QCOMPARE(scaledExr.format(), QImage::Format_RGBA32FPx4);
    QCOMPARE(scaledExr.text(QStringLiteral("janus:proFormat")), QStringLiteral("EXR"));

    core::PsdImageSource psdSrc;
    auto okPsdStream = psdSrc.open(psdPath);
    QVERIFY(okPsdStream != nullptr);
    const QImage scaledPsd = okPsdStream->readFrameScaled(0, QSize(2, 2));
    QCOMPARE(scaledPsd.size(), QSize(2, 2));
    QCOMPARE(scaledPsd.text(QStringLiteral("janus:proFormat")), QStringLiteral("PSD"));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ProFormatPreview, ProFormatPreviewTest)
#include "ProFormatPreviewTest.moc"
