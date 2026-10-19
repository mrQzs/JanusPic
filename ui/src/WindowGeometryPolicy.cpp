// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 mg-chao
// Adapted for JanusPic on 2026-10-19 from Snow Apps:
// https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/src/storage/persistedwindowgeometry.cpp
// Adds nested JSON, overflow validation and a reachable titlebar requirement.

#include "janus/ui/WindowGeometryPolicy.h"

#include <QJsonValue>
#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <limits>

namespace janus::ui {
namespace {

constexpr int kMaximumExtent = 32767;

bool finiteInteger(const QJsonValue& value, int* result) {
    if (!value.isDouble()) return false;
    const double number = value.toDouble();
    if (!std::isfinite(number) || std::floor(number) != number
        || number < std::numeric_limits<int>::min()
        || number > std::numeric_limits<int>::max()) {
        return false;
    }
    *result = static_cast<int>(number);
    return true;
}

bool positiveExtent(const QJsonValue& value, int* result) {
    if (!finiteInteger(value, result)) return false;
    return *result >= 1 && *result <= kMaximumExtent;
}

bool parseRect(const QJsonObject& object, QRect* result) {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    if (!finiteInteger(object.value(QStringLiteral("x")), &x)
        || !finiteInteger(object.value(QStringLiteral("y")), &y)
        || !positiveExtent(object.value(QStringLiteral("width")), &width)
        || !positiveExtent(object.value(QStringLiteral("height")), &height)) {
        return false;
    }
    const qint64 right = qint64(x) + width - 1;
    const qint64 bottom = qint64(y) + height - 1;
    if (right > std::numeric_limits<int>::max()
        || bottom > std::numeric_limits<int>::max()) return false;
    *result = QRect(QPoint(x, y), QPoint(int(right), int(bottom)));
    return true;
}

QJsonObject rectToJson(const QRect& rect) {
    return QJsonObject{
        {QStringLiteral("x"), rect.x()},
        {QStringLiteral("y"), rect.y()},
        {QStringLiteral("width"), rect.width()},
        {QStringLiteral("height"), rect.height()}};
}

}  // namespace

std::optional<PersistedWindowGeometry>
parseWindowGeometry(const QJsonObject& object) {
    QRect normal;
    const QJsonValue normalValue = object.value(QStringLiteral("normal"));
    if (!normalValue.isObject() || !parseRect(normalValue.toObject(), &normal))
        return std::nullopt;

    const QJsonValue maximizedValue = object.value(QStringLiteral("maximized"));
    if (!maximizedValue.isUndefined() && !maximizedValue.isBool())
        return std::nullopt;
    const QJsonValue fullscreenValue = object.value(QStringLiteral("fullscreen"));
    if (!fullscreenValue.isUndefined() && !fullscreenValue.isBool())
        return std::nullopt;

    PersistedWindowGeometry result;
    result.normalGeometry = normal;
    result.maximized = maximizedValue.toBool(false);
    result.fullscreen = fullscreenValue.toBool(false);
    return result;
}

QJsonObject windowGeometryToJson(const QRect& normalGeometry, bool maximized, bool fullscreen) {
    return QJsonObject{
        {QStringLiteral("normal"), rectToJson(normalGeometry)},
        {QStringLiteral("maximized"), maximized},
        {QStringLiteral("fullscreen"), fullscreen}};
}

QRect clampWindowGeometryToScreens(const QRect& geometry,
                                   const QList<QRect>& availableGeometries) {
    if (geometry.isEmpty()) return geometry;
    QRect fallback;
    for (const QRect& available : availableGeometries) {
        if (available.isEmpty()) continue;
        if (fallback.isEmpty()) fallback = available;
        // Preserve user placement only when enough of the titlebar is usable.
        // A one-pixel edge or a visible bottom strip must not strand the window.
        const int titleHeight = std::min(32, geometry.height());
        const QRect titlebar(geometry.topLeft(),
            QPoint(geometry.right(), int(qint64(geometry.top()) + titleHeight - 1)));
        const QRect visible = titlebar.intersected(available);
        if (visible.height() == titleHeight
            && visible.width() >= std::min(64, geometry.width())) return geometry;
    }
    if (fallback.isEmpty()) return geometry;
    const int width = std::min(geometry.width(), fallback.width());
    const int height = std::min(geometry.height(), fallback.height());
    const int x = qBound(fallback.left(), geometry.x(), fallback.right() - width + 1);
    const int y = qBound(fallback.top(), geometry.y(), fallback.bottom() - height + 1);
    return QRect(QPoint(x, y),
                 QPoint(int(qint64(x) + width - 1), int(qint64(y) + height - 1)));
}

QSize clampWindowSize(const QSize& size, const QSize& minimum,
                      const QSize& maximum) {
    return size.expandedTo(minimum).expandedTo(QSize(1, 1))
        .boundedTo(maximum.expandedTo(QSize(1, 1)));
}

PersistedWindowGeometry fitPersistedWindowGeometry(
    const PersistedWindowGeometry& persisted, const QSize& minimumSize,
    const QList<QRect>& availableGeometries) {
    PersistedWindowGeometry result = persisted;
    QSize largest;
    for (const QRect& available : availableGeometries) {
        if (!available.isEmpty()) largest = largest.expandedTo(available.size());
    }
    const QSize maximum = largest.isEmpty()
        ? QSize(kMaximumExtent, kMaximumExtent) : largest;
    const QSize size = clampWindowSize(result.normalGeometry.size(), minimumSize, maximum);
    // Growing a valid one-pixel rect near INT_MAX can overflow its right edge.
    const int x = int(std::min(qint64(result.normalGeometry.x()),
        qint64(std::numeric_limits<int>::max()) - size.width() + 1));
    const int y = int(std::min(qint64(result.normalGeometry.y()),
        qint64(std::numeric_limits<int>::max()) - size.height() + 1));
    result.normalGeometry = QRect(QPoint(x, y),
        QPoint(int(qint64(x) + size.width() - 1), int(qint64(y) + size.height() - 1)));
    result.normalGeometry = clampWindowGeometryToScreens(
        result.normalGeometry, availableGeometries);
    return result;
}

}  // namespace janus::ui
