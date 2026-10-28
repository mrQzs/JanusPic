#include <QCoreApplication>
#include "CropRotateDialog.h"

#include "janus/core/ThemeTokens.h"
#include "janus/ui/EditToolKit.h"
#include "janus/ui/IconRepository.h"
#include "janus/ui/JanusSlider.h"

#include <QButtonGroup>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QSlider>
#include <QTransform>
#include <QVBoxLayout>
#include <cmath>

namespace geometry {

// ============================== CropCanvas ==============================

CropCanvas::CropCanvas(CropRotateModel* model, QWidget* parent)
    : QWidget(parent), m_model(model) {
    setObjectName(QStringLiteral("cropCanvas"));
    setMinimumSize(360, 300);
    setMouseTracking(true);
}

void CropCanvas::setImage(const QImage& img) {
    constexpr int kPreviewLongSide = 1600;
    m_image = (img.width() > kPreviewLongSide || img.height() > kPreviewLongSide)
        ? img.scaled(kPreviewLongSide, kPreviewLongSide, Qt::KeepAspectRatio,
                     Qt::FastTransformation)
        : img;
    m_oriented = {};
    m_cachedRot90 = -1;
    update();
}

QRect CropCanvas::displayRect() const {
    QSize o = m_model ? m_model->orientedSize() : m_image.size();
    if (o.isEmpty()) o = m_image.size();
    if (o.isEmpty()) return QRect();
    const int aw = width()  - 2 * kMargin;
    const int ah = height() - 2 * kMargin;
    if (aw <= 0 || ah <= 0) return QRect();
    const double s = std::min(double(aw) / o.width(), double(ah) / o.height());
    const int w = int(std::lround(o.width()  * s));
    const int h = int(std::lround(o.height() * s));
    return QRect((width() - w) / 2, (height() - h) / 2, w, h);
}

QRect CropCanvas::boxRectInWidget() const {
    const QRect dr = displayRect();
    if (dr.isEmpty() || !m_model) return QRect();
    const QRectF b = m_model->box();
    return QRect(dr.x() + int(std::lround(b.x() * dr.width())),
                 dr.y() + int(std::lround(b.y() * dr.height())),
                 int(std::lround(b.width()  * dr.width())),
                 int(std::lround(b.height() * dr.height())));
}

CropRotateModel::Grip CropCanvas::gripAt(QPoint pos, bool* hit) const {
    using Grip = CropRotateModel::Grip;
    const QRect br = boxRectInWidget();
    const auto set = [hit](bool h) { if (hit) *hit = h; };
    if (br.isEmpty()) { set(false); return Grip::Move; }

    const int r = kHandle;
    const bool nearL = std::abs(pos.x() - br.left())   <= r;
    const bool nearR = std::abs(pos.x() - br.right())  <= r;
    const bool nearT = std::abs(pos.y() - br.top())    <= r;
    const bool nearB = std::abs(pos.y() - br.bottom()) <= r;
    const bool inX = pos.x() >= br.left() - r && pos.x() <= br.right()  + r;
    const bool inY = pos.y() >= br.top()  - r && pos.y() <= br.bottom() + r;

    if (nearL && nearT) { set(true); return Grip::TopLeft; }
    if (nearR && nearT) { set(true); return Grip::TopRight; }
    if (nearL && nearB) { set(true); return Grip::BottomLeft; }
    if (nearR && nearB) { set(true); return Grip::BottomRight; }
    if (nearL && inY)   { set(true); return Grip::Left; }
    if (nearR && inY)   { set(true); return Grip::Right; }
    if (nearT && inX)   { set(true); return Grip::Top; }
    if (nearB && inX)   { set(true); return Grip::Bottom; }
    if (br.contains(pos)) { set(true); return Grip::Move; }
    set(false);
    return Grip::Move;
}

void CropCanvas::setStageColor(const QColor& color) {
    m_stage = color;
    update();
}

void CropCanvas::setStraightening(bool on) {
    if (m_straightening == on) return;
    m_straightening = on;
    update();
}

void CropCanvas::setViewMode(int mode) {
    if (m_viewMode == mode) return;
    m_viewMode = mode;
    m_dragging = false;
    update();
}

void CropCanvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.fillRect(rect(), m_stage.isValid() ? m_stage : palette().color(QPalette::Window).darker(115));
    const QRect dr = displayRect();
    if (m_image.isNull() || dr.isEmpty() || !m_model) return;

