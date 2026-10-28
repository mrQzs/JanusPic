#include <QCoreApplication>
#include "PrintPreviewDialog.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QFrame>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QUrl>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPrinter>
#include <QPrinterInfo>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cmath>
#include <functional>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <winspool.h>
#endif

namespace janus::ui {

using namespace print_layout;

namespace {

QLabel* sectionLabel(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setBold(true);
    l->setFont(f);
    return l;
}

// 轻量锐化（打印锐化 关/标准/高）：3×3 USM 近似。
QImage sharpened(const QImage& src, int level) {
    if (level <= 0 || src.isNull()) return src;
    const double amount = level >= 2 ? 0.6 : 0.3;
    QImage img = src.convertToFormat(QImage::Format_ARGB32);
    const QImage base = img;
    const int w = img.width(), h = img.height();
    for (int y = 1; y + 1 < h; ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(y));
        const QRgb* up = reinterpret_cast<const QRgb*>(base.constScanLine(y - 1));
        const QRgb* mid = reinterpret_cast<const QRgb*>(base.constScanLine(y));
        const QRgb* dn = reinterpret_cast<const QRgb*>(base.constScanLine(y + 1));
        for (int x = 1; x + 1 < w; ++x) {
            const auto chan = [&](int (*get)(QRgb)) {
                const int blur = (get(up[x]) + get(dn[x]) + get(mid[x - 1])
                                  + get(mid[x + 1]) + get(mid[x]) * 4) / 8;
                const int v = get(mid[x])
                    + int(std::lround((get(mid[x]) - blur) * amount));
                return std::clamp(v, 0, 255);
            };
            row[x] = qRgba(chan(qRed), chan(qGreen), chan(qBlue),
                           qAlpha(mid[x]));
        }
    }
    return img;
}

}  // namespace

// ---- 纸张台面 ---------------------------------------------------------

class PrintPreviewDialog::SheetView final : public QWidget {
public:
    explicit SheetView(PrintPreviewDialog* owner) : QWidget(owner), m_owner(owner) {
        setMinimumSize(fontMetrics().height() * 20, fontMetrics().height() * 24);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);

        const QSizeF paper = m_owner->paperMm();
        if (paper.isEmpty()) return;
        // 台面留白：纸张适配视口的 88%。
        const double pxPerMm = std::min(width() * 0.88 / paper.width(),
                                        height() * 0.88 / paper.height());
        const QSizeF paperPx(paper.width() * pxPerMm, paper.height() * pxPerMm);
        QRectF paperRect(QPointF(0, 0), paperPx);
        paperRect.moveCenter(QRectF(rect()).center());

        // 阴影 + 纸面 + 1px 外描边（设计 .sheet）。
        p.fillRect(paperRect.translated(3, 5), QColor(0, 0, 0, 40));
        p.fillRect(paperRect, QColor(0xfd, 0xfd, 0xfb));
        p.setPen(QPen(QColor(0, 0, 0, 46), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(paperRect);

        m_owner->renderPage(p, paperRect, pxPerMm, m_owner->currentPage(),
                            /*forPrint=*/false);
    }

private:
    PrintPreviewDialog* m_owner;
};

// ---- 纸张表（设计稿 PAPERS） ------------------------------------------

const QVector<PrintPreviewDialog::PaperSpec>& PrintPreviewDialog::papers() {
    static const QVector<PaperSpec> kPapers = {
        {QStringLiteral("A2"),    420.0, 594.0},
        {QStringLiteral("A3"),    297.0, 420.0},
        {QStringLiteral("A4"),    210.0, 297.0},
        {QStringLiteral("A5"),    148.0, 210.0},
        {QStringLiteral("Letter"), 215.9, 279.4},
        {QStringLiteral("Legal"),  215.9, 355.6},
        {QStringLiteral("4×6″"),  101.6, 152.4},
        {QStringLiteral("5×7″"),  127.0, 177.8},
    };
    return kPapers;
}

// ---- 构造 --------------------------------------------------------------

PrintPreviewDialog::PrintPreviewDialog(const QStringList& paths,
                                       int currentIndex,
                                       const QImage& currentOverride,
                                       const Options& initial,
                                       const Options& resetDefaults,
                                       QWidget* parent)
    : QDialog(parent), m_paths(paths), m_opt(initial), m_defaults(resetDefaults),
      m_anchorIndex(std::clamp(currentIndex, 0,
                               std::max(0, int(paths.size()) - 1))),
      m_override(currentOverride),
      m_overrideIndex(currentOverride.isNull() ? -1 : m_anchorIndex) {
    // 护栏：kPaperCount 供序列化钳制用，须与 papers() 表长度一致（新增纸张
    // 时同步）。防御：注入的 paperIndex 越界会让下拉初值与 m_opt 脱节，先钳；
    // 用 papers().size() 而非 kPaperCount，release（Q_ASSERT 失效）下也准。
    Q_ASSERT(int(papers().size()) == kPaperCount);
    m_opt.paperIndex =
        std::clamp(m_opt.paperIndex, 0, int(papers().size()) - 1);
    setObjectName(QStringLiteral("printPreviewDialog"));
    setWindowTitle(qtTrId("打印预览"));
    m_imageCache.setMaxCost(64 * 1024);   // ~64MB（cost 单位 KB）

    // 参考尺寸按字体度量派生,再夹到当前屏可用区:大字号缩放或小屏下 fh*72×fh*42
    // 会超出工作区(标题栏/底栏出屏),留一格边距。参数栏本身已在滚动壳内。
    const int fh = fontMetrics().height();
    {
        const QScreen* scr = parent ? parent->screen() : screen();
        const QSize avail = scr ? scr->availableGeometry().size() : QSize(fh * 72, fh * 42);
        resize(qMin(fh * 72, avail.width()  - fh * 2),
               qMin(fh * 42, avail.height() - fh * 2));
    }

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    body->addWidget(buildSheetPane(), /*stretch=*/1);
    body->addWidget(buildParamsPane());
    root->addLayout(body, /*stretch=*/1);
    root->addWidget(buildFooter());

    // 初始定位到当前图所在页。
    const int per = imagesPerPage();
    if (per > 0 && m_anchorIndex > 0)
        m_page = std::clamp(m_anchorIndex / per, 0,
                            std::max(0, totalPages() - 1));
    refreshAll();
}

QWidget* PrintPreviewDialog::buildSheetPane() {
    auto* pane = new QWidget(this);
    auto* lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);

    m_paperChip = new QLabel(pane);
    m_paperChip->setObjectName(QStringLiteral("printPaperChip"));
    m_paperChip->setAlignment(Qt::AlignCenter);
    lay->addWidget(m_paperChip);

    m_sheet = new SheetView(this);
    m_sheet->setObjectName(QStringLiteral("printSheet"));
    lay->addWidget(m_sheet, /*stretch=*/1);

