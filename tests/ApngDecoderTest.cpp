// F18 片2:ApngDecoder 纯逻辑 TDD——组帧状态机(两种默认图结构)、
// dispose/blend 矩阵像素 oracle、16bpc、延时语义、恶意输入矩阵、acTL 嗅探。
// 设计 docs/design/F18-animated-image-playback.md §3.1/§3.3/§6/§7。

#include "janus/core/ApngDecoder.h"

#include "ApngFixtures.h"

#include <QBuffer>
#include <QColor>
#include <QtTest>

using janus::core::ApngResult;
using janus::core::decodeApng;
using janus::core::isApng;
using apngfx::FrameSpec;
using apngfx::solid;

namespace {

// 重算指定块的 CRC 并回写(测试改 payload 后保持 CRC 合法,用于测非 CRC 闸)。
void refreshChunkCrc(QByteArray& apng, int typePos) {
    const quint32 len = quint32(quint8(apng[typePos - 4])) << 24 |
                        quint32(quint8(apng[typePos - 3])) << 16 |
                        quint32(quint8(apng[typePos - 2])) << 8 |
                        quint32(quint8(apng[typePos - 1]));
    const quint32 crc = apngfx::pngCrc(apng.mid(typePos, 4 + int(len)));
    const int crcPos = typePos + 4 + int(len);
    apng[crcPos]     = char((crc >> 24) & 0xFF);
    apng[crcPos + 1] = char((crc >> 16) & 0xFF);
    apng[crcPos + 2] = char((crc >> 8) & 0xFF);
    apng[crcPos + 3] = char(crc & 0xFF);
}

QColor px(const ApngResult& r, int frame, int x, int y) {
    return r.frames[frame].image.pixelColor(x, y);
}

struct FullPngParts {
    QByteArray ihdr;
    QByteArray plte;
    QByteArray trns;
    QByteArray idat;
    bool ok = false;
};

FullPngParts extractFullPng(const QImage& img) {
    FullPngParts parts;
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
        else if (type == "PLTE") parts.plte = png.mid(off + 8, int(len));
        else if (type == "tRNS") parts.trns = png.mid(off + 8, int(len));
        else if (type == "IDAT") parts.idat += png.mid(off + 8, int(len));
        else if (type == "IEND") break;
        off += 12 + int(len);
    }
    parts.ok = !parts.ihdr.isEmpty() && !parts.idat.isEmpty();
    return parts;
}

}  // namespace

class ApngDecoderTest : public QObject {
    Q_OBJECT

private slots:
    // ---- 合法路径 ----

