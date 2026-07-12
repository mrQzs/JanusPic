#pragma once
// F18 片2:APNG 测试夹具——程序化组装 APNG 字节流(先例 AnimFixtures.h 的
// WebP 容器组装)。像素位流不手写:每帧用 Qt 编码成静态 PNG 后提取其
// IHDR/IDAT payload,再按 APNG 规范拼 acTL/fcTL/fdAT 容器;PNG 块 CRC
// 程序化计算,与解码器的控制块 CRC 校验(设计 §6)互为 oracle。

#include <QBuffer>
#include <QByteArray>
#include <QImage>
#include <QImageWriter>
#include <QSize>
#include <QVector>

namespace apngfx {

// PNG CRC32(多项式 0xEDB88320,覆盖 type+payload)。
inline quint32 pngCrc(const QByteArray& typeAndPayload) {
    static quint32 table[256];
    static bool inited = false;
    if (!inited) {
        for (quint32 n = 0; n < 256; ++n) {
            quint32 c = n;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
            table[n] = c;
        }
        inited = true;
    }
    quint32 c = 0xFFFFFFFFu;
    for (const char ch : typeAndPayload)
        c = table[(c ^ quint8(ch)) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

inline void putBE32(QByteArray& b, quint32 v) {
    b += char((v >> 24) & 0xFF); b += char((v >> 16) & 0xFF);
    b += char((v >> 8) & 0xFF);  b += char(v & 0xFF);
}
inline void putBE16(QByteArray& b, quint16 v) {
    b += char((v >> 8) & 0xFF);  b += char(v & 0xFF);
}

// 完整 PNG 块:length + type + payload + CRC。
inline QByteArray chunk(const char* type, const QByteArray& payload) {
    QByteArray out;
    putBE32(out, quint32(payload.size()));
    QByteArray tp(type, 4);
    tp += payload;
    out += tp;
    putBE32(out, pngCrc(tp));
    return out;
}

inline QByteArray pngSignature() {
    return QByteArray("\x89PNG\r\n\x1A\n", 8);
}

// Qt 编码 img 为 PNG 后提取 IHDR payload 与合并的 IDAT payload。
struct PngParts {
    QByteArray ihdr;   // 13B:w/h/bitdepth/colortype/comp/filter/interlace
    QByteArray idat;   // 全部 IDAT payload 顺序合并
    bool ok = false;
};
inline PngParts extractPng(const QImage& img) {
    PngParts parts;
    QByteArray png;
    {
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        QImageWriter w(&buf, "png");
        if (!w.write(img)) return parts;
    }
    for (int off = 8; off + 12 <= png.size();) {
        const quint32 len = quint32(quint8(png[off])) << 24 |
                            quint32(quint8(png[off + 1])) << 16 |
                            quint32(quint8(png[off + 2])) << 8 |
                            quint32(quint8(png[off + 3]));
        const QByteArray type = png.mid(off + 4, 4);
        if (off + 12 + int(len) > png.size()) return parts;
        if (type == "IHDR") parts.ihdr = png.mid(off + 8, int(len));
        else if (type == "IDAT") parts.idat += png.mid(off + 8, int(len));
        else if (type == "IEND") break;
        off += 12 + int(len);
    }
    parts.ok = !parts.ihdr.isEmpty() && !parts.idat.isEmpty();
    return parts;
}

// 单帧描述(像素由 Qt 编码;fcTL 几何/延时/处置按此填)。
struct FrameSpec {
    QImage  image;                 // 尺寸即 fcTL 的 w/h
    quint32 x = 0, y = 0;
    quint16 delayNum = 1, delayDen = 10;   // 默认 100ms
    quint8  dispose = 0, blend = 0;        // NONE / SOURCE
};

// 组装 APNG。
// - canvas:IHDR 声明画布(可与帧不符以构造恶意输入)。
// - defaultImageInAnimation=true:结构A,frames[0] 即默认图(IDAT),其
//   fcTL 在 IDAT 前;false:结构B,defaultImage 为不属于动画的 IDAT,
//   全部 frames 走 fdAT。
// - declaredFrames:acTL 声明帧数,<0 取实际 fcTL 数(恶意用例可覆盖)。
// - IHDR 的位深/色型取自首个编码帧(全帧应同源 QImage 格式)。
inline QByteArray buildApng(QSize canvas, const QVector<FrameSpec>& frames,
                            bool defaultImageInAnimation,
                            const QImage& defaultImage = QImage(),
                            quint32 loops = 0, int declaredFrames = -1) {
    if (frames.isEmpty()) return {};
    QVector<PngParts> parts;
    for (const auto& f : frames) {
        parts += extractPng(f.image);
        if (!parts.last().ok) return {};
    }
    PngParts defParts;
    if (!defaultImageInAnimation) {
        defParts = extractPng(defaultImage);
        if (!defParts.ok) return {};
    }

    QByteArray ihdr;
    putBE32(ihdr, quint32(canvas.width()));
    putBE32(ihdr, quint32(canvas.height()));
    ihdr += parts[0].ihdr.mid(8);          // 位深/色型/压缩/滤波/隔行

    QByteArray acTL;
    const quint32 nFrames = declaredFrames >= 0 ? quint32(declaredFrames)
                                                : quint32(frames.size());
    putBE32(acTL, nFrames);
    putBE32(acTL, loops);

    quint32 seq = 0;
    const auto fcTL = [&seq](const FrameSpec& f) {
        QByteArray p;
        putBE32(p, seq++);
        putBE32(p, quint32(f.image.width()));
        putBE32(p, quint32(f.image.height()));
        putBE32(p, f.x); putBE32(p, f.y);
        putBE16(p, f.delayNum); putBE16(p, f.delayDen);
        p += char(f.dispose); p += char(f.blend);
        return chunk("fcTL", p);
    };
    const auto fdAT = [&seq](const QByteArray& idat) {
        QByteArray p;
        putBE32(p, seq++);
        p += idat;
        return chunk("fdAT", p);
    };

    QByteArray out = pngSignature();
    out += chunk("IHDR", ihdr);
    out += chunk("acTL", acTL);
    int firstFdat = 0;
    if (defaultImageInAnimation) {
        out += fcTL(frames[0]);                       // 结构A:默认图属动画
        out += chunk("IDAT", parts[0].idat);
        firstFdat = 1;
    } else {
        out += chunk("IDAT", defParts.idat);          // 结构B:默认图不属动画
    }
    for (int i = firstFdat; i < frames.size(); ++i) {
        out += fcTL(frames[i]);
        out += fdAT(parts[i].idat);
    }
    out += chunk("IEND", QByteArray());
    return out;
}

// 便捷:纯色 ARGB32 图。
inline QImage solid(int w, int h, QColor c) {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}

}  // namespace apngfx
