#include <QCoreApplication>
#include "SettingsDialog.h"
#include "BrandDialog.h"         // B10-10:恢复默认范围确认
#include "ConfirmDialog.h"
#include "FileAssociation.h"     // F34 片2:格式目录三分组 + 汇总环数据
#include "janus/core/EditRecord.h"
#include "GestureActions.h"      // F35 片4:动作目录(映射行呈现)
#include "GestureMap.h"          // F35 片4:映射持久层
#include "GestureRecordDialog.h" // F35 片4:录制对话框
#include "GestureRecognizer.h"   // F35 片4:灵敏度档→阈值
#include "PrintOptionsStore.h"   // F06 片2：打印默认值读写（print/default/*）
#include "ScreenshotHotkeyUtils.h"
#include "SegmentedControl.h"    // 设计对齐片3b:二元选项分段控件(.sseg)
#include "SettingsForm.h"        // 设计对齐片2:行式分组(.sgroup/.srow)
#include "UpdateChecker.h"
#include "UpdateInstaller.h"
#include "BrandBadge.h"          // B10-02:发现新版本卡的徽标
#include "janus/ui/UsageModes.h" // B10-02:使用模式组
#include "janus/core/DisplayColor.h" // B3-T1:每屏 ICC 状态与 HDR 显示设置
#include "janus/ui/GpuProbe.h"       // 片8:GPU 能力探测(开关可用性+描述)
#include "janus/uikit/IconRepository.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/core/FrameCache.h"   // 16d:kFrameBudgetBytesPerMegapixel
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/SafeSaver.h"
#include "janus/base/AutostartManager.h"   // F14 片4:自启三态(注册表真源)
#include "janus/base/ConfigStore.h"
#include "janus/base/PerfTrace.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include <iterator>
#include <algorithm>   // 片1:族磁贴 any_of(存档/注册集与卡勾选映射)
#include <QButtonGroup>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFocusEvent>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QClipboard>
#include <QDateTime>
#include <QLocale>
#include <QOperatingSystemVersion>
#include <QProgressBar>
#include <QPainter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QStyleHints>
#include <QSystemTrayIcon>
#include <QToolButton>
#include <QUrl>
#include <QValidator>
#include <QMessageBox>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QMenu>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include "janus/uikit/DisplayScreenBridge.h"
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"
namespace janus::ui {
using namespace janus::uikit;

namespace {
constexpr auto kKeybindingsCommandId = "com.janus.keybindings.manager";

// 边距校验器:QIntValidator 对超上限输入宽容(0–60 下键入 "70" 判
// Intermediate 可停留在框里),收紧为直接 Invalid——越界键入即拒。
class StrictIntValidator final : public QIntValidator {
public:
    using QIntValidator::QIntValidator;
    State validate(QString& input, int& pos) const override {
        const State s = QIntValidator::validate(input, pos);
        if (s == Invalid) return s;
        bool ok = false;
        const int v = locale().toInt(input, &ok);   // 本地数字同口径(中1)
        if (ok && (v < bottom() || v > top())) return Invalid;
        return s;
    }
};

// 边距文本统一按控件 locale 解析(Codex 复核修正 中1):校验器按 locale
// 收字,波斯/阿拉伯本地数字过得了校验;QString::toInt 只认 C locale,
// 直接解析会把这类输入全部漏掉(不落库、离焦被回滚)。
int marginTextToInt(const QLineEdit* e, const QString& t, bool* ok) {
    return e->locale().toInt(t, ok);
}
struct PresetVals { int mb; int mp; };
PresetVals valuesFor(const QString& preset) {
    if (preset == QLatin1String("low"))         return {128, 16};
    if (preset == QLatin1String("performance")) return {512, 64};
    return {256, 32};   // balanced
}
// ---- 设计对齐片2:页/控件组装小件 ----

// 页骨架:内边距按字高派生(设计 .panel padding 8px 30px 36px @ fm≈18)。
QVBoxLayout* makePageLayout(QWidget* page) {
    const int fh = page->fontMetrics().height();
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(qRound(fh * 1.67), qRound(fh * 0.44),
                            qRound(fh * 1.67), qRound(fh * 2.0));
    lay->setSpacing(0);
    return lay;
}

// 组间留白(B10 组是独立的卡,不再画组间线)。仍是 janusHairline 部件:搜索过滤
// 靠它判断组与组的间隔,两个可见组之间才留。
void addGroup(QVBoxLayout* lay, SettingsGroup* group) {
    if (lay->count() > 0) {
        auto* gap = new QFrame;
        gap->setProperty("janusHairline", true);
        gap->setProperty("janusGroupGap", true);
        gap->setFrameShape(QFrame::NoFrame);
        gap->setFixedHeight(qRound(group->fontMetrics().height() * 0.8));
        lay->addWidget(gap);
    }
    lay->addWidget(group);
}

// B10-09 页边距示意:按纸张比例 / 方向画一张纸,虚线框是四边边距(毫米按比例换算),
// 中间一块示意图片。只画不交互;尺寸由字高派生。
class PrintMarginPreview final : public QWidget {
public:
    explicit PrintMarginPreview(QWidget* parent) : QWidget(parent) {
        const int fh = fontMetrics().height();
        setFixedSize(qRound(fh * 7.6), qRound(fh * 10.4));
    }
    void setPaper(const QSizeF& mm) { m_paper = mm; update(); }
    void setMargins(const QMarginsF& mm) { m_margins = mm; update(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (m_paper.isEmpty()) return;
        const QRectF area = QRectF(rect()).adjusted(6, 6, -6, -8);
        const qreal k = std::min(area.width() / m_paper.width(), area.height() / m_paper.height());
        const QSizeF size = m_paper * k;
        const QRectF sheet(area.center().x() - size.width() / 2, area.center().y() - size.height() / 2,
                           size.width(), size.height());
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 40));
        p.drawRect(sheet.translated(0, 2));
        p.setBrush(Qt::white);
        p.setPen(QPen(palette().color(QPalette::Mid), 1));
        p.drawRect(sheet);
        const QRectF inner = sheet.adjusted(m_margins.left() * k, m_margins.top() * k,
                                            -m_margins.right() * k, -m_margins.bottom() * k);
        if (inner.width() > 2 && inner.height() > 2) {
            QLinearGradient g(inner.topLeft(), inner.bottomLeft());
            g.setColorAt(0, QColor(0x25, 0x31, 0x4A));
            g.setColorAt(0.3, QColor(0x7E, 0x6A, 0x80));
            g.setColorAt(0.55, QColor(0xD9, 0xA0, 0x7E));
            g.setColorAt(1, QColor(0x26, 0x2E, 0x42));
            const qreal ih = std::min(inner.height(), inner.width() * 0.75);
            p.fillRect(QRectF(inner.left(), inner.top() + (inner.height() - ih) / 2, inner.width(), ih), g);
            QPen dash(palette().color(QPalette::Link), 1, Qt::DashLine);
            p.setPen(dash);
            p.setBrush(Qt::NoBrush);
            p.drawRect(inner);
        }
    }

private:
    QSizeF m_paper{210, 297};
    QMarginsF m_margins{12, 12, 12, 12};
};

// 纸张毫米尺寸(与 PrintPreviewDialog::papers() 同序;那张表是打印预览的私有实现)。
QSizeF paperMm(int index) {
    static const QSizeF kSizes[] = {{420, 594}, {297, 420}, {210, 297}, {148, 210},
                                    {215.9, 279.4}, {215.9, 355.6}, {101.6, 152.4}, {127, 177.8}};
    return kSizes[qBound(0, index, int(std::size(kSizes)) - 1)];
}

// B10-08 按键小方片:「Ctrl+Shift+S」→ Ctrl / Shift / S 各一枚(读屏念原文)。
QWidget* keyCaps(QWidget* parent, const QString& nativeText) {
    auto* box = new QWidget(parent);
    box->setAccessibleName(nativeText);
    auto* l = new QHBoxLayout(box);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(4);
    QStringList keys;
    for (const QString& chord : nativeText.split(QStringLiteral(", "), Qt::SkipEmptyParts)) {
        if (!keys.isEmpty()) keys << QStringLiteral(",");
        QString rest = chord;
        if (rest.endsWith(QStringLiteral("++"))) { rest.chop(2); keys << rest.split(u'+', Qt::SkipEmptyParts) << QStringLiteral("+"); }
        else keys << rest.split(u'+', Qt::SkipEmptyParts);
    }
    for (const QString& k : std::as_const(keys)) {
        auto* cap = new QLabel(k, box);
        cap->setProperty("janusRole", k == QLatin1String(",") ? QStringLiteral("rowDesc")
                                                              : QStringLiteral("kbd"));
        cap->setAlignment(Qt::AlignCenter);
        l->addWidget(cap);
    }
    return box;
}

// 行右侧的控件簇:横排、零边距(单控件也统一走这里,保对齐一致)。
QWidget* controlBox(QWidget* parent, std::initializer_list<QWidget*> widgets) {
    auto* box = new QWidget(parent);
    auto* l = new QHBoxLayout(box);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(qMax(6, qRound(box->fontMetrics().height() * 0.55)));
    for (QWidget* w : widgets) l->addWidget(w);
    return box;
}

// 滑杆值标签(设计 .sslider .val):等宽字体、右对齐、定最小宽防跳动。
void styleSliderValueLabel(QLabel* label) {
    label->setProperty("janusRole", QStringLiteral("monoValue"));
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    label->setMinimumWidth(qRound(label->fontMetrics().height() * 2.6));
}
}  // namespace

namespace {
// B10 导航条目:QSS 画底(悬停 / 选中),这里补选中左缘强调条和搜索命中数。
constexpr int kNavCountRole = Qt::UserRole + 40;
class SettingsNavDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        QStyledItemDelegate::paint(p, opt, idx);
        const QRect r = opt.rect.adjusted(2, 1, -2, -1);   // QSS ::item margin 1px 2px
        const QColor ink = opt.palette.color(QPalette::Link);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (opt.state & QStyle::State_Selected) {
            const int h = qMax(8, r.height() - 16);
            p->setPen(Qt::NoPen);
            p->setBrush(ink);
            p->drawRoundedRect(QRectF(r.left() + 1, r.center().y() - h / 2.0 + 0.5, 3, h), 1.5, 1.5);
        }
        const QString count = idx.data(kNavCountRole).toString();
        if (!count.isEmpty()) {
            QFont f = opt.font;
            f.setBold(true);
            p->setFont(f);
            p->setPen(ink);
            p->drawText(r.adjusted(0, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, count);
        }
        p->restore();
    }
};

// B10-10「恢复默认」范围:只这一页 / 全部页。两张单选卡 + 不改动的范围说明。
class RestoreDefaultsDialog final : public BrandDialog {
public:
    RestoreDefaultsDialog(const QString& pageTitle, const QString& pageGroups, int pageCount,
                          janus::plugin::ThemeMode mode, QWidget* parent)
        : BrandDialog(frameOf(), mode, parent) {
        setObjectName(QStringLiteral("restoreDefaultsDialog"));
        auto* group = new QButtonGroup(this);
        m_page = addChoice(qtTrId("只恢复「%1」这一页").arg(pageTitle), pageGroups,
                           QStringLiteral("restoreScopePage"));
        m_all = addChoice(qtTrId("恢复全部 %1 页").arg(pageCount),
                          qtTrId("主题会回到「绿白」，字号回到 100%"), QStringLiteral("restoreScopeAll"));
        group->addButton(m_page);
        group->addButton(m_all);
        const bool pageResettable = !pageGroups.isEmpty();
        m_page->setEnabled(pageResettable);
        (pageResettable ? m_page : m_all)->setChecked(true);
        auto* keep = new QLabel(qtTrId("不会改动：文件关联、开机自启动、自定义快捷键、插件启停、收藏夹。"
                                       "恢复后不能撤销。"), this);
        keep->setObjectName(QStringLiteral("restoreDefaultsKeep"));
        keep->setWordWrap(true);
        keep->setContentsMargins(12, 9, 12, 9);
        keep->setStyleSheet(QStringLiteral("QLabel#restoreDefaultsKeep { background: %1; color: %2;"
                                           " border-radius: 8px; }")
                                .arg(color(janus::plugin::ThemeToken::SurfaceSunken).name(),
                                     color(janus::plugin::ThemeToken::TextMuted).name()));
        content()->addWidget(keep);
        addButtonStretch();
        auto* cancel = addButton(qtTrId("取消"), ButtonKind::Secondary,
                                 QStringLiteral("restoreDefaultsCancel"));
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        auto* ok = addButton(qtTrId("恢复默认"), ButtonKind::Danger,
                             QStringLiteral("restoreDefaultsConfirm"));
        connect(ok, &QPushButton::clicked, this, &QDialog::accept);
        setPreferredButton(cancel);   // 不可撤销:回车落在取消
    }
    bool allPages() const { return m_all->isChecked(); }

private:
    static Frame frameOf() {
        Frame f;
        f.title = qtTrId("恢复默认");
        f.heading = qtTrId("恢复默认设置？");
        f.iconId = QStringLiteral("refresh");
        f.tone = Tone::Danger;
        f.part = QStringLiteral("restoreDefaults");
        return f;
    }
    QRadioButton* addChoice(const QString& title, const QString& sub, const QString& name) {
        auto* box = new QFrame(this);
        box->setObjectName(name + QStringLiteral("Card"));
        box->setStyleSheet(QStringLiteral("QFrame#%1 { border: 1px solid %2; border-radius: 8px; }")
                               .arg(box->objectName(), color(janus::plugin::ThemeToken::Hairline).name()));
        auto* v = new QVBoxLayout(box);
        v->setContentsMargins(12, 10, 12, 10);
        v->setSpacing(2);
        auto* radio = new QRadioButton(title, box);
        radio->setObjectName(name);
        v->addWidget(radio);
        if (!sub.isEmpty()) {
            auto* s = new QLabel(sub, box);
            s->setWordWrap(true);
            s->setIndent(radio->style()->pixelMetric(QStyle::PM_ExclusiveIndicatorWidth) + 6);
            s->setStyleSheet(QStringLiteral("color: %1; background: transparent;")
                                 .arg(color(janus::plugin::ThemeToken::TextFaint).name()));
            v->addWidget(s);
        }
        content()->addWidget(box);
        return radio;
    }

    QRadioButton* m_page = nullptr;
    QRadioButton* m_all = nullptr;
};

void repolish(QWidget* w) {
    if (!w) return;
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}

QString heldScreenshotModifiersText(Qt::KeyboardModifiers mods) {
    QStringList parts;
#ifdef Q_OS_MACOS
    if (mods & Qt::MetaModifier)    parts << QStringLiteral("⌃");
    if (mods & Qt::AltModifier)     parts << QStringLiteral("⌥");
    if (mods & Qt::ShiftModifier)   parts << QStringLiteral("⇧");
    if (mods & Qt::ControlModifier) parts << QStringLiteral("⌘");
    return parts.join(QString());
#else
    if (mods & Qt::ControlModifier) parts << QStringLiteral("Ctrl+");
    if (mods & Qt::AltModifier)     parts << QStringLiteral("Alt+");
    if (mods & Qt::ShiftModifier)   parts << QStringLiteral("Shift+");
    if (mods & Qt::MetaModifier)    parts << QStringLiteral("Win+");
    return parts.join(QString());
#endif
}

class ScreenshotHotkeyRecordButton final : public QPushButton {
public:
    explicit ScreenshotHotkeyRecordButton(const QString& objectName, QWidget* parent = nullptr)
        : QPushButton(qtTrId("自定义录制…"), parent) {
        setObjectName(objectName);
        setAccessibleName(qtTrId("录制自定义全局截图快捷键"));
        setToolTip(qtTrId("点击后直接按下任意快捷键组合（Esc 取消）"));
        setProperty("janusToolFlat", QStringLiteral("muted"));
        setAutoDefault(false);
        setDefault(false);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        connect(this, &QPushButton::clicked, this, [this] {
            if (m_recording) cancelRecording();
            else startRecording();
        });
    }

    ~ScreenshotHotkeyRecordButton() override {
        if (m_recording) {
            m_recording = false;
            if (onRecordingStateChanged) onRecordingStateChanged(false);
        }
    }

    bool isRecording() const noexcept { return m_recording; }

    void startRecording() {
        if (m_recording || !isEnabled()) return;
        m_recording = true;
        setText(qtTrId("请按键… (Esc 取消)"));
        setFocus(Qt::OtherFocusReason);
        if (onRecordingStateChanged) onRecordingStateChanged(true);
    }

    void cancelRecording() {
        if (!m_recording) return;
        m_recording = false;
        setText(qtTrId("自定义录制…"));
        if (onRecordingStateChanged) onRecordingStateChanged(false);
    }

    std::function<void(const QString&)> onRecorded;
    std::function<void(const QString&)> onRejected;
    std::function<void(bool)>           onRecordingStateChanged;

protected:
    bool event(QEvent* e) override {
        if (m_recording) {
            switch (e->type()) {
            case QEvent::ShortcutOverride:
                e->accept();
                return true;
            case QEvent::KeyPress: {
                auto* ke = static_cast<QKeyEvent*>(e);
                const int key = ke->key();
                const Qt::KeyboardModifiers mods = ke->modifiers()
                    & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
                if (mods == Qt::NoModifier && key == Qt::Key_Escape) {
                    cancelRecording();
                    return true;
                }
                if (isStandaloneScreenshotModifierKey(key)) {
                    const QString prefix = heldScreenshotModifiersText(mods);
                    setText(prefix.isEmpty() ? qtTrId("请按键… (Esc 取消)")
                                             : prefix + qtTrId("请按主键…"));
                    return true;
                }
                const ScreenshotHotkeySpec spec =
                    parseScreenshotHotkeyCombination(QKeyCombination(mods, Qt::Key(key)));
                if (!spec.valid) {
                    if (onRejected) onRejected(spec.rejectReason);
                    return true;
                }
                m_recording = false;
                setText(qtTrId("自定义录制…"));
                if (onRecordingStateChanged) onRecordingStateChanged(false);
                if (onRecorded) onRecorded(spec.portableText);
                return true;
            }
            case QEvent::KeyRelease: {
                auto* ke = static_cast<QKeyEvent*>(e);
                if (isStandaloneScreenshotModifierKey(ke->key())) {
                    const Qt::KeyboardModifiers mods = ke->modifiers()
                        & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
                    const QString prefix = heldScreenshotModifiersText(mods);
                    setText(prefix.isEmpty() ? qtTrId("请按键… (Esc 取消)")
                                             : prefix + qtTrId("请按主键…"));
                    return true;
                }
                break;
            }
            case QEvent::FocusOut: {
                const auto reason = static_cast<QFocusEvent*>(e)->reason();
                if (reason != Qt::ActiveWindowFocusReason && reason != Qt::PopupFocusReason)
                    cancelRecording();
                break;
            }
            default:
                break;
            }
        }
        return QPushButton::event(e);
    }

private:
    bool m_recording = false;
};

void populateScreenshotPresetCombo(QComboBox* combo, const ScreenshotHotkeySpec& active) {
    if (!combo) return;
    QSignalBlocker blocker(combo);
    if (combo->count() < 4) {
        combo->clear();
        const struct { const char* portable; const char* id; } kBuiltins[] = {
            {"Ctrl+Shift+S", "ctrl_shift_s"},
            {"F1",           "f1"},
            {"Alt+A",        "alt_a"},
            {"Ctrl+Alt+S",   "ctrl_alt_s"},
        };
        for (const auto& item : kBuiltins) {
            const QString native = QKeySequence::fromString(
                QLatin1String(item.portable), QKeySequence::PortableText)
                .toString(QKeySequence::NativeText);
            combo->addItem(native, QLatin1String(item.id));
        }
    }
    const QString presetId = presetIdForScreenshotHotkey(active.portableText);
    if (presetId == QLatin1String("custom")) {
        const QString customLabel = qtTrId("自定义：%1").arg(active.nativeText);
        const int customIdx = combo->findData(QStringLiteral("custom"));
        if (customIdx >= 0) {
            combo->setItemText(customIdx, customLabel);
            combo->setCurrentIndex(customIdx);
        } else {
            combo->addItem(customLabel, QStringLiteral("custom"));
            combo->setCurrentIndex(combo->count() - 1);
        }
    } else {
        const int customIdx = combo->findData(QStringLiteral("custom"));
        if (customIdx >= 0) combo->removeItem(customIdx);
        const int idx = combo->findData(presetId);
        combo->setCurrentIndex(idx >= 0 ? idx : 0);
    }
}
}  // namespace

// F34 片3:「稍后」的进程级会话态(跨设置窗实例,不落盘;测试经
// resetAssocOnboardSessionForTest 复位)。
static bool s_assocOnboardLater = false;

SettingsDialog::~SettingsDialog() {
    setScreenshotHotkeyCaptureSuspended(false);
    if (auto* bus = m_ctx ? m_ctx->eventBus() : nullptr) {
        if (m_hotkeyStatusSub != 0) bus->unsubscribe(m_hotkeyStatusSub);
        if (m_keybindingsSub != 0)  bus->unsubscribe(m_keybindingsSub);
    }
    if (m_updateInstallPending && m_updateInstallFinished)
        m_updateInstallFinished(false);
}

void SettingsDialog::done(int result) {
    // Closing this dialog during the asynchronous launch would destroy its
    // completion signal receiver and leave the viewer's exit freeze stranded.
    if (!m_updateInstallPending) QDialog::done(result);
}

