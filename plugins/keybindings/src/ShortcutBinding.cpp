// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 mg-chao
// Adapted for JanusPic on 2026-10-19 from Snow Apps:
// https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/src/shortcuts/shortcutbinding.cpp

#include "ShortcutBinding.h"

#include <QKeySequence>
#include <QRegularExpression>

namespace janus::keybindings {
namespace {

bool modifierOnlyKey(Qt::Key key) {
    return key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Shift
        || key == Qt::Key_Meta || key == Qt::Key_AltGr
        || key == Qt::Key_Super_L || key == Qt::Key_Super_R;
}

}  // namespace

QString canonicalPortableText(const QString& text,
                              bool allowModifierOnlyShift,
                              bool allowModifierOnlyAlt,
                              bool allowModifierOnlyControl) {
    QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) return {};

    struct ModifierReplacement {
        QRegularExpression pattern;
        QString replacement;
    };
    // Accept common human/native spellings, but always store Qt PortableText.
    static const ModifierReplacement replacements[] = {
        {QRegularExpression(QStringLiteral("\\b(?:control|ctrl)\\b"),
                             QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("Ctrl")},
        {QRegularExpression(QStringLiteral("\\b(?:command|cmd)\\b"),
                             QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("Ctrl")},
        {QRegularExpression(QStringLiteral("\\b(?:option|alt)\\b"),
                             QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("Alt")},
        {QRegularExpression(QStringLiteral("\\bshift\\b"),
                             QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("Shift")},
        {QRegularExpression(QStringLiteral("\\b(?:windows|win|super|meta)\\b"),
                             QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("Meta")},
        {QRegularExpression(QStringLiteral("\\bnum\\b"),
                             QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("Num")},
    };
    for (const auto& replacement : replacements)
        trimmed.replace(replacement.pattern, replacement.replacement);

    if (allowModifierOnlyShift
        && trimmed.compare(QStringLiteral("Shift"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("Shift");
    if (allowModifierOnlyAlt
        && trimmed.compare(QStringLiteral("Alt"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("Alt");
    if (allowModifierOnlyControl
        && trimmed.compare(QStringLiteral("Ctrl"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("Ctrl");

    QKeySequence sequence = QKeySequence::fromString(trimmed, QKeySequence::PortableText);
    if (sequence.isEmpty())
        sequence = QKeySequence::fromString(trimmed, QKeySequence::NativeText);
    if (sequence.count() != 1) return {};

    const QKeyCombination combination = sequence[0];
    const Qt::Key key = combination.key();
    if (allowModifierOnlyShift && key == Qt::Key_Shift
        && combination.keyboardModifiers() == Qt::ShiftModifier)
        return QStringLiteral("Shift");
    if (allowModifierOnlyAlt && key == Qt::Key_Alt
        && combination.keyboardModifiers() == Qt::AltModifier)
        return QStringLiteral("Alt");
    if (allowModifierOnlyControl && key == Qt::Key_Control
        && combination.keyboardModifiers() == Qt::ControlModifier)
        return QStringLiteral("Ctrl");
    if (key == Qt::Key_unknown || modifierOnlyKey(key)) return {};
    return sequence.toString(QKeySequence::PortableText).trimmed();
}

bool isReservedMacShortcut(const QString& text) {
    const QString canon = canonicalPortableText(text);
    return canon.compare(QLatin1String("Ctrl+Q"), Qt::CaseInsensitive) == 0
        || canon.compare(QLatin1String("Ctrl+W"), Qt::CaseInsensitive) == 0
        || canon.compare(QLatin1String("Ctrl+H"), Qt::CaseInsensitive) == 0
        || canon.compare(QLatin1String("Ctrl+M"), Qt::CaseInsensitive) == 0;
}

}  // namespace janus::keybindings
