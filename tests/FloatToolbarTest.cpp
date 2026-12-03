// 窗口悬浮工具栏:竖向可拖拽浮条(设计稿 .float-tools)。
// 按钮/图标齐全、8 信号、拖拽移动+画布内钳制、双击把手复位、
// 相对位置随父 resize 保持、随字体自适应(offscreen)。

#include "FloatToolbar.h"

#include <QGraphicsDropShadowEffect>
#include <QSignalSpy>
#include <QToolButton>
#include <QToolTip>
#include <QtTest>

using janus::ui::FloatToolbar;

namespace {
// 图标为单色渲染(边缘抗锯齿):取 alpha 最大像素的色为代表色。
QColor dominantOpaque(const QImage& img) {
    QColor best;
    int bestA = -1;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (c.alpha() > bestA) { bestA = c.alpha(); best = c; }
        }
    return best;
}
bool closeTo(const QColor& a, const QColor& b, int tol = 24) {
    return qAbs(a.red() - b.red()) <= tol && qAbs(a.green() - b.green()) <= tol &&
           qAbs(a.blue() - b.blue()) <= tol;
}
// 片1(S-FLOAT):四色可区分的确定主题,便于逐态断言。
FloatToolbar::Theme testTheme() {
    FloatToolbar::Theme t;
    t.surface    = QColor(244, 245, 247);
    t.hairline   = QColor(205, 208, 212);
    t.icon       = QColor(96, 102, 110);     // TextMuted
    t.iconHover  = QColor(18, 22, 27);       // Text
    t.hoverBg    = QColor(232, 234, 237);    // SurfaceHover
    t.accent     = QColor(28, 122, 166);     // AccentCyan
    t.accentSoft = QColor(214, 236, 246);    // AccentCyanSoft
    return t;
}
}  // namespace

class FloatToolbarTest : public QObject {
    Q_OBJECT
private slots:
    void buttonsAndIconsPresent();
    void clicksEmitSignals();
    void dragMovesWithinParent();
    void doubleClickGripResets();
    void relativePosSurvivesParentResize();
    void widthScalesWithFont();
    void hoverIconBrightens();          // 片1:QIcon::Active 供 hover 增亮(TextMuted→Text)
    void pressedShowsAccentState();     // 片1:按下 accent 图标 + accent-soft 底
    void gripHoverFeedback();           // 片1:把手 hover 光标反馈
    void dragLiftsShadow();             // 片1:拖拽中升影,释放回落
    void tipBubbleShowsOnHover();       // 片2:hover 弹 HUD 气泡(操作名+快捷键),leave 隐
    void tipBubbleFlipsOnRightHalf();   // 片2:条在画布右半区 → 气泡左弹
    void nativeTooltipSuppressed();     // 片2:按钮原生 QToolTip 被拦(双气泡防重)
    void lostReleaseEndsDrag();         // 复核修正:失活期窗外松开,无键 move 收尾拖拽
    void tipHidesOnToolbarMove();       // 复核修正:条重排/移动收气泡(防悬空分离)
    void tipHidesOnWindowDeactivate();  // 复核修正:窗口失活收气泡
    void deactivateDuringDragEndsDrag();     // 确认轮:拖拽期失活即收尾(鼠标不回条)
    void ungrabDuringDragEndsDrag();         // 确认轮:被夺捕获即收尾+迟到 release 空过
    void pressAtEdgeReclampsShadowMargin();  // 确认轮:贴边按下同步重钳,首移不跳变
};

void FloatToolbarTest::buttonsAndIconsPresent() {
    QWidget host; host.resize(800, 600);
    FloatToolbar bar(&host);
    for (const char* name : {"ftFit", "ftActual", "ftZoomIn", "ftZoomOut",
                             "ftRotateL", "ftRotateR", "ftInfo", "ftFullscreen"}) {
        auto* b = bar.findChild<QToolButton*>(QLatin1String(name));
        QVERIFY2(b, name);
        QVERIFY2(!b->icon().isNull(), name);
    }
    QVERIFY(!bar.gripRect().isEmpty());   // 拖拽把手区存在
    // 设计稿:旋转钮气泡标注 Ctrl+L / Ctrl+R。
    QCOMPARE(bar.findChild<QToolButton*>(QStringLiteral("ftRotateL"))
                 ->toolTip(), QStringLiteral("向左旋转 90° (Ctrl+L)"));
    QCOMPARE(bar.findChild<QToolButton*>(QStringLiteral("ftRotateR"))
                 ->toolTip(), QStringLiteral("向右旋转 90° (Ctrl+R)"));
}

