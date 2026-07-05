#include "FilterDialog.h"

#include "FilterPresets.h"

#include <QLineEdit>
#include <QToolButton>

#include <QFileDialog>
#include <QFile>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalBlocker>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

FilterDialog::FilterDialog(const QImage& source, const QStringList& presets,
                           CubeForPreset cubeForPreset, ApplyFn applyFn, QWidget* parent)
    : QDialog(parent), m_source(source), m_presets(presets),
      m_cubeForPreset(std::move(cubeForPreset)), m_apply(std::move(applyFn)) {
    setObjectName(QStringLiteral("filterDialog"));
    setWindowTitle(QStringLiteral("滤镜库"));
    resize(620, 460);

    m_previewBase = source.width() > 360 || source.height() > 240
        ? source.scaled(360, 240, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;

    auto* layout = new QVBoxLayout(this);

    // ---- 顶部:分类段 + 搜索 + 只看收藏(设计 lab-cat / searchf / favFilter) ----
    auto* topRow = new QHBoxLayout;
    m_category = QStringLiteral("全部");
    for (const QString& cat : filters::lookCategories()) {
        auto* seg = new QPushButton(cat, this);
        seg->setObjectName(QStringLiteral("filterCat_") + cat);
        seg->setCheckable(true);
        seg->setChecked(cat == m_category);
        seg->setAutoDefault(false);
        connect(seg, &QPushButton::clicked, this, [this, cat]() {
            m_category = cat;
            for (QPushButton* other : m_catSeg)
                other->setChecked(other->text() == cat);
            rebuildList();
        });
        m_catSeg.push_back(seg);
        topRow->addWidget(seg);
    }
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("filterSearch"));
    m_search->setPlaceholderText(QStringLiteral("搜索滤镜…"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, this, [this]() { rebuildList(); });
    topRow->addWidget(m_search, /*stretch=*/1);
    m_favOnly = new QPushButton(QStringLiteral("只看收藏"), this);
    m_favOnly->setObjectName(QStringLiteral("filterFavOnly"));
    m_favOnly->setCheckable(true);
    m_favOnly->setAutoDefault(false);
    connect(m_favOnly, &QPushButton::toggled, this, [this]() { rebuildList(); });
    topRow->addWidget(m_favOnly);
    layout->addLayout(topRow);

    auto* row = new QHBoxLayout;

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("filterList"));
    m_list->setIconSize(QSize(64, 48));
    m_list->setMaximumWidth(180);
    row->addWidget(m_list);

    // 片10b:预览列 = 三态段选(原图/对比/结果)+ 大预览(调色同范式)。
    auto* prevCol = new QVBoxLayout;
    auto* segRow = new QHBoxLayout;
    const QStringList segLabels{QStringLiteral("原图"), QStringLiteral("对比"),
                                QStringLiteral("结果")};
    const QStringList segNames{QStringLiteral("filterViewBefore"),
                               QStringLiteral("filterViewCompare"),
                               QStringLiteral("filterViewAfter")};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(segLabels[i], this);
        b->setObjectName(segNames[i]);
        b->setCheckable(true);
        b->setChecked(i == m_viewMode);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, [this, i]() {
            m_viewMode = i;
            for (int k = 0; k < m_viewSeg.size(); ++k)
                m_viewSeg[k]->setChecked(k == i);
            updatePreview();
        });
        m_viewSeg.push_back(b);
        segRow->addWidget(b);
    }
    segRow->addStretch(1);
    prevCol->addLayout(segRow);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("filterPreview"));
    m_preview->setMinimumSize(360, 240);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    prevCol->addWidget(m_preview, /*stretch=*/1);
    row->addLayout(prevCol, /*stretch=*/1);
    layout->addLayout(row);

    auto* sRow = new QHBoxLayout;
    sRow->addWidget(new QLabel(QStringLiteral("强度:"), this));
    m_strength = new QSlider(Qt::Horizontal, this);
    m_strength->setObjectName(QStringLiteral("filterStrength"));
    m_strength->setRange(0, 100);
    m_strength->setValue(100);
    sRow->addWidget(m_strength);
    sRow->addWidget(new QLabel(QStringLiteral("颗粒:"), this));
    m_grain = new QSlider(Qt::Horizontal, this);
    m_grain->setObjectName(QStringLiteral("filterGrain"));
    m_grain->setRange(0, 100);
    connect(m_grain, &QSlider::valueChanged, this, [this]() { schedulePreview(); });
    sRow->addWidget(m_grain);
    sRow->addWidget(new QLabel(QStringLiteral("暗角:"), this));
    m_vignette = new QSlider(Qt::Horizontal, this);
    m_vignette->setObjectName(QStringLiteral("filterVignette"));
    m_vignette->setRange(0, 100);
    connect(m_vignette, &QSlider::valueChanged, this, [this]() { schedulePreview(); });
    sRow->addWidget(m_vignette);
    auto* importBtn = new QPushButton(QStringLiteral("导入 .cube..."), this);
    importBtn->setObjectName(QStringLiteral("filterImport"));
    importBtn->setAutoDefault(false);
    sRow->addWidget(importBtn);
    layout->addLayout(sRow);

    // 片5:设计底栏(重置全部 | 取消 · 应用并另存为… · 应用),
    // 替换早期 Ok/Cancel(裁剪工作台同范式)。
    auto* footer = new QHBoxLayout;
    // 片10b:状态撤销/重做(设计底栏)。
    auto* undoBtn = new QPushButton(QStringLiteral("撤销"), this);
    undoBtn->setObjectName(QStringLiteral("filterUndo"));
    undoBtn->setAutoDefault(false);
    auto* redoBtn = new QPushButton(QStringLiteral("重做"), this);
    redoBtn->setObjectName(QStringLiteral("filterRedo"));
    redoBtn->setAutoDefault(false);
    connect(undoBtn, &QPushButton::clicked, this, [this] { undo(); });
    connect(redoBtn, &QPushButton::clicked, this, [this] { redo(); });
    footer->addWidget(undoBtn);
    footer->addWidget(redoBtn);
    auto* resetBtn = new QPushButton(QStringLiteral("重置全部"), this);
    resetBtn->setObjectName(QStringLiteral("filterResetAll"));
    resetBtn->setAutoDefault(false);
    auto* cancelBtn = new QPushButton(QStringLiteral("取消"), this);
    cancelBtn->setObjectName(QStringLiteral("filterCancel"));
    cancelBtn->setAutoDefault(false);
    auto* applySaveAsBtn = new QPushButton(QStringLiteral("应用并另存为…"), this);
    applySaveAsBtn->setObjectName(QStringLiteral("filterApplySaveAs"));
    applySaveAsBtn->setAutoDefault(false);
    auto* applyBtn = new QPushButton(QStringLiteral("应用"), this);
    applyBtn->setObjectName(QStringLiteral("filterApply"));
    applyBtn->setDefault(true);
    footer->addWidget(resetBtn);
    footer->addStretch(1);
    footer->addWidget(cancelBtn);
    footer->addWidget(applySaveAsBtn);
    footer->addWidget(applyBtn);
    layout->addLayout(footer);
    connect(resetBtn,  &QPushButton::clicked, this, [this] { resetAll(); });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(applyBtn,  &QPushButton::clicked, this, [this] {
        m_saveAsRequested = false;   // 复用防残留(Codex 片5中级项)
        accept();
    });
    connect(applySaveAsBtn, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = true;   // B3:accept 后插件发 save-as.requested
        accept();
    });

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int) {
        auto* item = m_list->currentItem();
        if (item) m_selectedCube = item->data(Qt::UserRole).toString();
        schedulePreview();   // 片10b:防抖合并 + 超时记撤销快照
    });
    // 双击行切换收藏(★ 前缀即时刷新并持久化)。
    connect(m_list, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem* item) {
        const QString name = item->data(Qt::UserRole + 1).toString();
        if (name.isEmpty()) return;   // 原图/导入项不参与收藏
        if (m_favorites.contains(name)) m_favorites.remove(name);
        else m_favorites.insert(name);
        if (m_saveFavorites)
            m_saveFavorites(QStringList(m_favorites.begin(), m_favorites.end()));
        rebuildList();
    });
    connect(m_strength, &QSlider::valueChanged, this, [this]() { schedulePreview(); });
    connect(importBtn, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("导入 .cube"), QString(),
            QStringLiteral("Cube LUT (*.cube)"));
        if (path.isEmpty()) return;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
        const QString cube = QString::fromUtf8(f.readAll());
        const QString name = QFileInfo(path).completeBaseName();
        m_imported.push_back({name, cube});   // 重建列表时恢复
        auto* item = new QListWidgetItem(name);
        item->setData(Qt::UserRole, cube);
        item->setData(Qt::UserRole + 1, name);
        m_list->addItem(item);
        m_list->setCurrentItem(item);
    });

    // 片10b:200ms 防抖(超时统一记撤销快照,拖动全程一次;调色同款)。
    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(200);
    connect(m_debounce, &QTimer::timeout, this, [this]() {
        pushUndoSnapshot();
        updatePreview();
    });

    rebuildList();
    pushUndoSnapshot();   // 初始态入栈(可撤回底)
}