    auto* nav = new QHBoxLayout;
    nav->addStretch(1);
    m_firstBtn = new QPushButton(qtTrId("首页"), pane);
    m_prevBtn  = new QPushButton(qtTrId("上一页"), pane);
    m_pageLabel = new QLabel(pane);
    m_pageLabel->setObjectName(QStringLiteral("printPageLabel"));
    m_nextBtn  = new QPushButton(qtTrId("下一页"), pane);
    m_lastBtn  = new QPushButton(qtTrId("末页"), pane);
    m_firstBtn->setObjectName(QStringLiteral("printFirstPage"));
    m_prevBtn->setObjectName(QStringLiteral("printPrevPage"));
    m_nextBtn->setObjectName(QStringLiteral("printNextPage"));
    m_lastBtn->setObjectName(QStringLiteral("printLastPage"));
    for (QPushButton* b : {m_firstBtn, m_prevBtn, m_nextBtn, m_lastBtn})
        b->setAutoDefault(false);
    connect(m_firstBtn, &QPushButton::clicked, this, [this]() { goToPage(0); });
    connect(m_prevBtn, &QPushButton::clicked, this,
            [this]() { goToPage(m_page - 1); });
    connect(m_nextBtn, &QPushButton::clicked, this,
            [this]() { goToPage(m_page + 1); });
    connect(m_lastBtn, &QPushButton::clicked, this,
            [this]() { goToPage(totalPages() - 1); });
    nav->addWidget(m_firstBtn);
    nav->addWidget(m_prevBtn);
    nav->addWidget(m_pageLabel);
    nav->addWidget(m_nextBtn);
    nav->addWidget(m_lastBtn);
    nav->addStretch(1);
    lay->addLayout(nav);
    return pane;
}

