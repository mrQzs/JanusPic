#pragma once

#include "BrandDialog.h"

class QLabel;
class QProgressBar;
class QPushButton;

namespace janus::ui {

struct UpdateRelease;
class UpdateStepsBar;

// B11-04 在线更新面板(非模态,下载时可「后台继续」):徽标 + 状态标题 + 说明 + 检查 / 下载 /
// 校验签名 / 安装四步条 + 下载进度(已收 / 总量)+ 失败附注 + 一行脚注;按钮随状态换。
// 只是视图:检查与下载由 MainWindow 驱动,这里发请求信号。
class UpdateDialog final : public BrandDialog {
    Q_OBJECT
public:
    UpdateDialog(janus::plugin::ThemeMode mode, QWidget* parent = nullptr);
    ~UpdateDialog() override;

    void showChecking();
    void showLatest(bool checkOnLaunch);
    void showFound(const UpdateRelease& release);
    void showDownloading(qint64 received, qint64 total);
    void showVerified();
    void showFailed(const QString& error, bool duringDownload);
    void showInstallCancelled();   // 未保存编辑那一步选了取消:回到「发现新版本」
    QString releaseVersion() const { return m_version; }

signals:
    void installRequested();
    void downloadPageRequested();
    void skipRequested(const QString& version);
    void cancelDownloadRequested();
    void retryRequested(bool download);

private:
    void setButtons(std::initializer_list<QPushButton*> visible, QPushButton* preferred);
    void showNotes(const UpdateRelease& release);

    QLabel* m_head = nullptr;
    QLabel* m_body = nullptr;
    UpdateStepsBar* m_steps = nullptr;
    QWidget* m_progressRow = nullptr;
    QProgressBar* m_progress = nullptr;
    QLabel* m_progressText = nullptr;
    QLabel* m_progressBytes = nullptr;
    QPushButton* m_notes = nullptr;
    QLabel* m_notesBox = nullptr;   // B11-04 更新要点块(清单带 notes 时)
    QLabel* m_error = nullptr;
    QLabel* m_foot = nullptr;
    QPushButton* m_skip = nullptr;
    QPushButton* m_later = nullptr;
    QPushButton* m_cancel = nullptr;
    QPushButton* m_background = nullptr;
    QPushButton* m_copy = nullptr;
    QPushButton* m_retry = nullptr;
    QPushButton* m_close = nullptr;
    QPushButton* m_install = nullptr;
    QString m_version;
    QString m_notesUrl;
    QString m_errorText;
    bool m_retryDownload = false;
    bool m_usable = false;
};

}  // namespace janus::ui
