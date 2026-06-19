#pragma once

#include <QDialog>
#include <QString>

class QButtonGroup;
class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QRadioButton;
class QSlider;
class QSpinBox;
class QStackedWidget;

namespace janus::core { class ICoreContext; }

namespace janus::ui {

// 偏好对话框:左导航 + 分页,即时生效。仅 MainWindow 使用(内部类,非导出)。
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);

    // 看图窗视图态初值由 MainWindow 在 exec() 前注入(对话框不直接持有这些键)。
    void setViewerState(int thumbnailSize, bool hudDefault, bool thumbStripVisible);

    int  pageCountForTest() const;            // 导航/分页项数(测试可见)
    bool hasKeysPageForTest() const;          // 快捷键区是否出现

signals:
    void thumbnailSizeChanged(int px);
    void hudDefaultChanged(bool on);
    void thumbStripVisibleChanged(bool visible);

private:
    void addPage(const QString& title, QWidget* page);  // 注册一页到 nav+stack
    QWidget* buildAppearancePage();
    QWidget* buildPerformancePage();
    QWidget* buildGeneralPage();
    QWidget* buildKeysPage();        // 命令未注册返回 nullptr
    void     restoreDefaults();

    janus::core::ICoreContext* m_ctx = nullptr;
    QListWidget*    m_nav   = nullptr;
    QStackedWidget* m_stack = nullptr;
    bool m_hasKeysPage = false;

    // 外观与主题页(供 Task 5 restoreDefaults / setViewerState 注入复用)
    QRadioButton* m_themeLight = nullptr;
    QRadioButton* m_themeDark  = nullptr;
    QSlider*      m_thumbSize  = nullptr;
    QLabel*       m_thumbSizeLabel = nullptr;
    QCheckBox*    m_hudDefault = nullptr;
    QCheckBox*    m_thumbStrip = nullptr;

    // 性能与缓存页(供 Task 5 restoreDefaults 复用)
    QButtonGroup* m_memGroup    = nullptr;
    QRadioButton* m_memBalanced = nullptr;
    QSpinBox*     m_memBudget   = nullptr;
    QSpinBox*     m_memMaxMp    = nullptr;

    // 常规/文件操作页(供 Task 5 restoreDefaults 复用)
    QRadioButton* m_safeAll   = nullptr;
    QRadioButton* m_safeKeep  = nullptr;
    QRadioButton* m_qsSame    = nullptr;
    QRadioButton* m_qsDesktop = nullptr;
    QRadioButton* m_qsCustom  = nullptr;
    QLineEdit*    m_qsPath    = nullptr;
};

}  // namespace janus::ui
