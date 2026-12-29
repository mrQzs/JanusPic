// A daily task crosses the real plugin dialogs, shared quick actions, editor
// history and safe-save UI. No mock command or direct applyImage substitutes
// for the user-facing crop / annotation / mosaic operations.
#include "janus/ui/MainWindow.h"
#include <QHash>
#include "janus/uikit/IImageEditUiService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QColorSpace>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QGraphicsView>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>

#include <functional>
#include <utility>

using namespace janus;

namespace {
class Config final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

const QStringList quickIds{
    QStringLiteral("com.janus.geometry.crop-rotate"),
    QStringLiteral("com.janus.resize.dialog"),
    QStringLiteral("com.janus.annotation.workbench"),
    QStringLiteral("com.janus.mosaic.workbench"),
    QStringLiteral("com.janus.ocr.extract")};

QImage pixels(const QImage& image) {
    QImage result = image.convertToFormat(QImage::Format_ARGB32);
    // QImage equality also compares ICC tags. This 8-bit untagged fixture's
    // oracle checks pixel values; safe-save metadata is checked separately.
    result.setColorSpace({});
    return result;
}

QByteArray fileBytes(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

void drag(QWidget* canvas, const QPoint& from, const QPoint& to) {
    const auto send = [canvas](QEvent::Type type, QPoint pos,
                               Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent event(type, QPointF(pos), QPointF(pos),
                          QPointF(canvas->mapToGlobal(pos)), button, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(canvas, &event);
    };
    send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    send(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
    send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
}

// Both workbenches aspect-fit the now square crop. Stay well inside the image,
// away from grips and antialiased edges; left/right patches do not overlap.
void drawPatch(QWidget* canvas, bool left) {
    const int side = qMin(canvas->width(), canvas->height());
    const QPoint center = canvas->rect().center()
        + QPoint((left ? -1 : 1) * side / 5, 0);
    const QPoint delta(side / 10, side / 10);
    drag(canvas, center - delta, center + delta);
}

// Modal commands run a nested loop. Poll the real dialog, reject unexpected
// dialogs, and bound failures so a changed UI cannot leave CI hanging.
class DialogDriver {
public:
    explicit DialogDriver(std::function<bool(QDialog*)> respond) {
        timer.setInterval(5);
        QObject::connect(&timer, &QTimer::timeout, [this, respond = std::move(respond)] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog || handled) return;
            handled = true;
            ok = respond(dialog);
            if (!ok) dialog->reject();
        });
        deadline.setSingleShot(true);
        QObject::connect(&deadline, &QTimer::timeout, [this] {
            timedOut = true;
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                dialog->reject();
            if (auto* popup = QApplication::activePopupWidget()) popup->close();
        });
        timer.start();
        deadline.start(5000);
    }
    bool succeeded() const { return handled && ok && !timedOut; }
private:
    QTimer timer;
    QTimer deadline;
    bool handled = false;
    bool ok = false;
    bool timedOut = false;
};

bool clickButton(QWidget* dialog, const char* name) {
    auto* button = dialog->findChild<QPushButton*>(QString::fromLatin1(name));
    if (!button || !button->isEnabled()) return false;
    QTest::mouseClick(button, Qt::LeftButton);
    return true;
}

// Exercise QMenu's mouse activation, not QAction::trigger or command callbacks.
// The optional observer checks the actual right-click menu before selecting.
bool chooseMenuAction(const std::function<void()>& open, QAction* action,
                      const std::function<bool(QMenu*)>& inspect = {}) {
    bool selected = false;
    bool inspected = false;
    QTimer timer;
    timer.setInterval(5);
    QObject::connect(&timer, &QTimer::timeout, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu) return;
        timer.stop();
        inspected = !inspect || inspect(menu);
        if (!inspected || !menu->actions().contains(action) || !action->isEnabled()) {
            menu->close();
            return;
        }
        const QRect rect = menu->actionGeometry(action);
        if (rect.isEmpty()) { menu->close(); return; }
        selected = true;
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, rect.center());
    });
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, [&] {
        if (auto* popup = QApplication::activePopupWidget()) popup->close();
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            dialog->reject();
    });
    timer.start();
    deadline.start(6000);
    open();
    // QToolButton's popup may return before activation; context-menu exec does
    // not. Process either route without imposing an arbitrary sleep.
    const bool completed = QTest::qWaitFor([&] { return selected || inspected; }, 6500);
    return completed && selected && inspected;
}
}

class MainWindowDailyEditChainTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        // The offscreen platform can report an unset (-1) point size.
        QFont font = QApplication::font();
        font.setPointSize(10);
        QApplication::setFont(font);
    }
    void realPluginsPreservePixelsHistoryAndSafeCopy();
};

