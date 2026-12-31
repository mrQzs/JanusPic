#include <QCoreApplication>
#include "AnnotationDialog.h"
#include "janus/uikit/PngClipboardExporter.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QResizeEvent>
#include <QScopeGuard>
#include <QShortcut>
#include <QSlider>
#include <QCheckBox>
#include <QToolButton>
#include <QTimer>
#include <QVBoxLayout>

namespace annotation {

namespace {

// 设计稿 11 工具表:文案 / 快捷键 / 库图标 id(C4b 矢量化)/ 回退字形。
struct ToolSpec {
    AnnotationCanvas::Tool tool;
    QString name;
    QString key;
    QString iconId;   // IconRepository 设计名;渲染失败回退 glyph
    QString glyph;
    QString objectName;
};
const QVector<ToolSpec>& toolSpecs() {
    static const QVector<ToolSpec> kTools = {
        {AnnotationCanvas::Tool::Select,     qtTrId("选择 / 移动"), QStringLiteral("V"), QStringLiteral("cursor"),    QStringLiteral("⇱"), QStringLiteral("anToolSelect")},
        {AnnotationCanvas::Tool::Arrow,      qtTrId("箭头"),       QStringLiteral("A"), QStringLiteral("arrow-ur"),  QStringLiteral("↗"), QStringLiteral("anToolArrow")},
        {AnnotationCanvas::Tool::Line,       qtTrId("直线"),       QStringLiteral("L"), QStringLiteral("line"),      QStringLiteral("╱"), QStringLiteral("anToolLine")},
        {AnnotationCanvas::Tool::Rect,       qtTrId("矩形"),       QStringLiteral("R"), QStringLiteral("square"),    QStringLiteral("▭"), QStringLiteral("anToolRect")},
        {AnnotationCanvas::Tool::Ellipse,    qtTrId("椭圆"),       QStringLiteral("O"), QStringLiteral("circle"),    QStringLiteral("◯"), QStringLiteral("anToolEllipse")},
        {AnnotationCanvas::Tool::Freehand,   qtTrId("画笔"),       QStringLiteral("P"), QStringLiteral("annotate"),  QStringLiteral("✎"), QStringLiteral("anToolFree")},
        {AnnotationCanvas::Tool::Highlight,  qtTrId("高亮"),       QStringLiteral("H"), QStringLiteral("highlight"), QStringLiteral("▤"), QStringLiteral("anToolHighlight")},
        {AnnotationCanvas::Tool::Text,       qtTrId("文字"),       QStringLiteral("T"), QStringLiteral("type"),      QStringLiteral("T"), QStringLiteral("anToolText")},
        {AnnotationCanvas::Tool::Callout,    qtTrId("气泡标注"),   QStringLiteral("C"), QStringLiteral("callout"),   QStringLiteral("💬"), QStringLiteral("anToolCallout")},
        {AnnotationCanvas::Tool::StepNumber, qtTrId("步骤序号"),   QStringLiteral("N"), QStringLiteral("number"),    QStringLiteral("①"), QStringLiteral("anToolNumber")},
        {AnnotationCanvas::Tool::Blur,       qtTrId("遮挡 / 模糊"), QStringLiteral("B"), QStringLiteral("eye-off"),   QStringLiteral("▦"), QStringLiteral("anToolBlur")},
    };
    return kTools;
}

// 工具专属提示（设计 annotate.js TOOL_HINT；其余"在图上拖动绘制"）。
QString hintFor(AnnotationCanvas::Tool tool) {
    switch (tool) {
    case AnnotationCanvas::Tool::Select:
        return qtTrId("拖动标注移动位置 · Del 删除");
    case AnnotationCanvas::Tool::Text:
        return qtTrId("在图上单击放置文字");
    case AnnotationCanvas::Tool::Callout:
        return qtTrId("单击放置气泡 · 选择工具可拖动");
    case AnnotationCanvas::Tool::StepNumber:
        return qtTrId("依次单击放置 · 序号 自动递增");
    case AnnotationCanvas::Tool::Blur:
        return qtTrId("拖出矩形遮挡隐私区域");
    default:
        return qtTrId("在图上拖动绘制");
    }
}

QString typeName(Type t) {
    switch (t) {
        case Type::Rect:       return qtTrId("矩形");
        case Type::Ellipse:    return qtTrId("椭圆圈选");
        case Type::Arrow:      return qtTrId("箭头");
        case Type::Line:       return qtTrId("直线");
        case Type::Freehand:   return qtTrId("画笔");
        case Type::Text:       return qtTrId("文字");
        case Type::Highlight:  return qtTrId("高亮");
        case Type::Callout:    return qtTrId("气泡标注");
        case Type::StepNumber: return qtTrId("步骤序号");
        case Type::Blur:       return qtTrId("遮挡 / 模糊");
    }
    return qtTrId("对象");
}

// 图层副标：文字类显示内容，序号显示第 N 步，其余显示尺寸。
QString subtitleOf(const Item& it) {
    switch (it.type) {
    case Type::Text:
    case Type::Callout:
        return it.text;
    case Type::StepNumber:
        return qtTrId("第 %1 步").arg(it.number);
    default: {
        if (it.points.size() >= 2) {
            const QRect r = QRect(it.points.first(), it.points.last()).normalized();
            return QStringLiteral("%1 × %2").arg(r.width()).arg(r.height());
        }
        return {};
    }
    }
}

QLabel* sectionLabel(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setPixelSize(12);
    f.setWeight(QFont::DemiBold);
    l->setFont(f);
    l->setProperty("janusRole", QStringLiteral("rowDesc"));
    return l;
}

QColor token(const QWidget*, janus::plugin::ThemeToken t) {
    return janus::uikit::tokenColor(t, janus::plugin::themeMode());
}

using janus::plugin::monoFont;

// 右栏一行:64px 标签 + 控件(B4-03 .row)。
QWidget* panelRow(const QString& label, QWidget* parent, QHBoxLayout** content) {
    auto* row = new QWidget(parent);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);
    auto* l = new QLabel(label, row);
    l->setFixedWidth(64);
    l->setProperty("janusRole", QStringLiteral("rowDesc"));
    h->addWidget(l);
    *content = h;
    return row;
}

QString layerIconId(Type t) {
    switch (t) {
        case Type::Rect:       return QStringLiteral("square");
        case Type::Ellipse:    return QStringLiteral("circle");
        case Type::Arrow:      return QStringLiteral("arrow-ur");
        case Type::Line:       return QStringLiteral("line");
        case Type::Freehand:   return QStringLiteral("annotate");
        case Type::Text:       return QStringLiteral("type");
        case Type::Highlight:  return QStringLiteral("highlight");
        case Type::Callout:    return QStringLiteral("callout");
        case Type::StepNumber: return QStringLiteral("number");
        case Type::Blur:       return QStringLiteral("eye-off");
    }
    return QStringLiteral("square");
}

}  // namespace

