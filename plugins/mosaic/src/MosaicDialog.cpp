#include <QCoreApplication>
#include "MosaicDialog.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include <QButtonGroup>
#include <QEvent>
#include <QGridLayout>
#include <QShortcut>
#include <QToolButton>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QScopeGuard>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <QPainterPath>
#include <QListWidget>
#include <cmath>

namespace mosaic {

namespace {
double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }

QString strengthLabelFor(Style s) {
    if (s == Style::PixelBlock)   return qtTrId("块大小");
    if (s == Style::GaussianBlur) return qtTrId("模糊半径");
    if (s == Style::Frost)        return qtTrId("磨砂程度");
    return qtTrId("强度");
}

QString styleName(Style s) {
    if (s == Style::PixelBlock)   return qtTrId("像素块");
    if (s == Style::GaussianBlur) return qtTrId("高斯模糊");
    if (s == Style::SolidColor)   return qtTrId("纯色");
    return qtTrId("磨砂");
}

QColor token(const QWidget*, janus::plugin::ThemeToken t) {
    return janus::uikit::tokenColor(t, janus::plugin::themeMode());
}

using janus::plugin::monoFont;

QLabel* sectionTitle(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setPixelSize(12);
    f.setWeight(QFont::DemiBold);
    l->setFont(f);
    l->setProperty("janusRole", QStringLiteral("rowDesc"));
    return l;
}

// 右栏一行:64px 标签 + 控件(与标注工作台同规格)。
QWidget* panelRow(QLabel* label, QWidget* parent, QHBoxLayout** content) {
    auto* row = new QWidget(parent);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);
    label->setParent(row);
    label->setFixedWidth(64);
    label->setProperty("janusRole", QStringLiteral("rowDesc"));
    h->addWidget(label);
    *content = h;
    return row;
}

// 风格方块里的 30px 示意图:像素块 / 模糊渐变 / 纯色 / 磨砂。
QPixmap stylePreview(Style s) {
    QImage img(30, 30, QImage::Format_ARGB32_Premultiplied);
    QPainter p(&img);
    if (s == Style::PixelBlock) {
        static const QColor cells[] = {QColor(0x7A, 0x8C, 0xA8), QColor(0xB8, 0x9A, 0x84),
                                       QColor(0x5E, 0x6E, 0x86), QColor(0xD2, 0xB4, 0x96)};
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 3; ++x)
                p.fillRect(x * 10, y * 10, 10, 10, cells[(x + y * 2) % 4]);
    } else if (s == Style::GaussianBlur) {
        QLinearGradient g(0, 0, 30, 30);
        g.setColorAt(0, QColor(0x7A, 0x8C, 0xA8));
        g.setColorAt(1, QColor(0xD2, 0xB4, 0x96));
        p.fillRect(img.rect(), g);
    } else if (s == Style::SolidColor) {
        p.fillRect(img.rect(), QColor(0x12, 0x17, 0x22));
    } else {
        p.fillRect(img.rect(), QColor(0xC9, 0xD2, 0xDE));
        for (int y = 0; y < 30; y += 3)
            for (int x = (y / 3) % 2; x < 30; x += 4)
                p.fillRect(x, y, 2, 2, QColor(255, 255, 255, 150));
    }
    p.end();
    QImage rounded(30, 30, QImage::Format_ARGB32_Premultiplied);
    rounded.fill(Qt::transparent);
    QPainter rp(&rounded);
    rp.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, 30, 30), 4, 4);
    rp.setClipPath(clip);
    rp.drawImage(0, 0, img);
    rp.end();
    return QPixmap::fromImage(rounded);
}
}  // namespace

// ============================== MosaicCanvas ==============================

MosaicCanvas::MosaicCanvas(MosaicModel* model, QWidget* parent)
    : QWidget(parent), m_model(model) {
    setObjectName(QStringLiteral("mosaicCanvas"));
    setMinimumSize(360, 300);
    setMouseTracking(true);
}

