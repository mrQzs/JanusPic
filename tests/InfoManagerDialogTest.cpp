// 信息与管理 · 统一对话框单测：轨/堆叠定位、属性页直方图、历史打开/清空、插件状态与插件中心一致。
// InfoManagerDialog 为 ui/src 私有类，直接编译其源文件（连带 InfoManagerModel/ImageHistogram）。
// 离屏下合成鼠标双击不达 item-view，故历史「打开」用 QMetaObject::invokeMethod 触发
// itemDoubleClicked 信号（与原 RecentHistoryDialogTest 相同手法）。

#include "InfoManagerDialog.h"
#include "ImageHistogram.h"

#include "janus/core/ImageMetadata.h"
#include "janus/core/RecentFiles.h"
#include "janus/plugin/PluginManager.h"

#include <QLineEdit>
#include <QtTest>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QTreeWidgetItem>

using namespace janus;

namespace {

// 最小 IPluginManager 假实现：entries() 给定，setPluginEnabled 记录调用。
class FakePluginManager : public plugin::IPluginManager {
public:
    QList<plugin::PluginEntry> m_entries;
    QString lastId;
    bool    lastEnabled = false;
    int     calls = 0;

    void scan(const QString&) override {}
    int  loadAll() override { return 0; }
    void unloadAll() override {}
    QList<plugin::PluginEntry> entries() const override { return m_entries; }
    void setPluginEnabled(const QString& id, bool en) override {
        lastId = id; lastEnabled = en; ++calls;
    }
    bool isPluginEnabled(const QString& id) const override {
        for (const auto& e : m_entries) if (e.metadata.id == id) return e.enabled;
        return false;
    }
};

plugin::PluginEntry plug(const QString& id, const QString& name, int tier, bool enabled) {
    plugin::PluginEntry e;
    e.metadata.id = id; e.metadata.name = name; e.metadata.tier = tier;
    e.enabled = enabled; e.state = plugin::PluginState::Active;
    return e;
}

QList<core::RecentEntry> oneRecent(const QString& path) {
    QList<core::RecentEntry> es;
    es.append({path, QDateTime::currentDateTime()});
    return es;
}

// 第一个文件子项（跳过组标题）。
QTreeWidgetItem* firstFileItem(QTreeWidget* tree) {
    for (int i = 0; i < tree->topLevelItemCount(); ++i)
        if (tree->topLevelItem(i)->childCount() > 0)
            return tree->topLevelItem(i)->child(0);
    return nullptr;
}

}  // namespace

class InfoManagerDialogTest : public QObject {
    Q_OBJECT
private slots:
    void initialPage_locatesRequestedPage();
    void rail_switchesStack();
    void properties_withImageShowsHistogram();
    void properties_noImageHidesAside();
    void properties_previewUsesOriginalDimensions() {
        QImage preview(64, 48, QImage::Format_ARGB32);
        preview.fill(Qt::red);
        ui::InfoManagerDialog dialog(QStringLiteral("large.tif"), {}, preview, {}, nullptr,
            ui::InfoManagerDialog::Page::Properties, nullptr, QSize(48000, 32000));
        const auto* dims = dialog.findChild<QLabel*>(QStringLiteral("propDims"));
        QVERIFY(dims);
        QVERIFY(dims->text().contains(QStringLiteral("48000 × 32000")));
        const auto* label = dialog.findChild<QLabel*>(QStringLiteral("propHistogramLabel"));
        QVERIFY(label);
        // B5-10:标题「RGB 直方图」+ 单独的「预览采样」胶囊。
        QCOMPARE(label->text(), qtTrId("RGB 直方图"));
        const auto* sampled = dialog.findChild<QLabel*>(QStringLiteral("propHistogramSampled"));
        QVERIFY(sampled && !sampled->isHidden());
        const auto* histogram = dialog.findChild<ui::HistogramView*>();
        QVERIFY(histogram);
        QCOMPARE(histogram->histogram().total, 64u * 48u);
    }
    // B5-10「按原图精确计算」:有任务才出开关;打开后按原图逐块统计,关掉回到预览。
    void properties_exactHistogramSwitchesToOriginal() {
        QImage full(700, 600, QImage::Format_ARGB32);
        full.fill(Qt::blue);
        for (int y = 0; y < 100; ++y)
            for (int x = 0; x < 700; ++x) full.setPixel(x, y, qRgb(255, 0, 0));
        const QImage preview = full.scaled(70, 60);
        ui::InfoManagerDialog dialog(QStringLiteral("large.tif"), {}, preview, {}, nullptr,
            ui::InfoManagerDialog::Page::Properties, nullptr, full.size());
        auto* row = dialog.findChild<QWidget*>(QStringLiteral("propHistogramExactRow"));
        QVERIFY(row && row->isHidden());   // 没给任务不出开关
        dialog.setExactHistogramJob([full](const std::atomic_bool* cancel, const std::function<void(int)>& progress) {
            return ui::computeRgbHistogramTiled(full.size(), [&full](const QRect& r, const std::atomic_bool*) {
                return full.copy(r);
            }, cancel, progress);
        });
        QVERIFY(!row->isHidden());
        auto* exact = dialog.findChild<QCheckBox*>(QStringLiteral("propHistogramExact"));
        auto* pill = dialog.findChild<QLabel*>(QStringLiteral("propHistogramSampled"));
        const auto* histogram = dialog.findChild<ui::HistogramView*>();
        QVERIFY(exact && pill && histogram);
        exact->setChecked(true);
        QTRY_COMPARE(histogram->histogram().total, 700u * 600u);
        QCOMPARE(histogram->histogram().r[255], 700u * 100u);
        QCOMPARE(pill->text(), qtTrId("原图"));
        exact->setChecked(false);
        QCOMPARE(histogram->histogram().total, 70u * 60u);
        QCOMPARE(pill->text(), qtTrId("预览采样"));
    }