QWidget* PrintPreviewDialog::buildParamsPane() {
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* panel = new QWidget(scroll);
    const int fh = fontMetrics().height();
    panel->setMinimumWidth(fh * 22);
    auto* lay = new QVBoxLayout(panel);

    // ---- 打印机 ----
    lay->addWidget(sectionLabel(qtTrId("打印机"), panel));
    m_printerSel = new QComboBox(panel);
    m_printerSel->setObjectName(QStringLiteral("printPrinterSel"));
    m_printerSel->addItems(QPrinterInfo::availablePrinterNames());
    m_printerSel->addItem(qtTrId("存为 PDF"));
    const QString defaultName = QPrinterInfo::defaultPrinterName();
    if (!defaultName.isEmpty()) m_printerSel->setCurrentText(defaultName);
    lay->addWidget(m_printerSel);
    m_printerStatus = new QLabel(panel);
    m_printerStatus->setObjectName(QStringLiteral("printPrinterStatus"));
    lay->addWidget(m_printerStatus);
    connect(m_printerSel, &QComboBox::currentTextChanged, this,
            [this]() { refreshAll(); });

    // ---- 纸张与方向 ----
    lay->addWidget(sectionLabel(qtTrId("纸张与方向"), panel));
    m_paperSel = new QComboBox(panel);
    m_paperSel->setObjectName(QStringLiteral("printPaperSel"));
    for (const PaperSpec& spec : papers()) {
        m_paperSel->addItem(QStringLiteral("%1 · %2 × %3 mm")
                                .arg(spec.name)
                                .arg(spec.wMm).arg(spec.hMm));
    }
    m_paperSel->setCurrentIndex(m_opt.paperIndex);
    connect(m_paperSel, &QComboBox::currentIndexChanged, this, [this](int i) {
        m_opt.paperIndex = i;
        refreshAll();
    });
    lay->addWidget(m_paperSel);

    auto* oriRow = new QHBoxLayout;
    const QStringList kOri{qtTrId("纵向"), qtTrId("横向")};
    for (int i = 0; i < 2; ++i) {
        auto* seg = new QPushButton(kOri[i], panel);
        seg->setObjectName(QStringLiteral("printOri%1").arg(i));
        seg->setCheckable(true);
        seg->setChecked(i == (m_opt.landscape ? 1 : 0));
        seg->setAutoDefault(false);
        connect(seg, &QPushButton::clicked, this, [this, i]() {
            m_opt.landscape = (i == 1);
            for (int k = 0; k < m_oriSeg.size(); ++k)
                m_oriSeg[k]->setChecked(k == i);
            refreshAll();
        });
        m_oriSeg.push_back(seg);
        oriRow->addWidget(seg);
    }
    oriRow->addStretch(1);
    lay->addLayout(oriRow);

    m_borderless = new QCheckBox(qtTrId("无边距打印"), panel);
    m_borderless->setObjectName(QStringLiteral("printBorderless"));
    m_borderless->setToolTip(qtTrId("图像满版出血至纸边"));
    m_borderless->setChecked(m_opt.borderless);
    connect(m_borderless, &QCheckBox::toggled, this, [this](bool on) {
        m_opt.borderless = on;
        refreshAll();
    });
    lay->addWidget(m_borderless);

    // ---- 版式 ----
    lay->addWidget(sectionLabel(qtTrId("版式"), panel));
    auto* layRow = new QHBoxLayout;
    const QStringList kLay{qtTrId("单张"), qtTrId("多版"),
                           qtTrId("联系表")};
    const int layIdx = m_opt.layout == LayoutMode::Single ? 0
                     : m_opt.layout == LayoutMode::NUp ? 1 : 2;
    for (int i = 0; i < 3; ++i) {
        auto* seg = new QPushButton(kLay[i], panel);
        seg->setObjectName(QStringLiteral("printLayout%1").arg(i));
        seg->setCheckable(true);
        seg->setChecked(i == layIdx);
        seg->setAutoDefault(false);
        connect(seg, &QPushButton::clicked, this, [this, i]() {
            m_opt.layout = i == 0 ? LayoutMode::Single
                         : i == 1 ? LayoutMode::NUp : LayoutMode::ContactSheet;
            for (int k = 0; k < m_laySeg.size(); ++k)
                m_laySeg[k]->setChecked(k == i);
            // 版式切换保持锚定图可见（Codex review：不回跳首页）。
            m_page = m_anchorIndex / imagesPerPage();
            refreshAll();
        });
        m_laySeg.push_back(seg);
        layRow->addWidget(seg);
    }
    lay->addLayout(layRow);

    // 多版每页张数
    m_nupRow = new QWidget(panel);
    auto* nupLay = new QHBoxLayout(m_nupRow);
    nupLay->setContentsMargins(0, 0, 0, 0);
    nupLay->addWidget(new QLabel(qtTrId("每页张数"), m_nupRow));
    const int kNups[] = {2, 4, 6, 9, 16};
    for (int n : kNups) {
        auto* seg = new QPushButton(QString::number(n), m_nupRow);
        seg->setObjectName(QStringLiteral("printNup%1").arg(n));
        seg->setCheckable(true);
        seg->setChecked(n == m_opt.nupCount);
        seg->setAutoDefault(false);
        connect(seg, &QPushButton::clicked, this, [this, n]() {
            m_opt.nupCount = n;
            for (QPushButton* b : m_nupSeg)
                b->setChecked(b->text().toInt() == n);
            m_page = m_anchorIndex / imagesPerPage();
            refreshAll();
        });
        m_nupSeg.push_back(seg);
        nupLay->addWidget(seg);
    }
    nupLay->addStretch(1);
    lay->addWidget(m_nupRow);

    // 联系表列数
    m_columnsRow = new QWidget(panel);
    auto* colLay = new QHBoxLayout(m_columnsRow);
    colLay->setContentsMargins(0, 0, 0, 0);
    colLay->addWidget(new QLabel(qtTrId("列数"), m_columnsRow));
    m_columns = new QSlider(Qt::Horizontal, m_columnsRow);
    m_columns->setObjectName(QStringLiteral("printColumns"));
    m_columns->setRange(2, 8);
    m_columns->setValue(m_opt.contactColumns);
    auto* colVal = new QLabel(QString::number(m_opt.contactColumns), m_columnsRow);
    connect(m_columns, &QSlider::valueChanged, this, [this, colVal](int v) {
        m_opt.contactColumns = v;
        colVal->setText(QString::number(v));
        m_page = 0;
        refreshAll();
    });
    colLay->addWidget(m_columns, /*stretch=*/1);
    colLay->addWidget(colVal);
    lay->addWidget(m_columnsRow);

    auto* gapRow = new QHBoxLayout;
    gapRow->addWidget(new QLabel(qtTrId("图像间距"), panel));
    m_gap = new QSlider(Qt::Horizontal, panel);
    m_gap->setObjectName(QStringLiteral("printGap"));
    m_gap->setRange(0, 12);
    m_gap->setValue(int(m_opt.gapMm));
    auto* gapVal = new QLabel(QStringLiteral("%1 mm").arg(int(m_opt.gapMm)), panel);
    connect(m_gap, &QSlider::valueChanged, this, [this, gapVal](int v) {
        m_opt.gapMm = v;
        gapVal->setText(QStringLiteral("%1 mm").arg(v));
        refreshAll();
    });
    gapRow->addWidget(m_gap, /*stretch=*/1);
    gapRow->addWidget(gapVal);
    lay->addLayout(gapRow);

    m_rotateToFit = new QCheckBox(qtTrId("旋转以适应"), panel);
    m_rotateToFit->setObjectName(QStringLiteral("printRotateToFit"));
    m_rotateToFit->setToolTip(qtTrId("横竖混排自动转向铺满"));
    m_rotateToFit->setChecked(m_opt.rotateToFit);
    connect(m_rotateToFit, &QCheckBox::toggled, this, [this](bool on) {
        m_opt.rotateToFit = on;
        refreshAll();
    });
    lay->addWidget(m_rotateToFit);

    // ---- 图像缩放 ----
    lay->addWidget(sectionLabel(qtTrId("图像缩放"), panel));
    auto* scaleRow = new QHBoxLayout;
    const QStringList kScale{qtTrId("适应"), qtTrId("填满"),
                             qtTrId("实际"), qtTrId("自定义")};
    const int scaleIdx = m_opt.scale == ScaleMode::Fit ? 0
                       : m_opt.scale == ScaleMode::Fill ? 1
                       : m_opt.scale == ScaleMode::Actual ? 2 : 3;
    for (int i = 0; i < 4; ++i) {
        auto* seg = new QPushButton(kScale[i], panel);
        seg->setObjectName(QStringLiteral("printScale%1").arg(i));
        seg->setCheckable(true);
        seg->setChecked(i == scaleIdx);
        seg->setAutoDefault(false);
        connect(seg, &QPushButton::clicked, this, [this, i]() {
            m_opt.scale = i == 0 ? ScaleMode::Fit
                        : i == 1 ? ScaleMode::Fill
                        : i == 2 ? ScaleMode::Actual : ScaleMode::Custom;
            for (int k = 0; k < m_scaleSeg.size(); ++k)
                m_scaleSeg[k]->setChecked(k == i);
            refreshAll();
        });
        m_scaleSeg.push_back(seg);
        scaleRow->addWidget(seg);
    }
    lay->addLayout(scaleRow);

    m_customRow = new QWidget(panel);
    auto* customLay = new QHBoxLayout(m_customRow);
    customLay->setContentsMargins(0, 0, 0, 0);
    customLay->addWidget(new QLabel(qtTrId("自定义缩放"), m_customRow));
    m_custom = new QSlider(Qt::Horizontal, m_customRow);
    m_custom->setObjectName(QStringLiteral("printCustomScale"));
    m_custom->setRange(10, 200);
    m_custom->setValue(int(m_opt.customPercent));
    auto* customVal = new QLabel(
        QStringLiteral("%1%").arg(int(m_opt.customPercent)), m_customRow);
    connect(m_custom, &QSlider::valueChanged, this, [this, customVal](int v) {
        m_opt.customPercent = v;
        customVal->setText(QStringLiteral("%1%").arg(v));
        refreshAll();
    });
    customLay->addWidget(m_custom, /*stretch=*/1);
    customLay->addWidget(customVal);
    lay->addWidget(m_customRow);

    m_centered = new QCheckBox(qtTrId("居中放置"), panel);
    m_centered->setObjectName(QStringLiteral("printCentered"));
    m_centered->setChecked(m_opt.centered);
    connect(m_centered, &QCheckBox::toggled, this, [this](bool on) {
        m_opt.centered = on;
        refreshAll();
    });
    lay->addWidget(m_centered);

    // ---- 页边距 ----
    lay->addWidget(sectionLabel(qtTrId("页边距"), panel));
    auto* presetRow = new QHBoxLayout;
    const struct { QString name; double mm; } kPresets[] = {
        {qtTrId("无"), 0.0}, {qtTrId("默认"), 12.0},
        {qtTrId("窄"), 6.0}, {qtTrId("宽"), 24.0},
    };
    for (const auto& preset : kPresets) {
        auto* chip = new QPushButton(preset.name, panel);
        chip->setObjectName(QStringLiteral("printMargin") + preset.name);
        chip->setAutoDefault(false);
        const double mm = preset.mm;
        connect(chip, &QPushButton::clicked, this,
                [this, mm]() { applyMarginPreset(mm); });
        presetRow->addWidget(chip);
    }
    presetRow->addStretch(1);
    lay->addLayout(presetRow);

    auto* marginGrid = new QGridLayout;
    const auto makeMarginSpin = [this, panel](const QString& name, int initial) {
        auto* spin = new QSpinBox(panel);
        spin->setObjectName(name);
        spin->setRange(0, 60);
        spin->setValue(initial);
        spin->setSuffix(QStringLiteral(" mm"));
        connect(spin, qOverload<int>(&QSpinBox::valueChanged), this,
                [this, spin](int v) {
            if (m_syncingMargins) return;
            if (m_marginLock->isChecked()) {   // 联动：一改四改
                m_syncingMargins = true;
                for (QSpinBox* s : {m_mT, m_mL, m_mR, m_mB})
                    if (s != spin) s->setValue(v);
                m_syncingMargins = false;
            }
            m_opt.marginTop = m_mT->value();
            m_opt.marginLeft = m_mL->value();
            m_opt.marginRight = m_mR->value();
            m_opt.marginBottom = m_mB->value();
            refreshAll();
        });
        return spin;
    };
    m_mT = makeMarginSpin(QStringLiteral("printMarginTop"),
                          int(std::lround(m_opt.marginTop)));
    m_mL = makeMarginSpin(QStringLiteral("printMarginLeft"),
                          int(std::lround(m_opt.marginLeft)));
    m_mR = makeMarginSpin(QStringLiteral("printMarginRight"),
                          int(std::lround(m_opt.marginRight)));
    m_mB = makeMarginSpin(QStringLiteral("printMarginBottom"),
                          int(std::lround(m_opt.marginBottom)));
    // 归一到控件整数粒度（与 applyOptions 一致；手改配置可能带小数）。
    m_opt.marginTop = m_mT->value();
    m_opt.marginLeft = m_mL->value();
    m_opt.marginRight = m_mR->value();
    m_opt.marginBottom = m_mB->value();
    m_marginLock = new QPushButton(qtTrId("联动"), panel);
    m_marginLock->setObjectName(QStringLiteral("printMarginLock"));
    m_marginLock->setCheckable(true);
    // 注入的四边可能不等（持久化恢复非对称边距）：仅当四边全等才默认开启
    // 联动，否则关闭，避免用户改一边时被联动误拉平（Codex 复核）。
    m_marginLock->setChecked(m_opt.marginTop == m_opt.marginLeft
                             && m_opt.marginTop == m_opt.marginRight
                             && m_opt.marginTop == m_opt.marginBottom);
    m_marginLock->setAutoDefault(false);
    marginGrid->addWidget(new QLabel(qtTrId("上"), panel), 0, 0);
    marginGrid->addWidget(m_mT, 0, 1);
    marginGrid->addWidget(new QLabel(qtTrId("下"), panel), 0, 2);
    marginGrid->addWidget(m_mB, 0, 3);
    marginGrid->addWidget(new QLabel(qtTrId("左"), panel), 1, 0);
    marginGrid->addWidget(m_mL, 1, 1);
    marginGrid->addWidget(new QLabel(qtTrId("右"), panel), 1, 2);
    marginGrid->addWidget(m_mR, 1, 3);
    marginGrid->addWidget(m_marginLock, 0, 4, 2, 1);
    lay->addLayout(marginGrid);

    // ---- 份数 ----
    lay->addWidget(sectionLabel(qtTrId("份数"), panel));
    auto* copiesRow = new QHBoxLayout;
    m_copies = new QSpinBox(panel);
    m_copies->setObjectName(QStringLiteral("printCopies"));
    m_copies->setRange(1, 99);
    m_copies->setValue(m_opt.copies);
    connect(m_copies, qOverload<int>(&QSpinBox::valueChanged), this,
            [this](int v) { m_opt.copies = v; refreshAll(); });
    copiesRow->addWidget(m_copies);
    copiesRow->addStretch(1);
    lay->addLayout(copiesRow);
    m_collate = new QCheckBox(qtTrId("逐份打印"), panel);
    m_collate->setObjectName(QStringLiteral("printCollate"));
    m_collate->setToolTip(qtTrId("整套输出后再印下一份"));
    m_collate->setChecked(m_opt.collate);
    connect(m_collate, &QCheckBox::toggled, this,
            [this](bool on) { m_opt.collate = on; });
    lay->addWidget(m_collate);
    m_reverse = new QCheckBox(qtTrId("倒序打印"), panel);
    m_reverse->setObjectName(QStringLiteral("printReverse"));
    m_reverse->setChecked(m_opt.reverse);
    connect(m_reverse, &QCheckBox::toggled, this,
            [this](bool on) { m_opt.reverse = on; });
    lay->addWidget(m_reverse);

    // ---- 色彩管理（决策：ICC/渲染意图无 Qt 通道，落地 彩色/灰度+锐化） ----
    lay->addWidget(sectionLabel(qtTrId("色彩管理"), panel));
    auto* colorRow = new QHBoxLayout;
    const QStringList kColor{qtTrId("彩色"), qtTrId("灰度")};
    for (int i = 0; i < 2; ++i) {
        auto* seg = new QPushButton(kColor[i], panel);
        seg->setObjectName(QStringLiteral("printColor%1").arg(i));
        seg->setCheckable(true);
        seg->setChecked(i == (m_opt.grayscale ? 1 : 0));
        seg->setAutoDefault(false);
        connect(seg, &QPushButton::clicked, this, [this, i]() {
            m_opt.grayscale = (i == 1);
            for (int k = 0; k < m_colorSeg.size(); ++k)
                m_colorSeg[k]->setChecked(k == i);
            refreshAll();
        });
        m_colorSeg.push_back(seg);
        colorRow->addWidget(seg);
    }
    lay->addLayout(colorRow);
    auto* sharpenRow = new QHBoxLayout;
    sharpenRow->addWidget(new QLabel(qtTrId("打印锐化"), panel));
    const QStringList kSharpen{qtTrId("关"), qtTrId("标准"),
                               qtTrId("高")};
    for (int i = 0; i < 3; ++i) {
        auto* seg = new QPushButton(kSharpen[i], panel);
        seg->setObjectName(QStringLiteral("printSharpen%1").arg(i));
        seg->setCheckable(true);
        seg->setChecked(i == m_opt.sharpen);
        seg->setAutoDefault(false);
        connect(seg, &QPushButton::clicked, this, [this, i]() {
            m_opt.sharpen = i;
            for (int k = 0; k < m_sharpenSeg.size(); ++k)
                m_sharpenSeg[k]->setChecked(k == i);
            refreshAll();
        });
        m_sharpenSeg.push_back(seg);
        sharpenRow->addWidget(seg);
    }
    lay->addLayout(sharpenRow);

    // ---- 页面标记 ----
    lay->addWidget(sectionLabel(qtTrId("页面标记"), panel));
    m_markCrop = new QCheckBox(qtTrId("裁切标记"), panel);
    m_markCrop->setObjectName(QStringLiteral("printMarkCrop"));
    m_markCrop->setToolTip(qtTrId("可打印区四角对齐线"));
    m_markName = new QCheckBox(qtTrId("文件名"), panel);
    m_markName->setObjectName(QStringLiteral("printMarkName"));
    m_markNum = new QCheckBox(qtTrId("序号标签"), panel);
    m_markNum->setObjectName(QStringLiteral("printMarkNum"));
    m_markCrop->setChecked(m_opt.markCrop);
    m_markName->setChecked(m_opt.markName);
    m_markNum->setChecked(m_opt.markNum);
    for (QCheckBox* c : {m_markCrop, m_markName, m_markNum}) {
        connect(c, &QCheckBox::toggled, this, [this]() {
            m_opt.markCrop = m_markCrop->isChecked();
            m_opt.markName = m_markName->isChecked();
            m_opt.markNum = m_markNum->isChecked();
            refreshAll();
        });
        lay->addWidget(c);
    }

    // ---- 输出摘要 ----
    lay->addWidget(sectionLabel(qtTrId("输出摘要"), panel));
    auto* sumGrid = new QGridLayout;
    const auto addSum = [panel, sumGrid](int row, const QString& key,
                                         const QString& objName) {
        sumGrid->addWidget(new QLabel(key, panel), row, 0);
        auto* value = new QLabel(panel);
        value->setObjectName(objName);
        sumGrid->addWidget(value, row, 1);
        return value;
    };
    m_sumPaper  = addSum(0, qtTrId("纸张"), QStringLiteral("printSumPaper"));
    m_sumLayout = addSum(1, qtTrId("版式"), QStringLiteral("printSumLayout"));
    m_sumSheets = addSum(2, qtTrId("用纸"), QStringLiteral("printSumSheets"));
    m_sumTime   = addSum(3, qtTrId("预计耗时"), QStringLiteral("printSumTime"));
    lay->addLayout(sumGrid);
    auto* pagesRow = new QHBoxLayout;
    pagesRow->addWidget(new QLabel(qtTrId("总页数"), panel));
    m_sumPages = new QLabel(panel);
    m_sumPages->setObjectName(QStringLiteral("printSumPages"));
    QFont big = m_sumPages->font();
    big.setPointSize(big.pointSize() * 2);
    big.setBold(true);
    m_sumPages->setFont(big);
    pagesRow->addWidget(m_sumPages);
    pagesRow->addWidget(new QLabel(qtTrId("页"), panel));
    pagesRow->addStretch(1);
    lay->addLayout(pagesRow);
    lay->addStretch(1);

    scroll->setWidget(panel);
    return scroll;
}

