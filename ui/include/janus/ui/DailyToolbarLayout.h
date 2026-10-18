// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 mg-chao
// Adapted for JanusPic on 2026-10-19 from Snow Apps:
// https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/include/snow_shot/presentation/screenshottoolbarlayoutmodel.h
// The ordered visible/hidden normalization and move operations are adapted to
// JanusPic's daily-view toolbar IDs. The Snow editor registry is not imported.

#pragma once

#include <QSet>
#include <QVariantMap>
#include <QStringList>

#include <algorithm>

namespace janus::ui {

struct DailyToolbarLayout {
    QStringList visible;
    QStringList hidden;
};

class DailyToolbarLayoutModel final {
public:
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

    static bool isKnown(const QString& id) {
        return knownIds().contains(id) || requiredIds().contains(id);
    }

    static bool isRequired(const QString& id) { return requiredIds().contains(id); }

    static DailyToolbarLayout defaults() { return {knownIds(), {}}; }

    static DailyToolbarLayout normalize(const DailyToolbarLayout& input) {
        DailyToolbarLayout result;
        QSet<QString> positioned;
        for (const QString& id : input.visible) {
            if (isKnown(id) && !isRequired(id) && !positioned.contains(id)) {
                positioned.insert(id);
                result.visible.push_back(id);
            }
        }
        QSet<QString> hidden;
        for (const QString& id : input.hidden) {
            if (isKnown(id) && !isRequired(id) && !positioned.contains(id)
                && !hidden.contains(id)) {
                hidden.insert(id);
                result.hidden.push_back(id);
            }
        }
        for (const QString& id : knownIds()) {
            if (!positioned.contains(id) && !hidden.contains(id))
                result.visible.push_back(id);
        }
        return result;
    }

    static DailyToolbarLayout moveToVisible(const DailyToolbarLayout& input,
                                            const QString& id, int targetIndex) {
        DailyToolbarLayout result = normalize(input);
        if (!isKnown(id) || isRequired(id)) return result;
        const int hiddenIndex = result.hidden.indexOf(id);
        if (hiddenIndex >= 0) result.hidden.removeAt(hiddenIndex);
        const int sourceIndex = result.visible.indexOf(id);
        if (sourceIndex >= 0) {
            result.visible.removeAt(sourceIndex);
            if (sourceIndex < targetIndex) --targetIndex;
        }
        targetIndex = std::clamp(targetIndex, 0, static_cast<int>(result.visible.size()));
        result.visible.insert(targetIndex, id);
        return result;
    }

    static DailyToolbarLayout moveToHidden(const DailyToolbarLayout& input,
                                           const QString& id, int targetIndex) {
        DailyToolbarLayout result = normalize(input);
        if (!isKnown(id) || isRequired(id)) return result;
        const int sourceIndex = result.visible.indexOf(id);
        if (sourceIndex >= 0) result.visible.removeAt(sourceIndex);
        const int hiddenIndex = result.hidden.indexOf(id);
        if (hiddenIndex >= 0) {
            result.hidden.removeAt(hiddenIndex);
            if (hiddenIndex < targetIndex) --targetIndex;
        }
        targetIndex = std::clamp(targetIndex, 0, static_cast<int>(result.hidden.size()));
        result.hidden.insert(targetIndex, id);
        return result;
    }

    static QVariantMap toVariant(const DailyToolbarLayout& input) {
        const DailyToolbarLayout value = normalize(input);
        return {{QStringLiteral("visible"), value.visible},
                {QStringLiteral("hidden"), value.hidden}};
    }

    static DailyToolbarLayout fromVariant(const QVariantMap& map) {
        DailyToolbarLayout input;
        input.visible = map.value(QStringLiteral("visible")).toStringList();
        input.hidden = map.value(QStringLiteral("hidden")).toStringList();
        if (input.visible.isEmpty() && input.hidden.isEmpty()) return defaults();
        return normalize(input);
    }
};

}  // namespace janus::ui
