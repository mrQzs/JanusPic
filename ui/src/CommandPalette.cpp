#include <QCoreApplication>
#include "CommandPalette.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IconRepository.h"
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QGridLayout>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QMenu>
#include <QPainter>
#include <QPixmapCache>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace janus::ui {
using namespace janus::uikit;

namespace {
enum Roles {
    IsHeaderRole = Qt::UserRole + 1,
    TitleRole,
    ShortcutRole,
    PluginCodeRole,
    MatchStartRole,
    MatchLenRole,
    CmdIndexRole,
    IsEmptyRole,        // 片3:空态大块行(34px 图标+居中文案)
    FallbackIconRole,   // 片4:动作无图标时的分类图标 id(delegate 按态染色)
    CategoryRole,       // B10-01:最近执行行右侧的分组名
    ReasonRole,         // B10-01:不可用原因(警示描边小签)
    FixRole,            // B10-01:原因后的下一步(强调色文字)
    IsGridRole,         // B10-01:功能组卡片行(行内放部件,委托不画)
    CategoryKeyRole,    // B10-01:分组头对应的分类(卡片跳转定位)
};

// 片3(设计 palette.js CATS):分组头 13px 分类图标映射;未知分类无图。
const char* headerIconId(const QString& title) {
    static const QHash<QString, const char*> kMap{
        {qtTrId("文件"), "folder"},
        {qtTrId("视图"), "fit"},
        {qtTrId("几何变换"), "crop"},
        {qtTrId("调整"), "adjust"},
        {qtTrId("标注 · 修饰"), "annotate"},
        {qtTrId("工具"), "magnifier"},
        {qtTrId("设置"), "settings"},
        {qtTrId("插件"), "plugins"},
        {qtTrId("帮助"), "info"},
        {qtTrId("最近执行"), "clock"},
        {qtTrId("命令结果"), "plugins"},
        {qtTrId("全部功能"), "grid"},
        {qtTrId("相近的功能"), "search"},
    };
    return kMap.value(title, nullptr);
}

// 复核中1:全局 QSS 以 px 钉字号时 pointSizeF()==-1,按 point 缩放会被
// Qt 忽略——像素/点两口径分别缩放。
void scaleFont(QFont& f, qreal k) {
    if (f.pixelSize() > 0)
        f.setPixelSize(qMax(8, qRound(f.pixelSize() * k)));
    else
        f.setPointSizeF(f.pointSizeF() * k);
}

class RowDelegate : public QStyledItemDelegate {
public:
    explicit RowDelegate(const PaletteColors* c, QObject* p = nullptr)
        : QStyledItemDelegate(p), m_c(c) {}

    QSize sizeHint(const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        // 片4:行高 fontMetrics 派生(字号缩放/大字体下不裁切),设计
        // 值为下限(空态150/头28/行44≈设计48-视觉余量)。
        const int fh = opt.fontMetrics.height();
        if (idx.data(IsGridRole).toBool())
            return idx.data(Qt::SizeHintRole).toSize();
        if (idx.data(IsEmptyRole).toBool())
            return QSize(0, qMax(150, fh * 2 + 118));
        if (idx.data(IsHeaderRole).toBool())
            return QSize(0, qMax(28, fh + 12));
        return QSize(0, qMax(44, fh + 26));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        const PaletteColors& c = *m_c;
        const QRect r = opt.rect;
        if (idx.data(IsGridRole).toBool()) return;   // 卡片是行内部件,自己画
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);

        // 片3(设计 .pal-empty):空态大块——34px search 图标+居中文案。
        if (idx.data(IsEmptyRole).toBool()) {
            const QPixmap pm = qvariant_cast<QPixmap>(idx.data(Qt::DecorationRole));
            const int cx = r.center().x();
            int y = r.top() + 42;
            if (!pm.isNull()) {
                const int pw = int(pm.deviceIndependentSize().width());
                p->drawPixmap(cx - pw / 2, y, pm);
                y += int(pm.deviceIndependentSize().height()) + 12;
            }
            p->setPen(c.textFaint);
            p->drawText(QRect(r.left() + 20, y, r.width() - 40,
                              r.bottom() - y),
                        Qt::AlignHCenter | Qt::AlignTop,
                        idx.data(Qt::DisplayRole).toString());
            p->restore();
            return;
        }

        if (idx.data(IsHeaderRole).toBool()) {
            // 片3(设计 .pal-group):13px 分类图标 + 加字距小号标题。
            int textLeft = r.left() + 14;
            const QPixmap pm = qvariant_cast<QPixmap>(idx.data(Qt::DecorationRole));
            if (!pm.isNull()) {
                const int pw = int(pm.deviceIndependentSize().width());
                p->drawPixmap(textLeft, r.center().y() - pw / 2, pm);
                textLeft += pw + 7;
            }
            p->setPen(c.textFaint);
            QFont f = opt.font; f.setBold(true);
            scaleFont(f, 0.82);
            f.setLetterSpacing(QFont::AbsoluteSpacing, 1.0);   // 设计 .1em 近似
            p->setFont(f);
            p->drawText(QRect(textLeft, r.top(), r.right() - 12 - textLeft,
                              r.height()),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        idx.data(Qt::DisplayRole).toString());
            p->restore();
            return;
        }

        const bool sel      = opt.state & QStyle::State_Selected;
        const bool disabled = !(idx.flags() & Qt::ItemIsEnabled);