void MainWindowDailyEditChainTest::realPluginsPreservePixelsHistoryAndSafeCopy() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString sourcePath = temp.filePath(QStringLiteral("source.png"));
    const QString copyPath = temp.filePath(QStringLiteral("daily-edited.png"));
    QImage fixture(160, 120, QImage::Format_RGB32);
    for (int y = 0; y < fixture.height(); ++y)
        for (int x = 0; x < fixture.width(); ++x)
            fixture.setPixelColor(x, y, QColor(x, y, 40 + (x * 7 + y * 11) % 180));
    fixture.setText(QStringLiteral("Author"), QStringLiteral("daily-private-marker"));
    QVERIFY(fixture.save(sourcePath, "PNG"));
    const QByteArray originalBytes = fileBytes(sourcePath);
    QVERIFY(!originalBytes.isEmpty());
    QVERIFY(!QImage(sourcePath).textKeys().isEmpty());

    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("daily"));
    cfg.set(QStringLiteral("ui/usageModeOnboardingDone"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    // Load only the three production plugins needed by this task, even when
    // this runner is built beside the complete release plugin directory.
    plugin::PluginManager plugins(&ctx, &cfg);
    const QStringList required{QStringLiteral("com.janus.geometry"),
        QStringLiteral("com.janus.annotation"), QStringLiteral("com.janus.mosaic")};
    plugins.scan(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("plugins")));
    for (const auto& entry : plugins.entries())
        plugins.setPluginEnabled(entry.metadata.id, required.contains(entry.metadata.id));
    ui::MainWindow window(&ctx, &plugins);
    // Also on assertion failure, unregister plugins while host services live.
    const auto unload = qScopeGuard([&] { plugins.unloadAll(); });
    window.resize(1100, 760);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QCOMPARE(plugins.loadAll(), required.size());
    for (const auto& id : required) {
        bool active = false;
        for (const auto& entry : plugins.entries())
            if (entry.metadata.id == id) active = entry.state == plugin::PluginState::Active;
        QVERIFY2(active, qPrintable(id));
    }

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    auto* editButton = window.findChild<QToolButton*>(QStringLiteral("qbEdit"));
    auto* undo = window.findChild<QAction*>(QStringLiteral("actEditUndo"));
    auto* redo = window.findChild<QAction*>(QStringLiteral("actEditRedo"));
    auto* save = window.findChild<QAction*>(QStringLiteral("daily.saveCopy"));
    auto* view = window.findChild<QGraphicsView*>(QStringLiteral("imageCanvas"));
    QVERIFY(edit && editButton && editButton->menu() && undo && redo && save && view);
    QList<QAction*> quick;
    for (const auto& id : quickIds) {
        auto* action = window.findChild<QAction*>(QStringLiteral("quickEdit.") + id);
        QVERIFY2(action, qPrintable(id));
        QVERIFY(editButton->menu()->actions().contains(action));
        QCOMPARE(action->data().toString(), id);
        quick.append(action);
    }
    window.openImage(sourcePath);
    QTRY_VERIFY_WITH_TIMEOUT(edit->captureSnapshot().isValid(), 5000);
    QTRY_VERIFY(quick[0]->isEnabled() && quick[2]->isEnabled() && quick[3]->isEnabled());
    const QImage original = pixels(edit->currentImage());
    QCOMPARE(original, pixels(fixture));
    QVERIFY(!window.isWindowModified());
    QVERIFY(!undo->isEnabled() && !redo->isEnabled());

    // The daily Crop action opens the production crop/rotate workbench, not
    // the classic region-selection command. Select a centered square there.
    {
        DialogDriver driver([](QDialog* dialog) {
            return dialog->objectName() == QStringLiteral("cropRotateDialog")
                && clickButton(dialog, "cropRatio11") && clickButton(dialog, "cropApply");
        });
        QVERIFY(chooseMenuAction([&] { QTest::mouseClick(editButton, Qt::LeftButton); }, quick[0]));
        QVERIFY(driver.succeeded());
    }
    QTRY_VERIFY_WITH_TIMEOUT(edit->currentImage().size() != original.size(), 5000);
    const QImage cropped = pixels(edit->currentImage());
    QCOMPARE(cropped.width(), cropped.height());
    QVERIFY(cropped.width() > 20 && cropped.width() <= original.height());
    // Independent crop oracle: each fixture pixel encodes its original x/y.
    // Check every output pixel against the corresponding original rectangle.
    const QColor first = cropped.pixelColor(0, 0);
    const QRect cropRect(QPoint(first.red(), first.green()), cropped.size());
    QCOMPARE(cropped, original.copy(cropRect));
    QVERIFY(qAbs(cropRect.center().x() - original.rect().center().x()) <= 1);
    QVERIFY(qAbs(cropRect.center().y() - original.rect().center().y()) <= 1);
    QVERIFY(window.isWindowModified() && undo->isEnabled() && !redo->isEnabled());

    const QPoint left(cropped.width() / 4, cropped.height() / 2);
    const QPoint right(cropped.width() * 3 / 4, cropped.height() / 2);
    const QColor red(0xe8, 0x48, 0x3c);
    {
        DialogDriver driver([](QDialog* dialog) {
            if (dialog->objectName() != QStringLiteral("annotationDialog")) return false;
            auto* tool = dialog->findChild<QToolButton*>(QStringLiteral("anToolRect"));
            auto* canvas = dialog->findChild<QWidget*>(QStringLiteral("annotationCanvas"));
            if (!tool || !canvas) return false;
            QTest::mouseClick(tool, Qt::LeftButton);
            if (!clickButton(dialog, "anColorRed") || !clickButton(dialog, "anFillSolid"))
                return false;
            drawPatch(canvas, true);
            return clickButton(dialog, "anApply");
        });
        QVERIFY(chooseMenuAction([&] {
            QMetaObject::invokeMethod(view, "customContextMenuRequested", Qt::DirectConnection,
                                      Q_ARG(QPoint, view->viewport()->rect().center()));
        }, quick[2], [&](QMenu* menu) {
            if (menu->objectName() != QStringLiteral("imageContextMenu")) return false;
            for (auto* action : quick)
                if (!menu->actions().contains(action)) return false;
            return true;
        }));
        QVERIFY(driver.succeeded());
    }
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(left), red, 5000);
    const QImage annotated = pixels(edit->currentImage());
    QCOMPARE(annotated.size(), cropped.size());
    QCOMPARE(annotated.pixelColor(right), cropped.pixelColor(right));
    QCOMPARE(annotated.pixelColor(2, 2), cropped.pixelColor(2, 2));
    QVERIFY(window.isWindowModified());

    {
        DialogDriver driver([](QDialog* dialog) {
            if (dialog->objectName() != QStringLiteral("mosaicDialog")) return false;
            auto* canvas = dialog->findChild<QWidget*>(QStringLiteral("mosaicCanvas"));
            if (!canvas || !clickButton(dialog, "mzStyleSolid")) return false;
            drawPatch(canvas, false);
            return clickButton(dialog, "mzApply");
        });
        QVERIFY(chooseMenuAction([&] { QTest::mouseClick(editButton, Qt::LeftButton); }, quick[3]));
        QVERIFY(driver.succeeded());
    }
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(right), QColor(Qt::black), 5000);
    const QImage finalPixels = pixels(edit->currentImage());
    QCOMPARE(finalPixels.size(), cropped.size());
    QCOMPARE(finalPixels.pixelColor(left), red); // annotation survived next plugin
    QCOMPARE(finalPixels.pixelColor(2, 2), cropped.pixelColor(2, 2));
    QVERIFY(window.isWindowModified());

    // Each dialog is exactly one shared host history step. Undo/redo must not
    // lose the previous plugin's pixels or restart from the source document.
    for (const auto& expected : {annotated, cropped, original}) {
        QVERIFY(undo->isEnabled());
        undo->trigger();
        QTRY_COMPARE(pixels(edit->currentImage()), expected);
    }
    QVERIFY(!undo->isEnabled());
    QVERIFY(!window.isWindowModified());
    for (const auto& expected : {cropped, annotated, finalPixels}) {
        QVERIFY(redo->isEnabled());
        redo->trigger();
        QTRY_COMPARE(pixels(edit->currentImage()), expected);
    }
    QVERIFY(!redo->isEnabled());
    QVERIFY(window.isWindowModified());

    // Cancel must not establish a saved baseline or consume history.
    {
        DialogDriver driver([](QDialog* dialog) {
            auto* file = qobject_cast<QFileDialog*>(dialog);
            if (!file) return false;
            file->reject();
            return true;
        });
        save->trigger();
        QVERIFY(driver.succeeded());
    }
    QCOMPARE(pixels(edit->currentImage()), finalPixels);
    QVERIFY(window.isWindowModified() && undo->isEnabled() && !redo->isEnabled());
    QVERIFY(!QFile::exists(copyPath));

    {
        DialogDriver driver([&](QDialog* dialog) {
            auto* file = qobject_cast<QFileDialog*>(dialog);
            if (!file) return false;
            if (QWidget* fw = file->focusWidget()) fw->clearFocus();
            file->selectFile(copyPath);
            return QMetaObject::invokeMethod(file, "accept", Qt::DirectConnection);
        });
        save->trigger();
        QVERIFY(driver.succeeded());
    }
    const QImage saved(copyPath);
    QCOMPARE(pixels(saved), finalPixels);
    QCOMPARE(fileBytes(sourcePath), originalBytes);
    QCOMPARE(window.shownPathForTest(), sourcePath);
    QVERIFY(!window.isWindowModified());
    QVERIFY(undo->isEnabled());
    undo->trigger();
    QTRY_COMPARE(pixels(edit->currentImage()), annotated);
    QVERIFY(window.isWindowModified());
    redo->trigger();
    QTRY_COMPARE(pixels(edit->currentImage()), finalPixels);
    QVERIFY(!window.isWindowModified());

    window.openImage(copyPath);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), copyPath, 5000);
    QTRY_COMPARE(pixels(edit->currentImage()), finalPixels);
    QVERIFY(!window.isWindowModified());
    QVERIFY(!undo->isEnabled() && !redo->isEnabled());
    QCOMPARE(fileBytes(sourcePath), originalBytes);
    QVERIFY2(saved.textKeys().isEmpty(),
             qPrintable(QStringLiteral("Safe copy retained text: ") + saved.textKeys().join(',')));
}

QTEST_MAIN(MainWindowDailyEditChainTest)
#include "MainWindowDailyEditChainTest.moc"
