#include "janus/ui/EditToolKit.h"

#include "janus/core/ThemeTokens.h"
#include "janus/ui/IconRepository.h"

#include <QButtonGroup>
#include <QEvent>
#include <QGuiApplication>
#include <QScreen>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QStyle>
#include <QStyleOptionButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

ThemeMode modeOf(const QWidget* w) {
    return w->palette().color(QPalette::Window).lightness() < 128 ? ThemeMode::Dark
                                                                  : ThemeMode::Light;
}
QColor token(const QWidget* w, ThemeToken t) { return janus::core::tokenColor(t, modeOf(w)); }
QColor chrome(const QWidget* w, janus::core::ChromeToken t) {
    return janus::core::chromeColor(t, modeOf(w));
}

// 浮层钉角:父件尺寸变化、浮层自身内容变化时重新摆放。
class CornerPin final : public QObject {
public:
    CornerPin(QWidget* overlay, Qt::Corner corner, const QPoint& margin)
        : QObject(overlay), m_overlay(overlay), m_corner(corner), m_margin(margin) {
        if (QWidget* p = overlay->parentWidget()) p->installEventFilter(this);
        overlay->installEventFilter(this);
        place(true);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == m_overlay) {
            if (event->type() == QEvent::LayoutRequest || event->type() == QEvent::Show)
                place(true);
            else if (event->type() == QEvent::Resize)
                place(false);
        } else if (event->type() == QEvent::Resize) {
            place(true);
        }
        return false;
    }

private:
    void place(bool fit) {
        QWidget* p = m_overlay->parentWidget();
        if (!p) return;
        if (fit) m_overlay->resize(m_overlay->sizeHint().expandedTo(m_overlay->minimumSizeHint()));
        const QSize s = m_overlay->size();
        const bool right = m_corner == Qt::TopRightCorner || m_corner == Qt::BottomRightCorner;
        const bool bottom = m_corner == Qt::BottomLeftCorner || m_corner == Qt::BottomRightCorner;
        m_overlay->move(right ? p->width() - s.width() - m_margin.x() : m_margin.x(),
                        bottom ? p->height() - s.height() - m_margin.y() : m_margin.y());
        m_overlay->raise();
    }

    QWidget*   m_overlay;
    Qt::Corner m_corner;
    QPoint     m_margin;
};

QFont pxFont(const QWidget* w, qreal px, int weight = QFont::Normal) {
    QFont f = w->font();
    f.setPixelSize(qRound(px));
    f.setWeight(QFont::Weight(weight));
    return f;
}
}  // namespace

void pinOverlay(QWidget* overlay, Qt::Corner corner, const QPoint& margin) {
    if (overlay) new CornerPin(overlay, corner, margin);
}

void fitDialogToScreen(QWidget* dialog, const QSize& preferred, const QSize& minimum) {
    if (!dialog) return;
    QScreen* screen = dialog->parentWidget() ? dialog->parentWidget()->screen() : dialog->screen();
    if (!screen) screen = QGuiApplication::primaryScreen();
    QSize size = preferred;
    if (screen) {
        // 1920×1080 · 150% 的工作区只有约 1280×690:留 8% 余量,底栏不压到任务栏下。
        const QSize avail = screen->availableGeometry().size() * 0.92;
        size = preferred.boundedTo(avail);
    }
    dialog->setMinimumSize(minimum.boundedTo(size));
    dialog->resize(size);
}

// ── EditFooter ──────────────────────────────────────────────────────────────