AnnotationDialog::AnnotationDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("annotationDialog"));
    setWindowTitle(qtTrId("标注"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    const int fh = fontMetrics().height();
    resize(fh * 64, fh * 42);   // 自适应：字高派生（替换旧固定 1080×700）

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    m_canvas = new AnnotationCanvas(&m_doc, this);
    m_canvas->setBase(source);
    body->addWidget(m_canvas, 1);
    body->addWidget(buildStylePanel());
    root->addWidget(buildFooter());

    // 画布浮层：工具条 + 提示条 + 复制轻提示（画布子控件，随画布几何摆位）。
    m_tools = buildFloatTools(m_canvas);
    m_hint = new QLabel(m_canvas);
    m_hint->setObjectName(QStringLiteral("anHint"));
    m_hint->setAlignment(Qt::AlignCenter);
    m_hint->setTextFormat(Qt::RichText);
    m_hint->setStyleSheet(QStringLiteral(
        "QLabel#anHint{background:rgba(18,20,23,219);color:#F2F2F4;border-radius:15px;"
        "padding:7px 14px;font-size:12px;}"));
    m_toast = new QLabel(m_canvas);
    m_toast->setObjectName(QStringLiteral("anCopiedToast"));
    m_toast->hide();
    m_toastHide = new QTimer(this);
    m_toastHide->setSingleShot(true);
    m_toastHide->setInterval(2500);
    connect(m_toastHide, &QTimer::timeout, this, [this] {
        m_toast->hide();
        m_hint->show();
    });
    retintChrome();

    wireShortcuts();

    connect(m_canvas, &AnnotationCanvas::documentChanged, this, [this] {
        pushUndoSnapshot();
        refreshLayers();
    });
    connect(m_canvas, &AnnotationCanvas::selectionChanged, this, [this](int) {
        refreshLayers();
        updatePanelRows();
    });
    connect(m_canvas, &AnnotationCanvas::textRequested, this,
            &AnnotationDialog::onTextRequested);
    connect(m_canvas, &AnnotationCanvas::calloutRequested, this,
            &AnnotationDialog::onCalloutRequested);
    connect(m_canvas, &AnnotationCanvas::editItemRequested, this,
            &AnnotationDialog::onEditItemRequested);

    setActiveTool(AnnotationCanvas::Tool::Arrow);   // 设计默认：箭头
    m_undoStack.push_back(m_doc);
    m_undoIndex = 0;
    refreshLayers();
}

void AnnotationDialog::setInitialDocument(const Document& initialDoc) {
    m_doc = initialDoc;
    m_undoStack.clear();
    m_undoStack.push_back(m_doc);
    m_undoIndex = 0;
    if (m_canvas) {
        m_canvas->clearSelection();
        m_canvas->update();
    }
    refreshLayers();
    updatePanelRows();
}

QWidget* AnnotationDialog::buildFloatTools(QWidget* host) {
    // B4-03 竖排浮条:46px 宽、圆角 12、按钮 36 × 34,右下角带单键快捷键小字;
    // 四组:选择 | 箭头…画笔 | 高亮…序号 | 遮挡。
    auto* bar = new QWidget(host);
    bar->setObjectName(QStringLiteral("anTools"));
    bar->setAttribute(Qt::WA_StyledBackground, true);
    bar->setAccessibleName(qtTrId("标注工具"));
    auto* lay = new QVBoxLayout(bar);
    lay->setContentsMargins(5, 6, 5, 6);
    lay->setSpacing(2);

    int index = 0;
    for (const ToolSpec& spec : toolSpecs()) {
        auto* b = new QToolButton(bar);
        b->setObjectName(spec.objectName);
        const QIcon icon = janus::uikit::IconRepository::icon(
            spec.iconId, b->palette().color(QPalette::ButtonText), 18);
        if (!icon.isNull()) {
            b->setIcon(icon);
            b->setIconSize(QSize(18, 18));
        } else {
            b->setText(spec.glyph);
        }
        b->setCheckable(true);
        b->setFixedSize(36, 34);
        b->setToolTip(QStringLiteral("%1 (%2)").arg(spec.name, spec.key));
        b->setAccessibleName(QStringLiteral("%1 %2").arg(spec.name, spec.key));
        b->setCursor(Qt::PointingHandCursor);
        auto* key = new QLabel(spec.key, b);
        key->setObjectName(QStringLiteral("anToolKey"));
        key->setFont(monoFont(key->font(), 8));
        key->setAttribute(Qt::WA_TransparentForMouseEvents);
        key->adjustSize();
        key->move(36 - key->width() - 2, 34 - key->height());
        connect(b, &QToolButton::clicked, this,
                [this, tool = spec.tool]() { setActiveTool(tool); });
        m_toolButtons.push_back(b);
        lay->addWidget(b, 0, Qt::AlignHCenter);
        if (index == 0 || index == 5 || index == 9) {
            auto* sep = new QFrame(bar);
            sep->setObjectName(QStringLiteral("anToolSep"));
            sep->setFixedSize(24, 1);
            lay->addSpacing(2);
            lay->addWidget(sep, 0, Qt::AlignHCenter);
            lay->addSpacing(2);
        }
        ++index;
    }
    bar->adjustSize();
    return bar;
}

QWidget* AnnotationDialog::buildStylePanel() {
    // B4-03 右栏 320px:标题行 + 「样式」「文字」「标注图层」三节,行标签 64px。
    auto* panel = new QWidget(this);
    panel->setObjectName(QStringLiteral("anPanel"));
    panel->setAttribute(Qt::WA_StyledBackground, true);
    panel->setFixedWidth(320);
    auto* lay = new QVBoxLayout(panel);
    lay->setContentsMargins(16, 0, 16, 12);
    lay->setSpacing(10);

    auto* head = new QHBoxLayout;
    head->setContentsMargins(0, 12, 0, 4);
    head->setSpacing(8);
    m_panelIcon = new QLabel(panel);
    m_panelIcon->setFixedSize(16, 16);
    head->addWidget(m_panelIcon);
    auto* title = new QLabel(qtTrId("标注"), panel);
    QFont tf = title->font();
    tf.setWeight(QFont::DemiBold);
    title->setFont(tf);
    head->addWidget(title, 1);
    lay->addLayout(head);

    // —— 样式 ——
    lay->addWidget(sectionLabel(qtTrId("样式"), panel));
    QHBoxLayout* h = nullptr;
    m_rowColor = panelRow(qtTrId("颜色"), panel, &h);
    struct Sw { QColor c; QString name; QString label; };
    const Sw sws[] = {
        {QColor(0xe8, 0x48, 0x3c), QStringLiteral("anColorRed"), qtTrId("红")},
        {QColor(0xf2, 0xa9, 0x3b), QStringLiteral("anColorOrange"), qtTrId("橙")},
        {QColor(0x36, 0xb3, 0x7e), QStringLiteral("anColorGreen"), qtTrId("绿")},
        {QColor(0x2e, 0xa8, 0xd8), QStringLiteral("anColorBlue"), qtTrId("蓝")},
        {QColor(0xd6, 0x49, 0x9b), QStringLiteral("anColorMagenta"), qtTrId("品红")},
        {QColor(0xff, 0xff, 0xff), QStringLiteral("anColorWhite"), qtTrId("白")},
        {QColor(0x1d, 0x23, 0x30), QStringLiteral("anColorBlack"), qtTrId("黑")},
    };
    const QString ring = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing,
                                                  janus::plugin::themeMode()).name();
    for (const Sw& s : sws) {
        auto* b = new QPushButton(m_rowColor);
        b->setObjectName(s.name);
        b->setCheckable(true);
        b->setFixedSize(20, 20);
        b->setCursor(Qt::PointingHandCursor);
        b->setAccessibleName(s.label);
        b->setToolTip(s.label);
        b->setStyleSheet(QStringLiteral(
            "QPushButton{background:%1;border-radius:5px;border:1px solid rgba(0,0,0,0.18);padding:0;}"
            "QPushButton:checked{border:2px solid %2;}")
            .arg(s.c.name(), ring));
        connect(b, &QPushButton::clicked, this, [this, col = s.c, b]() {
            for (QPushButton* other : m_swatches) other->setChecked(other == b);
            m_canvas->setColor(col);
            applyStyle([col](Item& it) {
                // Blur 走像素化渲染,不消费颜色。
                if (it.type == Type::Blur || it.color == col) return false;
                it.color = col;
                return true;
            });
        });
        m_swatches.push_back(b);
        h->addWidget(b);
    }
    h->addStretch(1);
    lay->addWidget(m_rowColor);

    const auto valueLabel = [this](QWidget* parent) {
        auto* v = new QLabel(parent);
        v->setFont(monoFont(v->font(), 12));
        v->setFixedWidth(52);
        v->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        return v;
    };

    m_rowWidth = panelRow(qtTrId("描边粗细"), panel, &h);
    m_width = new QSlider(Qt::Horizontal, m_rowWidth);
    m_width->setObjectName(QStringLiteral("anWidth"));
    m_width->setRange(1, 24);
    m_width->setValue(3);
    m_width->setAccessibleName(qtTrId("描边粗细"));
    h->addWidget(m_width, 1);
    m_widthValue = valueLabel(m_rowWidth);
    h->addWidget(m_widthValue);
    lay->addWidget(m_rowWidth);
    connect(m_width, &QSlider::valueChanged, this, [this](int v) {
        m_widthValue->setText(QStringLiteral("%1 px").arg(v));
        m_canvas->setLineWidth(v);
        applyStyle([v](Item& it) {
            if (it.type == Type::Blur || it.lineWidth == v) return false;
            it.lineWidth = v;
            return true;
        });
    });

    m_rowOpacity = panelRow(qtTrId("不透明度"), panel, &h);
    m_opacity = new QSlider(Qt::Horizontal, m_rowOpacity);
    m_opacity->setObjectName(QStringLiteral("anOpacity"));
    m_opacity->setRange(10, 100);
    m_opacity->setValue(100);
    m_opacity->setAccessibleName(qtTrId("不透明度"));
    h->addWidget(m_opacity, 1);
    m_opacityValue = valueLabel(m_rowOpacity);
    h->addWidget(m_opacityValue);
    lay->addWidget(m_rowOpacity);
    connect(m_opacity, &QSlider::valueChanged, this, [this](int v) {
        m_opacityValue->setText(QStringLiteral("%1%").arg(v));
        m_canvas->setOpacity(v / 100.0);
        applyStyle([v](Item& it) {
            if (it.type == Type::Blur
                || qFuzzyCompare(it.opacity + 1.0, v / 100.0 + 1.0)) return false;
            it.opacity = v / 100.0;
            return true;
        });
    });

    const auto segment = [](QPushButton* seg, int k, int n) {
        seg->setCheckable(true);
        seg->setAutoDefault(false);
        seg->setProperty("janusSegment", true);
        if (k == 0) seg->setProperty("janusSegmentPos", QStringLiteral("first"));
        if (k == n - 1) seg->setProperty("janusSegmentPos", QStringLiteral("last"));
    };

    m_rowFill = panelRow(qtTrId("填充"), panel, &h);
    h->setSpacing(0);
    const struct { QString text; QString name; FillMode mode; } kFills[] = {
        {qtTrId("无"),     QStringLiteral("anFillNone"),        FillMode::None},
        {qtTrId("半透明"), QStringLiteral("anFillTranslucent"), FillMode::Translucent},
        {qtTrId("实色"),   QStringLiteral("anFillSolid"),       FillMode::Solid},
    };
    for (int k = 0; k < 3; ++k) {
        const auto& fill = kFills[k];
        auto* seg = new QPushButton(fill.text, m_rowFill);
        seg->setObjectName(fill.name);
        segment(seg, k, 3);
        seg->setChecked(fill.mode == FillMode::None);
        connect(seg, &QPushButton::clicked, this, [this, mode = fill.mode, seg]() {
            for (QPushButton* other : m_fillSeg) other->setChecked(other == seg);
            m_canvas->setFillMode(mode);
            applyStyle([mode](Item& it) {
                if ((it.type != Type::Rect && it.type != Type::Ellipse)
                    || it.fillMode == mode) return false;
                it.fillMode = mode;
                return true;
            });
        });
        m_fillSeg.push_back(seg);
        h->addWidget(seg, 1);
    }
    lay->addWidget(m_rowFill);

    m_rowCap = panelRow(qtTrId("箭头端点"), panel, &h);
    h->setSpacing(0);
    const struct { QString text; QString name; ArrowCap cap; } kCaps[] = {
        {qtTrId("无"),   QStringLiteral("anCapNone"),   ArrowCap::None},
        {qtTrId("单向"), QStringLiteral("anCapSingle"), ArrowCap::Single},
        {qtTrId("双向"), QStringLiteral("anCapBoth"),   ArrowCap::Both},
    };
    for (int k = 0; k < 3; ++k) {
        const auto& c = kCaps[k];
        auto* seg = new QPushButton(c.text, m_rowCap);
        seg->setObjectName(c.name);
        segment(seg, k, 3);
        seg->setChecked(c.cap == ArrowCap::Single);
        connect(seg, &QPushButton::clicked, this, [this, cap = c.cap, seg]() {
            for (QPushButton* other : m_capSeg) other->setChecked(other == seg);
            m_canvas->setArrowCap(cap);
            applyStyle([cap](Item& it) {
                if (it.type != Type::Arrow || it.arrowCap == cap) return false;
                it.arrowCap = cap;
                return true;
            });
        });
        m_capSeg.push_back(seg);
        h->addWidget(seg, 1);
    }
    lay->addWidget(m_rowCap);

    // B4-03 遮挡 / 模糊 / 马赛克:方式 + 强度(遮挡是实块,没有强度)。
    m_rowBlurMode = panelRow(qtTrId("方式"), panel, &h);
    h->setSpacing(0);
    const struct { QString text; QString name; BlurMode mode; } kBlurs[] = {
        {qtTrId("模糊"),   QStringLiteral("anBlurModeBlur"),   BlurMode::Blur},
        {qtTrId("遮挡"),   QStringLiteral("anBlurModeCover"),  BlurMode::Cover},
        {qtTrId("马赛克"), QStringLiteral("anBlurModeMosaic"), BlurMode::Mosaic},
    };
    for (int k = 0; k < 3; ++k) {
        const auto& b = kBlurs[k];
        auto* seg = new QPushButton(b.text, m_rowBlurMode);
        seg->setObjectName(b.name);
        segment(seg, k, 3);
        seg->setChecked(b.mode == BlurMode::Blur);
        connect(seg, &QPushButton::clicked, this, [this, mode = b.mode]() {
            m_canvas->setBlurMode(mode);
            applyStyle([mode](Item& it) {
                if (it.type != Type::Blur || it.blurMode == mode) return false;
                it.blurMode = mode;
                return true;
            });
            updatePanelRows();
        });
        m_blurSeg.push_back(seg);
        h->addWidget(seg, 1);
    }
    lay->addWidget(m_rowBlurMode);

    m_rowBlurStrength = panelRow(qtTrId("强度"), panel, &h);
    m_blurStrength = new QSlider(Qt::Horizontal, m_rowBlurStrength);
    m_blurStrength->setObjectName(QStringLiteral("anBlurStrength"));
    m_blurStrength->setRange(1, 25);
    m_blurStrength->setValue(12);
    m_blurStrength->setAccessibleName(qtTrId("强度"));
    h->addWidget(m_blurStrength, 1);
    m_blurStrengthValue = valueLabel(m_rowBlurStrength);
    m_blurStrengthValue->setText(QString::number(12));
    h->addWidget(m_blurStrengthValue);
    lay->addWidget(m_rowBlurStrength);
    connect(m_blurStrength, &QSlider::valueChanged, this, [this](int v) {
        m_blurStrengthValue->setText(QString::number(v));
        m_canvas->setBlurStrength(v);
        applyStyle([v](Item& it) {
            if (it.type != Type::Blur || it.blurStrength == v) return false;
            it.blurStrength = v;
            return true;
        });
    });

    m_blurNote = new QLabel(qtTrId("遮挡层也可隐藏、可撤下；要不可逆打码请用「马赛克」。"), panel);
    m_blurNote->setObjectName(QStringLiteral("anBlurNote"));
    m_blurNote->setWordWrap(true);
    m_blurNote->setProperty("janusRole", QStringLiteral("rowDesc"));
    lay->addWidget(m_blurNote);

    // —— 文字(文字 / 气泡 / 序号) ——
    m_textSection = new QWidget(panel);
    auto* tl = new QVBoxLayout(m_textSection);
    tl->setContentsMargins(0, 4, 0, 0);
    tl->setSpacing(10);
    tl->addWidget(sectionLabel(qtTrId("文字"), m_textSection));
    QWidget* sizeRow = panelRow(qtTrId("字号"), m_textSection, &h);
    m_fontSize = new QSlider(Qt::Horizontal, sizeRow);
    m_fontSize->setObjectName(QStringLiteral("anFontSize"));
    m_fontSize->setRange(10, 72);
    m_fontSize->setValue(22);
    m_fontSize->setAccessibleName(qtTrId("字号"));
    h->addWidget(m_fontSize, 1);
    m_fontValue = valueLabel(sizeRow);
    h->addWidget(m_fontValue);
    tl->addWidget(sizeRow);
    connect(m_fontSize, &QSlider::valueChanged, this, [this](int v) {
        m_fontValue->setText(QStringLiteral("%1 pt").arg(v));
        m_canvas->setFontPointSize(v);
        applyStyle([v](Item& it) {
            if ((it.type != Type::Text && it.type != Type::Callout
                 && it.type != Type::StepNumber)
                || it.fontPointSize == v) return false;
            it.fontPointSize = v;
            return true;
        });
    });
    m_backplate = new QCheckBox(qtTrId("文字底色板"), m_textSection);
    m_backplate->setObjectName(QStringLiteral("anTextBackplate"));
    m_backplate->setProperty("janusDockCheck", true);
    m_backplate->setChecked(true);
    tl->addWidget(m_backplate);
    connect(m_backplate, &QCheckBox::toggled, this, [this](bool on) {
        m_canvas->setTextBackplate(on);
        applyStyle([on](Item& it) {
            if (it.type != Type::Text || it.textBackplate == on) return false;
            it.textBackplate = on;
            return true;
        });
    });
    lay->addWidget(m_textSection);
    m_widthValue->setText(QStringLiteral("%1 px").arg(m_width->value()));
    m_opacityValue->setText(QStringLiteral("%1%").arg(m_opacity->value()));
    m_fontValue->setText(QStringLiteral("%1 pt").arg(m_fontSize->value()));

    // —— 标注图层 ——
    auto* layerHead = new QHBoxLayout;
    layerHead->setContentsMargins(0, 6, 0, 0);
    layerHead->addWidget(sectionLabel(qtTrId("标注图层"), panel));
    layerHead->addStretch(1);
    m_count = new QLabel(panel);
    m_count->setObjectName(QStringLiteral("anLayerCount"));
    m_count->setProperty("janusRole", QStringLiteral("rowDesc"));
    layerHead->addWidget(m_count);
    lay->addLayout(layerHead);
    m_layerList = new QListWidget(panel);
    m_layerList->setObjectName(QStringLiteral("anLayerList"));
    m_layerList->setFrameShape(QFrame::NoFrame);
    lay->addWidget(m_layerList, /*stretch=*/1);
    auto* delBtn = new QPushButton(qtTrId("删除选中"), panel);
    delBtn->setObjectName(QStringLiteral("anDeleteSel"));
    delBtn->setAutoDefault(false);
    lay->addWidget(delBtn, 0, Qt::AlignLeft);

    connect(m_layerList, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem* cur, QListWidgetItem*) {
                if (m_restoring || !cur) return;
                m_canvas->selectId(cur->data(Qt::UserRole).toInt());
                // 设计语义：点图层行 → 切换到选择工具。
                setActiveTool(AnnotationCanvas::Tool::Select);
            });
    connect(m_layerList, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem* item) {
                if (m_restoring || !item) return;
                onEditItemRequested(item->data(Qt::UserRole).toInt());
            });
    connect(delBtn, &QPushButton::clicked, this,
            [this] { m_canvas->deleteSelected(); });
    return panel;
}

