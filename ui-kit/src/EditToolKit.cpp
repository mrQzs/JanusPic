#include "janus/uikit/EditToolKit.h"

#include "janus/base/ByteSizeFormat.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"

#include <QButtonGroup>
#include <QDialog>
#include <QEvent>
#include <QGridLayout>
#include <QTimer>
#include <QGuiApplication>
#include <QScreen>
#include <QHBoxLayout>
#include <QListWidget>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QStyle>
#include <QStyleOptionButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace janus::uikit {

namespace {
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

QColor token(const QWidget*, ThemeToken t) {
    return janus::uikit::tokenColor(t, janus::plugin::themeMode());
}
QColor chrome(const QWidget*, janus::uikit::ChromeToken t) {
    return janus::uikit::chromeColor(t, janus::plugin::themeMode());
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

void enableDialogMaximize(QWidget* dialog, bool allowMinimize) {
    if (!dialog) return;
    Qt::WindowFlags addFlags = Qt::WindowMaximizeButtonHint;
    if (allowMinimize)
        addFlags |= Qt::WindowMinimizeButtonHint;
    if ((dialog->windowFlags() & addFlags) != addFlags)
        dialog->setWindowFlags(dialog->windowFlags() | addFlags);
    if (auto* qdlg = qobject_cast<QDialog*>(dialog))
        qdlg->setSizeGripEnabled(true);
}

namespace {
class FittedPreviewKeeper final : public QObject {
public:
    explicit FittedPreviewKeeper(QLabel* label) : QObject(label), m_label(label) {
        label->installEventFilter(this);
    }

    void present(const QImage& image, const QSize& maxLogicalSize) {
        m_image = image;
        m_maxLogical = maxLogicalSize;
        render();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == m_label) {
            switch (event->type()) {
            case QEvent::Resize:
            case QEvent::Show:
            case QEvent::DevicePixelRatioChange:
                render();
                break;
            default:
                break;
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    void render() {
        if (!m_label) return;
        if (m_image.isNull()) {
            m_lastKey = 0;
            m_lastTarget = {};
            m_label->clear();
            return;
        }
        const qreal dpr = std::max<qreal>(1.0, m_label->devicePixelRatioF());
        QSize boxLogical = m_label->size();
        // Before initial show()/layout pass, QLabel still reports minimumSize (e.g. 240x160).
        if (!m_label->isVisible() && (boxLogical.width() <= 240 || boxLogical.height() <= 160))
            boxLogical = QSize(720, 540);
        if (boxLogical.isEmpty())
            return;

        const QSize capLogical = m_maxLogical.isValid() && !m_maxLogical.isEmpty()
            ? m_maxLogical
            : m_image.size();
        const QSize boundedLogical = boxLogical.boundedTo(capLogical);
        const QSize targetDevice(
            std::max(1, qRound(boundedLogical.width() * dpr)),
            std::max(1, qRound(boundedLogical.height() * dpr)));

        if (m_lastKey == m_image.cacheKey() && m_lastTarget == targetDevice)
            return;
        m_lastKey = m_image.cacheKey();
        m_lastTarget = targetDevice;

        QImage scaled = (m_image.size() == targetDevice)
            ? m_image
            : m_image.scaled(targetDevice, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QPixmap pm = QPixmap::fromImage(scaled);
        pm.setDevicePixelRatio(dpr);
        m_label->setPixmap(pm);
    }

    QLabel* m_label      = nullptr;
    QImage  m_image;
    QSize   m_maxLogical;
    qint64  m_lastKey    = 0;
    QSize   m_lastTarget;
};
}  // namespace

void presentFittedPreview(QLabel* label, const QImage& image, const QSize& maxLogicalSize) {
    if (!label) return;
    constexpr auto kKeeperName = "_janusFittedPreviewKeeper";
    FittedPreviewKeeper* keeper = nullptr;
    for (QObject* child : label->children()) {
        if (child && child->objectName() == QLatin1String(kKeeperName)) {
            keeper = static_cast<FittedPreviewKeeper*>(child);
            break;
        }
    }
    if (!keeper) {
        keeper = new FittedPreviewKeeper(label);
        keeper->setObjectName(QLatin1String(kKeeperName));
    }
    keeper->present(image, maxLogicalSize);
}

void fitDialogToScreen(QWidget* dialog, const QSize& preferred, const QSize& minimum) {
    if (!dialog) return;
    enableDialogMaximize(dialog);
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
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("editFooterStatus"));
    m_status->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_status->setAlignment(Qt::AlignCenter);
    m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_status->hide();
    row->addWidget(m_status, 1);
    row->addStretch(0);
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

void EditFooter::setStatus(const QString& text) {
    m_status->setText(text);
    m_status->setToolTip(text);
    m_status->setVisible(!text.isEmpty());
}

void EditFooter::changeEvent(QEvent* event) {
    QFrame::changeEvent(event);
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange
        || event->type() == QEvent::StyleChange)
        retint();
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

void CompareSegment::setLabels(const QStringList& labels) {
    for (int i = 0; i < labels.size(); ++i)
        if (QAbstractButton* b = m_group->button(i)) b->setText(labels[i]);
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
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange)
        retintChevron();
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

void EditCard::setTag(const QString& text, bool success) {
    m_tag = text;
    m_tagSuccess = success;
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
    const QColor ring = chrome(this, janus::uikit::ChromeToken::AccentRing);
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
    if (!m_tag.isEmpty()) {
        p.setFont(pxFont(this, 11));
        p.setPen(m_tagSuccess ? token(this, ThemeToken::Success) : token(this, ThemeToken::TextFaint));
        const int tw = QFontMetrics(p.font()).horizontalAdvance(m_tag);
        p.drawText(QRectF(inner.right() - tw, inner.top(), tw + 1, inner.height()),
                   Qt::AlignRight | Qt::AlignTop, m_tag);
        inner.setRight(inner.right() - tw - 8);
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
        p.setPen(QPen(chrome(this, janus::uikit::ChromeToken::AccentRing), 2.0,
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
    p.setBrush(isChecked() ? chrome(this, janus::uikit::ChromeToken::AccentRing)
                           : token(this, ThemeToken::HairlineStrong));
    p.drawRoundedRect(track, 10, 10);
    const QRectF knob(isChecked() ? track.left() + 16 : track.left() + 2, track.top() + 2, 16, 16);
    p.setBrush(QColor(0, 0, 0, 60));
    p.drawEllipse(knob.translated(0, 1));
    p.setBrush(Qt::white);
    p.drawEllipse(knob);
    if (hasFocus()) {
        p.setPen(QPen(chrome(this, janus::uikit::ChromeToken::AccentRing), 1.5));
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
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange)
        retint();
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

// ── ThinBar(模型准备块 / 处理状态条共用的细进度条)──────────────────────────────

namespace {
// fraction ∈ [0,1] 为确定进度;< 0 为不定进度(一段强调色来回走,只在可见时动)。
class ThinBar final : public QWidget {
public:
    explicit ThinBar(int height, QWidget* parent) : QWidget(parent) {
        setFixedHeight(height);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_timer.setInterval(40);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] {
            if (!isVisible()) { m_timer.stop(); return; }
            m_phase = (m_phase + 2) % 200;
            update();
        });
    }
    void setFraction(qreal f) {
        m_fraction = f;
        if (f < 0 && isVisible()) m_timer.start();
        if (f >= 0) m_timer.stop();
        update();
    }

protected:
    void showEvent(QShowEvent*) override { if (m_fraction < 0) m_timer.start(); }
    void hideEvent(QHideEvent*) override { m_timer.stop(); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r(rect());
        const qreal radius = r.height() / 2.0;
        p.setPen(Qt::NoPen);
        p.setBrush(token(this, ThemeToken::Hairline));
        p.drawRoundedRect(r, radius, radius);
        p.setBrush(chrome(this, janus::uikit::ChromeToken::AccentRing));
        if (m_fraction >= 0) {
            QRectF fill = r;
            fill.setWidth(r.width() * std::clamp(m_fraction, qreal(0), qreal(1)));
            if (fill.width() > 0) p.drawRoundedRect(fill, radius, radius);
        } else {
            // 35% 宽的一段从左走到右再回来。
            const qreal w = r.width() * 0.35;
            const qreal t = m_phase < 100 ? m_phase / 100.0 : (200 - m_phase) / 100.0;
            p.drawRoundedRect(QRectF(r.left() + (r.width() - w) * t, r.top(), w, r.height()), radius, radius);
        }
    }

private:
    QTimer m_timer;
    qreal  m_fraction = 0;
    int    m_phase = 0;
};

QString megabytes(qint64 bytes) { return janus::base::ceilMegabytesText(bytes); }
}  // namespace

// ── ModelPrepCard ───────────────────────────────────────────────────────────

ModelPrepCard::ModelPrepCard(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("modelPrepCard"));
    setProperty("janusModelCard", true);
    setAccessibleName(qtTrId("模型准备"));
    // 规则 6:隐私说明放进提示;面板标题行已写「图片不会上传」。
    setToolTip(qtTrId("模型安装后在本机处理，图片不会上传；首次下载模型和运行库需要联网。"));
    auto* col = new QVBoxLayout(this);
    col->setContentsMargins(12, 12, 12, 12);
    col->setSpacing(8);
    auto* head = new QHBoxLayout;
    head->setSpacing(8);
    m_icon = new QLabel(this);
    m_icon->setFixedSize(16, 16);
    m_name = new QLabel(this);
    m_name->setObjectName(QStringLiteral("modelPrepName"));
    m_chip = new QLabel(this);
    m_chip->setObjectName(QStringLiteral("modelPrepChip"));
    m_chip->setAlignment(Qt::AlignCenter);
    m_chip->setFixedHeight(20);
    head->addWidget(m_icon);
    head->addWidget(m_name, 1);
    head->addWidget(m_chip);
    col->addLayout(head);
    m_facts = new QWidget(this);
    new QGridLayout(m_facts);
    m_facts->layout()->setContentsMargins(0, 0, 0, 0);
    static_cast<QGridLayout*>(m_facts->layout())->setHorizontalSpacing(8);
    static_cast<QGridLayout*>(m_facts->layout())->setVerticalSpacing(3);
    col->addWidget(m_facts);
    m_progressRow = new QWidget(this);
    auto* prog = new QVBoxLayout(m_progressRow);
    prog->setContentsMargins(0, 0, 0, 0);
    prog->setSpacing(4);
    m_bar = new ThinBar(6, m_progressRow);
    prog->addWidget(m_bar);
    auto* labels = new QHBoxLayout;
    m_progressLeft = new QLabel(m_progressRow);
    m_progressLeft->setObjectName(QStringLiteral("modelPrepProgress"));
    m_progressRight = new QLabel(m_progressRow);
    for (QLabel* l : {m_progressLeft, m_progressRight}) {
        l->setFont(janus::plugin::monoFont(l->font(), 11));
        l->setProperty("janusRole", QStringLiteral("rowDesc"));
    }
    labels->addWidget(m_progressLeft, 1);
    labels->addWidget(m_progressRight);
    prog->addLayout(labels);
    col->addWidget(m_progressRow);
    m_note = new EditNote(this);
    col->addWidget(m_note);
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(6);
    m_secondary = new QPushButton(this);
    m_secondary->setObjectName(QStringLiteral("modelPrepSecondary"));
    m_secondary->setAutoDefault(false);
    m_primary = new QPushButton(this);
    m_primary->setObjectName(QStringLiteral("modelPrepPrimary"));
    m_primary->setAutoDefault(false);
    m_primary->setProperty("janusPrimary", true);
    for (QPushButton* b : {m_secondary, m_primary}) {
        b->setFixedHeight(30);
        buttons->addWidget(b, 1);
    }
    col->addLayout(buttons);
    connect(m_primary, &QPushButton::clicked, this, &ModelPrepCard::installRequested);
    connect(m_secondary, &QPushButton::clicked, this, [this] {
        if (m_state == State::Downloading || m_state == State::Verifying) emit cancelRequested();
        else emit alternateRequested();
    });
    setState(State::Missing);
}

QLabel* ModelPrepCard::messageLabel() const { return m_note->textLabel(); }

QLabel* ModelPrepCard::factValue(int row) const {
    auto* grid = static_cast<QGridLayout*>(m_facts->layout());
    QLayoutItem* item = grid->itemAtPosition(row, 1);
    return item ? qobject_cast<QLabel*>(item->widget()) : nullptr;
}

void ModelPrepCard::setModelName(const QString& name) {
    m_name->setText(name);
    setAccessibleName(qtTrId("模型准备：%1").arg(name));
}

void ModelPrepCard::setFacts(const QVector<QPair<QString, QString>>& facts) {
    auto* grid = static_cast<QGridLayout*>(m_facts->layout());
    // 行数不变时原地改字(调用方可能已给值标签起了 objectName,或拿着指针)。
    if (!facts.isEmpty() && grid->rowCount() == facts.size() && grid->count() == facts.size() * 2) {
        for (int row = 0; row < facts.size(); ++row) {
            if (auto* k = qobject_cast<QLabel*>(grid->itemAtPosition(row, 0)->widget()))
                k->setText(facts[row].first);
            if (auto* v = qobject_cast<QLabel*>(grid->itemAtPosition(row, 1)->widget()))
                v->setText(facts[row].second);
        }
        m_facts->setVisible(true);
        return;
    }
    while (QLayoutItem* item = grid->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    int row = 0;
    for (const auto& [key, value] : facts) {
        auto* k = new QLabel(key, m_facts);
        k->setProperty("janusRole", QStringLiteral("rowDesc"));
        k->setFixedWidth(40);
        k->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        auto* v = new QLabel(value, m_facts);
        v->setWordWrap(true);
        v->setProperty("janusRole", QStringLiteral("editRowLabel"));
        grid->addWidget(k, row, 0);
        grid->addWidget(v, row, 1);
        ++row;
    }
    grid->setColumnStretch(1, 1);
    m_facts->setVisible(row > 0);
}

void ModelPrepCard::setInstallBytes(qint64 bytes) {
    m_installBytes = bytes;
    if (m_state == State::Missing) setState(m_state, m_message);
}

void ModelPrepCard::setAlternateAction(const QString& text) {
    m_alternate = text;
    if (m_state == State::Offline) setState(m_state, m_message);
}

void ModelPrepCard::setProgress(qint64 done, qint64 total) {
    if (m_state != State::Downloading) return;
    auto* bar = static_cast<ThinBar*>(m_bar);
    if (total > 0) {
        // 按大小判定「已就绪」的文件若哈希不符会被重新下载,done 可能超过 total。
        done = std::clamp<qint64>(done, 0, total);
        const qreal f = qreal(done) / qreal(total);
        bar->setFraction(f);
        m_progressLeft->setText(qtTrId("正在下载 · %1 MB / %2 MB").arg(megabytes(done), megabytes(total)));
        m_progressRight->setText(QStringLiteral("%1%").arg(int(f * 100)));
    } else {
        bar->setFraction(-1);
        m_progressLeft->setText(qtTrId("正在连接…"));
        m_progressRight->clear();
    }
}

void ModelPrepCard::setState(State state, const QString& message) {
    m_state = state;
    m_message = message;
    auto* bar = static_cast<ThinBar*>(m_bar);
    m_progressRow->setVisible(state == State::Downloading || state == State::Verifying);
    m_note->setVisible(false);
    m_primary->setVisible(false);
    m_secondary->setVisible(false);
    // 安装类动作(安装 / 重新安装 / 重试)始终是同一个按钮;下载、校验中收起并禁用。
    m_primary->setEnabled(state != State::Downloading && state != State::Verifying);
    m_primary->setProperty("janusPrimary", state != State::Ready);
    m_primary->style()->unpolish(m_primary);
    m_primary->style()->polish(m_primary);
    const auto note = [this](const QString& text, EditNote::Tone tone) {
        if (text.isEmpty()) return;
        m_note->setMessage(QString(), text, tone);
        m_note->setVisible(true);
    };
    switch (state) {
    case State::Missing:
        m_primary->setText(m_installBytes > 0 ? qtTrId("安装（共 %1 MB）").arg(megabytes(m_installBytes))
                                              : qtTrId("安装"));
        m_primary->setVisible(true);
        note(message, EditNote::Tone::Info);
        break;
    case State::Downloading:
        m_secondary->setText(qtTrId("取消下载"));
        m_secondary->setVisible(true);
        bar->setFraction(-1);
        m_progressLeft->setText(qtTrId("正在连接…"));
        m_progressRight->clear();
        break;
    case State::Verifying:
        m_secondary->setText(qtTrId("取消"));
        m_secondary->setVisible(true);
        bar->setFraction(-1);
        m_progressLeft->setText(qtTrId("正在校验文件完整性"));
        m_progressRight->clear();
        break;
    case State::Ready:
        m_primary->setText(qtTrId("重新安装…"));
        m_primary->setVisible(true);
        note(message.isEmpty() ? qtTrId("已就绪，可以开始处理。") : message, EditNote::Tone::Ok);
        break;
    case State::Failed:
    case State::NoSpace:
        m_primary->setText(qtTrId("重试"));
        m_primary->setVisible(true);
        note(message, state == State::Failed ? EditNote::Tone::Warn : EditNote::Tone::Warn);
        break;
    case State::Offline:
        m_primary->setText(qtTrId("重试"));
        m_primary->setVisible(true);
        if (!m_alternate.isEmpty()) {
            m_secondary->setText(m_alternate);
            m_secondary->setVisible(true);
        }
        note(message, EditNote::Tone::Info);
        break;
    }
    const char* key = state == State::Missing ? "missing"
                    : state == State::Downloading ? "downloading"
                    : state == State::Verifying ? "verifying"
                    : state == State::Ready ? "ready"
                    : state == State::Failed ? "failed"
                    : state == State::NoSpace ? "nospace" : "offline";
    setProperty("janusModelState", QLatin1String(key));
    m_chip->setProperty("janusModelState", QLatin1String(key));
    m_chip->setText(state == State::Missing ? qtTrId("未安装")
                  : state == State::Downloading ? qtTrId("下载中")
                  : state == State::Verifying ? qtTrId("校验中")
                  : state == State::Ready ? qtTrId("就绪")
                  : state == State::Failed ? qtTrId("失败")
                  : state == State::NoSpace ? qtTrId("空间不足") : qtTrId("离线"));
    for (QWidget* w : {static_cast<QWidget*>(this), static_cast<QWidget*>(m_chip)}) {
        w->style()->unpolish(w);
        w->style()->polish(w);
    }
    retint();
}

void ModelPrepCard::changeEvent(QEvent* event) {
    QFrame::changeEvent(event);
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange)
        retint();
}

void ModelPrepCard::retint() {
    m_icon->setPixmap(IconRepository::pixmap(QStringLiteral("ai"),
                                             chrome(this, janus::uikit::ChromeToken::AccentInk), 16));
}

// ── StageBanner ─────────────────────────────────────────────────────────────

StageBanner::StageBanner(QWidget* stage) : QFrame(stage) {
    setObjectName(QStringLiteral("stageBanner"));
    setProperty("janusStageBanner", true);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(14, 12, 14, 12);
    row->setSpacing(12);
    m_icon = new QLabel(this);
    m_icon->setFixedSize(18, 18);
    row->addWidget(m_icon, 0, Qt::AlignTop);
    auto* text = new QVBoxLayout;
    text->setSpacing(4);
    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("stageBannerTitle"));
    m_title->setWordWrap(true);
    m_body = new QLabel(this);
    m_body->setObjectName(QStringLiteral("stageBannerBody"));
    m_body->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_body->setWordWrap(true);
    m_bar = new ThinBar(5, this);
    text->addWidget(m_title);
    text->addWidget(m_body);
    text->addWidget(m_bar);
    row->addLayout(text, 1);
    m_secondary = new QPushButton(this);
    m_secondary->setObjectName(QStringLiteral("stageBannerSecondary"));
    m_primary = new QPushButton(this);
    m_primary->setObjectName(QStringLiteral("stageBannerPrimary"));
    m_primary->setProperty("janusPrimary", true);
    for (QPushButton* b : {m_secondary, m_primary}) {
        b->setAutoDefault(false);
        b->setFixedHeight(30);
        row->addWidget(b, 0, Qt::AlignVCenter);
    }
    connect(m_secondary, &QPushButton::clicked, this, &StageBanner::secondaryTriggered);
    connect(m_primary, &QPushButton::clicked, this, &StageBanner::primaryTriggered);
    m_spin = new QTimer(this);
    m_spin->setInterval(60);
    connect(m_spin, &QTimer::timeout, this, [this] {
        if (!isVisible()) { m_spin->stop(); return; }
        m_angle = (m_angle + 30) % 360;
        renderIcon();
    });
    if (stage) stage->installEventFilter(this);
    hide();
}

void StageBanner::present(Tone tone, const QString& title, const QString& body,
                          const QString& secondary, const QString& primary) {
    m_tone = tone;
    setProperty("janusTone", tone == Tone::Warning ? QStringLiteral("warning")
                           : tone == Tone::Busy ? QStringLiteral("busy") : QStringLiteral("info"));
    style()->unpolish(this);
    style()->polish(this);
    setAccessibleName(title);
    m_title->setText(title);
    m_body->setText(body);
    m_body->setVisible(!body.isEmpty());
    m_secondary->setText(secondary);
    m_secondary->setVisible(!secondary.isEmpty());
    m_primary->setText(primary);
    m_primary->setVisible(!primary.isEmpty());
    if (tone != Tone::Busy) setProgress(0, -1);
    if (tone == Tone::Busy) m_spin->start();
    else m_spin->stop();
    renderIcon();
    show();
    raise();
    place();
}

void StageBanner::setProgress(int done, int total) {
    auto* bar = static_cast<ThinBar*>(m_bar);
    m_bar->setVisible(total >= 0);
    bar->setFraction(total > 0 ? qreal(done) / qreal(total) : -1);
}

void StageBanner::dismiss() {
    m_spin->stop();
    hide();
}

void StageBanner::place() {
    QWidget* p = parentWidget();
    if (!p) return;
    const int w = std::min(640, p->width() - 32);
    setFixedWidth(std::max(240, w));
    adjustSize();
    move((p->width() - width()) / 2, p->height() - height() - 20);
}

bool StageBanner::eventFilter(QObject* watched, QEvent* event) {
    // 父件还没显示时就 present 过(构造期提醒):等父件显示 / 改尺寸时补摆位置。
    if (watched == parentWidget() && !isHidden()
        && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        place();
    return QFrame::eventFilter(watched, event);
}

void StageBanner::changeEvent(QEvent* event) {
    QFrame::changeEvent(event);
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange)
        renderIcon();
}

void StageBanner::renderIcon() {
    const int side = 18;
    if (m_tone == Tone::Busy) {
        const qreal dpr = devicePixelRatioF();
        QPixmap pm(QSize(side, side) * dpr);
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r(2, 2, side - 4.0, side - 4.0);
        p.setPen(QPen(token(this, ThemeToken::Hairline), 3));
        p.drawEllipse(r);
        p.setPen(QPen(chrome(this, janus::uikit::ChromeToken::AccentRing), 3, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(r, -m_angle * 16, 90 * 16);
        m_icon->setPixmap(pm);
        return;
    }
    const bool warn = m_tone == Tone::Warning;
    m_icon->setPixmap(IconRepository::pixmap(warn ? QStringLiteral("alert") : QStringLiteral("x-circle"),
                                             warn ? token(this, ThemeToken::Warning)
                                                  : token(this, ThemeToken::TextMuted), side));
}


// ── B9 · ToolListPane ────────────────────────────────────────────────────────

namespace {
// 56 px 一行:拖柄 · 序号 · 52×40 缩略 · 名称 / 读数。色取全局令牌(与清单所在面板同主题)。
class ToolListDelegate final : public QStyledItemDelegate {
public:
    explicit ToolListDelegate(QListWidget* view) : QStyledItemDelegate(view), m_view(view) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
        return QSize(option.rect.width(), 56);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = option.rect.adjusted(2, 2, -2, -2);
        const bool excluded = index.data(ToolListPane::ExcludedRole).toBool();
        const bool selected = option.state & QStyle::State_Selected;
        const bool hover = option.state & QStyle::State_MouseOver;
        if (selected || excluded) {
            p->setPen(QPen(excluded ? token(m_view, ThemeToken::Warning)
                                    : chrome(m_view, janus::uikit::ChromeToken::AccentRing), 1.5));
            p->setBrush(selected ? token(m_view, ThemeToken::AccentCyanSoft) : QColor(Qt::transparent));
            p->drawRoundedRect(QRectF(r).adjusted(0.75, 0.75, -0.75, -0.75), 7, 7);
        } else if (hover) {
            p->setPen(Qt::NoPen);
            p->setBrush(token(m_view, ThemeToken::SurfaceHover));
            p->drawRoundedRect(r, 7, 7);
        }
        if (excluded) p->setOpacity(0.55);
        const QColor faint = token(m_view, ThemeToken::TextFaint);
        const QFont mono = janus::plugin::monoFont(option.font);
        int x = r.left() + 8;
        p->setPen(faint);
        QFont small = option.font;
        small.setPixelSize(11);
        p->setFont(small);
        if (index.flags() & Qt::ItemIsDragEnabled)
            p->drawText(QRect(x, r.top(), 10, r.height()), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("⋮⋮"));
        x += 14;
        QFont monoSmall = mono;
        monoSmall.setPixelSize(11);
        p->setFont(monoSmall);
        p->drawText(QRect(x, r.top(), 20, r.height()), Qt::AlignVCenter | Qt::AlignRight,
                    excluded ? QStringLiteral("—") : QString::number(index.row() + 1));
        x += 28;
        const QRect thumb(x, r.center().y() - 20, 52, 40);
        p->setPen(Qt::NoPen);
        p->setBrush(token(m_view, ThemeToken::SurfaceSunken));
        p->drawRoundedRect(thumb, 4, 4);
        const QIcon icon = index.data(Qt::DecorationRole).value<QIcon>();
        if (!icon.isNull()) {
            const QPixmap pm = icon.pixmap(QSize(48, 36), m_view->devicePixelRatioF());
            QSizeF s = QSizeF(pm.size()) / pm.devicePixelRatio();
            s.scale(QSizeF(48, 36), Qt::KeepAspectRatio);
            QRectF target(QPointF(), s);
            target.moveCenter(QRectF(thumb).center());
            p->drawPixmap(target, pm, QRectF(QPointF(), QSizeF(pm.size())));
        }
        x = thumb.right() + 11;
        const QRect text(x, r.top() + 8, r.right() - x - 6, r.height() - 16);
        QFont nameFont = mono;
        nameFont.setPixelSize(12);
        if (selected) nameFont.setWeight(QFont::DemiBold);
        const QString meta = index.data(ToolListPane::MetaRole).toString();
        const QFontMetrics nfm(nameFont);
        p->setFont(nameFont);
        p->setPen(token(m_view, ThemeToken::Text));
        const int nameH = meta.isEmpty() ? text.height() : nfm.height();
        p->drawText(QRect(text.left(), meta.isEmpty() ? text.top() : text.center().y() - nameH,
                          text.width(), nameH),
                    Qt::AlignVCenter | Qt::AlignLeft,
                    nfm.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, text.width()));
        if (!meta.isEmpty()) {
            QFont metaFont = mono;
            metaFont.setPixelSize(10);
            p->setFont(metaFont);
            p->setPen(excluded ? token(m_view, ThemeToken::Warning) : faint);
            const QFontMetrics mfm(metaFont);
            p->drawText(QRect(text.left(), text.center().y() + 1, text.width(), mfm.height()),
                        Qt::AlignTop | Qt::AlignLeft, mfm.elidedText(meta, Qt::ElideRight, text.width()));
        }
        p->restore();
    }

private:
    QListWidget* m_view;
};

QPushButton* toolListButton(const QString& text, const QString& name, QWidget* parent, bool accent = false) {
    auto* b = new QPushButton(text, parent);
    b->setObjectName(name);
    b->setProperty("janusToolFlat", accent ? QStringLiteral("accent") : QStringLiteral("muted"));
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}
}  // namespace

ToolListPane::ToolListPane(const QString& title, QListWidget* list, QWidget* parent)
    : QFrame(parent), m_list(list) {
    setProperty("janusToolList", true);
    setFixedWidth(300);
    auto* col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);

    auto* head = new QFrame(this);
    head->setProperty("janusToolListHead", true);
    head->setFixedHeight(44);
    auto* headRow = new QHBoxLayout(head);
    headRow->setContentsMargins(14, 0, 10, 0);
    headRow->setSpacing(8);
    auto* titleLabel = new QLabel(title, head);
    titleLabel->setProperty("janusRole", QStringLiteral("toolListTitle"));
    m_count = new QLabel(head);
    m_count->setProperty("janusRole", QStringLiteral("toolListCount"));
    m_count->setFixedHeight(20);
    m_add = toolListButton(qtTrId("添加…"), QStringLiteral("toolListAdd"), head, true);
    headRow->addWidget(titleLabel);
    headRow->addWidget(m_count);
    headRow->addStretch(1);
    headRow->addWidget(m_add);
    col->addWidget(head);

    m_warning = new EditNote(this);
    m_warning->hide();
    auto* warnWrap = new QVBoxLayout;
    warnWrap->setContentsMargins(12, 10, 12, 0);
    warnWrap->addWidget(m_warning);
    col->addLayout(warnWrap);

    list->setParent(this);
    list->setProperty("janusToolListView", true);
    list->setItemDelegate(new ToolListDelegate(list));
    list->setMouseTracking(true);
    list->setFrameShape(QFrame::NoFrame);
    list->setSpacing(0);
    auto* listWrap = new QVBoxLayout;
    listWrap->setContentsMargins(8, 8, 8, 8);
    listWrap->addWidget(list, 1);
    col->addLayout(listWrap, 1);

    auto* foot = new QFrame(this);
    foot->setProperty("janusToolListFoot", true);
    foot->setFixedHeight(44);
    auto* footRow = new QHBoxLayout(foot);
    footRow->setContentsMargins(10, 0, 10, 0);
    footRow->setSpacing(4);
    m_up = toolListButton(qtTrId("上移"), QStringLiteral("toolListUp"), foot);
    m_down = toolListButton(qtTrId("下移"), QStringLiteral("toolListDown"), foot);
    m_remove = toolListButton(qtTrId("删除"), QStringLiteral("toolListRemove"), foot);
    m_clear = toolListButton(qtTrId("清空"), QStringLiteral("toolListClear"), foot);
    footRow->addWidget(m_up);
    footRow->addWidget(m_down);
    footRow->addWidget(m_remove);
    footRow->addStretch(1);
    footRow->addWidget(m_clear);
    col->addWidget(foot);
}

void ToolListPane::setCount(const QString& text, bool warning) {
    m_count->setText(text);
    m_count->setProperty("janusTone", warning ? QStringLiteral("warning") : QString());
    m_count->style()->unpolish(m_count);
    m_count->style()->polish(m_count);
    m_count->setVisible(!text.isEmpty());
}

void ToolListPane::setWarning(const QString& text) {
    if (text.isEmpty()) {
        m_warning->hide();
        return;
    }
    m_warning->setMessage(QString(), text, EditNote::Tone::Warn);
    m_warning->show();
}

// ── B9 · StagePill ───────────────────────────────────────────────────────────

StagePill::StagePill(QWidget* stage, bool navigation) : QFrame(stage) {
    setProperty("janusStagePill", true);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(navigation ? 6 : 12, 0, navigation ? 6 : 12, 0);
    row->setSpacing(8);
    const auto arrow = [this](const QString& glyph, const QString& name, const QString& accessible) {
        auto* b = new QToolButton(this);
        b->setText(glyph);
        b->setObjectName(name);
        b->setAccessibleName(accessible);
        b->setAutoRaise(true);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    if (navigation) {
        m_prev = arrow(QStringLiteral("‹"), QStringLiteral("stagePillPrev"), qtTrId("上一页"));
        connect(m_prev, &QToolButton::clicked, this, &StagePill::prevRequested);
        row->addWidget(m_prev);
    }
    m_label = new QLabel(this);
    m_label->setProperty("janusRole", QStringLiteral("stagePillText"));
    row->addWidget(m_label);
    if (navigation) {
        m_next = arrow(QStringLiteral("›"), QStringLiteral("stagePillNext"), qtTrId("下一页"));
        connect(m_next, &QToolButton::clicked, this, &StagePill::nextRequested);
        row->addWidget(m_next);
    }
    setFixedHeight(28);
    if (stage) stage->installEventFilter(this);
    hide();
}

void StagePill::setText(const QString& text) {
    m_label->setText(text);
    setVisible(!text.isEmpty());
    if (!text.isEmpty()) {
        adjustSize();
        place();
        raise();
    }
}

void StagePill::place() {
    if (!parentWidget()) return;
    move((parentWidget()->width() - width()) / 2, parentWidget()->height() - height() - 18);
}

bool StagePill::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize && !isHidden()) place();
    return QFrame::eventFilter(watched, event);
}

QPushButton* makeEditChip(const QString& text, QWidget* parent) {
    auto* b = new QPushButton(text, parent);
    b->setProperty("janusChip", true);
    b->setCheckable(true);
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

}  // namespace janus::uikit
