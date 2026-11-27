#include "LibraryFilterBar.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QPushButton>
#include <QSignalBlocker>

namespace janus::ui {

LibraryFilterBar::LibraryFilterBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("fbLibraryFilterBar"));
    setAttribute(Qt::WA_StyledBackground, true);

    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(12, 5, 12, 5);
    lay->setSpacing(6);

    m_rating = new QComboBox(this);
    m_rating->setObjectName(QStringLiteral("fbFilterRating"));
    m_rating->setAccessibleName(qtTrId("按最低评分筛选"));
    m_rating->addItem(qtTrId("任意评分"), 0);
    for (int i = 1; i <= 5; ++i)
        m_rating->addItem(qtTrId("%1★ 及以上").arg(i), i);
    lay->addWidget(m_rating);

    m_verdict = new QComboBox(this);
    m_verdict->setObjectName(QStringLiteral("fbFilterVerdict"));
    m_verdict->setAccessibleName(qtTrId("按选片裁决筛选"));
    m_verdict->addItem(qtTrId("任意裁决"), -1);
    m_verdict->addItem(qtTrId("已采用"), 1);
    m_verdict->addItem(qtTrId("已淘汰"), 2);
    m_verdict->addItem(qtTrId("未裁决"), 0);
    lay->addWidget(m_verdict);

    m_format = new QComboBox(this);
    m_format->setObjectName(QStringLiteral("fbFilterFormat"));
    m_format->setAccessibleName(qtTrId("按格式筛选"));
    m_format->addItem(qtTrId("全部格式"), QString());
    m_format->addItem(QStringLiteral("JPG"), QStringLiteral("JPG"));
    m_format->addItem(QStringLiteral("PNG"), QStringLiteral("PNG"));
    m_format->addItem(QStringLiteral("RAW"), QStringLiteral("RAW"));
    m_format->addItem(QStringLiteral("WEBP"), QStringLiteral("WEBP"));
    m_format->addItem(QStringLiteral("HEIF"), QStringLiteral("HEIF"));
    m_format->addItem(QStringLiteral("PSD"), QStringLiteral("PSD"));
    m_format->addItem(QStringLiteral("EXR"), QStringLiteral("EXR"));
    lay->addWidget(m_format);

    m_keyword = new QComboBox(this);
    m_keyword->setObjectName(QStringLiteral("fbFilterKeyword"));
    m_keyword->setAccessibleName(qtTrId("按关键词筛选"));
    m_keyword->setMinimumWidth(110);
    m_keyword->addItem(qtTrId("全部关键词"), qint64(0));
    lay->addWidget(m_keyword);

    lay->addStretch(1);

    m_savedViews = new QComboBox(this);
    m_savedViews->setObjectName(QStringLiteral("fbSavedViews"));
    m_savedViews->setAccessibleName(qtTrId("已保存的筛选视图"));
    m_savedViews->setMinimumWidth(120);
    m_savedViews->addItem(qtTrId("保存视图…"), qint64(0));
    lay->addWidget(m_savedViews);

    m_saveBtn = new QPushButton(qtTrId("保存视图"), this);
    m_saveBtn->setObjectName(QStringLiteral("fbSaveViewBtn"));
    m_saveBtn->setAutoDefault(false);
    lay->addWidget(m_saveBtn);

    m_deleteViewBtn = new QPushButton(qtTrId("删除视图"), this);
    m_deleteViewBtn->setObjectName(QStringLiteral("fbDeleteViewBtn"));
    m_deleteViewBtn->setAutoDefault(false);
    m_deleteViewBtn->setEnabled(false);
    lay->addWidget(m_deleteViewBtn);

    m_resetBtn = new QPushButton(qtTrId("重置"), this);
    m_resetBtn->setObjectName(QStringLiteral("fbFilterResetBtn"));
    m_resetBtn->setAutoDefault(false);
    lay->addWidget(m_resetBtn);

    auto onCombo = [this](int) {
        if (m_updating) return;
        {
            const QSignalBlocker b(m_savedViews);
            m_savedViews->setCurrentIndex(0);
            m_deleteViewBtn->setEnabled(false);
        }
        emitCurrentFilter();
    };
    connect(m_rating, qOverload<int>(&QComboBox::currentIndexChanged), this, onCombo);
    connect(m_verdict, qOverload<int>(&QComboBox::currentIndexChanged), this, onCombo);
    connect(m_format, qOverload<int>(&QComboBox::currentIndexChanged), this, onCombo);
    connect(m_keyword, qOverload<int>(&QComboBox::currentIndexChanged), this, onCombo);

    connect(m_savedViews, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_updating) return;
        const qint64 vid = selectedSavedViewId();
        m_deleteViewBtn->setEnabled(vid > 0);
        if (vid <= 0) return;
        for (const auto& v : m_views) {
            if (v.id == vid) {
                setFilter(v.filter);
                emit filterChanged(v.filter);
                break;
            }
        }
    });
    connect(m_saveBtn, &QPushButton::clicked, this, [this] {
        emit saveViewRequested(currentFilter());
    });
    connect(m_deleteViewBtn, &QPushButton::clicked, this, [this] {
        const qint64 vid = selectedSavedViewId();
        if (vid > 0) emit deleteSavedViewRequested(vid);
    });
    connect(m_resetBtn, &QPushButton::clicked, this, [this] {
        setFilter({});
        {
            const QSignalBlocker b(m_savedViews);
            m_savedViews->setCurrentIndex(0);
            m_deleteViewBtn->setEnabled(false);
        }
        emit resetRequested();
    });
}