QWidget* AnnotationDialog::buildFooter() {
    // B4-03 底栏 56px:左 撤销 / 重做 / 清除全部(图标 + 字),右 取消 · 复制图片 ·
    // 导出带标注副本… · 应用(主)。「非破坏」说明不上界面(规则 6)。
    auto* bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("anFooter"));
    bar->setAttribute(Qt::WA_StyledBackground, true);
    bar->setFixedHeight(56);
    auto* lay = new QHBoxLayout(bar);
    lay->setContentsMargins(16, 0, 16, 0);
    lay->setSpacing(8);

    auto* undoBtn = new QPushButton(qtTrId("撤销"), bar);
    undoBtn->setObjectName(QStringLiteral("anUndo"));
    undoBtn->setProperty("anIcon", QStringLiteral("undo"));
    undoBtn->setToolTip(qtTrId("撤销 (Ctrl+Z)"));
    auto* redoBtn = new QPushButton(qtTrId("重做"), bar);
    redoBtn->setObjectName(QStringLiteral("anRedo"));
    redoBtn->setProperty("anIcon", QStringLiteral("redo"));
    redoBtn->setToolTip(qtTrId("重做 (Ctrl+Y)"));
    auto* clearBtn = new QPushButton(qtTrId("清除全部"), bar);
    clearBtn->setObjectName(QStringLiteral("anClearAll"));
    clearBtn->setProperty("anIcon", QStringLiteral("trash"));
    m_footButtons = {undoBtn, redoBtn, clearBtn};
    connect(undoBtn, &QPushButton::clicked, this, [this] { undo(); });
    connect(redoBtn, &QPushButton::clicked, this, [this] { redo(); });
    connect(clearBtn, &QPushButton::clicked, this, [this] { clearAll(); });

    auto* cancel = new QPushButton(qtTrId("取消"), bar);
    cancel->setObjectName(QStringLiteral("anCancel"));
    auto* apply = new QPushButton(qtTrId("应用"), bar);
    apply->setObjectName(QStringLiteral("anApply"));
    apply->setDefault(true);
    auto* exportBtn = new QPushButton(qtTrId("导出带标注副本…"), bar);
    exportBtn->setObjectName(QStringLiteral("anExportCopy"));
    auto* copyBtn = new QPushButton(qtTrId("复制图片"), bar);
    copyBtn->setObjectName(QStringLiteral("anCopyImage"));
    copyBtn->setToolTip(qtTrId("复制原尺寸图片及可见标注，保留当前编辑"));
    copyBtn->setEnabled(!m_source.isNull());
    // Keep Ctrl+C available to the text and callout input dialogs.
    connect(copyBtn, &QPushButton::clicked, this, &AnnotationDialog::copyImage);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(apply, &QPushButton::clicked, this, [this] { applyAndAccept(); });
    connect(exportBtn, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(
            this, qtTrId("导出带标注副本"),
            QStringLiteral("annotated.png"),
            QStringLiteral("PNG (*.png);;JPEG (*.jpg)"));
        if (!path.isEmpty()) exportCopyTo(path);
    });

    for (QPushButton* b : {undoBtn, redoBtn, clearBtn, cancel, copyBtn, exportBtn})
        b->setAutoDefault(false);

    lay->addWidget(undoBtn);
    lay->addWidget(redoBtn);
    lay->addWidget(clearBtn);
    lay->addStretch(1);
    lay->addWidget(cancel);
    lay->addWidget(copyBtn);
    lay->addWidget(exportBtn);
    lay->addWidget(apply);
    return bar;
}

