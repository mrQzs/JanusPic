#include <QCoreApplication>
#include "FilterDialog.h"
#include "FilterPresets.h"

#include "janus/ui/EditToolKit.h"
#include "janus/ui/IconRepository.h"
#include "janus/ui/JanusSlider.h"

#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

namespace {
constexpr int kCols = 3;
constexpr int kThumbH = 66;
constexpr int kCellH = kThumbH + 22;
constexpr int kGap = 8;

// 缩略格:圆角缩略图 + 下方名称;选中描 2px 强调环、名称加粗;收藏在右上角画星。
class FilterTileDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& index) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const bool sel = opt.state & QStyle::State_Selected;
        const QRectF cell = QRectF(opt.rect).adjusted(kGap / 2.0, kGap / 2.0, -kGap / 2.0, -kGap / 2.0);
        const QRectF thumb(cell.left(), cell.top(), cell.width(), kThumbH);
        const QPixmap pm = index.data(Qt::DecorationRole).value<QIcon>().pixmap(
            thumb.size().toSize(), opt.widget ? opt.widget->devicePixelRatioF() : 1.0);
        QPainterPath clip;
        clip.addRoundedRect(thumb, 6, 6);
        p->setClipPath(clip);
        if (!pm.isNull()) {
            // 铺满缩略框(居中裁切)。
            const QSizeF src = pm.deviceIndependentSize();
            const qreal k = qMax(thumb.width() / src.width(), thumb.height() / src.height());
            const QSizeF drawn = src * k;
            p->drawPixmap(QRectF(thumb.center() - QPointF(drawn.width() / 2, drawn.height() / 2), drawn),
                          pm, QRectF(QPointF(0, 0), pm.size()));
        } else {
            p->fillRect(thumb, opt.palette.color(QPalette::AlternateBase));
        }
        p->setClipping(false);
        if (sel) {
            p->setPen(QPen(opt.palette.color(QPalette::Accent), 2.0));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(thumb.adjusted(1, 1, -1, -1), 6, 6);
        }
        if (index.data(Qt::UserRole + 2).toBool()) {
            p->drawPixmap(QPointF(thumb.right() - 17, thumb.top() + 4),
                          janus::ui::IconRepository::pixmap(QStringLiteral("favorite-on"),
                                                            QColor(0xF5C451), 13));
        }
        QFont f = opt.font;
        f.setPixelSize(11);
        f.setWeight(sel ? QFont::DemiBold : QFont::Normal);
        p->setFont(f);
        p->setPen(opt.palette.color(sel ? QPalette::WindowText : QPalette::PlaceholderText));
        const QRectF label(cell.left(), thumb.bottom() + 3, cell.width(), cell.bottom() - thumb.bottom() - 3);
        p->drawText(label, Qt::AlignHCenter | Qt::AlignTop,
                    QFontMetrics(f).elidedText(index.data(Qt::DisplayRole).toString(),
                                               Qt::ElideRight, int(label.width())));
        if (opt.state & QStyle::State_HasFocus) {
            p->setPen(QPen(opt.palette.color(QPalette::Accent), 1.0, Qt::DotLine));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(cell, 6, 6);
        }
        p->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
        return QSize(96, kCellH);
    }
};

QLabel* monoValue(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                   QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    f.setPixelSize(12);
    l->setFont(f);
    l->setFixedWidth(46);
    l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return l;
}
}  // namespace

namespace {
// 缩略格随宽度分三列、按行数撑高(不在格子里再套一层滚动,整栏一起滚)。
class GridFitter final : public QObject {
public:
    explicit GridFitter(QListWidget* list) : QObject(list), m_list(list) {
        list->installEventFilter(this);
        QAbstractItemModel* model = list->model();
        connect(model, &QAbstractItemModel::rowsInserted, this, [this] { fit(); });
        connect(model, &QAbstractItemModel::rowsRemoved, this, [this] { fit(); });
        connect(model, &QAbstractItemModel::modelReset, this, [this] { fit(); });
    }
    void fit() {
        const int w = m_list->contentsRect().width();
        if (w <= 0) return;
        m_list->setGridSize(QSize(w / kCols, kCellH));
        const int rows = (m_list->count() + kCols - 1) / kCols;
        m_list->setFixedHeight(qMax(1, rows) * kCellH + 2 * m_list->frameWidth() + 2);
    }

protected:
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::Resize) fit();
        return false;
    }

