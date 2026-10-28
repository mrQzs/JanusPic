// B7-T4 编辑记录接进主窗口:编辑落盘、重开套用、撤销回原图、原图被改写不套用、离开不再问保存。
#include "janus/ui/MainWindow.h"
#include "janus/ui/IDocumentChangeUiService.h"
#include "janus/ui/IImageEditUiService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/EditRecord.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/ServiceLocator.h"

#include <QDir>
#include <QTemporaryDir>
#include <QtTest>

using namespace janus;

namespace {

QImage tile(Qt::GlobalColor color) {
    QImage image(64, 48, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}

class Config final : public base::IConfigStore {
public:
    explicit Config(const QString& recordDir) { values.insert(QStringLiteral("edit/recordDir"), recordDir); }
    QVariant get(const QString& key, const QVariant& fallback = {}) const override { return values.value(key, fallback); }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

// 记录目录与图片放在测试级的临时目录里,两个 Env 共用 = 模拟关掉程序再打开。
struct Env {
    explicit Env(const QString& root) : root(root) { ctx.registerBuiltinImageSources(); }
    QString root;
    Config cfg{root + QStringLiteral("/edits")};
    core::CoreContext ctx{&base::Logger::instance(), &cfg};
    ui::MainWindow window{&ctx};
    ui::IImageEditUiService* edit = ctx.services()->get<ui::IImageEditUiService>();
    ui::IDocumentChangeUiService* guard = ctx.services()->get<ui::IDocumentChangeUiService>();
    QString image(const QString& name, Qt::GlobalColor color = Qt::blue) {
        const QString path = QDir(root).absoluteFilePath(name);
        tile(color).save(path);
        return path;
    }
    bool ready(const QString& path) {
        return QTest::qWaitFor([&] {
            const auto snapshot = edit->captureSnapshot();
            return snapshot.isValid() && snapshot.path == path;
        }, 5000);
    }
    QColor shown() { return edit->currentImage().pixelColor(0, 0); }
};

}  // namespace

class MainWindowEditRecordTest final : public QObject {
    Q_OBJECT
private slots:
    void editIsRestoredAfterRestartAndUndoGoesBackToOriginal() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QString a, b;
        {
            Env e(tmp.path());
            a = e.image(QStringLiteral("a.png"));
            b = e.image(QStringLiteral("b.png"), Qt::green);
            e.window.openImage(a);
            QVERIFY(e.ready(a));
            QVERIFY(e.edit->applyRaster(tile(Qt::red), QStringLiteral("标注"), QStringLiteral("5 个图层"),
                                        e.edit->captureSnapshot().version));
            QCOMPARE(e.shown(), QColor(Qt::red));
            QVERIFY(e.guard->confirmDocumentChange());   // 记录会自动存下:离开不再问保存
            e.window.openImage(b);
            QVERIFY(e.ready(b));
        }
        core::EditRecordStore store(tmp.path() + QStringLiteral("/edits"));
        const auto record = store.find(a, 0);
        QVERIFY(record);
        QCOMPARE(record->steps.size(), 1);
        QCOMPARE(record->steps.first().title, QStringLiteral("标注"));
        QVERIFY(!store.find(b, 0));                      // 只是看过的图不建记录
        QCOMPARE(QImage(a).pixelColor(0, 0), QColor(Qt::blue));   // 原图没被写

        Env again(tmp.path());                           // 「重开程序」
        again.window.openImage(a);
        QVERIFY(again.ready(a));
        QTRY_COMPARE(again.shown(), QColor(Qt::red));    // 上次的编辑又回来了
        QVERIFY(again.edit->undo());
        QCOMPARE(again.shown(), QColor(Qt::blue));       // 撤销回到原图
        QVERIFY(again.edit->redo());
        QCOMPARE(again.shown(), QColor(Qt::red));
    }

    void rewrittenOriginalIsNotRestored() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QString a;
        {
            Env e(tmp.path());
            a = e.image(QStringLiteral("a.png"));
            const QString b = e.image(QStringLiteral("b.png"), Qt::green);
            e.window.openImage(a);
            QVERIFY(e.ready(a));
            QVERIFY(e.edit->applyRaster(tile(Qt::red), QStringLiteral("标注"), QString(),
                                        e.edit->captureSnapshot().version));
            e.window.openImage(b);
            QVERIFY(e.ready(b));
        }
        tile(Qt::yellow).save(a);                        // 外部改写了原图
        Env again(tmp.path());
        again.window.openImage(a);
        QVERIFY(again.ready(a));
        QTest::qWait(200);
        QCOMPARE(again.shown(), QColor(Qt::yellow));     // 不把旧编辑套到新内容上
    }

    void undoingEverythingThenLeavingDropsTheRecord() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        Env e(tmp.path());
        const QString a = e.image(QStringLiteral("a.png"));
        const QString b = e.image(QStringLiteral("b.png"), Qt::green);
        e.window.openImage(a);
        QVERIFY(e.ready(a));
        QVERIFY(e.edit->applyRaster(tile(Qt::red), QStringLiteral("标注"), QString(),
                                    e.edit->captureSnapshot().version));
        QVERIFY(e.edit->undo());
        e.window.openImage(b);
        QVERIFY(e.ready(b));
        QVERIFY(!core::EditRecordStore(tmp.path() + QStringLiteral("/edits")).find(a, 0));
    }
};

QTEST_MAIN(MainWindowEditRecordTest)
#include "MainWindowEditRecordTest.moc"
