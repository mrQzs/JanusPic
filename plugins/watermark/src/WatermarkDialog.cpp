#include <QCoreApplication>
#include "WatermarkDialog.h"

#include "janus/plugin/IThemeService.h"
#include "janus/uikit/EditToolKit.h"
#include "janus/uikit/JanusSlider.h"

#include <QApplication>
#include <QButtonGroup>
#include <QColorDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cmath>
#include <iterator>

namespace {
// 画到图片上的内容色(B6-01「色」):不随主题,不受界面语义色约束。
struct ContentColor { QRgb rgb; const char* name; };
constexpr ContentColor kContentColors[] = {
    {0xE8483C, QT_TRID_NOOP("红")}, {0xF2A93B, QT_TRID_NOOP("橙")},
    {0x36B37E, QT_TRID_NOOP("绿")}, {0x2EA8D8, QT_TRID_NOOP("蓝")},
    {0xD6499B, QT_TRID_NOOP("品红")}, {0xFFFFFF, QT_TRID_NOOP("白")},
    {0x1D2330, QT_TRID_NOOP("墨")},
};
constexpr int kDefaultSwatch = 5;   // 白

const char* const kAnchorNames[9] = {
    QT_TRID_NOOP("左上"), QT_TRID_NOOP("上中"), QT_TRID_NOOP("右上"),
    QT_TRID_NOOP("左中"), QT_TRID_NOOP("居中"), QT_TRID_NOOP("右中"),
    QT_TRID_NOOP("左下"), QT_TRID_NOOP("下中"), QT_TRID_NOOP("右下")};

QLabel* monoValue(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setFont(janus::plugin::monoFont(l->font(), 12));
    l->setFixedWidth(52);
    l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return l;
}

janus::uikit::JanusSlider* editSlider(int lo, int hi, int value, QWidget* parent, bool bipolar = false) {
    auto* s = new janus::uikit::JanusSlider(Qt::Horizontal, parent);
    s->setKnobStyle(janus::uikit::JanusSlider::KnobStyle::Outline);
    s->setRange(lo, hi);
    s->setValue(value);
    s->setBipolar(bipolar);
    return s;
}

QHBoxLayout* sliderRow(QSlider* slider, QLabel* value) {
    auto* row = new QHBoxLayout;
    row->addWidget(slider, 1);
    row->addWidget(value);
    return row;
}

// 九宫格单元:26×20,选中实底强调环色。
class AnchorCell final : public QPushButton {
public:
    explicit AnchorCell(QWidget* parent) : QPushButton(parent) {
        setCheckable(true);
        setAutoDefault(false);
        setFixedSize(26, 20);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled()) p.setOpacity(0.45);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const QColor ring = palette().color(QPalette::Accent);
        if (isChecked()) {
            p.setPen(Qt::NoPen);
            p.setBrush(ring);
        } else {
            p.setPen(QPen(palette().color(QPalette::Mid), 1.0));
            p.setBrush(palette().color(QPalette::Base));
        }
        p.drawRoundedRect(r, 4, 4);
        if (hasFocus()) {
            p.setPen(QPen(ring, 1.5, Qt::DotLine));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(-1, -1, 1, 1), 5, 5);
        }
    }
};
}  // namespace

