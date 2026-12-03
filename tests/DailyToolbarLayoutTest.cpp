#include "janus/ui/DailyToolbarLayout.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include <cmath>
#include <limits>
#include <utility>

using janus::ui::DailyToolbarLayout;
using janus::ui::DailyToolbarLayoutModel;

namespace {
using Model = DailyToolbarLayoutModel;
using Positions = QList<QStringList>;

// Put unrelated actions in hidden so expected positions remain explicit.
DailyToolbarLayout onlyPositions(Positions positions) {
    return Model::normalize({std::move(positions), Model::knownIds()});
}

void verifyEveryActionOnce(const DailyToolbarLayout& layout) {
    QStringList actual = Model::visibleIds(layout) + layout.hidden;
    QStringList expected = Model::knownIds();
    actual.sort();
    expected.sort();
    QCOMPARE(actual, expected);
    for (const QStringList& position : layout.positions)
        QVERIFY(!position.isEmpty());
}
} // namespace

class DailyToolbarLayoutTest final : public QObject {
    Q_OBJECT
private slots:
    void defaultLayoutContainsStableOrderAndRequiredItems() {
        const DailyToolbarLayout layout = Model::defaults();
        QCOMPARE(Model::visibleIds(layout), QStringList({
            QStringLiteral("open"), QStringLiteral("browse"),
            QStringLiteral("prev"), QStringLiteral("next"),
            QStringLiteral("fit"), QStringLiteral("actual"),
            QStringLiteral("zoomOut"), QStringLiteral("zoomIn"),
            QStringLiteral("properties"), QStringLiteral("fullscreen")
        }));
        QCOMPARE(layout.positions.size(), Model::knownIds().size());
        for (const QStringList& position : layout.positions)
            QCOMPARE(position.size(), 1);
        QVERIFY(layout.hidden.isEmpty());
        QCOMPARE(Model::requiredIds(), QStringList({"mode", "edit", "more"}));
        for (const QString& id : Model::requiredIds()) {
            QVERIFY(Model::isKnown(id));
            QVERIFY(Model::isRequired(id));
            QVERIFY(!Model::visibleIds(layout).contains(id));
        }
        verifyEveryActionOnce(layout);
    }

    void normalizePreservesGroupsAndRepairsDuplicatesUnknownAndMissing() {
        const DailyToolbarLayout input{
            {{"zoomIn", "unknown", "fit", "zoomIn", "mode"}, {},
             {"fit", "browse", "edit"}, {"not-a-tool", "more"}},
            {"browse", "open", "open", "mode", "edit", "more", "unknown"}};
        const DailyToolbarLayout result = Model::normalize(input);
        QCOMPARE(result.positions, Positions({{"zoomIn", "fit"}, {"browse"},
            {"prev"}, {"next"}, {"actual"}, {"zoomOut"}, {"properties"}, {"fullscreen"}}));
        QCOMPARE(result.hidden, QStringList({"open"}));
        const auto again = Model::normalize(result);
        QCOMPARE(again.positions, result.positions);
        QCOMPARE(again.hidden, result.hidden);
        verifyEveryActionOnce(result);
    }

    void allOptionalActionsCanRemainHidden() {
        const DailyToolbarLayout layout = Model::normalize({{}, Model::knownIds()});
        QVERIFY(layout.positions.isEmpty());
        QCOMPARE(layout.hidden, Model::knownIds());
        QCOMPARE(Model::fromVariant(Model::toVariant(layout)).hidden, layout.hidden);
        QVERIFY(Model::fromVariant(Model::toVariant(layout)).positions.isEmpty());
        const QVariantMap legacy{{"visible", QStringList{}}, {"hidden", layout.hidden}};
        QVERIFY(Model::fromVariant(legacy).positions.isEmpty());
        QCOMPARE(Model::fromVariant(legacy).hidden, layout.hidden);
        const auto restored = Model::stackInPosition(layout, "fit", 99, 99);
        QCOMPARE(restored.positions, Positions({{"fit"}}));
        QVERIFY(!restored.hidden.contains("fit"));
        verifyEveryActionOnce(restored);
    }

