#include "MetalBar.h"

#include <QDockWidget>
#include <QEvent>
#include <QHash>
#include <QMenuBar>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QImage>
#include <QLinearGradient>
#include <QPaintDevice>
#include <QPainter>
#include <QRadialGradient>
#include <QWidget>
#include <QtMath>

namespace janus::ui {

namespace {

constexpr int kCastDepthTitle  = 8;   // 标题栏向下投影 / 光晕深度(逻辑像素)
constexpr int kCastDepthStatus = 6;   // 状态栏向上
constexpr int kBrushTileWidth  = 512; // 拉丝贴片宽(设备像素)

QColor transparentOf(QColor c) {
    c.setAlpha(0);
    return c;
}

// 拉丝纹理贴片:每行设备像素上一串随机长短的细丝,随机取亮丝或暗丝、强度
// 0–100%。固定种子 → 每次生成一致(截图可复现);按「高 × DPR × 两色」缓存。
QPixmap brushTile(const janus::uikit::MetalBarPalette& pal, int heightPx, qreal dpr) {
    static QHash<QString, QPixmap> s_tiles;   // GUI 线程独占
    const QString key = QStringLiteral("%1|%2|%3|%4")
                            .arg(heightPx).arg(qRound(dpr * 100))
                            .arg(pal.brushLight.rgba()).arg(pal.brushDark.rgba());
    if (auto it = s_tiles.constFind(key); it != s_tiles.constEnd()) return *it;

    QImage img(kBrushTileWidth, heightPx, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        quint32 state = 0x4A616E75u;   // xorshift32
        const auto next = [&state] {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return state;
        };
        for (int y = 0; y < heightPx; ++y) {
            int x = -int(next() % 96);
            while (x < kBrushTileWidth) {
                const int len = 12 + int(next() % 150);
                const quint32 r = next();
                QColor c = (r & 0x100u) ? pal.brushLight : pal.brushDark;
                c.setAlphaF(c.alphaF() * double(r % 1000u) / 999.0);
                p.fillRect(x, y, len, 1, c);
                x += len;
            }
        }
    }
    QPixmap tile = QPixmap::fromImage(img);
    tile.setDevicePixelRatio(dpr);
    if (s_tiles.size() > 16) s_tiles.clear();   // 换屏 / 换主题累积有限,封顶防涨
    s_tiles.insert(key, tile);
    return tile;
}

// 失焦叠层:整栏最上层的半透明洗色,对鼠标透明(childAt 跳过它,标题栏
// 拖拽/按钮命中不受影响)。只在失焦时显示,常态零开销。
class InactiveOverlay final : public QWidget {
public:
    explicit InactiveOverlay(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("metalBarInactive"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        hide();
    }
    QColor color;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), color);
    }
};

// 投影 / 光晕条:栏外侧一条由交界向外淡出的渐变(缓出曲线,贴边最浓)。
class CastStrip final : public QWidget {
public:
    CastStrip(QWidget* parent, MetalEdge edge) : QWidget(parent), m_edge(edge) {
        setObjectName(QStringLiteral("metalBarCast"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        hide();
    }
    QColor color;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        // 标题栏在上 → 自上缘向下淡出;状态栏在下 → 自下缘向上淡出。
        const QPointF from = m_edge == MetalEdge::Bottom ? QPointF(0, 0) : QPointF(0, height());
        const QPointF to   = m_edge == MetalEdge::Bottom ? QPointF(0, height()) : QPointF(0, 0);
        QLinearGradient g(from, to);
        QColor mid = color;
        mid.setAlphaF(color.alphaF() * 0.38);
        QColor tail = color;
        tail.setAlphaF(color.alphaF() * 0.10);
        g.setColorAt(0.0, color);
        g.setColorAt(0.30, mid);
        g.setColorAt(0.70, tail);
        g.setColorAt(1.0, transparentOf(color));
        p.fillRect(rect(), g);
    }

private:
    MetalEdge m_edge;
};

}  // namespace