WatermarkDialog::WatermarkDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("watermarkDialog"));
    setWindowTitle(qtTrId("添加水印"));
    janus::uikit::fitDialogToScreen(this, QSize(1120, 720), QSize(900, 600));

    // 预览基图:高分屏与最大化下保持清晰细节。
    m_previewBase = source.width() > 1600 || source.height() > 1200
        ? source.scaled(1600, 1200, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    auto* stage = new QFrame(this);
    stage->setObjectName(QStringLiteral("editStage"));
    auto* stageLay = new QVBoxLayout(stage);
    stageLay->setContentsMargins(24, 56, 24, 24);
    m_preview = new QLabel(stage);
    m_preview->setObjectName(QStringLiteral("wmPreview"));
    m_preview->setMinimumSize(240, 160);
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);   // 不让预览图撑大窗口
    m_preview->setAlignment(Qt::AlignCenter);
    // 片6:预览上拖拽微调水印位置(offset);抓手光标提示可拖。规则 6:设计的
    // 「可拖动水印调整位置」读数胶囊改作提示。
    m_preview->setCursor(Qt::OpenHandCursor);
    m_preview->setToolTip(qtTrId("拖动水印调整位置"));
    m_preview->installEventFilter(this);
    stageLay->addWidget(m_preview, 1);
    m_compare = new janus::uikit::CompareSegment(
        {QStringLiteral("wmViewBefore"), QStringLiteral("wmViewCompare"),
         QStringLiteral("wmViewAfter")}, stage);
    connect(m_compare, &janus::uikit::CompareSegment::currentChanged, this,
            [this](int) { updatePreview(); });
    body->addWidget(stage, 1);

    auto* panel = new janus::uikit::EditPanel(this);
    panel->setFixedWidth(380);
    body->addWidget(panel);

    // ── 内容:类型(文字 / Logo)、文字或图片、字体、字号 ──
    auto* content = new janus::uikit::EditSection(qtTrId("内容"), panel);
    m_type = new janus::uikit::EditSegment({qtTrId("文字"), QStringLiteral("Logo")},
                                        {QStringLiteral("wmTypeText"), QStringLiteral("wmTypeLogo")},
                                        content);
    content->addRow(qtTrId("类型"), m_type);
    m_text = new QLineEdit(content);
    m_text->setObjectName(QStringLiteral("wmText"));
    m_text->setText(QStringLiteral("JanusPic"));
    m_textRows.push_back(content->addRow(qtTrId("文字"), m_text));

    // Logo / 图片水印(引擎 applyImageWatermark 已就绪)。
    auto* logoLay = new QHBoxLayout;
    logoLay->setSpacing(6);
    m_logoLabel = new QLabel(qtTrId("未选择"), content);
    m_logoLabel->setObjectName(QStringLiteral("wmLogoPath"));
    m_logoLabel->setProperty("janusRole", QStringLiteral("rowDesc"));
    auto* logoBtn = new QPushButton(qtTrId("更换…"), content);
    logoBtn->setObjectName(QStringLiteral("wmLogoImport"));
    logoBtn->setAutoDefault(false);
    auto* logoClear = new QPushButton(qtTrId("清除"), content);
    logoClear->setObjectName(QStringLiteral("wmLogoClear"));
    logoClear->setAutoDefault(false);
    logoLay->addWidget(m_logoLabel, 1);
    logoLay->addWidget(logoBtn);
    logoLay->addWidget(logoClear);
    m_logoRow = content->addRow(qtTrId("图片"), logoLay);
    m_logoRow->hide();
    const auto importLogo = [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, qtTrId("导入 Logo"), QString(),
            qtTrId("图片 (*.png *.jpg *.jpeg *.webp *.bmp)"));
        if (path.isEmpty()) return false;
        QImage img(path);
        if (img.isNull()) return false;
        m_logo = img;
        m_logoLabel->setText(QFileInfo(path).fileName());
        m_logoLabel->setToolTip(QDir::toNativeSeparators(path));
        return true;
    };
    connect(logoBtn, &QPushButton::clicked, this, [this, importLogo]() {
        if (importLogo()) updatePreview();
    });
    connect(logoClear, &QPushButton::clicked, this, [this]() {
        m_logo = QImage();
        m_logoLabel->setText(qtTrId("未选择"));
        m_logoLabel->setToolTip(QString());
        setLogoMode(false);
    });
    connect(m_type, &janus::uikit::EditSegment::currentChanged, this, [this, importLogo](int i) {
        // 选 Logo 但还没有图:先选图,取消就退回文字。
        if (i == 1 && m_logo.isNull() && !importLogo()) {
            m_type->setCurrent(0);
            return;
        }
        setLogoMode(i == 1);
    });

    m_font = new QFontComboBox(content);
    m_font->setObjectName(QStringLiteral("wmFont"));
    m_textRows.push_back(content->addRow(qtTrId("字体"), m_font));
    m_size = editSlider(6, 400, 24, content);
    m_size->setObjectName(QStringLiteral("wmSize"));
    m_sizeValue = monoValue(QStringLiteral("24 px"), content);
    m_textRows.push_back(content->addRow(qtTrId("字号"), sliderRow(m_size, m_sizeValue)));
    m_size->setAccessibleName(qtTrId("字号"));
    panel->addSection(content);

    // ── 外观:内容色、效果、不透明度 ──
    auto* look = new janus::uikit::EditSection(qtTrId("外观"), panel);
    auto* swatchLay = new QHBoxLayout;
    swatchLay->setSpacing(0);
    m_swatches = new QButtonGroup(this);
    m_swatches->setExclusive(true);
    for (int i = 0; i < int(std::size(kContentColors)); ++i) {
        auto* sw = new janus::uikit::EditSwatch(QColor(kContentColors[i].rgb),
                                             qtTrId(kContentColors[i].name), look);
        sw->setObjectName(QStringLiteral("wmSwatch%1").arg(i));
        m_swatches->addButton(sw, i);
        swatchLay->addWidget(sw);
    }
    auto* colorBtn = new QPushButton(QStringLiteral("…"), look);
    colorBtn->setObjectName(QStringLiteral("wmColor"));
    colorBtn->setAutoDefault(false);
    colorBtn->setFixedSize(30, 26);
    colorBtn->setToolTip(qtTrId("自定义颜色…"));
    colorBtn->setAccessibleName(qtTrId("自定义颜色"));
    swatchLay->addSpacing(4);
    swatchLay->addWidget(colorBtn);
    swatchLay->addStretch(1);
    m_swatches->button(kDefaultSwatch)->setChecked(true);
    m_color = QColor(kContentColors[kDefaultSwatch].rgb);
    look->addRow(qtTrId("颜色"), swatchLay);
    connect(m_swatches, &QButtonGroup::idClicked, this, [this](int id) {
        m_color = QColor(kContentColors[id].rgb);
        updatePreview();
    });
    connect(colorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_color, this, qtTrId("文字颜色"));
        if (!c.isValid()) return;
        m_color = c;
        // 自定义色与色板都不同时,色板全不选。
        m_swatches->setExclusive(false);
        for (QAbstractButton* b : m_swatches->buttons())
            b->setChecked(static_cast<janus::uikit::EditSwatch*>(b)->color() == c);
        m_swatches->setExclusive(true);
        updatePreview();
    });

    // 效果四选一(无 / 阴影 / 描边 / 底板);描边时多一行宽度。
    m_fx = new janus::uikit::EditSegment(
        {qtTrId("无"), qtTrId("阴影"), qtTrId("描边"), qtTrId("底板")},
        {QStringLiteral("wmFx0"), QStringLiteral("wmFx1"), QStringLiteral("wmFx2"),
         QStringLiteral("wmFx3")}, look);
    look->addRow(qtTrId("效果"), m_fx);
    connect(m_fx, &janus::uikit::EditSegment::currentChanged, this,
            [this](int i) { selectEffect(i); });
    m_stroke = new QSpinBox(look);
    m_stroke->setObjectName(QStringLiteral("wmStroke"));
    m_stroke->setRange(1, 20);
    m_stroke->setValue(2);
    m_stroke->setSuffix(QStringLiteral(" px"));
    m_strokeRow = look->addRow(qtTrId("描边宽度"), m_stroke);
    m_strokeRow->hide();
    connect(m_stroke, &QSpinBox::valueChanged, this, [this]() { updatePreview(); });

    m_opacity = editSlider(0, 100, 80, look);
    m_opacity->setObjectName(QStringLiteral("wmOpacity"));
    m_opacityValue = monoValue(QStringLiteral("80%"), look);
    look->addRow(qtTrId("不透明度"), sliderRow(m_opacity, m_opacityValue));
    m_opacity->setAccessibleName(qtTrId("不透明度"));
    panel->addSection(look);

    // ── 位置:九宫格、平铺、旋转、边距 ──
    auto* place = new janus::uikit::EditSection(qtTrId("位置"), panel);
    auto* gridHost = new QFrame(place);
    gridHost->setObjectName(QStringLiteral("wmAnchor"));
    gridHost->setProperty("janusMsg", QStringLiteral("info"));
    gridHost->setAccessibleName(qtTrId("位置"));
    auto* grid = new QGridLayout(gridHost);
    grid->setContentsMargins(4, 4, 4, 4);
    grid->setSpacing(4);
    m_anchors = new QButtonGroup(this);
    m_anchors->setExclusive(true);
    for (int i = 0; i < 9; ++i) {
        auto* cell = new AnchorCell(gridHost);
        cell->setObjectName(QStringLiteral("wmAnchor%1").arg(i));
        cell->setToolTip(qtTrId(kAnchorNames[i]));
        cell->setAccessibleName(qtTrId(kAnchorNames[i]));
        m_anchors->addButton(cell, i);
        grid->addWidget(cell, i / 3, i % 3);
    }
    m_anchors->button(m_anchorIndex)->setChecked(true);
    connect(m_anchors, &QButtonGroup::idClicked, this, [this](int id) { selectAnchor(id); });
    m_anchorValue = new QLabel(qtTrId(kAnchorNames[m_anchorIndex]), place);
    m_anchorValue->setProperty("janusRole", QStringLiteral("rowDesc"));
    auto* anchorLay = new QHBoxLayout;
    anchorLay->setSpacing(10);
    anchorLay->addWidget(gridHost);
    anchorLay->addWidget(m_anchorValue, 1);
    place->addRow(qtTrId("九宫格"), anchorLay);

    m_tile = new janus::uikit::EditSwitch(QString(), place);
    m_tile->setObjectName(QStringLiteral("wmTile"));
    place->addRow(qtTrId("平铺"), m_tile);
    m_rotation = editSlider(-90, 90, 0, place, true);
    m_rotation->setObjectName(QStringLiteral("wmRotation"));
    m_rotationValue = monoValue(QStringLiteral("0°"), place);
    place->addRow(qtTrId("旋转"), sliderRow(m_rotation, m_rotationValue));
    m_rotation->setAccessibleName(qtTrId("旋转"));
    m_margin = editSlider(0, 48, 0, place);
    m_margin->setObjectName(QStringLiteral("wmMargin"));
    m_marginValue = monoValue(QStringLiteral("0 px"), place);
    place->addRow(qtTrId("边距"), sliderRow(m_margin, m_marginValue));
    m_margin->setAccessibleName(qtTrId("边距"));
    panel->addSection(place);

    // ── 统一底栏 ──
    auto* footer = new janus::uikit::EditFooter(this);
    footer->setHistoryVisible(false);
    root->addWidget(footer);
    connect(footer->resetButton(), &QPushButton::clicked, this, &WatermarkDialog::resetAll);
    connect(footer->cancelButton(), &QPushButton::clicked, this, &QDialog::reject);
    connect(footer->applyButton(), &QPushButton::clicked, this, [this] {
        m_saveAsRequested = false;
        accept();
    });
    connect(footer->applySaveAsButton(), &QPushButton::clicked, this, [this] {
        m_saveAsRequested = true;   // accept 后插件在应用成功后发 save-as.requested
        accept();
    });

    connect(m_text, &QLineEdit::textChanged, this, [this]() { updatePreview(); });
    connect(m_size, &QSlider::valueChanged, this, [this](int v) {
        m_sizeValue->setText(QStringLiteral("%1 px").arg(v));
        updatePreview();
    });
    connect(m_opacity, &QSlider::valueChanged, this, [this](int v) {
        m_opacityValue->setText(QStringLiteral("%1%").arg(v));
        updatePreview();
    });
    connect(m_tile, &QCheckBox::toggled, this, [this](bool on) {
        m_tile->setText(on ? qtTrId("整图重复") : QString());
        // 平铺无锚点 / 边距语义。
        m_margin->setEnabled(!on);
        for (QAbstractButton* b : m_anchors->buttons()) b->setEnabled(!on);
        m_anchorValue->setText(on ? qtTrId("平铺时不可用") : qtTrId(kAnchorNames[m_anchorIndex]));
        m_offset = QPoint();   // 片6修正:offset 在 tile(相位)/非 tile(锚点)
                               // 语义不同,切换即复位防跳位(Codex 中级项)
        updatePreview();
    });
    connect(m_font, &QFontComboBox::currentFontChanged, this,
            [this]() { updatePreview(); });
    connect(m_rotation, &QSlider::valueChanged, this, [this](int v) {
        m_rotationValue->setText(QStringLiteral("%1°").arg(v));
        updatePreview();
    });
    connect(m_margin, &QSlider::valueChanged, this, [this](int v) {
        m_marginValue->setText(QStringLiteral("%1 px").arg(v));
        updatePreview();
    });

    updatePreview();
}