        if (sel) {
            const QRectF bg = r.adjusted(6, 3, -6, -3);
            p->setPen(Qt::NoPen); p->setBrush(c.accentSoft);
            p->drawRoundedRect(bg, 6, 6);
            p->setBrush(c.accent);
            p->drawRoundedRect(QRectF(r.left(), r.top() + 7, 3, r.height() - 14), 1.5, 1.5);
        }

        // 图标块
        const QRect tile(r.left() + 14, r.center().y() - 15, 30, 30);
        p->setPen(QPen(c.hairline, 1));
        p->setBrush(sel ? c.accentFill : c.sunken);
        p->drawRoundedRect(tile, 6, 6);
        const QIcon ic = qvariant_cast<QIcon>(idx.data(Qt::DecorationRole));
        if (!ic.isNull()) {
            ic.paint(p, tile.adjusted(6, 6, -6, -6), Qt::AlignCenter,
                     disabled ? QIcon::Disabled : QIcon::Normal);
        } else if (const QString fid = idx.data(FallbackIconRole).toString();
                   !fid.isEmpty()) {
            // 片4:分类图标兜底(设计行图标恒在);按选中态反白/常态 faint
            // 染色,QPixmapCache 防逐帧 SVG 渲染。
            const QColor tint = sel ? c.onAccent
                                    : (disabled ? c.hairline : c.textFaint);
            const qreal dpr = opt.widget ? opt.widget->devicePixelRatioF() : 1.0;
            const QString key = QStringLiteral("cmdpal:%1:%2:%3")
                                    .arg(fid, tint.name(QColor::HexArgb))
                                    .arg(dpr);
            QPixmap pm;
            if (!QPixmapCache::find(key, &pm)) {
                pm = IconRepository::pixmap(fid, tint, 17, dpr);
                QPixmapCache::insert(key, pm);
            }
            p->drawPixmap(tile.center().x() - 8, tile.center().y() - 8, pm);
        }

        // 标题（命中高亮）
        const QString title = idx.data(TitleRole).toString();
        const int ms = idx.data(MatchStartRole).toInt();
        const int ml = idx.data(MatchLenRole).toInt();
        const int textLeft = tile.right() + 12;
        const QString sc = idx.data(ShortcutRole).toString();
        const QString code = idx.data(PluginCodeRole).toString();

        const QFontMetrics fm(opt.font);
        // 片4(设计 kbd):快捷键拆逐键小方片(mono 感小号字,min 20 宽,
        // 间隔 4);宽度先量后画,标题让位。
        QFont keyFont = opt.font;
        scaleFont(keyFont, 0.85);
        const QFontMetrics kfm(keyFont);
        const int chipH = kfm.height() + 6;
        QStringList keys = splitShortcutKeys(sc);
        QList<int> keyW;
        int keysTotal = 0;
        for (const QString& k : keys) {
            const int w = qMax(20, kfm.horizontalAdvance(k) + 12);
            keyW << w;
            keysTotal += w;
        }
        if (!keys.isEmpty()) keysTotal += (keys.size() - 1) * 4;
        // 复核中3+确认轮中:快捷键区宽度预算——含插件码徽标一并计入,
        // 超出「标题保底 8 字」即隐藏快捷键区,不覆盖标题与图标区。
        const int titleMinW = fm.horizontalAdvance(QChar(0x4E2D)) * 8;
        const int codeReserve =
            code.isEmpty() ? 0 : fm.horizontalAdvance(code) + 10 + 8;
        // B10-01:有下一步时它占快捷键的位置(这类行本来就没有可用快捷键)。
        const QString fix = idx.data(FixRole).toString();
        if (!fix.isEmpty()) keys.clear();
        if (!keys.isEmpty()
            && keysTotal + 22 + codeReserve
                   > r.width() - 56 - 14 - titleMinW) {
            keys.clear();
            keyW.clear();
            keysTotal = 0;
        }
        int rightReserve = keys.isEmpty() ? 14 : keysTotal + 22;
        QFont smallFont = opt.font;
        scaleFont(smallFont, 0.85);
        const QFontMetrics sfm(smallFont);
        QRect fixRect;
        if (!fix.isEmpty()) {
            QFont bold = smallFont; bold.setBold(true);
            const int fw = QFontMetrics(bold).horizontalAdvance(fix);
            fixRect = QRect(r.right() - 14 - fw, r.top(), fw, r.height());
            rightReserve = fw + 14 + 10;
        }
        const QString reason = idx.data(ReasonRole).toString();
        QRect reasonRect;
        if (!reason.isEmpty()) {
            const int rw = sfm.horizontalAdvance(reason) + 16;
            reasonRect = QRect(r.right() - rightReserve - rw,
                               r.center().y() - (sfm.height() + 6) / 2, rw, sfm.height() + 6);
            rightReserve += rw + 8;
        }
        const QString category = idx.data(CategoryRole).toString();
        QRect categoryRect;
        if (!category.isEmpty()) {
            const int cw = sfm.horizontalAdvance(category);
            categoryRect = QRect(r.right() - rightReserve - cw, r.top(), cw, r.height());
            rightReserve += cw + 12;
        }
        // 插件码徽标(设计 .pl,mono 小字,快捷键左侧)。
        QRect codeRect;
        if (!code.isEmpty()) {
            const int cw = fm.horizontalAdvance(code) + 10;
            codeRect = QRect(r.right() - rightReserve - cw,
                             r.center().y() - 10, cw, 20);
            rightReserve += cw + 8;
        }
        const QRect titleRect(textLeft, r.top(), r.right() - textLeft - rightReserve, r.height());

