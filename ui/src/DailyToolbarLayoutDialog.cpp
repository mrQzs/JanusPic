#include "DailyToolbarLayoutDialog.h"

#include "janus/uikit/ThemeTokens.h"
#include "janus/uikit/IconRepository.h"

#include <QApplication>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace janus::ui {
using namespace janus::uikit;
namespace {
using janus::uikit::ChromeToken;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

constexpr auto mimeType = "application/x-janus-daily-toolbar-tools";
constexpr int idsRole = Qt::UserRole;
constexpr int iconRole = Qt::UserRole + 1;
constexpr int tagRole = Qt::UserRole + 2;      // 行尾小标签(N 项 / 主按钮 / 下拉)
constexpr int noteRole = Qt::UserRole + 3;     // 隐藏列提示(插件未加载)
constexpr int strongRole = Qt::UserRole + 4;   // 工具组标题行加粗
constexpr int nameRole = Qt::UserRole + 5;     // 并组提示里的名字
constexpr int kRowHeight = 34;

QString toolLabel(const QString& id) {
    if (id == QLatin1String("open")) return qtTrId("打开");
    if (id == QLatin1String("browse")) return qtTrId("浏览");
    if (id == QLatin1String("prev")) return qtTrId("上一张");
    if (id == QLatin1String("next")) return qtTrId("下一张");
    if (id == QLatin1String("fit")) return qtTrId("适应窗口");
    if (id == QLatin1String("actual")) return qtTrId("实际大小");
    if (id == QLatin1String("zoomOut")) return qtTrId("缩小");
    if (id == QLatin1String("zoomIn")) return qtTrId("放大");
    if (id == QLatin1String("properties")) return qtTrId("属性");
    if (id == QLatin1String("fullscreen")) return qtTrId("全屏");
    if (id == QLatin1String("rotateLeft")) return qtTrId("向左旋转 90°");
    if (id == QLatin1String("rotateRight")) return qtTrId("向右旋转 90°");
    if (id == QLatin1String("slideshow")) return qtTrId("幻灯片放映");
    if (id == QLatin1String("compare")) return qtTrId("对比选片");
    if (id == QLatin1String("screenshotLibrary")) return qtTrId("截屏专栏");
    if (id == QLatin1String("find")) return qtTrId("查找文件名");
    if (id == QLatin1String("history")) return qtTrId("浏览历史");
    if (id == QLatin1String("saveCopy")) return qtTrId("安全另存");
    if (id == QLatin1String("copyImage")) return qtTrId("复制图像");
    if (id == QLatin1String("paste")) return qtTrId("粘贴");
    if (id == QLatin1String("print")) return qtTrId("打印");
    if (id == QLatin1String("undo")) return qtTrId("撤销");
    if (id == QLatin1String("redo")) return qtTrId("重做");
    if (id == QLatin1String("beforeAfter")) return qtTrId("前后对比");
    return id;
}

QString dailyIcon(const QString& id) {
    if (id == QLatin1String("open")) return QStringLiteral("open");
    if (id == QLatin1String("browse")) return QStringLiteral("folder");
    if (id == QLatin1String("zoomOut")) return QStringLiteral("zoom-out");
    if (id == QLatin1String("zoomIn")) return QStringLiteral("zoom-in");
    if (id == QLatin1String("properties")) return QStringLiteral("info");
    if (id == QLatin1String("rotateLeft")) return QStringLiteral("rotate-ccw");
    if (id == QLatin1String("rotateRight")) return QStringLiteral("rotate-cw");
    if (id == QLatin1String("slideshow")) return QStringLiteral("play");
    if (id == QLatin1String("compare") || id == QLatin1String("beforeAfter"))
        return QStringLiteral("compare");
    if (id == QLatin1String("screenshotLibrary")) return QStringLiteral("collection");
    if (id == QLatin1String("find")) return QStringLiteral("search");
    if (id == QLatin1String("history")) return QStringLiteral("clock");
    if (id == QLatin1String("saveCopy")) return QStringLiteral("save");
    if (id == QLatin1String("copyImage")) return QStringLiteral("copy");
    return id;   // prev / next / fit / actual / fullscreen / paste / print / undo / redo 同名
}

struct RowColors {
    QColor text, text2, faint, chip, strong, soft, ring, ink, warning;
};

RowColors rowColors(ThemeMode mode) {
    using janus::uikit::chromeColor;
    using janus::uikit::tokenColor;
    return {tokenColor(ThemeToken::Text, mode),          tokenColor(ThemeToken::TextMuted, mode),
            tokenColor(ThemeToken::TextFaint, mode),     tokenColor(ThemeToken::Hairline, mode),
            tokenColor(ThemeToken::HairlineStrong, mode), tokenColor(ThemeToken::AccentCyanSoft, mode),
            chromeColor(ChromeToken::AccentRing, mode),  chromeColor(ChromeToken::AccentInk, mode),
            tokenColor(ThemeToken::Warning, mode)};
}

// 字体可能按点数设定(pixelSize() 为 -1):按实际像素算。
int pixelsOf(const QFont& font) { return QFontInfo(font).pixelSize(); }

QFont sized(QFont font, int px, int weight = QFont::Normal) {
    font.setPixelSize(px);
    font.setWeight(QFont::Weight(weight));
    return font;
}

// 行尾小标签:圆角浅底 + 弱色小字;返回占用宽度。
int paintChip(QPainter* p, const QRect& row, int right, const QString& text, const QFont& font,
              const RowColors& c) {
    const QFontMetrics fm(font);
    const int width = fm.horizontalAdvance(text) + 14;
    const QRectF chip(right - width, row.center().y() - 10 + 0.5, width, 20);
    QPainterPath path;
    path.addRoundedRect(chip, 5, 5);
    p->fillPath(path, c.chip);
    p->setFont(font);
    p->setPen(c.text2);
    p->drawText(chip, Qt::AlignCenter, text);
    return width;
}

// The editor owns all moves. Qt's default model copy/remove must not run after
// a drop: a group and a leaf are two presentations of the same stable IDs.
class ToolDrag {
public:
    ToolDrag(QWidget* owner, QStringList known) : m_known(std::move(known)) {
        m_token = owner->property("dailyToolbarDragToken").toString();
        if (m_token.isEmpty()) {
            m_token = QUuid::createUuid().toString(QUuid::WithoutBraces);
            owner->setProperty("dailyToolbarDragToken", m_token);
        }
    }
    void schedule(QWidget* source, const QStringList& ids) const {
        if (ids.isEmpty() || source->property("dailyToolbarDragPending").toBool()) return;
        source->setProperty("dailyToolbarDragPending", true);
        // QAbstractItemView accesses its private state after startDrag returns.
        // Leave that mouseMove stack before entering OLE's nested event loop,
        // where closing the dialog can destroy the entire source view.
        const QPointer<QWidget> guard(source);
        QTimer::singleShot(0, qApp, [copy = *this, guard, ids] {
            if (!guard) return;
            if (!guard->isVisible() || !(QGuiApplication::mouseButtons() & Qt::LeftButton)) {
                guard->setProperty("dailyToolbarDragPending", false);
                return;
            }
            copy.start(guard, ids);
            if (guard) guard->setProperty("dailyToolbarDragPending", false);
        });
    }
    void start(QWidget* source, const QStringList& ids) const {
        if (ids.isEmpty()) return;
        auto* mime = new QMimeData;
        QJsonArray payload;
        payload.append(m_token);
        for (const auto& id : ids) payload.append(id);
        mime->setData(mimeType, QJsonDocument(payload).toJson(QJsonDocument::Compact));
        // Windows OLE can call QDrag after the originating editor closes.
        // Keep both the drag and its QObject source alive for the native loop;
        // the editor-scoped MIME token, not QDropEvent::source(), authorizes a
        // move. QDragPrivate stores source as a raw pointer in Qt 6.10.1.
        QPointer<QDrag> drag = new QDrag(qApp);
        const auto sourceGone = QObject::connect(source, &QObject::destroyed, drag,
                                                [] { QDrag::cancel(); });
        drag->setMimeData(mime);
        drag->exec(Qt::MoveAction, Qt::MoveAction);
        QObject::disconnect(sourceGone);
        if (drag) drag->deleteLater();
    }
    QStringList ids(const QMimeData* mime) const {
        if (!mime->hasFormat(mimeType)) return {};
        const QJsonArray payload = QJsonDocument::fromJson(mime->data(mimeType)).array();
        if (payload.size() < 2 || payload.first().toString() != m_token) return {};
        QStringList result;
        for (qsizetype i = 1; i < payload.size(); ++i) {
            const auto id = payload[i].toString();
            if (!m_known.contains(id) || result.contains(id))
                return {};
            result.append(id);
        }
        return result;
    }
private:
    QString m_token;
    QStringList m_known;
};

class ToolTree final : public QTreeWidget {
public:
    ToolTree(QWidget* owner, const QStringList& known) : QTreeWidget(owner), drag(owner, known) {
        setHeaderHidden(true);
        setDragDropMode(QAbstractItemView::DragDrop);
        setDefaultDropAction(Qt::MoveAction);
        setSelectionMode(QAbstractItemView::SingleSelection);
        setDragEnabled(true);
        setAcceptDrops(true);
        setDropIndicatorShown(false);   // 落点由行绘制:中央 = 虚线框并组,上下缘 = 插入线
        setFrameShape(QFrame::NoFrame);
        setIndentation(0);
        setRootIsDecorated(false);
        setItemsExpandable(false);      // 工具组始终展开(没有展开钮,← 不能把组收起来)
        setUniformRowHeights(true);
    }
    std::function<void(const QStringList&, QTreeWidgetItem*, int)> dropped;
    std::function<bool(const QStringList&, QTreeWidgetItem*, int)> accepts;
    QPersistentModelIndex dropIndex;
    int dropEdge = 0;
protected:
    void startDrag(Qt::DropActions) override {
        if (auto* item = currentItem()) drag.schedule(this, item->data(0, idsRole).toStringList());
    }
    void dragEnterEvent(QDragEnterEvent* event) override {
        if (!drag.ids(event->mimeData()).isEmpty()) event->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent* event) override {
        const auto ids = drag.ids(event->mimeData());
        auto* item = itemAt(event->position().toPoint());
        const int edge = edgeAt(item, event->position().y());
        if (ids.isEmpty() || (accepts && !accepts(ids, item, edge))) {
            setTarget(nullptr, 0);
            event->ignore();
            return;
        }
        setTarget(item, edge);
        event->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent* event) override {
        setTarget(nullptr, 0);
        QTreeWidget::dragLeaveEvent(event);
    }
    void dropEvent(QDropEvent* event) override {
        setTarget(nullptr, 0);
        const auto ids = drag.ids(event->mimeData());
        if (ids.isEmpty()) return;
        auto* item = itemAt(event->position().toPoint());
        const int edge = edgeAt(item, event->position().y());
        if (accepts && !accepts(ids, item, edge)) return;
        if (dropped) dropped(ids, item, edge);
        event->setDropAction(Qt::MoveAction);
        event->accept();
    }
private:
    int edgeAt(QTreeWidgetItem* item, qreal y) const {
        if (!item) return 0;
        const QRect rect = visualItemRect(item);
        const qreal relativeY = y - rect.top();
        if (relativeY < rect.height() / 4.0) return -1;
        if (relativeY >= rect.height() * 3.0 / 4.0) return 1;
        return 0;
    }
    void setTarget(QTreeWidgetItem* item, int edge) {
        const QModelIndex index = item ? indexFromItem(item) : QModelIndex();
        if (QModelIndex(dropIndex) == index && dropEdge == edge) return;
        dropIndex = index;
        dropEdge = edge;
        viewport()->update();
    }
    ToolDrag drag;
};

class HiddenTools final : public QListWidget {
public:
    HiddenTools(QWidget* owner, const QStringList& known) : QListWidget(owner), drag(owner, known) {
        setDragDropMode(QAbstractItemView::DragDrop);
        setDefaultDropAction(Qt::MoveAction);
        setDragEnabled(true);
        setAcceptDrops(true);
        setFrameShape(QFrame::NoFrame);
        setUniformItemSizes(true);
    }
    std::function<void(const QStringList&, int)> dropped;
protected:
    void startDrag(Qt::DropActions) override {
        if (auto* item = currentItem()) drag.schedule(this, {item->data(idsRole).toString()});
    }
    void dragEnterEvent(QDragEnterEvent* event) override {
        if (!drag.ids(event->mimeData()).isEmpty()) event->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent* event) override {
        if (!drag.ids(event->mimeData()).isEmpty()) event->acceptProposedAction();
    }
    void dropEvent(QDropEvent* event) override {
        const auto ids = drag.ids(event->mimeData());
        if (ids.isEmpty()) return;
        auto* item = itemAt(event->position().toPoint());
        int target = item ? row(item) : count();
        if (item && event->position().y() > visualItemRect(item).center().y()) ++target;
        if (dropped) dropped(ids, target);
        event->setDropAction(Qt::MoveAction);
        event->accept();
    }
private:
    ToolDrag drag;
};

// 一行工具(设计稿 B2-06):拖动柄、图标、名字、行尾小标签;选中 = 浅强调底 + 强调描边。
class ToolRowDelegate final : public QStyledItemDelegate {
public:
    ToolRowDelegate(const RowColors& colors, ToolTree* tree, QObject* parent)
        : QStyledItemDelegate(parent), m_colors(colors), m_tree(tree) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
        return {option.rect.width(), kRowHeight};
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        const RowColors& c = m_colors;
        const QRect rect = option.rect;
        const bool child = index.parent().isValid();
        const bool target = m_tree && QModelIndex(m_tree->dropIndex) == index;
        const int edge = m_tree ? m_tree->dropEdge : 0;
        const bool merge = target && edge == 0 && !child;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRectF block = QRectF(rect).adjusted(1, 1, -1, -1);
        if ((option.state & QStyle::State_Selected) || merge) {
            QPainterPath path;
            path.addRoundedRect(block, 6, 6);
            p->fillPath(path, c.soft);
            p->setPen(QPen(c.ring, 2, merge ? Qt::DashLine : Qt::SolidLine));
            p->drawRoundedRect(block.adjusted(1, 1, -1, -1), 5, 5);
        }
        if (target && !merge) {
            const qreal y = edge > 0 ? rect.bottom() : rect.top() + 1;
            p->setPen(QPen(c.ring, 2));
            p->drawLine(QPointF(rect.left() + 6, y), QPointF(rect.right() - 6, y));
        }
        int x = rect.left() + (child ? 34 : 6);
        if (m_tree) {
            p->setFont(sized(option.font, 10));
            p->setPen(c.faint);
            p->drawText(QRect(x, rect.top(), 10, rect.height()), Qt::AlignCenter,
                        QStringLiteral("⋮⋮"));
            x += 18;
        }
        const QString iconId = index.data(iconRole).toString();
        const QString note = index.data(noteRole).toString();
        if (!iconId.isEmpty())
            p->drawPixmap(x, rect.center().y() - 7, IconRepository::pixmap(iconId, c.text2, 16));
        x += 24;
        int right = rect.right() - 10;
        const QFont small = sized(option.font, std::max(9, pixelsOf(option.font) - 2));
        if (merge) {
            const QFont bold = sized(small, pixelsOf(small), QFont::DemiBold);
            const QString hint = qtTrId("松手：并入「%1」组").arg(index.data(nameRole).toString());
            const int width = QFontMetrics(bold).horizontalAdvance(hint);
            p->setFont(bold);
            p->setPen(c.ink);
            p->drawText(QRect(right - width, rect.top(), width, rect.height()),
                        Qt::AlignVCenter | Qt::AlignRight, hint);
            right -= width + 8;
        } else if (!note.isEmpty()) {
            const int width = QFontMetrics(small).horizontalAdvance(note);
            p->setFont(small);
            p->setPen(c.warning);
            p->drawText(QRect(right - width, rect.top(), width, rect.height()),
                        Qt::AlignVCenter | Qt::AlignRight, note);
            right -= width + 8;
        } else if (const QString tag = index.data(tagRole).toString(); !tag.isEmpty()) {
            right -= paintChip(p, rect, right, tag, small, c) + 8;
        }
        const QFont labelFont = index.data(strongRole).toBool()
            ? sized(option.font, pixelsOf(option.font), QFont::DemiBold) : option.font;
        p->setFont(labelFont);
        p->setPen(note.isEmpty() ? c.text : c.faint);
        const QRect labelRect(x, rect.top(), std::max(0, right - x), rect.height());
        p->drawText(labelRect, Qt::AlignVCenter | Qt::AlignLeft,
                    QFontMetrics(labelFont).elidedText(index.data(Qt::DisplayRole).toString(),
                                                       Qt::ElideRight, labelRect.width()));
        p->restore();
    }

private:
    RowColors m_colors;
    ToolTree* m_tree;
};