void FloatToolbarTest::clicksEmitSignals() {
    QWidget host; host.resize(800, 600);
    FloatToolbar bar(&host);
    const struct { const char* btn; const char* sig; } wiring[] = {
        {"ftFit",        SIGNAL(fitRequested())},
        {"ftActual",     SIGNAL(actualRequested())},
        {"ftZoomIn",     SIGNAL(zoomInRequested())},
        {"ftZoomOut",    SIGNAL(zoomOutRequested())},
        {"ftRotateL",    SIGNAL(rotateLeftRequested())},
        {"ftRotateR",    SIGNAL(rotateRightRequested())},
        {"ftInfo",       SIGNAL(infoRequested())},
        {"ftFullscreen", SIGNAL(fullscreenRequested())},
    };
    for (const auto& w : wiring) {
        QSignalSpy spy(&bar, w.sig);
        QVERIFY2(spy.isValid(), w.btn);
        auto* b = bar.findChild<QToolButton*>(QLatin1String(w.btn));
        QVERIFY2(b, w.btn);
        b->click();
        QCOMPARE(spy.count(), 1);
    }
}

void FloatToolbarTest::dragMovesWithinParent() {
    QWidget host; host.resize(800, 600); host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    const QPoint before = bar.pos();
    QSignalSpy moved(&bar, SIGNAL(placementChanged()));

    const QPoint grip = bar.gripRect().center();
    QTest::mousePress(&bar, Qt::LeftButton, {}, grip);
    QTest::mouseMove(&bar, grip + QPoint(120, 60));
    QTest::mouseRelease(&bar, Qt::LeftButton, {}, grip + QPoint(120, 60));
    QVERIFY2(bar.pos() != before, "拖拽应移动浮条");
    QCOMPARE(moved.count(), 1);
    QVERIFY(bar.hasCustomPos());

    // 向左上极端拖拽:钳制在画布内(不越出、留边距)。
    const QPoint g2 = bar.gripRect().center();
    QTest::mousePress(&bar, Qt::LeftButton, {}, g2);
    QTest::mouseMove(&bar, g2 + QPoint(-2000, -2000));
    QTest::mouseRelease(&bar, Qt::LeftButton, {}, g2 + QPoint(-2000, -2000));
    QVERIFY(bar.pos().x() >= 0);
    QVERIFY(bar.pos().y() >= 0);
    QVERIFY(bar.geometry().right()  <= host.width());
    QVERIFY(bar.geometry().bottom() <= host.height());
}

void FloatToolbarTest::doubleClickGripResets() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    const QPoint defaultPos = bar.pos();

    bar.setRelativePos(QPointF(0.8, 0.2));   // 拖到别处
    QVERIFY(bar.hasCustomPos());
    QVERIFY(bar.pos() != defaultPos);

    QTest::mouseDClick(&bar, Qt::LeftButton, {}, bar.gripRect().center());
    QVERIFY2(!bar.hasCustomPos(), "双击把手应复位默认位");
    QCOMPARE(bar.pos(), defaultPos);
}

void FloatToolbarTest::relativePosSurvivesParentResize() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.setRelativePos(QPointF(1.0, 0.5));   // 靠右垂直居中
    bar.relayout();
    const double relX1 = double(bar.x()) / (host.width() - bar.width());

    host.resize(1200, 900);
    bar.relayout();
    const double relX2 = double(bar.x()) / (host.width() - bar.width());
    QVERIFY2(qAbs(relX1 - relX2) < 0.02, "父 resize 后应按比例保持位置");
    QVERIFY(bar.geometry().right() <= host.width());
}

void FloatToolbarTest::widthScalesWithFont() {
    QWidget host; host.resize(800, 600);
    FloatToolbar bar(&host);
    QFont small = bar.font(); small.setPointSize(8);  bar.setFont(small);
    const int w1 = bar.sizeHint().width();
    QFont large = bar.font(); large.setPointSize(20); bar.setFont(large);
    const int w2 = bar.sizeHint().width();
    QVERIFY(w1 > 0);
    QVERIFY2(w2 > w1, "条宽应随字号增大(自适应,非写死)");
}