    void minimalTwoFrameStructureA() {
        // 结构A:默认图(IDAT)即动画第 1 帧。
        const QByteArray apng = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            /*defaultImageInAnimation=*/true);
        QVERIFY(!apng.isEmpty());
        const ApngResult r = decodeApng(apng);
        QVERIFY(r.valid());
        QCOMPARE(r.frames.size(), 2);
        QCOMPARE(r.loopCount, 0);
        QCOMPARE(px(r, 0, 0, 0), QColor(Qt::white));
        QCOMPARE(px(r, 1, 0, 0), QColor(Qt::black));
        QCOMPARE(r.frames[0].delayMs, 100);   // 1/10s
        QCOMPARE(r.frames[1].delayMs, 100);
    }

    void anyFrameHasAlphaComputedDuringDecode() {
        // S-SETTINGS 确认轮修正:worker 随组帧实测「任一帧含透明」随
        // ApngResult 携带(GUI 侧棋盘格判定不再全帧扫描)。
        // 全不透明两帧 → false。
        const QByteArray opaque = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            /*defaultImageInAnimation=*/true);
        const ApngResult ro = decodeApng(opaque);
        QVERIFY(ro.valid());
        QVERIFY(!ro.anyFrameHasAlpha);
        // 首帧全不透明、后帧 SOURCE 写透明像素 → true(后帧才引入透明的
        // 合法形态,曾被首帧判定漏掉)。
        FrameSpec base{solid(2, 2, Qt::red)};
        FrameSpec hole{solid(1, 1, QColor(0, 255, 0, 0))};   // SOURCE 连 alpha 写
        const QByteArray later = apngfx::buildApng(
            {2, 2}, {base, hole}, /*defaultImageInAnimation=*/true);
        const ApngResult rl = decodeApng(later);
        QVERIFY(rl.valid());
        QCOMPARE(px(rl, 0, 0, 0).alpha(), 255);   // 首帧确不透明
        QVERIFY(rl.anyFrameHasAlpha);
    }

    void structureBDefaultExcludedTransparentStart() {
        // 结构B(一审中5 oracle):默认图全红但不属动画;动画画布从全透明
        // 起步——首帧未覆盖区域必须透明,不得继承红;首帧 dispose=PREVIOUS
        // 按 BACKGROUND 处理(帧后清区域)。
        FrameSpec f1{solid(1, 1, Qt::white)};
        f1.x = 1; f1.y = 1; f1.blend = 1 /*OVER*/; f1.dispose = 2 /*PREVIOUS*/;
        FrameSpec f2{solid(1, 1, Qt::blue)};   // (0,0) SOURCE
        const QByteArray apng = apngfx::buildApng(
            {2, 2}, {f1, f2}, /*defaultImageInAnimation=*/false,
            solid(2, 2, Qt::red));
        QVERIFY(!apng.isEmpty());
        const ApngResult r = decodeApng(apng);
        QVERIFY(r.valid());
        QCOMPARE(r.frames.size(), 2);
        QCOMPARE(px(r, 0, 1, 1), QColor(Qt::white));
        QCOMPARE(px(r, 0, 0, 0).alpha(), 0);          // 透明起步,非红
        QCOMPARE(px(r, 1, 0, 0), QColor(Qt::blue));
        QCOMPARE(px(r, 1, 1, 1).alpha(), 0);          // 首帧 PREVIOUS→BACKGROUND 已清
    }

    void disposeBlendMatrix() {
        // 2×2 画布逐帧矩阵(全 alpha 0/255,规避混合舍入):
        // f0 全红基帧;f1 (1,1)蓝 SOURCE;f2 (0,0)透明 OVER→红不变;
        // f3 (0,0)透明 SOURCE→透明;f4 (1,0)黄 SOURCE+BACKGROUND;
        // f5 (0,1)白 SOURCE+PREVIOUS(此帧应见 f4 的 BG 清除);
        // f6 (0,0)黑——(0,1) 须已被 PREVIOUS 还原为红。
        QVector<FrameSpec> fs;
        fs += FrameSpec{solid(2, 2, Qt::red)};
        FrameSpec f1{solid(1, 1, Qt::blue)};   f1.x = 1; f1.y = 1;      fs += f1;
        FrameSpec f2{solid(1, 1, QColor(0, 255, 0, 0))}; f2.blend = 1;  fs += f2;
        FrameSpec f3{solid(1, 1, QColor(0, 255, 0, 0))};                fs += f3;
        FrameSpec f4{solid(1, 1, Qt::yellow)}; f4.x = 1; f4.dispose = 1; fs += f4;
        FrameSpec f5{solid(1, 1, Qt::white)};  f5.y = 1; f5.dispose = 2; fs += f5;
        FrameSpec f6{solid(1, 1, Qt::black)};                            fs += f6;
        const QByteArray apng =
            apngfx::buildApng({2, 2}, fs, /*defaultImageInAnimation=*/true);
        QVERIFY(!apng.isEmpty());
        const ApngResult r = decodeApng(apng);
        QVERIFY(r.valid());
        QCOMPARE(r.frames.size(), 7);
        QCOMPARE(px(r, 1, 1, 1), QColor(Qt::blue));    // SOURCE 覆写
        QCOMPARE(px(r, 2, 0, 0), QColor(Qt::red));     // OVER 尊重 alpha
        QCOMPARE(px(r, 3, 0, 0).alpha(), 0);           // SOURCE 连 alpha 一起写
        QCOMPARE(px(r, 4, 1, 0), QColor(Qt::yellow));
        QCOMPARE(px(r, 5, 1, 0).alpha(), 0);           // f4 BACKGROUND 已清
        QCOMPARE(px(r, 5, 0, 1), QColor(Qt::white));
        QCOMPARE(px(r, 6, 0, 1), QColor(Qt::red));     // f5 PREVIOUS 还原
        QCOMPARE(px(r, 6, 0, 0), QColor(Qt::black));
        QCOMPARE(px(r, 6, 1, 1), QColor(Qt::blue));    // f1 之后无人触碰
    }

    void sixteenBitFramesComposited() {
        QImage w16(1, 1, QImage::Format_RGBA64); w16.fill(Qt::white);
        QImage b16(1, 1, QImage::Format_RGBA64); b16.fill(Qt::black);
        const QByteArray apng = apngfx::buildApng(
            {1, 1}, {FrameSpec{w16}, FrameSpec{b16}}, true);
        QVERIFY(!apng.isEmpty());
        const ApngResult r = decodeApng(apng);
        QVERIFY(r.valid());
        QCOMPARE(r.frames[0].image.depth(), 32);       // 画布恒 8-bit ARGB32
        QCOMPARE(px(r, 0, 0, 0), QColor(Qt::white));
        QCOMPARE(px(r, 1, 0, 0), QColor(Qt::black));
    }

    void delaySemantics() {
        FrameSpec f1{solid(1, 1, Qt::white)};
        f1.delayNum = 1; f1.delayDen = 0;              // den=0 → 按 100 分母
        FrameSpec f2{solid(1, 1, Qt::black)};
        f2.delayNum = 0; f2.delayDen = 10;             // 0 延时合法,原样保留
        FrameSpec f3{solid(1, 1, Qt::red)};
        f3.delayNum = 65535; f3.delayDen = 0;          // 65535/100s → 655350ms, 无溢出
        const QByteArray apng = apngfx::buildApng({1, 1}, {f1, f2, f3}, true);
        const ApngResult r = decodeApng(apng);
        QVERIFY(r.valid());
        QCOMPARE(r.frames[0].delayMs, 10);             // 1/100s
        QCOMPARE(r.frames[1].delayMs, 0);
        QCOMPARE(r.frames[2].delayMs, 655350);
    }

    void indexedPlteTrnsSemiTransparentOverAndMultiFdat() {
        // 1. Indexed (colorType=3) APNG with PLTE + tRNS
        QImage idx0(2, 1, QImage::Format_Indexed8);
        idx0.setColorTable({qRgba(255, 0, 0, 255), qRgba(0, 255, 0, 0)});
        idx0.setPixel(0, 0, 0);
        idx0.setPixel(1, 0, 1);
        QImage idx1(2, 1, QImage::Format_Indexed8);
        idx1.setColorTable({qRgba(255, 0, 0, 255), qRgba(0, 255, 0, 0)});
        idx1.setPixel(0, 0, 1);
        idx1.setPixel(1, 0, 0);

        const FullPngParts p0 = extractFullPng(idx0);
        const FullPngParts p1 = extractFullPng(idx1);
        QVERIFY(p0.ok && p1.ok);
        QCOMPARE(quint8(p0.ihdr.at(9)), quint8(3));
        QVERIFY(!p0.plte.isEmpty());
        QVERIFY(!p0.trns.isEmpty());

        QByteArray acTL;
        apngfx::putBE32(acTL, 2); apngfx::putBE32(acTL, 0);
        quint32 seq = 0;
        const auto makeFctl = [&seq](quint32 w, quint32 h) {
            QByteArray fc;
            apngfx::putBE32(fc, seq++);
            apngfx::putBE32(fc, w); apngfx::putBE32(fc, h);
            apngfx::putBE32(fc, 0); apngfx::putBE32(fc, 0);
            apngfx::putBE16(fc, 1); apngfx::putBE16(fc, 10);
            fc += char(0); fc += char(0);
            return apngfx::chunk("fcTL", fc);
        };
        QByteArray idxApng = apngfx::pngSignature();
        idxApng += apngfx::chunk("IHDR", p0.ihdr);
        idxApng += apngfx::chunk("acTL", acTL);
        idxApng += apngfx::chunk("PLTE", p0.plte);
        idxApng += apngfx::chunk("tRNS", p0.trns);
        idxApng += makeFctl(2, 1);
        idxApng += apngfx::chunk("IDAT", p0.idat);
        idxApng += makeFctl(2, 1);
        QByteArray fd;
        apngfx::putBE32(fd, seq++);
        fd += p1.idat;
        idxApng += apngfx::chunk("fdAT", fd);
        idxApng += apngfx::chunk("IEND", QByteArray());

        const ApngResult ri = decodeApng(idxApng);
        QVERIFY(ri.valid());
        QCOMPARE(ri.frames.size(), 2);
        QVERIFY(ri.anyFrameHasAlpha);
        QCOMPARE(px(ri, 0, 0, 0), QColor(255, 0, 0, 255));
        QCOMPARE(px(ri, 0, 1, 0).alpha(), 0);
        QCOMPARE(px(ri, 1, 0, 0).alpha(), 0);
        QCOMPARE(px(ri, 1, 1, 0), QColor(255, 0, 0, 255));

        // 2. Semi-transparent blitOver (alpha=128 over opaque red)
        FrameSpec base{solid(1, 1, QColor(255, 0, 0, 255))};
        FrameSpec over{solid(1, 1, QColor(0, 255, 0, 128))};
        over.blend = 1;
        const QByteArray overApng = apngfx::buildApng({1, 1}, {base, over}, true);
        const ApngResult ro = decodeApng(overApng);
        QVERIFY(ro.valid());
        QCOMPARE(px(ro, 1, 0, 0), QColor(127, 128, 0, 255));

        // 3. Multi-fdAT-chunk single frame (split frame 1 IDAT into 2 fdAT chunks)
        const auto s0 = apngfx::extractPng(solid(2, 2, Qt::white));
        const auto s1 = apngfx::extractPng(solid(2, 2, Qt::blue));
        QVERIFY(s0.ok && s1.ok && s1.idat.size() >= 4);
        const int half = int(s1.idat.size()) / 2;
        quint32 mseq = 0;
        const auto makeFctlM = [&mseq](quint32 w, quint32 h) {
            QByteArray fc;
            apngfx::putBE32(fc, mseq++);
            apngfx::putBE32(fc, w); apngfx::putBE32(fc, h);
            apngfx::putBE32(fc, 0); apngfx::putBE32(fc, 0);
            apngfx::putBE16(fc, 1); apngfx::putBE16(fc, 10);
            fc += char(0); fc += char(0);
            return apngfx::chunk("fcTL", fc);
        };
        QByteArray multiApng = apngfx::pngSignature();
        multiApng += apngfx::chunk("IHDR", s0.ihdr);
        multiApng += apngfx::chunk("acTL", acTL);
        multiApng += makeFctlM(2, 2);
        multiApng += apngfx::chunk("IDAT", s0.idat);
        multiApng += makeFctlM(2, 2);
        QByteArray fdA, fdB;
        apngfx::putBE32(fdA, mseq++);
        fdA += s1.idat.left(half);
        apngfx::putBE32(fdB, mseq++);
        fdB += s1.idat.mid(half);
        multiApng += apngfx::chunk("fdAT", fdA);
        multiApng += apngfx::chunk("fdAT", fdB);
        multiApng += apngfx::chunk("IEND", QByteArray());

        const ApngResult rm = decodeApng(multiApng);
        QVERIFY(rm.valid());
        QCOMPARE(rm.frames.size(), 2);
        QCOMPARE(px(rm, 1, 1, 1), QColor(Qt::blue));
    }

    void loopCountRoundTrip() {
        const QByteArray apng = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true, QImage(), /*loops=*/3);
        const ApngResult r = decodeApng(apng);
        QVERIFY(r.valid());
        QCOMPARE(r.loopCount, 3);
        // 二审中3:num_plays 为 u32,超 INT_MAX 须钳制而非回绕成负数。
        const QByteArray huge = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true, QImage(), /*loops=*/0xFFFFFFFFu);
        const ApngResult rh = decodeApng(huge);
        QVERIFY(rh.valid());
        QCOMPARE(rh.loopCount, INT_MAX);
    }

    // ---- 恶意/畸形输入矩阵(设计 §6) ----

    void declaredFrameMismatchRejected() {
        const QByteArray apng = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true, QImage(), 0, /*declaredFrames=*/3);
        QVERIFY(!decodeApng(apng).valid());
    }

    void frameCapAndZeroFramesRejected() {
        const QByteArray big = apngfx::buildApng(
            {1, 1}, {FrameSpec{solid(1, 1, Qt::white)}}, true, QImage(), 0,
            /*declaredFrames=*/2000);                   // >1024 上限
        QVERIFY(!decodeApng(big).valid());
        const QByteArray zero = apngfx::buildApng(
            {1, 1}, {FrameSpec{solid(1, 1, Qt::white)}}, true, QImage(), 0,
            /*declaredFrames=*/0);
        QVERIFY(!decodeApng(zero).valid());
    }

    void outOfBoundsFcTLRejected() {
        FrameSpec f0{solid(2, 2, Qt::red)};
        FrameSpec bad{solid(1, 1, Qt::white)};
        bad.x = 2; bad.y = 2;                           // x+w=3 > 画布 2
        const QByteArray apng = apngfx::buildApng({2, 2}, {f0, bad}, true);
        QVERIFY(!decodeApng(apng).valid());
    }

    void structureAFirstFrameMustBeFullCanvas() {
        // 规范:默认图属动画时其 fcTL 必须全画布 0,0——违规拒绝。
        FrameSpec f0{solid(1, 1, Qt::red)};             // 1×1 帧配 2×2 画布
        FrameSpec f1{solid(2, 2, Qt::white)};
        const QByteArray apng = apngfx::buildApng({2, 2}, {f0, f1}, true);
        QVERIFY(!decodeApng(apng).valid());
    }

    void badControlChunkCrcRejected() {
        QByteArray apng = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        const int p = apng.indexOf(QByteArrayLiteral("fcTL"));
        QVERIFY(p > 0);
        const int crcPos = p + 4 + 26;                  // type+payload 后 4B CRC
        apng[crcPos] = char(quint8(apng[crcPos]) ^ 0xFF);
        QVERIFY(!decodeApng(apng).valid());
    }

    void brokenSequenceRejected() {
        // 篡改首个 fdAT 序列号(并重算 CRC 保持合法):序列不连续 → 拒绝。
        QByteArray apng = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        const int p = apng.indexOf(QByteArrayLiteral("fdAT"));
        QVERIFY(p > 0);
        apng[p + 7] = char(9);                          // seq 低位 2→9
        refreshChunkCrc(apng, p);
        QVERIFY(!decodeApng(apng).valid());
    }

    void truncatedFdatRejected() {
        const QByteArray good = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        QVERIFY(!decodeApng(good.left(good.size() - 15)).valid());
    }

    void canvasCapAndPeakBudgetRejected() {
        // 画布像素闸:8192×8192=67MP > 32MP 上限,分配前拒绝。
        FrameSpec f1{solid(1, 1, Qt::white)};
        FrameSpec f2{solid(1, 1, Qt::black)};
        const QByteArray tooBig = apngfx::buildApng(
            {8192, 8192}, {f1, f2}, /*defaultImageInAnimation=*/false,
            solid(1, 1, Qt::red));
        QVERIFY(!tooBig.isEmpty());
        QVERIFY(!decodeApng(tooBig).valid());
        // 峰值总闸(二审高3):画布 4000×4000(16MP,合规)×(6+3)份
        // ≈576MB > 512MB;帧数据极小,闸必须在像素解码/画布分配前命中。
        QVector<FrameSpec> six;
        for (int i = 0; i < 6; ++i) six += FrameSpec{solid(1, 1, Qt::white)};
        const QByteArray overPeak = apngfx::buildApng(
            {4000, 4000}, six, /*defaultImageInAnimation=*/false,
            solid(1, 1, Qt::red));
        QVERIFY(!overPeak.isEmpty());
        QVERIFY(!decodeApng(overPeak).valid());
    }

    void cooperativeCancelReturnsInvalid() {
        // 二审高4:取消旗标置位 → 逐帧边界尽早退出,返回 invalid。
        const QByteArray apng = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        std::atomic<bool> cancel{true};
        QVERIFY(!decodeApng(apng, &cancel).valid());
        cancel.store(false);
        QVERIFY(decodeApng(apng, &cancel).valid());
    }

    void consecutiveFcTLWithoutDataRejected() {
        // 二审中2:连续两个 fcTL(前者无帧数据)——手工拼装拒绝矩阵。
        const auto parts = apngfx::extractPng(solid(1, 1, Qt::white));
        QVERIFY(parts.ok);
        QByteArray ihdr;
        apngfx::putBE32(ihdr, 1); apngfx::putBE32(ihdr, 1);
        ihdr += parts.ihdr.mid(8);
        QByteArray acTL;
        apngfx::putBE32(acTL, 2); apngfx::putBE32(acTL, 0);
        const auto fcTL = [](quint32 seq) {
            QByteArray p;
            apngfx::putBE32(p, seq);
            apngfx::putBE32(p, 1); apngfx::putBE32(p, 1);   // w,h
            apngfx::putBE32(p, 0); apngfx::putBE32(p, 0);   // x,y
            apngfx::putBE16(p, 1); apngfx::putBE16(p, 10);
            p += char(0); p += char(0);
            return apngfx::chunk("fcTL", p);
        };
        QByteArray apng = apngfx::pngSignature();
        apng += apngfx::chunk("IHDR", ihdr);
        apng += apngfx::chunk("acTL", acTL);
        apng += fcTL(0);
        apng += fcTL(1);                                    // 前一帧无数据
        apng += apngfx::chunk("IDAT", parts.idat);
        apng += apngfx::chunk("IEND", QByteArray());
        QVERIFY(!decodeApng(apng).valid());
    }

    void orphanFdatRejected() {
        // 二审中2:IDAT 后无 fcTL 直接来 fdAT(孤立帧数据)→ 拒绝。
        const auto parts = apngfx::extractPng(solid(1, 1, Qt::white));
        QVERIFY(parts.ok);
        QByteArray ihdr;
        apngfx::putBE32(ihdr, 1); apngfx::putBE32(ihdr, 1);
        ihdr += parts.ihdr.mid(8);
        QByteArray acTL;
        apngfx::putBE32(acTL, 1); apngfx::putBE32(acTL, 0);
        QByteArray fdat;
        apngfx::putBE32(fdat, 0);
        fdat += parts.idat;
        QByteArray apng = apngfx::pngSignature();
        apng += apngfx::chunk("IHDR", ihdr);
        apng += apngfx::chunk("acTL", acTL);
        apng += apngfx::chunk("IDAT", parts.idat);          // 结构B 默认图
        apng += apngfx::chunk("fdAT", fdat);                // 无 fcTL 的孤立数据
        apng += apngfx::chunk("IEND", QByteArray());
        QVERIFY(!decodeApng(apng).valid());
    }

    void illegalDisposeEnumRejected() {
        // 二审中2:dispose_op=3 越出枚举 → 拒绝(CRC 合法,篡改后重算)。
        QByteArray apng = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        const int p = apng.indexOf(QByteArrayLiteral("fcTL"));
        QVERIFY(p > 0);
        apng[p + 4 + 24] = char(3);                         // dispose 字节
        refreshChunkCrc(apng, p);
        QVERIFY(!decodeApng(apng).valid());
    }

    void garbageAndEmptyRejected() {
        QVERIFY(!decodeApng(QByteArray()).valid());
        QVERIFY(!decodeApng(QByteArray("not a png at all")).valid());
    }

    // ---- 三审中1/中2:结构状态机与源块 CRC ----

    void missingIendAndTrailingDataRejected() {
        const QByteArray good = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        QVERIFY(decodeApng(good).valid());
        QVERIFY(!decodeApng(good.left(good.size() - 12)).valid());   // 无 IEND
        QVERIFY(!decodeApng(good + QByteArray("junk")).valid());     // 尾随数据
    }

    void noIdatRejected() {
        // 只有 fcTL+fdAT 而无 IDAT:PNG 规范要求默认图必在,拒绝。
        const auto parts = apngfx::extractPng(solid(1, 1, Qt::white));
        QVERIFY(parts.ok);
        QByteArray ihdr;
        apngfx::putBE32(ihdr, 1); apngfx::putBE32(ihdr, 1);
        ihdr += parts.ihdr.mid(8);
        QByteArray acTL;
        apngfx::putBE32(acTL, 1); apngfx::putBE32(acTL, 0);
        QByteArray fc;
        apngfx::putBE32(fc, 0);
        apngfx::putBE32(fc, 1); apngfx::putBE32(fc, 1);
        apngfx::putBE32(fc, 0); apngfx::putBE32(fc, 0);
        apngfx::putBE16(fc, 1); apngfx::putBE16(fc, 10);
        fc += char(0); fc += char(0);
        QByteArray fdat;
        apngfx::putBE32(fdat, 1);
        fdat += parts.idat;
        QByteArray apng = apngfx::pngSignature();
        apng += apngfx::chunk("IHDR", ihdr);
        apng += apngfx::chunk("acTL", acTL);
        apng += apngfx::chunk("fcTL", fc);
        apng += apngfx::chunk("fdAT", fdat);
        apng += apngfx::chunk("IEND", QByteArray());
        QVERIFY(!decodeApng(apng).valid());
    }

    void fcTLBeforeAcTLRejected() {
        // 控制块次序:fcTL 先于 acTL → 拒绝。
        const auto parts = apngfx::extractPng(solid(1, 1, Qt::white));
        QVERIFY(parts.ok);
        QByteArray ihdr;
        apngfx::putBE32(ihdr, 1); apngfx::putBE32(ihdr, 1);
        ihdr += parts.ihdr.mid(8);
        QByteArray fc;
        apngfx::putBE32(fc, 0);
        apngfx::putBE32(fc, 1); apngfx::putBE32(fc, 1);
        apngfx::putBE32(fc, 0); apngfx::putBE32(fc, 0);
        apngfx::putBE16(fc, 1); apngfx::putBE16(fc, 10);
        fc += char(0); fc += char(0);
        QByteArray acTL;
        apngfx::putBE32(acTL, 1); apngfx::putBE32(acTL, 0);
        QByteArray apng = apngfx::pngSignature();
        apng += apngfx::chunk("IHDR", ihdr);
        apng += apngfx::chunk("fcTL", fc);
        apng += apngfx::chunk("acTL", acTL);
        apng += apngfx::chunk("IDAT", parts.idat);
        apng += apngfx::chunk("IEND", QByteArray());
        QVERIFY(!decodeApng(apng).valid());
    }

    void idatCrcWhitewashRejected() {
        // 三审中2:IDAT 重封装会生成新 CRC(「洗白」),源块坏 CRC 必须
        // 在重组前显式拒绝——Qt 永远看不到原始 CRC。
        QByteArray apng = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        const int p = apng.indexOf(QByteArrayLiteral("IDAT"));
        QVERIFY(p > 0);
        const quint32 len = quint32(quint8(apng[p - 4])) << 24 |
                            quint32(quint8(apng[p - 3])) << 16 |
                            quint32(quint8(apng[p - 2])) << 8 |
                            quint32(quint8(apng[p - 1]));
        const int crcPos = p + 4 + int(len);
        apng[crcPos] = char(quint8(apng[crcPos]) ^ 0xFF);
        QVERIFY(!decodeApng(apng).valid());
    }

    void unknownCriticalChunkRejected() {
        // PNG 规范:未知关键块(首字母大写)不得忽略。
        QByteArray apng = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        const int afterIhdr = 8 + 12 + 13;               // 签名+IHDR 块
        apng.insert(afterIhdr, apngfx::chunk("JUNK", QByteArrayLiteral("x")));
        QVERIFY(!decodeApng(apng).valid());
    }

    void plteAfterFrameDataRejected() {
        // 「未来调色板影响过去帧」:帧数据之后出现 PLTE → 拒绝。
        QByteArray apng = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        const int p = apng.indexOf(QByteArrayLiteral("fdAT"));
        QVERIFY(p > 0);
        const quint32 len = quint32(quint8(apng[p - 4])) << 24 |
                            quint32(quint8(apng[p - 3])) << 16 |
                            quint32(quint8(apng[p - 2])) << 8 |
                            quint32(quint8(apng[p - 1]));
        const int afterFdat = p + 4 + int(len) + 4;
        apng.insert(afterFdat, apngfx::chunk("PLTE", QByteArray(3, '\0')));
        QVERIFY(!decodeApng(apng).valid());
    }

    void interleavedIdatAfterFctlRejected() {
        // 四审中2:IDAT run 三相——结构B 默认图 IDAT 结束后,fcTL 之后
        // 再出现 IDAT 属非连续/非法归属,必须拒绝。
        const auto parts = apngfx::extractPng(solid(1, 1, Qt::white));
        QVERIFY(parts.ok);
        QByteArray ihdr;
        apngfx::putBE32(ihdr, 1); apngfx::putBE32(ihdr, 1);
        ihdr += parts.ihdr.mid(8);
        QByteArray acTL;
        apngfx::putBE32(acTL, 2); apngfx::putBE32(acTL, 0);
        quint32 seq = 0;
        const auto fcTL = [&seq]() {
            QByteArray p;
            apngfx::putBE32(p, seq++);
            apngfx::putBE32(p, 1); apngfx::putBE32(p, 1);
            apngfx::putBE32(p, 0); apngfx::putBE32(p, 0);
            apngfx::putBE16(p, 1); apngfx::putBE16(p, 10);
            p += char(0); p += char(0);
            return apngfx::chunk("fcTL", p);
        };
        QByteArray fdat;
        apngfx::putBE32(fdat, seq + 1);   // 占位,后拼
        QByteArray apng = apngfx::pngSignature();
        apng += apngfx::chunk("IHDR", ihdr);
        apng += apngfx::chunk("acTL", acTL);
        apng += apngfx::chunk("IDAT", parts.idat);   // 结构B 默认图
        apng += fcTL();                              // seq0
        apng += apngfx::chunk("IDAT", parts.idat);   // 非法:run 已结束
        apng += fcTL();                              // seq1
        QByteArray fd;
        apngfx::putBE32(fd, 2);
        fd += parts.idat;
        apng += apngfx::chunk("fdAT", fd);
        apng += apngfx::chunk("IEND", QByteArray());
        QVERIFY(!decodeApng(apng).valid());
    }

    void zeroLengthPlteAndForbiddenTrnsRejected() {
        // 四审中4:零长 PLTE(哨兵穿透)与带 alpha 色型(6)的 tRNS 均拒。
        QByteArray withPlte = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        const int afterIhdr = 8 + 12 + 13;
        QByteArray zeroPlte = withPlte;
        zeroPlte.insert(afterIhdr, apngfx::chunk("PLTE", QByteArray()));
        QVERIFY(!decodeApng(zeroPlte).valid());
        QByteArray withTrns = withPlte;
        withTrns.insert(afterIhdr, apngfx::chunk("tRNS", QByteArray(6, '\0')));
        QVERIFY(!decodeApng(withTrns).valid());   // 色型 6 禁 tRNS
    }

    void fdatBeforeIdatRejected() {
        // 五审中1:fdAT 出现在默认图 IDAT 之前(规范排序违例)——若不拒,
        // fdAT 被错当首动画帧、真默认图被当结构B 丢弃,帧数/序号/CRC 全可
        // 通过,畸形文件被静默接受。
        const auto parts = apngfx::extractPng(solid(1, 1, Qt::white));
        QVERIFY(parts.ok);
        QByteArray ihdr;
        apngfx::putBE32(ihdr, 1); apngfx::putBE32(ihdr, 1);
        ihdr += parts.ihdr.mid(8);
        QByteArray acTL;
        apngfx::putBE32(acTL, 1); apngfx::putBE32(acTL, 0);
        QByteArray fc;
        apngfx::putBE32(fc, 0);
        apngfx::putBE32(fc, 1); apngfx::putBE32(fc, 1);
        apngfx::putBE32(fc, 0); apngfx::putBE32(fc, 0);
        apngfx::putBE16(fc, 1); apngfx::putBE16(fc, 10);
        fc += char(0); fc += char(0);
        QByteArray fdat;
        apngfx::putBE32(fdat, 1);
        fdat += parts.idat;
        QByteArray apng = apngfx::pngSignature();
        apng += apngfx::chunk("IHDR", ihdr);
        apng += apngfx::chunk("acTL", acTL);
        apng += apngfx::chunk("fcTL", fc);
        apng += apngfx::chunk("fdAT", fdat);          // 非法:早于 IDAT
        apng += apngfx::chunk("IDAT", parts.idat);
        apng += apngfx::chunk("IEND", QByteArray());
        QVERIFY(!decodeApng(apng).valid());
    }

    void sniffRejectsBogusActl() {
        // 三审中3:裸 acTL 块头不作数——超长声明/坏 CRC/非 IHDR 首块均 false。
        QByteArray bogusLen = apngfx::pngSignature();
        {
            QByteArray ihdr;
            apngfx::putBE32(ihdr, 1); apngfx::putBE32(ihdr, 1);
            ihdr += char(8); ihdr += char(6);
            ihdr += char(0); ihdr += char(0); ihdr += char(0);
            bogusLen += apngfx::chunk("IHDR", ihdr);
        }
        bogusLen += QByteArray("\xFF\xFF\xFF\xFF", 4);   // 声明超长
        bogusLen += QByteArray("acTL", 4);               // 无 payload/CRC
        {
            QBuffer buf(&bogusLen);
            QVERIFY(buf.open(QIODevice::ReadOnly));
            QVERIFY(!isApng(buf));
        }
        // 坏 CRC 的 acTL → false。
        QByteArray badCrc = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        const int p = badCrc.indexOf(QByteArrayLiteral("acTL"));
        QVERIFY(p > 0);
        badCrc[p + 4 + 8] = char(quint8(badCrc[p + 4 + 8]) ^ 0xFF);
        {
            QBuffer buf(&badCrc);
            QVERIFY(buf.open(QIODevice::ReadOnly));
            QVERIFY(!isApng(buf));
        }
        // 首块非 IHDR → false。
        QByteArray noIhdr = apngfx::pngSignature();
        QByteArray acTL;
        apngfx::putBE32(acTL, 2); apngfx::putBE32(acTL, 0);
        noIhdr += apngfx::chunk("acTL", acTL);
        {
            QBuffer buf(&noIhdr);
            QVERIFY(buf.open(QIODevice::ReadOnly));
            QVERIFY(!isApng(buf));
        }
    }

    // ---- acTL 嗅探(isApng) ----

    void sniffDetectsApng() {
        QByteArray apng = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        QBuffer buf(&apng);
        QVERIFY(buf.open(QIODevice::ReadOnly));
        QVERIFY(isApng(buf));
    }

    void sniffRejectsStaticPng() {
        QByteArray png;
        {
            QBuffer buf(&png);
            buf.open(QIODevice::WriteOnly);
            QVERIFY(solid(2, 2, Qt::green).save(&buf, "PNG"));
        }
        QBuffer buf(&png);
        QVERIFY(buf.open(QIODevice::ReadOnly));
        QVERIFY(!isApng(buf));
    }

    void sniffChunkBudgetCapped() {
        // acTL 前塞 70 个 tEXt(>64 块预算)→ 超预算按静态(已声明取舍)。
        QByteArray head = apngfx::pngSignature();
        QByteArray ihdr;
        apngfx::putBE32(ihdr, 1); apngfx::putBE32(ihdr, 1);
        ihdr += char(8); ihdr += char(6);
        ihdr += char(0); ihdr += char(0); ihdr += char(0);
        head += apngfx::chunk("IHDR", ihdr);
        for (int i = 0; i < 70; ++i)
            head += apngfx::chunk("tEXt", QByteArrayLiteral("k\0v"));
        QByteArray acTL;
        apngfx::putBE32(acTL, 2); apngfx::putBE32(acTL, 0);
        head += apngfx::chunk("acTL", acTL);
        QBuffer buf(&head);
        QVERIFY(buf.open(QIODevice::ReadOnly));
        QVERIFY(!isApng(buf));
    }

    void sniffRejectsGarbage() {
        QByteArray junk("\x89PNG\r\n\x1A\n truncated header", 28);
        QBuffer buf(&junk);
        QVERIFY(buf.open(QIODevice::ReadOnly));
        QVERIFY(!isApng(buf));
    }

    void additionalMalformedChunkAndWrapMatrixRejected() {
        const QByteArray base = apngfx::buildApng(
            {1, 1},
            {FrameSpec{solid(1, 1, Qt::white)}, FrameSpec{solid(1, 1, Qt::black)}},
            true);
        const int afterIhdr = 8 + 12 + 13;

        // 1. Invalid PLTE on grayscale (colorType=0)
        {
            QImage gray(1, 1, QImage::Format_Grayscale8);
            gray.fill(128);
            const auto gp = apngfx::extractPng(gray);
            QVERIFY(gp.ok);
            QCOMPARE(quint8(gp.ihdr.at(9)), quint8(0));
            QByteArray acTL;
            apngfx::putBE32(acTL, 1); apngfx::putBE32(acTL, 0);
            QByteArray fc;
            apngfx::putBE32(fc, 0);
            apngfx::putBE32(fc, 1); apngfx::putBE32(fc, 1);
            apngfx::putBE32(fc, 0); apngfx::putBE32(fc, 0);
            apngfx::putBE16(fc, 1); apngfx::putBE16(fc, 10);
            fc += char(0); fc += char(0);
            QByteArray grayPlte = apngfx::pngSignature();
            grayPlte += apngfx::chunk("IHDR", gp.ihdr);
            grayPlte += apngfx::chunk("acTL", acTL);
            grayPlte += apngfx::chunk("PLTE", QByteArray(3, '\0'));
            grayPlte += apngfx::chunk("fcTL", fc);
            grayPlte += apngfx::chunk("IDAT", gp.idat);
            grayPlte += apngfx::chunk("IEND", QByteArray());
            QVERIFY(!decodeApng(grayPlte).valid());
        }

        // 2. Invalid PLTE length not divisible by 3 (4 bytes)
        {
            QByteArray badPlteLen = base;
            badPlteLen.insert(afterIhdr, apngfx::chunk("PLTE", QByteArray(4, '\0')));
            QVERIFY(!decodeApng(badPlteLen).valid());
        }

        // 3. tRNS exceeding PLTE entry count on indexed colorType=3
        {
            QImage idx(1, 1, QImage::Format_Indexed8);
            idx.setColorTable({qRgba(255, 0, 0, 255)});
            idx.setPixel(0, 0, 0);
            const auto ip = extractFullPng(idx);
            QVERIFY(ip.ok);
            QByteArray acTL;
            apngfx::putBE32(acTL, 1); apngfx::putBE32(acTL, 0);
            QByteArray fc;
            apngfx::putBE32(fc, 0);
            apngfx::putBE32(fc, 1); apngfx::putBE32(fc, 1);
            apngfx::putBE32(fc, 0); apngfx::putBE32(fc, 0);
            apngfx::putBE16(fc, 1); apngfx::putBE16(fc, 10);
            fc += char(0); fc += char(0);
            QByteArray badTrns = apngfx::pngSignature();
            badTrns += apngfx::chunk("IHDR", ip.ihdr);
            badTrns += apngfx::chunk("acTL", acTL);
            badTrns += apngfx::chunk("PLTE", QByteArray(3, '\0')); // 1 entry
            badTrns += apngfx::chunk("tRNS", QByteArray(2, '\x80')); // 2 entries > 1
            badTrns += apngfx::chunk("fcTL", fc);
            badTrns += apngfx::chunk("IDAT", ip.idat);
            badTrns += apngfx::chunk("IEND", QByteArray());
            QVERIFY(!decodeApng(badTrns).valid());
        }

        // 4. Invalid blend=2 enum
        {
            QByteArray badBlend = base;
            const int p = badBlend.indexOf(QByteArrayLiteral("fcTL"));
            QVERIFY(p > 0);
            badBlend[p + 4 + 25] = char(2);
            refreshChunkCrc(badBlend, p);
            QVERIFY(!decodeApng(badBlend).valid());
        }

        // 5. fcTL x+w uint32 wrap (x=0xFFFFFFFF, w=2)
        {
            QByteArray wrapFctl = base;
            const int p = wrapFctl.indexOf(QByteArrayLiteral("fcTL"));
            QVERIFY(p > 0);
            // w at p+4+4, x at p+4+12
            wrapFctl[p + 4 + 4] = 0; wrapFctl[p + 4 + 5] = 0;
            wrapFctl[p + 4 + 6] = 0; wrapFctl[p + 4 + 7] = 2;
            wrapFctl[p + 4 + 12] = '\xFF'; wrapFctl[p + 4 + 13] = '\xFF';
            wrapFctl[p + 4 + 14] = '\xFF'; wrapFctl[p + 4 + 15] = '\xFF';
            refreshChunkCrc(wrapFctl, p);
            QVERIFY(!decodeApng(wrapFctl).valid());
        }

        // 6. Duplicate acTL
        {
            QByteArray acTL;
            apngfx::putBE32(acTL, 2); apngfx::putBE32(acTL, 0);
            QByteArray dupActl = base;
            dupActl.insert(afterIhdr, apngfx::chunk("acTL", acTL));
            QVERIFY(!decodeApng(dupActl).valid());
        }

        // 7. Duplicate IHDR
        {
            QByteArray dupIhdr = base;
            const QByteArray ihdrChunk = base.mid(8, 12 + 13);
            dupIhdr.insert(afterIhdr, ihdrChunk);
            QVERIFY(!decodeApng(dupIhdr).valid());
        }
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(ApngDecoder, ApngDecoderTest)
#include "ApngDecoderTest.moc"