// 布局之外、位置固定的一行(模式切换器 / 编辑 / 更多 / 固定位置的通用项):不能选、
// 不能拖,画得和工具行一样但更淡;锁定的画锁,固定位置的画小标签。
class FixedToolRow final : public QWidget {
public:
    FixedToolRow(const ToolbarEditorTool& tool, const RowColors& colors, QWidget* parent)
        : QWidget(parent), m_tool(tool), m_colors(colors) {
        setObjectName(QStringLiteral("toolbarFixedRow.") + tool.id);
        setFixedHeight(kRowHeight);
        setStyleSheet(QStringLiteral("background: transparent;"));   // 叶子控件:挡掉全局铺底
        setAccessibleName(tool.label);
        setAccessibleDescription(tool.tag.isEmpty() ? qtTrId("固定，不可移除") : tool.tag);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const RowColors& c = m_colors;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRect r = rect();
        int x = 6;
        p.setOpacity(0.25);
        p.setFont(sized(font(), 10));
        p.setPen(c.faint);
        p.drawText(QRect(x, 0, 10, r.height()), Qt::AlignCenter, QStringLiteral("⋮⋮"));
        p.setOpacity(1.0);
        x += 18;
        if (!m_tool.iconId.isEmpty())
            p.drawPixmap(x, r.center().y() - 7, IconRepository::pixmap(m_tool.iconId, c.text2, 16));
        x += 24;
        int right = r.right() - 10;
        if (m_tool.tag.isEmpty()) {
            p.drawPixmap(right - 13, r.center().y() - 6,
                         IconRepository::pixmap(QStringLiteral("lock"), c.faint, 13));
            right -= 13 + 8;
        } else {
            right -= paintChip(&p, r, right, m_tool.tag,
                               sized(font(), std::max(9, pixelsOf(font()) - 2)), c) + 8;
        }
        p.setFont(font());
        p.setPen(c.text2);
        const QRect labelRect(x, 0, std::max(0, right - x), r.height());
        p.drawText(labelRect, Qt::AlignVCenter | Qt::AlignLeft,
                   fontMetrics().elidedText(m_tool.label, Qt::ElideRight, labelRect.width()));
    }

private:
    ToolbarEditorTool m_tool;
    RowColors m_colors;
};