SettingsDialog::SettingsDialog(janus::core::ICoreContext* ctx, QWidget* parent)
    : QDialog(parent), m_ctx(ctx) {
    setWindowTitle(qtTrId("设置"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    // F34 片3:有效默认探测缺省走 Win32 COM(DefaultAppProbe 无状态,按调
    // 用构造;非 Windows 恒 false)。建页(下方 addPage)即用,须先就位。
    m_assocProbe = [](const QString& ext) {
        return fileassoc::DefaultAppProbe().isDefaultFor(ext);
    };
    // 设计对齐片1(JanusPic 设置.html):初始尺寸按字高派生(设计 940×680
    // @13px 基准字,fm≈18)并夹取屏幕可用区(设计 min(940px,100vw-150px) ×
    // min(680px,100vh-48px) 语义),不写死像素(1080p/4K 自适应)。
    const int fh = fontMetrics().height();
    const QScreen* scr = parent ? parent->screen() : nullptr;
    if (!scr) scr = QGuiApplication::primaryScreen();
    const QSize avail = scr ? scr->availableGeometry().size()
                            : QSize(fh * 71, fh * 44);
    resize(qMax(fh * 30, qMin(qRound(fh * 52.2), avail.width()  - qRound(fh * 8.3))),
           qMax(fh * 22, qMin(qRound(fh * 37.8), avail.height() - qRound(fh * 2.7))));

    // 左导航纵栏(设计 .pf-nav 212px @ fm≈18):宽按字高派生,选中/悬停
    // 视觉走全局 QSS 的 janusNavRail 属性段;边框交 QSS(右缘 hairline)。
    m_nav = new QListWidget(this);
    m_nav->setObjectName(QStringLiteral("settingsNav"));
    m_nav->setProperty("janusNavRail", true);
    m_nav->setFixedWidth(qMax(160, qRound(fh * 11.8)));
    const int iconPx = qMax(14, fh);
    m_nav->setIconSize(QSize(iconPx, iconPx));
    m_nav->setFrameShape(QFrame::NoFrame);
    m_nav->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_nav->setItemDelegate(new SettingsNavDelegate(m_nav));
    m_stack = new QStackedWidget(this);
    connect(m_nav, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);
    // 选中行图标换强调色(icons.js currentColor 语义)。
    connect(m_nav, &QListWidget::currentRowChanged, this,
            [this](int) { retintNavIcons(); });

    // 页序对齐设计导航:常规/托盘与后台/外观与主题/文件关联/性能与缓存/[快捷键]/打印。
    addPage(qtTrId("常规"), QStringLiteral("settings"), buildGeneralPage());
    addPage(qtTrId("托盘与后台"), QStringLiteral("inbox"), buildTrayPage());
    addPage(qtTrId("鼠标手势"), QStringLiteral("cursor"), buildGesturesPage());
    addPage(qtTrId("外观与主题"), QStringLiteral("sun"), buildAppearancePage());
    addPage(qtTrId("文件关联"), QStringLiteral("image"), buildFileAssocPage());
    addPage(qtTrId("性能与缓存"), QStringLiteral("histogram"), buildPerformancePage());
    if (QWidget* keys = buildKeysPage()) {
        m_hasKeysPage = true;
        addPage(qtTrId("快捷键"), QStringLiteral("type"), keys);
    }
    addPage(qtTrId("打印"), QStringLiteral("print"), buildPrintPage());
    if (m_nav->count() > 0) m_nav->setCurrentRow(0);
    retintNavIcons();

    // 头部行(设计 .pf-head):图标牌+标题「设置·偏好」+设置搜索框。
    // 关闭钮不重复上系统标题栏已有的 X。
    auto* head = new QFrame(this);
    head->setObjectName(QStringLiteral("settingsHead"));
    head->setFrameShape(QFrame::NoFrame);
    auto* headLay = new QHBoxLayout(head);
    headLay->setContentsMargins(qRound(fh * 1.0), qRound(fh * 0.55),
                                qRound(fh * 1.0), qRound(fh * 0.55));
    headLay->setSpacing(qRound(fh * 0.6));
    m_headIcon = new QLabel(head);
    m_headIcon->setObjectName(QStringLiteral("settingsHeadIcon"));
    const int tile = qRound(fh * 1.78);   // 设计 32px @ fm≈18
    m_headIcon->setFixedSize(tile, tile);
    m_headIcon->setAlignment(Qt::AlignCenter);
    auto* headTitle = new QLabel(qtTrId("设置"), head);
    headTitle->setProperty("janusRole", QStringLiteral("dialogTitle"));
    auto* headSub = new QLabel(qtTrId("偏好 · 改动即时生效"), head);
    headSub->setProperty("janusRole", QStringLiteral("dialogTitleSub"));
    m_search = new QLineEdit(head);
    m_search->setObjectName(QStringLiteral("settingsSearch"));
    // 复核修正(中3):placeholder 只进无障碍描述,Name 须显式给。
    m_search->setAccessibleName(qtTrId("搜索设置项"));
    m_search->setPlaceholderText(qtTrId("搜索设置项…"));
    m_search->installEventFilter(this);
    m_search->setFixedWidth(qMax(200, qRound(fh * 17.8)));   // 设计 320px
    // B10:框内右端读数——空时提示 Ctrl+K,搜索时是命中项数(Esc 清空搜索)。
    m_searchHint = new QLabel(QStringLiteral("Ctrl+K"), m_search);
    m_searchHint->setObjectName(QStringLiteral("settingsSearchHint"));
    m_searchHint->setProperty("janusRole", QStringLiteral("searchHint"));
    m_searchHint->setAttribute(Qt::WA_TransparentForMouseEvents);
    headLay->addWidget(m_headIcon);
    headLay->addWidget(headTitle);
    headLay->addWidget(headSub);
    headLay->addStretch(1);
    headLay->addWidget(m_search);
    // Ctrl+K 聚焦搜索(设计 .pf-find kbd;窗级快捷键,子控件持焦亦可达)。
    auto* focusSearch = new QShortcut(QKeySequence(QStringLiteral("Ctrl+K")), this);
    connect(focusSearch, &QShortcut::activated, this, [this] {
        m_search->setFocus(Qt::ShortcutFocusReason);
        m_search->selectAll();
    });
    connect(m_search, &QLineEdit::textChanged, this,
            [this](const QString&) { applySearchFilter(); });
    // 搜索覆盖全部分类,切页时仍保持过滤。
    connect(m_nav, &QListWidget::currentRowChanged, this,
            [this](int) { applySearchFilter(); });

    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(m_nav);
    // B10 右栏:页标题 / 页内容 / 「也在其他页」跳转卡;搜不到时整栏换成无结果态。
    auto* main = new QVBoxLayout;
    main->setContentsMargins(0, 0, 0, 0);
    main->setSpacing(0);
    m_pageTitle = new QLabel(this);
    m_pageTitle->setObjectName(QStringLiteral("settingsPageTitle"));
    m_pageTitle->setProperty("janusRole", QStringLiteral("pageTitle"));
    m_pageTitle->setContentsMargins(qRound(fh * 1.67), qRound(fh * 1.0), qRound(fh * 1.67), qRound(fh * 0.4));
    main->addWidget(m_pageTitle);
    main->addWidget(m_stack, 1);
    m_jumpBox = new QFrame(this);
    m_jumpBox->setObjectName(QStringLiteral("settingsJumpBox"));
    {
        auto* jl = new QVBoxLayout(m_jumpBox);
        jl->setContentsMargins(qRound(fh * 1.67), qRound(fh * 0.3), qRound(fh * 1.67), qRound(fh * 0.8));
        jl->setSpacing(qRound(fh * 0.3));
        m_jumpTitle = new QLabel(m_jumpBox);
        m_jumpTitle->setProperty("janusRole", QStringLiteral("groupTitle"));
        m_jumpTitle->setProperty("janusSettingsGroupTitle", true);
        jl->addWidget(m_jumpTitle);
        for (int i = 0; i < 3; ++i) {
            auto* row = new QPushButton(m_jumpBox);
            row->setObjectName(QStringLiteral("settingsJumpRow%1").arg(i));
            row->setProperty("janusJumpRow", true);
            row->setAutoDefault(false);
            row->setCursor(Qt::PointingHandCursor);
            auto* rl = new QHBoxLayout(row);
            rl->setContentsMargins(qRound(fh * 0.78), 0, qRound(fh * 0.78), 0);
            auto* text = new QLabel(row);
            text->setObjectName(QStringLiteral("jumpText"));
            text->setAttribute(Qt::WA_TransparentForMouseEvents);
            auto* go = new QLabel(qtTrId("跳到这一项 →"), row);
            go->setProperty("janusRole", QStringLiteral("jumpGo"));
            go->setAttribute(Qt::WA_TransparentForMouseEvents);
            rl->addWidget(text, 1);
            rl->addWidget(go);
            row->setMinimumHeight(qRound(fh * 2.6));
            connect(row, &QPushButton::clicked, this, [this, i] {
                if (i < m_jumpPages.size()) m_nav->setCurrentRow(m_jumpPages.at(i));
            });
            jl->addWidget(row);
            m_jumpRows << row;
        }
    }
    m_jumpBox->hide();
    main->addWidget(m_jumpBox);
    m_emptyState = new QWidget(this);
    m_emptyState->setObjectName(QStringLiteral("settingsEmptyState"));
    {
        auto* el = new QVBoxLayout(m_emptyState);
        el->setContentsMargins(qRound(fh * 1.67), qRound(fh * 3.5), qRound(fh * 1.67), 0);
        el->setSpacing(qRound(fh * 0.55));
        auto* icon = new QLabel(m_emptyState);
        icon->setObjectName(QStringLiteral("settingsEmptyIcon"));
        icon->setAlignment(Qt::AlignCenter);
        el->addWidget(icon);
        m_noSearchResults = new QLabel(qtTrId("未找到匹配的设置项"), m_emptyState);
        m_noSearchResults->setObjectName(QStringLiteral("settingsNoResults"));
        m_noSearchResults->setAlignment(Qt::AlignCenter);
        m_noSearchResults->setProperty("janusRole", QStringLiteral("emptyTitle"));
        el->addWidget(m_noSearchResults);
        m_noResultsHint = new QLabel(m_emptyState);
        m_noResultsHint->setObjectName(QStringLiteral("settingsNoResultsHint"));
        m_noResultsHint->setAlignment(Qt::AlignCenter);
        m_noResultsHint->setWordWrap(true);
        m_noResultsHint->setProperty("janusRole", QStringLiteral("rowDesc"));
        m_noResultsHint->hide();
        el->addWidget(m_noResultsHint);   // 不带对齐:折行标签按列宽分高(第 60 条)
        auto* btns = new QHBoxLayout;
        btns->setSpacing(qRound(fh * 0.45));
        btns->addStretch(1);
        auto* clearBtn = new QPushButton(qtTrId("清除搜索"), m_emptyState);
        clearBtn->setObjectName(QStringLiteral("settingsClearSearch"));
        clearBtn->setAutoDefault(false);
        connect(clearBtn, &QPushButton::clicked, this, [this] {
            m_search->clear();
            m_search->setFocus();
        });
        btns->addWidget(clearBtn);
        m_paletteSearchBtn = new QPushButton(qtTrId("在全部功能中搜索"), m_emptyState);
        m_paletteSearchBtn->setObjectName(QStringLiteral("settingsSearchPalette"));
        m_paletteSearchBtn->setAutoDefault(false);
        m_paletteSearchBtn->hide();   // 只有 MainWindow 接得住时才出现
        connect(m_paletteSearchBtn, &QPushButton::clicked, this, [this] {
            m_paletteQuery = m_search->text().trimmed();
            accept();
        });
        btns->addWidget(m_paletteSearchBtn);
        btns->addStretch(1);
        el->addLayout(btns);
        el->addStretch(1);
    }
    m_emptyState->hide();
    main->addWidget(m_emptyState, 1);
    body->addLayout(main, 1);

    // 底栏(设计 .pf-foot):恢复默认幽灵钮居左,「关闭」主按钮居右。设置
    // 即时生效,无可回滚事务——设计稿的「取消/确定」在此语义下合并为关闭。
    auto* foot = new QFrame(this);
    foot->setObjectName(QStringLiteral("settingsFoot"));
    foot->setFrameShape(QFrame::NoFrame);
    auto* footLay = new QHBoxLayout(foot);
    footLay->setContentsMargins(qRound(fh * 1.0), qRound(fh * 0.65),
                                qRound(fh * 1.0), qRound(fh * 0.65));
    footLay->setSpacing(qRound(fh * 0.55));
    auto* restore = new QPushButton(qtTrId("恢复默认"), foot);
    restore->setObjectName(QStringLiteral("btnRestoreDefaults"));
    restore->setProperty("janusGhostBtn", true);
    restore->setAutoDefault(false);   // Enter 恒落在主按钮,不误触重置
    connect(restore, &QPushButton::clicked, this, &SettingsDialog::confirmRestoreDefaults);
    // 片6 「已自动保存」(设计 .pf-foot .saved):初始隐藏,变更后闪现。
    m_savedTag = new QWidget(foot);
    m_savedTag->setObjectName(QStringLiteral("savedTag"));
    {
        auto* tl = new QHBoxLayout(m_savedTag);
        tl->setContentsMargins(0, 0, 0, 0);
        tl->setSpacing(qRound(fh * 0.4));
        m_savedIcon = new QLabel(m_savedTag);
        auto* savedText = new QLabel(qtTrId("已自动保存"), m_savedTag);
        savedText->setProperty("janusRole", QStringLiteral("rowDesc"));
        tl->addWidget(m_savedIcon);
        tl->addWidget(savedText);
    }
    m_savedTag->hide();
    m_savedTimer = new QTimer(this);
    m_savedTimer->setSingleShot(true);
    m_savedTimer->setInterval(1600);   // 设计 settings.js flashSaved 同值
    connect(m_savedTimer, &QTimer::timeout, this, [this] {
        m_savedTag->hide();
        clearChangedRow();
    });
    auto* closeBtn = new QPushButton(qtTrId("关闭"), foot);
    closeBtn->setObjectName(QStringLiteral("settingsCloseBtn"));
    closeBtn->setDefault(true);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    footLay->addWidget(restore);
    footLay->addWidget(m_savedTag);
    footLay->addStretch(1);
    footLay->addWidget(closeBtn);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(head);
    root->addLayout(body, 1);
    root->addWidget(foot);

    wireAutoSaveFlash();   // 建页完成后一次挂全(初始化写键均在此之前)
    syncScreenshotHotkeyControls();
    if (auto* bus = m_ctx ? m_ctx->eventBus() : nullptr) {
        QPointer<SettingsDialog> self(this);
        m_hotkeyStatusSub = bus->subscribe(
            QStringLiteral("screenshot.hotkeyStatus"),
            [self](const QVariantMap& payload) {
                if (!self) return;
                const bool enabled = payload.value(QStringLiteral("enabled"), true).toBool();
                const bool ok = payload.value(QStringLiteral("ok"), true).toBool();
                const QString native = payload.value(QStringLiteral("nativeText")).toString();
                if (enabled && !ok && !native.isEmpty()) {
                    self->setScreenshotHotkeyHint(
                        qtTrId("快捷键 %1 已被其他程序占用，请点击「自定义录制…」更换组合键。")
                            .arg(native),
                        QStringLiteral("danger"));
                } else {
                    self->setScreenshotHotkeyHint({}, {});
                }
            });
        m_keybindingsSub = bus->subscribe(
            QStringLiteral("keybindings.changed"),
            [self](const QVariantMap& payload) {
                if (!self) return;
                if (payload.value(QStringLiteral("fromGlobalHotkeySettings")).toBool()) return;
                if (payload.value(QStringLiteral("id")).toString()
                    != QLatin1String("com.janus.screenshot.capture-region")) {
                    return;
                }
                const QString sc = payload.value(QStringLiteral("shortcut")).toString();
                if (auto* c = self->m_ctx ? self->m_ctx->config() : nullptr) {
                    if (sc.isEmpty()) {
                        c->set(QStringLiteral("screenshot/globalHotkeyEnabled"), false);
                    } else if (writeConfiguredScreenshotHotkey(c, sc).valid) {
                        c->set(QStringLiteral("screenshot/globalHotkeyEnabled"), true);
                    }
                }
                self->syncScreenshotHotkeyControls();
            });
        bus->publish(QStringLiteral("screenshot.hotkeyQueryStatus"), {});
    }
    refreshPageTitle();
    positionSearchHint();
}

void SettingsDialog::setPaletteSearchAvailable(bool available) {
    if (m_paletteSearchBtn) m_paletteSearchBtn->setVisible(available);
}

void SettingsDialog::setCommandHint(std::function<QString(const QString&)> hint) {
    m_commandHint = std::move(hint);
}

void SettingsDialog::positionSearchHint() {
    if (!m_search || !m_searchHint) return;
    m_searchHint->adjustSize();
    const int pad = qRound(fontMetrics().height() * 0.55);
    m_searchHint->move(m_search->width() - m_searchHint->width() - pad,
                       (m_search->height() - m_searchHint->height()) / 2);
    m_search->setTextMargins(0, 0, m_searchHint->width() + pad, 0);
}

void SettingsDialog::refreshPageTitle() {
    if (!m_pageTitle || !m_nav) return;
    const bool none = m_emptyState && !m_emptyState->isHidden();
    QListWidgetItem* item = m_nav->currentItem();
    m_pageTitle->setText(none ? qtTrId("搜索结果") : (item ? item->text() : QString()));
}

// B10-10:先问范围(当前页 / 全部页)再恢复。当前页的说明列出要恢复的组名;没有可恢复
// 偏好的页(文件关联、快捷键)只能选全部。
void SettingsDialog::confirmRestoreDefaults() {
    static const QStringList kResettable{
        QStringLiteral("generalPage"), QStringLiteral("trayPage"), QStringLiteral("gesturesPage"),
        QStringLiteral("appearancePage"), QStringLiteral("perfPage"), QStringLiteral("printPage")};
    QString pageName, pageTitle, groups;
    if (auto* scroll = qobject_cast<QScrollArea*>(m_stack->currentWidget())) {
        QWidget* page = scroll->widget();
        if (page && page->layout()) {
            pageName = page->objectName();
            if (kResettable.contains(pageName)) {
                QStringList titles;   // 按页面上的顺序
                for (int i = 0; i < page->layout()->count(); ++i)
                    if (auto* g = qobject_cast<SettingsGroup*>(page->layout()->itemAt(i)->widget()))
                        if (!g->property("janusNoReset").toBool()) titles << g->title();
                groups = titles.join(QStringLiteral("、"));
            }
        }
    }
    if (QListWidgetItem* item = m_nav->currentItem()) pageTitle = item->text();
    RestoreDefaultsDialog dlg(pageTitle, groups, m_nav->count(), themeModeOf(this), this);
    if (dlg.exec() != QDialog::Accepted) return;
    restoreDefaults(dlg.allPages() ? QString() : pageName);
    flashSaved();
}

// 片9:用量条取数——帧缓存占用/预算经会话只读快照,缩略图内存走注入的
// provider(缺席=0,测试/无缩略图窗照常)。
void SettingsDialog::refreshCacheUsage() {
    if (!m_usageBar) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    m_usageBar->setUsage(doc ? doc->cacheUsedBytes() : 0,
                         m_thumbUsage ? m_thumbUsage() : 0,
                         doc ? doc->cacheBudgetBytes() : 0);
}

void SettingsDialog::setThumbnailUsageProvider(std::function<qint64()> provider) {
    m_thumbUsage = std::move(provider);
    refreshCacheUsage();
}

// 片6 「已自动保存」:显示并重启自隐计时(设计 flashSaved 1.6s)。
void SettingsDialog::flashSaved(QWidget* source) {
    if (!m_savedTag || !m_savedTimer) return;
    m_savedTag->show();
    m_savedTimer->start();
    QWidget* row = source;
    while (row && !row->property("janusSettingsRow").toBool()) row = row->parentWidget();
    if (row == m_changedRow) return;
    clearChangedRow();
    auto* badge = row ? row->findChild<QLabel*>(QStringLiteral("settingsRowBadge")) : nullptr;
    if (!badge) return;   // 撑满行(磁贴、主题卡)没有标题,不标
    m_changedRow = row;
    badge->show();
    row->setProperty("janusRowChanged", true);
    row->style()->unpolish(row);
    row->style()->polish(row);
}

void SettingsDialog::clearChangedRow() {
    if (!m_changedRow) return;
    if (auto* badge = m_changedRow->findChild<QLabel*>(QStringLiteral("settingsRowBadge")))
        badge->hide();
    m_changedRow->setProperty("janusRowChanged", false);
    m_changedRow->style()->unpolish(m_changedRow);
    m_changedRow->style()->polish(m_changedRow);
    m_changedRow = nullptr;
}

// 片6:控件级通配接线——IConfigStore 无变更信号,不为一条视觉反馈动持久层
// ABI;对话框内所有会落库的控件类型统一挂 flashSaved(与设计 settings.js
// 的全局委托一致,联动锁等会话态交互同样给反馈)。字号缩放拖动中只预览,
// 提交点在 commitFontScale。
void SettingsDialog::wireAutoSaveFlash() {
    for (auto* cb : findChildren<QCheckBox*>())
        connect(cb, &QCheckBox::toggled, this, [this, cb](bool) { flashSaved(cb); });
    for (auto* rb : findChildren<QRadioButton*>())
        connect(rb, &QRadioButton::toggled, this,
                [this, rb](bool on) { if (on) flashSaved(rb); });
    for (auto* seg : findChildren<SegmentedControl*>())
        connect(seg, &SegmentedControl::currentIndexChanged, this,
                [this, seg](int) { flashSaved(seg); });
    for (auto* combo : findChildren<QComboBox*>())
        connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [this, combo](int) { flashSaved(combo); });
    for (auto* spin : findChildren<QSpinBox*>())
        connect(spin, qOverload<int>(&QSpinBox::valueChanged), this,
                [this, spin](int) { flashSaved(spin); });
    // 边距裸输入框(会落库);搜索框是会话态,除外(同滑杆排除字号缩放)。
    for (auto* edit : findChildren<QLineEdit*>())
        if (edit != m_search)
            connect(edit, &QLineEdit::textEdited, this,
                    [this, edit](const QString&) { flashSaved(edit); });
    for (auto* tool : findChildren<QToolButton*>())
        if (tool->isCheckable())
            connect(tool, &QToolButton::toggled, this,
                    [this, tool](bool) { flashSaved(tool); });
    // 滑杆统一挂闪现;字号缩放除外(拖动只预览,提交点在 commitFontScale)。
    for (auto* slider : findChildren<QSlider*>())
        if (slider != m_fontScale)
            connect(slider, &QSlider::valueChanged, this,
                    [this, slider](int) { flashSaved(slider); });
}

void SettingsDialog::addPage(const QString& title, const QString& iconId,
                             QWidget* page) {
    m_navIconIds.push_back(iconId);
    m_nav->addItem(title);
    m_stack->addWidget(page);
}

void SettingsDialog::showPage(const QString& title) {
    if (!m_nav) return;
    for (int i = 0; i < m_nav->count(); ++i)
        if (m_nav->item(i)->text() == title) {
            m_nav->setCurrentRow(i);   // 既有接线切 stack + 重着导航图标
            return;
        }
}

// 导航图标按当前主题重着色:选中行强调色,其余 muted(icons.js currentColor
// 语义)。图标是烙色位图非 QSS,对话框开着切明暗/字号时必须重打;无主题服务
// (测试桩)muted 回退调色板前景。
void SettingsDialog::retintNavIcons() {
    if (!m_nav) return;
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    QColor muted = ts ? ts->color(janus::plugin::ThemeToken::TextMuted) : QColor();
    if (!muted.isValid()) muted = palette().color(QPalette::WindowText);
    // 选中导航项图标取强调字色 accent.ink(调色板 Link,与选中项文字同色)。
    const QColor accent = palette().color(QPalette::Link);
    // Codex 复核修正(中2):字号变化重渲图标时同步视图装饰尺寸,否则
    // QListWidget 按构造期 iconSize 把新位图缩回旧尺寸。
    const int px = qMax(14, fontMetrics().height());
    m_nav->setIconSize(QSize(px, px));
    for (int i = 0; i < m_nav->count() && i < m_navIconIds.size(); ++i)
        m_nav->item(i)->setIcon(IconRepository::icon(
            m_navIconIds.at(i), i == m_nav->currentRow() ? accent : muted, px));
    if (auto* emptyIcon = findChild<QLabel*>(QStringLiteral("settingsEmptyIcon")))
        emptyIcon->setPixmap(IconRepository::pixmap(QStringLiteral("search"), muted,
                                                    qRound(fontMetrics().height() * 2.2)));
    // 片4 头部图标牌:强调色齿轮(accent-soft 底由 QSS),同回路重打。
    if (m_headIcon)
        m_headIcon->setPixmap(IconRepository::pixmap(
            QStringLiteral("settings"), accent, px));
    // 片5 联动锁:锁定=强调色 lock,解锁=muted unlock(toggled 也走本回路)。
    if (m_printLock) {
        const bool on = m_printLock->isChecked();
        m_printLock->setIconSize(QSize(px, px));
        m_printLock->setIcon(IconRepository::icon(
            on ? QStringLiteral("lock") : QStringLiteral("unlock"),
            on ? accent : muted, px));
    }
    // 片5 警示条图标:Warning 令牌色;无主题服务回退近似琥珀。
    if (m_assocNoteIcon) {
        QColor warn = ts ? ts->color(janus::plugin::ThemeToken::Warning) : QColor();
        if (!warn.isValid()) warn = QColor(191, 144, 33);
        m_assocNoteIcon->setPixmap(IconRepository::pixmap(
            QStringLiteral("alert"), warn, px));
    }
    // 片6 「已自动保存」✓:Success 令牌色;无主题服务回退近似绿。
    if (m_savedIcon) {
        QColor ok = ts ? ts->color(janus::plugin::ThemeToken::Success) : QColor();
        if (!ok.isValid()) ok = QColor(46, 160, 90);
        m_savedIcon->setPixmap(IconRepository::pixmap(
            QStringLiteral("check"), ok,
            qMax(11, qRound(fontMetrics().height() * 0.83))));
    }
    if (auto* ub = findChild<QLabel*>(QStringLiteral("updateBadge"))) {
        const auto bar = janus::uikit::metalBarPalette(
            janus::uikit::MetalBar::Title, themeModeOf(this));
        ub->setPixmap(BrandBadge::composeBadge(
            qRound(fontMetrics().height() * 2.2), devicePixelRatioF(),
            bar.badge, bar.badgeRing));
    }
}

// SettingsGroup 自管行/行间线;跨页过滤后定位首个命中分类。
void SettingsDialog::applySearchFilter() {
    if (!m_search || !m_stack) return;
    const QString q = m_search->text().normalized(QString::NormalizationForm_KC)
                          .toCaseFolded().simplified();
    const bool queryChanged = m_search->property("janusLastRankedQuery").toString() != q;
    m_search->setProperty("janusLastRankedQuery", q);
    const QSignalBlocker navBlocker(m_nav);
    int firstMatch = -1;
    int bestPage = -1;
    int bestScore = -1;
    QVector<QWidget*> bestRows(m_stack->count(), nullptr);
    QVector<int> pageScores(m_stack->count(), -1);
    QVector<int> pageCounts(m_stack->count(), 0);
    bool currentMatches = false;
    for (int page = 0; page < m_stack->count(); ++page) {
        auto* scroll = qobject_cast<QScrollArea*>(m_stack->widget(page));
        QWidget* pageW = scroll ? scroll->widget() : m_stack->widget(page);
        if (!pageW || !pageW->layout()) continue;
        // 按布局序收集组与组间分隔线(addGroup 结构:sep 恒在组前,首组无 sep)。
        QVector<SettingsGroup*> groups;
        QVector<QWidget*> seps;
        for (int i = 0; i < pageW->layout()->count(); ++i) {
            QWidget* w = pageW->layout()->itemAt(i)->widget();
            if (!w) continue;
            if (auto* g = qobject_cast<SettingsGroup*>(w)) groups.push_back(g);
            else if (w->property("janusHairline").toBool()) seps.push_back(w);
        }
        QVector<bool> vis(groups.size());
        int pageScore = -1;
        for (int i = 0; i < groups.size(); ++i) {
            auto* group = groups.at(i);
            const int shown = group->applyFilter(q, m_nav->item(page)->text());
            vis[i] = shown > 0;
            pageCounts[page] += shown;
            group->setVisible(vis.at(i));
            if (group->bestMatchScore() > pageScore) {
                pageScore = group->bestMatchScore();
                bestRows[page] = group->bestMatchRow();
            }
        }
        pageScores[page] = pageScore;
        if (pageScore > bestScore) {
            bestScore = pageScore;
            bestPage = page;
        }
        // 组间线:仅两可见组之间(seps[i] 在 groups[i]/[i+1] 之间)。
        bool anyBefore = !vis.isEmpty() && vis.at(0);
        for (int i = 0; i < seps.size() && i + 1 < vis.size(); ++i) {
            seps.at(i)->setVisible(anyBefore && vis.at(i + 1));
            anyBefore = anyBefore || vis.at(i + 1);
        }
        const bool matches = q.isEmpty()
            || std::any_of(vis.cbegin(), vis.cend(), [](bool v) { return v; });
        auto* item = m_nav->item(page);
        item->setFlags(matches ? item->flags() | Qt::ItemIsEnabled
                              : item->flags() & ~Qt::ItemIsEnabled);
        // B10-10:搜索时导航上标出每页命中几项。
        const QString count = q.isEmpty() || pageCounts.at(page) == 0
            ? QString() : QString::number(pageCounts.at(page));
        item->setData(kNavCountRole, count);
        item->setData(Qt::AccessibleTextRole, count.isEmpty()
            ? item->text() : qtTrId("%1 · %2 项").arg(item->text(), count));
        if (matches && firstMatch < 0) firstMatch = page;
        if (page == m_stack->currentIndex()) currentMatches = matches;
    }
    // New queries choose the strongest setting rather than the first page
    // containing incidental text. Keep manual category navigation and an empty
    // query stable, so clearing search never unexpectedly jumps back to page 0.
    if (!q.isEmpty() && bestPage >= 0 && (queryChanged || !currentMatches)) {
        m_nav->setCurrentRow(bestPage);
        m_stack->setCurrentIndex(bestPage);
        retintNavIcons();
    }
    m_stack->setVisible(firstMatch >= 0);
    if (m_emptyState) m_emptyState->setVisible(firstMatch < 0);
    if (m_noResultsHint) {
        const QString hint = firstMatch < 0 && m_commandHint ? m_commandHint(q) : QString();
        m_noResultsHint->setText(hint);
        m_noResultsHint->setVisible(!hint.isEmpty());
    }
    int total = 0;
    for (int n : std::as_const(pageCounts)) total += n;
    if (m_searchHint) {
        m_searchHint->setText(q.isEmpty() ? QStringLiteral("Ctrl+K") : qtTrId("%1 项").arg(total));
        m_search->setAccessibleDescription(q.isEmpty() ? QString() : qtTrId("%1 项").arg(total));
        positionSearchHint();
    }
    // 最佳匹配行铺底色;别的页的最佳匹配列进「也在…」跳转卡(最多三条,分高的在前)。
    if (m_hitRow) {
        m_hitRow->setProperty("janusRowHit", false);
        repolish(m_hitRow);
    }
    m_hitRow = nullptr;
    const int current = m_stack->currentIndex();
    if (!q.isEmpty() && current >= 0 && bestRows.at(current)) {
        m_hitRow = bestRows.at(current);
        m_hitRow->setProperty("janusRowHit", true);
        repolish(m_hitRow);
    }
    m_jumpPages.clear();
    if (!q.isEmpty() && firstMatch >= 0) {
        for (int page = 0; page < pageCounts.size(); ++page)
            if (page != current && pageCounts.at(page) > 0 && bestRows.at(page)) m_jumpPages << page;
        std::stable_sort(m_jumpPages.begin(), m_jumpPages.end(),
                         [&pageScores](int a, int b) { return pageScores.at(a) > pageScores.at(b); });
        if (m_jumpPages.size() > m_jumpRows.size()) m_jumpPages.resize(m_jumpRows.size());
    }
    for (int i = 0; i < m_jumpRows.size(); ++i) {
        QPushButton* row = m_jumpRows.at(i);
        if (i >= m_jumpPages.size()) { row->hide(); continue; }
        const int page = m_jumpPages.at(i);
        QString rowTitle;
        for (auto* lab : bestRows.at(page)->findChildren<QLabel*>())
            if (lab->property("janusRole").toString() == QLatin1String("rowTitle")) { rowTitle = lab->text(); break; }
        const QString path = m_nav->item(page)->text()
            + (rowTitle.isEmpty() ? QString() : QStringLiteral(" › ") + rowTitle);
        if (auto* text = row->findChild<QLabel*>(QStringLiteral("jumpText"))) text->setText(path);
        row->setAccessibleName(qtTrId("跳到「%1」").arg(path));
        row->show();
    }
    if (m_jumpTitle)
        m_jumpTitle->setText(m_jumpPages.size() == 1
            ? qtTrId("也在「%1」页").arg(m_nav->item(m_jumpPages.first())->text())
            : qtTrId("也在其他页"));
    if (m_jumpBox) m_jumpBox->setVisible(!m_jumpPages.isEmpty());
    if (m_updateCard)
        m_updateCard->setVisible(q.isEmpty() && m_updateCard->property("janusWanted").toBool());
    refreshPageTitle();
    if (!q.isEmpty() && m_stack->currentIndex() >= 0) {
        auto* scroll = qobject_cast<QScrollArea*>(m_stack->currentWidget());
        QWidget* row = bestRows.at(m_stack->currentIndex());
        if (scroll && row) {
            // Visibility changes need a layout pass before the target geometry
            // is reliable. A newer query/category must cancel this old scroll.
            QTimer::singleShot(0, scroll, [this, scroll, row, q] {
                if (m_stack->currentWidget() != scroll
                    || m_search->property("janusLastRankedQuery").toString() != q)
                    return;
                if (scroll->widget()->layout()) scroll->widget()->layout()->activate();
                scroll->ensureWidgetVisible(row, 0, fontMetrics().height());
            });
        }
    }
}

void SettingsDialog::changeEvent(QEvent* e) {
    QDialog::changeEvent(e);
    if (e->type() == QEvent::PaletteChange
        || e->type() == QEvent::ApplicationPaletteChange
        || e->type() == QEvent::FontChange)
        retintNavIcons();
    // 片3 复核修正 H1(补):从系统「默认应用」返回(激活变化)即重探测
    // ——过期横幅自愈,环同步回读注册事实。失活/激活都对账(便宜且幂等),
    // 免依赖 isActiveWindow 在 offscreen 下的不确定语义。
    if (e->type() == QEvent::ActivationChange) {
        refreshAssocBanner();
        refreshAssocCount();
    }
}

// 边距裸输入框失焦:空/中间态回填最近有效值。editingFinished 仅在校验器
// Acceptable 时才发,清空后离焦不会有任何信号,不设防会留空框。
bool SettingsDialog::eventFilter(QObject* obj, QEvent* e) {
    if (obj == m_search && e->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(e)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            applySearchFilter();
            e->accept();
            return true;   // 搜索回车不能冒泡触发对话框的默认「关闭」按钮。
        }
        if (key == Qt::Key_Escape && !m_search->text().isEmpty()) {
            m_search->clear();   // 有查询时 Esc 先清空,再按一次才关窗
            e->accept();
            return true;
        }
    }
    if (obj == m_search && e->type() == QEvent::Resize) positionSearchHint();
    if (e->type() == QEvent::FocusOut) {
        for (QLineEdit* ed : {m_printMarginTop, m_printMarginBottom,
                              m_printMarginLeft, m_printMarginRight}) {
            if (!ed || obj != ed) continue;
            bool ok = false;
            marginTextToInt(ed, ed->text(), &ok);
            if (!ok)
                ed->setText(ed->locale().toString(
                    ed->property("janusLastGood").toInt()));
            break;
        }
    }
    return QDialog::eventFilter(obj, e);
}

