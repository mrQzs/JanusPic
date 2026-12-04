#include "janus/plugin/PluginParamSchema.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>

#include <cmath>

namespace janus::plugin {
namespace {

bool setErr(std::string* outError, const std::string& msg) {
    if (outError) *outError = msg;
    return false;
}

bool parseControlType(const QString& name, ParamControlType& outType) {
    if (name == QLatin1String("slider"))        { outType = ParamControlType::Slider;   return true; }
    if (name == QLatin1String("toggle"))        { outType = ParamControlType::Toggle;   return true; }
    if (name == QLatin1String("enum"))          { outType = ParamControlType::Enum;     return true; }
    if (name == QLatin1String("color"))         { outType = ParamControlType::Color;    return true; }
    if (name == QLatin1String("cropRect"))      { outType = ParamControlType::CropRect; return true; }
    if (name == QLatin1String("point2d"))       { outType = ParamControlType::Point2d;  return true; }
    if (name == QLatin1String("file"))          { outType = ParamControlType::File;     return true; }
    return false;
}

QJsonValue parseJsonFragment(std::string_view raw, bool& ok) {
    ok = false;
    if (raw.empty()) return QJsonValue::Undefined;
    // Wrap in array so scalar literals ("1", "true", "\"a\"", "#ff0000") parse cleanly.
    QByteArray wrapped;
    wrapped.reserve(qsizetype(raw.size()) + 2);
    wrapped.append('[');
    wrapped.append(raw.data(), qsizetype(raw.size()));
    wrapped.append(']');
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(wrapped, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray() || doc.array().size() != 1) {
        return QJsonValue::Undefined;
    }
    ok = true;
    return doc.array().at(0);
}

bool isValidColorValue(const QJsonValue& val) {
    if (val.isString()) {
        static const QRegularExpression hexRe(QStringLiteral("^#[0-9A-Fa-f]{6}([0-9A-Fa-f]{2})?$"));
        return hexRe.match(val.toString().trimmed()).hasMatch();
    }
    if (val.isObject()) {
        const QJsonObject obj = val.toObject();
        return obj.value(QStringLiteral("r")).isDouble()
            && obj.value(QStringLiteral("g")).isDouble()
            && obj.value(QStringLiteral("b")).isDouble();
    }
    return false;
}

bool isValidCropRectValue(const QJsonValue& val) {
    if (!val.isObject()) return false;
    const QJsonObject obj = val.toObject();
    return obj.value(QStringLiteral("x")).isDouble()
        && obj.value(QStringLiteral("y")).isDouble()
        && obj.value(QStringLiteral("w")).isDouble()
        && obj.value(QStringLiteral("h")).isDouble()
        && obj.value(QStringLiteral("w")).toDouble() >= 0.0
        && obj.value(QStringLiteral("h")).toDouble() >= 0.0;
}

bool isValidPoint2dValue(const QJsonValue& val) {
    if (!val.isObject()) return false;
    const QJsonObject obj = val.toObject();
    return obj.value(QStringLiteral("x")).isDouble()
        && obj.value(QStringLiteral("y")).isDouble();
}

}  // namespace

std::string serializeParamSchemaJson(const PluginParamSchema& schema) {
    QJsonObject root;
    root.insert(QStringLiteral("schemaVersion"), schema.schemaVersion);
    root.insert(QStringLiteral("toolId"),
                QString::fromUtf8(schema.toolId.data(), qsizetype(schema.toolId.size())));
    root.insert(QStringLiteral("supportsLivePreview"), schema.supportsLivePreview);

    QJsonArray controlsArr;
    for (const ParamControlSpec& ctrl : schema.controls) {
        QJsonObject cObj;
        cObj.insert(QStringLiteral("key"),
                    QString::fromUtf8(ctrl.key.data(), qsizetype(ctrl.key.size())));
        cObj.insert(QStringLiteral("type"),
                    QString::fromLatin1(paramControlTypeName(ctrl.type)));
        if (!ctrl.labelTrId.empty()) {
            cObj.insert(QStringLiteral("labelTrId"),
                        QString::fromUtf8(ctrl.labelTrId.data(), qsizetype(ctrl.labelTrId.size())));
        }
        if (!ctrl.groupTrId.empty()) {
            cObj.insert(QStringLiteral("groupTrId"),
                        QString::fromUtf8(ctrl.groupTrId.data(), qsizetype(ctrl.groupTrId.size())));
        }
        if (ctrl.type == ParamControlType::Slider) {
            cObj.insert(QStringLiteral("min"), ctrl.min);
            cObj.insert(QStringLiteral("max"), ctrl.max);
            cObj.insert(QStringLiteral("step"), ctrl.step);
        }
        if (!ctrl.defaultJson.empty()) {
            bool ok = false;
            const QJsonValue defVal = parseJsonFragment(ctrl.defaultJson, ok);
            cObj.insert(QStringLiteral("default"),
                        ok ? defVal : QJsonValue(QString::fromUtf8(ctrl.defaultJson.data(),
                                                                  qsizetype(ctrl.defaultJson.size()))));
        }
        if (!ctrl.visibleWhenKey.empty()) {
            QJsonObject vw;
            vw.insert(QStringLiteral("key"),
                      QString::fromUtf8(ctrl.visibleWhenKey.data(), qsizetype(ctrl.visibleWhenKey.size())));
            if (!ctrl.visibleWhenValueJson.empty()) {
                bool ok = false;
                const QJsonValue val = parseJsonFragment(ctrl.visibleWhenValueJson, ok);
                vw.insert(QStringLiteral("equals"),
                          ok ? val : QJsonValue(QString::fromUtf8(ctrl.visibleWhenValueJson.data(),
                                                                  qsizetype(ctrl.visibleWhenValueJson.size()))));
            }
            cObj.insert(QStringLiteral("visibleWhen"), vw);
        }
        if (!ctrl.options.empty()) {
            QJsonArray opts;
            for (const ParamEnumOption& opt : ctrl.options) {
                QJsonObject o;
                o.insert(QStringLiteral("value"),
                         QString::fromUtf8(opt.value.data(), qsizetype(opt.value.size())));
                if (!opt.labelTrId.empty()) {
                    o.insert(QStringLiteral("labelTrId"),
                             QString::fromUtf8(opt.labelTrId.data(), qsizetype(opt.labelTrId.size())));
                }
                opts.append(o);
            }
            cObj.insert(QStringLiteral("options"), opts);
        }
        controlsArr.append(cObj);
    }
    root.insert(QStringLiteral("controls"), controlsArr);

    const QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Compact);
    return std::string(json.constData(), size_t(json.size()));
}