void MosaicCanvas::setImage(const QImage& img) { m_image = img; m_scaled = {}; update(); }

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
    p.fillRect(rect(), janus::uikit::tokenColor(
                           janus::plugin::ThemeToken::Stage, janus::plugin::themeMode()));
    const QRect dr = displayRect();
    if (m_image.isNull() || dr.isEmpty() || !m_model) return;

    // 缩放预览图上合成各选区效果（选区归一化，直接作用于缩放图，所见即所得）。
    // 缩放结果按显示尺寸缓存:拖动选区时每帧只做合成,不再整图重采样。
    if (m_scaled.size() != dr.size())
        m_scaled = m_image.scaled(dr.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const QImage& scaled = m_scaled;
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

    // 选区轮廓 + 序号 + 删除角标(强调环色,随主题)。
    const QColor accent = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing,
                                                   janus::plugin::themeMode());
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
            QColor ghost = accent;
            ghost.setAlpha(40);
            p.setBrush(ghost);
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
    setWindowTitle(qtTrId("马赛克 / 打码"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    resize(1040, 680);
    m_model.setImageSize(source.size());
    m_model.setStrength(initialStrength);   // 先定初值，滑块据此初始化，避免显示与实际不符

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setSpacing(0);
    root->addLayout(body, 1);

    // B4-04:画布占满左侧(设计没有 原图 / 对比 / 结果 切换,画布始终是结果 + 交互)。
    m_canvas = new MosaicCanvas(&m_model, this);
    m_canvas->setImage(source);
    body->addWidget(m_canvas, 1);

    const auto mode = janus::plugin::themeMode();
    const QString hair = token(this, janus::plugin::ThemeToken::Hairline).name();
    const QString ring = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing, mode).name();
    const QColor ink = token(this, janus::plugin::ThemeToken::Text);

    m_panelHost = new QWidget(this);
    m_panelHost->setObjectName(QStringLiteral("mzPanel"));
    m_panelHost->setAttribute(Qt::WA_StyledBackground, true);
    m_panelHost->setFixedWidth(320);
    m_panelHost->setStyleSheet(QStringLiteral("#mzPanel{border-left:1px solid %1;}").arg(hair));
    auto* panel = new QVBoxLayout(m_panelHost);
    panel->setContentsMargins(16, 0, 16, 12);
    panel->setSpacing(10);
    body->addWidget(m_panelHost);

    // 标题行:强调色图标 + 「马赛克」(「打码后导出不可还原」由底栏警示条承担)。
    auto* head = new QHBoxLayout;
    head->setContentsMargins(0, 12, 0, 4);
    head->setSpacing(8);
    m_headIcon = new QLabel(m_panelHost);
    m_headIcon->setPixmap(janus::uikit::IconRepository::pixmap(
        QStringLiteral("mosaic"),
        janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, mode), 16));
    head->addWidget(m_headIcon);
    auto* title = new QLabel(qtTrId("马赛克"), m_panelHost);
    QFont tf = title->font();
    tf.setWeight(QFont::DemiBold);
    title->setFont(tf);
    head->addWidget(title, 1);
    panel->addLayout(head);

    panel->addWidget(sectionTitle(qtTrId("画法与风格"), m_panelHost));

    // —— 形状:矩形 / 椭圆 / 画笔(图标分段) ——
    QHBoxLayout* h = nullptr;
    QWidget* shapeRow = panelRow(new QLabel(qtTrId("形状")), m_panelHost, &h);
    h->setSpacing(0);
    struct Sh { QString text; QString name; QString icon; Shape shape; };
    const Sh shapes[] = {
        {qtTrId("矩形"), QStringLiteral("mzShapeRect"), QStringLiteral("square"), Shape::Rect},
        {qtTrId("椭圆"), QStringLiteral("mzShapeEllipse"), QStringLiteral("circle"), Shape::Ellipse},
        {qtTrId("画笔"), QStringLiteral("mzShapeBrush"), QStringLiteral("annotate"), Shape::Brush},
    };
    m_shapeButtons.clear();
    for (int k = 0; k < 3; ++k) {
        auto* b = new QPushButton(shapes[k].text, shapeRow);
        b->setObjectName(shapes[k].name);
        b->setCheckable(true);
        b->setAutoDefault(false);
        b->setCursor(Qt::PointingHandCursor);
        b->setProperty("mzIcon", shapes[k].icon);
        b->setIcon(janus::uikit::IconRepository::icon(shapes[k].icon, ink, 13));
        b->setProperty("janusSegment", true);
        if (k == 0) b->setProperty("janusSegmentPos", QStringLiteral("first"));
        if (k == 2) b->setProperty("janusSegmentPos", QStringLiteral("last"));
        m_shapeButtons.push_back(b);
        h->addWidget(b, 1);
    }
    m_shapeButtons[0]->setChecked(true);
    for (int k = 0; k < 3; ++k) {
        connect(m_shapeButtons[k], &QPushButton::clicked, this,
                [this, k, shape = shapes[k].shape] {
            m_model.setDrawShape(shape);
            for (int o = 0; o < m_shapeButtons.size(); ++o) m_shapeButtons[o]->setChecked(o == k);
            updateStyleRows();
        });
    }
    panel->addWidget(shapeRow);

    // —— 风格:2 × 2 方块(示意图 + 名称) ——
    QWidget* styleRow = panelRow(new QLabel(qtTrId("风格")), m_panelHost, &h);
    auto* tiles = new QGridLayout;
    tiles->setSpacing(6);
    m_styleGrp = new QButtonGroup(this);
    m_styleGrp->setExclusive(true);
    struct Sb { QString name; Style style; };
    const Sb sbs[] = {
        {QStringLiteral("mzStylePixel"), Style::PixelBlock},
        {QStringLiteral("mzStyleBlur"),  Style::GaussianBlur},
        {QStringLiteral("mzStyleSolid"), Style::SolidColor},
        {QStringLiteral("mzStyleFrost"), Style::Frost},
    };
    for (int k = 0; k < 4; ++k) {
        auto* b = new QPushButton(styleName(sbs[k].style), styleRow);
        b->setObjectName(sbs[k].name);
        b->setCheckable(true);
        b->setAutoDefault(false);
        b->setCursor(Qt::PointingHandCursor);
        b->setIcon(stylePreview(sbs[k].style));
        b->setIconSize(QSize(30, 30));
        b->setFixedHeight(52);
        b->setStyleSheet(QStringLiteral(
            "QPushButton{text-align:left;padding:0 8px;border:1px solid %1;border-radius:8px;"
            "background:transparent;}"
            "QPushButton:checked{border:2px solid %2;font-weight:600;}").arg(hair, ring));
        m_styleGrp->addButton(b);
        tiles->addWidget(b, k / 2, k % 2);
        connect(b, &QPushButton::clicked, this, [this, st = sbs[k].style] {
            m_model.setStyle(st);
            if (m_strLabel) m_strLabel->setText(strengthLabelFor(st));
            updateStyleRows();
            m_canvas->update();
        });
    }
    h->addLayout(tiles, 1);
    panel->addWidget(styleRow);

    const auto valueLabel = [](QWidget* parent) {
        auto* v = new QLabel(parent);
        v->setFont(monoFont(v->font(), 12));
        v->setFixedWidth(52);
        v->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        return v;
    };

    // —— 强度(像素块 = 块大小 / 模糊 = 模糊半径 / 磨砂 = 磨砂程度) ——
    m_strLabel = new QLabel(strengthLabelFor(m_model.style()));
    m_strLabel->setObjectName(QStringLiteral("mzStrengthLabel"));
    m_rowStrength = panelRow(m_strLabel, m_panelHost, &h);
    m_strength = new QSlider(Qt::Horizontal, m_rowStrength);
    m_strength->setObjectName(QStringLiteral("mzStrength"));
    m_strength->setRange(1, 64);
    m_strength->setValue(m_model.strength());
    h->addWidget(m_strength, 1);
    m_strValue = valueLabel(m_rowStrength);
    m_strValue->setText(QStringLiteral("%1 px").arg(m_model.strength()));
    h->addWidget(m_strValue);
    panel->addWidget(m_rowStrength);
    connect(m_strength, &QSlider::valueChanged, this, [this](int v) {
        m_model.setStrength(v);
        m_strValue->setText(QStringLiteral("%1 px").arg(v));
        m_canvas->update();
    });

    // —— 纯色:遮挡颜色 墨 / 黑 / 白 / 灰 ——
    m_rowSolid = panelRow(new QLabel(qtTrId("遮挡颜色")), m_panelHost, &h);
    h->setSpacing(6);
    struct Sc { QColor c; QString name; QString label; };
    const Sc solids[] = {
        {QColor(0x12, 0x17, 0x22), QStringLiteral("mzSolidInk"), qtTrId("墨")},
        {QColor(0x00, 0x00, 0x00), QStringLiteral("mzSolidBlack"), qtTrId("黑")},
        {QColor(0xFF, 0xFF, 0xFF), QStringLiteral("mzSolidWhite"), qtTrId("白")},
        {QColor(0x8A, 0x8F, 0x98), QStringLiteral("mzSolidGray"), qtTrId("灰")},
    };
    for (const Sc& s : solids) {
        auto* b = new QPushButton(m_rowSolid);
        b->setObjectName(s.name);
        b->setCheckable(true);
        b->setFixedSize(20, 20);
        b->setCursor(Qt::PointingHandCursor);
        b->setAccessibleName(s.label);
        b->setToolTip(s.label);
        b->setProperty("mzColor", s.c);
        b->setStyleSheet(QStringLiteral(
            "QPushButton{background:%1;border-radius:5px;border:1px solid rgba(0,0,0,0.18);padding:0;}"
            "QPushButton:checked{border:2px solid %2;}").arg(s.c.name(), ring));
        b->setChecked(m_model.solidColor() == s.c);
        connect(b, &QPushButton::clicked, this, [this, b, col = s.c] {
            for (QPushButton* other : m_solidSwatches) other->setChecked(other == b);
            m_model.setSolidColor(col);
            m_canvas->update();
        });
        m_solidSwatches.push_back(b);
        h->addWidget(b);
    }
    h->addStretch(1);
    panel->addWidget(m_rowSolid);

    // —— 笔刷大小(画笔形状时) ——
    m_rowBrush = panelRow(new QLabel(qtTrId("笔刷")), m_panelHost, &h);
    auto* brushSlider = new QSlider(Qt::Horizontal, m_rowBrush);
    brushSlider->setObjectName(QStringLiteral("mzBrushRadius"));
    brushSlider->setRange(4, 120);
    brushSlider->setValue(m_model.brushRadiusPx());
    brushSlider->setAccessibleName(qtTrId("笔刷"));
    h->addWidget(brushSlider, 1);
    auto* brushVal = valueLabel(m_rowBrush);
    brushVal->setText(QStringLiteral("%1 px").arg(m_model.brushRadiusPx()));
    h->addWidget(brushVal);
    connect(brushSlider, &QSlider::valueChanged, this, [this, brushVal](int v) {
        m_model.setBrushRadiusPx(v);
        brushVal->setText(QStringLiteral("%1 px").arg(v));
    });
    panel->addWidget(m_rowBrush);

    // —— 边缘羽化 0-40 ——
    QWidget* featherRow = panelRow(new QLabel(qtTrId("羽化")), m_panelHost, &h);
    auto* feather = new QSlider(Qt::Horizontal, featherRow);
    feather->setObjectName(QStringLiteral("mzFeather"));
    feather->setRange(0, 40);
    feather->setValue(m_model.feather());
    feather->setAccessibleName(qtTrId("边缘羽化"));
    h->addWidget(feather, 1);
    auto* featherVal = valueLabel(featherRow);
    featherVal->setText(QStringLiteral("%1 px").arg(m_model.feather()));
    h->addWidget(featherVal);
    connect(feather, &QSlider::valueChanged, this, [this, featherVal](int v) {
        m_model.setFeather(v);
        featherVal->setText(QStringLiteral("%1 px").arg(v));
        m_canvas->update();
    });
    panel->addWidget(featherRow);

    // —— 区域列表 ——
    auto* listHead = new QHBoxLayout;
    listHead->setContentsMargins(0, 6, 0, 0);
    listHead->addWidget(sectionTitle(qtTrId("区域列表"), m_panelHost));
    listHead->addStretch(1);
    m_count = new QLabel(m_panelHost);
    m_count->setObjectName(QStringLiteral("mzCount"));
    m_count->setProperty("janusRole", QStringLiteral("rowDesc"));
    listHead->addWidget(m_count);
    panel->addLayout(listHead);
    m_regionList = new QListWidget(m_panelHost);
    m_regionList->setObjectName(QStringLiteral("mzRegionList"));
    m_regionList->setFrameShape(QFrame::NoFrame);
    m_regionList->setToolTip(qtTrId("双击移除该区域"));
    panel->addWidget(m_regionList, 1);
    connect(m_regionList, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem* item) {
        const int id = item->data(Qt::UserRole).toInt();
        if (m_model.removeRegion(id)) {
            m_canvas->update();
            refreshReadouts();
            if (m_undoTimer) m_undoTimer->start();   // 片10c:删除可撤销
        }
    });
    m_regionEmpty = new QLabel(qtTrId("还没有区域，在画布上拖拽创建"), m_panelHost);
    m_regionEmpty->setObjectName(QStringLiteral("mzRegionEmpty"));
    m_regionEmpty->setAlignment(Qt::AlignCenter);
    m_regionEmpty->setWordWrap(true);
    m_regionEmpty->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_regionEmpty->setStyleSheet(QStringLiteral(
        "QLabel#mzRegionEmpty{border:1px dashed %1;border-radius:8px;padding:18px 10px;}")
        .arg(token(this, janus::plugin::ThemeToken::HairlineStrong).name()));
    panel->addWidget(m_regionEmpty);
    panel->addStretch(0);

    // —— 底栏 56px:撤销 / 重做 / 清除全部 · 警示条 · 取消 / 应用并另存为… / 应用 ——
    m_footHost = new QWidget(this);
    m_footHost->setObjectName(QStringLiteral("mzFooter"));
    m_footHost->setAttribute(Qt::WA_StyledBackground, true);
    m_footHost->setFixedHeight(56);
    m_footHost->setStyleSheet(QStringLiteral("#mzFooter{border-top:1px solid %1;}").arg(hair));
    auto* footer = new QHBoxLayout(m_footHost);
    footer->setContentsMargins(16, 0, 16, 0);
    footer->setSpacing(8);
    m_undoBtn = new QPushButton(qtTrId("撤销"), m_footHost);
    m_undoBtn->setObjectName(QStringLiteral("mzUndo"));
    m_undoBtn->setIcon(janus::uikit::IconRepository::icon(QStringLiteral("undo"), ink, 15));
    m_undoBtn->setToolTip(qtTrId("撤销 (Ctrl+Z)"));
    m_redoBtn = new QPushButton(qtTrId("重做"), m_footHost);
    m_redoBtn->setObjectName(QStringLiteral("mzRedo"));
    m_redoBtn->setIcon(janus::uikit::IconRepository::icon(QStringLiteral("redo"), ink, 15));
    m_redoBtn->setToolTip(qtTrId("重做 (Ctrl+Y)"));
    m_clearBtn = new QPushButton(qtTrId("清除全部"), m_footHost);
    m_clearBtn->setObjectName(QStringLiteral("mzClear"));
    m_clearBtn->setIcon(janus::uikit::IconRepository::icon(QStringLiteral("trash"), ink, 15));
    for (QPushButton* b : {m_undoBtn, m_redoBtn, m_clearBtn}) b->setAutoDefault(false);
    connect(m_undoBtn, &QPushButton::clicked, this, [this] { undo(); });
    connect(m_redoBtn, &QPushButton::clicked, this, [this] { redo(); });
    auto* undoKey = new QShortcut(QKeySequence::Undo, this);
    connect(undoKey, &QShortcut::activated, this, [this] { undo(); });
    auto* redoKey = new QShortcut(QKeySequence::Redo, this);
    connect(redoKey, &QShortcut::activated, this, [this] { redo(); });
    footer->addWidget(m_undoBtn);
    footer->addWidget(m_redoBtn);
    footer->addWidget(m_clearBtn);
    footer->addStretch(1);
    // 遮蔽不可逆:警示色胶囊(图标 + 粗体前半句)。
    const QColor warnColor = token(this, janus::plugin::ThemeToken::Warning);
    QColor warnSoft = warnColor;
    warnSoft.setAlphaF(0.12);
    m_warn = new QLabel(QStringLiteral("<b>%1</b> · %2").arg(
        qtTrId("遮蔽不可逆").toHtmlEscaped(), qtTrId("导出后原信息无法恢复").toHtmlEscaped()), m_footHost);
    m_warn->setObjectName(QStringLiteral("mzWarn"));
    m_warn->setStyleSheet(QStringLiteral(
        "QLabel#mzWarn{background:rgba(%1,%2,%3,%4);color:%5;border-radius:15px;padding:6px 12px;}")
        .arg(warnSoft.red()).arg(warnSoft.green()).arg(warnSoft.blue()).arg(warnSoft.alpha())
        .arg(warnColor.name()));
    footer->addWidget(m_warn);
    footer->addStretch(1);
    auto* cancel = new QPushButton(qtTrId("取消"), m_footHost);
    cancel->setObjectName(QStringLiteral("mzCancel"));
    // 片5 B3 铺开:应用并进入另存为流程(裁剪/调色/滤镜同范式)。
    auto* applySaveAs = new QPushButton(qtTrId("应用并另存为…"), m_footHost);
    applySaveAs->setObjectName(QStringLiteral("mzApplySaveAs"));
    auto* apply  = new QPushButton(qtTrId("应用"), m_footHost);
    apply->setObjectName(QStringLiteral("mzApply"));
    apply->setDefault(true);
    for (QPushButton* b : {cancel, applySaveAs}) b->setAutoDefault(false);
    footer->addWidget(cancel);
    footer->addWidget(applySaveAs);
    footer->addWidget(apply);
    root->addWidget(m_footHost);
    connect(m_clearBtn, &QPushButton::clicked, this, [this] { clearAll(); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(apply,  &QPushButton::clicked, this, [this] {
        m_saveAsRequested = false;   // 复用防残留(Codex 片5中级项)
        applyAndAccept();
    });
    connect(applySaveAs, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = true;
        applyAndAccept();
    });
    // 区域增删立即重建行;拖动只改坐标时(每次移动都会发)节流到 120 ms 一次,
    // 不在每个鼠标事件里重建整列带图标的行(规则 5)。
    m_listTimer = new QTimer(this);
    m_listTimer->setSingleShot(true);
    m_listTimer->setInterval(120);
    connect(m_listTimer, &QTimer::timeout, this, [this] { refreshReadouts(); });
    connect(m_canvas, &MosaicCanvas::regionsChanged, this, [this] {
        QVector<int> ids;
        for (const auto& r : m_model.regions()) ids.push_back(r.id);
        if (ids != m_listedIds) refreshReadouts();
        else m_listTimer->start();
    });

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
    updateStyleRows();
    refreshReadouts();
    pushUndoSnapshot();   // 初始空区域态入栈(可撤回底)
}