void AnnotationDialog::wireShortcuts() {
    for (const ToolSpec& spec : toolSpecs()) {
        auto* sc = new QShortcut(QKeySequence(spec.key), this);
        connect(sc, &QShortcut::activated, this,
                [this, tool = spec.tool]() { setActiveTool(tool); });
    }
    auto* del = new QShortcut(QKeySequence(Qt::Key_Delete), this);
    connect(del, &QShortcut::activated, this,
            [this] { m_canvas->deleteSelected(); });
    auto* undoKey = new QShortcut(QKeySequence::Undo, this);
    connect(undoKey, &QShortcut::activated, this, [this] { undo(); });
    auto* redoKey = new QShortcut(QKeySequence::Redo, this);
    connect(redoKey, &QShortcut::activated, this, [this] { redo(); });
}

void AnnotationDialog::setActiveTool(AnnotationCanvas::Tool tool) {
    m_canvas->setTool(tool);
    const auto& specs = toolSpecs();
    for (int i = 0; i < specs.size() && i < m_toolButtons.size(); ++i)
        m_toolButtons[i]->setChecked(specs[i].tool == tool);
    if (tool != AnnotationCanvas::Tool::Select) m_canvas->clearSelection();
    updateHint();
    updatePanelRows();
}

// B4-03:右栏只放当前工具(选择工具时为选中项)用得上的行,其余收起。
void AnnotationDialog::updatePanelRows() {
    if (!m_rowColor) return;
    using Tool = AnnotationCanvas::Tool;
    Tool tool = m_canvas->tool();
    bool generic = false;
    if (tool == Tool::Select) {
        const Item* it = m_doc.item(m_canvas->selectedId());
        if (!it) {
            generic = true;
        } else {
            switch (it->type) {
                case Type::Rect:       tool = Tool::Rect; break;
                case Type::Ellipse:    tool = Tool::Ellipse; break;
                case Type::Arrow:      tool = Tool::Arrow; break;
                case Type::Line:       tool = Tool::Line; break;
                case Type::Freehand:   tool = Tool::Freehand; break;
                case Type::Text:       tool = Tool::Text; break;
                case Type::Highlight:  tool = Tool::Highlight; break;
                case Type::Callout:    tool = Tool::Callout; break;
                case Type::StepNumber: tool = Tool::StepNumber; break;
                case Type::Blur:       tool = Tool::Blur; break;
            }
        }
    }
    const bool blur = !generic && tool == Tool::Blur;
    const bool textual = !generic && (tool == Tool::Text || tool == Tool::Callout
                                      || tool == Tool::StepNumber);
    m_rowColor->setVisible(!blur);
    m_rowOpacity->setVisible(!blur);
    m_rowWidth->setVisible(!blur && !textual);
    m_rowFill->setVisible(!generic && (tool == Tool::Rect || tool == Tool::Ellipse));
    m_rowCap->setVisible(!generic && tool == Tool::Arrow);
    m_textSection->setVisible(textual);
    syncBlurRows(blur);
}