        const QColor base = disabled ? c.textFaint : (sel ? c.accent : c.text);
        p->setFont(opt.font);
        if (ml > 0 && ms >= 0 && ms + ml <= title.size()) {
            p->save();
            p->setClipRect(titleRect);   // 长标题命中不画进徽标/快捷键区
            int x = titleRect.left();
            const int y = titleRect.center().y() + fm.ascent() / 2 - 1;
            auto draw = [&](const QString& s, const QColor& col) {
                p->setPen(col); p->drawText(x, y, s); x += fm.horizontalAdvance(s);
            };
            draw(title.left(ms), base);
            draw(title.mid(ms, ml), c.accent);
            draw(title.mid(ms + ml), base);
            p->restore();
        } else {
            p->setPen(base);
            p->drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft,
                        fm.elidedText(title, Qt::ElideRight, titleRect.width()));
        }

        if (!code.isEmpty()) {
            p->setPen(QPen(c.hairline, 1));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(codeRect, 4, 4);
            p->setPen(c.textFaint);
            p->drawText(codeRect, Qt::AlignCenter, code);
        }
        p->setFont(smallFont);
        if (!categoryRect.isNull()) {
            p->setPen(c.textFaint);
            p->drawText(categoryRect, Qt::AlignVCenter | Qt::AlignRight, category);
        }
        if (!reasonRect.isNull()) {
            p->setPen(QPen(c.warning, 1));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(QRectF(reasonRect).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
            p->drawText(reasonRect, Qt::AlignCenter, reason);
        }
        if (!fixRect.isNull()) {
            QFont bold = smallFont; bold.setBold(true);
            p->setFont(bold);
            p->setPen(c.accent);
            p->drawText(fixRect, Qt::AlignVCenter | Qt::AlignRight, fix);
        }

        // 快捷键逐键 kbd chips(片4)。
        if (!keys.isEmpty()) {
            p->setFont(keyFont);
            int x = r.right() - 12 - keysTotal;
            const int cy = r.center().y();
            for (int i = 0; i < keys.size(); ++i) {
                const QRect kr(x, cy - chipH / 2, keyW.at(i), chipH);
                if (keys.at(i) == QStringLiteral(", ")) {
                    // 确认轮低2:chord 段间分隔画纯文本逗号,不装键帽,
                    // 免把序列误读成同时按键。
                    p->setPen(c.textFaint);
                    p->drawText(kr, Qt::AlignCenter, QStringLiteral(","));
                } else {
                    p->setPen(QPen(c.hairline, 1));
                    p->setBrush(c.sunken);
                    p->drawRoundedRect(kr, 4, 4);
                    p->setPen(c.textFaint);
                    p->drawText(kr, Qt::AlignCenter, keys.at(i));
                }
                x += keyW.at(i) + 4;
            }
        }
        p->restore();
    }

private:
    const PaletteColors* m_c;
};

QListWidgetItem* makeHeader(const QString& title, qreal dpr,
                            const QColor& tint, const QString& iconKey = {}) {
    auto* it = new QListWidgetItem(title);
    it->setData(IsHeaderRole, true);
    // 片3:分类图标在建行时按当前主题色/DPR 生成一次(rebuild 每次
    // popup 都重跑,主题切换自然重出;绘制期不做 SVG 渲染)。
    if (const char* icon = headerIconId(iconKey.isEmpty() ? title : iconKey))
        it->setData(Qt::DecorationRole,
                    IconRepository::pixmap(QLatin1String(icon), tint, 13, dpr));
    it->setFlags(Qt::NoItemFlags);
    return it;
}

QListWidgetItem* makeEmpty(const QString& text, qreal dpr, const QColor& tint) {
    auto* it = new QListWidgetItem(text);
    it->setData(IsHeaderRole, true);
    it->setData(IsEmptyRole, true);
    it->setData(Qt::DecorationRole,
                IconRepository::pixmap(QStringLiteral("search"), tint, 34, dpr));
    it->setFlags(Qt::NoItemFlags);
    return it;
}
QListWidgetItem* makeRow(const PaletteCommand& c, int cmdIndex, int matchStart, int matchLen,
                         bool showCategory = false) {
    auto* it = new QListWidgetItem();
    if (showCategory) it->setData(CategoryRole, c.category);
    it->setData(ReasonRole, unavailableReasonFor(c));
    if (!c.unavailableReason.isEmpty()) it->setData(FixRole, c.fixLabel);
    it->setData(IsHeaderRole, false);
    it->setData(TitleRole, c.title);
    it->setData(ShortcutRole, c.shortcut);
    it->setData(PluginCodeRole, c.pluginCode);
    it->setData(MatchStartRole, matchStart);
    it->setData(MatchLenRole, matchLen);
    it->setData(CmdIndexRole, cmdIndex);
    if (c.action && !c.action->icon().isNull())
        it->setData(Qt::DecorationRole, c.action->icon());
    else if (const char* fid = headerIconId(c.category))
        it->setData(FallbackIconRole, QLatin1String(fid));   // 片4:分类兜底图
    it->setFlags(c.enabled ? (Qt::ItemIsEnabled | Qt::ItemIsSelectable) : Qt::NoItemFlags);
    // 读屏:原因和下一步也要念出来(画在行里的小签读屏看不到)。
    QString spoken = c.title;
    if (const QString reason = unavailableReasonFor(c); !reason.isEmpty())
        spoken += QStringLiteral(" · ") + reason;
    if (!c.unavailableReason.isEmpty() && !c.fixLabel.isEmpty())
        spoken += QStringLiteral(" · ") + c.fixLabel;
    it->setData(Qt::AccessibleTextRole, spoken);
    return it;
}