QWidget* SettingsDialog::buildAppearancePage() {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("appearancePage"));

    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;

    // 主题:浅色/深色,经主题服务即时切换。片3c:设计 .tcard 选择卡
    // (ThemeCard 是 QRadioButton 子类,互斥/信号/objectName 契约不变)。
    auto* lightCard = new ThemeCard(ThemeCard::Preview::Light, qtTrId("绿白"), page);
    lightCard->setObjectName(QStringLiteral("themeLight"));
    lightCard->setDescription(qtTrId("白底配金属青,如明镜"));
    m_themeLight = lightCard;
    auto* darkCard = new ThemeCard(ThemeCard::Preview::Dark, qtTrId("红黑"), page);
    darkCard->setObjectName(QStringLiteral("themeDark"));
    darkCard->setDescription(qtTrId("黑底配金属绯,如熔炉"));
    m_themeDark = darkCard;
    auto* themeGroup = new QButtonGroup(page);
    themeGroup->addButton(m_themeLight);
    themeGroup->addButton(m_themeDark);
    {
        QSignalBlocker bl(m_themeLight);
        QSignalBlocker bd(m_themeDark);
        const bool dark = ts && ts->mode() == janus::plugin::ThemeMode::Dark;
        m_themeLight->setChecked(!dark);
        m_themeDark->setChecked(dark);
    }
    connect(m_themeDark, &QRadioButton::toggled, page, [this](bool on) {
        if (!on) return;
        if (auto* t = (m_ctx && m_ctx->services())
                ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr)
            t->setMode(janus::plugin::ThemeMode::Dark);
    });
    connect(m_themeLight, &QRadioButton::toggled, page, [this](bool on) {
        if (!on) return;
        if (auto* t = (m_ctx && m_ctx->services())
                ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr)
            t->setMode(janus::plugin::ThemeMode::Light);
    });

    // 缩略图大小:滑块 + 数值标签,变化即发信号。
    m_thumbSize = new QSlider(Qt::Horizontal, page);
    m_thumbSize->setObjectName(QStringLiteral("thumbSize"));
    m_thumbSize->setRange(32, 256);
    m_thumbSize->setSingleStep(16);
    m_thumbSizeLabel = new QLabel(QString::number(m_thumbSize->value()), page);
    connect(m_thumbSize, &QSlider::valueChanged, page, [this](int v) {
        m_thumbSizeLabel->setText(QString::number(v));
        emit thumbnailSizeChanged(v);
    });
    // 片2:滑杆行走行式分组;滑杆定最小宽(设计 .sslider 220px @ fm≈18)。
    m_thumbSize->setMinimumWidth(qRound(page->fontMetrics().height() * 12.2));
    styleSliderValueLabel(m_thumbSizeLabel);

    // HUD 默认显示 / 缩略图条默认可见(片2:文本移入行主文,控件裸指示器)。
    m_hudDefault = new JanusSwitch(page);
    m_hudDefault->setObjectName(QStringLiteral("hudDefault"));
    connect(m_hudDefault, &QCheckBox::toggled, page,
            [this](bool on) { emit hudDefaultChanged(on); });
    m_thumbStrip = new JanusSwitch(page);
    m_thumbStrip->setObjectName(QStringLiteral("thumbStripVisible"));
    connect(m_thumbStrip, &QCheckBox::toggled, page,
            [this](bool on) { emit thumbStripVisibleChanged(on); });

    // 跟随系统(Qt styleHints 色案;运行时变化由 MainWindow 监听)。
    auto* autoCard = new ThemeCard(ThemeCard::Preview::Auto, qtTrId("跟随系统"), page);
    autoCard->setObjectName(QStringLiteral("themeAuto"));
    autoCard->setDescription(qtTrId("随 Windows 浅色 / 深色切换"));
    m_themeAuto = autoCard;
    themeGroup->addButton(m_themeAuto);
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        const bool follow = cfg
            && cfg->get(QStringLiteral("ui/theme/followSystem"), false).toBool();
        if (follow) {
            QSignalBlocker ba(m_themeAuto);
            m_themeAuto->setChecked(true);
        }
    }
    connect(m_themeAuto, &QRadioButton::toggled, page, [this](bool on) {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        if (cfg) cfg->set(QStringLiteral("ui/theme/followSystem"), on);
        if (!on) return;
        const bool sysDark = QGuiApplication::styleHints()->colorScheme()
                             == Qt::ColorScheme::Dark;
        if (auto* t = (m_ctx && m_ctx->services())
                ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr)
            t->setMode(sysDark ? janus::plugin::ThemeMode::Dark
                               : janus::plugin::ThemeMode::Light);
    });
    // 跟随使用模式(默认):看图的三种模式绿白,修图的三种模式红黑;选别的卡即退出。
    auto* modeCard = new ThemeCard(ThemeCard::Preview::Mode, qtTrId("跟随使用模式"), page);
    modeCard->setObjectName(QStringLiteral("themeByMode"));
    modeCard->setDescription(qtTrId("看图的三种模式用绿白，修图的三种模式用红黑"));
    m_themeByMode = modeCard;
    themeGroup->addButton(m_themeByMode);
    // 没有这个键 = 跟随(新默认,压过以前选的跟随系统);在跟随系统卡之后勾,互斥组里它赢。
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        cfg && cfg->get(QStringLiteral("ui/theme/followMode"), true).toBool()) {
        QSignalBlocker bm(m_themeByMode);
        m_themeByMode->setChecked(true);
    }
    connect(m_themeByMode, &QRadioButton::toggled, page, [this](bool on) {
        if (on) applyThemeByMode();
    });
    // 手选浅/深 = 退出跟随系统与跟随模式;选跟随系统 = 退出跟随模式。
    const auto leaveAuto = [this](bool on) {
        if (!on) return;
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr) {
            cfg->set(QStringLiteral("ui/theme/followSystem"), false);
            cfg->set(QStringLiteral("ui/theme/followMode"), false);
        }
    };
    connect(m_themeLight, &QRadioButton::toggled, page, leaveAuto);
    connect(m_themeDark, &QRadioButton::toggled, page, leaveAuto);
    connect(m_themeAuto, &QRadioButton::toggled, page, [this](bool on) {
        if (!on) return;
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
            cfg->set(QStringLiteral("ui/theme/followMode"), false);
    });

    // 界面字号缩放 85–130%(设计):鼠标拖动释放时立即应用;键盘方向键/
    // PageUp/PageDown、滚轮、槽点击等非拖动调值走防抖提交(无障碍路径同样
    // 持久化+应用)。两路都经 commitFontScale 保「先写键再发信号」次序。
    m_fontScale = new QSlider(Qt::Horizontal, page);
    m_fontScale->setObjectName(QStringLiteral("fontScale"));
    m_fontScale->setRange(85, 130);
    auto* fontScaleLabel = new QLabel(page);
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        const int cur = cfg
            ? qBound(85, cfg->get(QStringLiteral("ui/appearance/fontScale"), 100).toInt(), 130)
            : 100;
        QSignalBlocker b(m_fontScale);
        m_fontScale->setValue(cur);
        m_fontScaleCommitted = cur;
        fontScaleLabel->setText(QStringLiteral("%1%").arg(cur));
    }
    m_fontScaleCommitTimer = new QTimer(this);
    m_fontScaleCommitTimer->setSingleShot(true);
    m_fontScaleCommitTimer->setInterval(200);   // 键盘连击/滚轮连滚合并为一次提交
    connect(m_fontScaleCommitTimer, &QTimer::timeout,
            this, &SettingsDialog::commitFontScale);
    connect(m_fontScale, &QSlider::valueChanged, page, [this, fontScaleLabel](int v) {
        fontScaleLabel->setText(QStringLiteral("%1%").arg(v));
        // 拖动中只预览标签(释放时统一提交);其余路径重启防抖表。
        if (!m_fontScale->isSliderDown()) m_fontScaleCommitTimer->start();
    });
    connect(m_fontScale, &QSlider::sliderPressed, page, [this]() {
        // 键盘调值后随即按住拖动:取消已挂防抖,拖动期间不得提交中间值,
        // 保「释放才应用」(Codex 复核 P2)。
        m_fontScaleCommitTimer->stop();
    });
    connect(m_fontScale, &QSlider::sliderReleased, page, [this]() {
        m_fontScaleCommitTimer->stop();
        commitFontScale();
    });
    // 对话框以 done() 收场(关闭钮 accept/Esc reject/标题栏X)即冲洗未到期
    // 提交:对话框是 MainWindow 栈局部,exec 返回随即析构,不冲洗会静默丢
    // 用户最后一次键盘/滚轮调值(Codex 复核 P2)。commitFontScale 幂等,
    // 无未到期提交时空转。
    connect(this, &QDialog::finished, this, [this](int) {
        m_fontScaleCommitTimer->stop();
        commitFontScale();
    });
    m_fontScale->setMinimumWidth(qRound(page->fontMetrics().height() * 12.2));
    styleSliderValueLabel(fontScaleLabel);

    // 缩略图栏位置(S-SETTINGS 片2,设计 界面组「缩略图栏位置」):坞横条
    // 形态仅允许上下两缘(MainWindow setAllowedAreas 底|顶),设计五选按底层
    // 现实收敛为 底部/顶部 两段;「隐藏」另有「缩略图条默认可见」开关,左右
    // 缘需竖条形态,均不做空壳。拖拽挪坞与本段双向同步(config 单一真源)。
    m_thumbAreaSeg = new SegmentedControl(page);
    m_thumbAreaSeg->setObjectName(QStringLiteral("thumbStripAreaSeg"));
    m_thumbAreaSeg->setSegments({qtTrId("底部"), qtTrId("顶部")});
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        QSignalBlocker b(m_thumbAreaSeg);
        const bool top = cfg
            && cfg->get(QStringLiteral("ui/thumbStripArea"),
                        QStringLiteral("bottom")).toString()
                   == QLatin1String("top");
        m_thumbAreaSeg->setCurrentIndex(top ? 1 : 0);
    }
    connect(m_thumbAreaSeg, &SegmentedControl::currentIndexChanged, page,
            [this](int i) {
        const bool top = (i == 1);
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/thumbStripArea"),
                   top ? QStringLiteral("top") : QStringLiteral("bottom"));
        emit thumbStripAreaChanged(top ? Qt::TopDockWidgetArea
                                       : Qt::BottomDockWidgetArea);
    });

    // 透明背景棋盘格(S-SETTINGS 片2,设计 画布组):ImageView 显示层垫格。
    m_checkerboard = new JanusSwitch(page);
    m_checkerboard->setObjectName(QStringLiteral("checkerboard"));
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        QSignalBlocker b(m_checkerboard);
        m_checkerboard->setChecked(
            cfg
            && cfg->get(QStringLiteral("ui/appearance/checkerboard"), false).toBool());
    }
    connect(m_checkerboard, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
            cfg->set(QStringLiteral("ui/appearance/checkerboard"), on);
        emit checkerboardChanged(on);
    });

    // 显示底部状态栏(设计画布组)。
    m_statusBarVisible = new JanusSwitch(page);
    m_statusBarVisible->setObjectName(QStringLiteral("statusBarVisible"));
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        QSignalBlocker b(m_statusBarVisible);
        m_statusBarVisible->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/appearance/statusBar"), true).toBool());
    }
    connect(m_statusBarVisible, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
            cfg->set(QStringLiteral("ui/appearance/statusBar"), on);
        emit statusBarVisibleChanged(on);
    });

    // ---- 片2/片3c:行式分组(设计 外观与主题 页) ----
    auto* themeGroup2 = new SettingsGroup(
        qtTrId("主题"), QStringLiteral("sun"), page);
    // 主题选择卡撑满行(设计 .theme-cards 等分栅格;跟随使用模式在最前,是默认)。
    auto* cardsHost = new QWidget(page);
    {
        auto* cl = new QHBoxLayout(cardsHost);
        cl->setContentsMargins(0, 0, 0, 0);
        cl->setSpacing(qRound(page->fontMetrics().height() * 0.78));  // 14px
        cl->addWidget(m_themeByMode, 1);
        cl->addWidget(m_themeLight, 1);
        cl->addWidget(m_themeDark, 1);
        cl->addWidget(m_themeAuto, 1);
    }
    themeGroup2->setCardless(true);   // 主题卡自带边框,不再套一层卡
    themeGroup2->addWideRow(cardsHost);
    // 「品牌强调色锚点」行已删除:每套主题只有一个强调族(简报 §2.8 C)。
    auto* textGroup = new SettingsGroup(qtTrId("文字"), {}, page);
    textGroup->addRow(qtTrId("界面字号缩放"), qtTrId("菜单、面板和对话框的文字；不影响图片"),
        controlBox(page, {m_fontScale, fontScaleLabel}));

    auto* uiGroup = new SettingsGroup(
        qtTrId("界面"), QStringLiteral("fit"), page);
    uiGroup->addRow(qtTrId("缩略图条默认可见"), {}, m_thumbStrip);
    uiGroup->addRow(qtTrId("缩略图栏位置"),
        qtTrId("缩略图坞停靠的画布边缘;拖拽坞把它挪走时此处随动。"),
        m_thumbAreaSeg);
    uiGroup->addRow(qtTrId("缩略图大小"),
        qtTrId("缩略图条中单格的边长(像素)。"),
        controlBox(page, {m_thumbSize, m_thumbSizeLabel}));

    auto* canvasGroup = new SettingsGroup(
        qtTrId("画布"), QStringLiteral("image"), page);
    canvasGroup->addRow(qtTrId("透明背景棋盘格"),
        qtTrId("为含 Alpha 通道的图像显示棋盘格底纹。"), m_checkerboard);
    canvasGroup->addRow(qtTrId("默认显示 HUD 信息浮层"),
        qtTrId("画布左上角叠加文件名、尺寸、相机等。"), m_hudDefault);
    canvasGroup->addRow(qtTrId("显示底部状态栏"), {}, m_statusBarVisible);

    // B3-T1: 显示色彩管理与 HDR 受控色调映射(R25 / R29)。
    m_displayIcc = new JanusSwitch(page);
    m_displayIcc->setObjectName(QStringLiteral("displayIccEnabled"));
    m_hdrToneMap = new JanusSwitch(page);
    m_hdrToneMap->setObjectName(QStringLiteral("hdrToneMapEnabled"));
    m_hdrToneMapMode = new QComboBox(page);
    m_hdrToneMapMode->setObjectName(QStringLiteral("hdrToneMapMode"));
    m_hdrToneMapMode->addItem(qtTrId("ACES 电影曲线"), QStringLiteral("aces"));
    m_hdrToneMapMode->addItem(qtTrId("Reinhard 压缩"), QStringLiteral("reinhard"));
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        QSignalBlocker b1(m_displayIcc);
        QSignalBlocker b2(m_hdrToneMap);
        QSignalBlocker b3(m_hdrToneMapMode);
        m_displayIcc->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/display/iccEnabled"), true).toBool());
        m_hdrToneMap->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/display/hdrToneMap"), true).toBool());
        const QString modeKey = cfg
            ? cfg->get(QStringLiteral("ui/display/hdrToneMapMode"), QStringLiteral("aces")).toString()
            : QStringLiteral("aces");
        const int idx = m_hdrToneMapMode->findData(modeKey);
        m_hdrToneMapMode->setCurrentIndex(idx >= 0 ? idx : 0);
        m_hdrToneMapMode->setEnabled(m_hdrToneMap->isChecked());
    }
    connect(m_displayIcc, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
            cfg->set(QStringLiteral("ui/display/iccEnabled"), on);
        emit displayColorChanged();
    });
    connect(m_hdrToneMap, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
            cfg->set(QStringLiteral("ui/display/hdrToneMap"), on);
        if (m_hdrToneMapMode) m_hdrToneMapMode->setEnabled(on);
        emit displayColorChanged();
    });
    connect(m_hdrToneMapMode, &QComboBox::currentIndexChanged, page, [this](int) {
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
            cfg->set(QStringLiteral("ui/display/hdrToneMapMode"),
                     m_hdrToneMapMode->currentData().toString());
        emit displayColorChanged();
    });

    const QScreen* scr = parentWidget() && parentWidget()->screen()
        ? parentWidget()->screen() : QGuiApplication::primaryScreen();
    const auto mon = janus::core::detectMonitorProfile(janus::uikit::DisplayScreenBridge::fromQScreen(scr));
    m_displayIccStatus = new QLabel(
        mon.fallback ? mon.fallbackReason
                     : (mon.customIcc ? qtTrId("当前屏幕：%1").arg(mon.description)
                                      : qtTrId("当前屏幕：sRGB（系统默认）")),
        page);
    m_displayIccStatus->setObjectName(QStringLiteral("displayIccStatusLabel"));
    m_displayIccStatus->setWordWrap(true);

    auto* displayGroup = new SettingsGroup(
        qtTrId("显示色彩与 HDR"), QStringLiteral("palette"), page);
    displayGroup->addRow(qtTrId("启用显示器 ICC 色彩管理"),
        qtTrId("按窗口所在显示器的系统 ICC 配置转换显示画面，不修改原图。"), m_displayIcc);
    displayGroup->addRow(qtTrId("HDR 内容受控色调映射到 SDR"),
        qtTrId("对 PQ、HLG 及浮点 EXR 图像执行平滑高光映射；普通 16 位图不视为 HDR。"),
        m_hdrToneMap);
    displayGroup->addRow(qtTrId("HDR 色调映射曲线"), {}, m_hdrToneMapMode);
    displayGroup->addWideRow(m_displayIccStatus);

    auto* lay = makePageLayout(page);
    addGroup(lay, themeGroup2);
    addGroup(lay, textGroup);
    addGroup(lay, uiGroup);
    addGroup(lay, canvasGroup);
    addGroup(lay, displayGroup);
    lay->addStretch(1);
    return wrapSettingsPage(page);
}

// 字号缩放提交:值较上次提交未变时不动作(原地点击释放/防抖与释放重叠防重)。
// 次序固定:先写 config 再发信号——MainWindow 收信号后驱动 ThemeService::apply
// 按 config 重生成缩放 QSS(a8f3a1f 单一真值源),写后发才能读到新值。
void SettingsDialog::commitFontScale() {
    const int v = m_fontScale->value();
    if (v == m_fontScaleCommitted) return;
    m_fontScaleCommitted = v;
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        cfg->set(QStringLiteral("ui/appearance/fontScale"), v);
    emit fontScalePercentChanged(v);
    flashSaved();   // 片6:提交点反馈(拖动预览不闪)
}