void WatermarkDialog::selectEffect(int index) {
    m_fx->setCurrent(index);
    m_strokeRow->setVisible(index == 2);
    updatePreview();
}

void WatermarkDialog::selectAnchor(int index) {
    if (index < 0 || index > 8) return;
    m_anchors->button(index)->setChecked(true);
    if (index == m_anchorIndex) return;
    m_anchorIndex = index;
    m_anchorValue->setText(qtTrId(kAnchorNames[index]));
    m_offset = QPoint();   // 片6:换锚点=重新定位,拖拽偏移复位
    updatePreview();
}

void WatermarkDialog::setLogoMode(bool logo) {
    m_logoMode = logo && !m_logo.isNull();
    m_type->setCurrent(m_logoMode ? 1 : 0);
    m_logoRow->setVisible(m_logoMode);
    for (QWidget* row : m_textRows) row->setVisible(!m_logoMode);
    updatePreview();
}

void WatermarkDialog::resetAll() {
    {
        const QSignalBlocker b1(m_size), b2(m_opacity), b3(m_rotation), b4(m_margin),
            b5(m_tile), b6(m_stroke);
        m_size->setValue(24);
        m_opacity->setValue(80);
        m_rotation->setValue(0);
        m_margin->setValue(0);
        m_tile->setChecked(false);
        m_stroke->setValue(2);
    }
    m_sizeValue->setText(QStringLiteral("24 px"));
    m_opacityValue->setText(QStringLiteral("80%"));
    m_rotationValue->setText(QStringLiteral("0°"));
    m_marginValue->setText(QStringLiteral("0 px"));
    m_tile->setText(QString());
    m_margin->setEnabled(true);
    for (QAbstractButton* b : m_anchors->buttons()) b->setEnabled(true);
    m_swatches->button(kDefaultSwatch)->setChecked(true);
    m_color = QColor(kContentColors[kDefaultSwatch].rgb);
    m_fx->setCurrent(0);
    m_strokeRow->hide();
    m_anchorIndex = -1;
    selectAnchor(int(watermark::Anchor::BottomRight));
    m_offset = QPoint();
    m_compare->setCurrent(2);
    setLogoMode(false);
}