// 片1(S-FLOAT 强调族):设计 .ft-btn 色三态 text-muted → hover text → active accent。
// hover 走 QIcon::Active(autoRaise+MouseOver 由 style 自动取),此处直接断言图标两态色。
void FloatToolbarTest::hoverIconBrightens() {
    QWidget host; host.resize(800, 600);
    FloatToolbar bar(&host);
    const FloatToolbar::Theme t = testTheme();
    bar.retint(t);
    auto* b = bar.findChild<QToolButton*>(QStringLiteral("ftFit"));
    QVERIFY(b);
    const QSize sz = b->iconSize();
    const QColor normal = dominantOpaque(b->icon().pixmap(sz, QIcon::Normal).toImage());
    const QColor active = dominantOpaque(b->icon().pixmap(sz, QIcon::Active).toImage());
    QVERIFY2(closeTo(normal, t.icon), "常态图标应为 TextMuted 色");
    QVERIFY2(closeTo(active, t.iconHover), "hover(Active)图标应增亮为 Text 色");
}

void FloatToolbarTest::pressedShowsAccentState() {
    QWidget host; host.resize(800, 600);
    FloatToolbar bar(&host);
    const FloatToolbar::Theme t = testTheme();
    bar.retint(t);
    auto* b = bar.findChild<QToolButton*>(QStringLiteral("ftZoomIn"));
    QVERIFY(b);
    // pressed 背景 = accent-soft(设计 .ft-btn:active{background:accent-soft})
    QVERIFY2(b->styleSheet().contains(t.accentSoft.name(QColor::HexArgb)),
             "pressed 背景应为 accent-soft");
    const QPoint c(b->width() / 2, b->height() / 2);
    const qint64 idleKey = b->icon().cacheKey();
    QTest::mousePress(b, Qt::LeftButton, {}, c);
    QVERIFY(b->isDown());
    QVERIFY2(b->icon().cacheKey() != idleKey, "按下应切换 accent 图标");
    const QColor pressed = dominantOpaque(b->icon().pixmap(b->iconSize()).toImage());
    QVERIFY2(closeTo(pressed, t.accent), "按下图标应为 accent 色");
    QTest::mouseRelease(b, Qt::LeftButton, {}, c);
    QCOMPARE(b->icon().cacheKey(), idleKey);   // 松开还原常态复合图标
}

void FloatToolbarTest::gripHoverFeedback() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    // 直发 MouseMove(不依赖平台 QCursor::setPos):悬把手 → 抓手光标。
    const QPoint g = bar.gripRect().center();
    QMouseEvent over(QEvent::MouseMove, QPointF(g), bar.mapToGlobal(g),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&bar, &over);
    QCOMPARE(bar.cursor().shape(), Qt::OpenHandCursor);
    // 移出把手(底部空白区)→ 恢复默认光标。
    const QPoint off(bar.width() / 2, bar.height() - 2);
    QMouseEvent out(QEvent::MouseMove, QPointF(off), bar.mapToGlobal(off),
                    Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&bar, &out);
    QVERIFY(bar.cursor().shape() != Qt::OpenHandCursor);
}

void FloatToolbarTest::dragLiftsShadow() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    auto* fx = qobject_cast<QGraphicsDropShadowEffect*>(bar.graphicsEffect());
    QVERIFY2(fx, "浮条应有投影效果(shadow-3)");
    const qreal rest = fx->blurRadius();
    QVERIFY(rest > 0);
    const QPoint g = bar.gripRect().center();
    QTest::mousePress(&bar, Qt::LeftButton, {}, g);
    QVERIFY2(fx->blurRadius() > rest, "拖拽中应升影(shadow-overlay)");
    QTest::mouseRelease(&bar, Qt::LeftButton, {}, g);
    QCOMPARE(fx->blurRadius(), rest);          // 释放落回 shadow-3
}