    // B6-05「原图」:未旋转、未裁剪的原样;「对比」:左半原图、右半编辑视图。
    const QRect area = rect().adjusted(kMargin, kMargin, -kMargin, -kMargin);
    const QSize fitted = m_image.size().scaled(area.size(), Qt::KeepAspectRatio);
    const QRect originalRect(area.center() - QPoint(fitted.width() / 2, fitted.height() / 2), fitted);
    if (m_viewMode == 0) {
        p.drawImage(originalRect, m_image);
        return;
    }

    // 朝向后预览图（rot90 + 翻转），不含校正角。
    if (m_oriented.isNull() || m_cachedRot90 != m_model->rot90() ||
        m_cachedFlipH != m_model->flipH() ||
        m_cachedFlipV != m_model->flipV()) {
        QTransform t;
        t.rotate(m_model->rot90());
        if (m_model->flipH()) t.scale(-1, 1);
        if (m_model->flipV()) t.scale(1, -1);
        m_oriented = m_image.transformed(t, Qt::SmoothTransformation);
        m_cachedRot90 = m_model->rot90();
        m_cachedFlipH = m_model->flipH();
        m_cachedFlipV = m_model->flipV();
    }

    // 角度在画布上整体旋转图层（裁剪框保持轴对齐），略放大避免角部露空。
    p.save();
    p.setClipRect(dr);
    p.translate(dr.center());
    p.rotate(m_model->angle());
    const double zoom = 1.0 + std::abs(m_model->angle()) / 100.0;
    QRect target(0, 0, int(dr.width() * zoom), int(dr.height() * zoom));
    target.moveCenter(QPoint(0, 0));
    p.drawImage(target, m_oriented);
    p.restore();