// B10-01 功能组卡片:分类图标 + 组名 + 组里前几条命令(真数据)。悬停洗色,点按跳到该组。
class GroupTile : public QAbstractButton {
public:
    GroupTile(const QString& name, const QString& examples,
              const PaletteColors* colors, QWidget* parent)
        : QAbstractButton(parent), m_examples(examples), m_c(colors) {
        setText(name);
        setAccessibleName(name);
        setAccessibleDescription(examples);
        setToolTip(examples);
        setFocusPolicy(Qt::NoFocus);   // 焦点留在搜索框(键盘照常上下选命令)
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
    }
    QSize sizeHint() const override {
        const int fh = fontMetrics().height();
        return {fh * 7, qMax(64, fh * 2 + 30)};
    }

protected:
    void paintEvent(QPaintEvent*) override {
        if (!m_c) return;
        const PaletteColors& c = *m_c;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(QPen(c.hairline, 1));
        p.setBrush(underMouse() ? c.hover : QColor(Qt::transparent));
        p.drawRoundedRect(box, 8, 8);
        const int pad = 10;
        int x = pad;
        const QFontMetrics fm(font());
        const int lineY = pad;
        if (const char* icon = headerIconId(text())) {
            const qreal dpr = devicePixelRatioF();
            const QString key = QStringLiteral("cmdpal-tile:%1:%2:%3")
                                    .arg(QLatin1String(icon), c.textFaint.name()).arg(dpr);
            QPixmap pm;
            if (!QPixmapCache::find(key, &pm)) {
                pm = IconRepository::pixmap(QLatin1String(icon), c.textFaint, 15, dpr);
                QPixmapCache::insert(key, pm);
            }
            p.drawPixmap(x, lineY + (fm.height() - 15) / 2, pm);
            x += 15 + 6;
        }
        QFont bold = font(); bold.setBold(true);
        p.setFont(bold);
        p.setPen(c.text);
        p.drawText(QRect(x, lineY, width() - x - pad, fm.height()), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(bold).elidedText(text(), Qt::ElideRight, width() - x - pad));
        QFont small = font();
        scaleFont(small, 0.85);
        p.setFont(small);
        p.setPen(c.textFaint);
        const QRect exRect(pad, lineY + fm.height() + 4, width() - 2 * pad, height() - lineY - fm.height() - 4 - pad / 2);
        p.drawText(exRect, Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, m_examples);
    }

private:
    QString m_examples;
    const PaletteColors* m_c = nullptr;
};
}  // namespace

CommandPalette::CommandPalette(janus::core::ICoreContext* ctx, QWidget* parent)
    : QWidget(parent), m_ctx(ctx) {
    setObjectName(QStringLiteral("commandPalette"));
    hide();

    m_panel = new QFrame(this);
    m_panel->setObjectName(QStringLiteral("cmdPalettePanel"));

    m_search = new QLineEdit(m_panel);
    m_search->setObjectName(QStringLiteral("cmdPaletteSearch"));
    m_search->setPlaceholderText(qtTrId("搜索命令、插件、设置… 试试「调色 / crop / shuiyin / P16」"));
    m_search->setClearButtonEnabled(true);

    // S-CMD 片1(设计 .pal-search):搜索行=20px 放大镜 + 输入框 +
    // 「命令」模式 pill + Esc kbd chip,行底 hairline(QSS 段)。
    m_searchRow = new QFrame(m_panel);
    m_searchRow->setObjectName(QStringLiteral("cmdPaletteSearchRow"));
    auto* srLay = new QHBoxLayout(m_searchRow);
    srLay->setContentsMargins(16, 0, 16, 0);
    srLay->setSpacing(11);
    m_searchIcon = new QLabel(m_searchRow);
    m_searchIcon->setObjectName(QStringLiteral("cmdPaletteSearchIcon"));
    srLay->addWidget(m_searchIcon);
    srLay->addWidget(m_search, 1);
    m_modePill = new QLabel(qtTrId("命令"), m_searchRow);
    m_modePill->setObjectName(QStringLiteral("cmdPaletteModePill"));
    srLay->addWidget(m_modePill, 0, Qt::AlignVCenter);   // 小 pill,勿纵向拉伸
    m_escChip = new QLabel(QStringLiteral("Esc"), m_searchRow);
    m_escChip->setObjectName(QStringLiteral("cmdPaletteEscChip"));
    srLay->addWidget(m_escChip, 0, Qt::AlignVCenter);

    m_list = new QListWidget(m_panel);
    m_list->setObjectName(QStringLiteral("cmdPaletteList"));
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setUniformItemSizes(false);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setItemDelegate(new RowDelegate(&m_colors, m_list));

    // S-CMD 片2(设计 .pal-foot):页脚=三组 hint(kbd chip+文字)+
    // 弹性间隔+右侧计数;40px,底色较面板体沉一层(QSS 段)。
    m_foot = new QFrame(m_panel);
    m_foot->setObjectName(QStringLiteral("cmdPaletteFoot"));
    m_foot->setFixedHeight(40);
    auto* footLay = new QHBoxLayout(m_foot);
    footLay->setContentsMargins(16, 0, 16, 0);
    footLay->setSpacing(16);
    const auto addHint = [this, footLay](const QStringList& keys,
                                         const QString& text) {
        auto* host = new QWidget(m_foot);
        auto* h = new QHBoxLayout(host);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(5);
        for (const QString& k : keys) {
            auto* chip = new QLabel(k, host);
            chip->setObjectName(QStringLiteral("cmdPaletteKeyChip"));
            chip->setAlignment(Qt::AlignCenter);
            h->addWidget(chip);
        }
        auto* lbl = new QLabel(text, host);
        lbl->setObjectName(QStringLiteral("cmdPaletteHintText"));
        h->addWidget(lbl);
        host->setObjectName(QStringLiteral("cmdPaletteHint"));
        footLay->addWidget(host);
        m_hints << host;   // 复核中4:窄面板按序折叠
    };
    addHint({QStringLiteral("↑"), QStringLiteral("↓")}, qtTrId("导航"));
    addHint({QStringLiteral("↵")}, qtTrId("执行"));
    addHint({QStringLiteral("Ctrl"), QStringLiteral("K")}, qtTrId("唤出"));
    footLay->addStretch(1);
    m_count = new QLabel(m_foot);
    m_count->setObjectName(QStringLiteral("cmdPaletteCount"));
    footLay->addWidget(m_count);

    auto* lay = new QVBoxLayout(m_panel);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    lay->addWidget(m_searchRow);
    lay->addWidget(m_list, 1);
    lay->addWidget(m_foot);

    auto* shadow = new QGraphicsDropShadowEffect(m_panel);
    shadow->setBlurRadius(40); shadow->setOffset(0, 12);
    shadow->setColor(QColor(0, 0, 0, 90));
    m_panel->setGraphicsEffect(shadow);

    connect(m_search, &QLineEdit::textChanged, this, [this](const QString&) { rebuild(); });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) { executeItem(it); });
    // 片4(设计:hover 与键盘选中同一态):悬停即换选;换选不滚动
    // (autoScroll 暂关;键盘导航的滚动语义不变)。
    m_list->setMouseTracking(true);
    m_list->viewport()->setMouseTracking(true);
    connect(m_list, &QListWidget::itemEntered, this, [this](QListWidgetItem* it) {
        if (!it || !(it->flags() & Qt::ItemIsSelectable)) return;
        // 复核低1:保存并恢复原 autoScroll,不改写复用态。
        const bool prevAuto = m_list->hasAutoScroll();
        m_list->setAutoScroll(false);
        m_list->setCurrentItem(it);
        m_list->setAutoScroll(prevAuto);
    });

    m_search->installEventFilter(this);
    if (parent) parent->installEventFilter(this);

    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (!isVisible() || !now) return;
        if (now == this || isAncestorOf(now)) return;
        dismiss();
    });
}

