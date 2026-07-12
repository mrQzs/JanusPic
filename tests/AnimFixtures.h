#pragma once
// F18 片1:动画测试共享夹具。内嵌字节数组构造 GIF(双帧/单帧),程序化组装
// 动画 WebP(先例 ImageViewAnimationTest 的内嵌 GIF)。动画 WebP 无法用
// QImageWriter 直接产出(不支持多帧写),做法:Qt 编码 1×1 静态 WebP →
// 提取其 VP8/VP8L 位流 chunk → 手工包装 VP8X(ANIM 标志)+ANIM+N×ANMF 容器。

#include <QBuffer>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageWriter>
#include <QString>

namespace animfx {

// 1×1 双帧 GIF89a(白→黑,10cs=100ms 延时,无限循环)。
inline const unsigned char kAnimGif[] = {
    // Header
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61,
    // Logical Screen: 1x1, GCT (2 colors)
    0x01, 0x00, 0x01, 0x00, 0x80, 0x00, 0x00,
    // Global Color Table: white(0), black(1)
    0xFF, 0xFF, 0xFF,  0x00, 0x00, 0x00,
    // NETSCAPE loop extension (loop=0 = infinite)
    0x21, 0xFF, 0x0B,
    0x4E, 0x45, 0x54, 0x53, 0x43, 0x41, 0x50, 0x45, 0x32, 0x2E, 0x30,
    0x03, 0x01, 0x00, 0x00, 0x00,
    // Frame 1: delay=10cs, white pixel (color 0)
    0x21, 0xF9, 0x04, 0x00, 0x0A, 0x00, 0x00, 0x00,
    0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
    0x02, 0x02, 0x44, 0x01, 0x00,
    // Frame 2: delay=10cs, black pixel (color 1)
    0x21, 0xF9, 0x04, 0x00, 0x0A, 0x00, 0x00, 0x00,
    0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
    0x02, 0x02, 0x4C, 0x01, 0x00,
    // Trailer
    0x3B
};

// 1×1 单帧 GIF89a(白,无循环扩展)——探测须判为静态(保持可编辑路径)。
inline const unsigned char kSingleGif[] = {
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61,
    0x01, 0x00, 0x01, 0x00, 0x80, 0x00, 0x00,
    0xFF, 0xFF, 0xFF,  0x00, 0x00, 0x00,
    0x21, 0xF9, 0x04, 0x00, 0x0A, 0x00, 0x00, 0x00,
    0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
    0x02, 0x02, 0x44, 0x01, 0x00,
    0x3B
};

inline QString writeBytes(const QDir& dir, const QString& name,
                          const void* data, size_t len) {
    const QString path = dir.absoluteFilePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(static_cast<const char*>(data), qint64(len));
    return path;
}

inline QString writeAnimGif(const QDir& dir,
                            const QString& name = QStringLiteral("anim.gif")) {
    return writeBytes(dir, name, kAnimGif, sizeof(kAnimGif));
}

inline QString writeSingleGif(const QDir& dir,
                              const QString& name = QStringLiteral("single.gif")) {
    return writeBytes(dir, name, kSingleGif, sizeof(kSingleGif));
}

inline void putLE32(QByteArray& b, quint32 v) {
    b += char(v & 0xFF); b += char((v >> 8) & 0xFF);
    b += char((v >> 16) & 0xFF); b += char((v >> 24) & 0xFF);
}
inline void putLE24(QByteArray& b, quint32 v) {
    b += char(v & 0xFF); b += char((v >> 8) & 0xFF); b += char((v >> 16) & 0xFF);
}
inline quint32 getLE32(const QByteArray& b, int off) {
    return quint32(quint8(b[off])) | quint32(quint8(b[off + 1])) << 8 |
           quint32(quint8(b[off + 2])) << 16 | quint32(quint8(b[off + 3])) << 24;
}
inline QByteArray riffChunk(const char* fourcc, const QByteArray& payload) {
    QByteArray out(fourcc, 4);
    putLE32(out, quint32(payload.size()));
    out += payload;
    if (payload.size() & 1) out += '\0';   // RIFF 奇长补齐
    return out;
}

// N 帧 1×1 动画 WebP(每帧 delayMs,无限循环);失败返回空。
inline QByteArray buildAnimatedWebp(int frames = 2, int delayMs = 100) {
    QImage img(1, 1, QImage::Format_ARGB32);
    img.fill(Qt::white);
    QByteArray staticWebp;
    {
        QBuffer buf(&staticWebp);
        buf.open(QIODevice::WriteOnly);
        QImageWriter w(&buf, "webp");
        if (!w.write(img)) return {};
    }
    // 提取图像位流 chunk(VP8 /VP8L,含 fourcc+size+payload+pad)。
    QByteArray bitstream;
    for (int off = 12; off + 8 <= staticWebp.size();) {
        const QByteArray cc = staticWebp.mid(off, 4);
        const quint32 sz = getLE32(staticWebp, off + 4);
        const int total = 8 + int(sz) + int(sz & 1);
        if (off + total > staticWebp.size()) break;
        if (cc == "VP8 " || cc == "VP8L") { bitstream = staticWebp.mid(off, total); break; }
        off += total;
    }
    if (bitstream.isEmpty()) return {};

    QByteArray vp8x;
    vp8x += char(0x02);                    // ANIM 标志
    vp8x += QByteArray(3, '\0');           // 保留
    putLE24(vp8x, 0); putLE24(vp8x, 0);    // 画布 w-1=0,h-1=0(1×1)
    QByteArray anim(4, '\0');              // 背景色
    anim += char(0); anim += char(0);      // 循环次数 0=无限
    QByteArray body = riffChunk("VP8X", vp8x) + riffChunk("ANIM", anim);
    for (int i = 0; i < frames; ++i) {
        QByteArray f;
        putLE24(f, 0); putLE24(f, 0);      // 帧原点 x/2, y/2
        putLE24(f, 0); putLE24(f, 0);      // 帧 w-1, h-1
        putLE24(f, quint32(delayMs));      // 时长 ms
        f += char(0);                      // 处置=保留,混合=按 alpha
        f += bitstream;
        body += riffChunk("ANMF", f);
    }
    QByteArray out("RIFF", 4);
    putLE32(out, quint32(4 + body.size()));
    out += "WEBP";
    out += body;
    return out;
}

inline QString writeAnimatedWebp(const QDir& dir,
                                 const QString& name = QStringLiteral("anim.webp"),
                                 int frames = 2) {
    const QByteArray bytes = buildAnimatedWebp(frames);
    if (bytes.isEmpty()) return {};
    const QString path = dir.absoluteFilePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(bytes);
    return path;
}

}  // namespace animfx
