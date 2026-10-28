#pragma once

#include "PrintLayout.h"

#include <QCache>
#include <QDialog>
#include <QImage>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;

namespace janus::ui {

// P23 打印工作台：左纸张台面（白纸 + 可打印区虚线 + 版式网格 + 序号/
// 文件名标注 + 裁切标记 + 页码导航），右参数栏（打印机/纸张方向/版式/
// 缩放/页边距/份数/色彩/页面标记/输出摘要）。预览与真实打印共用同一
// 渲染函数，保证所见即所得。
// 决策：ICC 特性档与渲染意图不做（QPrinter 无色彩管理通道），色彩组
// 落地为 彩色/灰度 + 打印锐化三段。
class PrintPreviewDialog final : public QDialog {
    Q_OBJECT
public:
    // 纸张种类数（papers() 表长度，供选项序列化钳制 paperIndex）。
    static constexpr int kPaperCount = 8;

    // 打印选项快照（渲染与打印共用）。
    struct Options {
        int    paperIndex = 2;          // 默认 A4
        bool   landscape = false;
        bool   borderless = false;
        print_layout::LayoutMode layout = print_layout::LayoutMode::Single;
        int    nupCount = 4;
        int    contactColumns = 5;
        double gapMm = 3.0;
        bool   rotateToFit = true;
        print_layout::ScaleMode scale = print_layout::ScaleMode::Fit;
        double customPercent = 100.0;
        bool   centered = true;
        double marginTop = 12.0, marginLeft = 12.0,
               marginRight = 12.0, marginBottom = 12.0;
        int    copies = 1;
        bool   collate = true;
        bool   reverse = false;
        bool   grayscale = false;
        int    sharpen = 1;             // 0 关 / 1 标准 / 2 高
        bool   markCrop = false;
        bool   markName = false;
        bool   markNum = false;
    };

    // paths：待打印图片集（单张版式=每页一张；多版/联系表按页填充）；
    // currentIndex：初始定位到该图所在页。
    // currentOverride：当前图的显示帧（含旋转/翻转/动画当前帧），非空时
    // 替代从文件重读，保证打印所见即所得；paths 为当前浏览清单（含过滤）。
    // initial：初始打印选项（F06 片1：注入上次记住的设置）。
    // resetDefaults：「恢复默认」按钮回退到的基线（F06 片2：设置页默认值；
    // 缺省为出厂 Options{}）。
    explicit PrintPreviewDialog(const QStringList& paths, int currentIndex = 0,
                                const QImage& currentOverride = QImage(),
                                const Options& initial = Options{},
                                const Options& resetDefaults = Options{},
                                QWidget* parent = nullptr);

    Options options() const { return m_opt; }
    int  totalPages() const;
    int  currentPage() const { return m_page; }

    // 测试直连：导出 PDF 到指定路径（按钮路径先弹保存对话框）。
    Q_INVOKABLE bool exportPdfTo(const QString& filePath);

private:
    struct PaperSpec { QString name; double wMm; double hMm; };
    static const QVector<PaperSpec>& papers();

    QWidget* buildSheetPane();
    QWidget* buildParamsPane();
    QWidget* buildFooter();

    QSizeF paperMm() const;              // 已应用方向
    QRectF printableMm() const;          // 已应用边距/无边距
    QSize  gridForLayout() const;        // (cols, rows)
    int    imagesPerPage() const;
    QImage imageAt(int index);           // 懒加载 + 锐化/灰度前的原像素

    // 共用渲染：把第 pageIndex 页画进 paperRect（画布坐标），pxPerMm 换算。
    void renderPage(QPainter& painter, const QRectF& paperRectPx,
                    double pxPerMm, int pageIndex, bool forPrint);

    void refreshAll();                   // 摘要/页码/预览联动
    void goToPage(int page);
    void applyMarginPreset(double mm);
    void applyOptions(const Options& o); // 把整套选项灌入 m_opt + 所有控件
    void doPrint();
    void onSavePdfClicked();
    // B11-06:打印 / 存 PDF 没成功时,在预览上盖一层说明卡(不弹系统框,预览与参数都留着)。
    // 打印失败时 reason 是打印机现状(脱机 / 缺纸…,查不到为空),code 是 Windows 的错误码
    // (0 = 没有),两者都只在有时才写。
    void showFailure(bool pdf, const QString& target, const QString& reason = {},
                     quint32 code = 0);
    void resizeEvent(QResizeEvent* event) override;
    QWidget* m_failOverlay = nullptr;

    QStringList m_paths;
    Options     m_opt;
    Options     m_defaults;              // 「恢复默认」基线（设置页默认/出厂）
    int         m_page = 0;
    int         m_anchorIndex = 0;       // 版式切换时保持可见的图
    QImage      m_override;              // 当前图显示帧（可空）
    int         m_overrideIndex = -1;
    QCache<int, QImage> m_imageCache;

    // 台面
    class SheetView;
    SheetView* m_sheet = nullptr;
    QLabel*    m_paperChip = nullptr;
    QLabel*    m_pageLabel = nullptr;
    QPushButton* m_firstBtn = nullptr;
    QPushButton* m_prevBtn = nullptr;
    QPushButton* m_nextBtn = nullptr;
    QPushButton* m_lastBtn = nullptr;

    // 参数控件
    QComboBox* m_printerSel = nullptr;
    QLabel*    m_printerStatus = nullptr;
    QComboBox* m_paperSel = nullptr;
    QVector<QPushButton*> m_oriSeg;
    QCheckBox* m_borderless = nullptr;
    QVector<QPushButton*> m_laySeg;
    QVector<QPushButton*> m_nupSeg;
    QWidget*   m_nupRow = nullptr;
    QWidget*   m_columnsRow = nullptr;
    QSlider*   m_columns = nullptr;
    QSlider*   m_gap = nullptr;
    QCheckBox* m_rotateToFit = nullptr;
    QVector<QPushButton*> m_scaleSeg;
    QWidget*   m_customRow = nullptr;
    QSlider*   m_custom = nullptr;
    QCheckBox* m_centered = nullptr;
    QSpinBox*  m_mT = nullptr; QSpinBox* m_mL = nullptr;
    QSpinBox*  m_mR = nullptr; QSpinBox* m_mB = nullptr;
    QPushButton* m_marginLock = nullptr;
    QSpinBox*  m_copies = nullptr;
    QCheckBox* m_collate = nullptr;
    QCheckBox* m_reverse = nullptr;
    QVector<QPushButton*> m_colorSeg;
    QVector<QPushButton*> m_sharpenSeg;
    QCheckBox* m_markCrop = nullptr;
    QCheckBox* m_markName = nullptr;
    QCheckBox* m_markNum = nullptr;
    QLabel*    m_sumPaper = nullptr;
    QLabel*    m_sumLayout = nullptr;
    QLabel*    m_sumSheets = nullptr;
    QLabel*    m_sumTime = nullptr;
    QLabel*    m_sumPages = nullptr;

    bool m_syncingMargins = false;
};

}  // namespace janus::ui