    void movingSingletonUsesInsertionIndexBeforeRemoval() {
        const auto input = onlyPositions({{"open"}, {"browse"}, {"prev"}, {"next"}});
        QCOMPARE(Model::moveToPosition(input, "open", 3).positions,
                 Positions({{"browse"}, {"prev"}, {"open"}, {"next"}}));
        QCOMPARE(Model::moveToPosition(input, "open", 1).positions, input.positions);
        QCOMPARE(Model::moveToPosition(input, "next", 0).positions,
                 Positions({{"next"}, {"open"}, {"browse"}, {"prev"}}));
        QCOMPARE(Model::moveToPosition(input, "open", 99).positions,
                 Positions({{"browse"}, {"prev"}, {"next"}, {"open"}}));
        QCOMPARE(Model::moveToPosition(input, "next", -99).positions,
                 Positions({{"next"}, {"open"}, {"browse"}, {"prev"}}));
    }

    void splittingStackKeepsRemainingPositionAndCanRestoreHiddenItem() {
        const auto input = onlyPositions({{"open", "browse"}, {"prev"}, {"next"}});
        const auto split = Model::moveToPosition(input, "browse", 3);
        QCOMPARE(split.positions, Positions({{"open"}, {"prev"}, {"next"}, {"browse"}}));
        QCOMPARE(Model::moveToPosition(input, "browse", 0).positions,
                 Positions({{"browse"}, {"open"}, {"prev"}, {"next"}}));
        const auto restored = Model::moveToPosition(split, "fit", 1);
        QCOMPARE(restored.positions,
                 Positions({{"open"}, {"fit"}, {"prev"}, {"next"}, {"browse"}}));
        QVERIFY(!restored.hidden.contains("fit"));
        verifyEveryActionOnce(restored);
    }

    void stackingAcrossPositionsCorrectsRemovedPositionIndex() {
        const auto input = onlyPositions({{"open"}, {"browse", "prev"}, {"next"}});
        const auto forward = Model::stackInPosition(input, "open", 1, 1);
        QCOMPARE(forward.positions, Positions({{"browse", "open", "prev"}, {"next"}}));
        const auto backward = Model::stackInPosition(input, "next", 1, 0);
        QCOMPARE(backward.positions, Positions({{"open"}, {"next", "browse", "prev"}}));
        const auto splitSource = Model::stackInPosition(input, "prev", 2, 1);
        QCOMPARE(splitSource.positions, Positions({{"open"}, {"browse"}, {"next", "prev"}}));
        const auto hidden = Model::stackInPosition(input, "fit", 1, 99);
        QCOMPARE(hidden.positions, Positions({{"open"}, {"browse", "prev", "fit"}, {"next"}}));
        QVERIFY(!hidden.hidden.contains("fit"));
        verifyEveryActionOnce(forward);
        verifyEveryActionOnce(backward);
        verifyEveryActionOnce(splitSource);
        verifyEveryActionOnce(hidden);
    }

    void stackingWithinPositionMovesExactlyOnce() {
        const auto input = onlyPositions({{"open", "browse", "prev"}, {"next"}});
        QCOMPARE(Model::stackInPosition(input, "open", 0, 3).positions,
                 Positions({{"browse", "prev", "open"}, {"next"}}));
        QCOMPARE(Model::stackInPosition(input, "prev", 0, 0).positions,
                 Positions({{"prev", "open", "browse"}, {"next"}}));
        QCOMPARE(Model::stackInPosition(input, "browse", 0, 2).positions, input.positions);
        QCOMPARE(Model::stackInPosition(input, "browse", 0, 1).positions, input.positions);
        QCOMPARE(Model::stackInPosition(input, "next", 1, 1).positions, input.positions);
        const auto clamped = Model::stackInPosition(input, "next", -1, -1);
        QCOMPARE(clamped.positions, Positions({{"next", "open", "browse", "prev"}}));
        QCOMPARE(Model::stackInPosition(input, "open", 99, 99).positions,
                 Positions({{"browse", "prev"}, {"next", "open"}}));
        verifyEveryActionOnce(clamped);
    }