QWidget* SettingsDialog::buildPerformancePage() {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("perfPage"));
    const int fhP = page->fontMetrics().height();

    // 片7:内存策略 radio 竖排改设计 .sseg 四段,预设配额入行描述。
    m_memPresetSeg = new SegmentedControl(page);
    m_memPresetSeg->setObjectName(QStringLiteral("memPresetSeg"));
    m_memPresetSeg->setSegments({qtTrId("省内存"), qtTrId("平衡"),
                                 qtTrId("流畅"), qtTrId("自定义")});

    m_memBudget = new QSpinBox(page);
    m_memBudget->setObjectName(QStringLiteral("memBudget"));
    m_memBudget->setRange(64, 4096);
    m_memBudget->setSingleStep(64);
    m_memBudget->setSuffix(QStringLiteral(" MB"));
    m_memMaxMp = new QSpinBox(page);
    m_memMaxMp->setObjectName(QStringLiteral("memMaxMp"));
    m_memMaxMp->setRange(4, 256);
    m_memMaxMp->setSuffix(QStringLiteral(" MP"));

    // 片2:自定义配额簇(预设说明并入行描述,弃 #888 写死色)。
    // 复核修正(二轮中2):同行两个 spin 各给可区分的无障碍名。
    m_memBudget->setAccessibleName(qtTrId("缓存预算(MB)"));
    m_memMaxMp->setAccessibleName(qtTrId("单图上限(MP)"));
    auto* customCtrl = controlBox(page,
        {new QLabel(qtTrId("缓存"), page), m_memBudget,
         new QLabel(qtTrId("单图上限"), page), m_memMaxMp});

    // P25 预加载相邻(0=不预读;接内核 DocumentSession::prefetch 管线)。
    // 片7:设计 .sslider 滑杆+值标签。
    m_prefetch = new QSlider(Qt::Horizontal, page);
    m_prefetch->setObjectName(QStringLiteral("prefetchNeighbors"));
    m_prefetch->setRange(0, 8);
    m_prefetch->setMinimumWidth(qRound(fhP * 12.2));
    auto* prefetchVal = new QLabel(page);
    styleSliderValueLabel(prefetchVal);
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        QSignalBlocker b(m_prefetch);
        const int n = cfg
            ? qBound(0, cfg->get(QStringLiteral("ui/perf/prefetchNeighbors"), 1).toInt(), 8)
            : 1;
        m_prefetch->setValue(n);
        prefetchVal->setText(qtTrId("%1 张").arg(n));
    }
    connect(m_prefetch, &QSlider::valueChanged, page,
            [this, prefetchVal](int n) {
        prefetchVal->setText(qtTrId("%1 张").arg(n));
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
            cfg->set(QStringLiteral("ui/perf/prefetchNeighbors"), n);
        emit prefetchNeighborsChanged(n);
    });

    // 清除缓存:预算归零再恢复=清空帧缓存。
    auto* clearCache = new QPushButton(qtTrId("清除缓存"), page);
    clearCache->setObjectName(QStringLiteral("clearCacheBtn"));
    auto* clearNote = new QLabel(page);
    clearNote->setObjectName(QStringLiteral("clearCacheNote"));
    connect(clearCache, &QPushButton::clicked, page, [this, clearNote]() {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (!doc) return;
        const int mb = cfg ? cfg->get(QStringLiteral("memory/cacheBudgetMB"), 256).toInt() : 256;
        const int mp = cfg ? cfg->get(QStringLiteral("memory/maxFrameMP"), 32).toInt() : 32;
        doc->setCacheBudget(0, 0);   // 清空
        doc->setCacheBudget(qint64(mb) * 1048576,
                            qint64(mp) * janus::core::kFrameBudgetBytesPerMegapixel);
        clearNote->setText(qtTrId("已清除帧缓存"));
        refreshCacheUsage();   // 片9:用量条即时归零
    });

    // ---- A6 解码线程数(重启生效)。片7:设计 .sslider 滑杆+值标签 ----
    m_decodeThreads = new QSlider(Qt::Horizontal, page);
    m_decodeThreads->setObjectName(QStringLiteral("decodeThreads"));
    m_decodeThreads->setRange(1, 8);
    m_decodeThreads->setMinimumWidth(qRound(fhP * 12.2));
    auto* threadsVal = new QLabel(page);
    styleSliderValueLabel(threadsVal);
    {
        QSignalBlocker b(m_decodeThreads);
        auto* c = m_ctx ? m_ctx->config() : nullptr;
        const int v =
            c ? qBound(1, c->get(QStringLiteral("perf/decodeThreads"), 2).toInt(), 8) : 2;
        m_decodeThreads->setValue(v);
        threadsVal->setText(QString::number(v));
    }
    connect(m_decodeThreads, &QSlider::valueChanged, page, [this, threadsVal](int v) {
        threadsVal->setText(QString::number(v));
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("perf/decodeThreads"), v);
    });

    // ---- A6 RAW 打开方式(重启生效;看图路径默认嵌入预览秒开) ----
    // 片3b:分段控件(0=嵌入预览 1=完整解码)。
    m_rawSeg = new SegmentedControl(page);
    m_rawSeg->setObjectName(QStringLiteral("rawDecodeSeg"));
    m_rawSeg->setSegments({qtTrId("嵌入预览"), qtTrId("完整解码")});
    {
        QSignalBlocker b(m_rawSeg);
        auto* c = m_ctx ? m_ctx->config() : nullptr;
        const bool full = c
            && c->get(QStringLiteral("perf/rawFullDecode"), false).toBool();
        m_rawSeg->setCurrentIndex(full ? 1 : 0);
    }
    connect(m_rawSeg, &SegmentedControl::currentIndexChanged, page, [this](int i) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("perf/rawFullDecode"), i == 1);
    });

    // ---- 片2:行式分组(设计 性能与缓存 页) ----
    auto* decodeGroup = new SettingsGroup(
        qtTrId("解码与加载"), QStringLiteral("histogram"), page);
    decodeGroup->addRow(qtTrId("解码线程数"),
        qtTrId("并行解码线程数;重启生效。"),
        controlBox(page, {m_decodeThreads, threadsVal}));
    decodeGroup->addRow(qtTrId("预加载相邻图片"),
        qtTrId("提前在后台解码前后各 N 张,翻页更顺滑。"),
        controlBox(page, {m_prefetch, prefetchVal}));
    auto* renderGroup = new SettingsGroup(qtTrId("渲染"), {}, page);
    // Canvas selection is applied at startup; unsupported images keep raster rendering.
    m_gpuCanvas = new JanusSwitch(page);
    m_gpuCanvas->setObjectName(QStringLiteral("gpuCanvas"));
    m_gpuColorPipeline = new JanusSwitch(page);
    m_gpuColorPipeline->setObjectName(QStringLiteral("gpuColorPipeline"));
    {
        auto* c = m_ctx ? m_ctx->config() : nullptr;
        QSignalBlocker b1(m_gpuCanvas);
        QSignalBlocker b2(m_gpuColorPipeline);
        m_gpuCanvas->setChecked(
            c && c->get(QStringLiteral("perf/gpuCanvas"), false).toBool());
        m_gpuColorPipeline->setChecked(
            c && c->get(QStringLiteral("perf/gpuColorPipeline"), false).toBool());
    }
    m_gpuInitial = m_gpuCanvas->isChecked();
    m_gpuColorInitial = m_gpuColorPipeline->isChecked();
    auto syncGpuRestartVisibility = [this]() {
        if (!m_gpuRestartRow) return;
        const bool changed = (m_gpuCanvas && m_gpuCanvas->isChecked() != m_gpuInitial)
            || (m_gpuColorPipeline && m_gpuColorPipeline->isChecked() != m_gpuColorInitial);
        m_gpuRestartRow->setVisible(changed);
    };
    connect(m_gpuCanvas, &QCheckBox::toggled, page, [this, syncGpuRestartVisibility](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("perf/gpuCanvas"), on);
#if defined(JANUS_ENABLE_QRHI_WIDGET)
        if (m_gpuColorPipeline)
            m_gpuColorPipeline->setEnabled(on && m_gpuCanvas->isEnabled());
#endif
        syncGpuRestartVisibility();
    });
    connect(m_gpuColorPipeline, &QCheckBox::toggled, page, [this, syncGpuRestartVisibility](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("perf/gpuColorPipeline"), on);
        syncGpuRestartVisibility();
    });
    {
        const bool isUma = GpuProbe::isUnifiedMemoryArchitecture();
        janus::base::perfCounter("gpu.unified_memory", isUma ? 1 : 0);
        QString gpuDesc;
        bool gpuSupported = false;
        if (GpuProbe::usesDirect3D11Platform()) {
            gpuSupported = QGuiApplication::platformName() == QLatin1String("windows") && GpuProbe::d3d11Supported();
            m_gpuCanvas->setEnabled(gpuSupported);
            gpuDesc = gpuSupported
                ? qtTrId("使用 Direct3D 11 绘制静态图片和分层大图；其他图片自动使用软件渲染。开启后重启软件生效。")
                : qtTrId("当前平台无法使用 Direct3D 11 画布，静态图片和分层大图将使用软件渲染。");
        } else {
            const auto rhiBackend = GpuProbe::preferredRhiBackend();
            gpuSupported = (rhiBackend != GpuProbe::RhiBackend::Null) || GpuProbe::supported();
            QString renderer = (rhiBackend != GpuProbe::RhiBackend::Null)
                ? (!GpuProbe::rhiAdapterName().isEmpty() ? GpuProbe::rhiAdapterName() : GpuProbe::rhiBackendDisplayName(rhiBackend))
                : GpuProbe::rendererName();
            if (isUma && !renderer.isEmpty() && !renderer.contains(QLatin1String("UMA")))
                renderer += QStringLiteral(" (UMA)");
            m_gpuCanvas->setEnabled(gpuSupported);
            if (gpuSupported)
                gpuDesc = qtTrId("使用显卡合成画布;开启后重启软件生效。"
                                         "检测到:%1。").arg(renderer);
            else if (GpuProbe::softwareRenderer())
                gpuDesc = qtTrId("仅检测到软件渲染器(%1),"
                                         "不支持 GPU 加速,将使用软件渲染。").arg(renderer);
            else if (!renderer.isEmpty())
                gpuDesc = qtTrId("检测到 %1,但 OpenGL 能力不足(需 ≥ 2),"
                                         "不支持 GPU 加速,将使用软件渲染。").arg(renderer);
            else
                gpuDesc = qtTrId("当前环境未能创建硬件 OpenGL 上下文,"
                                         "不支持 GPU 加速,将使用软件渲染。");
        }
        renderGroup->addRow(qtTrId("GPU 加速渲染"), gpuDesc, m_gpuCanvas);
#if defined(JANUS_ENABLE_QRHI_WIDGET)
        const bool rhiColorSupported = gpuSupported;
#else
        const bool rhiColorSupported = false;
#endif
        m_gpuColorPipeline->setEnabled(rhiColorSupported && m_gpuCanvas->isChecked());
        renderGroup->addRow(
            qtTrId("GPU 16-bit 色彩与 3D-LUT 管线"),
            qtTrId("在显卡着色器中直接执行 16-bit RGBA16F 源纹理、显示器 ICC 与 HDR 33³ 3D-LUT 色彩映射，跳过整图 CPU 预转换；需开启 GPU 加速渲染并重启生效。"),
            m_gpuColorPipeline);
        // B10-07:附注右侧就是下一步——立即重启(未保存的编辑会先提示),或稍后(收起附注)。
        m_gpuRestartRow = new QWidget(page);
        m_gpuRestartRow->setObjectName(QStringLiteral("gpuRestartRow"));
        auto* rl = new QHBoxLayout(m_gpuRestartRow);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->setSpacing(qRound(page->fontMetrics().height() * 0.6));
        auto* note = new QLabel(qtTrId("重启 JanusPic 后生效。"), m_gpuRestartRow);
        note->setObjectName(QStringLiteral("gpuRestartNote"));
        note->setWordWrap(true);
        note->setProperty("janusRole", QStringLiteral("noteAccent"));
        note->setProperty("janusTone", QStringLiteral("warning"));
        rl->addWidget(note, 1);
        auto* now = new QToolButton(m_gpuRestartRow);
        now->setObjectName(QStringLiteral("gpuRestartNow"));
        now->setText(qtTrId("立即重启"));
        now->setToolTip(qtTrId("当前图片的未保存编辑会先提示你保存。"));
        auto* later = new QToolButton(m_gpuRestartRow);
        later->setObjectName(QStringLiteral("gpuRestartLater"));
        later->setText(qtTrId("稍后"));
        for (QToolButton* b : {now, later}) {
            b->setProperty("janusNoteAction", true);
            b->setCursor(Qt::PointingHandCursor);
            rl->addWidget(b);
        }
        connect(now, &QToolButton::clicked, this, &SettingsDialog::restartRequested);
        connect(later, &QToolButton::clicked, m_gpuRestartRow, &QWidget::hide);
        m_gpuRestartRow->hide();
        renderGroup->addWideRow(m_gpuRestartRow);
    }
    decodeGroup->addRow(qtTrId("RAW 解码方式"),
        qtTrId("「嵌入预览」秒开;「完整解码」全像素但更慢,重启生效。"),
        m_rawSeg);

    auto* memGroupBox = new SettingsGroup(
        qtTrId("内存与缓存"), QStringLiteral("thumbnails"), page);
    // 片9 缓存用量条(设计 .usage,真数据):帧缓存经会话查询,缩略图内存
    // 由 MainWindow 注入 provider;对话框存续期 1s 轮询(两次取锁读数,
    // 开销可忽略),清缓存/改预算即时刷新。
    m_usageBar = new CacheUsageBar(page);
    m_usageBar->setObjectName(QStringLiteral("cacheUsageBar"));
    m_usageBar->setAccessibleName(qtTrId("缓存用量"));
    auto* usageHost = new QWidget(page);
    {
        auto* ul = new QVBoxLayout(usageHost);
        ul->setContentsMargins(0, 0, 0, 0);
        ul->setSpacing(qRound(fhP * 0.4));
        auto* ut = new QLabel(qtTrId("缓存用量"), usageHost);
        ut->setProperty("janusRole", QStringLiteral("rowTitle"));
        ul->addWidget(ut);
        ul->addWidget(m_usageBar);
    }
    memGroupBox->addWideRow(usageHost);
    auto* usageTimer = new QTimer(page);
    usageTimer->setInterval(1000);
    connect(usageTimer, &QTimer::timeout, this,
            [this] { refreshCacheUsage(); });
    usageTimer->start();
    refreshCacheUsage();
    memGroupBox->addRow(qtTrId("内存策略"),
        qtTrId("省内存 128MB/16MP;平衡 256MB/32MP;流畅 512MB/64MP;"
                       "自定义启用下方配额。"), m_memPresetSeg);
    memGroupBox->addRow(qtTrId("自定义配额"),
        qtTrId("超过「单图上限」的图不进缓存,改走异步加载"
                       "(不卡,但翻页有短暂加载)。"), customCtrl);
    memGroupBox->addRow(qtTrId("清除缓存"),
        qtTrId("清空已解码帧缓存,下次浏览时重新生成。"),
        controlBox(page, {clearNote, clearCache}));

    auto* lay = makePageLayout(page);
    addGroup(lay, memGroupBox);
    addGroup(lay, buildEditRecordGroup(page));
    addGroup(lay, decodeGroup);
    addGroup(lay, renderGroup);
    lay->addStretch(1);

    // 即时落库 + 调整文档缓存预算
    auto applyMemory = [this](const QString& preset, int mb, int mp) {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        if (!cfg) return;
        cfg->set(QStringLiteral("memory/preset"), preset);
        cfg->set(QStringLiteral("memory/cacheBudgetMB"), mb);
        cfg->set(QStringLiteral("memory/maxFrameMP"), mp);
        if (m_ctx->document())
            m_ctx->document()->setCacheBudget(
                qint64(mb) * 1048576, qint64(mp) * janus::core::kFrameBudgetBytesPerMegapixel);
        refreshCacheUsage();   // 片9:预算变更即时反映到用量条
    };

    // 片7:分段索引 ↔ 预设名(0=省内存 1=平衡 2=流畅 3=自定义)。
    const auto presetForIndex = [](int i) -> QString {
        switch (i) {
            case 0:  return QStringLiteral("low");
            case 2:  return QStringLiteral("performance");
            case 3:  return QStringLiteral("custom");
            default: return QStringLiteral("balanced");
        }
    };

    // 预设切换:非自定义时回填并禁用 spins 并 applyMemory(预设值);自定义时启用 spins。
    connect(m_memPresetSeg, &SegmentedControl::currentIndexChanged, page,
            [this, applyMemory, presetForIndex](int i) {
        const bool isCustom = (i == 3);
        m_memBudget->setEnabled(isCustom);
        m_memMaxMp->setEnabled(isCustom);
        if (isCustom) {
            applyMemory(QStringLiteral("custom"), m_memBudget->value(), m_memMaxMp->value());
        } else {
            const QString p = presetForIndex(i);
            const PresetVals v = valuesFor(p);
            { QSignalBlocker b1(m_memBudget); QSignalBlocker b2(m_memMaxMp);
              m_memBudget->setValue(v.mb); m_memMaxMp->setValue(v.mp); }
            applyMemory(p, v.mb, v.mp);
        }
    });

    // 自定义模式下 spins 变化即落库(由预设回填触发的变化已被 QSignalBlocker 屏蔽)。
    auto onSpinChanged = [this, applyMemory](int) {
        if (m_memPresetSeg->currentIndex() == 3)
            applyMemory(QStringLiteral("custom"), m_memBudget->value(), m_memMaxMp->value());
    };
    connect(m_memBudget, qOverload<int>(&QSpinBox::valueChanged), page, onSpinChanged);
    connect(m_memMaxMp,  qOverload<int>(&QSpinBox::valueChanged), page, onSpinChanged);

    // 初值:读 config(默认 balanced),全程 QSignalBlocker 防止初始化触发 apply。
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const QString initPreset = cfg
        ? cfg->get(QStringLiteral("memory/preset"), QStringLiteral("balanced")).toString()
        : QStringLiteral("balanced");
    {
        QSignalBlocker bs(m_memPresetSeg);
        QSignalBlocker bb(m_memBudget);
        QSignalBlocker bm(m_memMaxMp);
        int idx = 1;
        if (initPreset == QLatin1String("low"))              idx = 0;
        else if (initPreset == QLatin1String("performance")) idx = 2;
        else if (initPreset == QLatin1String("custom"))      idx = 3;
        m_memPresetSeg->setCurrentIndex(idx);

        const bool isCustom = (idx == 3);
        m_memBudget->setEnabled(isCustom);
        m_memMaxMp->setEnabled(isCustom);
        if (isCustom) {
            m_memBudget->setValue(cfg ? cfg->get(QStringLiteral("memory/cacheBudgetMB"), 256).toInt() : 256);
            m_memMaxMp->setValue(cfg ? cfg->get(QStringLiteral("memory/maxFrameMP"), 32).toInt() : 32);
        } else {
            const PresetVals v = valuesFor(initPreset);
            m_memBudget->setValue(v.mb);
            m_memMaxMp->setValue(v.mp);
        }
    }
    return wrapSettingsPage(page);
}
// B7-T4 编辑记录:打开时自动套用、占用上限、清除全部。
SettingsGroup* SettingsDialog::buildEditRecordGroup(QWidget* page) {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    auto* group = new SettingsGroup(qtTrId("编辑记录"), QStringLiteral("undo"), page);
    group->setObjectName(QStringLiteral("settingsEditRecordGroup"));

    auto* autoRestore = new JanusSwitch(page);
    autoRestore->setObjectName(QStringLiteral("editRecordAutoRestore"));
    autoRestore->setAccessibleName(qtTrId("打开时套用上次的编辑"));
    autoRestore->setChecked(!cfg || cfg->get(QStringLiteral("edit/autoRestore"), true).toBool());
    connect(autoRestore, &QCheckBox::toggled, page, [this, autoRestore](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr) c->set(QStringLiteral("edit/autoRestore"), on);
        flashSaved(autoRestore);
    });
    group->addRow(qtTrId("打开时套用上次的编辑"), qtTrId("关掉后,打开有记录的图先显示原图,点提示里的「恢复」再套用。"),
                  autoRestore);

    auto* cap = new QComboBox(page);
    cap->setObjectName(QStringLiteral("editRecordCap"));
    cap->setAccessibleName(qtTrId("编辑记录占用上限"));
    for (int gb : {1, 2, 5, 10}) cap->addItem(QStringLiteral("%1 GB").arg(gb), gb * 1024);
    const int capMb = cfg ? cfg->get(QStringLiteral("edit/recordCapMB"), 2048).toInt() : 2048;
    cap->setCurrentIndex(qMax(0, cap->findData(capMb)));
    connect(cap, &QComboBox::currentIndexChanged, page, [this, cap](int) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr) c->set(QStringLiteral("edit/recordCapMB"), cap->currentData());
        flashSaved(cap);
    });
    const QString root = janus::core::EditRecordStore::resolveRoot(
        cfg ? cfg->get(QStringLiteral("edit/recordDir"), QString()).toString() : QString());
    auto* used = new QLabel(page);
    used->setObjectName(QStringLiteral("editRecordUsed"));
    used->setProperty("janusRole", QStringLiteral("rowDesc"));
    const auto refreshUsed = [used, root] {
        const qint64 bytes = root.isEmpty() ? 0 : janus::core::EditRecordStore(root).totalBytes();
        used->setText(qtTrId("已用 %1").arg(QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat)));
    };
    refreshUsed();
    group->addRow(qtTrId("占用上限"), qtTrId("超过上限时,先清理最久没打开的图的记录。"),
                  controlBox(page, {used, cap}));

    auto* clear = new QPushButton(qtTrId("清除所有编辑记录…"), page);
    clear->setObjectName(QStringLiteral("editRecordClear"));
    clear->setAutoDefault(false);
    clear->setEnabled(!root.isEmpty());
    connect(clear, &QPushButton::clicked, page, [this, root, refreshUsed] {
        if (QMessageBox::question(this, qtTrId("清除所有编辑记录"),
                                  qtTrId("所有图片的编辑记录都会删除，之后不能再回头调整这些编辑。原图不受影响。"),
                                  QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Ok)
            return;
        janus::core::EditRecordStore(root).clearAll();
        refreshUsed();
    });
    group->addRow(qtTrId("清除记录"), QString(), clear);
    return group;
}

QWidget* SettingsDialog::buildGeneralPage() {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("generalPage"));
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;

    // 安全另存策略:清除隐私信息 / 保留拍摄参数(仅 JPG)。即时落库 ui/safeSaveStrategy。
    // 片3b:radio 对换分段控件(0=清除隐私信息 1=保留拍摄参数)。
    m_safeSeg = new SegmentedControl(page);
    m_safeSeg->setObjectName(QStringLiteral("safeSaveSeg"));
    m_safeSeg->setSegments({qtTrId("清除隐私信息"),
                            qtTrId("保留拍摄参数")});
    {   // 初值:屏蔽信号,避免打开对话框就回写 config。
        QSignalBlocker b(m_safeSeg);
        const QString s = cfg
            ? cfg->get(QStringLiteral("ui/safeSaveStrategy"), QStringLiteral("all")).toString()
            : QStringLiteral("all");
        m_safeSeg->setCurrentIndex(s == QLatin1String("keepShooting") ? 1 : 0);
    }
    connect(m_safeSeg, &SegmentedControl::currentIndexChanged, page, [this](int i) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/safeSaveStrategy"),
                   i == 1 ? QStringLiteral("keepShooting") : QStringLiteral("all"));
    });
    // libexif 门禁:无 libexif 构建无法回填拍摄参数,禁段并回落全擦(对齐 MainWindow;
    // 回落经在场连接落库,与旧 radio 语义一致)。
    if (!janus::core::SafeSaver::keepShootingSupported()) {
        m_safeSeg->setSegmentEnabled(1, false);
        m_safeSeg->setCurrentIndex(0);
    }

    // ---- A5 文件操作:删除策略 + 覆盖前确认 ----
    // 片3b:分段控件(0=移到回收站 1=永久删除)。
    m_deleteSeg = new SegmentedControl(page);
    m_deleteSeg->setObjectName(QStringLiteral("deleteModeSeg"));
    m_deleteSeg->setSegments({qtTrId("移到回收站"),
                              qtTrId("永久删除")});
    {
        QSignalBlocker b(m_deleteSeg);
        const bool permanent = cfg
            && cfg->get(QStringLiteral("ui/general/deleteMode"),
                        QStringLiteral("trash")).toString()
                   == QLatin1String("permanent");
        m_deleteSeg->setCurrentIndex(permanent ? 1 : 0);
    }
    connect(m_deleteSeg, &SegmentedControl::currentIndexChanged, page, [this](int i) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/general/deleteMode"),
                   i == 1 ? QStringLiteral("permanent") : QStringLiteral("trash"));
    });

    m_confirmOverwrite = new JanusSwitch(page);
    m_confirmOverwrite->setObjectName(QStringLiteral("confirmOverwrite"));
    {
        QSignalBlocker b(m_confirmOverwrite);
        m_confirmOverwrite->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/general/confirmOverwrite"), true).toBool());
    }
    connect(m_confirmOverwrite, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/general/confirmOverwrite"), on);
    });
    // B2-11:移到回收站前确认(删除确认框里勾「不再询问」会关掉它,这里可再打开;
    // 永久删除一律确认,不受此开关影响)。
    m_confirmTrash = new JanusSwitch(page);
    m_confirmTrash->setObjectName(QStringLiteral("confirmTrash"));
    {
        QSignalBlocker b(m_confirmTrash);
        m_confirmTrash->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/general/confirmTrash"), true).toBool());
    }
    connect(m_confirmTrash, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/general/confirmTrash"), on);
    });

    // ---- A2 界面语言:启动前装载翻译，切换后重启生效 ----
    m_language = new QComboBox(page);
    m_language->setObjectName(QStringLiteral("interfaceLanguage"));
    m_language->addItem(qtTrId("跟随系统"), QStringLiteral("system"));
    m_language->addItem(qtTrId("简体中文"), QStringLiteral("zh_CN"));
    m_language->addItem(QStringLiteral("English"), QStringLiteral("en_US"));
    {
        QSignalBlocker blocker(m_language);
        const QString selected = cfg
            ? cfg->get(QStringLiteral("ui/general/language"),
                       QStringLiteral("system")).toString()
            : QStringLiteral("system");
        const int index = m_language->findData(selected);
        m_language->setCurrentIndex(index < 0 ? 0 : index);
    }
    connect(m_language, &QComboBox::currentIndexChanged, page, [this](int) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/general/language"),
                   m_language->currentData().toString());
    });

    // ---- A4 / B10-02 检查更新:端点可经 update/endpoint 覆写(默认官方清单)。结果都在
    //      行内(状态字 / 进度条 / 发现新版本卡 / 失败附注),不弹框,网络故障不阻塞。----
    m_checkUpdateBtn = new QPushButton(qtTrId("检查更新…"), page);
    m_checkUpdateBtn->setObjectName(QStringLiteral("checkUpdate"));
    m_checkUpdateBtn->setAutoDefault(false);
    connect(m_checkUpdateBtn, &QPushButton::clicked, this, [this] { startUpdateCheck(); });
    m_updateNote = new QLabel(page);
    m_updateNote->setObjectName(QStringLiteral("updateNote"));
    m_updateNote->setProperty("janusRole", QStringLiteral("updateStatus"));
    m_updateNote->hide();
    m_updateCancel = new QPushButton(qtTrId("取消"), page);
    m_updateCancel->setObjectName(QStringLiteral("updateCancel"));
    m_updateCancel->setAutoDefault(false);
    m_updateCancel->hide();
    connect(m_updateCancel, &QPushButton::clicked, this, [this] {
        m_updateCancelled = true;
        if (m_updateInstaller) m_updateInstaller->cancel();
    });
    m_updateCopy = new QPushButton(qtTrId("复制详情"), page);
    m_updateCopy->setObjectName(QStringLiteral("updateCopy"));
    m_updateCopy->setAutoDefault(false);
    m_updateCopy->hide();
    connect(m_updateCopy, &QPushButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(m_updateError);
    });
    m_updateRetry = new QPushButton(qtTrId("重试"), page);
    m_updateRetry->setObjectName(QStringLiteral("updateRetry"));
    m_updateRetry->setAutoDefault(false);
    m_updateRetry->hide();
    connect(m_updateRetry, &QPushButton::clicked, this, [this] {
        if (m_updateRetryDownload && m_pendingRelease) startUpdateDownload();
        else startUpdateCheck();
    });
    m_updateProgress = new QProgressBar(page);
    m_updateProgress->setObjectName(QStringLiteral("updateProgress"));
    m_updateProgress->setRange(0, 100);
    m_updateProgress->setTextVisible(false);
    m_updateProgress->setFixedHeight(qMax(4, qRound(page->fontMetrics().height() * 0.34)));
    m_updateProgress->setAccessibleName(qtTrId("下载进度"));
    m_updateProgress->hide();
    m_updateDesc = new QLabel(page);
    m_updateDesc->setObjectName(QStringLiteral("updateDesc"));
    m_updateDesc->setProperty("janusRole", QStringLiteral("rowDesc"));

    // 发现新版本卡:徽标 + 版本 + 一句说明 + 稍后 / 下载并安装(安装器不可用时是「前往下载页」)。
    // 外层透明壳管显隐与上方留白,里层是带边的卡(藏起来时不留空隙)。
    m_updateCard = new QWidget(page);
    m_updateCard->setObjectName(QStringLiteral("updateFoundCard"));
    {
        const int fhU = page->fontMetrics().height();
        auto* shell = new QVBoxLayout(m_updateCard);
        shell->setContentsMargins(0, qRound(fhU * 0.8), 0, 0);
        auto* card = new QFrame(m_updateCard);
        card->setProperty("janusUpdateCard", true);
        shell->addWidget(card);
        auto* cl = new QHBoxLayout(card);
        cl->setContentsMargins(qRound(fhU * 0.9), qRound(fhU * 0.78), qRound(fhU * 0.9), qRound(fhU * 0.78));
        cl->setSpacing(qRound(fhU * 0.78));
        auto* badge = new QLabel(card);
        badge->setObjectName(QStringLiteral("updateBadge"));
        const auto bar = janus::uikit::metalBarPalette(
            janus::uikit::MetalBar::Title, janus::plugin::themeMode());
        badge->setPixmap(BrandBadge::composeBadge(
            qRound(fhU * 2.2), devicePixelRatioF(), bar.badge, bar.badgeRing));
        cl->addWidget(badge, 0, Qt::AlignTop);
        auto* texts = new QVBoxLayout;
        texts->setSpacing(qRound(fhU * 0.15));
        m_updateCardTitle = new QLabel(card);
        m_updateCardTitle->setProperty("janusRole", QStringLiteral("updateCardTitle"));
        m_updateCardBody = new QLabel(card);
        m_updateCardBody->setWordWrap(true);
        m_updateCardBody->setProperty("janusRole", QStringLiteral("rowDesc"));
        texts->addWidget(m_updateCardTitle);
        texts->addWidget(m_updateCardBody);
        m_updateNotes = new QPushButton(qtTrId("查看更新说明"), card);
        m_updateNotes->setObjectName(QStringLiteral("updateNotes"));
        m_updateNotes->setProperty("janusToolFlat", QStringLiteral("accent"));
        m_updateNotes->setAutoDefault(false);
        connect(m_updateNotes, &QPushButton::clicked, this, [this] {
            if (m_pendingRelease && !m_pendingRelease->releaseNotesUrl.isEmpty())
                QDesktopServices::openUrl(m_pendingRelease->releaseNotesUrl);
        });
        texts->addWidget(m_updateNotes, 0, Qt::AlignLeft);
        cl->addLayout(texts, 1);
        auto* later = new QPushButton(qtTrId("稍后"), card);
        later->setObjectName(QStringLiteral("updateLater"));
        later->setAutoDefault(false);
        connect(later, &QPushButton::clicked, this, [this] {
            m_updateCard->hide();
            m_updateCard->setProperty("janusWanted", false);
        });
        m_updateInstall = new QPushButton(card);
        m_updateInstall->setObjectName(QStringLiteral("updateInstall"));
        m_updateInstall->setProperty("janusPrimary", true);
        m_updateInstall->setAutoDefault(false);
        connect(m_updateInstall, &QPushButton::clicked, this, [this] {
            if (!m_pendingRelease) return;
            if (UpdateInstaller::hasUsableSeamlessArtifact(
                    *m_pendingRelease, QCoreApplication::applicationDirPath())) {
                startUpdateDownload();
            } else {
                if (!m_pendingRelease->releaseNotesUrl.isEmpty())
                    QDesktopServices::openUrl(m_pendingRelease->releaseNotesUrl);
                m_updateCard->hide();
                m_updateCard->setProperty("janusWanted", false);
            }
        });
        cl->addWidget(later, 0, Qt::AlignVCenter);
        cl->addWidget(m_updateInstall, 0, Qt::AlignVCenter);
    }
    m_updateCard->hide();
    refreshUpdateDesc();

    // 片3:启动时自动检查(生产入口首次启动预置开启;单独构造设置测试保持无副作用)。
    m_checkOnLaunch = new JanusSwitch(page);
    m_checkOnLaunch->setObjectName(QStringLiteral("checkUpdateOnLaunch"));
    {
        QSignalBlocker b(m_checkOnLaunch);
        m_checkOnLaunch->setChecked(
            cfg && cfg->get(QStringLiteral("update/checkOnLaunch"), false).toBool());
    }
    connect(m_checkOnLaunch, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("update/checkOnLaunch"), on);
    });

    m_silentAutoStage = new JanusSwitch(page);
    m_silentAutoStage->setObjectName(QStringLiteral("silentAutoUpdate"));
    {
        QSignalBlocker b(m_silentAutoStage);
        m_silentAutoStage->setChecked(
            !cfg || cfg->get(QStringLiteral("update/silentAutoStage"), true).toBool());
    }
    connect(m_silentAutoStage, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("update/silentAutoStage"), on);
    });

    // ---- P25 启动 → S-SETTINGS 片2:三选下拉(设计 常规·启动时) ----
    // 三通路底层均已在:恢复=restoreLastDocument / 空白=StateView 欢迎屏 /
    // 文件夹=navigator setCurrent 异步 seed(与「打开文件夹」菜单同链)。
    m_startupMode = new QComboBox(page);
    m_startupMode->setObjectName(QStringLiteral("startupMode"));
    m_startupMode->addItem(qtTrId("恢复上次的图片"),
                           QStringLiteral("restore"));
    m_startupMode->addItem(qtTrId("显示空白起始页"),
                           QStringLiteral("blank"));
    m_startupMode->addItem(qtTrId("打开指定文件夹"),
                           QStringLiteral("folder"));
    m_startupFolder = new QLineEdit(page);
    m_startupFolder->setObjectName(QStringLiteral("startupFolder"));
    m_startupFolder->setReadOnly(true);   // 路径经「浏览…」选取,手输易错
    m_startupFolder->setPlaceholderText(qtTrId("未选择文件夹"));
    m_startupFolderBrowse = new QPushButton(qtTrId("浏览…"), page);
    m_startupFolderBrowse->setObjectName(QStringLiteral("startupFolderBrowse"));
    m_startupFolderBrowse->setAutoDefault(false);
    {
        QSignalBlocker b(m_startupMode);
        // 旧档迁移:startupMode 缺省时按原 restoreSession 布尔折算
        // (true→restore / false→blank),不惊动既有用户行为。
        const bool legacyRestore = !cfg
            || cfg->get(QStringLiteral("ui/general/restoreSession"), true).toBool();
        const QString mode = cfg
            ? cfg->get(QStringLiteral("ui/general/startupMode"),
                       legacyRestore ? QStringLiteral("restore")
                                     : QStringLiteral("blank")).toString()
            : QStringLiteral("restore");
        const int idx = m_startupMode->findData(mode);
        m_startupMode->setCurrentIndex(idx < 0 ? 0 : idx);
        m_startupFolder->setText(cfg
            ? cfg->get(QStringLiteral("ui/general/startupFolder")).toString()
            : QString());
    }
    const auto syncStartupFolderRow = [this]() {
        const bool folder = m_startupMode->currentData().toString()
                            == QLatin1String("folder");
        m_startupFolder->setEnabled(folder);
        m_startupFolderBrowse->setEnabled(folder);
    };
    syncStartupFolderRow();
    connect(m_startupMode, &QComboBox::currentIndexChanged, page,
            [this, syncStartupFolderRow](int) {
        const QString mode = m_startupMode->currentData().toString();
        if (auto* c = m_ctx ? m_ctx->config() : nullptr) {
            c->set(QStringLiteral("ui/general/startupMode"), mode);
            // 旧键同步写(mode==restore):启动分支/回滚版本仍按旧键行为。
            c->set(QStringLiteral("ui/general/restoreSession"),
                   mode == QLatin1String("restore"));
        }
        syncStartupFolderRow();
    });
    connect(m_startupFolderBrowse, &QPushButton::clicked, page, [this]() {
        const QString dir = QFileDialog::getExistingDirectory(
            this, qtTrId("选择启动文件夹"), m_startupFolder->text());
        if (dir.isEmpty()) return;
        m_startupFolder->setText(dir);
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/general/startupFolder"), dir);
    });

    // A3 单实例:重复启动把文件转投已开实例。main() 启动时读键,重启生效。
    m_singleInstance = new JanusSwitch(page);
    m_singleInstance->setObjectName(QStringLiteral("singleInstance"));
    {
        QSignalBlocker b(m_singleInstance);
        m_singleInstance->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/general/singleInstance"), true).toBool());
    }
    connect(m_singleInstance, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/general/singleInstance"), on);
    });

    // ---- P25 浏览:滚轮行为 / 循环浏览 / 幻灯片间隔 ----
    // 片3b:分段控件(0=切换图片 1=缩放;出厂默认滚轮=缩放)。
    m_wheelSeg = new SegmentedControl(page);
    m_wheelSeg->setObjectName(QStringLiteral("wheelBehaviorSeg"));
    m_wheelSeg->setSegments({qtTrId("切换图片"), qtTrId("缩放")});
    {
        QSignalBlocker b(m_wheelSeg);
        // 出厂默认滚轮=缩放(false);无 config(测试等)同取默认。
        const bool nav = cfg
            && cfg->get(QStringLiteral("ui/general/wheelNavigates"), false).toBool();
        m_wheelSeg->setCurrentIndex(nav ? 0 : 1);
    }
    connect(m_wheelSeg, &SegmentedControl::currentIndexChanged, page, [this](int i) {
        const bool nav = (i == 0);
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/general/wheelNavigates"), nav);
        emit wheelNavigatesChanged(nav);
    });

    m_wrapAround = new JanusSwitch(page);
    m_wrapAround->setObjectName(QStringLiteral("wrapAround"));
    {
        QSignalBlocker b(m_wrapAround);
        m_wrapAround->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/general/wrapAround"), true).toBool());
    }
    connect(m_wrapAround, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/general/wrapAround"), on);
        emit wrapAroundChanged(on);
    });

    // ---- P13 视图锁定:切图保持缩放/平移(看图器惯例,默认开启) ----
    m_lockZoom = new JanusSwitch(page);
    m_lockZoom->setObjectName(QStringLiteral("lockZoom"));
    {
        QSignalBlocker b(m_lockZoom);
        m_lockZoom->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/viewer/lockZoom"), true).toBool());
    }
    connect(m_lockZoom, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/viewer/lockZoom"), on);
        if (m_lockPan) m_lockPan->setEnabled(on);   // 不锁缩放时平移保持无意义
        emit lockZoomChanged(on);
    });

    m_lockPan = new JanusSwitch(page);
    m_lockPan->setObjectName(QStringLiteral("lockPan"));
    {
        QSignalBlocker b(m_lockPan);
        m_lockPan->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/viewer/lockPan"), true).toBool());
    }
    m_lockPan->setEnabled(m_lockZoom->isChecked());
    connect(m_lockPan, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/viewer/lockPan"), on);
        emit lockPanChanged(on);
    });

    // P13c:小图放大适应窗口(IrfanView 式"所有图适配";默认关=小图 1:1)。
    m_upscaleSmall = new JanusSwitch(page);
    m_upscaleSmall->setObjectName(QStringLiteral("upscaleSmall"));
    {
        QSignalBlocker b(m_upscaleSmall);
        m_upscaleSmall->setChecked(
            cfg && cfg->get(QStringLiteral("ui/viewer/upscaleSmall"), false).toBool());
    }
    connect(m_upscaleSmall, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/viewer/upscaleSmall"), on);
        emit upscaleSmallChanged(on);
    });

    // P13d:每图视图状态记忆(会话内回看还原,优先于锁定;默认开)。
    m_perImageView = new JanusSwitch(page);
    m_perImageView->setObjectName(QStringLiteral("perImageView"));
    {
        QSignalBlocker b(m_perImageView);
        m_perImageView->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/viewer/perImageView"), true).toBool());
    }
    connect(m_perImageView, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/viewer/perImageView"), on);
        emit perImageViewChanged(on);
    });

    // 片7:设计 .sslider 滑杆(1–30 秒)+值标签。
    m_slideInterval = new QSlider(Qt::Horizontal, page);
    m_slideInterval->setObjectName(QStringLiteral("slideIntervalSec"));
    m_slideInterval->setRange(1, 30);
    m_slideInterval->setMinimumWidth(qRound(page->fontMetrics().height() * 12.2));
    auto* slideVal = new QLabel(page);
    styleSliderValueLabel(slideVal);
    {
        QSignalBlocker b(m_slideInterval);
        const int v = cfg
            ? qBound(1, cfg->get(QStringLiteral("ui/slideshow/intervalSec"), 5).toInt(), 30)
            : 5;
        m_slideInterval->setValue(v);
        slideVal->setText(qtTrId("%1 秒").arg(v));
    }
    connect(m_slideInterval, &QSlider::valueChanged, page, [this, slideVal](int v) {
        slideVal->setText(qtTrId("%1 秒").arg(v));
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/slideshow/intervalSec"), v);
    });

    // ---- B10-02 使用模式:模式只决定入口排序与工具栏,不限制功能 ----
    m_usageMode = new QComboBox(page);
    m_usageMode->setObjectName(QStringLiteral("usageModeCombo"));
    for (const auto& info : usageModes())
        m_usageMode->addItem(qtTrId(info.title), QLatin1String(info.configId));
    const auto customModes = cfg
        ? CustomUsageModeStore::fromVariant(cfg->get(QStringLiteral("ui/customUsageModes")))
        : QList<CustomUsageMode>{};
    for (const auto& custom : customModes)
        m_usageMode->addItem(custom.name, custom.id);
    {
        QSignalBlocker b(m_usageMode);
        const QString storedId =
            cfg ? cfg->get(QStringLiteral("ui/usageMode")).toString() : QString();
        int idx = m_usageMode->findData(storedId);
        if (idx < 0)
            idx = m_usageMode->findData(QLatin1String(usageModeInfo(UsageMode::Daily).configId));
        m_usageMode->setCurrentIndex(qMax(0, idx));
    }
    connect(m_usageMode, &QComboBox::currentIndexChanged, page, [this](int) {
        const QString id = m_usageMode->currentData().toString();
        if (auto* c = m_ctx ? m_ctx->config() : nullptr) {
            c->set(QStringLiteral("ui/usageMode"), id);
            c->set(QStringLiteral("ui/usageModeOnboardingDone"), true);
        }
        emit usageModeChangeRequested(id);
    });
    m_usagePrompt = new QPushButton(qtTrId("显示"), page);
    m_usagePrompt->setObjectName(QStringLiteral("usageModePromptAgain"));
    m_usagePrompt->setAutoDefault(false);
    connect(m_usagePrompt, &QPushButton::clicked, this, [this] {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/usageModeOnboardingDone"), false);
        m_usagePrompt->setText(qtTrId("已安排"));
        m_usagePrompt->setEnabled(false);
    });
    auto* layoutReset = new QPushButton(qtTrId("恢复…"), page);
    layoutReset->setObjectName(QStringLiteral("usageModeLayoutReset"));
    layoutReset->setAutoDefault(false);
    connect(layoutReset, &QPushButton::clicked, this, [this] {
        ConfirmDialog::Spec spec;
        spec.title = qtTrId("恢复默认布局");
        spec.heading = qtTrId("六种模式的工具栏都回到出厂布局？");
        spec.body = qtTrId("主题、快捷键和文件关联不受影响。");
        spec.confirmText = qtTrId("恢复");
        spec.iconId = QStringLiteral("refresh");
        spec.tone = ConfirmDialog::Tone::Warning;
        spec.confirmIsDefault = false;
        ConfirmDialog dlg(spec, themeModeOf(this), this);
        if (dlg.exec() != QDialog::Accepted) return;
        if (auto* c = m_ctx ? m_ctx->config() : nullptr) {
            c->remove(QStringLiteral("ui/dailyToolbarLayout"));
            for (const auto& info : usageModes())
                c->remove(QStringLiteral("ui/modeToolbarLayout/") + QLatin1String(info.configId));
        }
        emit modeLayoutsResetRequested();
        flashSaved();
    });
    auto* modeGroup = new SettingsGroup(qtTrId("使用模式"), {}, page);
    modeGroup->setProperty("janusNoReset", true);   // 「恢复默认」不动模式:它有自己的恢复入口
    modeGroup->addRow(qtTrId("当前模式"),
        qtTrId("模式只决定入口排序和工具栏，不限制功能"), m_usageMode);
    modeGroup->addRow(qtTrId("重新显示模式选择页"),
        qtTrId("下次打开空窗口时再出现六张模式卡"), m_usagePrompt);
    modeGroup->addRow(qtTrId("恢复所有模式的默认布局"),
        qtTrId("工具栏回到六种模式的出厂布局"), layoutReset);

    // ---- 片2:行式分组(设计 常规 页:启动与更新/浏览/文件操作) ----
    auto* startGroup = new SettingsGroup(
        qtTrId("启动与更新"), QStringLiteral("open"), page);
    auto* languageRow = startGroup->addRow(qtTrId("界面语言"),
        qtTrId("简体中文与 English；更改后重启生效。"), m_language);
    languageRow->setProperty("janusSearchKeywords", QStringList{
        QStringLiteral("language"), QStringLiteral("interface language"),
        QStringLiteral("locale"), QString::fromUtf8("语言"), QString::fromUtf8("简体中文"),
        QStringLiteral("English"), QStringLiteral("Chinese")});
    startGroup->addRow(qtTrId("启动时"),
        qtTrId("打开 JanusPic 后默认呈现的内容。"), m_startupMode);
    startGroup->addRow(qtTrId("启动文件夹"),
        qtTrId("「打开指定文件夹」模式呈现的目录;失效时回退空白页。"),
        controlBox(page, {m_startupFolder, m_startupFolderBrowse}));
    startGroup->addRow(qtTrId("单实例运行"),
        qtTrId("从资源管理器打开新图片时复用当前窗口,而非另开进程;"
                       "重启生效。"), m_singleInstance);
    startGroup->addRow(qtTrId("启动时检查更新"),
        qtTrId("启动后在后台异步读取官方更新源版本号,不打断看图。"),
        m_checkOnLaunch);
    startGroup->addRow(qtTrId("后台无感静默升级"),
        qtTrId("发现新版后自动在后台下载并校验，关闭软件时静默完成升级（安装版与绿色版均支持，全程无安装向导）。"),
        m_silentAutoStage);
    {
        // 「检查更新」行:左边当前版本 / 上次检查,右边状态字与当前可做的事;下载时行下进度条。
        auto* updateRow = new QWidget(page);
        auto* ul = new QVBoxLayout(updateRow);
        ul->setContentsMargins(0, 0, 0, 0);
        ul->setSpacing(qRound(page->fontMetrics().height() * 0.45));
        auto* top = new QHBoxLayout;
        top->setSpacing(qRound(page->fontMetrics().height() * 1.33));
        auto* labels = new QVBoxLayout;
        labels->setSpacing(qRound(page->fontMetrics().height() * 0.17));
        auto* title = new QLabel(qtTrId("检查更新"), updateRow);
        title->setProperty("janusRole", QStringLiteral("rowTitle"));
        labels->addWidget(title);
        labels->addWidget(m_updateDesc);
        top->addLayout(labels, 1);
        top->addWidget(controlBox(page, {m_updateNote, m_updateCancel, m_updateCopy,
                                         m_updateRetry, m_checkUpdateBtn}), 0, Qt::AlignVCenter);
        ul->addLayout(top);
        ul->addWidget(m_updateProgress);
        title->setBuddy(m_checkUpdateBtn);
        startGroup->addWideRow(updateRow);
    }

    auto* browseGroup = new SettingsGroup(
        qtTrId("浏览"), QStringLiteral("next"), page);
    browseGroup->addRow(qtTrId("滚轮行为"),
        qtTrId("在画布上滚动鼠标滚轮时执行的动作;另一动作配 Ctrl+滚轮。"),
        m_wheelSeg);
    browseGroup->addRow(qtTrId("循环浏览"),
        qtTrId("到达最后一张后按「下一张」回到第一张。"), m_wrapAround);
    browseGroup->addRow(qtTrId("切换图片时保持缩放倍率"), {}, m_lockZoom);
    browseGroup->addRow(qtTrId("切换图片时保持平移位置"),
        qtTrId("不保持缩放时随之停用。"), m_lockPan);
    browseGroup->addRow(qtTrId("将小图放大到适应窗口"),
        qtTrId("关闭时小图按 1:1 显示。"), m_upscaleSmall);
    browseGroup->addRow(qtTrId("记住每张图的视图状态"),
        qtTrId("本次运行内为每个文件单独保留查看状态,回看时还原。"),
        m_perImageView);
    browseGroup->addRow(qtTrId("幻灯片间隔"), {},
        controlBox(page, {m_slideInterval, slideVal}));

    auto* fileGroup = new SettingsGroup(
        qtTrId("文件操作"), QStringLiteral("folder"), page);
    fileGroup->addRow(qtTrId("删除文件时"),
        qtTrId("回收站可还原;永久删除不可恢复。"),
        m_deleteSeg);
    fileGroup->addRow(qtTrId("移到回收站前确认"), QString(), m_confirmTrash);
    fileGroup->addRow(qtTrId("覆盖原文件前确认"),
        qtTrId("快速另存为命中同名文件时询问。"), m_confirmOverwrite);
    fileGroup->addRow(qtTrId("另存时元数据"),
        qtTrId("清除文本、EXIF/GPS 等隐私信息，保留色彩与分辨率信息。保留拍摄参数仅支持含 libexif 的 JPG 导出。"),
        m_safeSeg);

    auto* lay = makePageLayout(page);
    addGroup(lay, modeGroup);
    addGroup(lay, startGroup);
    // 发现新版本时卡片紧跟在「启动与更新」组下(不是组的一行:搜索时由过滤收起)。
    lay->addWidget(m_updateCard);
    addGroup(lay, browseGroup);
    addGroup(lay, fileGroup);
    lay->addStretch(1);
    return wrapSettingsPage(page);
}

