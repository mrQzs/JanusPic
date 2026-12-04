#pragma once

#include "janus/plugin/janus_plugin_export.h"

#include <string>
#include <string_view>
#include <vector>

namespace janus::plugin {

enum class ParamControlType {
    Slider = 0,
    Toggle,
    Enum,
    Color,
    CropRect,
    Point2d,
    File
};

inline constexpr const char* paramControlTypeName(ParamControlType type) noexcept {
    switch (type) {
    case ParamControlType::Slider:   return "slider";
    case ParamControlType::Toggle:   return "toggle";
    case ParamControlType::Enum:     return "enum";
    case ParamControlType::Color:    return "color";
    case ParamControlType::CropRect: return "cropRect";
    case ParamControlType::Point2d:  return "point2d";
    case ParamControlType::File:     return "file";
    }
    return "slider";
}

struct JANUS_PLUGIN_API ParamEnumOption {
    std::string value;
    std::string labelTrId;
};

struct JANUS_PLUGIN_API ParamControlSpec {
    std::string                  key;
    ParamControlType             type = ParamControlType::Slider;
    double                       min = 0.0;
    double                       max = 1.0;
    double                       step = 0.01;
    std::string                  defaultJson;
    std::string                  labelTrId;
    std::string                  groupTrId;
    std::string                  visibleWhenKey;
    std::string                  visibleWhenValueJson;
    std::vector<ParamEnumOption> options;
};

struct JANUS_PLUGIN_API PluginParamSchema {
    int                           schemaVersion = 1;
    std::string                   toolId;
    bool                          supportsLivePreview = true;
    std::vector<ParamControlSpec> controls;
};

JANUS_PLUGIN_API std::string serializeParamSchemaJson(const PluginParamSchema& schema);
JANUS_PLUGIN_API bool validateParamSchemaJson(std::string_view schemaJson,
                                              std::string* outError = nullptr);
JANUS_PLUGIN_API bool validateParamsAgainstSchema(std::string_view schemaJson,
                                                  std::string_view paramsJson,
                                                  std::string* outError = nullptr);

}  // namespace janus::plugin