QString accessibleText(const QString& label, const QString& tag, const QString& note) {
    QStringList parts{label};
    if (!tag.isEmpty()) parts << tag;
    if (!note.isEmpty()) parts << note;
    return parts.join(QStringLiteral("，"));
}
} // namespace

ToolbarEditorSpec ToolbarEditorSpec::daily(ThemeMode theme) {
    ToolbarEditorSpec spec;
    spec.title = qtTrId("自定义工具栏 · %1").arg(qtTrId("日常看图"));
    spec.modeId = QStringLiteral("daily");
    spec.catalog = DailyToolbarLayoutModel::dailyCatalog();
    for (const QString& id : spec.catalog.known)
        spec.tools.append({id, toolLabel(id), dailyIcon(id), {}, {}});
    spec.leading = {{QStringLiteral("mode"), qtTrId("模式切换器"), QStringLiteral("adjust"), {}, {}}};
    spec.trailing = {{QStringLiteral("edit"), qtTrId("编辑"), QStringLiteral("annotate"), {}, {}},
                     {QStringLiteral("more"), qtTrId("更多"), QStringLiteral("menu"), {}, {}}};
    spec.theme = theme;
    return spec;
}

ToolbarEditorSpec ToolbarEditorSpec::customDaily(const QString& modeName, const QString& modeId,
                                                 ThemeMode theme) {
    ToolbarEditorSpec spec;
    spec.title = qtTrId("自定义工具栏 · %1").arg(modeName);
    spec.modeId = modeId;
    spec.catalog = DailyToolbarLayoutModel::customDailyCatalog();
    for (const QString& id : spec.catalog.known)
        spec.tools.append({id, toolLabel(id), dailyIcon(id), {}, {}});
    spec.leading = {{QStringLiteral("mode"), qtTrId("模式切换器"), QStringLiteral("adjust"), {}, {}}};
    spec.trailing = {{QStringLiteral("edit"), qtTrId("编辑"), QStringLiteral("annotate"), {}, {}},
                     {QStringLiteral("more"), qtTrId("更多"), QStringLiteral("menu"), {}, {}}};
    spec.theme = theme;
    return spec;
}