void paintMetalBar(QPainter& p, const QRectF& r,
                   const janus::uikit::MetalBarPalette& pal, MetalEdge edge) {
    if (r.isEmpty()) return;
    p.save();
    p.setClipRect(r, Qt::IntersectClip);

    // 1) 横向反光带(拉丝金属的各向异性亮带)。
    QLinearGradient bands(r.topLeft(), r.topRight());
    bands.setStops(pal.bands);
    p.fillRect(r, bands);

    // 2) 拉丝纹理:设备像素级细丝贴片平铺。
    const qreal dpr = p.device() ? p.device()->devicePixelRatioF() : 1.0;
    const int heightPx = qMax(1, qCeil(r.height() * dpr));
    p.drawTiledPixmap(r, brushTile(pal, heightPx, dpr));

    // 3) 竖向受光:顶部受光淡出到 45% 高,底部暗面自 60% 高加深。
    QLinearGradient sheen(r.topLeft(), QPointF(r.left(), r.top() + r.height() * 0.45));
    sheen.setColorAt(0.0, pal.sheen);
    sheen.setColorAt(1.0, transparentOf(pal.sheen));
    p.fillRect(QRectF(r.left(), r.top(), r.width(), r.height() * 0.45), sheen);
    QLinearGradient shade(QPointF(r.left(), r.top() + r.height() * 0.60), r.bottomLeft());
    shade.setColorAt(0.0, transparentOf(pal.shade));
    shade.setColorAt(1.0, pal.shade);
    p.fillRect(QRectF(r.left(), r.top() + r.height() * 0.60, r.width(), r.height() * 0.40), shade);

    // 4) 镜面高光:左上方一团扁椭圆的柔光(光源在左上,压在徽标与菜单上方)。
    {
        const qreal radius = r.height() * 1.15;
        const QPointF centre(r.left() + r.width() * 0.20, r.top() - r.height() * 0.35);
        QRadialGradient glint(QPointF(0, 0), radius);
        glint.setColorAt(0.0, pal.glint);
        glint.setColorAt(1.0, transparentOf(pal.glint));
        p.save();
        p.translate(centre);
        p.scale(qMax<qreal>(3.0, r.width() / (radius * 5.0)), 1.0);
        p.fillRect(QRectF(-radius, -radius, 2 * radius, 2 * radius), glint);
        p.restore();
    }

    // 5) 倒角与交界:受光一侧 1px 亮边,背光一侧 1px 暗边,交界一侧最外沿发丝线。
    const int left = qFloor(r.left());
    const int width = qCeil(r.width());
    const int top = qFloor(r.top());
    const int bottom = qCeil(r.bottom()) - 1;
    if (edge == MetalEdge::Bottom) {   // 标题栏:交界在底
        p.fillRect(QRect(left, top, width, 1), pal.bevelLight);
        p.fillRect(QRect(left, bottom - 1, width, 1), pal.bevelDark);
        p.fillRect(QRect(left, bottom, width, 1), pal.edge);
    } else {                           // 状态栏:交界在顶
        p.fillRect(QRect(left, top, width, 1), pal.edge);
        p.fillRect(QRect(left, top + 1, width, 1), pal.bevelLight);
        p.fillRect(QRect(left, bottom, width, 1), pal.bevelDark);
    }
    p.restore();
}

MetalBarDecor::MetalBarDecor(QWidget* bar, MetalEdge edge,
                             const janus::uikit::MetalBarPalette& palette)
    : QObject(bar), m_bar(bar), m_edge(edge), m_palette(palette) {
    if (!bar) return;
    auto* overlay = new InactiveOverlay(bar);
    overlay->color = m_palette.inactive;
    m_overlay = overlay;
    bar->installEventFilter(this);
    // 投影 / 光晕条挂在栏的父窗口里(无父的独立栏不投影)。
    if (QWidget* host = bar->parentWidget()) {
        auto* cast = new CastStrip(host, edge);
        cast->color = m_palette.cast;
        m_cast = cast;
        host->installEventFilter(this);
    }
    syncOverlay();
    syncCast();
}

void MetalBarDecor::setPalette(const janus::uikit::MetalBarPalette& palette) {
    m_palette = palette;
    m_cacheDirty = true;
    if (auto* overlay = static_cast<InactiveOverlay*>(m_overlay)) {
        overlay->color = m_palette.inactive;
        overlay->update();
    }
    if (auto* cast = static_cast<CastStrip*>(m_cast.data())) {
        cast->color = m_palette.cast;
        cast->update();
    }
    if (m_bar) m_bar->update();
}

bool MetalBarDecor::inactiveOverlayVisible() const {
    return m_overlay && !m_overlay->isHidden();
}

