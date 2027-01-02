#include "janus/uikit/InlineAnnotationBar.h"

#include "janus/base/ConfigStore.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include "janus/uikit/ThemeTokens.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QFontInfo>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace janus::uikit {

namespace {

struct ToolMeta {
    VectorAnnotationType type;
    const char*          objectName;
    const char*          iconId;
    QString              label;
    const char*          shortcutHint;
};

QVector<ToolMeta> buildToolMetas() {
    return {
        {VectorAnnotationType::Rect,         "inlineToolRect",      "square",    qtTrId("矩形"),     "R"},
        {VectorAnnotationType::Ellipse,      "inlineToolEllipse",   "circle",    qtTrId("椭圆"),     "O"},
        {VectorAnnotationType::Arrow,        "inlineToolArrow",     "arrow-ur",  qtTrId("箭头"),     "A"},
        {VectorAnnotationType::Line,         "inlineToolLine",      "line",      qtTrId("直线"),     "L"},
        {VectorAnnotationType::Freehand,     "inlineToolFreehand",  "annotate",  qtTrId("画笔"),     "P"},
        {VectorAnnotationType::Highlight,    "inlineToolHighlight", "highlight", qtTrId("荧光笔"),   "H"},
        {VectorAnnotationType::Text,         "inlineToolText",      "type",      qtTrId("文字"),     "T"},
        {VectorAnnotationType::StepNumber,   "inlineToolStep",      "number",    qtTrId("步骤序号"), "N"},
        {VectorAnnotationType::Mosaic,       "inlineToolMosaic",    "mosaic",    qtTrId("马赛克"),   "M"},
        {VectorAnnotationType::GaussianBlur, "inlineToolBlur",      "droplet",   qtTrId("高斯模糊"), "B"},
    };
}

QFrame* makeVerticalSep(QWidget* parent) {
    auto* sep = new QFrame(parent);
    sep->setProperty("janusInlineSep", true);
    sep->setFixedSize(1, 18);
    return sep;
}

QIcon makeDotIcon(int diameterPx, const QColor& color) {
    QPixmap pm(18, 18);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    const qreal r = diameterPx / 2.0;
    p.drawEllipse(QPointF(9.0, 9.0), r, r);
    return QIcon(pm);
}

int presetIndexForStyle(VectorAnnotationType type, const VectorToolStyle& style) {
    if (type == VectorAnnotationType::Text
        || type == VectorAnnotationType::StepNumber
        || type == VectorAnnotationType::Callout) {
        if (style.fontPointSize <= 16) return 0;
        if (style.fontPointSize <= 24) return 1;
        return 2;
    }
    if (type == VectorAnnotationType::Mosaic
        || type == VectorAnnotationType::GaussianBlur) {
        if (style.blurStrength <= 8) return 0;
        if (style.blurStrength <= 18) return 1;
        return 2;
    }
    if (style.lineWidth <= 2) return 0;
    if (style.lineWidth <= 5) return 1;
    return 2;
}

void applyPresetToStyle(VectorAnnotationType type, int presetIdx, VectorToolStyle& style) {
    const int idx = std::clamp(presetIdx, 0, 2);
    if (type == VectorAnnotationType::Text
        || type == VectorAnnotationType::StepNumber
        || type == VectorAnnotationType::Callout) {
        constexpr int kFonts[3] = {14, 20, 30};
        style.fontPointSize = kFonts[idx];
        return;
    }
    if (type == VectorAnnotationType::Mosaic
        || type == VectorAnnotationType::GaussianBlur) {
        constexpr int kBlurs[3] = {6, 14, 26};
        style.blurStrength = kBlurs[idx];
        return;
    }
    constexpr int kWidths[3] = {2, 4, 8};
    style.lineWidth = kWidths[idx];
}

}  // namespace

