// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 mg-chao
// Adapted for JanusPic on 2026-10-19 from Snow Apps:
// https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/include/snow_shot/presentation/screenshottoolbarlayoutmodel.h
// Position normalization, item moves and stack presentation are adapted to
// JanusPic's daily toolbar. Whole-position moves and versioned flat-layout
// migration are JanusPic additions. The Snow editor registry is not imported.

#pragma once

#include <QList>
#include <QSet>
#include <QStringList>
#include <QVariantMap>

#include <algorithm>

namespace janus::ui {

struct DailyToolbarLayout {
    // Each position stores its stack from top to bottom.
    QList<QStringList> positions;
    QStringList hidden;
};

// The tools one toolbar layout may hold (B2-06: 日常看图 and each usage mode
// keep their own layout). Known ids in order give the default positions;
// default-hidden ids start in the hidden list and return there when a stored
// layout predates them.
struct ToolbarCatalog {
    QStringList known;
    QStringList defaultHidden;
};

class DailyToolbarLayoutModel final {
public:
    struct StackPresentation {
        QStringList itemIds;
        QStringList popoverItemIds;

        [[nodiscard]] QString entryItemId() const { return popoverItemIds.value(0); }
    };

    static QStringList knownIds() {
        return {QStringLiteral("open"), QStringLiteral("browse"),
                QStringLiteral("prev"), QStringLiteral("next"),
                QStringLiteral("fit"), QStringLiteral("actual"),
                QStringLiteral("zoomOut"), QStringLiteral("zoomIn"),
                QStringLiteral("properties"), QStringLiteral("fullscreen")};
    }

    static QStringList requiredIds() {
        return {QStringLiteral("mode"), QStringLiteral("edit"), QStringLiteral("more")};
    }

    static ToolbarCatalog dailyCatalog() { return {knownIds(), {}}; }

    static bool isKnown(const QString& id) {
        return knownIds().contains(id) || requiredIds().contains(id);
    }

    static bool isRequired(const QString& id) { return requiredIds().contains(id); }

    static QStringList visibleIds(const DailyToolbarLayout& layout) {
        QStringList result;
        for (const QStringList& position : layout.positions)
            result.append(position);
        return result;
    }

    static DailyToolbarLayout defaults(const ToolbarCatalog& catalog = dailyCatalog()) {
        DailyToolbarLayout result;
        for (const QString& id : catalog.known) {
            if (catalog.defaultHidden.contains(id)) result.hidden.append(id);
            else result.positions.append(QStringList{id});
        }
        return result;
    }

    static DailyToolbarLayout normalize(const DailyToolbarLayout& input,
                                        const ToolbarCatalog& catalog = dailyCatalog()) {
        DailyToolbarLayout result;
        QSet<QString> placed;
        const auto accepts = [&](const QString& id) {
            return catalog.known.contains(id) && !isRequired(id) && !placed.contains(id);
        };
        for (const QStringList& position : input.positions) {
            QStringList normalized;
            for (const QString& id : position) {
                if (accepts(id)) {
                    placed.insert(id);
                    normalized.append(id);
                }
            }
            if (!normalized.isEmpty())
                result.positions.append(normalized);
        }
        for (const QString& id : input.hidden) {
            if (accepts(id)) {
                placed.insert(id);
                result.hidden.append(id);
            }
        }
        for (const QString& id : catalog.known) {
            if (placed.contains(id)) continue;
            if (catalog.defaultHidden.contains(id)) result.hidden.append(id);
            else result.positions.append(QStringList{id});
        }
        return result;
    }

    // Insertion indices refer to the normalized layout before removing source.
    // Splitting an item from a stack leaves the other items at their position.
    static DailyToolbarLayout moveToPosition(const DailyToolbarLayout& input,
                                             const QString& id, int targetPositionIndex,
                                             const ToolbarCatalog& catalog = dailyCatalog()) {
        DailyToolbarLayout result = normalize(input, catalog);
        const ItemLocation source = itemLocation(result, id);
        if (source.positionIndex < 0 && source.hiddenIndex < 0)
            return result;
        if (source.hiddenIndex >= 0)
            result.hidden.removeAt(source.hiddenIndex);
        if (source.positionIndex >= 0) {
            result.positions[source.positionIndex].removeAt(source.itemIndex);
            if (result.positions.at(source.positionIndex).isEmpty()) {
                result.positions.removeAt(source.positionIndex);
                if (source.positionIndex < targetPositionIndex)
                    --targetPositionIndex;
            }
        }
        targetPositionIndex = std::clamp(targetPositionIndex, 0,
                                        static_cast<int>(result.positions.size()));
        result.positions.insert(targetPositionIndex, QStringList{id});
        return result;
    }

