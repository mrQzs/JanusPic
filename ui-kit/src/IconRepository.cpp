#include "janus/uikit/IconRepository.h"

#include <QColor>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QScreen>
#include <QSvgRenderer>
#include <QThread>

#include <algorithm>
#include <cmath>

namespace janus::uikit {
namespace {

// id → 内嵌 SVG 内容:C4 全量搬运设计稿 icons.js 82 枚(24×24 viewBox,
// kebab 设计名,描边由外层 stroke 着色;favorite-on 自带 fill 实心),
// 另含 1 枚自造 win-restore(设计无「还原」态,与 win-max 同风格补齐)。
// 搬运脚本:设计稿 <symbol id="i-xxx"> 正文原样抄录,禁止手改路径数据。
const QHash<QString, QString>& glyphs() {
    static const QHash<QString, QString> g = {
        {QStringLiteral("open"),
         QStringLiteral(R"(<path d="M3 7.5a2 2 0 0 1 2-2h4l2 2h6a2 2 0 0 1 2 2v1H3z"/><path d="M3 10.5h17.2a1.2 1.2 0 0 1 1.16 1.5l-1.4 5.2a2 2 0 0 1-1.93 1.48H5a2 2 0 0 1-2-2z"/>)")},
        {QStringLiteral("folder"),
         QStringLiteral(R"(<path d="M3 7.5a2 2 0 0 1 2-2h4l2 2h6a2 2 0 0 1 2 2V17a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/>)")},
        {QStringLiteral("refresh"),     // F35 片3:设计稿 鼠标手势 i-refresh 原样
         QStringLiteral(R"(<path d="M20 11A8 8 0 0 0 5.5 6.5L4 8M4 4v4h4M4 13a8 8 0 0 0 14.5 4.5L20 16M20 20v-4h-4"/>)")},
        {QStringLiteral("clipboard"),   // F14 片2:设计稿 托盘常驻 i-clipboard 原样
         QStringLiteral(R"(<rect x="6" y="4.5" width="12" height="16" rx="2"/><path d="M9 4.5a1.5 1.5 0 0 1 1.5-1.5h3A1.5 1.5 0 0 1 15 4.5V6H9z"/>)")},
        {QStringLiteral("camera"),
         QStringLiteral(R"(<path d="M4.5 7.5h3l1.4-2h6.2l1.4 2h3A1.5 1.5 0 0 1 21 9v8.5a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 17.5V9a1.5 1.5 0 0 1 1.5-1.5z"/><circle cx="12" cy="13" r="3.5"/>)")},
        {QStringLiteral("power"),       // F14 片2:设计稿 托盘常驻 i-power 原样
         QStringLiteral(R"(<path d="M12 4v8"/><path d="M7.5 7A7 7 0 1 0 16.5 7"/>)")},
        {QStringLiteral("archive"),   // F21 浏览器片2:设计稿 i-archive 原样
         QStringLiteral(R"(<rect x="4" y="4.5" width="16" height="15" rx="2"/><path d="M4 9.5h16"/><path d="M12 9.5v2.4"/><rect x="10.4" y="11.9" width="3.2" height="3.6" rx="0.6"/>)")},
        {QStringLiteral("fit"),
         QStringLiteral(R"(<rect x="3.5" y="4.5" width="17" height="15" rx="2"/><path d="M8 8.5 5.5 8.5 5.5 11M16 8.5 18.5 8.5 18.5 11M8 15.5 5.5 15.5 5.5 13M16 15.5 18.5 15.5 18.5 13"/>)")},
        {QStringLiteral("actual"),
         QStringLiteral(R"(<rect x="3.5" y="4.5" width="17" height="15" rx="2"/><path d="M9.2 9.2v5.6M8 9.2h1.2M13 9.2v5.6M16.4 9.2 13.6 14.8M16.4 14.8 13.6 9.2"/>)")},
        {QStringLiteral("zoom-in"),
         QStringLiteral(R"(<circle cx="10.5" cy="10.5" r="6"/><path d="M20 20l-5.2-5.2M10.5 8v5M8 10.5h5"/>)")},
        {QStringLiteral("zoom-out"),
         QStringLiteral(R"(<circle cx="10.5" cy="10.5" r="6"/><path d="M20 20l-5.2-5.2M8 10.5h5"/>)")},
        {QStringLiteral("rotate-cw"),
         QStringLiteral(R"(<path d="M19 8.5A8 8 0 1 0 20 13"/><path d="M19.5 4v4.6h-4.6"/>)")},
        {QStringLiteral("rotate-ccw"),
         QStringLiteral(R"(<path d="M5 8.5A8 8 0 1 1 4 13"/><path d="M4.5 4v4.6h4.6"/>)")},
        {QStringLiteral("flip-h"),
         QStringLiteral(R"(<path d="M12 3.5v17"/><path d="M9 7 4.5 12 9 17z"/><path d="M15 7l4.5 5L15 17z"/>)")},
        {QStringLiteral("flip-v"),
         QStringLiteral(R"(<path d="M3.5 12h17"/><path d="M7 9 12 4.5 17 9z"/><path d="M7 15l5 4.5 5-4.5z"/>)")},
        {QStringLiteral("prev"),
         QStringLiteral(R"(<path d="M14.5 5.5 8 12l6.5 6.5"/>)")},
        {QStringLiteral("next"),
         QStringLiteral(R"(<path d="M9.5 5.5 16 12l-6.5 6.5"/>)")},
        {QStringLiteral("first"),
         QStringLiteral(R"(<path d="M16 5.5 9.5 12 16 18.5M7 5.5v13"/>)")},
        // F18 HUD 片3:playbar 逐帧步进(设计 动图播放.dc sprite 同源)。
        {QStringLiteral("step-back"),
         QStringLiteral(R"(<path d="M13.5 6 8 12l5.5 6M18 6v12"/>)")},
        {QStringLiteral("step-fwd"),
         QStringLiteral(R"(<path d="M10.5 6 16 12l-5.5 6M6 6v12"/>)")},
        {QStringLiteral("last"),
         QStringLiteral(R"(<path d="M8 5.5 14.5 12 8 18.5M17 5.5v13"/>)")},
        {QStringLiteral("fullscreen"),
         QStringLiteral(R"(<path d="M4 9V5.5a1.5 1.5 0 0 1 1.5-1.5H9M15 4h3.5A1.5 1.5 0 0 1 20 5.5V9M20 15v3.5a1.5 1.5 0 0 1-1.5 1.5H15M9 20H5.5A1.5 1.5 0 0 1 4 18.5V15"/>)")},
        {QStringLiteral("fullscreen-exit"),
         QStringLiteral(R"(<path d="M8.5 4v3A1.5 1.5 0 0 1 7 8.5H4M16 8.5h-3A1.5 1.5 0 0 1 11.5 7V4M11.5 20v-3a1.5 1.5 0 0 1 1.5-1.5h3M4 15.5h3A1.5 1.5 0 0 1 8.5 17v3"/>)")},
        {QStringLiteral("info"),
         QStringLiteral(R"(<circle cx="12" cy="12" r="8.2"/><path d="M12 11v5.2"/><circle cx="12" cy="7.9" r="0.4"/>)")},
        {QStringLiteral("pick"),
         QStringLiteral(R"(<path d="M19.5 4.5a2.1 2.1 0 0 0-3 0l-1.6 1.6-1-1-1.4 1.4 1 1L5.5 15a2 2 0 0 0-.5.9l-.9 3.3 3.3-.9a2 2 0 0 0 .9-.5l7.5-7.5 1 1 1.4-1.4-1-1 1.3-1.3a2.1 2.1 0 0 0 0-3z"/>)")},
        {QStringLiteral("aerial"),
         QStringLiteral(R"(<rect x="3.5" y="5.5" width="17" height="13" rx="1.5"/><rect x="6.5" y="8" width="7" height="5.5" rx="1"/>)")},
        {QStringLiteral("magnifier"),
         QStringLiteral(R"(<circle cx="10.5" cy="10.5" r="6"/><path d="M20 20l-5.2-5.2"/>)")},
        {QStringLiteral("search"),
         QStringLiteral(R"(<circle cx="10.5" cy="10.5" r="6"/><path d="M20 20l-5.2-5.2"/>)")},
        {QStringLiteral("thumbnails"),
         QStringLiteral(R"(<rect x="3.5" y="14" width="5" height="5" rx="1"/><rect x="9.5" y="14" width="5" height="5" rx="1"/><rect x="15.5" y="14" width="5" height="5" rx="1"/><path d="M4 9.5h16"/><path d="M6 6h12"/>)")},
        {QStringLiteral("settings"),
         QStringLiteral(R"(<circle cx="12" cy="12" r="2.8"/><path d="M12 3v2.4M12 18.6V21M4.2 7.5l2 1.2M17.8 15.3l2 1.2M19.8 7.5l-2 1.2M6.2 15.3l-2 1.2"/>)")},
        {QStringLiteral("plugins"),
         QStringLiteral(R"(<path d="M9 4.5h2.2a1.3 1.3 0 0 1 1.3 1.6 1.4 1.4 0 0 0 2.7 0 1.3 1.3 0 0 1 1.3-1.6H18.5a1 1 0 0 1 1 1V9a1.3 1.3 0 0 0 1.6 1.3 1.4 1.4 0 0 1 0 2.7A1.3 1.3 0 0 0 19.5 15v3.5a1 1 0 0 1-1 1H15a1.3 1.3 0 0 0-1.3 1.6 1.4 1.4 0 0 1-2.7 0A1.3 1.3 0 0 0 9.7 19.5H5.5a1 1 0 0 1-1-1V15"/>)")},
        {QStringLiteral("favorite"),
         QStringLiteral(R"(<path d="M12 4.5l2.3 4.7 5.2.76-3.75 3.66.9 5.18L12 16.3l-4.65 2.5.9-5.18L4.5 9.96l5.2-.76z"/>)")},
        {QStringLiteral("favorite-on"),
         QStringLiteral(R"(<path d="M12 4.5l2.3 4.7 5.2.76-3.75 3.66.9 5.18L12 16.3l-4.65 2.5.9-5.18L4.5 9.96l5.2-.76z" fill="currentColor" stroke="none"/>)")},
        {QStringLiteral("sort"),
         QStringLiteral(R"(<path d="M5 7h11M5 12h7M5 17h4M17 8.5v9M17 17.5l2.4-2.4M17 17.5l-2.4-2.4"/>)")},
        // B3-09 缩略条「降序」:向下箭头 + 由长到短三横。
        {QStringLiteral("sort-desc"),
         QStringLiteral(R"(<path d="M8 4v16M4 16l4 4 4-4M14 6h6M14 11h4M14 16h2"/>)")},
        {QStringLiteral("crop"),
         QStringLiteral(R"(<path d="M7 2.5v14.5a1 1 0 0 0 1 1h14.5M2.5 7H17a1 1 0 0 1 1 1v13.5"/>)")},
        {QStringLiteral("adjust"),
         QStringLiteral(R"(<path d="M5 8h7M16 8h3M5 16h3M12 16h7"/><circle cx="14" cy="8" r="2"/><circle cx="10" cy="16" r="2"/>)")},
        {QStringLiteral("filter"),
         QStringLiteral(R"(<circle cx="9.2" cy="10" r="4.4"/><circle cx="14.8" cy="10" r="4.4"/><circle cx="12" cy="14.2" r="4.4"/>)")},
        {QStringLiteral("watermark"),
         QStringLiteral(R"(<rect x="3.5" y="5.5" width="17" height="13" rx="2"/><path d="M7.5 15.5l1.7-6 1.8 4 1.8-4 1.7 6"/>)")},
        {QStringLiteral("border"),
         QStringLiteral(R"(<rect x="3.5" y="3.5" width="17" height="17" rx="1.5"/><rect x="7.5" y="7.5" width="9" height="9" rx="1"/>)")},
        {QStringLiteral("mosaic"),
         QStringLiteral(R"(<rect x="4" y="4" width="6.5" height="6.5" rx="0.8"/><rect x="13.5" y="4" width="6.5" height="6.5" rx="0.8"/><rect x="4" y="13.5" width="6.5" height="6.5" rx="0.8"/><rect x="13.5" y="13.5" width="6.5" height="6.5" rx="0.8"/>)")},
        {QStringLiteral("annotate"),
         QStringLiteral(R"(<path d="M16.5 4.5l3 3-10 10-3.8.8.8-3.8z"/><path d="M14.5 6.5l3 3"/>)")},
        {QStringLiteral("enhance"),
         QStringLiteral(R"(<circle cx="12" cy="12" r="8"/><path d="M12 4a8 8 0 0 1 0 16z" fill="currentColor" stroke="none"/>)")},
        {QStringLiteral("redeye"),
         QStringLiteral(R"(<path d="M3 12s3.5-6 9-6 9 6 9 6-3.5 6-9 6-9-6-9-6z"/><circle cx="12" cy="12" r="2.6"/>)")},
        {QStringLiteral("histogram"),
         QStringLiteral(R"(<path d="M4 19v-5M8 19v-9M12 19V6M16 19v-7M20 19v-4"/>)")},
        {QStringLiteral("sun"),
         QStringLiteral(R"(<circle cx="12" cy="12" r="4"/><path d="M12 2.5v2.4M12 19.1v2.4M4.6 4.6l1.7 1.7M17.7 17.7l1.7 1.7M2.5 12h2.4M19.1 12h2.4M4.6 19.4l1.7-1.7M17.7 6.3l1.7-1.7"/>)")},
        {QStringLiteral("moon"),
         QStringLiteral(R"(<path d="M19.5 14.3A7.8 7.8 0 0 1 9.7 4.5a7.8 7.8 0 1 0 9.8 9.8z"/>)")},
        {QStringLiteral("menu"),
         QStringLiteral(R"(<path d="M4 7h16M4 12h16M4 17h16"/>)")},
        {QStringLiteral("chevron-down"),
         QStringLiteral(R"(<path d="M6 9.5l6 6 6-6"/>)")},
        {QStringLiteral("chevron-up"),    // B2-05 查找栏「上一个」
         QStringLiteral(R"(<path d="M6 14.5l6-6 6 6"/>)")},
        {QStringLiteral("close"),
         QStringLiteral(R"(<path d="M6 6l12 12M18 6 6 18"/>)")},
        {QStringLiteral("win-min"),
         QStringLiteral(R"(<path d="M5 12h14"/>)")},
        {QStringLiteral("win-max"),
         QStringLiteral(R"(<rect x="5.5" y="5.5" width="13" height="13" rx="1"/>)")},
        {QStringLiteral("win-close"),
         QStringLiteral(R"(<path d="M6 6l12 12M18 6 6 18"/>)")},
        {QStringLiteral("check"),
         QStringLiteral(R"(<path d="M5 12.5l4.5 4.5L19 7"/>)")},
        {QStringLiteral("grid"),
         QStringLiteral(R"(<rect x="4" y="4" width="7" height="7" rx="1"/><rect x="13" y="4" width="7" height="7" rx="1"/><rect x="4" y="13" width="7" height="7" rx="1"/><rect x="13" y="13" width="7" height="7" rx="1"/>)")},
        {QStringLiteral("resize"),
         QStringLiteral(R"(<rect x="3.5" y="3.5" width="17" height="17" rx="2"/><path d="M14 8h2v2M16 8l-3 3M10 16H8v-2M8 16l3-3"/>)")},
        {QStringLiteral("image"),
         QStringLiteral(R"(<rect x="3.5" y="4.5" width="17" height="15" rx="2"/><circle cx="8.6" cy="9.4" r="1.6"/><path d="M4 16.5l4.5-4 3 2.4 3-2.6 5 4.4"/>)")},
        {QStringLiteral("image-off"),
         QStringLiteral(R"(<rect x="3.5" y="4.5" width="17" height="15" rx="2"/><circle cx="8.6" cy="9.4" r="1.4"/><path d="M4.5 16l4-3.6 2.4 1.9"/><path d="M14.5 13l1.5-1.3 3.5 3.1"/><path d="M5 5l14 14"/>)")},
        {QStringLiteral("alert"),
         QStringLiteral(R"(<path d="M12 4.2 21 19.6H3z"/><path d="M12 10v4.4"/><circle cx="12" cy="17.2" r="0.4"/>)")},
        {QStringLiteral("inbox"),
         QStringLiteral(R"(<path d="M4 13.5h4l1.5 2.5h5l1.5-2.5h4"/><path d="M4 13.5 6 6.4A1.5 1.5 0 0 1 7.45 5.3h9.1A1.5 1.5 0 0 1 18 6.4l2 7.1V18a1.5 1.5 0 0 1-1.5 1.5h-13A1.5 1.5 0 0 1 4 18z"/>)")},
        {QStringLiteral("clock"),
         QStringLiteral(R"(<circle cx="12" cy="12" r="8.2"/><path d="M12 7.4v5l3.2 1.9"/>)")},
        {QStringLiteral("download"),
         QStringLiteral(R"(<path d="M12 4v10M8 10.5l4 4 4-4"/><path d="M5 19h14"/>)")},
        {QStringLiteral("upload"),
         QStringLiteral(R"(<path d="M12 16V6M8 9.5l4-4 4 4"/><path d="M5 19h14"/>)")},
        {QStringLiteral("lock"),
         QStringLiteral(R"(<rect x="5" y="10.5" width="14" height="9.5" rx="2"/><path d="M8 10.5V8a4 4 0 0 1 8 0v2.5"/>)")},
        {QStringLiteral("unlock"),
         QStringLiteral(R"(<rect x="5" y="10.5" width="14" height="9.5" rx="2"/><path d="M8 10.5V8a4 4 0 0 1 7.5-2"/>)")},
        {QStringLiteral("link"),
         QStringLiteral(R"(<path d="M10 14a3.5 3.5 0 0 0 5 0l2.5-2.5a3.5 3.5 0 0 0-5-5L11 8"/><path d="M14 10a3.5 3.5 0 0 0-5 0l-2.5 2.5a3.5 3.5 0 0 0 5 5L13 16"/>)")},
        {QStringLiteral("tile"),
         QStringLiteral(R"(<rect x="4" y="4" width="6.5" height="6.5" rx="1"/><rect x="13.5" y="4" width="6.5" height="6.5" rx="1"/><rect x="4" y="13.5" width="6.5" height="6.5" rx="1"/><rect x="13.5" y="13.5" width="6.5" height="6.5" rx="1"/>)")},
        {QStringLiteral("type"),
         QStringLiteral(R"(<path d="M5 6.5h14M12 6.5V19M9 19h6"/>)")},
        {QStringLiteral("play"),
         QStringLiteral(R"(<path d="M7.5 5.2 18.5 12 7.5 18.8z" fill="currentColor" stroke="currentColor" stroke-width="1.5"/>)")},
        {QStringLiteral("pause"),
         QStringLiteral(R"(<path d="M9 5.5v13M15 5.5v13"/>)")},
        {QStringLiteral("shuffle"),
         QStringLiteral(R"(<path d="M3.5 7.5h3.6c1.4 0 2.4.7 3.3 1.9M3.5 16.5h3.6c1.7 0 2.7-1 3.7-2.4l2.8-4c1-1.4 2-2.6 3.7-2.6h3.2M17 4.6l3.5 2.9L17 10.4M17 13.6l3.5 2.9L17 19.4"/>)")},
        {QStringLiteral("plus"),
         QStringLiteral(R"(<path d="M12 5v14M5 12h14"/>)")},
        {QStringLiteral("trash"),
         QStringLiteral(R"(<path d="M4.5 7h15M9 7V5.4A1.4 1.4 0 0 1 10.4 4h3.2A1.4 1.4 0 0 1 15 5.4V7M6.5 7l.9 11.2A1.6 1.6 0 0 0 9 19.7h6a1.6 1.6 0 0 0 1.6-1.5L17.5 7M10 11v5M14 11v5"/>)")},
        {QStringLiteral("grip"),
         QStringLiteral(R"(<circle cx="9" cy="6" r="1.1" fill="currentColor" stroke="none"/><circle cx="15" cy="6" r="1.1" fill="currentColor" stroke="none"/><circle cx="9" cy="12" r="1.1" fill="currentColor" stroke="none"/><circle cx="15" cy="12" r="1.1" fill="currentColor" stroke="none"/><circle cx="9" cy="18" r="1.1" fill="currentColor" stroke="none"/><circle cx="15" cy="18" r="1.1" fill="currentColor" stroke="none"/>)")},
        {QStringLiteral("folder-out"),
         QStringLiteral(R"(<path d="M3 7.5a2 2 0 0 1 2-2h4l2 2h6a2 2 0 0 1 2 2V17a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/><path d="M12 15.5V9.5M9.5 12 12 9.5l2.5 2.5"/>)")},
        {QStringLiteral("cursor"),
         QStringLiteral(R"(<path d="M6 4l13 5.4-5.4 1.9-1.9 5.4z"/><path d="M12.6 12.6 17 17"/>)")},
        {QStringLiteral("arrow-ur"),
         QStringLiteral(R"(<path d="M6 18 18 6"/><path d="M9 6h9v9"/>)")},
        {QStringLiteral("line"),
         QStringLiteral(R"(<path d="M5 19 19 5"/>)")},
        {QStringLiteral("square"),
         QStringLiteral(R"(<rect x="4.5" y="4.5" width="15" height="15" rx="1.5"/>)")},
        {QStringLiteral("circle"),
         QStringLiteral(R"(<circle cx="12" cy="12" r="7.6"/>)")},
        {QStringLiteral("callout"),
         QStringLiteral(R"(<path d="M4.5 5.5h15a1 1 0 0 1 1 1v8a1 1 0 0 1-1 1H10l-4 3v-3H4.5a1 1 0 0 1-1-1v-8a1 1 0 0 1 1-1z"/>)")},
        {QStringLiteral("highlight"),
         QStringLiteral(R"(<path d="M4 20h6"/><path d="M8.5 16.5 16 9l-3-3-7.5 7.5-.5 3.5z"/><path d="M13.5 5.5 18 10"/>)")},
        {QStringLiteral("number"),
         QStringLiteral(R"(<circle cx="12" cy="12" r="8.4"/><path d="M10.6 9.6 12.4 8.5V16"/>)")},
        {QStringLiteral("eye-off"),
         QStringLiteral(R"(<path d="M4 4l16 16"/><path d="M9.9 5.3A8.6 8.6 0 0 1 12 5c5.5 0 9 6.6 9 6.6a14.5 14.5 0 0 1-2.7 3.2M6.3 7.7A14.5 14.5 0 0 0 3 11.6s3.5 6.6 9 6.6a8.6 8.6 0 0 0 3.3-.65"/>)")},
        {QStringLiteral("print"),
         QStringLiteral(R"(<path d="M6.5 9V4.5h11V9"/><path d="M6.5 17.5H5a1.5 1.5 0 0 1-1.5-1.5v-4.5a2 2 0 0 1 2-2h13a2 2 0 0 1 2 2V16a1.5 1.5 0 0 1-1.5 1.5h-1.5"/><rect x="6.5" y="14" width="11" height="5.5" rx="1"/><path d="M16.5 11.5h.01"/>)")},
        {QStringLiteral("page"),
         QStringLiteral(R"(<path d="M6 3.5h7l5 5V20a.5.5 0 0 1-.5.5h-11A.5.5 0 0 1 6 20V4a.5.5 0 0 1 .5-.5z"/><path d="M13 3.5V8.5h5"/>)")},
        {QStringLiteral("layout-grid"),
         QStringLiteral(R"(<rect x="4" y="4" width="16" height="16" rx="1.5"/><path d="M12 4v16M4 12h16"/>)")},
        {QStringLiteral("droplet"),
         QStringLiteral(R"(<path d="M12 4s6 6.3 6 10.3a6 6 0 0 1-12 0C6 10.3 12 4 12 4z"/>)")},
        {QStringLiteral("margins"),
         QStringLiteral(R"(<rect x="3.5" y="3.5" width="17" height="17" rx="1.5"/><rect x="7.5" y="7.5" width="9" height="9" rx="1" stroke-dasharray="2.4 2.4"/>)")},
        {QStringLiteral("stack"),
         QStringLiteral(R"(<path d="M12 3.5 21 8l-9 4.5L3 8z"/><path d="M3 12l9 4.5L21 12M3 16l9 4.5L21 16"/>)")},
        // —— 自造补充(设计稿没有的窗控「还原」态与独立窗口圆角阴影态)——
        {QStringLiteral("win-restore"),
         QStringLiteral(R"(<rect x="8" y="8" width="10.5" height="10.5" rx="1"/><path d="M5.5 14.5V6.5a1 1 0 0 1 1-1h8"/>)")},
        {QStringLiteral("window-shadow"),
         QStringLiteral(R"(<rect x="3.5" y="4" width="14.5" height="13" rx="2.5"/><path d="M3.5 8h14.5"/><path d="M7.5 20h10.5a2.5 2.5 0 0 0 2.5-2.5v-8.5"/>)")},
        // —— F11 打开网络图片.dc 内嵌 sprite(共享 sprite.svg 无此枚)——
        {QStringLiteral("globe"),
         QStringLiteral(R"(<circle cx="12" cy="12" r="8.2"/><path d="M3.8 12h16.4M12 3.8c2.4 2.2 3.6 5.1 3.6 8.2S14.4 20 12 20.2M12 3.8c-2.4 2.2-3.6 5.1-3.6 8.2S9.6 20 12 20.2"/>)")},
        {QStringLiteral("check-circle"),
         QStringLiteral(R"(<circle cx="12" cy="12" r="8.2"/><path d="M8.4 12.2l2.4 2.4 4.8-4.8"/>)")},
        {QStringLiteral("x-circle"),
         QStringLiteral(R"(<circle cx="12" cy="12" r="8.2"/><path d="M9.2 9.2l5.6 5.6M14.8 9.2l-5.6 5.6"/>)")},
        {QStringLiteral("file-off"),
         QStringLiteral(R"(<path d="M7 3.5h7l4 4v13h-11z"/><path d="M14 3.5V8h4M8.5 14.5l7 0"/>)")},
        {QStringLiteral("rotate-cw"),
         QStringLiteral(R"(<path d="M19 8.5A8 8 0 1 0 20 13"/><path d="M19.5 4v4.6h-4.6"/>)")},
        // —— B2 使用模式:六种模式与模式工具(设计稿 Main.dc icons() / modes() 原样)——
        {QStringLiteral("eye"),
         QStringLiteral(R"(<path d="M2 12s3.5-6 10-6 10 6 10 6-3.5 6-10 6S2 12 2 12zM12 9a3 3 0 1 0 0 6 3 3 0 1 0 0-6z"/>)")},
        {QStringLiteral("mode-office"),
         QStringLiteral(R"(<path d="M4 8V4h4M16 4h4v4M20 16v4h-4M8 20H4v-4M9 10h6M9 14h4"/>)")},
        {QStringLiteral("mode-organize"),
         QStringLiteral(R"(<path d="M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 17l2 2 4-4"/>)")},
        {QStringLiteral("mode-create"),
         QStringLiteral(R"(<path d="M4 7h10M18 7h2M4 17h4M12 17h8M16 5v4M10 15v4"/>)")},
        {QStringLiteral("book"),
         QStringLiteral(R"(<path d="M12 6C10 4.5 7 4 4 4.5v14c3-.5 6 0 8 1.5 2-1.5 5-2 8-1.5v-14C17 4 14 4.5 12 6zM12 6v14"/>)")},
        {QStringLiteral("batch"),
         QStringLiteral(R"(<path d="M12 3l9 5-9 5-9-5zM3 13l9 5 9-5"/>)")},
        {QStringLiteral("screenshot"),
         QStringLiteral(R"(<path d="M4 8V4h4M16 4h4v4M20 16v4h-4M8 20H4v-4M12 9v6M9 12h6"/>)")},
        {QStringLiteral("paste"),
         QStringLiteral(R"(<path d="M9 3.5h6v3H9zM9 5H6.5A1.5 1.5 0 0 0 5 6.5v13A1.5 1.5 0 0 0 6.5 21h11a1.5 1.5 0 0 0 1.5-1.5v-13A1.5 1.5 0 0 0 17.5 5H15"/>)")},
        {QStringLiteral("ocr"),
         QStringLiteral(R"(<path d="M4 8V5a1 1 0 0 1 1-1h3M16 4h3a1 1 0 0 1 1 1v3M20 16v3a1 1 0 0 1-1 1h-3M8 20H5a1 1 0 0 1-1-1v-3M8 9h8M12 9v7"/>)")},
        {QStringLiteral("export"),
         QStringLiteral(R"(<path d="M12 15V3M7 8l5-5 5 5M5 13v6.5A1.5 1.5 0 0 0 6.5 21h11a1.5 1.5 0 0 0 1.5-1.5V13"/>)")},
        {QStringLiteral("browse"),
         QStringLiteral(R"(<path d="M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h6v6h-6z"/>)")},
        {QStringLiteral("compare"),
         QStringLiteral(R"(<path d="M4 5h16v14H4zM12 3v18"/>)")},
        {QStringLiteral("collection"),
         QStringLiteral(R"(<path d="M4 7h16v13H4zM7 4h10M12 10.5l1.2 2.4 2.6.4-1.9 1.8.5 2.6-2.4-1.3-2.4 1.3.5-2.6-1.9-1.8 2.6-.4z"/>)")},
        {QStringLiteral("ai"),
         QStringLiteral(R"(<path d="M11 3l1.8 5.2L18 10l-5.2 1.8L11 17l-1.8-5.2L4 10l5.2-1.8zM18.5 15l.8 2.2 2.2.8-2.2.8-.8 2.2-.8-2.2-2.2-.8 2.2-.8z"/>)")},
        {QStringLiteral("save"),
         QStringLiteral(R"(<path d="M5 4h11l3 3v12.5a.5.5 0 0 1-.5.5h-13a.5.5 0 0 1-.5-.5V4.5A.5.5 0 0 1 5 4zM8 4v5h7V4M8 20v-6h8v6"/>)")},
        {QStringLiteral("book-spread"),
         QStringLiteral(R"(<path d="M3 5h8v14H3zM13 5h8v14h-8z"/>)")},
        {QStringLiteral("convert"),
         QStringLiteral(R"(<path d="M4 8h13l-3-3M20 16H7l3 3"/>)")},
        {QStringLiteral("pdf"),
         QStringLiteral(R"(<path d="M6 3h8l4 4v14H6zM14 3v4h4M9 13h6M9 17h4"/>)")},
        {QStringLiteral("collage"),
         QStringLiteral(R"(<path d="M4 4h16v16H4zM12 4v16M4 12h8"/>)")},
        {QStringLiteral("undo"),
         QStringLiteral(R"(<path d="M9 14L4 9l5-5M4 9h10.5a5.5 5.5 0 0 1 0 11H11"/>)")},
        {QStringLiteral("redo"),
         QStringLiteral(R"(<path d="M15 14l5-5-5-5M20 9H9.5a5.5 5.5 0 0 0 0 11H13"/>)")},
        {QStringLiteral("reading-dir"),
         QStringLiteral(R"(<path d="M4 12h16M14 6l6 6-6 6"/>)")},
        {QStringLiteral("cover"),
         QStringLiteral(R"(<path d="M6 3h12v18H6zM9 7h6"/>)")},
        {QStringLiteral("copy"),
         QStringLiteral(R"(<path d="M8 8h12v12H8zM4 16V4h12"/>)")},
        // B2-06 自定义工具栏的操作列与工具组行(设计稿原样路径)。
        {QStringLiteral("arrow-up"),
         QStringLiteral(R"(<path d="M12 19V5M6 11l6-6 6 6"/>)")},
        {QStringLiteral("arrow-down"),
         QStringLiteral(R"(<path d="M12 5v14M6 13l6 6 6-6"/>)")},
        {QStringLiteral("merge"),
         QStringLiteral(R"(<path d="M4 12h10M10 6l6 6-6 6M20 4v16"/>)")},
        {QStringLiteral("split"),
         QStringLiteral(R"(<path d="M4 12h16M8 8l-4 4 4 4M16 8l4 4-4 4"/>)")},
        {QStringLiteral("tool-group"),
         QStringLiteral(R"(<path d="M3 7h8v10H3zM13 7h8v10h-8z"/>)")},
        {QStringLiteral("palette"),     // B2-06 调色板提取:设计稿 I.palette
         QStringLiteral(R"(<path d="M12 3a9 9 0 0 0 0 18c1 0 1.5-.8 1.5-1.6 0-1.2-1-1.4-1-2.4 0-.9.7-1.5 1.6-1.5H17a4 4 0 0 0 4-4c0-4.7-4-8.5-9-8.5zM7.5 11.5v.01M10 7.5v.01M15 7.5v.01"/>)")},
        {QStringLiteral("rename"),      // B2-11 重命名:设计稿 I.edit
         QStringLiteral(R"(<path d="M4 20h4L19 9l-4-4L4 16zM13.5 6.5l4 4"/>)")},
        {QStringLiteral("share"),       // B3-12 有编辑时分享:设计稿 I.share
         QStringLiteral(R"(<circle cx="18" cy="6" r="3"/><circle cx="6" cy="13" r="3"/><circle cx="18" cy="20" r="3"/><path d="M8.6 11.5l6.8-4M8.6 14.5l6.8 4"/>)")},
        {QStringLiteral("pin"),
         QStringLiteral(R"(<path d="M9 4h6l-1 5 3 3v1.5H7V12l3-3z"/><path d="M12 13.5V20"/>)")},
    };
    return g;
}

// F16/P58:在场最高屏 DPR。图标可跨屏搬动,按最高屏过量供给,则移到任一
// ≤ 该值的屏都靠下采样保持锐利。无 qApp/无屏(早期或非 GUI)退化为 1。
qreal maxScreenDpr() {
    qreal m = 1.0;
    if (auto* app = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        const auto screens = app->screens();
        for (const QScreen* s : screens)
            if (s) m = std::max(m, s->devicePixelRatio());
    }
    return m;
}

// 超采样/烙入 DPR 因子:下限 2(低 DPI 平滑下采样,保旧行为)、上限 4
// (约束内存,400%+ 极罕见)。targetDpr≤0 走自动(取最高屏 DPR)。
int superSampleFactor(qreal targetDpr) {
    const qreal d = targetDpr > 0.0 ? targetDpr : maxScreenDpr();
    return std::clamp(static_cast<int>(std::ceil(d)), 2, 4);
}

struct PixmapCacheKey {
    QString id;
    QRgb rgba = 0;
    int logicalPx = 0;
    int scale = 0;
    bool operator==(const PixmapCacheKey& o) const noexcept {
        return logicalPx == o.logicalPx && scale == o.scale
            && rgba == o.rgba && id == o.id;
    }
};

size_t qHash(const PixmapCacheKey& k, size_t seed = 0) noexcept {
    return qHashMulti(seed, k.id, k.rgba, k.logicalPx, k.scale);
}

struct GuiIconCache {
    static constexpr int kMaxPixmaps = 384;
    QHash<PixmapCacheKey, QPixmap> pixmaps;
    QHash<QString, QImage> winMasters;
    bool cleanupRegistered = false;
};

GuiIconCache* guiIconCacheIfMainThread() {
    auto* app = QCoreApplication::instance();
    if (!app || QThread::currentThread() != app->thread()) return nullptr;
    static GuiIconCache s_cache;
    if (!s_cache.cleanupRegistered) {
        s_cache.cleanupRegistered = true;
        qAddPostRoutine([] {
            s_cache.pixmaps.clear();
            s_cache.winMasters.clear();
            s_cache.cleanupRegistered = false;
        });
    }
    return &s_cache;
}

}  // namespace

namespace IconRepository {

bool has(const QString& id) { return glyphs().contains(id); }

QPixmap pixmap(const QString& id, const QColor& color, int logicalPx, qreal targetDpr) {
    if (logicalPx <= 0 || !glyphs().contains(id)) return QPixmap();
    const int scale = superSampleFactor(targetDpr);
    const PixmapCacheKey cacheKey{id, color.rgba(), logicalPx, scale};
    GuiIconCache* cache = guiIconCacheIfMainThread();
    if (cache) {
        const auto it = cache->pixmaps.constFind(cacheKey);
        if (it != cache->pixmaps.cend()) return it.value();
    }

    QColor solid = color;
    solid.setAlpha(255);
    const QString svg =
        QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' "
                       "fill='none' stroke='%1' color='%1' stroke-width='2' "
                       "stroke-linecap='round' stroke-linejoin='round'>%2</svg>")
            .arg(solid.name(QColor::HexRgb), glyphs().value(id));
    QSvgRenderer renderer(svg.toUtf8());
    if (!renderer.isValid()) return QPixmap();

    QPixmap pm(logicalPx * scale, logicalPx * scale);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    renderer.render(&p);
    if (color.alpha() < 255) {
        p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        p.fillRect(pm.rect(), QColor(0, 0, 0, color.alpha()));
    }
    p.end();
    pm.setDevicePixelRatio(scale);
    if (cache) {
        if (cache->pixmaps.size() >= GuiIconCache::kMaxPixmaps)
            cache->pixmaps.clear();
        cache->pixmaps.insert(cacheKey, pm);
    }
    return pm;
}

QPixmap pixmap(const QString& id, const QColor& color, int logicalPx) {
    return pixmap(id, color, logicalPx, 0.0);
}

QIcon icon(const QString& id, const QColor& color, int logicalPx, qreal targetDpr) {
    const QPixmap pm = pixmap(id, color, logicalPx, targetDpr);
    return pm.isNull() ? QIcon() : QIcon(pm);
}

QIcon icon(const QString& id, const QColor& color, int logicalPx) {
    return icon(id, color, logicalPx, 0.0);
}

QPixmap windowControl(const QString& id, int logicalPx, bool lit) {
    if (logicalPx <= 0) return QPixmap();
    QImage master;
    if (GuiIconCache* cache = guiIconCacheIfMainThread()) {
        const auto it = cache->winMasters.constFind(id);
        if (it != cache->winMasters.cend()) {
            master = it.value();
        } else {
            master = QImage(QStringLiteral(":/janus/window/win-%1.png").arg(id));
            if (!master.isNull()) cache->winMasters.insert(id, master);
        }
    } else {
        master = QImage(QStringLiteral(":/janus/window/win-%1.png").arg(id));
    }
    if (master.isNull()) return QPixmap();
    const qreal dpr = maxScreenDpr();
    const int px = std::max(1, qRound(logicalPx * dpr));
    QImage img = master.scaled(px, px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                     .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (lit) {
        QPainter p(&img);
        p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        p.fillRect(img.rect(), QColor(255, 255, 255, 56));
    }
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(dpr);
    return pm;
}

}  // namespace IconRepository
}  // namespace janus::uikit