// 片2(S-FLOAT HUD 气泡):设计 .ft-btn .tip——hover 右弹 HUD 深底气泡,
// 内容=操作名+快捷键(mono 淡青);条拖到画布右半区时左弹避出画布。
void FloatToolbarTest::tipBubbleShowsOnHover() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    auto* b = bar.findChild<QToolButton*>(QStringLiteral("ftFit"));
    QVERIFY(b);
    QEnterEvent enter(QPointF(2, 2), QPointF(2, 2), QPointF(2, 2));
    QApplication::sendEvent(b, &enter);
    QWidget* tip = bar.tipBubbleForTest();
    QVERIFY2(tip && tip->isVisible(), "hover 应弹出快捷键气泡");
    QCOMPARE(tip->property("tipLabel").toString(), QStringLiteral("适应窗口"));
    QCOMPARE(tip->property("tipKey").toString(), QStringLiteral("Ctrl+0"));
    // 默认位贴左缘 → 右弹:气泡整体在条右侧。
    QVERIFY2(tip->x() >= bar.geometry().right(), "左缘默认位应右弹");
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(b, &leave);
    QVERIFY2(!tip->isVisible(), "移出按钮应收起气泡");
}

void FloatToolbarTest::tipBubbleFlipsOnRightHalf() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.setRelativePos(QPointF(1.0, 0.5));   // 拖到画布右缘
    bar.show();
    auto* b = bar.findChild<QToolButton*>(QStringLiteral("ftInfo"));
    QVERIFY(b);
    QEnterEvent enter(QPointF(2, 2), QPointF(2, 2), QPointF(2, 2));
    QApplication::sendEvent(b, &enter);
    QWidget* tip = bar.tipBubbleForTest();
    QVERIFY(tip && tip->isVisible());
    QVERIFY2(tip->geometry().right() <= bar.x(), "右半区应左弹(避出画布)");
    QVERIFY2(tip->x() >= 0, "气泡不越出画布左缘");
}

void FloatToolbarTest::nativeTooltipSuppressed() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    auto* b = bar.findChild<QToolButton*>(QStringLiteral("ftFit"));
    QVERIFY(b);
    QVERIFY(!b->toolTip().isEmpty());        // 文本口径保留(可访问性/测试)
    QHelpEvent help(QEvent::ToolTip, QPoint(2, 2), b->mapToGlobal(QPoint(2, 2)));
    QApplication::sendEvent(b, &help);
    QVERIFY2(!QToolTip::isVisible(), "原生 tooltip 应被拦截(自绘气泡防双显)");
}

// 复核修正(Codex 中):拖拽期 Alt+Tab、在别的窗口松开 → release 不达本条。
// 首个无按键 mouseMove 应视为拖拽收尾:复位状态/投影,提交落点。
void FloatToolbarTest::lostReleaseEndsDrag() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    auto* fx = qobject_cast<QGraphicsDropShadowEffect*>(bar.graphicsEffect());
    QVERIFY(fx);
    const qreal rest = fx->blurRadius();
    const QPoint g = bar.gripRect().center();
    QSignalSpy moved(&bar, SIGNAL(placementChanged()));
    QTest::mousePress(&bar, Qt::LeftButton, {}, g);
    QVERIFY(fx->blurRadius() > rest);
    // release 丢失后返回:第一个无按键 move(buttons=NoButton)
    const QPoint back = g + QPoint(24, 18);
    QMouseEvent lost(QEvent::MouseMove, QPointF(back), bar.mapToGlobal(back),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&bar, &lost);
    QCOMPARE(fx->blurRadius(), rest);                  // 投影复位 = 拖拽已收尾
    QCOMPARE(moved.count(), 1);                        // 落点已提交
    const QPoint before = bar.pos();
    QMouseEvent idle(QEvent::MouseMove, QPointF(back + QPoint(40, 0)),
                     bar.mapToGlobal(back + QPoint(40, 0)),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&bar, &idle);
    QCOMPARE(bar.pos(), before);                       // 不再跟随移动
}

// 复核修正(Codex 低):气泡位置只在 Enter 时算;条重排/移动后须收起,防悬空分离。
void FloatToolbarTest::tipHidesOnToolbarMove() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    auto* b = bar.findChild<QToolButton*>(QStringLiteral("ftFit"));
    QEnterEvent enter(QPointF(2, 2), QPointF(2, 2), QPointF(2, 2));
    QApplication::sendEvent(b, &enter);
    QWidget* tip = bar.tipBubbleForTest();
    QVERIFY(tip && tip->isVisible());
    bar.move(bar.pos() + QPoint(30, 20));              // 条移动(拖拽外路径:重排)
    QVERIFY2(!tip->isVisible(), "条移动后气泡应收起");
}