// 选中的遮挡项显示它自己的方式/强度;没选中时显示新建默认。
void AnnotationDialog::syncBlurRows(bool blur) {
    m_rowBlurMode->setVisible(blur);
    m_blurNote->setVisible(blur);
    if (!blur) {
        m_rowBlurStrength->setVisible(false);
        return;
    }
    const Item* it = m_doc.item(m_canvas->selectedId());
    const bool own = it && it->type == Type::Blur;
    const BlurMode mode = own ? it->blurMode : m_canvas->blurMode();
    m_blurSeg[0]->setChecked(mode == BlurMode::Blur);
    m_blurSeg[1]->setChecked(mode == BlurMode::Cover);
    if (m_blurSeg.size() > 2)
        m_blurSeg[2]->setChecked(mode == BlurMode::Mosaic);
    {
        const QSignalBlocker block(m_blurStrength);
        const int v = own ? it->blurStrength : m_canvas->blurStrength();
        m_blurStrength->setValue(qBound(m_blurStrength->minimum(), v, m_blurStrength->maximum()));
        m_blurStrengthValue->setText(QString::number(v));
    }
    m_rowBlurStrength->setVisible(mode != BlurMode::Cover);
}

void AnnotationDialog::updateHint() {
    // B4-03 提示条:粗体「已选 X 工具」+ 快捷键小框 + 次级色说明。
    const auto& specs = toolSpecs();
    QString name;
    QString key;
    for (const ToolSpec& spec : specs)
        if (spec.tool == m_canvas->tool()) { name = spec.name; key = spec.key; break; }
    m_hint->setText(QStringLiteral(
        "<b>%1</b>&nbsp;&nbsp;<span style=\"font-family:'JetBrains Mono',Consolas;"
        "background:rgba(242,242,244,0.16);\">&nbsp;%2&nbsp;</span>&nbsp;&nbsp;"
        "<span style=\"color:#A9ACB5;\">%3</span>")
        .arg(qtTrId("已选 %1 工具").arg(name).toHtmlEscaped(), key,
             hintFor(m_canvas->tool()).toHtmlEscaped()));
    m_hint->adjustSize();
    positionOverlays();
}