watermark::TextStyle WatermarkDialog::textStyle() const {
    watermark::TextStyle s;
    s.text = m_text->text();
    // 基于应用字体（显式携带 family），避免空 family 在某些字体环境下渲染失败。
    QFont f = m_font ? m_font->currentFont() : QApplication::font();
    f.setPointSize(m_size->value());
    s.font = f;
    s.color = m_color;
    const int fx = m_fx->current();
    s.strokeWidth = fx == 2 ? m_stroke->value() : 0;
    s.shadow = fx == 1;
    s.backplate = fx == 3;
    return s;
}

void WatermarkDialog::setInitialState(const watermark::TextStyle& s, const watermark::Placement& p) {
    setLogoMode(false);
    m_text->setText(s.text);
    m_font->setCurrentFont(s.font);
    m_size->setValue(s.font.pointSize());
    m_color = s.color;
    m_swatches->setExclusive(false);
    for (QAbstractButton* b : m_swatches->buttons())
        b->setChecked(static_cast<janus::uikit::EditSwatch*>(b)->color() == s.color);
    m_swatches->setExclusive(true);
    if (s.strokeWidth > 0) m_stroke->setValue(s.strokeWidth);
    selectEffect(s.strokeWidth > 0 ? 2 : s.shadow ? 1 : s.backplate ? 3 : 0);
    m_opacity->setValue(qRound(p.opacity * 100));
    m_rotation->setValue(p.rotationDeg);
    m_margin->setValue(p.margin);
    selectAnchor(int(p.anchor));
    m_tile->setChecked(p.tile);
    m_offset = p.offset;   // 换锚点 / 切平铺都会清偏移,最后再放回去
    updatePreview();
}

