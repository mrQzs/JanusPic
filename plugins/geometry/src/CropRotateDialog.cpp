#include "CropRotateDialog.h"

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

void CropCanvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), palette().color(QPalette::Window).darker(115));
    const QRect dr = displayRect();
    if (m_image.isNull() || dr.isEmpty() || !m_model) return;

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

    // 裁剪框外压暗。
    const QRect br = boxRectInWidget();
    QColor dim(0, 0, 0, 130);
    p.setPen(Qt::NoPen);
    p.setBrush(dim);
    p.drawRect(QRect(dr.left(), dr.top(), dr.width(), br.top() - dr.top()));
    p.drawRect(QRect(dr.left(), br.bottom(), dr.width(), dr.bottom() - br.bottom()));
    p.drawRect(QRect(dr.left(), br.top(), br.left() - dr.left(), br.height()));
    p.drawRect(QRect(br.right(), br.top(), dr.right() - br.right(), br.height()));

    // 三分网格 + 边框。
    QColor line(255, 255, 255, 90);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(line, 1));
    for (int i = 1; i <= 2; ++i) {
        const int x = br.left() + br.width() * i / 3;
        const int y = br.top()  + br.height() * i / 3;
        p.drawLine(x, br.top(), x, br.bottom());
        p.drawLine(br.left(), y, br.right(), y);
    }
    p.setPen(QPen(QColor(255, 255, 255, 220), 2));
    p.drawRect(br);

    // 角手柄。
    p.setBrush(QColor(255, 255, 255, 235));
    p.setPen(Qt::NoPen);
    const int hs = 7;
    for (const QPoint& c : {br.topLeft(), br.topRight(), br.bottomLeft(), br.bottomRight()})
        p.drawRect(QRect(c.x() - hs / 2, c.y() - hs / 2, hs, hs));

    // 尺寸徽标。
    const QSize px = m_model->cropPixelSize();
    const QString dimText = QStringLiteral("%1 × %2").arg(px.width()).arg(px.height());
    p.setPen(QColor(245, 247, 250));
    QFont f = p.font();
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas"),
                   QStringLiteral("Microsoft YaHei")});
    f.setPointSizeF(f.pointSizeF() + 1);
    p.setFont(f);
    p.drawText(br.adjusted(8, 6, -8, -6), Qt::AlignTop | Qt::AlignHCenter, dimText);
}

void CropCanvas::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    bool hit = false;
    m_grip = gripAt(e->pos(), &hit);
    if (hit) {
        m_dragging = true;
        m_last = e->pos();
        emit dragStarted();   // 仅命中抓手才进入撤销压栈流程
    }
}

void CropCanvas::mouseMoveEvent(QMouseEvent* e) {
    if (!m_dragging || !m_model) return;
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
    auto* b = new QPushButton(text, this);
    b->setObjectName(objectName);
    b->setCheckable(true);
    b->setCursor(Qt::PointingHandCursor);
    m_ratioGrp->addButton(b);
    return b;
}