DailyToolbarLayoutDialog::DailyToolbarLayoutDialog(const DailyToolbarLayout& layout,
                                                   QWidget* parent, bool unsupportedStoredSchema)
    : DailyToolbarLayoutDialog(ToolbarEditorSpec::daily(), layout, parent,
                               unsupportedStoredSchema) {}

DailyToolbarLayoutDialog::DailyToolbarLayoutDialog(const ToolbarEditorSpec& spec,
                                                   const DailyToolbarLayout& layout,
                                                   QWidget* parent, bool unsupportedStoredSchema)
    : BrandDialog({spec.title, {}, {}, {}, Tone::Accent, 900, QStringLiteral("toolbarEditor")},
                  spec.theme, parent),
      m_spec(spec), m_layout(DailyToolbarLayoutModel::normalize(layout, spec.catalog)) {
    setObjectName(QStringLiteral("dailyToolbarLayoutDialog"));
    const RowColors colors = rowColors(mode());
    QVBoxLayout* column = content();
    column->setSpacing(12);
    if (unsupportedStoredSchema) {
        auto* warning = new QLabel(qtTrId("已保存的布局来自不支持的版本，这里显示的是默认布局；点「保存布局」才会替换它。"), this);
        warning->setObjectName(QStringLiteral("dailyToolbarSchemaNotice"));
        warning->setWordWrap(true);
        column->addWidget(warning);
    }
    m_ioNotice = new QLabel(this);
    m_ioNotice->setObjectName(QStringLiteral("dailyToolbarIoNotice"));
    m_ioNotice->setWordWrap(true);
    m_ioNotice->hide();
    column->addWidget(m_ioNotice);

    const auto heading = [this](const QString& text) {
        auto* label = new QLabel(text, this);
        label->setProperty("janusToolbarEditorHead", true);
        return label;
    };
    const auto listFrame = [this](const char* name) {
        auto* frame = new QFrame(this);
        frame->setObjectName(QLatin1String(name));
        auto* box = new QVBoxLayout(frame);
        box->setContentsMargins(4, 4, 4, 4);
        box->setSpacing(0);
        return frame;
    };
    // 列表高度:设计 470;模式工具栏的固定行多,按「全部工具都显示」需要的行数放高,
    // 不出滚动条。再按屏幕可用高度封顶(含放大字号的矮屏),整窗不出屏。
    const QScreen* screen = parent ? parent->screen() : QGuiApplication::primaryScreen();
    const int available = screen ? screen->availableGeometry().height() : 900;
    const int rows = int(m_spec.leading.size() + m_spec.trailing.size() + m_spec.catalog.known.size());
    const int wanted = std::max(470, rows * kRowHeight + 10);
    const int listHeight = std::max(220, std::min(available - 320, wanted));

    auto* columns = new QHBoxLayout;
    columns->setSpacing(16);
    auto* left = new QVBoxLayout;
    left->setSpacing(8);
    auto* visibleLabel = heading(qtTrId("显示在工具栏 · 从左到右"));
    left->addWidget(visibleLabel);
    QFrame* shownFrame = listFrame("toolbarShownFrame");
    shownFrame->setFixedHeight(listHeight);
    auto* shownBox = static_cast<QVBoxLayout*>(shownFrame->layout());
    for (const auto& fixed : m_spec.leading) shownBox->addWidget(new FixedToolRow(fixed, colors, shownFrame));
    auto* visible = new ToolTree(this, m_spec.catalog.known);
    m_visible = visible;
    m_visible->setObjectName(QStringLiteral("dailyToolbarVisibleList"));
    m_visible->setAccessibleName(qtTrId("工具栏中显示"));
    m_visible->setAccessibleDescription(qtTrId("拖动排序；拖到另一项中央 = 合并为工具组"));
    m_visible->setToolTip(m_visible->accessibleDescription());
    m_visible->setItemDelegate(new ToolRowDelegate(colors, visible, m_visible));
    visibleLabel->setBuddy(m_visible);
    shownBox->addWidget(m_visible, 1);
    for (const auto& fixed : m_spec.trailing) shownBox->addWidget(new FixedToolRow(fixed, colors, shownFrame));
    left->addWidget(shownFrame);
    columns->addLayout(left, 10);

    auto* actions = new QWidget(this);
    actions->setObjectName(QStringLiteral("toolbarEditorActions"));
    actions->setFixedWidth(150);
    auto* actionColumn = new QVBoxLayout(actions);
    actionColumn->setContentsMargins(0, 26, 0, 0);
    actionColumn->setSpacing(6);
    const auto addAction = [&](const QString& text, const QString& name, const char* objectName,
                               const char* iconId, auto operation) {
        auto* button = new QPushButton(text, actions);
        button->setObjectName(QLatin1String(objectName));
        button->setAccessibleName(name);
        button->setAutoDefault(false);
        QIcon icon = IconRepository::icon(QLatin1String(iconId), colors.text, 14);
        icon.addPixmap(IconRepository::pixmap(QLatin1String(iconId), colors.faint, 14), QIcon::Disabled);
        button->setIcon(icon);
        actionColumn->addWidget(button);
        connect(button, &QPushButton::clicked, this, operation);
        return button;
    };
    m_up = addAction(qtTrId("上移"), qtTrId("上移"), "dailyToolbarUpButton", "arrow-up",
                     [this] { moveSelected(-1); });
    m_down = addAction(qtTrId("下移"), qtTrId("下移"), "dailyToolbarDownButton", "arrow-down",
                       [this] { moveSelected(1); });
    m_group = addAction(qtTrId("并入上一组"), qtTrId("并入上一组"), "dailyToolbarGroupButton",
                        "merge", [this] { groupSelected(); });
    m_ungroup = addAction(qtTrId("拆为独立按钮"), qtTrId("拆为独立按钮"),
                          "dailyToolbarUngroupButton", "split", [this] { ungroupSelected(); });
    m_hide = addAction(qtTrId("隐藏 →"), qtTrId("隐藏"), "dailyToolbarHideButton", "eye-off",
                       [this] { hideSelected(); });
    m_show = addAction(qtTrId("← 显示"), qtTrId("显示"), "dailyToolbarShowButton", "eye",
                       [this] { showSelected(); });
    m_group->setToolTip(qtTrId("工具组主按钮始终使用组内最下方的可用工具，不记忆最近使用项。"));
    actionColumn->addStretch(1);
    columns->addWidget(actions);

    auto* right = new QVBoxLayout;
    right->setSpacing(8);
    auto* hiddenLabel = heading(qtTrId("隐藏的工具"));
    right->addWidget(hiddenLabel);
    QFrame* hiddenFrame = listFrame("toolbarHiddenFrame");
    hiddenFrame->setFixedHeight(listHeight);
    auto* hidden = new HiddenTools(this, m_spec.catalog.known);
    m_hidden = hidden;
    m_hidden->setObjectName(QStringLiteral("dailyToolbarHiddenList"));
    m_hidden->setAccessibleName(qtTrId("隐藏工具"));
    m_hidden->setAccessibleDescription(qtTrId("仍可从「更多」和 Ctrl+K 找到"));
    m_hidden->setToolTip(m_hidden->accessibleDescription());
    m_hidden->setItemDelegate(new ToolRowDelegate(colors, nullptr, m_hidden));
    hiddenLabel->setBuddy(m_hidden);
    static_cast<QVBoxLayout*>(hiddenFrame->layout())->addWidget(m_hidden);
    right->addWidget(hiddenFrame);
    columns->addLayout(right, 8);
    column->addLayout(columns);

    auto* reset = addButton(qtTrId("恢复默认"), ButtonKind::Secondary,
                            QStringLiteral("dailyToolbarResetButton"));
    reset->setToolTip(qtTrId("「模式切换器」「编辑」「更多」固定保留"));
    auto* importBtn = addButton(qtTrId("导入布局…"), ButtonKind::Secondary,
                                QStringLiteral("dailyToolbarImportButton"));
    importBtn->setAccessibleName(qtTrId("导入布局"));
    importBtn->setToolTip(qtTrId("从 JSON 文件导入工具栏布局与命令引用"));
    auto* exportBtn = addButton(qtTrId("导出布局…"), ButtonKind::Secondary,
                                QStringLiteral("dailyToolbarExportButton"));
    exportBtn->setAccessibleName(qtTrId("导出布局"));
    exportBtn->setToolTip(qtTrId("将当前工具栏布局导出为 JSON 文件"));
    addButtonStretch();
    auto* cancel = addButton(qtTrId("取消"), ButtonKind::Secondary,
                             QStringLiteral("dailyToolbarCancelButton"));
    auto* save = addButton(qtTrId("保存布局"), ButtonKind::Primary,
                           QStringLiteral("dailyToolbarSaveButton"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(save, &QPushButton::clicked, this, &QDialog::accept);
    connect(reset, &QPushButton::clicked, this, [this] {
        setIoNotice({});
        m_layout = DailyToolbarLayoutModel::defaults(m_spec.catalog);
        populate();
    });
    connect(importBtn, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, qtTrId("导入工具栏布局"), {},
            qtTrId("布局文件 (*.json);;所有文件 (*)"));
        if (!path.isEmpty()) importFromFile(path);
    });
    connect(exportBtn, &QPushButton::clicked, this, [this] {
        const QString defaultName = QStringLiteral("janus-layout-%1.json")
            .arg(m_spec.modeId.isEmpty() ? QStringLiteral("daily") : m_spec.modeId);
        const QString path = QFileDialog::getSaveFileName(
            this, qtTrId("导出工具栏布局"), defaultName,
            qtTrId("布局文件 (*.json)"));
        if (!path.isEmpty()) exportToFile(path);
    });

    const auto css = [](const QColor& color) { return color.name(QColor::HexArgb); };
    setStyleSheet(QStringLiteral(
        "QFrame#toolbarShownFrame, QFrame#toolbarHiddenFrame {"
        " background: %1; border: 1px solid %2; border-radius: 8px; }"
        "QTreeWidget#dailyToolbarVisibleList, QListWidget#dailyToolbarHiddenList {"
        " background: transparent; border: none; outline: none; }"
        "QTreeWidget#dailyToolbarVisibleList::item, QListWidget#dailyToolbarHiddenList::item {"
        " background: transparent; border: none; }"
        "QLabel[janusToolbarEditorHead=\"true\"] { background: transparent; font-weight: 600;"
        " font-size: %3px; }"
        "QWidget#toolbarEditorActions { background: transparent; }"
        "QWidget#toolbarEditorActions QPushButton { text-align: left; padding: 0px 10px;"
        " min-height: 30px; font-size: %3px; }"
        "QLabel#dailyToolbarSchemaNotice, QLabel#dailyToolbarIoNotice {"
        " background: %4; border: 1px solid %5;"
        " border-radius: 10px; padding: 10px 14px; }")
        .arg(css(color(ThemeToken::Surface)), css(colors.strong))
        .arg(px(12))
        .arg(css(color(ThemeToken::SurfaceSunken)), css(colors.ring)));

    connect(m_visible, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item) m_hidden->setCurrentRow(-1);
        refreshActions();
    });
    connect(m_hidden, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
        if (item) m_visible->setCurrentItem(nullptr);
        refreshActions();
    });
    visible->dropped = [this](const QStringList& ids, QTreeWidgetItem* target, int edge) {
        dropVisible(ids, target, edge);
    };
    visible->accepts = [this](const QStringList& ids, QTreeWidgetItem* target, int edge) {
        // 拖到某一项中央(或组内成员上)= 并进那一组;评分星这类不能成组。
        if (!target || (!target->parent() && edge != 0)) return true;
        return canMerge(ids, positionOf(target->data(0, idsRole).toStringList().value(0)));
    };
    hidden->dropped = [this](const QStringList& ids, int row) { dropHidden(ids, row); };
    populate();
}

