// B7-T4 编辑记录接进主窗口:编辑落盘、重开套用、撤销回原图、原图被改写不套用、离开不再问保存。
#include "janus/ui/MainWindow.h"
#include <QHash>
#include <atomic>
#include "janus/uikit/IDocumentChangeUiService.h"
#include "janus/uikit/IEditOperation.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/EditRecord.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/ServiceLocator.h"
#include "TestDng.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QSlider>
#include <QTimer>
#include <QDir>
#include <QPushButton>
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
    explicit Config(const QString& recordDir) {
        values.insert(QStringLiteral("edit/recordDir"), recordDir);
        values.insert(QStringLiteral("perf/rawFullDecode"), true);   // 合成 DNG 没有内嵌预览:打开时就全尺寸解
    }
    QVariant get(const QString& key, const QVariant& fallback = {}) const override { return values.value(key, fallback); }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

// 记录目录与图片放在测试级的临时目录里,两个 Env 共用 = 模拟关掉程序再打开。
// 测试用的可重调操作:红通道加 amount;「调整…」不弹窗,直接回调预设好的新参数。
class AddRed final : public uikit::IEditOperation {
public:
    QVariantMap nextParams;
    QString id() const override { return QStringLiteral("test.addRed"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("加红"); }
    QString summarize(const QVariantMap& p) const override {
        return QStringLiteral("+%1").arg(p.value(QStringLiteral("amount")).toInt());
    }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    QImage apply(const QImage& input, const QVariantMap& p, const std::atomic_bool*) const override {
        QImage out = input.convertToFormat(QImage::Format_ARGB32);
        const int amount = p.value(QStringLiteral("amount")).toInt();
        for (int y = 0; y < out.height(); ++y)
            for (int x = 0; x < out.width(); ++x) {
                const QRgb c = out.pixel(x, y);
                out.setPixel(x, y, qRgb(qMin(255, qRed(c) + amount), qGreen(c), qBlue(c)));
            }
        return out;
    }
    void edit(const QImage&, const QVariantMap&, QWidget*,
              std::function<void(const QVariantMap&)> accepted) const override {
        if (accepted) accepted(nextParams);
    }
};

struct Env {
    explicit Env(const QString& root) : root(root) { ctx.registerBuiltinImageSources(); }
    QString root;
    Config cfg{root + QStringLiteral("/edits")};
    core::CoreContext ctx{&base::Logger::instance(), &cfg};
    ui::MainWindow window{&ctx};
    uikit::IImageEditUiService* edit = ctx.services()->get<uikit::IImageEditUiService>();
    uikit::IDocumentChangeUiService* guard = ctx.services()->get<uikit::IDocumentChangeUiService>();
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