void SettingsDialog::refreshUpdateDesc() {
    if (!m_updateDesc) return;
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const QDateTime last = cfg
        ? QDateTime::fromString(cfg->get(QStringLiteral("update/lastCheckedAt")).toString(), Qt::ISODate)
        : QDateTime();
    QString when;
    if (!last.isValid()) when = qtTrId("从未");
    else if (last.secsTo(QDateTime::currentDateTime()) < 60) when = qtTrId("刚刚");
    else when = QLocale().toString(last, QLocale::ShortFormat);
    m_updateDesc->setText(qtTrId("当前版本 %1 · 上次检查：%2")
                              .arg(QCoreApplication::applicationVersion(), when));
}

void SettingsDialog::setUpdateState(UpdateState state, const QString& text) {
    static const char* const kTone[] = {"", "accent", "success", "accent", "accent", "success", "danger"};
    m_updateNote->setText(text);
    m_updateNote->setVisible(!text.isEmpty());
    // 下载进度每个包都会来:同一状态只换字,不重刷样式、不重读配置。
    if (state == m_updateState && state == UpdateState::Downloading) return;
    m_updateState = state;
    const QLatin1String tone(kTone[int(state)]);
    if (m_updateNote->property("janusTone").toString() != tone) {
        m_updateNote->setProperty("janusTone", tone);
        repolish(m_updateNote);
    }
    m_checkUpdateBtn->setVisible(state == UpdateState::Idle || state == UpdateState::Latest
                                 || state == UpdateState::Found);
    m_updateCancel->setVisible(state == UpdateState::Downloading);
    m_updateProgress->setVisible(state == UpdateState::Downloading);
    m_updateCopy->setVisible(state == UpdateState::Failed && !m_updateError.isEmpty());
    m_updateRetry->setVisible(state == UpdateState::Failed);
    const bool card = state == UpdateState::Found;
    m_updateCard->setProperty("janusWanted", card);
    m_updateCard->setVisible(card && (!m_search || m_search->text().trimmed().isEmpty()));
    refreshUpdateDesc();
}

void SettingsDialog::startUpdateCheck() {
    // 惰性创建:QNetworkAccessManager 构造在部分环境(离线/offscreen)
    // 会触发代理/网络会话探测阻塞,首次点击再建。
    if (!m_updateChecker) {
        m_updateChecker = new UpdateChecker(this);
        const auto stamp = [this] {
            if (auto* c = m_ctx ? m_ctx->config() : nullptr)
                c->set(QStringLiteral("update/lastCheckedAt"),
                       QDateTime::currentDateTime().toString(Qt::ISODate));
        };
        connect(m_updateChecker, &UpdateChecker::releaseAvailable, this,
                [this, stamp](const UpdateRelease& release) {
            stamp();
            m_pendingRelease = std::make_unique<UpdateRelease>(release);
            const bool usable = UpdateInstaller::hasUsableSeamlessArtifact(
                release, QCoreApplication::applicationDirPath());
            m_updateCardTitle->setText(qtTrId("发现新版本 %1").arg(release.version));
            m_updateCardBody->setText(usable
                ? qtTrId("检测到 JanusPic %1（当前 %2）。下载官方更新包并校验通过后自动无感完成升级。")
                      .arg(release.version, QCoreApplication::applicationVersion())
                : qtTrId("检测到 JanusPic %1（当前 %2）。这个版本请从下载页获取。")
                      .arg(release.version, QCoreApplication::applicationVersion()));
            m_updateInstall->setText(usable ? qtTrId("下载并安装") : qtTrId("前往下载页"));
            m_updateNotes->setVisible(usable && !release.releaseNotesUrl.isEmpty());
            setUpdateState(UpdateState::Found, qtTrId("发现新版本 %1").arg(release.version));
        });
        connect(m_updateChecker, &UpdateChecker::upToDate, this, [this, stamp] {
            stamp();
            setUpdateState(UpdateState::Latest, qtTrId("已是最新版本"));
        });
        connect(m_updateChecker, &UpdateChecker::failed, this, [this](const QString& err) {
            m_updateError = err;
            m_updateRetryDownload = false;
            setUpdateState(UpdateState::Failed, qtTrId("检查失败：%1").arg(err));
        });
    }
    setUpdateState(UpdateState::Checking, qtTrId("正在检查…"));
    auto* c = m_ctx ? m_ctx->config() : nullptr;
    const QString endpoint = c
        ? c->get(QStringLiteral("update/endpoint"),
                 UpdateChecker::officialEndpoint().toString()).toString()
        : UpdateChecker::officialEndpoint().toString();
    m_updateChecker->check(UpdateChecker::configuredEndpoint(endpoint),
                           QCoreApplication::applicationVersion());
}

void SettingsDialog::startUpdateDownload() {
    if (!m_pendingRelease) return;
    if (!m_updateInstaller) {
        m_updateInstaller = new UpdateInstaller(this);
        connect(m_updateInstaller, &UpdateInstaller::progress, this,
                [this](qint64 received, qint64 total) {
            const int percent = total > 0 ? int((received * 100) / total) : 0;
            m_updateProgress->setValue(percent);
            setUpdateState(UpdateState::Downloading,
                           qtTrId("正在下载并校验安装器… %1%").arg(percent));
        });
        connect(m_updateInstaller, &UpdateInstaller::failed, this,
                [this](const QString& error) {
            if (m_updateInstallPending) {
                m_updateInstallPending = false;
                if (m_updateInstallFinished) m_updateInstallFinished(false);
            }
            if (m_updateCancelled) {
                m_updateCancelled = false;
                m_updateError.clear();
                setUpdateState(UpdateState::Found, qtTrId("已取消下载"));
                return;
            }
            m_updateError = error;
            m_updateRetryDownload = true;
            setUpdateState(UpdateState::Failed,
                           qtTrId("更新失败：%1。当前版本不受影响。").arg(error));
        });
        connect(m_updateInstaller, &UpdateInstaller::ready, this,
                [this](const QString& path) {
            if (!m_beforeUpdateInstall || !m_updateInstallFinished
                || !m_beforeUpdateInstall()) {
                setUpdateState(UpdateState::Found, qtTrId("已取消安装"));
                return;
            }
            m_updateInstallPending = true;
            setUpdateState(UpdateState::Verified, qtTrId("签名校验通过，正在启动安装器…"));
            m_updateInstaller->launchInstallerAsync(
                path, /*relaunchAfter=*/true, QCoreApplication::applicationDirPath());
        });
        connect(m_updateInstaller, &UpdateInstaller::launched, this,
                [this] {
            m_updateInstallPending = false;
            if (m_updateInstallFinished) m_updateInstallFinished(true);
        });
    }
    m_updateCancelled = false;
    m_updateError.clear();
    m_updateProgress->setValue(0);
    setUpdateState(UpdateState::Downloading, qtTrId("正在下载并校验安装器… %1%").arg(0));
    m_updateInstaller->stageForAppDirectory(
        *m_pendingRelease, QCoreApplication::applicationDirPath());
}

