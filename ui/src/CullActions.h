#pragma once

#include "CullStore.h"

#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace janus::ui {

// 对比选片 · 批量操作:把裁决落地为真实文件归类。
//   导出采用 = 复制 Adopt 候选到所选目录(非破坏)
//   移走淘汰 = 移动 Reject 候选到源目录下 _rejected 子文件夹(可逆)
// 分层:纯 planner(无 I/O,磁盘存在性以谓词注入)+ 薄 executor(真实 FS)。

enum class BatchAction { ExportAdopted, MoveRejected };

struct FileOp { QString src; QString dst; };               // dst 已消歧
struct BatchPlan { BatchAction action = BatchAction::ExportAdopted; QVector<FileOp> ops; };
struct BatchResult { int ok = 0; int failed = 0; QStringList errors; };

using PathExists = std::function<bool(const QString&)>;    // 注入磁盘存在性

// 免冲突命名:desired 若被占(exists 真 或 已在 taken),则 "stem (2).ext"、"stem (3).ext"…
// 命中即写入 taken(防同名源互撞);taken 键以 cleanPath 规整。
QString uniqueDestPath(const QString& desiredPath, const PathExists& exists, QSet<QString>& taken);

// Adopt 候选 → destDir/<basename>,消歧。
BatchPlan planExportAdopted(const QStringList& candidates, const CullStore& cull,
                            const QString& destDir, const PathExists& exists);

// Reject 候选 → <srcDir>/<subfolder>/<basename>,消歧;跳过本身已在 subfolder 内的候选(幂等)。
BatchPlan planMoveRejected(const QStringList& candidates, const CullStore& cull,
                           const QString& subfolder, const PathExists& exists);

// 执行:复制 / 移动,逐 op mkpath 目标目录;计 ok/failed。
BatchResult executeBatch(const BatchPlan& plan);

}  // namespace janus::ui