    void panelAdjustsTogglesDeletesAndReverts() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        Env e(tmp.path());
        AddRed op;
        auto* registry = e.ctx.services()->get<uikit::IEditOperationRegistry>();
        QVERIFY(registry && registry->registerOperation(&op));
        const QString a = e.image(QStringLiteral("a.png"));   // 蓝:r = 0
        e.window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e.window));
        e.window.openImage(a);
        QVERIFY(e.ready(a));
        const auto addRed = [&](int amount) {
            const QVariantMap params{{QStringLiteral("amount"), amount}};
            const auto snapshot = e.edit->captureSnapshot();
            return e.edit->applyOperation(op.id(), params, op.apply(snapshot.image, params, nullptr), snapshot.version);
        };
        QVERIFY(addRed(10));
        QVERIFY(addRed(20));
        QCOMPARE(e.shown().red(), 30);

        auto* act = e.window.findChild<QAction*>(QStringLiteral("actEditHistory"));
        QVERIFY(act);
        act->setChecked(true);
        auto* panel = e.window.findChild<QWidget*>(QStringLiteral("editHistoryPanel"));
        QVERIFY(panel && panel->isVisible());
        QTRY_VERIFY(e.window.findChild<QPushButton*>(QStringLiteral("editStepAdjust1")));

        // 调整第 1 步:10 → 50,原地替换,后面的步骤照常重算。
        op.nextParams = {{QStringLiteral("amount"), 50}};
        e.window.findChild<QPushButton*>(QStringLiteral("editStepAdjust0"))->click();
        QTRY_COMPARE(e.shown().red(), 70);
        QVERIFY(e.edit->undo());                              // 撤销回到调整前
        QCOMPARE(e.shown().red(), 30);
        QVERIFY(e.edit->redo());
        QCOMPARE(e.shown().red(), 70);

        // 停用第 2 步 / 删除第 1 步 / 复原到原图。
        QMetaObject::invokeMethod(panel, "toggleRequested", Q_ARG(int, 1));
        QTRY_COMPARE(e.shown().red(), 50);
        QMetaObject::invokeMethod(panel, "deleteRequested", Q_ARG(int, 0));
        QTRY_COMPARE(e.shown().red(), 0);                     // 剩下的那步是停用的
        QMetaObject::invokeMethod(panel, "toggleRequested", Q_ARG(int, 0));
        QTRY_COMPARE(e.shown().red(), 20);
        QMetaObject::invokeMethod(panel, "revertRequested");
        QTRY_COMPARE(e.shown().red(), 0);
        QCOMPARE(e.shown(), QColor(Qt::blue));
        registry->unregisterOperation(op.id());
    }

    void autoRestoreOffOpensTheOriginal() {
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
        Env again(tmp.path());
        again.cfg.set(QStringLiteral("edit/autoRestore"), false);   // 设置里关了「打开时套用」
        again.window.openImage(a);
        QVERIFY(again.ready(a));
        QTest::qWait(200);
        QCOMPARE(again.shown(), QColor(Qt::blue));
        QVERIFY(core::EditRecordStore(tmp.path() + QStringLiteral("/edits")).find(a, 0));   // 记录还在
        // 点提示里的「恢复」:这时不再看自动套用开关。
        QAbstractButton* restore = nullptr;
        for (auto* button : again.window.findChildren<QAbstractButton*>(QStringLiteral("canvasToastAction")))
            if (button->isVisibleTo(&again.window) && button->text() == QStringLiteral("恢复")) restore = button;
        QVERIFY(restore);
        restore->click();
        QTRY_COMPARE_WITH_TIMEOUT(again.shown(), QColor(Qt::red), 5000);
    }

    // B7-T5:RAW 显影参数进编辑记录;关掉重开后按参数重新显影。
    void rawDevelopPersistsAndReapplies() {
#ifndef JANUS_TEST_HAS_LIBRAW
        QSKIP("这次构建没有 LibRaw");
#else
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString dng = QDir(tmp.path()).absoluteFilePath(QStringLiteral("shot.dng"));
        QImage src(64, 48, QImage::Format_RGBA64);
        src.fill(QColor::fromRgba64(0x1000, 0x1000, 0x1000));
        for (int y = 0; y < 48; ++y)
            for (int x = 32; x < 64; ++x) src.setPixelColor(x, y, QColor::fromRgba64(0xC000, 0xC000, 0xC000));
        QVERIFY(test::writeLinearDng(dng, src));
        int base = 0, developed = 0;
        {
            Env e(tmp.path());
            const QString other = e.image(QStringLiteral("other.png"));
            e.window.openImage(dng);
            QVERIFY(e.ready(dng));
            base = e.shown().green();
            auto* act = e.window.findChild<QAction*>(QStringLiteral("actRawDevelop"));
            QVERIFY(act && act->isEnabled());
            bool decoded = false;
            QTimer::singleShot(0, &e.window, [&decoded] {
                auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dlg) return;
                decoded = QTest::qWaitFor([dlg] { return dlg->property("decodedPreview").toBool(); }, 5000);
                dlg->findChild<QSlider*>(QStringLiteral("rawExposure"))->setValue(100);   // +1 EV
                dlg->findChild<QPushButton*>(QStringLiteral("editApply"))->click();
            });
            act->trigger();
            QVERIFY(decoded);
            QTRY_VERIFY_WITH_TIMEOUT(e.shown().green() > base + 10, 5000);
            developed = e.shown().green();
            e.window.openImage(other);
            QVERIFY(e.ready(other));
        }
        const auto record = core::EditRecordStore(tmp.path() + QStringLiteral("/edits")).find(dng, 0);
        QVERIFY(record && record->steps.isEmpty());
        QCOMPARE(record->source.value(QStringLiteral("exposure")).toDouble(), 1.0);
        Env again(tmp.path());
        again.window.openImage(dng);
        QVERIFY(again.ready(dng));
        QTRY_COMPARE_WITH_TIMEOUT(again.shown().green(), developed, 5000);
#endif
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

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowEditRecord, MainWindowEditRecordTest)
#include "MainWindowEditRecordTest.moc"
