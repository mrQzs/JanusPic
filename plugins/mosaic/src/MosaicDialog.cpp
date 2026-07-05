#include "MosaicDialog.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <QColorDialog>
#include <QListWidget>

#include <cmath>

namespace mosaic {

namespace {
double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }

QString strengthLabelFor(Style s) {
    if (s == Style::PixelBlock)   return QStringLiteral("块大小");
    if (s == Style::GaussianBlur) return QStringLiteral("模糊半径");
    if (s == Style::Frost)        return QStringLiteral("磨砂程度");
    return QStringLiteral("强度");
}
}  // namespace

// ============================== MosaicCanvas ==============================

MosaicCanvas::MosaicCanvas(MosaicModel* model, QWidget* parent)
    : QWidget(parent), m_model(model) {
    setObjectName(QStringLiteral("mosaicCanvas"));
    setMinimumSize(360, 300);
    setMouseTracking(true);
}

void MosaicCanvas::setImage(const QImage& img) { m_image = img; update(); }

QRect MosaicCanvas::displayRect() const {
    const QSize o = m_image.size();
    if (o.isEmpty()) return QRect();
    const int aw = width() - 2 * kMargin, ah = height() - 2 * kMargin;
    if (aw <= 0 || ah <= 0) return QRect();
    const double s = std::min(double(aw) / o.width(), double(ah) / o.height());
    const int w = int(std::lround(o.width() * s)), h = int(std::lround(o.height() * s));
    return QRect((width() - w) / 2, (height() - h) / 2, w, h);
}

QRect MosaicCanvas::regionRectInWidget(const QRectF& b) const {
    const QRect dr = displayRect();
    if (dr.isEmpty()) return QRect();
    return QRect(dr.x() + int(std::lround(b.x() * dr.width())),
                 dr.y() + int(std::lround(b.y() * dr.height())),
                 int(std::lround(b.width()  * dr.width())),
                 int(std::lround(b.height() * dr.height())));
}

QRect MosaicCanvas::deleteZone(const QRect& rr) const {
    return QRect(rr.right() - kDelete + 1, rr.top(), kDelete, kDelete);
}

QPointF MosaicCanvas::toNorm(QPoint pos) const {
    const QRect dr = displayRect();
    if (dr.isEmpty()) return QPointF();
    return QPointF(clampd(double(pos.x() - dr.x()) / dr.width(),  0.0, 1.0),
                   clampd(double(pos.y() - dr.y()) / dr.height(), 0.0, 1.0));
}

int MosaicCanvas::regionIdAt(QPoint pos, bool* onDelete) const {
    if (onDelete) *onDelete = false;
    if (!m_model) return -1;
    const auto& rs = m_model->regions();
    for (auto it = rs.crbegin(); it != rs.crend(); ++it) {   // 后绘者在上，逆序优先
        const QRect rr = regionRectInWidget(it->box);
        if (deleteZone(rr).contains(pos)) { if (onDelete) *onDelete = true; return it->id; }
        if (rr.contains(pos)) return it->id;
    }
    return -1;
}

void MosaicCanvas::setViewMode(int mode) {
    m_viewMode = qBound(0, mode, 2);
    if (m_viewMode != 2) cancelInteraction();   // 切出结果态清拖拽残态
    update();
}

void MosaicCanvas::cancelInteraction() {
    m_drawing = false;
    m_moveId = -1;
    m_strokeNorm.clear();
}

void MosaicCanvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), palette().color(QPalette::Window).darker(115));
    const QRect dr = displayRect();
    if (m_image.isNull() || dr.isEmpty() || !m_model) return;

    // 缩放预览图上合成各选区效果（选区归一化，直接作用于缩放图，所见即所得）。
    const QImage scaled = m_image.scaled(dr.size(), Qt::IgnoreAspectRatio,
                                         Qt::SmoothTransformation);
    // 片10c 三态:0 原图(纯源,不画框) / 1 对比(左原右遮,中缝) / 2 结果+交互。
    if (m_viewMode == 0) {
        p.drawImage(dr.topLeft(), scaled);
        return;
    }
    if (m_viewMode == 1) {
        QImage composite = m_model->compose(scaled);
        QPainter cp(&composite);
        const int half = composite.width() / 2;
        cp.drawImage(QRect(0, 0, half, composite.height()), scaled,
                     QRect(0, 0, half, composite.height()));
        cp.fillRect(half, 0, 1, composite.height(), QColor(255, 255, 255, 180));
        cp.end();
        p.drawImage(dr.topLeft(), composite);
        return;   // 只读查看,不画选区框/角标/笔迹
    }
    p.drawImage(dr.topLeft(), m_model->compose(scaled));

    // 选区轮廓 + 序号 + 删除角标。
    const QColor accent(120, 200, 230);
    int idx = 1;
    for (const auto& r : m_model->regions()) {
        const QRect rr = regionRectInWidget(r.box);
        p.setBrush(Qt::NoBrush);
        if (r.shape == Shape::Brush) {   // C3:半透明粗折线示意笔画
            const QRect dr = displayRect();
            QPolygonF poly;
            for (const QPointF& pt : r.strokeNorm)
                poly << QPointF(dr.left() + pt.x() * dr.width(),
                                dr.top() + pt.y() * dr.height());
            const double rw = r.radiusNorm * dr.width() * 2.0;
            QColor soft = accent; soft.setAlpha(110);
            p.setPen(QPen(soft, std::max(2.0, rw), Qt::SolidLine,
                          Qt::RoundCap, Qt::RoundJoin));
            if (poly.size() == 1)
                p.drawPoint(poly.first());
            else
                p.drawPolyline(poly);
            p.setPen(QPen(accent, 1.2, Qt::DashLine));
            p.drawRect(rr);   // 包围盒虚线(命中/删除角标参照)
        } else {
            p.setPen(QPen(accent, 1.5));
            if (r.shape == Shape::Ellipse) p.drawEllipse(rr);
            else p.drawRect(rr);
        }
        // 序号徽标。
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(20, 24, 30, 200));
        p.drawRect(QRect(rr.left(), rr.top(), 18, 16));
        p.setPen(accent);
        p.drawText(QRect(rr.left(), rr.top(), 18, 16), Qt::AlignCenter, QString::number(idx++));
        // 删除角标（圆 + ×）。
        const QRect dz = deleteZone(rr);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(20, 24, 30, 210));
        p.drawEllipse(dz);
        p.setPen(QPen(QColor(240, 245, 250), 1.5));
        const QRect x = dz.adjusted(5, 5, -5, -5);
        p.drawLine(x.topLeft(), x.bottomRight());
        p.drawLine(x.topRight(), x.bottomLeft());
    }

    // 正在框选的虚线幽灵框 / 画笔进行中的预览笔迹。
    if (m_drawing) {
        if (m_model->drawShape() == Shape::Brush) {   // C3
            const QRect dr = displayRect();
            QPolygonF poly;
            for (const QPointF& pt : m_strokeNorm)
                poly << QPointF(dr.left() + pt.x() * dr.width(),
                                dr.top() + pt.y() * dr.height());
            const double rw = m_model->imageSize().width() > 0
                ? double(m_model->brushRadiusPx())
                      / m_model->imageSize().width() * dr.width() * 2.0
                : 8.0;
            QColor soft = accent; soft.setAlpha(90);
            p.setPen(QPen(soft, std::max(2.0, rw), Qt::SolidLine,
                          Qt::RoundCap, Qt::RoundJoin));
            if (poly.size() == 1) p.drawPoint(poly.first());
            else if (poly.size() > 1) p.drawPolyline(poly);
        } else {
            const QRect g = QRect(m_drawStart, m_drawCur).normalized();
            p.setBrush(QColor(120, 200, 230, 40));
            p.setPen(QPen(accent, 1.2, Qt::DashLine));
            if (m_model->drawShape() == Shape::Ellipse) p.drawEllipse(g);
            else p.drawRect(g);
        }
    }
}

void MosaicCanvas::mousePressEvent(QMouseEvent* e) {
    if (m_viewMode != 2) return;   // 片10c:非结果态只读
    if (e->button() != Qt::LeftButton || !m_model) return;
    bool onDel = false;
    const int id = regionIdAt(e->pos(), &onDel);
    if (id != -1 && onDel) {
        m_model->removeRegion(id);
        update();
        emit regionsChanged();
        return;
    }
    if (id != -1) { m_moveId = id; m_last = e->pos(); return; }
    m_drawing = true;
    m_drawStart = m_drawCur = e->pos();
    if (m_model->drawShape() == Shape::Brush) {   // C3:起录笔画
        m_strokeNorm.clear();
        m_strokeNorm << toNorm(e->pos());
    }
}

