#include "janus/ui/DailyToolbarLayout.h"

#include <QtTest>

using janus::ui::DailyToolbarLayout;
using janus::ui::DailyToolbarLayoutModel;

class DailyToolbarLayoutTest final : public QObject {
    Q_OBJECT
private slots:
    void defaultLayoutContainsStableOrderAndRequiredItems() {
        const DailyToolbarLayout layout = DailyToolbarLayoutModel::defaults();
        QCOMPARE(layout.visible, QStringList({
            QStringLiteral("open"), QStringLiteral("browse"),
            QStringLiteral("prev"), QStringLiteral("next"),
            QStringLiteral("fit"), QStringLiteral("actual"),
            QStringLiteral("zoomOut"), QStringLiteral("zoomIn"),
            QStringLiteral("properties"), QStringLiteral("fullscreen")
        }));
        QVERIFY(layout.hidden.isEmpty());
        QVERIFY(DailyToolbarLayoutModel::isRequired(QStringLiteral("mode")));
        QVERIFY(DailyToolbarLayoutModel::isRequired(QStringLiteral("edit")));
        QVERIFY(DailyToolbarLayoutModel::isRequired(QStringLiteral("more")));
    }

    void normalizeRepairsUnknownDuplicateAndMissingItems() {
        DailyToolbarLayout input;
        input.visible = {QStringLiteral("zoomIn"), QStringLiteral("unknown"),
                         QStringLiteral("zoomIn"), QStringLiteral("mode")};
        input.hidden = {QStringLiteral("browse"), QStringLiteral("mode"),
                        QStringLiteral("not-a-tool")};
        const DailyToolbarLayout result = DailyToolbarLayoutModel::normalize(input);
        QCOMPARE(result.visible, QStringList({
            QStringLiteral("zoomIn"),
            QStringLiteral("open"), QStringLiteral("prev"),
            QStringLiteral("next"), QStringLiteral("fit"),
            QStringLiteral("actual"), QStringLiteral("zoomOut"),
            QStringLiteral("properties"),
            QStringLiteral("fullscreen")
        }));
        QCOMPARE(result.hidden, QStringList({QStringLiteral("browse")}));
    }

    void moveAndHidePreserveOrderAndRequiredReachability() {
        DailyToolbarLayout layout = DailyToolbarLayoutModel::defaults();
        layout = DailyToolbarLayoutModel::moveToVisible(layout, QStringLiteral("zoomIn"), 0);
        QCOMPARE(layout.visible.first(), QStringLiteral("zoomIn"));
        layout = DailyToolbarLayoutModel::moveToHidden(layout, QStringLiteral("browse"), 0);
        QVERIFY(!layout.visible.contains(QStringLiteral("browse")));
        QCOMPARE(layout.hidden, QStringList({QStringLiteral("browse")}));
        layout = DailyToolbarLayoutModel::moveToHidden(layout, QStringLiteral("edit"), 0);
        QVERIFY(!layout.visible.contains(QStringLiteral("edit")));
        QVERIFY(!layout.hidden.contains(QStringLiteral("edit")));
        layout = DailyToolbarLayoutModel::moveToVisible(layout, QStringLiteral("browse"), 2);
        QCOMPARE(layout.visible.at(2), QStringLiteral("browse"));
        QVERIFY(layout.hidden.isEmpty());
    }

    void serializationRoundTripsAndMalformedListsFallback() {
        DailyToolbarLayout input;
        input.visible = {QStringLiteral("next"), QStringLiteral("open")};
        input.hidden = {QStringLiteral("browse")};
        const QVariantMap stored = DailyToolbarLayoutModel::toVariant(input);
        QCOMPARE(DailyToolbarLayoutModel::fromVariant(stored).visible,
                 DailyToolbarLayoutModel::normalize(input).visible);
        QCOMPARE(DailyToolbarLayoutModel::fromVariant(stored).hidden,
                 DailyToolbarLayoutModel::normalize(input).hidden);
        QVERIFY(DailyToolbarLayoutModel::fromVariant({}).visible
                    == DailyToolbarLayoutModel::defaults().visible);
    }
};

QTEST_GUILESS_MAIN(DailyToolbarLayoutTest)
#include "DailyToolbarLayoutTest.moc"