QWidget* PrintPreviewDialog::buildFooter() {
    auto* bar = new QWidget(this);
    auto* lay = new QHBoxLayout(bar);
    lay->setContentsMargins(0, 0, 0, 0);

    auto* resetBtn = new QPushButton(qtTrId("恢复默认"), bar);
    resetBtn->setObjectName(QStringLiteral("printResetDefaults"));
    resetBtn->setAutoDefault(false);
    // F06 片2：恢复到 m_defaults（设置页「打印」默认值；无则出厂 Options{}）。
    connect(resetBtn, &QPushButton::clicked, this,
            [this]() { applyOptions(m_defaults); });

    auto* hint = new QLabel(
        qtTrId("预览与打印共用同一版式渲染 · 实际色彩以打印机为准"), bar);
    hint->setObjectName(QStringLiteral("printHint"));

    auto* cancelBtn = new QPushButton(qtTrId("取消"), bar);
    cancelBtn->setObjectName(QStringLiteral("printCancel"));
    cancelBtn->setAutoDefault(false);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    auto* printBtn = new QPushButton(qtTrId("打印"), bar);
    printBtn->setObjectName(QStringLiteral("printGo"));
    printBtn->setDefault(true);
    connect(printBtn, &QPushButton::clicked, this, [this]() { doPrint(); });

    auto* pdfBtn = new QPushButton(qtTrId("存为 PDF / 打印到文件…"), bar);
    pdfBtn->setObjectName(QStringLiteral("printSavePdf"));
    pdfBtn->setAutoDefault(false);
    connect(pdfBtn, &QPushButton::clicked, this,
            [this]() { onSavePdfClicked(); });

    lay->addWidget(resetBtn);
    lay->addWidget(hint, /*stretch=*/1);
    lay->addWidget(cancelBtn);
    lay->addWidget(printBtn);
    lay->addWidget(pdfBtn);
    return bar;
}

