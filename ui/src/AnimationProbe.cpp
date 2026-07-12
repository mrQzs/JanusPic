#include "AnimationProbe.h"

#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QSet>

#include <atomic>
#include <cstring>

namespace janus::ui {

namespace {

// GIF 结构行走预算(二审高5):超大子块链(单帧巨图/帧间巨型扩展)最坏
// 会顺序行走整个文件,GUI 线程不可接受。超预算按静态取舍——绝大多数动画
// GIF 第二描述符在头部数十 KB 内;首帧图像数据 >32MB 的动画 GIF 会漏判为
// 静态(已声明取舍:该量级文件 qgif 播放本身也不可用)。
constexpr qint64 kDefaultGifProbeBudget = 32LL * 1024 * 1024;
std::atomic<qint64> s_gifProbeBudget{kDefaultGifProbeBudget};

// GIF 结构行走:数「完整可读」的图像描述符(0x2C),数到 stopAt 即停;零
// LZW 解码、零像素分配(设计 §3.2)。二审中1:描述符必须整体验证(9B 头
// +局部色表+LZW 码长+数据子块链全部可读)才计数——裸 0x2C 追加在合法首帧
// 后不得判为动画。畸形/截断/超预算即停,按已数计(回退静态)。
int countGifImageDescriptors(QIODevice& io, int stopAt, qint64 budget) {
    char hdr[13];
    if (io.read(hdr, 13) != 13) return 0;
    if (std::memcmp(hdr, "GIF8", 4) != 0) return 0;
    qint64 walked = 13;
    const auto skipChecked = [&io, &walked, budget](qint64 n) -> bool {
        if (n < 0 || walked + n > budget) return false;
        if (io.skip(n) != n) return false;
        walked += n;
        return true;
    };
    if (quint8(hdr[10]) & 0x80) {   // 全局色表:3 × 2^(N+1)
        if (!skipChecked(3LL * (1LL << ((quint8(hdr[10]) & 0x07) + 1)))) return 0;
    }
    const auto readChecked = [&io, &walked, budget](char* buf, qint64 n) -> bool {
        if (walked + n > budget) return false;
        if (io.read(buf, n) != n) return false;
        walked += n;
        return true;
    };
    const auto skipSubBlocks = [&]() -> bool {
        for (;;) {
            char lenByte = 0;
            if (!readChecked(&lenByte, 1)) return false;
            const quint8 n = quint8(lenByte);
            if (n == 0) return true;
            if (!skipChecked(n)) return false;
        }
    };
    int count = 0;
    for (;;) {
        char tag = 0;
        if (!readChecked(&tag, 1)) return count;   // 截断/超预算:按已数计
        switch (quint8(tag)) {
        case 0x21: {                               // 扩展块
            char label = 0;
            if (!readChecked(&label, 1)) return count;
            if (!skipSubBlocks()) return count;
            break;
        }
        case 0x2C: {                               // 图像描述符:全须可读才计数
            char desc[9];
            if (!readChecked(desc, 9)) return count;
            if (quint8(desc[8]) & 0x80) {          // 局部色表
                if (!skipChecked(3LL * (1LL << ((quint8(desc[8]) & 0x07) + 1))))
                    return count;
            }
            char lzwMin = 0;
            if (!readChecked(&lzwMin, 1)) return count;
            if (!skipSubBlocks()) return count;
            if (++count >= stopAt) return count;   // 完整帧才计;第二帧即定论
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

void setGifProbeBudgetForTest(qint64 bytes) {
    s_gifProbeBudget.store(bytes > 0 ? bytes : kDefaultGifProbeBudget,
                           std::memory_order_relaxed);
}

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
        const qint64 budget = s_gifProbeBudget.load(std::memory_order_relaxed);
        return countGifImageDescriptors(f, 2, budget) >= 2
                   ? AnimProbe::QMovieBacked
                   : AnimProbe::None;
    }
    // webp:imageCount() 只读容器头(ANIM/ANMF 计数),便宜,维持原判定。
    return reader.imageCount() != 1 ? AnimProbe::QMovieBacked : AnimProbe::None;
}

}  // namespace janus::ui
