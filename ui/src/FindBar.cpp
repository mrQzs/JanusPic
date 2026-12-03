#include "FindBar.h"

#include "SegmentedControl.h"
#include "janus/uikit/IconRepository.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QPainter>
#include <QStyle>
#include <QToolButton>

namespace janus::ui {
using namespace janus::uikit;

namespace {

constexpr int kBarHeight = 46;
constexpr int kShadowHeight = 8;

// 设计稿 box-shadow 0 6px 16px rgba(0,0,0,.10) 的近似:一条渐隐带。不用
// QGraphicsDropShadowEffect——它让整条栏(含光标闪烁)每帧离屏重绘。
class ShadowStrip final : public QWidget {
public:
    explicit ShadowStrip(QWidget* parent) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setStyleSheet(QStringLiteral("background: transparent;"));   // 叶子控件:挡掉全局 QWidget 铺底
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        QLinearGradient fade(0, 0, 0, height());
        fade.setColorAt(0.0, QColor(0, 0, 0, 26));
        fade.setColorAt(1.0, QColor(0, 0, 0, 0));
        painter.fillRect(rect(), fade);
    }
};

void repolish(QWidget* widget) {
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
}

QToolButton* iconButton(QWidget* parent, const char* name, const QString& label,
                        const QString& tip) {
    auto* button = new QToolButton(parent);
    button->setObjectName(QLatin1String(name));
    button->setProperty("janusQuickBtn", true);
    button->setAutoRaise(true);
    button->setIconSize(QSize(14, 14));
    button->setFixedSize(28, 28);
    button->setAccessibleName(label);
    button->setToolTip(tip);
    return button;
}

}  // namespace

FindBar::FindBar(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("findBar"));
    setAccessibleName(qtTrId("查找文件名"));
    setFixedHeight(kBarHeight);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(12, 0, 12, 1);   // 下缘 1px 发丝线
    row->setSpacing(10);

    m_field = new QFrame(this);
    m_field->setObjectName(QStringLiteral("findField"));
    m_field->setFixedHeight(30);
    m_field->setMinimumWidth(120);   // 设计 360;窄窗口先缩输入框
    m_field->setMaximumWidth(360);
    m_field->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_field->setCursor(Qt::IBeamCursor);
    auto* fieldRow = new QHBoxLayout(m_field);
    fieldRow->setContentsMargins(8, 0, 4, 0);
    fieldRow->setSpacing(6);
    m_searchIcon = new QLabel(m_field);
    m_searchIcon->setFixedSize(14, 14);
    m_edit = new QLineEdit(m_field);
    m_edit->setObjectName(QStringLiteral("findEdit"));
    m_edit->setFrame(false);
    m_edit->setClearButtonEnabled(true);
    m_edit->setPlaceholderText(qtTrId("文件名"));
    m_edit->setAccessibleName(qtTrId("查找文件名"));
    m_edit->setAccessibleDescription(qtTrId("Enter 下一个 · Shift+Enter 上一个 · Esc 关闭"));
    fieldRow->addWidget(m_searchIcon);
    fieldRow->addWidget(m_edit, 1);
    row->addWidget(m_field, 1);

    m_modes = new SegmentedControl(this);
    m_modes->setObjectName(QStringLiteral("findModeSeg"));
    m_modes->setAccessibleName(qtTrId("匹配方式"));
    m_modes->setSegments({qtTrId("子串"),      // NameFilterMode::Substring
                          qtTrId("通配符"),    // NameFilterMode::Wildcard
                          qtTrId("正则")});    // NameFilterMode::Regex
    row->addWidget(m_modes);

    m_count = new QLabel(this);
    m_count->setObjectName(QStringLiteral("findCountLabel"));
    row->addWidget(m_count);

    m_prev = iconButton(this, "findPrevButton", qtTrId("上一个"), qtTrId("上一个 (Shift+Enter)"));
    m_next = iconButton(this, "findNextButton", qtTrId("下一个"), qtTrId("下一个 (Enter)"));
    row->addWidget(m_prev);
    row->addWidget(m_next);
    row->addStretch(1);
    m_close = iconButton(this, "findCloseButton", qtTrId("关闭查找"), qtTrId("关闭 (Esc)"));
    row->addWidget(m_close);

    connect(m_prev, &QToolButton::clicked, this, [this] { emit stepRequested(-1); });
    connect(m_next, &QToolButton::clicked, this, [this] { emit stepRequested(1); });
    connect(m_close, &QToolButton::clicked, this, &FindBar::closeRequested);

    // 焦点在栏内任何控件上 Esc 都关闭;输入框的 Enter / Shift+Enter 翻匹配。
    // 点输入框外框的空白处 = 点进输入框。
    installEventFilter(this);
    for (QWidget* w : findChildren<QWidget*>()) w->installEventFilter(this);

    m_shadow = new ShadowStrip(parent);
    m_shadow->hide();
    retint();
    hide();
}