watermark::Placement WatermarkDialog::placement() const {
    watermark::Placement p;
    p.anchor = watermark::Anchor(m_anchorIndex);
    p.opacity = m_opacity->value() / 100.0;
    p.tile = m_tile->isChecked();
    p.rotationDeg = m_rotation ? m_rotation->value() : 0;
    p.margin = m_margin ? m_margin->value() : 0;
    p.offset = m_offset;   // 片6:画布拖拽微调(源图像素)
    return p;
}

double WatermarkDialog::previewScale() const {
    return (m_source.width() > 0 && m_previewBase.width() > 0)
               ? double(m_previewBase.width()) / double(m_source.width())
               : 1.0;
}

bool WatermarkDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched != m_preview) return QDialog::eventFilter(watched, event);
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::LeftButton) break;
        // 仅 pixmap 实际区域(QLabel 居中留白不算画布,Codex 中级项)。
        const QPixmap pm = m_preview->pixmap();
        if (!pm.isNull()) {
            const QSize ps = pm.deviceIndependentSize().toSize();
            const QRect pmRect(QPoint((m_preview->width() - ps.width()) / 2,
                                      (m_preview->height() - ps.height()) / 2),
                               ps);
            if (!pmRect.contains(me->pos())) break;
        }
        m_dragging = true;
        m_dragLast = me->pos();
        m_preview->setCursor(Qt::ClosedHandCursor);
        return true;
    }
    case QEvent::MouseMove: {
        if (!m_dragging) break;
        auto* me = static_cast<QMouseEvent*>(event);
        const QPoint delta = me->pos() - m_dragLast;
        m_dragLast = me->pos();
        // 预览像素 → 源图像素(scale≤1 时放大);极端比例钳制防暴增
        // (Codex 中级项)。跟手累计,实时重渲。
        const QPixmap pm = m_preview->pixmap();
        const double scale = (m_source.width() > 0 && !pm.isNull()
                              && pm.deviceIndependentSize().width() > 0.0)
            ? pm.deviceIndependentSize().width() / double(m_source.width())
            : qMax(previewScale(), 1e-6);
        m_offset += QPoint(int(std::lround(delta.x() / scale)),
                           int(std::lround(delta.y() / scale)));
        updatePreview();
        return true;
    }
    case QEvent::MouseButtonRelease: {
        if (!m_dragging) break;
        m_dragging = false;
        m_preview->setCursor(Qt::OpenHandCursor);
        return true;
    }
    default:
        break;
    }
    return QDialog::eventFilter(watched, event);
}

