// 性能/内存基准(不入默认 ctest 门禁,手动跑):
//   构建后直接执行 bin\<config>\tPerfBenchmark.exe(同目录已有 Qt 部署)。
// 输出:控制台对齐表(场景|中位耗时|持有期内存增量)+ 工作目录 janus-perf.csv,
// 供定位内存/性能痛点与建立基线;断言仅设灾难性上界,数值波动不红。
// 场景矩阵覆盖 A1 16-bit 管线前后对照(8bit vs 16bit 同参),痛点一目了然。

#include "BenchUtil.h"

#include "ColorAdjustEngine.h"
#include "ConvertEngine.h"
#include "Lut3D.h"
#include "MosaicEngine.h"

#include "janus/imgkernel/Resample.h"
#include "janus/imgkernel/Warp.h"

#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/core/Precision.h"
#include "janus/core/QuickSaver.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QtMath>
#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageWriter>
#include <QTemporaryDir>
#include <QTextStream>

#include <array>
#include <cmath>

using namespace janus;

namespace {

constexpr int kW = 4096, kH = 3072;   // 12.6MP:主流单反/手机档

QImage makeGradient(QImage::Format fmt) {
    QImage img(kW, kH, fmt);
    const bool deep = core::isDeepColor(img);
    for (int y = 0; y < kH; ++y) {
        if (deep) {
            auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
            for (int x = 0; x < kW; ++x) {
                const quint16 r = quint16((x * 16 + y) & 0xFFFF);
                row[x] = qRgba64(r, quint16(65535 - r), quint16((x + y * 7) & 0xFFFF), 65535);
            }
        } else {
            auto* row = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < kW; ++x)
                row[x] = qRgba((x / 16) & 0xFF, 255 - ((y / 12) & 0xFF), (x + y) & 0xFF, 255);
        }
    }
    return img;
}

// 片P2:确定性伪随机噪声 fixture(xorshift32,种子写死)——跨运行/跨机器
// 同 fixture,数值可历史对照(禁用时间/random_device 种子:不可复现即不可
// 对照)。渐变 fixture 对 PNG/JPEG 高度可压缩,压缩/解码/导出场景的绝对值
// 与排序被显著扭曲(07-06 基线 Codex 复核结论)——噪声版是这类场景的真实
// 负载上界对照。单一状态流贯穿全图(勿逐行重置种子:行间重复会被 PNG
// 行间预测器压掉,破坏「不可压缩」语义)。
QImage makeNoise(QImage::Format fmt) {
    QImage img(kW, kH, fmt);
    const bool deep = core::isDeepColor(img);
    quint32 s = 0x9E3779B9u;   // 固定种子;哨兵断言锁定其不漂移
    const auto next = [&s] {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    };
    for (int y = 0; y < kH; ++y) {
        if (deep) {
            auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
            for (int x = 0; x < kW; ++x) {
                const quint32 a = next();
                const quint32 b = next();
                row[x] = qRgba64(quint16(a & 0xFFFF), quint16(a >> 16),
                                 quint16(b & 0xFFFF), 65535);
            }
        } else {
            auto* row = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < kW; ++x) {
                const quint32 v = next();
                row[x] = qRgba(int(v & 0xFF), int((v >> 8) & 0xFF),
                               int((v >> 16) & 0xFF), 255);
            }
        }
    }
    return img;
}

color_adjust::Params fullColorParams() {
    color_adjust::Params p;
    p.brightness = 15; p.contrast = 1.25; p.gamma = 1.1;
    p.temperature = 20; p.tint = -10;
    p.shadows = 20; p.highlights = -15; p.whites = 10; p.blacks = -10;
    p.saturation = 1.3; p.vibrance = 25;
    p.curveRgb = {QPointF(0, 0), QPointF(0.4, 0.35), QPointF(0.7, 0.8), QPointF(1, 1)};
    // 触发 HSL 逐像素分支——注意仅设 2 域,非 8 域全开的最坏路径
    //(Codex 复核:评估 HSL 最坏成本时勿用本数据外推)。
    p.hsl[0].hue = 20; p.hsl[3].saturation = -30;
    return p;
}

// 片P4:HSL 八域全开最坏参数——fullColorParams 仅开 2 域(07-06 基线
// Codex 钉过:评估 HSL 最坏成本勿用其外推)。八域 hue/sat/light 全部非零,
// 逐像素权重 exp 走满 8 次(apply/applyDeep 同构),即 HSL 的最坏路径。
color_adjust::Params hsl8WorstParams() {
    color_adjust::Params p = fullColorParams();   // 保持其他参数同 full,只放大 HSL 维度
    for (size_t i = 0; i < p.hsl.size(); ++i) {
        p.hsl[i].hue = (i % 2) ? -40 : 40;
        p.hsl[i].saturation = (i % 2) ? 30 : -30;
        p.hsl[i].lightness = (i % 2) ? -20 : 20;
    }
    return p;
}

