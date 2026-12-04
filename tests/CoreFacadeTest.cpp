#include "janus/facade/CoreFacade.h"
#include "janus/plugin/IEditOperationBase.h"
#include "janus/plugin/PluginParamSchema.h"

#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <string>
#include <vector>

using namespace janus::facade;

namespace {

class SolidFillOperation final : public janus::plugin::IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("com.janus.test.fill"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Solid Fill"); }
    QString summarize(const QVariantMap& params) const override {
        return QStringLiteral("r=%1").arg(params.value(QStringLiteral("r"), 0).toInt());
    }
    QVariantMap upgrade(const QVariantMap& params, int /*fromVersion*/) const override { return params; }

    std::string parameterSchemaJson() const override {
        janus::plugin::PluginParamSchema schema;
        schema.schemaVersion = 1;
        schema.toolId = "com.janus.test.fill";
        janus::plugin::ParamControlSpec red;
        red.key = "r";
        red.type = janus::plugin::ParamControlType::Slider;
        red.min = 0.0;
        red.max = 255.0;
        red.step = 1.0;
        red.defaultJson = "128";
        schema.controls.push_back(std::move(red));
        return janus::plugin::serializeParamSchemaJson(schema);
    }

    QImage apply(const QImage& input, const QVariantMap& params,
                 const std::atomic_bool* cancel) const override {
        if (input.isNull() || (cancel && cancel->load())) return {};
        const int r = std::clamp(params.value(QStringLiteral("r"), 128).toInt(), 0, 255);
        QImage out(input.size(), QImage::Format_RGBA8888);
        out.fill(QColor(r, 10, 20, 255));
        return out;
    }
};

QString writeTestPng(const QDir& dir, const QString& name, const QSize& sz, const QColor& color) {
    QImage img(sz, QImage::Format_RGBA8888);
    img.fill(color);
    const QString path = dir.filePath(name);
    if (!img.save(path, "PNG")) return {};
    return path;
}

}  // namespace

class CoreFacadeTest final : public QObject {
    Q_OBJECT
private slots:
    void openAndTileWithoutQCoreApplication();
    void openEditUndoRedoAndEvents();
    void staleExpectedRevisionRejectedWithoutMutation();
    void unknownToolAndMalformedParamsRejected();
    void outOfBoundsAndInvalidTileRequestsReturnEmptyBuffer();
    void directoryNavigationAndDisplayProfile();
    void missingOrInvalidImageClosesDocument();
};

void CoreFacadeTest::openAndTileWithoutQCoreApplication() {
    QVERIFY(!QCoreApplication::instance());
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    const QString p1 = writeTestPng(dir, QStringLiteral("noapp_a.png"),
                                    QSize(32, 24), QColor(44, 55, 66, 255));
    const QString p2 = writeTestPng(dir, QStringLiteral("noapp_b.png"),
                                    QSize(16, 16), QColor(77, 88, 99, 255));
    QVERIFY(!p1.isEmpty() && !p2.isEmpty());

    CoreFacade facade;
    const std::string p1Utf8 = p1.toUtf8().toStdString();
    const std::string p2Utf8 = p2.toUtf8().toStdString();
    QVERIFY(facade.openImage(p1Utf8));

    const DocumentStateSnapshot st = facade.state();
    QVERIFY(st.isOpen);
    QCOMPARE(st.width, 32u);
    QCOMPARE(st.height, 24u);
    QVERIFY(st.stateRevision > 0);

    janus::spi::PixelBuffer tile;
    QVERIFY(facade.tileProvider()->acquireTile({0, 0, 0, 256, st.stateRevision}, tile));
    QCOMPARE(tile.width, 32u);
    QCOMPARE(tile.height, 24u);
    QCOMPARE(tile.bytes[0], uint8_t(44));
    QCOMPARE(tile.bytes[1], uint8_t(55));
    QCOMPARE(tile.bytes[2], uint8_t(66));

    QVERIFY(facade.navigateSeed(p1Utf8));
    QCOMPARE(facade.navigateNext(), p2Utf8);

    const std::string missing = dir.filePath(QStringLiteral("does_not_exist.png")).toUtf8().toStdString();
    QVERIFY(!facade.openImage(missing));
    QVERIFY(!facade.state().isOpen);
    QCOMPARE(facade.state().width, 0u);
    QCOMPARE(facade.state().height, 0u);
}

