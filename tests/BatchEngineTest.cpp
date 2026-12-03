// P20 批处理引擎单测：命名模板令牌、冲突三策略、流水线步骤（服务降级路径：
// 缩放退 Qt、裁剪/旋转纯几何、缺服务步骤跳过）、输出写盘（PNG/JPG + 跳过）。

#include "BatchEngine.h"

#include <QtTest>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>

#include <limits>

using namespace batch_engine;

namespace {

QImage sample(int w, int h) {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(QColor(90, 140, 60));
    return img;
}

class FakeMattingService final : public janus::plugin::IMattingService {
public:
    mutable int calls = 0;
    bool fail = false;
    QImage apply(const QImage& source, const Options& options,
                 const std::atomic_bool* cancel) const override {
        ++calls;
        if (fail || (cancel && cancel->load(std::memory_order_acquire))) return {};
        QImage out = source.convertToFormat(QImage::Format_ARGB32);
        out.setPixelColor(0, 0, QColor(1, 2, 3, 0));
        lastOptions = options;
        return out;
    }
    mutable Options lastOptions;
};

}  // namespace

class BatchEngineTest : public QObject {
    Q_OBJECT
private slots:
    // B9-T1:预设存进配置再读回,步骤参数与输出设置一个不丢;缺键取默认值。
    void presetRoundTripsThroughVariantMap() {
        PipelinePreset p;
        p.name = QStringLiteral("公众号配图");
        p.version = 2;
        p.updated = QDateTime(QDate(2026, 10, 18), QTime(9, 30));
        p.lastUsedCount = 36;
        Step crop; crop.type = StepType::CropRatio; crop.cropW = 1; crop.cropH = 1;
        Step wm; wm.type = StepType::Watermark; wm.wmText = QStringLiteral("© 沈知夏"); wm.enabled = false;
        p.steps = {crop, wm};
        p.output.format = QStringLiteral("webp");
        p.output.quality = 72;
        p.output.conflict = Conflict::Skip;
        p.output.nameTemplate = QStringLiteral("{name}_{preset}");
        p.output.dir = QStringLiteral("D:/ignored");
        const PipelinePreset back = presetFromMap(presetToMap(p));
        QCOMPARE(back.name, p.name);
        QCOMPARE(back.version, 2);
        QCOMPARE(back.updated, p.updated);
        QCOMPARE(back.lastUsedCount, 36);
        QCOMPARE(back.steps.size(), 2);
        QCOMPARE(back.steps[0].type, StepType::CropRatio);
        QCOMPARE(back.steps[0].cropW, 1.0);
        QCOMPARE(back.steps[1].wmText, QStringLiteral("© 沈知夏"));
        QVERIFY(!back.steps[1].enabled);
        QCOMPARE(back.output.format, QStringLiteral("webp"));
        QCOMPARE(back.output.quality, 72);
        QCOMPARE(back.output.conflict, Conflict::Skip);
        QCOMPARE(back.output.nameTemplate, QStringLiteral("{name}_{preset}"));
        QVERIFY(back.output.dir.isEmpty());   // 输出文件夹不进预设
        const Step bare = presetFromMap({{QStringLiteral("steps"),
                                          QVariantList{QVariantMap{{QStringLiteral("type"), int(StepType::Frame)}}}}}).steps.value(0);
        QCOMPARE(bare.type, StepType::Frame);
        QCOMPARE(bare.framePercent, Step{}.framePercent);
    }

    // B9-T1:缺了对应插件的步骤跑不了;缩放 / 裁剪 / EXIF 旋转不依赖插件。
    void unavailableStepsFollowMissingServices() {
        QVector<Step> steps(4);
        steps[0].type = StepType::Resize;
        steps[1].type = StepType::Watermark;
        steps[2].type = StepType::RemoveBackground;
        steps[3].type = StepType::RotateExif;
        QCOMPARE(unavailableSteps(steps, Services{}), (QList<int>{1, 2}));
    }

