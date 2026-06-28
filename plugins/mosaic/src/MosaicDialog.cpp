#include "MosaicDialog.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace mosaic {

namespace {
double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }

QString strengthLabelFor(Style s) {
    if (s == Style::PixelBlock)   return QStringLiteral("块大小");
    if (s == Style::GaussianBlur) return QStringLiteral("模糊半径");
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

void MosaicCanvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), palette().color(QPalette::Window).darker(115));
    const QRect dr = displayRect();
    if (m_image.isNull() || dr.isEmpty() || !m_model) return;

    // 缩放预览图上合成各选区效果（选区归一化，直接作用于缩放图，所见即所得）。
    const QImage scaled = m_image.scaled(dr.size(), Qt::IgnoreAspectRatio,
                                         Qt::SmoothTransformation);
    p.drawImage(dr.topLeft(), m_model->compose(scaled));

    // 选区轮廓 + 序号 + 删除角标。
    const QColor accent(120, 200, 230);
    int idx = 1;
    for (const auto& r : m_model->regions()) {
        const QRect rr = regionRectInWidget(r.box);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(accent, 1.5));
        p.drawRect(rr);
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

    // 正在框选的虚线幽灵框。
    if (m_drawing) {
        const QRect g = QRect(m_drawStart, m_drawCur).normalized();
        p.setBrush(QColor(120, 200, 230, 40));
        p.setPen(QPen(accent, 1.2, Qt::DashLine));
        p.drawRect(g);
    }
}

void MosaicCanvas::mousePressEvent(QMouseEvent* e) {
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
}

void MosaicCanvas::mouseMoveEvent(QMouseEvent* e) {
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
        update();
    }
}

void MosaicCanvas::mouseReleaseEvent(QMouseEvent* e) {
    if (m_drawing && m_model) {
        m_drawing = false;
        const QPointF a = toNorm(m_drawStart), b = toNorm(e->pos());
        const QRectF box(std::min(a.x(), b.x()), std::min(a.y(), b.y()),
                         std::abs(a.x() - b.x()), std::abs(a.y() - b.y()));
        m_model->addRegion(box);   // 过小由模型拒收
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

    m_canvas = new MosaicCanvas(&m_model, this);
    m_canvas->setImage(source);
    body->addWidget(m_canvas, 1);

    auto* panel = new QVBoxLayout;
    body->addLayout(panel);

    // —— 风格 ——
    panel->addWidget(new QLabel(QStringLiteral("风格"), this));
    m_styleGrp = new QButtonGroup(this);
    m_styleGrp->setExclusive(true);
    struct Sb { QString text, name; Style style; };
    const Sb sbs[] = {
        {QStringLiteral("像素块"),   QStringLiteral("mzStylePixel"), Style::PixelBlock},
        {QStringLiteral("高斯模糊"), QStringLiteral("mzStyleBlur"),  Style::GaussianBlur},
        {QStringLiteral("黑块"),     QStringLiteral("mzStyleBlack"), Style::BlackBlock},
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

    // —— 计数 ——
    panel->addSpacing(8);
    m_count = new QLabel(this);
    m_count->setObjectName(QStringLiteral("mzCount"));
    panel->addWidget(m_count);
    panel->addWidget(new QLabel(QStringLiteral("在画布上拖拽框选打码区域；\n框内拖动可移动，点右上角 × 删除。"), this));
    panel->addStretch(1);

    // —— 页脚 ——
    auto* footer = new QHBoxLayout;
    auto* clear  = new QPushButton(QStringLiteral("清空"), this);
    clear->setObjectName(QStringLiteral("mzClear"));
    auto* cancel = new QPushButton(QStringLiteral("取消"), this);
    cancel->setObjectName(QStringLiteral("mzCancel"));
    auto* apply  = new QPushButton(QStringLiteral("应用"), this);
    apply->setObjectName(QStringLiteral("mzApply"));
    apply->setDefault(true);
    footer->addWidget(clear);
    footer->addStretch(1);
    footer->addWidget(cancel);
    footer->addWidget(apply);
    root->addLayout(footer);
    connect(clear,  &QPushButton::clicked, this, [this] { clearAll(); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(apply,  &QPushButton::clicked, this, [this] { applyAndAccept(); });
    connect(m_canvas, &MosaicCanvas::regionsChanged, this, [this] { refreshReadouts(); });

    if (auto* pix = findChild<QPushButton*>(QStringLiteral("mzStylePixel")))
        pix->setChecked(true);
    refreshReadouts();
}

void MosaicDialog::refreshReadouts() {
    m_count->setText(QStringLiteral("已标记 %1 处").arg(m_model.count()));
}

void MosaicDialog::clearAll() {
    m_model.clear();
    m_canvas->update();
    refreshReadouts();
}

void MosaicDialog::applyAndAccept() {
    m_result = m_model.compose(m_source);
    accept();
}

}  // namespace mosaic