void MosaicCanvas::mouseMoveEvent(QMouseEvent* e) {
    if (m_viewMode != 2) return;   // 片10c:非结果态只读
    if (!m_model) return;
    if (m_moveId != -1) {
        const QRect dr = displayRect();
        if (dr.isEmpty()) return;
        const double dx = double(e->pos().x() - m_last.x()) / dr.width();
        const double dy = double(e->pos().y() - m_last.y()) / dr.height();
        m_model->moveRegion(m_moveId, QPointF(dx, dy));
        m_last = e->pos();
        update();
        emit regionsChanged();
    } else if (m_drawing) {
        m_drawCur = e->pos();
        if (m_model->drawShape() == Shape::Brush) {   // C3:抽稀录点
            if ((e->pos() - m_last).manhattanLength() >= 2) {
                m_strokeNorm << toNorm(e->pos());
                m_last = e->pos();
            }
        }
        update();
    }
}

void MosaicCanvas::mouseReleaseEvent(QMouseEvent* e) {
    if (m_drawing && m_model) {
        m_drawing = false;
        if (m_model->drawShape() == Shape::Brush) {   // C3:收录笔画
            m_strokeNorm << toNorm(e->pos());
            const QRect dr = displayRect();
            const double radiusNorm = dr.width() > 0
                ? double(m_model->brushRadiusPx()) / m_model->imageSize().width()
                : 0.0;
            m_model->addBrushRegion(m_strokeNorm, radiusNorm);
            m_strokeNorm.clear();
        } else {
            const QPointF a = toNorm(m_drawStart), b = toNorm(e->pos());
            const QRectF box(std::min(a.x(), b.x()), std::min(a.y(), b.y()),
                             std::abs(a.x() - b.x()), std::abs(a.y() - b.y()));
            m_model->addRegion(box, m_model->drawShape());   // 过小由模型拒收
        }
        update();
        emit regionsChanged();
    }
    m_moveId = -1;
}

// ============================== MosaicDialog ==============================