InlineAnnotationBar::InlineAnnotationBar(QWidget* parent, janus::base::IConfigStore* config)
    : QWidget(parent), m_config(config) {
    setObjectName(QStringLiteral("inlineAnnotationBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);

    m_baseFontPx = std::max(6, QFontInfo(font()).pixelSize());

    auto* root = new QVBoxLayout(this);
    m_rootLay = root;
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);

    // ---- Row 1: Primary tool & action bar ----
    m_mainCard = new QWidget(this);
    m_mainCard->setObjectName(QStringLiteral("inlineBarMainCard"));
    m_mainCard->setAttribute(Qt::WA_StyledBackground, true);
    m_mainCard->setFocusPolicy(Qt::NoFocus);
    auto* mainLay = new QHBoxLayout(m_mainCard);
    m_mainLay = mainLay;
    mainLay->setContentsMargins(6, 4, 6, 4);
    mainLay->setSpacing(2);

    const QVector<ToolMeta> metas = buildToolMetas();
    m_toolEntries.reserve(metas.size());
    for (const ToolMeta& meta : metas) {
        auto* btn = new QToolButton(m_mainCard);
        btn->setObjectName(QString::fromLatin1(meta.objectName));
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setCheckable(true);
        btn->setFixedSize(30, 28);
        btn->setIconSize(QSize(16, 16));
        btn->setCursor(Qt::PointingHandCursor);
        const QString tip = QStringLiteral("%1 (%2)").arg(meta.label, QLatin1String(meta.shortcutHint));
        btn->setToolTip(tip);
        btn->setAccessibleName(tip);
        connect(btn, &QToolButton::clicked, this, [this, t = meta.type] {
            if (m_activeTool.has_value() && *m_activeTool == t)
                setActiveTool(std::nullopt);
            else
                setActiveTool(t);
        });
        mainLay->addWidget(btn);
        m_toolEntries.push_back(ToolEntry{meta.type, btn, QString::fromLatin1(meta.iconId)});
    }

    mainLay->addSpacing(3);
    m_separators.push_back(makeVerticalSep(m_mainCard));
    mainLay->addWidget(m_separators.last());
    mainLay->addSpacing(3);

    const auto makeIconBtn = [&](const char* objName, const QString& label, const char* keyHint) {
        auto* btn = new QToolButton(m_mainCard);
        btn->setObjectName(QString::fromLatin1(objName));
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setFixedSize(30, 28);
        btn->setIconSize(QSize(16, 16));
        btn->setCursor(Qt::PointingHandCursor);
        const QString tip = (keyHint && *keyHint)
            ? QStringLiteral("%1 (%2)").arg(label, QLatin1String(keyHint))
            : label;
        btn->setToolTip(tip);
        btn->setAccessibleName(tip);
        return btn;
    };

    m_undoBtn = makeIconBtn("inlineUndoBtn", qtTrId("撤销"), "Ctrl+Z");
    m_undoBtn->setEnabled(false);
    connect(m_undoBtn, &QToolButton::clicked, this, &InlineAnnotationBar::undoRequested);
    mainLay->addWidget(m_undoBtn);

    m_redoBtn = makeIconBtn("inlineRedoBtn", qtTrId("重做"), "Ctrl+Y");
    m_redoBtn->setEnabled(false);
    connect(m_redoBtn, &QToolButton::clicked, this, &InlineAnnotationBar::redoRequested);
    mainLay->addWidget(m_redoBtn);

    mainLay->addSpacing(3);
    m_separators.push_back(makeVerticalSep(m_mainCard));
    mainLay->addWidget(m_separators.last());
    mainLay->addSpacing(3);

    m_windowShadowBtn = makeIconBtn(
        "inlineWindowShadowBtn", qtTrId("独立窗口捕获 · 圆角与阴影"), "S");
    m_windowShadowBtn->setCheckable(true);
    m_windowShadowBtn->setVisible(false);
    connect(m_windowShadowBtn, &QToolButton::clicked, this, [this] {
        emit actionTriggered(InlineBarAction::WindowShadow);
    });
    mainLay->addWidget(m_windowShadowBtn);

    m_scrollBtn = makeIconBtn("inlineScrollBtn", qtTrId("滚动长截图"), "Ctrl+G");
    m_scrollBtn->setVisible(false);
    connect(m_scrollBtn, &QToolButton::clicked, this, [this] {
        emit actionTriggered(InlineBarAction::ScrollCapture);
    });
    mainLay->addWidget(m_scrollBtn);

    m_ocrBtn = makeIconBtn("inlineOcrBtn", qtTrId("识别文字 / 二维码"), "Ctrl+O");
    m_ocrBtn->setCheckable(true);
    m_ocrBtn->setVisible(false);
    connect(m_ocrBtn, &QToolButton::clicked, this, [this] {
        emit actionTriggered(InlineBarAction::RecognizeOcrQr);
    });
    mainLay->addWidget(m_ocrBtn);

    m_pinBtn = makeIconBtn("inlinePinBtn", qtTrId("置顶贴图"), "Ctrl+T");
    connect(m_pinBtn, &QToolButton::clicked, this, [this] {
        emit actionTriggered(InlineBarAction::Pin);
    });
    mainLay->addWidget(m_pinBtn);

    m_saveBtn = makeIconBtn("inlineSaveBtn", qtTrId("另存为"), "Ctrl+S");
    connect(m_saveBtn, &QToolButton::clicked, this, [this] {
        emit actionTriggered(InlineBarAction::Save);
    });
    mainLay->addWidget(m_saveBtn);

    m_viewerBtn = makeIconBtn("inlineViewerBtn", qtTrId("在看图器中打开"), "");
    connect(m_viewerBtn, &QToolButton::clicked, this, [this] {
        emit actionTriggered(InlineBarAction::OpenViewer);
    });
    mainLay->addWidget(m_viewerBtn);

    m_cancelBtn = makeIconBtn("inlineCancelBtn", qtTrId("取消"), "Esc");
    connect(m_cancelBtn, &QToolButton::clicked, this, [this] {
        emit actionTriggered(InlineBarAction::Cancel);
    });
    mainLay->addWidget(m_cancelBtn);

    m_copyBtn = new QToolButton(m_mainCard);
    m_copyBtn->setObjectName(QStringLiteral("inlineCopyBtn"));
    m_copyBtn->setFocusPolicy(Qt::NoFocus);
    m_copyBtn->setProperty("janusInlinePrimary", true);
    m_copyBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_copyBtn->setText(qtTrId("完成"));
    m_copyBtn->setFixedHeight(28);
    m_copyBtn->setIconSize(QSize(15, 15));
    m_copyBtn->setCursor(Qt::PointingHandCursor);
    m_copyBtn->setToolTip(qtTrId("复制 PNG 并完成 (Enter / Ctrl+C)"));
    m_copyBtn->setAccessibleName(qtTrId("复制 PNG 并完成"));
    connect(m_copyBtn, &QToolButton::clicked, this, [this] {
        emit actionTriggered(InlineBarAction::CopyDone);
    });
    mainLay->addWidget(m_copyBtn);

    root->addWidget(m_mainCard, 0, Qt::AlignRight);

    // ---- Row 2: Contextual style sub-bar ----
    m_styleCard = new QWidget(this);
    m_styleCard->setObjectName(QStringLiteral("inlineBarStyleCard"));
    m_styleCard->setAttribute(Qt::WA_StyledBackground, true);
    m_styleCard->setFocusPolicy(Qt::NoFocus);
    auto* styleLay = new QHBoxLayout(m_styleCard);
    m_styleLay = styleLay;
    styleLay->setContentsMargins(8, 4, 8, 4);
    styleLay->setSpacing(4);

    const struct { const char* name; QString tip; } kSizes[3] = {
        {"inlineSizeSmall", qtTrId("细 / 小")},
        {"inlineSizeMed",   qtTrId("中")},
        {"inlineSizeLarge", qtTrId("粗 / 大")},
    };
    for (int i = 0; i < 3; ++i) {
        auto* sb = new QToolButton(m_styleCard);
        sb->setObjectName(QString::fromLatin1(kSizes[i].name));
        sb->setFocusPolicy(Qt::NoFocus);
        sb->setCheckable(true);
        sb->setFixedSize(24, 24);
        sb->setIconSize(QSize(18, 18));
        sb->setCursor(Qt::PointingHandCursor);
        sb->setToolTip(kSizes[i].tip);
        sb->setAccessibleName(kSizes[i].tip);
        connect(sb, &QToolButton::clicked, this, [this, i] {
            applyPresetToStyle(effectiveStyleType(), i, m_style);
            refreshStyleControls();
            persistAndEmitStyle();
        });
        m_sizeButtons.push_back(sb);
        styleLay->addWidget(sb);
    }

    m_optionBtn = new QPushButton(m_styleCard);
    m_optionBtn->setObjectName(QStringLiteral("inlineOptionToggle"));
    m_optionBtn->setFocusPolicy(Qt::NoFocus);
    m_optionBtn->setFixedHeight(22);
    m_optionBtn->setCursor(Qt::PointingHandCursor);
    connect(m_optionBtn, &QPushButton::clicked, this, [this] {
        const VectorAnnotationType t = effectiveStyleType();
        if (t == VectorAnnotationType::Rect || t == VectorAnnotationType::Ellipse) {
            if (m_style.fillMode == VectorFillMode::None)
                m_style.fillMode = VectorFillMode::Translucent;
            else if (m_style.fillMode == VectorFillMode::Translucent)
                m_style.fillMode = VectorFillMode::Solid;
            else
                m_style.fillMode = VectorFillMode::None;
        } else if (t == VectorAnnotationType::Arrow) {
            m_style.arrowCap = (m_style.arrowCap == VectorArrowCap::Single)
                ? VectorArrowCap::Both
                : VectorArrowCap::Single;
        } else if (t == VectorAnnotationType::Text) {
            m_style.textBackplate = !m_style.textBackplate;
        }
        refreshStyleControls();
        persistAndEmitStyle();
    });
    styleLay->addWidget(m_optionBtn);

    struct SwatchSpec { QColor color; QString label; };
    const SwatchSpec kSwatches[] = {
        {QColor(0xE8, 0x48, 0x3C), qtTrId("红色")},
        {QColor(0xF2, 0xA9, 0x3B), qtTrId("橙色")},
        {QColor(0xF2, 0xC3, 0x4A), qtTrId("黄色")},
        {QColor(0x36, 0xB3, 0x7E), qtTrId("绿色")},
        {QColor(0x2E, 0xA8, 0xD8), qtTrId("青蓝")},
        {QColor(0xD6, 0x49, 0x9B), qtTrId("品红")},
        {QColor(0xFF, 0xFF, 0xFF), qtTrId("白色")},
        {QColor(0x1D, 0x23, 0x30), qtTrId("深墨")},
    };
    styleLay->addSpacing(4);
    int swIdx = 0;
    for (const SwatchSpec& sw : kSwatches) {
        auto* b = new QPushButton(m_styleCard);
        b->setObjectName(QStringLiteral("inlineSwatch%1").arg(swIdx++));
        b->setFocusPolicy(Qt::NoFocus);
        b->setCheckable(true);
        b->setFixedSize(18, 18);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(sw.label);
        b->setAccessibleName(sw.label);
        connect(b, &QPushButton::clicked, this, [this, col = sw.color] {
            m_style.color = col;
            refreshStyleControls();
            persistAndEmitStyle();
        });
        m_swatchButtons.push_back(b);
        m_swatchColors.push_back(sw.color);
        styleLay->addWidget(b);
    }

    m_styleCard->hide();
    root->addWidget(m_styleCard, 0, Qt::AlignRight);

    applyTheme();
    refreshStyleControls();
}

InlineAnnotationBar::~InlineAnnotationBar() = default;

void InlineAnnotationBar::setUiScale(qreal scale) {
    const qreal clamped = std::clamp(scale, 0.35, 3.0);
    if (qFuzzyCompare(clamped, m_uiScale))
        return;
    m_uiScale = clamped;
    relayoutForScale();
    applyTheme();
    refreshStyleControls();
    adjustSize();
    update();
}

void InlineAnnotationBar::relayoutForScale() {
    const qreal s = m_uiScale;
    const auto px = [s](int v) { return std::max(1, qRound(v * s)); };
    const QSize tool(px(30), px(28));
    const QSize toolIcon(px(16), px(16));
    for (const ToolEntry& te : m_toolEntries) {
        te.button->setFixedSize(tool);
        te.button->setIconSize(toolIcon);
    }
    for (QToolButton* b : {m_undoBtn, m_redoBtn, m_windowShadowBtn, m_scrollBtn, m_ocrBtn,
                           m_pinBtn, m_saveBtn, m_viewerBtn, m_cancelBtn}) {
        if (!b) continue;
        b->setFixedSize(tool);
        b->setIconSize(toolIcon);
    }
    for (QFrame* sep : m_separators)
        sep->setFixedSize(1, px(18));
    if (m_copyBtn) {
        m_copyBtn->setFixedHeight(px(28));
        m_copyBtn->setIconSize(QSize(px(15), px(15)));
    }
    for (QToolButton* sb : m_sizeButtons) {
        sb->setFixedSize(px(24), px(24));
        sb->setIconSize(QSize(px(18), px(18)));
    }
    if (m_optionBtn)
        m_optionBtn->setFixedHeight(px(22));
    for (QPushButton* b : m_swatchButtons)
        b->setFixedSize(px(18), px(18));
    if (m_mainLay) {
        m_mainLay->setContentsMargins(px(6), px(4), px(6), px(4));
        m_mainLay->setSpacing(px(2));
    }
    if (m_styleLay) {
        m_styleLay->setContentsMargins(px(8), px(4), px(8), px(4));
        m_styleLay->setSpacing(px(4));
    }
    if (m_rootLay)
        m_rootLay->setSpacing(px(6));
    QFont f = font();
    f.setPixelSize(std::max(6, qRound(m_baseFontPx * s)));
    setFont(f);
}

void InlineAnnotationBar::setConfigStore(janus::base::IConfigStore* config) {
    m_config = config;
    if (m_activeTool.has_value()) {
        m_style = VectorToolStyle::loadForTool(m_config, *m_activeTool);
        refreshStyleControls();
    }
}

VectorAnnotationType InlineAnnotationBar::effectiveStyleType() const noexcept {
    if (m_selectedItemType.has_value())
        return *m_selectedItemType;
    if (m_activeTool.has_value())
        return *m_activeTool;
    return VectorAnnotationType::Rect;
}

void InlineAnnotationBar::setActiveTool(std::optional<VectorAnnotationType> tool) {
    if (m_activeTool == tool)
        return;
    m_activeTool = tool;
    for (const ToolEntry& te : m_toolEntries) {
        const QSignalBlocker blocker(te.button);
        te.button->setChecked(m_activeTool.has_value() && *m_activeTool == te.type);
    }
    if (m_activeTool.has_value()) {
        m_selectedItemType.reset();
        m_style = VectorToolStyle::loadForTool(m_config, *m_activeTool);
    }
    refreshStyleControls();
    adjustSize();
    emit activeToolChanged(m_activeTool);
}

void InlineAnnotationBar::syncStyleFromSelectedItem(const VectorAnnotationItem* item) {
    if (!item) {
        m_selectedItemType.reset();
        if (m_activeTool.has_value())
            m_style = VectorToolStyle::loadForTool(m_config, *m_activeTool);
        refreshStyleControls();
        adjustSize();
        return;
    }

    m_selectedItemType = item->type;
    m_style.color         = item->color;
    m_style.lineWidth     = item->lineWidth;
    m_style.opacity       = item->opacity;
    m_style.fillMode      = item->fillMode;
    m_style.arrowCap      = item->arrowCap;
    m_style.fontPointSize = item->fontPointSize;
    m_style.textBackplate = item->textBackplate;
    m_style.blurStrength  = item->blurStrength;
    refreshStyleControls();
    adjustSize();
}

void InlineAnnotationBar::setUndoRedoEnabled(bool canUndo, bool canRedo) {
    if (m_undoBtn) m_undoBtn->setEnabled(canUndo);
    if (m_redoBtn) m_redoBtn->setEnabled(canRedo);
}

void InlineAnnotationBar::setActionVisible(InlineBarAction action, bool visible) {
    switch (action) {
    case InlineBarAction::WindowShadow:   if (m_windowShadowBtn) m_windowShadowBtn->setVisible(visible); break;
    case InlineBarAction::ScrollCapture:  if (m_scrollBtn) m_scrollBtn->setVisible(visible); break;
    case InlineBarAction::RecognizeOcrQr: if (m_ocrBtn)    m_ocrBtn->setVisible(visible); break;
    case InlineBarAction::Pin:            if (m_pinBtn)    m_pinBtn->setVisible(visible); break;
    case InlineBarAction::Save:           if (m_saveBtn)   m_saveBtn->setVisible(visible); break;
    case InlineBarAction::OpenViewer:     if (m_viewerBtn) m_viewerBtn->setVisible(visible); break;
    case InlineBarAction::Cancel:         if (m_cancelBtn) m_cancelBtn->setVisible(visible); break;
    case InlineBarAction::CopyDone:       if (m_copyBtn)   m_copyBtn->setVisible(visible); break;
    }
    adjustSize();
}

void InlineAnnotationBar::setWindowShadowChecked(bool checked) {
    if (!m_windowShadowBtn)
        return;
    const QSignalBlocker blocker(m_windowShadowBtn);
    m_windowShadowBtn->setChecked(checked);
}

bool InlineAnnotationBar::isWindowShadowChecked() const noexcept {
    return m_windowShadowBtn && m_windowShadowBtn->isChecked();
}

void InlineAnnotationBar::setRecognizeOcrChecked(bool checked) {
    if (!m_ocrBtn)
        return;
    const QSignalBlocker blocker(m_ocrBtn);
    m_ocrBtn->setChecked(checked);
}

bool InlineAnnotationBar::isRecognizeOcrChecked() const noexcept {
    return m_ocrBtn && m_ocrBtn->isChecked();
}

void InlineAnnotationBar::placeAroundRect(const QRect& targetRect, const QRect& screenBounds) {
    adjustSize();
    const QSize sz = sizeHint().expandedTo(minimumSizeHint());
    resize(sz);

    const QRect bounds = screenBounds.isEmpty() ? targetRect : screenBounds;
    int x = targetRect.right() - sz.width() + 1;
    x = std::clamp(x, bounds.left() + 4, std::max(bounds.left() + 4, bounds.right() - sz.width() - 3));

    int y = targetRect.bottom() + 8;
    if (y + sz.height() > bounds.bottom() - 4) {
        const int aboveY = targetRect.top() - 8 - sz.height();
        if (aboveY >= bounds.top() + 4) {
            y = aboveY;
        } else {
            y = std::max(bounds.top() + 4, targetRect.bottom() - sz.height() - 8);
        }
    }
    move(x, y);
}

void InlineAnnotationBar::persistAndEmitStyle() {
    const VectorAnnotationType t = effectiveStyleType();
    VectorToolStyle::saveForTool(m_config, t, m_style);
    emit styleChanged(m_style);
}

void InlineAnnotationBar::refreshStyleControls() {
    const bool showStyle = m_activeTool.has_value() || m_selectedItemType.has_value();
    m_styleCard->setVisible(showStyle);
    if (!showStyle)
        return;

    const VectorAnnotationType t = effectiveStyleType();
    const int activePreset = presetIndexForStyle(t, m_style);
    for (int i = 0; i < m_sizeButtons.size(); ++i) {
        const QSignalBlocker blocker(m_sizeButtons[i]);
        m_sizeButtons[i]->setChecked(i == activePreset);
    }

    if (t == VectorAnnotationType::Rect || t == VectorAnnotationType::Ellipse) {
        m_optionBtn->setVisible(true);
        switch (m_style.fillMode) {
        case VectorFillMode::None:        m_optionBtn->setText(qtTrId("描边")); break;
        case VectorFillMode::Translucent: m_optionBtn->setText(qtTrId("半透")); break;
        case VectorFillMode::Solid:       m_optionBtn->setText(qtTrId("实心")); break;
        }
        m_optionBtn->setToolTip(qtTrId("切换填充模式"));
        m_optionBtn->setAccessibleName(qtTrId("切换填充模式"));
    } else if (t == VectorAnnotationType::Arrow) {
        m_optionBtn->setVisible(true);
        m_optionBtn->setText(m_style.arrowCap == VectorArrowCap::Both ? qtTrId("双向") : qtTrId("单向"));
        m_optionBtn->setToolTip(qtTrId("切换单向或双向箭头"));
        m_optionBtn->setAccessibleName(qtTrId("切换单向或双向箭头"));
    } else if (t == VectorAnnotationType::Text) {
        m_optionBtn->setVisible(true);
        m_optionBtn->setText(m_style.textBackplate ? qtTrId("底板:开") : qtTrId("底板:关"));
        m_optionBtn->setToolTip(qtTrId("切换文字衬底背景板"));
        m_optionBtn->setAccessibleName(qtTrId("切换文字衬底背景板"));
    } else {
        m_optionBtn->setVisible(false);
    }

    const bool usesColor = (t != VectorAnnotationType::Mosaic
                            && t != VectorAnnotationType::GaussianBlur);
    for (int i = 0; i < m_swatchButtons.size(); ++i) {
        m_swatchButtons[i]->setVisible(usesColor);
        const QSignalBlocker blocker(m_swatchButtons[i]);
        m_swatchButtons[i]->setChecked(usesColor && m_swatchColors[i].rgb() == m_style.color.rgb());
    }
}

void InlineAnnotationBar::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange
        || event->type() == QEvent::StyleChange) {
        applyTheme();
    }
}

