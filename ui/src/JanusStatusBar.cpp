#include <QCoreApplication>
#include "JanusStatusBar.h"
#include "MetalBar.h"
#include "janus/ui/IconRepository.h"
#include <QAccessible>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QStyleOption>
#include <algorithm>
#include <cmath>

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
    // 页 → 帧 → 对比 → 画中画 → 取色 → 缩放(恒在最右)。各段按需出现。
    m_page = new QLabel(this);
    m_page->setObjectName(QStringLiteral("sbPage"));
    m_page->setProperty("janusSbSeg", true);
    m_page->hide();
    addPermanentWidget(m_page);
    m_position = new QLabel(this);
    m_position->setObjectName(QStringLiteral("sbPosition"));
    m_position->setProperty("janusSbSeg", true);
    m_position->hide();
    addPermanentWidget(m_position);

    // F18 片4:动图帧计数段(设计 状态栏「帧 N / T」,mono tabular)。
    m_frame = new QLabel(this);
    m_frame->setObjectName(QStringLiteral("sbFrame"));
    m_frame->setProperty("janusSbSeg", true);
    m_frame->hide();
    addPermanentWidget(m_frame);

    // B3-05:前后对比段「对比：竖向分屏 / 横向分屏 / 淡入淡出」。
    m_compare = new QLabel(this);
    m_compare->setObjectName(QStringLiteral("sbCompare"));
    m_compare->setProperty("janusSbSeg", true);
    m_compare->hide();
    addPermanentWidget(m_compare);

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

    // B3-T1: 显示色彩与 HDR 只读段(紧邻缩放左侧;无图时隐藏)。
    m_colorInfo = new QLabel(this);
    m_colorInfo->setObjectName(QStringLiteral("sbColorInfo"));
    m_colorInfo->setProperty("janusSbSeg", true);
    m_colorInfo->hide();
    addPermanentWidget(m_colorInfo);

    // 缩放:恒在最右并加粗(QSS #sbZoom)。
    m_zoom = new QLabel(this);
    m_zoom->setObjectName(QStringLiteral("sbZoom"));
    m_zoom->setProperty("janusSbSeg", true);
    m_zoom->hide();   // 无文档不占位(否则孤立一条段分隔线)
    addPermanentWidget(m_zoom);

    relayoutSwatch();
    clearReadout();

    // 定时消息到期 / 菜单悬停提示离开时 QStatusBar 清空消息区:换回该显示的那一行。
    connect(this, &QStatusBar::messageChanged, this, [this](const QString& text) {
        if (text.isEmpty() && !m_restoring) showPersistent();
    });
    m_flashTimer.setSingleShot(true);
    connect(&m_flashTimer, &QTimer::timeout, this, [this] {
        m_flash.clear();
        showPersistent();
    });
}

QString JanusStatusBar::persistentText() const {
    if (!m_flash.isEmpty()) return m_flash;
    if (!m_warning.isEmpty()) return m_warning;
    if (!m_task.isEmpty()) return m_task;
    return m_info;
}

void JanusStatusBar::showPersistent() {
    const QString text = persistentText();
    m_restoring = true;
    if (text.isEmpty()) clearMessage();
    else showMessage(text);
    m_restoring = false;
}

void JanusStatusBar::setInfoLine(const QString& text) {
    m_info = text;
    if (m_flash.isEmpty() && m_warning.isEmpty()) showPersistent();
}

void JanusStatusBar::setTaskLine(const QString& text) {
    if (m_task == text) return;
    m_task = text;   // 每张都会刷新:不朗读,免得读屏一直念进度
    if (m_flash.isEmpty() && m_warning.isEmpty()) showPersistent();
}

void JanusStatusBar::flash(const QString& text, int ms) {
    m_flash = text;
    showPersistent();
    m_flashTimer.start(std::max(1, ms));
    // 临时消息礼貌朗读一次;读数段刷新不朗读(B3-10 可访问性)。
    QAccessibleEvent event(this, QAccessible::Alert);
    QAccessible::updateAccessibility(&event);
}

void JanusStatusBar::setWarning(const QString& text) {
    if (m_warning == text) return;
    m_warning = text;
    showPersistent();
    if (!text.isEmpty()) {
        QAccessibleEvent event(this, QAccessible::Alert);
        QAccessible::updateAccessibility(&event);
    }
}

