#pragma once

#include "janus/core/IImageSource.h"

#include <QByteArray>
#include <QColorSpace>
#include <QIODevice>
#include <QImage>
#include <QSize>
#include <QString>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace janus::core::detail {

class DiagnosticImageStream final : public IImageStream, public IDiagnosticImageStream {
public:
    explicit DiagnosticImageStream(QString error, QSize size = {})
        : m_error(std::move(error)), m_size(size) {}

    QSize size() const noexcept override { return m_size; }
    int frameCount() const noexcept override { return 1; }
    QImage readFrame(int) override { return {}; }
    QString lastError() const override { return m_error; }

private:
    QString m_error;
    QSize m_size;
};

inline quint16 loadLe16(const unsigned char* p) noexcept {
    return quint16(quint16(p[0]) | (quint16(p[1]) << 8));
}

inline quint32 loadLe32(const unsigned char* p) noexcept {
    return quint32(p[0])
         | (quint32(p[1]) << 8)
         | (quint32(p[2]) << 16)
         | (quint32(p[3]) << 24);
}

inline quint64 loadLe64(const unsigned char* p) noexcept {
    quint64 v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | quint64(p[i]);
    return v;
}

inline bool readLe16(QIODevice& f, quint16& out) {
    unsigned char b[2];
    if (f.read(reinterpret_cast<char*>(b), 2) != 2) return false;
    out = loadLe16(b);
    return true;
}

inline bool readLe32(QIODevice& f, quint32& out) {
    unsigned char b[4];
    if (f.read(reinterpret_cast<char*>(b), 4) != 4) return false;
    out = loadLe32(b);
    return true;
}

inline bool readLe32s(QIODevice& f, qint32& out) {
    quint32 u = 0;
    if (!readLe32(f, u)) return false;
    out = static_cast<qint32>(u);
    return true;
}

inline bool readLe64(QIODevice& f, quint64& out) {
    unsigned char b[8];
    if (f.read(reinterpret_cast<char*>(b), 8) != 8) return false;
    out = loadLe64(b);
    return true;
}

inline bool readBe16(QIODevice& f, quint16& out) {
    unsigned char buf[2];
    if (f.read(reinterpret_cast<char*>(buf), 2) != 2) return false;
    out = quint16((quint16(buf[0]) << 8) | quint16(buf[1]));
    return true;
}

inline bool readBe32(QIODevice& f, quint32& out) {
    unsigned char buf[4];
    if (f.read(reinterpret_cast<char*>(buf), 4) != 4) return false;
    out = (quint32(buf[0]) << 24) | (quint32(buf[1]) << 16)
        | (quint32(buf[2]) << 8) | quint32(buf[3]);
    return true;
}

inline bool readBe64(QIODevice& f, quint64& out) {
    unsigned char buf[8];
    if (f.read(reinterpret_cast<char*>(buf), 8) != 8) return false;
    out = 0;
    for (int i = 0; i < 8; ++i) out = (out << 8) | quint64(buf[i]);
    return true;
}

inline quint16 readU16(const unsigned char* p, bool le) noexcept {
    return le ? loadLe16(p) : quint16((quint16(p[0]) << 8) | quint16(p[1]));
}

