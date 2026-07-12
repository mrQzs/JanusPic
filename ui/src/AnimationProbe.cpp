#include "AnimationProbe.h"

#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QSet>

#include <cstring>

namespace janus::ui {

namespace {

// GIF 结构行走:数图像描述符(0x2C),数到 stopAt 即停;零 LZW 解码、零
// 像素分配(设计 §3.2,一审中7:替换 qgif imageCount 全文件扫描+逐帧
// 计数,多帧 GIF 的 IO 上限=至第二描述符偏移)。
// 结构:Header(6)+LSD(7,含 GCT 标志)[+GCT],循环{ 0x21 扩展(标签+子块链)
// | 0x2C 图像(描述符 9B [+LCT] + LZW 最小码 1B + 子块链) | 0x3B 结束 }。
// 子块链:长度字节 n(0=终止)+ n 字节数据。畸形/截断即停,按已数计
// (判定回退静态,损坏文件由文档打开路径给错误态;误判送入 QMovie 亦安全)。
int countGifImageDescriptors(QIODevice& io, int stopAt) {
    char hdr[13];
    if (io.read(hdr, 13) != 13) return 0;
    if (std::memcmp(hdr, "GIF8", 4) != 0) return 0;
    if (quint8(hdr[10]) & 0x80) {   // 全局色表:3 × 2^(N+1)
        const qint64 gct = 3LL * (1LL << ((quint8(hdr[10]) & 0x07) + 1));
        if (io.skip(gct) != gct) return 0;
    }
    const auto skipSubBlocks = [&io]() -> bool {
        for (;;) {
            char lenByte = 0;
            if (io.read(&lenByte, 1) != 1) return false;
            const quint8 n = quint8(lenByte);
            if (n == 0) return true;
            if (io.skip(n) != n) return false;
        }
    };
    int count = 0;
    for (;;) {
        char tag = 0;
        if (io.read(&tag, 1) != 1) return count;   // 截断:按已数计
        switch (quint8(tag)) {
        case 0x21: {                               // 扩展块
            char label = 0;
            if (io.read(&label, 1) != 1) return count;
            if (!skipSubBlocks()) return count;
            break;
        }
        case 0x2C: {                               // 图像描述符
            if (++count >= stopAt) return count;   // 早退:第二个即可定论
            char desc[9];
            if (io.read(desc, 9) != 9) return count;
            if (quint8(desc[8]) & 0x80) {          // 局部色表
                const qint64 lct = 3LL * (1LL << ((quint8(desc[8]) & 0x07) + 1));
                if (io.skip(lct) != lct) return count;
            }
            if (io.skip(1) != 1) return count;     // LZW 最小码长
            if (!skipSubBlocks()) return count;
            break;
        }
        case 0x3B:                                  // 结束标记
            return count;
        default:                                    // 畸形:安全停
            return count;
        }
    }
}

}  // namespace

AnimProbe probeAnimation(const QString& path) {
    // 仅对已知可能含多帧的格式做二次探测,避免对 PNG/JPG/RAW 等静态格式
    // 重复打开文件(fix #10 语义)。apng 现阶段恒判静态(Qt 6.10 qpng 无
    // APNG 解码,supportsAnimation 恒 false),片3 接自研组帧器后扩展。
    static const QSet<QString> kAnimExts{
        QStringLiteral("gif"), QStringLiteral("webp"), QStringLiteral("apng")};
    if (!kAnimExts.contains(QFileInfo(path).suffix().toLower()))
        return AnimProbe::None;

    QImageReader reader(path);   // 格式以内容嗅探为准(错后缀安全)
    if (!reader.canRead() || !reader.supportsAnimation()) return AnimProbe::None;

    if (reader.format() == QByteArrayLiteral("gif")) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return AnimProbe::None;
        return countGifImageDescriptors(f, 2) >= 2 ? AnimProbe::QMovieBacked
                                                   : AnimProbe::None;
    }
    // webp:imageCount() 只读容器头(ANIM/ANMF 计数),便宜,维持原判定。
    return reader.imageCount() != 1 ? AnimProbe::QMovieBacked : AnimProbe::None;
}

}  // namespace janus::ui
