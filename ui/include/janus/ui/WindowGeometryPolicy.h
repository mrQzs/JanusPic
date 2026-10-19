// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 mg-chao
// Adapted for JanusPic on 2026-10-19 from Snow Apps:
// https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/include/snow_shot/storage/persistedwindowgeometry.h
// Qt logical coordinates, Janus exports and validated session JSON.

#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QList>
#include <QRect>
#include <QSize>
#include <QJsonObject>

#include <optional>

namespace janus::ui {

// The persisted, monitor-independent part of a top-level window session.
struct JANUS_UI_API PersistedWindowGeometry {
    QRect normalGeometry;
    bool maximized = false;
    bool fullscreen = false;
};

JANUS_UI_API std::optional<PersistedWindowGeometry>
parseWindowGeometry(const QJsonObject& object);

JANUS_UI_API QJsonObject
windowGeometryToJson(const QRect& normalGeometry, bool maximized, bool fullscreen = false);

// Keep placement when its titlebar is reachable; otherwise clamp to the first
// nonempty screen (primary first). Invalid screen rectangles are ignored.
JANUS_UI_API QRect
clampWindowGeometryToScreens(const QRect& geometry,
                             const QList<QRect>& availableGeometries);

JANUS_UI_API QSize
clampWindowSize(const QSize& size, const QSize& minimum,
                const QSize& maximum);

JANUS_UI_API PersistedWindowGeometry
fitPersistedWindowGeometry(const PersistedWindowGeometry& persisted,
                           const QSize& minimumSize,
                           const QList<QRect>& availableGeometries);

}  // namespace janus::ui
