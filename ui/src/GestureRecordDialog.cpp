#include <QCoreApplication>
#include "GestureRecordDialog.h"
#include "GestureActions.h"
#include "GestureMap.h"
#include "GestureRecognizer.h"
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
QString arrowsFor(const QString& seq) {
    QStringList parts;
    for (const QChar c : seq) {
        if (c == u'U') parts << QStringLiteral("↑");
        else if (c == u'D') parts << QStringLiteral("↓");
        else if (c == u'L') parts << QStringLiteral("←");
        else if (c == u'R') parts << QStringLiteral("→");
    }
    return parts.isEmpty() ? QStringLiteral("—")
                           : parts.join(QLatin1Char(' '));
}
}  // namespace

// 画板:左键拖画,增量识别喂宿主;简版青→品红折线(GestureOverlay 同款
// 视觉语言,无 HUD/pop)。
class RecordPad final : public QWidget {
public:
    explicit RecordPad(GestureRecordDialog* host, int minSegPx)
        : QWidget(nullptr), m_host(host), m_minSeg(minSegPx) {
        setObjectName(QStringLiteral("gestureRecPad"));
        setMinimumHeight(160);
        setCursor(Qt::CrossCursor);
    }

    // 测试缝与真鼠标共用:begin/extend/finish 链。
    void beginStroke(const QPoint& p) {
        m_pts = {p};
        m_rec.begin(p, m_minSeg);
        notify();
        update();
    }
    void extendStroke(const QPoint& p) {
        if (m_pts.isEmpty()) return;
        m_pts.append(p);
        m_rec.addPoint(p);
        notify();
        update();
    }
    void clearStroke() {
        m_pts.clear();
        m_rec = {};
        update();
    }

protected:
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) beginStroke(e->position().toPoint());
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) extendStroke(e->position().toPoint());
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        // 片4/5 复核修正(中2):最后一段可能只体现在 release 坐标(快画或
        // press 后直落远点)——补终点并通知,否则序列缺段/为空。
        if (e->button() == Qt::LeftButton && !m_pts.isEmpty())
            extendStroke(e->position().toPoint());
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(120, 128, 140), 1, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        if (m_pts.size() < 2) return;
        QLinearGradient grad(m_pts.first(), m_pts.last());
        grad.setColorAt(0.0, QColor(64, 171, 199));
        grad.setColorAt(1.0, QColor(199, 64, 143));
        QPainterPath path(m_pts.first());
        for (int i = 1; i < m_pts.size(); ++i) path.lineTo(m_pts.at(i));
        p.strokePath(path, QPen(QBrush(grad), 3.5, Qt::SolidLine,
                                Qt::RoundCap, Qt::RoundJoin));
    }

private:
    void notify() {
        // 上限截断防病态(overlay 同口径)。
        if (m_pts.size() > 4096) m_pts.removeFirst();
        if (m_host)
            m_host->onStrokeUpdated(m_rec.sequence(), m_rec.overflowed());
    }

    GestureRecognizer m_rec;
    GestureRecordDialog* m_host = nullptr;
    int m_minSeg = 40;
    QVector<QPoint> m_pts;
};

GestureRecordDialog::GestureRecordDialog(GestureMap* map, int minSegPx,
                                         QWidget* parent)
    : QDialog(parent), m_map(map), m_minSeg(minSegPx > 0 ? minSegPx : 40) {
    setWindowTitle(qtTrId("录制新手势"));
    setObjectName(QStringLiteral("gestureRecordDialog"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    auto* lay = new QVBoxLayout(this);

    m_pad = new RecordPad(this, m_minSeg);
    lay->addWidget(m_pad, 1);

    auto* row = new QHBoxLayout();
    row->addWidget(new QLabel(qtTrId("识别为"), this));
    m_seqLabel = new QLabel(QStringLiteral("—"), this);
    m_seqLabel->setObjectName(QStringLiteral("gestureRecSeq"));
    m_seqLabel->setStyleSheet(QStringLiteral("font-weight:700;"));
    row->addWidget(m_seqLabel, 1);
    auto* clearBtn = new QPushButton(qtTrId("重画"), this);
    clearBtn->setObjectName(QStringLiteral("gestureRecClear"));
    connect(clearBtn, &QPushButton::clicked, this, &GestureRecordDialog::onClear);
    row->addWidget(clearBtn);
    lay->addLayout(row);

    auto* actRow = new QHBoxLayout();
    actRow->addWidget(new QLabel(qtTrId("执行动作"), this));
    m_action = new QComboBox(this);
    m_action->setObjectName(QStringLiteral("gestureRecAction"));
    for (const auto& info : GestureActions::all())
        m_action->addItem(info.title, info.id);
    connect(m_action, &QComboBox::currentIndexChanged, this,
            [this]() { refreshConflictAndSave(); });
    actRow->addWidget(m_action, 1);
    lay->addLayout(actRow);

    m_conflict = new QLabel(this);
    m_conflict->setObjectName(QStringLiteral("gestureRecConflict"));
    m_conflict->setWordWrap(true);
    m_conflict->hide();
    lay->addWidget(m_conflict);

    auto* footRow = new QHBoxLayout();
    footRow->addStretch(1);
    auto* cancelBtn = new QPushButton(qtTrId("取消"), this);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    footRow->addWidget(cancelBtn);
    m_save = new QPushButton(qtTrId("保存手势"), this);
    m_save->setObjectName(QStringLiteral("gestureRecSave"));
    m_save->setDefault(true);
    connect(m_save, &QPushButton::clicked, this, &GestureRecordDialog::onSave);
    footRow->addWidget(m_save);
    lay->addLayout(footRow);

    refreshConflictAndSave();
    resize(420, 340);
}

void GestureRecordDialog::simulateStrokeForTest(const QVector<QPoint>& pts) {
    if (pts.isEmpty()) return;
    m_pad->beginStroke(pts.first());
    for (int i = 1; i < pts.size(); ++i) m_pad->extendStroke(pts.at(i));
}

void GestureRecordDialog::onStrokeUpdated(const QString& seq, bool overflow) {
    m_sequence = seq;
    m_overflow = overflow;
    m_seqLabel->setText(overflow ? qtTrId("过长,请重画")
                                 : arrowsFor(seq));
    refreshConflictAndSave();
}

void GestureRecordDialog::onClear() {
    m_pad->clearStroke();
    m_sequence.clear();
    m_overflow = false;
    m_seqLabel->setText(QStringLiteral("—"));
    refreshConflictAndSave();
}

void GestureRecordDialog::refreshConflictAndSave() {
    // Save 三条件(设计 T7):非空 ∧ 未 overflow ∧ 规范序列。
    const bool valid = !m_overflow
        && GestureRecognizer::isValidSequence(m_sequence);
    m_save->setEnabled(valid);
    // 占用提示:序列已有映射 → 保存=覆盖,行内明示(不弹框)。
    QString occupied;
    if (valid && m_map) occupied = m_map->actionFor(m_sequence);
    if (!occupied.isEmpty()) {
        const auto* info = GestureActions::find(occupied);
        m_conflict->setText(
            qtTrId("该手势已映射到「%1」,保存将覆盖。")
                .arg(info ? info->title : occupied));
        m_conflict->show();
    } else {
        m_conflict->hide();
    }
}

void GestureRecordDialog::onSave() {
    if (!m_map || m_overflow
        || !GestureRecognizer::isValidSequence(m_sequence))
        return;
    m_map->set(m_sequence, m_action->currentData().toString());
    accept();
}

QString GestureRecordDialog::selectedActionId() const {
    return m_action->currentData().toString();
}

}  // namespace janus::ui