    void moveWholePositionRetainsStackOrderAndHiddenItems() {
        const auto input = onlyPositions({{"open", "browse"}, {"prev"}, {"next", "fit"}});
        const auto moved = Model::movePosition(input, 0, 3);
        QCOMPARE(moved.positions, Positions({{"prev"}, {"next", "fit"}, {"open", "browse"}}));
        QCOMPARE(moved.hidden, input.hidden);
        QCOMPARE(Model::movePosition(input, 0, 1).positions, input.positions);
        QCOMPARE(Model::movePosition(input, 1, 1).positions, input.positions);
        QCOMPARE(Model::movePosition(input, 2, -99).positions,
                 Positions({{"next", "fit"}, {"open", "browse"}, {"prev"}}));
        QCOMPARE(Model::movePosition(input, 0, 99).positions, moved.positions);
        QCOMPARE(Model::movePosition(input, -1, 0).positions, input.positions);
        QCOMPARE(Model::movePosition(input, 3, 0).positions, input.positions);
        verifyEveryActionOnce(moved);
    }

    void hidingPrunesOnlyEmptyGroupsAndReordersHiddenItems() {
        auto layout = onlyPositions({{"open", "browse"}, {"prev"}, {"next"}});
        layout = Model::moveToHidden(layout, "browse", 0);
        QCOMPARE(layout.positions, Positions({{"open"}, {"prev"}, {"next"}}));
        QCOMPARE(layout.hidden.first(), QStringLiteral("browse"));
        layout = Model::moveToHidden(layout, "open", 1);
        QCOMPARE(layout.positions, Positions({{"prev"}, {"next"}}));
        QCOMPARE(layout.hidden.first(3), QStringList({"browse", "open", "fit"}));
        layout = Model::moveToHidden(layout, "browse", 3);
        QCOMPARE(layout.hidden.first(3), QStringList({"open", "fit", "browse"}));
        layout = Model::moveToHidden(layout, "browse", -99);
        QCOMPARE(layout.hidden.first(3), QStringList({"browse", "open", "fit"}));
        verifyEveryActionOnce(layout);
    }

    void fixedOrUnknownActionsCannotBeMovedGroupedOrHidden() {
        const auto input = onlyPositions({{"open", "browse"}, {"prev"}});
        for (const QString& id : QStringList{"mode", "edit", "more", "unknown", ""}) {
            for (const auto& result : {Model::moveToPosition(input, id, 0),
                                      Model::stackInPosition(input, id, 0, 0),
                                      Model::moveToHidden(input, id, 0)}) {
                QCOMPARE(result.positions, input.positions);
                QCOMPARE(result.hidden, input.hidden);
            }
        }
    }

    void legacyLayoutsMigrateWithoutReordering_data() {
        QTest::addColumn<QVariant>("version");
        QTest::newRow("unversioned") << QVariant{};
        QTest::newRow("zero") << QVariant{0};
        QTest::newRow("one") << QVariant{1};
        QTest::newRow("one-as-string") << QVariant{QStringLiteral("1")};
        QTest::newRow("one-as-json-number") << QVariant{1.0};
    }

    void legacyLayoutsMigrateWithoutReordering() {
        QFETCH(QVariant, version);
        QVariantMap stored{{"visible", QStringList{"next", "open", "fit"}},
                           {"hidden", QStringList{"browse"}},
                           {"positions", QVariantList{QVariant::fromValue(QStringList{"zoomIn", "zoomOut"})}}};
        if (version.isValid())
            stored.insert("schemaVersion", version);
        QVERIFY(Model::isSupportedVariant(stored));
        const auto result = Model::fromVariant(stored);
        QCOMPARE(result.positions.first(3), Positions({{"next"}, {"open"}, {"fit"}}));
        QCOMPARE(result.hidden, QStringList{"browse"});
        for (const auto& position : result.positions)
            QCOMPARE(position.size(), 1);
        QCOMPARE(Model::toVariant(result).value("schemaVersion").toInt(), 2);
        verifyEveryActionOnce(result);
    }

