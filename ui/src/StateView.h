#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QStackedWidget;

namespace janus::core { class ICoreContext; }

namespace janus::ui {

class LogoBadge;   // 定义在 StateView.cpp（自绘 Janus 双色徽标，无 Q_OBJECT）

// 看图态「无图像」状态视图：欢迎/加载/错误/空文件夹四页（设计稿 P24）。内部非导出类，仅 MainWindow 使用。
class StateView : public QWidget {
    Q_OBJECT
public:
    enum class Kind { None, Welcome, Loading, Error, EmptyFolder };

    explicit StateView(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);

    void setRecentFiles(const QStringList& paths);   // 仅影响 Welcome chips
    void showWelcome();
    void showLoading(const QString& fileName);
    void showError(const QString& fileName, const QString& message);
    void showEmptyFolder(const QString& dirPath);    // 空文件夹整页态
    void clear();                                    // Kind::None + hide

    // ---- 测试钩子 ----
    Kind    currentKindForTest() const { return m_kind; }
    QString loadingTextForTest() const;
    QString errorTextForTest() const;
    int     recentChipCountForTest() const;
    QColor  backgroundForTest() const { return m_bg; }

signals:
    void openRequested();
    void openFolderRequested();
    void retryRequested();
    void recentActivated(const QString& path);
    void cancelRequested();     // 加载态取消
    void openWithRequested();   // 错误态:用其他程序打开
    void skipRequested();       // 错误态:跳到下一张

protected:
    void changeEvent(QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;   // 不透明主题底，遮住 ImageView 深色画布

private:
    QWidget* buildWelcomePage();
    QWidget* buildLoadingPage();
    QWidget* buildErrorPage();
    QWidget* buildEmptyFolderPage();
    void     applyTheme();
    void     rebuildRecentChips();

    janus::core::ICoreContext* m_ctx = nullptr;
    Kind            m_kind  = Kind::None;
    QStackedWidget* m_stack = nullptr;
    bool            m_applyingTheme = false;

    LogoBadge*   m_logo      = nullptr;   // welcome
    QWidget*     m_welcome   = nullptr;
    QHBoxLayout* m_recentRow = nullptr;
    QStringList  m_recentPaths;

    QWidget* m_loading  = nullptr;
    QLabel*  m_loadName = nullptr;        // loading 文件名

    QWidget* m_error    = nullptr;
    QLabel*  m_errBox   = nullptr;        // error 信息盒

    QWidget* m_emptyFolder = nullptr;
    QLabel*  m_emptyPath   = nullptr;     // 空文件夹路径行

    QColor   m_bg{Qt::white};             // 不透明主题底色
};

}  // namespace janus::ui
