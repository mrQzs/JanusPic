#include "DualPageWindow.h"

#include "DualPageController.h"
#include "janus/core/IImageSource.h"
#include "janus/base/ConfigStore.h"

#include <QCloseEvent>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>

namespace janus::ui {

namespace {
constexpr const char* kBg = "#05070a";
constexpr const char* kAccent = "#1ca2c3";
constexpr int kGap = 14;
constexpr int kDecodeBudgetKb = 512 * 1024;     // 解码缓存上限 ~512MB
constexpr int kIdleMs = 2200;
const char* const kKeyDir = "dualPage/direction";
const char* const kKeyCover = "dualPage/coverAlone";
}  // namespace

DualPageWindow::DualPageWindow(janus::core::IImageSourceRegistry* sources, const QStringList& paths,
                               int startIndex, janus::base::IConfigStore* config, QWidget* parent)
    : QWidget(parent, Qt::Window), m_sources(sources), m_config(config), m_paths(paths) {
    setObjectName(QStringLiteral("dualPageWindow"));
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    resize(1100, 760);
    setStyleSheet(QStringLiteral("#dualPageWindow{background:%1;}").arg(QString::fromUtf8(kBg)));

    // 书名占位：取首图所在目录名（漫画一卷一目录）。
    if (!paths.isEmpty())
        m_title = QFileInfo(paths.first()).dir().dirName();

    m_decoded.setMaxCost(kDecodeBudgetKb);
    m_ctrl = new DualPageController(this);
    m_ctrl->start(paths.size(), startIndex);

    // 恢复持久化偏好（在 start 之后，避免被 start 覆盖）。
    if (m_config) {
        if (m_config->get(QString::fromUtf8(kKeyDir), QStringLiteral("ltr")).toString() == QStringLiteral("rtl"))
            m_ctrl->setDirection(ReadDir::RTL);
        const bool cover = m_config->get(QString::fromUtf8(kKeyCover), true).toBool();
        m_ctrl->setCoverAlone(cover);
    }

    m_idleTimer = new QTimer(this);
    m_idleTimer->setSingleShot(true);
    m_idleTimer->setInterval(kIdleMs);
    connect(m_idleTimer, &QTimer::timeout, this, [this] { m_idle = true; update(); });

    connect(m_ctrl, &DualPageController::changed, this, [this] { update(); });
    poke();
}

QImage DualPageWindow::decodePage(int page) {
    if (const QImage* cached = m_decoded.object(page))
        return *cached;
    QImage img;
    if (m_sources && page >= 0 && page < m_paths.size()) {
        auto stream = m_sources->open(m_paths.at(page));
        if (stream) img = stream->readFrame(0);
    }
    const int costKb = qMax(1, int(img.sizeInBytes() / 1024));
    m_decoded.insert(page, new QImage(img), costKb);
    return img;
}

QRect DualPageWindow::canvasRect() const {
    return QRect(kGap, 56, width() - 2 * kGap, height() - 56 - 44);   // 让出顶栏/底栏
}

void DualPageWindow::drawPage(QPainter& p, const QRect& cell, int page) {
    p.fillRect(cell, QColor(20, 22, 28));
    const QImage img = (page >= 0) ? decodePage(page) : QImage();
    if (img.isNull()) return;
    QSize fit = img.size();
    fit.scale(cell.size(), Qt::KeepAspectRatio);
    QRect target(QPoint(0, 0), fit);
    target.moveCenter(cell.center());
    p.drawImage(target, img);
}

void DualPageWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(QString::fromUtf8(kBg)));
    const QRect canvas = canvasRect();
    if (canvas.width() <= 0 || canvas.height() <= 0) return;
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const Spread sp = m_ctrl->currentSpread();
    if (sp.right < 0) {                                  // 单页居中
        QRect cell(0, 0, canvas.width() / 2, canvas.height());
        cell.moveCenter(canvas.center());
        drawPage(p, cell, sp.left);
    } else {                                             // 双页 + 书脊
        const int half = (canvas.width() - kGap) / 2;
        QRect leftCell(canvas.left(), canvas.top(), half, canvas.height());
        QRect rightCell(canvas.right() - half + 1, canvas.top(), half, canvas.height());
        const bool rtl = m_ctrl->direction() == ReadDir::RTL;
        drawPage(p, rtl ? rightCell : leftCell, sp.left);    // RTL：left 页摆右侧
        drawPage(p, rtl ? leftCell : rightCell, sp.right);
        p.setPen(QPen(QColor(0, 0, 0, 140), 2));
        const int mid = canvas.center().x();
        p.drawLine(mid, canvas.top(), mid, canvas.bottom());
    }

    if (m_idle) return;                                  // idle 时隐藏 chrome

    // 顶栏：书名 + 页码
    p.setPen(QColor("#e8eaee"));
    if (!m_title.isEmpty())
        p.drawText(QRect(kGap + 6, 14, width() - 2 * kGap, 28), Qt::AlignLeft | Qt::AlignVCenter, m_title);
    QString counter;
    if (sp.right < 0)
        counter = (sp.left == 0) ? QStringLiteral("封面 / %1").arg(m_ctrl->pageCount())
                                 : QStringLiteral("%1 / %2").arg(sp.left + 1).arg(m_ctrl->pageCount());
    else
        counter = QStringLiteral("%1–%2 / %3").arg(sp.left + 1).arg(sp.right + 1).arg(m_ctrl->pageCount());
    p.drawText(QRect(kGap, 14, width() - 2 * kGap - 6, 28), Qt::AlignRight | Qt::AlignVCenter, counter);

    // 底栏：进度条（方向感知）
    const int barY = height() - 26;
    const QRect track(kGap + 40, barY, width() - 2 * kGap - 80, 5);
    p.fillRect(track, QColor(255, 255, 255, 38));
    const int fillW = int(track.width() * m_ctrl->progress());
    QRect fill = (m_ctrl->direction() == ReadDir::RTL)
        ? QRect(track.right() - fillW + 1, track.top(), fillW, track.height())
        : QRect(track.left(), track.top(), fillW, track.height());
    p.fillRect(fill, QColor(QString::fromUtf8(kAccent)));
}

