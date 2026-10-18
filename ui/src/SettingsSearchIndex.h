// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 mg-chao
// Adapted for JanusPic on 2026-10-19 from Snow Apps:
// https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/src/presentation/settings/settingssearchindex.cpp
// The normalization and weighted field/entry scoring below are adapted from
// that file. JanusPic supplies widget-derived fields instead of Snow's registry;
// its inverted/trigram index and application-specific catalog are not imported.
// This program is free software: you can redistribute it and/or modify it
// under the GNU General Public License as published by the Free Software
// Foundation, either version 3 of the License, or (at your option) any later
// version. It is distributed WITHOUT ANY WARRANTY; without even the implied
// warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details: https://www.gnu.org/licenses/.

#pragma once

#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include <algorithm>

namespace janus::ui::settings_search {

struct NormalizedFields {
    QString title;
    QString description;
    QString path;
    QStringList aliases;
    QStringList optionLabels;
};

inline QString normalized(QString value) {
    value = value.normalized(QString::NormalizationForm_KC).toCaseFolded().trimmed();
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));
    value.replace(whitespace, QStringLiteral(" "));
    return value;
}

inline QStringList normalizedList(const QStringList& values) {
    QStringList result;
    result.reserve(values.size());
    for (const QString& value : values) result.push_back(normalized(value));
    return result;
}

inline int fieldScore(const QString& token, const QString& field,
                      int exact, int prefix, int contains) {
    if (field.isEmpty()) return 0;
    if (field == token) return exact;
    if (field.startsWith(token)) return prefix;
    return field.contains(token) ? contains : 0;
}

inline int entryScore(const NormalizedFields& fields, const QStringList& queryTokens,
                      const QString& normalizedQuery) {
    if (queryTokens.isEmpty()) return 0;
    int total = fields.title == normalizedQuery ? 2000 : 0;
    for (const QString& token : queryTokens) {
        int score = fieldScore(token, fields.title, 1000, 800, 600);
        for (const QString& alias : fields.aliases)
            score = std::max(score, fieldScore(token, alias, 550, 500, 450));
        for (const QString& optionLabel : fields.optionLabels)
            score = std::max(score, fieldScore(token, optionLabel, 500, 450, 400));
        score = std::max(score, fieldScore(token, fields.path, 400, 350, 300));
        score = std::max(score, fieldScore(token, fields.description, 150, 125, 100));
        if (score == 0) return -1;
        total += score;
    }
    return total;
}

}  // namespace janus::ui::settings_search