const QPixmap& MetalBarDecor::background() {
    const qreal dpr = m_bar->devicePixelRatioF();
    const QSize size = m_bar->size();
    // 直接比对建缓存时记下的逻辑尺寸与 DPR(125% / 150% 下由位图尺寸反推会有取整误差)。
    if (m_cacheDirty || m_cache.isNull() || m_cacheSize != size || m_cacheDpr != dpr) {
        QPixmap pm(size * dpr);
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            paintMetalBar(p, QRectF(QPointF(0, 0), QSizeF(size)), m_palette, m_edge);
        }
        m_cache = pm;
        m_cacheSize = size;
        m_cacheDpr = dpr;
        m_cacheDirty = false;
        ++m_cacheBuilds;
    }
    return m_cache;
}

void MetalBarDecor::syncOverlay() {
    if (!m_bar || !m_overlay) return;
    m_overlay->setGeometry(m_bar->rect());
    // 窗口尚未显示时 isActiveWindow 为 false,不能据此判失焦。
    const bool inactive = m_bar->window()->isVisible() && !m_bar->isActiveWindow();
    if (inactive) {
        m_overlay->raise();   // 角部件/段控件可能晚于本叠层加入,显示前置顶
        m_overlay->show();
    } else {
        m_overlay->hide();
    }
}

void MetalBarDecor::syncCast() {
    if (!m_bar || !m_cast) return;
    QWidget* host = m_cast->parentWidget();
    const bool barShown = m_bar->isVisibleTo(host) && m_bar->height() > 0;
    const QRect g = m_bar->geometry();
    const QRect strip = m_edge == MetalEdge::Bottom
        ? QRect(g.left(), g.bottom() + 1, g.width(), kCastDepthTitle)
        : QRect(g.left(), g.top() - kCastDepthStatus, g.width(), kCastDepthStatus);
    // 只投在界面框架上:探交界另一侧贴边那一行是什么控件(投影条对鼠标透明,
    // childAt 会跳过它)。工具栏 / 坞 / 另一条栏算框架;画布或空区不投。
    bool overChrome = false;
    if (barShown) {
        const QPoint probe(strip.center().x(),
                           m_edge == MetalEdge::Bottom ? strip.top() : strip.bottom());
        for (QWidget* w = host->childAt(probe); w && w != host; w = w->parentWidget()) {
            if (qobject_cast<QToolBar*>(w) || qobject_cast<QDockWidget*>(w)
                || qobject_cast<QStatusBar*>(w) || qobject_cast<QMenuBar*>(w)) {
                overChrome = true;
                break;
            }
        }
    }
    if (!overChrome) {
        m_cast->hide();
        return;
    }
    m_cast->setGeometry(strip);
    m_cast->raise();   // 工具栏 / 坞可能晚于投影条创建,置顶压在其上
    m_cast->show();
}

void MetalBarDecor::queueCastSync() {
    // 布局请求在宿主自身处理时才落几何:排到事件循环下一轮再判交界另一侧。
    if (m_castSyncQueued) return;
    m_castSyncQueued = true;
    QTimer::singleShot(0, this, [this] {
        m_castSyncQueued = false;
        syncCast();
    });
}

bool MetalBarDecor::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_bar) {
        switch (event->type()) {
        case QEvent::Paint: {
            // 先贴缓存底色,再交还控件绘制自身(菜单项/消息文字等)。
            QPainter p(m_bar);
            p.drawPixmap(0, 0, background());
            break;
        }
        case QEvent::DevicePixelRatioChange:
            m_cacheDirty = true;
            break;
        // 激活变化:Qt 只把 ActivationChange 发给顶层窗口,子控件(栏)收到的
        // 是 QWidget::event 下发的 WindowActivate / WindowDeactivate。
        case QEvent::WindowActivate:
        case QEvent::WindowDeactivate:
        case QEvent::ActivationChange:
        case QEvent::ChildAdded:
            syncOverlay();
            break;
        case QEvent::Resize:
        case QEvent::Move:
        case QEvent::Show:
        case QEvent::Hide:
            syncOverlay();
            queueCastSync();
            break;
        default:
            break;
        }
    } else if (m_cast && watched == m_cast->parentWidget()) {
        switch (event->type()) {
        case QEvent::ChildAdded:
            // 父窗口新增子控件(工具栏重建等)会压到投影条之上:重新置顶。
            if (!m_cast->isHidden()) m_cast->raise();
            break;
        case QEvent::LayoutRequest:   // 工具栏 / 坞显隐、模式切换重排
        case QEvent::Resize:
        case QEvent::Show:
            queueCastSync();
            break;
        default:
            break;
        }
    }
    return QObject::eventFilter(watched, event);
}

}  // namespace janus::ui