void InlineAnnotationBar::applyTheme() {
    if (m_applyingTheme)
        return;
    const QScopedValueRollback guard(m_applyingTheme, true);

    const auto mode = janus::plugin::themeMode();
    const QColor accent    = chromeColor(ChromeToken::OverlayAccent, mode);
    const QColor accentInk = chromeColor(ChromeToken::OverlayAccentInk, mode);
    const QColor lightInk(0xF2, 0xF2, 0xF4);
    const QColor disabledInk(0x76, 0x7A, 0x84);

    // Icons are SVG-rendered at the scaled LOGICAL size and tagged with this window's DPR so
    // they stay crisp at the monitor's physical size (16 device px on a 100% monitor even when
    // the overlay itself is laid out at 175%).
    const auto px = [s = m_uiScale](int v) { return std::max(1, qRound(v * s)); };
    const qreal dpr = devicePixelRatioF() > 0.0 ? devicePixelRatioF() : 1.0;
    const int iconPx = px(16);

    for (const ToolEntry& te : m_toolEntries) {
        te.button->setIcon(IconRepository::icon(te.iconId, lightInk, iconPx, dpr));
    }
    if (m_undoBtn)         m_undoBtn->setIcon(IconRepository::icon(QStringLiteral("undo"), lightInk, iconPx, dpr));
    if (m_redoBtn)         m_redoBtn->setIcon(IconRepository::icon(QStringLiteral("redo"), lightInk, iconPx, dpr));
    if (m_windowShadowBtn) m_windowShadowBtn->setIcon(IconRepository::icon(QStringLiteral("window-shadow"), lightInk, iconPx, dpr));
    if (m_scrollBtn)       m_scrollBtn->setIcon(IconRepository::icon(QStringLiteral("split"), lightInk, iconPx, dpr));
    if (m_ocrBtn)    m_ocrBtn->setIcon(IconRepository::icon(QStringLiteral("ocr"), lightInk, iconPx, dpr));
    if (m_pinBtn)    m_pinBtn->setIcon(IconRepository::icon(QStringLiteral("pin"), lightInk, iconPx, dpr));
    if (m_saveBtn)   m_saveBtn->setIcon(IconRepository::icon(QStringLiteral("save"), lightInk, iconPx, dpr));
    if (m_viewerBtn) m_viewerBtn->setIcon(IconRepository::icon(QStringLiteral("image"), lightInk, iconPx, dpr));
    if (m_cancelBtn) m_cancelBtn->setIcon(IconRepository::icon(QStringLiteral("close"), lightInk, iconPx, dpr));
    if (m_copyBtn)   m_copyBtn->setIcon(IconRepository::icon(QStringLiteral("check"), accentInk, px(15), dpr));

    constexpr int kDotSizes[3] = {4, 7, 11};
    for (int i = 0; i < m_sizeButtons.size() && i < 3; ++i) {
        m_sizeButtons[i]->setIcon(makeDotIcon(std::max(2, qRound(kDotSizes[i] * m_uiScale)), lightInk));
    }

    for (int i = 0; i < m_swatchButtons.size(); ++i) {
        m_swatchButtons[i]->setStyleSheet(QStringLiteral(
            "QPushButton { background:%1; border-radius:4px; border:1px solid rgba(255,255,255,0.28); padding:0; }"
            "QPushButton:checked { border:2px solid %2; }")
            .arg(m_swatchColors[i].name(), accent.name()));
    }

    const QColor activeBg(accent.red(), accent.green(), accent.blue(), 64);
    const QString qss = QStringLiteral(
        "QWidget#inlineAnnotationBar { background:transparent; }"
        "QWidget#inlineBarMainCard, QWidget#inlineBarStyleCard {"
        " background:rgba(18, 20, 24, 238); border:1px solid rgba(255, 255, 255, 36); border-radius:10px; }"
        "QFrame[janusInlineSep=\"true\"] { background:rgba(255, 255, 255, 38); border:none; }"
        "QWidget#inlineBarMainCard QToolButton, QWidget#inlineBarStyleCard QToolButton {"
        " background:transparent; color:%1; border:1px solid transparent; border-radius:6px; padding:2px; }"
        "QWidget#inlineBarMainCard QToolButton:hover, QWidget#inlineBarStyleCard QToolButton:hover {"
        " background:rgba(255, 255, 255, 28); }"
        "QWidget#inlineBarMainCard QToolButton:checked, QWidget#inlineBarStyleCard QToolButton:checked {"
        " background:%2; border:1px solid %3; }"
        "QWidget#inlineBarMainCard QToolButton:disabled {"
        " color:%4; opacity:0.45; }"
        "QWidget#inlineBarMainCard QToolButton[janusInlinePrimary=\"true\"] {"
        " background:%3; color:%5; font-weight:600; padding:%6px %7px; border-radius:%8px; }"
        "QWidget#inlineBarMainCard QToolButton[janusInlinePrimary=\"true\"]:hover {"
        " background:%3; border:1px solid rgba(255,255,255,140); }"
        "QPushButton#inlineOptionToggle {"
        " background:rgba(255,255,255,22); color:%1; border:1px solid rgba(255,255,255,44);"
        " border-radius:5px; padding:%9px %10px; font-size:%11px; }"
        "QPushButton#inlineOptionToggle:hover { border-color:%3; }")
        .arg(lightInk.name(),
             activeBg.name(QColor::HexArgb),
             accent.name(),
             disabledInk.name(),
             accentInk.name())
        .arg(px(2)).arg(px(10)).arg(px(7))
        .arg(px(1)).arg(px(8)).arg(px(11));

    if (styleSheet() != qss)
        setStyleSheet(qss);
}

}  // namespace janus::uikit
