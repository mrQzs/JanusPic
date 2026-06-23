#pragma once

#include "DualPageController.h"

#include <QCache>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QWidget>

class QTimer;

namespace janus::core { class IImageSourceRegistry; }
namespace janus::base { class IConfigStore; }

namespace janus::ui {

// 双页模式阅读窗口：恒暗沉浸，左右页并排自绘，翻页 ±2，LTR/RTL，idle-hide chrome。
// 内部非导出类，仅 MainWindow 使用。配对/翻页/方向逻辑全在 DualPageController。
class DualPageWindow : public QWidget {
    Q_OBJECT
public:
    DualPageWindow(janus::core::IImageSourceRegistry* sources, const QStringList& paths,
                   int startIndex, janus::base::IConfigStore* config = nullptr,
                   QWidget* parent = nullptr);

    DualPageController* controllerForTest() const { return m_ctrl; }
    QImage decodePage(int page);          // open->readFrame(0)，按 page 有界缓存（公开供单测）
    bool isIdleForTest() const { return m_idle; }

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void closeEvent(QCloseEvent*) override;

private:
    QRect canvasRect() const;
    void poke();                          // 重置 idle 计时
    void persist();                       // dir/coverAlone 回写 config
    void turnByReadingKey(bool forward);  // 方向感知翻页（forward=阅读“下一页”）
    void drawPage(QPainter& p, const QRect& cell, int page);

    janus::core::IImageSourceRegistry* m_sources = nullptr;
    janus::base::IConfigStore* m_config = nullptr;
    QStringList m_paths;
    DualPageController* m_ctrl = nullptr;
    QCache<int, QImage> m_decoded;        // page -> 解码图（按字节有界 LRU）
    QTimer* m_idleTimer = nullptr;
    bool m_idle = false;
    QString m_title;
};

}  // namespace janus::ui
