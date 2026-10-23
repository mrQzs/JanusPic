#include <QCoreApplication>
#include "BookInfoCard.h"

#include "DualPageController.h"

#include <QDate>
#include <QEvent>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
constexpr int kWidth = 340;
constexpr int kMarginRight = 24;
constexpr int kMarginTop = 20;
const QSize kThumb(60, 86);

QString whenText(const QDateTime& when) {
    const QDate day = when.date();
    const QString time = when.toString(QStringLiteral("HH:mm"));
    const QDate today = QDate::currentDate();
    if (day == today) return qtTrId("今天 %1").arg(time);
    if (day == today.addDays(-1)) return qtTrId("昨天 %1").arg(time);
    return QStringLiteral("%1 %2").arg(QLocale().toString(day, QLocale::ShortFormat), time);
}
}  // namespace

BookInfoCard::BookInfoCard(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("bookInfoCard"));
    setAccessibleName(qtTrId("书册信息"));
    setFixedWidth(kWidth);
    auto* col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);

    auto* head = new QHBoxLayout;
    head->setContentsMargins(14, 14, 14, 14);
    head->setSpacing(12);
    m_thumb = new QLabel(this);
    m_thumb->setObjectName(QStringLiteral("bookInfoThumb"));
    m_thumb->setFixedSize(kThumb);
    head->addWidget(m_thumb, 0, Qt::AlignTop);
    auto* text = new QVBoxLayout;
    text->setSpacing(3);
    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("bookInfoTitle"));
    m_title->setTextFormat(Qt::RichText);
    m_file = new QLabel(this);
    m_file->setObjectName(QStringLiteral("bookInfoFile"));
    m_meta = new QLabel(this);
    m_meta->setProperty("bookInfoRole", QStringLiteral("meta"));
    m_reading = new QLabel(this);
    m_reading->setProperty("bookInfoRole", QStringLiteral("meta"));
    for (QLabel* l : {m_title, m_file, m_meta, m_reading}) {
        l->setMinimumWidth(0);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        text->addWidget(l);
    }
    text->addStretch(1);
    head->addLayout(text, 1);
    col->addLayout(head);

    auto* grid = new QGridLayout;
    grid->setContentsMargins(14, 0, 14, 12);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(3);
    grid->setColumnMinimumWidth(0, 56);
    grid->setColumnStretch(1, 1);
    auto* currentKey = new QLabel(qtTrId("当前"), this);
    currentKey->setProperty("bookInfoRole", QStringLiteral("key"));
    m_current = new QLabel(this);
    m_current->setObjectName(QStringLiteral("bookInfoCurrent"));
    m_current->setProperty("bookInfoRole", QStringLiteral("value"));
    m_lastKey = new QLabel(qtTrId("上次"), this);
    m_lastKey->setProperty("bookInfoRole", QStringLiteral("key"));
    m_last = new QLabel(this);
    m_last->setObjectName(QStringLiteral("bookInfoLast"));
    m_last->setProperty("bookInfoRole", QStringLiteral("value"));
    grid->addWidget(currentKey, 0, 0);
    grid->addWidget(m_current, 0, 1);
    grid->addWidget(m_lastKey, 1, 0);
    grid->addWidget(m_last, 1, 1);
    col->addLayout(grid);

    auto* actions = new QFrame(this);
    actions->setObjectName(QStringLiteral("bookInfoActions"));
    auto* row = new QHBoxLayout(actions);
    row->setContentsMargins(14, 12, 14, 12);
    row->setSpacing(8);
    m_continue = new QPushButton(actions);
    m_continue->setObjectName(QStringLiteral("bookContinue"));
    m_read = new QPushButton(qtTrId("双页阅读"), actions);
    m_read->setObjectName(QStringLiteral("bookRead"));
    m_read->setProperty("janusPrimary", true);
    for (QPushButton* b : {m_continue, m_read}) {
        b->setCursor(Qt::PointingHandCursor);
        b->setMinimumHeight(32);
        row->addWidget(b, 1);
    }
    connect(m_continue, &QPushButton::clicked, this, [this] {
        if (m_continuePage > 0) emit continueRequested(m_continuePage);
    });
    connect(m_read, &QPushButton::clicked, this, &BookInfoCard::readRequested);
    col->addWidget(actions);

    if (parent) parent->installEventFilter(this);
    hide();
}

void BookInfoCard::present(const Info& info, const QColor& accentInk) {
    const QFileInfo fi(info.archivePath);
    const TitleParts tp = splitVolumeSuffix(fi.completeBaseName());
    QString html = tp.main.toHtmlEscaped();
    if (!tp.vol.isEmpty())
        html += QStringLiteral(" <span style=\"color:%1\">%2</span>").arg(accentInk.name(), tp.vol.toHtmlEscaped());
    m_title->setText(html);
    m_title->setAccessibleName(fi.completeBaseName());
    m_file->setText(fi.fileName());
    m_file->setToolTip(info.archivePath);
    m_meta->setText(qtTrId("%1 页 · 只读").arg(info.pageCount));
    m_reading->setText(info.readingLine);
    m_reading->setVisible(!info.readingLine.isEmpty());

    QString current = qtTrId("第 %1 / %2 页").arg(info.currentPage + 1).arg(info.pageCount);
    if (info.currentPage == 0) current += QStringLiteral(" · ") + qtTrId("封面");
    if (!info.currentSize.isEmpty())
        current += QStringLiteral(" · %1×%2").arg(info.currentSize.width()).arg(info.currentSize.height());
    m_current->setText(current);

    m_continuePage = info.lastPage > 0 && info.lastPage < info.pageCount ? info.lastPage : -1;
    const bool hasLast = m_continuePage > 0;
    m_lastKey->setVisible(hasLast);
    m_last->setVisible(hasLast);
    m_continue->setVisible(hasLast);
    if (hasLast) {
        m_last->setText(info.lastWhen.isValid()
            ? qtTrId("读到第 %1 页 · %2").arg(info.lastLabel, whenText(info.lastWhen))
            : qtTrId("读到第 %1 页").arg(info.lastLabel));
        m_continue->setText(qtTrId("从第 %1 页继续").arg(m_continuePage + 1));
    }

    // 缩略只在封面图换了 / DPR 变了时重缩(present 会随状态栏刷新反复调用)。
    const qreal dpr = devicePixelRatioF();
    if (info.cover.isNull()) {
        m_thumb->clear();
        m_coverKey = 0;
    } else if (info.cover.cacheKey() != m_coverKey || !qFuzzyCompare(dpr, m_coverDpr)) {
        const QSize px = kThumb * dpr;
        const QImage scaled = info.cover.scaled(px, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        QPixmap thumb = QPixmap::fromImage(scaled.copy(QRect(QPoint((scaled.width() - px.width()) / 2,
                                                                    (scaled.height() - px.height()) / 2), px)));
        thumb.setDevicePixelRatio(dpr);
        m_thumb->setPixmap(thumb);
        m_coverKey = info.cover.cacheKey();
        m_coverDpr = dpr;
    }
    adjustSize();
    place();
    show();
    raise();
}

void BookInfoCard::dismiss() {
    hide();
}

void BookInfoCard::place() {
    if (!parentWidget()) return;
    move(parentWidget()->width() - width() - kMarginRight, kMarginTop);
}

bool BookInfoCard::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize && !isHidden()) place();
    return QFrame::eventFilter(watched, event);
}

}  // namespace janus::ui