EditFooter::EditFooter(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("editFooter"));
    // 样式按属性选(调用方改 objectName 也不掉样式,AGENT_LEARNINGS 第 29 条)。
    setProperty("janusEditFooter", true);
    setFixedHeight(56);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(16, 0, 16, 0);
    row->setSpacing(8);
    const auto make = [this](const QString& text, const char* name) {
        auto* b = new QPushButton(text, this);
        b->setObjectName(QLatin1String(name));
        b->setAutoDefault(false);
        return b;
    };
    m_undo = make({}, "editUndo");
    m_undo->setToolTip(qtTrId("撤销 (Ctrl+Z)"));
    m_undo->setAccessibleName(qtTrId("撤销"));
    m_redo = make({}, "editRedo");
    m_redo->setToolTip(qtTrId("重做 (Ctrl+Y)"));
    m_redo->setAccessibleName(qtTrId("重做"));
    m_reset = make(qtTrId("重置"), "editReset");
    m_reset->setToolTip(qtTrId("重置全部参数"));
    for (QPushButton* b : {m_undo, m_redo}) b->setFixedSize(34, 32);
    m_reset->setFixedHeight(32);
    row->addWidget(m_undo);
    row->addWidget(m_redo);
    row->addWidget(m_reset);
    row->addStretch(1);
    m_cancel = make(qtTrId("取消"), "editCancel");
    m_saveAs = make(qtTrId("应用并另存为…"), "editApplySaveAs");
    m_apply = make(qtTrId("应用"), "editApply");
    m_apply->setProperty("janusPrimary", true);
    m_apply->setDefault(true);
    // 规则 6:设计底栏中间那句说明改作「应用」的提示与读屏描述。
    m_apply->setToolTip(qtTrId("写入当前编辑结果，不改原文件；保存请用「应用并另存为…」或「安全另存」"));
    m_apply->setAccessibleDescription(m_apply->toolTip());
    for (QPushButton* b : {m_cancel, m_saveAs, m_apply}) {
        b->setFixedHeight(32);
        row->addWidget(b);
    }
    m_cancel->setProperty("janusFooterMain", true);
    m_apply->setProperty("janusFooterMain", true);
    retint();
}

void EditFooter::setHistoryVisible(bool visible) {
    m_undo->setVisible(visible);
    m_redo->setVisible(visible);
}

void EditFooter::changeEvent(QEvent* event) {
    QFrame::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) retint();
}

void EditFooter::retint() {
    const QColor ink = palette().color(QPalette::ButtonText);
    m_undo->setIcon(IconRepository::icon(QStringLiteral("undo"), ink, 15));
    m_redo->setIcon(IconRepository::icon(QStringLiteral("redo"), ink, 15));
    m_reset->setIcon(IconRepository::icon(QStringLiteral("refresh"), ink, 15));
}

// ── CompareSegment / StageTag ───────────────────────────────────────────────

CompareSegment::CompareSegment(const QStringList& names, QWidget* stage) : QWidget(stage) {
    setObjectName(QStringLiteral("editCompareRow"));
    setAttribute(Qt::WA_TranslucentBackground);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    auto* capsule = new QFrame(this);
    capsule->setObjectName(QStringLiteral("editCompare"));
    capsule->setAccessibleName(qtTrId("对比"));
    auto* seg = new QHBoxLayout(capsule);
    seg->setContentsMargins(2, 2, 2, 2);
    seg->setSpacing(2);
    m_group = new QButtonGroup(this);
    m_group->setExclusive(true);
    const QStringList labels{qtTrId("原图"), qtTrId("对比"), qtTrId("结果")};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(labels[i], capsule);
        if (i < names.size()) b->setObjectName(names[i]);
        b->setCheckable(true);
        b->setAutoDefault(false);
        b->setCursor(Qt::PointingHandCursor);
        m_group->addButton(b, i);
        seg->addWidget(b);
    }
    m_group->button(2)->setChecked(true);
    connect(m_group, &QButtonGroup::idClicked, this, &CompareSegment::currentChanged);
    row->addWidget(capsule);
    m_note = new QLabel(this);
    m_note->setObjectName(QStringLiteral("editCompareNote"));
    m_note->hide();
    row->addWidget(m_note);
    pinOverlay(this, Qt::TopLeftCorner, QPoint(16, 14));
}

int CompareSegment::current() const { return m_group->checkedId(); }

void CompareSegment::setCurrent(int index) {
    if (QAbstractButton* b = m_group->button(index)) b->setChecked(true);
}