// ---- F14 片4:托盘与后台(设计 托盘常驻 稿:5 开关 + 点击行为说明卡)。
//      自启行以注册表为唯一真源(不落 config,防双源分叉,设计 T6);
//      其余四开关落 ui/tray/* 并发 trayConfigChanged(装配层即时应用)。
QWidget* SettingsDialog::buildTrayPage() {
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("trayPage"));
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;

    // 生产缺省自启后端 = 真 HKCU Run 键;测试经 setAutostartManagerForTest
    // 注入 ini 工厂版替换。
    if (!m_autostart)
        m_autostart = std::make_unique<janus::base::AutostartManager>(
            QStringLiteral("JanusPic"),
            QCoreApplication::applicationFilePath());

    auto boolKey = [cfg](const char* k, bool def) {
        return cfg ? cfg->get(QLatin1String(k), def).toBool() : def;
    };
    // 先置初值再接线:建页回填不触发写键与信号。
    auto wireSwitch = [this, page](QCheckBox* sw, const char* key) {
        connect(sw, &QCheckBox::toggled, page, [this, key](bool on) {
            if (auto* c = m_ctx ? m_ctx->config() : nullptr)
                c->set(QLatin1String(key), on);
            emit trayConfigChanged();
        });
    };

    m_trayCloseToTray = new JanusSwitch(page);
    m_trayCloseToTray->setObjectName(QStringLiteral("trayCloseToTray"));
    m_trayCloseToTray->setChecked(boolKey("ui/tray/closeToTray", false));
    wireSwitch(m_trayCloseToTray, "ui/tray/closeToTray");

    m_trayAlwaysShow = new JanusSwitch(page);
    m_trayAlwaysShow->setObjectName(QStringLiteral("trayAlwaysShow"));
    m_trayAlwaysShow->setChecked(boolKey("ui/tray/alwaysShowIcon", true));
    wireSwitch(m_trayAlwaysShow, "ui/tray/alwaysShowIcon");

    m_trayClipboardCard = new JanusSwitch(page);
    m_trayClipboardCard->setObjectName(QStringLiteral("trayClipboardCard"));
    m_trayClipboardCard->setChecked(boolKey("ui/tray/clipboardCard", true));
    wireSwitch(m_trayClipboardCard, "ui/tray/clipboardCard");

    m_trayHotkey = new JanusSwitch(page);
    m_trayHotkey->setObjectName(QStringLiteral("trayHotkey"));
    m_trayHotkey->setChecked(boolKey("ui/tray/hotkeyEnabled", false));
    wireSwitch(m_trayHotkey, "ui/tray/hotkeyEnabled");

    // 自启开关:toggle = 直接写注册表 + 回读;失败回弹不落半态(设计 §6-4)。
    m_trayAutostart = new JanusSwitch(page);
    m_trayAutostart->setObjectName(QStringLiteral("trayAutostart"));
    m_trayAutostartClear = new QToolButton(page);
    m_trayAutostartClear->setObjectName(QStringLiteral("trayAutostartClear"));
    m_trayAutostartClear->setText(qtTrId("清理这一项"));
    m_trayAutostartRetry = new QToolButton(page);
    m_trayAutostartRetry->setObjectName(QStringLiteral("trayAutostartRetry"));
    m_trayAutostartRetry->setText(qtTrId("重试"));
    m_trayAutostartRetry->setCursor(Qt::PointingHandCursor);
    m_trayAutostartRetry->hide();
    m_trayAutostartSystem = new QToolButton(page);
    m_trayAutostartSystem->setObjectName(QStringLiteral("trayAutostartSystem"));
    m_trayAutostartSystem->setText(qtTrId("在系统设置里管理"));
    m_trayAutostartSystem->setCursor(Qt::PointingHandCursor);
    m_trayAutostartSystem->hide();
    for (QToolButton* b : {m_trayAutostartClear, m_trayAutostartRetry, m_trayAutostartSystem})
        b->setProperty("janusNoteAction", true);
    m_trayAutostartClear->setToolTip(
        qtTrId("移除旧安装遗留的自启动注册表值"));
    m_trayAutostartClear->setCursor(Qt::PointingHandCursor);
    m_trayAutostartNote = new QLabel(page);
    m_trayAutostartNote->setObjectName(QStringLiteral("trayAutostartNote"));
    m_trayAutostartNote->setWordWrap(true);
    m_trayAutostartNote->setProperty("janusRole", QStringLiteral("noteAccent"));
    connect(m_trayAutostart, &QCheckBox::toggled, page, [this](bool on) {
        if (!m_autostart) return;   // 程序化刷新/回弹均走 QSignalBlocker,
                                    // 到达此处的必是用户动作
        m_trayAutostartWanted = on;
        if (!m_autostart->setEnabled(on)) {
            // 复核修正(片4低2):blocker 回弹——裸 setChecked 会再触 toggled,
            // 通配 flashSaved 把失败闪成「已自动保存」。
            {
                QSignalBlocker b(m_trayAutostart);
                m_trayAutostart->setChecked(!on);   // 回弹:呈现=注册表实态
            }
            m_trayAutostartNote->setText(qtTrId(
                "开机启动项写入失败，可能被安全软件或系统策略拦截；设置没有改变。"));
            m_trayAutostartNote->setProperty("janusTone", QStringLiteral("danger"));
            repolish(m_trayAutostartNote);
            m_trayAutostartNote->setVisible(true);
            m_trayAutostartClear->setVisible(false);
            m_trayAutostartRetry->setVisible(true);
            m_trayAutostartSystem->setVisible(true);
            if (m_savedTag) m_savedTag->setVisible(false);   // 撤已闪的假保存
            return;
        }
        refreshAutostartRow();
    });
    connect(m_trayAutostartClear, &QToolButton::clicked, page, [this]() {
        if (m_autostart) m_autostart->clearStaleEntry();
        refreshAutostartRow();
    });
    connect(m_trayAutostartRetry, &QToolButton::clicked, page, [this]() {
        if (!m_autostart) return;
        if (m_autostart->setEnabled(m_trayAutostartWanted)) refreshAutostartRow();
    });
    connect(m_trayAutostartSystem, &QToolButton::clicked, page, []() {
        QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:startupapps")));
    });

    // B10-03:窗口与托盘 / 开机与热键 两组;自启附注(旧启动项 / 写入失败)紧跟在自启行下,
    // 附注右侧就是下一步(清理 / 重试 / 去系统设置)。
    auto* trayGroup = new SettingsGroup(
        qtTrId("窗口与托盘"), QStringLiteral("inbox"), page);
    trayGroup->addRow(qtTrId("关闭窗口时最小化到托盘"),
        qtTrId("点击 × 不退出程序,继续后台运行。"),
        m_trayCloseToTray);
    trayGroup->addRow(qtTrId("始终显示托盘图标"),
        qtTrId("关闭后仅在后台驻留期间显示图标。"), m_trayAlwaysShow);
    trayGroup->addRow(qtTrId("快捷面板显示剪贴板图片"),
        qtTrId("打开快捷面板时检测剪贴板中的图片并提示可直接打开。"),
        m_trayClipboardCard);
    auto* bootGroup = new SettingsGroup(qtTrId("开机与热键"), {}, page);
    bootGroup->addRow(qtTrId("开机自启动"),
        qtTrId("登录 Windows 后自动在托盘启动(写入当前用户注册表)。"),
        m_trayAutostart);
    {
        auto* noteRow = new QWidget(page);
        auto* nl = new QHBoxLayout(noteRow);
        nl->setContentsMargins(0, 0, 0, 0);
        nl->setSpacing(qRound(page->fontMetrics().height() * 0.6));
        nl->addWidget(m_trayAutostartNote, 1);
        nl->addWidget(m_trayAutostartClear);
        nl->addWidget(m_trayAutostartRetry);
        nl->addWidget(m_trayAutostartSystem);
        bootGroup->addWideRow(noteRow);
    }
    bootGroup->addRow(qtTrId("全局热键快速呼出"),
        qtTrId("Ctrl+Alt+J 随时呼出或隐藏主窗口;"
                       "热键被其他程序占用时自动停用。"), m_trayHotkey);

    auto* clickGroup = new SettingsGroup(
        qtTrId("托盘图标点击行为"), QStringLiteral("cursor"), page);
    clickGroup->setProperty("janusNoReset", true);   // 只有说明,没有可恢复的设置
    auto plainNote = [page](const QString& text) {
        auto* l = new QLabel(text, page);
        l->setProperty("janusRole", QStringLiteral("faint"));
        return l;
    };
    clickGroup->addRow(qtTrId("左键单击"), {},
                       plainNote(qtTrId("打开快捷面板")));
    clickGroup->addRow(qtTrId("右键单击"), {},
                       plainNote(qtTrId("显示菜单")));

    // B10-03 状态:托盘图标此刻在不在通知区域(随「始终显示托盘图标」即时变)。
    auto* statusGroup = new SettingsGroup(qtTrId("状态"), {}, page);
    statusGroup->setProperty("janusNoReset", true);   // 只是读数
    m_trayStatus = new QLabel(page);
    m_trayStatus->setObjectName(QStringLiteral("trayStatusPill"));
    m_trayStatus->setProperty("janusRole", QStringLiteral("hubPill"));
    statusGroup->addRow(qtTrId("托盘"),
                        qtTrId("版本 %1").arg(QCoreApplication::applicationVersion()),
                        m_trayStatus);
    connect(m_trayAlwaysShow, &QCheckBox::toggled, page, [this] { refreshTrayStatus(); });
    refreshTrayStatus();

    // 截图与截屏专栏:全局零闪烁截图热键(支持预设与自定义录制)、窗口阴影、无损 JXL/PNG 归档格式与自动清理策略。
    m_shotGlobalHotkey = new JanusSwitch(page);
    m_shotGlobalHotkey->setObjectName(QStringLiteral("screenshotGlobalHotkey"));
    m_shotGlobalHotkey->setChecked(boolKey("screenshot/globalHotkeyEnabled", true));
    connect(m_shotGlobalHotkey, &QCheckBox::toggled, page, [this](bool on) {
        applyScreenshotGlobalHotkeyEnabled(on);
    });

    m_shotHotkeyPreset = new QComboBox(page);
    m_shotHotkeyPreset->setObjectName(QStringLiteral("screenshotHotkeyPreset"));
    m_shotHotkeyPreset->setAccessibleName(qtTrId("全局截图快捷键组合"));
    auto* trayRecordBtn = new ScreenshotHotkeyRecordButton(
        QStringLiteral("screenshotHotkeyRecordBtn"), page);
    m_shotHotkeyRecordBtn = trayRecordBtn;
    m_shotHotkeyHint = new QLabel(page);
    m_shotHotkeyHint->setObjectName(QStringLiteral("screenshotHotkeyHint"));
    m_shotHotkeyHint->setWordWrap(true);
    m_shotHotkeyHint->setProperty("janusRole", QStringLiteral("noteAccent"));
    m_shotHotkeyHint->hide();
    populateScreenshotPresetCombo(m_shotHotkeyPreset, resolveConfiguredScreenshotHotkey(cfg));
    m_shotHotkeyPreset->setEnabled(m_shotGlobalHotkey->isChecked());
    m_shotHotkeyRecordBtn->setEnabled(m_shotGlobalHotkey->isChecked());

    connect(m_shotHotkeyPreset, qOverload<int>(&QComboBox::currentIndexChanged), page, [this](int) {
        const QString data = m_shotHotkeyPreset->currentData().toString();
        if (data != QLatin1String("custom"))
            applyScreenshotHotkeyText(data);
    });
    trayRecordBtn->onRecordingStateChanged = [this](bool active) {
        setScreenshotHotkeyCaptureSuspended(active);
    };
    trayRecordBtn->onRejected = [this](const QString& reason) {
        setScreenshotHotkeyHint(reason, QStringLiteral("danger"));
    };
    trayRecordBtn->onRecorded = [this, trayRecordBtn](const QString& portableText) {
        applyScreenshotHotkeyText(portableText, trayRecordBtn);
    };

    m_shotWindowShadow = new JanusSwitch(page);
    m_shotWindowShadow->setObjectName(QStringLiteral("screenshotWindowShadow"));
    m_shotWindowShadow->setChecked(boolKey("screenshot/windowShadow", true));
    connect(m_shotWindowShadow, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("screenshot/windowShadow"), on);
    });

    m_shotAutoOcrIndex = new JanusSwitch(page);
    m_shotAutoOcrIndex->setObjectName(QStringLiteral("screenshotAutoOcrIndex"));
    m_shotAutoOcrIndex->setChecked(boolKey("screenshot/library/autoOcrIndex", true));
    connect(m_shotAutoOcrIndex, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("screenshot/library/autoOcrIndex"), on);
    });

    m_shotArchiveFormat = new SegmentedControl(page);
    m_shotArchiveFormat->setObjectName(QStringLiteral("screenshotArchiveFormat"));
    m_shotArchiveFormat->setSegments({qtTrId("无损 JXL"), QStringLiteral("PNG")});
    {
        const QString curFmt = cfg
            ? cfg->get(QStringLiteral("screenshot/library/format"),
                       QStringLiteral("jxl")).toString()
            : QStringLiteral("jxl");
        m_shotArchiveFormat->setCurrentIndex(
            curFmt.compare(QLatin1String("png"), Qt::CaseInsensitive) == 0 ? 1 : 0);
    }
    connect(m_shotArchiveFormat, &SegmentedControl::currentIndexChanged, page, [this](int idx) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr) {
            c->set(QStringLiteral("screenshot/library/format"),
                   idx == 1 ? QStringLiteral("png") : QStringLiteral("jxl"));
        }
    });

    m_shotRetentionDays = new QComboBox(page);
    m_shotRetentionDays->setObjectName(QStringLiteral("screenshotRetentionDays"));
    m_shotRetentionDays->setAccessibleName(qtTrId("截屏专栏保留天数"));
    m_shotRetentionDays->addItem(qtTrId("30 天"),    30);
    m_shotRetentionDays->addItem(qtTrId("90 天"),    90);
    m_shotRetentionDays->addItem(qtTrId("180 天"),   180);
    m_shotRetentionDays->addItem(qtTrId("永久保留"), 0);
    {
        const int curDays = cfg
            ? cfg->get(QStringLiteral("screenshot/library/retentionDays"), 90).toInt()
            : 90;
        const int idx = m_shotRetentionDays->findData(curDays);
        m_shotRetentionDays->setCurrentIndex(idx >= 0 ? idx : 1);
    }
    connect(m_shotRetentionDays, qOverload<int>(&QComboBox::currentIndexChanged), page, [this](int) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr) {
            c->set(QStringLiteral("screenshot/library/retentionDays"),
                   m_shotRetentionDays->currentData().toInt());
        }
    });

    m_shotMaxSpaceGb = new QComboBox(page);
    m_shotMaxSpaceGb->setObjectName(QStringLiteral("screenshotMaxSpaceGb"));
    m_shotMaxSpaceGb->setAccessibleName(qtTrId("截屏专栏空间上限"));
    m_shotMaxSpaceGb->addItem(QStringLiteral("1 GB"),  1);
    m_shotMaxSpaceGb->addItem(QStringLiteral("5 GB"),  5);
    m_shotMaxSpaceGb->addItem(QStringLiteral("10 GB"), 10);
    m_shotMaxSpaceGb->addItem(QStringLiteral("20 GB"), 20);
    m_shotMaxSpaceGb->addItem(qtTrId("不限空间"),       0);
    {
        const int curGb = cfg
            ? cfg->get(QStringLiteral("screenshot/library/maxSpaceGB"), 5).toInt()
            : 5;
        const int idx = m_shotMaxSpaceGb->findData(curGb);
        m_shotMaxSpaceGb->setCurrentIndex(idx >= 0 ? idx : 1);
    }
    connect(m_shotMaxSpaceGb, qOverload<int>(&QComboBox::currentIndexChanged), page, [this](int) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr) {
            c->set(QStringLiteral("screenshot/library/maxSpaceGB"),
                   m_shotMaxSpaceGb->currentData().toInt());
        }
    });

    auto* shotGroup = new SettingsGroup(
        qtTrId("截图与截屏专栏"), QStringLiteral("screenshot"), page);
    shotGroup->addRow(qtTrId("全局截图快捷键"),
        qtTrId("后台驻留时零闪烁直接拉起截图。"), m_shotGlobalHotkey);
    QWidget* trayComboRow = shotGroup->addRow(qtTrId("快捷键组合"),
        qtTrId("可选择常用预设，或点击「自定义录制…」直接按下任意组合键。"),
        controlBox(page, {m_shotHotkeyPreset, m_shotHotkeyRecordBtn}));
    if (trayComboRow && trayComboRow->layout() && trayComboRow->layout()->count() > 0) {
        if (auto* labelsLay = qobject_cast<QVBoxLayout*>(trayComboRow->layout()->itemAt(0)->layout()))
            labelsLay->addWidget(m_shotHotkeyHint);
    }
    shotGroup->addRow(qtTrId("捕获窗口时保留圆角与阴影"),
        qtTrId("单击吸附顶层窗口时，独立捕获四通道透明圆角与柔和阴影（截图中按 S 可切换）。"),
        m_shotWindowShadow);
    shotGroup->addRow(qtTrId("后台离线文字与二维码索引"),
        qtTrId("截图入库后静默提取文字与二维码供专栏全文检索，全程不联网。"),
        m_shotAutoOcrIndex);
    shotGroup->addRow(qtTrId("截屏专栏归档格式"),
        qtTrId("剪贴板与向外拖拽始终输出无损 PNG；专栏后台默认以无损 JXL 省空间归档。"),
        m_shotArchiveFormat);
    shotGroup->addRow(qtTrId("自动清理保留时长"),
        qtTrId("收藏置顶截屏永久豁免自动清理。"), m_shotRetentionDays);
    shotGroup->addRow(qtTrId("专栏空间上限"), {}, m_shotMaxSpaceGb);

    auto* lay = makePageLayout(page);
    addGroup(lay, trayGroup);
    addGroup(lay, bootGroup);
    addGroup(lay, shotGroup);
    addGroup(lay, statusGroup);
    addGroup(lay, clickGroup);
    lay->addStretch(1);
    refreshAutostartRow();
    return wrapSettingsPage(page);
}

void SettingsDialog::refreshTrayStatus() {
    if (!m_trayStatus) return;
    QString text, tone, detail;
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        text = qtTrId("不可用");
        tone = QStringLiteral("fail");
        detail = qtTrId("系统没有提供通知区域，关闭窗口会直接退出。");
    } else if (m_trayAlwaysShow && m_trayAlwaysShow->isChecked()) {
        text = qtTrId("运行中");
        tone = QStringLiteral("on");
        detail = qtTrId("图标一直显示在通知区域。");
    } else {
        text = qtTrId("驻留时显示");
        tone = QStringLiteral("off");
        detail = qtTrId("图标只在窗口驻留后台时出现在通知区域。");
    }
    m_trayStatus->setText(text);
    m_trayStatus->setToolTip(detail);
    m_trayStatus->setAccessibleDescription(detail);
    m_trayStatus->setProperty("janusTone", tone);
    m_trayStatus->style()->unpolish(m_trayStatus);
    m_trayStatus->style()->polish(m_trayStatus);
}

void SettingsDialog::setScreenshotHotkeyCaptureSuspended(bool suspended) {
    if (m_shotCaptureSuspended == suspended) return;
    m_shotCaptureSuspended = suspended;
    if (auto* bus = m_ctx ? m_ctx->eventBus() : nullptr) {
        QVariantMap payload;
        payload.insert(QStringLiteral("suspended"), suspended);
        bus->publish(QStringLiteral("screenshot.hotkeySuspend"), payload);
    }
}

void SettingsDialog::setScreenshotHotkeyHint(const QString& text, const QString& tone) {
    for (QLabel* lbl : {m_shotHotkeyHint, m_keysShotHotkeyHint}) {
        if (!lbl) continue;
        if (text.isEmpty()) {
            lbl->clear();
            lbl->hide();
            continue;
        }
        lbl->setText(text);
        lbl->setProperty("janusTone", tone.isEmpty() ? QStringLiteral("danger") : tone);
        repolish(lbl);
        lbl->show();
    }
}

void SettingsDialog::syncScreenshotHotkeyControls() {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const bool enabled = cfg
        ? cfg->get(QStringLiteral("screenshot/globalHotkeyEnabled"), true).toBool()
        : true;
    const ScreenshotHotkeySpec active = resolveConfiguredScreenshotHotkey(cfg);

    for (QCheckBox* sw : {m_shotGlobalHotkey, m_keysShotGlobalHotkey}) {
        if (!sw) continue;
        QSignalBlocker b(sw);
        sw->setChecked(enabled);
    }
    populateScreenshotPresetCombo(m_shotHotkeyPreset, active);
    populateScreenshotPresetCombo(m_keysShotHotkeyPreset, active);
    if (m_shotHotkeyPreset)       m_shotHotkeyPreset->setEnabled(enabled);
    if (m_keysShotHotkeyPreset)   m_keysShotHotkeyPreset->setEnabled(enabled);
    if (m_shotHotkeyRecordBtn)    m_shotHotkeyRecordBtn->setEnabled(enabled);
    if (m_keysShotHotkeyRecordBtn) m_keysShotHotkeyRecordBtn->setEnabled(enabled);
}

void SettingsDialog::applyScreenshotGlobalHotkeyEnabled(bool enabled) {
    if (!enabled) {
        if (auto* r = static_cast<ScreenshotHotkeyRecordButton*>(m_shotHotkeyRecordBtn))
            r->cancelRecording();
        if (auto* r = static_cast<ScreenshotHotkeyRecordButton*>(m_keysShotHotkeyRecordBtn))
            r->cancelRecording();
    }
    if (auto* c = m_ctx ? m_ctx->config() : nullptr)
        c->set(QStringLiteral("screenshot/globalHotkeyEnabled"), enabled);
    setScreenshotHotkeyHint({}, {});
    syncScreenshotHotkeyControls();
    emit trayConfigChanged();
}

void SettingsDialog::applyScreenshotHotkeyText(const QString& text, QWidget* flashSource) {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const ScreenshotHotkeySpec spec = cfg
        ? writeConfiguredScreenshotHotkey(cfg, text)
        : parseScreenshotHotkeyText(text);
    if (!spec.valid) {
        setScreenshotHotkeyHint(spec.rejectReason, QStringLiteral("danger"));
        return;
    }
    if (cfg) {
        const QString overrideKey =
            QStringLiteral("keybindings/overrides/com.janus.screenshot.capture-region");
        if (spec.portableText.compare(QLatin1String("Ctrl+Shift+S"), Qt::CaseInsensitive) == 0)
            cfg->remove(overrideKey);
        else
            cfg->set(overrideKey, spec.portableText);
    }
    if (auto* bus = m_ctx ? m_ctx->eventBus() : nullptr) {
        QVariantMap payload;
        payload.insert(QStringLiteral("id"),
                       QStringLiteral("com.janus.screenshot.capture-region"));
        payload.insert(QStringLiteral("shortcut"), spec.portableText);
        payload.insert(QStringLiteral("fromGlobalHotkeySettings"), true);
        bus->publish(QStringLiteral("keybindings.changed"), payload);
    }
    setScreenshotHotkeyHint({}, {});
    syncScreenshotHotkeyControls();
    if (flashSource) flashSaved(flashSource);
    emit trayConfigChanged();
}

// ---- F35 片4:鼠标手势页(设计 T7:开关/触发键/灵敏度 + 映射列表 +
//      录制/恢复默认映射)。映射真源 = GestureMap(即写即 sync);配置键
//      变更与映射变更统一发 gestureConfigChanged(装配层重读,片5)。
QWidget* SettingsDialog::buildGesturesPage() {
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("gesturesPage"));
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    m_gestureMap = std::make_unique<GestureMap>(cfg);

    auto boolKey = [cfg](const char* k, bool def) {
        return cfg ? cfg->get(QLatin1String(k), def).toBool() : def;
    };
    auto intKey = [cfg](const char* k, int def) {
        return cfg ? cfg->get(QLatin1String(k), def).toInt() : def;
    };

    m_gestureEnabled = new JanusSwitch(page);
    m_gestureEnabled->setObjectName(QStringLiteral("gestureEnabled"));
    m_gestureEnabled->setChecked(boolKey("ui/gestures/enabled", true));
    connect(m_gestureEnabled, &QCheckBox::toggled, page, [this](bool on) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/gestures/enabled"), on);
        emit gestureConfigChanged();
    });

    m_gestureTrigger = new SegmentedControl(page);
    m_gestureTrigger->setObjectName(QStringLiteral("gestureTrigger"));
    m_gestureTrigger->setSegments({qtTrId("右键"), qtTrId("中键")});
    m_gestureTrigger->setCurrentIndex(
        cfg && cfg->get(QStringLiteral("ui/gestures/triggerButton"),
                        QStringLiteral("right")).toString()
                == QLatin1String("middle") ? 1 : 0);
    connect(m_gestureTrigger, &SegmentedControl::currentIndexChanged, page,
            [this](int idx) {
                if (auto* c = m_ctx ? m_ctx->config() : nullptr)
                    c->set(QStringLiteral("ui/gestures/triggerButton"),
                           idx == 1 ? QStringLiteral("middle")
                                    : QStringLiteral("right"));
                emit gestureConfigChanged();
            });

    m_gestureSens = new SegmentedControl(page);
    m_gestureSens->setObjectName(QStringLiteral("gestureSensitivity"));
    m_gestureSens->setSegments({qtTrId("低"), qtTrId("中"),
                                qtTrId("高")});
    m_gestureSens->setCurrentIndex(
        qBound(0, intKey("ui/gestures/sensitivity", 1), 2));
    connect(m_gestureSens, &SegmentedControl::currentIndexChanged, page,
            [this](int idx) {
                if (auto* c = m_ctx ? m_ctx->config() : nullptr)
                    c->set(QStringLiteral("ui/gestures/sensitivity"), idx);
                emit gestureConfigChanged();
            });

    auto* mainGroup = new SettingsGroup(
        qtTrId("鼠标手势"), QStringLiteral("cursor"), page);
    mainGroup->setDescription(qtTrId(
        "按住触发键在画布上拖动方向序列,松手执行对应动作;"
        "原地点击右键仍弹出上下文菜单。"));
    mainGroup->addRow(qtTrId("启用鼠标手势"), {}, m_gestureEnabled);
    mainGroup->addRow(qtTrId("触发按键"),
        qtTrId("中键触发可完全避开右键菜单。"), m_gestureTrigger);
    mainGroup->addRow(qtTrId("灵敏度"),
        qtTrId("高灵敏度识别更短的笔画;误触多时调低。"),
        m_gestureSens);

    auto* mapGroup = new SettingsGroup(
        qtTrId("手势映射"), QStringLiteral("grip"), page);
    mapGroup->setCardless(true);   // 映射栅格自己是一张两列卡
    auto* gridCard = new QFrame(page);
    gridCard->setProperty("janusSettingsCard", true);
    m_gestureRowsHost = new QWidget(gridCard);
    m_gestureRowsHost->setObjectName(QStringLiteral("gestureMappingRows"));
    m_gestureRowsLay = new QGridLayout(m_gestureRowsHost);
    m_gestureRowsLay->setContentsMargins(0, 0, 0, 0);
    m_gestureRowsLay->setSpacing(0);
    m_gestureRowsLay->setColumnStretch(0, 1);
    m_gestureRowsLay->setColumnStretch(1, 1);
    auto* gridLay = new QVBoxLayout(gridCard);
    gridLay->setContentsMargins(0, 0, 0, 0);
    gridLay->addWidget(m_gestureRowsHost);
    mapGroup->addWideRow(gridCard);

    auto* recordBtn = new QPushButton(qtTrId("录制手势…"), page);
    recordBtn->setObjectName(QStringLiteral("gestureRecordBtn"));
    recordBtn->setProperty("janusToolFlat", QStringLiteral("accent"));
    recordBtn->setAutoDefault(false);
    connect(recordBtn, &QPushButton::clicked, page, [this]() {
        const int sens = m_gestureSens ? m_gestureSens->currentIndex() : 1;
        GestureRecordDialog dlg(m_gestureMap.get(),
                                GestureRecognizer::minSegForSensitivity(sens),
                                this);
        if (dlg.exec() == QDialog::Accepted) {
            rebuildGestureMappingRows();
            emit gestureConfigChanged();
        }
    });
    auto* resetBtn = new QPushButton(qtTrId("恢复默认映射"), page);
    resetBtn->setObjectName(QStringLiteral("gestureResetBtn"));
    resetBtn->setProperty("janusToolFlat", QStringLiteral("muted"));
    resetBtn->setAutoDefault(false);
    connect(resetBtn, &QPushButton::clicked, page, [this]() {
        if (!m_gestureMap) return;
        m_gestureMap->resetToDefaults();
        rebuildGestureMappingRows();
        emit gestureConfigChanged();
    });
    mapGroup->setHeaderTrailing(recordBtn);
    mapGroup->setHeaderTrailing(resetBtn);

    auto* lay = makePageLayout(page);
    addGroup(lay, mainGroup);
    addGroup(lay, mapGroup);
    lay->addStretch(1);
    rebuildGestureMappingRows();
    return wrapSettingsPage(page);
}

void SettingsDialog::rebuildGestureMappingRows() {
    if (!m_gestureRowsHost || !m_gestureMap) return;
    const auto old = m_gestureRowsHost->findChildren<QWidget*>(
        QString(), Qt::FindDirectChildrenOnly);
    for (auto* w : old) w->deleteLater();
    auto arrows = [](const QString& seq) {
        QString out;
        for (const QChar c : seq) {
            if (c == u'U') out += QStringLiteral("↑");
            else if (c == u'D') out += QStringLiteral("↓");
            else if (c == u'L') out += QStringLiteral("←");
            else if (c == u'R') out += QStringLiteral("→");
        }
        return out;
    };
    int i = 0;
    const int fhG = fontMetrics().height();
    for (const auto& e : m_gestureMap->entries()) {
        auto* row = new QWidget(m_gestureRowsHost);
        row->setObjectName(QStringLiteral("gestureMapRow%1").arg(i));
        // 两列栅格:左列带右分隔,首行之外带上分隔(卡边已是外框)。
        row->setAttribute(Qt::WA_StyledBackground);
        row->setProperty("janusGestureCell",
                         QString::fromLatin1(i % 2 ? "r" : "l") + (i < 2 ? QStringLiteral("t") : QString()));
        row->setMinimumHeight(qRound(fhG * 2.55));
        auto* rl = new QHBoxLayout(row);
        rl->setContentsMargins(qRound(fhG * 0.78), 0, qRound(fhG * 0.5), 0);
        rl->setSpacing(qRound(fhG * 0.66));
        // 方向序列:读屏念整串箭头;画面上每个箭头一枚小方片。
        auto* seqLabel = new QLabel(arrows(e.first), row);
        seqLabel->setObjectName(QStringLiteral("gestureMapSeq%1").arg(i));
        seqLabel->hide();
        auto* chips = new QWidget(row);
        chips->setAccessibleName(arrows(e.first));
        auto* cl = new QHBoxLayout(chips);
        cl->setContentsMargins(0, 0, 0, 0);
        cl->setSpacing(4);
        for (const QChar a : arrows(e.first)) {
            auto* chip = new QLabel(QString(a), chips);
            chip->setProperty("janusRole", QStringLiteral("gestureArrow"));
            chip->setAlignment(Qt::AlignCenter);
            chip->setFixedSize(qRound(fhG * 1.33), qRound(fhG * 1.33));
            cl->addWidget(chip);
        }
        chips->setMinimumWidth(qRound(fhG * 1.33) * 3 + 8);
        rl->addWidget(seqLabel);
        rl->addWidget(chips);
        const auto* info = GestureActions::find(e.second);
        auto* nameLabel = new QLabel(info ? info->title : e.second, row);
        nameLabel->setObjectName(QStringLiteral("gestureMapName%1").arg(i));
        rl->addWidget(nameLabel, 1);
        // B10-04「编辑」:换成别的动作(当前的打勾),或删掉这条映射。手势本身不变,
        // 要换手势就删了重录。
        auto* editBtn = new QToolButton(row);
        editBtn->setObjectName(QStringLiteral("gestureMapEdit%1").arg(i));
        editBtn->setText(qtTrId("编辑"));
        editBtn->setAccessibleName(qtTrId("编辑 %1").arg(nameLabel->text()));
        editBtn->setProperty("janusNoteAction", true);
        editBtn->setCursor(Qt::PointingHandCursor);
        editBtn->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(editBtn);
        const QString seq = e.first;
        for (const auto& action : GestureActions::all()) {
            QAction* pick = menu->addAction(action.title);
            pick->setCheckable(true);
            pick->setChecked(action.id == e.second);
            pick->setData(action.id);
        }
        menu->addSeparator();
        QAction* del = menu->addAction(qtTrId("删除此映射"));
        del->setObjectName(QStringLiteral("gestureMapDelete"));
        connect(menu, &QMenu::triggered, this, [this, seq, del](QAction* chosen) {
            if (!m_gestureMap) return;
            if (chosen == del) m_gestureMap->remove(seq);
            else m_gestureMap->set(seq, chosen->data().toString());
            // 菜单还在自己的触发信号栈里:下一轮再重建行(行和菜单一起删)。
            QTimer::singleShot(0, this, [this] { rebuildGestureMappingRows(); });
            emit gestureConfigChanged();
        });
        editBtn->setMenu(menu);
        rl->addWidget(editBtn);
        m_gestureRowsLay->addWidget(row, i / 2, i % 2);
        ++i;
    }
}

void SettingsDialog::refreshAutostartRow() {
    if (!m_trayAutostart || !m_autostart) return;
    using Status = janus::base::AutostartManager::Status;
    const Status st = m_autostart->status();
    {   // blocker:刷新呈现不触 toggled(防写键重入与 flashSaved 误闪)
        QSignalBlocker b(m_trayAutostart);
        m_trayAutostart->setChecked(st == Status::EnabledHere);
    }
    const bool stale = st == Status::StaleOrForeign;
    // 旧启动项:写明它指向哪里;打开开关会改成当前程序,或直接清理这一项。
    m_trayAutostartNote->setText(stale
        ? qtTrId("注册表里有一条旧的开机启动项：%1。打开开关会改成当前程序。")
              .arg(m_autostart->registeredCommand())
        : QString());
    m_trayAutostartNote->setProperty("janusTone", QStringLiteral("warning"));
    repolish(m_trayAutostartNote);
    m_trayAutostartNote->setVisible(stale);
    m_trayAutostartClear->setVisible(stale);
    if (m_trayAutostartRetry) m_trayAutostartRetry->setVisible(false);
    if (m_trayAutostartSystem) m_trayAutostartSystem->setVisible(false);
}

void SettingsDialog::setAutostartManagerForTest(
    std::unique_ptr<janus::base::AutostartManager> mgr) {
    m_autostart = std::move(mgr);
    refreshAutostartRow();
}

QString SettingsDialog::defaultAppsUri(int winBuild, int ubr) {
    // registeredAppUser 深链官方支持矩阵(learn.microsoft.com
    // launch-default-apps-settings):21H2 22000.1817+、22H2 22621.1555+、
    // 23H2(22631)及以后原生支持。API 拿不到点号后修订,UBR 由调用方从
    // HKLM CurrentVersion\UBR 读取(三轮低1)。未达标回退总页。
    const bool deep = winBuild > 22621
                   || (winBuild == 22621 && ubr >= 1555)
                   || (winBuild == 22000 && ubr >= 1817);
    return deep
        ? QStringLiteral("ms-settings:defaultapps?registeredAppUser=JanusPic")
        : QStringLiteral("ms-settings:defaultapps");
}

void SettingsDialog::setAssocRegistryRootForTest(const QString& root) {
    m_assocRoot = root;
    // 环/组计数以注册表回读为真源(复核修正):换根即重算,防建窗时按
    // 真实 HKCU 算出的计数残留。
    refreshAssocCount();
}