    void versionTwoRoundTripsIncludingJsonAndIgnoresLegacyVisible() {
        const auto input = onlyPositions({{"next", "prev"}, {"fit", "actual"}, {"open"}});
        QVariantMap stored = Model::toVariant(input);
        QCOMPARE(stored.value("schemaVersion").toInt(), 2);
        QVERIFY(!stored.contains("visible"));
        QCOMPARE(stored.value("positions").metaType().id(), QMetaType::QVariantList);
        stored.insert("visible", QStringList{"fullscreen"});
        const auto decoded = Model::fromVariant(stored);
        QCOMPARE(decoded.positions, input.positions);
        QCOMPARE(decoded.hidden, input.hidden);
        const QByteArray json = QJsonDocument(QJsonObject::fromVariantMap(stored)).toJson();
        const QVariantMap jsonMap = QJsonDocument::fromJson(json).object().toVariantMap();
        QVERIFY(Model::isSupportedVariant(jsonMap));
        QCOMPARE(Model::fromVariant(jsonMap).positions, input.positions);
        QCOMPARE(Model::fromVariant(jsonMap).hidden, input.hidden);
    }

    void malformedListsOnlyKeepStringIdsAndDoNotMixSchemas() {
        const QVariantMap stored{{"schemaVersion", 2},
            {"positions", QVariantList{
                QVariant{QStringLiteral("open")}, QVariant{42},
                QVariant{QVariantList{QStringLiteral("next"), 1, true, QStringLiteral("prev")}},
                QVariant::fromValue(QStringList{"next", "edit", "unknown"})}},
            {"hidden", QVariantList{QStringLiteral("browse"), 12, QStringLiteral("open")}},
            {"visible", QStringList{"zoomIn"}}};
        const auto result = Model::fromVariant(stored);
        QCOMPARE(result.positions.first(), QStringList({"next", "prev"}));
        QCOMPARE(result.positions.at(1), QStringList{"fit"});
        QCOMPARE(result.hidden, QStringList({"browse", "open"}));
        verifyEveryActionOnce(result);
        QCOMPARE(Model::fromVariant({}).positions, Model::defaults().positions);
        QCOMPARE(Model::fromVariant({{"schemaVersion", 2}, {"positions", "open"}}).positions,
                 Model::defaults().positions);
    }

    void unsupportedSchemasNeverInterpretOrRewriteFields_data() {
        QTest::addColumn<QVariant>("version");
        QTest::newRow("future") << QVariant{3};
        QTest::newRow("negative") << QVariant{-1};
        QTest::newRow("fractional") << QVariant{2.5};
        QTest::newRow("almost-supported") << QVariant{std::nextafter(2.0, 3.0)};
        QTest::newRow("boolean") << QVariant{true};
        QTest::newRow("overflow") << QVariant{std::numeric_limits<qulonglong>::max()};
        QTest::newRow("nan") << QVariant{std::numeric_limits<double>::quiet_NaN()};
        QTest::newRow("infinity") << QVariant{std::numeric_limits<double>::infinity()};
        QTest::newRow("invalid") << QVariant{};
        QTest::newRow("unknown-string") << QVariant{QStringLiteral("new-layout")};
        QTest::newRow("fraction-string") << QVariant{QStringLiteral("2.5")};
    }

    void unsupportedSchemasNeverInterpretOrRewriteFields() {
        QFETCH(QVariant, version);
        const QVariantMap stored{{"schemaVersion", version},
            {"positions", QVariantList{QVariant::fromValue(QStringList{"next", "prev"})}},
            {"visible", QStringList{"fullscreen"}}, {"hidden", Model::knownIds()},
            {"futureMetadata", QStringLiteral("retain me")}};
        const QVariantMap before = stored;
        QVERIFY(!Model::isSupportedVariant(stored));
        const auto result = Model::fromVariant(stored);
        QCOMPARE(result.positions, Model::defaults().positions);
        QVERIFY(result.hidden.isEmpty());
        // Compare fields independently because NaN intentionally is not equal to itself.
        QCOMPARE(stored.keys(), before.keys());
        for (const QString& key : QStringList{"positions", "visible", "hidden", "futureMetadata"})
            QCOMPARE(stored.value(key), before.value(key));
        QCOMPARE(stored.value("schemaVersion").metaType().id(),
                 before.value("schemaVersion").metaType().id());
    }

