#include "PluginStatusPill.h"

#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"

#include <QApplication>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QRect>
#include <QScopeGuard>
#include <QWidget>
#include <QtTest>

using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;
using janus::ui::hubPillModeOf;
using janus::ui::hubToneColor;
using janus::ui::paintHubStatusPill;
using janus::uikit::buildPalette;
using janus::uikit::tokenColor;

class PluginStatusPillTest : public QObject {
    Q_OBJECT
private slots:
    void modeAndToneColorsAcrossLightAndDark();
    void paintPillVariantsMissingVsOffAndEmptyText();
};

void PluginStatusPillTest::modeAndToneColorsAcrossLightAndDark() {
    const QPalette origPal = qApp->palette();
    const auto restore = qScopeGuard([&] { qApp->setPalette(origPal); });

    QWidget host;
    for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark}) {
        qApp->setPalette(buildPalette(mode, ThemeAccent::Viewer));
        QCOMPARE(hubPillModeOf(nullptr), mode);
        QCOMPARE(hubPillModeOf(&host), mode);

        QCOMPARE(hubToneColor(&host, QStringLiteral("on")),
                 tokenColor(ThemeToken::Success, mode));
        QCOMPARE(hubToneColor(&host, QStringLiteral("fail")),
                 tokenColor(ThemeToken::Danger, mode));
        QCOMPARE(hubToneColor(&host, QStringLiteral("restart")),
                 tokenColor(ThemeToken::Warning, mode));
        QCOMPARE(hubToneColor(&host, QStringLiteral("missing")),
                 tokenColor(ThemeToken::Warning, mode));
        QCOMPARE(hubToneColor(&host, QStringLiteral("off")),
                 tokenColor(ThemeToken::TextMuted, mode));
        QCOMPARE(hubToneColor(&host, QStringLiteral("unknown_tone")),
                 tokenColor(ThemeToken::TextMuted, mode));
    }
}

void PluginStatusPillTest::paintPillVariantsMissingVsOffAndEmptyText() {
    const QPalette origPal = qApp->palette();
    const auto restore = qScopeGuard([&] { qApp->setPalette(origPal); });

    QWidget host;
    auto renderPill = [&](ThemeMode mode, const QString& text, const QString& tone, int* outW) {
        qApp->setPalette(buildPalette(mode, ThemeAccent::Viewer));
        QImage img(220, 44, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        *outW = paintHubStatusPill(&p, &host, QRect(0, 0, 220, 44), text, tone);
        return img;
    };

    int wOn = 0, wFail = 0, wRestart = 0, wMissing = 0, wOff = 0, wEmpty = 0;
    const QImage imgOnLight = renderPill(ThemeMode::Light, QStringLiteral("已启用"), QStringLiteral("on"), &wOn);
    const QImage imgFailLight = renderPill(ThemeMode::Light, QStringLiteral("加载失败"), QStringLiteral("fail"), &wFail);
    const QImage imgRestartLight = renderPill(ThemeMode::Light, QStringLiteral("需重启"), QStringLiteral("restart"), &wRestart);
    const QImage imgMissingLight = renderPill(ThemeMode::Light, QStringLiteral("未找到"), QStringLiteral("missing"), &wMissing);
    const QImage imgOffLight = renderPill(ThemeMode::Light, QStringLiteral("未找到"), QStringLiteral("off"), &wOff);
    const QImage imgEmpty = renderPill(ThemeMode::Light, QString(), QStringLiteral("on"), &wEmpty);

    QVERIFY(wOn > 26);
    QVERIFY(wFail > 26);
    QVERIFY(wRestart > 26);
    QVERIFY(wMissing > 26);
    QCOMPARE(wMissing, wOff);
    QCOMPARE(wEmpty, 26);
    QVERIFY(imgOnLight != imgFailLight);
    QVERIFY(imgMissingLight != imgOffLight);
    QVERIFY(!imgEmpty.isNull());

    // Missing pill must keep interior pixels transparent (Qt::NoBrush), whereas "off" fills SurfaceSunken
    const QRgb missingInterior = imgMissingLight.pixel(wMissing - 4, 22);
    const QRgb offInterior = imgOffLight.pixel(wOff - 4, 22);
    QCOMPARE(qAlpha(missingInterior), 0);
    QVERIFY(qAlpha(offInterior) > 0);

    // Dark vs Light mode produces distinct palette rendering
    int wOnDark = 0;
    const QImage imgOnDark = renderPill(ThemeMode::Dark, QStringLiteral("已启用"), QStringLiteral("on"), &wOnDark);
    QVERIFY(imgOnDark != imgOnLight);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(PluginStatusPill, PluginStatusPillTest)
#include "PluginStatusPillTest.moc"