FindBar::~FindBar() {
    delete m_shadow.data();
}

void FindBar::setCount(const QString& text, Tone tone) {
    m_count->setText(text);
    const QVariant role = tone == Tone::Warning ? QVariant(QStringLiteral("warning"))
                        : tone == Tone::Danger  ? QVariant(QStringLiteral("danger"))
                                                : QVariant();
    if (m_count->property("janusRole") == role) return;
    m_count->setProperty("janusRole", role);
    repolish(m_count);
}

void FindBar::placeOver(const QRect& host) {
    setGeometry(host.x(), host.y(), host.width(), kBarHeight);
    raise();
    syncShadow();
}

bool FindBar::eventFilter(QObject* watched, QEvent* event) {
    const auto type = event->type();
    if (type == QEvent::ShortcutOverride || type == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        const bool esc = key->key() == Qt::Key_Escape;
        // 只认裸 Enter / Shift+Enter:Alt+Enter(属性)等组合键照常走窗口快捷键。
        const bool enter = watched == m_edit
            && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
            && !(key->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier));
        if (esc || enter) {
            // 窗口级 Esc(退出全屏)等快捷键会先抢走按键:在 ShortcutOverride 阶段
            // 认领,逼 Qt 按普通按键投递,再在 KeyPress 处理。
            event->accept();
            if (type == QEvent::KeyPress) {
                if (esc) emit closeRequested();
                else emit stepRequested(key->modifiers() & Qt::ShiftModifier ? -1 : 1);
            }
            return true;
        }
    }
    if (watched == m_field && type == QEvent::MouseButtonPress) {
        m_edit->setFocus(Qt::MouseFocusReason);
        return true;
    }
    if (watched == m_edit && (type == QEvent::FocusIn || type == QEvent::FocusOut)) {
        m_field->setProperty("janusFocused", type == QEvent::FocusIn);
        repolish(m_field);
    }
    return QFrame::eventFilter(watched, event);
}

bool FindBar::event(QEvent* event) {
    const bool handled = QFrame::event(event);
    switch (event->type()) {
    case QEvent::Resize:
        fitToWidth();
        syncShadow();
        break;
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::Move:
        syncShadow();
        break;
    case QEvent::DevicePixelRatioChange:
        retint();
        break;
    default:
        break;
    }
    return handled;
}

void FindBar::changeEvent(QEvent* event) {
    QFrame::changeEvent(event);
    if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange)
        retint();
}

void FindBar::retint() {
    const QColor ink = palette().color(QPalette::WindowText);
    const QColor faint = palette().color(QPalette::PlaceholderText);
    const QColor hover = palette().color(QPalette::Link);
    const auto paint = [&](QToolButton* button, const char* id, const QColor& color) {
        const QString icon = QLatin1String(id);
        QIcon set = IconRepository::icon(icon, color, 14);
        set.addPixmap(IconRepository::pixmap(icon, hover, 14), QIcon::Active);
        button->setIcon(set);
    };
    paint(m_prev, "chevron-up", ink);
    paint(m_next, "chevron-down", ink);
    paint(m_close, "close", faint);
    m_searchIcon->setPixmap(IconRepository::pixmap(QStringLiteral("search"), faint, 14));
    // 计数列按最长常见读数留宽,数字变化时后面的按钮不跳。
    m_count->ensurePolished();
    m_count->setMinimumWidth(m_count->fontMetrics().horizontalAdvance(QStringLiteral("0000 / 0000")));
}

void FindBar::fitToWidth() {
    // 输入框缩到最窄仍放不下时收起「匹配方式」分段(所选方式照常生效)。
    // 两种状态下算出的「全显所需宽度」相同,来回拖动窗口不会抖。
    auto* row = layout();
    int need = row->minimumSize().width();
    if (m_modes->isHidden()) need += m_modes->sizeHint().width() + row->spacing();
    m_modes->setVisible(width() >= need);
}

void FindBar::syncShadow() {
    if (!m_shadow) return;
    const bool shown = parentWidget() && isVisibleTo(parentWidget());
    m_shadow->setGeometry(x(), y() + height(), width(), kShadowHeight);
    m_shadow->setVisible(shown);
    if (shown) m_shadow->raise();
}

}  // namespace janus::ui