    // Compatibility with the original flat model; the index now names a position.
    static DailyToolbarLayout moveToVisible(const DailyToolbarLayout& input,
                                            const QString& id, int targetPositionIndex,
                                            const ToolbarCatalog& catalog = dailyCatalog()) {
        return moveToPosition(input, id, targetPositionIndex, catalog);
    }

    static DailyToolbarLayout stackInPosition(const DailyToolbarLayout& input,
                                              const QString& id, int targetPositionIndex,
                                              int targetItemIndex,
                                              const ToolbarCatalog& catalog = dailyCatalog()) {
        DailyToolbarLayout result = normalize(input, catalog);
        const ItemLocation source = itemLocation(result, id);
        if (source.positionIndex < 0 && source.hiddenIndex < 0)
            return result;
        if (source.hiddenIndex >= 0)
            result.hidden.removeAt(source.hiddenIndex);
        if (result.positions.isEmpty()) {
            result.positions.append(QStringList{id});
            return result;
        }
        targetPositionIndex = std::clamp(targetPositionIndex, 0,
                                        static_cast<int>(result.positions.size()) - 1);
        if (source.positionIndex == targetPositionIndex) {
            result.positions[source.positionIndex].removeAt(source.itemIndex);
            if (source.itemIndex < targetItemIndex)
                --targetItemIndex;
        } else if (source.positionIndex >= 0) {
            result.positions[source.positionIndex].removeAt(source.itemIndex);
            if (result.positions.at(source.positionIndex).isEmpty()) {
                result.positions.removeAt(source.positionIndex);
                if (source.positionIndex < targetPositionIndex)
                    --targetPositionIndex;
            }
        }
        targetItemIndex = std::clamp(targetItemIndex, 0,
                                    static_cast<int>(result.positions.at(targetPositionIndex).size()));
        result.positions[targetPositionIndex].insert(targetItemIndex, id);
        return result;
    }

    static DailyToolbarLayout movePosition(const DailyToolbarLayout& input,
                                           int sourceIndex, int targetInsertIndex,
                                           const ToolbarCatalog& catalog = dailyCatalog()) {
        DailyToolbarLayout result = normalize(input, catalog);
        if (sourceIndex < 0 || sourceIndex >= result.positions.size())
            return result;
        const QStringList position = result.positions.takeAt(sourceIndex);
        if (sourceIndex < targetInsertIndex)
            --targetInsertIndex;
        targetInsertIndex = std::clamp(targetInsertIndex, 0,
                                      static_cast<int>(result.positions.size()));
        result.positions.insert(targetInsertIndex, position);
        return result;
    }

    static DailyToolbarLayout moveToHidden(const DailyToolbarLayout& input,
                                           const QString& id, int targetIndex,
                                           const ToolbarCatalog& catalog = dailyCatalog()) {
        DailyToolbarLayout result = normalize(input, catalog);
        const ItemLocation source = itemLocation(result, id);
        if (source.positionIndex < 0 && source.hiddenIndex < 0)
            return result;
        if (source.positionIndex >= 0) {
            result.positions[source.positionIndex].removeAt(source.itemIndex);
            if (result.positions.at(source.positionIndex).isEmpty())
                result.positions.removeAt(source.positionIndex);
        }
        if (source.hiddenIndex >= 0) {
            result.hidden.removeAt(source.hiddenIndex);
            if (source.hiddenIndex < targetIndex)
                --targetIndex;
        }
        targetIndex = std::clamp(targetIndex, 0, static_cast<int>(result.hidden.size()));
        result.hidden.insert(targetIndex, id);
        return result;
    }

