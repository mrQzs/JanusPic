// 信息与管理 · 统一对话框单测：轨/堆叠定位、属性页直方图、历史打开/清空、插件即时启停。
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
    void history_clearEmitsAndEmptiesTree();
    void plugins_toggleAppliesImmediately();
    void plugins_groupedByTier();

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

void InfoManagerDialogTest::plugins_toggleAppliesImmediately() {
    FakePluginManager mgr;
    mgr.m_entries << plug(QStringLiteral("P13"), QStringLiteral("调色"), 1, true);
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), {}, &mgr,
                              ui::InfoManagerDialog::Page::Plugins);
    QCheckBox* sw = nullptr;
    for (auto* b : dlg.findChildren<QCheckBox*>())
        if (b->property("pluginId").toString() == QStringLiteral("P13")) sw = b;
    QVERIFY(sw);
    QVERIFY(sw->isChecked());
    QCOMPARE(mgr.calls, 0);          // 构造期不应触发
    sw->setChecked(false);
    QCOMPARE(mgr.calls, 1);
    QCOMPARE(mgr.lastId, QStringLiteral("P13"));
    QCOMPARE(mgr.lastEnabled, false);
}

void InfoManagerDialogTest::plugins_groupedByTier() {
    FakePluginManager mgr;
    mgr.m_entries << plug(QStringLiteral("P01"), QStringLiteral("排序"), 0, true)
                  << plug(QStringLiteral("P13"), QStringLiteral("调色"), 1, true);
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), {}, &mgr,
                              ui::InfoManagerDialog::Page::Plugins);
    auto* tree = dlg.findChild<QTreeWidget*>(QStringLiteral("plugList"));
    QVERIFY(tree);
    QCOMPARE(tree->topLevelItemCount(), 2);   // 两个 tier 组
}

QTEST_MAIN(InfoManagerDialogTest)
#include "InfoManagerDialogTest.moc"
