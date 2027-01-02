#include <QCoreApplication>
#include "PluginHubWindow.h"
#include "PluginMarketWidget.h"
#include "PluginStatusPill.h"
#include "janus/base/ConfigStore.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/uikit/IconRepository.h"
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QColor>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUrl>
#include <QVBoxLayout>

namespace janus::ui {
using namespace janus::uikit;

using janus::plugin::PluginState;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

namespace {
constexpr int kIdRole    = Qt::UserRole + 1;
constexpr int kGroupRole = Qt::UserRole + 2;   // 分组头(值 = 「N 个」)
constexpr int kToneRole  = Qt::UserRole + 3;   // 状态色调:on / off / fail / restart
constexpr int kIconRole  = Qt::UserRole + 4;   // IconRepository id
constexpr int kNavCountRole = Qt::UserRole + 5;
constexpr int kNavToneRole  = Qt::UserRole + 6;
enum Col { ColName = 0, ColCategory, ColVersion, ColStatus, ColSwitch };

int rowForView(HubView v) {
    switch (v) {
        case HubView::Installed: return 0;
        case HubView::Enabled:   return 1;
        case HubView::Disabled:  return 2;
        case HubView::Problem:   return 3;
        case HubView::Market:    return 4;
    }
    return 0;
}
HubView viewForRow(int row) {
    switch (row) {
        case 1: return HubView::Enabled;
        case 2: return HubView::Disabled;
        case 3: return HubView::Problem;
        case 4: return HubView::Market;
        default: return HubView::Installed;
    }
}

QColor token(const QWidget*, ThemeToken t) {
    return janus::uikit::tokenColor(t, janus::plugin::themeMode());
}

// 每个插件一枚功能图标(同源 IconRepository);认不出的用分组图标。
QString iconFor(const HubItem& h) {
    static const QList<QPair<const char*, const char*>> kById{
        {"com.janus.geometry", "crop"}, {"com.janus.resize", "resize"}, {"com.janus.color-adjust", "adjust"},
        {"com.janus.watermark", "watermark"}, {"com.janus.mosaic", "mosaic"}, {"com.janus.annotation", "annotate"},
        {"com.janus.frame", "border"}, {"com.janus.filters", "filter"}, {"com.janus.auto-enhance", "enhance"},
        {"com.janus.redeye", "redeye"}, {"com.janus.palette", "palette"}, {"com.janus.ai-", "ai"},
        {"com.janus.batch", "batch"}, {"com.janus.screenshot", "screenshot"}, {"com.janus.ocr", "ocr"},
        {"com.janus.qr", "grid"}, {"com.janus.collage", "collage"}, {"com.janus.image-to-pdf", "pdf"},
        {"com.janus.long-image", "split"}, {"com.janus.convert", "convert"}, {"com.janus.favorites", "favorite"},
        {"com.janus.keybindings", "type"}, {"com.janus.magnifier", "magnifier"}, {"com.janus.sorting", "sort"},
    };
    for (const auto& [prefix, icon] : kById)
        if (h.id.startsWith(QLatin1String(prefix))) return QLatin1String(icon);
    const QString cat = hubCategoryLabel(h);
    if (cat == qtTrId("编辑")) return QStringLiteral("adjust");
    if (cat == qtTrId("工具")) return QStringLiteral("tool-group");
    if (cat == qtTrId("体验")) return QStringLiteral("favorite");
    return QStringLiteral("plugins");
}

QPixmap cachedIcon(const QString& id, const QColor& color, int px, qreal dpr) {
    const QString key = QStringLiteral("hub:%1:%2:%3:%4").arg(id, color.name(QColor::HexArgb)).arg(px).arg(dpr);
    QPixmap pm;
    if (!QPixmapCache::find(key, &pm)) {
        pm = IconRepository::pixmap(id, color, px, dpr);
        QPixmapCache::insert(key, pm);
    }
    return pm;
}

// 启用开关:同设置窗的胶囊开关(这里不依赖设置表单单元,自己画)。
class HubSwitch final : public QCheckBox {
public:
    explicit HubSwitch(QWidget* parent) : QCheckBox(parent) {
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
    }
    QSize sizeHint() const override {
        const int h = qMax(18, qRound(fontMetrics().height() * 1.1));
        return {qRound(h * 1.8), h};
    }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    bool hitButton(const QPoint& pos) const override { return rect().contains(pos); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QSize s = sizeHint();
        const QRectF track(0.5, (height() - s.height()) / 2.0 + 0.5, s.width() - 1, s.height() - 1);
        const bool on = isChecked();
        const QColor fill = on ? token(this, ThemeToken::AccentCyan) : token(this, ThemeToken::SurfaceSunken);
        const QColor edge = on ? janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing, janus::plugin::themeMode())
                               : token(this, ThemeToken::HairlineStrong);
        p.setPen(QPen(edge, hasFocus() ? 2 : 1));
        p.setBrush(fill);
        p.drawRoundedRect(track, track.height() / 2, track.height() / 2);
        const qreal d = track.height() - 6;
        const qreal x = on ? track.right() - 3 - d : track.left() + 3;
        p.setPen(Qt::NoPen);
        p.setBrush(on ? token(this, ThemeToken::TextOnAccent)
                      : (janus::plugin::themeMode() == ThemeMode::Dark ? token(this, ThemeToken::TextFaint) : QColor(Qt::white)));
        p.drawEllipse(QRectF(x, track.top() + 3, d, d));
        if (!isEnabled()) p.fillRect(rect(), QColor(128, 128, 128, 60));
    }
};

// 列表:分组头透明,插件行画成分组内连续的一张圆角卡(首行圆上角、末行圆下角、行间细线)。
class HubTree final : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;

protected:
    void drawRow(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        if (index.parent().isValid()) {
            const QRect r = option.rect;
            const int rows = model()->rowCount(index.parent());
            const bool first = index.row() == 0, last = index.row() == rows - 1;
            QRectF card = QRectF(r).adjusted(0.5, 0, -0.5, 0);
            if (!first) card.setTop(card.top() - 12);
            if (!last) card.setBottom(card.bottom() + 12);
            QPainterPath path;
            path.addRoundedRect(card.adjusted(0, first ? 0.5 : 0, 0, last ? -0.5 : 0), 9, 9);
            p->save();
            p->setClipRect(r);
            p->setRenderHint(QPainter::Antialiasing);
            const bool sel = selectionModel() && selectionModel()->isSelected(index);
            p->setPen(QPen(token(this, ThemeToken::Hairline), 1));
            p->setBrush(sel ? token(this, ThemeToken::AccentCyanSoft) : token(this, ThemeToken::Surface));
            p->drawPath(path);
            if (!first) {
                p->setPen(QPen(token(this, ThemeToken::Hairline), 1));
                p->drawLine(QPointF(r.left() + 1, r.top() + 0.5), QPointF(r.right() - 1, r.top() + 0.5));
            }
            if (sel) {
                p->setPen(Qt::NoPen);
                p->setBrush(janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing, janus::plugin::themeMode()));
                p->drawRect(QRectF(r.left() + 1, r.top() + 1, 3, r.height() - 2));
            }
            p->restore();
        }
        QStyleOptionViewItem opt(option);
        opt.state &= ~QStyle::State_Selected;   // 选中底由上面的卡画
        QTreeWidget::drawRow(p, opt, index);
    }
};