ToolbarEditorTool DailyToolbarLayoutDialog::tool(const QString& id) const {
    for (const auto& tool : m_spec.tools)
        if (tool.id == id) return tool;
    return {id, id, {}, {}, {}};
}

void DailyToolbarLayoutDialog::populate(const QString& selectedId) {
    m_visible->clear();
    m_hidden->clear();
    const auto describe = [](auto* item, const QString& label, const QString& tag,
                             const QString& note, auto setData) {
        setData(item, Qt::AccessibleTextRole, accessibleText(label, tag, note));
    };
    for (const auto& position : m_layout.positions) {
        auto* item = new QTreeWidgetItem(m_visible);
        item->setData(0, idsRole, position);
        const auto treeData = [](QTreeWidgetItem* it, int role, const QVariant& value) {
            it->setData(0, role, value);
        };
        if (position.size() == 1) {
            const ToolbarEditorTool info = tool(position.first());
            item->setText(0, info.label);
            item->setData(0, iconRole, info.iconId);
            item->setData(0, tagRole, info.tag);
            item->setData(0, nameRole, info.label);
            describe(item, info.label, info.tag, QString(), treeData);
        } else {
            // 工具组以主按钮命名:组内最下方的工具。
            const ToolbarEditorTool primary = tool(position.last());
            const QString title = qtTrId("工具组：%1").arg(primary.label);
            const QString count = qtTrId("%1 项").arg(position.size());
            item->setText(0, title);
            item->setData(0, iconRole, QStringLiteral("tool-group"));
            item->setData(0, tagRole, count);
            item->setData(0, strongRole, true);
            item->setData(0, nameRole, primary.label);
            describe(item, title, count, QString(), treeData);
            for (const auto& id : position) {
                const ToolbarEditorTool info = tool(id);
                const QString tag = id == position.last() ? qtTrId("主按钮") : info.tag;
                auto* child = new QTreeWidgetItem(item, {info.label});
                child->setData(0, idsRole, QStringList{id});
                child->setData(0, iconRole, info.iconId);
                child->setData(0, tagRole, tag);
                child->setData(0, nameRole, primary.label);
                describe(child, info.label, tag, QString(), treeData);
                if (id == selectedId) m_visible->setCurrentItem(child);
            }
            item->setExpanded(true);
        }
        if (position.size() == 1 && position.first() == selectedId) m_visible->setCurrentItem(item);
    }
    for (const auto& id : m_layout.hidden) {
        const ToolbarEditorTool info = tool(id);
        auto* item = new QListWidgetItem(info.label, m_hidden);
        item->setData(idsRole, id);
        item->setData(iconRole, info.iconId);
        item->setData(noteRole, info.note);
        describe(item, info.label, QString(), info.note,
                 [](QListWidgetItem* it, int role, const QVariant& value) { it->setData(role, value); });
        if (id == selectedId) m_hidden->setCurrentItem(item);
    }
    if (m_visible->currentItem()) m_visible->scrollToItem(m_visible->currentItem());
    refreshActions();
}