void FilterDialog::resetAll() {
    // 批量复位屏蔽联动信号,末尾手动刷一次预览——避免 4 连
    // updatePreview 同步重算(Codex 片5低级项)。
    {
        QSignalBlocker bl(m_list);
        QSignalBlocker bs(m_strength);
        QSignalBlocker bg(m_grain);
        QSignalBlocker bv(m_vignette);
        if (m_list && m_list->count() > 0) m_list->setCurrentRow(0);
        if (m_strength) m_strength->setValue(100);
        if (m_grain)    m_grain->setValue(0);
        if (m_vignette) m_vignette->setValue(0);
    }
    m_selectedCube.clear();   // 信号被屏蔽,同步维护选中 cube
    updatePreview();
    pushUndoSnapshot();   // 片10b:复位本身可撤销
}

void FilterDialog::rebuildList() {
    // 保存当前选中(原名或导入名),重建后恢复(Codex review 高级项:
    // 双击收藏不得把选中重置为原图)。
    QString keepName;
    if (auto* cur = m_list->currentItem())
        keepName = cur->data(Qt::UserRole + 1).toString();
    m_list->clear();
    // 「原图」项(空 cube,恒显示)+ 通过分类/搜索/收藏过滤的预设。
    auto* none = new QListWidgetItem(QStringLiteral("原图"));
    none->setData(Qt::UserRole, QString());
    m_list->addItem(none);
    const QString query = m_search ? m_search->text().trimmed() : QString();
    const bool favOnly = m_favOnly && m_favOnly->isChecked();
    for (const QString& name : m_presets) {
        const QString cat = filters::lookCategory(name);
        if (m_category != QStringLiteral("全部") && cat != m_category) continue;
        if (favOnly && !m_favorites.contains(name)) continue;
        if (!query.isEmpty()
            && !name.contains(query, Qt::CaseInsensitive)
            && !filters::lookKeyword(name).contains(query, Qt::CaseInsensitive))
            continue;
        const QString cube = m_cubeForPreset ? m_cubeForPreset(name) : QString();
        // 行文本:收藏★ + 名称 + LUT ◆ 徽标 + 分类。
        QString text = (m_favorites.contains(name) ? QStringLiteral("★ ")
                                                   : QString())
                       + name;
        const QString kind = (filters::lookIsLut(name) ? QStringLiteral("◆ ")
                                                       : QString())
                             + cat;
        if (!kind.trimmed().isEmpty())
            text += QStringLiteral("  · ") + kind;
        auto* item = new QListWidgetItem(text);
        item->setData(Qt::UserRole, cube);
        item->setData(Qt::UserRole + 1, name);   // 原名(收藏切换用)
        if (!filters::lookKeyword(name).isEmpty())
            item->setToolTip(filters::lookKeyword(name));
        // 小预览缩略图作为图标。
        if (m_apply && !m_previewBase.isNull()) {
            const QImage thumb = m_apply(
                m_previewBase.scaled(64, 48, Qt::KeepAspectRatio), cube, 1.0);
            if (!thumb.isNull()) item->setIcon(QIcon(QPixmap::fromImage(thumb)));
        }
        m_list->addItem(item);
    }
    // 导入的 .cube 项恒存活(不受分类/搜索/收藏过滤影响)。
    for (const auto& imported : m_imported) {
        auto* item = new QListWidgetItem(imported.first);
        item->setData(Qt::UserRole, imported.second);
        item->setData(Qt::UserRole + 1, imported.first);
        m_list->addItem(item);
    }
    // 恢复选中;过滤后不可见则回退原图。
    int restore = 0;
    if (!keepName.isEmpty()) {
        for (int i = 0; i < m_list->count(); ++i) {
            if (m_list->item(i)->data(Qt::UserRole + 1).toString() == keepName) {
                restore = i;
                break;
            }
        }
    }
    m_list->setCurrentRow(restore);
}