class HubRowDelegate final : public QStyledItemDelegate {
public:
    explicit HubRowDelegate(QWidget* view) : QStyledItemDelegate(view), m_view(view) {}

    QSize sizeHint(const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        const int fh = opt.fontMetrics.height();
        if (idx.data(kGroupRole).isValid()) return {0, qMax(32, fh + 16)};
        return {0, qMax(46, fh * 2 + 12)};
    }

    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        const QWidget* w = m_view;
        const QRect r = opt.rect;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (idx.data(kGroupRole).isValid()) {
            // 分组头:组名 + 数量,贴在卡片上沿。
            QFont f = opt.font;
            f.setBold(true);
            p->setFont(f);
            p->setPen(token(w, ThemeToken::TextMuted));
            const QString title = idx.data(Qt::DisplayRole).toString();
            const QRect tr = r.adjusted(12, 0, 0, -4);
            p->drawText(tr, Qt::AlignLeft | Qt::AlignBottom, title);
            p->setFont(opt.font);
            p->setPen(token(w, ThemeToken::TextFaint));
            p->drawText(tr.adjusted(QFontMetrics(f).horizontalAdvance(title) + 8, 0, 0, 0),
                        Qt::AlignLeft | Qt::AlignBottom, idx.data(kGroupRole).toString());
            p->restore();
            return;
        }
        const QString text = idx.data(Qt::DisplayRole).toString();
        switch (idx.column()) {
            case ColName: {
                const int tile = qMax(24, opt.fontMetrics.height() + 8);
                const QRectF box(r.left() + 12, r.center().y() - tile / 2.0, tile, tile);
                p->setPen(QPen(token(w, ThemeToken::Hairline), 1));
                p->setBrush(token(w, ThemeToken::SurfaceSunken));
                p->drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
                const int ip = qRound(tile * 0.55);
                const QPixmap pm = cachedIcon(idx.data(kIconRole).toString(), token(w, ThemeToken::TextMuted),
                                              ip, w->devicePixelRatioF());
                p->drawPixmap(QPointF(box.center().x() - ip / 2.0, box.center().y() - ip / 2.0), pm);
                QFont f = opt.font;
                f.setBold(opt.state & QStyle::State_Selected);
                p->setFont(f);
                p->setPen(token(w, ThemeToken::Text));
                const QRect tr(int(box.right()) + 10, r.top(), r.right() - int(box.right()) - 14, r.height());
                p->drawText(tr, Qt::AlignVCenter | Qt::AlignLeft,
                            QFontMetrics(f).elidedText(text, Qt::ElideRight, tr.width()));
                break;
            }
            case ColCategory: {
                QFont f = opt.font;
                if (f.pixelSize() > 0) f.setPixelSize(qMax(1, qRound(f.pixelSize() * 0.88)));
                else f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.88 : 9);
                p->setFont(f);
                const QFontMetrics fm(f);
                const QRectF chip(r.left() + 2, r.center().y() - (fm.height() + 4) / 2.0,
                                  fm.horizontalAdvance(text) + 14, fm.height() + 4);
                p->setPen(QPen(token(w, ThemeToken::Hairline), 1));
                p->setBrush(token(w, ThemeToken::SurfaceSunken));
                p->drawRoundedRect(chip.adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
                p->setPen(token(w, ThemeToken::TextMuted));
                p->drawText(chip, Qt::AlignCenter, text);
                break;
            }
            case ColVersion: {
                p->setFont(janus::plugin::monoFont(
                    opt.font, qMax(10, qRound(opt.fontMetrics.height() * 0.68))));
                p->setPen(token(w, ThemeToken::TextMuted));
                p->drawText(r.adjusted(2, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
                break;
            }
            case ColStatus:
                p->setFont(opt.font);
                paintHubStatusPill(p, w, r, text, idx.data(kToneRole).toString());
                break;
            default:
                break;
        }
        p->restore();
    }

private:
    QWidget* m_view;
};

// 左栏:色点 + 名称 + 数量;选中强调浅底 + 左缘强调条;「插件市场」上方一道分隔。
class HubNavDelegate final : public QStyledItemDelegate {
public:
    explicit HubNavDelegate(QWidget* view) : QStyledItemDelegate(view), m_view(view) {}
    QSize sizeHint(const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        const int h = qMax(34, opt.fontMetrics.height() + 18);
        return {0, idx.row() == 4 ? h + 17 : h};
    }
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        const QWidget* w = m_view;
        QRect r = opt.rect.adjusted(2, 1, -2, -1);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (idx.row() == 4) {
            p->setPen(QPen(token(w, ThemeToken::Hairline), 1));
            p->drawLine(QPointF(r.left() + 6, r.top() + 8.5), QPointF(r.right() - 6, r.top() + 8.5));
            r.setTop(r.top() + 17);
        }
        const bool sel = opt.state & QStyle::State_Selected;
        if (sel || (opt.state & QStyle::State_MouseOver)) {
            p->setPen(Qt::NoPen);
            p->setBrush(sel ? token(w, ThemeToken::AccentCyanSoft) : token(w, ThemeToken::SurfaceHover));
            p->drawRoundedRect(QRectF(r), 7, 7);
        }
        if (sel) {
            p->setBrush(janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing, janus::plugin::themeMode()));
            p->drawRoundedRect(QRectF(r.left(), r.top() + 7, 3, r.height() - 14), 1.5, 1.5);
        }
        int x = r.left() + 12;
        const QString tone = idx.data(kNavToneRole).toString();
        if (!tone.isEmpty()) {
            p->setPen(Qt::NoPen);
            p->setBrush(hubToneColor(w, tone));
            p->drawEllipse(QPointF(x + 4, r.center().y() + 0.5), 4, 4);
        }
        x += 18;
        QFont f = opt.font;
        f.setBold(sel);
        p->setFont(f);
        p->setPen(sel ? token(w, ThemeToken::Text) : token(w, ThemeToken::TextMuted));
        p->drawText(QRect(x, r.top(), r.right() - x - 36, r.height()), Qt::AlignVCenter | Qt::AlignLeft,
                    idx.data(Qt::DisplayRole).toString());
        p->setFont(opt.font);
        p->setPen(token(w, ThemeToken::TextFaint));
        p->drawText(r.adjusted(0, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight,
                    idx.data(kNavCountRole).toString());
        p->restore();
    }

private:
    QWidget* m_view;
};