void CoreFacadeTest::openEditUndoRedoAndEvents() {
    int ac = 1;
    char arg0[] = "CoreFacadeTest";
    char* av[] = {arg0, nullptr};
    QCoreApplication app(ac, av);

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = writeTestPng(QDir(tmp.path()), QStringLiteral("sample.png"),
                                      QSize(64, 48), QColor(10, 20, 30, 255));
    QVERIFY(!path.isEmpty());

    CoreFacade facade;
    SolidFillOperation fillOp;
    QVERIFY(facade.registerEditOperation(&fillOp));
    QVERIFY(!facade.queryToolSchemaJson("com.janus.test.fill").empty());

    std::vector<std::string> topics;
    const uint64_t subId = facade.subscribeEvents([&topics](std::string_view topic, std::string_view /*payload*/) {
        topics.emplace_back(topic);
    });
    QVERIFY(subId != 0);

    const std::string pathUtf8 = path.toUtf8().toStdString();
    QVERIFY(facade.openImage(pathUtf8));

    const DocumentStateSnapshot opened = facade.state();
    QVERIFY(opened.isOpen);
    QCOMPARE(opened.width, 64u);
    QCOMPARE(opened.height, 48u);
    QVERIFY(!opened.canUndo);
    QVERIFY(!opened.canRedo);
    QVERIFY(!opened.isModified);
    QVERIFY(opened.stateRevision > 0);
    QVERIFY(!opened.colorBadgeText.empty());
    QVERIFY(std::find(topics.begin(), topics.end(), "document.opened") != topics.end());

    // Valid tile read before edit.
    janus::spi::PixelBuffer tile;
    TileRequest req;
    req.level = 0;
    req.tileX = 0;
    req.tileY = 0;
    req.tileSize = 256;
    req.generation = opened.stateRevision;
    QVERIFY(facade.tileProvider()->acquireTile(req, tile));
    QCOMPARE(tile.width, 64u);
    QCOMPARE(tile.height, 48u);
    QCOMPARE(tile.bytes[0], uint8_t(10));

    // Apply parameterized edit.
    QVERIFY(facade.applyToolParameters("com.janus.test.fill", R"({"r": 210})", opened.stateRevision));
    const DocumentStateSnapshot edited = facade.state();
    QVERIFY(edited.canUndo);
    QVERIFY(!edited.canRedo);
    QVERIFY(edited.isModified);
    QVERIFY(edited.stateRevision > opened.stateRevision);

    req.generation = edited.stateRevision;
    QVERIFY(facade.tileProvider()->acquireTile(req, tile));
    QCOMPARE(tile.bytes[0], uint8_t(210));

    // Undo and redo.
    QVERIFY(facade.undo());
    const DocumentStateSnapshot undone = facade.state();
    QVERIFY(!undone.canUndo);
    QVERIFY(undone.canRedo);
    QVERIFY(!undone.isModified);
    QVERIFY(undone.stateRevision > edited.stateRevision);

    req.generation = undone.stateRevision;
    QVERIFY(facade.tileProvider()->acquireTile(req, tile));
    QCOMPARE(tile.bytes[0], uint8_t(10));

    QVERIFY(facade.redo());
    const DocumentStateSnapshot redone = facade.state();
    QVERIFY(redone.canUndo);
    QVERIFY(!redone.canRedo);
    QVERIFY(redone.isModified);
    QVERIFY(redone.stateRevision > undone.stateRevision);

    facade.unsubscribeEvents(subId);
    facade.closeDocument();
    QVERIFY(!facade.state().isOpen);
    facade.unregisterEditOperation("com.janus.test.fill");
}

void CoreFacadeTest::staleExpectedRevisionRejectedWithoutMutation() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = writeTestPng(QDir(tmp.path()), QStringLiteral("rev.png"),
                                      QSize(16, 16), QColor(15, 25, 35, 255));
    QVERIFY(!path.isEmpty());

    CoreFacade facade;
    SolidFillOperation fillOp;
    QVERIFY(facade.registerEditOperation(&fillOp));
    QVERIFY(facade.openImage(path.toUtf8().toStdString()));

    const DocumentStateSnapshot before = facade.state();
    const uint64_t staleRev = before.stateRevision > 0 ? before.stateRevision - 1 : 9999;
    QVERIFY(!facade.applyToolParameters("com.janus.test.fill", R"({"r": 240})", staleRev));

    const DocumentStateSnapshot after = facade.state();
    QCOMPARE(after.stateRevision, before.stateRevision);
    QCOMPARE(after.editorRevision, before.editorRevision);
    QVERIFY(!after.isModified);
    QVERIFY(!after.canUndo);

    janus::spi::PixelBuffer tile;
    QVERIFY(facade.tileProvider()->acquireTile({0, 0, 0, 256, 0}, tile));
    QCOMPARE(tile.bytes[0], uint8_t(15));
}