private:
    QListWidget* m_list;
};
}  // namespace

FilterDialog::FilterDialog(const QImage& source, const QStringList& presets,
                           CubeForPreset cubeForPreset, ApplyFn applyFn, QWidget* parent)
    : QDialog(parent), m_source(source), m_presets(presets),
      m_cubeForPreset(std::move(cubeForPreset)), m_apply(std::move(applyFn)) {
    setObjectName(QStringLiteral("filterDialog"));
    setWindowTitle(qtTrId("滤镜库"));
    janus::ui::fitDialogToScreen(this, QSize(1280, 820), QSize(1000, 640));

    m_previewBase = source.width() > 720 || source.height() > 480
        ? source.scaled(720, 480, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;
    // 缩略格源图缩一次(2 倍格子尺寸,高分屏也清楚);每款滤镜的缩略按名缓存。
    m_thumbBase = m_previewBase.isNull() ? QImage()
        : m_previewBase.scaled(208, 144, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    auto* stage = new QFrame(this);
    stage->setObjectName(QStringLiteral("editStage"));
    auto* stageLay = new QVBoxLayout(stage);
    stageLay->setContentsMargins(24, 56, 24, 24);
    m_preview = new QLabel(stage);
    m_preview->setObjectName(QStringLiteral("filterPreview"));
    m_preview->setMinimumSize(360, 240);
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);   // 不让预览图撑大窗口
    m_preview->setAlignment(Qt::AlignCenter);
    stageLay->addWidget(m_preview, 1);
    // 片10b:三态段选(原图/对比/结果)。
    m_compare = new janus::ui::CompareSegment(
        {QStringLiteral("filterViewBefore"), QStringLiteral("filterViewCompare"),
         QStringLiteral("filterViewAfter")}, stage);
    connect(m_compare, &janus::ui::CompareSegment::currentChanged, this, [this](int i) {
        m_viewMode = i;
        updatePreview();
    });
    body->addWidget(stage, 1);

    m_panel = new janus::ui::EditPanel(this);
    m_panel->setFixedWidth(360);
    m_panel->setHeader(qtTrId("滤镜库"));
    body->addWidget(m_panel);
    const auto section = [this](const QString& title, bool open) {
        auto* s = new janus::ui::EditSection(title, m_panel);
        s->setCollapsible(true);
        s->setExpanded(open);
        m_panel->addSection(s);
        return s;
    };

    // ---- 浏览:搜索、分类芯片、只看收藏 ----
    auto* browse = section(qtTrId("浏览"), true);
    m_search = new QLineEdit(browse);
    m_search->setObjectName(QStringLiteral("filterSearch"));
    m_search->setPlaceholderText(qtTrId("搜索滤镜…"));
    m_search->setAccessibleName(qtTrId("搜索滤镜"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, this, [this]() { rebuildList(); });
    browse->addWidget(m_search);
    auto* catHost = new QWidget(browse);
    auto* catFlow = new janus::ui::EditFlowLayout(catHost);
    m_category = qtTrId("全部");
    for (const QString& cat : filters::lookCategories()) {
        QPushButton* chip = janus::ui::makeEditChip(cat, catHost);
        chip->setObjectName(QStringLiteral("filterCat_") + cat);
        chip->setChecked(cat == m_category);
        connect(chip, &QPushButton::clicked, this, [this, cat]() {
            m_category = cat;
            for (QPushButton* other : m_catSeg)
                other->setChecked(other->text() == cat);
            rebuildList();
        });
        m_catSeg.push_back(chip);
        catFlow->addWidget(chip);
    }
    browse->addWidget(catHost);
    auto* favOnly = new janus::ui::EditSwitch(QString(), browse);
    m_favOnly = favOnly;
    m_favOnly->setObjectName(QStringLiteral("filterFavOnly"));
    browse->addRow(qtTrId("只看收藏"), m_favOnly, 72);
    connect(m_favOnly, &QCheckBox::toggled, this, [this]() { rebuildList(); });

    // ---- 缩略格(双击切换收藏) ----
    m_gridSec = section(qtTrId("全部"), true);
    m_list = new QListWidget(m_gridSec);
    m_list->setObjectName(QStringLiteral("filterList"));
    m_list->setAccessibleName(qtTrId("滤镜"));
    m_list->setViewMode(QListView::IconMode);
    m_list->setMovement(QListView::Static);
    m_list->setResizeMode(QListView::Adjust);
    m_list->setUniformItemSizes(true);
    m_list->setSpacing(0);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setItemDelegate(new FilterTileDelegate(m_list));
    m_list->viewport()->setAutoFillBackground(false);
    m_list->setStyleSheet(QStringLiteral("QListWidget#filterList{background:transparent;}"));
    new GridFitter(m_list);
    m_gridSec->addWidget(m_list);

    // ---- 选中滤镜:强度 / 颗粒 / 暗角 ----
    m_selSec = section(qtTrId("原图"), true);
    const auto slider = [this](const QString& label, const QString& name, int value) {
        auto* s = new janus::ui::JanusSlider(Qt::Horizontal, m_selSec);
        s->setKnobStyle(janus::ui::JanusSlider::KnobStyle::Outline);
        s->setObjectName(name);
        s->setRange(0, 100);
        s->setValue(value);
        QLabel* readout = monoValue(QString(), m_selSec);
        const bool pct = name == QStringLiteral("filterStrength");
        const auto show = [readout, pct](int v) {
            readout->setText(pct ? QStringLiteral("%1%").arg(v) : QString::number(v));
        };
        show(value);
        connect(s, &QSlider::valueChanged, readout, show);
        auto* row = new QHBoxLayout;
        row->addWidget(s, 1);
        row->addWidget(readout);
        m_selSec->addRow(label, row);
        s->setAccessibleName(label);
        return static_cast<QSlider*>(s);
    };
    m_strength = slider(qtTrId("强度"), QStringLiteral("filterStrength"), 100);
    m_grain = slider(qtTrId("颗粒"), QStringLiteral("filterGrain"), 0);
    m_vignette = slider(qtTrId("暗角"), QStringLiteral("filterVignette"), 0);
    connect(m_strength, &QSlider::valueChanged, this, [this]() { schedulePreview(); });
    connect(m_grain, &QSlider::valueChanged, this, [this]() { schedulePreview(); });
    connect(m_vignette, &QSlider::valueChanged, this, [this]() { schedulePreview(); });

    // ---- 自定义 LUT ----
    auto* lutSec = section(qtTrId("自定义 LUT"), true);
    auto* importBtn = new QPushButton(qtTrId("导入 .cube…"), lutSec);
    importBtn->setObjectName(QStringLiteral("filterImport"));
    importBtn->setAutoDefault(false);
    importBtn->setIcon(janus::ui::IconRepository::icon(
        QStringLiteral("upload"), palette().color(QPalette::ButtonText), 13));
    // 规则 6:文件规格说明改作提示。
    importBtn->setToolTip(qtTrId("支持 17³–65³ 的 .cube 文件，只保存在本机"));
    auto* importLay = new QHBoxLayout;
    importLay->addWidget(importBtn);
    importLay->addStretch(1);
    lutSec->addRow(QString(), importLay);
    m_importNote = new janus::ui::EditNote(lutSec);
    m_importNote->hide();
    lutSec->addWidget(m_importNote);

    // ---- 统一底栏(片5 / 片10b:撤销 · 重做 · 重置全部 | 取消 · 应用并另存为… · 应用) ----
    auto* footer = new janus::ui::EditFooter(this);
    root->addWidget(footer);
    QPushButton* undoBtn = footer->undoButton();
    undoBtn->setObjectName(QStringLiteral("filterUndo"));
    QPushButton* redoBtn = footer->redoButton();
    redoBtn->setObjectName(QStringLiteral("filterRedo"));
    QPushButton* resetBtn = footer->resetButton();
    resetBtn->setObjectName(QStringLiteral("filterResetAll"));
    QPushButton* cancelBtn = footer->cancelButton();
    cancelBtn->setObjectName(QStringLiteral("filterCancel"));
    QPushButton* applySaveAsBtn = footer->applySaveAsButton();
    applySaveAsBtn->setObjectName(QStringLiteral("filterApplySaveAs"));
    QPushButton* applyBtn = footer->applyButton();
    applyBtn->setObjectName(QStringLiteral("filterApply"));
    connect(undoBtn, &QPushButton::clicked, this, [this] { undo(); });
    connect(redoBtn, &QPushButton::clicked, this, [this] { redo(); });
    auto* undoKey = new QShortcut(QKeySequence::Undo, this);
    connect(undoKey, &QShortcut::activated, this, [this] { undo(); });
    auto* redoKey = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Y")), this);
    connect(redoKey, &QShortcut::activated, this, [this] { redo(); });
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
        updateSelectionTitle();
        schedulePreview();   // 片10b:防抖合并 + 超时记撤销快照
    });
    // 双击格子切换收藏(星标即时刷新并持久化)。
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
    connect(importBtn, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, qtTrId("导入 .cube"), QString(),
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
        item->setIcon(QIcon(thumbFor(QStringLiteral("import:") + name
                                         + QString::number(qHash(cube)), cube)));
        m_list->addItem(item);
        m_list->setCurrentItem(item);
        m_importNote->setMessage(qtTrId("已导入「%1」").arg(name), QString(),
                                 janus::ui::EditNote::Tone::Ok);
        m_importNote->show();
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
        if (m_list && m_list->count() > 0) m_list->setCurrentRow(0);
    }
    // 滑杆读数随 valueChanged 刷新,这里不挡滑杆信号;预览由防抖合并成一次。
    if (m_strength) m_strength->setValue(100);
    if (m_grain)    m_grain->setValue(0);
    if (m_vignette) m_vignette->setValue(0);
    if (m_debounce) m_debounce->stop();
    m_selectedCube.clear();   // 列表信号被屏蔽,同步维护选中 cube
    m_compare->setCurrent(2);
    m_viewMode = 2;
    updateSelectionTitle();
    updatePreview();
    pushUndoSnapshot();   // 片10b:复位本身可撤销
}