    // B9-T2:日志读回;恢复计划分出「继续 / 只重试失败 / 全部」,改过的源和被删的输出要重做。
    void recoveryPlanSortsInterruptedRun() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QDir dir(tmp.path());
        const auto touch = [&dir](const QString& name, const QByteArray& data) {
            QFile f(dir.absoluteFilePath(name));
            if (!f.open(QIODevice::WriteOnly)) qFatal("cannot write");
            f.write(data);
            return dir.absoluteFilePath(name);
        };
        const QString kept = touch(QStringLiteral("kept.png"), "a");
        const QString keptOut = touch(QStringLiteral("kept_web.jpg"), "o");
        const QString edited = touch(QStringLiteral("edited.png"), "b");
        const QString lostSrc = touch(QStringLiteral("lost.png"), "c");
        const QString failed = touch(QStringLiteral("failed.png"), "d");
        const QString pending = touch(QStringLiteral("pending.png"), "e");
        const auto item = [](const QString& path, JournalState state, const QString& output = {}) {
            const QFileInfo info(path);
            return JournalItem{path, info.size(), info.lastModified(), state, output};
        };
        RunJournal j;
        j.started = j.updated = QDateTime::currentDateTime();
        j.presetName = QStringLiteral("杭州出图");
        j.presetVersion = 3;
        j.output.dir = dir.absolutePath();
        j.items = {item(kept, JournalState::Done, keptOut), item(edited, JournalState::Done, keptOut),
                   item(lostSrc, JournalState::Done, dir.absoluteFilePath(QStringLiteral("gone.jpg"))),
                   item(failed, JournalState::Failed), item(pending, JournalState::Pending)};
        touch(QStringLiteral("edited.png"), "changed later");   // 中断后改过

        RunJournal back;
        QVERIFY(journalFromJson(journalToJson(j), &back));
        QCOMPARE(back.items.size(), 5);
        QCOMPARE(back.presetName, QStringLiteral("杭州出图"));
        QCOMPARE(back.output.dir, j.output.dir);
        QCOMPARE(back.items[0].modified, j.items[0].modified);

