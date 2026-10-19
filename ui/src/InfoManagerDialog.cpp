#include <QCoreApplication>
#include "InfoManagerDialog.h"
#include "ImageHistogram.h"
#include "InfoManagerModel.h"
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QClipboard>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace janus::ui {

InfoManagerDialog::InfoManagerDialog(const QString& fileName,
                                     const janus::core::ImageMetadata& meta,
                                     const QImage& image,
                                     const QList<janus::core::RecentEntry>& recent,
                                     janus::plugin::IPluginManager* plugins,
                                     Page initialPage,
                                     QWidget* parent,
                                     QSize sourcePixelSize)
    : QDialog(parent) {
    setWindowTitle(qtTrId("信息与管理"));
    resize(760, 520);

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;

    m_rail = new QListWidget(this);
    m_rail->setObjectName(QStringLiteral("infoRail"));
    m_rail->setFixedWidth(150);
    m_rail->addItem(qtTrId("属性"));
    m_rail->addItem(qtTrId("浏览历史"));
    m_rail->addItem(qtTrId("插件管理"));
    body->addWidget(m_rail);

    m_stack = new QStackedWidget(this);
    m_stack->setObjectName(QStringLiteral("infoStack"));
    m_stack->addWidget(buildPropertiesPage(fileName, meta, image, sourcePixelSize));  // 0
    m_stack->addWidget(buildHistoryPage(recent));                    // 1
    m_stack->addWidget(buildPluginsPage(plugins));                   // 2
    body->addWidget(m_stack, 1);

    root->addLayout(body, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    connect(m_rail, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);
    m_rail->setCurrentRow(static_cast<int>(initialPage));
}

QWidget* InfoManagerDialog::buildPropertiesPage(const QString& fileName,
                                                const janus::core::ImageMetadata& meta,
                                                const QImage& image, QSize sourcePixelSize) {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("infoPropertiesPage"));
    auto* body = new QHBoxLayout(page);

    // 左信息栏（仅传图时显示）。
    auto* aside = new QWidget(page);
    aside->setObjectName(QStringLiteral("propAside"));
    aside->setFixedWidth(196);
    auto* col = new QVBoxLayout(aside);
    auto* thumb = new QLabel(aside);
    thumb->setObjectName(QStringLiteral("propThumb"));
    thumb->setAlignment(Qt::AlignCenter);
    auto* name = new QLabel(fileName, aside);
    name->setObjectName(QStringLiteral("propName"));
    name->setWordWrap(true);
    name->setAlignment(Qt::AlignCenter);
    auto* dims = new QLabel(aside);
    dims->setObjectName(QStringLiteral("propDims"));
    dims->setAlignment(Qt::AlignCenter);
    const QSize pixelSize = sourcePixelSize.isEmpty() ? image.size() : sourcePixelSize;
    auto* histLbl = new QLabel(pixelSize != image.size()
        ? qtTrId("直方图 · RGB（预览采样）") : qtTrId("直方图 · RGB"), aside);
    histLbl->setObjectName(QStringLiteral("propHistogramLabel"));
    auto* histo = new HistogramView(aside);
    auto* tags = new QLabel(aside);
    tags->setObjectName(QStringLiteral("propTags"));
    tags->setWordWrap(true);
    col->addWidget(thumb);
    col->addWidget(name);
    col->addWidget(dims);
    col->addWidget(histLbl);
    col->addWidget(histo);
    col->addWidget(tags);
    col->addStretch(1);

    if (image.isNull() && pixelSize.isEmpty()) {
        aside->setVisible(false);
    } else {
        const double mp = double(pixelSize.width()) * double(pixelSize.height()) / 1.0e6;
        dims->setText(QStringLiteral("%1 × %2（%3 MP）")
                          .arg(pixelSize.width()).arg(pixelSize.height()).arg(mp, 0, 'f', 1));
        if (!image.isNull()) {
            const QImage t = image.scaled(160, 160, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            thumb->setPixmap(QPixmap::fromImage(t));
            histo->setImage(image);
        } else {
            thumb->hide();
            histLbl->hide();
            histo->hide();
        }
        tags->setText(deriveTags(meta, fileName).join(QStringLiteral(" · ")));
    }
    body->addWidget(aside);

    // 右主区：滚动 + 分节键值。
    auto* scroll = new QScrollArea(page);
    scroll->setObjectName(QStringLiteral("propMain"));
    scroll->setWidgetResizable(true);
    auto* inner = new QWidget;
    auto* vbox = new QVBoxLayout(inner);
    if (image.isNull() && pixelSize.isEmpty())
        vbox->addWidget(new QLabel(qtTrId("无打开图像"), inner));
    else if (meta.isEmpty())
        vbox->addWidget(new QLabel(qtTrId("此图片无 EXIF 信息"), inner));
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (const auto& g : groupImageProperties(fileName, meta)) {
        auto* head = new QLabel(g.title, inner);
        QFont f = head->font(); f.setBold(true); head->setFont(f);
        vbox->addWidget(head);
        auto* form = new QFormLayout;
        for (const auto& r : g.rows) {
            auto* v = new QLabel(r.value, inner);
            if (r.mono) v->setFont(mono);
            v->setTextInteractionFlags(Qt::TextSelectableByMouse);
            form->addRow(r.key, v);
        }
        vbox->addLayout(form);
    }
    vbox->addStretch(1);
    scroll->setWidget(inner);

    // 右列:滚动主区 + 页脚动作(复制全部/在文件夹中显示,设计 P10)。
    auto* rightCol = new QVBoxLayout;
    rightCol->addWidget(scroll, 1);
    auto* footRow = new QHBoxLayout;
    auto* copyAll = new QPushButton(qtTrId("复制全部"), page);
    copyAll->setObjectName(QStringLiteral("propCopyAll"));
    copyAll->setAutoDefault(false);
    connect(copyAll, &QPushButton::clicked, this, [fileName, meta] {
        QStringList lines;
        for (const auto& g : groupImageProperties(fileName, meta)) {
            lines << g.title;
            for (const auto& r : g.rows)
                lines << QStringLiteral("  %1: %2").arg(r.key, r.value);
        }
        QGuiApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
    });
    footRow->addWidget(copyAll);
    auto* showIn = new QPushButton(qtTrId("在文件夹中显示"), page);
    showIn->setObjectName(QStringLiteral("propShowInFolder"));
    showIn->setAutoDefault(false);
    connect(showIn, &QPushButton::clicked, this,
            [this] { emit showInFolderRequested(); });
    footRow->addWidget(showIn);
    footRow->addStretch(1);
    rightCol->addLayout(footRow);
    body->addLayout(rightCol, 1);
    return page;
}

QWidget* InfoManagerDialog::buildHistoryPage(const QList<janus::core::RecentEntry>& recent) {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("infoHistoryPage"));
    auto* v = new QVBoxLayout(page);

    // 历史搜索(文件名过滤)+ 计数(设计 P10)。
    auto* search = new QLineEdit(page);
    search->setObjectName(QStringLiteral("histSearch"));
    search->setPlaceholderText(qtTrId("搜索历史文件名…"));
    search->setClearButtonEnabled(true);
    v->addWidget(search);

    auto* tree = new QTreeWidget(page);
    tree->setObjectName(QStringLiteral("histList"));
    tree->setColumnCount(2);
    tree->setHeaderLabels({qtTrId("文件"), qtTrId("最近打开")});
    tree->setRootIsDecorated(true);
    tree->setUniformRowHeights(true);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    v->addWidget(tree, 1);

    for (const auto& g : groupRecent(recent, QDate::currentDate())) {
        auto* gi = new QTreeWidgetItem(tree);
        gi->setText(0, g.title);
        gi->setFirstColumnSpanned(true);
        gi->setFlags(Qt::ItemIsEnabled);   // 组标题不可选/无路径
        QFont f = gi->font(0); f.setBold(true); gi->setFont(0, f);
        gi->setExpanded(true);
        for (const auto& r : g.rows) {
            auto* it = new QTreeWidgetItem(gi);
            const qint64 sz = QFileInfo(r.path).size();   // widget 侧即时取（文件不在→0）
            it->setText(0, sz > 0 ? QStringLiteral("%1   (%2)").arg(r.fileName, formatFileSize(sz))
                                  : r.fileName);
            it->setText(1, r.timeText);
            it->setToolTip(0, r.path);
            it->setData(0, Qt::UserRole, r.path);
        }
    }

    auto* footRowH = new QHBoxLayout;
    auto* clear = new QPushButton(qtTrId("清空历史"), page);
    clear->setObjectName(QStringLiteral("histClear"));
    clear->setAutoDefault(false);
    footRowH->addWidget(clear);
    auto* histCount = new QLabel(page);
    histCount->setObjectName(QStringLiteral("histCount"));
    histCount->setText(qtTrId("最近 %1 张").arg(recent.size()));
    footRowH->addStretch(1);
    footRowH->addWidget(histCount);
    v->addLayout(footRowH);

    // 搜索过滤:文件名不区分大小写;组标题随其可见子项显隐。
    connect(search, &QLineEdit::textChanged, this, [tree](const QString& q) {
        for (int gi = 0; gi < tree->topLevelItemCount(); ++gi) {
            QTreeWidgetItem* group = tree->topLevelItem(gi);
            int visible = 0;
            for (int ri = 0; ri < group->childCount(); ++ri) {
                QTreeWidgetItem* row = group->child(ri);
                const bool hit = q.trimmed().isEmpty()
                    || row->text(0).contains(q.trimmed(), Qt::CaseInsensitive);
                row->setHidden(!hit);
                if (hit) ++visible;
            }
            group->setHidden(visible == 0);
        }
    });

    // 双击或回车（itemActivated）打开文件行；组标题无路径 -> 忽略。离屏下合成鼠标双击
    // 不达 item-view，故同时接 itemActivated 走键盘路径（见 ui-test-constraints）。
    auto openItem = [this](QTreeWidgetItem* it) {
        const QString p = it->data(0, Qt::UserRole).toString();
        if (p.isEmpty()) return;
        emit openRequested(p);
        accept();
    };
    connect(tree, &QTreeWidget::itemDoubleClicked, this,
            [openItem](QTreeWidgetItem* it, int) { openItem(it); });
    connect(tree, &QTreeWidget::itemActivated, this,
            [openItem](QTreeWidgetItem* it, int) { openItem(it); });
    connect(clear, &QPushButton::clicked, this, [this, tree]() {
        emit clearHistoryRequested();
        tree->clear();
    });
    return page;
}

QWidget* InfoManagerDialog::buildPluginsPage(janus::plugin::IPluginManager* plugins) {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("infoPluginsPage"));
    auto* v = new QVBoxLayout(page);
    v->addWidget(new QLabel(qtTrId("切换启停将在下次启动生效。"), page));

    auto* tree = new QTreeWidget(page);
    tree->setObjectName(QStringLiteral("plugList"));
    tree->setColumnCount(3);
    tree->setHeaderLabels({qtTrId("插件"), qtTrId("状态"), qtTrId("启用")});
    tree->setRootIsDecorated(true);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    v->addWidget(tree, 1);

    const auto groups = plugins ? groupPluginsByTier(plugins->entries())
                                : QVector<PluginGroup>{};
    for (const auto& g : groups) {
        auto* gi = new QTreeWidgetItem(tree);
        gi->setText(0, g.title);
        gi->setFirstColumnSpanned(true);
        gi->setFlags(Qt::ItemIsEnabled);
        QFont f = gi->font(0); f.setBold(true); gi->setFont(0, f);
        gi->setExpanded(true);
        for (const auto& r : g.rows) {
            auto* it = new QTreeWidgetItem(gi);
            it->setText(0, r.version.isEmpty()
                ? QStringLiteral("%1  [%2]").arg(r.name, r.id)
                : QStringLiteral("%1  [%2]  v%3").arg(r.name, r.id, r.version));
            it->setText(1, r.statusText);
            if (!r.error.isEmpty()) it->setToolTip(1, r.error);
            auto* sw = new QCheckBox(tree);
            sw->setChecked(r.enabled);             // 先设初态……
            sw->setProperty("pluginId", r.id);
            tree->setItemWidget(it, 2, sw);
            const QString id = r.id;
            connect(sw, &QCheckBox::toggled, this,  // ……再连信号，避免构造期误触发
                    [plugins, id](bool on) { if (plugins) plugins->setPluginEnabled(id, on); });
        }
    }
    return page;
}

}  // namespace janus::ui
