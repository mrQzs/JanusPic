#pragma once

#include <QDialog>
#include <QElapsedTimer>
#include <QTimer>

class QLabel;
class QProgressBar;
class QPushButton;

namespace janus::ui {

// B3-15 可取消的进度窗:标题栏写操作名,正文一行粗体动作 + 可选副行(文件名 / 源 → 目标),
// 6px 进度条,下方等宽的进度明细与「剩余约 N 秒 · P%」,右下「取消」。
// 无进度来源时 setRange(0, 0) = 不确定型,右侧读数留空。
// 生命周期:构造后按 minimumDuration 延迟出现(快操作不闪窗);完成调 finish() 收起;
// Esc / 标题栏关闭 / 「取消」都只发 canceled(),由宿主决定何时收尾。
class ProgressDialog final : public QDialog {
    Q_OBJECT
public:
    ProgressDialog(const QString& title, const QString& head, QWidget* parent);

    void setHead(const QString& text);
    void setSub(const QString& text);       // 空串 = 不显示
    void setDetail(const QString& text);    // 进度条下左侧(等宽)
    void setRange(int minimum, int maximum);
    void setValue(int value);
    int  value() const noexcept { return m_value; }
    int  maximum() const noexcept { return m_max; }
    void setMinimumDuration(int ms);
    bool wasCanceled() const noexcept { return m_canceled; }
    void finish();                          // 操作结束:停延迟计时并收起

signals:
    void canceled();

protected:
    void reject() override;                 // Esc = 取消,不直接关
    void closeEvent(QCloseEvent* event) override;

private:
    void cancel();
    void refreshReadout();

    QLabel*       m_head = nullptr;
    QLabel*       m_sub = nullptr;
    QProgressBar* m_bar = nullptr;
    QLabel*       m_detail = nullptr;
    QLabel*       m_readout = nullptr;
    QPushButton*  m_cancel = nullptr;
    QTimer        m_showTimer;
    QElapsedTimer m_clock;
    int  m_min = 0;
    int  m_max = 0;
    int  m_value = 0;
    bool m_finished = false;
    bool m_canceled = false;
};

}  // namespace janus::ui