void CoreFacadeTest::unknownToolAndMalformedParamsRejected() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = writeTestPng(QDir(tmp.path()), QStringLiteral("bad.png"),
                                      QSize(16, 16), QColor(33, 44, 55, 255));
    QVERIFY(!path.isEmpty());

    CoreFacade facade;
    SolidFillOperation fillOp;
    QVERIFY(facade.registerEditOperation(&fillOp));
    QVERIFY(facade.openImage(path.toUtf8().toStdString()));

    const DocumentStateSnapshot before = facade.state();
    QVERIFY(facade.queryToolSchemaJson("com.janus.unknown").empty());
    QVERIFY(!facade.applyToolParameters("com.janus.unknown", R"({"r": 100})", before.stateRevision));
    QVERIFY(!facade.applyToolParameters("com.janus.test.fill", "{bad-json", before.stateRevision));
    QVERIFY(!facade.applyToolParameters("com.janus.test.fill", "[1,2]", before.stateRevision));
    QVERIFY(!facade.applyToolParameters("com.janus.test.fill", R"({"r": 999})", before.stateRevision));
    QVERIFY(!facade.applyToolParameters("com.janus.test.fill", R"({"nope": 1})", before.stateRevision));

    const DocumentStateSnapshot after = facade.state();
    QCOMPARE(after.stateRevision, before.stateRevision);
    QVERIFY(!after.isModified);
}

void CoreFacadeTest::outOfBoundsAndInvalidTileRequestsReturnEmptyBuffer() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = writeTestPng(QDir(tmp.path()), QStringLiteral("tile.png"),
                                      QSize(32, 32), QColor(80, 90, 100, 255));
    QVERIFY(!path.isEmpty());

    CoreFacade facade;
    janus::spi::PixelBuffer tile;
    // Closed document.
    QVERIFY(!facade.tileProvider()->acquireTile({0, 0, 0, 256, 0}, tile));
    QVERIFY(tile.empty());

    QVERIFY(facade.openImage(path.toUtf8().toStdString()));
    const uint64_t rev = facade.state().stateRevision;

    // Seed non-empty buffer first to confirm failures clear outRgba8.
    QVERIFY(facade.tileProvider()->acquireTile({0, 0, 0, 256, rev}, tile));
    QVERIFY(!tile.empty());

    QVERIFY(!facade.tileProvider()->acquireTile({0, 5, 0, 256, rev}, tile));
    QVERIFY(tile.empty());

    QVERIFY(!facade.tileProvider()->acquireTile({0, 0, 5, 256, rev}, tile));
    QVERIFY(tile.empty());

    QVERIFY(!facade.tileProvider()->acquireTile({99, 0, 0, 256, rev}, tile));
    QVERIFY(tile.empty());

    QVERIFY(!facade.tileProvider()->acquireTile({-1, 0, 0, 256, rev}, tile));
    QVERIFY(tile.empty());

    QVERIFY(!facade.tileProvider()->acquireTile({0, -1, 0, 256, rev}, tile));
    QVERIFY(tile.empty());

    QVERIFY(!facade.tileProvider()->acquireTile({0, 0, 0, 0, rev}, tile));
    QVERIFY(tile.empty());

    QVERIFY(!facade.tileProvider()->acquireTile({0, 0, 0, 256, rev + 42}, tile));
    QVERIFY(tile.empty());
}

void CoreFacadeTest::directoryNavigationAndDisplayProfile() {
    int ac = 1;
    char arg0[] = "CoreFacadeTest";
    char* av[] = {arg0, nullptr};
    QCoreApplication app(ac, av);

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    const QString p1 = writeTestPng(dir, QStringLiteral("a.png"), QSize(8, 8), Qt::red);
    const QString p2 = writeTestPng(dir, QStringLiteral("b.png"), QSize(8, 8), Qt::green);
    QVERIFY(!p1.isEmpty() && !p2.isEmpty());

    CoreFacade facade;
    facade.tileProvider()->setViewportHint(640, 480, 1.0, 1.0);
    facade.setDisplayProfile("", false, false);
    QVERIFY(facade.navigateSeed(p1.toUtf8().toStdString()));

    // Wait briefly for directory scan completion if asynchronous.
    QTRY_COMPARE(facade.navigateNext(), p2.toUtf8().toStdString());
    QCOMPARE(facade.navigatePrevious(), p1.toUtf8().toStdString());
}

void CoreFacadeTest::missingOrInvalidImageClosesDocument() {
    int ac = 1;
    char arg0[] = "CoreFacadeTest";
    char* av[] = {arg0, nullptr};
    QCoreApplication app(ac, av);

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    const QString valid = writeTestPng(dir, QStringLiteral("ok.png"), QSize(12, 12), Qt::blue);
    QVERIFY(!valid.isEmpty());
    const std::string missing = dir.filePath(QStringLiteral("missing.png")).toUtf8().toStdString();

    CoreFacade facade;
    QVERIFY(!facade.openImage(missing));
    QVERIFY(!facade.state().isOpen);

    QVERIFY(facade.openImage(valid.toUtf8().toStdString()));
    QVERIFY(facade.state().isOpen);
    QVERIFY(!facade.openImage(missing));
    QVERIFY(!facade.state().isOpen);
}

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(CoreFacade, CoreFacadeTest)
#include "CoreFacadeTest.moc"