// ---- 几何与数据 --------------------------------------------------------

QSizeF PrintPreviewDialog::paperMm() const {
    const PaperSpec& spec = papers()[std::clamp(m_opt.paperIndex, 0,
                                                int(papers().size()) - 1)];
    return m_opt.landscape ? QSizeF(spec.hMm, spec.wMm)
                           : QSizeF(spec.wMm, spec.hMm);
}

QRectF PrintPreviewDialog::printableMm() const {
    const QSizeF paper = paperMm();
    if (m_opt.borderless)
        return QRectF(QPointF(0, 0), paper);
    return QRectF(m_opt.marginLeft, m_opt.marginTop,
                  paper.width() - m_opt.marginLeft - m_opt.marginRight,
                  paper.height() - m_opt.marginTop - m_opt.marginBottom);
}

QSize PrintPreviewDialog::gridForLayout() const {
    switch (m_opt.layout) {
    case LayoutMode::Single: return QSize(1, 1);
    case LayoutMode::NUp:    return nupGrid(m_opt.nupCount, m_opt.landscape);
    case LayoutMode::ContactSheet: {
        const QRectF area = printableMm();
        const int rows = contactSheetRows(area.height(), area.width(),
                                          m_opt.contactColumns, m_opt.gapMm);
        return QSize(m_opt.contactColumns, rows);
    }
    }
    return QSize(1, 1);
}

int PrintPreviewDialog::imagesPerPage() const {
    const QSize grid = gridForLayout();
    return std::max(1, grid.width() * grid.height());
}

int PrintPreviewDialog::totalPages() const {
    return pageCount(int(m_paths.size()), imagesPerPage());
}

QImage PrintPreviewDialog::imageAt(int index) {
    if (index < 0 || index >= m_paths.size()) return {};
    // 当前图优先用显示帧（旋转/翻转/动画帧所见即所得）。
    if (index == m_overrideIndex && !m_override.isNull()) return m_override;
    if (QImage* cached = m_imageCache.object(index)) return *cached;
    QImageReader reader(m_paths[index]);
    reader.setAutoTransform(true);   // 打印按 EXIF 显示朝向
    const QImage img = reader.read();
    if (!img.isNull()) {
        m_imageCache.insert(index, new QImage(img),
                            std::max<qsizetype>(1, img.sizeInBytes() / 1024));
    }
    return img;
}

// ---- 渲染（预览 / 打印共用） -------------------------------------------

void PrintPreviewDialog::renderPage(QPainter& p, const QRectF& paperRectPx,
                                    double pxPerMm, int pageIndex,
                                    bool forPrint) {
    const QRectF printable = printableMm();
    const auto mmToPx = [&](const QRectF& mm) {
        return QRectF(paperRectPx.left() + mm.left() * pxPerMm,
                      paperRectPx.top() + mm.top() * pxPerMm,
                      mm.width() * pxPerMm, mm.height() * pxPerMm);
    };
    const QRectF printablePx = mmToPx(printable);

    // 可打印区虚线（仅预览示意，打印不输出）。
    if (!forPrint && !m_opt.borderless) {
        QPen dashed(QColor(0xd6, 0x49, 0x9b, 160), 1, Qt::DashLine);
        p.setPen(dashed);
        p.setBrush(Qt::NoBrush);
        p.drawRect(printablePx);
    }

    // 裁切标记：可打印区四角对齐线（预览与打印一致输出）。
    if (m_opt.markCrop) {
        const double len = 5.0 * pxPerMm;   // 设计 13px @ 96dpi ≈ 3.4mm，取 5mm
        p.setPen(QPen(QColor(60, 66, 76, 190), std::max(1.0, pxPerMm * 0.2)));
        const QPointF corners[4] = {printablePx.topLeft(), printablePx.topRight(),
                                    printablePx.bottomLeft(),
                                    printablePx.bottomRight()};
        const int sx[4] = {1, -1, 1, -1};
        const int sy[4] = {1, 1, -1, -1};
        for (int i = 0; i < 4; ++i) {
            p.drawLine(corners[i], corners[i] + QPointF(sx[i] * len, 0));
            p.drawLine(corners[i], corners[i] + QPointF(0, sy[i] * len));
        }
    }

    const QSize grid = gridForLayout();
    const auto cells = cellRects(printable, grid.height(), grid.width(),
                                 m_opt.gapMm);
    const int per = imagesPerPage();

    QFont numFont = p.font();
    numFont.setPointSizeF(std::max(6.0, 2.6 * pxPerMm));   // ~10px @预览
    QFont nameFont = p.font();
    nameFont.setPointSizeF(std::max(5.0, 2.2 * pxPerMm));  // ~9px

    for (int c = 0; c < cells.size(); ++c) {
        const int imageIndex = pageIndex * per + c;
        if (imageIndex >= m_paths.size()) break;
        QImage img = imageAt(imageIndex);
        if (img.isNull()) continue;
        if (m_opt.grayscale)
            img = img.convertToFormat(QImage::Format_Grayscale8);
        if (m_opt.sharpen > 0 && forPrint)
            img = sharpened(img, m_opt.sharpen);

        // Actual 模式的物理尺寸取图像自带 DPI（预览与打印同源，所见即所得；
        // 无标签回退照片惯例 300dpi）。Codex review 高级项。
        const double imgDpi = img.dotsPerMeterX() > 1000
            ? img.dotsPerMeterX() * 0.0254 : 300.0;
        bool rotated = false;
        const QRectF targetMm = placeInCell(
            cells[c], img.size(), m_opt.scale, imgDpi, m_opt.customPercent,
            m_opt.centered, m_opt.rotateToFit, &rotated);
        if (targetMm.isEmpty()) continue;
        const QRectF cellPx = mmToPx(cells[c]);
        const QRectF targetPx = mmToPx(targetMm);

        p.save();
        p.setClipRect(cellPx);   // Fill/Actual 溢出裁到单元
        if (rotated) {
            p.translate(targetPx.center());
            p.rotate(90);
            const QRectF turned(-targetPx.height() / 2.0, -targetPx.width() / 2.0,
                                targetPx.height(), targetPx.width());
            p.drawImage(turned, img);
        } else {
            p.drawImage(targetPx, img);
        }
        p.restore();

        // 序号标签（左上，两位补零，白字深底）。
        if (m_opt.markNum) {
            p.save();
            p.setFont(numFont);
            const QString num =
                QStringLiteral("%1").arg(imageIndex + 1, 2, 10, QLatin1Char('0'));
            const QFontMetricsF fm(numFont);
            QRectF badge(cellPx.left() + pxPerMm, cellPx.top() + pxPerMm,
                         fm.horizontalAdvance(num) + pxPerMm * 2,
                         fm.height() + pxPerMm * 0.6);
            QPainterPath path;
            path.addRoundedRect(badge, pxPerMm, pxPerMm);
            p.fillPath(path, QColor(30, 34, 42, 158));
            p.setPen(Qt::white);
            p.drawText(badge, Qt::AlignCenter, num);
            p.restore();
        }
        // 文件名（单元底部，居中省略）。
        if (m_opt.markName) {
            p.save();
            p.setFont(nameFont);
            p.setPen(QColor(92, 99, 110));
            const QFontMetricsF fm(nameFont);
            const QString name = fm.elidedText(
                QFileInfo(m_paths[imageIndex]).fileName(), Qt::ElideMiddle,
                int(cellPx.width()));
            const QRectF nameRect(cellPx.left(), cellPx.bottom(),
                                  cellPx.width(), fm.height() + 2.0);
            p.drawText(nameRect, Qt::AlignHCenter | Qt::AlignTop, name);
            p.restore();
        }
    }
}

