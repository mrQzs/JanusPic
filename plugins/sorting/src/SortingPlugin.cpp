#include <QCoreApplication>
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IThumbnailStripUiService.h"
#include "janus/uikit/IDocumentChangeUiService.h"
#include "janus/uikit/IconRepository.h"
#include <QAction>
#include <QComboBox>
#include <QEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QObject>
#include <QPointer>
#include <QSignalBlocker>
#include <QString>
#include <QToolButton>
#include <QWidget>

#include <functional>

namespace {

constexpr auto kControlId = "com.janus.sorting.controls";
constexpr auto kSortModeKey = "plugins/sorting/sortMode";
constexpr auto kDescendingKey = "plugins/sorting/descending";
constexpr auto kFilterKey = "plugins/sorting/filter";

// 控件条宿主:主题换色(调色板 / 样式表)时重画图标,图标是按当时颜色栅格化的。
class RetintHost final : public QWidget {
public:
    std::function<void()> retint;

protected:
    void changeEvent(QEvent* e) override {
        if ((e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) && retint) retint();
        QWidget::changeEvent(e);
    }
};

// B3-09 筛选框:有筛选时框内右侧(清除钮左边)显示「命中 / 总数」。
class FilterEdit final : public QLineEdit {
public:
    explicit FilterEdit(QWidget* parent) : QLineEdit(parent), m_count(new QLabel(this)) {
        m_count->setObjectName(QStringLiteral("sortingFilterCount"));
        m_count->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_count->hide();
    }

    void setCount(int shown, int total) {
        const bool on = !text().trimmed().isEmpty() && total > 0;
        m_count->setText(on ? QStringLiteral("%1 / %2").arg(shown).arg(total) : QString());
        m_count->setVisible(on);
        placeCount();
    }

    void retint(const QColor& color) {
        m_count->setStyleSheet(QStringLiteral("color:%1;font-family:'JetBrains Mono','Cascadia Mono',Consolas;"
                                              "font-size:11px;background:transparent;").arg(color.name()));
        placeCount();
    }

protected:
    void resizeEvent(QResizeEvent* e) override {
        QLineEdit::resizeEvent(e);
        placeCount();
    }

private:
    void placeCount() {
        if (!m_count->isVisible()) {
            setTextMargins(0, 0, 0, 0);
            return;
        }
        m_count->adjustSize();
        // 清除钮是框内最右的图标钮;它的左缘就是计数的右界。
        int right = width() - 4;
        for (const QWidget* side : findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly))
            if (side->x() > width() / 2) right = qMin(right, side->x());
        m_count->move(right - m_count->width() - 2, (height() - m_count->height()) / 2);
        setTextMargins(0, 0, m_count->width() + 4, 0);
    }

    QLabel* m_count;
};

class SortingPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.sorting");
        m.name      = QStringLiteral("Sorting and Filter");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.category  = QStringLiteral("experience");
        m.lazy      = false;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("thumbnail_strip/controls")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->navigator() || !m_ctx->services()) return false;

        m_ui = m_ctx->services()->get<janus::uikit::IThumbnailStripUiService>();
        if (!m_ui) return false;

        buildControls();
        loadSettings();
        applyToNavigator(false);

        if (!m_ui->addControl(QString::fromLatin1(kControlId), m_widget)) {
            delete m_widget;
            m_widget = nullptr;
            return false;
        }

        if (auto* bus = m_ctx->eventBus()) {
            m_dirSub = bus->subscribe(QString::fromUtf8(janus::core::topics::kDirectoryChanged),
                                      [this](const QVariantMap&) {
                                          applyToNavigator(false);
                                          refreshUiOnly();
                                      });
        }
        return true;
    }

    void shutdown() override {
        if (m_ctx && m_ctx->eventBus() && m_dirSub)
            m_ctx->eventBus()->unsubscribe(m_dirSub);
        m_dirSub = 0;

        if (m_host) m_host->retint = nullptr;
        QObject::disconnect(m_sortConn);
        QObject::disconnect(m_descConn);
        QObject::disconnect(m_filterConn);
        m_sortConn = {};
        m_descConn = {};
        m_filterConn = {};

        if (m_ui)
            m_ui->removeControl(QString::fromLatin1(kControlId));
        m_host = nullptr;
        m_widget = nullptr;
        m_sort = nullptr;
        m_desc = nullptr;
        m_filter = nullptr;
        m_search = nullptr;
        m_ui = nullptr;
        m_ctx = nullptr;
    }

