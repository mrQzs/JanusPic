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

// ---- 安全上限(设计 §6,一审高1/高2 + 二审高3 定案) ----
constexpr qint64 kMaxFileBytes   = 64LL * 1024 * 1024;    // 整文件
constexpr int    kMaxChunks      = 8192;                  // 块总数
constexpr int    kMaxFrames      = 1024;                  // 实际 fcTL 数
constexpr int    kMaxCanvasEdge  = 65535;                 // IHDR 单边
constexpr qint64 kMaxCanvasPx    = 32LL * 1000 * 1000;    // IHDR 像素(画布≤128MB)
// 峰值工作集总闸(二审高3):输出帧表 + 画布 + 子帧 + PREVIOUS 快照 ≤
// (frames+3)×画布字节 ≤ 512MB;叠加输入(≤64MB)与单帧重组 PNG(≤64MB),
// 进程峰值硬上界 ≈ 640MB。乘法全程 qint64,画布像素先钳无溢出。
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

quint32 pngCrc(const char* data, qint64 len) {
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
    for (qint64 i = 0; i < len; ++i)
        c = table[(c ^ quint8(data[i])) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

QByteArray makeChunk(const char* type, const QByteArray& payload) {
    QByteArray out;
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

// 块行走:任何长度/偏移越界即失败。CRC 只对控制块校验(调用方筛选)。
bool walkChunks(const QByteArray& data, QVector<Chunk>& out) {
    static const char kSig[8] = {'\x89', 'P', 'N', 'G', '\r', '\n', '\x1A', '\n'};
    if (data.size() < 8 || std::memcmp(data.constData(), kSig, 8) != 0)
        return false;
    qint64 off = 8;
    const qint64 size = data.size();
    while (off < size) {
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
        if (c.type == "IEND") break;
    }
    return !out.isEmpty();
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

}  // namespace

ApngResult decodeApng(const QByteArray& data, const std::atomic<bool>* cancel) {
    ApngResult invalid;
    if (data.size() == 0 || qint64(data.size()) > kMaxFileBytes) return invalid;

    QVector<Chunk> chunks;
    if (!walkChunks(data, chunks)) return invalid;
    if (chunks[0].type != "IHDR" || chunks[0].len != 13) return invalid;
    if (!crcOk(data, chunks[0])) return invalid;

    const auto* ihdrP =
        reinterpret_cast<const uchar*>(data.constData() + chunks[0].dataOff);
    const qint64 canvasW = be32(ihdrP);
    const qint64 canvasH = be32(ihdrP + 4);
    if (canvasW < 1 || canvasH < 1 || canvasW > kMaxCanvasEdge ||
        canvasH > kMaxCanvasEdge || canvasW * canvasH > kMaxCanvasPx)
        return invalid;
    const QByteArray ihdrTail = data.mid(int(chunks[0].dataOff + 8), 5);

    // 一遍收集:acTL(须在首个 IDAT 前)、PLTE/tRNS 白名单、帧序列。
    qint64 declaredFrames = -1;
    quint32 loops = 0;
    QByteArray plte, trns;
    bool sawIdat = false;
    struct PendingFrame {
        FcTL       fc;
        QByteArray idat;      // 已剥 fdAT 序列号/原生 IDAT payload 合并
        bool       fromIdat = false;
    };
    QVector<PendingFrame> frames;
    QVector<quint32> seqs;    // fcTL/fdAT 出现序,须 0..N-1 连续
    bool open = false;        // 当前有未关闭的 fcTL

    for (int i = 1; i < chunks.size(); ++i) {
        const Chunk& c = chunks[i];
        const auto* p =
            reinterpret_cast<const uchar*>(data.constData() + c.dataOff);
        if (c.type == "acTL") {
            if (sawIdat || declaredFrames >= 0 || c.len != 8 || !crcOk(data, c))
                return invalid;
            declaredFrames = qint64(be32(p));
            loops          = be32(p + 4);
            if (declaredFrames < 1 || declaredFrames > kMaxFrames) return invalid;
        } else if (c.type == "PLTE") {
            plte = data.mid(int(c.dataOff), int(c.len));
        } else if (c.type == "tRNS") {
            trns = data.mid(int(c.dataOff), int(c.len));
        } else if (c.type == "fcTL") {
            if (c.len != 26 || !crcOk(data, c)) return invalid;
            if (open && frames.last().idat.isEmpty()) return invalid;  // 空帧
            FcTL fc;
            fc.seq = be32(p);      fc.w = be32(p + 4);  fc.h = be32(p + 8);
            fc.x = be32(p + 12);   fc.y = be32(p + 16);
            fc.delayNum = be16(p + 20); fc.delayDen = be16(p + 22);
            fc.dispose = p[24];    fc.blend = p[25];
            seqs += fc.seq;
            if (fc.dispose > 2 || fc.blend > 1) return invalid;
            if (fc.w < 1 || fc.h < 1 ||
                qint64(fc.x) + fc.w > canvasW || qint64(fc.y) + fc.h > canvasH)
                return invalid;
            frames += PendingFrame{fc, {}, false};
            open = true;
        } else if (c.type == "IDAT") {
            if (declaredFrames < 0) return invalid;   // acTL 须在 IDAT 前
            sawIdat = true;
            if (open && frames.size() == 1 && !frames[0].fromIdat &&
                frames[0].idat.isEmpty())
                frames[0].fromIdat = true;            // 结构A:默认图属动画
            if (open && frames.last().fromIdat)
                frames.last().idat += data.mid(int(c.dataOff), int(c.len));
            // 结构B:IDAT 前无 fcTL,默认图不属动画,数据丢弃。
        } else if (c.type == "fdAT") {
            if (c.len < 4 || !crcOk(data, c)) return invalid;
            if (!open || frames.last().fromIdat) return invalid;
            seqs += be32(p);
            frames.last().idat +=
                data.mid(int(c.dataOff + 4), int(c.len - 4));
        }
    }

    if (declaredFrames < 0) return invalid;                  // 无 acTL:非 APNG
    if (qint64(frames.size()) != declaredFrames) return invalid;
    if (frames.isEmpty() || frames.last().idat.isEmpty()) return invalid;
    for (int i = 0; i < seqs.size(); ++i)                    // 序列号连续
        if (seqs[i] != quint32(i)) return invalid;
    // 结构A:首帧(默认图)fcTL 必须全画布 0,0(规范限制)。
    if (frames[0].fromIdat &&
        (frames[0].fc.x != 0 || frames[0].fc.y != 0 ||
         frames[0].fc.w != canvasW || frames[0].fc.h != canvasH))
        return invalid;

    // 峰值总闸:输出帧为完整画布(一审高1 计费口径),另计画布+子帧+
    // PREVIOUS 快照三份工作画布(二审高3),解码/分配前拒绝。
    if ((qint64(frames.size()) + 3) * canvasW * canvasH * 4 > kPeakBudget)
        return invalid;

    QImage canvas(int(canvasW), int(canvasH), QImage::Format_ARGB32);
    if (canvas.isNull()) return invalid;
    canvas.fill(Qt::transparent);

    ApngResult result;
    result.loopCount = int(qMin<quint32>(loops, quint32(INT_MAX)));
    const QByteArray sig("\x89PNG\r\n\x1A\n", 8);

    for (int i = 0; i < frames.size(); ++i) {
        // 协作式取消(二审高4):世代闸只丢结果不省算力,重型解码须在逐帧
        // 边界检查取消旗标,快速切图时旧任务尽早让出 CPU/内存。
        if (cancel && cancel->load(std::memory_order_relaxed)) return invalid;
        const PendingFrame& f = frames[i];
        if (f.idat.isEmpty()) return invalid;
        QByteArray ihdrPay;
        putBE32(ihdrPay, f.fc.w);
        putBE32(ihdrPay, f.fc.h);
        ihdrPay += ihdrTail;
        QByteArray png = sig + makeChunk("IHDR", ihdrPay);
        if (!plte.isEmpty()) png += makeChunk("PLTE", plte);
        if (!trns.isEmpty()) png += makeChunk("tRNS", trns);
        png += makeChunk("IDAT", f.idat);
        png += makeChunk("IEND", QByteArray());
        if (qint64(png.size()) > kMaxFramePng) return invalid;

        QImage raw = QImage::fromData(png, "PNG");
        if (raw.isNull() || raw.width() != int(f.fc.w) ||
            raw.height() != int(f.fc.h))
            return invalid;
        raw = raw.convertToFormat(QImage::Format_ARGB32);
        if (raw.isNull()) return invalid;

        const QRect region(int(f.fc.x), int(f.fc.y), int(f.fc.w), int(f.fc.h));
        // dispose=PREVIOUS 须帧后还原;首帧按 BACKGROUND(规范)。
        quint8 dispose = f.fc.dispose;
        if (i == 0 && dispose == 2) dispose = 1;
        QImage saved;
        if (dispose == 2) saved = canvas.copy(region);

        if (f.fc.blend == 0) blitSource(canvas, raw, region.x(), region.y());
        else                 blitOver(canvas, raw, region.x(), region.y());

        const quint16 den = f.fc.delayDen == 0 ? 100 : f.fc.delayDen;
        ApngFrame outFrame;
        outFrame.image   = canvas.copy();
        outFrame.delayMs = int(1000.0 * f.fc.delayNum / den);
        result.frames += outFrame;

        if (dispose == 1)      clearRegion(canvas, region);
        else if (dispose == 2) blitSource(canvas, saved, region.x(), region.y());
    }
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
        if (std::memcmp(hdr + 4, "acTL", 4) == 0) return true;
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
