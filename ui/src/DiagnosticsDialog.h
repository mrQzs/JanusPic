#pragma once

#include "BrandDialog.h"

#include <QStringList>

#include <functional>

class QFrame;
class QLabel;
class QTreeWidget;

namespace janus::ui {

// 设计稿 B11-T1「版本与打开路径诊断」里左上角的信息卡。
struct DiagnosticsInfo {
    QString version;
    QString build;         // Qt 版本 · 架构 · 编译器
    QString exePath;       // 本进程 exe(本地分隔符)
    QString installType;
    QString plugins;       // 空 = 不列这一行
};

// 收集当前进程的信息卡内容(插件数由调用方给;scanned < 0 不列)。
DiagnosticsInfo collectDiagnosticsInfo(int pluginsScanned, int pluginsEnabled);

// 只读诊断:信息卡 + 各扩展名的关联 / 默认应用 / 注册的程序路径。注册路径指向
// 别处(旧安装位置、已删除的程序)时多一张警告卡,可修复为当前路径或移除残留。
// 修复走调用方给的注册函数(与设置页「文件关联」同一条),这里不直接写注册表。
class DiagnosticsDialog final : public BrandDialog {
    Q_OBJECT
public:
    using Reregister = std::function<bool(const QStringList& exts, const QString& exePath)>;

    DiagnosticsDialog(const DiagnosticsInfo& info, Reregister reregister,
                      janus::plugin::ThemeMode mode, QWidget* parent = nullptr,
                      const QString& softwareRoot = QStringLiteral("HKEY_CURRENT_USER\\Software"));

    QString reportText() const;   // 「复制诊断信息」的纯文本

private:
    QWidget* buildInfoCard();
    QFrame* buildStaleCard();
    void reload();
    void repair();
    void removeStale();
    bool registeredPathIsStale() const;

    DiagnosticsInfo m_info;
    Reregister m_reregister;
    QString m_root;
    QString m_registeredExe;      // ProgId 打开命令里的 exe;未注册为空
    QStringList m_registered;     // 已关联的扩展名
    QTreeWidget* m_table = nullptr;
    QFrame* m_staleCard = nullptr;
    QLabel* m_staleTitle = nullptr;
    QLabel* m_staleBody = nullptr;
    QLabel* m_stalePath = nullptr;
};

}  // namespace janus::ui
