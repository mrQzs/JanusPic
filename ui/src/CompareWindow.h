#pragma once

#include "CullActions.h"
#include "CullStore.h"

#include <QHash>
#include <QImage>
#include <QPointer>
#include <QStringList>
#include <QFutureWatcher>
#include <QWidget>

#include <memory>
#include <array>

class QLabel;
class QSlider;
class QListView;
class QPainter;
class QPushButton;
class QWindow;
class QRegion;
class QStatusBar;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

class CompareController;
class ImageLoadCoordinator;
class MetalBarDecor;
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
    // Memory-only snapshot. Requests start on controller changes, never paint.
    // Tests/callers wait for asynchronous delivery before expecting pixels.
    QImage decodeCandidate(int candidateIndex) const;
    bool isClosing() const { return m_closing; }
    bool loadingForTest() const;
    bool drainedForTest() const { return m_drained; }

    // 批量操作种子（不弹对话框，供单测与按钮槽复用）：返回成功处理的文件数。
    int exportAdoptedTo(const QString& destDir);   // 复制 Adopt 候选到 destDir（非破坏）
    int moveRejectedToSubfolder();                 // 移动 Reject 候选到各自 _rejected 子文件夹（可逆）

protected:
    bool event(QEvent*) override;
    bool eventFilter(QObject*, QEvent*) override;
    bool nativeEvent(const QByteArray&, void*, qintptr*) override;
    void paintEvent(QPaintEvent*) override;
    void showEvent(QShowEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void closeEvent(QCloseEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void changeEvent(QEvent*) override;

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
    int paintSlider(QPainter& p, const QRect& canvas);
    // B5-06 窗格上的浮层:左上 槽位 + 文件名,右上 判定,左下 EXIF + 星,右下 缩放。
    void paintPaneChrome(QPainter& p, const QRect& pane, int paneIndex, bool showVerdicts);
    void paintPaneWaiting(QPainter& p, const QRect& pane, int paneIndex);
    void applyPalette();          // 跟随应用主题(绿白 / 红黑)
    void placeCapsule();
    void updateStatus();
    void runExportAdopted();      // 选目录 → 确认 → 执行 → 有失败时逐项结果
    void runMoveRejected();
    void showSummary();           // 完成选片汇总
    void requestVisibleImages();
    void reportHeldImages();
    void finishCloseWhenDrained();
    void requestCompareUpdate(const char* diagnosticReason);
    bool paintDiagnosticsActive() const;
    void attachPaintDiagnosticWindow();
    void recordPaintDiagnostic(const char* event, qint64 value = 0,
                               const QRegion* region = nullptr);

    // Opt-in, passive observation only. No polling, native handle creation,
    // redraw requests, or extra QObject/timer when diagnostics are disabled.
    quint64 m_paintDiagnosticSession = 0;
    QPointer<QWindow> m_paintDiagnosticWindow;
    quint64 m_diagnosticUpdateSerial = 0;
    quint64 m_diagnosticTargetGeneration = 0;
    quint64 m_diagnosticImageRevision = 0;
    quint64 m_diagnosticPaintSerial = 0;
    quint64 m_diagnosticLastPaintUpdate = 0;
    quint64 m_diagnosticLastPaintImage = 0;
    std::array<qint64, 19> m_diagnosticLastState{};
    bool m_diagnosticHasState = false;

    janus::core::IImageSourceRegistry* m_sources = nullptr;
    CompareController* m_ctrl = nullptr;
    ThumbnailModel*    m_stripModel = nullptr;
    QFutureWatcher<quint64>* m_hashWatcher = nullptr;   // C2:相似排序在飞批
    QListView*         m_strip = nullptr;
    QWidget*           m_topBar = nullptr;
    QLabel*            m_zoomLabel = nullptr;
    ImageLoadCoordinator* m_loader = nullptr;
    QHash<QString, QImage> m_visibleImages; // At most four unique full-resolution panes.
    QStringList m_requestedPaths;
    QHash<QString, QPair<qint64, qint64>> m_requestedVersions;
    bool m_closing = false;
    bool m_drained = false;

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
    QHash<QString, QString> m_exifCache;   // Visible metadata, delivered with image.
    QPushButton* m_moveRejectBtn = nullptr;
    QLabel*      m_cullCounts = nullptr;
    QLabel*      m_slotLabel = nullptr;    // 选片条左端「槽 B」
    QStatusBar*  m_status = nullptr;
    QLabel*      m_statusMsg = nullptr;
    QLabel*      m_statusZoom = nullptr;
    MetalBarDecor* m_statusDecor = nullptr;
    BatchResult  m_lastBatch;              // 最近一次导出 / 移走的结果(逐项失败原因)
    struct Palette {
        QColor chrome, stage, pane, accent, onAccent, keep, reject, pending, star;
    } m_pal;
    QFont        m_monoFont;               // 窗格芯片字体(构造时建好,绘制时不新建)
    QFont        m_monoSmall;
    QFont        m_slotFont;
    int          m_appliedDark = -1;       // 已套用的主题(-1 未套用);只在明暗切换时重设样式表
    bool         m_applyingTheme = false;
    bool         m_draggingSplit = false;
};

}  // namespace janus::ui
