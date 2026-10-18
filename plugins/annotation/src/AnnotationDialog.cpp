#include <QCoreApplication>
#include "AnnotationDialog.h"
#include "janus/ui/IconRepository.h"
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
    f.setBold(true);
    l->setFont(f);
    return l;
}

}  // namespace

AnnotationDialog::AnnotationDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("annotationDialog"));
    setWindowTitle(qtTrId("标注"));
    const int fh = fontMetrics().height();
    resize(fh * 64, fh * 42);   // 自适应：字高派生（替换旧固定 1080×700）

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    root->addLayout(body, 1);

    m_canvas = new AnnotationCanvas(&m_doc, this);
    m_canvas->setBase(source);
    body->addWidget(m_canvas, 1);
    body->addWidget(buildStylePanel());
    root->addWidget(buildFooter());

    // 画布浮层：工具条 + 提示条（画布子控件，随画布几何摆位）。
    m_tools = buildFloatTools(m_canvas);
    m_hint = new QLabel(m_canvas);
    m_hint->setObjectName(QStringLiteral("anHint"));
    m_hint->setAlignment(Qt::AlignCenter);
    m_hint->setStyleSheet(QStringLiteral(
        "background:rgba(34,40,52,199);color:#f2f4f8;border-radius:%1px;"
        "padding:%2px %3px;").arg(fh).arg(fh / 3).arg(fh));

    wireShortcuts();

    connect(m_canvas, &AnnotationCanvas::documentChanged, this, [this] {
        pushUndoSnapshot();
        refreshLayers();
    });
    connect(m_canvas, &AnnotationCanvas::selectionChanged, this,
            [this](int) { refreshLayers(); });
    connect(m_canvas, &AnnotationCanvas::textRequested, this,
            &AnnotationDialog::onTextRequested);
    connect(m_canvas, &AnnotationCanvas::calloutRequested, this,
            &AnnotationDialog::onCalloutRequested);

    setActiveTool(AnnotationCanvas::Tool::Arrow);   // 设计默认：箭头
    m_undoStack.push_back(m_doc);
    m_undoIndex = 0;
    refreshLayers();
}

QWidget* AnnotationDialog::buildFloatTools(QWidget* host) {
    const int fh = fontMetrics().height();
    const int btn = qMax(34, fh * 29 / 10);   // 设计 38px @13px 基准 ≈ 2.9 字高

    auto* bar = new QWidget(host);
    bar->setObjectName(QStringLiteral("anTools"));
    // 悬浮子树背景清零 + 自绘底（FloatToolbar 同款问题域：全局 QSS 会涂底）。
    bar->setStyleSheet(QStringLiteral(
        "#anTools{background:palette(base);border:1px solid palette(mid);"
        "border-radius:%1px;}").arg(fh / 2));
    auto* lay = new QVBoxLayout(bar);
    lay->setContentsMargins(4, 6, 4, 6);
    lay->setSpacing(3);

    int index = 0;
    for (const ToolSpec& spec : toolSpecs()) {
        auto* b = new QToolButton(bar);
        b->setObjectName(spec.objectName);
        // C4b:设计矢量图标优先(随按钮文本色着色,字高派生尺寸);
        // 库缺该 id 时回退 Unicode 字形。着色统一走 retintToolIcons,
        // 主题切换(PaletteChange)时重渲。
        const int iconPx = b->fontMetrics().height() + 4;
        const QIcon icon = janus::ui::IconRepository::icon(
            spec.iconId, b->palette().color(QPalette::ButtonText), iconPx);
        if (!icon.isNull()) {
            b->setIcon(icon);
            b->setIconSize(QSize(iconPx, iconPx));
        } else {
            b->setText(spec.glyph);
        }
        b->setCheckable(true);
        b->setFixedSize(btn, btn);
        b->setToolTip(QStringLiteral("%1  %2").arg(spec.name, spec.key));
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QToolButton::clicked, this,
                [this, tool = spec.tool]() { setActiveTool(tool); });
        m_toolButtons.push_back(b);
        lay->addWidget(b);
        // 设计分组分隔线：select ｜ 绘制组 ｜ 放置组。
        if (index == 0 || index == 6) {
            auto* sep = new QFrame(bar);
            sep->setFrameShape(QFrame::HLine);
            sep->setFixedWidth(btn * 2 / 3);
            lay->addWidget(sep, 0, Qt::AlignHCenter);
        }
        ++index;
    }
    bar->adjustSize();
    return bar;
}