// ---- 联动刷新 ----------------------------------------------------------

void PrintPreviewDialog::refreshAll() {
    const PaperSpec& spec = papers()[std::clamp(m_opt.paperIndex, 0,
                                                int(papers().size()) - 1)];
    m_paperChip->setText(QStringLiteral("%1 · %2 × %3 mm · %4")
                             .arg(spec.name).arg(spec.wMm).arg(spec.hMm)
                             .arg(m_opt.landscape ? qtTrId("横向")
                                                  : qtTrId("纵向")));
    // 打印机状态行。
    const bool pdf = m_printerSel->currentText() == qtTrId("存为 PDF");
    m_printerStatus->setText(pdf
        ? qtTrId("虚拟打印机 · 输出 PDF 文件")
        : qtTrId("就绪"));

    // 版式行显隐。
    m_nupRow->setVisible(m_opt.layout == LayoutMode::NUp);
    m_columnsRow->setVisible(m_opt.layout == LayoutMode::ContactSheet);
    m_customRow->setVisible(m_opt.scale == ScaleMode::Custom);
    m_centered->setVisible(m_opt.scale != ScaleMode::Fill);
    // 无边距时边距输入不适用。
    for (QSpinBox* s : {m_mT, m_mL, m_mR, m_mB})
        s->setEnabled(!m_opt.borderless);

    const int pages = totalPages();
    m_page = std::clamp(m_page, 0, std::max(0, pages - 1));
    m_pageLabel->setText(qtTrId("第 %1 页 / 共 %2 页")
                             .arg(pages > 0 ? m_page + 1 : 0).arg(pages));
    m_firstBtn->setEnabled(m_page > 0);
    m_prevBtn->setEnabled(m_page > 0);
    m_nextBtn->setEnabled(m_page + 1 < pages);
    m_lastBtn->setEnabled(m_page + 1 < pages);

    // 摘要。
    m_sumPaper->setText(QStringLiteral("%1 · %2×%3mm")
                            .arg(spec.name).arg(spec.wMm).arg(spec.hMm));
    const QSize grid = gridForLayout();
    QString layoutText;
    switch (m_opt.layout) {
    case LayoutMode::Single:
        layoutText = qtTrId("单张 · 1 图/页");
        break;
    case LayoutMode::NUp:
        layoutText = qtTrId("多版 · %1 图/页").arg(m_opt.nupCount);
        break;
    case LayoutMode::ContactSheet:
        layoutText = qtTrId("联系表 · %1 × %2")
                         .arg(grid.width()).arg(grid.height());
        break;
    }
    m_sumLayout->setText(layoutText);
    m_sumSheets->setText(qtTrId("%1 张 照片纸")
                             .arg(pages * m_opt.copies));
    const int secs = estimateSeconds(pages, m_opt.layout) * m_opt.copies;
    m_sumTime->setText(secs >= 60
        ? qtTrId("~%1 分").arg((secs + 59) / 60)
        : qtTrId("~%1 秒").arg(secs));
    m_sumPages->setText(QString::number(pages));

    m_sheet->update();
}

void PrintPreviewDialog::goToPage(int page) {
    m_page = std::clamp(page, 0, std::max(0, totalPages() - 1));
    refreshAll();
}

void PrintPreviewDialog::applyMarginPreset(double mm) {
    m_syncingMargins = true;
    for (QSpinBox* s : {m_mT, m_mL, m_mR, m_mB}) s->setValue(int(mm));
    m_syncingMargins = false;
    m_opt.marginTop = m_opt.marginLeft = m_opt.marginRight
        = m_opt.marginBottom = mm;
    refreshAll();
}