void AnnotationDialog::positionOverlays() {
    if (!m_tools || !m_hint || !m_canvas) return;
    const int fh = fontMetrics().height();
    // 浮条贴画布左缘 18px、垂直居中（设计 .an-tools）。
    m_tools->adjustSize();
    Q_UNUSED(fh);
    m_tools->move(12, qMax(0, (m_canvas->height() - m_tools->height()) / 2));
    m_tools->raise();
    // 提示条底部居中 14px;复制轻提示顶部居中 18px。
    m_hint->adjustSize();
    m_hint->move(qMax(0, (m_canvas->width() - m_hint->width()) / 2),
                 qMax(0, m_canvas->height() - m_hint->height() - 14));
    m_hint->raise();
    if (m_toast) {
        m_toast->adjustSize();
        m_toast->move(qMax(0, (m_canvas->width() - m_toast->width()) / 2), 18);
        m_toast->raise();
    }
}

void AnnotationDialog::resizeEvent(QResizeEvent* e) {
    QDialog::resizeEvent(e);
    positionOverlays();
}

void AnnotationDialog::showEvent(QShowEvent* e) {
    QDialog::showEvent(e);
    positionOverlays();
}

void AnnotationDialog::changeEvent(QEvent* e) {
    QDialog::changeEvent(e);
    // C4b:主题/调色板变化 → 浮条矢量图标按新 ButtonText 色重渲
    // (构建时生成的 pixmap 不会随 palette 自动换色)。
    if (e->type() != QEvent::PaletteChange
        && e->type() != QEvent::ApplicationPaletteChange
        && e->type() != QEvent::StyleChange)
        return;
    retintChrome();
}