QLabel* selectableLabel(QWidget* parent, const char* role = nullptr) {
    auto* l = new QLabel(parent);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (role) l->setProperty("janusRole", QLatin1String(role));
    return l;
}

}  // namespace

PluginHubWindow::PluginHubWindow(janus::plugin::IPluginManager* plugins, QWidget* parent,
                                 janus::base::IConfigStore* config)
    : QWidget(parent, Qt::Window), m_plugins(plugins), m_config(config) {
    setObjectName(QStringLiteral("pluginHubWindow"));
    setWindowTitle(qtTrId("插件中心"));
    const int fh = fontMetrics().height();
    resize(qMax(960, fh * 72), qMax(640, fh * 46));

    reloadItems();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ---- 顶栏:搜索 · 打开插件目录 / 重新扫描 ----
    auto* top = new QFrame(this);
    top->setObjectName(QStringLiteral("hubTopBar"));
    top->setProperty("janusHubBar", QStringLiteral("top"));
    auto* topLay = new QHBoxLayout(top);
    topLay->setContentsMargins(qRound(fh * 0.9), qRound(fh * 0.6), qRound(fh * 0.9), qRound(fh * 0.6));
    topLay->setSpacing(qRound(fh * 0.55));
    m_search = new QLineEdit(top);
    m_search->setObjectName(QStringLiteral("hubSearch"));
    m_search->setPlaceholderText(qtTrId("搜索插件 · 名称 / ID / 作者 / 分类"));
    m_search->setAccessibleName(qtTrId("搜索插件"));
    m_search->setClearButtonEnabled(true);
    m_search->setFixedWidth(qMax(260, fh * 23));
    topLay->addWidget(m_search);
    topLay->addStretch(1);
    m_openDir = new QPushButton(qtTrId("打开插件目录"), top);
    m_openDir->setObjectName(QStringLiteral("hubOpenDir"));
    m_openDir->setAutoDefault(false);
    connect(m_openDir, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(hubPluginsDir()));
    });
    m_rescan = new QPushButton(qtTrId("重新扫描"), top);
    m_rescan->setObjectName(QStringLiteral("hubRescan"));
    m_rescan->setAutoDefault(false);
    connect(m_rescan, &QPushButton::clicked, this, &PluginHubWindow::rescan);
    topLay->addWidget(m_openDir);
    topLay->addWidget(m_rescan);
    root->addWidget(top);

    // ---- 中部三栏:导航 | 主区 | 详情抽屉。市场页管理自己的详情。----
    auto* mid = new QHBoxLayout;
    mid->setContentsMargins(0, 0, 0, 0);
    mid->setSpacing(0);
    m_nav = new QListWidget(this);
    m_nav->setObjectName(QStringLiteral("hubNav"));
    m_nav->setProperty("janusHubNav", true);
    m_nav->setFrameShape(QFrame::NoFrame);
    m_nav->setMouseTracking(true);
    m_nav->setItemDelegate(new HubNavDelegate(m_nav));
    m_nav->setFixedWidth(qMax(qRound(fh * 12.2),
        m_nav->fontMetrics().horizontalAdvance(qtTrId("全部已安装")) + fh * 6));
    for (const QString& label : {qtTrId("全部已安装"), qtTrId("已启用"), qtTrId("已禁用"),
                                 qtTrId("异常"), qtTrId("插件市场")})
        m_nav->addItem(label);
    m_nav->item(1)->setData(kNavToneRole, QStringLiteral("on"));
    m_nav->item(2)->setData(kNavToneRole, QStringLiteral("off"));
    m_nav->item(3)->setData(kNavToneRole, QStringLiteral("restart"));
    mid->addWidget(m_nav);

    m_stack = new QStackedWidget(this);
    m_stack->setObjectName(QStringLiteral("hubStack"));
    m_list = new HubTree(this);
    m_list->setObjectName(QStringLiteral("hubList"));
    m_list->setProperty("janusHubList", true);
    m_list->setColumnCount(5);
    m_list->setHeaderLabels({qtTrId("插件"), qtTrId("分类"), qtTrId("版本"), qtTrId("状态"), qtTrId("启用")});
    m_list->setRootIsDecorated(false);
    m_list->setIndentation(0);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setItemDelegate(new HubRowDelegate(m_list));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->header()->setSectionResizeMode(ColName, QHeaderView::Stretch);
    for (int c : {ColCategory, ColVersion, ColStatus, ColSwitch})
        m_list->header()->setSectionResizeMode(c, QHeaderView::Fixed);
    m_list->header()->resizeSection(ColCategory, fh * 6);
    m_list->header()->resizeSection(ColVersion, fh * 5);
    m_list->header()->resizeSection(ColStatus, qRound(fh * 7.5));
    m_list->header()->resizeSection(ColSwitch, qRound(fh * 3.6));
    m_list->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_market = new PluginMarketWidget(plugins, this);
    connect(m_market, &PluginMarketWidget::restartRequested, this, &PluginHubWindow::restartRequested);
    auto* listHost = new QWidget(this);
    auto* listLay = new QVBoxLayout(listHost);
    listLay->setContentsMargins(qRound(fh * 0.9), qRound(fh * 0.3), qRound(fh * 0.9), 0);
    listLay->addWidget(m_list);
    m_stack->addWidget(listHost);
    m_stack->addWidget(m_market);
    mid->addWidget(m_stack, 1);

    // ---- 详情抽屉 ----
    m_drawer = new QWidget(this);
    m_drawer->setObjectName(QStringLiteral("hubDrawer"));
    m_drawer->setProperty("janusHubDrawer", true);
    m_drawer->setAttribute(Qt::WA_StyledBackground);
    m_drawer->setFixedWidth(qMax(300, fh * 21));
    auto* dOuter = new QVBoxLayout(m_drawer);
    dOuter->setContentsMargins(0, 0, 0, 0);
    // 详情文本(错误/权限/依赖/库全路径,含长 CJK)长度不定:矮窗或大字号缩放下竖向滚动。
    auto* drawerScroll = new QScrollArea(m_drawer);
    drawerScroll->setObjectName(QStringLiteral("hubDrawerScroll"));
    drawerScroll->setWidgetResizable(true);
    drawerScroll->setFrameShape(QFrame::NoFrame);
    drawerScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    drawerScroll->viewport()->setAutoFillBackground(false);
    auto* body = new QWidget(drawerScroll);
    body->setAttribute(Qt::WA_TranslucentBackground);
    auto* dLay = new QVBoxLayout(body);
    dLay->setContentsMargins(qRound(fh * 1.1), qRound(fh * 1.0), qRound(fh * 1.1), qRound(fh * 1.0));
    dLay->setSpacing(qRound(fh * 0.75));
    m_dHead = new QWidget(body);
    {
        auto* hl = new QHBoxLayout(m_dHead);
        hl->setContentsMargins(0, 0, 0, 0);
        hl->setSpacing(qRound(fh * 0.66));
        m_dIcon = new QLabel(m_dHead);
        m_dIcon->setObjectName(QStringLiteral("hubDrawerIcon"));
        m_dIcon->setProperty("janusRole", QStringLiteral("hubIconTile"));
        m_dIcon->setFixedSize(qRound(fh * 2.45), qRound(fh * 2.45));
        m_dIcon->setAlignment(Qt::AlignCenter);
        hl->addWidget(m_dIcon, 0, Qt::AlignTop);
        auto* names = new QVBoxLayout;
        names->setSpacing(2);
        m_dName = selectableLabel(m_dHead, "hubDrawerName");
        m_dVer = selectableLabel(m_dHead, "hubDrawerVersion");
        m_dStatus = new QLabel(m_dHead);
        m_dStatus->setObjectName(QStringLiteral("hubDrawerStatus"));
        m_dStatus->setProperty("janusRole", QStringLiteral("hubPill"));
        names->addWidget(m_dName);
        names->addWidget(m_dVer);
        names->addWidget(m_dStatus, 0, Qt::AlignLeft);
        hl->addLayout(names, 1);
    }
    dLay->addWidget(m_dHead);
    m_dMsg = new QFrame(body);
    m_dMsg->setObjectName(QStringLiteral("hubDrawerMessage"));
    m_dMsg->setProperty("janusHubMsg", QStringLiteral("off"));
    {
        auto* ml = new QVBoxLayout(m_dMsg);
        ml->setContentsMargins(qRound(fh * 0.66), qRound(fh * 0.55), qRound(fh * 0.66), qRound(fh * 0.55));
        ml->setSpacing(qRound(fh * 0.45));
        m_drawerBody = selectableLabel(m_dMsg);
        m_drawerBody->setObjectName(QStringLiteral("hubDrawerBody"));
        m_drawerBody->setText(qtTrId("选择左侧插件查看详情。"));
        ml->addWidget(m_drawerBody);
        auto* btns = new QHBoxLayout;
        btns->setSpacing(qRound(fh * 0.45));
        m_dEnable = new QPushButton(qtTrId("启用（下次启动生效）"), m_dMsg);
        m_dEnable->setObjectName(QStringLiteral("hubDrawerEnable"));
        m_dEnable->setProperty("janusPrimary", true);
        m_dCopy = new QPushButton(qtTrId("复制错误信息"), m_dMsg);
        m_dCopy->setObjectName(QStringLiteral("hubDrawerCopy"));
        m_dRescan = new QPushButton(qtTrId("重新扫描"), m_dMsg);
        m_dRescan->setObjectName(QStringLiteral("hubDrawerRescan"));
        m_dRestart = new QPushButton(qtTrId("立即重启"), m_dMsg);
        m_dRestart->setObjectName(QStringLiteral("hubDrawerRestart"));
        m_dRestart->setProperty("janusPrimary", true);
        m_dRestart->setToolTip(qtTrId("当前图片的未保存编辑会先提示你保存。"));
        m_dForget = new QPushButton(qtTrId("从列表移除"), m_dMsg);
        m_dForget->setObjectName(QStringLiteral("hubDrawerForget"));
        for (QPushButton* b : {m_dEnable, m_dCopy, m_dRescan, m_dRestart, m_dForget}) {
            b->setAutoDefault(false);
            b->hide();
            btns->addWidget(b);
        }
        btns->addStretch(1);
        ml->addLayout(btns);
    }
    connect(m_dEnable, &QPushButton::clicked, this, [this] {
        if (m_detailId.isEmpty()) return;
        const QString id = m_detailId;
        // 与行内开关同一条路:写一次期望,同步开关(不重复发 toggled)。
        for (auto* sw : m_list->findChildren<QCheckBox*>())
            if (sw->property("pluginId").toString() == id) { QSignalBlocker b(sw); sw->setChecked(true); }
        onToggle(id, true);
    });
    connect(m_dCopy, &QPushButton::clicked, this, [this] {
        for (const HubItem& h : std::as_const(m_items))
            if (h.id == m_detailId) QGuiApplication::clipboard()->setText(h.error);
    });
    connect(m_dRescan, &QPushButton::clicked, this, &PluginHubWindow::rescan);
    connect(m_dRestart, &QPushButton::clicked, this, &PluginHubWindow::restartRequested);
    connect(m_dForget, &QPushButton::clicked, this, [this] {
        if (!m_config || m_detailId.isEmpty()) return;
        bool isMissing = false;
        for (const HubItem& h : std::as_const(m_items)) {
            if (h.id == m_detailId && h.missing) { isMissing = true; break; }
        }
        if (!isMissing) return;
        QVariantMap known = m_config->get(QStringLiteral("plugins/known")).toMap();
        known.remove(m_detailId);
        m_config->set(QStringLiteral("plugins/known"), known);
        reloadItems();
        clearDetail();
        rebuild();
        refreshStats();
    });
    dLay->addWidget(m_dMsg);
    m_dKv = new QWidget(body);
    m_dKvGrid = new QGridLayout(m_dKv);
    m_dKvGrid->setContentsMargins(0, 0, 0, 0);
    m_dKvGrid->setHorizontalSpacing(qRound(fh * 0.66));
    m_dKvGrid->setVerticalSpacing(qRound(fh * 0.45));
    m_dKvGrid->setColumnStretch(1, 1);
    dLay->addWidget(m_dKv);
    m_dTrust = selectableLabel(body, "hubTrust");
    m_dTrust->setObjectName(QStringLiteral("hubDrawerTrust"));
    dLay->addWidget(m_dTrust);
    dLay->addStretch(1);
    drawerScroll->setWidget(body);
    dOuter->addWidget(drawerScroll);
    mid->addWidget(m_drawer);
    root->addLayout(mid, 1);

    // ---- 底栏:生效说明 + 扫描统计 ----
    m_localFooter = new QFrame(this);
    m_localFooter->setObjectName(QStringLiteral("hubLocalFooter"));
    m_localFooter->setProperty("janusHubBar", QStringLiteral("foot"));
    auto* footLay = new QHBoxLayout(m_localFooter);
    footLay->setContentsMargins(qRound(fh * 0.9), qRound(fh * 0.6), qRound(fh * 0.9), qRound(fh * 0.6));
    footLay->setSpacing(qRound(fh * 0.9));
    auto* hint = new QLabel(qtTrId("切换启停将在下次启动生效。"), m_localFooter);
    hint->setObjectName(QStringLiteral("hubHint"));
    m_foot = new QLabel(m_localFooter);
    m_foot->setObjectName(QStringLiteral("hubFoot"));
    m_foot->setProperty("janusRole", QStringLiteral("faint"));
    footLay->addWidget(hint);
    footLay->addWidget(m_foot);
    footLay->addStretch(1);
    root->addWidget(m_localFooter);

    connect(m_nav, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0) return;
        m_recoveryPluginId.clear();
        m_view = viewForRow(row);
        rebuild();
    });
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& q) {
        m_recoveryPluginId.clear();
        m_query = q;
        rebuild();
    });
    connect(m_list, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it, int) {
        const QString id = it ? it->data(0, kIdRole).toString() : QString();
        if (!id.isEmpty()) selectRow(id);
    });
    connect(m_list, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* it) {
        const QString id = it ? it->data(0, kIdRole).toString() : QString();
        if (!id.isEmpty() && id != m_detailId) selectRow(id);
    });

    clearDetail();
    m_nav->setCurrentRow(0);    // 触发首次 rebuild
    refreshStats();
}

