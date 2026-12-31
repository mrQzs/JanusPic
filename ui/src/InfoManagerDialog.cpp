#include <QCoreApplication>
#include "InfoManagerDialog.h"
#include "ImageHistogram.h"
#include "InfoManagerModel.h"
#include "janus/core/MetadataPrivacy.h"
#include "ConfirmDialog.h"
#include "PluginHubModel.h"
#include "PluginStatusPill.h"
#include "SettingsForm.h"   // JanusSwitch
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include <QApplication>
#include <QCheckBox>
#include <QGridLayout>
#include <QDialogButtonBox>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QClipboard>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

namespace janus::ui {
using namespace janus::uikit;

namespace {

using janus::plugin::monoFont;

QColor themeColor(const QWidget* w, janus::plugin::ThemeToken t) {
    return janus::uikit::tokenColor(t, themeModeOf(w));
}

// 小标题(属性分组 / 历史日期组):11px 600 次级字色,略拉字距。
QLabel* groupTitle(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setPixelSize(11);
    f.setWeight(QFont::DemiBold);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 0.5);
    l->setFont(f);
    l->setStyleSheet(QStringLiteral("color:%1;").arg(themeColor(parent, janus::plugin::ThemeToken::TextFaint).name()));
    return l;
}

// S17 插件管理表:分类列画小标签,状态列画与插件中心同一枚状态胶囊,行高 38。
constexpr int kPluginIdRole   = Qt::UserRole + 1;
constexpr int kPluginToneRole = Qt::UserRole + 2;
enum PluginCol { PlugColName = 0, PlugColCategory, PlugColVersion, PlugColStatus };

class PluginTableDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize s = QStyledItemDelegate::sizeHint(option, index);
        s.setHeight(std::max(s.height(), 38));
        return s;
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int col = index.column();
        if (col != PlugColCategory && col != PlugColStatus) {
            QStyledItemDelegate::paint(p, option, index);
            return;
        }
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        const QString text = opt.text;
        opt.text.clear();
        const QWidget* w = option.widget;
        (w ? w->style() : QApplication::style())->drawControl(QStyle::CE_ItemViewItem, &opt, p, w);
        if (text.isEmpty() || !w) return;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect cell = option.rect.adjusted(6, 0, -6, 0);
        if (col == PlugColStatus) {
            paintHubStatusPill(p, w, cell, text, index.data(kPluginToneRole).toString());
        } else {
            QFont f = p->font();
            f.setPixelSize(11);
            p->setFont(f);
            const QFontMetrics fm(f);
            const int h = 20;
            const QRectF chip(cell.left(), cell.center().y() - h / 2.0, fm.horizontalAdvance(text) + 14, h);
            p->setPen(Qt::NoPen);
            p->setBrush(themeColor(w, janus::plugin::ThemeToken::SurfaceSunken));
            p->drawRoundedRect(chip, 4, 4);
            p->setPen(themeColor(w, janus::plugin::ThemeToken::TextMuted));
            p->drawText(chip, Qt::AlignCenter, text);
        }
        p->restore();
    }
};

}  // namespace