void CommandPalette::setCommands(const QList<PaletteCommand>& cmds) {
    for (const auto& connection : m_actionConnections)
        disconnect(connection);
    m_actionConnections.clear();
    for (const auto& menu : m_observedMenus)
        if (menu) menu->removeEventFilter(this);
    m_observedMenus.clear();
    m_commands = cmds;
    QSet<QAction*> observed;
    const auto observe = [this, &observed](QAction* action) {
        if (!action || observed.contains(action)) return;
        observed.insert(action);
        const auto refresh = [this] { if (isVisible()) rebuild(); };
        m_actionConnections.append(connect(action, &QAction::changed, this, refresh));
        m_actionConnections.append(connect(action, &QObject::destroyed, this, refresh));
    };
    for (const auto& command : m_commands) {
        observe(command.action);
        for (const auto& guard : command.enabledActions) observe(guard);
        for (const auto& menu : command.enabledMenus) {
            if (!menu) continue;
            observe(menu->menuAction());
            if (!m_observedMenus.contains(menu)) {
                menu->installEventFilter(this);
                m_observedMenus.append(menu);
            }
        }
    }
    if (isVisible()) rebuild();
}
void CommandPalette::setRecentIds(const QStringList& ids)           { m_recentIds = ids; }

void CommandPalette::popup(const QString& query) {
    if (parentWidget()) setGeometry(parentWidget()->rect());
    applyTheme();
    {
        const QSignalBlocker blocker(m_search);
        m_search->setText(query);
    }
    rebuild();
    show();
    raise();
    positionPanel();
    m_search->setFocus();
}