MosaicDialog::MosaicDialog(const QImage& source, int initialStrength, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("mosaicDialog"));
    setWindowTitle(QStringLiteral("马赛克 / 打码"));
    resize(1040, 680);
    m_model.setImageSize(source.size());
    m_model.setStrength(initialStrength);   // 先定初值，滑块据此初始化，避免显示与实际不符

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    root->addLayout(body, 1);

    // 片10c:画布列 = 三态段选(原图/对比/结果)+ 画布(调色/滤镜同范式;
    // 非结果态画布只读,圈选交互仅结果态)。
    auto* canvasCol = new QVBoxLayout;
    auto* segRow = new QHBoxLayout;
    const QStringList segLabels{QStringLiteral("原图"), QStringLiteral("对比"),
                                QStringLiteral("结果")};
    const QStringList segNames{QStringLiteral("mzViewBefore"),
                               QStringLiteral("mzViewCompare"),
                               QStringLiteral("mzViewAfter")};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(segLabels[i], this);
        b->setObjectName(segNames[i]);
        b->setCheckable(true);
        b->setChecked(i == 2);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, [this, i]() {
            for (int k = 0; k < m_viewSeg.size(); ++k)
                m_viewSeg[k]->setChecked(k == i);
            if (m_canvas) m_canvas->setViewMode(i);
        });
        m_viewSeg.push_back(b);
        segRow->addWidget(b);
    }
    segRow->addStretch(1);
    canvasCol->addLayout(segRow);

    m_canvas = new MosaicCanvas(&m_model, this);
    m_canvas->setImage(source);
    canvasCol->addWidget(m_canvas, 1);
    body->addLayout(canvasCol, 1);

    auto* panel = new QVBoxLayout;
    body->addLayout(panel);

    // —— 形状(P15:矩形/椭圆;C3:画笔) ——
    panel->addWidget(new QLabel(QStringLiteral("形状"), this));
    auto* shapeRow = new QHBoxLayout;
    auto* shpRect = new QPushButton(QStringLiteral("矩形"), this);
    shpRect->setObjectName(QStringLiteral("mzShapeRect"));
    auto* shpEllipse = new QPushButton(QStringLiteral("椭圆"), this);
    shpEllipse->setObjectName(QStringLiteral("mzShapeEllipse"));
    auto* shpBrush = new QPushButton(QStringLiteral("画笔"), this);
    shpBrush->setObjectName(QStringLiteral("mzShapeBrush"));
    for (QPushButton* b : {shpRect, shpEllipse, shpBrush}) {
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        shapeRow->addWidget(b);
    }
    shpRect->setChecked(true);
    const auto checkOnly = [shpRect, shpEllipse, shpBrush](QPushButton* on) {
        for (QPushButton* b : {shpRect, shpEllipse, shpBrush})
            b->setChecked(b == on);
    };
    connect(shpRect, &QPushButton::clicked, this, [this, checkOnly, shpRect] {
        m_model.setDrawShape(Shape::Rect);
        checkOnly(shpRect);
    });
    connect(shpEllipse, &QPushButton::clicked, this,
            [this, checkOnly, shpEllipse] {
        m_model.setDrawShape(Shape::Ellipse);
        checkOnly(shpEllipse);
    });
    connect(shpBrush, &QPushButton::clicked, this, [this, checkOnly, shpBrush] {
        m_model.setDrawShape(Shape::Brush);
        checkOnly(shpBrush);
    });
    panel->addLayout(shapeRow);

    // C3 笔刷大小(像素半径,画笔形状时生效)。
    auto* brushRow = new QHBoxLayout;
    auto* brushSlider = new QSlider(Qt::Horizontal, this);
    brushSlider->setObjectName(QStringLiteral("mzBrushRadius"));
    brushSlider->setRange(4, 120);
    brushSlider->setValue(m_model.brushRadiusPx());
    auto* brushVal = new QLabel(QString::number(m_model.brushRadiusPx()), this);
    connect(brushSlider, &QSlider::valueChanged, this,
            [this, brushVal](int v) {
        m_model.setBrushRadiusPx(v);
        brushVal->setText(QString::number(v));
    });
    brushRow->addWidget(new QLabel(QStringLiteral("笔刷"), this));
    brushRow->addWidget(brushSlider, 1);
    brushRow->addWidget(brushVal);
    panel->addLayout(brushRow);
    panel->addSpacing(8);

    // —— 风格 ——
    panel->addWidget(new QLabel(QStringLiteral("风格"), this));
    m_styleGrp = new QButtonGroup(this);
    m_styleGrp->setExclusive(true);
    struct Sb { QString text, name; Style style; };
    const Sb sbs[] = {
        {QStringLiteral("像素块"),   QStringLiteral("mzStylePixel"), Style::PixelBlock},
        {QStringLiteral("高斯模糊"), QStringLiteral("mzStyleBlur"),  Style::GaussianBlur},
        {QStringLiteral("纯色"),     QStringLiteral("mzStyleSolid"), Style::SolidColor},
        {QStringLiteral("磨砂"),     QStringLiteral("mzStyleFrost"), Style::Frost},
    };
    auto* styleRow = new QHBoxLayout;
    for (const Sb& s : sbs) {
        auto* b = new QPushButton(s.text, this);
        b->setObjectName(s.name);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        m_styleGrp->addButton(b);
        styleRow->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, st = s.style] {
            m_model.setStyle(st);
            if (m_strLabel) m_strLabel->setText(strengthLabelFor(st));
            m_canvas->update();
        });
    }
    panel->addLayout(styleRow);

    // —— 强度 ——
    panel->addSpacing(8);
    m_strLabel = new QLabel(strengthLabelFor(m_model.style()), this);
    m_strLabel->setObjectName(QStringLiteral("mzStrengthLabel"));
    panel->addWidget(m_strLabel);
    m_strength = new QSlider(Qt::Horizontal, this);
    m_strength->setObjectName(QStringLiteral("mzStrength"));
    m_strength->setRange(1, 64);
    m_strength->setValue(m_model.strength());
    panel->addWidget(m_strength);
    connect(m_strength, &QSlider::valueChanged, this, [this](int v) {
        m_model.setStrength(v);
        m_canvas->update();
    });

    // —— 纯色配色(仅纯色方式相关) ——
    auto* solidBtn = new QPushButton(QStringLiteral("遮挡颜色…"), this);
    solidBtn->setObjectName(QStringLiteral("mzSolidColor"));
    solidBtn->setCursor(Qt::PointingHandCursor);
    panel->addWidget(solidBtn);
    connect(solidBtn, &QPushButton::clicked, this, [this] {
        const QColor c = QColorDialog::getColor(
            m_model.solidColor(), this, QStringLiteral("遮挡颜色"));
        if (c.isValid()) {
            m_model.setSolidColor(c);
            m_canvas->update();
        }
    });

    // —— 边缘羽化 0-40 ——
    panel->addSpacing(8);
    panel->addWidget(new QLabel(QStringLiteral("边缘羽化"), this));
    auto* feather = new QSlider(Qt::Horizontal, this);
    feather->setObjectName(QStringLiteral("mzFeather"));
    feather->setRange(0, 40);
    feather->setValue(m_model.feather());
    panel->addWidget(feather);
    connect(feather, &QSlider::valueChanged, this, [this](int v) {
        m_model.setFeather(v);
        m_canvas->update();
    });

    // —— 计数 ——
    panel->addSpacing(8);
    m_count = new QLabel(this);
    m_count->setObjectName(QStringLiteral("mzCount"));
    panel->addWidget(m_count);
    // —— 已打码区域列表(双击删除) ——
    m_regionList = new QListWidget(this);
    m_regionList->setObjectName(QStringLiteral("mzRegionList"));
    m_regionList->setMaximumHeight(140);
    m_regionList->setToolTip(QStringLiteral("双击移除该区域"));
    panel->addWidget(m_regionList);
    connect(m_regionList, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem* item) {
        const int id = item->data(Qt::UserRole).toInt();
        if (m_model.removeRegion(id)) {
            m_canvas->update();
            refreshReadouts();
            if (m_undoTimer) m_undoTimer->start();   // 片10c:删除可撤销
        }
    });

    panel->addWidget(new QLabel(QStringLiteral("在画布上拖拽框选打码区域；\n框内拖动可移动，点右上角 × 删除。"), this));
    panel->addStretch(1);

    // —— 页脚 ——
    auto* footer = new QHBoxLayout;
    // 片10c:区域级撤销/重做(设计底栏)。
    auto* undoBtn = new QPushButton(QStringLiteral("撤销"), this);
    undoBtn->setObjectName(QStringLiteral("mzUndo"));
    auto* redoBtn = new QPushButton(QStringLiteral("重做"), this);
    redoBtn->setObjectName(QStringLiteral("mzRedo"));
    for (QPushButton* b : {undoBtn, redoBtn}) b->setAutoDefault(false);
    connect(undoBtn, &QPushButton::clicked, this, [this] { undo(); });
    connect(redoBtn, &QPushButton::clicked, this, [this] { redo(); });
    footer->addWidget(undoBtn);
    footer->addWidget(redoBtn);
    auto* clear  = new QPushButton(QStringLiteral("清空"), this);
    clear->setObjectName(QStringLiteral("mzClear"));
    auto* cancel = new QPushButton(QStringLiteral("取消"), this);
    cancel->setObjectName(QStringLiteral("mzCancel"));
    // 片5 B3 铺开:应用并进入另存为流程(裁剪/调色/滤镜同范式)。
    auto* applySaveAs = new QPushButton(QStringLiteral("应用并另存为…"), this);
    applySaveAs->setObjectName(QStringLiteral("mzApplySaveAs"));
    auto* apply  = new QPushButton(QStringLiteral("应用"), this);
    apply->setObjectName(QStringLiteral("mzApply"));
    apply->setDefault(true);
    footer->addWidget(clear);
    auto* warn = new QLabel(
        QStringLiteral("遮蔽不可逆 · 导出后原信息无法恢复"), this);
    warn->setObjectName(QStringLiteral("mzWarn"));
    footer->addWidget(warn);
    footer->addStretch(1);
    footer->addWidget(cancel);
    footer->addWidget(applySaveAs);
    footer->addWidget(apply);
    root->addLayout(footer);
    connect(clear,  &QPushButton::clicked, this, [this] { clearAll(); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(apply,  &QPushButton::clicked, this, [this] {
        m_saveAsRequested = false;   // 复用防残留(Codex 片5中级项)
        applyAndAccept();
    });
    connect(applySaveAs, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = true;
        applyAndAccept();
    });
    connect(m_canvas, &MosaicCanvas::regionsChanged, this, [this] { refreshReadouts(); });

    // 片10c:区域快照防抖压栈——移动拖拽高频发 regionsChanged,
    // 200ms 收敛为一次(拖动全程只记最终态,调色/滤镜同款)。
    m_undoTimer = new QTimer(this);
    m_undoTimer->setSingleShot(true);
    m_undoTimer->setInterval(200);
    connect(m_undoTimer, &QTimer::timeout, this,
            [this] { pushUndoSnapshot(); });
    connect(m_canvas, &MosaicCanvas::regionsChanged, this,
            [this] { m_undoTimer->start(); });

    if (auto* pix = findChild<QPushButton*>(QStringLiteral("mzStylePixel")))
        pix->setChecked(true);
    refreshReadouts();
    pushUndoSnapshot();   // 初始空区域态入栈(可撤回底)
}