private:
    void buildControls() {
        auto* host = new RetintHost;
        m_host = host;
        m_widget = host;
        auto* layout = new QHBoxLayout(m_widget);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);

        // S-MAIN 坞控制条形态(新稿 app.css .dock-controls):去「排序」领字
        //(设计以 minisel 自身值示意),下拉/勾选/筛选走全局 QSS 造型段
        //(janusMiniSel 迷你选择器壳 / janusDockCheck 方框勾选)。
        m_sort = new QComboBox(m_widget);
        m_sort->setObjectName(QStringLiteral("sortingSortCombo"));
        m_sort->setProperty("janusMiniSel", true);
        // 复核修正(中3):去领字后读屏无控件名(Value「名称」不能替代 Name)。
        m_sort->setAccessibleName(qtTrId("排序方式"));
        m_sort->addItem(qtTrId("名称"), QStringLiteral("name"));
        m_sort->addItem(qtTrId("修改时间"), QStringLiteral("mtime"));
        m_sort->addItem(qtTrId("大小"), QStringLiteral("size"));

        // B3-09:降序是一枚只有图标的开关(按下=降序),名字在悬停提示和读屏上。
        m_desc = new QToolButton(m_widget);
        m_desc->setObjectName(QStringLiteral("sortingDescendingButton"));
        m_desc->setProperty("janusDockToggle", true);
        m_desc->setCheckable(true);
        m_desc->setToolTip(qtTrId("降序"));
        m_desc->setAccessibleName(qtTrId("降序"));
        m_desc->setCursor(Qt::PointingHandCursor);
        const int side = qRound(m_desc->fontMetrics().height() * 1.6);
        m_desc->setFixedSize(side, side);
        m_filter = new FilterEdit(m_widget);
        m_filter->setObjectName(QStringLiteral("sortingFilterEdit"));
        m_filter->setProperty("janusMiniSel", true);
        m_filter->setAccessibleName(qtTrId("筛选文件名"));   // 复核修正(中3)
        m_filter->setPlaceholderText(qtTrId("筛选文件名"));
        m_filter->setClearButtonEnabled(true);
        m_filter->setMinimumWidth(180);
        // B3-09:框头放一枚放大镜(设计 .dock-controls 筛选框)。
        m_search = m_filter->addAction(QIcon(), QLineEdit::LeadingPosition);
        host->retint = [this] { retintIcons(); };
        retintIcons();

        layout->addWidget(m_sort);
        layout->addWidget(m_desc);
        layout->addWidget(m_filter);

        m_sortConn = QObject::connect(m_sort, &QComboBox::currentIndexChanged, m_widget,
                                      [this](int) { onControlsChanged(); });
        m_descConn = QObject::connect(m_desc, &QToolButton::toggled, m_widget,
                                      [this](bool) { onControlsChanged(); });
        m_filterConn = QObject::connect(m_filter, &QLineEdit::textChanged, m_widget,
                                        [this](const QString&) { onControlsChanged(); });
    }

    void retintIcons() {
        if (!m_widget || !m_desc || !m_filter || !m_search) return;
        using janus::uikit::IconRepository::icon;
        const QColor muted = m_widget->palette().color(QPalette::PlaceholderText);
        const QColor text = m_widget->palette().color(QPalette::WindowText);
        QIcon desc;
        desc.addPixmap(icon(QStringLiteral("sort-desc"), muted, 14).pixmap(14), QIcon::Normal, QIcon::Off);
        desc.addPixmap(icon(QStringLiteral("sort-desc"), text, 14).pixmap(14), QIcon::Normal, QIcon::On);
        m_desc->setIcon(desc);
        m_desc->setIconSize(QSize(14, 14));
        m_search->setIcon(icon(QStringLiteral("search"), muted, 12));
        m_filter->retint(m_widget->palette().color(QPalette::PlaceholderText));
    }

    void refreshCount() {
        auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
        if (m_filter) m_filter->setCount(nav ? nav->count() : 0, nav ? nav->unfilteredCount() : 0);
    }

    void loadSettings() {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        const QString mode = cfg ? cfg->get(QString::fromLatin1(kSortModeKey),
                                            QStringLiteral("name")).toString()
                                 : QStringLiteral("name");
        const bool desc = cfg ? cfg->get(QString::fromLatin1(kDescendingKey), false).toBool() : false;
        const QString filter = cfg ? cfg->get(QString::fromLatin1(kFilterKey)).toString() : QString();

        if (m_sort) {
            const int idx = m_sort->findData(mode);
            QSignalBlocker block(m_sort);
            m_sort->setCurrentIndex(idx >= 0 ? idx : 0);
        }
        if (m_desc) {
            QSignalBlocker block(m_desc);
            m_desc->setChecked(desc);
        }
        if (m_filter) {
            QSignalBlocker block(m_filter);
            m_filter->setText(filter);
        }
    }

    void saveSettings() {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        if (!cfg) return;
        cfg->set(QString::fromLatin1(kSortModeKey), currentMode());
        cfg->set(QString::fromLatin1(kDescendingKey), m_desc && m_desc->isChecked());
        cfg->set(QString::fromLatin1(kFilterKey), m_filter ? m_filter->text().trimmed() : QString());
        cfg->sync();
    }

    QString currentMode() const {
        return m_sort ? m_sort->currentData().toString() : QStringLiteral("name");
    }

    void onControlsChanged() {
        auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        const QString filter = m_filter ? m_filter->text().trimmed() : QString();
        const QString shown = doc && doc->isOpen() ? doc->currentPath()
                                                   : nav ? nav->currentPath() : QString();
        // Substring filters that retain the shown file cannot replace it.
        // Archive paths have extraction prefixes, so use the guard there rather
        // than guessing the logical entry name used by the navigator.
        const bool mayReplaceImage = nav && (nav->isArchiveContext()
            || nav->currentPath() != shown
            || (!filter.isEmpty()
                && !QFileInfo(shown).fileName().contains(filter, Qt::CaseInsensitive)));
        // A new filter can select another image. Ask before changing either
        // navigation or persisted controls so Cancel keeps the current context.
        const bool changesFilter = nav && (filter != nav->nameFilter()
            || nav->nameFilterMode() != janus::core::IDirectoryNavigator::NameFilterMode::Substring);
        if (changesFilter && mayReplaceImage) {
            const quint64 revision = doc ? doc->stateRevision() : 0;
            QPointer<QWidget> alive(m_widget);
            auto* guard = m_ctx->services()
                ? m_ctx->services()->get<janus::uikit::IDocumentChangeUiService>() : nullptr;
            const bool accepted = !guard || guard->confirmDocumentChange();
            if (!alive) return;
            if (!accepted || (doc && doc->stateRevision() != revision)) {
                loadSettings();
                return;
            }
        }
        saveSettings();
        applyToNavigator(true);
    }

    void applyToNavigator(bool reopenIfNeeded) {
        auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
        if (!nav) return;

        const QString before = nav->currentPath();
        nav->setSortMode(currentMode(), m_desc && m_desc->isChecked());
        nav->setNameFilter(m_filter ? m_filter->text() : QString());

        if (reopenIfNeeded && nav->count() > 0) {
            const QString after = nav->currentPath();
            if (auto* doc = m_ctx ? m_ctx->document() : nullptr) {
                if (!after.isEmpty() && after != before)
                    doc->open(after);
            }
        }
        refreshUiOnly();
    }

    void refreshUiOnly() {
        if (m_ui) m_ui->refresh();
        refreshCount();
    }

    janus::core::ICoreContext* m_ctx = nullptr;
    janus::uikit::IThumbnailStripUiService* m_ui = nullptr;
    QPointer<RetintHost> m_host;
    QWidget* m_widget = nullptr;
    QComboBox* m_sort = nullptr;
    QToolButton* m_desc = nullptr;
    FilterEdit* m_filter = nullptr;
    QAction* m_search = nullptr;
    QMetaObject::Connection m_sortConn;
    QMetaObject::Connection m_descConn;
    QMetaObject::Connection m_filterConn;
    janus::plugin::IEventBus::SubscriptionId m_dirSub = 0;
};

}  // namespace

JANUS_PLUGIN_EXPORT(SortingPlugin)