    void stackPresentationUsesBottomAvailableActionWithoutRememberingClicks() {
        const QStringList position{"open", "browse", "prev", "next"};
        QSet<QString> available{"open", "browse", "prev", "next"};
        const auto predicate = [&available](const QString& id) { return available.contains(id); };
        auto shown = Model::stackPresentation(position, predicate);
        QCOMPARE(shown.itemIds, position);
        QCOMPARE(shown.popoverItemIds, QStringList({"next", "prev", "browse", "open"}));
        QCOMPARE(shown.entryItemId(), QStringLiteral("next"));
        available.remove("next");
        available.remove("browse");
        shown = Model::stackPresentation(position, predicate);
        QCOMPARE(shown.itemIds, QStringList({"open", "prev"}));
        QCOMPARE(shown.popoverItemIds, QStringList({"prev", "open"}));
        QCOMPARE(shown.entryItemId(), QStringLiteral("prev"));
        available.clear();
        shown = Model::stackPresentation(position, predicate);
        QVERIFY(shown.itemIds.isEmpty());
        QVERIFY(shown.popoverItemIds.isEmpty());
        QVERIFY(shown.entryItemId().isEmpty());
        available.insert("next");
        QCOMPARE(Model::stackPresentation(position, predicate).entryItemId(), QStringLiteral("next"));
        QCOMPARE(position, QStringList({"open", "browse", "prev", "next"}));
        QVERIFY(Model::stackPresentation({}, predicate).entryItemId().isEmpty());
    }

    // B2-06:每个使用模式一份布局。目录里默认隐藏的工具起始在隐藏列表,存档里
    // 缺了也回到隐藏列表;其它缺的工具补到末尾位置;不在目录里的丢掉。
    void catalogLayoutsKeepDefaultHiddenToolsHidden() {
        const janus::ui::ToolbarCatalog catalog{
            {"adjust", "filters", "ai", "save", "redeye", "frame"}, {"redeye", "frame"}};
        const DailyToolbarLayout defaults = Model::defaults(catalog);
        QCOMPARE(defaults.positions, Positions({{"adjust"}, {"filters"}, {"ai"}, {"save"}}));
        QCOMPARE(defaults.hidden, QStringList({"redeye", "frame"}));

        const DailyToolbarLayout stored{{{"ai", "adjust"}, {"open"}, {"redeye"}}, {"save"}};
        const DailyToolbarLayout normalized = Model::normalize(stored, catalog);
        QCOMPARE(normalized.positions,
                 Positions({{"ai", "adjust"}, {"redeye"}, {"filters"}}));   // open 不属于该模式
        QCOMPARE(normalized.hidden, QStringList({"save", "frame"}));

        const QVariantMap map = Model::toVariant(normalized, catalog);
        const DailyToolbarLayout restored = Model::fromVariant(map, catalog);
        QCOMPARE(restored.positions, normalized.positions);
        QCOMPARE(restored.hidden, normalized.hidden);
        // 没存过 = 该模式的默认布局;日常看图的目录不认这些 id。
        QCOMPARE(Model::fromVariant({}, catalog).hidden, defaults.hidden);
        QCOMPARE(Model::normalize(stored).positions.first(), QStringList({"open"}));

        const DailyToolbarLayout moved = Model::moveToPosition(defaults, "frame", 1, catalog);
        QCOMPARE(moved.positions.at(1), QStringList({"frame"}));
        QCOMPARE(moved.hidden, QStringList({"redeye"}));
        const DailyToolbarLayout grouped = Model::stackInPosition(moved, "redeye", 0, 0, catalog);
        QCOMPARE(grouped.positions.first(), QStringList({"redeye", "adjust"}));
        QVERIFY(grouped.hidden.isEmpty());
        QCOMPARE(Model::moveToHidden(grouped, "save", 0, catalog).hidden, QStringList({"save"}));
        QCOMPARE(Model::movePosition(grouped, 0, 2, catalog).positions.at(1),
                 QStringList({"redeye", "adjust"}));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(DailyToolbarLayout, DailyToolbarLayoutTest)
#include "DailyToolbarLayoutTest.moc"
