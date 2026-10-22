#include <QCoreApplication>
#include "JanusStatusBar.h"
#include "MetalBar.h"
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <algorithm>

namespace janus::ui {

namespace {
// 等宽字体栈含 CJK 回退(与全局字体修复一致)。
QFont monoFont(const QFont& base) {
    QFont f = base;
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas"),
                   QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Microsoft YaHei")});
    return f;
}

// 段容器:左缘 1px 分隔 + 左右 12px 内距(全局 QSS 的 janusSbSeg 段规则)。
QFrame* makeSegment(QWidget* parent, const QString& name) {
    auto* seg = new QFrame(parent);
    seg->setObjectName(name);
    seg->setProperty("janusSbSeg", true);
    auto* row = new QHBoxLayout(seg);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    return seg;
}
}  // namespace

JanusStatusBar::JanusStatusBar(QWidget* parent) : QStatusBar(parent) {
    setObjectName(QStringLiteral("janusStatusBar"));
    setSizeGripEnabled(false);
    // 整栏 role=status(B3-10 可访问性):临时消息由 showMessage 礼貌朗读。
    setAccessibleName(qtTrId("状态栏"));
    m_decor = new MetalBarDecor(
        this, MetalEdge::Top,
        janus::core::metalBarPalette(janus::core::MetalBar::Status,
                                     janus::plugin::ThemeMode::Light));

    // 左侧常驻:「相机 · 日期」组(设计主界面稿,空则隐藏)。
    m_camera = new QLabel(this);
    m_camera->setObjectName(QStringLiteral("sbCamera"));
    m_camera->hide();
    addWidget(m_camera);

    // 右侧常驻段(addPermanentWidget 靠右,按添加顺序排列):
    // 页 → 帧 → 画中画 → 取色 → 缩放(恒在最右)。各段按需出现。
    m_page = new QLabel(this);
    m_page->setObjectName(QStringLiteral("sbPage"));
    m_page->setProperty("janusSbSeg", true);
    m_page->hide();
    addPermanentWidget(m_page);

    // F18 片4:动图帧计数段(设计 状态栏「帧 N / T」,mono tabular)。
    m_frame = new QLabel(this);
    m_frame->setObjectName(QStringLiteral("sbFrame"));
    m_frame->setProperty("janusSbSeg", true);
    m_frame->hide();
    addPermanentWidget(m_frame);

    // F04 片2:画中画镜像段(色块 + 倍率 + 源坐标 + HEX;关面板即隐)。
    m_magSeg = makeSegment(this, QStringLiteral("sbMagnifierSeg"));
    m_magSwatch = new QLabel(m_magSeg);
    m_magSwatch->setObjectName(QStringLiteral("sbMagSwatch"));
    m_magSwatch->hide();
    m_magnifier = new QLabel(m_magSeg);
    m_magnifier->setObjectName(QStringLiteral("sbMagnifier"));
    m_magnifier->hide();
    m_magSeg->layout()->addWidget(m_magSwatch);
    m_magSeg->layout()->addWidget(m_magnifier);
    m_magSeg->hide();
    addPermanentWidget(m_magSeg);

    // 取色段:色块(1px 栏墨色描边,红/青底都看得清)+ 等宽读数。
    m_readoutSeg = makeSegment(this, QStringLiteral("sbReadout"));
    m_swatch = new QLabel(m_readoutSeg);
    m_swatch->setObjectName(QStringLiteral("sbSwatch"));
    m_mono = new QLabel(m_readoutSeg);
    m_mono->setObjectName(QStringLiteral("sbMono"));
    m_mono->setFont(monoFont(font()));
    m_readoutSeg->layout()->addWidget(m_swatch);
    m_readoutSeg->layout()->addWidget(m_mono);
    m_readoutSeg->hide();
    addPermanentWidget(m_readoutSeg);

    // 缩放:恒在最右并加粗(QSS #sbZoom)。
    m_zoom = new QLabel(this);
    m_zoom->setObjectName(QStringLiteral("sbZoom"));
    m_zoom->setProperty("janusSbSeg", true);
    m_zoom->hide();   // 无文档不占位(否则孤立一条段分隔线)
    addPermanentWidget(m_zoom);

    relayoutSwatch();
    clearReadout();
}

void JanusStatusBar::setMetalPalette(const janus::core::MetalBarPalette& palette) {
    if (m_decor) m_decor->setPalette(palette);
    relayoutSwatch();
    relayoutMagSwatch();
}

const janus::core::MetalBarPalette& JanusStatusBar::metalPalette() const {
    return m_decor->palette();
}

void JanusStatusBar::relayoutSwatch() {
    if (!m_swatch) return;
    // 边长取字高派生(随 DPI/主题字号缩放),不写死像素。
    const int s = std::max(8, fontMetrics().height() - 4);
    m_swatch->setFixedSize(s, s);
    const QString border = m_swatchColor.isValid()
        ? QStringLiteral("border:1px solid %1;").arg(metalPalette().ink.name())
        : QString();
    const QString bg = m_swatchColor.isValid()
        ? QStringLiteral("background:%1;").arg(m_swatchColor.name()) : QStringLiteral("background:transparent;");
    m_swatch->setStyleSheet(
        QStringLiteral("%1%2border-radius:%3px;").arg(bg, border).arg(std::max(2, s / 4)));
}

void JanusStatusBar::setReadout(QPoint imagePos, QColor color) {
    m_swatchColor = color;
    relayoutSwatch();
    m_swatch->setVisible(true);
    m_readoutSeg->setVisible(true);
    const QString hex = QStringLiteral("#%1")
        .arg(color.rgb() & 0xFFFFFF, 6, 16, QLatin1Char('0')).toUpper();
    m_mono->setText(QStringLiteral("%1,%2 · %3 · rgb(%4,%5,%6)")
        .arg(imagePos.x()).arg(imagePos.y()).arg(hex)
        .arg(color.red()).arg(color.green()).arg(color.blue()));
}

void JanusStatusBar::clearReadout() {
    m_swatchColor = QColor();
    relayoutSwatch();
    if (m_swatch) m_swatch->setVisible(false);
    if (m_mono) m_mono->clear();
    if (m_readoutSeg) m_readoutSeg->setVisible(false);
}

void JanusStatusBar::setZoomPercent(int pct) {
    if (!m_zoom) return;
    m_zoom->setText(qtTrId("缩放 %1%").arg(pct));
    m_zoom->setVisible(true);
}

void JanusStatusBar::clearZoom() {
    if (!m_zoom) return;
    m_zoom->clear();
    m_zoom->setVisible(false);
}

// T8.2:多页页段——total<=1 隐藏(单页/未开不占位),页号 1-based 展示。
void JanusStatusBar::setPageInfo(int page1Based, int total) {
    if (!m_page) return;
    if (total <= 1) {
        clearPage();
        return;
    }
    m_page->setText(qtTrId("页 %1/%2").arg(page1Based).arg(total));
    m_page->setVisible(true);
}

void JanusStatusBar::clearPage() {
    if (!m_page) return;
    m_page->clear();
    m_page->setVisible(false);
}

void JanusStatusBar::setFrameInfo(int frame1Based, int total) {
    if (!m_frame) return;
    m_frame->setText(total > 0
        ? qtTrId("帧 %1 / %2").arg(frame1Based).arg(total)
        : qtTrId("帧 %1").arg(frame1Based));   // 帧数未知只显帧号
    m_frame->setVisible(true);
}

void JanusStatusBar::clearFrame() {
    if (!m_frame) return;
    m_frame->clear();
    m_frame->setVisible(false);
}

QString JanusStatusBar::frameText() const {
    return (m_frame && m_frame->isVisible()) ? m_frame->text() : QString();
}

void JanusStatusBar::setMagnifierInfo(int zoomFactor, QPoint sourcePixel,
                                      const QColor& c) {
    if (!m_magnifier) return;
    // HEX 口径:大写零填充(同取色读数)。
    const QString hex = QStringLiteral("#%1")
                            .arg(c.rgba() & 0xFFFFFF, 6, 16, QLatin1Char('0'))
                            .toUpper();
    m_magnifier->setText(qtTrId("画中画 %1× · %2,%3 · %4")
                             .arg(zoomFactor)
                             .arg(sourcePixel.x())
                             .arg(sourcePixel.y())
                             .arg(hex));
    m_magnifier->setVisible(true);
    m_magSeg->setVisible(true);
    if (m_magSwatch) {   // 终轮低4:采样色小块(字高派生,同 sbSwatch)
        m_magSwatchColor = c;
        relayoutMagSwatch();
        m_magSwatch->setVisible(true);
    }
}

void JanusStatusBar::clearMagnifier() {
    if (!m_magnifier) return;
    m_magnifier->clear();
    m_magnifier->setVisible(false);
    m_magSeg->setVisible(false);
    if (m_magSwatch) {
        m_magSwatchColor = QColor();
        m_magSwatch->setVisible(false);
    }
}

QString JanusStatusBar::magnifierText() const {
    // isHidden 而非 isVisible:父窗未 show 时后者恒 false(单测直建 bar)。
    return (m_magnifier && !m_magnifier->isHidden()) ? m_magnifier->text()
                                                     : QString();
}

QString JanusStatusBar::readoutText() const { return m_mono ? m_mono->text() : QString(); }
QString JanusStatusBar::zoomText()    const { return m_zoom ? m_zoom->text() : QString(); }
QString JanusStatusBar::pageText()    const {
    return (m_page && m_page->isVisible()) ? m_page->text() : QString();
}
int     JanusStatusBar::swatchSide()  const { return m_swatch ? m_swatch->width() : 0; }

void JanusStatusBar::changeEvent(QEvent* e) {
    QStatusBar::changeEvent(e);
    if (e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange) {
        if (m_mono) m_mono->setFont(monoFont(font()));
        relayoutSwatch();
        relayoutMagSwatch();   // F04 终轮确认:画中画色块同步随字体缩放
    }
}

// F04 终轮确认:画中画采样色块尺寸/样式重算(setMagnifierInfo 与字体
// 变化共用;无色时隐藏态不动)。
void JanusStatusBar::relayoutMagSwatch() {
    if (!m_magSwatch || !m_magSwatchColor.isValid()) return;
    const int s = std::max(8, fontMetrics().height() - 4);
    m_magSwatch->setFixedSize(s, s);
    m_magSwatch->setStyleSheet(
        QStringLiteral("background:%1;border:1px solid %2;border-radius:%3px;")
            .arg(m_magSwatchColor.name(), metalPalette().ink.name())
            .arg(std::max(2, s / 4)));
}

void JanusStatusBar::setCameraInfo(const QString& text) {
    if (!m_camera) return;
    m_camera->setText(text);
    m_camera->setVisible(!text.isEmpty());
}

}  // namespace janus::ui