void AnnotationDialog::retintChrome() {
    if (!m_tools || m_applyingTheme) return;
    m_applyingTheme = true;
    const auto resetGuard = qScopeGuard([this] { m_applyingTheme = false; });
    using janus::plugin::ThemeToken;
    const auto mode = janus::plugin::themeMode();
    const QString raised = janus::uikit::tokenColor(ThemeToken::SurfaceRaised, mode).name();
    const QString hair = janus::uikit::tokenColor(ThemeToken::Hairline, mode).name();
    const QString hover = janus::uikit::tokenColor(ThemeToken::SurfaceHover, mode).name();
    const QString soft = janus::uikit::tokenColor(ThemeToken::AccentCyanSoft, mode).name();
    const QColor ink = janus::uikit::tokenColor(ThemeToken::Text, mode);
    const QColor muted = janus::uikit::tokenColor(ThemeToken::TextMuted, mode);
    const QString ring = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing, mode).name();
    const QString toolsQss = QStringLiteral(
        "#anTools{background:%1;border:1px solid %2;border-radius:12px;}"
        "#anTools QToolButton{background:transparent;border:none;border-radius:8px;}"
        "#anTools QToolButton:hover{background:%3;}"
        "#anTools QToolButton:checked{background:%4;border:1px solid %5;}"
        "#anTools QLabel{background:transparent;color:%6;}"
        "#anTools QFrame#anToolSep{background:%2;}")
        .arg(raised, hair, hover, soft, ring, muted.name());
    if (m_tools->styleSheet() != toolsQss) m_tools->setStyleSheet(toolsQss);
    const auto& specs = toolSpecs();
    for (int i = 0; i < m_toolButtons.size() && i < specs.size(); ++i) {
        QToolButton* b = m_toolButtons.at(i);
        if (!b || b->icon().isNull()) continue;   // 字形回退按钮无需重渲
        b->setIcon(janus::uikit::IconRepository::icon(specs.at(i).iconId, ink, 18));
    }
    if (m_toast) {
        const QString toastQss = QStringLiteral(
            "QLabel#anCopiedToast{background:%1;border:1px solid %2;border-radius:10px;"
            "padding:9px 14px;}").arg(raised, hair);
        if (m_toast->styleSheet() != toastQss) m_toast->setStyleSheet(toastQss);
    }
    for (QPushButton* b : m_footButtons)
        b->setIcon(janus::uikit::IconRepository::icon(b->property("anIcon").toString(), ink, 15));
    if (m_panelIcon)
        m_panelIcon->setPixmap(janus::uikit::IconRepository::pixmap(
            QStringLiteral("annotate"),
            janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, mode), 16));
    if (auto* panel = findChild<QWidget*>(QStringLiteral("anPanel"))) {
        const QString panelQss = QStringLiteral("#anPanel{border-left:1px solid %1;}").arg(hair);
        if (panel->styleSheet() != panelQss) panel->setStyleSheet(panelQss);
    }
    if (auto* footer = findChild<QWidget*>(QStringLiteral("anFooter"))) {
        const QString footerQss = QStringLiteral("#anFooter{border-top:1px solid %1;}").arg(hair);
        if (footer->styleSheet() != footerQss) footer->setStyleSheet(footerQss);
    }
    if (m_canvas) m_canvas->update();
}

void AnnotationDialog::applyStyle(const std::function<bool(Item&)>& mutator) {
    const int id = m_canvas->selectedId();
    if (id == -1 || m_restoring) return;
    if (Item* it = m_doc.mutableItem(id)) {
        // mutator 返回是否实际修改：类型不适用/值未变不进撤销历史
        // （Codex review 中级项）。
        if (!mutator(*it)) return;
        pushUndoSnapshot();
        m_canvas->update();
        refreshLayers();
    }
}

void AnnotationDialog::pushUndoSnapshot() {
    if (m_restoring) return;
    if (m_undoIndex >= 0 && m_undoIndex + 1 < m_undoStack.size())
        m_undoStack.resize(m_undoIndex + 1);   // 截断 redo 尾
    m_undoStack.push_back(m_doc);
    m_undoIndex = int(m_undoStack.size()) - 1;
}

void AnnotationDialog::undo() {
    if (m_undoIndex <= 0) return;
    m_restoring = true;
    m_doc = m_undoStack[--m_undoIndex];
    m_canvas->clearSelection();
    m_canvas->update();
    refreshLayers();
    m_restoring = false;
}

void AnnotationDialog::redo() {
    if (m_undoIndex + 1 >= m_undoStack.size()) return;
    m_restoring = true;
    m_doc = m_undoStack[++m_undoIndex];
    m_canvas->clearSelection();
    m_canvas->update();
    refreshLayers();
    m_restoring = false;
}

void AnnotationDialog::onTextRequested(QPoint imagePoint) {
    bool ok = false;
    const QString text = QInputDialog::getText(this, qtTrId("文字标注"),
                                               qtTrId("内容:"), QLineEdit::Normal,
                                               QString(), &ok);
    if (!ok || text.isEmpty()) return;
    m_canvas->addText(imagePoint, text, m_fontSize->value());
}

void AnnotationDialog::onCalloutRequested(QPoint imagePoint) {
    bool ok = false;
    const QString title = QInputDialog::getText(
        this, qtTrId("气泡标注"), qtTrId("标题:"),
        QLineEdit::Normal, QString(), &ok);
    if (!ok || title.isEmpty()) return;
    const QString desc = QInputDialog::getText(
        this, qtTrId("气泡标注"), qtTrId("描述（可空）:"),
        QLineEdit::Normal, QString(), &ok);
    m_canvas->addCallout(imagePoint, title, ok ? desc : QString());
}