bool validateParamSchemaJson(std::string_view schemaJson, std::string* outError) {
    if (outError) outError->clear();
    if (schemaJson.empty()) return setErr(outError, "Empty schema JSON");

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(
        QByteArray(schemaJson.data(), qsizetype(schemaJson.size())), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return setErr(outError, "Schema JSON must be a valid JSON object");
    }

    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("schemaVersion")).toInt(0) <= 0) {
        return setErr(outError, "schemaVersion must be >= 1");
    }
    if (root.value(QStringLiteral("toolId")).toString().trimmed().isEmpty()) {
        return setErr(outError, "toolId must be a non-empty string");
    }
    if (!root.value(QStringLiteral("controls")).isArray()) {
        return setErr(outError, "controls must be an array");
    }

    const QJsonArray controls = root.value(QStringLiteral("controls")).toArray();
    QSet<QString> seenKeys;
    for (int i = 0; i < controls.size(); ++i) {
        if (!controls.at(i).isObject()) {
            return setErr(outError, "Each control entry must be an object");
        }
        const QJsonObject c = controls.at(i).toObject();
        const QString key = c.value(QStringLiteral("key")).toString().trimmed();
        if (key.isEmpty()) {
            return setErr(outError, "Control entry missing non-empty key");
        }
        if (seenKeys.contains(key)) {
            return setErr(outError, "Duplicate control key in schema");
        }
        seenKeys.insert(key);

        ParamControlType type = ParamControlType::Slider;
        if (!parseControlType(c.value(QStringLiteral("type")).toString(), type)) {
            return setErr(outError, "Unknown control type");
        }
        if (type == ParamControlType::Slider) {
            if (!c.value(QStringLiteral("min")).isDouble() || !c.value(QStringLiteral("max")).isDouble()) {
                return setErr(outError, "Slider control requires numeric min and max");
            }
            const double mn = c.value(QStringLiteral("min")).toDouble();
            const double mx = c.value(QStringLiteral("max")).toDouble();
            if (!std::isfinite(mn) || !std::isfinite(mx) || mn > mx) {
                return setErr(outError, "Slider min must be <= max and finite");
            }
            if (c.contains(QStringLiteral("step"))) {
                const double st = c.value(QStringLiteral("step")).toDouble(-1.0);
                if (!std::isfinite(st) || st < 0.0) {
                    return setErr(outError, "Slider step must be finite and >= 0");
                }
            }
        } else if (type == ParamControlType::Enum) {
            const QJsonArray opts = c.value(QStringLiteral("options")).toArray();
            if (opts.isEmpty()) {
                return setErr(outError, "Enum control requires non-empty options");
            }
            for (const QJsonValue& optVal : opts) {
                if (!optVal.isObject() || optVal.toObject().value(QStringLiteral("value")).toString().isEmpty()) {
                    return setErr(outError, "Enum option requires non-empty value");
                }
            }
        }
    }
    return true;
}