void CommandPalette::applyTheme() {
    using janus::plugin::IThemeService;
    using janus::plugin::ThemeToken;
    auto* ts = (m_ctx && m_ctx->services())
                   ? m_ctx->services()->get<IThemeService>() : nullptr;
    if (ts) {
        auto C = [&](ThemeToken t) { return ts->color(t); };
        m_colors.text       = C(ThemeToken::Text);
        m_colors.textFaint  = C(ThemeToken::TextFaint);
        // 强调字(选中标题/命中/模式胶囊)用 accent.ink;青填充当字只有 1.5:1。
        m_colors.accent     = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk,
                                                       ts->mode());
        m_colors.accentFill = C(ThemeToken::AccentCyan);
        m_colors.accentSoft = C(ThemeToken::AccentCyanSoft);
        m_colors.onAccent   = C(ThemeToken::TextOnAccent);
        m_colors.sunken     = C(ThemeToken::SurfaceSunken);
        m_colors.hairline   = C(ThemeToken::Hairline);
        m_colors.warning    = C(ThemeToken::Warning);
        m_colors.hover      = C(ThemeToken::SurfaceHover);
        const QColor raised  = C(ThemeToken::SurfaceRaised);
        const QColor accLine = C(ThemeToken::AccentCyanLine);
        const QColor surface = C(ThemeToken::Surface);
        const QColor muted   = C(ThemeToken::TextMuted);
        // 命令面板遮罩 overlay.scrim(绿白黑 40%、红黑黑 55%)。
        m_scrim = janus::uikit::chromeColor(janus::uikit::ChromeToken::Scrim, ts->mode());
        // 片1:本地钉字号按应用字号缩放派生(S-STATES 同款口径);设计
        // 搜索框 20px、pill/chip 11px。accent-soft/line 暗色为半透明 →
        // HexArgb。
        int scale = 100;
        if (m_ctx && m_ctx->config())
            scale = qBound(
                85,
                m_ctx->config()
                    ->get(QStringLiteral("ui/appearance/fontScale"), 100)
                    .toInt(),
                130);
        const auto spx = [scale](int base) {
            return QStringLiteral("%1px").arg(qRound(base * scale / 100.0));
        };
        const QString hairName = m_colors.hairline.name();
        const QString faintName = m_colors.textFaint.name();
        const QString sunkenName = m_colors.sunken.name();
        const QString px11 = spx(11);
        const QString px20 = spx(20);
        QString qss;
        qss += QStringLiteral(
            "#cmdPalettePanel{background:%1;border:1px solid %2;border-radius:14px;}")
            .arg(raised.name(), hairName);
        // 片1(设计 .pal-search):行容器持底线;输入框纯透明无边。
        qss += QStringLiteral(
            "#cmdPaletteSearchRow{border:none;border-bottom:1px solid %1;"
            "background:transparent;}")
            .arg(hairName);
        qss += QStringLiteral(
            "#cmdPaletteSearch{border:none;border-radius:0;"
            "background:transparent;padding:14px 0;font-size:%1;}")
            .arg(px20);
        qss += QStringLiteral(
            "#cmdPaletteModePill{color:%1;background:%2;border:1px solid %3;"
            "border-radius:10px;padding:3px 9px;font-weight:500;}")
            .arg(m_colors.accent.name(),
                 m_colors.accentSoft.name(QColor::HexArgb),
                 accLine.name(QColor::HexArgb));
        qss += QStringLiteral("#cmdPaletteModePill{font-size:%1;}").arg(px11);
        qss += QStringLiteral(
            "#cmdPaletteEscChip{color:%1;background:%2;border:1px solid %3;"
            "border-radius:4px;padding:3px 6px;"
            "font-family:'JetBrains Mono','SF Mono','Menlo','Consolas',monospace;}")
            .arg(faintName, sunkenName, hairName);
        qss += QStringLiteral("#cmdPaletteEscChip{font-size:%1;}").arg(px11);
        qss += QStringLiteral("#cmdPaletteList{background:transparent;border:none;}");
        // 片2(设计 .pal-foot):页脚 surface 沉一层+顶线;kbd chip
        // =mono/sunken 底/1px 键帽感;hint 文字与计数 11px faint。
        qss += QStringLiteral(
            "#cmdPaletteFoot{background:%1;border:none;border-top:1px solid %2;}")
            .arg(surface.name(), hairName);
        qss += QStringLiteral(
            "#cmdPaletteKeyChip{color:%1;background:%2;border:1px solid %3;"
            "border-radius:4px;padding:2px 6px;min-width:14px;"
            "font-family:'JetBrains Mono','SF Mono','Menlo','Consolas',monospace;}")
            .arg(muted.name(), sunkenName, hairName);
        qss += QStringLiteral("#cmdPaletteKeyChip{font-size:%1;}").arg(px11);
        qss += QStringLiteral(
            "#cmdPaletteHintText{color:%1;font-size:%2;background:transparent;}")
            .arg(faintName, px11);
        qss += QStringLiteral(
            "#cmdPaletteCount{color:%1;font-size:%2;background:transparent;}")
            .arg(faintName, px11);
        m_panel->setStyleSheet(qss);
    } else {
        m_scrim = QColor(0, 0, 0, 110);
    }
    // 片1:放大镜按主题 faint 重染(无主题服务用默认 faint,DPR 适配)。
    if (m_searchIcon)
        m_searchIcon->setPixmap(IconRepository::pixmap(
            QStringLiteral("search"), m_colors.textFaint, 20,
            devicePixelRatioF()));
}

void CommandPalette::positionPanel() {
    const int w = qBound(280, qMin(660, width() - 48), qMax(280, width() - 16));
    const int maxH = qMax(200, qMin(560, height() - 140));
    m_panel->setFixedWidth(w);
    // 复核中4:页脚按测量折叠——三组 hint+计数总宽超出面板宽时,从
    // 「唤出」起逆序隐藏(计数恒在),窄面板不再横向裁切。
    int need = (m_count ? m_count->sizeHint().width() : 0) + 32;
    for (QWidget* h : m_hints) need += h->sizeHint().width() + 16;
    int over = need - w;
    for (int i = m_hints.size() - 1; i >= 0; --i) {
        const bool hide = over > 0;
        if (hide) over -= m_hints.at(i)->sizeHint().width() + 16;
        m_hints.at(i)->setVisible(!hide);
    }
    m_panel->setMaximumHeight(maxH);
    m_panel->adjustSize();
    const int h = qMin(maxH, m_panel->height());
    m_panel->setGeometry((width() - w) / 2, 88, w, h);
}