    // 裁剪框外压暗(设计 rgba(0,0,0,0.55))。
    const QRect br = boxRectInWidget();
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 140));
    p.drawRect(QRect(dr.left(), dr.top(), dr.width(), br.top() - dr.top()));
    p.drawRect(QRect(dr.left(), br.bottom(), dr.width(), dr.bottom() - br.bottom()));
    p.drawRect(QRect(dr.left(), br.top(), br.left() - dr.left(), br.height()));
    p.drawRect(QRect(br.right(), br.top(), dr.right() - br.right(), br.height()));

    // 网格:平时三分线;拖动校正角时换成 12 等分细网格。
    const int cells = m_straightening ? 12 : 3;
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, m_straightening ? 72 : 140), 1));
    for (int i = 1; i < cells; ++i) {
        const int x = br.left() + br.width() * i / cells;
        const int y = br.top()  + br.height() * i / cells;
        p.drawLine(x, br.top(), x, br.bottom());
        p.drawLine(br.left(), y, br.right(), y);
    }
    p.setPen(QPen(Qt::white, 2));
    p.drawRect(br);

    // 手柄:四角 14px 方块,四边中点 24×4 横条 / 4×24 竖条(白底 + 1px 暗描边)。
    p.setPen(QPen(QColor(0, 0, 0, 102), 1));
    p.setBrush(Qt::white);
    for (const QPoint& c : {br.topLeft(), br.topRight(), br.bottomLeft(), br.bottomRight()})
        p.drawRect(QRect(c.x() - 7, c.y() - 7, 14, 14));
    const QPoint mid = br.center();
    p.drawRect(QRect(mid.x() - 12, br.top() - 2, 24, 4));
    p.drawRect(QRect(mid.x() - 12, br.bottom() - 2, 24, 4));
    p.drawRect(QRect(br.left() - 2, mid.y() - 12, 4, 24));
    p.drawRect(QRect(br.right() - 2, mid.y() - 12, 4, 24));

    // 尺寸角标:框上方的深色胶囊(放不下时贴在框内左上)。
    QFont mono = font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                      QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    mono.setPixelSize(11);
    p.setFont(mono);
    const QSize px = m_model->cropPixelSize();
    const QString badge = QStringLiteral("%1 × %2 · %3").arg(px.width()).arg(px.height())
                              .arg(m_model->ratioText());
    const QFontMetrics fm(mono);
    const QSize bs(fm.horizontalAdvance(badge) + 16, fm.height() + 6);
    const bool above = br.top() - bs.height() - 8 >= 0;
    const QRect badgeRect(QPoint(br.left() + (above ? 0 : 8),
                                 above ? br.top() - bs.height() - 8 : br.top() + 8), bs);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(18, 20, 23, 224));
    p.drawRoundedRect(badgeRect, 6, 6);
    p.setPen(QColor(0xF2F2F4));
    p.drawText(badgeRect, Qt::AlignCenter, badge);

    // 校正角刻度盘:拖动角度时浮在画布底部。
    if (m_straightening) {
        const QColor accent = janus::core::chromeColor(
            janus::core::ChromeToken::OverlayAccent,
            palette().color(QPalette::Window).lightness() < 128 ? janus::plugin::ThemeMode::Dark
                                                                : janus::plugin::ThemeMode::Light);
        const QRect dial(width() / 2 - 210, height() - 18 - 40, 420, 40);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(18, 20, 23, 224));
        p.drawRoundedRect(dial, 10, 10);
        p.setPen(QPen(QColor(242, 242, 244, 128), 1));
        for (int x = dial.left() + 20; x <= dial.right() - 20; x += 12)
            p.drawLine(x, dial.top() + 8, x, dial.top() + 18);
        p.setPen(QPen(accent, 2));
        p.drawLine(dial.center().x(), dial.top() + 4, dial.center().x(), dial.top() + 20);
        QFont bold = mono;
        bold.setPixelSize(12);
        bold.setWeight(QFont::DemiBold);
        p.setFont(bold);
        p.setPen(accent);
        p.drawText(dial.adjusted(0, 16, 0, 0), Qt::AlignCenter, m_model->angleText());
    }

    if (m_viewMode == 1) {
        // 对比:左半换成原图(同一画布区域),中缝白线。
        p.save();
        p.setClipRect(QRect(0, 0, width() / 2, height()));
        p.fillRect(rect(), m_stage.isValid() ? m_stage : palette().color(QPalette::Window).darker(115));
        p.drawImage(originalRect, m_image);
        p.restore();
        p.fillRect(QRect(width() / 2 - 1, 0, 2, height()), Qt::white);
    }
}

void CropCanvas::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || m_viewMode == 0) return;
    bool hit = false;
    m_grip = gripAt(e->pos(), &hit);
    if (hit) {
        m_dragging = true;
        m_last = e->pos();
        emit dragStarted();   // 仅命中抓手才进入撤销压栈流程
    }
}

void CropCanvas::mouseMoveEvent(QMouseEvent* e) {
    if (!m_dragging || !m_model || m_viewMode == 0) return;
    const QRect dr = displayRect();
    if (dr.isEmpty()) return;
    const double dx = double(e->pos().x() - m_last.x()) / dr.width();
    const double dy = double(e->pos().y() - m_last.y()) / dr.height();
    m_model->dragBy(m_grip, QPointF(dx, dy));
    m_last = e->pos();
    update();
    emit boxChanged();
}

void CropCanvas::mouseReleaseEvent(QMouseEvent*) { m_dragging = false; }

// ============================== CropRotateDialog ==============================

QPushButton* CropRotateDialog::makeRatioCell(const QString& text, const QString& objectName) {
    auto* b = new janus::ui::EditCard(text, this);
    b->setObjectName(objectName);
    b->setMinimumCardHeight(34);
    m_ratioGrp->addButton(b);
    return b;
}