void PluginHubWindow::rescan() {
    // 只登记新条目(DLL 不热装,激活待重启,提示语义同 hubHint);
    // 重扫后刷新数据源(Codex review 高级项:m_items 是快照)。
    if (m_plugins) m_plugins->scan(hubPluginsDir());
    reloadItems();
    if (!m_recoveryPluginId.isEmpty()) {
        focusPlugin(m_recoveryPluginId);
        return;
    }
    rebuild();
    refreshStats();
}

void PluginHubWindow::reloadItems() {
    m_items = m_plugins ? toHubItems(m_plugins->entries()) : QVector<HubItem>{};
    if (!m_config) return;
    const QVariantMap before = m_config->get(QStringLiteral("plugins/known")).toMap();
    const QVariantMap known = rememberPlugins(m_items, before);
    if (known != before) m_config->set(QStringLiteral("plugins/known"), known);
    m_items += missingPlugins(m_items, known);
}

void PluginHubWindow::rebuild() {
    if (!m_list || !m_stack) return;
    const bool market = m_view == HubView::Market;
    m_drawer->setVisible(!market);
    m_localFooter->setVisible(!market);
    m_openDir->setVisible(!market);
    m_rescan->setVisible(!market);
    if (market) {
        m_market->setSearch(m_query);
        m_stack->setCurrentWidget(m_market);
        m_market->ensureInitialized();
        return;
    }
    m_list->clear();
    m_stack->setCurrentIndex(0);

    const QVector<HubItem> filtered = filterHub(m_items, m_view, m_query);
    const QVector<HubTierGroup> groups = groupHubByCategory(filtered);
    for (const HubTierGroup& g : groups) {
        auto* gi = new QTreeWidgetItem(m_list);
        gi->setText(0, g.title);
        gi->setData(0, kGroupRole, qtTrId("%1 个").arg(g.rows.size()));
        gi->setFirstColumnSpanned(true);
        gi->setFlags(Qt::ItemIsEnabled);
        gi->setExpanded(true);
        for (const HubItem& h : g.rows) {
            auto* it = new QTreeWidgetItem(gi);
            it->setText(ColName, h.name);
            it->setToolTip(ColName, h.id);
            it->setText(ColCategory, hubCategoryLabel(h));
            it->setText(ColVersion, h.version.isEmpty() ? QStringLiteral("—") : h.version);
            it->setText(ColStatus, hubStatusText(h));
            it->setData(ColStatus, kToneRole, hubStatusTone(h));
            it->setData(0, kIdRole, h.id);
            it->setData(0, kIconRole, iconFor(h));
            if (!h.error.isEmpty()) it->setToolTip(ColStatus, h.error);
            if (h.missing) continue;   // 插件文件不在,没有可启停的东西

            auto* sw = new HubSwitch(m_list);
            sw->setProperty("pluginId", h.id);
            sw->setAccessibleName(qtTrId("启用 %1").arg(h.name));
            sw->setChecked(h.enabled);                  // 先设初态……
            const QString id = h.id;
            connect(sw, &QCheckBox::toggled, this,      // ……再连信号，避免构造期误触发
                    [this, id](bool on) { onToggle(id, on); });
            m_list->setItemWidget(it, ColSwitch, sw);   // 开关直接做单元格部件(读屏 / 测试按 itemWidget 找)
        }
    }
}

