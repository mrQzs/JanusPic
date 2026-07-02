#include "IconRepository.h"

#include <QColor>
#include <QHash>
#include <QPainter>
#include <QSvgRenderer>

namespace janus::ui {
namespace {

// id → 内嵌 SVG 内容(取自设计稿 icons.js,24×24 viewBox,描边由外层 stroke 着色)。
const QHash<QString, QString>& glyphs() {
    static const QHash<QString, QString> g = {
        {QStringLiteral("open"),
         QStringLiteral(R"(<path d="M3 7.5a2 2 0 0 1 2-2h4l2 2h6a2 2 0 0 1 2 2v1H3z"/><path d="M3 10.5h17.2a1.2 1.2 0 0 1 1.16 1.5l-1.4 5.2a2 2 0 0 1-1.93 1.48H5a2 2 0 0 1-2-2z"/>)")},
        {QStringLiteral("prev"),
         QStringLiteral(R"(<path d="M14.5 5.5 8 12l6.5 6.5"/>)")},
        {QStringLiteral("next"),
         QStringLiteral(R"(<path d="M9.5 5.5 16 12l-6.5 6.5"/>)")},
        {QStringLiteral("fit"),
         QStringLiteral(R"(<rect x="3.5" y="4.5" width="17" height="15" rx="2"/><path d="M8 8.5 5.5 8.5 5.5 11M16 8.5 18.5 8.5 18.5 11M8 15.5 5.5 15.5 5.5 13M16 15.5 18.5 15.5 18.5 13"/>)")},
        {QStringLiteral("actual"),
         QStringLiteral(R"(<rect x="3.5" y="4.5" width="17" height="15" rx="2"/><path d="M9.2 9.2v5.6M8 9.2h1.2M13 9.2v5.6M16.4 9.2 13.6 14.8M16.4 14.8 13.6 9.2"/>)")},
        {QStringLiteral("zoomIn"),
         QStringLiteral(R"(<circle cx="10.5" cy="10.5" r="6"/><path d="M20 20l-5.2-5.2M10.5 8v5M8 10.5h5"/>)")},
        {QStringLiteral("zoomOut"),
         QStringLiteral(R"(<circle cx="10.5" cy="10.5" r="6"/><path d="M20 20l-5.2-5.2M8 10.5h5"/>)")},
        {QStringLiteral("rotateCw"),
         QStringLiteral(R"(<path d="M19 8.5A8 8 0 1 0 20 13"/><path d="M19.5 4v4.6h-4.6"/>)")},
        {QStringLiteral("rotateCcw"),
         QStringLiteral(R"(<path d="M5 8.5A8 8 0 1 1 4 13"/><path d="M4.5 4v4.6h4.6"/>)")},
        {QStringLiteral("search"),
         QStringLiteral(R"(<circle cx="10.5" cy="10.5" r="6"/><path d="M20 20l-5.2-5.2"/>)")},
        {QStringLiteral("fullscreen"),
         QStringLiteral(R"(<path d="M4 9V5.5a1.5 1.5 0 0 1 1.5-1.5H9M15 4h3.5A1.5 1.5 0 0 1 20 5.5V9M20 15v3.5a1.5 1.5 0 0 1-1.5 1.5H15M9 20H5.5A1.5 1.5 0 0 1 4 18.5V15"/>)")},
        // 全屏悬浮控制条(fs-bar)补充图标。
        {QStringLiteral("fullscreenExit"),
         QStringLiteral(R"(<path d="M8.5 4v3A1.5 1.5 0 0 1 7 8.5H4M16 8.5h-3A1.5 1.5 0 0 1 11.5 7V4M11.5 20v-3a1.5 1.5 0 0 1 1.5-1.5h3M4 15.5h3A1.5 1.5 0 0 1 8.5 17v3"/>)")},
        {QStringLiteral("info"),
         QStringLiteral(R"(<circle cx="12" cy="12" r="8.2"/><path d="M12 11v5.2"/><circle cx="12" cy="7.9" r="0.4"/>)")},
        {QStringLiteral("theme"),
         QStringLiteral(R"(<path d="M19.5 14.3A7.8 7.8 0 0 1 9.7 4.5a7.8 7.8 0 1 0 9.8 9.8z"/>)")},
        // 自绘窗口控制图标。
        {QStringLiteral("winMin"),
         QStringLiteral(R"(<path d="M5 12h14"/>)")},
        {QStringLiteral("winMax"),
         QStringLiteral(R"(<rect x="5.5" y="5.5" width="13" height="13" rx="1"/>)")},
        {QStringLiteral("winRestore"),
         QStringLiteral(R"(<rect x="8" y="8" width="10.5" height="10.5" rx="1"/><path d="M5.5 14.5V6.5a1 1 0 0 1 1-1h8"/>)")},
        {QStringLiteral("winClose"),
         QStringLiteral(R"(<path d="M6 6l12 12M18 6 6 18"/>)")},
    };
    return g;
}

}  // namespace

namespace IconRepository {

bool has(const QString& id) { return glyphs().contains(id); }

QPixmap pixmap(const QString& id, const QColor& color, int logicalPx) {
    if (logicalPx <= 0 || !glyphs().contains(id)) return QPixmap();
    const QString svg =
        QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' "
                       "fill='none' stroke='%1' stroke-width='2' "
                       "stroke-linecap='round' stroke-linejoin='round'>%2</svg>")
            .arg(color.name(QColor::HexRgb), glyphs().value(id));
    QSvgRenderer renderer(svg.toUtf8());
    if (!renderer.isValid()) return QPixmap();

    const int scale = 2;   // 2× 超采样,HiDPI 清晰
    QPixmap pm(logicalPx * scale, logicalPx * scale);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    renderer.render(&p);
    p.end();
    pm.setDevicePixelRatio(scale);
    return pm;
}

QIcon icon(const QString& id, const QColor& color, int logicalPx) {
    const QPixmap pm = pixmap(id, color, logicalPx);
    return pm.isNull() ? QIcon() : QIcon(pm);
}

}  // namespace IconRepository
}  // namespace janus::ui