CropRotateDialog::CropRotateDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("cropRotateDialog"));
    setWindowTitle(qtTrId("裁剪 / 旋转"));
    janus::ui::fitDialogToScreen(this, QSize(1280, 820), QSize(1000, 640));
    m_model.setImageSize(source.size());

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, /*stretch=*/1);

    // 左：画布(舞台色底,左上对比胶囊)。
    m_canvas = new CropCanvas(&m_model, this);
    m_canvas->setImage(source);
    m_canvas->setStageColor(janus::core::tokenColor(
        janus::plugin::ThemeToken::Stage,
        palette().color(QPalette::Window).lightness() < 128 ? janus::plugin::ThemeMode::Dark
                                                            : janus::plugin::ThemeMode::Light));
    body->addWidget(m_canvas, /*stretch=*/1);
    m_compare = new janus::ui::CompareSegment(
        {QStringLiteral("cropViewBefore"), QStringLiteral("cropViewCompare"),
         QStringLiteral("cropViewAfter")}, m_canvas);
    connect(m_compare, &janus::ui::CompareSegment::currentChanged, m_canvas,
            &CropCanvas::setViewMode);

    // 右：360px 参数栏。
    m_panel = new janus::ui::EditPanel(this);
    m_panel->setFixedWidth(360);
    m_panel->setHeader(qtTrId("裁剪 / 旋转"));
    body->addWidget(m_panel);
    const auto section = [this](const QString& title) {
        auto* s = new janus::ui::EditSection(title, m_panel);
        s->setCollapsible(true);
        m_panel->addSection(s);
        return s;
    };

    // —— 比例:3×3 卡片 ——
    auto* ratioSec = section(qtTrId("比例"));
    m_ratioGrp = new QButtonGroup(this);
    m_ratioGrp->setExclusive(true);
    auto* grid = new QGridLayout;
    grid->setSpacing(6);
    struct Cell { QString text, name; };
    const Cell cells[] = {
        {qtTrId("自由"), QStringLiteral("cropRatioFree")},
        {QStringLiteral("1:1"),  QStringLiteral("cropRatio11")},
        {QStringLiteral("4:3"),  QStringLiteral("cropRatio43")},
        {QStringLiteral("3:2"),  QStringLiteral("cropRatio32")},
        {QStringLiteral("16:9"), QStringLiteral("cropRatio169")},
        {QStringLiteral("4:5"),  QStringLiteral("cropRatio45")},
        {QStringLiteral("9:16"), QStringLiteral("cropRatio916")},
        {qtTrId("原始"), QStringLiteral("cropRatioOrig")},
        {qtTrId("锁定当前"), QStringLiteral("cropRatioLock")},
    };
    int idx = 0;
    for (const Cell& c : cells) {
        auto* b = makeRatioCell(c.text, c.name);
        grid->addWidget(b, idx / 3, idx % 3);
        ++idx;
    }
    ratioSec->addRow(QString(), grid);

    connect(m_ratioGrp, &QButtonGroup::buttonClicked, this, [this](QAbstractButton* btn) {
        pushUndo();
        const QString n = btn->objectName();
        if      (n == QLatin1String("cropRatioFree")) m_model.setFreeRatio();
        else if (n == QLatin1String("cropRatio11"))   m_model.setFixedRatio(1.0);
        else if (n == QLatin1String("cropRatio43"))   m_model.setFixedRatio(4.0 / 3.0);
        else if (n == QLatin1String("cropRatio32"))   m_model.setFixedRatio(3.0 / 2.0);
        else if (n == QLatin1String("cropRatio169"))  m_model.setFixedRatio(16.0 / 9.0);
        else if (n == QLatin1String("cropRatio45"))   m_model.setFixedRatio(4.0 / 5.0);
        else if (n == QLatin1String("cropRatio916"))  m_model.setFixedRatio(9.0 / 16.0);
        else if (n == QLatin1String("cropRatioOrig")) m_model.useOriginalRatio();
        else if (n == QLatin1String("cropRatioLock")) m_model.lockCurrentRatio();
        m_canvas->update();
        refreshReadouts();
    });

    // —— 拉直:±45° 双极滑杆 + 读数 + 归零 ——
    auto* straightSec = section(qtTrId("拉直"));
    auto* angle = new janus::ui::JanusSlider(Qt::Horizontal, straightSec);
    angle->setKnobStyle(janus::ui::JanusSlider::KnobStyle::Outline);
    angle->setBipolar(true);
    m_angle = angle;
    m_angle->setObjectName(QStringLiteral("cropAngle"));
    m_angle->setRange(-450, 450);   // ×10 → [-45.0, 45.0]
    m_angle->setValue(0);
    // 规则 6:「拖动角度时显示细网格;范围 ±45°」改作提示。
    m_angle->setToolTip(qtTrId("拖动时显示细网格 · 范围 ±45°"));
    m_dialVal = new QLabel(QStringLiteral("0.0°"), straightSec);
    m_dialVal->setObjectName(QStringLiteral("cropDialVal"));
    QFont mono = m_dialVal->font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                      QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    mono.setPixelSize(12);
    m_dialVal->setFont(mono);
    m_dialVal->setFixedWidth(52);
    m_dialVal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* angleReset = new QPushButton(straightSec);
    angleReset->setObjectName(QStringLiteral("cropAngleReset"));
    angleReset->setAutoDefault(false);
    angleReset->setFixedSize(30, 26);
    angleReset->setIcon(janus::ui::IconRepository::icon(
        QStringLiteral("refresh"), palette().color(QPalette::ButtonText), 14));
    angleReset->setToolTip(qtTrId("校正角重置"));
    angleReset->setAccessibleName(qtTrId("校正角重置"));
    auto* angleLay = new QHBoxLayout;
    angleLay->setSpacing(8);
    angleLay->addWidget(m_angle, 1);
    angleLay->addWidget(m_dialVal);
    angleLay->addWidget(angleReset);
    straightSec->addRow(qtTrId("角度"), angleLay, 40);
    m_angle->setAccessibleName(qtTrId("角度"));
    connect(m_angle, &QSlider::sliderPressed, this, [this] {
        pushUndo();
        m_canvas->setStraightening(true);
    });
    connect(m_angle, &QSlider::sliderReleased, this, [this] { m_canvas->setStraightening(false); });
    // 键盘方向键/PageUp/Down 步进不触发 sliderPressed,经 actionTriggered
    // 压栈(SliderMove 拖拽由 sliderPressed 覆盖;Codex review 高级项)。
    connect(m_angle, &QSlider::actionTriggered, this, [this](int action) {
        if (action != QAbstractSlider::SliderMove) pushUndo();
    });
    connect(m_angle, &QSlider::valueChanged, this, [this](int v) {
        m_model.setAngle(v / 10.0);
        m_dialVal->setText(m_model.angleText());
        m_canvas->update();
        refreshReadouts();
    });
    connect(angleReset, &QPushButton::clicked, this, [this] {
        pushUndo();   // 程序性 setValue 不触发滑杆交互信号,显式入栈
        m_angle->setValue(0);
    });

    // —— 旋转与翻转 ——
    auto* rotSec = section(qtTrId("旋转与翻转"));
    const QColor ink = palette().color(QPalette::ButtonText);
    const auto iconButton = [rotSec, ink](const QString& text, const char* icon, const char* name) {
        auto* b = new QPushButton(janus::ui::IconRepository::icon(QLatin1String(icon), ink, 13),
                                  text, rotSec);
        b->setObjectName(QLatin1String(name));
        b->setAutoDefault(false);
        return b;
    };
    auto* rotL  = iconButton(qtTrId("左转 90°"), "rotate-ccw", "cropRotL");
    auto* rotR  = iconButton(qtTrId("右转 90°"), "rotate-cw", "cropRotR");
    auto* flipH = iconButton(qtTrId("水平翻转"), "flip-h", "cropFlipH");
    auto* flipV = iconButton(qtTrId("垂直翻转"), "flip-v", "cropFlipV");
    auto* rotGrid = new QGridLayout;
    rotGrid->setSpacing(6);
    rotGrid->addWidget(rotL, 0, 0);
    rotGrid->addWidget(rotR, 0, 1);
    rotGrid->addWidget(flipH, 1, 0);
    rotGrid->addWidget(flipV, 1, 1);
    rotSec->addRow(QString(), rotGrid);
    const auto afterTransform = [this] { m_canvas->update(); refreshReadouts(); };
    connect(rotL,  &QPushButton::clicked, this, [this, afterTransform] { pushUndo(); m_model.rotateCounterClockwise(); afterTransform(); });
    connect(rotR,  &QPushButton::clicked, this, [this, afterTransform] { pushUndo(); m_model.rotateClockwise();        afterTransform(); });
    connect(flipH, &QPushButton::clicked, this, [this, afterTransform] { pushUndo(); m_model.flipHorizontal();         afterTransform(); });
    connect(flipV, &QPushButton::clicked, this, [this, afterTransform] { pushUndo(); m_model.flipVertical();           afterTransform(); });

    // —— 读数 ——
    auto* readSec = section(qtTrId("读数"));
    const auto addKv = [readSec, mono](const QString& key, QLabel*& val, const QString& name) {
        val = new QLabel(readSec);
        val->setObjectName(name);
        val->setFont(mono);
        val->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        readSec->addRow(key, val, 72);
    };
    addKv(qtTrId("裁剪区域"), m_kvArea,  QStringLiteral("cropKvArea"));
    addKv(qtTrId("比例"),     m_kvRatio, QStringLiteral("cropKvRatio"));
    addKv(qtTrId("校正角"),   m_kvAngle, QStringLiteral("cropKvAngle"));
    addKv(qtTrId("占原图"),   m_kvPct,   QStringLiteral("cropKvPct"));

    // —— 统一底栏 ——
    auto* footer = new janus::ui::EditFooter(this);
    root->addWidget(footer);
    QPushButton* undoBtn = footer->undoButton();
    undoBtn->setObjectName(QStringLiteral("cropUndo"));
    undoBtn->setShortcut(QKeySequence::Undo);
    QPushButton* redoBtn = footer->redoButton();
    redoBtn->setObjectName(QStringLiteral("cropRedo"));
    redoBtn->setShortcut(QKeySequence::Redo);
    connect(undoBtn, &QPushButton::clicked, this, [this] { undoStep(); });
    connect(redoBtn, &QPushButton::clicked, this, [this] { redoStep(); });
    QPushButton* resetAll = footer->resetButton();
    resetAll->setObjectName(QStringLiteral("cropResetAll"));
    QPushButton* cancel = footer->cancelButton();
    cancel->setObjectName(QStringLiteral("cropCancel"));
    // B3 apply-more:应用后由插件发 save-as.requested 进入另存为流程。
    QPushButton* applySaveAs = footer->applySaveAsButton();
    applySaveAs->setObjectName(QStringLiteral("cropApplySaveAs"));
    QPushButton* apply = footer->applyButton();
    apply->setObjectName(QStringLiteral("cropApply"));
    connect(resetAll, &QPushButton::clicked, this, [this] { resetAll_impl_pushed(); });
    connect(cancel,   &QPushButton::clicked, this, &QDialog::reject);
    connect(apply,    &QPushButton::clicked, this, [this] { applyAndAccept(); });
    connect(applySaveAs, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = true;
        applyAndAccept();
    });
    connect(m_canvas, &CropCanvas::boxChanged, this, [this] {
        // 拖拽真正改变裁剪框时才把起点快照入栈(no-op 按下不污染历史)。
        if (m_pendingDrag) {
            const auto snap = *m_pendingDrag;
            // 零位移/被 clamp 的 move:模型未变,保留 pending 不入栈。
            if (!(m_model.snapshot() == snap)) {
                m_pendingDrag.reset();
                if (m_undoStack.isEmpty() || !(m_undoStack.last() == snap)) {
                    m_undoStack.push_back(snap);
                    m_redoStack.clear();
                    if (m_undoStack.size() > 64) m_undoStack.pop_front();
                }
            }
        }
        refreshReadouts();
    });
    connect(m_canvas, &CropCanvas::dragStarted, this,
            [this] { m_pendingDrag = m_model.snapshot(); });
    connect(m_canvas, &CropCanvas::dragFinished, this,
            [this] { m_pendingDrag.reset(); });   // 拖后残留不得污染后续历史

    // 初始：选中“自由”，刷新读数。
    if (auto* freeBtn = findChild<QPushButton*>(QStringLiteral("cropRatioFree")))
        freeBtn->setChecked(true);
    refreshReadouts();
}