void FilterDialog::setFavorites(const QStringList& names, FavoritesSaver saver) {
    m_favorites = QSet<QString>(names.begin(), names.end());
    m_saveFavorites = std::move(saver);
    rebuildList();
}

int FilterDialog::grain() const { return m_grain ? m_grain->value() : 0; }
int FilterDialog::vignette() const { return m_vignette ? m_vignette->value() : 0; }

double FilterDialog::strength() const { return m_strength->value() / 100.0; }

void FilterDialog::updatePreview() {
    if (m_previewBase.isNull() || !m_preview || !m_apply) return;
    QImage after = m_apply(m_previewBase, m_selectedCube, strength());
    if (after.isNull()) return;
    if (m_grain && (m_grain->value() > 0 || m_vignette->value() > 0))
        after = filters::applyGrainVignette(after, m_grain->value(),
                                            m_vignette->value());
    // 片10b 三态:0 原图 / 1 对比(左原右滤+中缝) / 2 结果。
    QImage shown;
    if (m_viewMode == 0) {
        shown = m_previewBase;
    } else if (m_viewMode == 2) {
        shown = after;
    } else {
        shown = m_previewBase.convertToFormat(QImage::Format_ARGB32);
        QPainter p(&shown);
        const int half = shown.width() / 2;
        p.drawImage(QRect(half, 0, shown.width() - half, shown.height()),
                    after,
                    QRect(half, 0, shown.width() - half, shown.height()));
        p.fillRect(half, 0, 1, shown.height(), QColor(255, 255, 255, 180));
    }
    m_preview->setPixmap(QPixmap::fromImage(shown));
}