void DualPageWindow::turnByReadingKey(bool forward) {
    if (forward) m_ctrl->nextSpread(); else m_ctrl->prevSpread();
}

void DualPageWindow::keyPressEvent(QKeyEvent* e) {
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;
    switch (e->key()) {
        case Qt::Key_Space:
        case Qt::Key_PageDown: turnByReadingKey(true);  e->accept(); return;
        case Qt::Key_PageUp:   turnByReadingKey(false); e->accept(); return;
        case Qt::Key_Right:    turnByReadingKey(!rtl);   e->accept(); return;  // RTL：右键=上一页
        case Qt::Key_Left:     turnByReadingKey(rtl);    e->accept(); return;
        case Qt::Key_Home:     m_ctrl->goHome();         e->accept(); return;
        case Qt::Key_End:      m_ctrl->goEnd();          e->accept(); return;
        case Qt::Key_C:        m_ctrl->setCoverAlone(!m_ctrl->coverAlone()); e->accept(); return;
        case Qt::Key_D:        m_ctrl->setDirection(rtl ? ReadDir::LTR : ReadDir::RTL); e->accept(); return;
        case Qt::Key_Escape:   close();                  e->accept(); return;
        default: break;
    }
    QWidget::keyPressEvent(e);
}

void DualPageWindow::mousePressEvent(QMouseEvent* e) {
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;
    const bool rightHalf = e->pos().x() >= width() / 2;
    // 视觉右半 = 阅读“下一页”(LTR) / “上一页”(RTL)
    turnByReadingKey(rtl ? !rightHalf : rightHalf);
    QWidget::mousePressEvent(e);
}

void DualPageWindow::mouseMoveEvent(QMouseEvent* e) {
    poke();
    QWidget::mouseMoveEvent(e);
}

void DualPageWindow::closeEvent(QCloseEvent* e) {
    persist();
    QWidget::closeEvent(e);
}

void DualPageWindow::poke() {
    if (m_idle) { m_idle = false; update(); }
    if (m_idleTimer) m_idleTimer->start();
}

void DualPageWindow::persist() {
    if (!m_config) return;
    m_config->set(QString::fromUtf8(kKeyDir),
                  m_ctrl->direction() == ReadDir::RTL ? QStringLiteral("rtl") : QStringLiteral("ltr"));
    m_config->set(QString::fromUtf8(kKeyCover), m_ctrl->coverAlone());
    m_config->sync();
}

}  // namespace janus::ui