inline quint32 readU32(const unsigned char* p, bool le) noexcept {
    return le ? loadLe32(p)
              : ((quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | quint32(p[3]));
}

inline void writeU16(unsigned char* p, quint16 v, bool le) noexcept {
    if (le) {
        p[0] = static_cast<unsigned char>(v & 0xFFU);
        p[1] = static_cast<unsigned char>((v >> 8) & 0xFFU);
    } else {
        p[0] = static_cast<unsigned char>((v >> 8) & 0xFFU);
        p[1] = static_cast<unsigned char>(v & 0xFFU);
    }
}

inline void writeU32(unsigned char* p, quint32 v, bool le) noexcept {
    if (le) {
        p[0] = static_cast<unsigned char>(v & 0xFFU);
        p[1] = static_cast<unsigned char>((v >> 8) & 0xFFU);
        p[2] = static_cast<unsigned char>((v >> 16) & 0xFFU);
        p[3] = static_cast<unsigned char>((v >> 24) & 0xFFU);
    } else {
        p[0] = static_cast<unsigned char>((v >> 24) & 0xFFU);
        p[1] = static_cast<unsigned char>((v >> 16) & 0xFFU);
        p[2] = static_cast<unsigned char>((v >> 8) & 0xFFU);
        p[3] = static_cast<unsigned char>(v & 0xFFU);
    }
}

inline void appendBe32(QByteArray& out, quint32 v) {
    unsigned char b[4];
    writeU32(b, v, false);
    out.append(reinterpret_cast<const char*>(b), 4);
}

inline void appendLe32(QByteArray& out, quint32 v) {
    unsigned char b[4];
    writeU32(b, v, true);
    out.append(reinterpret_cast<const char*>(b), 4);
}

inline void appendLe16(QByteArray& out, quint16 v) {
    unsigned char b[2];
    writeU16(b, v, true);
    out.append(reinterpret_cast<const char*>(b), 2);
}

// IEEE 754 binary16 -> binary32 conversion.
inline float halfToFloat(quint16 h) noexcept {
    const quint32 sign = quint32(h & 0x8000U) << 16;
    quint32 exp = (h >> 10) & 0x1FU;
    quint32 mant = h & 0x03FFU;
    quint32 bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            exp = 127 - 14;
            while ((mant & 0x0400U) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFU;
            bits = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000U | (mant << 13);
    } else {
        bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

inline QImage downsampleFloatRgba(const QImage& full, const QSize& dstSize) {
    if (dstSize.isEmpty()) return full;
    QImage scaled(dstSize, QImage::Format_RGBA32FPx4);
    if (scaled.isNull()) return full;
    const int sw = full.width();
    const int sh = full.height();
    const int dw = dstSize.width();
    const int dh = dstSize.height();
    const double sxScale = double(sw) / double(dw);
    const double syScale = double(sh) / double(dh);
    for (int dy = 0; dy < dh; ++dy) {
        const double fy = (dy + 0.5) * syScale - 0.5;
        const int y0 = std::clamp(int(std::floor(fy)), 0, sh - 1);
        const int y1 = std::clamp(y0 + 1, 0, sh - 1);
        const float wy = float(std::clamp(fy - y0, 0.0, 1.0));
        const auto* r0 = reinterpret_cast<const float*>(full.constScanLine(y0));
        const auto* r1 = reinterpret_cast<const float*>(full.constScanLine(y1));
        auto* dst = reinterpret_cast<float*>(scaled.scanLine(dy));
        for (int dx = 0; dx < dw; ++dx) {
            const double fx = (dx + 0.5) * sxScale - 0.5;
            const int x0 = std::clamp(int(std::floor(fx)), 0, sw - 1);
            const int x1 = std::clamp(x0 + 1, 0, sw - 1);
            const float wx = float(std::clamp(fx - x0, 0.0, 1.0));
            const float* p00 = r0 + size_t(x0) * 4;
            const float* p10 = r0 + size_t(x1) * 4;
            const float* p01 = r1 + size_t(x0) * 4;
            const float* p11 = r1 + size_t(x1) * 4;
            float* outPx = dst + size_t(dx) * 4;
            for (int c = 0; c < 4; ++c) {
                const float top = p00[c] + (p10[c] - p00[c]) * wx;
                const float bot = p01[c] + (p11[c] - p01[c]) * wx;
                outPx[c] = top + (bot - top) * wy;
            }
        }
    }
    scaled.setColorSpace(full.colorSpace());
    for (const QString& key : full.textKeys()) scaled.setText(key, full.text(key));
    return scaled;
}

}  // namespace janus::core::detail