// 把一整套选项灌入 m_opt 并同步所有控件（「恢复默认」复用；控件 setter 会
// 触发各自 lambda 回写 m_opt 单字段，因 m_opt 已先置为 o，回写值一致）。
void PrintPreviewDialog::applyOptions(const Options& src) {
    Options o = src;
    o.paperIndex = std::clamp(o.paperIndex, 0, int(papers().size()) - 1);
    m_opt = o;

    m_paperSel->setCurrentIndex(o.paperIndex);
    for (int k = 0; k < m_oriSeg.size(); ++k)
        m_oriSeg[k]->setChecked(k == (o.landscape ? 1 : 0));
    m_borderless->setChecked(o.borderless);
    const int layIdx = o.layout == LayoutMode::Single ? 0
                     : o.layout == LayoutMode::NUp ? 1 : 2;
    for (int k = 0; k < m_laySeg.size(); ++k)
        m_laySeg[k]->setChecked(k == layIdx);
    for (QPushButton* b : m_nupSeg)
        b->setChecked(b->text().toInt() == o.nupCount);
    m_columns->setValue(o.contactColumns);
    m_gap->setValue(int(o.gapMm));
    m_rotateToFit->setChecked(o.rotateToFit);
    const int scaleIdx = o.scale == ScaleMode::Fit ? 0
                       : o.scale == ScaleMode::Fill ? 1
                       : o.scale == ScaleMode::Actual ? 2 : 3;
    for (int k = 0; k < m_scaleSeg.size(); ++k)
        m_scaleSeg[k]->setChecked(k == scaleIdx);
    m_custom->setValue(int(o.customPercent));
    m_centered->setChecked(o.centered);
    // 边距：syncingMargins 包住四次 setValue，避免联动锁把不等值拉平；
    // 锁初值按四边是否对称决定（与构造一致）。
    m_syncingMargins = true;
    m_mT->setValue(int(std::lround(o.marginTop)));
    m_mL->setValue(int(std::lround(o.marginLeft)));
    m_mR->setValue(int(std::lround(o.marginRight)));
    m_mB->setValue(int(std::lround(o.marginBottom)));
    m_syncingMargins = false;
    // 归一到控件整数粒度，避免 m_opt 保留小数与 UI/渲染/options() 不一致
    // （syncingMargins 期间 lambda 不回写，须显式同步；Codex 复核）。
    m_opt.marginTop = m_mT->value();
    m_opt.marginLeft = m_mL->value();
    m_opt.marginRight = m_mR->value();
    m_opt.marginBottom = m_mB->value();
    m_marginLock->setChecked(o.marginTop == o.marginLeft
                             && o.marginTop == o.marginRight
                             && o.marginTop == o.marginBottom);
    m_copies->setValue(o.copies);
    m_collate->setChecked(o.collate);
    m_reverse->setChecked(o.reverse);
    for (int k = 0; k < m_colorSeg.size(); ++k)
        m_colorSeg[k]->setChecked(k == (o.grayscale ? 1 : 0));
    for (int k = 0; k < m_sharpenSeg.size(); ++k)
        m_sharpenSeg[k]->setChecked(k == o.sharpen);
    m_markCrop->setChecked(o.markCrop);
    m_markName->setChecked(o.markName);
    m_markNum->setChecked(o.markNum);
    m_page = 0;
    refreshAll();
}

// ---- 打印 / PDF --------------------------------------------------------

namespace {

// 打印共用：按选项配置 QPrinter 并渲染全部页。
bool renderToPrinter(PrintPreviewDialog* dlg, QPrinter& printer,
                     const PrintPreviewDialog::Options& opt, int pages,
                     const std::function<void(QPainter&, const QRectF&, double,
                                              int)>& renderPage) {
    if (pages <= 0) return false;
    printer.setColorMode(opt.grayscale ? QPrinter::GrayScale : QPrinter::Color);
    // 份数/逐份显式委托打印驱动（桌面惯例；驱动不支持时以其行为为准）。
    // PDF 虚拟输出多份无意义，强制单份。
    const bool isPdf = printer.outputFormat() == QPrinter::PdfFormat;
    printer.setCopyCount(isPdf ? 1 : opt.copies);
    printer.setCollateCopies(opt.collate);
    printer.setFullPage(true);   // 版式几何自管边距，纸面即画布
    Q_UNUSED(dlg);

    QPainter painter;
    if (!painter.begin(&printer)) return false;
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    bool first = true;
    for (int i = 0; i < pages; ++i) {
        const int page = opt.reverse ? pages - 1 - i : i;   // 倒序打印
        if (!first) printer.newPage();
        first = false;
        const QRectF paperRect = printer.paperRect(QPrinter::DevicePixel);
        const double pxPerMm = printer.resolution() / 25.4;
        renderPage(painter, paperRect, pxPerMm, page);
    }
    painter.end();
    return true;
}

}  // namespace

bool PrintPreviewDialog::exportPdfTo(const QString& filePath) {
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(filePath);
    const QSizeF paper = paperMm();
    printer.setPageSize(QPageSize(QSizeF(paper.width(), paper.height()),
                                  QPageSize::Millimeter));
    printer.setPageOrientation(QPageLayout::Portrait);   // 尺寸已含方向
    return renderToPrinter(
        this, printer, m_opt, totalPages(),
        [this](QPainter& p, const QRectF& rect, double pxPerMm, int page) {
            renderPage(p, rect, pxPerMm, page, /*forPrint=*/true);
        });
}

namespace {
// B11-06:打印机此刻的问题(按 Windows 报告的状态,网络打印机常报不全)。查不到 / 没问题为空。
QString printerProblem(const QString& printerName) {
#ifdef Q_OS_WIN
    HANDLE printer = nullptr;
    std::wstring name = printerName.toStdWString();
    if (!OpenPrinterW(name.data(), &printer, nullptr)) return {};
    DWORD needed = 0;
    GetPrinterW(printer, 2, nullptr, 0, &needed);
    QByteArray buffer(int(needed), 0);
    QString problem;
    if (needed && GetPrinterW(printer, 2, reinterpret_cast<LPBYTE>(buffer.data()), needed, &needed)) {
        const auto* info = reinterpret_cast<const PRINTER_INFO_2W*>(buffer.constData());
        const DWORD s = info->Status;
        if ((info->Attributes & PRINTER_ATTRIBUTE_WORK_OFFLINE) || (s & PRINTER_STATUS_OFFLINE))
            problem = qtTrId("脱机");
        else if (s & PRINTER_STATUS_PAPER_OUT) problem = qtTrId("缺纸");
        else if (s & PRINTER_STATUS_PAPER_JAM) problem = qtTrId("卡纸");
        else if (s & PRINTER_STATUS_DOOR_OPEN) problem = qtTrId("机盖没有合上");
        else if (s & PRINTER_STATUS_NO_TONER) problem = qtTrId("墨水或墨粉用完");
        else if (s & PRINTER_STATUS_USER_INTERVENTION) problem = qtTrId("需要在打印机上处理");
        else if (s & (PRINTER_STATUS_ERROR | PRINTER_STATUS_NOT_AVAILABLE)) problem = qtTrId("出错");
    }
    ClosePrinter(printer);
    return problem;
#else
    Q_UNUSED(printerName);
    return {};
#endif
}
}  // namespace

void PrintPreviewDialog::doPrint() {
    const QString printerName = m_printerSel->currentText();
    if (printerName == qtTrId("存为 PDF")) {
        onSavePdfClicked();
        return;
    }
    QPrinter printer(QPrinterInfo::printerInfo(printerName),
                     QPrinter::HighResolution);
    const QSizeF paper = paperMm();
    printer.setPageSize(QPageSize(QSizeF(paper.width(), paper.height()),
                                  QPageSize::Millimeter));
    printer.setPageOrientation(QPageLayout::Portrait);
    if (renderToPrinter(
            this, printer, m_opt, totalPages(),
            [this](QPainter& p, const QRectF& rect, double pxPerMm, int page) {
                renderPage(p, rect, pxPerMm, page, /*forPrint=*/true);
            })) {
        accept();
        return;
    }
#ifdef Q_OS_WIN
    const quint32 code = GetLastError();   // 紧跟失败的 StartDoc / EndPage,先取再做别的
#else
    const quint32 code = 0;
#endif
    if (totalPages() > 0)   // 没有页可打不是打印机的错
        showFailure(false, printerName, printerProblem(printerName), code);
}