QStringList DailyToolbarLayoutDialog::selectedIds() const {
    return m_visible->currentItem() ? m_visible->currentItem()->data(0, idsRole).toStringList() : QStringList{};
}

int DailyToolbarLayoutDialog::positionOf(const QString& id) const {
    for (int i = 0; i < m_layout.positions.size(); ++i)
        if (m_layout.positions[i].contains(id)) return i;
    return -1;
}

bool DailyToolbarLayoutDialog::canMerge(const QStringList& ids, int targetPosition) const {
    if (targetPosition < 0 || targetPosition >= m_layout.positions.size()) return false;
    for (const auto& id : ids + m_layout.positions[targetPosition])
        if (m_spec.ungroupable.contains(id)) return false;
    return true;
}

// 只亮当前选择用得上的操作(设计稿:用不上的变淡)。
void DailyToolbarLayoutDialog::refreshActions() {
    bool up = false, down = false, group = false, ungroup = false, hide = false, show = false;
    if (auto* hiddenItem = m_hidden->currentItem()) {
        const int row = m_hidden->row(hiddenItem);
        up = row > 0;
        down = row < m_hidden->count() - 1;
        show = true;
    } else if (auto* shownItem = m_visible->currentItem()) {
        const QStringList ids = selectedIds();
        const int pos = positionOf(ids.value(0));
        if (pos >= 0) {
            const QStringList& position = m_layout.positions[pos];
            if (shownItem->parent()) {
                const int index = int(position.indexOf(ids.first()));
                up = index > 0;
                down = index < position.size() - 1;
            } else {
                up = pos > 0;
                down = pos < m_layout.positions.size() - 1;
            }
            group = pos > 0 && canMerge(ids, pos - 1);
            ungroup = position.size() > 1;
            hide = true;
        }
    }
    m_up->setEnabled(up);
    m_down->setEnabled(down);
    m_group->setEnabled(group);
    m_ungroup->setEnabled(ungroup);
    m_hide->setEnabled(hide);
    m_show->setEnabled(show);
}

