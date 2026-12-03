#include "janus/ui/WindowGeometryPolicy.h"

#include <QJsonDocument>
#include <QtTest>
#include <limits>

using namespace janus::ui;

class WindowGeometryPolicyTest final : public QObject {
    Q_OBJECT
private slots:
    void parsesAndSerializesGeometry();
    void rejectsMalformedGeometry();
    void keepsGeometryIntersectingAnyScreen();
    void movesOffscreenGeometryToPrimaryFallback();
    void capsSizeAndEnforcesMinimum();
    void emptyScreensStillEnforceMinimum();
    void screenCapWinsOverMinimum();
    void offscreenRecoveryPreservesInRangeAxis();
    void ignoresEmptyScreens();
    void rejectsInvalidNumbers_data();
    void rejectsInvalidNumbers();
    void recoversUnreachableTitlebar();
    void safelyExpandsExtremeCoordinate();
};

void WindowGeometryPolicyTest::parsesAndSerializesGeometry() {
    const QRect expected(40, 50, 900, 700);
    const QJsonObject json = windowGeometryToJson(expected, true, true);
    const auto parsed = parseWindowGeometry(json);
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->normalGeometry, expected);
    QVERIFY(parsed->maximized);
    QVERIFY(parsed->fullscreen);
    QVERIFY(!QJsonDocument(json).toJson(QJsonDocument::Compact).isEmpty());
}

void WindowGeometryPolicyTest::rejectsMalformedGeometry() {
    QVERIFY(!parseWindowGeometry(QJsonObject{}).has_value());
    const QJsonObject zeroSize{
        {QStringLiteral("normal"), QJsonObject{
            {QStringLiteral("x"), 0}, {QStringLiteral("y"), 0},
            {QStringLiteral("width"), 0}, {QStringLiteral("height"), 100}}}};
    QVERIFY(!parseWindowGeometry(zeroSize).has_value());
    const QJsonObject invalidMaximized{
        {QStringLiteral("normal"), QJsonObject{
            {QStringLiteral("x"), 0}, {QStringLiteral("y"), 0},
            {QStringLiteral("width"), 100}, {QStringLiteral("height"), 100}}},
        {QStringLiteral("maximized"), QStringLiteral("yes")}};
    QVERIFY(!parseWindowGeometry(invalidMaximized).has_value());
    auto invalidFullscreen = windowGeometryToJson(QRect(0, 0, 100, 100), false);
    invalidFullscreen.insert(QStringLiteral("fullscreen"), 1);
    QVERIFY(!parseWindowGeometry(invalidFullscreen).has_value());
}

void WindowGeometryPolicyTest::keepsGeometryIntersectingAnyScreen() {
    const QList<QRect> screens{QRect(0, 0, 800, 600), QRect(800, 0, 800, 600)};
    const QRect geometry(790, 100, 200, 200);
    QCOMPARE(clampWindowGeometryToScreens(geometry, screens), geometry);
}

void WindowGeometryPolicyTest::movesOffscreenGeometryToPrimaryFallback() {
    const QList<QRect> screens{QRect(0, 0, 800, 600), QRect(800, 0, 800, 600)};
    const QRect fitted = clampWindowGeometryToScreens(
        QRect(-1800, 100, 1400, 900), screens);
    QCOMPARE(fitted, QRect(0, 0, 800, 600));
}

void WindowGeometryPolicyTest::capsSizeAndEnforcesMinimum() {
    const PersistedWindowGeometry input{QRect(20, 20, 2000, 1500), false};
    const auto fitted = fitPersistedWindowGeometry(
        input, QSize(320, 240), {QRect(0, 0, 800, 600)});
    QCOMPARE(fitted.normalGeometry, QRect(20, 20, 800, 600));

    const PersistedWindowGeometry tiny{QRect(20, 20, 10, 10), false};
    const auto minimum = fitPersistedWindowGeometry(
        tiny, QSize(320, 240), {QRect(0, 0, 800, 600)});
    QCOMPARE(minimum.normalGeometry.size(), QSize(320, 240));
}

void WindowGeometryPolicyTest::emptyScreensStillEnforceMinimum() {
    const auto fitted = fitPersistedWindowGeometry(
        PersistedWindowGeometry{QRect(20, 20, 10, 10), false},
        QSize(320, 240), {});
    QCOMPARE(fitted.normalGeometry.size(), QSize(320, 240));
    QCOMPARE(fitted.normalGeometry.topLeft(), QPoint(20, 20));
}