QPushButton* CompareSegment::button(int index) const {
    return qobject_cast<QPushButton*>(m_group->button(index));
}

void CompareSegment::setNote(const QString& text) {
    m_note->setText(text);
    m_note->setVisible(!text.isEmpty());
}

StageTag::StageTag(QWidget* stage) : QLabel(stage) {
    setObjectName(QStringLiteral("editStageTag"));
    hide();
    pinOverlay(this, Qt::TopRightCorner, QPoint(14, 14));
}

void StageTag::setTag(const QString& text) {
    setText(text);
    setVisible(!text.isEmpty());
    adjustSize();
}

// ── EditSegment ─────────────────────────────────────────────────────────────

EditSegment::EditSegment(const QStringList& labels, const QStringList& names, QWidget* parent)
    : QFrame(parent) {
    setObjectName(QStringLiteral("editSeg"));
    setProperty("janusEditSeg", true);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(2, 2, 2, 2);
    row->setSpacing(2);
    m_group = new QButtonGroup(this);
    m_group->setExclusive(true);
    for (int i = 0; i < labels.size(); ++i) {
        auto* b = new QPushButton(labels[i], this);
        if (i < names.size() && !names[i].isEmpty()) b->setObjectName(names[i]);
        b->setCheckable(true);
        b->setAutoDefault(false);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_group->addButton(b, i);
        m_buttons.push_back(b);
        row->addWidget(b);
    }
    if (!m_buttons.isEmpty()) m_buttons.first()->setChecked(true);
    connect(m_group, &QButtonGroup::idClicked, this, &EditSegment::currentChanged);
}

int EditSegment::current() const { return m_group->checkedId(); }

void EditSegment::setCurrent(int index) {
    if (QAbstractButton* b = m_group->button(index)) b->setChecked(true);
}

QPushButton* EditSegment::button(int index) const {
    return index >= 0 && index < m_buttons.size() ? m_buttons[index] : nullptr;
}

// ── EditSection ─────────────────────────────────────────────────────────────

EditSection::EditSection(const QString& title, QWidget* parent) : QFrame(parent) {
    setProperty("janusEditSection", true);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(18, 12, 18, 12);
    outer->setSpacing(8);
    auto* head = new QHBoxLayout;
    head->setContentsMargins(0, 0, 0, 0);
    head->setSpacing(8);
    m_toggle = new QToolButton(this);
    m_toggle->setProperty("janusRole", QStringLiteral("editSectionToggle"));
    m_toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_toggle->setIconSize(QSize(12, 12));
    m_toggle->setText(title);
    m_toggle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_toggle->hide();
    connect(m_toggle, &QToolButton::clicked, this, [this] { setExpanded(!m_expanded); });
    m_title = new QLabel(title, this);
    m_title->setProperty("janusRole", QStringLiteral("editSectionTitle"));
    m_note = new QLabel(this);
    m_note->setProperty("janusRole", QStringLiteral("editSectionNote"));
    m_note->hide();
    head->addWidget(m_toggle, 1);
    head->addWidget(m_title, 1);
    head->addWidget(m_note);
    outer->addLayout(head);
    m_bodyHost = new QWidget(this);
    m_body = new QVBoxLayout(m_bodyHost);
    m_body->setContentsMargins(0, 0, 0, 0);
    m_body->setSpacing(8);
    outer->addWidget(m_bodyHost);
    setAccessibleName(title);
}

QWidget* EditSection::addRow(const QString& label, QWidget* field, int labelWidth) {
    auto* holder = new QHBoxLayout;
    holder->addWidget(field, 1);
    if (!label.isEmpty() && field->accessibleName().isEmpty()) field->setAccessibleName(label);
    QWidget* row = addRow(label, holder, labelWidth);
    if (auto* l = row->findChild<QLabel*>(QStringLiteral("editRowLabel"), Qt::FindDirectChildrenOnly))
        l->setBuddy(field);
    return row;
}

