#include "AnimationProbe.h"

#include "janus/core/ApngDecoder.h"

#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QSet>

#include <atomic>
#include <cstring>

namespace janus::ui {

namespace {

// GIF 结构行走预算(二审高5 + 三审高3):超大子块链最坏会顺序行走整个
// 文件;字节预算之外还须**迭代次数预算**——病态文件可用千万级 1 字节子块
// 在 32MB 内制造千万次 read/skip 小 IO,同样卡死 GUI 线程。超任一预算按
// 静态取舍——绝大多数动画 GIF 第二描述符在头部数十 KB 内(数据子块长
// 1..255B、0 为终止,真实编码器接近满块,26 万次迭代 ≈ 64MB 满块,余量
// 充足);预算测试注入先例 WicImageSource::setMaxPixelsForTest。
constexpr qint64 kDefaultGifProbeBudget = 32LL * 1024 * 1024;
constexpr qint64 kGifProbeMaxIters      = 256LL * 1024;
std::atomic<qint64> s_gifProbeBudget{kDefaultGifProbeBudget};

// GIF 结构行走:数「结构完整」的图像描述符(0x2C),数到 stopAt 即停;
// 零 LZW 解码、零像素分配(设计 §3.2)。二审中1/三审中5/四审中3:描述符
// 须整体验证——9B 头可读、宽高非零、LZW 码长 ∈[2,8]、至少一个非空数据
// 子块、子块链完整——才计数;裸 0x2C/幻影空帧不得判为动画(否则损坏
// 单帧 GIF 进 QMovie 通道且清撤销基态)。注:不解 LZW,「结构完整」不
// 保证像素流有效,流坏由 QMovie 自身容错。畸形/截断/超预算即停,按已数
// 计(回退静态)。
int countGifImageDescriptors(QIODevice& io, int stopAt, qint64 budget) {
    qint64 walked = 0, iters = 0;
    const auto within = [&](qint64 n) -> bool {
        return ++iters <= kGifProbeMaxIters && walked + n <= budget;
    };
    const auto readChecked = [&](char* buf, qint64 n) -> bool {
        if (!within(n)) return false;
        if (io.read(buf, n) != n) return false;
        walked += n;
        return true;
    };
    const auto skipChecked = [&](qint64 n) -> bool {
        if (n < 0 || !within(n)) return false;
        if (io.skip(n) != n) return false;
        walked += n;
        return true;
    };
    char hdr[13];
    if (!readChecked(hdr, 13)) return 0;           // 预算先于任何读(三审低1)
    if (std::memcmp(hdr, "GIF8", 4) != 0) return 0;
    if (quint8(hdr[10]) & 0x80) {   // 全局色表:3 × 2^(N+1)
        if (!skipChecked(3LL * (1LL << ((quint8(hdr[10]) & 0x07) + 1)))) return 0;
    }
    // 跳过子块链;requireData=true 时要求首个子块非空(有效图像帧判据)。
    const auto skipSubBlocks = [&](bool requireData) -> bool {
        bool first = true;
        for (;;) {
            char lenByte = 0;
            if (!readChecked(&lenByte, 1)) return false;
            const quint8 n = quint8(lenByte);
            if (n == 0) return !(requireData && first);
            first = false;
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
            if (!skipSubBlocks(false)) return count;
            break;
        }
        case 0x2C: {                               // 图像描述符
            char desc[9];
            if (!readChecked(desc, 9)) return count;
            const quint16 w =
                quint16(quint8(desc[4])) | quint16(quint8(desc[5])) << 8;
            const quint16 h =
                quint16(quint8(desc[6])) | quint16(quint8(desc[7])) << 8;
            if (w == 0 || h == 0) return count;    // 幻影帧(三审中5)
            if (quint8(desc[8]) & 0x80) {          // 局部色表
                if (!skipChecked(3LL * (1LL << ((quint8(desc[8]) & 0x07) + 1))))
                    return count;
            }
            char lzwMin = 0;
            if (!readChecked(&lzwMin, 1)) return count;
            // GIF89a:最小码长由索引位数定,1-bit 图也须写 2,索引上限
            // 8-bit → 规范范围 [2,8](四审中3)。
            if (quint8(lzwMin) < 2 || quint8(lzwMin) > 8) return count;
            if (!skipSubBlocks(true)) return count;   // 须有非空数据子块
            if (++count >= stopAt) return count;   // 完整有效帧才计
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
    // 仅对已知可能含多帧的格式做二次探测,避免对 JPG/RAW 等静态格式重复
    // 打开文件(fix #10 语义)。png/apng 走块边界 acTL 嗅探(设计 §3.3,
    // 片3c:Qt 无 APNG 解码,QImageReader 判定对其无意义);gif/webp 走
    // QImageReader 内容嗅探 + 各自容器判定。
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QStringLiteral("png") || ext == QStringLiteral("apng")) {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly) && janus::core::isApng(f))
            return AnimProbe::ApngBacked;
        return AnimProbe::None;   // 静态 PNG/超嗅探预算(已声明取舍)
    }
    static const QSet<QString> kMovieExts{
        QStringLiteral("gif"), QStringLiteral("webp")};
    if (!kMovieExts.contains(ext)) return AnimProbe::None;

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