CropRotateDialog::CropRotateDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("cropRotateDialog"));
    setWindowTitle(QStringLiteral("裁剪 / 旋转"));
    resize(1040, 680);
    m_model.setImageSize(source.size());

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    root->addLayout(body, /*stretch=*/1);

    // 左：画布。
    m_canvas = new CropCanvas(&m_model, this);
    m_canvas->setImage(source);
    body->addWidget(m_canvas, /*stretch=*/1);

    // 右：控制栏。
    auto* panel = new QVBoxLayout;
    body->addLayout(panel);

    // —— 比例网格 ——
    panel->addWidget(new QLabel(QStringLiteral("比例"), this));
    m_ratioGrp = new QButtonGroup(this);
    m_ratioGrp->setExclusive(true);
    auto* grid = new QGridLayout;
    struct Cell { QString text, name; };
    const Cell cells[] = {
        {QStringLiteral("自由"), QStringLiteral("cropRatioFree")},
        {QStringLiteral("1:1"),  QStringLiteral("cropRatio11")},
        {QStringLiteral("4:3"),  QStringLiteral("cropRatio43")},
        {QStringLiteral("3:2"),  QStringLiteral("cropRatio32")},
        {QStringLiteral("16:9"), QStringLiteral("cropRatio169")},
        {QStringLiteral("4:5"),  QStringLiteral("cropRatio45")},
        {QStringLiteral("9:16"), QStringLiteral("cropRatio916")},
        {QStringLiteral("原始"), QStringLiteral("cropRatioOrig")},
        {QStringLiteral("锁定"), QStringLiteral("cropRatioLock")},
    };
    int idx = 0;
    for (const Cell& c : cells) {
        auto* b = makeRatioCell(c.text, c.name);
        grid->addWidget(b, idx / 3, idx % 3);
        ++idx;
    }
    panel->addLayout(grid);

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

    // —— 拉直 / 旋转 ——
    panel->addSpacing(8);
    panel->addWidget(new QLabel(QStringLiteral("拉直 / 旋转"), this));
    m_dialVal = new QLabel(QStringLiteral("0.0°"), this);
    m_dialVal->setObjectName(QStringLiteral("cropDialVal"));
    m_dialVal->setAlignment(Qt::AlignCenter);
    panel->addWidget(m_dialVal);
    m_angle = new QSlider(Qt::Horizontal, this);
    m_angle->setObjectName(QStringLiteral("cropAngle"));
    m_angle->setRange(-450, 450);   // ×10 → [-45.0, 45.0]
    m_angle->setValue(0);
    panel->addWidget(m_angle);
    connect(m_angle, &QSlider::sliderPressed, this, [this] { pushUndo(); });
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
    auto* angleReset = new QPushButton(QStringLiteral("校正角重置"), this);
    angleReset->setObjectName(QStringLiteral("cropAngleReset"));
    connect(angleReset, &QPushButton::clicked, this, [this] {
        pushUndo();   // 程序性 setValue 不触发滑杆交互信号,显式入栈
        m_angle->setValue(0);
    });
    panel->addWidget(angleReset);

    auto* rotRow = new QHBoxLayout;
    auto* rotL = new QPushButton(QStringLiteral("左转 90°"), this);
    auto* rotR = new QPushButton(QStringLiteral("右转 90°"), this);
    rotL->setObjectName(QStringLiteral("cropRotL"));
    rotR->setObjectName(QStringLiteral("cropRotR"));
    rotRow->addWidget(rotL);
    rotRow->addWidget(rotR);
    panel->addLayout(rotRow);
    auto* flipRow = new QHBoxLayout;
    auto* flipH = new QPushButton(QStringLiteral("水平翻转"), this);
    auto* flipV = new QPushButton(QStringLiteral("垂直翻转"), this);
    flipH->setObjectName(QStringLiteral("cropFlipH"));
    flipV->setObjectName(QStringLiteral("cropFlipV"));
    flipRow->addWidget(flipH);
    flipRow->addWidget(flipV);
    panel->addLayout(flipRow);
    const auto afterTransform = [this] { m_canvas->update(); refreshReadouts(); };
    connect(rotL,  &QPushButton::clicked, this, [this, afterTransform] { pushUndo(); m_model.rotateCounterClockwise(); afterTransform(); });
    connect(rotR,  &QPushButton::clicked, this, [this, afterTransform] { pushUndo(); m_model.rotateClockwise();        afterTransform(); });
    connect(flipH, &QPushButton::clicked, this, [this, afterTransform] { pushUndo(); m_model.flipHorizontal();         afterTransform(); });
    connect(flipV, &QPushButton::clicked, this, [this, afterTransform] { pushUndo(); m_model.flipVertical();           afterTransform(); });

    // —— 读数 ——
    panel->addSpacing(8);
    const auto addKv = [this, panel](const QString& key, QLabel*& val, const QString& name) {
        auto* row = new QHBoxLayout;
        row->addWidget(new QLabel(key, this));
        row->addStretch(1);
        val = new QLabel(this);
        val->setObjectName(name);
        row->addWidget(val);
        panel->addLayout(row);
    };
    addKv(QStringLiteral("裁剪区域"), m_kvArea,  QStringLiteral("cropKvArea"));
    addKv(QStringLiteral("比例"),     m_kvRatio, QStringLiteral("cropKvRatio"));
    addKv(QStringLiteral("校正角"),   m_kvAngle, QStringLiteral("cropKvAngle"));
    addKv(QStringLiteral("占原图"),   m_kvPct,   QStringLiteral("cropKvPct"));
    panel->addStretch(1);

    // —— 页脚 ——
    auto* footer = new QHBoxLayout;
    auto* undoBtn = new QPushButton(QStringLiteral("撤销"), this);
    undoBtn->setObjectName(QStringLiteral("cropUndo"));
    undoBtn->setShortcut(QKeySequence::Undo);
    auto* redoBtn = new QPushButton(QStringLiteral("重做"), this);
    redoBtn->setObjectName(QStringLiteral("cropRedo"));
    redoBtn->setShortcut(QKeySequence::Redo);
    footer->addWidget(undoBtn);
    footer->addWidget(redoBtn);
    connect(undoBtn, &QPushButton::clicked, this, [this] { undoStep(); });
    connect(redoBtn, &QPushButton::clicked, this, [this] { redoStep(); });
    auto* resetAll = new QPushButton(QStringLiteral("重置全部"), this);
    resetAll->setObjectName(QStringLiteral("cropResetAll"));
    auto* cancel = new QPushButton(QStringLiteral("取消"), this);
    cancel->setObjectName(QStringLiteral("cropCancel"));
    // B3 apply-more:应用后由插件发 save-as.requested 进入另存为流程。
    auto* applySaveAs = new QPushButton(QStringLiteral("应用并另存为…"), this);
    applySaveAs->setObjectName(QStringLiteral("cropApplySaveAs"));
    auto* apply = new QPushButton(QStringLiteral("应用裁剪"), this);
    apply->setObjectName(QStringLiteral("cropApply"));
    apply->setDefault(true);
    footer->addWidget(resetAll);
    footer->addStretch(1);
    footer->addWidget(cancel);
    footer->addWidget(applySaveAs);
    footer->addWidget(apply);
    root->addLayout(footer);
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

void CropRotateDialog::refreshReadouts() {
    const QSize px = m_model.cropPixelSize();
    m_kvArea->setText(QStringLiteral("%1 × %2 px").arg(px.width()).arg(px.height()));
    m_kvRatio->setText(m_model.ratioText());
    m_kvAngle->setText(m_model.angleText());
    m_kvPct->setText(QStringLiteral("%1 %").arg(m_model.areaPercent()));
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