        const RecoveryPlan plan = planRecovery(back);
        QCOMPARE(plan.done, 3);
        QCOMPARE(plan.failed, 1);
        QCOMPARE(plan.pending, 1);
        QCOMPARE(plan.modified, QStringList{edited});
        QCOMPARE(plan.outputsMissing, QStringList{dir.absoluteFilePath(QStringLiteral("gone.jpg"))});
        QCOMPARE(plan.remaining, (QStringList{edited, lostSrc, pending}));
        QCOMPARE(plan.failedPaths, QStringList{failed});
        QCOMPARE(plan.all.size(), 5);
        QVERIFY(!journalFromJson("not json", &back));
    }

    void renderNameReplacesAllTokens() {
        const QString out = renderName(
            QStringLiteral("{name}_{seq}_{date}_{wxh}_{preset}"),
            QStringLiteral("harbour"), 7, QDate(2026, 7, 3), QSize(2048, 1365),
            QStringLiteral("web"));
        QCOMPARE(out, QStringLiteral("harbour_07_20260703_2048x1365_web"));
    }
    void renderNameEmptyTemplateFallsBackToName() {
        QCOMPARE(renderName(QString(), QStringLiteral("a"), 1,
                            QDate(2026, 1, 1), QSize(1, 1), QString()),
                 QStringLiteral("a"));
    }
    void rejectsPathTraversalTemplate() {
        // H3(审查发现):命名模板含 ..\ 或绝对路径不得写出输出目录之外
        // (Overwrite 更会覆盖外部文件)。越界即跳过、不落盘;正常模板照常写。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir root(tmp.path());
        QVERIFY(root.mkpath(QStringLiteral("out")));
        const QString outDir = root.absoluteFilePath(QStringLiteral("out"));

        OutputSpec spec;
        spec.dir = outDir;
        spec.format = QStringLiteral("png");
        spec.conflict = Conflict::Overwrite;   // 最危险策略:会覆盖外部同名文件

        bool skipped = false; QString note;

        // ① ..\ 逃逸到 out 的父目录(tmp 根)。
        spec.nameTemplate = QStringLiteral("../{name}");
        const QString r1 = writeOutput(sample(4, 4), QStringLiteral("a.png"),
                                       spec, 1, QString(), &skipped, &note);
        QVERIFY(r1.isEmpty());
        QVERIFY(skipped);
        QVERIFY(!QFile::exists(root.absoluteFilePath(QStringLiteral("a.png"))));

        // ② 绝对路径模板(指向输出根之外)。
        spec.nameTemplate = root.absoluteFilePath(QStringLiteral("evil"));
        skipped = false;
        const QString r2 = writeOutput(sample(4, 4), QStringLiteral("b.png"),
                                       spec, 1, QString(), &skipped, &note);
        QVERIFY(r2.isEmpty());
        QVERIFY(skipped);
        QVERIFY(!QFile::exists(root.absoluteFilePath(QStringLiteral("evil.png"))));

        // ③ 正常模板仍写在输出根内。
        spec.nameTemplate = QStringLiteral("{name}");
        skipped = false;
        const QString r3 = writeOutput(sample(4, 4), QStringLiteral("ok.png"),
                                       spec, 1, QString(), &skipped, &note);
        QVERIFY(!r3.isEmpty());
        QVERIFY(!skipped);
        QVERIFY(QFile::exists(r3));
        QCOMPARE(QFileInfo(r3).absoluteDir().absolutePath(),
                 QDir(outDir).absolutePath());
    }

    void conflictPolicies() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString existing = tmp.filePath(QStringLiteral("x.jpg"));
        { QFile f(existing); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
        // 覆盖：原路径原样返回。
        QCOMPARE(resolveConflict(existing, Conflict::Overwrite), existing);
        // 跳过：空串。
        QCOMPARE(resolveConflict(existing, Conflict::Skip), QString());
        // 自动改名：x_2.jpg。
        QCOMPARE(resolveConflict(existing, Conflict::AutoRename),
                 tmp.filePath(QStringLiteral("x_2.jpg")));
        // 不存在时三种策略都原样返回。
        const QString fresh = tmp.filePath(QStringLiteral("y.jpg"));
        QCOMPARE(resolveConflict(fresh, Conflict::Skip), fresh);
    }
    void resizeStepShrinksByLongEdgeWithoutService() {
        Step s; s.type = StepType::Resize; s.longEdge = 100; s.noUpscale = true;
        const QImage out = applyPipeline(sample(400, 200), {s}, Services{}, 0, {});
        QCOMPARE(out.size(), QSize(100, 50));
    }
    void resizeStepNoUpscaleKeepsSmallImage() {
        Step s; s.type = StepType::Resize; s.longEdge = 1000; s.noUpscale = true;
        const QImage out = applyPipeline(sample(400, 200), {s}, Services{}, 0, {});
        QCOMPARE(out.size(), QSize(400, 200));   // 不放大
    }
    void disabledStepIsSkipped() {
        Step s; s.type = StepType::Resize; s.longEdge = 100; s.enabled = false;
        const QImage out = applyPipeline(sample(400, 200), {s}, Services{}, 0, {});
        QCOMPARE(out.size(), QSize(400, 200));
    }
    void cropRatioCentersToTargetRatio() {
        Step s; s.type = StepType::CropRatio; s.cropW = 1; s.cropH = 1;
        const QImage out = applyPipeline(sample(400, 200), {s}, Services{}, 0, {});
        QCOMPARE(out.size(), QSize(200, 200));   // 太宽裁左右
        Step s2; s2.type = StepType::CropRatio; s2.cropW = 4; s2.cropH = 1;
        const QImage out2 = applyPipeline(sample(200, 400), {s2}, Services{}, 0, {});
        QCOMPARE(out2.size(), QSize(200, 50));   // 太高裁上下
    }
    void rotateExifOrientation6Rotates90() {
        Step s; s.type = StepType::RotateExif;
        const QImage out = applyPipeline(sample(400, 200), {s}, Services{}, 6, {});
        QCOMPARE(out.size(), QSize(200, 400));
        // orientation 1 不动。
        const QImage out1 = applyPipeline(sample(400, 200), {s}, Services{}, 1, {});
        QCOMPARE(out1.size(), QSize(400, 200));
    }
    void missingServiceStepsAreNoOp() {
        // 无 IFilterService/IWatermarkService/IFrameService/IAutoEnhanceService
        // 时对应步骤原样通过。
        QVector<Step> steps;
        Step f; f.type = StepType::Filter; f.presetName = QStringLiteral("黑白");
        Step w; w.type = StepType::Watermark;
        Step fr; fr.type = StepType::Frame;
        Step e; e.type = StepType::AutoEnhance;
        steps << f << w << fr << e;
        const QImage src = sample(64, 48);
        const QImage out = applyPipeline(src, steps, Services{}, 0, {});
        QCOMPARE(out.size(), src.size());
        QCOMPARE(out.pixelColor(32, 24), src.pixelColor(32, 24));
    }
    void removeBackgroundUsesSharedServiceAndSupportsCancellation() {
        FakeMattingService matting;
        Services services;
        services.matting = &matting;
        Step step;
        step.type = StepType::RemoveBackground;
        step.mattingTolerance = 51;
        step.mattingFeatherRadius = 4;
        const QImage out = applyPipeline(sample(12, 8), {step}, services, 0, {});
        QCOMPARE(matting.calls, 1);
        QCOMPARE(matting.lastOptions.colorTolerance, 51);
        QCOMPARE(matting.lastOptions.featherRadius, 4);
        QCOMPARE(out.pixelColor(0, 0).alpha(), 0);

        std::atomic_bool cancelled{true};
        QVERIFY(applyPipeline(sample(12, 8), {step}, services, 0, {},
                              &cancelled).isNull());
        QCOMPARE(matting.calls, 1);

        // A requested matting step is never an optional no-op: a missing or
        // failed service must fail the whole image instead of exporting the
        // untouched source and reporting success.
        services.matting = nullptr;
        QVERIFY(applyPipeline(sample(12, 8), {step}, services, 0, {}).isNull());
        services.matting = &matting;
        matting.fail = true;
        QVERIFY(applyPipeline(sample(12, 8), {step}, services, 0, {}).isNull());
        QCOMPARE(matting.calls, 2);
    }
    void stepSummariesMatchDesignPhrasing() {
        Step r; r.type = StepType::Resize;
        QCOMPARE(stepSummary(r), QStringLiteral("长边 2048 px · Lanczos · 不放大"));
        Step w; w.type = StepType::Watermark;
        QCOMPARE(stepSummary(w),
                 QStringLiteral("文字 © Studio Janus · 右下 · 不透明度 36%"));
        QCOMPARE(stepTitle(StepType::RotateExif), QStringLiteral("旋转 / 拉直"));
    }
    void writeOutputPngAndSkip() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        OutputSpec spec;
        spec.dir = tmp.path();
        spec.nameTemplate = QStringLiteral("{name}_web");
        spec.format = QStringLiteral("png");
        spec.conflict = Conflict::Skip;
        bool skipped = true;
        const QString written = writeOutput(
            sample(32, 20), QStringLiteral("D:/x/shot.jpg"), spec, 1,
            QString(), &skipped);
        QVERIFY(!skipped);
        QCOMPARE(written, QDir(tmp.path()).absoluteFilePath(
            QStringLiteral("shot_web.png")));
        QVERIFY(QFile::exists(written));
        QCOMPARE(QImage(written).size(), QSize(32, 20));
        // 第二次同名 + Skip → 跳过。
        const QString second = writeOutput(
            sample(32, 20), QStringLiteral("D:/x/shot.jpg"), spec, 2,
            QString(), &skipped);
        QVERIFY(skipped);
        QVERIFY(second.isEmpty());
    }
    void writeOutputRejectsTransparentJpeg() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage transparent = sample(32, 20);
        transparent.setPixelColor(0, 0, QColor(10, 20, 30, 0));
        OutputSpec spec;
        spec.dir = tmp.path();
        spec.nameTemplate = QStringLiteral("cutout");
        spec.format = QStringLiteral("jpg");
        spec.keepExif = false;  // exercise the direct QImageWriter branch
        bool skipped = true;
        QString note;
        const QString written = writeOutput(
            transparent, QStringLiteral("D:/x/shot.png"), spec, 1,
            QString(), &skipped, &note);
        QVERIFY(written.isEmpty());
        QVERIFY(!skipped);
        QVERIFY(note.contains(QStringLiteral("不支持透明背景")));
        QVERIFY(!QFile::exists(
            QDir(tmp.path()).absoluteFilePath(QStringLiteral("cutout.jpg"))));
    }
    void writeOutputJpegWithKeepExifFromPlainSource() {
        // 源无 EXIF：KeepShooting 退化为全擦除，仍应成功写盘。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString src = tmp.filePath(QStringLiteral("src.png"));
        QVERIFY(sample(24, 24).save(src, "PNG"));
        OutputSpec spec;
        spec.dir = tmp.path();
        spec.format = QStringLiteral("jpg");
        spec.keepExif = true;
        bool skipped = true;
        const QString written = writeOutput(sample(24, 24), src, spec, 1,
                                            QString(), &skipped);
        QVERIFY(!written.isEmpty());
        QVERIFY(QFile::exists(written));
    }
    void writabilityTable() {
        QVERIFY(outputFormatWritable(QStringLiteral("jpg")));
        QVERIFY(outputFormatWritable(QStringLiteral("png")));
        QVERIFY(!outputFormatWritable(QStringLiteral("bogus")));
    }
    void cropRatioRejectsNonFiniteValues() {
        // NaN/Inf 比例不得进入 qRound(UB);应原样返回。
        Step s; s.type = StepType::CropRatio;
        s.cropW = std::numeric_limits<double>::quiet_NaN();
        s.cropH = 1.0;
        QCOMPARE(applyPipeline(sample(40, 20), {s}, Services{}, 0, {}).size(),
                 QSize(40, 20));
        s.cropW = std::numeric_limits<double>::infinity();
        QCOMPARE(applyPipeline(sample(40, 20), {s}, Services{}, 0, {}).size(),
                 QSize(40, 20));
    }
    void rotateExifOutOfRangeIsNoOp() {
        Step s; s.type = StepType::RotateExif;
        QCOMPARE(applyPipeline(sample(40, 20), {s}, Services{}, 9, {}).size(),
                 QSize(40, 20));
        QCOMPARE(applyPipeline(sample(40, 20), {s}, Services{}, -1, {}).size(),
                 QSize(40, 20));
    }
    void overwritePolicyReplacesExistingFile() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        OutputSpec spec;
        spec.dir = tmp.path();
        spec.format = QStringLiteral("png");
        spec.conflict = Conflict::Overwrite;
        bool skipped = true;
        const QString first = writeOutput(sample(32, 20),
                                          QStringLiteral("D:/x/s.jpg"),
                                          spec, 1, QString(), &skipped);
        QVERIFY(!first.isEmpty());
        // 覆盖策略:同名第二次写不同尺寸,文件被真实替换。
        const QString second = writeOutput(sample(16, 10),
                                           QStringLiteral("D:/x/s.jpg"),
                                           spec, 2, QString(), &skipped);
        QCOMPARE(second, first);
        QCOMPARE(QImage(first).size(), QSize(16, 10));
    }
    void keepExifJpegHonorsQuality() {
        // SafeSaver 质量参数生效:高低质量文件体积应有显著差异。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage noisy(256, 256, QImage::Format_ARGB32);
        for (int y = 0; y < 256; ++y)
            for (int x = 0; x < 256; ++x)
                noisy.setPixelColor(x, y, QColor((x * 7 + y * 13) % 255,
                                                 (x * 3 + y * 29) % 255,
                                                 (x * 17 + y * 5) % 255));
        const QString src = tmp.filePath(QStringLiteral("noisy.png"));
        QVERIFY(noisy.save(src, "PNG"));
        OutputSpec hi; hi.dir = tmp.path(); hi.format = QStringLiteral("jpg");
        hi.keepExif = true; hi.quality = 95;
        hi.nameTemplate = QStringLiteral("hi");
        OutputSpec lo = hi; lo.quality = 15;
        lo.nameTemplate = QStringLiteral("lo");
        bool skipped = false;
        const QString hiPath = writeOutput(noisy, src, hi, 1, {}, &skipped);
        const QString loPath = writeOutput(noisy, src, lo, 2, {}, &skipped);
        QVERIFY(!hiPath.isEmpty());
        QVERIFY(!loPath.isEmpty());
        QVERIFY(QFileInfo(hiPath).size() > QFileInfo(loPath).size() * 2);
    }
    void keepExifPlainSourceReportsCleanNote() {
        // 无 EXIF 源:KeepShooting 退化为全擦除,note 按 SafeSaver 约定回传。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString src = tmp.filePath(QStringLiteral("src.png"));
        QVERIFY(sample(24, 24).save(src, "PNG"));
        OutputSpec spec; spec.dir = tmp.path();
        spec.format = QStringLiteral("jpg"); spec.keepExif = true;
        bool skipped = false;
        QString note;
        const QString written = writeOutput(sample(24, 24), src, spec, 1,
                                            QString(), &skipped, &note);
        QVERIFY(!written.isEmpty());
        QVERIFY2(note.contains(QStringLiteral("未保留拍摄参数")), qPrintable(note));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(BatchEngine, BatchEngineTest)
#include "BatchEngineTest.moc"