QWidget* SettingsDialog::buildFileAssocPage() {
    // P25 文件关联 + F34 片2:formatCatalog 三分组(常用/现代/RAW,单一
    // 真源)+ 汇总环 + 全选主格式。注册语义不变:HKCU 能力注册进「打开
    // 方式」候选与「默认应用」列表;Windows 10+ 默认受 UserChoice 保护,
    // 程序侧只能注册能力并引导用户在系统 UI 确认。
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("fileAssocPage"));
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;

    // 磁贴默认勾选 = 推荐集(目录主格式组);注册态另读(refreshAssocCount,
    // 缺省空)——推荐勾选不得谎报成已关联。
    const QStringList common = fileassoc::commonFormats();
    const QStringList saved = cfg
        ? cfg->get(QStringLiteral("ui/assoc/extensions"), common).toStringList()
        : common;

    const int fhA = page->fontMetrics().height();

    // ---- 三格式分组(目录序;组头右端挂组计数标签) ----
    const auto groupIcon = [](const QString& id) {
        if (id == QLatin1String("modern")) return QStringLiteral("enhance");
        if (id == QLatin1String("raw")) return QStringLiteral("adjust");
        return QStringLiteral("image");   // common
    };
    QVector<SettingsGroup*> fmtGroups;
    for (const fileassoc::FormatGroup& g : fileassoc::formatCatalog()) {
        auto* grp = new SettingsGroup(g.title, groupIcon(g.id), page);
        grp->setObjectName(QStringLiteral("assocGroup_") + g.id);
        grp->setCardless(true);   // 磁贴自带边框
        grp->setDescription(g.hint);
        auto* cnt = new QLabel(grp);
        cnt->setObjectName(QStringLiteral("assocGroupCount_") + g.id);
        cnt->setProperty("janusRole", QStringLiteral("groupDesc"));
        grp->setHeaderTrailing(cnt);
        m_assocGroupCount.push_back(cnt);

        auto* gridHost = new QWidget(grp);
        auto* grid = new QGridLayout(gridHost);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setSpacing(qMax(6, qRound(fhA * 0.44)));
        // S-SETTINGS 片1:磁贴富卡化——卡对应格式条目(设计 .fmt:勾选框+
        // 格式名+扩展名串),一卡辖多扩展整组通断;objectName 取首扩展名
        // (assoc_jpg 辖 jpg+jpeg),沿旧前缀保测试/工具定位连续性。
        // 设计 auto-fill minmax(186px):页宽下三列,列等伸缩。
        constexpr int kTileCols = 3;
        int i = 0;
        for (const fileassoc::FormatEntry& e : g.entries) {
            auto* tile = new AssocFormatTile(e.name, e.exts, gridHost);
            tile->setObjectName(QStringLiteral("assoc_") + e.exts.first());
            // 旧存档可能只含族内部分扩展(升级前逐扩展勾选):任一在档即视为
            // 选中该族,下次注册按整族写全。
            tile->setChecked(std::any_of(
                e.exts.cbegin(), e.exts.cend(),
                [&saved](const QString& x) { return saved.contains(x); }));
            connect(tile, &QToolButton::toggled, page,
                    [this]() { refreshAssocCount(); });
            m_assocTiles.push_back(tile);
            grid->addWidget(tile, i / kTileCols, i % kTileCols);
            ++i;
        }
        for (int c = 0; c < kTileCols; ++c) grid->setColumnStretch(c, 1);
        grp->addWideRow(gridHost);
        fmtGroups.push_back(grp);
    }

    auto* opsHost = new QWidget(page);
    auto* opsRow = new QHBoxLayout(opsHost);
    opsRow->setContentsMargins(0, 0, 0, 0);
    auto* selAll = new QPushButton(qtTrId("全选"), page);
    selAll->setObjectName(QStringLiteral("assocSelectAll"));
    auto* selNone = new QPushButton(qtTrId("全不选"), page);
    selNone->setObjectName(QStringLiteral("assocSelectNone"));
    auto* selCommon = new QPushButton(qtTrId("全选主格式"), page);
    selCommon->setObjectName(QStringLiteral("assocSelectCommon"));
    m_assocCount = new QLabel(page);
    m_assocCount->setObjectName(QStringLiteral("assocCount"));
    connect(selAll, &QPushButton::clicked, page, [this]() {
        for (AssocFormatTile* t : m_assocTiles) t->setChecked(true);
    });
    connect(selNone, &QPushButton::clicked, page, [this]() {
        for (AssocFormatTile* t : m_assocTiles) t->setChecked(false);
    });
    connect(selCommon, &QPushButton::clicked, page, [this]() {
        // 精确集:主格式全勾,非主格式清掉。条目不跨组,首扩展判归属即判整卡。
        const QStringList c = fileassoc::commonFormats();
        for (AssocFormatTile* t : m_assocTiles)
            t->setChecked(c.contains(t->extensions().first()));
    });
    opsRow->addWidget(selAll);
    opsRow->addWidget(selNone);
    opsRow->addWidget(selCommon);
    opsRow->addStretch(1);
    opsRow->addWidget(m_assocCount);

    // ---- 汇总条(F34 片2):环 + 批量操作行 ----
    m_assocRing = new AssocSummaryRing(page);
    m_assocRing->setObjectName(QStringLiteral("assocSummaryRing"));
    auto* summaryHost = new QWidget(page);
    auto* sumRow = new QHBoxLayout(summaryHost);
    sumRow->setContentsMargins(0, 0, 0, 0);
    sumRow->setSpacing(qRound(fhA * 0.8));
    sumRow->addWidget(m_assocRing);
    sumRow->addWidget(opsHost, 1);

    auto* registerBtn = new QPushButton(qtTrId("注册所选文件类型"), page);
    registerBtn->setObjectName(QStringLiteral("assocRegister"));
    m_assocNote = new QLabel(page);
    m_assocNote->setObjectName(QStringLiteral("assocNote"));
    m_assocNote->setWordWrap(true);
    // 勾选态→(已选, 全量)扩展名对;注册与"设为默认"共用。
    // 片1:卡级勾选展开为整族扩展(注册粒度不变,仍逐扩展)。
    const auto pickedAndAll = [this]() {
        QPair<QStringList, QStringList> r;
        for (AssocFormatTile* t : m_assocTiles) {
            r.second << t->extensions();
            if (t->isChecked()) r.first << t->extensions();
        }
        return r;
    };
    connect(registerBtn, &QPushButton::clicked, page, [this, pickedAndAll]() {
        // HKCU 注册(不触碰系统 UserChoice):打开方式候选 + 默认应用能力清单。
        // 空集是显式语义:未选项同步移除(与「注销所有关联」互补)。
        const auto [picked, all] = pickedAndAll();
        if (!fileassoc::registerFileAssociations(picked, all,
                QDir::toNativeSeparators(QCoreApplication::applicationFilePath()),
                m_assocRoot)) {
            // 复核修正 H2:失败可能已部分写入,环立即回读对账。
            refreshAssocCount();
            m_assocNote->setText(qtTrId(
                "注册失败:无法写入注册表(HKCU),请检查系统策略;部分更改"
                "可能已写入,上方计数已按注册表现状显示。"));
            return;
        }
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/assoc/extensions"), picked);
        refreshAssocCount();   // F34 片2:注册态已变,同步汇总环/组计数
        m_assocNote->setText(qtTrId(
            "已注册 %1 个扩展名类型到「打开方式」候选,并登记到系统「默认应用」"
            "列表。设为默认需在系统设置中确认。").arg(picked.size()));
    });

    auto* defaultsBtn = new QPushButton(
        qtTrId("设为系统默认看图器…"), page);
    defaultsBtn->setObjectName(QStringLiteral("assocOpenSystemDefaults"));
    connect(defaultsBtn, &QPushButton::clicked, page, [this, pickedAndAll]() {
        // F34 片3:改走交接对话框——点击本身零副作用,确认才注册+深链。
        const auto [picked, all] = pickedAndAll();
        if (picked.isEmpty()) {
            // 空集只会打开一个无类型可设的应用页,拦下并引导。
            m_assocNote->setText(qtTrId(
                "请先勾选至少一种格式,再设为系统默认。"));
            return;
        }
        openAssocHandoff(picked);
    });

    // ---- 引导横幅(F34 片3):计数用有效默认探测态,三动作 ----
    m_assocBanner = new AssocOnboardingBanner(page);
    connect(m_assocBanner, &AssocOnboardingBanner::setDefaultRequested, page,
            [this, pickedAndAll]() {
        // 目标集 = 勾选草稿 ∪ 待接管主格式(有效默认非本程序者),保目录序。
        QStringList target = pickedAndAll().first;
        const fileassoc::AssocSummary s =
            fileassoc::computeAssocSummary(target, m_assocProbe);
        for (const QString& e : s.commonNotDefault)
            if (!target.contains(e)) target << e;
        // 片3 复核修正 H1:横幅可能过期(点击瞬间探测态已翻转 + 磁贴全不
        // 选)——空目标绝不进交接(空集注册 = 反向注销全部关联),就地
        // 重探测让横幅自愈。
        if (target.isEmpty()) {
            refreshAssocBanner();
            return;
        }
        openAssocHandoff(target);
    });
    connect(m_assocBanner, &AssocOnboardingBanner::laterRequested, page,
            [this]() {
        s_assocOnboardLater = true;   // 进程级会话态,不落盘
        refreshAssocBanner();
    });
    connect(m_assocBanner, &AssocOnboardingBanner::dismissForeverRequested,
            page, [this]() {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/assoc/onboardDismissed"), true);
        refreshAssocBanner();
    });

    // 片5 警示条(设计 .assoc-note):注册语义与 RAW 只读说明。
    auto* noteBanner = new QFrame(page);
    noteBanner->setObjectName(QStringLiteral("assocNoteBanner"));
    noteBanner->setProperty("janusNoteWarn", true);
    noteBanner->setFrameShape(QFrame::NoFrame);
    {
        auto* bl = new QHBoxLayout(noteBanner);
        bl->setContentsMargins(qRound(fhA * 0.7), qRound(fhA * 0.55),
                               qRound(fhA * 0.7), qRound(fhA * 0.55));
        bl->setSpacing(qRound(fhA * 0.5));
        m_assocNoteIcon = new QLabel(noteBanner);
        m_assocNoteIcon->setAlignment(Qt::AlignTop);
        auto* txt = new QLabel(qtTrId(
            "注册写入当前用户注册表(HKCU),无需管理员权限;设为系统默认"
            "看图器需在 Windows「默认应用」中确认一次。RAW 仅做查看,"
            "不修改原文件。"), noteBanner);
        txt->setWordWrap(true);
        bl->addWidget(m_assocNoteIcon);
        bl->addWidget(txt, 1);
    }

    // ---- 组装(F34 片2):汇总条 → 三格式分组 → 注册到系统 ----
    auto* summaryGroup = new SettingsGroup(
        qtTrId("关联状态"), QStringLiteral("check"), page);
    summaryGroup->setCardless(true);
    summaryGroup->setDescription(qtTrId(
        "环形进度为已注册到系统的扩展名数;勾选磁贴选择要注册的格式族。"));
    summaryGroup->addWideRow(summaryHost);

    auto* registerGroup = new SettingsGroup(
        qtTrId("注册到系统"), QStringLiteral("check"), page);
    registerGroup->addRow(qtTrId("注册所选格式"),
        qtTrId("写入当前用户注册表(HKCU),不改系统默认。"), registerBtn);
    registerGroup->addRow(qtTrId("设为系统默认看图器"),
        qtTrId("先登记程序信息(HKCU),再打开系统「默认应用」由你确认。"),
        defaultsBtn);
    // F34 片4:注销(便携分发无安装器,卸载清理落为应用内动作)。
    auto* unregisterBtn = new QPushButton(qtTrId("注销所有关联"), page);
    unregisterBtn->setObjectName(QStringLiteral("assocUnregisterAll"));
    connect(unregisterBtn, &QPushButton::clicked, page, [this]() {
        // 与注册对称:清 ProgId/能力清单/注册指针与逐扩展候选自有值,
        // 不碰他程序关联;bool = 注册表回读确认全部移除。
        if (!fileassoc::unregisterAllAssociations(m_assocRoot)) {
            m_assocNote->setText(qtTrId(
                "注销失败:部分注册表项无法移除,请检查系统策略。"));
            refreshAssocCount();   // 可能部分移除,环回读现状
            return;
        }
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/assoc/extensions"), QStringList{});
        // 确认轮修正(低):磁贴勾选草稿一并清空——注销后仍显示「已选 N」
        // 会误导为关联仍在,且一键就能原样重注册,不符合注销意图。
        for (AssocFormatTile* t : m_assocTiles) {
            QSignalBlocker b(t);   // 逐卡 toggled 重算无谓,末尾统一刷新
            t->setChecked(false);
        }
        refreshAssocCount();   // 注册事实清零 → 环/组/已选计数归零
        m_assocNote->setText(qtTrId(
            "已注销全部文件关联;「打开方式」候选与「默认应用」登记已移除。"));
    });
    registerGroup->addRow(qtTrId("注销所有关联"),
        qtTrId("移除全部注册项(HKCU),不影响其他程序的关联。"),
        unregisterBtn);
    registerGroup->addWideRow(m_assocNote);
    registerGroup->addWideRow(noteBanner);

    auto* lay = makePageLayout(page);
    lay->addWidget(m_assocBanner);   // F34 片3:引导横幅置顶
    addGroup(lay, summaryGroup);
    for (auto* g : fmtGroups) addGroup(lay, g);
    addGroup(lay, registerGroup);
    lay->addStretch(1);
    refreshAssocCount();
    refreshAssocBanner();
    return wrapSettingsPage(page);
}

// F34 片3:横幅可见性三闸——持久「不再提示」> 会话「稍后」> 有效默认
// 探测(全部主格式已是本程序默认时自动消失)。计数用探测态而非注册/
// 勾选态:已设默认后不得反复提示(路线图风险②)。
void SettingsDialog::refreshAssocBanner() {
    if (!m_assocBanner) return;
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const bool dismissed = cfg
        && cfg->get(QStringLiteral("ui/assoc/onboardDismissed"), false).toBool();
    if (dismissed || s_assocOnboardLater) {
        m_assocBanner->hide();
        return;
    }
    // selected 入参只影响注册计数,横幅只用 commonNotDefault(探测态)。
    const fileassoc::AssocSummary s =
        fileassoc::computeAssocSummary(QStringList{}, m_assocProbe);
    // 确认轮修正(低):待接管集是扩展名粒度,横幅文案却说「N 种常用图片
    // 格式」——JPEG 双扩展会被数成 2。聚合到格式族口径(公共 helper,主窗
    // 首运行提示同源),单位与文案一致。
    m_assocBanner->setPendingCount(
        fileassoc::pendingFamilyCount(s.commonNotDefault));
}

void SettingsDialog::openAssocHandoff(const QStringList& formats) {
    // 片1 复核修正(中1):统一入口过族闭包——横幅待接管集按扩展名粒度,
    // 可能只点名族内一员(如 .jpg 非默认而 .jpeg 已默认);注册器是精确集
    // 语义,部分族集合会把族内既有关联拆掉。闭包后芯片/注册/config/卡勾选
    // 全用同一集合(磁贴路径本就整族展开,闭包幂等)。
    const QStringList closed = fileassoc::familyClosure(formats);
    if (closed.isEmpty()) {   // 纵深防御(H1):任何调用方都不得空集交接
        refreshAssocBanner();
        return;
    }
    if (!m_assocHandoff) {
        m_assocHandoff = new DefaultAppsHandoffDialog(this);
        connect(m_assocHandoff, &QDialog::accepted, this, [this]() {
            confirmAssocHandoff(m_assocHandoff->formats());
        });
    }
    m_assocHandoff->setFormats(closed);
    m_assocHandoff->open();   // 窗口模态、非阻塞(测试可驱动子控件)
}

void SettingsDialog::confirmAssocHandoff(const QStringList& formats) {
    // 终闸(H1):空集注册会把 allFormats 全部移除 = 静默注销,交接确认
    // 路径永不放行(显式注销走专用按钮)。
    if (formats.isEmpty()) {
        m_assocNote->setText(qtTrId(
            "没有可注册的格式,已取消交接。"));
        refreshAssocBanner();
        return;
    }
    // 先确保能力注册(未注册时系统列表里根本没有本程序),再开默认应用页;
    // UserChoice 受系统保护,由用户在系统 UI 确认(交接对话框已说明)。
    if (!fileassoc::registerFileAssociations(formats, fileassoc::allFormats(),
            QDir::toNativeSeparators(QCoreApplication::applicationFilePath()),
            m_assocRoot)) {
        // 复核修正 H2:register 允许部分写入后失败——环/组计数立即回读
        // 对账,不留幽灵状态;文案讲明现状口径。
        refreshAssocCount();
        m_assocNote->setText(qtTrId(
            "注册失败:无法写入注册表(HKCU),请检查系统策略;部分更改"
            "可能已写入,上方计数已按注册表现状显示。"));
        return;
    }
    // 磁贴勾选与 config 同步为本次注册集(横幅路径可能超出勾选草稿);
    // 持久化防"注册表已写、下次打开勾选回旧值"。片1:族内任一扩展在集即勾卡
    // (横幅待接管集按扩展粒度,可能只点名族内一员)。
    for (AssocFormatTile* t : m_assocTiles) {
        const QStringList exts = t->extensions();
        t->setChecked(std::any_of(
            exts.cbegin(), exts.cend(),
            [&formats](const QString& x) { return formats.contains(x); }));
    }
    if (auto* c = m_ctx ? m_ctx->config() : nullptr)
        c->set(QStringLiteral("ui/assoc/extensions"), formats);
    refreshAssocCount();   // 注册态已变,同步汇总环/组计数
    const auto hostShell = platform::resolveShellService<janus::spi::IHostShellService>(
        &UiShellRegistry::hostShellService,
        &UiShellRegistry::setHostShellService,
        &platform::createDefaultHostShellService);
    //
    //
    //
    //
    //
    if (!hostShell || !hostShell->openDefaultAppsSettings({})) {
        m_assocNote->setText(qtTrId(
            "已注册 %1 个扩展名类型,但无法打开系统设置;请前往 设置→应用→"
            "默认应用,选择 JanusPic。").arg(formats.size()));
        return;
    }
    // 覆盖可能残留的旧注册文案(本次注册数与上次可能不同)。
    m_assocNote->setText(qtTrId(
        "已注册 %1 个扩展名类型,请在系统「默认应用」中选择 JanusPic。")
                             .arg(formats.size()));
    emit statusToastRequested(qtTrId(
        "已打开系统「默认应用」,选择 JanusPic 即完成默认设置"));
}

void SettingsDialog::setDefaultProbeForTest(
    std::function<bool(const QString&)> probe) {
    m_assocProbe = std::move(probe);
    refreshAssocBanner();
}

void SettingsDialog::resetAssocOnboardSessionForTest() {
    s_assocOnboardLater = false;
}

void SettingsDialog::refreshAssocCount() {
    if (!m_assocCount) return;
    // 片1:计数口径 = 格式卡(设计「已选 9 / 14」按格式);环/组计数按注册表
    // 扩展名事实。复核修正(低1):两种单位并存,可见文案与无障碍描述都
    // 显式标注单位,不再统称「格式」。
    int n = 0;
    for (AssocFormatTile* t : m_assocTiles)
        if (t->isChecked()) ++n;
    m_assocCount->setText(qtTrId("已选 %1 / %2 个格式族")
                              .arg(n).arg(m_assocTiles.size()));
    // F34 片2(复核修正 High):汇总环/组计数由注册表回读驱动(注册事实),
    // 不读 config——部分写入失败、config 缺失/残留、外部改动关联时,config
    // 快照会与注册表背离而让环说谎;config 仅作勾选草稿来源。
    const fileassoc::AssocSummary s = fileassoc::computeAssocSummary(
        fileassoc::registeredExtensions(m_assocRoot), nullptr);
    if (m_assocRing) m_assocRing->setSummary(s.registered, s.total);
    const auto& cat = fileassoc::formatCatalog();
    for (int i = 0; i < m_assocGroupCount.size()
                 && i < int(s.perGroupRegistered.size()); ++i)
        m_assocGroupCount[i]->setText(
            qtTrId("已关联 %1 / %2 个扩展名")
                .arg(s.perGroupRegistered[i])
                .arg(cat[size_t(i)].exts.size()));
}

QWidget* SettingsDialog::buildKeysPage() {
    if (!m_ctx || !m_ctx->commands()) return nullptr;
    bool found = false;
    for (const auto& c : m_ctx->commands()->all())
        if (c.id == QLatin1String(kKeybindingsCommandId)) { found = true; break; }
    if (!found) return nullptr;
    auto* cfg = m_ctx->config();
    // 管理器自己的生效按键:用户改过(keybindings/overrides/<id>,空 = 解绑)优先于声明值。
    QString managerKeys;
    for (const auto& c : m_ctx->commands()->all())
        if (c.id == QLatin1String(kKeybindingsCommandId)) managerKeys = c.shortcut;
    if (cfg) {
        const QVariant over = cfg->get(QStringLiteral("keybindings/overrides/")
                                       + QLatin1String(kKeybindingsCommandId));
        if (over.isValid()) managerKeys = over.toString();
    }
    managerKeys = QKeySequence::fromString(managerKeys).toString(QKeySequence::NativeText);
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("keysPage"));

    // 截图全局快捷键直接在「快捷键」页可开关、选预设或自定义录制，并与「托盘与后台」及快捷键管理器实时联动。
    m_keysShotGlobalHotkey = new JanusSwitch(page);
    m_keysShotGlobalHotkey->setObjectName(QStringLiteral("keysScreenshotGlobalHotkey"));
    m_keysShotGlobalHotkey->setChecked(
        !cfg || cfg->get(QStringLiteral("screenshot/globalHotkeyEnabled"), true).toBool());
    connect(m_keysShotGlobalHotkey, &QCheckBox::toggled, page, [this](bool on) {
        applyScreenshotGlobalHotkeyEnabled(on);
    });

    m_keysShotHotkeyPreset = new QComboBox(page);
    m_keysShotHotkeyPreset->setObjectName(QStringLiteral("keysScreenshotHotkeyPreset"));
    m_keysShotHotkeyPreset->setAccessibleName(qtTrId("全局截图快捷键组合"));
    auto* keysRecordBtn = new ScreenshotHotkeyRecordButton(
        QStringLiteral("keysScreenshotHotkeyRecordBtn"), page);
    m_keysShotHotkeyRecordBtn = keysRecordBtn;
    m_keysShotHotkeyHint = new QLabel(page);
    m_keysShotHotkeyHint->setObjectName(QStringLiteral("keysScreenshotHotkeyHint"));
    m_keysShotHotkeyHint->setWordWrap(true);
    m_keysShotHotkeyHint->setProperty("janusRole", QStringLiteral("noteAccent"));
    m_keysShotHotkeyHint->hide();
    populateScreenshotPresetCombo(m_keysShotHotkeyPreset, resolveConfiguredScreenshotHotkey(cfg));
    m_keysShotHotkeyPreset->setEnabled(m_keysShotGlobalHotkey->isChecked());
    m_keysShotHotkeyRecordBtn->setEnabled(m_keysShotGlobalHotkey->isChecked());

    connect(m_keysShotHotkeyPreset, qOverload<int>(&QComboBox::currentIndexChanged), page, [this](int) {
        const QString data = m_keysShotHotkeyPreset->currentData().toString();
        if (data != QLatin1String("custom"))
            applyScreenshotHotkeyText(data);
    });
    keysRecordBtn->onRecordingStateChanged = [this](bool active) {
        setScreenshotHotkeyCaptureSuspended(active);
    };
    keysRecordBtn->onRejected = [this](const QString& reason) {
        setScreenshotHotkeyHint(reason, QStringLiteral("danger"));
    };
    keysRecordBtn->onRecorded = [this, keysRecordBtn](const QString& portableText) {
        applyScreenshotHotkeyText(portableText, keysRecordBtn);
    };

    auto* shotKeysGroup = new SettingsGroup(
        qtTrId("截图快捷键"), QStringLiteral("screenshot"), page);
    shotKeysGroup->setProperty("janusNoReset", true);
    shotKeysGroup->addRow(qtTrId("全局截图快捷键"),
        qtTrId("任意窗口或后台驻留时零闪烁一键拉起截图。"),
        m_keysShotGlobalHotkey);
    QWidget* keysComboRow = shotKeysGroup->addRow(qtTrId("截图按键组合"),
        qtTrId("可选择常用预设，或点击「自定义录制…」按下任意组合键；滚动长截图与剪贴板贴图可在下方快捷键管理器中修改。"),
        controlBox(page, {m_keysShotHotkeyPreset, m_keysShotHotkeyRecordBtn}));
    if (keysComboRow && keysComboRow->layout() && keysComboRow->layout()->count() > 0) {
        if (auto* labelsLay = qobject_cast<QVBoxLayout*>(keysComboRow->layout()->itemAt(0)->layout()))
            labelsLay->addWidget(m_keysShotHotkeyHint);
    }

    auto* btn = new QPushButton(qtTrId("打开…"), page);
    btn->setObjectName(QStringLiteral("keysOpenManager"));
    btn->setProperty("janusPrimary", true);
    btn->setAutoDefault(false);
    connect(btn, &QPushButton::clicked, this, [this] {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->trigger(QString::fromLatin1(kKeybindingsCommandId));
    });
    // ---- 片2:行式分组(设计 快捷键 页;完整编辑器在独立管理器) ----
    auto* keysGroup = new SettingsGroup(
        qtTrId("快捷键管理"), QStringLiteral("type"), page);
    keysGroup->setProperty("janusNoReset", true);
    keysGroup->addRow(qtTrId("打开快捷键管理器"),
        qtTrId("集中查看、搜索并重新绑定全部命令的按键。"),
        managerKeys.isEmpty() ? static_cast<QWidget*>(btn)
                              : controlBox(page, {keyCaps(page, managerKeys), btn}));
    m_commonKeysGroup = new SettingsGroup(qtTrId("常用快捷键"), {}, page);
    m_commonKeysGroup->setProperty("janusNoReset", true);
    m_commonKeysGroup->setDescription(qtTrId("在快捷键管理器里修改"));
    m_commonKeysGroup->hide();   // MainWindow 注入真实绑定后才出现
    auto* lay = makePageLayout(page);
    addGroup(lay, shotKeysGroup);
    addGroup(lay, keysGroup);
    addGroup(lay, m_commonKeysGroup);
    lay->addStretch(1);
    return wrapSettingsPage(page);
}

void SettingsDialog::setCommonShortcuts(const QList<QPair<QString, QString>>& items) {
    if (!m_commonKeysGroup || items.isEmpty()) return;
    for (const auto& item : items)
        m_commonKeysGroup->addRow(item.first, {}, keyCaps(m_commonKeysGroup, item.second));
    m_commonKeysGroup->show();
}