void FilterDialog::schedulePreview() {
    if (m_debounce) m_debounce->start();   // 重复触发续期 = 防抖
    else updatePreview();                  // 构造早期兜底
}

// 片10b:状态快照 JSON {name, cube, s, g, v}——结构化编码不受名字字符
// 影响;cube 文本入照,重名导入项也按内容精确恢复(Codex 片10b 中级项)。
QString FilterDialog::snapshotState() const {
    QString name;
    if (auto* cur = m_list ? m_list->currentItem() : nullptr)
        name = cur->data(Qt::UserRole + 1).toString();   // 原图/导入项为空
    QJsonObject o;
    o.insert(QStringLiteral("name"), name);
    o.insert(QStringLiteral("cube"), m_selectedCube);
    o.insert(QStringLiteral("s"), m_strength->value());
    o.insert(QStringLiteral("g"), m_grain->value());
    o.insert(QStringLiteral("v"), m_vignette->value());
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void FilterDialog::restoreState(const QString& snap) {
    const QJsonObject o = QJsonDocument::fromJson(snap.toUtf8()).object();
    if (o.isEmpty()) return;
    const QString cube = o.value(QStringLiteral("cube")).toString();
    const QString name = o.value(QStringLiteral("name")).toString();
    {
        QSignalBlocker bl(m_list);
        QSignalBlocker bs(m_strength);
        QSignalBlocker bg(m_grain);
        QSignalBlocker bv(m_vignette);
        // 先按 cube 内容精确匹配行(重名导入项也不会错);退按名字;再退原图。
        int row = 0;
        for (int i = 0; i < m_list->count(); ++i)
            if (m_list->item(i)->data(Qt::UserRole).toString() == cube
                && !cube.isEmpty()) { row = i; break; }
        if (row == 0 && !name.isEmpty())
            for (int i = 0; i < m_list->count(); ++i)
                if (m_list->item(i)->data(Qt::UserRole + 1).toString()
                    == name) { row = i; break; }
        m_list->setCurrentRow(row);
        m_selectedCube = cube;   // 选中效果以快照为准(列表行仅视觉锚点)
        m_strength->setValue(o.value(QStringLiteral("s")).toInt());
        m_grain->setValue(o.value(QStringLiteral("g")).toInt());
        m_vignette->setValue(o.value(QStringLiteral("v")).toInt());
    }
    updatePreview();   // 信号被屏蔽,手动刷一次(不压栈)
}

void FilterDialog::pushUndoSnapshot() {
    const QString cur = snapshotState();
    if (m_undoIndex >= 0 && m_undoIndex < m_undoStack.size()) {
        if (m_undoStack[m_undoIndex] == cur) return;
        m_undoStack.resize(m_undoIndex + 1);   // 截断 redo 尾
    }
    m_undoStack.push_back(cur);
    if (m_undoStack.size() > 100) m_undoStack.removeFirst();   // 上限裁最旧
    m_undoIndex = int(m_undoStack.size()) - 1;
}

void FilterDialog::undo() {
    if (m_undoIndex <= 0) return;
    --m_undoIndex;
    restoreState(m_undoStack[m_undoIndex]);
}

void FilterDialog::redo() {
    if (m_undoIndex + 1 >= m_undoStack.size()) return;
    ++m_undoIndex;
    restoreState(m_undoStack[m_undoIndex]);
}