    template <typename IsAvailable>
    static StackPresentation stackPresentation(const QStringList& position,
                                                IsAvailable isAvailable) {
        StackPresentation result;
        for (const QString& id : position) {
            if (isAvailable(id))
                result.itemIds.append(id);
        }
        // The bottom available item is the trigger and first popover action.
        result.popoverItemIds = result.itemIds;
        std::reverse(result.popoverItemIds.begin(), result.popoverItemIds.end());
        return result;
    }

    static QVariantMap toVariant(const DailyToolbarLayout& input,
                                 const ToolbarCatalog& catalog = dailyCatalog()) {
        const DailyToolbarLayout value = normalize(input, catalog);
        QVariantList positions;
        for (const QStringList& position : value.positions)
            positions.append(QVariant::fromValue(position));
        return {{QStringLiteral("schemaVersion"), 2},
                {QStringLiteral("positions"), positions},
                {QStringLiteral("hidden"), value.hidden}};
    }

    // Unsupported schemas are displayed as defaults. Reading never rewrites the
    // stored map: the UI must wait for explicit user confirmation before saving.
    static bool isSupportedVariant(const QVariantMap& map) {
        return schemaVersion(map) >= 0;
    }

    static DailyToolbarLayout fromVariant(const QVariantMap& map,
                                          const ToolbarCatalog& catalog = dailyCatalog()) {
        const int version = schemaVersion(map);
        if (version < 0)
            return defaults(catalog);
        DailyToolbarLayout input;
        input.hidden = stringList(map.value(QStringLiteral("hidden")));
        if (version < 2) {
            for (const QString& id : stringList(map.value(QStringLiteral("visible"))))
                input.positions.append(QStringList{id});
        } else {
            const QVariant positions = map.value(QStringLiteral("positions"));
            if (positions.metaType().id() == QMetaType::QVariantList) {
                for (const QVariant& position : positions.toList())
                    input.positions.append(stringList(position));
            }
        }
        return normalize(input, catalog);
    }

private:
    struct ItemLocation {
        int positionIndex = -1;
        int itemIndex = -1;
        int hiddenIndex = -1;
    };

    static ItemLocation itemLocation(const DailyToolbarLayout& layout, const QString& id) {
        ItemLocation result;
        for (int index = 0; index < layout.positions.size(); ++index) {
            const int itemIndex = static_cast<int>(layout.positions.at(index).indexOf(id));
            if (itemIndex >= 0) {
                result.positionIndex = index;
                result.itemIndex = itemIndex;
                return result;
            }
        }
        result.hiddenIndex = static_cast<int>(layout.hidden.indexOf(id));
        return result;
    }

    static int schemaVersion(const QVariantMap& map) {
        const auto it = map.constFind(QStringLiteral("schemaVersion"));
        if (it == map.cend())
            return 0;
        const QVariant& value = it.value();
        if (value.metaType().id() == QMetaType::QString) {
            const QString version = value.toString();
            if (version == QStringLiteral("0")) return 0;
            if (version == QStringLiteral("1")) return 1;
            if (version == QStringLiteral("2")) return 2;
            return -1;
        }
        // QVariant::toInt can truncate fractional versions; toString can round
        // them. Accept only supported, exact numeric values, including JSON's
        // double representation, and never coerce booleans or custom types.
        switch (value.metaType().id()) {
        case QMetaType::Int:
        case QMetaType::UInt:
        case QMetaType::LongLong:
        case QMetaType::ULongLong:
        case QMetaType::Float:
        case QMetaType::Double: {
            const double version = value.toDouble();
            if (version == 0.0) return 0;
            if (version == 1.0) return 1;
            if (version == 2.0) return 2;
            break;
        }
        default:
            break;
        }
        return -1;
    }

    static QStringList stringList(const QVariant& value) {
        if (value.metaType().id() == QMetaType::QStringList)
            return value.toStringList();
        QStringList result;
        if (value.metaType().id() == QMetaType::QVariantList) {
            for (const QVariant& item : value.toList()) {
                if (item.metaType().id() == QMetaType::QString)
                    result.append(item.toString());
            }
        }
        return result;
    }
};

}  // namespace janus::ui
