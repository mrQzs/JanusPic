#include "janus/core/ApngDecoder.h"

#include <QByteArray>
#include <QIODevice>
#include <QRect>

#include <cstring>

// F18 片2:APNG 块级组帧(设计 §3.1/§6)。像素解码全权委托 Qt(重组单帧
// PNG → QImage::fromData);本文件只做容器解析、安全闸与画布合成。合成用
// 手写像素循环而非 QPainter——纯函数不依赖 QGuiApplication,测试可 GUILESS。

namespace janus::core {

namespace {

// ---- 安全上限(设计 §6;一审高1/高2、二审高3、三审高1 逐轮收紧) ----
constexpr qint64 kMaxFileBytes   = 64LL * 1024 * 1024;    // 整文件
constexpr int    kMaxChunks      = 8192;                  // 块总数
constexpr int    kMaxFrames      = 1024;                  // 实际 fcTL 数
constexpr int    kMaxCanvasEdge  = 65535;                 // IHDR 单边
constexpr qint64 kMaxCanvasPx    = 32LL * 1000 * 1000;    // IHDR 像素(画布≤128MB)
// 峰值工作集总闸(三审高1 记账口径):像素侧同时驻留最坏 = 输出帧表
// (帧数×4B/px)+ 合成画布(4B)+ PREVIOUS 快照(4B)+ 16bpc 解码原始帧
// (8B=2 单位)+ 转换后 ARGB32(4B),合计 (帧数+5)×画布×4B ≤ 512MB。
// 字节侧(四审高1 定案):帧数据以 span 引用输入零拷贝,重组缓冲精确
// reserve 原位拼装,峰值 = 输入(≤64MB)+ 重组 PNG(≤64MB)≈128MB;
// 单任务进程峰值硬上界 ≈640MB。
constexpr qint64 kPeakBudget     = 512LL * 1024 * 1024;
constexpr qint64 kMaxFramePng    = 64LL * 1024 * 1024;    // 单帧重组 PNG
// isApng 探测预算(设计 §3.3)
constexpr int    kSniffMaxChunks = 64;
constexpr qint64 kSniffMaxBytes  = 4LL * 1024 * 1024;

quint32 be32(const uchar* p) {
    return quint32(p[0]) << 24 | quint32(p[1]) << 16 |
           quint32(p[2]) << 8 | quint32(p[3]);
}
quint16 be16(const uchar* p) { return quint16(p[0]) << 8 | quint16(p[1]); }

void putBE32(QByteArray& b, quint32 v) {
    b += char((v >> 24) & 0xFF); b += char((v >> 16) & 0xFF);
    b += char((v >> 8) & 0xFF);  b += char(v & 0xFF);
}

// CRC 表经 magic static 构造(三审中4:手工 bool 哨兵在多线程首次并发
// 调用时是数据竞争;core API 不承诺单线程使用)。
struct CrcTable {
    quint32 t[256];
    CrcTable() {
        for (quint32 n = 0; n < 256; ++n) {
            quint32 c = n;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
            t[n] = c;
        }
    }
};

quint32 pngCrc(const char* data, qint64 len) {
    static const CrcTable tbl;
    quint32 c = 0xFFFFFFFFu;
    for (qint64 i = 0; i < len; ++i)
        c = tbl.t[(c ^ quint8(data[i])) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

QByteArray makeChunk(const char* type, const QByteArray& payload) {
    QByteArray out;
    out.reserve(12 + payload.size());
    putBE32(out, quint32(payload.size()));
    const qint64 tpOff = out.size();
    out += QByteArray(type, 4);
    out += payload;
    putBE32(out, pngCrc(out.constData() + tpOff, out.size() - tpOff));
    return out;
}

struct Chunk {
    QByteArray type;
    qint64     dataOff = 0;   // payload 起点(相对整文件)
    qint64     len     = 0;
};

bool cancelledFlag(const std::atomic<bool>* cancel) {
    return cancel && cancel->load(std::memory_order_relaxed);
}

// 块行走:长度/偏移越界、无 IEND 收尾、IEND 后有尾随数据均失败
// (三审中1:结构完整性在入口一次定案)。逐迭代查取消(四审中1)。
bool walkChunks(const QByteArray& data, QVector<Chunk>& out,
                const std::atomic<bool>* cancel) {
    static const char kSig[8] = {'\x89', 'P', 'N', 'G', '\r', '\n', '\x1A', '\n'};
    if (data.size() < 8 || std::memcmp(data.constData(), kSig, 8) != 0)
        return false;
    qint64 off = 8;
    const qint64 size = data.size();
    bool sawIend = false;
    while (off < size) {
        if (cancelledFlag(cancel)) return false;
        if (out.size() >= kMaxChunks) return false;
        if (off + 8 > size) return false;
        const qint64 len =
            qint64(be32(reinterpret_cast<const uchar*>(data.constData() + off)));
        Chunk c;
        c.type    = data.mid(int(off + 4), 4);
        c.dataOff = off + 8;
        c.len     = len;
        if (len < 0 || c.dataOff + len + 4 > size) return false;   // 越出文件尾
        out += c;
        off = c.dataOff + len + 4;
        if (c.type == "IEND") { sawIend = true; break; }
    }
    if (!sawIend || off != size) return false;   // 必须 IEND 收尾且无尾随
    return true;
}

bool crcOk(const QByteArray& data, const Chunk& c) {
    const quint32 stored = be32(
        reinterpret_cast<const uchar*>(data.constData() + c.dataOff + c.len));
    return stored == pngCrc(data.constData() + c.dataOff - 4, c.len + 4);
}

struct FcTL {
    quint32 seq = 0, w = 0, h = 0, x = 0, y = 0;
    quint16 delayNum = 0, delayDen = 0;
    quint8  dispose = 0, blend = 0;
};

// ---- 手写合成(ARGB32 直通道;测试全用 alpha 0/255,无舍入歧义) ----

void blitSource(QImage& canvas, const QImage& src, int x, int y) {
    for (int r = 0; r < src.height(); ++r)
        std::memcpy(canvas.scanLine(y + r) + qsizetype(x) * 4,
                    src.constScanLine(r), qsizetype(src.width()) * 4);
}

void blitOver(QImage& canvas, const QImage& src, int x, int y) {
    for (int r = 0; r < src.height(); ++r) {
        auto*       dst = reinterpret_cast<quint32*>(canvas.scanLine(y + r)) + x;
        const auto* s   = reinterpret_cast<const quint32*>(src.constScanLine(r));
        for (int cpx = 0; cpx < src.width(); ++cpx) {
            const quint32 sp = s[cpx];
            const quint32 sa = sp >> 24;
            if (sa == 255) { dst[cpx] = sp; continue; }
            if (sa == 0) continue;
            const quint32 dp = dst[cpx];
            const quint32 da = dp >> 24;
            const quint32 outA = sa + da * (255 - sa) / 255;
            if (outA == 0) { dst[cpx] = 0; continue; }
            const auto ch = [&](int shift) -> quint32 {
                const quint32 sc = (sp >> shift) & 0xFF;
                const quint32 dc = (dp >> shift) & 0xFF;
                return (sc * sa + dc * da * (255 - sa) / 255) / outA;
            };
            dst[cpx] = outA << 24 | ch(16) << 16 | ch(8) << 8 | ch(0);
        }
    }
}

void clearRegion(QImage& canvas, const QRect& r) {
    for (int row = 0; row < r.height(); ++row)
        std::memset(canvas.scanLine(r.y() + row) + qsizetype(r.x()) * 4, 0,
                    qsizetype(r.width()) * 4);
}

bool cancelled(const std::atomic<bool>* cancel) { return cancelledFlag(cancel); }

enum class IdatPhase { Before, In, After };

struct Span {
    qint64 off = 0;
    qint64 len = 0;
};

struct PendingFrame {
    FcTL          fc;
    QVector<Span> spans;      // 已剥 fdAT 序列号/原生 IDAT payload
    qint64        total = 0;
    bool          fromIdat = false;
    bool hasData() const { return total > 0; }
};

struct ApngParseState {
    qint64                canvasW = 0;
    qint64                canvasH = 0;
    QByteArray            ihdrTail;
    quint8                colorType = 0;
    qint64                declaredFrames = -1;
    quint32               loops = 0;
    QByteArray            plte;
    QByteArray            trns;
    bool                  sawPlte = false;
    bool                  sawTrns = false;
    IdatPhase             idatPhase = IdatPhase::Before;
    bool                  sawIdat = false;
    bool                  open = false;
    QVector<PendingFrame> frames;
    QVector<quint32>      seqs;    // fcTL/fdAT 出现序,须 0..N-1 连续
};

bool parseApngIhdr(const QByteArray& data, const Chunk& ihdrChunk, ApngParseState& st) {
    if (ihdrChunk.type != "IHDR" || ihdrChunk.len != 13) return false;
    if (!crcOk(data, ihdrChunk)) return false;

    const auto* ihdrP =
        reinterpret_cast<const uchar*>(data.constData() + ihdrChunk.dataOff);
    st.canvasW = be32(ihdrP);
    st.canvasH = be32(ihdrP + 4);
    if (st.canvasW < 1 || st.canvasH < 1 || st.canvasW > kMaxCanvasEdge ||
        st.canvasH > kMaxCanvasEdge || st.canvasW * st.canvasH > kMaxCanvasPx)
        return false;
    st.ihdrTail = data.mid(int(ihdrChunk.dataOff + 8), 5);
    st.colorType = quint8(st.ihdrTail.at(1));
    return true;
}

bool handleApngControlChunk(const QByteArray& data, const Chunk& c, const uchar* p,
                            ApngParseState& st) {
    if (c.type == "acTL") {
        if (st.sawIdat || st.open || st.declaredFrames >= 0 || c.len != 8 ||
            !crcOk(data, c))
            return false;
        st.declaredFrames = qint64(be32(p));
        st.loops          = be32(p + 4);
        return st.declaredFrames >= 1 && st.declaredFrames <= kMaxFrames;
    }
    if (c.type == "PLTE") {
        // 须先于任何帧数据;唯一性用独立哨兵(四审中4:零长块可穿透
        // isEmpty 判定);长度 3..768 且 3 的倍数;灰度色型禁 PLTE。
        if (st.sawIdat || st.sawPlte || !crcOk(data, c)) return false;
        if (st.colorType == 0 || st.colorType == 4) return false;
        if (c.len < 3 || c.len > 768 || c.len % 3 != 0) return false;
        st.sawPlte = true;
        st.plte = data.mid(int(c.dataOff), int(c.len));
        return true;
    }
    if (c.type == "tRNS") {
        // 长度按色型:灰度=2/真彩=6/索引≤PLTE 条目数(须先有 PLTE);
        // 带 alpha 色型(4/6)禁 tRNS。
        if (st.sawIdat || st.sawTrns || !crcOk(data, c)) return false;
        if (st.colorType == 4 || st.colorType == 6) return false;
        if (st.colorType == 0 && c.len != 2) return false;
        if (st.colorType == 2 && c.len != 6) return false;
        if (st.colorType == 3 &&
            (!st.sawPlte || c.len < 1 || c.len > st.plte.size() / 3))
            return false;
        st.sawTrns = true;
        st.trns = data.mid(int(c.dataOff), int(c.len));
        return true;
    }
    if (c.type == "fcTL") {
        if (st.declaredFrames < 0) return false;           // fcTL 先于 acTL
        if (c.len != 26 || !crcOk(data, c)) return false;
        if (st.open && !st.frames.last().hasData()) return false;  // 空帧
        FcTL fc;
        fc.seq = be32(p);      fc.w = be32(p + 4);  fc.h = be32(p + 8);
        fc.x = be32(p + 12);   fc.y = be32(p + 16);
        fc.delayNum = be16(p + 20); fc.delayDen = be16(p + 22);
        fc.dispose = p[24];    fc.blend = p[25];
        st.seqs += fc.seq;
        if (fc.dispose > 2 || fc.blend > 1) return false;
        if (fc.w < 1 || fc.h < 1 ||
            qint64(fc.x) + qint64(fc.w) > st.canvasW ||
            qint64(fc.y) + qint64(fc.h) > st.canvasH)
            return false;
        st.frames += PendingFrame{fc, {}, 0, false};
        st.open = true;
        return true;
    }
    return false;
}

bool handleApngDataChunk(const QByteArray& data, const Chunk& c, const uchar* p,
                         ApngParseState& st) {
    if (c.type == "IDAT") {
        if (st.declaredFrames < 0) return false;   // acTL 须在 IDAT 前
        if (st.idatPhase == IdatPhase::After) return false;  // run 已结束
        if (!crcOk(data, c)) return false;
        if (st.idatPhase == IdatPhase::Before) {     // 首个 IDAT 定结构
            st.idatPhase = IdatPhase::In;
            st.sawIdat   = true;
            if (st.open && st.frames.size() == 1 && !st.frames[0].hasData())
                st.frames[0].fromIdat = true;        // 结构A:默认图属动画
        }
        if (st.open && st.frames.last().fromIdat) {
            st.frames.last().spans += Span{c.dataOff, c.len};
            st.frames.last().total += c.len;
        }
        // 结构B:IDAT 前无 fcTL,默认图不属动画,数据丢弃。
        return true;
    }
    if (c.type == "fdAT") {
        if (st.declaredFrames < 0) return false;           // fdAT 先于 acTL
        // 五审中1:fdAT 必须晚于默认图 IDAT run(规范排序)——否则
        // 「fcTL+fdAT 先行、IDAT 殿后」的畸形文件会把 fdAT 错当首帧、
        // 把真默认图丢弃,与标准解码器行为不一致。
        if (!st.sawIdat || st.idatPhase != IdatPhase::After) return false;
        if (c.len < 4 || !crcOk(data, c)) return false;
        if (!st.open || st.frames.last().fromIdat) return false;
        st.seqs += be32(p);
        st.frames.last().spans += Span{c.dataOff + 4, c.len - 4};
        st.frames.last().total += c.len - 4;
        return true;
    }
    return false;
}

bool validateApngState(const ApngParseState& st) {
    if (st.declaredFrames < 0 || !st.sawIdat) return false;       // 非 APNG/缺 IDAT
    if (qint64(st.frames.size()) != st.declaredFrames) return false;
    if (st.frames.isEmpty() || !st.frames.last().hasData()) return false;
    for (int i = 0; i < st.seqs.size(); ++i)                     // 序列号连续
        if (st.seqs[i] != quint32(i)) return false;
    // 结构A:首帧(默认图)fcTL 必须全画布 0,0(规范限制)。
    if (st.frames[0].fromIdat &&
        (st.frames[0].fc.x != 0 || st.frames[0].fc.y != 0 ||
         st.frames[0].fc.w != st.canvasW || st.frames[0].fc.h != st.canvasH))
        return false;

    // 峰值总闸(计费口径见 kPeakBudget 注释),解码/分配前拒绝。
    if ((qint64(st.frames.size()) + 5) * st.canvasW * st.canvasH * 4 > kPeakBudget)
        return false;
    return true;
}

bool collectApngState(const QByteArray& data, const QVector<Chunk>& chunks,
                      const std::atomic<bool>* cancel, ApngParseState& st) {
    // 一遍收集(三审中1 + 四审中2 状态机口径):acTL 唯一且在首个 IDAT/
    // fcTL 前;PLTE/tRNS 唯一、长度按色型校验且先于任何帧数据;未知关键块
    // /重复 IHDR 拒绝;IDAT run 三相(Before→In→After,离开后不得再现,
    // 非连续 IDAT/结构B 默认图后再出 IDAT 均拒);IEND 校 CRC。所有被消费
    // 或重封装的块校验源 CRC(三审中2:重组会「洗白」CRC)。帧数据以
    // (offset,len) span 记录,零拷贝(四审高1:字节侧峰值=输入+重组缓冲)。
    for (int i = 1; i < chunks.size(); ++i) {
        if (cancelled(cancel)) return false;   // 三审高2:预解析期即可退
        const Chunk& c = chunks[i];
        const auto* p =
            reinterpret_cast<const uchar*>(data.constData() + c.dataOff);
        if (c.type != "IDAT" && st.idatPhase == IdatPhase::In)
            st.idatPhase = IdatPhase::After;        // IDAT run 结束(须连续)
        if (c.type == "IHDR") return false;                 // 重复 IHDR
        if (c.type == "acTL" || c.type == "PLTE" || c.type == "tRNS" || c.type == "fcTL") {
            if (!handleApngControlChunk(data, c, p, st)) return false;
        } else if (c.type == "IDAT" || c.type == "fdAT") {
            if (!handleApngDataChunk(data, c, p, st)) return false;
        } else if (c.type == "IEND") {
            if (c.len != 0 || !crcOk(data, c)) return false;
        } else if ((c.type.at(0) & 0x20) == 0) {
            return false;                           // 未知关键块(PNG 规范)
        }
        // 其余未知辅助块:忽略且不进重组(不消费故不校 CRC)。
    }
    return validateApngState(st);
}

QImage decodeApngFrameImage(const QByteArray& data, const ApngParseState& st,
                            const PendingFrame& f, const std::atomic<bool>* cancel) {
    if (cancelled(cancel)) return {};
    if (!f.hasData()) return {};
    // 重组缓冲精确 reserve 后原位追加(四审高1:无 makeChunk 整块临时
    // 副本、无扩容翻倍;帧数据自 spans 直取,字节侧峰值=输入+本缓冲)。
    const qint64 pngTotal = 8 + 25 +
                            (st.sawPlte ? 12 + st.plte.size() : 0) +
                            (st.sawTrns ? 12 + st.trns.size() : 0) +
                            12 + f.total + 12;
    if (pngTotal > kMaxFramePng) return {};
    static const QByteArray kPngSig("\x89PNG\r\n\x1A\n", 8);
    QByteArray ihdrPay;
    putBE32(ihdrPay, f.fc.w);
    putBE32(ihdrPay, f.fc.h);
    ihdrPay += st.ihdrTail;
    QByteArray png;
    png.reserve(int(pngTotal));
    png += kPngSig;
    png += makeChunk("IHDR", ihdrPay);
    if (st.sawPlte) png += makeChunk("PLTE", st.plte);
    if (st.sawTrns) png += makeChunk("tRNS", st.trns);
    {   // IDAT:长度+类型先行,spans 原位拼接,CRC 对区间计算。
        putBE32(png, quint32(f.total));
        const qint64 tpOff = png.size();
        png += QByteArray("IDAT", 4);
        for (const auto& s : f.spans)
            png.append(data.constData() + s.off, int(s.len));
        putBE32(png, pngCrc(png.constData() + tpOff, png.size() - tpOff));
    }
    png += makeChunk("IEND", QByteArray());
    if (qint64(png.size()) > kMaxFramePng) return {};

    if (cancelled(cancel)) return {};    // fromData 前(三审高2)
    QImage raw = QImage::fromData(png, "PNG");
    if (cancelled(cancel)) return {};    // fromData 后(四审中1:
                                         // 取消若发生在解码期间,
                                         // 不再继续转换/合成/快照)
    if (raw.isNull() || raw.width() != int(f.fc.w) ||
        raw.height() != int(f.fc.h))
        return {};
    return raw.convertToFormat(QImage::Format_ARGB32);
}

bool scanFrameAlpha(const QImage& img, const std::atomic<bool>* cancel, bool& outHasAlpha) {
    if (outHasAlpha) return true;
    if (cancelled(cancel)) return false;
    for (int y = 0; y < img.height() && !outHasAlpha; ++y) {
        if ((y & 0x3F) == 0 && y != 0 && cancelled(cancel))
            return false;
        const auto* line =
            reinterpret_cast<const quint32*>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            if ((line[x] >> 24) != 0xFFu) {
                outHasAlpha = true;
                break;
            }
        }
    }
    return true;
}

bool compositeAndDisposeApngFrame(QImage& canvas, const QImage& raw, const FcTL& fc,
                                  int frameIndex, const std::atomic<bool>* cancel,
                                  ApngResult& result) {
    const QRect region(int(fc.x), int(fc.y), int(fc.w), int(fc.h));
    // dispose=PREVIOUS 须帧后还原;首帧按 BACKGROUND(规范)。
    quint8 dispose = fc.dispose;
    if (frameIndex == 0 && dispose == 2) dispose = 1;
    QImage saved;
    if (dispose == 2) saved = canvas.copy(region);

    if (fc.blend == 0) blitSource(canvas, raw, region.x(), region.y());
    else               blitOver(canvas, raw, region.x(), region.y());

    const quint16 den = fc.delayDen == 0 ? 100 : fc.delayDen;
    ApngFrame outFrame;
    outFrame.image   = canvas.copy();
    outFrame.delayMs = int(1000.0 * fc.delayNum / den);
    // S-SETTINGS 确认轮修正:随组帧实测「任一帧含透明」(worker 线程,
    // 已判真后跳过;不透明序列每帧一次早退扫描,量级远小于组帧 blit)。
    // 画布恒 ARGB32,顶字节即 Alpha。三轮修正(低):扫描前与每 64 行
    // 检查取消——「置位即尽早返回 invalid」契约覆盖本扫描段。
    if (!scanFrameAlpha(outFrame.image, cancel, result.anyFrameHasAlpha))
        return false;
    result.frames += outFrame;

    if (dispose == 1)      clearRegion(canvas, region);
    else if (dispose == 2) blitSource(canvas, saved, region.x(), region.y());
    return true;
}

}  // namespace

ApngResult decodeApng(const QByteArray& data, const std::atomic<bool>* cancel) {
    ApngResult invalid;
    if (data.size() == 0 || qint64(data.size()) > kMaxFileBytes) return invalid;

    QVector<Chunk> chunks;
    if (!walkChunks(data, chunks, cancel)) return invalid;

    ApngParseState st;
    if (!parseApngIhdr(data, chunks[0], st)) return invalid;
    if (!collectApngState(data, chunks, cancel, st)) return invalid;

    QImage canvas(int(st.canvasW), int(st.canvasH), QImage::Format_ARGB32);
    if (canvas.isNull()) return invalid;
    canvas.fill(Qt::transparent);

    ApngResult result;
    result.loopCount = int(qMin<quint32>(st.loops, quint32(INT_MAX)));

    for (int i = 0; i < st.frames.size(); ++i) {
        // 协作式取消(二审高4):世代闸只丢结果不省算力,重型解码须在逐帧
        // 边界检查取消旗标,快速切图时旧任务尽早让出 CPU/内存。
        const PendingFrame& f = st.frames[i];
        const QImage raw = decodeApngFrameImage(data, st, f, cancel);
        if (raw.isNull()) return invalid;
        if (!compositeAndDisposeApngFrame(canvas, raw, f.fc, i, cancel, result))
            return invalid;
    }
    if (cancelled(cancel)) return invalid;   // 三轮修正(低):成功返回前终检
    return result;
}

bool isApng(QIODevice& io) {
    char sig[8];
    if (io.read(sig, 8) != 8) return false;
    static const char kSig[8] = {'\x89', 'P', 'N', 'G', '\r', '\n', '\x1A', '\n'};
    if (std::memcmp(sig, kSig, 8) != 0) return false;
    qint64 seen = 8;
    for (int i = 0; i < kSniffMaxChunks; ++i) {
        uchar hdr[8];
        if (io.read(reinterpret_cast<char*>(hdr), 8) != 8) return false;
        const qint64 len = qint64(be32(hdr));
        if (i == 0 && (std::memcmp(hdr + 4, "IHDR", 4) != 0 || len != 13))
            return false;                             // 首块必须 IHDR(三审中3)
        if (std::memcmp(hdr + 4, "acTL", 4) == 0) {
            // 三审中3:裸块头不作数——长度必须 8,payload+CRC 完整且 CRC
            // 正确,否则畸形文件也会被送进异步解码任务。
            if (len != 8) return false;
            if (seen + 8 + 12 > kSniffMaxBytes) return false;   // 四审低1
            char body[12];                            // 8B payload + 4B CRC
            if (io.read(body, 12) != 12) return false;
            char tp[12];
            std::memcpy(tp, "acTL", 4);
            std::memcpy(tp + 4, body, 8);
            const quint32 stored =
                be32(reinterpret_cast<const uchar*>(body + 8));
            return stored == pngCrc(tp, 12);
        }
        if (std::memcmp(hdr + 4, "IDAT", 4) == 0 ||
            std::memcmp(hdr + 4, "IEND", 4) == 0)
            return false;
        seen += 8 + len + 4;
        if (seen > kSniffMaxBytes) return false;      // 探测预算(§3.3 取舍)
        if (io.skip(len + 4) != len + 4) return false;
    }
    return false;                                     // 块数预算耗尽
}

}  // namespace janus::core
