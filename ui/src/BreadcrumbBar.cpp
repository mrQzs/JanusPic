#include "BreadcrumbBar.h"

#include "janus/uikit/IconRepository.h"

#include <QDir>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

#include <algorithm>

namespace janus::ui {
using namespace janus::uikit;

namespace {
QString normalizeBreadcrumbPath(const QString& dir) {
    const QString unified = QString(dir).replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (unified.startsWith(QStringLiteral("//"))
        && (unified.size() == 2 || unified.at(2) != QLatin1Char('/'))) {
        const QString tail = QDir::cleanPath(unified.mid(1));
        return tail == QStringLiteral("/") ? QStringLiteral("//") : (QLatin1Char('/') + tail);
    }
    return QDir(dir).absolutePath();
}
}  // namespace

BreadcrumbBar::BreadcrumbBar(QWidget* parent) : QWidget(parent) {
    // S-BROWSE 片2(设计 .crumb):整条=凹陷槽(sunken 底+hairline 边+
    // 圆角,QSS 段经 #fbCrumbs 命中),段为内嵌轻药丸;高 32px 档按字高派生。
    setObjectName(QStringLiteral("fbCrumbs"));
    m_layout = new QHBoxLayout(this);
    m_layout->setSpacing(1);
    applyMetrics();
}

// 复核修正(中):字号缩放(FontChange)后重算槽高与内距,存活窗口不裁切。
void BreadcrumbBar::applyMetrics() {
    const int fh = fontMetrics().height();
    setFixedHeight(std::max(28, fh * 2));
    m_layout->setContentsMargins(std::max(6, qRound(fh * 0.5)), 0,
                                 std::max(6, qRound(fh * 0.5)), 0);
}

void BreadcrumbBar::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) {
        applyMetrics();
        // 片2 复核低2:归档段图标尺寸按字高派生,字号变化须重建随动。
        if (m_archiveMode) setArchiveContext(m_path, m_arcName, m_arcInner);
    }
}

void BreadcrumbBar::setArchiveAccent(const QColor& c) {
    m_accent = c;
    // 片2 复核低2:运行期换主题色,归档态即时重染图标。
    if (m_archiveMode) setArchiveContext(m_path, m_arcName, m_arcInner);
}

void BreadcrumbBar::clearSegments() {
    while (QLayoutItem* it = m_layout->takeAt(0)) {
        if (QWidget* w = it->widget()) { w->hide(); w->setParent(nullptr); w->deleteLater(); }
        delete it;
    }
}

QToolButton* BreadcrumbBar::addSegment(const QString& text, bool current) {
    auto* btn = new QToolButton(this);
    btn->setText(text);
    btn->setAutoRaise(true);
    btn->setCursor(Qt::PointingHandCursor);
    // 段药丸(设计 .crumb-seg):hover 轻底;当前段(末段)加粗无底
    // ——样式经全局属性段(rebuildStyleSheet)命中。
    btn->setProperty("janusCrumbSeg", true);
    if (current) btn->setProperty("janusCrumbCur", true);
    m_layout->addWidget(btn);
    return btn;
}

void BreadcrumbBar::addSeparator() {
    auto* sep = new QLabel(QStringLiteral("›"), this);
    sep->setProperty("janusCrumbSep", true);   // 设计 .crumb-sep:faint
    m_layout->addWidget(sep);
}

// 磁盘段公共构建:返回段数。markLastCurrent=false 时末段不置 cur(归档态
// 磁盘部分整体非当前)。
int BreadcrumbBar::buildDiskSegments(const QString& absDir, bool markLastCurrent) {
    const bool unc = absDir.startsWith(QStringLiteral("//"));
    const QStringList parts = absDir.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    // 片2 复核低3(既有边界防御):POSIX 根「/」拆段为空——补单一根段,
    // 保「当前段唯一」契约(Windows 下 QDir::absolutePath 恒给盘符根,不达)。
    if (parts.isEmpty()) {
        QToolButton* btn = addSegment(QStringLiteral("/"), markLastCurrent);
        connect(btn, &QToolButton::clicked, this,
                [this] { emit navigate(QStringLiteral("/")); });
        return 1;
    }
    QString cum;
    for (int i = 0; i < parts.size(); ++i) {
        if (i == 0)
            cum = unc ? QStringLiteral("//") + parts[0]                       // UNC: //server
                      : parts[0].endsWith(QLatin1Char(':')) ? parts[0] + QLatin1Char('/')  // 盘符 D: → D:/
                                                            : QLatin1Char('/') + parts[0];  // POSIX 根
        else
            cum += (cum.endsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) + parts[i];

        QToolButton* btn = addSegment(
            parts[i], markLastCurrent && i == parts.size() - 1);
        const QString target = cum;
        connect(btn, &QToolButton::clicked, this, [this, target] { emit navigate(target); });

        if (i < parts.size() - 1) addSeparator();
    }
    return int(parts.size());
}

void BreadcrumbBar::setPath(const QString& dir) {
    m_path = normalizeBreadcrumbPath(dir);   // 统一为 '/' 分隔并保留 UNC 前缀
    m_archiveMode = false;               // 退归档态
    m_arcName.clear();
    m_arcInner.clear();
    clearSegments();
    buildDiskSegments(m_path, /*markLastCurrent=*/true);
    m_layout->addStretch(1);
}

void BreadcrumbBar::setArchiveContext(const QString& diskDir,
                                      const QString& archiveName,
                                      const QString& innerRel) {
    m_path = normalizeBreadcrumbPath(diskDir);
    m_archiveMode = true;                // 片2 复核低2:存参供重建随动
    m_arcName = archiveName;
    m_arcInner = innerRel;
    clearSegments();

    if (buildDiskSegments(m_path, /*markLastCurrent=*/false) > 0) addSeparator();

    // 压缩包段:i-archive 图标 + accent 着色(janusCrumbArc,QSS 接色;图标
    // 色代码级,setArchiveAccent 未喂时退 palette highlight)。
    const QStringList inner =
        innerRel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QToolButton* arcBtn = addSegment(archiveName, /*current=*/inner.isEmpty());
    arcBtn->setProperty("janusCrumbArc", true);
    const QColor accent =
        m_accent.isValid() ? m_accent : palette().color(QPalette::Link);   // accent.ink
    const int side = std::max(12, fontMetrics().height() - 4);
    arcBtn->setIcon(IconRepository::icon(QStringLiteral("archive"), accent, side));
    arcBtn->setIconSize(QSize(side, side));
    arcBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(arcBtn, &QToolButton::clicked, this,
            [this] { emit archiveNavigate(QString()); });

    // 虚拟段(压缩包内相对路径)。
    QString cumRel;
    for (int i = 0; i < inner.size(); ++i) {
        addSeparator();
        cumRel += (cumRel.isEmpty() ? QString() : QStringLiteral("/")) + inner[i];
        QToolButton* btn = addSegment(inner[i], i == inner.size() - 1);
        const QString target = cumRel;
        connect(btn, &QToolButton::clicked, this,
                [this, target] { emit archiveNavigate(target); });
    }
    m_layout->addStretch(1);
}

}  // namespace janus::ui