void LibraryFilterBar::setKeywords(const QVector<janus::core::KeywordNode>& nodes) {
    const qint64 prev = m_keyword->currentData().toLongLong();
    const QSignalBlocker blocker(m_keyword);
    m_keyword->clear();
    m_keyword->addItem(qtTrId("全部关键词"), qint64(0));
    for (const auto& n : nodes) {
        QString label = n.fullPath;
        label.replace(QLatin1Char('|'), QStringLiteral(" / "));
        m_keyword->addItem(label, n.id);
    }
    const int idx = m_keyword->findData(prev);
    m_keyword->setCurrentIndex(idx >= 0 ? idx : 0);
}

void LibraryFilterBar::setSavedViews(const QVector<janus::core::SavedView>& views) {
    m_views = views;
    const qint64 prev = selectedSavedViewId();
    const QSignalBlocker blocker(m_savedViews);
    m_savedViews->clear();
    m_savedViews->addItem(qtTrId("保存视图…"), qint64(0));
    for (const auto& v : views) m_savedViews->addItem(v.name, v.id);
    const int idx = m_savedViews->findData(prev);
    m_savedViews->setCurrentIndex(idx >= 0 ? idx : 0);
    m_deleteViewBtn->setEnabled(selectedSavedViewId() > 0);
}

void LibraryFilterBar::setFilter(const janus::core::LibraryFilter& filter) {
    m_updating = true;
    m_extraFields = {};
    m_extraFields.queryText = filter.queryText;
    m_extraFields.rootId = filter.rootId;
    if (filter.keywordIds.size() > 1) m_extraFields.keywordIds = filter.keywordIds.mid(1);
    const int rIdx = m_rating->findData(filter.minRating);
    m_rating->setCurrentIndex(rIdx >= 0 ? rIdx : 0);
    const int vIdx = m_verdict->findData(filter.verdict);
    m_verdict->setCurrentIndex(vIdx >= 0 ? vIdx : 0);
    const QString normExt = filter.extUpper.trimmed().toUpper();
    const int fIdx = m_format->findData(normExt);
    m_format->setCurrentIndex(fIdx >= 0 ? fIdx : 0);
    if (fIdx < 0 && !normExt.isEmpty()) m_extraFields.extUpper = normExt;
    const qint64 kwId = filter.keywordIds.isEmpty() ? 0 : filter.keywordIds.first();
    const int kIdx = m_keyword->findData(kwId);
    m_keyword->setCurrentIndex(kIdx >= 0 ? kIdx : 0);
    if (filter.isEmpty() && m_savedViews) {
        const QSignalBlocker blocker(m_savedViews);
        m_savedViews->setCurrentIndex(0);
        if (m_deleteViewBtn) m_deleteViewBtn->setEnabled(false);
    }
    m_updating = false;
}

janus::core::LibraryFilter LibraryFilterBar::currentFilter() const {
    janus::core::LibraryFilter f;
    f.minRating = m_rating->currentData().toInt();
    f.verdict = m_verdict->currentData().toInt();
    f.extUpper = m_format->currentData().toString();
    if (f.extUpper.isEmpty() && !m_extraFields.extUpper.isEmpty())
        f.extUpper = m_extraFields.extUpper;
    f.queryText = m_extraFields.queryText;
    f.rootId = m_extraFields.rootId;
    const qint64 kwId = m_keyword->currentData().toLongLong();
    if (kwId > 0) f.keywordIds.push_back(kwId);
    for (qint64 extraKw : m_extraFields.keywordIds) {
        if (extraKw > 0 && !f.keywordIds.contains(extraKw)) f.keywordIds.push_back(extraKw);
    }
    return f;
}

qint64 LibraryFilterBar::selectedSavedViewId() const {
    return m_savedViews ? m_savedViews->currentData().toLongLong() : 0;
}

void LibraryFilterBar::emitCurrentFilter() {
    emit filterChanged(currentFilter());
}

}  // namespace janus::ui