convert_engine::DevelopParams fullDevelopParams() {
    convert_engine::DevelopParams p;
    p.exposure = 25; p.contrast = 20; p.temperature = 6200; p.tint = 8;
    p.highlights = -30; p.shadows = 25; p.saturation = 15; p.vibrance = 20;
    p.dehaze = 10; p.lumaNR = 30; p.chromaNR = 25;
    return p;
}

}  // namespace

class PerfBenchmarkTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QString m_png8, m_png16, m_tiff16, m_jpeg;
    QString m_png8n, m_png16n, m_tiff16n, m_jpegn;   // 片P2:噪声版 fixture
    QVector<bench::Row> m_rows;

    // 计时 runs 次取中位;结果持有期采内存增量(热身产物先释放再取基线)。
    void benchImage(const QString& name, int runs,
                    const std::function<QImage()>& produce) {
        QImage held = produce();   // 热身
        held = QImage();
        const auto before = bench::sampleMemory();
        std::vector<double> times;
        for (int i = 0; i < runs; ++i) {
            QElapsedTimer t; t.start();
            held = produce();
            times.push_back(double(t.nsecsElapsed()) / 1e6);
        }
        const auto after = bench::sampleMemory();
        std::sort(times.begin(), times.end());
        bench::Row r;
        r.name = name;
        r.msMin = times.front();
        r.ms = times[times.size() / 2];
        r.msMax = times.back();
        r.memSupported = before.supported && after.supported;
        r.wsDeltaMB = after.workingSetMB - before.workingSetMB;
        r.privDeltaMB = after.privateMB - before.privateMB;
        m_rows << r;
        held = QImage();
    }

    QImage openVia(core::CoreContext& ctx, const QString& path) {
        auto s = ctx.imageSources()->open(path);
        return s ? s->readFrame(0) : QImage();
    }

    // 片T1.2:分布场景出两行——常规 min/med/max 行 + P95 单值行(CSV 可
    // 历史对照)。nearest-rank 口径:50 样本下 P95=第 48 个(0 基 47),粒度 ±2%。
    void emitPercentileRows(const QString& name, std::vector<double> times) {
        std::sort(times.begin(), times.end());
        bench::Row full;
        full.name = name;
        full.msMin = times.front();
        full.ms = times[times.size() / 2];
        full.msMax = times.back();
        full.memSupported = false;   // 序列场景帧驻缓存,持有期增量无意义
        m_rows << full;
        bench::Row p95;
        p95.name = name + QStringLiteral("-p95");
        // nearest-rank:P95 = 第 ceil(0.95n) 个样本(n=50 → 第 48 个,0 基 47)。
        // Codex 复核低级项:原 (n-1)*0.95 截断=0 基 46,系统性低报一位。
        const size_t rank = size_t(std::ceil(0.95 * double(times.size())));
        p95.ms = times[std::min(times.size() - 1, std::max<size_t>(1, rank) - 1)];
        p95.msMin = p95.msMax = p95.ms;
        p95.memSupported = false;
        m_rows << p95;
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        QDir dir(m_dir.path());
        const QImage g8 = makeGradient(QImage::Format_ARGB32);
        const QImage g16 = makeGradient(QImage::Format_RGBX64);
        m_png8 = dir.absoluteFilePath(QStringLiteral("g8.png"));
        m_png16 = dir.absoluteFilePath(QStringLiteral("g16.png"));
        m_tiff16 = dir.absoluteFilePath(QStringLiteral("g16.tif"));
        m_jpeg = dir.absoluteFilePath(QStringLiteral("g8.jpg"));
        QVERIFY(QImageWriter(m_png8, "png").write(g8));
        QVERIFY(QImageWriter(m_png16, "png").write(g16));
        QVERIFY(QImageWriter(m_tiff16, "tiff").write(g16));
        QImageWriter jw(m_jpeg, "jpg"); jw.setQuality(92);
        QVERIFY(jw.write(g8));
        qInfo("fixture 12.6MP: png8=%.1fMB png16=%.1fMB tiff16=%.1fMB jpg=%.1fMB",
              QFile(m_png8).size() / 1048576.0, QFile(m_png16).size() / 1048576.0,
              QFile(m_tiff16).size() / 1048576.0, QFile(m_jpeg).size() / 1048576.0);

        // ---- 片P2:噪声版 fixture ----
        const QImage n8 = makeNoise(QImage::Format_ARGB32);
        const QImage n16 = makeNoise(QImage::Format_RGBX64);
        // 哨兵像素:期望值由 xorshift32 递推关系离线预计算(种子 0x9E3779B9
        // 的第 1/2 个输出),锁定种子/遍历顺序不漂移——漂移 = fixture 变体,
        // 历史数值对照全部失效,必须显式换日期重建基线而非静默通过。
        QCOMPARE(reinterpret_cast<const QRgb*>(n8.constScanLine(0))[0],
                 qRgba(25, 70, 12, 255));
        QCOMPARE(reinterpret_cast<const QRgba64*>(n16.constScanLine(0))[0],
                 qRgba64(17945, 20748, 21822, 65535));
        m_png8n = dir.absoluteFilePath(QStringLiteral("n8.png"));
        m_png16n = dir.absoluteFilePath(QStringLiteral("n16.png"));
        m_tiff16n = dir.absoluteFilePath(QStringLiteral("n16.tif"));
        m_jpegn = dir.absoluteFilePath(QStringLiteral("n8.jpg"));
        QVERIFY(QImageWriter(m_png8n, "png").write(n8));
        QVERIFY(QImageWriter(m_png16n, "png").write(n16));
        QVERIFY(QImageWriter(m_tiff16n, "tiff").write(n16));
        QImageWriter njw(m_jpegn, "jpg"); njw.setQuality(92);
        QVERIFY(njw.write(n8));
        // 压缩性红线(灾难兜底量级):噪声版必须显著大于渐变版,否则 fixture
        // 已退化(如占位渐变/逐行重置种子被行间预测压掉),对照失去意义。
        // 阈值远低于理论不可压缩体积(png8≈36MB、png16≈72MB、jpg q92 噪声
        // 数十 MB),只拦「假噪声」级错误,不钉编码器实现细节。tiff16 无压缩
        // (渐变版即 72MB),不设此断言。
        QVERIFY2(QFile(m_png8n).size() > 5 * 1024 * 1024,
                 qPrintable(QStringLiteral("png8-noise 仅 %1B,疑似假噪声")
                                .arg(QFile(m_png8n).size())));
        QVERIFY2(QFile(m_png16n).size() > 20 * 1024 * 1024,
                 qPrintable(QStringLiteral("png16-noise 仅 %1B,疑似假噪声")
                                .arg(QFile(m_png16n).size())));
        QVERIFY2(QFile(m_jpegn).size() > 4 * 1024 * 1024,
                 qPrintable(QStringLiteral("jpeg-noise 仅 %1B,疑似假噪声")
                                .arg(QFile(m_jpegn).size())));
        qInfo("fixture noise: png8=%.1fMB png16=%.1fMB tiff16=%.1fMB jpg=%.1fMB",
              QFile(m_png8n).size() / 1048576.0, QFile(m_png16n).size() / 1048576.0,
              QFile(m_tiff16n).size() / 1048576.0, QFile(m_jpegn).size() / 1048576.0);
    }

    void decodeScenarios() {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Bench"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        benchImage(QStringLiteral("decode/jpeg-12MP"), 3,
                   [&] { return openVia(ctx, m_jpeg); });
        benchImage(QStringLiteral("decode/png8-12MP"), 3,
                   [&] { return openVia(ctx, m_png8); });
        benchImage(QStringLiteral("decode/png16-12MP"), 3,
                   [&] { return openVia(ctx, m_png16); });
        benchImage(QStringLiteral("decode/tiff16-12MP"), 3,
                   [&] { return openVia(ctx, m_tiff16); });
        // 片P2 噪声对照:压缩格式(jpeg/png)解码耗时依赖内容熵,渐变行
        // 偏乐观;tiff16 无压缩,理论上内容不敏感,作组内对照。
        benchImage(QStringLiteral("decode/jpeg-noise"), 3,
                   [&] { return openVia(ctx, m_jpegn); });
        benchImage(QStringLiteral("decode/png8-noise"), 3,
                   [&] { return openVia(ctx, m_png8n); });
        benchImage(QStringLiteral("decode/png16-noise"), 3,
                   [&] { return openVia(ctx, m_png16n); });
        benchImage(QStringLiteral("decode/tiff16-noise"), 3,
                   [&] { return openVia(ctx, m_tiff16n); });
    }

    // 片P3:FrameCache 命中与 prefetch 覆盖场景——支撑「预读覆盖 png16 解码
    // 延迟」的体验结论(07-06 基线待办)。计时语义:close+invalidate 微秒级,
    // 主体是 open→帧可用(泵事件循环,含 QThreadPool 调度与 GUI 线程回投),
    // 即用户感知的翻页延迟;fixture 用 png16-noise(P2 论证其解码耗时对真实
    // 内容较稳)。
    void cacheAndPrefetchScenarios() {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("BenchCache"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        auto* doc = ctx.document();

        // 帧可用等待:open 未命中缓存时 currentImage 先被置空再异步填充,
        // 空转泵事件直到非空;命中则同步非空,立即返回。
        const auto waitImage = [&](int timeoutMs) {
            QElapsedTimer t; t.start();
            while (doc->currentImage().isNull() && t.elapsed() < timeoutMs)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            return !doc->currentImage().isNull();
        };
        int loadingCount = 0;
        ctx.eventBus()->subscribe(QStringLiteral("document.loading"),
                                  [&loadingCount](const QVariantMap&) { ++loadingCount; });

        // 1) miss:invalidate 清缓存后 open——无预读时的翻页感知延迟。
        benchImage(QStringLiteral("cache/open-miss-png16-noise"), 3, [&] {
            doc->close();
            doc->invalidate(m_png16n);
            if (!doc->open(m_png16n) || !waitImage(15000))
                qFatal("cache/open-miss 打开失败,基准中止");
            return doc->currentImage();
        });

        // 2) hit:上一场景末次解码已回填缓存,重复 open 同路径(重看同一张)。
        benchImage(QStringLiteral("cache/open-hit-png16-noise"), 3, [&] {
            doc->close();
            if (!doc->open(m_png16n) || doc->currentImage().isNull())
                qFatal("cache/open-hit 未命中缓存:场景前置被破坏,基准中止");
            return doc->currentImage();
        });

        // 3) prefetch 完成后翻页:预读留足时间(1500ms ≈ 直解中位 10× 余量),
        //    open 应同步命中——settleLoading 断言钉死「不走 loading」,任一次
        //    走异步路径即场景语义不成立(预读未覆盖)。
        // 计时只包 open→帧可用段:settle 等待(qWait 1500ms ≈ 直解中位 10×
        // 余量)是场景前置而非被测延迟,不得计入(经 benchImage 会把等待算进
        // 中位,表格失真)——手工循环构造 Row(leakSlope 先例);帧驻缓存,
        // 持有期内存增量无意义,标 memSupported=false 显示 n/a。
        {
            std::vector<double> times;
            int settleLoading = 0;
            for (int i = 0; i < 4; ++i) {   // 1 热身 + 3 计时
                doc->close();
                doc->invalidate(m_png16n);
                doc->prefetch({m_png16n});
                QTest::qWait(1500);
                const int before = loadingCount;
                QElapsedTimer t; t.start();
                if (!doc->open(m_png16n) || !waitImage(15000))
                    qFatal("prefetch/settle 打开失败,基准中止");
                const double ms = double(t.nsecsElapsed()) / 1e6;
                settleLoading += loadingCount - before;
                if (i > 0) times.push_back(ms);
            }
            std::sort(times.begin(), times.end());
            bench::Row r;
            r.name = QStringLiteral("prefetch/settle-then-open-png16-noise");
            r.msMin = times.front();
            r.ms = times[times.size() / 2];
            r.msMax = times.back();
            m_rows << r;
            QVERIFY2(settleLoading == 0,
                     qPrintable(QStringLiteral("prefetch 后 open 走了 %1 次 loading:预读未覆盖")
                                    .arg(settleLoading)));
        }

        // 4) prefetch 提交后立即翻页(预读只完成一半):in-flight 去重应共享
        //    同一次解码(不双解),感知延迟 ≈ miss,不得劣化为两次解码。
        benchImage(QStringLiteral("prefetch/immediate-open-png16-noise"), 3, [&] {
            doc->close();
            doc->invalidate(m_png16n);
            doc->prefetch({m_png16n});
            if (!doc->open(m_png16n) || !waitImage(15000))
                qFatal("prefetch/immediate 打开失败,基准中止");
            return doc->currentImage();
        });
    }

    // 片T1.2(规划R1):UI 级翻页延迟 harness——审核报告两处「需要实测」之一。
    // 三场景:cold(纯 miss 的 P50/P95 分布,T2 降采样前后对照主指标)/
    // warm(缓存全热连翻,预读覆盖上限)/burst(快速连按收敛总耗时,T3.2
    // 软取消前后对照主指标)。计时语义与 P3 一致:open→currentImage 可用
    // (泵事件 5ms 粒度)。fixture:12.6MP 噪声裁 3MP 存 jpeg 后复制 50 份
    // 路径副本——FrameCache 按路径作键,内容相同不影响 miss 语义,免生成
    // 50 张独立噪声的分钟级成本。
    void navScenarios() {
        QDir dir(m_dir.path());
        QStringList navPaths;
        {
            const QImage noise3mp =
                makeNoise(QImage::Format_ARGB32).copy(0, 0, 2048, 1536);
            const QString base = dir.absoluteFilePath(QStringLiteral("nav-00.jpg"));
            QImageWriter w(base, "jpg");
            w.setQuality(92);
            if (!w.write(noise3mp)) qFatal("nav fixture 写入失败,基准中止");
            navPaths << base;
            for (int i = 1; i < 50; ++i) {
                const QString p = dir.absoluteFilePath(
                    QStringLiteral("nav-%1.jpg").arg(i, 2, 10, QLatin1Char('0')));
                if (!QFile::copy(base, p)) qFatal("nav fixture 复制失败,基准中止");
                navPaths << p;
            }
        }

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("BenchNav"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        auto* doc = ctx.document();
        const auto waitImage = [&](int timeoutMs) {
            QElapsedTimer t; t.start();
            while (doc->currentImage().isNull() && t.elapsed() < timeoutMs)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            return !doc->currentImage().isNull();
        };
        int loadingCount = 0;
        ctx.eventBus()->subscribe(QStringLiteral("document.loading"),
                                  [&loadingCount](const QVariantMap&) { ++loadingCount; });

        // 1) cold:全新会话逐张 open——纯 miss 翻页延迟分布(DocumentSession
        //    不自动预读,预读是 UI 层显式调用,此处不调即「冷」)。
        {
            std::vector<double> times;
            for (const QString& p : navPaths) {
                doc->close();
                QElapsedTimer t; t.start();
                if (!doc->open(p) || !waitImage(15000))
                    qFatal("nav/seq-cold 打开失败,基准中止");
                times.push_back(double(t.nsecsElapsed()) / 1e6);
            }
            emitPercentileRows(QStringLiteral("nav/seq-50-cold-3MP"), times);
        }

        // 2) warm:预算调大避开 LRU 逐出(50×12MB=600MB > 默认 256MB,先设
        //    预算再 prefetch——setBudget 会 clear),预读全部并留足 settle;
        //    连翻断言 0 次 loading——任一 miss 即场景前置破坏(甄别性断言,
        //    红仪式:settle=0 必红)。
        {
            doc->setCacheBudget(1024LL * 1024 * 1024, 64LL * 1024 * 1024);
            doc->prefetch(navPaths);
            // settle 8s:50 张 3MP jpeg / 2 线程 ≈ 0.6s 的 12× 余量(红仪式:
            // 置 0 时连翻走 45 次 loading 被断言抓住,甄别力已验证)。
            QTest::qWait(8000);
            const int before = loadingCount;
            std::vector<double> times;
            for (const QString& p : navPaths) {
                doc->close();
                QElapsedTimer t; t.start();
                if (!doc->open(p) || !waitImage(15000))
                    qFatal("nav/seq-warm 打开失败,基准中止");
                times.push_back(double(t.nsecsElapsed()) / 1e6);
            }
            QVERIFY2(loadingCount - before == 0,
                     qPrintable(QStringLiteral("warm 连翻走了 %1 次 loading:预读未覆盖")
                                    .arg(loadingCount - before)));
            emitPercentileRows(QStringLiteral("nav/seq-50-warm-3MP"), times);
        }

        // 3) burst:12.6MP png16 噪声副本×10,连发 open 不等各自完成——
        //    首 open→末图可用的收敛总耗时。现状:过期任务无取消,10 张全解
        //    (2 线程串行 5 轮);T3.2 软取消后应显著下降,是其前后对照主指标。
        {
            QStringList burst;
            burst << m_png16n;
            for (int i = 1; i < 10; ++i) {
                const QString p = dir.absoluteFilePath(
                    QStringLiteral("burst-%1.png").arg(i));
                if (!QFile::exists(p) && !QFile::copy(m_png16n, p))
                    qFatal("burst fixture 复制失败,基准中止");
                burst << p;
            }
            std::vector<double> times;
            for (int round = 0; round < 4; ++round) {   // 1 热身 + 3 计时
                doc->close();
                for (const QString& p : burst) doc->invalidate(p);
                QElapsedTimer t; t.start();
                for (const QString& p : burst)
                    if (!doc->open(p)) qFatal("nav/burst 打开失败,基准中止");
                if (!waitImage(60000)) qFatal("nav/burst 末图超时,基准中止");
                if (doc->currentPath() != burst.last())
                    qFatal("nav/burst 末图路径不符,基准中止");
                const double ms = double(t.nsecsElapsed()) / 1e6;
                if (round > 0) times.push_back(ms);
                // 轮间排空(Codex 复核中级项):waitImage 只等到末图可用,同批
                // 中间图可能仍在另一线程解码;不排空则下一轮 invalidate 允许
                // 重复提交,旧任务占线程池污染计时。1.2s ≈ 尾部最多 8 张
                //(2 线程 ×~120ms/张)的 2.5× 余量。
                QTest::qWait(1200);
            }
            std::sort(times.begin(), times.end());
            bench::Row r;
            r.name = QStringLiteral("nav/burst-10-12MP-converge");
            r.msMin = times.front();
            r.ms = times[times.size() / 2];
            r.msMax = times.back();
            r.memSupported = false;
            m_rows << r;
        }
    }

    void displayScenarios() {
        const QImage deep = makeGradient(QImage::Format_RGBA64);
        benchImage(QStringLiteral("display/rgba64-to-argb32"), 3,
                   [&] { return deep.convertToFormat(QImage::Format_ARGB32); });
        benchImage(QStringLiteral("display/rotate90-rgba64"), 3, [&] {
            QTransform t; t.rotate(90);
            return deep.transformed(t, Qt::FastTransformation);
        });
    }

    // T12:resize/rotate 标量核行块并行探针——auto(0)与串行(1)成对,
    // 并行收益一目了然;6MP 3000×2000 与 A/B 留档同口径(77ms/867ms 串行
    // 基线,docs/perf/2026-07-10-opencv-replacement-ab.md)。nearest 与
    // Lanczos4 分开报数(成本差一个量级,设计门一审低③)。
    void editKernelScenarios() {
        using janus::imgkernel::Kernel;
        using janus::imgkernel::resample;
        using janus::imgkernel::rotateLanczos;
        const QImage noise = makeNoise(QImage::Format_ARGB32_Premultiplied);
        const QImage src6mp = noise.copy(0, 0, 3000, 2000);
        const QSize half(1500, 1000);
        benchImage(QStringLiteral("edit/resample-6mp-lanczos4-serial"), 3,
                   [&] { return resample(src6mp, half, Kernel::Lanczos4, 1); });
        benchImage(QStringLiteral("edit/resample-6mp-lanczos4-auto"), 3,
                   [&] { return resample(src6mp, half, Kernel::Lanczos4, 0); });
        benchImage(QStringLiteral("edit/resample-6mp-nearest-serial"), 3,
                   [&] { return resample(src6mp, half, Kernel::Nearest, 1); });
        benchImage(QStringLiteral("edit/resample-6mp-nearest-auto"), 3,
                   [&] { return resample(src6mp, half, Kernel::Nearest, 0); });
        const QImage plain = src6mp.convertToFormat(QImage::Format_ARGB32);
        const QPointF c(plain.width() / 2.0, plain.height() / 2.0);
        // 45° expand 尺寸与 GeometryEngine 同款 ceil 公式(6MP → 3536×3536)。
        const double rad = qDegreesToRadians(45.0);
        const double ac = std::abs(std::cos(rad)), as = std::abs(std::sin(rad));
        const QSize dsize(
            int(std::ceil(plain.width() * ac + plain.height() * as - 1e-9)),
            int(std::ceil(plain.width() * as + plain.height() * ac - 1e-9)));
        const QPointF shift(dsize.width() / 2.0 - c.x(),
                            dsize.height() / 2.0 - c.y());
        benchImage(QStringLiteral("edit/rotate-6mp-45-serial"), 3,
                   [&] { return rotateLanczos(plain, 45.0, dsize, c, shift, 1); });
        benchImage(QStringLiteral("edit/rotate-6mp-45-auto"), 3,
                   [&] { return rotateLanczos(plain, 45.0, dsize, c, shift, 0); });
    }

    void colorAdjustScenarios() {
        const QImage src8 = makeGradient(QImage::Format_ARGB32);
        const QImage src16 = makeGradient(QImage::Format_RGBA64);
        const auto p = fullColorParams();
        benchImage(QStringLiteral("color/full-8bit"), 3,
                   [&] { return color_adjust::apply(src8, p); });
        benchImage(QStringLiteral("color/full-16bit"), 3,
                   [&] { return color_adjust::apply(src16, p); });
        color_adjust::Params clarity; clarity.clarity = 50;
        benchImage(QStringLiteral("color/clarity-conv-8bit"), 3,
                   [&] { return color_adjust::apply(src8, clarity); });
        benchImage(QStringLiteral("color/clarity-conv-16bit"), 3,
                   [&] { return color_adjust::apply(src16, clarity); });
    }

    void convertScenarios() {
        const QImage src8 = makeGradient(QImage::Format_ARGB32);
        const QImage src16 = makeGradient(QImage::Format_RGBA64);
        const auto p = fullDevelopParams();
        benchImage(QStringLiteral("develop/full-8bit"), 3,
                   [&] { return convert_engine::develop(src8, p); });
        benchImage(QStringLiteral("develop/full-16bit"), 3,
                   [&] { return convert_engine::develop(src16, p); });
        benchImage(QStringLiteral("encode/prepare-tiff16-from16"), 3, [&] {
            return convert_engine::prepareForEncode(
                src16, QStringLiteral("tiff"), 16, QStringLiteral("sRGB"));
        });
    }

    void filterAndMosaicScenarios() {
        filters::Lut3D lut;
        QString cube = QStringLiteral("LUT_3D_SIZE 17\n");
        for (int b = 0; b < 17; ++b)
            for (int g = 0; g < 17; ++g)
                for (int r = 0; r < 17; ++r)
                    cube += QStringLiteral("%1 %2 %3\n")
                                .arg(1.0 - r / 16.0).arg(g / 16.0).arg(b / 16.0);
        QVERIFY(lut.loadFromCubeText(cube));
        const QImage src8 = makeGradient(QImage::Format_ARGB32);
        const QImage src16 = makeGradient(QImage::Format_RGBA64);
        benchImage(QStringLiteral("lut3d/17-8bit"), 3,
                   [&] { return lut.apply(src8, 1.0); });
        benchImage(QStringLiteral("lut3d/17-16bit"), 3,
                   [&] { return lut.apply(src16, 1.0); });
        const QRect region(kW / 4, kH / 4, kW / 2, kH / 2);
        benchImage(QStringLiteral("mosaic/gauss-center-16bit"), 3, [&] {
            return mosaic::applyRegion(src16, region, mosaic::Style::GaussianBlur, 24);
        });
        // 片17 滑窗化灾难兜底:朴素 O(radius) 实现此场景 4.2s,滑窗后 236ms;
        // 上界 2000ms 仅拦复杂度回退,数值波动不红(本文件断言惯例)。
        QVERIFY2(m_rows.last().ms < 2000.0,
                 qPrintable(QStringLiteral("mosaic 高斯 %1ms:疑似滑窗退化为朴素 O(radius)")
                                .arg(m_rows.last().ms)));
    }

    // 片P4:缺口场景——HSL 八域最坏路径 + mosaic 全图 deep blur(滑窗收益
    // 上限:面积为中心场景 2×,strength 48 为 24 的 2×,滑窗 O(1)/px 应只随
    // 面积近线性、与半径无关)。
    void gapScenarios() {
        const QImage src8 = makeGradient(QImage::Format_ARGB32);
        const QImage src16 = makeGradient(QImage::Format_RGBA64);
        const auto worst = hsl8WorstParams();
        // 场景语义自检(小图 256²,一次性):八域输出必须区别于 2 域的
        // fullColorParams——参数搭错(漏填域)会让本场景静默退化为已有
        // full 场景的重复,数据表看似合理实则测错路径。
        const QImage probe = src8.copy(0, 0, 256, 256);
        QVERIFY2(color_adjust::apply(probe, worst) !=
                     color_adjust::apply(probe, fullColorParams()),
                 "hsl8-worst 参数与 2 域 full 输出一致:八域未真正全开,场景语义不成立");
        benchImage(QStringLiteral("color/hsl8-worst-8bit"), 3,
                   [&] { return color_adjust::apply(src8, worst); });
        benchImage(QStringLiteral("color/hsl8-worst-16bit"), 3,
                   [&] { return color_adjust::apply(src16, worst); });

        benchImage(QStringLiteral("mosaic/gauss-full-16bit-s48"), 3, [&] {
            return mosaic::applyRegion(src16, QRect(0, 0, kW, kH),
                                       mosaic::Style::GaussianBlur, 48);
        });
        // 灾难兜底(惯例同片17):中心场景(6.3MP)滑窗后 ~236ms,全图 2×
        // 面积应 ~2× 量级;上界只拦复杂度回退(朴素 O(radius) 在 s48 全图
        // 会是数十秒),数值波动不红。
        QVERIFY2(m_rows.last().ms < 2500.0,
                 qPrintable(QStringLiteral("mosaic 全图 %1ms:疑似滑窗退化")
                                .arg(m_rows.last().ms)));
    }

    void exportScenarios() {
        const QImage src16 = makeGradient(QImage::Format_RGBA64);
        const QImage src8 = makeGradient(QImage::Format_ARGB32);
        int seq = 0;
        benchImage(QStringLiteral("export/png16-write"), 3, [&] {
            const QString p = core::QuickSaver::save(
                src16, m_dir.path(), QStringLiteral("bench16_%1").arg(seq++),
                QStringLiteral("png"));
            // 失败会把 1×1 占位的耗时记成写盘成绩,基准不可信(Codex 复核)。
            if (p.isEmpty()) qFatal("export/png16 保存失败,基准中止");
            return QImage(1, 1, QImage::Format_ARGB32);   // 占位,时间为主
        });
        benchImage(QStringLiteral("export/png8-write"), 3, [&] {
            const QString p = core::QuickSaver::save(
                src8, m_dir.path(), QStringLiteral("bench8_%1").arg(seq++),
                QStringLiteral("png"));
            if (p.isEmpty()) qFatal("export/png8 保存失败,基准中止");
            return QImage(1, 1, QImage::Format_ARGB32);
        });
        // 片P2 噪声对照:PNG 编码(deflate)耗时强依赖内容熵,渐变行偏乐观;
        // 噪声行是真实照片负载的上界近似(自然图像熵介于两者之间)。
        const QImage noise16 = makeNoise(QImage::Format_RGBA64);
        const QImage noise8 = makeNoise(QImage::Format_ARGB32);
        benchImage(QStringLiteral("export/png16-write-noise"), 3, [&] {
            const QString p = core::QuickSaver::save(
                noise16, m_dir.path(), QStringLiteral("benchn16_%1").arg(seq++),
                QStringLiteral("png"));
            if (p.isEmpty()) qFatal("export/png16-noise 保存失败,基准中止");
            return QImage(1, 1, QImage::Format_ARGB32);
        });
        benchImage(QStringLiteral("export/png8-write-noise"), 3, [&] {
            const QString p = core::QuickSaver::save(
                noise8, m_dir.path(), QStringLiteral("benchn8_%1").arg(seq++),
                QStringLiteral("png"));
            if (p.isEmpty()) qFatal("export/png8-noise 保存失败,基准中止");
            return QImage(1, 1, QImage::Format_ARGB32);
        });
    }

    void leakSlope() {
        // 片P4 升级:开图→释放 ×300 分 6 段采样(registry 直开,无缓存)。
        // 原 ×30 版灵敏度 ~2MB/次(方法上界:30 次窗口内爬坡可贡献的量级,
        // 小泄漏与分配器爬坡不可分辨);300 次摊薄 + 分段后,爬坡集中在首
        // 段,尾段(后 100 次)斜率即泄漏近似:0.1MB/次泄漏在尾 100 次应
        // 累计 ~10MB 漂移,显著高于分段后的实测段噪声(2026-07-07 实测
        // 单段最大 +0.03MB)——灵敏度达 0.1MB/次级;更小泄漏仍不可分辨,
        // 结论措辞维持「无泄漏迹象(灵敏度内)」,非严格证明。
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("BenchLeak"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        for (int i = 0; i < 5; ++i) { openVia(ctx, m_png16); }   // 爬坡期
        constexpr int kSegments = 6, kPerSeg = 50;
        std::array<bench::MemSample, kSegments + 1> marks{};
        marks[0] = bench::sampleMemory();
        for (int s = 0; s < kSegments; ++s) {
            for (int i = 0; i < kPerSeg; ++i) { openVia(ctx, m_png16); }
            marks[size_t(s) + 1] = bench::sampleMemory();
        }
        bool supported = true;
        for (const auto& m : marks) supported = supported && m.supported;
        for (int s = 0; s < kSegments; ++s)
            qInfo("leak 段 %d(第 %d..%d 次):Priv %+.2f MB", s + 1,
                  s * kPerSeg + 1, (s + 1) * kPerSeg,
                  marks[size_t(s) + 1].privateMB - marks[size_t(s)].privateMB);
        const double total =
            (marks[kSegments].privateMB - marks[0].privateMB) / double(kSegments * kPerSeg);
        const double tail =
            (marks[kSegments].privateMB - marks[kSegments - 2].privateMB) / double(2 * kPerSeg);
        bench::Row r;
        r.name = QStringLiteral("leak/open-close-png16-x300-MB-per-iter");
        r.ms = 0.0;
        r.memSupported = supported;
        r.privDeltaMB = total;
        r.wsDeltaMB = (marks[kSegments].workingSetMB - marks[0].workingSetMB) /
                      double(kSegments * kPerSeg);
        m_rows << r;
        bench::Row rt;
        rt.name = QStringLiteral("leak/tail-100-slope-MB-per-iter");
        rt.ms = 0.0;
        rt.memSupported = supported;
        rt.privDeltaMB = tail;
        rt.wsDeltaMB = (marks[kSegments].workingSetMB - marks[kSegments - 2].workingSetMB) /
                       double(2 * kPerSeg);
        m_rows << rt;
        // 灾难兜底:尾段 0.5MB/次(=尾 100 次漂 50MB)必是真问题;本子项无
        // 甄别性红仪式(不注入人工泄漏),断言仅拦灾难。
        QVERIFY2(tail < 0.5, qPrintable(QString::number(tail)));
    }

    void cleanupTestCase() {
        const auto peak = bench::sampleMemory();
        qInfo(" ");
        qInfo("============== JanusPic perf/mem baseline (12.6MP) ==============");
        qInfo("%-36s %8s %8s %8s %10s %10s", "scene", "min", "med", "max",
              "wsDelta", "privDelta");
        for (const auto& r : m_rows) {
            if (r.memSupported)
                qInfo("%-36s %8.1f %8.1f %8.1f %9.1fM %9.1fM",
                      qPrintable(r.name), r.msMin, r.ms, r.msMax,
                      r.wsDeltaMB, r.privDeltaMB);
            else
                qInfo("%-36s %8.1f %8.1f %8.1f %10s %10s",
                      qPrintable(r.name), r.msMin, r.ms, r.msMax, "n/a", "n/a");
        }
        // 峰值为进程级全局值,串行多场景互相污染——仅整体参考,勿归因单场景。
        if (peak.supported)
            qInfo("peak working set (global, not per-scene): %.0f MB", peak.peakMB);
        qInfo("=================================================================");

        QFile csv(QDir::current().absoluteFilePath(QStringLiteral("janus-perf.csv")));
        if (csv.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream ts(&csv);
            ts << "scene,min_ms,median_ms,max_ms,ws_delta_mb,priv_delta_mb\n";
            for (const auto& r : m_rows) {
                ts << r.name << ',' << r.msMin << ',' << r.ms << ',' << r.msMax << ',';
                if (r.memSupported)
                    ts << r.wsDeltaMB << ',' << r.privDeltaMB << '\n';
                else
                    ts << "n/a,n/a\n";
            }
            if (peak.supported)
                ts << "peak_working_set_mb_global," << peak.peakMB << ",,,,\n";
            qInfo("CSV: %s", qPrintable(csv.fileName()));
        }
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    PerfBenchmarkTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "PerfBenchmarkTest.moc"