    void propertiesMetadataOnlyDoesNotInventAHistogram() {
        ui::InfoManagerDialog dialog(QStringLiteral("exact.tif"), {}, {}, {}, nullptr,
            ui::InfoManagerDialog::Page::Properties, nullptr, QSize(3000, 2000));
        const auto* dims = dialog.findChild<QLabel*>(QStringLiteral("propDims"));
        QVERIFY(dims && dims->text().contains(QStringLiteral("3000 × 2000")));
        QVERIFY(!dialog.findChild<QWidget*>(QStringLiteral("propAside"))->isHidden());
        QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("propHistogramLabel"))->isHidden());
        QVERIFY(dialog.findChild<ui::HistogramView*>()->isHidden());
    }
    void history_doubleClickFileEmitsOpen();
    void history_doubleClickGroupHeaderNoOpen();
    void history_returnOnHeaderOrEmptyDoesNotCloseDialog();
    void history_clearEmitsAndEmptiesTree();
    void plugins_statusWordsMatchHub();
    void plugins_flatListAndManageInHub();

    // P10:历史搜索过滤+计数;属性页脚动作钮存在。
    void historySearchAndFooters() {
        QList<janus::core::RecentEntry> recent;
        janus::core::RecentEntry e1;
        e1.path = QStringLiteral("C:/pics/sunset.jpg");
        e1.lastOpened = QDateTime::currentDateTime();
        janus::core::RecentEntry e2;
        e2.path = QStringLiteral("C:/pics/mountain.png");
        e2.lastOpened = QDateTime::currentDateTime();
        recent << e1 << e2;
        QImage img(8, 8, QImage::Format_RGB32);
        img.fill(Qt::gray);
        janus::core::ImageMetadata meta;
        ui::InfoManagerDialog dlg(QStringLiteral("x.jpg"), meta, img, recent, nullptr);
        auto* search = dlg.findChild<QLineEdit*>(QStringLiteral("histSearch"));
        auto* count = dlg.findChild<QLabel*>(QStringLiteral("histCount"));
        auto* tree = dlg.findChild<QTreeWidget*>(QStringLiteral("histList"));
        QVERIFY(search && count && tree);
        QVERIFY(count->text().contains(QStringLiteral("2")));
        search->setText(QStringLiteral("sunset"));
        int visibleRows = 0;
        for (int gi = 0; gi < tree->topLevelItemCount(); ++gi) {
            auto* g = tree->topLevelItem(gi);
            if (g->isHidden()) continue;
            for (int ri = 0; ri < g->childCount(); ++ri)
                if (!g->child(ri)->isHidden()) ++visibleRows;
        }
        QCOMPARE(visibleRows, 1);
        QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("propCopyAll")));
        QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("propShowInFolder")));
    }
};

void InfoManagerDialogTest::initialPage_locatesRequestedPage() {
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QStringLiteral("a.jpg"), meta, QImage(), {}, nullptr,
                              ui::InfoManagerDialog::Page::History);
    auto* stack = dlg.findChild<QStackedWidget*>(QStringLiteral("infoStack"));
    QVERIFY(stack);
    QCOMPARE(stack->currentWidget()->objectName(), QStringLiteral("infoHistoryPage"));
}

void InfoManagerDialogTest::rail_switchesStack() {
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QStringLiteral("a.jpg"), meta, QImage(), {}, nullptr,
                              ui::InfoManagerDialog::Page::Properties);
    auto* rail = dlg.findChild<QListWidget*>(QStringLiteral("infoRail"));
    auto* stack = dlg.findChild<QStackedWidget*>(QStringLiteral("infoStack"));
    QVERIFY(rail && stack);
    rail->setCurrentRow(2);
    QCOMPARE(stack->currentWidget()->objectName(), QStringLiteral("infoPluginsPage"));
}

