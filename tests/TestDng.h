#pragma once

// 测试用的最小线性 DNG(LinearRaw,三通道 16 位,未压缩):仓库里没有 RAW 样张,
// 用它让 LibRaw 走真实的解码路径。只写 LibRaw 认 DNG 所需的标签。
#include <QByteArray>
#include <QFile>
#include <QImage>
#include <QString>
#include <QVector>

#include <cstring>

namespace janus::test {

inline bool writeLinearDng(const QString& path, const QImage& source) {
    const QImage img = source.convertToFormat(QImage::Format_RGBA64);
    const quint32 w = quint32(img.width()), h = quint32(img.height());
    struct Entry { quint16 tag, type; quint32 count; QByteArray data; };
    const auto u16 = [](quint16 v) { return QByteArray(reinterpret_cast<const char*>(&v), 2); };
    const auto u32 = [](quint32 v) { return QByteArray(reinterpret_cast<const char*>(&v), 4); };
    const auto rational = [&](qint32 n, qint32 d) { return u32(quint32(n)) + u32(quint32(d)); };
    QByteArray matrix;
    for (int i = 0; i < 9; ++i) matrix += rational(i % 4 == 0 ? 1 : 0, 1);
    const QByteArray make("JanusPic\0", 9), model("Synthetic\0", 10), unique("JanusPic Synthetic\0", 19);
    QVector<Entry> entries = {
        {254, 4, 1, u32(0)},
        {256, 4, 1, u32(w)},
        {257, 4, 1, u32(h)},
        {258, 3, 3, u16(16) + u16(16) + u16(16)},
        {259, 3, 1, u16(1)},
        {262, 3, 1, u16(34892)},                 // LinearRaw
        {271, 2, quint32(make.size()), make},
        {272, 2, quint32(model.size()), model},
        {273, 4, 1, QByteArray()},               // StripOffsets,下面回填
        {274, 3, 1, u16(1)},
        {277, 3, 1, u16(3)},
        {278, 4, 1, u32(h)},
        {279, 4, 1, u32(w * h * 6)},
        {284, 3, 1, u16(1)},
        {50706, 1, 4, QByteArray("\x01\x04\x00\x00", 4)},   // DNGVersion 1.4
        {50707, 1, 4, QByteArray("\x01\x01\x00\x00", 4)},
        {50708, 2, quint32(unique.size()), unique},
        {50717, 4, 1, u32(65535)},
        {50721, 10, 9, matrix},                  // ColorMatrix1
        {50728, 5, 3, rational(1, 1) + rational(1, 1) + rational(1, 1)},   // AsShotNeutral
        {50778, 3, 1, u16(21)},                  // D65
    };
    const quint32 ifdSize = 2 + quint32(entries.size()) * 12 + 4;
    quint32 extra = 8 + ifdSize;
    QByteArray extraData;
    for (Entry& e : entries)
        if (e.data.size() > 4) extra += quint32(e.data.size() + (e.data.size() & 1));
    const quint32 dataOffset = extra;
    QByteArray ifd = u16(quint16(entries.size()));
    quint32 cursor = 8 + ifdSize;
    for (Entry& e : entries) {
        if (e.tag == 273) e.data = u32(dataOffset);
        QByteArray value = e.data;
        if (value.size() > 4) {
            QByteArray padded = value;
            if (padded.size() & 1) padded += '\0';
            extraData += padded;
            value = u32(cursor);
            cursor += quint32(padded.size());
        }
        value = value.leftJustified(4, '\0');
        ifd += u16(e.tag) + u16(e.type) + u32(e.count) + value;
    }
    ifd += u32(0);
    QByteArray pixels;
    pixels.reserve(int(w * h * 6));
    for (quint32 y = 0; y < h; ++y) {
        const auto* row = reinterpret_cast<const QRgba64*>(img.constScanLine(int(y)));
        for (quint32 x = 0; x < w; ++x) pixels += u16(row[x].red()) + u16(row[x].green()) + u16(row[x].blue());
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.write(QByteArray("II*\0", 4) + u32(8) + ifd + extraData + pixels);
    return true;
}

}  // namespace janus::test
