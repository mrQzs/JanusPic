#pragma once

#include <QImage>
#include <QStringList>
#include <QWidget>

class QLabel;
class QPushButton;
class QTimer;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

class SlideshowController;

// 全屏恒暗幻灯片呈现窗口。内部非导出类，仅 MainWindow 使用。
class SlideshowWindow : public QWidget {
    Q_OBJECT
public:
    SlideshowWindow(janus::core::IImageSourceRegistry* sources,
                    const QStringList& paths, int startIndex,
                    int intervalSec, bool loop, QWidget* parent = nullptr);

    SlideshowController* controllerForTest() const { return m_ctrl; }

signals:
    void closing(int intervalSec, bool loop);   // 关闭时回传供持久化

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void closeEvent(QCloseEvent*) override;

private:
    QImage decode(const QString& path) const;
    void onIndexChanged(int index, const QString& path);
    void onPlayingChanged(bool on);
    void showChrome();
    void hideChrome();
    void updateIntervalLabel();

    janus::core::IImageSourceRegistry* m_sources = nullptr;
    SlideshowController* m_ctrl = nullptr;
    QImage   m_current;
    QWidget* m_topBar = nullptr;
    QLabel*  m_nameLabel = nullptr;
    QLabel*  m_counterLabel = nullptr;
    QWidget* m_controls = nullptr;
    QPushButton* m_playBtn = nullptr;
    QLabel*  m_intervalLabel = nullptr;
    QPushButton* m_loopBtn = nullptr;
    QTimer*  m_idleTimer = nullptr;
};

}  // namespace janus::ui