void InfoManagerDialogTest::properties_withImageShowsHistogram() {
    QImage img(16, 16, QImage::Format_ARGB32);
    img.fill(QColor(255, 0, 0));
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QStringLiteral("red.png"), meta, img, {}, nullptr,
                              ui::InfoManagerDialog::Page::Properties);
    auto* histo = dlg.findChild<ui::HistogramView*>();
    QVERIFY(histo);
    QCOMPARE(histo->histogram().total, 256u);
    auto* dims = dlg.findChild<QLabel*>(QStringLiteral("propDims"));
    QVERIFY(dims && dims->text().contains(QStringLiteral("16 × 16")));
    QCOMPARE(dlg.findChild<QLabel*>(QStringLiteral("propHistogramLabel"))->text(), qtTrId("RGB 直方图"));   // B5-10
    auto* aside = dlg.findChild<QWidget*>(QStringLiteral("propAside"));
    QVERIFY(aside && !aside->isHidden());
}

void InfoManagerDialogTest::properties_noImageHidesAside() {
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), {}, nullptr,
                              ui::InfoManagerDialog::Page::Properties);
    QVERIFY(!dlg.findChild<ui::HistogramView*>() ||
            dlg.findChild<QWidget*>(QStringLiteral("propAside"))->isHidden());
    auto* aside = dlg.findChild<QWidget*>(QStringLiteral("propAside"));
    QVERIFY(aside);
    QVERIFY(aside->isHidden());
}

void InfoManagerDialogTest::history_doubleClickFileEmitsOpen() {
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), oneRecent(QStringLiteral("D:/photos/a.jpg")),
                              nullptr, ui::InfoManagerDialog::Page::History);
    auto* tree = dlg.findChild<QTreeWidget*>(QStringLiteral("histList"));
    QVERIFY(tree);
    QTreeWidgetItem* file = firstFileItem(tree);
    QVERIFY(file);
    QSignalSpy spy(&dlg, &ui::InfoManagerDialog::openRequested);
    QMetaObject::invokeMethod(tree, "itemDoubleClicked",
                              Q_ARG(QTreeWidgetItem*, file), Q_ARG(int, 0));
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().first().toString(), QStringLiteral("D:/photos/a.jpg"));
}

void InfoManagerDialogTest::history_doubleClickGroupHeaderNoOpen() {
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), oneRecent(QStringLiteral("D:/photos/a.jpg")),
                              nullptr, ui::InfoManagerDialog::Page::History);
    auto* tree = dlg.findChild<QTreeWidget*>(QStringLiteral("histList"));
    QVERIFY(tree && tree->topLevelItemCount() > 0);
    QTreeWidgetItem* header = tree->topLevelItem(0);   // 组标题，无路径
    QSignalSpy spy(&dlg, &ui::InfoManagerDialog::openRequested);
    QMetaObject::invokeMethod(tree, "itemDoubleClicked",
                              Q_ARG(QTreeWidgetItem*, header), Q_ARG(int, 0));
    QCOMPARE(spy.count(), 0);
}

void InfoManagerDialogTest::history_returnOnHeaderOrEmptyDoesNotCloseDialog() {
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), oneRecent(QStringLiteral("D:/photos/a.jpg")),
                              nullptr, ui::InfoManagerDialog::Page::History);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));

    auto* box = dlg.findChild<QDialogButtonBox*>();
    QVERIFY(box);
    QPushButton* closeBtn = box->button(QDialogButtonBox::Close);
    QVERIFY(closeBtn);
    QVERIFY(!closeBtn->autoDefault());
    QVERIFY(!closeBtn->isDefault());

    auto* tree = dlg.findChild<QTreeWidget*>(QStringLiteral("histList"));
    QVERIFY(tree && tree->topLevelItemCount() > 0);

    QSignalSpy rejectedSpy(&dlg, &QDialog::rejected);
    QSignalSpy openSpy(&dlg, &ui::InfoManagerDialog::openRequested);

    tree->setFocus();
    tree->setCurrentItem(nullptr);
    QTest::keyClick(tree, Qt::Key_Return);
    QCoreApplication::processEvents();
    QCOMPARE(rejectedSpy.count(), 0);
    QCOMPARE(openSpy.count(), 0);
    QVERIFY(dlg.isVisible());

    QTreeWidgetItem* header = tree->topLevelItem(0);
    QVERIFY(header && header->data(0, Qt::UserRole).toString().isEmpty());
    tree->setCurrentItem(header);
    QTest::keyClick(tree, Qt::Key_Return);
    QCoreApplication::processEvents();
    QCOMPARE(rejectedSpy.count(), 0);
    QCOMPARE(openSpy.count(), 0);
    QVERIFY(dlg.isVisible());

    QTreeWidgetItem* file = firstFileItem(tree);
    QVERIFY(file);
    tree->setCurrentItem(file);
    QTest::keyClick(tree, Qt::Key_Return);
    QCOMPARE(openSpy.count(), 1);
    QCOMPARE(rejectedSpy.count(), 0);
}