// 片10c:区域列表逐字段比较(Region 无 operator==)。
static bool sameRegions(const QVector<MosaicModel::Region>& a,
                        const QVector<MosaicModel::Region>& b) {
    if (a.size() != b.size()) return false;
    for (int i = 0; i < a.size(); ++i) {
        if (a[i].id != b[i].id || a[i].box != b[i].box
            || a[i].shape != b[i].shape
            || a[i].strokeNorm != b[i].strokeNorm
            || a[i].radiusNorm != b[i].radiusNorm)
            return false;
    }
    return true;
}

void MosaicDialog::pushUndoSnapshot() {
    const QVector<MosaicModel::Region> cur = m_model.regions();
    if (m_undoIndex >= 0 && m_undoIndex < m_undoStack.size()) {
        if (sameRegions(m_undoStack[m_undoIndex], cur)) return;
        m_undoStack.resize(m_undoIndex + 1);   // 截断 redo 尾
    }
    m_undoStack.push_back(cur);
    if (m_undoStack.size() > 100) m_undoStack.removeFirst();   // 上限裁最旧
    m_undoIndex = int(m_undoStack.size()) - 1;
}

void MosaicDialog::undo() {
    if (m_undoIndex <= 0) return;
    --m_undoIndex;
    m_model.setRegions(m_undoStack[m_undoIndex]);
    if (m_canvas) { m_canvas->cancelInteraction(); m_canvas->update(); }
    refreshReadouts();
}

