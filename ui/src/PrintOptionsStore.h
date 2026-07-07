#pragma once

#include "PrintPreviewDialog.h"   // PrintPreviewDialog::Options

#include <QString>

namespace janus::base { class IConfigStore; }

namespace janus::ui {

// F06 片1：打印选项 ↔ 配置存储的往返序列化（记住上次打印设置）。
// prefix 决定命名空间：默认 "print/last/" 存上次值；片2 复用同函数以
// "print/default/" 存设置页默认值。读取时缺键、类型错误或越界一律回退到
// fallback 对应字段，保证工作台构造时始终拿到一套合法选项。

PrintPreviewDialog::Options loadPrintOptions(
    const janus::base::IConfigStore& cfg,
    const QString& prefix = QStringLiteral("print/last/"),
    const PrintPreviewDialog::Options& fallback = PrintPreviewDialog::Options{});

void savePrintOptions(
    janus::base::IConfigStore& cfg,
    const PrintPreviewDialog::Options& opt,
    const QString& prefix = QStringLiteral("print/last/"));

}  // namespace janus::ui