void DailyToolbarLayoutDialog::moveSelected(int delta) {
    const ToolbarCatalog& catalog = m_spec.catalog;
    if (auto* item = m_hidden->currentItem()) {
        const int row = m_hidden->row(item);
        if (row + delta < 0 || row + delta >= m_hidden->count()) return;
        const QString id = item->data(idsRole).toString();
        m_layout = DailyToolbarLayoutModel::moveToHidden(m_layout, id, row + (delta > 0 ? 2 : -1),
                                                        catalog);
        populate(id);
        return;
    }
    const auto ids = selectedIds();
    if (ids.isEmpty()) return;
    const int pos = positionOf(ids.first());
    if (pos < 0) return;
    auto* item = m_visible->currentItem();
    if (item->parent()) {
        const int index = m_layout.positions[pos].indexOf(ids.first());
        if (index + delta < 0 || index + delta >= m_layout.positions[pos].size()) return;
        m_layout = DailyToolbarLayoutModel::stackInPosition(m_layout, ids.first(), pos,
                                                            index + (delta > 0 ? 2 : -1), catalog);
    } else {
        if (pos + delta < 0 || pos + delta >= m_layout.positions.size()) return;
        m_layout = DailyToolbarLayoutModel::movePosition(m_layout, pos, pos + (delta > 0 ? 2 : -1),
                                                         catalog);
    }
    populate(ids.first());
    // Keep whole-position selection when moving a group via the keyboard.
    if (ids.size() > 1 && m_visible->currentItem())
        m_visible->setCurrentItem(m_visible->currentItem()->parent());
}

void DailyToolbarLayoutDialog::hideSelected() {
    const auto ids = selectedIds();
    dropHidden(ids, m_layout.hidden.size());
}

void DailyToolbarLayoutDialog::showSelected() {
    if (auto* item = m_hidden->currentItem()) {
        const QString id = item->data(idsRole).toString();
        m_layout = DailyToolbarLayoutModel::moveToPosition(m_layout, id, m_layout.positions.size(),
                                                           m_spec.catalog);
        populate(id);
    }
}

void DailyToolbarLayoutDialog::groupSelected() {
    const auto ids = selectedIds();
    if (ids.isEmpty()) return;
    const int pos = positionOf(ids.first());
    if (pos <= 0 || !canMerge(ids, pos - 1)) return;
    const QString anchor = m_layout.positions[pos - 1].first();
    for (const auto& id : ids) {
        const int target = positionOf(anchor);
        m_layout = DailyToolbarLayoutModel::stackInPosition(m_layout, id, target,
                                                            m_layout.positions[target].size(),
                                                            m_spec.catalog);
    }
    populate(ids.first());
}

