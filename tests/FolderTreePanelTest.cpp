#include "FolderTreePanel.h"

#include <QProgressBar>
#include <QLabel>
#include <QFileSystemModel>
#include <QTreeView>
#include <QtTest/QtTest>
#include <QListWidget>
#include <QSignalSpy>

using janus::ui::FolderTreePanel;

class FolderTreePanelTest : public QObject {
    Q_OBJECT
private slots:
    // S-BROWSE 片5:驱动器行内嵌用量条——顶级(盘)行 sizeHint 比普通行
    // 加高约一个字高(真盘环境宽松口径:至少一个盘可见即断)。
    void driveRowsAreTallerForUsageBar() {
        FolderTreePanel panel;
        auto* tree = panel.findChild<QTreeView*>();
        QVERIFY(tree);
        auto* model = qobject_cast<QFileSystemModel*>(tree->model());
        QVERIFY(model);
        const QModelIndex root = model->index(model->rootPath());
        QTRY_VERIFY_WITH_TIMEOUT(model->rowCount(root) >= 1, 5000);
        const QModelIndex drive = model->index(0, 0, root);
        QVERIFY(drive.isValid());
        const QRect driveRect = tree->visualRect(drive);
        // 展开一个盘拿子行做对照可能有权限噪声——用字高标尺宽松断言。
        QVERIFY2(driveRect.height()
                     >= tree->fontMetrics().height() * 2,
                 qPrintable(QString::number(driveRect.height())));
    }

    void quickAccessHasStandardLocations() {
        FolderTreePanel panel;
        auto* list = panel.findChild<QListWidget*>();
        QVERIFY(list);
        QVERIFY(list->count() >= 1);
        for (int i = 0; i < list->count(); ++i)
            QVERIFY(!list->item(i)->data(Qt::UserRole).toString().isEmpty());
    }
    void activatingQuickItemEmitsNavigate() {
        FolderTreePanel panel;
        auto* list = panel.findChild<QListWidget*>();
        QVERIFY(list && list->count() >= 1);
        QSignalSpy spy(&panel, &FolderTreePanel::navigate);
        list->setCurrentRow(0);
        QTest::keyClick(list, Qt::Key_Return);   // 键盘激活（离屏可靠）
        QTRY_COMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(),
                 list->item(0)->data(Qt::UserRole).toString());
    }
    void setCurrentDirSyncsQuickAccess() {
        FolderTreePanel panel;
        auto* list = panel.findChild<QListWidget*>();
        QVERIFY(list && list->count() >= 1);
        const QString p = list->item(0)->data(Qt::UserRole).toString();
        QSignalSpy spy(&panel, &FolderTreePanel::navigate);
        panel.setCurrentDir(p);
        QCOMPARE(list->currentRow(), 0);          // 快速访问选中已同步
        QCOMPARE(spy.count(), 0);                 // setCurrentDir 不得发 navigate
    }

    // 片8:收藏夹分区——注入去重父目录后列表可见、行数与数据正确,
    // 点击发 navigate;空集整区隐藏。
    void favoriteDirsSectionShowsAndNavigates() {
        janus::ui::FolderTreePanel panel;
        auto* title = panel.findChild<QLabel*>(QStringLiteral("favDirsTitle"));
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("favDirsList"));
        QVERIFY(title && list);
        QVERIFY(!title->isVisibleTo(&panel));   // 初始空:隐藏
        QVERIFY(!list->isVisibleTo(&panel));

        const QString dirA = QDir::homePath();
        panel.setFavoriteDirs({dirA, QStringLiteral("C:/photos/挪威精选")});
        QCOMPARE(panel.favoriteDirCountForTest(), 2);
        QVERIFY(title->isVisibleTo(&panel));
        QVERIFY(list->isVisibleTo(&panel));
        QCOMPARE(list->item(0)->data(Qt::UserRole).toString(), dirA);

        QSignalSpy spy(&panel, &janus::ui::FolderTreePanel::navigate);
        emit list->itemClicked(list->item(0));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), dirA);

        panel.setFavoriteDirs({});              // 清空:回隐藏
        QCOMPARE(panel.favoriteDirCountForTest(), 0);
        QVERIFY(!title->isVisibleTo(&panel));
        QVERIFY(!list->isVisibleTo(&panel));
    }

    // 磁盘用量条:setCurrentDir 后可见且文案含「已用/剩余」。
    void diskBarShowsUsage() {
        janus::ui::FolderTreePanel panel;
        panel.setCurrentDir(QDir::homePath());
        auto* bar = panel.findChild<QProgressBar*>(QStringLiteral("treeDiskBar"));
        auto* lbl = panel.findChild<QLabel*>(QStringLiteral("treeDiskLabel"));
        QVERIFY(bar && lbl);
        QVERIFY(bar->isVisibleTo(&panel));
        QVERIFY(bar->value() >= 0 && bar->value() <= 100);
        QVERIFY(lbl->text().contains(QStringLiteral("已用")));
        QVERIFY(lbl->text().contains(QStringLiteral("剩余")));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(FolderTreePanel, FolderTreePanelTest)
#include "FolderTreePanelTest.moc"
