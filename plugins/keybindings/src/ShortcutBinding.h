// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 mg-chao
// Adapted for JanusPic on 2026-10-19 from Snow Apps:
// https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/src/shortcuts/shortcutbinding.cpp
// This adapter keeps the portable-text canonicalization used by the existing
// Qt QAction keybinding store; Snow's platform-specific physical-key layer is
// intentionally not imported.

#pragma once

#include <QString>

namespace janus::keybindings {

[[nodiscard]] QString canonicalPortableText(
    const QString& text,
    bool allowModifierOnlyShift = false,
    bool allowModifierOnlyAlt = false,
    bool allowModifierOnlyControl = false);

[[nodiscard]] bool isReservedMacShortcut(const QString& text);

}  // namespace janus::keybindings