namespace {
// 失败层:半透明遮罩 + 居中卡片;点遮罩空白处收起。
class FailureOverlay final : public QWidget {
public:
    using QWidget::QWidget;
    QFrame* card = nullptr;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const bool dark = palette().color(QPalette::Window).lightness() < 128;
        p.fillRect(rect(), QColor(0, 0, 0, dark ? 140 : 102));
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (card && !card->geometry().contains(e->pos())) hide();
    }
};
}  // namespace

void PrintPreviewDialog::showFailure(bool pdf, const QString& target, const QString& reason,
                                     quint32 code) {
    // 可能正从旧失败层里的「重试 / 换个位置」一路调进来:旧层延后删,不在它的信号里删自己。
    if (m_failOverlay) {
        m_failOverlay->hide();
        m_failOverlay->deleteLater();
    }
    auto* overlay = new FailureOverlay(this);
    m_failOverlay = overlay;
    overlay->setObjectName(QStringLiteral("printFailure"));
    overlay->setGeometry(rect());
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const QColor danger = dark ? QColor(0xFF, 0x7A, 0x5C) : QColor(0xC0, 0x39, 0x1B);
    const int fh = fontMetrics().height();
    auto* card = new QFrame(overlay);
    overlay->card = card;
    card->setObjectName(QStringLiteral("printFailureCard"));
    card->setStyleSheet(QStringLiteral("QFrame#printFailureCard { background: %1; border: 1px solid %2;"
                                       " border-radius: 10px; } QFrame#printFailureCard QLabel { background: transparent; }")
                            .arg(palette().color(QPalette::Base).name(), palette().color(QPalette::Mid).name()));
    card->setFixedWidth(qMax(360, fh * 29));
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(fh + 4, fh + 2, fh + 4, fh);
    lay->setSpacing(fh / 2 + 4);
    auto* row = new QHBoxLayout;
    row->setSpacing(fh * 3 / 4);
    auto* tile = new QLabel(QStringLiteral("!"), card);
    tile->setAlignment(Qt::AlignCenter);
    tile->setFixedSize(fh * 2, fh * 2);
    QColor soft = danger;
    soft.setAlpha(dark ? 46 : 30);
    tile->setStyleSheet(QStringLiteral("background: %1; color: %2; border-radius: 9px; font-weight: 700;")
                            .arg(soft.name(QColor::HexArgb), danger.name()));
    row->addWidget(tile, 0, Qt::AlignTop);
    auto* texts = new QVBoxLayout;
    texts->setSpacing(fh / 3);
    auto* title = new QLabel(pdf ? qtTrId("没能存为 PDF") : qtTrId("打印失败"), card);
    title->setObjectName(QStringLiteral("printFailureTitle"));
    QFont tf = title->font();
    tf.setBold(true);
    tf.setPixelSize(qRound(fh * 0.85));
    title->setFont(tf);
    auto* body = new QLabel(pdf
        ? qtTrId("无法写入「%1」。请换一个位置或文件名再试。").arg(QFileInfo(target).fileName())
        : !reason.isEmpty()
            ? qtTrId("打印机「%1」%2，没有发送任何页面。请检查打印机电源和连接后重试，或者先存为 PDF。")
                  .arg(target, reason)
            : qtTrId("打印机「%1」没有接受这次打印，没有发送任何页面。请检查打印机电源和连接后重试，或者先存为 PDF。")
                  .arg(target), card);
    body->setObjectName(QStringLiteral("printFailureBody"));
    body->setWordWrap(true);
    texts->addWidget(title);
    texts->addWidget(body);
    if (code != 0) {   // 设计:「Windows 返回：打印机脱机（0x0000079F）」,等宽小字
        const QString hex = QStringLiteral("%1").arg(code, 8, 16, QLatin1Char('0')).toUpper();
        auto* winCode = new QLabel(qtTrId("Windows 返回：%1（0x%2）")
                                       .arg(qt_error_string(int(code)).trimmed(), hex), card);
        winCode->setObjectName(QStringLiteral("printFailureCode"));
        winCode->setWordWrap(true);
        winCode->setTextInteractionFlags(Qt::TextSelectableByMouse);
        QFont mono = winCode->font();
        mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                          QStringLiteral("Consolas")});
        mono.setPixelSize(qRound(fh * 0.64));
        winCode->setFont(mono);
        winCode->setStyleSheet(QStringLiteral("color: %1;").arg(palette().color(QPalette::PlaceholderText).name()));
        texts->addWidget(winCode);
    }
    row->addLayout(texts, 1);
    lay->addLayout(row);
    auto* btns = new QHBoxLayout;
    btns->setSpacing(fh / 2);
    if (!pdf) {
        auto* settings = new QPushButton(qtTrId("打开打印机设置"), card);
        settings->setObjectName(QStringLiteral("printFailureSettings"));
        settings->setFlat(true);
        settings->setAutoDefault(false);
        connect(settings, &QPushButton::clicked, this, [] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:printers")));
        });
        btns->addWidget(settings);
    }
    btns->addStretch(1);
    auto* cancel = new QPushButton(qtTrId("取消"), card);
    cancel->setObjectName(QStringLiteral("printFailureCancel"));
    cancel->setAutoDefault(false);
    connect(cancel, &QPushButton::clicked, overlay, &QWidget::hide);
    btns->addWidget(cancel);
    auto* savePdf = new QPushButton(pdf ? qtTrId("换个位置…") : qtTrId("存为 PDF…"), card);
    savePdf->setObjectName(QStringLiteral("printFailurePdf"));
    savePdf->setAutoDefault(false);
    connect(savePdf, &QPushButton::clicked, this, [this] {
        m_failOverlay->hide();
        onSavePdfClicked();
    });
    btns->addWidget(savePdf);
    if (!pdf) {
        auto* retry = new QPushButton(qtTrId("重试"), card);
        retry->setObjectName(QStringLiteral("printFailureRetry"));
        retry->setDefault(true);
        connect(retry, &QPushButton::clicked, this, [this] {
            m_failOverlay->hide();
            doPrint();
        });
        btns->addWidget(retry);
        retry->setFocus();
    } else {
        savePdf->setDefault(true);
        savePdf->setFocus();
    }
    lay->addLayout(btns);
    card->adjustSize();
    card->move((overlay->width() - card->width()) / 2, (overlay->height() - card->height()) / 3);
    overlay->show();
    overlay->raise();
}

void PrintPreviewDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    if (auto* overlay = static_cast<FailureOverlay*>(m_failOverlay)) {
        overlay->setGeometry(rect());
        if (overlay->card)
            overlay->card->move((overlay->width() - overlay->card->width()) / 2,
                                (overlay->height() - overlay->card->height()) / 3);
    }
}

void PrintPreviewDialog::onSavePdfClicked() {
    const QString suggested = m_paths.isEmpty()
        ? QStringLiteral("print.pdf")
        : QFileInfo(m_paths.first()).dir().absoluteFilePath(
              QStringLiteral("print.pdf"));
    const QString path = QFileDialog::getSaveFileName(
        this, qtTrId("存为 PDF / 打印到文件"), suggested,
        QStringLiteral("PDF (*.pdf)"));
    if (path.isEmpty()) return;
    if (exportPdfTo(path)) accept();
    else if (totalPages() > 0) showFailure(true, path);
}

}  // namespace janus::ui