void JanusStatusBar::paintEvent(QPaintEvent* e) {
    const QString message = currentMessage();
    if (message.isEmpty()) {
        QStatusBar::paintEvent(e);
        return;
    }
    // 与 QStatusBar 同样铺底(底色由 MetalBarDecor 先贴),段不画框(QSS item 无边框),
    // 自画消息:临时消息 ✓、警告 ⚠ 加粗,放不下时末尾省略。
    QPainter p(this);
    QStyleOption option;
    option.initFrom(this);
    style()->drawPrimitive(QStyle::PE_PanelStatusBar, &option, &p, this);
    int right = width() - 12;
    const QWidget* segments[] = {m_page, m_position, m_frame, m_compare, m_magSeg, m_readoutSeg, m_colorInfo, m_zoom};
    for (const QWidget* seg : segments)
        if (seg && seg->isVisible()) right = std::min(right, seg->x() - 2);
    QRect area(6, 0, std::max(0, right - 6), height());
    const bool notice = !m_flash.isEmpty() && message == m_flash;
    const bool warn = !notice && !m_warning.isEmpty() && message == m_warning;
    QFont font = this->font();
    if (notice || warn) font.setWeight(QFont::DemiBold);
    const QColor ink = palette().color(QPalette::WindowText);
    if (notice || warn) {
        const int side = std::max(10, fontMetrics().height() - 6);
        const QPixmap icon = IconRepository::pixmap(
            notice ? QStringLiteral("check") : QStringLiteral("alert"), ink, side);
        p.drawPixmap(QRectF(area.left(), (height() - side) / 2.0, side, side), icon,
                     QRectF(QPointF(0, 0), icon.size()));
        area.setLeft(area.left() + side + 6);
    }
    p.setFont(font);
    p.setPen(ink);
    const QString shown = QFontMetrics(font).elidedText(message, Qt::ElideRight, area.width());
    p.drawText(area, Qt::AlignLeading | Qt::AlignVCenter | Qt::TextSingleLine, shown);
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
    Q_UNUSED(imagePos)   // 坐标在取色卡片上,段里只写颜色(B3-10 第 07 行)
    m_mono->setText(QStringLiteral("%1 · RGB %2,%3,%4")
        .arg(hex).arg(color.red()).arg(color.green()).arg(color.blue()));
}

void JanusStatusBar::clearReadout() {
    m_swatchColor = QColor();
    relayoutSwatch();
    if (m_swatch) m_swatch->setVisible(false);
    if (m_mono) m_mono->clear();
    if (m_readoutSeg) m_readoutSeg->setVisible(false);
}

void JanusStatusBar::setZoomPercent(double pct) {
    if (!m_zoom) return;
    // 小倍率时整数太粗(12.5% 会显示成 13%):不足 20% 保留一位小数,整数不带 .0。
    const double tenths = std::round(pct * 10.0) / 10.0;
    const bool decimal = pct < 20.0 && tenths != std::round(tenths);
    const QString value = decimal ? QString::number(tenths, 'f', 1)
                                  : QString::number(qRound(pct));
    m_zoom->setText(qtTrId("缩放 %1%").arg(value));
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

void JanusStatusBar::setPositionInfo(int percent) {
    if (!m_position) return;
    m_position->setText(qtTrId("位置 %1%").arg(qBound(0, percent, 100)));
    m_position->setVisible(true);
}

void JanusStatusBar::clearPosition() {
    if (!m_position || m_position->isHidden()) return;
    m_position->clear();
    m_position->setVisible(false);
}

void JanusStatusBar::setFrameInfo(int frame1Based, int total, int playing) {
    if (!m_frame) return;
    QString text = total > 0 ? qtTrId("帧 %1 / %2").arg(frame1Based).arg(total)
                             : qtTrId("帧 %1").arg(frame1Based);   // 帧数未知只显帧号
    if (playing >= 0)
        text += QStringLiteral(" · ") + (playing ? qtTrId("播放中") : qtTrId("已暂停"));
    m_frame->setText(text);
    m_frame->setVisible(true);
}

void JanusStatusBar::setCompareInfo(const QString& text) {
    if (!m_compare) return;
    m_compare->setText(text);
    m_compare->setVisible(!text.isEmpty());
}

void JanusStatusBar::clearCompare() { setCompareInfo(QString()); }

QString JanusStatusBar::compareText() const {
    return (m_compare && !m_compare->isHidden()) ? m_compare->text() : QString();
}

void JanusStatusBar::setColorInfo(const QString& text, const QString& tooltip) {
    if (!m_colorInfo) return;
    m_colorInfo->setText(text);
    m_colorInfo->setToolTip(tooltip);
    m_colorInfo->setVisible(!text.isEmpty());
}

void JanusStatusBar::clearColorInfo() { setColorInfo({}); }

QString JanusStatusBar::colorInfoText() const {
    return (m_colorInfo && !m_colorInfo->isHidden()) ? m_colorInfo->text() : QString();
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
                                      const QColor& c, bool pinned) {
    if (!m_magnifier) return;
    // B3-10 第 06 行:倍率 + 取样坐标;颜色在画中画面板底行,段里不重复。
    QString text = qtTrId("画中画 %1× · %2, %3")
                       .arg(zoomFactor).arg(sourcePixel.x()).arg(sourcePixel.y());
    if (pinned) text += QStringLiteral(" · ") + qtTrId("已固定");
    m_magnifier->setText(text);
    m_magnifier->setVisible(true);
    m_magSeg->setVisible(true);
    m_magSwatchColor = c;   // 仍记下(测试 / 面板同步用),段内不画色块
    if (m_magSwatch) m_magSwatch->setVisible(false);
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
QString JanusStatusBar::positionText() const {
    return (m_position && !m_position->isHidden()) ? m_position->text() : QString();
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