QWidget* AnnotationDialog::buildStylePanel() {
    auto* panel = new QWidget(this);
    const int fh = fontMetrics().height();
    panel->setFixedWidth(fh * 20);
    auto* lay = new QVBoxLayout(panel);
    lay->setContentsMargins(0, 0, 0, 0);

    // —— 样式 · 颜色（设计 7 色板） ——
    lay->addWidget(sectionLabel(qtTrId("样式"), panel));
    lay->addWidget(new QLabel(qtTrId("颜色"), panel));
    struct Sw { QColor c; QString name; };
    const Sw sws[] = {
        {QColor(0xe8, 0x48, 0x3c), QStringLiteral("anColorRed")},
        {QColor(0xf2, 0xa9, 0x3b), QStringLiteral("anColorOrange")},
        {QColor(0x36, 0xb3, 0x7e), QStringLiteral("anColorGreen")},
        {QColor(0x2e, 0xa8, 0xd8), QStringLiteral("anColorBlue")},
        {QColor(0xd6, 0x49, 0x9b), QStringLiteral("anColorMagenta")},
        {QColor(0xff, 0xff, 0xff), QStringLiteral("anColorWhite")},
        {QColor(0x1d, 0x23, 0x30), QStringLiteral("anColorBlack")},
    };
    auto* colorRow = new QHBoxLayout;
    const int sw = qMax(20, fh * 2);
    for (const Sw& s : sws) {
        auto* b = new QPushButton(panel);
        b->setObjectName(s.name);
        b->setCheckable(true);
        b->setFixedSize(sw, sw);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(QStringLiteral(
            "QPushButton{background:%1;border-radius:%2px;border:1px solid #8a93a6;}"
            "QPushButton:checked{border:2px solid #d6499b;}")
            .arg(s.c.name()).arg(sw / 2));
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
        colorRow->addWidget(b);
    }
    colorRow->addStretch(1);
    lay->addLayout(colorRow);

    // —— 描边粗细 / 不透明度 ——
    lay->addWidget(new QLabel(qtTrId("描边粗细"), panel));
    m_width = new QSlider(Qt::Horizontal, panel);
    m_width->setObjectName(QStringLiteral("anWidth"));
    m_width->setRange(1, 24);
    m_width->setValue(3);
    lay->addWidget(m_width);
    connect(m_width, &QSlider::valueChanged, this, [this](int v) {
        m_canvas->setLineWidth(v);
        applyStyle([v](Item& it) {
            if (it.type == Type::Blur || it.lineWidth == v) return false;
            it.lineWidth = v;
            return true;
        });
    });

    lay->addWidget(new QLabel(qtTrId("不透明度"), panel));
    m_opacity = new QSlider(Qt::Horizontal, panel);
    m_opacity->setObjectName(QStringLiteral("anOpacity"));
    m_opacity->setRange(10, 100);
    m_opacity->setValue(100);
    lay->addWidget(m_opacity);
    connect(m_opacity, &QSlider::valueChanged, this, [this](int v) {
        m_canvas->setOpacity(v / 100.0);
        applyStyle([v](Item& it) {
            if (it.type == Type::Blur
                || qFuzzyCompare(it.opacity + 1.0, v / 100.0 + 1.0)) return false;
            it.opacity = v / 100.0;
            return true;
        });
    });

    // —— 填充三段 ——
    lay->addWidget(new QLabel(qtTrId("填充"), panel));
    auto* fillRow = new QHBoxLayout;
    const struct { QString text; QString name; FillMode mode; } kFills[] = {
        {qtTrId("无"),     QStringLiteral("anFillNone"),        FillMode::None},
        {qtTrId("半透明"), QStringLiteral("anFillTranslucent"), FillMode::Translucent},
        {qtTrId("实色"),   QStringLiteral("anFillSolid"),       FillMode::Solid},
    };
    for (const auto& f : kFills) {
        auto* seg = new QPushButton(f.text, panel);
        seg->setObjectName(f.name);
        seg->setCheckable(true);
        seg->setChecked(f.mode == FillMode::None);
        seg->setAutoDefault(false);
        connect(seg, &QPushButton::clicked, this, [this, mode = f.mode, seg]() {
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
        fillRow->addWidget(seg);
    }
    lay->addLayout(fillRow);

    // —— 箭头端点三段 ——
    lay->addWidget(new QLabel(qtTrId("箭头端点"), panel));
    auto* capRow = new QHBoxLayout;
    const struct { QString text; QString name; ArrowCap cap; } kCaps[] = {
        {qtTrId("单向"), QStringLiteral("anCapSingle"), ArrowCap::Single},
        {qtTrId("双向"), QStringLiteral("anCapBoth"),   ArrowCap::Both},
        {qtTrId("无"),   QStringLiteral("anCapNone"),   ArrowCap::None},
    };
    for (const auto& c : kCaps) {
        auto* seg = new QPushButton(c.text, panel);
        seg->setObjectName(c.name);
        seg->setCheckable(true);
        seg->setChecked(c.cap == ArrowCap::Single);
        seg->setAutoDefault(false);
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
        capRow->addWidget(seg);
    }
    lay->addLayout(capRow);

    // —— 文字 ——
    lay->addWidget(sectionLabel(qtTrId("文字"), panel));
    lay->addWidget(new QLabel(qtTrId("字号"), panel));
    m_fontSize = new QSlider(Qt::Horizontal, panel);
    m_fontSize->setObjectName(QStringLiteral("anFontSize"));
    m_fontSize->setRange(10, 72);
    m_fontSize->setValue(22);
    lay->addWidget(m_fontSize);
    connect(m_fontSize, &QSlider::valueChanged, this, [this](int v) {
        m_canvas->setFontPointSize(v);
        applyStyle([v](Item& it) {
            if ((it.type != Type::Text && it.type != Type::Callout
                 && it.type != Type::StepNumber)
                || it.fontPointSize == v) return false;
            it.fontPointSize = v;
            return true;
        });
    });
    m_backplate = new QCheckBox(qtTrId("文字底色板"), panel);
    m_backplate->setObjectName(QStringLiteral("anTextBackplate"));
    m_backplate->setChecked(true);
    lay->addWidget(m_backplate);
    connect(m_backplate, &QCheckBox::toggled, this, [this](bool on) {
        m_canvas->setTextBackplate(on);
        applyStyle([on](Item& it) {
            if (it.type != Type::Text || it.textBackplate == on) return false;
            it.textBackplate = on;
            return true;
        });
    });

    // —— 标注图层 ——
    auto* layerHead = new QHBoxLayout;
    layerHead->addWidget(sectionLabel(qtTrId("标注图层"), panel));
    layerHead->addStretch(1);
    m_count = new QLabel(panel);
    m_count->setObjectName(QStringLiteral("anLayerCount"));
    layerHead->addWidget(m_count);
    lay->addLayout(layerHead);
    m_layerList = new QListWidget(panel);
    m_layerList->setObjectName(QStringLiteral("anLayerList"));
    lay->addWidget(m_layerList, /*stretch=*/1);
    auto* delBtn = new QPushButton(qtTrId("删除选中"), panel);
    delBtn->setObjectName(QStringLiteral("anDeleteSel"));
    delBtn->setAutoDefault(false);
    lay->addWidget(delBtn);

    connect(m_layerList, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem* cur, QListWidgetItem*) {
                if (m_restoring || !cur) return;
                m_canvas->selectId(cur->data(Qt::UserRole).toInt());
                // 设计语义：点图层行 → 切换到选择工具。
                setActiveTool(AnnotationCanvas::Tool::Select);
            });
    connect(delBtn, &QPushButton::clicked, this,
            [this] { m_canvas->deleteSelected(); });
    return panel;
}

QWidget* AnnotationDialog::buildFooter() {
    auto* bar = new QWidget(this);
    auto* lay = new QHBoxLayout(bar);
    lay->setContentsMargins(0, 0, 0, 0);

    auto* undoBtn = new QPushButton(qtTrId("撤销"), bar);
    undoBtn->setObjectName(QStringLiteral("anUndo"));
    auto* redoBtn = new QPushButton(qtTrId("重做"), bar);
    redoBtn->setObjectName(QStringLiteral("anRedo"));
    auto* clearBtn = new QPushButton(qtTrId("清除全部"), bar);
    clearBtn->setObjectName(QStringLiteral("anClearAll"));
    connect(undoBtn, &QPushButton::clicked, this, [this] { undo(); });
    connect(redoBtn, &QPushButton::clicked, this, [this] { redo(); });
    connect(clearBtn, &QPushButton::clicked, this, [this] { clearAll(); });

    m_outputHint = new QLabel(
        qtTrId("非破坏 · 标注存为可再编辑图层，随时改动"), bar);
    m_outputHint->setObjectName(QStringLiteral("anFootHint"));
    m_outputHint->setWordWrap(true);
    m_outputHintReset = new QTimer(this);
    m_outputHintReset->setSingleShot(true);
    m_outputHintReset->setInterval(3500);
    connect(m_outputHintReset, &QTimer::timeout, this, [this] {
        m_outputHint->setText(qtTrId("非破坏 · 标注存为可再编辑图层，随时改动"));
    });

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
    lay->addWidget(m_outputHint, /*stretch=*/1);
    lay->addWidget(cancel);
    lay->addWidget(apply);
    lay->addWidget(copyBtn);
    lay->addWidget(exportBtn);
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
}

void AnnotationDialog::setActiveTool(AnnotationCanvas::Tool tool) {
    m_canvas->setTool(tool);
    const auto& specs = toolSpecs();
    for (int i = 0; i < specs.size() && i < m_toolButtons.size(); ++i)
        m_toolButtons[i]->setChecked(specs[i].tool == tool);
    if (tool != AnnotationCanvas::Tool::Select) m_canvas->clearSelection();
    updateHint();
}

void AnnotationDialog::updateHint() {
    const auto& specs = toolSpecs();
    QString name;
    for (const ToolSpec& spec : specs)
        if (spec.tool == m_canvas->tool()) { name = spec.name; break; }
    m_hint->setText(qtTrId("已选 %1 工具 · %2")
                        .arg(name, hintFor(m_canvas->tool())));
    m_hint->adjustSize();
    positionOverlays();
}

void AnnotationDialog::positionOverlays() {
    if (!m_tools || !m_hint || !m_canvas) return;
    const int fh = fontMetrics().height();
    // 浮条贴画布左缘 18px、垂直居中（设计 .an-tools）。
    m_tools->adjustSize();
    m_tools->move(fh * 3 / 2,
                  qMax(0, (m_canvas->height() - m_tools->height()) / 2));
    m_tools->raise();
    // 提示条底部居中 18px。
    m_hint->adjustSize();
    m_hint->move(qMax(0, (m_canvas->width() - m_hint->width()) / 2),
                 qMax(0, m_canvas->height() - m_hint->height() - fh * 3 / 2));
    m_hint->raise();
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
    if (e->type() != QEvent::PaletteChange && e->type() != QEvent::StyleChange)
        return;
    const auto& specs = toolSpecs();
    for (int i = 0; i < m_toolButtons.size() && i < specs.size(); ++i) {
        QToolButton* b = m_toolButtons.at(i);
        if (!b || b->icon().isNull()) continue;   // 字形回退按钮无需重渲
        const int iconPx = b->fontMetrics().height() + 4;
        b->setIcon(janus::ui::IconRepository::icon(
            specs.at(i).iconId, b->palette().color(QPalette::ButtonText),
            iconPx));
    }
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
        auto* dot = new QLabel(w);
        dot->setFixedSize(fh - 2, fh - 2);
        dot->setStyleSheet(QStringLiteral("background:%1;border-radius:%2px;")
                               .arg(it->color.name()).arg((fh - 2) / 2));
        auto* meta = new QVBoxLayout;
        meta->setSpacing(0);
        auto* name = new QLabel(typeName(it->type), w);
        auto* sub = new QLabel(subtitleOf(*it), w);
        sub->setStyleSheet(QStringLiteral("color:#8a93a6;font-size:%1px;")
                               .arg(qMax(9, fh * 3 / 4)));
        meta->addWidget(name);
        meta->addWidget(sub);
        auto* eye = new QToolButton(w);
        eye->setObjectName(QStringLiteral("anLayerEye%1").arg(id));
        eye->setText(it->visible ? QStringLiteral("👁") : QStringLiteral("—"));
        eye->setToolTip(qtTrId("显示 / 隐藏"));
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
        if (!it->visible) w->setStyleSheet(QStringLiteral("color:#8a93a6;"));
        row->setSizeHint(w->sizeHint());
        m_layerList->setItemWidget(row, w);
        if (id == keep) m_layerList->setCurrentItem(row);
    }
    m_layerList->blockSignals(false);
    m_restoring = false;
    m_count->setText(QStringLiteral("%1").arg(m_doc.count()));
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
    QApplication::clipboard()->setImage(out);
    m_outputHint->setText(qtTrId("已复制标注图片，可直接粘贴"));
    m_outputHintReset->start();
}

void AnnotationDialog::applyAndAccept() {
    m_result = m_doc.flatten(m_source);
    accept();
}

}  // namespace annotation
