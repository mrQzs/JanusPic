#pragma once

#include <QCache>
#include <QImage>
#include <QStringList>
#include <QWidget>

class QLabel;
class QListView;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

class CompareController;
class ThumbnailModel;

// 对比选片窗口：2/4 联并排 + 胶片条载图 + 同步缩放。内部非导出类，仅 MainWindow 使用。
class CompareWindow : public QWidget {
    Q_OBJECT
public:
    CompareWindow(janus::core::IImageSourceRegistry* sources,
                  const QStringList& paths, int startIndex, QWidget* parent = nullptr);

    CompareController* controllerForTest() const { return m_ctrl; }
    QImage decodeCandidate(int candidateIndex);   // open->readFrame(0)，按 index 缓存（公开供单测）

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;

private:
    QRect canvasRect() const;     // 顶栏与胶片条之间的画布区
    void updateZoomLabel();

    janus::core::IImageSourceRegistry* m_sources = nullptr;
    CompareController* m_ctrl = nullptr;
    ThumbnailModel*    m_stripModel = nullptr;
    QListView*         m_strip = nullptr;
    QWidget*           m_topBar = nullptr;
    QLabel*            m_zoomLabel = nullptr;
    QCache<int, QImage> m_decoded;   // candidateIndex -> 解码图（按字节有界 LRU）
};

}  // namespace janus::ui