QWidget* EditSection::addRow(const QString& label, QLayout* field, int labelWidth) {
    auto* row = new QWidget(m_bodyHost);
    row->setObjectName(QStringLiteral("editRow"));
    auto* lay = new QHBoxLayout(row);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(10);
    if (!label.isEmpty()) {
        auto* l = new QLabel(label, row);
        l->setObjectName(QStringLiteral("editRowLabel"));
        l->setProperty("janusRole", QStringLiteral("editRowLabel"));
        l->setFixedWidth(labelWidth);
        lay->addWidget(l);
    }
    field->setContentsMargins(0, 0, 0, 0);
    lay->addLayout(field, 1);
    row->setMinimumHeight(24);
    m_body->addWidget(row);
    return row;
}

void EditSection::addWidget(QWidget* widget) { m_body->addWidget(widget); }

void EditSection::setTitle(const QString& title) {
    m_title->setText(title);
    m_toggle->setText(title);
    setAccessibleName(title);
}

void EditSection::setNote(const QString& text, bool warning) {
    m_note->setText(text);
    m_note->setProperty("janusTone", warning ? QStringLiteral("warning") : QString());
    m_note->style()->unpolish(m_note);
    m_note->style()->polish(m_note);
    m_note->setVisible(!text.isEmpty());
}

void EditSection::setCollapsible(bool on) {
    m_collapsible = on;
    setProperty("janusCollapsible", on);
    m_toggle->setVisible(on);
    m_title->setVisible(!on);
    if (auto* outer = qobject_cast<QVBoxLayout*>(layout())) {
        // T2:38px 标题行贴边,正文缩进 16、底 12。
        outer->setContentsMargins(on ? 16 : 18, on ? 0 : 12, on ? 16 : 18, on ? 0 : 12);
        outer->setSpacing(on ? 0 : 8);
        m_body->setContentsMargins(0, 0, 0, on ? 12 : 0);
    }
    m_toggle->setFixedHeight(on ? 38 : QWIDGETSIZE_MAX);
    style()->unpolish(this);
    style()->polish(this);
    retintChevron();
}

void EditSection::setExpanded(bool on) {
    if (m_expanded == on) return;
    m_expanded = on;
    m_bodyHost->setVisible(on);
    m_toggle->setAccessibleDescription(on ? qtTrId("已展开") : qtTrId("已折叠"));
    retintChevron();
    emit expandedChanged(on);
}

void EditSection::changeEvent(QEvent* event) {
    QFrame::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) retintChevron();
}

void EditSection::retintChevron() {
    if (!m_collapsible) return;
    m_toggle->setIcon(IconRepository::icon(
        m_expanded ? QStringLiteral("chevron-down") : QStringLiteral("next"),
        token(this, ThemeToken::TextFaint), 12));
}

// ── EditPanel ───────────────────────────────────────────────────────────────

EditPanel::EditPanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("editPanel"));
    setProperty("janusEditPanel", true);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    m_header = new QFrame(this);
    m_header->setObjectName(QStringLiteral("editPanelHeader"));
    m_header->setFixedHeight(44);
    auto* head = new QHBoxLayout(m_header);
    head->setContentsMargins(16, 0, 16, 0);
    head->setSpacing(8);
    m_title = new QLabel(m_header);
    m_title->setObjectName(QStringLiteral("editPanelTitle"));
    m_sub = new QLabel(m_header);
    m_sub->setObjectName(QStringLiteral("editPanelSub"));
    head->addWidget(m_title, 1);
    head->addWidget(m_sub);
    m_header->hide();
    outer->addWidget(m_header);
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("editPanelScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget(scroll);
    content->setObjectName(QStringLiteral("editPanelContent"));
    m_list = new QVBoxLayout(content);
    m_list->setContentsMargins(0, 0, 0, 0);
    m_list->setSpacing(0);
    m_list->addStretch(1);
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);
}

void EditPanel::setHeader(const QString& title, const QString& sub) {
    m_title->setText(title);
    setSub(sub);
    m_header->show();
    setAccessibleName(title);
}

void EditPanel::setSub(const QString& sub) {
    m_sub->setText(sub);
    m_sub->setVisible(!sub.isEmpty());
}

