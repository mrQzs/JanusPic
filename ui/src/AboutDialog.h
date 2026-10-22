#pragma once

#include "janus/plugin/ThemeTypes.h"

#include <QDialog>
#include <QString>

class QLabel;
class QPushButton;
class QToolButton;

namespace janus::ui {

class MetalBarDecor;

// 关于页数据(由主窗口填;测试可直接构造)。
struct AboutInfo {
    QString version;              // QCoreApplication::applicationVersion()
    QString platform;             // 如 "Windows x64"
    QString qtVersion;            // 运行时 qVersion()
    int     pluginsScanned = -1;  // < 0:隐藏插件行
    int     pluginsEnabled = 0;
    QString licenseDir;           // 含 LICENSE / LICENSING.md 的目录(发行包根目录)
};

// 关于页(设计稿 B1-04):品牌页对话框。金属标题栏(本主题品牌色 + 中性圆底徽标 +
// 关闭键)· 左侧品牌面板(金属版 Logo 208px + ONE VISION · TWO FACES)· 右侧字标
// 「JanusPic｜双映」、标语、诗句、版本 / 内核 / 插件 / 更新信息、许可入口。
// 无边框:标题栏拖动经 startSystemMove,外缘 1px hairline 代替系统边框。
class AboutDialog final : public QDialog {
    Q_OBJECT
public:
    AboutDialog(const AboutInfo& info, janus::plugin::ThemeMode mode,
                QWidget* parent = nullptr);

    janus::plugin::ThemeMode mode() const { return m_mode; }

signals:
    void checkUpdatesRequested();   // 「检查更新…」:主窗口关本页并打开设置「常规」

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QWidget* buildTitleBar();
    QWidget* buildBrandPanel();
    QWidget* buildContent(const AboutInfo& info);
    void     openTextFile(const QString& title, const QString& path, const QString& name);
    void     refreshBadge();

    janus::plugin::ThemeMode m_mode;
    QWidget*       m_titleBar = nullptr;
    MetalBarDecor* m_titleDecor = nullptr;
    QLabel*        m_badge = nullptr;
};

}  // namespace janus::ui
