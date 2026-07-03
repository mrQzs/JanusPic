#pragma once

#include "CullStore.h"

#include <QCache>
#include <QHash>
#include <QImage>
#include <QStringList>
#include <QFutureWatcher>
#include <QWidget>

#include <memory>

class QLabel;
class QSlider;
class QListView;
class QPainter;
class QPushButton;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

class CompareController;
class ThumbnailModel;

// 对比选片窗口：2/4 联并排 + 胶片条载图 + 同步缩放。内部非导出类，仅 MainWindow 使用。
class CompareWindow : public QWidget {
    Q_OBJECT
public:
    ~CompareWindow() override;   // C2:取消在飞哈希批,防后台空转
    CompareWindow(janus::core::IImageSourceRegistry* sources,
                  const QStringList& paths, int startIndex,
                  janus::base::IConfigStore* config = nullptr,
                  QWidget* parent = nullptr);

    CompareController* controllerForTest() const { return m_ctrl; }
    CullStore* cullStoreForTest() const { return m_cull.get(); }
    QImage decodeCandidate(int candidateIndex);   // open->readFrame(0)，按 index 缓存（公开供单测）

    // 批量操作种子（不弹对话框，供单测与按钮槽复用）：返回成功处理的文件数。
    int exportAdoptedTo(const QString& destDir);   // 复制 Adopt 候选到 destDir（非破坏）
    int moveRejectedToSubfolder();                 // 移动 Reject 候选到各自 _rejected 子文件夹（可逆）

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;

private:
    QRect canvasRect() const;     // 裁决行与胶片条之间的画布区
    void updateZoomLabel();
    void buildCullBar();
    void refreshCull();
    QString exifLineForPane(int pane);   // 快门·光圈·ISO(按路径缓存)
    QString activePath() const;
    QStringList candidatePaths() const;          // 本次全部候选路径（按胶片条次序）
    void applyRating(int n);
    void applyVerdict(Verdict v);
    void applyBest();
    void paintSlider(QPainter& p, const QRect& canvas);

    janus::core::IImageSourceRegistry* m_sources = nullptr;
    CompareController* m_ctrl = nullptr;
    ThumbnailModel*    m_stripModel = nullptr;
    QFutureWatcher<quint64>* m_hashWatcher = nullptr;   // C2:相似排序在飞批
    QListView*         m_strip = nullptr;
    QWidget*           m_topBar = nullptr;
    QLabel*            m_zoomLabel = nullptr;
    QCache<int, QImage> m_decoded;   // candidateIndex -> 解码图（按字节有界 LRU）

    std::unique_ptr<CullStore> m_cull;
    QWidget*     m_cullBar = nullptr;
    QPushButton* m_stars[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
    QPushButton* m_adoptBtn = nullptr;
    QPushButton* m_rejectBtn = nullptr;
    QPushButton* m_bestBtn = nullptr;
    QPushButton* m_exportBtn = nullptr;
    QSlider*     m_zoomSlider = nullptr;   // 同步缩放滑杆 100-400%
    QLabel*      m_headLabel = nullptr;    // dock 头:候选·N张·活动槽
    QPushButton* m_doneBtn   = nullptr;    // 完成选片
    QHash<QString, QString> m_exifCache;   // 窗格 EXIF 行缓存
    QPushButton* m_moveRejectBtn = nullptr;
    QLabel*      m_cullCounts = nullptr;
    bool         m_draggingSplit = false;
};

}  // namespace janus::ui
