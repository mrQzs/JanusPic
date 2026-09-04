#include <QCoreApplication>
#include "CullActions.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace janus::ui {

namespace {
// 消歧键大小写不敏:Windows/macOS 文件系统大小写不敏,仅大小写不同的目标名实为撞名,
// 否则执行时 QFile::copy/rename 会撞已存在文件而失败。对 Linux 偏保守(多让一个后缀),无损不会错。
QString normKey(const QString& p) { return QDir::cleanPath(p).toLower(); }
}  // namespace

QString uniqueDestPath(const QString& desiredPath, const PathExists& exists, QSet<QString>& taken) {
    auto isFree = [&](const QString& p) {
        return !taken.contains(normKey(p)) && !(exists && exists(p));
    };
    QString chosen = desiredPath;
    if (!isFree(chosen)) {
        const QFileInfo fi(desiredPath);
        const QString dir = fi.path();                // 保留「按给定形式」的目录段（不解析为绝对）
        const QString stem = fi.completeBaseName();
        const QString suffix = fi.suffix();
        for (int n = 2; ; ++n) {
            const QString name = suffix.isEmpty()
                ? QStringLiteral("%1 (%2)").arg(stem).arg(n)
                : QStringLiteral("%1 (%2).%3").arg(stem).arg(n).arg(suffix);
            chosen = dir.isEmpty() ? name : dir + QLatin1Char('/') + name;
            if (isFree(chosen)) break;
        }
    }
    taken.insert(normKey(chosen));
    return chosen;
}

BatchPlan planExportAdopted(const QStringList& candidates, const CullStore& cull,
                            const QString& destDir, const PathExists& exists) {
    BatchPlan plan;
    plan.action = BatchAction::ExportAdopted;
    QSet<QString> taken;
    for (const QString& src : candidates) {
        if (cull.record(src).verdict != Verdict::Adopt) continue;
        const QString base = QFileInfo(src).fileName();
        const QString desired = destDir.isEmpty() ? base : destDir + QLatin1Char('/') + base;
        plan.ops.push_back({src, uniqueDestPath(desired, exists, taken)});
    }
    return plan;
}

BatchPlan planMoveRejected(const QStringList& candidates, const CullStore& cull,
                           const QString& subfolder, const PathExists& exists) {
    BatchPlan plan;
    plan.action = BatchAction::MoveRejected;
    QSet<QString> taken;
    for (const QString& src : candidates) {
        if (cull.record(src).verdict != Verdict::Reject) continue;
        const QFileInfo fi(src);
        if (fi.dir().dirName().compare(subfolder, Qt::CaseInsensitive) == 0)
            continue;                                  // 已在子文件夹内 → 幂等跳过
        const QString destDir = fi.path() + QLatin1Char('/') + subfolder;
        const QString desired = destDir + QLatin1Char('/') + fi.fileName();
        plan.ops.push_back({src, uniqueDestPath(desired, exists, taken)});
    }
    return plan;
}

BatchResult executeBatch(const BatchPlan& plan) {
    BatchResult res;
    for (const FileOp& op : plan.ops) {
        const QString dstDir = QFileInfo(op.dst).path();
        if (!dstDir.isEmpty() && !QDir().mkpath(dstDir)) {
            ++res.failed;
            res.errors << qtTrId("无法创建目录:%1").arg(dstDir);
            continue;
        }
        const bool ok = (plan.action == BatchAction::ExportAdopted)
            ? QFile::copy(op.src, op.dst)
            : QFile::rename(op.src, op.dst);
        if (ok) {
            ++res.ok;
        } else {
            ++res.failed;
            res.errors << qtTrId("%1 → %2 失败").arg(op.src, op.dst);
        }
    }
    return res;
}

}  // namespace janus::ui