void MosaicDialog::updateStyleRows() {
    const bool solid = m_model.style() == Style::SolidColor;
    m_rowStrength->setVisible(!solid);
    m_rowSolid->setVisible(solid);
    m_rowBrush->setVisible(m_model.drawShape() == Shape::Brush);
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
    m_count->setText(qtTrId("%1 个").arg(m_model.count()));
    if (!m_regionList) return;
    // B4-04 区域行:形状图标 +「区域 N · 形状 · 风格」+ 等宽「x, y · w × h px」+ 删除钮;
    // 没有区域时换成虚线占位。
    m_regionList->clear();
    m_listedIds.clear();
    for (const auto& r : m_model.regions()) m_listedIds.push_back(r.id);
    if (m_listTimer) m_listTimer->stop();
    const bool empty = m_model.count() == 0;
    m_regionList->setVisible(!empty);
    m_regionEmpty->setVisible(empty);
    const QColor muted = token(this, janus::plugin::ThemeToken::TextMuted);
    const QColor danger = token(this, janus::plugin::ThemeToken::Danger);
    int idx = 1;
    for (const auto& r : m_model.regions()) {
        const QRect px = m_model.pixelRectFor(r.box, m_source.size());
        const QString shape = r.shape == Shape::Brush
            ? qtTrId("画笔 · %1 点").arg(r.strokeNorm.size())
            : (r.shape == Shape::Ellipse ? qtTrId("椭圆") : qtTrId("矩形"));
        const QString label = qtTrId("区域 %1 · %2 · %3")
                                  .arg(idx).arg(shape, styleName(m_model.style()));
        auto* item = new QListWidgetItem(label);
        item->setData(Qt::UserRole, r.id);
        m_regionList->addItem(item);

        auto* w = new QWidget(m_regionList);
        w->setAutoFillBackground(true);   // 盖住列表自己画的文字
        auto* row = new QHBoxLayout(w);
        row->setContentsMargins(6, 3, 2, 3);
        row->setSpacing(8);
        auto* icon = new QLabel(w);
        icon->setPixmap(janus::uikit::IconRepository::pixmap(
            r.shape == Shape::Brush ? QStringLiteral("annotate")
            : r.shape == Shape::Ellipse ? QStringLiteral("circle") : QStringLiteral("square"),
            muted, 15));
        row->addWidget(icon);
        auto* meta = new QVBoxLayout;
        meta->setSpacing(0);
        auto* name = new QLabel(label, w);
        QFont nf = name->font();
        nf.setPixelSize(12);
        name->setFont(nf);
        auto* sub = new QLabel(QStringLiteral("%1, %2 · %3 × %4 px")
                                   .arg(px.x()).arg(px.y()).arg(px.width()).arg(px.height()), w);
        sub->setFont(monoFont(sub->font(), 10));
        sub->setProperty("janusRole", QStringLiteral("rowDesc"));
        meta->addWidget(name);
        meta->addWidget(sub);
        row->addLayout(meta, 1);
        auto* del = new QToolButton(w);
        del->setObjectName(QStringLiteral("mzRegionDelete%1").arg(idx));
        del->setAutoRaise(true);
        del->setFixedSize(24, 24);
        del->setIcon(janus::uikit::IconRepository::icon(QStringLiteral("trash"), danger, 14));
        del->setToolTip(qtTrId("删除区域"));
        del->setAccessibleName(qtTrId("删除区域"));
        connect(del, &QToolButton::clicked, this, [this, id = r.id] {
            if (m_model.removeRegion(id)) {
                m_canvas->update();
                refreshReadouts();
                if (m_undoTimer) m_undoTimer->start();
            }
        });
        row->addWidget(del);
        item->setSizeHint(QSize(0, 40));
        m_regionList->setItemWidget(item, w);
        ++idx;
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

void MosaicDialog::changeEvent(QEvent* event) {
    QDialog::changeEvent(event);
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange
        || event->type() == QEvent::StyleChange) {
        applyTheme();
    }
}

void MosaicDialog::applyTheme() {
    if (m_applyingTheme) return;
    m_applyingTheme = true;
    const auto resetGuard = qScopeGuard([this] { m_applyingTheme = false; });

    const auto mode = janus::plugin::themeMode();
    const QString hair = janus::uikit::tokenColor(janus::plugin::ThemeToken::Hairline, mode).name();
    const QString hairStrong = janus::uikit::tokenColor(janus::plugin::ThemeToken::HairlineStrong, mode).name();
    const QString ring = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing, mode).name();
    const QColor ink = janus::uikit::tokenColor(janus::plugin::ThemeToken::Text, mode);

    if (m_panelHost) {
        const QString qss = QStringLiteral("#mzPanel{border-left:1px solid %1;}").arg(hair);
        if (m_panelHost->styleSheet() != qss) m_panelHost->setStyleSheet(qss);
    }
    if (m_footHost) {
        const QString qss = QStringLiteral("#mzFooter{border-top:1px solid %1;}").arg(hair);
        if (m_footHost->styleSheet() != qss) m_footHost->setStyleSheet(qss);
    }
    if (m_headIcon) {
        m_headIcon->setPixmap(janus::uikit::IconRepository::pixmap(
            QStringLiteral("mosaic"),
            janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, mode), 16));
    }
    for (QPushButton* b : std::as_const(m_shapeButtons)) {
        if (b) {
            b->setIcon(janus::uikit::IconRepository::icon(
                b->property("mzIcon").toString(), ink, 13));
        }
    }
    if (m_styleGrp) {
        const QString styleQss = QStringLiteral(
            "QPushButton{text-align:left;padding:0 8px;border:1px solid %1;border-radius:8px;"
            "background:transparent;}"
            "QPushButton:checked{border:2px solid %2;font-weight:600;}").arg(hair, ring);
        for (QAbstractButton* b : m_styleGrp->buttons()) {
            if (b && b->styleSheet() != styleQss) b->setStyleSheet(styleQss);
        }
    }
    for (QPushButton* b : std::as_const(m_solidSwatches)) {
        if (!b) continue;
        const QColor col = b->property("mzColor").value<QColor>();
        if (!col.isValid()) continue;
        const QString swatchQss = QStringLiteral(
            "QPushButton{background:%1;border-radius:5px;border:1px solid rgba(0,0,0,0.18);padding:0;}"
            "QPushButton:checked{border:2px solid %2;}").arg(col.name(), ring);
        if (b->styleSheet() != swatchQss) b->setStyleSheet(swatchQss);
    }
    if (m_regionEmpty) {
        const QString emptyQss = QStringLiteral(
            "QLabel#mzRegionEmpty{border:1px dashed %1;border-radius:8px;padding:18px 10px;}")
            .arg(hairStrong);
        if (m_regionEmpty->styleSheet() != emptyQss) m_regionEmpty->setStyleSheet(emptyQss);
    }
    if (m_undoBtn) m_undoBtn->setIcon(janus::uikit::IconRepository::icon(QStringLiteral("undo"), ink, 15));
    if (m_redoBtn) m_redoBtn->setIcon(janus::uikit::IconRepository::icon(QStringLiteral("redo"), ink, 15));
    if (m_clearBtn) m_clearBtn->setIcon(janus::uikit::IconRepository::icon(QStringLiteral("trash"), ink, 15));
    if (m_warn) {
        const QColor warnColor = janus::uikit::tokenColor(janus::plugin::ThemeToken::Warning, mode);
        QColor warnSoft = warnColor;
        warnSoft.setAlphaF(0.12);
        const QString warnQss = QStringLiteral(
            "QLabel#mzWarn{background:rgba(%1,%2,%3,%4);color:%5;border-radius:15px;padding:6px 12px;}")
            .arg(warnSoft.red()).arg(warnSoft.green()).arg(warnSoft.blue()).arg(warnSoft.alpha())
            .arg(warnColor.name());
        if (m_warn->styleSheet() != warnQss) m_warn->setStyleSheet(warnQss);
    }
    if (!m_listedIds.isEmpty()) {
        m_listedIds.clear();
        refreshReadouts();
    }
    if (m_canvas) m_canvas->update();
}

}  // namespace mosaic