void CommandPalette::resizeEvent(QResizeEvent*) { if (isVisible()) positionPanel(); }

void CommandPalette::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), m_scrim);
}

void CommandPalette::mousePressEvent(QMouseEvent* e) {
    if (m_panel && !m_panel->geometry().contains(e->pos())) dismiss();
    else QWidget::mousePressEvent(e);
}

void CommandPalette::dismiss() { hide(); }

void CommandPalette::rebuild() {
    m_list->clear();
    for (auto& command : m_commands)
        refreshCommandActionState(command);
    const QString q = m_search->text().trimmed();
    bool noMatch = false;

    if (q.isEmpty()) {
        // 最近执行
        QHash<QString, int> idToIndex;
        idToIndex.reserve(m_commands.size());
        for (int i = 0; i < m_commands.size(); ++i) {
            if (!idToIndex.contains(m_commands.at(i).id))
                idToIndex.insert(m_commands.at(i).id, i);
        }
        QList<int> recentIndices;
        recentIndices.reserve(m_recentIds.size());
        for (const QString& id : m_recentIds) {
            const auto it = idToIndex.constFind(id);
            if (it != idToIndex.constEnd()) recentIndices.append(it.value());
        }
        if (!recentIndices.isEmpty()) {
            m_list->addItem(makeHeader(qtTrId("最近执行"),
                                       devicePixelRatioF(),
                                       m_colors.textFaint));
            for (int idx : recentIndices) {
                m_list->addItem(makeRow(m_commands.at(idx), idx, -1, 0, /*showCategory=*/true));
            }
        }
        // 其余按固定分类序
        const QStringList kOrder = {
            qtTrId("文件"), qtTrId("视图"), qtTrId("几何变换"),
            qtTrId("调整"), qtTrId("标注 · 修饰"), qtTrId("工具"),
            qtTrId("设置"), qtTrId("插件"), qtTrId("帮助")};
        // B10-01:先给一屏总览——每个功能组一张卡片(组名 + 组里前三条命令),
        // 点卡片跳到下面这一组;完整列表照旧在后面,键盘上下照常走。
        QList<QPair<QString, QString>> groups;
        for (const QString& cat : kOrder) {
            QStringList examples;
            for (const auto& c : std::as_const(m_commands))
                if (c.category == cat && examples.size() < 3) examples << c.title;
            if (!examples.isEmpty()) groups.append({cat, examples.join(QStringLiteral(" · "))});
        }
        if (groups.size() > 1) {
            m_list->addItem(makeHeader(qtTrId("全部功能 · %1 个功能组").arg(groups.size()),
                                       devicePixelRatioF(), m_colors.textFaint,
                                       qtTrId("全部功能")));
            auto* gridItem = new QListWidgetItem;
            gridItem->setData(IsHeaderRole, true);
            gridItem->setData(IsGridRole, true);
            gridItem->setFlags(Qt::NoItemFlags);
            QWidget* grid = buildGroupGrid(groups);
            gridItem->setData(Qt::SizeHintRole, QSize(0, grid->sizeHint().height()));
            m_list->addItem(gridItem);
            m_list->setItemWidget(gridItem, grid);
        }
        for (const QString& cat : kOrder) {
            bool head = false;
            for (int i = 0; i < m_commands.size(); ++i) {
                if (m_commands[i].category != cat) continue;
                if (!head) {
                    auto* header = makeHeader(cat, devicePixelRatioF(), m_colors.textFaint);
                    header->setData(CategoryKeyRole, cat);
                    m_list->addItem(header);
                    head = true;
                }
                m_list->addItem(makeRow(m_commands[i], i, -1, 0));
            }
        }
        // 兜底：未列入 kOrder 的分类
        for (int i = 0; i < m_commands.size(); ++i) {
            const QString& cat = m_commands[i].category;
            bool known = false;
            for (const QString& k : kOrder) if (cat == k) { known = true; break; }
            if (known) continue;
            m_list->addItem(makeRow(m_commands[i], i, -1, 0));
        }
    } else {
        const QList<int> rankedIndices = rankCommandIndices(q, m_commands);
        noMatch = rankedIndices.isEmpty();
        if (rankedIndices.isEmpty()) {
            // 片3(设计 .pal-empty):空态改大块(34px search 图标+文案)。
            m_list->addItem(makeEmpty(
                qtTrId("没有匹配「%1」的命令").arg(q),
                devicePixelRatioF(), m_colors.textFaint));
            // B10-01:按字 / 拼写相近给几条能用的(没有就不出这一段)。
            const QList<int> nearIndices = nearCommandIndices(q, m_commands, 3);
            if (!nearIndices.isEmpty()) {
                m_list->addItem(makeHeader(qtTrId("相近的功能"), devicePixelRatioF(),
                                           m_colors.textFaint));
                for (int idx : nearIndices)
                    m_list->addItem(makeRow(m_commands.at(idx), idx, -1, 0));
            }
        } else {
            m_list->addItem(makeHeader(qtTrId("命令结果 · %1 项").arg(rankedIndices.size()),
                                       devicePixelRatioF(),
                                       m_colors.textFaint, qtTrId("命令结果")));
            const QString ql = q.toLower();
            for (int idx : rankedIndices) {
                const auto& c = m_commands.at(idx);
                const int ms = c.title.toLower().indexOf(ql);
                m_list->addItem(makeRow(c, idx, ms, ms >= 0 ? ql.size() : 0));
            }
        }
    }

    selectFirstCommand();
    int cmdRows = 0;
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->flags() & Qt::ItemIsSelectable) ++cmdRows;
    // 搜不到时「相近的功能」只是建议:计数仍按命中算。
    if (noMatch) cmdRows = 0;
    // 片2 计数口径(设计 palette.js):搜索无结果「0 条结果」,否则
    // 「N 条命令」;hint 移入页脚 chips,不再挤在同一串。
    m_count->setText(!q.isEmpty() && cmdRows == 0
                         ? qtTrId("0 条结果")
                         : qtTrId("%1 条命令").arg(cmdRows));
    // 确认轮低1:计数文本变宽可能挤爆临界宽度,可见态重算页脚折叠
    // (popup 路径 rebuild 时尚未 show,由随后的 positionPanel 统一算)。
    if (isVisible()) positionPanel();
}