// 复核修正(Codex 低):窗口失活(键盘切走,鼠标未动)应收起气泡。
void FloatToolbarTest::tipHidesOnWindowDeactivate() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    auto* b = bar.findChild<QToolButton*>(QStringLiteral("ftInfo"));
    QEnterEvent enter(QPointF(2, 2), QPointF(2, 2), QPointF(2, 2));
    QApplication::sendEvent(b, &enter);
    QWidget* tip = bar.tipBubbleForTest();
    QVERIFY(tip && tip->isVisible());
    QEvent deact(QEvent::WindowDeactivate);
    QApplication::sendEvent(&host, &deact);
    QVERIFY2(!tip->isVisible(), "窗口失活应收起气泡");
}

// 确认轮修正(Codex 中):丢捕获收尾曾只靠「条内首个无键 move」——Alt+Tab 后
// 鼠标停在条外则永不触发,拖拽态/升影/未提交落点长期残留。失活应立即收尾。
void FloatToolbarTest::deactivateDuringDragEndsDrag() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    auto* fx = qobject_cast<QGraphicsDropShadowEffect*>(bar.graphicsEffect());
    QVERIFY(fx);
    const qreal rest = fx->blurRadius();
    QSignalSpy moved(&bar, SIGNAL(placementChanged()));
    QTest::mousePress(&bar, Qt::LeftButton, {}, bar.gripRect().center());
    QVERIFY(fx->blurRadius() > rest);
    QEvent deact(QEvent::WindowDeactivate);
    QApplication::sendEvent(&host, &deact);            // Alt+Tab:此后无任何条内 move
    QCOMPARE(fx->blurRadius(), rest);                  // 投影复位 = 拖拽已收尾
    QCOMPARE(moved.count(), 1);                        // 落点已提交
    QTest::mouseRelease(&bar, Qt::LeftButton, {}, bar.gripRect().center());
    QCOMPARE(moved.count(), 1);                        // 迟到 release 不二次提交
}

// 确认轮修正(Codex 中):被夺捕获(弹窗抢占等,未必伴随失活)同样收尾。
void FloatToolbarTest::ungrabDuringDragEndsDrag() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    auto* fx = qobject_cast<QGraphicsDropShadowEffect*>(bar.graphicsEffect());
    QVERIFY(fx);
    const qreal rest = fx->blurRadius();
    QSignalSpy moved(&bar, SIGNAL(placementChanged()));
    QTest::mousePress(&bar, Qt::LeftButton, {}, bar.gripRect().center());
    QVERIFY(fx->blurRadius() > rest);
    QEvent ungrab(QEvent::UngrabMouse);
    QApplication::sendEvent(&bar, &ungrab);
    QCOMPARE(fx->blurRadius(), rest);
    QCOMPARE(moved.count(), 1);
}

// 确认轮修正(Codex 低):按下即升影,而拖拽口径钳制曾迟到首个 move——贴边
// 按住阶段投影被视口裁掉,首移再补钳跳变。按下应同步内收,且首移跟手不跳。
void FloatToolbarTest::pressAtEdgeReclampsShadowMargin() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();                        // 默认位贴左缘(静止留白)
    const QPoint before = bar.pos();
    const QPoint g = bar.gripRect().center();
    QTest::mousePress(&bar, Qt::LeftButton, {}, g);
    const QPoint pressed = bar.pos();
    QVERIFY2(pressed.x() > before.x(), "贴左缘按下应内收留出升影边距");
    // 光标未动:同一全局点在移位后的条内坐标——带键 move 不得因补钳跳变。
    const QPoint local = g - (pressed - before);
    QMouseEvent still(QEvent::MouseMove, QPointF(local), bar.mapToGlobal(local),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&bar, &still);
    QCOMPARE(bar.pos(), pressed);
    QTest::mouseRelease(&bar, Qt::LeftButton, {}, local);
    // 右下角:两轴同时内收。
    bar.setRelativePos(QPointF(1.0, 1.0));
    const QPoint corner = bar.pos();
    QTest::mousePress(&bar, Qt::LeftButton, {}, g);
    QVERIFY2(bar.pos().x() < corner.x(), "贴右缘按下应向左内收");
    QVERIFY2(bar.pos().y() < corner.y(), "贴底缘按下应向上内收");
    QTest::mouseRelease(&bar, Qt::LeftButton, {}, g);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(FloatToolbar, FloatToolbarTest)
#include "FloatToolbarTest.moc"