void CropRotateDialog::setInitialState(const CropRotateModel::Snapshot& state) {
    m_model.restore(state);
    m_undoStack.clear();
    m_redoStack.clear();
    syncControlsFromModel();
    refreshReadouts();
    if (m_canvas) m_canvas->update();
}

void CropRotateDialog::refreshReadouts() {
    const QSize px = m_model.cropPixelSize();
    m_kvArea->setText(QStringLiteral("%1 × %2 px").arg(px.width()).arg(px.height()));
    m_kvRatio->setText(m_model.ratioText());
    m_kvAngle->setText(m_model.angleText());
    m_kvPct->setText(QStringLiteral("%1 %").arg(m_model.areaPercent()));
    if (m_panel) m_panel->setSub(m_model.ratioLocked() ? m_model.ratioText() : qtTrId("自由"));
}

void CropRotateDialog::pushUndo() {
    const auto snap = m_model.snapshot();
    if (!m_undoStack.isEmpty() && m_undoStack.last() == snap) return;   // no-op 不入栈
    m_undoStack.push_back(snap);
    m_redoStack.clear();
    if (m_undoStack.size() > 64) m_undoStack.pop_front();
}

void CropRotateDialog::undoStep() {
    if (m_undoStack.isEmpty()) return;
    m_redoStack.push_back(m_model.snapshot());
    m_model.restore(m_undoStack.takeLast());
    syncControlsFromModel();
}

