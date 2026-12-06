#include "NapiPluginBridge.h"
#include "NapiCanvasRenderer.h"
#include "NapiCoreHost.h"

#include "AutoEnhanceEngine.h"
#include "ColorAdjustEngine.h"
#include "FilterPresets.h"
#include "FrameEngine.h"
#include "GeometryEngine.h"
#include "LensCorrection.h"
#include "LensDatabase.h"
#include "Lut3D.h"
#include "MattingEngine.h"
#include "MattingModelEngine.h"
#include "MosaicEngine.h"
#include "PaletteEngine.h"
#include "QrCodeEngine.h"
#include "RedEyeEngine.h"
#include "WatermarkEngine.h"
#ifdef JANUS_HAS_GPL_PLUGINS
#include "ResizeEngine.h"
#endif

#include <QColor>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPoint>
#include <QRect>
#include <QVariantMap>

#include <hilog/log.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace janus::harmony {
namespace {

constexpr unsigned int kHiLogDomain = 0xD001100;
constexpr const char* kHiLogTag = "JanusNapiPlugin";

using janus::plugin::IEditOperationBase;
using janus::plugin::ParamControlSpec;
using janus::plugin::ParamControlType;
using janus::plugin::ParamEnumOption;
using janus::plugin::PluginParamSchema;
using janus::plugin::serializeParamSchemaJson;

QColor parseColorParam(const QVariant& v, const QColor& fallback) {
    if (v.canConvert<QVariantMap>()) {
        const QVariantMap m = v.toMap();
        if (m.contains(QStringLiteral("r")) && m.contains(QStringLiteral("g")) &&
            m.contains(QStringLiteral("b"))) {
            const int r = qBound(0, m.value(QStringLiteral("r")).toInt(), 255);
            const int g = qBound(0, m.value(QStringLiteral("g")).toInt(), 255);
            const int b = qBound(0, m.value(QStringLiteral("b")).toInt(), 255);
            const int a = m.contains(QStringLiteral("a"))
                ? qBound(0, m.value(QStringLiteral("a")).toInt(), 255)
                : 255;
            return QColor(r, g, b, a);
        }
    }
    const QString s = v.toString().trimmed();
    if (!s.isEmpty()) {
        const QColor c(s);
        if (c.isValid()) return c;
    }
    return fallback;
}

QRect parseRectParam(const QVariant& v, const QRect& bounds) {
    if (!v.canConvert<QVariantMap>()) return bounds;
    const QVariantMap m = v.toMap();
    const int x = m.value(QStringLiteral("x"), 0).toInt();
    const int y = m.value(QStringLiteral("y"), 0).toInt();
    const int w = m.value(QStringLiteral("w"), 0).toInt();
    const int h = m.value(QStringLiteral("h"), 0).toInt();
    if (w <= 0 || h <= 0) return bounds;
    return QRect(x, y, w, h).intersected(bounds);
}

QPoint parsePointParam(const QVariant& v, const QPoint& fallback) {
    if (!v.canConvert<QVariantMap>()) return fallback;
    const QVariantMap m = v.toMap();
    return QPoint(m.value(QStringLiteral("x"), fallback.x()).toInt(),
                  m.value(QStringLiteral("y"), fallback.y()).toInt());
}

class ColorAdjustOp final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("color-adjust"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Color Adjust"); }
    QString summarize(const QVariantMap&) const override { return QStringLiteral("Color Adjust"); }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    std::string parameterSchemaJson() const override {
        PluginParamSchema s;
        s.toolId = "color-adjust";
        s.controls = {
            {"brightness", ParamControlType::Slider, -100, 100, 1, "0", "Brightness", "Tone", "", "", {}},
            {"contrast", ParamControlType::Slider, 0.5, 2.0, 0.05, "1.0", "Contrast", "Tone", "", "", {}},
            {"saturation", ParamControlType::Slider, 0.0, 3.0, 0.05, "1.0", "Saturation", "Color", "", "", {}},
            {"temperature", ParamControlType::Slider, -100, 100, 1, "0", "Temperature", "Color", "", "", {}},
            {"sharpen", ParamControlType::Slider, 0, 100, 1, "0", "Sharpen", "Detail", "", "", {}},
        };
        return serializeParamSchemaJson(s);
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const override {
        color_adjust::Params p;
        p.brightness = params.value(QStringLiteral("brightness"), 0).toInt();
        p.contrast = params.value(QStringLiteral("contrast"), 1.0).toDouble();
        p.saturation = params.value(QStringLiteral("saturation"), 1.0).toDouble();
        p.temperature = params.value(QStringLiteral("temperature"), 0).toInt();
        p.sharpen = params.value(QStringLiteral("sharpen"), 0).toInt();
        return color_adjust::apply(input, p);
    }
};

class FiltersOp final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("filters"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Filters"); }
    QString summarize(const QVariantMap&) const override { return QStringLiteral("Filters"); }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    std::string parameterSchemaJson() const override {
        PluginParamSchema s;
        s.toolId = "filters";
        ParamControlSpec presetSpec;
        presetSpec.key = "preset";
        presetSpec.type = ParamControlType::Enum;
        presetSpec.labelTrId = "Preset";
        for (const QString& name : filters::builtinPresetNames()) {
            const QString key = filters::presetStorageKey(name);
            presetSpec.options.push_back({key.toStdString(), name.toStdString()});
        }
        if (!presetSpec.options.empty()) {
            presetSpec.defaultJson = "\"" + presetSpec.options.front().value + "\"";
        }
        s.controls = {
            presetSpec,
            {"strength", ParamControlType::Slider, 0.0, 1.0, 0.05, "0.85", "Strength", "", "", "", {}},
            {"grain", ParamControlType::Slider, 0, 100, 1, "0", "Grain", "", "", "", {}},
            {"vignette", ParamControlType::Slider, 0, 100, 1, "0", "Vignette", "", "", "", {}},
        };
        return serializeParamSchemaJson(s);
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const override {
        QImage out = input;
        const QString key = params.value(QStringLiteral("preset")).toString();
        const QString displayName = filters::presetNameFromStorage(key);
        const QString cube = filters::buildPresetCube(displayName);
        if (!cube.isEmpty()) {
            filters::Lut3D lut;
            if (lut.loadFromCubeText(cube)) {
                out = lut.apply(out, params.value(QStringLiteral("strength"), 0.85).toDouble());
            }
        }
        const int grain = params.value(QStringLiteral("grain"), 0).toInt();
        const int vignette = params.value(QStringLiteral("vignette"), 0).toInt();
        if (grain > 0 || vignette > 0) {
            out = filters::applyGrainVignette(out, grain, vignette);
        }
        return out;
    }
};

class GeometryOp final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("geometry"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Geometry"); }
    QString summarize(const QVariantMap&) const override { return QStringLiteral("Geometry"); }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    std::string parameterSchemaJson() const override {
        PluginParamSchema s;
        s.toolId = "geometry";
        s.controls = {
            {"flip", ParamControlType::Enum, 0, 0, 0, "\"none\"", "Flip", "", "", "",
             {{"none", "None"}, {"horizontal", "Horizontal"}, {"vertical", "Vertical"}}},
            {"rotateDegrees", ParamControlType::Slider, -180.0, 180.0, 1.0, "0.0", "Rotate", "", "", "", {}},
            {"expandCanvas", ParamControlType::Toggle, 0, 0, 0, "true", "Expand Canvas", "", "", "", {}},
            {"cropRect", ParamControlType::CropRect, 0, 0, 0, "{\"x\":0,\"y\":0,\"w\":0,\"h\":0}", "Crop Region", "", "", "", {}},
        };
        return serializeParamSchemaJson(s);
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const override {
        QImage out = input;
        const QString flip = params.value(QStringLiteral("flip"), QStringLiteral("none")).toString();
        if (flip == QLatin1String("horizontal")) out = geometry::flipHorizontal(out);
        else if (flip == QLatin1String("vertical")) out = geometry::flipVertical(out);

        const double deg = params.value(QStringLiteral("rotateDegrees"), 0.0).toDouble();
        if (std::abs(deg) > 1e-4) {
            const int rounded = static_cast<int>(std::lround(deg));
            if (std::abs(deg - rounded) < 1e-4 && (rounded % 90) == 0) {
                int turns = ((rounded / 90) % 4 + 4) % 4;
                if (turns != 0) out = geometry::rotateQuarter(out, turns);
            } else {
                const bool expand = params.value(QStringLiteral("expandCanvas"), true).toBool();
                out = geometry::rotateArbitrary(out, deg, expand);
            }
        }
        const QRect cropRect = parseRectParam(params.value(QStringLiteral("cropRect")), out.rect());
        if (cropRect.isValid() && !cropRect.isEmpty() && cropRect != out.rect()) {
            const QImage cropped = geometry::crop(out, cropRect);
            if (!cropped.isNull()) out = cropped;
        }
        return out;
    }
};

class AutoEnhanceOp final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("auto-enhance"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Auto Enhance"); }
    QString summarize(const QVariantMap&) const override { return QStringLiteral("Auto Enhance"); }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    std::string parameterSchemaJson() const override {
        PluginParamSchema s;
        s.toolId = "auto-enhance";
        s.controls = {
            {"strategy", ParamControlType::Enum, 0, 0, 0, "\"clahe\"", "Strategy", "", "", "",
             {{"grayworld", "Gray World"}, {"retinex", "Retinex"}, {"clahe", "CLAHE"}}},
        };
        return serializeParamSchemaJson(s);
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const override {
        const QString st = params.value(QStringLiteral("strategy"), QStringLiteral("clahe")).toString();
        auto_enhance::Strategy strategy = auto_enhance::Strategy::Clahe;
        if (st == QLatin1String("grayworld")) strategy = auto_enhance::Strategy::GrayWorld;
        else if (st == QLatin1String("retinex")) strategy = auto_enhance::Strategy::Retinex;
        return auto_enhance::enhance(input, strategy);
    }
};

class FrameOp final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("frame"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Frame"); }
    QString summarize(const QVariantMap&) const override { return QStringLiteral("Frame"); }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    std::string parameterSchemaJson() const override {
        PluginParamSchema s;
        s.toolId = "frame";
        s.controls = {
            {"look", ParamControlType::Enum, 0, 0, 0, "\"solid\"", "Look", "", "", "",
             {{"solid", "Solid"}, {"thin", "Thin"}, {"polaroid", "Polaroid"}, {"film", "Film"}, {"shadow", "Shadow"}}},
            {"borderWidth", ParamControlType::Slider, 0, 160, 2, "32", "Border Width", "", "", "", {}},
            {"cornerRadius", ParamControlType::Slider, 0, 40, 1, "0", "Corner Radius", "", "", "", {}},
            {"frameColor", ParamControlType::Color, 0, 0, 0, "\"#FFFFFF\"", "Frame Color", "", "", "", {}},
        };
        return serializeParamSchemaJson(s);
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const override {
        frame::Spec spec;
        const int w = params.value(QStringLiteral("borderWidth"), 32).toInt();
        spec.left = w;
        spec.top = w;
        spec.right = w;
        spec.bottom = w;
        spec.cornerRadius = params.value(QStringLiteral("cornerRadius"), 0).toInt();
        spec.color = parseColorParam(params.value(QStringLiteral("frameColor")), Qt::white);
        const QString look = params.value(QStringLiteral("look"), QStringLiteral("solid")).toString();
        if (look == QLatin1String("thin")) spec.look = frame::Look::Thin;
        else if (look == QLatin1String("polaroid")) { spec.look = frame::Look::Polaroid; spec.bottom = w * 3; }
        else if (look == QLatin1String("film")) spec.look = frame::Look::Film;
        else if (look == QLatin1String("shadow")) spec.look = frame::Look::Shadow;
        return frame::apply(input, spec);
    }
};

class WatermarkOp final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("watermark"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Watermark"); }
    QString summarize(const QVariantMap&) const override { return QStringLiteral("Watermark"); }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    std::string parameterSchemaJson() const override {
        PluginParamSchema s;
        s.toolId = "watermark";
        s.controls = {
            {"mode", ParamControlType::Enum, 0, 0, 0, "\"text\"", "Watermark Type", "", "", "",
             {{"text", "Text"}, {"image", "Image"}}},
            {"imageMarkFile", ParamControlType::File, 0, 0, 0, "\"\"", "Image File", "", "mode", "\"image\"", {}},
            {"anchor", ParamControlType::Enum, 0, 0, 0, "\"bottomRight\"", "Anchor", "", "", "",
             {{"topLeft", "Top Left"}, {"center", "Center"}, {"bottomRight", "Bottom Right"}}},
            {"opacity", ParamControlType::Slider, 0.05, 1.0, 0.05, "0.65", "Opacity", "", "", "", {}},
            {"textColor", ParamControlType::Color, 0, 0, 0, "\"#FFFFFF\"", "Text Color", "", "mode", "\"text\"", {}},
            {"tile", ParamControlType::Toggle, 0, 0, 0, "false", "Tile", "", "", "", {}},
        };
        return serializeParamSchemaJson(s);
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const override {
        watermark::Placement p;
        p.opacity = params.value(QStringLiteral("opacity"), 0.65).toDouble();
        p.tile = params.value(QStringLiteral("tile"), false).toBool();
        const QString anchor = params.value(QStringLiteral("anchor"), QStringLiteral("bottomRight")).toString();
        if (anchor == QLatin1String("topLeft")) p.anchor = watermark::Anchor::TopLeft;
        else if (anchor == QLatin1String("center")) p.anchor = watermark::Anchor::Center;
        else p.anchor = watermark::Anchor::BottomRight;

        const QString mode = params.value(QStringLiteral("mode"), QStringLiteral("text")).toString();
        if (mode == QLatin1String("image")) {
            const QString markPath = QString::fromStdString(NapiCoreHost::resolveUriToPath(
                params.value(QStringLiteral("imageMarkFile")).toString().toStdString()));
            const QImage mark(markPath);
            return watermark::applyImageWatermark(input, mark, p);
        }
        watermark::TextStyle st;
        st.text = QStringLiteral("JanusPic");
        st.color = parseColorParam(params.value(QStringLiteral("textColor")), Qt::white);
        return watermark::applyTextWatermark(input, st, p);
    }
};

class MosaicOp final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("mosaic"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Mosaic"); }
    QString summarize(const QVariantMap&) const override { return QStringLiteral("Mosaic"); }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    std::string parameterSchemaJson() const override {
        PluginParamSchema s;
        s.toolId = "mosaic";
        s.controls = {
            {"style", ParamControlType::Enum, 0, 0, 0, "\"pixel\"", "Style", "", "", "",
             {{"pixel", "Pixel"}, {"blur", "Blur"}, {"solid", "Solid"}, {"frost", "Frost"}}},
            {"region", ParamControlType::CropRect, 0, 0, 0, "{\"x\":0,\"y\":0,\"w\":128,\"h\":128}", "Region", "", "", "", {}},
            {"strength", ParamControlType::Slider, 2, 64, 1, "14", "Strength", "", "", "", {}},
            {"feather", ParamControlType::Slider, 0, 40, 1, "4", "Feather", "", "", "", {}},
            {"solidColor", ParamControlType::Color, 0, 0, 0, "\"#000000\"", "Solid Color", "", "style", "\"solid\"", {}},
        };
        return serializeParamSchemaJson(s);
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const override {
        mosaic::RegionSpec spec;
        spec.rect = parseRectParam(params.value(QStringLiteral("region")), input.rect());
        spec.strength = params.value(QStringLiteral("strength"), 14).toInt();
        spec.feather = params.value(QStringLiteral("feather"), 4).toInt();
        spec.solidColor = parseColorParam(params.value(QStringLiteral("solidColor")), Qt::black);
        const QString st = params.value(QStringLiteral("style"), QStringLiteral("pixel")).toString();
        if (st == QLatin1String("blur")) spec.style = mosaic::Style::GaussianBlur;
        else if (st == QLatin1String("solid")) spec.style = mosaic::Style::SolidColor;
        else if (st == QLatin1String("frost")) spec.style = mosaic::Style::Frost;
        else spec.style = mosaic::Style::PixelBlock;
        return mosaic::applyRegionSpec(input, spec);
    }
};

class RedEyeOp final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("redeye"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Red Eye"); }
    QString summarize(const QVariantMap&) const override { return QStringLiteral("Red Eye"); }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    std::string parameterSchemaJson() const override {
        PluginParamSchema s;
        s.toolId = "redeye";
        s.controls = {
            {"center", ParamControlType::Point2d, 0, 0, 0, "{\"x\":0,\"y\":0}", "Center", "", "", "", {}},
            {"radius", ParamControlType::Slider, 4, 128, 1, "18", "Radius", "", "", "", {}},
            {"strength", ParamControlType::Slider, 0.0, 1.0, 0.05, "0.75", "Strength", "", "", "", {}},
        };
        return serializeParamSchemaJson(s);
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const override {
        const QPoint center = parsePointParam(params.value(QStringLiteral("center")),
                                              QPoint(input.width() / 2, input.height() / 2));
        const int radius = params.value(QStringLiteral("radius"), 18).toInt();
        const double strength = params.value(QStringLiteral("strength"), 0.75).toDouble();
        return redeye::correct(input, center, radius, strength);
    }
};

class LensCorrectionOp final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("lens-correction"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Lens Correction"); }
    QString summarize(const QVariantMap&) const override { return QStringLiteral("Lens Correction"); }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    std::string parameterSchemaJson() const override {
        PluginParamSchema s;
        s.toolId = "lens-correction";
        s.controls = {
            {"distortion", ParamControlType::Toggle, 0, 0, 0, "true", "Distortion", "", "", "", {}},
            {"tca", ParamControlType::Toggle, 0, 0, 0, "true", "Chromatic Aberration", "", "", "", {}},
            {"vignetting", ParamControlType::Toggle, 0, 0, 0, "true", "Vignetting", "", "", "", {}},
            {"manualVignette", ParamControlType::Slider, 0.0, 1.0, 0.05, "0.25", "Manual Vignette", "", "", "", {}},
        };
        return serializeParamSchemaJson(s);
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool* cancel) const override {
        lens::Settings s;
        s.distortion = params.value(QStringLiteral("distortion"), true).toBool();
        s.tca = params.value(QStringLiteral("tca"), true).toBool();
        s.vignetting = params.value(QStringLiteral("vignetting"), true).toBool();
        s.manualVignette = params.value(QStringLiteral("manualVignette"), 0.25).toDouble();
        lens::Profile profile;
        return lens::correct(input, profile, s, cancel);
    }
};

class MattingOp final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("matting"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Matting"); }
    QString summarize(const QVariantMap&) const override { return QStringLiteral("Matting"); }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    std::string parameterSchemaJson() const override {
        PluginParamSchema s;
        s.toolId = "matting";
        s.supportsLivePreview = false;
        s.controls = {
            {"mode", ParamControlType::Enum, 0, 0, 0, "\"classic\"", "Mode", "", "", "",
             {{"classic", "Color Key"}, {"general", "AI General"}, {"portrait", "AI Portrait"}}},
            {"keyColor", ParamControlType::Color, 0, 0, 0, "\"#FFFFFF\"", "Key Color", "", "mode", "\"classic\"", {}},
            {"tolerance", ParamControlType::Slider, 0, 128, 1, "24", "Tolerance", "", "mode", "\"classic\"", {}},
            {"feather", ParamControlType::Slider, 0, 64, 1, "2", "Feather", "", "", "", {}},
        };
        return serializeParamSchemaJson(s);
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool* cancel) const override {
        matting::Options opts;
        opts.colorTolerance = params.value(QStringLiteral("tolerance"), 36).toInt();
        opts.featherRadius = params.value(QStringLiteral("feather"), 2).toInt();
        const QString modeStr = params.value(QStringLiteral("mode"), QStringLiteral("classic")).toString();
        matting::model::Mode mode = matting::model::Mode::Classic;
        if (modeStr == QLatin1String("general")) mode = matting::model::Mode::General;
        else if (modeStr == QLatin1String("portrait")) mode = matting::model::Mode::Portrait;

        if (mode == matting::model::Mode::Classic && params.contains(QStringLiteral("keyColor"))) {
            opts.sampleMode = matting::SampleMode::Manual;
            opts.backgroundSample = parseColorParam(params.value(QStringLiteral("keyColor")), Qt::white);
        } else {
            opts.sampleMode = matting::SampleMode::Boundary;
            opts.backgroundSample = matting::estimateBoundaryColor(input, cancel);
        }
        const auto res = matting::model::apply(input, mode, opts, cancel);
        return res.image;
    }
};

#ifdef JANUS_HAS_GPL_PLUGINS
class ResizeOp final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("resize"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Resize"); }
    QString summarize(const QVariantMap&) const override { return QStringLiteral("Resize"); }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    std::string parameterSchemaJson() const override {
        PluginParamSchema s;
        s.toolId = "resize";
        s.controls = {
            {"width", ParamControlType::Slider, 16, 16384, 1, "1920", "Width", "", "", "", {}},
            {"height", ParamControlType::Slider, 16, 16384, 1, "1080", "Height", "", "", "", {}},
            {"algorithm", ParamControlType::Enum, 0, 0, 0, "\"lanczos\"", "Algorithm", "", "", "",
             {{"nearest", "Nearest"}, {"bilinear", "Bilinear"}, {"bicubic", "Bicubic"}, {"lanczos", "Lanczos"}}},
        };
        return serializeParamSchemaJson(s);
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const override {
        const int w = std::max(1, params.value(QStringLiteral("width"), input.width()).toInt());
        const int h = std::max(1, params.value(QStringLiteral("height"), input.height()).toInt());
        const QString algo = params.value(QStringLiteral("algorithm"), QStringLiteral("lanczos")).toString();
        resize_engine::Algorithm a = resize_engine::Algorithm::Lanczos;
        if (algo == QLatin1String("nearest")) a = resize_engine::Algorithm::Nearest;
        else if (algo == QLatin1String("bilinear")) a = resize_engine::Algorithm::Bilinear;
        else if (algo == QLatin1String("bicubic")) a = resize_engine::Algorithm::Bicubic;
        return resize_engine::resize(input, QSize(w, h), a);
    }
};
#endif

}  // namespace

void NapiPluginBridge::registerBuiltins(janus::facade::CoreFacade& facade) {
    m_ops.clear();
    m_ops.push_back(std::make_unique<ColorAdjustOp>());
    m_ops.push_back(std::make_unique<FiltersOp>());
    m_ops.push_back(std::make_unique<GeometryOp>());
    m_ops.push_back(std::make_unique<AutoEnhanceOp>());
    m_ops.push_back(std::make_unique<FrameOp>());
    m_ops.push_back(std::make_unique<WatermarkOp>());
    m_ops.push_back(std::make_unique<MosaicOp>());
    m_ops.push_back(std::make_unique<RedEyeOp>());
    m_ops.push_back(std::make_unique<LensCorrectionOp>());
    m_ops.push_back(std::make_unique<MattingOp>());
#ifdef JANUS_HAS_GPL_PLUGINS
    m_ops.push_back(std::make_unique<ResizeOp>());
#endif

    for (const auto& op : m_ops) {
        facade.registerEditOperation(op.get());
    }
    OH_LOG_Print(LOG_APP, LOG_INFO, kHiLogDomain, kHiLogTag,
                 "Registered %{public}zu headless plugin tools", m_ops.size());
}

std::vector<std::string> NapiPluginBridge::registeredToolIds() const {
    std::vector<std::string> out;
    out.reserve(m_ops.size());
    for (const auto& op : m_ops) {
        out.push_back(op->id().toStdString());
    }
    return out;
}

napi_value NapiPluginBridge::napiListPluginTools(napi_env env, napi_callback_info /*info*/) {
    static const char* kIds[] = {
        "color-adjust", "filters", "geometry", "auto-enhance",
        "frame", "watermark", "mosaic", "redeye", "lens-correction", "matting",
#ifdef JANUS_HAS_GPL_PLUGINS
        "resize",
#endif
    };
    QJsonArray arr;
    for (const char* id : kIds) {
        arr.append(QString::fromLatin1(id));
    }
    const QByteArray compact = QJsonDocument(arr).toJson(QJsonDocument::Compact);
    return napiMakeString(env, std::string(compact.constData(), size_t(compact.size())));
}

napi_value NapiPluginBridge::napiGetToolSchema(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string toolId = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{};
    std::string schema;
    NapiCoreHost::instance().invokeSyncOnHostThread([&]() {
        if (auto* f = NapiCoreHost::instance().facade()) {
            schema = f->queryToolSchemaJson(toolId);
        }
    });
    return napiMakeString(env, schema);
}

napi_value NapiPluginBridge::napiApplyTool(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string toolId = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{};
    const std::string paramsJson = argc >= 2 ? napiGetStringUtf8(env, args[1]) : std::string("{}");
    int64_t expectedRev = -1;
    if (argc >= 3) napi_get_value_int64(env, args[2], &expectedRev);

    napi_deferred deferred = nullptr;
    napi_value promise = nullptr;
    napi_create_promise(env, &deferred, &promise);

    struct ToolResult {
        napi_deferred deferred = nullptr;
        bool ok = false;
        std::string payload;
    };
    napi_value workName = napiMakeString(env, "JanusApplyTool");
    napi_threadsafe_function tsfn = nullptr;
    napi_create_threadsafe_function(
        env, nullptr, nullptr, workName, 0, 1, nullptr, nullptr, nullptr,
        [](napi_env jenv, napi_value, void*, void* raw) {
            std::unique_ptr<ToolResult> res(static_cast<ToolResult*>(raw));
            if (res->ok) {
                napiResolveDeferredString(jenv, res->deferred, res->payload);
            } else {
                napiRejectDeferredError(jenv, res->deferred, res->payload);
            }
        },
        &tsfn);

    NapiCoreHost::instance().postToHostThread([deferred, tsfn, toolId, paramsJson, expectedRev]() {
        auto* f = NapiCoreHost::instance().facade();
        bool ok = false;
        std::string payload = "CoreFacade unavailable";
        if (f) {
            const uint64_t rev = expectedRev >= 0 ? static_cast<uint64_t>(expectedRev) : f->state().stateRevision;
            ok = f->applyToolParameters(toolId, paramsJson, rev);
            payload = ok ? NapiCoreHost::stateToJson(f->state())
                         : std::string("Tool execution or schema validation failed for ") + toolId;
            if (ok) {
                NapiCanvasRenderer::instance().requestRepaint();
            }
        }
        auto* out = new ToolResult{deferred, ok, std::move(payload)};
        napi_call_threadsafe_function(tsfn, out, napi_tsfn_blocking);
        napi_release_threadsafe_function(tsfn, napi_tsfn_release);
    });
    return promise;
}

napi_value NapiPluginBridge::napiExtractPalette(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string rawPath = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{};
    int32_t k = 6;
    if (argc >= 2) napi_get_value_int32(env, args[1], &k);
    const int clampedK = std::clamp(k, 1, 16);

    return NapiCoreHost::dispatchAsyncToHost(env, [rawPath, clampedK]() -> std::pair<bool, std::string> {
        const std::string resolved = NapiCoreHost::resolveUriToPath(rawPath);
        const QImage img = NapiCoreHost::loadJanusImage(resolved);
        if (img.isNull()) {
            return {false, "Failed to decode image for palette extraction: " + resolved};
        }
        const auto swatches = palette::extract(img, clampedK);
        QJsonArray arr;
        for (const auto& sw : swatches) {
            QJsonObject o;
            o.insert(QStringLiteral("hex"), sw.color.name(QColor::HexRgb).toUpper());
            o.insert(QStringLiteral("proportion"), sw.proportion);
            arr.append(o);
        }
        const QByteArray compact = QJsonDocument(arr).toJson(QJsonDocument::Compact);
        return {true, std::string(compact.constData(), size_t(compact.size()))};
    });
}

napi_value NapiPluginBridge::napiDecodeQrCode(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string rawPath = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{};

    return NapiCoreHost::dispatchAsyncToHost(env, [rawPath]() -> std::pair<bool, std::string> {
        const std::string resolved = NapiCoreHost::resolveUriToPath(rawPath);
        const QImage img = NapiCoreHost::loadJanusImage(resolved);
        if (img.isNull()) {
            return {false, "Failed to decode image for QR detection: " + resolved};
        }
        const auto decoded = janus::qrcode::QrCodeEngine::decode(img);
        QJsonArray arr;
        for (const auto& code : decoded.codes) {
            QJsonObject o;
            o.insert(QStringLiteral("text"), code.text);
            o.insert(QStringLiteral("validUtf8"), code.validUtf8);
            arr.append(o);
        }
        QJsonObject root;
        root.insert(QStringLiteral("ok"), decoded.ok());
        root.insert(QStringLiteral("error"), decoded.error);
        root.insert(QStringLiteral("codes"), arr);
        const QByteArray compact = QJsonDocument(root).toJson(QJsonDocument::Compact);
        return {true, std::string(compact.constData(), size_t(compact.size()))};
    });
}

}  // namespace janus::harmony