void PluginHubWindow::onToggle(const QString& id, bool on) {
    if (m_plugins) m_plugins->setPluginEnabled(id, on);   // 持久化期望:下次启动是否加载
    for (HubItem& h : m_items) {
        if (h.id != id) continue;
        h.enabled = on;                                    // 仅改期望;运行态 state 不变
        // 状态字按运行态 + 期望重算:运行中的照旧「已启用」,没加载的变「启用后需重启 /
        // 已禁用」。不重排列表(本会话已加载的插件不会被卸载,不能挪出「已启用」)。
        for (int g = 0; g < m_list->topLevelItemCount(); ++g)
            for (int r = 0; r < m_list->topLevelItem(g)->childCount(); ++r) {
                auto* it = m_list->topLevelItem(g)->child(r);
                if (it->data(0, kIdRole).toString() != id) continue;
                it->setText(ColStatus, hubStatusText(h));
                it->setData(ColStatus, kToneRole, hubStatusTone(h));
            }
        if (m_detailId == id) showDetail(h);
        break;
    }
    refreshStats();
}

void PluginHubWindow::refreshStats() {
    if (!m_foot) return;
    const HubStats s = hubStats(m_items);
    m_foot->setText(qtTrId("已扫描 %1 个插件 · %2 已启用").arg(s.scanned).arg(s.enabled));
    // 左栏数量与点进去看到的行数同一套判定。
    const HubView views[] = {HubView::Installed, HubView::Enabled, HubView::Disabled, HubView::Problem};
    for (int i = 0; i < 4 && i < m_nav->count(); ++i) {
        const int n = int(filterHub(m_items, views[i], {}).size());
        m_nav->item(i)->setData(kNavCountRole, QString::number(n));
        m_nav->item(i)->setData(Qt::AccessibleTextRole,
                                QStringLiteral("%1 · %2").arg(m_nav->item(i)->text()).arg(n));
    }
}