void MosaicDialog::redo() {
    if (m_undoIndex + 1 >= m_undoStack.size()) return;
    ++m_undoIndex;
    m_model.setRegions(m_undoStack[m_undoIndex]);
    if (m_canvas) { m_canvas->cancelInteraction(); m_canvas->update(); }
    refreshReadouts();
}

void MosaicDialog::refreshReadouts() {
    m_count->setText(QStringLiteral("已标记 %1 处").arg(m_model.count()));
    // 已打码区域列表:序号 · 形状 · W×H(像素);空态占位。
    if (!m_regionList) return;
    m_regionList->clear();
    if (m_model.count() == 0) {
        auto* hint = new QListWidgetItem(
            QStringLiteral("还没有区域,在画布上拖拽创建"));
        hint->setFlags(Qt::NoItemFlags);
        m_regionList->addItem(hint);
        return;
    }
    int idx = 1;
    for (const auto& r : m_model.regions()) {
        const QRect px = m_model.pixelRectFor(r.box, m_source.size());
        auto* item = new QListWidgetItem(
            QStringLiteral("%1 · %2 · %3×%4")
                .arg(idx++)
                .arg(r.shape == Shape::Brush
                         ? QStringLiteral("画笔 · %1 点").arg(r.strokeNorm.size())
                         : (r.shape == Shape::Ellipse ? QStringLiteral("椭圆")
                                                      : QStringLiteral("矩形")))
                .arg(px.width())
                .arg(px.height()));
        item->setData(Qt::UserRole, r.id);
        m_regionList->addItem(item);
    }
}

void MosaicDialog::clearAll() {
    m_model.clear();
    m_canvas->update();
    refreshReadouts();
    pushUndoSnapshot();   // 片10c:清空本身可撤销
}

void MosaicDialog::applyAndAccept() {
    m_result = m_model.compose(m_source);
    accept();
}

}  // namespace mosaic
