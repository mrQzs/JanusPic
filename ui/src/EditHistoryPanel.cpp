#include <QCoreApplication>
#include "EditHistoryPanel.h"

#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

namespace janus::ui {

EditHistoryPanel::EditHistoryPanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("editHistoryPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setAccessibleName(qtTrId("编辑记录"));
    const int fh = fontMetrics().height();
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* head = new QFrame(this);
    head->setObjectName(QStringLiteral("editHistoryHead"));
    auto* headRow = new QHBoxLayout(head);
    headRow->setContentsMargins(qRound(fh * 0.9), qRound(fh * 0.5), qRound(fh * 0.5), qRound(fh * 0.5));
    auto* title = new QLabel(qtTrId("编辑记录"), head);
    QFont tf = title->font();
    tf.setWeight(QFont::DemiBold);
    title->setFont(tf);
    m_file = new QLabel(head);
    m_file->setObjectName(QStringLiteral("editHistoryFile"));
    m_file->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_file->setStyleSheet(QStringLiteral("font-family:'JetBrains Mono','SF Mono',Menlo,Consolas;font-size:11px;"));
    auto* revert = new QPushButton(qtTrId("复原到原图"), head);
    revert->setObjectName(QStringLiteral("editHistoryRevert"));
    revert->setProperty("janusToolFlat", QStringLiteral("muted"));
    revert->setAutoDefault(false);
    auto* close = new QToolButton(head);
    close->setObjectName(QStringLiteral("editHistoryClose"));
    close->setText(QStringLiteral("✕"));
    close->setAutoRaise(true);
    close->setToolTip(qtTrId("关闭"));
    close->setAccessibleName(qtTrId("关闭编辑记录"));
    headRow->addWidget(title);
    headRow->addWidget(m_file, 1);
    headRow->addWidget(revert);
    headRow->addWidget(close);
    root->addWidget(head);
    connect(revert, &QPushButton::clicked, this, &EditHistoryPanel::revertRequested);
    connect(close, &QToolButton::clicked, this, &EditHistoryPanel::closeRequested);

    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    m_list = new QWidget(scroll);
    m_listLayout = new QVBoxLayout(m_list);
    m_listLayout->setContentsMargins(qRound(fh * 0.7), qRound(fh * 0.6), qRound(fh * 0.7), qRound(fh * 0.6));
    m_listLayout->setSpacing(qRound(fh * 0.45));
    m_empty = new QLabel(qtTrId("还没有编辑"), m_list);
    m_empty->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_listLayout->addWidget(m_empty);
    m_listLayout->addStretch(1);
    scroll->setWidget(m_list);
    root->addWidget(scroll, 1);

    // 设计稿底部说明:「像素级只能撤销」留在面板上(没有它不知道那张卡为什么不能调),存放位置放悬停提示。
    auto* note = new QLabel(qtTrId("标注、马赛克这类像素级操作只能撤销，不能单独重调。"), this);
    note->setObjectName(QStringLiteral("editHistoryNote"));
    note->setProperty("janusRole", QStringLiteral("rowDesc"));
    note->setWordWrap(true);
    note->setContentsMargins(qRound(fh * 0.9), qRound(fh * 0.6), qRound(fh * 0.9), qRound(fh * 0.6));
    note->setToolTip(qtTrId("记录保存在 JanusPic 自己的配置里，原文件不改。"));
    root->addWidget(note);
}

void EditHistoryPanel::setSteps(const QVector<core::EditStep>& steps, const QString& fileName,
                                const std::function<bool(int)>& adjustable,
                                const std::function<bool(int)>& missing) {
    m_file->setText(fileName);
    m_count = int(steps.size());
    // 旧卡片:除了空状态标签和末尾的伸展项都删掉重建(步骤通常只有几张)。
    while (m_listLayout->count() > 2) {
        QLayoutItem* item = m_listLayout->takeAt(1);
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    m_empty->setVisible(steps.isEmpty());
    const int fh = fontMetrics().height();
    for (int i = 0; i < steps.size(); ++i) {
        const core::EditStep& step = steps.at(i);
        const bool raster = step.kind == core::EditStep::Kind::Raster;
        const bool canAdjust = adjustable && adjustable(i);
        const bool absent = missing && missing(i);
        auto* card = new QFrame(m_list);
        card->setObjectName(QStringLiteral("editStep%1").arg(i));
        card->setProperty("janusEditStep", absent ? QStringLiteral("missing")
                                          : (raster || !step.enabled) ? QStringLiteral("dim")
                                                                     : QStringLiteral("on"));
        card->setAttribute(Qt::WA_StyledBackground, true);
        card->setFocusPolicy(Qt::StrongFocus);
        card->setProperty("editStepIndex", i);
        card->setProperty("editStepEnabled", step.enabled);
        card->installEventFilter(this);
        auto* col = new QVBoxLayout(card);
        col->setContentsMargins(qRound(fh * 0.7), qRound(fh * 0.55), qRound(fh * 0.7), qRound(fh * 0.55));
        col->setSpacing(2);
        auto* row = new QHBoxLayout;
        row->setSpacing(qRound(fh * 0.45));
        auto* number = new QLabel(QString::number(i + 1), card);
        number->setObjectName(QStringLiteral("editStepNumber"));
        number->setAlignment(Qt::AlignCenter);
        number->setFixedSize(qRound(fh * 1.15), qRound(fh * 1.15));
        auto* name = new QLabel(step.title.isEmpty() ? step.opId : step.title, card);
        QFont nf = name->font();
        nf.setWeight(QFont::DemiBold);
        name->setFont(nf);
        row->addWidget(number);
        row->addWidget(name, 1);
        if (canAdjust) {
            auto* adjust = new QPushButton(qtTrId("调整…"), card);
            adjust->setObjectName(QStringLiteral("editStepAdjust%1").arg(i));
            adjust->setProperty("janusToolFlat", QStringLiteral("accent"));
            adjust->setAutoDefault(false);
            adjust->setAccessibleName(qtTrId("调整第 %1 步").arg(i + 1));
            connect(adjust, &QPushButton::clicked, this, [this, i] { emit adjustRequested(i); });
            row->addWidget(adjust);
        }
        col->addLayout(row);
        QString detail = raster ? qtTrId("像素级操作，只能整体撤销") : step.detail;
        if (absent) detail = qtTrId("所需插件未启用");
        else if (!step.enabled) detail = qtTrId("已停用 · %1").arg(step.detail);
        if (!detail.isEmpty()) {
            auto* sub = new QLabel(detail, card);
            sub->setProperty("janusRole", QStringLiteral("rowDesc"));
            sub->setWordWrap(true);
            sub->setContentsMargins(qRound(fh * 1.6), 0, 0, 0);
            col->addWidget(sub);
        }
        card->setAccessibleName(qtTrId("第 %1 步，%2，%3").arg(i + 1).arg(name->text(), detail));
        m_listLayout->insertWidget(1 + i, card);
    }
}

bool EditHistoryPanel::eventFilter(QObject* watched, QEvent* event) {
    auto* card = qobject_cast<QWidget*>(watched);
    const QVariant indexValue = card ? card->property("editStepIndex") : QVariant();
    if (!indexValue.isValid()) return QFrame::eventFilter(watched, event);
    const int index = indexValue.toInt();
    if (event->type() == QEvent::ContextMenu) {
        QMenu menu(this);
        const bool enabled = card->property("editStepEnabled").toBool();
        QAction* toggle = menu.addAction(enabled ? qtTrId("停用这一步") : qtTrId("启用这一步"));
        QAction* remove = menu.addAction(qtTrId("删除这一步"));
        QAction* chosen = menu.exec(static_cast<QContextMenuEvent*>(event)->globalPos());
        if (chosen == toggle) emit toggleRequested(index);
        else if (chosen == remove) emit deleteRequested(index);
        return true;
    }
    if (event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Delete) { emit deleteRequested(index); return true; }
        if (key == Qt::Key_Space) { emit toggleRequested(index); return true; }
        if (key == Qt::Key_Return || key == Qt::Key_Enter) { emit adjustRequested(index); return true; }
    }
    if (event->type() == QEvent::MouseButtonDblClick) {
        emit adjustRequested(index);
        return true;
    }
    return QFrame::eventFilter(watched, event);
}

}  // namespace janus::ui
