#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/plugin/PluginManager.h"

#include <QtTest>
#include <QAbstractItemModel>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLineEdit>
#include <QListView>
#include <QTemporaryDir>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, int bytesHint, QColor color) {
    QImage image(64, 64, QImage::Format_RGB32);
    image.fill(color);

    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG"))
        qFatal("failed to write test image: %s", qPrintable(path));

    QFile file(path);
    if (file.open(QIODevice::Append))
        file.write(QByteArray(bytesHint, 'x'));
    return path;
}

QListView* thumbnailView(ui::MainWindow& window) {
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    return dock ? dock->findChild<QListView*>() : nullptr;
}

QStringList navigatorNames(core::IDirectoryNavigator* nav) {
    QStringList names;
    for (const QString& path : nav->entries())
        names << QFileInfo(path).fileName();
    return names;
}

}  // namespace

class SortingPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void pluginAddsControlsAndDrivesNavigator();
};

void SortingPluginUiTest::pluginAddsControlsAndDrivesNavigator() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString small = writeImage(dir, QStringLiteral("cat-small.png"), 1, QColor(200, 40, 40));
    writeImage(dir, QStringLiteral("cat-large.png"), 300, QColor(40, 200, 40));
    writeImage(dir, QStringLiteral("dog-middle.png"), 120, QColor(40, 40, 200));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SortingPluginUi"));
    cfg.remove(QStringLiteral("plugins/sorting/sortMode"));
    cfg.remove(QStringLiteral("plugins/sorting/descending"));
    cfg.remove(QStringLiteral("plugins/sorting/filter"));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    QVERIFY(ctx.navigator()->setCurrent(small));

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    const QString pluginsDir = QDir(QCoreApplication::applicationDirPath())
                                   .absoluteFilePath(QStringLiteral("plugins"));
    plugins.scan(pluginsDir);
    QVERIFY(plugins.loadAll() >= 1);
    bool sortingLoaded = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.sorting"))
            sortingLoaded = entry.state == plugin::PluginState::Active;
    }
    QVERIFY(sortingLoaded);

    auto* combo = window.findChild<QComboBox*>(QStringLiteral("sortingSortCombo"));
    auto* desc = window.findChild<QCheckBox*>(QStringLiteral("sortingDescendingCheck"));
    auto* filter = window.findChild<QLineEdit*>(QStringLiteral("sortingFilterEdit"));
    QVERIFY(combo);
    QVERIFY(desc);
    QVERIFY(filter);
    // S-MAIN 坞控制条形态:控件携带全局 QSS 造型属性(minisel 壳/方框勾选)。
    QVERIFY(combo->property("janusMiniSel").toBool());
    QVERIFY(desc->property("janusDockCheck").toBool());
    QVERIFY(filter->property("janusMiniSel").toBool());

    QListView* thumbs = thumbnailView(window);
    QVERIFY(thumbs);
    QAbstractItemModel* model = thumbs->model();
    QVERIFY(model);

    const int sizeIndex = combo->findData(QStringLiteral("size"));
    QVERIFY(sizeIndex >= 0);
    combo->setCurrentIndex(sizeIndex);
    desc->setChecked(true);
    QTRY_COMPARE_WITH_TIMEOUT(ctx.navigator()->sortMode(), QStringLiteral("size"), 2000);
    QVERIFY(ctx.navigator()->sortDescending());
    QCOMPARE(navigatorNames(ctx.navigator()),
             (QStringList{QStringLiteral("cat-large.png"),
                          QStringLiteral("dog-middle.png"),
                          QStringLiteral("cat-small.png")}));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, 2000);

    filter->setText(QStringLiteral("cat"));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.navigator()->count(), 2, 2000);
    QCOMPARE(ctx.navigator()->unfilteredCount(), 3);
    QCOMPARE(navigatorNames(ctx.navigator()),
             (QStringList{QStringLiteral("cat-large.png"),
                          QStringLiteral("cat-small.png")}));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 2, 2000);
    QCOMPARE(cfg.get(QStringLiteral("plugins/sorting/filter"), {}).toString(), QStringLiteral("cat"));
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    SortingPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "SortingPluginUiTest.moc"