void SettingsDialog::setViewerState(int size, bool hud, bool strip) {
    // 初值注入:屏蔽信号,不触发 viewer-state 发射(主题在 ctor 已从服务读取)。
    QSignalBlocker bs(m_thumbSize);
    QSignalBlocker bh(m_hudDefault);
    QSignalBlocker bt(m_thumbStrip);
    m_thumbSize->setValue(size);
    m_thumbSizeLabel->setText(QString::number(m_thumbSize->value()));
    m_hudDefault->setChecked(hud);
    m_thumbStrip->setChecked(strip);
}
QWidget* SettingsDialog::buildPrintPage() {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("printPage"));
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;

    // 读当前设置页默认值（缺键回退出厂 Options{}，含钳制）。
    const PrintPreviewDialog::Options def =
        cfg ? loadPrintOptions(*cfg, QStringLiteral("print/default/"))
            : PrintPreviewDialog::Options{};

    // 纸张下拉：名称须与 PrintPreviewDialog::papers() 同步，数量 = kPaperCount。
    static const QStringList kPaperNames{
        QStringLiteral("A2"), QStringLiteral("A3"), QStringLiteral("A4"),
        QStringLiteral("A5"), QStringLiteral("Letter"), QStringLiteral("Legal"),
        QStringLiteral("4×6″"), QStringLiteral("5×7″")};
    Q_ASSERT(kPaperNames.size() == PrintPreviewDialog::kPaperCount);
    m_printPaper = new QComboBox(page);
    m_printPaper->setObjectName(QStringLiteral("printDefaultPaper"));
    m_printPaper->addItems(kPaperNames);
    {
        QSignalBlocker b(m_printPaper);
        m_printPaper->setCurrentIndex(
            qBound(0, def.paperIndex, PrintPreviewDialog::kPaperCount - 1));
    }
    connect(m_printPaper, &QComboBox::currentIndexChanged, page, [this](int i) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("print/default/paperIndex"), i);
    });
    // B10-09 方向(纵向 / 横向):打印预览的初始方向。
    m_printOrientation = new SegmentedControl(page);
    m_printOrientation->setObjectName(QStringLiteral("printDefaultOrientation"));
    m_printOrientation->setSegments({qtTrId("纵向"), qtTrId("横向")});
    {
        QSignalBlocker b(m_printOrientation);
        m_printOrientation->setCurrentIndex(def.landscape ? 1 : 0);
    }
    connect(m_printOrientation, &SegmentedControl::currentIndexChanged, page, [this](int i) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("print/default/landscape"), i == 1);
    });

    // 页边距四向（mm，0–60，存 double 与序列化一致）。设计 .mrg 是裸数字
    // 输入框(inputmode=numeric,无步进按钮):QLineEdit+整数校验器对齐,
    // 原 QSpinBox 的上下箭头下场。setText 不过校验器(Qt 语义),处理器
    // 自守 0–60;最近有效值存 janusLastGood,供失焦空值回填。
    const auto makeMarginEdit = [this, page](const QString& objName, int initial,
                                             const QString& key) {
        auto* edit = new QLineEdit(page);
        edit->setObjectName(objName);
        edit->setValidator(new StrictIntValidator(0, 60, edit));
        edit->setAlignment(Qt::AlignHCenter);
        // 复核修正(中2):补 QSpinBox 原生的数字键盘提示,虚拟键盘环境
        // 弹数字面板(设计 inputmode=numeric)。
        edit->setInputMethodHints(Qt::ImhDigitsOnly);
        // 设计 .mrg input 宽 54px(字高≈16.5):按字高比例派生,不写死。
        edit->setFixedWidth(qRound(page->fontMetrics().height() * 3.3));
        const int v0 = qBound(0, initial, 60);
        edit->setText(edit->locale().toString(v0));
        edit->setProperty("janusLastGood", v0);
        edit->installEventFilter(this);   // 失焦空值回填(eventFilter)
        connect(edit, &QLineEdit::textChanged, page,
                [this, key, edit](const QString& t) {
            bool ok = false;
            const int v = marginTextToInt(edit, t, &ok);
            if (!ok || v < 0 || v > 60) return;   // 空/越界不落库
            edit->setProperty("janusLastGood", v);
            if (auto* c = m_ctx ? m_ctx->config() : nullptr)
                c->set(key, double(v));
        });
        // 回车/有效值离焦归一显示("007"→"7",对齐原 QSpinBox 行为);
        // 同文本 setText 不发 textChanged,不会二次落库。
        connect(edit, &QLineEdit::editingFinished, page, [edit] {
            bool ok = false;
            const int v = marginTextToInt(edit, edit->text(), &ok);
            if (ok) edit->setText(edit->locale().toString(v));
        });
        return edit;
    };
    m_printMarginTop = makeMarginEdit(QStringLiteral("printDefaultMarginTop"),
        qRound(def.marginTop), QStringLiteral("print/default/marginTop"));
    m_printMarginBottom = makeMarginEdit(QStringLiteral("printDefaultMarginBottom"),
        qRound(def.marginBottom), QStringLiteral("print/default/marginBottom"));
    m_printMarginLeft = makeMarginEdit(QStringLiteral("printDefaultMarginLeft"),
        qRound(def.marginLeft), QStringLiteral("print/default/marginLeft"));
    m_printMarginRight = makeMarginEdit(QStringLiteral("printDefaultMarginRight"),
        qRound(def.marginRight), QStringLiteral("print/default/marginRight"));

    // 片5 四向联动锁(设计 .mlock,默认开):锁开时改一向即同步四向;被同步
    // 的输入框经各自 textChanged 连接写各自的键。防重入护栏挡联动级联。
    m_printLock = new QToolButton(page);
    m_printLock->setObjectName(QStringLiteral("printMarginLock"));
    m_printLock->setProperty("janusLockBtn", true);
    m_printLock->setCheckable(true);
    // Codex 复核修正(高1):与打印预览同口径——加载值四向相等才默认联动,
    // 否则关闭,防首次编辑把非对称持久默认值误拉平(按 spin 取整口径比较)。
    m_printLock->setChecked(
        qRound(def.marginTop) == qRound(def.marginBottom)
        && qRound(def.marginTop) == qRound(def.marginLeft)
        && qRound(def.marginTop) == qRound(def.marginRight));
    m_printLock->setToolTip(qtTrId("四向联动"));
    m_printLock->setAccessibleName(qtTrId("边距四向联动"));
    connect(m_printLock, &QToolButton::toggled, this,
            [this](bool) { retintNavIcons(); });   // 换 lock/unlock 图标
    const auto hookMarginSync = [this, page](QLineEdit* src) {
        connect(src, &QLineEdit::textChanged, page,
                [this, src](const QString& t) {
            bool ok = false;
            const int v = marginTextToInt(src, t, &ok);
            if (!ok || v < 0 || v > 60) return;   // 空/越界态不联动
            if (!m_printLock || !m_printLock->isChecked()) return;
            if (m_marginSyncGuard) return;
            m_marginSyncGuard = true;
            for (QLineEdit* e : {m_printMarginTop, m_printMarginBottom,
                                 m_printMarginLeft, m_printMarginRight})
                if (e && e != src) e->setText(t);
            m_marginSyncGuard = false;
        });
    };
    hookMarginSync(m_printMarginTop);
    hookMarginSync(m_printMarginBottom);
    hookMarginSync(m_printMarginLeft);
    hookMarginSync(m_printMarginRight);

    // 默认份数(1–99)。片6:设计 .pstep 步进器(内核仍 QSpinBox,契约不变)。
    auto* copiesStepper = new JanusStepper(page);
    copiesStepper->setObjectName(QStringLiteral("printCopiesStepper"));
    m_printCopies = copiesStepper->spinBox();
    m_printCopies->setObjectName(QStringLiteral("printDefaultCopies"));
    m_printCopies->setRange(1, 99);
    { QSignalBlocker b(m_printCopies); m_printCopies->setValue(qBound(1, def.copies, 99)); }
    connect(m_printCopies, qOverload<int>(&QSpinBox::valueChanged), page, [this](int v) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("print/default/copies"), v);
    });

    // ---- B10-09 打印页:默认纸张(纸张 + 方向)/ 页边距(纸面示意 + 四向 + 联动 + 预设)/ 份数 ----
    const int fh2 = page->fontMetrics().height();
    auto* preview = new PrintMarginPreview(page);
    preview->setObjectName(QStringLiteral("printMarginPreview"));
    preview->setAccessibleName(qtTrId("页边距示意"));
    m_printPreview = preview;
    const auto refreshPreview = [this, preview] {
        QSizeF mm = paperMm(m_printPaper ? m_printPaper->currentIndex() : 2);
        if (m_printOrientation && m_printOrientation->currentIndex() == 1) mm.transpose();
        preview->setPaper(mm);
        const auto val = [](QLineEdit* e) { return e ? e->property("janusLastGood").toDouble() : 12.0; };
        preview->setMargins(QMarginsF(val(m_printMarginLeft), val(m_printMarginTop),
                                      val(m_printMarginRight), val(m_printMarginBottom)));
    };
    connect(m_printPaper, &QComboBox::currentIndexChanged, preview, refreshPreview);
    connect(m_printOrientation, &SegmentedControl::currentIndexChanged, preview, refreshPreview);
    for (QLineEdit* e : {m_printMarginTop, m_printMarginBottom, m_printMarginLeft, m_printMarginRight})
        connect(e, &QLineEdit::textChanged, preview, refreshPreview);

    auto* marginsHost = new QFrame(page);
    marginsHost->setProperty("janusSettingsCard", true);
    auto* marginsRow = new QHBoxLayout(marginsHost);
    marginsRow->setContentsMargins(qRound(fh2 * 0.9), qRound(fh2 * 0.9), qRound(fh2 * 0.9), qRound(fh2 * 0.9));
    marginsRow->setSpacing(qRound(fh2 * 1.55));
    marginsRow->addWidget(preview, 0, Qt::AlignVCenter);
    auto* sides = new QGridLayout;
    sides->setHorizontalSpacing(qRound(fh2 * 0.66));
    sides->setVerticalSpacing(qRound(fh2 * 0.55));
    const auto marginCell = [page, sides](QLineEdit* edit, const QString& name, int row, int col) {
        auto* tag = new QLabel(name, page);
        tag->setProperty("janusRole", QStringLiteral("rowDesc"));
        tag->setBuddy(edit);
        // 复核修正(中1):单位入无障碍名——后缀已摘,持焦读屏否则只报裸数。
        edit->setAccessibleName(name + qtTrId("边距(毫米)"));
        sides->addWidget(tag, row, col * 2);
        sides->addWidget(edit, row, col * 2 + 1);
    };
    marginCell(m_printMarginTop,    qtTrId("上"), 0, 0);
    marginCell(m_printMarginBottom, qtTrId("下"), 0, 1);
    marginCell(m_printMarginLeft,   qtTrId("左"), 1, 0);
    marginCell(m_printMarginRight,  qtTrId("右"), 1, 1);
    marginsRow->addLayout(sides);
    auto* side = new QVBoxLayout;
    side->setSpacing(qRound(fh2 * 0.45));
    m_printLock->setText(qtTrId("四边联动"));
    m_printLock->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    side->addWidget(m_printLock, 0, Qt::AlignLeft);
    // 预设:窄 5 / 标准 10 / 宽 20 mm,一键写四边。
    auto* presets = new QHBoxLayout;
    presets->setSpacing(qRound(fh2 * 0.3));
    const struct { const char* name; int mm; } kPresets[] = {
        {QT_TRID_NOOP("窄"), 5}, {QT_TRID_NOOP("标准"), 10}, {QT_TRID_NOOP("宽"), 20}};
    for (const auto& preset : kPresets) {
        auto* b = new QPushButton(qtTrId("%1 %2").arg(qtTrId(preset.name)).arg(preset.mm), page);
        b->setObjectName(QStringLiteral("printMarginPreset%1").arg(preset.mm));
        b->setProperty("janusToolFlat", QStringLiteral("muted"));
        b->setAccessibleName(qtTrId("四边 %1 毫米").arg(preset.mm));
        b->setAutoDefault(false);
        const int mm = preset.mm;
        connect(b, &QPushButton::clicked, this, [this, mm] {
            for (QLineEdit* e : {m_printMarginTop, m_printMarginBottom, m_printMarginLeft, m_printMarginRight})
                if (e) e->setText(e->locale().toString(mm));
            flashSaved();
        });
        presets->addWidget(b);
    }
    presets->addStretch(1);
    side->addLayout(presets);
    side->addStretch(1);
    marginsRow->addLayout(side, 1);
    refreshPreview();

    auto* paperGroup = new SettingsGroup(
        qtTrId("默认纸张"), QStringLiteral("print"), page);
    paperGroup->setDescription(qtTrId("打印预览的初始值；每次打印仍可在预览里改"));
    paperGroup->addRow(qtTrId("纸张"), {}, m_printPaper);
    paperGroup->addRow(qtTrId("方向"), {}, m_printOrientation);
    auto* marginGroup = new SettingsGroup(qtTrId("页边距"), {}, page);
    marginGroup->setCardless(true);
    marginGroup->addWideRow(marginsHost);
    auto* copiesGroup = new SettingsGroup(qtTrId("份数"), {}, page);
    copiesGroup->addRow(qtTrId("默认份数"), {}, copiesStepper);

    auto* lay = makePageLayout(page);
    addGroup(lay, paperGroup);
    addGroup(lay, marginGroup);
    addGroup(lay, copiesGroup);
    lay->addStretch(1);
    return wrapSettingsPage(page);
}

void SettingsDialog::applyThemeByMode() {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    if (cfg) {
        cfg->set(QStringLiteral("ui/theme/followMode"), true);
        cfg->set(QStringLiteral("ui/theme/followSystem"), false);
    }
    const QString storedId =
        cfg ? cfg->get(QStringLiteral("ui/usageMode")).toString() : QString();
    const auto customModes = cfg
        ? CustomUsageModeStore::fromVariant(cfg->get(QStringLiteral("ui/customUsageModes")))
        : QList<CustomUsageMode>{};
    if (auto* ts = (m_ctx && m_ctx->services())
            ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr)
        ts->setMode(themeForStoredUsageMode(storedId, customModes));
}

void SettingsDialog::restoreDefaults(const QString& pageObjectName) {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    // B10-10:空 = 全部页;否则只动那一页的键(各页键互不交叉)。
    const auto page = [&pageObjectName](const char* name) {
        return pageObjectName.isEmpty() || pageObjectName == QLatin1String(name);
    };

    if (page("appearancePage")) {
    // 主题 → 跟随使用模式(默认,经服务即时生效);单选 UI 无论有无主题服务都同步,
    // 否则无服务场景下键已写回而 UI 仍显示旧选择(Codex 低级项)。
    if (m_themeByMode) { QSignalBlocker b(m_themeByMode); m_themeByMode->setChecked(true); }
    applyThemeByMode();
    if (cfg) {
        cfg->set(QStringLiteral("ui/appearance/fontScale"), 100);
        cfg->set(QStringLiteral("ui/appearance/statusBar"), true);
        cfg->set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("bottom"));
        cfg->set(QStringLiteral("ui/appearance/checkerboard"), false);
        cfg->set(QStringLiteral("ui/display/iccEnabled"), true);
        cfg->set(QStringLiteral("ui/display/hdrToneMap"), true);
        cfg->set(QStringLiteral("ui/display/hdrToneMapMode"), QStringLiteral("aces"));
    }
    // 视图态 → 默认:setViewerState 同步 UI(blocked,更新标签,不发信号),随后各发一次交 MainWindow 应用
    setViewerState(96, false, true);
    emit thumbnailSizeChanged(96);
    emit hudDefaultChanged(false);
    emit thumbStripVisibleChanged(true);
    if (m_fontScale) {
        m_fontScale->setValue(100);   // 不阻塞:valueChanged 刷新标签并启动防抖表
        // 写键在上面、发信号在下面由本函数显式完成;同步已提交值并停表,
        // 防止防抖到期后按旧值二次提交/二次发射。
        if (m_fontScaleCommitTimer) m_fontScaleCommitTimer->stop();
        m_fontScaleCommitted = 100;
    }
    if (m_statusBarVisible) { QSignalBlocker b(m_statusBarVisible); m_statusBarVisible->setChecked(true); }
    if (m_thumbAreaSeg)   { QSignalBlocker b(m_thumbAreaSeg);   m_thumbAreaSeg->setCurrentIndex(0); }
    if (m_checkerboard)   { QSignalBlocker b(m_checkerboard);   m_checkerboard->setChecked(false); }
    if (m_displayIcc)     { QSignalBlocker b(m_displayIcc);     m_displayIcc->setChecked(true); }
    if (m_hdrToneMap)     { QSignalBlocker b(m_hdrToneMap);     m_hdrToneMap->setChecked(true); }
    if (m_hdrToneMapMode) {
        QSignalBlocker b(m_hdrToneMapMode);
        m_hdrToneMapMode->setCurrentIndex(0);
        m_hdrToneMapMode->setEnabled(true);
    }
    emit fontScalePercentChanged(100);
    emit statusBarVisibleChanged(true);
    emit thumbStripAreaChanged(Qt::BottomDockWidgetArea);
    emit checkerboardChanged(false);
    emit displayColorChanged();
    }

    if (page("perfPage")) {
    // 内存 → balanced(256/32):显式写 config + 应用 + 同步 UI
    if (cfg) {
        cfg->set(QStringLiteral("memory/preset"), QStringLiteral("balanced"));
        cfg->set(QStringLiteral("memory/cacheBudgetMB"), 256);
        cfg->set(QStringLiteral("memory/maxFrameMP"), 32);
    }
    if (m_ctx && m_ctx->document())
        m_ctx->document()->setCacheBudget(
            qint64(256) * 1048576, qint64(32) * janus::core::kFrameBudgetBytesPerMegapixel);
    if (m_memPresetSeg) { QSignalBlocker b(m_memPresetSeg); m_memPresetSeg->setCurrentIndex(1); }
    if (m_memBudget)  { QSignalBlocker b(m_memBudget);  m_memBudget->setValue(256); m_memBudget->setEnabled(false); }
    if (m_memMaxMp)   { QSignalBlocker b(m_memMaxMp);   m_memMaxMp->setValue(32);   m_memMaxMp->setEnabled(false); }
    if (cfg) {
        cfg->set(QStringLiteral("perf/decodeThreads"), 2);
        cfg->set(QStringLiteral("perf/rawFullDecode"), false);
        cfg->set(QStringLiteral("perf/gpuCanvas"), false);   // 片8:默认软件视口
        cfg->set(QStringLiteral("perf/gpuColorPipeline"), false);
        cfg->set(QStringLiteral("ui/perf/prefetchNeighbors"), 1);
    }
    // 片7:滑杆不 block——值标签在同一连接里刷新;键已在上面写入,处理器
    // 重写同值幂等(prefetch 有变化时经处理器发信号,替代原显式发射)。
    if (m_decodeThreads)  m_decodeThreads->setValue(2);
    if (m_gpuCanvas)        { QSignalBlocker b(m_gpuCanvas);        m_gpuCanvas->setChecked(false); }
    if (m_gpuColorPipeline) { QSignalBlocker b(m_gpuColorPipeline); m_gpuColorPipeline->setChecked(false); m_gpuColorPipeline->setEnabled(false); }
    if (m_gpuRestartRow)    m_gpuRestartRow->setVisible(m_gpuInitial || m_gpuColorInitial);
    if (m_rawSeg)         { QSignalBlocker b(m_rawSeg);         m_rawSeg->setCurrentIndex(0); }
    if (m_prefetch)       m_prefetch->setValue(1);
    }

    if (page("generalPage")) {
    // 安全另存 → all(显式写 + 同步 UI)
    if (cfg) cfg->set(QStringLiteral("ui/safeSaveStrategy"), QStringLiteral("all"));
    if (m_safeSeg) { QSignalBlocker b(m_safeSeg); m_safeSeg->setCurrentIndex(0); }
    if (cfg) {
        cfg->set(QStringLiteral("ui/general/restoreSession"), true);
        // 片2:启动三选/启动文件夹随恢复默认复位。
        cfg->set(QStringLiteral("ui/general/startupMode"),
                 QStringLiteral("restore"));
        cfg->set(QStringLiteral("ui/general/startupFolder"), QString());
        cfg->set(QStringLiteral("ui/general/singleInstance"), true);
        cfg->set(QStringLiteral("ui/general/wheelNavigates"), false);   // 默认滚轮=缩放
        cfg->set(QStringLiteral("ui/general/wrapAround"), true);
        cfg->set(QStringLiteral("ui/viewer/lockZoom"), true);
        cfg->set(QStringLiteral("ui/viewer/lockPan"), true);
        cfg->set(QStringLiteral("ui/viewer/upscaleSmall"), false);
        cfg->set(QStringLiteral("ui/viewer/perImageView"), true);
        cfg->set(QStringLiteral("ui/slideshow/intervalSec"), 5);
        cfg->set(QStringLiteral("ui/general/deleteMode"), QStringLiteral("trash"));
        cfg->set(QStringLiteral("ui/general/confirmOverwrite"), true);
        cfg->set(QStringLiteral("ui/general/confirmTrash"), true);
        cfg->set(QStringLiteral("update/checkOnLaunch"), false);
        cfg->set(QStringLiteral("update/silentAutoStage"), true);
        cfg->set(QStringLiteral("ui/general/language"), QStringLiteral("system"));
    }
    if (m_startupMode) {   // 片2:回「恢复上次的图片」并停用文件夹行
        QSignalBlocker b(m_startupMode);
        m_startupMode->setCurrentIndex(0);
        if (m_startupFolder) {
            m_startupFolder->clear();
            m_startupFolder->setEnabled(false);
        }
        if (m_startupFolderBrowse) m_startupFolderBrowse->setEnabled(false);
    }
    if (m_singleInstance) { QSignalBlocker b(m_singleInstance); m_singleInstance->setChecked(true); }
    // 滚轮默认=缩放(索引 1);block 防重复发 wheelNavigatesChanged(下面显式发一次)。
    if (m_wheelSeg)       { QSignalBlocker b(m_wheelSeg);       m_wheelSeg->setCurrentIndex(1); }
    if (m_wrapAround)     { QSignalBlocker b(m_wrapAround);     m_wrapAround->setChecked(true); }
    if (m_lockZoom)       { QSignalBlocker b(m_lockZoom);       m_lockZoom->setChecked(true); }
    if (m_lockPan)        { QSignalBlocker b(m_lockPan);        m_lockPan->setChecked(true);
                            m_lockPan->setEnabled(true); }
    if (m_upscaleSmall)   { QSignalBlocker b(m_upscaleSmall);   m_upscaleSmall->setChecked(false); }
    if (m_perImageView)   { QSignalBlocker b(m_perImageView);   m_perImageView->setChecked(true); }
    if (m_slideInterval)  m_slideInterval->setValue(5);   // 片7:不 block 同步值标签
    if (m_deleteSeg)      { QSignalBlocker b(m_deleteSeg);      m_deleteSeg->setCurrentIndex(0); }
    if (m_confirmOverwrite) { QSignalBlocker b(m_confirmOverwrite); m_confirmOverwrite->setChecked(true); }
    if (m_confirmTrash)   { QSignalBlocker b(m_confirmTrash);   m_confirmTrash->setChecked(true); }
    if (m_checkOnLaunch)  { QSignalBlocker b(m_checkOnLaunch);  m_checkOnLaunch->setChecked(false); }
    if (m_silentAutoStage) { QSignalBlocker b(m_silentAutoStage); m_silentAutoStage->setChecked(true); }
    if (m_language)       { QSignalBlocker b(m_language);       m_language->setCurrentIndex(0); }
    emit wheelNavigatesChanged(false);   // 默认滚轮=缩放
    emit wrapAroundChanged(true);
    emit lockZoomChanged(true);
    emit lockPanChanged(true);
    emit upscaleSmallChanged(false);
    emit perImageViewChanged(true);
    }

    if (page("trayPage")) {
    // F14 复核修正(片4中):托盘四键回默认(关窗驻留关/图标常显/剪贴板卡
    // 开/热键关)+ blocked 同步四开关 + 发一次 trayConfigChanged 交装配层
    // 应用。自启不动:注册表是系统级用户显式动作,非 app 配置。
    if (cfg) {
        cfg->set(QStringLiteral("ui/tray/closeToTray"), false);
        cfg->set(QStringLiteral("ui/tray/alwaysShowIcon"), true);
        cfg->set(QStringLiteral("ui/tray/clipboardCard"), true);
        cfg->set(QStringLiteral("ui/tray/hotkeyEnabled"), false);
        cfg->set(QStringLiteral("screenshot/globalHotkeyEnabled"), true);
        cfg->set(QStringLiteral("screenshot/globalHotkeyPreset"), QStringLiteral("ctrl_shift_s"));
        cfg->remove(QStringLiteral("screenshot/globalHotkeySequence"));
        cfg->remove(QStringLiteral("keybindings/overrides/com.janus.screenshot.capture-region"));
        cfg->set(QStringLiteral("screenshot/windowShadow"), true);
        cfg->set(QStringLiteral("screenshot/library/autoOcrIndex"), true);
        cfg->set(QStringLiteral("screenshot/library/format"), QStringLiteral("jxl"));
        cfg->set(QStringLiteral("screenshot/library/retentionDays"), 90);
        cfg->set(QStringLiteral("screenshot/library/maxSpaceGB"), 5);
    }
    if (m_trayCloseToTray)   { QSignalBlocker b(m_trayCloseToTray);   m_trayCloseToTray->setChecked(false); }
    if (m_trayAlwaysShow)    { QSignalBlocker b(m_trayAlwaysShow);    m_trayAlwaysShow->setChecked(true); }
    if (m_trayClipboardCard) { QSignalBlocker b(m_trayClipboardCard); m_trayClipboardCard->setChecked(true); }
    if (m_trayHotkey)        { QSignalBlocker b(m_trayHotkey);        m_trayHotkey->setChecked(false); }
    setScreenshotHotkeyHint({}, {});
    syncScreenshotHotkeyControls();
    if (auto* bus = m_ctx ? m_ctx->eventBus() : nullptr) {
        QVariantMap payload;
        payload.insert(QStringLiteral("id"),
                       QStringLiteral("com.janus.screenshot.capture-region"));
        payload.insert(QStringLiteral("shortcut"), QStringLiteral("Ctrl+Shift+S"));
        payload.insert(QStringLiteral("fromGlobalHotkeySettings"), true);
        bus->publish(QStringLiteral("keybindings.changed"), payload);
    }
    if (m_shotWindowShadow)  { QSignalBlocker b(m_shotWindowShadow);  m_shotWindowShadow->setChecked(true); }
    if (m_shotAutoOcrIndex)  { QSignalBlocker b(m_shotAutoOcrIndex);  m_shotAutoOcrIndex->setChecked(true); }
    if (m_shotArchiveFormat) { QSignalBlocker b(m_shotArchiveFormat); m_shotArchiveFormat->setCurrentIndex(0); }
    if (m_shotRetentionDays) { QSignalBlocker b(m_shotRetentionDays); m_shotRetentionDays->setCurrentIndex(1); }
    if (m_shotMaxSpaceGb)    { QSignalBlocker b(m_shotMaxSpaceGb);    m_shotMaxSpaceGb->setCurrentIndex(1); }
    emit trayConfigChanged();
    }

    if (page("gesturesPage")) {
    // F35 片4:手势键回默认(开/右键/中灵敏度)+ 映射重置 + blocked 同步
    // (F14 片4「恢复默认漏新页」教训前置)。
    if (cfg) {
        cfg->set(QStringLiteral("ui/gestures/enabled"), true);
        cfg->set(QStringLiteral("ui/gestures/triggerButton"),
                 QStringLiteral("right"));
        cfg->set(QStringLiteral("ui/gestures/sensitivity"), 1);
    }
    if (m_gestureEnabled) { QSignalBlocker b(m_gestureEnabled); m_gestureEnabled->setChecked(true); }
    if (m_gestureTrigger) { QSignalBlocker b(m_gestureTrigger); m_gestureTrigger->setCurrentIndex(0); }
    if (m_gestureSens)    { QSignalBlocker b(m_gestureSens);    m_gestureSens->setCurrentIndex(1); }
    if (m_gestureMap) {
        m_gestureMap->resetToDefaults();
        rebuildGestureMappingRows();
    }
    emit gestureConfigChanged();
    }

    if (page("printPage")) {
    // F06 打印默认值 → 完整出厂 Options{}。写全量(23 字段)而非仅暴露的
    // 纸张/边距/份数,避免 print/default/ 残留隐藏字段污染 baseline(Codex 复核)。
    if (cfg)
        savePrintOptions(*cfg, PrintPreviewDialog::Options{}, QStringLiteral("print/default/"));
    if (m_printPaper)        { QSignalBlocker b(m_printPaper);        m_printPaper->setCurrentIndex(2); }
    if (m_printOrientation)  { QSignalBlocker b(m_printOrientation);  m_printOrientation->setCurrentIndex(0); }
    // 边距回 12(键已由上面 savePrintOptions 全量写回):block 下 textChanged
    // 不跑,失焦回填基准 janusLastGood 须手动同步,否则清空离焦回填旧值。
    const auto resetMargin = [](QLineEdit* e) {
        if (!e) return;
        QSignalBlocker b(e);
        e->setText(e->locale().toString(12));
        e->setProperty("janusLastGood", 12);
    };
    resetMargin(m_printMarginTop);
    resetMargin(m_printMarginBottom);
    resetMargin(m_printMarginLeft);
    resetMargin(m_printMarginRight);
    // 出厂四向对称 → 联动锁重回开启(不 block:toggled 只挂图标重打)。
    if (m_printLock)         m_printLock->setChecked(true);
    if (m_printCopies)       { QSignalBlocker b(m_printCopies);       m_printCopies->setValue(1); }
    if (auto* preview = static_cast<PrintMarginPreview*>(m_printPreview)) {
        preview->setPaper(paperMm(2));
        preview->setMargins(QMarginsF(12, 12, 12, 12));
    }
    }
}

int  SettingsDialog::pageCountForTest() const { return m_stack->count(); }
bool SettingsDialog::hasKeysPageForTest() const { return m_hasKeysPage; }

}  // namespace janus::ui