InfoManagerDialog::InfoManagerDialog(const QString& filePath,
                                     const janus::core::ImageMetadata& meta,
                                     const QImage& image,
                                     const QList<janus::core::RecentEntry>& recent,
                                     janus::plugin::IPluginManager* plugins,
                                     Page initialPage,
                                     QWidget* parent,
                                     QSize sourcePixelSize,
                                     const QVariantMap& knownPlugins)
    : QDialog(parent), m_fileName(QFileInfo(filePath).fileName()) {
    setWindowTitle(qtTrId("信息与管理"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    resize(840, 680);   // B5-10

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
    m_stack->addWidget(buildPropertiesPage(filePath, meta, image, sourcePixelSize));  // 0
    m_stack->addWidget(buildHistoryPage(recent));                    // 1
    m_stack->addWidget(buildPluginsPage(plugins, knownPlugins));     // 2
    body->addWidget(m_stack, 1);

    root->addLayout(body, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    if (QPushButton* close = buttons->button(QDialogButtonBox::Close)) {
        close->setAutoDefault(false);
        close->setDefault(false);
        close->setProperty("janusPrimary", true);   // B5-10:关闭是主按钮
    }
    root->addWidget(buttons);

    connect(m_rail, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);
    connect(m_rail, &QListWidget::currentRowChanged, this, &InfoManagerDialog::updateTitle);
    m_rail->setCurrentRow(static_cast<int>(initialPage));
    updateTitle(static_cast<int>(initialPage));
}

InfoManagerDialog::~InfoManagerDialog() {
    // 工作线程读的是调用方给的共享数据,停下来等它退出即可(区域读取会看取消标志)。
    stopExactHistogram();
}

void InfoManagerDialog::setExactHistogramJob(ExactHistogramJob job) {
    m_exactJob = std::move(job);
    m_exactRow->setVisible(m_exactJob && m_sampledPill->isVisibleTo(m_sampledPill->parentWidget()));
}

void InfoManagerDialog::stopExactHistogram() {
    if (m_exactCancel) m_exactCancel->store(true);
    m_exactWatcher.disconnect(this);
    m_exactWatcher.waitForFinished();
    m_exactCancel.reset();
}

void InfoManagerDialog::setExactHistogram(bool on) {
    const auto showPreview = [this] {
        m_histo->setHistogram(m_previewHist);
        m_sampledPill->setText(qtTrId("预览采样"));
        m_sampledPill->setToolTip(qtTrId("大图按预览图计算直方图，与原图会有细微差别"));
    };
    stopExactHistogram();
    if (!on) {
        showPreview();
        return;
    }
    if (m_exactHist) {
        m_histo->setHistogram(*m_exactHist);
        m_sampledPill->setText(qtTrId("原图"));
        m_sampledPill->setToolTip(qtTrId("按原图逐像素计算"));
        return;
    }
    m_sampledPill->setText(qtTrId("计算中…"));
    m_sampledPill->setToolTip(QString());
    m_exactCancel = std::make_shared<std::atomic_bool>(false);
    QPointer<QLabel> pill(m_sampledPill);
    const auto progress = [pill](int percent) {
        QMetaObject::invokeMethod(pill, [pill, percent] {
            if (pill) pill->setText(qtTrId("计算中 %1%").arg(percent));
        }, Qt::QueuedConnection);
    };
    connect(&m_exactWatcher, &QFutureWatcher<std::optional<RgbHistogram>>::finished, this,
            [this, showPreview] {
        const std::optional<RgbHistogram> result = m_exactWatcher.result();
        if (!result) {   // 读不出原图:回到预览直方图,开关复位
            const QSignalBlocker block(m_exactSwitch);
            m_exactSwitch->setChecked(false);
            showPreview();
            m_sampledPill->setToolTip(qtTrId("没能读取原图，仍按预览图计算"));
            return;
        }
        m_exactHist = result;
        m_histo->setHistogram(*result);
        m_sampledPill->setText(qtTrId("原图"));
        m_sampledPill->setToolTip(qtTrId("按原图逐像素计算"));
    });
    m_exactWatcher.setFuture(QtConcurrent::run(
        [job = m_exactJob, cancel = m_exactCancel, progress] { return job(cancel.get(), progress); }));
}

// 标题随页:「属性 — 文件名」/「浏览历史」/「插件管理」。
void InfoManagerDialog::updateTitle(int page) {
    if (page == 0)
        setWindowTitle(m_fileName.isEmpty() ? qtTrId("属性")
                                            : qtTrId("属性 — %1").arg(m_fileName));
    else if (page == 1)
        setWindowTitle(qtTrId("浏览历史"));
    else
        setWindowTitle(qtTrId("插件管理"));
}

QWidget* InfoManagerDialog::buildPropertiesPage(const QString& filePath,
                                                const janus::core::ImageMetadata& meta,
                                                const QImage& image, QSize sourcePixelSize) {
    const QString fileName = QFileInfo(filePath).fileName();
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("infoPropertiesPage"));
    auto* body = new QHBoxLayout(page);

    // B5-10 左栏 320px:168px 预览、等宽名称与尺寸、格式 / GPS 芯片、RGB 直方图。
    auto* aside = new QWidget(page);
    aside->setObjectName(QStringLiteral("propAside"));
    aside->setFixedWidth(320);
    auto* col = new QVBoxLayout(aside);
    col->setSpacing(8);
    auto* thumb = new QLabel(aside);
    thumb->setObjectName(QStringLiteral("propThumb"));
    thumb->setAlignment(Qt::AlignCenter);
    thumb->setFixedHeight(168);
    thumb->setStyleSheet(QStringLiteral("QLabel#propThumb{background:%1;border-radius:8px;}")
        .arg(themeColor(this, janus::plugin::ThemeToken::SurfaceSunken).name()));
    auto* name = new QLabel(fileName, aside);
    name->setObjectName(QStringLiteral("propName"));
    name->setWordWrap(true);
    name->setFont(monoFont(name->font(), 13, QFont::DemiBold));
    auto* dims = new QLabel(aside);
    dims->setObjectName(QStringLiteral("propDims"));
    dims->setFont(monoFont(dims->font(), 11));
    dims->setProperty("janusRole", QStringLiteral("rowDesc"));
    const QSize pixelSize = sourcePixelSize.isEmpty() ? image.size() : sourcePixelSize;
    const bool sampled = pixelSize != image.size();
    auto* histRow = new QHBoxLayout;
    auto* histLbl = new QLabel(qtTrId("RGB 直方图"), aside);
    histLbl->setObjectName(QStringLiteral("propHistogramLabel"));
    QFont hf = histLbl->font();
    hf.setWeight(QFont::DemiBold);
    histLbl->setFont(hf);
    histRow->addWidget(histLbl);
    // 预览图比原图小:直方图按预览采样,小胶囊标出来(说明放悬停提示)。
    auto* sampledPill = new QLabel(qtTrId("预览采样"), aside);
    sampledPill->setObjectName(QStringLiteral("propHistogramSampled"));
    sampledPill->setProperty("janusChip", true);
    sampledPill->setToolTip(qtTrId("大图按预览图计算直方图，与原图会有细微差别"));
    sampledPill->setStyleSheet(QStringLiteral("QLabel#propHistogramSampled{border-radius:9px;padding:1px 8px;"
                                              "background:%1;font-size:11px;}")
        .arg(themeColor(this, janus::plugin::ThemeToken::SurfaceSunken).name()));
    sampledPill->setVisible(sampled);
    histRow->addWidget(sampledPill);
    histRow->addStretch(1);
    auto* histo = new HistogramView(aside);
    histo->setAccessibleName(qtTrId("RGB 直方图"));
    histo->setFixedHeight(120);
    m_histo = histo;
    m_sampledPill = sampledPill;
    // B5-10:预览采样时可改按原图逐块统计;调用方给了任务(setExactHistogramJob)才显示。
    m_exactRow = new QWidget(aside);
    m_exactRow->setObjectName(QStringLiteral("propHistogramExactRow"));
    auto* exactLay = new QHBoxLayout(m_exactRow);
    exactLay->setContentsMargins(0, 0, 0, 0);
    exactLay->setSpacing(8);
    m_exactSwitch = new JanusSwitch(m_exactRow);
    m_exactSwitch->setObjectName(QStringLiteral("propHistogramExact"));
    m_exactSwitch->setAccessibleName(qtTrId("按原图精确计算"));
    m_exactSwitch->setToolTip(qtTrId("大图会慢"));
    auto* exactLabel = new QLabel(qtTrId("按原图精确计算"), m_exactRow);
    exactLabel->setToolTip(qtTrId("大图会慢"));
    exactLabel->setBuddy(m_exactSwitch);
    exactLay->addWidget(m_exactSwitch);
    exactLay->addWidget(exactLabel, 1);
    m_exactRow->hide();
    connect(m_exactSwitch, &QCheckBox::toggled, this, &InfoManagerDialog::setExactHistogram);
    auto* tags = new QWidget(aside);
    tags->setObjectName(QStringLiteral("propTags"));
    auto* tagRow = new QHBoxLayout(tags);
    tagRow->setContentsMargins(0, 0, 0, 0);
    tagRow->setSpacing(6);
    col->addWidget(thumb);
    col->addWidget(name);
    col->addWidget(dims);
    col->addWidget(tags);
    col->addSpacing(6);
    col->addLayout(histRow);
    col->addWidget(histo);
    col->addWidget(m_exactRow);
    col->addStretch(1);

    if (image.isNull() && pixelSize.isEmpty()) {
        aside->setVisible(false);
    } else {
        const double mp = double(pixelSize.width()) * double(pixelSize.height()) / 1.0e6;
        dims->setText(QStringLiteral("%1 × %2（%3 MP）")
                          .arg(pixelSize.width()).arg(pixelSize.height()).arg(mp, 0, 'f', 1));
        if (!image.isNull()) {
            const QImage t = image.scaled(290, 168, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            thumb->setPixmap(QPixmap::fromImage(t));
            m_previewHist = computeRgbHistogram(image);
            histo->setHistogram(m_previewHist);
        } else {
            thumb->hide();
            histLbl->hide();
            sampledPill->hide();
            histo->hide();
        }
        // 标签做成芯片;GPS 用警示色(安全另存时可清除)。
        const QColor warn = themeColor(this, janus::plugin::ThemeToken::Warning);
        for (const QString& t : deriveTags(meta, fileName)) {
            auto* chip = new QLabel(t, tags);
            const bool gps = t.contains(QStringLiteral("GPS"));
            chip->setStyleSheet(QStringLiteral("border-radius:5px;padding:1px 7px;font-size:11px;"
                                               "background:%1;color:%2;")
                .arg(gps ? QStringLiteral("rgba(%1,%2,%3,28)").arg(warn.red()).arg(warn.green()).arg(warn.blue())
                         : themeColor(this, janus::plugin::ThemeToken::SurfaceSunken).name(),
                     gps ? warn.name() : themeColor(this, janus::plugin::ThemeToken::TextMuted).name()));
            tagRow->addWidget(chip);
        }
        tagRow->addStretch(1);
    }
    body->addWidget(aside);

    // 右主区:滚动 + 分组键值(96px 标签列)。
    auto* scroll = new QScrollArea(page);
    scroll->setObjectName(QStringLiteral("propMain"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* inner = new QWidget;
    auto* vbox = new QVBoxLayout(inner);
    vbox->setSpacing(6);
    if (image.isNull() && pixelSize.isEmpty()) {
        // 未打开图片:居中图标 + 「无打开图像」+ 打开文件…(Ctrl+O)。
        vbox->addStretch(1);
        auto* icon = new QLabel(inner);
        icon->setAlignment(Qt::AlignCenter);
        icon->setPixmap(IconRepository::pixmap(QStringLiteral("info"),
                                               themeColor(this, janus::plugin::ThemeToken::TextFaint), 32));
        vbox->addWidget(icon);
        auto* none = new QLabel(qtTrId("无打开图像"), inner);
        none->setObjectName(QStringLiteral("propNone"));
        none->setAlignment(Qt::AlignCenter);
        QFont nf = none->font();
        nf.setPixelSize(16);
        nf.setWeight(QFont::DemiBold);
        none->setFont(nf);
        vbox->addWidget(none);
        auto* open = new QPushButton(qtTrId("打开文件…"), inner);
        open->setObjectName(QStringLiteral("propOpenFile"));
        open->setProperty("janusPrimary", true);
        open->setToolTip(qtTrId("打开文件… (Ctrl+O)"));
        open->setAutoDefault(false);
        connect(open, &QPushButton::clicked, this, [this] {
            emit openFileRequested();
            accept();
        });
        vbox->addWidget(open, 0, Qt::AlignHCenter);
        vbox->addStretch(1);
    } else if (meta.isEmpty()) {
        // 无 EXIF:虚线框 + 图标 + 粗体一句。
        auto* box = new QFrame(inner);
        box->setObjectName(QStringLiteral("propNoExif"));
        box->setStyleSheet(QStringLiteral("QFrame#propNoExif{border:1px dashed %1;border-radius:8px;}")
            .arg(themeColor(this, janus::plugin::ThemeToken::HairlineStrong).name()));
        auto* bh = new QHBoxLayout(box);
        bh->setContentsMargins(14, 12, 14, 12);
        auto* icon = new QLabel(box);
        icon->setPixmap(IconRepository::pixmap(QStringLiteral("info"),
                                               themeColor(this, janus::plugin::ThemeToken::TextFaint), 18));
        bh->addWidget(icon);
        auto* text = new QLabel(qtTrId("此图片无 EXIF 信息"), box);
        QFont tf = text->font();
        tf.setWeight(QFont::DemiBold);
        text->setFont(tf);
        bh->addWidget(text, 1);
        vbox->addWidget(box);
    }
    const QFont mono = monoFont(font(), 12);
    for (const auto& g : groupImageProperties(filePath, meta)) {
        vbox->addSpacing(6);
        vbox->addWidget(groupTitle(g.title, inner));
        auto* grid = new QGridLayout;
        grid->setHorizontalSpacing(10);
        grid->setVerticalSpacing(5);
        grid->setColumnMinimumWidth(0, 96);
        grid->setColumnStretch(1, 1);
        int row = 0;
        for (const auto& r : g.rows) {
            auto* k = new QLabel(r.key, inner);
            k->setProperty("janusRole", QStringLiteral("rowDesc"));
            auto* v = new QLabel(r.value, inner);
            if (r.mono) v->setFont(mono);
            v->setWordWrap(true);
            v->setTextInteractionFlags(Qt::TextSelectableByMouse);
            grid->addWidget(k, row, 0, Qt::AlignTop);
            grid->addWidget(v, row, 1);
            ++row;
        }
        vbox->addLayout(grid);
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
    connect(copyAll, &QPushButton::clicked, this, [filePath, meta] {
        QStringList lines;
        for (const auto& g : groupImageProperties(filePath, meta)) {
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
    if (!filePath.isEmpty() && janus::core::isLosslessMetadataFormat(filePath)) {
        auto* privacyBtn = new QPushButton(qtTrId("隐私擦除与编辑…"), page);
        privacyBtn->setObjectName(QStringLiteral("propMetadataPrivacy"));
        privacyBtn->setAccessibleName(qtTrId("隐私擦除与 EXIF 编辑"));
        privacyBtn->setAutoDefault(false);
        connect(privacyBtn, &QPushButton::clicked, this, [this] {
            emit metadataPrivacyRequested();
            accept();
        });
        footRow->addWidget(privacyBtn);
    }
    footRow->addStretch(1);
    rightCol->addLayout(footRow);
    body->addLayout(rightCol, 1);
    return page;
}

QWidget* InfoManagerDialog::buildHistoryPage(const QList<janus::core::RecentEntry>& recent) {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("infoHistoryPage"));
    auto* v = new QVBoxLayout(page);

    // B5-11 搜索:文件名或所在文件夹;右侧计数(搜索时「命中 / 总数」)。
    auto* searchRow = new QHBoxLayout;
    auto* search = new QLineEdit(page);
    search->setObjectName(QStringLiteral("histSearch"));
    search->setPlaceholderText(qtTrId("搜索文件名或文件夹…"));
    search->setClearButtonEnabled(true);
    searchRow->addWidget(search, 1);
    auto* histCount = new QLabel(page);
    histCount->setObjectName(QStringLiteral("histCount"));
    histCount->setFont(monoFont(histCount->font(), 11));
    histCount->setProperty("janusRole", QStringLiteral("rowDesc"));
    histCount->setText(qtTrId("最近 %1 张").arg(recent.size()));
    searchRow->addWidget(histCount);
    v->addLayout(searchRow);

    // 行:等宽文件名 + 小号路径两行,右侧等宽时间;日期组标题带条数,不显示表头和展开箭头。
    auto* tree = new QTreeWidget(page);
    m_histTree = tree;
    tree->setObjectName(QStringLiteral("histList"));
    tree->setColumnCount(2);
    tree->setHeaderLabels({qtTrId("文件"), qtTrId("最近打开")});
    tree->setHeaderHidden(true);
    tree->setRootIsDecorated(false);
    tree->setIndentation(0);
    tree->setUniformRowHeights(false);
    tree->setFrameShape(QFrame::NoFrame);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    v->addWidget(tree, 1);

    const QFont rowFont = monoFont(font(), 12);
    const QFont timeFont = monoFont(font(), 11);
    const QColor faint = themeColor(this, janus::plugin::ThemeToken::TextFaint);
    for (const auto& g : groupRecent(recent, QDate::currentDate())) {
        auto* gi = new QTreeWidgetItem(tree);
        gi->setText(0, QStringLiteral("%1  %2").arg(g.title).arg(g.rows.size()));
        gi->setData(0, Qt::UserRole + 1, g.title);
        gi->setFirstColumnSpanned(true);
        gi->setFlags(Qt::ItemIsEnabled);   // 组标题不可选/无路径
        QFont f = gi->font(0); f.setWeight(QFont::DemiBold); gi->setFont(0, f);
        gi->setExpanded(true);
        for (const auto& r : g.rows) {
            auto* it = new QTreeWidgetItem(gi);
            it->setText(0, QStringLiteral("%1\n%2").arg(r.fileName,
                QDir::toNativeSeparators(QFileInfo(r.path).absolutePath())));
            it->setFont(0, rowFont);
            it->setText(1, r.timeText);
            it->setFont(1, timeFont);
            it->setForeground(1, faint);
            it->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            it->setToolTip(0, r.path);
            it->setData(0, Qt::UserRole, r.path);
            it->setData(0, Qt::UserRole + 2, r.fileName);
            it->setSizeHint(0, QSize(0, 44));
        }
    }

    // 页脚:左「清空历史…」(危险描边),右 从历史中移除 / 在文件夹中显示 / 打开(主)。
    auto* footRowH = new QHBoxLayout;
    auto* clear = new QPushButton(qtTrId("清空历史…"), page);
    clear->setObjectName(QStringLiteral("histClear"));
    clear->setAutoDefault(false);
    clear->setProperty("janusDangerBtn", true);
    clear->setIcon(IconRepository::icon(QStringLiteral("trash"),
                                        themeColor(this, janus::plugin::ThemeToken::Danger), 14));
    footRowH->addWidget(clear);
    footRowH->addStretch(1);
    auto* removeOne = new QPushButton(qtTrId("从历史中移除"), page);
    removeOne->setObjectName(QStringLiteral("histRemove"));
    auto* reveal = new QPushButton(qtTrId("在文件夹中显示"), page);
    reveal->setObjectName(QStringLiteral("histReveal"));
    auto* open = new QPushButton(qtTrId("打开"), page);
    open->setObjectName(QStringLiteral("histOpen"));
    open->setProperty("janusPrimary", true);
    for (QPushButton* b : {removeOne, reveal, open}) {
        b->setAutoDefault(false);
        b->setEnabled(false);
        footRowH->addWidget(b);
    }
    v->addLayout(footRowH);
    const auto currentPath = [tree] {
        QTreeWidgetItem* it = tree->currentItem();
        return it ? it->data(0, Qt::UserRole).toString() : QString();
    };
    connect(tree, &QTreeWidget::currentItemChanged, this, [removeOne, reveal, open, currentPath] {
        const bool has = !currentPath().isEmpty();
        for (QPushButton* b : {removeOne, reveal, open}) b->setEnabled(has);
    });

    // 搜索过滤:文件名或所在文件夹名,不区分大小写;组标题随其可见子项显隐并更新条数。
    const int total = int(recent.size());
    connect(search, &QLineEdit::textChanged, this, [tree, histCount, total](const QString& raw) {
        const QString q = raw.trimmed();
        int hits = 0;
        for (int gi = 0; gi < tree->topLevelItemCount(); ++gi) {
            QTreeWidgetItem* group = tree->topLevelItem(gi);
            int visible = 0;
            for (int ri = 0; ri < group->childCount(); ++ri) {
                QTreeWidgetItem* row = group->child(ri);
                const QString path = row->data(0, Qt::UserRole).toString();
                const bool hit = q.isEmpty()
                    || row->data(0, Qt::UserRole + 2).toString().contains(q, Qt::CaseInsensitive)
                    || QFileInfo(path).absoluteDir().dirName().contains(q, Qt::CaseInsensitive);
                row->setHidden(!hit);
                if (hit) ++visible;
            }
            group->setHidden(visible == 0);
            group->setText(0, QStringLiteral("%1  %2").arg(group->data(0, Qt::UserRole + 1).toString())
                                                      .arg(visible));
            hits += visible;
        }
        histCount->setText(q.isEmpty() ? qtTrId("最近 %1 张").arg(total)
                                       : QStringLiteral("%1 / %2").arg(hits).arg(total));
    });

    // 双击或回车（itemActivated）打开文件行；组标题无路径 -> 忽略。离屏下合成鼠标双击
    // 不达 item-view，故同时接 itemActivated 走键盘路径（见 ui-test-constraints）。
    connect(tree, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem* it, int) { openHistoryItem(it); });
    connect(tree, &QTreeWidget::itemActivated, this,
            [this](QTreeWidgetItem* it, int) { openHistoryItem(it); });
    tree->installEventFilter(this);
    connect(open, &QPushButton::clicked, this, [this, tree] {
        if (QTreeWidgetItem* it = tree->currentItem()) openHistoryItem(it);
    });
    connect(reveal, &QPushButton::clicked, this, [this, currentPath] {
        const QString p = currentPath();
        if (!p.isEmpty()) emit revealRequested(p);
    });
    connect(removeOne, &QPushButton::clicked, this, [this, tree, currentPath] {
        const QString p = currentPath();
        if (p.isEmpty()) return;
        emit removeHistoryRequested(p);
        if (QTreeWidgetItem* it = tree->currentItem()) {
            QTreeWidgetItem* group = it->parent();
            delete it;
            if (group && group->childCount() == 0) delete group;
        }
    });
    // B5-11 清空前确认(只清记录,不删图片)。
    connect(clear, &QPushButton::clicked, this, [this, tree, total]() {
        BrandDialog::Frame frame;
        frame.title = qtTrId("清空浏览历史");
        frame.heading = qtTrId("清空全部 %1 条浏览历史？").arg(total);
        frame.body = qtTrId("只清除记录，不删除任何图片。");
        frame.iconId = QStringLiteral("trash");
        frame.tone = BrandDialog::Tone::Danger;
        frame.width = 480;
        frame.part = QStringLiteral("histClearBox");
        ChoiceDialog confirm(frame,
            {{qtTrId("取消"), BrandDialog::ButtonKind::Secondary, QStringLiteral("histClearCancel"), 0},
             {qtTrId("清空历史"), BrandDialog::ButtonKind::Danger, QStringLiteral("histClearConfirm"), 1}},
            themeModeOf(this), this);
        confirm.setObjectName(QStringLiteral("histClearDialog"));
        if (confirm.exec() != 1) return;
        emit clearHistoryRequested();
        tree->clear();
    });
    return page;
}

QWidget* InfoManagerDialog::buildPluginsPage(janus::plugin::IPluginManager* plugins,
                                             const QVariantMap& knownPlugins) {
    // S17:状态词与胶囊与插件中心同源(PluginHubModel 投影 + PluginStatusPill);这里只看不改,
    // 启停与详情去插件中心。按功能分组的顺序平铺(编辑 / 本地 AI / 工具 / 体验)。
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("infoPluginsPage"));
    auto* v = new QVBoxLayout(page);
    v->setSpacing(10);

    auto* tree = new QTreeWidget(page);
    tree->setObjectName(QStringLiteral("plugList"));
    tree->setColumnCount(4);
    tree->setHeaderLabels({qtTrId("插件"), qtTrId("分类"), qtTrId("版本"), qtTrId("状态")});
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setSelectionMode(QAbstractItemView::NoSelection);
    tree->setFocusPolicy(Qt::NoFocus);
    tree->setItemDelegate(new PluginTableDelegate(tree));
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(PlugColName, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(PlugColCategory, QHeaderView::Fixed);
    tree->header()->setSectionResizeMode(PlugColVersion, QHeaderView::Fixed);
    tree->header()->setSectionResizeMode(PlugColStatus, QHeaderView::Fixed);
    tree->header()->resizeSection(PlugColCategory, 110);
    tree->header()->resizeSection(PlugColVersion, 90);
    tree->header()->resizeSection(PlugColStatus, 150);
    v->addWidget(tree, 1);

    auto* foot = new QHBoxLayout;
    auto* stats = new QLabel(page);
    stats->setObjectName(QStringLiteral("infoPluginStats"));
    stats->setStyleSheet(QStringLiteral("color:%1;").arg(themeColor(this, janus::plugin::ThemeToken::TextFaint).name()));
    foot->addWidget(stats, 1);
    auto* rescan = new QPushButton(qtTrId("重新扫描"), page);
    rescan->setObjectName(QStringLiteral("infoPluginRescan"));
    rescan->setAutoDefault(false);
    rescan->setEnabled(plugins != nullptr);
    foot->addWidget(rescan);
    auto* manage = new QPushButton(qtTrId("在插件中心管理…"), page);
    manage->setObjectName(QStringLiteral("infoPluginManage"));
    manage->setProperty("janusPrimary", true);
    manage->setAutoDefault(false);
    foot->addWidget(manage);
    v->addLayout(foot);

    const QFont mono = monoFont(font(), 12);
    // 插件中心记下的、这次没扫到的也列出来(「未找到」),两处说法一致。
    const auto fill = [tree, stats, mono, knownPlugins](QVector<HubItem> items) {
        items += missingPlugins(items, knownPlugins);
        tree->clear();
        for (const auto& g : groupHubByCategory(items)) {
            for (const HubItem& h : g.rows) {
                auto* it = new QTreeWidgetItem(tree);
                it->setText(PlugColName, h.name);
                it->setData(PlugColName, kPluginIdRole, h.id);
                it->setText(PlugColCategory, g.title);
                it->setText(PlugColVersion, h.version.isEmpty() ? QStringLiteral("—") : h.version);
                it->setFont(PlugColVersion, mono);
                it->setText(PlugColStatus, hubStatusText(h));
                it->setData(PlugColStatus, kPluginToneRole, hubStatusTone(h));
                if (!h.error.isEmpty()) it->setToolTip(PlugColStatus, h.error);
            }
        }
        const HubStats s = hubStats(items);
        stats->setText(qtTrId("已扫描 %1 个插件 · %2 已启用").arg(s.scanned).arg(s.enabled)
                       + QStringLiteral(" · ") + qtTrId("切换启停将在下次启动生效。"));
    };
    fill(plugins ? toHubItems(plugins->entries()) : QVector<HubItem>{});
    connect(rescan, &QPushButton::clicked, this, [plugins, fill] {
        if (!plugins) return;
        plugins->scan(hubPluginsDir());   // 只登记新条目(DLL 不热装,同插件中心)
        fill(toHubItems(plugins->entries()));
    });
    connect(manage, &QPushButton::clicked, this, [this] {
        emit manageInHubRequested();
        accept();
    });
    return page;
}

void InfoManagerDialog::openHistoryItem(QTreeWidgetItem* item) {
    if (!item) return;
    const QString p = item->data(0, Qt::UserRole).toString();
    if (p.isEmpty()) return;
    emit openRequested(p);
    accept();
}

bool InfoManagerDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_histTree && event->type() == QEvent::KeyPress) {
        const auto* keyEvent = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers mods = keyEvent->modifiers() & ~Qt::KeypadModifier;
        if (mods == Qt::NoModifier
            && (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)) {
            if (QTreeWidgetItem* item = m_histTree->currentItem();
                item && !item->data(0, Qt::UserRole).toString().isEmpty()) {
                openHistoryItem(item);
                return true;
            }
        }
    }
    return QDialog::eventFilter(watched, event);
}

}  // namespace janus::ui