void CropRotateDialog::redoStep() {
    if (m_redoStack.isEmpty()) return;
    m_undoStack.push_back(m_model.snapshot());
    m_model.restore(m_redoStack.takeLast());
    syncControlsFromModel();
}

// restore 后同步控件显示(角度滑杆/读数/比例组勾选;Codex review 高级项)。
void CropRotateDialog::syncControlsFromModel() {
    if (m_angle) {
        const QSignalBlocker b(m_angle);
        m_angle->setValue(int(std::lround(m_model.angle() * 10.0)));
    }
    if (m_dialVal) m_dialVal->setText(m_model.angleText());
    if (m_ratioGrp) {
        // 比例组:锁定态按 ratio 匹配预设,未锁定勾"自由";无匹配全不勾。
        struct Map { const char* name; double ratio; };
        static const Map kMap[] = {
            {"cropRatio11", 1.0},          {"cropRatio43", 4.0 / 3.0},
            {"cropRatio32", 3.0 / 2.0},    {"cropRatio169", 16.0 / 9.0},
            {"cropRatio45", 4.0 / 5.0},    {"cropRatio916", 9.0 / 16.0},
        };
        QString target;
        if (!m_model.ratioLocked()) {
            target = QStringLiteral("cropRatioFree");
        } else {
            for (const Map& m : kMap) {
                if (qAbs(m_model.ratio() - m.ratio) < 1e-6) {
                    target = QString::fromUtf8(m.name);
                    break;
                }
            }
        }
        m_ratioGrp->setExclusive(false);
        const auto buttons = m_ratioGrp->buttons();
        for (QAbstractButton* b : buttons)
            b->setChecked(!target.isEmpty() && b->objectName() == target);
        m_ratioGrp->setExclusive(true);
    }
    m_canvas->update();
    refreshReadouts();
}

void CropRotateDialog::resetAll_impl_pushed() { pushUndo(); resetAll_impl(); }

void CropRotateDialog::resetAll_impl() {
    m_model.reset();
    if (m_angle) m_angle->setValue(0);
    if (auto* freeBtn = findChild<QPushButton*>(QStringLiteral("cropRatioFree")))
        freeBtn->setChecked(true);
    if (m_dialVal) m_dialVal->setText(m_model.angleText());
    m_canvas->update();
    refreshReadouts();
}

void CropRotateDialog::applyAndAccept() {
    accept();
}

}  // namespace geometry