void InfoManagerDialogTest::history_clearEmitsAndEmptiesTree() {
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), oneRecent(QStringLiteral("D:/photos/a.jpg")),
                              nullptr, ui::InfoManagerDialog::Page::History);
    auto* tree = dlg.findChild<QTreeWidget*>(QStringLiteral("histList"));
    auto* clear = dlg.findChild<QPushButton*>(QStringLiteral("histClear"));
    QVERIFY(tree && clear);
    QSignalSpy spy(&dlg, &ui::InfoManagerDialog::clearHistoryRequested);
    // B5-11:清空前先确认;在确认框里点「清空历史」。
    QTimer::singleShot(0, &dlg, [&dlg] {
        auto* confirm = dlg.findChild<QDialog*>(QStringLiteral("histClearDialog"));
        if (auto* go = confirm ? confirm->findChild<QPushButton*>(QStringLiteral("histClearConfirm")) : nullptr)
            go->click();
    });
    clear->click();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(tree->topLevelItemCount(), 0);
}

// S17:状态词与插件中心同一判定(运行态优先,未加载看下次启动的开关),只看不改。
void InfoManagerDialogTest::plugins_statusWordsMatchHub() {
    FakePluginManager mgr;
    auto off = plug(QStringLiteral("P02"), QStringLiteral("水印"), 1, false);
    off.state = plugin::PluginState::Unloaded;
    auto pending = plug(QStringLiteral("P03"), QStringLiteral("超分"), 1, true);
    pending.state = plugin::PluginState::Unloaded;
    auto failed = plug(QStringLiteral("P04"), QStringLiteral("抠图"), 1, true);
    failed.state = plugin::PluginState::Error;
    failed.error = QStringLiteral("missing model");
    mgr.m_entries << plug(QStringLiteral("P01"), QStringLiteral("调色"), 1, true) << off << pending << failed;
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), {}, &mgr,
                              ui::InfoManagerDialog::Page::Plugins);
    auto* tree = dlg.findChild<QTreeWidget*>(QStringLiteral("plugList"));
    QVERIFY(tree);
    QCOMPARE(tree->columnCount(), 4);
    QHash<QString, QString> status;
    for (int i = 0; i < tree->topLevelItemCount(); ++i)
        status.insert(tree->topLevelItem(i)->text(0), tree->topLevelItem(i)->text(3));
    QCOMPARE(status.value(QStringLiteral("调色")), QStringLiteral("已启用"));
    QCOMPARE(status.value(QStringLiteral("水印")), QStringLiteral("已禁用"));
    QCOMPARE(status.value(QStringLiteral("超分")), QStringLiteral("启用后需重启"));
    QCOMPARE(status.value(QStringLiteral("抠图")), QStringLiteral("加载失败"));
    // 启停去插件中心:插件页没有勾选框(属性页的「按原图精确计算」开关不算)。
    auto* stack = dlg.findChild<QStackedWidget*>(QStringLiteral("infoStack"));
    QVERIFY(stack && stack->widget(2)->findChildren<QCheckBox*>().isEmpty());
    QCOMPARE(mgr.calls, 0);
    auto* stats = dlg.findChild<QLabel*>(QStringLiteral("infoPluginStats"));
    QVERIFY(stats && stats->text().contains(QStringLiteral("已扫描 4 个插件")));
}

void InfoManagerDialogTest::plugins_flatListAndManageInHub() {
    FakePluginManager mgr;
    mgr.m_entries << plug(QStringLiteral("P01"), QStringLiteral("排序"), 0, true)
                  << plug(QStringLiteral("P13"), QStringLiteral("调色"), 1, true);
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), {}, &mgr,
                              ui::InfoManagerDialog::Page::Plugins);
    auto* tree = dlg.findChild<QTreeWidget*>(QStringLiteral("plugList"));
    QVERIFY(tree);
    QCOMPARE(tree->topLevelItemCount(), 2);   // 平铺,无分组头
    QCOMPARE(tree->topLevelItem(0)->childCount(), 0);
    QSignalSpy manage(&dlg, &ui::InfoManagerDialog::manageInHubRequested);
    auto* btn = dlg.findChild<QPushButton*>(QStringLiteral("infoPluginManage"));
    QVERIFY(btn);
    btn->click();
    QCOMPARE(manage.count(), 1);
    QCOMPARE(dlg.result(), int(QDialog::Accepted));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(InfoManagerDialog, InfoManagerDialogTest)
#include "InfoManagerDialogTest.moc"