void WindowGeometryPolicyTest::screenCapWinsOverMinimum() {
    const auto fitted = fitPersistedWindowGeometry(
        {QRect(20, 20, 200, 200), true}, QSize(1600, 1000),
        {QRect(0, 0, 800, 600)});
    QCOMPARE(fitted.normalGeometry.size(), QSize(800, 600));
    QVERIFY(fitted.maximized);
    QCOMPARE(clampWindowSize(QSize(200, 200), QSize(1000, 1000), QSize(800, 600)),
             QSize(800, 600));
}

void WindowGeometryPolicyTest::offscreenRecoveryPreservesInRangeAxis() {
    const QList<QRect> screens{QRect(100, 50, 800, 600)};
    QCOMPARE(clampWindowGeometryToScreens(QRect(-1000, 80, 320, 240), screens),
             QRect(100, 80, 320, 240));
    QCOMPARE(clampWindowGeometryToScreens(QRect(2000, 80, 320, 240), screens),
             QRect(580, 80, 320, 240));
    QCOMPARE(clampWindowGeometryToScreens(QRect(150, -1000, 320, 240), screens),
             QRect(150, 50, 320, 240));
    QCOMPARE(clampWindowGeometryToScreens(QRect(150, 2000, 320, 240), screens),
             QRect(150, 410, 320, 240));
}

void WindowGeometryPolicyTest::ignoresEmptyScreens() {
    const auto fitted = fitPersistedWindowGeometry(
        {QRect(-2000, 80, 320, 240), false}, QSize(100, 100),
        {QRect(), QRect(100, 50, 800, 600)});
    QCOMPARE(fitted.normalGeometry, QRect(100, 80, 320, 240));
    QCOMPARE(fitPersistedWindowGeometry(
        {QRect(10, 20, 5, 5), false}, QSize(320, 240), {QRect()})
                 .normalGeometry, QRect(10, 20, 320, 240));
}

void WindowGeometryPolicyTest::rejectsInvalidNumbers_data() {
    QTest::addColumn<QString>("field");
    QTest::addColumn<QJsonValue>("value");
    QTest::newRow("fraction") << QStringLiteral("x") << QJsonValue(1.5);
    QTest::newRow("string") << QStringLiteral("y") << QJsonValue(QStringLiteral("5"));
    QTest::newRow("null") << QStringLiteral("x") << QJsonValue(QJsonValue::Null);
    QTest::newRow("outside-int") << QStringLiteral("x") << QJsonValue(1e20);
    QTest::newRow("right-overflow") << QStringLiteral("x")
        << QJsonValue(std::numeric_limits<int>::max());
    QTest::newRow("bottom-overflow") << QStringLiteral("y")
        << QJsonValue(std::numeric_limits<int>::max());
    QTest::newRow("too-wide") << QStringLiteral("width") << QJsonValue(32768);
    QTest::newRow("negative-height") << QStringLiteral("height") << QJsonValue(-10);
}

void WindowGeometryPolicyTest::rejectsInvalidNumbers() {
    QFETCH(QString, field);
    QFETCH(QJsonValue, value);
    auto object = windowGeometryToJson(QRect(10, 20, 320, 240), false);
    auto normal = object.value(QStringLiteral("normal")).toObject();
    normal.insert(field, value);
    object.insert(QStringLiteral("normal"), normal);
    QVERIFY(!parseWindowGeometry(object).has_value());
}

void WindowGeometryPolicyTest::recoversUnreachableTitlebar() {
    const QList<QRect> screens{QRect(0, 0, 800, 600)};
    QCOMPARE(clampWindowGeometryToScreens(QRect(100, -599, 640, 600), screens),
             QRect(100, 0, 640, 600));
    QCOMPARE(clampWindowGeometryToScreens(QRect(799, 50, 640, 480), screens),
             QRect(160, 50, 640, 480));
    // A usable titlebar on a secondary screen stays exactly where placed.
    const QRect secondary(-750, 50, 640, 480);
    QCOMPARE(clampWindowGeometryToScreens(secondary,
        {screens.first(), QRect(-800, 0, 800, 600)}), secondary);
}

void WindowGeometryPolicyTest::safelyExpandsExtremeCoordinate() {
    const QPoint extreme(std::numeric_limits<int>::max(),
                         std::numeric_limits<int>::max());
    const auto parsed = parseWindowGeometry(windowGeometryToJson(
        QRect(extreme, extreme), false));
    QVERIFY(parsed);
    const auto fitted = fitPersistedWindowGeometry(*parsed, QSize(320, 240),
        {QRect(0, 0, 800, 600)});
    QCOMPARE(fitted.normalGeometry, QRect(480, 360, 320, 240));
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(WindowGeometryPolicy, WindowGeometryPolicyTest)
#include "WindowGeometryPolicyTest.moc"