void WatermarkDialog::updatePreview() {
    if (m_previewBase.isNull() || !m_preview) return;
    const int mode = m_compare ? m_compare->current() : 2;
    QImage shown;
    if (mode != 0) {
        if (!m_logo.isNull() && m_logoMode) {
            // 所见即所得:Logo 按预览缩略比例等比缩小(与 accept 全尺寸一致),
            // margin/offset 同步缩放(Codex review 高级项)。
            const double scale = previewScale();
            QImage mark = m_logo;
            if (scale < 1.0 && mark.width() > 1)
                mark = mark.scaledToWidth(
                    qMax(1, int(std::lround(mark.width() * scale))),
                    Qt::SmoothTransformation);
            watermark::Placement pl = placement();
            pl.offset = QPoint(int(std::lround(pl.offset.x() * scale)),
                               int(std::lround(pl.offset.y() * scale)));
            pl.margin = int(std::lround(pl.margin * scale));
            shown = watermark::applyImageWatermark(m_previewBase, mark, pl);
        } else {
            // 片6:offset 语义为源图像素,预览按比例缩放保证拖拽跟手
            // (margin/字号维持既有"简化处理"不缩)。
            watermark::Placement pl = placement();
            const double scale = previewScale();
            pl.offset = QPoint(int(std::lround(pl.offset.x() * scale)),
                               int(std::lround(pl.offset.y() * scale)));
            shown = watermark::applyTextWatermark(m_previewBase, textStyle(), pl);
        }
    }
    if (mode == 0) {
        shown = m_previewBase;
    } else if (mode == 1 && !shown.isNull()) {
        // 对比:左原图右结果,中缝 2px 白线。
        shown = shown.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPainter p(&shown);
        const int half = shown.width() / 2;
        p.drawImage(QRect(0, 0, half, shown.height()), m_previewBase,
                    QRect(0, 0, half, m_previewBase.height()));
        p.fillRect(QRect(half - 1, 0, 2, shown.height()), Qt::white);
    }
    if (!shown.isNull()) janus::uikit::presentFittedPreview(m_preview, shown, m_source.size());
}