void PluginHubWindow::clearDetail() {
    m_detailId.clear();
    m_dHead->hide();
    m_dKv->hide();
    m_dTrust->hide();
    m_dTrust->clear();
    m_dName->clear();
    m_dVer->clear();
    m_dStatus->clear();
    m_dIcon->clear();
    while (QLayoutItem* item = m_dKvGrid->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (QPushButton* b : {m_dEnable, m_dCopy, m_dRescan, m_dRestart, m_dForget}) b->hide();
    m_dMsg->setProperty("janusHubMsg", QStringLiteral("off"));
    m_dMsg->style()->unpolish(m_dMsg);
    m_dMsg->style()->polish(m_dMsg);
    m_drawerBody->setText(qtTrId("选择左侧插件查看详情。"));
    m_dMsg->show();
}

void PluginHubWindow::showDetail(const HubItem& h) {
    if (!m_drawerBody) return;
    clearDetail();
    m_detailId = h.id;
    const int fh = fontMetrics().height();
    m_dHead->show();
    m_dIcon->setPixmap(cachedIcon(iconFor(h), token(this, ThemeToken::TextMuted), qRound(fh * 1.2),
                                  devicePixelRatioF()));
    m_dName->setText(h.name);
    m_dVer->setText(h.version.isEmpty() ? QString()
                    : h.missing ? qtTrId("上次记录 v%1").arg(h.version)
                                : QStringLiteral("v%1").arg(h.version));
    m_dVer->setVisible(!h.version.isEmpty());
    const QString tone = hubStatusTone(h);
    m_dStatus->setText(hubStatusText(h));
    m_dStatus->setProperty("janusTone", tone);
    m_dStatus->style()->unpolish(m_dStatus);
    m_dStatus->style()->polish(m_dStatus);

    // 状态说明 + 下一步。错误原文一律写进说明(复制按钮复制的就是它)。
    QString msg;
    if (h.missing) {
        msg = qtTrId("未找到插件。请在插件中心检查此插件是否已安装，或重新扫描本地插件。");
        m_dRescan->show();
        m_dForget->setVisible(m_config != nullptr);
    } else if (h.state == PluginState::Error) {
        msg = qtTrId("插件加载失败。") + QLatin1Char(' ')
            + (h.error.isEmpty() ? qtTrId("请检查插件后重新扫描，并重启应用。") : h.error);
        m_dRescan->show();
    } else if (h.state != PluginState::Active && h.enabled) {
        msg = qtTrId("启用后需重启。插件已设为启用，但本次会话尚未加载。");
        m_dRestart->show();
    } else if (h.state != PluginState::Active) {
        msg = qtTrId("插件已禁用。启用后，下次启动时加载。");
        m_dEnable->show();
    }
    // 任何状态下带着的错误原文都写出来(加载失败那条已经含它)。
    if (!h.error.isEmpty() && h.state != PluginState::Error)
        msg += (msg.isEmpty() ? QString() : QString(QLatin1Char('\n'))) + h.error;
    m_dCopy->setVisible(!h.error.isEmpty());
    m_drawerBody->setText(msg);
    m_dMsg->setVisible(!msg.isEmpty());
    m_dMsg->setProperty("janusHubMsg", tone);
    m_dMsg->style()->unpolish(m_dMsg);
    m_dMsg->style()->polish(m_dMsg);

    // 键值:作者 / 分类 / 依赖 / 库路径(没有的项不列)。
    int row = 0;
    const auto addKv = [this, &row](const QString& k, const QString& v, bool mono = false) {
        if (v.isEmpty()) return;
        auto* kl = new QLabel(k, m_dKv);
        kl->setProperty("janusRole", QStringLiteral("infoKey"));
        auto* vl = selectableLabel(m_dKv, mono ? "hubKvMono" : nullptr);
        vl->setText(v);
        m_dKvGrid->addWidget(kl, row, 0, Qt::AlignTop);
        m_dKvGrid->addWidget(vl, row, 1);
        ++row;
    };
    addKv(qtTrId("作者"), h.author);
    addKv(qtTrId("分类"), h.category.isEmpty() ? QString() : hubCategoryLabel(h));
    addKv(qtTrId("依赖"), h.dependsOn.join(QStringLiteral(", ")));
    addKv(qtTrId("库路径"), h.missing && !h.libraryPath.isEmpty()
                               ? h.libraryPath + qtTrId("（文件不存在）") : h.libraryPath, true);
    m_dKv->setVisible(row > 0);

    QStringList trust{qtTrId("运行信任：进程内完全信任（与宿主同权）"),
                      qtTrId("声明权限（仅说明，尚非沙箱强制）：")
                          + (h.permissions.isEmpty() ? qtTrId("未声明")
                                                     : h.permissions.join(QStringLiteral("、")))};
    m_dTrust->setText(trust.join(QLatin1Char('\n')));
    m_dTrust->show();
}

void PluginHubWindow::showMissing(const QString& id) {
    clearDetail();
    m_drawerBody->setText(qtTrId("未找到插件：%1").arg(id) + QLatin1Char('\n')
        + qtTrId("请检查本地插件是否已安装，或使用“重新扫描”更新列表。"));
    m_dMsg->setProperty("janusHubMsg", QStringLiteral("restart"));
    m_dMsg->style()->unpolish(m_dMsg);
    m_dMsg->style()->polish(m_dMsg);
    m_dRescan->show();
}

// ── 可测种子 ──────────────────────────────────────────────────────────────
void PluginHubWindow::setView(HubView v) {
    m_view = v;
    if (m_nav) { QSignalBlocker b(m_nav); m_nav->setCurrentRow(rowForView(v)); }
    rebuild();
}

void PluginHubWindow::setSearch(const QString& q) {
    m_query = q;
    if (m_search && m_search->text() != q) { QSignalBlocker b(m_search); m_search->setText(q); }
    rebuild();
}

int PluginHubWindow::visibleRowCount() const {
    if (m_view == HubView::Market) return m_market ? m_market->visibleRowCount() : 0;
    if (!m_list) return 0;
    int n = 0;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i)
        n += m_list->topLevelItem(i)->childCount();
    return n;
}