QWidget* CommandPalette::buildGroupGrid(const QList<QPair<QString, QString>>& groups) {
    auto* host = new QWidget;
    host->setAttribute(Qt::WA_TranslucentBackground);
    auto* grid = new QGridLayout(host);
    grid->setContentsMargins(10, 2, 10, 8);
    grid->setSpacing(6);
    constexpr int kColumns = 4;
    for (int i = 0; i < groups.size(); ++i) {
        auto* tile = new GroupTile(groups.at(i).first, groups.at(i).second,
                                   &m_colors, host);
        tile->setObjectName(QStringLiteral("cmdPaletteGroupTile"));
        const QString category = groups.at(i).first;
        connect(tile, &QAbstractButton::clicked, this, [this, category] { jumpToCategory(category); });
        grid->addWidget(tile, i / kColumns, i % kColumns);
    }
    for (int c = 0; c < kColumns; ++c) grid->setColumnStretch(c, 1);
    host->adjustSize();
    return host;
}

void CommandPalette::jumpToCategory(const QString& category) {
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem* header = m_list->item(i);
        if (header->data(CategoryKeyRole).toString() != category) continue;
        for (int j = i + 1; j < m_list->count(); ++j)
            if (m_list->item(j)->flags() & Qt::ItemIsSelectable) {
                m_list->setCurrentRow(j);
                break;
            }
        m_list->scrollToItem(header, QAbstractItemView::PositionAtTop);
        break;
    }
    m_search->setFocus();
}

void CommandPalette::selectFirstCommand() {
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->flags() & Qt::ItemIsSelectable) {
            m_list->setCurrentRow(i);
            return;
        }
    m_list->setCurrentRow(-1);
}

void CommandPalette::moveSelection(int dir) {
    const int n = m_list->count();
    if (n == 0) return;
    int cur = m_list->currentRow();
    if (cur < 0) cur = dir > 0 ? -1 : 0;
    for (int step = 0; step < n; ++step) {
        cur = (cur + dir + n) % n;
        if (m_list->item(cur)->flags() & Qt::ItemIsSelectable) {
            m_list->setCurrentRow(cur);
            return;
        }
    }
}

bool CommandPalette::executeItem(QListWidgetItem* it) {
    // 仅执行被指定的可选命令行；分组头/禁用行（非 selectable）一律忽略，
    // 避免点击分组头时误触发「当前选中」的命令（Codex P2）。
    if (!it || !(it->flags() & Qt::ItemIsSelectable)) return false;
    const int idx = it->data(CmdIndexRole).toInt();
    if (idx < 0 || idx >= m_commands.size()) return false;
    PaletteCommand c = m_commands.at(idx);
    refreshCommandActionState(c);
    if (!c.enabled || !c.action || !c.action->isEnabled()) return false;
    dismiss();
    emit commandExecuted(c.id);
    if (c.action) c.action->trigger();
    return true;
}

void CommandPalette::executeCurrent() { executeItem(m_list->currentItem()); }

bool CommandPalette::eventFilter(QObject* watched, QEvent* event) {
    if (isVisible() && event->type() == QEvent::EnabledChange
        && qobject_cast<QMenu*>(watched))
        rebuild();
    if (watched == m_search && event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        switch (ke->key()) {
            case Qt::Key_Down:     moveSelection(1);  return true;
            case Qt::Key_Up:       moveSelection(-1); return true;
            case Qt::Key_PageDown: for (int i = 0; i < 6; ++i) moveSelection(1);  return true;
            case Qt::Key_PageUp:   for (int i = 0; i < 6; ++i) moveSelection(-1); return true;
            case Qt::Key_Return:
            case Qt::Key_Enter:    executeCurrent(); return true;
            case Qt::Key_Escape:   dismiss();        return true;
            default: break;
        }
    }
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible()) {
        setGeometry(parentWidget()->rect());
        positionPanel();
    }
    return QWidget::eventFilter(watched, event);
}

// ---- 测试钩子 ----
int CommandPalette::rowCountForTest() const { return m_list->count(); }
int CommandPalette::commandRowCountForTest() const {
    int n = 0;
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->flags() & Qt::ItemIsSelectable) ++n;
    return n;
}
QString CommandPalette::currentTitleForTest() const {
    auto* it = m_list->currentItem();
    return (it && (it->flags() & Qt::ItemIsSelectable)) ? it->data(TitleRole).toString() : QString();
}
void CommandPalette::setQueryForTest(const QString& q) { m_search->setText(q); }
bool CommandPalette::activateCurrentForTest() {
    return executeItem(m_list->currentItem());
}
void CommandPalette::activateRowForTest(int row) { executeItem(m_list->item(row)); }

}  // namespace janus::ui