QPixmap FilterDialog::thumbFor(const QString& key, const QString& cube) {
    if (m_thumbBase.isNull()) return {};
    auto it = m_thumbs.constFind(key);
    if (it != m_thumbs.constEnd()) return it.value();
    QImage img = cube.isEmpty() || !m_apply ? m_thumbBase : m_apply(m_thumbBase, cube, 1.0);
    if (img.isNull()) img = m_thumbBase;
    const QPixmap pm = QPixmap::fromImage(img);
    m_thumbs.insert(key, pm);
    return pm;
}

void FilterDialog::updateSelectionTitle() {
    if (!m_selSec) return;
    auto* cur = m_list ? m_list->currentItem() : nullptr;
    m_selSec->setTitle(cur ? cur->text() : qtTrId("原图"));
}

void FilterDialog::rebuildList() {
    // 保存当前选中(原名或导入名),重建后恢复(Codex review 高级项:
    // 双击收藏不得把选中重置为原图)。
    QString keepName;
    if (auto* cur = m_list->currentItem())
        keepName = cur->data(Qt::UserRole + 1).toString();
    const QSignalBlocker block(m_list);
    m_list->clear();
    // 「原图」项(空 cube,恒显示)+ 通过分类/搜索/收藏过滤的预设。
    auto* none = new QListWidgetItem(qtTrId("原图"));
    none->setData(Qt::UserRole, QString());
    none->setIcon(QIcon(thumbFor(QString(), QString())));
    m_list->addItem(none);
    const QString query = m_search ? m_search->text().trimmed() : QString();
    const bool favOnly = m_favOnly && m_favOnly->isChecked();
    int shownPresets = 0;
    for (const QString& name : m_presets) {
        const QString cat = filters::lookCategory(name);
        if (m_category != qtTrId("全部") && cat != m_category) continue;
        if (favOnly && !m_favorites.contains(name)) continue;
        if (!query.isEmpty()
            && !name.contains(query, Qt::CaseInsensitive)
            && !filters::lookKeyword(name).contains(query, Qt::CaseInsensitive))
            continue;
        const QString cube = m_cubeForPreset ? m_cubeForPreset(name) : QString();
        auto* item = new QListWidgetItem(name);
        item->setData(Qt::UserRole, cube);
        item->setData(Qt::UserRole + 1, name);   // 原名(收藏切换用)
        item->setData(Qt::UserRole + 2, m_favorites.contains(name));
        // 提示:关键词 · 分类(LUT 款加 ◆)· 双击收藏。
        QStringList tip;
        if (!filters::lookKeyword(name).isEmpty()) tip << filters::lookKeyword(name);
        if (!cat.isEmpty()) tip << (filters::lookIsLut(name) ? QStringLiteral("◆ ") + cat : cat);
        tip << (m_favorites.contains(name) ? qtTrId("双击取消收藏") : qtTrId("双击收藏"));
        item->setToolTip(tip.join(QStringLiteral(" · ")));
        item->setIcon(QIcon(thumbFor(name, cube)));
        m_list->addItem(item);
        ++shownPresets;
    }
    // 导入的 .cube 项恒存活(不受分类/搜索/收藏过滤影响)。
    for (const auto& imported : m_imported) {
        auto* item = new QListWidgetItem(imported.first);
        item->setData(Qt::UserRole, imported.second);
        item->setData(Qt::UserRole + 1, imported.first);
        item->setIcon(QIcon(thumbFor(QStringLiteral("import:") + imported.first
                                         + QString::number(qHash(imported.second)),
                                     imported.second)));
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
    if (auto* item = m_list->currentItem()) m_selectedCube = item->data(Qt::UserRole).toString();
    // 标题行与节标题:总款数 / 收藏数,当前分类与命中数。
    const int favCount = int(m_favorites.size());
    m_panel->setSub(favOnly ? qtTrId("收藏 %1 / %2").arg(favCount).arg(m_presets.size())
                            : qtTrId("%1 款").arg(m_presets.size()));
    m_gridSec->setTitle(favOnly ? qtTrId("收藏的滤镜")
                                : qtTrId("%1 · %2 款").arg(m_category).arg(shownPresets));
    if (auto* sw = qobject_cast<janus::ui::EditSwitch*>(m_favOnly))
        sw->setText(favOnly ? qtTrId("%1 款").arg(favCount) : QString());
    updateSelectionTitle();
    schedulePreview();
}

void FilterDialog::setFavorites(const QStringList& names, FavoritesSaver saver) {
    m_favorites = QSet<QString>(names.begin(), names.end());
    m_saveFavorites = std::move(saver);
    rebuildList();
}

int FilterDialog::grain() const { return m_grain ? m_grain->value() : 0; }
int FilterDialog::vignette() const { return m_vignette ? m_vignette->value() : 0; }

double FilterDialog::strength() const { return m_strength->value() / 100.0; }

QString FilterDialog::selectedPreset() const {
    if (m_selectedCube.isEmpty()) return {};
    for (const auto& imported : m_imported)
        if (imported.second == m_selectedCube) return {};
    const auto* cur = m_list ? m_list->currentItem() : nullptr;
    const QString name = cur ? cur->data(Qt::UserRole + 1).toString() : QString();
    return m_presets.contains(name) ? name : QString();
}

void FilterDialog::setInitialState(const QString& presetName, int strengthPercent, int grain, int vignette) {
    QJsonObject o;
    o.insert(QStringLiteral("name"), presetName);
    o.insert(QStringLiteral("cube"), presetName.isEmpty() || !m_cubeForPreset ? QString() : m_cubeForPreset(presetName));
    o.insert(QStringLiteral("s"), strengthPercent);
    o.insert(QStringLiteral("g"), grain);
    o.insert(QStringLiteral("v"), vignette);
    restoreState(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
    updateSelectionTitle();
    m_undoStack.clear();   // 撤回底是这一步原来的样子,不是「原图」
    m_undoIndex = -1;
    pushUndoSnapshot();
}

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
        p.fillRect(half - 1, 0, 2, shown.height(), Qt::white);
    }
    m_preview->setPixmap(QPixmap::fromImage(shown));
    if (m_compare) m_compare->setNote(m_viewMode == 1 ? qtTrId("左原图 · 右结果") : QString());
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