QString PluginHubWindow::statsText() const { return m_foot ? m_foot->text() : QString(); }

void PluginHubWindow::selectRow(const QString& id) {
    if (m_view == HubView::Market) { if (m_market) m_market->selectEntry(id); return; }
    for (const HubItem& h : m_items)
        if (h.id == id) { showDetail(h); return; }
}

void PluginHubWindow::focusPlugin(const QString& id) {
    m_recoveryPluginId = id;
    reloadItems();
    setView(HubView::Installed);
    setSearch(id);
    refreshStats();
    for (const auto& item : m_items) {
        if (item.id != id) continue;
        showDetail(item);
        for (int group = 0; group < m_list->topLevelItemCount(); ++group) {
            auto* parent = m_list->topLevelItem(group);
            for (int row = 0; row < parent->childCount(); ++row) {
                auto* current = parent->child(row);
                if (current->data(0, kIdRole).toString() == id) {
                    m_list->setCurrentItem(current);
                    m_list->scrollToItem(current);
                    m_list->setFocus();
                    return;
                }
            }
        }
        return;
    }
    showMissing(id);
    m_search->setFocus();
}

bool PluginHubWindow::marketShown() const {
    return m_stack && m_stack->currentWidget() == m_market;
}

QString PluginHubWindow::detailText() const {
    if (m_view == HubView::Market) return m_market ? m_market->detailText() : QString();
    QStringList parts;
    for (const QLabel* l : {m_dName, m_dVer, m_dStatus})
        if (!m_dHead->isHidden() && !l->text().isEmpty()) parts << l->text();
    if (!m_dMsg->isHidden()) parts << m_drawerBody->text();
    if (!m_dKv->isHidden())
        for (int r = 0; r < m_dKvGrid->rowCount(); ++r) {
            auto* k = m_dKvGrid->itemAtPosition(r, 0);
            auto* v = m_dKvGrid->itemAtPosition(r, 1);
            if (k && v && k->widget() && v->widget())
                parts << qobject_cast<QLabel*>(k->widget())->text() + QStringLiteral("：")
                             + qobject_cast<QLabel*>(v->widget())->text();
        }
    if (!m_dTrust->isHidden()) parts << m_dTrust->text();
    return parts.join(QLatin1Char('\n'));
}

void PluginHubWindow::closeEvent(QCloseEvent* event) {
    if (m_market) m_market->shutdown();
    QWidget::closeEvent(event);
}

void PluginHubWindow::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange
        || event->type() == QEvent::StyleChange) {
        applyTheme();
    }
}

void PluginHubWindow::applyTheme() {
    if (m_applyingTheme) return;
    m_applyingTheme = true;
    const auto resetGuard = qScopeGuard([this] { m_applyingTheme = false; });

    if (m_dIcon && !m_detailId.isEmpty()) {
        for (const HubItem& h : std::as_const(m_items)) {
            if (h.id == m_detailId) {
                const int fh = fontMetrics().height();
                m_dIcon->setPixmap(cachedIcon(iconFor(h), token(this, ThemeToken::TextMuted),
                                              qRound(fh * 1.2), devicePixelRatioF()));
                break;
            }
        }
    }
    if (m_list && m_list->viewport()) m_list->viewport()->update();
    if (m_nav && m_nav->viewport()) m_nav->viewport()->update();
}

}  // namespace janus::ui
