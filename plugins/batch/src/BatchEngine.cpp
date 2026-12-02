#include <QCoreApplication>
#include "BatchEngine.h"
#include "janus/core/ImageExportSafety.h"
#include "janus/core/SafeSaver.h"
#include <QColorSpace>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QJsonDocument>
#include <QImageWriter>
#include <QSaveFile>
#include <QTransform>
#include <algorithm>
#include <cmath>

namespace batch_engine {

namespace {

QSize longEdgeTarget(const QSize& src, int longEdge) {
    if (src.isEmpty() || longEdge < 1) return src;
    if (src.width() >= src.height()) {
        return QSize(longEdge,
                     std::max(1, qRound(double(longEdge) * src.height() / src.width())));
    }
    return QSize(std::max(1, qRound(double(longEdge) * src.width() / src.height())),
                 longEdge);
}

QImage applyResize(const QImage& src, const Step& step, const Services& svc) {
    const int curLong = std::max(src.width(), src.height());
    if (step.noUpscale && curLong <= step.longEdge) return src;   // 不放大
    const QSize target = longEdgeTarget(src.size(), step.longEdge);
    if (svc.resize) {
        return svc.resize->resize(src, target,
                                  janus::plugin::IResizeService::Algorithm::Lanczos);
    }
    // 服务缺席：Qt 平滑缩放降级。
    return src.scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QImage applyCropRatio(const QImage& src, const Step& step) {
    // NaN/Inf 比例会绕过 <=0 判定并把 UB 带进 qRound（Codex review 高级项）。
    if (src.isNull() || !std::isfinite(step.cropW) || !std::isfinite(step.cropH)
        || step.cropW <= 0.0 || step.cropH <= 0.0) {
        return src;
    }
    const double targetRatio = step.cropW / step.cropH;
    if (!std::isfinite(targetRatio) || targetRatio <= 0.0) return src;
    const double srcRatio = double(src.width()) / double(src.height());
    QRect r;
    if (srcRatio > targetRatio) {   // 太宽：裁左右
        const int w = std::clamp(qRound(src.height() * targetRatio), 1, src.width());
        r = QRect((src.width() - w) / 2, 0, w, src.height());
    } else {                        // 太高：裁上下
        const int h = std::clamp(qRound(src.width() / targetRatio), 1, src.height());
        r = QRect(0, (src.height() - h) / 2, src.width(), h);
    }
    return src.copy(r);
}

QImage applyWatermarkStep(const QImage& src, const Step& step, const Services& svc) {
    if (!svc.watermark || step.wmText.isEmpty()) return src;
    janus::plugin::IWatermarkService::TextSpec text;
    text.text = step.wmText;
    QFont f;
    // 字号按图像短边比例（设计"大小"为相对语义），下限 10pt。
    f.setPointSize(std::max(10, std::min(src.width(), src.height()) / 24));
    text.font = f;
    text.color = Qt::white;
    text.shadow = true;
    janus::plugin::IWatermarkService::Placement place;
    place.anchor = janus::plugin::IWatermarkService::Anchor::BottomRight;
    place.opacity = step.wmOpacity;
    const int margin = std::max(8, std::min(src.width(), src.height()) / 40);
    place.offset = QPoint(-margin, -margin);
    return svc.watermark->applyTextWatermark(src, text, place);
}

QImage applyFrameStep(const QImage& src, const Step& step, const Services& svc,
                      const QString& exifCaption) {
    if (!svc.frame) return src;
    janus::plugin::IFrameService::Spec spec;
    const int border = std::max(
        1, qRound(std::min(src.width(), src.height()) * step.framePercent));
    spec.left = spec.top = spec.right = border;
    spec.bottom = border;
    spec.fill = janus::plugin::IFrameService::Fill::Solid;
    spec.color = Qt::white;
    if (step.frameExifCaption && !exifCaption.isEmpty()) {
        spec.caption = exifCaption;
        spec.bottom = border * 3;   // 铭牌需要更厚的底边
    }
    return svc.frame->applyFrame(src, spec);
}

QImage applyRotateExif(const QImage& src, int orientation) {
    // EXIF Orientation 1..8 → 显示朝向校正（与看图内核一致的标准映射）。
    QTransform t;
    switch (orientation) {
    case 2: return src.flipped(Qt::Horizontal);
    case 3: t.rotate(180); break;
    case 4: return src.flipped(Qt::Vertical);
    case 5: t.rotate(90);  return src.transformed(t).flipped(Qt::Horizontal);
    case 6: t.rotate(90);  break;
    case 7: t.rotate(-90); return src.transformed(t).flipped(Qt::Horizontal);
    case 8: t.rotate(-90); break;
    default: return src;
    }
    return src.transformed(t);
}

QByteArray writerFormatFor(const QString& fmt) {
    if (fmt == QLatin1String("jpg"))  return QByteArrayLiteral("jpg");
    if (fmt == QLatin1String("png"))  return QByteArrayLiteral("png");
    if (fmt == QLatin1String("webp")) return QByteArrayLiteral("webp");
    if (fmt == QLatin1String("avif")) return QByteArrayLiteral("avif");
    return {};
}

}  // namespace

namespace {

QVariantMap stepToMap(const Step& s) {
    return {{QStringLiteral("type"), int(s.type)},
            {QStringLiteral("enabled"), s.enabled},
            {QStringLiteral("longEdge"), s.longEdge},
            {QStringLiteral("noUpscale"), s.noUpscale},
            {QStringLiteral("presetName"), s.presetName},
            {QStringLiteral("strength"), s.strength},
            {QStringLiteral("wmText"), s.wmText},
            {QStringLiteral("wmOpacity"), s.wmOpacity},
            {QStringLiteral("cropW"), s.cropW},
            {QStringLiteral("cropH"), s.cropH},
            {QStringLiteral("framePercent"), s.framePercent},
            {QStringLiteral("frameExifCaption"), s.frameExifCaption},
            {QStringLiteral("mattingTolerance"), s.mattingTolerance},
            {QStringLiteral("mattingFeatherRadius"), s.mattingFeatherRadius},
            {QStringLiteral("mattingDecontaminateEdges"), s.mattingDecontaminateEdges}};
}

// 缺键取 Step 的默认值:旧版本存的预设少字段也能载入。
Step stepFromMap(const QVariantMap& m) {
    Step s;
    const int type = m.value(QStringLiteral("type"), int(s.type)).toInt();
    if (type >= int(StepType::Resize) && type <= int(StepType::Filter)) s.type = StepType(type);
    s.enabled = m.value(QStringLiteral("enabled"), s.enabled).toBool();
    s.longEdge = m.value(QStringLiteral("longEdge"), s.longEdge).toInt();
    s.noUpscale = m.value(QStringLiteral("noUpscale"), s.noUpscale).toBool();
    s.presetName = m.value(QStringLiteral("presetName"), s.presetName).toString();
    s.strength = m.value(QStringLiteral("strength"), s.strength).toDouble();
    s.wmText = m.value(QStringLiteral("wmText"), s.wmText).toString();
    s.wmOpacity = m.value(QStringLiteral("wmOpacity"), s.wmOpacity).toDouble();
    s.cropW = m.value(QStringLiteral("cropW"), s.cropW).toDouble();
    s.cropH = m.value(QStringLiteral("cropH"), s.cropH).toDouble();
    s.framePercent = m.value(QStringLiteral("framePercent"), s.framePercent).toDouble();
    s.frameExifCaption = m.value(QStringLiteral("frameExifCaption"), s.frameExifCaption).toBool();
    s.mattingTolerance = m.value(QStringLiteral("mattingTolerance"), s.mattingTolerance).toInt();
    s.mattingFeatherRadius = m.value(QStringLiteral("mattingFeatherRadius"), s.mattingFeatherRadius).toInt();
    s.mattingDecontaminateEdges =
        m.value(QStringLiteral("mattingDecontaminateEdges"), s.mattingDecontaminateEdges).toBool();
    return s;
}

}  // namespace

QVariantMap presetToMap(const PipelinePreset& preset) {
    QVariantList steps;
    for (const Step& s : preset.steps) steps << stepToMap(s);
    const OutputSpec& o = preset.output;
    return {{QStringLiteral("name"), preset.name},
            {QStringLiteral("version"), preset.version},
            {QStringLiteral("updated"), preset.updated},
            {QStringLiteral("lastUsedCount"), preset.lastUsedCount},
            {QStringLiteral("steps"), steps},
            {QStringLiteral("nameTemplate"), o.nameTemplate},
            {QStringLiteral("format"), o.format},
            {QStringLiteral("quality"), o.quality},
            {QStringLiteral("conflict"), int(o.conflict)},
            {QStringLiteral("keepExif"), o.keepExif},
            {QStringLiteral("toSrgb"), o.toSrgb},
            {QStringLiteral("openWhenDone"), o.openWhenDone}};
}

PipelinePreset presetFromMap(const QVariantMap& map) {
    PipelinePreset p;
    p.name = map.value(QStringLiteral("name")).toString();
    p.version = std::max(1, map.value(QStringLiteral("version"), 1).toInt());
    p.updated = map.value(QStringLiteral("updated")).toDateTime();
    p.lastUsedCount = map.value(QStringLiteral("lastUsedCount")).toInt();
    for (const QVariant& v : map.value(QStringLiteral("steps")).toList()) p.steps << stepFromMap(v.toMap());
    OutputSpec& o = p.output;
    o.nameTemplate = map.value(QStringLiteral("nameTemplate"), o.nameTemplate).toString();
    o.format = map.value(QStringLiteral("format"), o.format).toString();
    o.quality = map.value(QStringLiteral("quality"), o.quality).toInt();
    const int conflict = map.value(QStringLiteral("conflict"), int(o.conflict)).toInt();
    if (conflict >= int(Conflict::Overwrite) && conflict <= int(Conflict::AutoRename)) o.conflict = Conflict(conflict);
    o.keepExif = map.value(QStringLiteral("keepExif"), o.keepExif).toBool();
    o.toSrgb = map.value(QStringLiteral("toSrgb"), o.toSrgb).toBool();
    o.openWhenDone = map.value(QStringLiteral("openWhenDone"), o.openWhenDone).toBool();
    return p;
}

QList<int> unavailableSteps(const QVector<Step>& steps, const Services& svc) {
    QList<int> out;
    for (int i = 0; i < steps.size(); ++i) {
        bool available = true;
        switch (steps[i].type) {
        case StepType::Resize:
        case StepType::CropRatio:
        case StepType::RotateExif:       break;
        case StepType::ColorPreset:
        case StepType::Filter:           available = svc.filter != nullptr; break;
        case StepType::Watermark:        available = svc.watermark != nullptr; break;
        case StepType::Frame:            available = svc.frame != nullptr; break;
        case StepType::AutoEnhance:      available = svc.enhance != nullptr; break;
        case StepType::RemoveBackground: available = svc.matting != nullptr; break;
        }
        if (!available) out << i;
    }
    return out;
}

QByteArray journalToJson(const RunJournal& journal) {
    PipelinePreset asPreset;   // 步骤与输出设置复用预设的序列化
    asPreset.steps = journal.steps;
    asPreset.output = journal.output;
    QVariantMap map = presetToMap(asPreset);
    map.insert(QStringLiteral("started"), journal.started.toString(Qt::ISODateWithMs));
    map.insert(QStringLiteral("updated"), journal.updated.toString(Qt::ISODateWithMs));
    map.insert(QStringLiteral("name"), journal.presetName);
    map.insert(QStringLiteral("version"), journal.presetVersion);
    map.insert(QStringLiteral("dir"), journal.output.dir);
    map.insert(QStringLiteral("keepSubdirs"), journal.keepSubdirs);
    QVariantList items;
    for (const JournalItem& it : journal.items)
        items << QVariantMap{{QStringLiteral("path"), it.path},
                             {QStringLiteral("size"), it.size},
                             {QStringLiteral("modified"), it.modified.toString(Qt::ISODateWithMs)},
                             {QStringLiteral("state"), int(it.state)},
                             {QStringLiteral("output"), it.output}};
    map.insert(QStringLiteral("items"), items);
    return QJsonDocument::fromVariant(map).toJson(QJsonDocument::Compact);
}

bool journalFromJson(const QByteArray& json, RunJournal* out) {
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isObject() || !out) return false;
    const QVariantMap map = doc.toVariant().toMap();
    const PipelinePreset asPreset = presetFromMap(map);
    RunJournal j;
    j.steps = asPreset.steps;
    j.output = asPreset.output;
    j.output.dir = map.value(QStringLiteral("dir")).toString();
    j.started = QDateTime::fromString(map.value(QStringLiteral("started")).toString(), Qt::ISODateWithMs);
    j.updated = QDateTime::fromString(map.value(QStringLiteral("updated")).toString(), Qt::ISODateWithMs);
    j.presetName = map.value(QStringLiteral("name")).toString();
    j.presetVersion = map.value(QStringLiteral("version")).toInt();
    j.keepSubdirs = map.value(QStringLiteral("keepSubdirs")).toBool();
    for (const QVariant& v : map.value(QStringLiteral("items")).toList()) {
        const QVariantMap m = v.toMap();
        JournalItem it;
        it.path = m.value(QStringLiteral("path")).toString();
        it.size = m.value(QStringLiteral("size"), -1).toLongLong();
        it.modified = QDateTime::fromString(m.value(QStringLiteral("modified")).toString(), Qt::ISODateWithMs);
        const int state = m.value(QStringLiteral("state")).toInt();
        it.state = state >= 0 && state <= int(JournalState::Failed) ? JournalState(state) : JournalState::Pending;
        it.output = m.value(QStringLiteral("output")).toString();
        if (!it.path.isEmpty()) j.items << it;
    }
    if (j.items.isEmpty()) return false;
    *out = j;
    return true;
}

RecoveryPlan planRecovery(const RunJournal& journal) {
    RecoveryPlan plan;
    for (const JournalItem& it : journal.items) {
        plan.all << it.path;
        switch (it.state) {
        case JournalState::Pending:
            ++plan.pending;
            plan.remaining << it.path;
            break;
        case JournalState::Skipped: ++plan.skipped; break;
        case JournalState::Failed:
            ++plan.failed;
            plan.failedPaths << it.path;
            break;
        case JournalState::Done: {
            ++plan.done;
            const QFileInfo source(it.path);
            if (source.exists() && (source.size() != it.size || source.lastModified() != it.modified)) {
                plan.modified << it.path;
                plan.remaining << it.path;
            } else if (!it.output.isEmpty() && !QFileInfo::exists(it.output)) {
                plan.outputsMissing << it.output;
                plan.remaining << it.path;
            }
            break;
        }
        }
    }
    return plan;
}

QString stepTitle(StepType type) {
    switch (type) {
    case StepType::Resize:      return qtTrId("调整尺寸");
    case StepType::ColorPreset: return qtTrId("调色预设");
    case StepType::Watermark:   return qtTrId("添加水印");
    case StepType::CropRatio:   return qtTrId("裁剪比例");
    case StepType::Frame:       return qtTrId("添加边框");
    case StepType::AutoEnhance: return qtTrId("自动增强");
    case StepType::RemoveBackground: return qtTrId("抠图 / 移除背景");
    case StepType::RotateExif:  return qtTrId("旋转 / 拉直");
    case StepType::Filter:      return qtTrId("套用滤镜");
    }
    return {};
}

QString stepSummary(const Step& step) {
    switch (step.type) {
    case StepType::Resize:
        return qtTrId("长边 %1 px · Lanczos%2")
            .arg(step.longEdge)
            .arg(step.noUpscale ? qtTrId(" · 不放大") : QString());
    case StepType::ColorPreset:
        return qtTrId("应用预设 %1 · 强度 %2%")
            .arg(step.presetName)
            .arg(qRound(step.strength * 100));
    case StepType::Watermark:
        return qtTrId("文字 %1 · 右下 · 不透明度 %2%")
            .arg(step.wmText)
            .arg(qRound(step.wmOpacity * 100));
    case StepType::CropRatio:
        return qtTrId("统一裁切到 %1 : %2 · 居中")
            .arg(step.cropW).arg(step.cropH);
    case StepType::Frame:
        return qtTrId("白色 %1% 描边%2")
            .arg(qRound(step.framePercent * 100))
            .arg(step.frameExifCaption ? qtTrId(" + EXIF 铭牌") : QString());
    case StepType::AutoEnhance:
        return qtTrId("一键对比度 / 白平衡（灰世界）");
    case StepType::RemoveBackground:
        return qtTrId("自动边缘取样 · 透明背景 · 容差 %1 · 羽化 %2 px")
            .arg(step.mattingTolerance)
            .arg(step.mattingFeatherRadius);
    case StepType::RotateExif:
        return qtTrId("按 EXIF 方向自动校正");
    case StepType::Filter:
        return qtTrId("滤镜 %1 · 强度 %2%")
            .arg(step.presetName)
            .arg(qRound(step.strength * 100));
    }
    return {};
}

QImage applyPipeline(const QImage& src, const QVector<Step>& steps,
                     const Services& svc, int exifOrientation,
                     const QString& exifCaption,
                     const std::atomic_bool* cancel) {
    if (src.isNull()) return {};
    QImage img = src;
    for (const Step& step : steps) {
        if (cancel && cancel->load(std::memory_order_acquire)) return {};
        if (!step.enabled) continue;   // 开关临时停用
        switch (step.type) {
        case StepType::Resize:
            img = applyResize(img, step, svc);
            break;
        case StepType::ColorPreset:
        case StepType::Filter:
            if (svc.filter && !step.presetName.isEmpty())
                img = svc.filter->applyBuiltin(img, step.presetName, step.strength);
            break;
        case StepType::Watermark:
            img = applyWatermarkStep(img, step, svc);
            break;
        case StepType::CropRatio:
            img = applyCropRatio(img, step);
            break;
        case StepType::Frame:
            img = applyFrameStep(img, step, svc, exifCaption);
            break;
        case StepType::AutoEnhance:
            if (svc.enhance) {
                const QImage out = svc.enhance->enhance(
                    img, janus::plugin::IAutoEnhanceService::Strategy::GrayWorld);
                if (!out.isNull()) img = out;
            }
            break;
        case StepType::RemoveBackground:
            // Unlike cosmetic optional steps, silently skipping background
            // removal would write an apparently successful but unprocessed
            // image. Missing service and every null service result are hard
            // pipeline failures; cancellation is represented by the same null
            // result and is classified by the caller's cancel flag.
            if (!svc.matting) return {};
            {
                janus::plugin::IMattingService::Options options;
                options.sampleMode =
                    janus::plugin::IMattingService::SampleMode::Boundary;
                options.colorTolerance = step.mattingTolerance;
                options.featherRadius = step.mattingFeatherRadius;
                options.decontaminateEdges = step.mattingDecontaminateEdges;
                options.outputMode =
                    janus::plugin::IMattingService::OutputMode::Transparent;
                const QImage out = svc.matting->apply(img, options, cancel);
                if (out.isNull()) return {};
                img = out;
            }
            break;
        case StepType::RotateExif:
            img = applyRotateExif(img, exifOrientation);
            break;
        }
        if (img.isNull()) return {};
    }
    return img;
}

QString renderName(const QString& tmpl, const QString& baseName, int seq,
                   const QDate& date, const QSize& size,
                   const QString& presetName) {
    QString out = tmpl.isEmpty() ? QStringLiteral("{name}") : tmpl;
    out.replace(QStringLiteral("{name}"), baseName);
    out.replace(QStringLiteral("{seq}"),
                QStringLiteral("%1").arg(seq, 2, 10, QLatin1Char('0')));
    out.replace(QStringLiteral("{date}"), date.toString(QStringLiteral("yyyyMMdd")));
    out.replace(QStringLiteral("{wxh}"),
                QStringLiteral("%1x%2").arg(size.width()).arg(size.height()));
    out.replace(QStringLiteral("{preset}"), presetName);
    return out;
}

QString resolveConflict(const QString& path, Conflict policy) {
    if (!QFile::exists(path)) return path;
    switch (policy) {
    case Conflict::Overwrite: return path;
    case Conflict::Skip:      return {};
    case Conflict::AutoRename: {
        const QFileInfo fi(path);
        for (int i = 2; i < 10000; ++i) {
            const QString candidate = fi.dir().absoluteFilePath(
                QStringLiteral("%1_%2.%3")
                    .arg(fi.completeBaseName()).arg(i).arg(fi.suffix()));
            if (!QFile::exists(candidate)) return candidate;
        }
        return {};
    }
    }
    return path;
}

bool outputFormatWritable(const QString& format) {
    const QByteArray wf = writerFormatFor(format);
    if (wf.isEmpty()) return false;
    return QImageWriter::supportedImageFormats().contains(wf);
}

// H3(审查发现):判 target 是否落在 root 目录内。命名模板是用户自由输入,
// ..\ 或绝对路径经 absoluteFilePath 会逃出输出目录、Overwrite 更会覆盖外部
// 文件。engine 受控的 keepSubdirs 子路径天然在根内。
// Codex 复核:①对已存在的 root 与目标父目录取 canonicalPath 解析符号链接/
// junction(root/link->outside 的纯文本前缀判会被绕过,QSaveFile 顺链接写到
// 外部);不存在则退回 cleanPath(尚不存在=无链接可绕)。②root 恰为盘符/
// 文件系统根(D:/、/)时 canonical 已带尾分隔符,边界不再额外补 '/',否则拼出
// D:// 会误拒一切合法目标。
static bool pathWithinDir(const QString& target, const QString& root) {
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    const QDir rootDir(root);
    QString r = rootDir.canonicalPath();
    if (r.isEmpty()) r = QDir::cleanPath(rootDir.absolutePath());
    const QFileInfo ti(target);
    QString parent = ti.absoluteDir().canonicalPath();
    if (parent.isEmpty()) parent = QDir::cleanPath(ti.absoluteDir().absolutePath());
    const QString t =
        QDir::cleanPath(parent + QLatin1Char('/') + ti.fileName());
    const QString boundary =
        r.endsWith(QLatin1Char('/')) ? r : r + QLatin1Char('/');
    return t.startsWith(boundary, cs);
}

QString writeOutput(const QImage& img, const QString& sourcePath,
                    const OutputSpec& spec, int seq, const QString& presetName,
                    bool* skipped, QString* note) {
    if (skipped) *skipped = false;
    if (note) note->clear();
    if (img.isNull() || !outputFormatWritable(spec.format)) return {};
    if (!janus::core::canExportWithoutDroppingAlpha(img, spec.format)) {
        if (note)
            *note = qtTrId("目标格式不支持透明背景 · 请改用 PNG/WebP/AVIF");
        return {};
    }

    QImage out = img;
    if (spec.toSrgb) {
        if (out.colorSpace().isValid())
            out = out.convertedToColorSpace(QColorSpace(QColorSpace::SRgb));
        else
            out.setColorSpace(QColorSpace(QColorSpace::SRgb));
    }

    const QString base = renderName(spec.nameTemplate,
                                    QFileInfo(sourcePath).completeBaseName(),
                                    seq, QDate::currentDate(), out.size(),
                                    presetName);
    const QString wanted = QDir(spec.dir).absoluteFilePath(
        base + QLatin1Char('.') + spec.format);
    // H3:落地路径规范化后须仍在输出根内,否则拒写(命名模板 ..\/绝对路径逃逸)。
    if (!pathWithinDir(wanted, spec.dir)) {
        if (skipped) *skipped = true;
        if (note) *note = qtTrId("命名模板越出输出目录,已跳过");
        return {};
    }
    const QString target = resolveConflict(wanted, spec.conflict);
    if (target.isEmpty()) {
        if (skipped) *skipped = true;   // 冲突策略=跳过
        return {};
    }

    // JPG + 保留 EXIF：SafeSaver 拍摄参数白名单回填（天然不含 GPS/序列号）。
    if (spec.format == QLatin1String("jpg") && spec.keepExif) {
        // 质量滑杆经 quality 参数生效；真实结果回传 note（SafeSaver 约定：
        // KeepShooting 可能退化为全擦除，须按真实结果提示）。
        using janus::core::SafeSaver;
        const auto result = SafeSaver::save(out, sourcePath, target,
                                            SafeSaver::Strategy::KeepShooting,
                                            spec.quality);
        if (result == SafeSaver::Result::Failed) return {};
        // SavedClean 的退化原因不止"源无 EXIF"(还有无 libexif/序列化失败),
        // 按 SafeSaver 约定用通用表述。
        if (note && result == SafeSaver::Result::SavedClean)
            *note = qtTrId("未保留拍摄参数 · 隐私元数据已清除");
        return target;
    }

    // 其余导出同样经 SafeSaver(EraseAll) 原子写盘，避免 QImage::text() 中的隐式文本/XMP 元数据泄漏。
    using janus::core::SafeSaver;
    const int q = (spec.format == QLatin1String("png")) ? -1 : std::clamp(spec.quality, 1, 100);
    if (SafeSaver::save(out, sourcePath, target, SafeSaver::Strategy::EraseAll, q)
        == SafeSaver::Result::Failed) {
        return {};
    }
    return target;
}

}  // namespace batch_engine