void AnnotationDialog::onEditItemRequested(int id) {
    Item* it = m_doc.mutableItem(id);
    if (!it) return;
    if (it->type == Type::Text) {
        bool ok = false;
        const QString updated = QInputDialog::getText(
            this, qtTrId("文字标注"), qtTrId("内容:"),
            QLineEdit::Normal, it->text, &ok);
        if (!ok || updated.isEmpty() || updated == it->text) return;
        it->text = updated;
        pushUndoSnapshot();
        m_canvas->update();
        refreshLayers();
    } else if (it->type == Type::Callout) {
        bool ok = false;
        const QString title = QInputDialog::getText(
            this, qtTrId("气泡标注"), qtTrId("标题:"),
            QLineEdit::Normal, it->text, &ok);
        if (!ok || title.isEmpty()) return;
        bool okDesc = false;
        const QString desc = QInputDialog::getText(
            this, qtTrId("气泡标注"), qtTrId("描述（可空）:"),
            QLineEdit::Normal, it->text2, &okDesc);
        const QString nextDesc = okDesc ? desc : it->text2;
        if (title == it->text && nextDesc == it->text2) return;
        it->text = title;
        it->text2 = nextDesc;
        pushUndoSnapshot();
        m_canvas->update();
        refreshLayers();
    }
}

void AnnotationDialog::refreshLayers() {
    const int keep = m_canvas->selectedId();
    m_restoring = true;
    m_layerList->blockSignals(true);
    m_layerList->clear();
    const QList<int> ids = m_doc.idsByZ();          // 自底向上
    const int fh = fontMetrics().height();
    for (int i = ids.size() - 1; i >= 0; --i) {     // 顶层在前
        const int id = ids[i];
        const Item* it = m_doc.item(id);
        if (!it) continue;
        auto* row = new QListWidgetItem;
        row->setData(Qt::UserRole, id);
        m_layerList->addItem(row);

        // 富图层行：色点 + 名称/副标 + 眼睛显隐（设计 .lyr 结构）。
        auto* w = new QWidget(m_layerList);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(4, 2, 4, 2);
        Q_UNUSED(fh);
        // B4-03 图层行:类型图标 + 名称 / 等宽副标 + 眼睛(显示 / 隐藏)。
        auto* dot = new QLabel(w);
        dot->setFixedSize(15, 15);
        dot->setPixmap(janus::uikit::IconRepository::pixmap(
            layerIconId(it->type), token(this, janus::plugin::ThemeToken::TextMuted), 15));
        auto* meta = new QVBoxLayout;
        meta->setSpacing(0);
        auto* name = new QLabel(typeName(it->type), w);
        QFont nf = name->font();
        nf.setPixelSize(12);
        name->setFont(nf);
        auto* sub = new QLabel(subtitleOf(*it), w);
        sub->setFont(monoFont(sub->font(), 10));
        sub->setProperty("janusRole", QStringLiteral("rowDesc"));
        meta->addWidget(name);
        if (!sub->text().isEmpty()) meta->addWidget(sub);
        else sub->hide();
        auto* eye = new QToolButton(w);
        eye->setObjectName(QStringLiteral("anLayerEye%1").arg(id));
        eye->setIcon(janus::uikit::IconRepository::icon(
            it->visible ? QStringLiteral("eye") : QStringLiteral("eye-off"),
            token(this, janus::plugin::ThemeToken::TextMuted), 14));
        eye->setFixedSize(24, 24);
        eye->setToolTip(qtTrId("显示 / 隐藏"));
        eye->setAccessibleName(it->visible ? qtTrId("隐藏图层") : qtTrId("显示图层"));
        eye->setAutoRaise(true);
        connect(eye, &QToolButton::clicked, this, [this, id]() {
            const Item* cur = m_doc.item(id);
            if (!cur) return;
            m_doc.setVisible(id, !cur->visible);
            pushUndoSnapshot();
            m_canvas->update();
            refreshLayers();
        });
        h->addWidget(dot);
        h->addLayout(meta, /*stretch=*/1);
        h->addWidget(eye);
        if (!it->visible) w->setStyleSheet(QStringLiteral("QLabel{color:%1;}")
                              .arg(token(this, janus::plugin::ThemeToken::TextFaint).name()));
        row->setSizeHint(w->sizeHint());
        m_layerList->setItemWidget(row, w);
        if (id == keep) m_layerList->setCurrentItem(row);
    }
    m_layerList->blockSignals(false);
    m_restoring = false;
    m_count->setText(qtTrId("%1 层").arg(m_doc.count()));
}

void AnnotationDialog::clearAll() {
    m_doc = Document{};
    m_canvas->clearSelection();
    m_canvas->update();
    pushUndoSnapshot();
    refreshLayers();
}

bool AnnotationDialog::exportCopyTo(const QString& filePath) {
    const QImage out = m_doc.flatten(m_source);
    if (out.isNull()) return false;
    return out.save(filePath);
}

void AnnotationDialog::copyImage() {
    // Compose the document, not a canvas grab: preserve source dimensions and
    // alpha, omit hidden layers and editor overlays, and leave undo untouched.
    const QImage out = m_doc.flatten(m_source);
    if (out.isNull()) return;
    if (!janus::uikit::PngClipboardExporter::copyRgbaImageToClipboard(out))
        QApplication::clipboard()->setImage(out);
    // B4-03 copied:画布顶部绿勾轻提示,提示条暂时让位。
    const QString check = QStringLiteral("<span style=\"color:%1;font-weight:700;\">✓</span>&nbsp;&nbsp;")
        .arg(token(this, janus::plugin::ThemeToken::Success).name());
    m_toast->setText(check + qtTrId("已复制标注图片，可直接粘贴").toHtmlEscaped());
    m_toast->setTextFormat(Qt::RichText);
    m_hint->hide();
    m_toast->show();
    positionOverlays();
    m_toastHide->start();
}

void AnnotationDialog::applyAndAccept() {
    m_result = m_doc.flatten(m_source);
    accept();
}

}  // namespace annotation