bool validateParamsAgainstSchema(std::string_view schemaJson,
                                 std::string_view paramsJson,
                                 std::string* outError) {
    if (!validateParamSchemaJson(schemaJson, outError)) {
        return false;
    }
    if (paramsJson.empty()) {
        return true;
    }

    QJsonParseError err{};
    const QJsonDocument paramsDoc = QJsonDocument::fromJson(
        QByteArray(paramsJson.data(), qsizetype(paramsJson.size())), &err);
    if (err.error != QJsonParseError::NoError || !paramsDoc.isObject()) {
        return setErr(outError, "Parameters must be a valid JSON object");
    }

    const QJsonDocument schemaDoc = QJsonDocument::fromJson(
        QByteArray(schemaJson.data(), qsizetype(schemaJson.size())));
    const QJsonArray controls = schemaDoc.object().value(QStringLiteral("controls")).toArray();

    QHash<QString, QJsonObject> specByKey;
    for (const QJsonValue& v : controls) {
        const QJsonObject c = v.toObject();
        specByKey.insert(c.value(QStringLiteral("key")).toString(), c);
    }

    const QJsonObject paramsObj = paramsDoc.object();
    for (auto it = paramsObj.constBegin(); it != paramsObj.constEnd(); ++it) {
        const auto specIt = specByKey.constFind(it.key());
        if (specIt == specByKey.constEnd()) {
            return setErr(outError, "Unknown parameter key: " + it.key().toStdString());
        }
        const QJsonObject& spec = specIt.value();
        ParamControlType type = ParamControlType::Slider;
        parseControlType(spec.value(QStringLiteral("type")).toString(), type);
        const QJsonValue& val = it.value();

        switch (type) {
        case ParamControlType::Slider: {
            if (!val.isDouble()) {
                return setErr(outError, "Slider parameter must be numeric");
            }
            const double num = val.toDouble();
            const double mn = spec.value(QStringLiteral("min")).toDouble();
            const double mx = spec.value(QStringLiteral("max")).toDouble();
            if (!std::isfinite(num) || num < mn || num > mx) {
                return setErr(outError, "Slider parameter out of [min, max] range");
            }
            break;
        }
        case ParamControlType::Toggle:
            if (!val.isBool()) {
                return setErr(outError, "Toggle parameter must be boolean");
            }
            break;
        case ParamControlType::Enum: {
            if (!val.isString()) {
                return setErr(outError, "Enum parameter must be string");
            }
            const QString s = val.toString();
            const QJsonArray opts = spec.value(QStringLiteral("options")).toArray();
            bool matched = false;
            for (const QJsonValue& opt : opts) {
                if (opt.toObject().value(QStringLiteral("value")).toString() == s) {
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                return setErr(outError, "Enum parameter value is not in schema options");
            }
            break;
        }
        case ParamControlType::Color:
            if (!isValidColorValue(val)) {
                return setErr(outError, "Color parameter must be #RRGGBB(AA) or {r,g,b}");
            }
            break;
        case ParamControlType::CropRect:
            if (!isValidCropRectValue(val)) {
                return setErr(outError, "cropRect parameter must be {x,y,w,h} with w>=0, h>=0");
            }
            break;
        case ParamControlType::Point2d:
            if (!isValidPoint2dValue(val)) {
                return setErr(outError, "point2d parameter must be {x,y}");
            }
            break;
        case ParamControlType::File:
            if (!val.isString()) {
                return setErr(outError, "file parameter must be string");
            }
            break;
        }
    }
    return true;
}

}  // namespace janus::plugin