void EditPanel::addSection(EditSection* section) { addWidget(section); }

void EditPanel::addWidget(QWidget* widget) {
    m_list->insertWidget(m_list->count() - 1, widget);
}

// ── EditCard ────────────────────────────────────────────────────────────────

EditCard::EditCard(const QString& title, QWidget* parent) : QPushButton(title, parent) {
    setCheckable(true);
    setAutoDefault(false);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void EditCard::setSubtitle(const QString& text, bool warning) {
    m_sub = text;
    m_subWarning = warning;
    setAccessibleDescription(text);
    updateGeometry();
    update();
}

void EditCard::setPreview(PreviewPainter painter, int height) {
    m_preview = std::move(painter);
    m_previewHeight = m_preview ? height : 0;
    updateGeometry();
    update();
}

void EditCard::setMinimumCardHeight(int px) {
    m_minHeight = px;
    updateGeometry();
}

QSize EditCard::sizeHint() const {
    const QFontMetrics title(pxFont(this, 12, QFont::DemiBold));
    const QFontMetrics sub(pxFont(this, 10.5));
    int w = title.horizontalAdvance(text());
    if (!m_sub.isEmpty()) w = qMax(w, sub.horizontalAdvance(m_sub));
    int h = 12 + title.height();
    if (m_previewHeight > 0) h += m_previewHeight + 4;
    if (!m_sub.isEmpty()) h += 4 + sub.height() * (sub.horizontalAdvance(m_sub) > 120 ? 2 : 1);
    return QSize(qMin(w, 160) + 16, qMax(h, m_minHeight));
}

QSize EditCard::minimumSizeHint() const { return QSize(48, sizeHint().height()); }

void EditCard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) p.setOpacity(0.45);
    const bool on = isChecked();
    const QRectF box = QRectF(rect()).adjusted(1, 1, -1, -1);
    QColor bg = token(this, ThemeToken::Surface);
    if (underMouse() && isEnabled() && !on) bg = token(this, ThemeToken::SurfaceHover);
    const QColor ring = chrome(this, janus::core::ChromeToken::AccentRing);
    p.setPen(QPen(on ? ring : token(this, ThemeToken::Hairline), on ? 2.0 : 1.0));
    p.setBrush(bg);
    p.drawRoundedRect(box, 8, 8);
    if (hasFocus() && !on) {
        p.setPen(QPen(ring, 1.0, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(box.adjusted(2, 2, -2, -2), 6, 6);
    }
    QRectF inner = box.adjusted(7, 5, -7, -5);
    if (m_preview && m_previewHeight > 0) {
        const QRectF pr(inner.left(), inner.top(), inner.width(), m_previewHeight);
        p.save();
        QPainterPath clip;
        clip.addRoundedRect(pr, 4, 4);
        p.setClipPath(clip);
        m_preview(p, pr);
        p.restore();
        inner.setTop(pr.bottom() + 4);
    }
    p.setPen(token(this, ThemeToken::Text));
    p.setFont(pxFont(this, 12, on ? QFont::DemiBold : QFont::Normal));
    const QFontMetrics fm(p.font());
    const bool centered = m_sub.isEmpty() && !m_preview;
    const QRectF titleRect(inner.left(), centered ? inner.top() : inner.top(),
                           inner.width(), centered ? inner.height() : fm.height());
    p.drawText(titleRect, (centered ? Qt::AlignCenter : Qt::AlignLeft | Qt::AlignTop) | Qt::TextSingleLine,
               fm.elidedText(text(), Qt::ElideRight, int(inner.width())));
    if (!m_sub.isEmpty()) {
        p.setFont(pxFont(this, 10.5));
        p.setPen(m_subWarning ? token(this, ThemeToken::Warning) : token(this, ThemeToken::TextFaint));
        p.drawText(QRectF(inner.left(), titleRect.bottom() + 3, inner.width(),
                          inner.bottom() - titleRect.bottom() - 3),
                   Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_sub);
    }
}

// ── EditSwatch ──────────────────────────────────────────────────────────────

EditSwatch::EditSwatch(const QColor& color, const QString& name, QWidget* parent)
    : QPushButton(parent), m_color(color) {
    setCheckable(true);
    setAutoDefault(false);
    setCursor(Qt::PointingHandCursor);
    setAccessibleName(name);
    setToolTip(QStringLiteral("%1 %2").arg(name, color.name().toUpper()));
    setFixedSize(sizeHint());
}

QSize EditSwatch::sizeHint() const { return QSize(30, 30); }

void EditSwatch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF sw(4, 4, 22, 22);
    if (isChecked() || hasFocus()) {
        p.setPen(QPen(chrome(this, janus::core::ChromeToken::AccentRing), 2.0,
                      isChecked() ? Qt::SolidLine : Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(sw.adjusted(-3, -3, 3, 3), 7, 7);
    }
    p.setPen(QPen(QColor(127, 127, 135, 90), 1.0));
    p.setBrush(m_color);
    p.drawRoundedRect(sw.adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
}

// ── EditSwitch ──────────────────────────────────────────────────────────────

EditSwitch::EditSwitch(const QString& text, QWidget* parent) : QCheckBox(text, parent) {
    setCursor(Qt::PointingHandCursor);
}

QSize EditSwitch::sizeHint() const {
    const QFontMetrics fm(pxFont(this, 12));
    const int textW = text().isEmpty() ? 0 : 8 + fm.horizontalAdvance(text());
    return QSize(34 + textW + 2, qMax(22, fm.height()));
}

QSize EditSwitch::minimumSizeHint() const { return QSize(36, 22); }

bool EditSwitch::hitButton(const QPoint& pos) const { return rect().contains(pos); }

void EditSwitch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) p.setOpacity(0.45);
    const QRectF track(1, (height() - 20) / 2.0, 34, 20);
    p.setPen(Qt::NoPen);
    p.setBrush(isChecked() ? chrome(this, janus::core::ChromeToken::AccentRing)
                           : token(this, ThemeToken::HairlineStrong));
    p.drawRoundedRect(track, 10, 10);
    const QRectF knob(isChecked() ? track.left() + 16 : track.left() + 2, track.top() + 2, 16, 16);
    p.setBrush(QColor(0, 0, 0, 60));
    p.drawEllipse(knob.translated(0, 1));
    p.setBrush(Qt::white);
    p.drawEllipse(knob);
    if (hasFocus()) {
        p.setPen(QPen(chrome(this, janus::core::ChromeToken::AccentRing), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(track.adjusted(-2, -2, 2, 2), 12, 12);
    }
    if (!text().isEmpty()) {
        p.setPen(token(this, ThemeToken::TextFaint));
        p.setFont(pxFont(this, 12));
        p.drawText(QRectF(track.right() + 8, 0, width() - track.right() - 8, height()),
                   Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(p.font()).elidedText(text(), Qt::ElideRight,
                                                     int(width() - track.right() - 8)));
    }
}

// ── EditNote ────────────────────────────────────────────────────────────────

EditNote::EditNote(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("editNote"));
    setProperty("janusEditNote", true);
    setProperty("janusMsg", QStringLiteral("info"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 8, 10, 8);
    row->setSpacing(8);
    m_icon = new QLabel(this);
    m_icon->setFixedSize(14, 16);
    m_icon->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_text = new QLabel(this);
    m_text->setObjectName(QStringLiteral("editNoteText"));
    m_text->setWordWrap(true);
    m_text->setTextFormat(Qt::RichText);
    row->addWidget(m_icon, 0, Qt::AlignTop);
    row->addWidget(m_text, 1);
}

void EditNote::setMessage(const QString& strong, const QString& text, Tone tone) {
    m_tone = tone;
    const QString t = tone == Tone::Ok ? QStringLiteral("success")
                    : tone == Tone::Warn ? QStringLiteral("warning")
                    : tone == Tone::Plain ? QStringLiteral("plain") : QStringLiteral("info");
    setProperty("janusMsg", t);
    style()->unpolish(this);
    style()->polish(this);
    if (auto* row = qobject_cast<QHBoxLayout*>(layout()))
        row->setContentsMargins(tone == Tone::Plain ? 0 : 10, tone == Tone::Plain ? 0 : 8,
                                tone == Tone::Plain ? 0 : 10, tone == Tone::Plain ? 0 : 8);
    m_text->setText(strong.isEmpty() ? text.toHtmlEscaped()
                                     : QStringLiteral("<b>%1</b>%2").arg(strong.toHtmlEscaped(),
                                                                         text.toHtmlEscaped()));
    setAccessibleName(strong + text);
    retint();
}

void EditNote::changeEvent(QEvent* event) {
    QFrame::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) retint();
}

void EditNote::retint() {
    if (m_tone == Tone::Plain) {
        m_icon->hide();
        return;
    }
    const QString id = m_tone == Tone::Ok ? QStringLiteral("check")
                     : m_tone == Tone::Warn ? QStringLiteral("alert") : QStringLiteral("info");
    const QColor c = m_tone == Tone::Ok ? token(this, ThemeToken::Success)
                   : m_tone == Tone::Warn ? token(this, ThemeToken::Warning)
                                          : token(this, ThemeToken::TextFaint);
    m_icon->setPixmap(IconRepository::pixmap(id, c, 14));
    m_icon->show();
}

// ── EditFlowLayout(Qt 示例 flowlayout 的精简版)──────────────────────────────

EditFlowLayout::EditFlowLayout(QWidget* parent, int hSpacing, int vSpacing)
    : QLayout(parent), m_h(hSpacing), m_v(vSpacing) {
    setContentsMargins(0, 0, 0, 0);
}

EditFlowLayout::~EditFlowLayout() {
    while (QLayoutItem* item = takeAt(0)) delete item;
}

void EditFlowLayout::addItem(QLayoutItem* item) { m_items.append(item); }
int EditFlowLayout::count() const { return int(m_items.size()); }
QLayoutItem* EditFlowLayout::itemAt(int index) const { return m_items.value(index); }
QLayoutItem* EditFlowLayout::takeAt(int index) {
    return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr;
}
int EditFlowLayout::heightForWidth(int width) const { return doLayout(QRect(0, 0, width, 0), true); }
QSize EditFlowLayout::sizeHint() const { return minimumSize(); }

QSize EditFlowLayout::minimumSize() const {
    QSize size;
    for (const QLayoutItem* item : m_items) size = size.expandedTo(item->minimumSize());
    const QMargins m = contentsMargins();
    return size + QSize(m.left() + m.right(), m.top() + m.bottom());
}

void EditFlowLayout::setGeometry(const QRect& rect) {
    QLayout::setGeometry(rect);
    doLayout(rect, false);
}

int EditFlowLayout::doLayout(const QRect& rect, bool testOnly) const {
    const QMargins m = contentsMargins();
    const QRect area = rect.adjusted(m.left(), m.top(), -m.right(), -m.bottom());
    int x = area.x(), y = area.y(), lineHeight = 0;
    for (QLayoutItem* item : m_items) {
        if (item->widget() && !item->widget()->isVisibleTo(parentWidget())) continue;
        const QSize hint = item->sizeHint();
        int next = x + hint.width() + m_h;
        if (next - m_h > area.right() + 1 && lineHeight > 0) {
            x = area.x();
            y += lineHeight + m_v;
            next = x + hint.width() + m_h;
            lineHeight = 0;
        }
        if (!testOnly) item->setGeometry(QRect(QPoint(x, y), hint));
        x = next;
        lineHeight = qMax(lineHeight, hint.height());
    }
    return y + lineHeight - rect.y() + m.bottom();
}

QPushButton* makeEditChip(const QString& text, QWidget* parent) {
    auto* b = new QPushButton(text, parent);
    b->setProperty("janusChip", true);
    b->setCheckable(true);
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

}  // namespace janus::ui
