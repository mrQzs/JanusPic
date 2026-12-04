#pragma once

#include "janus/base/janus_base_export.h"

#include <QString>
#include <Qt>

namespace janus::base {

class JANUS_BASE_API PathSemantics final {
public:
    static bool isCaseSensitiveAt(const QString& path);
    static Qt::CaseSensitivity qtCaseSensitivityAt(const QString& path);

    static QString normalizeCleanPath(const QString& path);
    static QString canonicalCompareKey(const QString& path);
    static QString normalizePathKey(const QString& path) {
        return canonicalCompareKey(path);
    }

    static bool samePath(const QString& a, const QString& b);
    static bool isSubpathOrEqual(const QString& root, const QString& candidate);
    static bool isVolumeReadOnly(const QString& dirPath);
};

}  // namespace janus::base