void DailyToolbarLayoutDialog::ungroupSelected() {
    const auto ids = selectedIds();
    if (ids.isEmpty()) return;
    const int pos = positionOf(ids.first());
    if (pos < 0 || m_layout.positions[pos].size() == 1) return;
    // A selected group splits in place; a selected member moves immediately
    // after its former group. Use the stable previous ID when indices shift.
    if (ids.size() > 1) {
        m_layout.positions.removeAt(pos);
        int target = pos;
        for (const auto& id : ids) m_layout.positions.insert(target++, QStringList{id});
    } else {
        m_layout = DailyToolbarLayoutModel::moveToPosition(m_layout, ids.first(), pos + 1,
                                                           m_spec.catalog);
    }
    populate(ids.first());
}

void DailyToolbarLayoutDialog::dropVisible(const QStringList& ids, QTreeWidgetItem* target, int edge) {
    if (ids.isEmpty()) return;
    const ToolbarCatalog& catalog = m_spec.catalog;
    const auto targetIds = target ? target->data(0, idsRole).toStringList() : QStringList{};
    for (const auto& id : ids) if (targetIds.contains(id)) return;
    const QString anchor = targetIds.value(0);
    if (target && (target->parent() || edge == 0)) {
        if (!canMerge(ids, positionOf(anchor))) return;
        int insert = target->parent() ? m_layout.positions[positionOf(anchor)].indexOf(anchor) + (edge > 0 ? 1 : 0)
                                     : m_layout.positions[positionOf(anchor)].size();
        for (const auto& id : ids) {
            const int position = positionOf(anchor);
            const int oldIndex = m_layout.positions[position].indexOf(id);
            m_layout = DailyToolbarLayoutModel::stackInPosition(m_layout, id, position, insert,
                                                                catalog);
            if (oldIndex < 0 || oldIndex >= insert) ++insert;
        }
    } else {
        int insert = target ? positionOf(anchor) + (edge > 0 ? 1 : 0) : m_layout.positions.size();
        const int from = positionOf(ids.first());
        if (from >= 0 && m_layout.positions[from] == ids)
            m_layout = DailyToolbarLayoutModel::movePosition(m_layout, from, insert, catalog);
        else {
            // A member or hidden item is detached as a standalone position.
            for (const auto& id : ids) {
                m_layout = DailyToolbarLayoutModel::moveToPosition(m_layout, id, insert, catalog);
                insert = positionOf(id) + 1;
            }
        }
    }
    populate(ids.first());
}

void DailyToolbarLayoutDialog::dropHidden(const QStringList& ids, int targetRow) {
    for (const auto& id : ids) {
        m_layout = DailyToolbarLayoutModel::moveToHidden(m_layout, id, targetRow, m_spec.catalog);
        targetRow = m_layout.hidden.indexOf(id) + 1;
    }
    populate(ids.value(0));
}

void DailyToolbarLayoutDialog::setIoNotice(const QString& text) {
    if (!m_ioNotice) return;
    m_ioNotice->setText(text);
    m_ioNotice->setVisible(!text.isEmpty());
}

bool DailyToolbarLayoutDialog::importJsonBytes(const QByteArray& bytes, QString* errorOut) {
    const auto parsed = DailyToolbarLayoutModel::fromJsonBytes(bytes, m_spec.catalog);
    if (!parsed.ok()) {
        if (errorOut) *errorOut = parsed.error;
        setIoNotice(parsed.error);
        return false;
    }
    if (!m_spec.ungroupable.isEmpty()) {
        for (const QStringList& pos : parsed.layout.positions) {
            if (pos.size() < 2) continue;
            for (const QString& id : pos) {
                if (m_spec.ungroupable.contains(id)) {
                    const QString err = qtTrId("导入的布局包含不可编组的控件，无法应用。");
                    if (errorOut) *errorOut = err;
                    setIoNotice(err);
                    return false;
                }
            }
        }
    }
    if (errorOut) errorOut->clear();
    setIoNotice({});
    m_layout = parsed.layout;
    populate();
    return true;
}

bool DailyToolbarLayoutDialog::importFromFile(const QString& path, QString* errorOut) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        const QString err = qtTrId("无法读取布局文件：%1").arg(file.errorString());
        if (errorOut) *errorOut = err;
        setIoNotice(err);
        return false;
    }
    const QByteArray bytes = file.read(DailyToolbarLayoutModel::kMaxJsonBytes + 1);
    if (bytes.size() > DailyToolbarLayoutModel::kMaxJsonBytes) {
        const QString err = qtTrId("布局文件过大，无法导入。");
        if (errorOut) *errorOut = err;
        setIoNotice(err);
        return false;
    }
    return importJsonBytes(bytes, errorOut);
}

bool DailyToolbarLayoutDialog::exportToFile(const QString& path, QString* errorOut) {
    if (path.trimmed().isEmpty()) {
        const QString err = qtTrId("未指定导出文件路径。");
        if (errorOut) *errorOut = err;
        setIoNotice(err);
        return false;
    }
    QSaveFile save(path);
    if (!save.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        const QString err = qtTrId("无法写入布局文件：%1").arg(save.errorString());
        if (errorOut) *errorOut = err;
        setIoNotice(err);
        return false;
    }
    const QByteArray payload = DailyToolbarLayoutModel::toJsonBytes(
        m_layout, m_spec.catalog, m_spec.modeId);
    if (save.write(payload) != payload.size() || !save.commit()) {
        const QString err = qtTrId("无法写入布局文件：%1").arg(save.errorString());
        if (errorOut) *errorOut = err;
        setIoNotice(err);
        return false;
    }
    if (errorOut) errorOut->clear();
    setIoNotice({});
    return true;
}
} // namespace janus::ui
