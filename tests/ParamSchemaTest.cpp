#include "janus/plugin/IEditOperationBase.h"
#include "janus/plugin/PluginParamSchema.h"

#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include <array>
#include <cstring>

using namespace janus::plugin;

namespace {

class TintGainOperation final : public IEditOperationBase {
public:
    QString id() const override { return QStringLiteral("com.janus.test.tint-gain"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("Tint Gain"); }
    QString summarize(const QVariantMap& params) const override {
        return QStringLiteral("gain=%1").arg(params.value(QStringLiteral("gain"), 1.0).toDouble());
    }
    QVariantMap upgrade(const QVariantMap& params, int /*fromVersion*/) const override { return params; }

    std::string parameterSchemaJson() const override {
        PluginParamSchema schema;
        schema.schemaVersion = 1;
        schema.toolId = "com.janus.test.tint-gain";
        schema.supportsLivePreview = true;

        ParamControlSpec gain;
        gain.key = "gain";
        gain.type = ParamControlType::Slider;
        gain.min = 0.0;
        gain.max = 4.0;
        gain.step = 0.1;
        gain.defaultJson = "1.0";
        schema.controls.push_back(std::move(gain));

        ParamControlSpec invert;
        invert.key = "invert";
        invert.type = ParamControlType::Toggle;
        invert.defaultJson = "false";
        schema.controls.push_back(std::move(invert));

        return serializeParamSchemaJson(schema);
    }

    QImage apply(const QImage& input, const QVariantMap& params,
                 const std::atomic_bool* cancel) const override {
        if (input.isNull() || (cancel && cancel->load())) return {};
        QImage out = input.convertToFormat(QImage::Format_RGBA8888);
        const double gain = params.value(QStringLiteral("gain"), 1.0).toDouble();
        const bool invert = params.value(QStringLiteral("invert"), false).toBool();
        for (int y = 0; y < out.height(); ++y) {
            auto* row = out.scanLine(y);
            for (int x = 0; x < out.width(); ++x) {
                for (int c = 0; c < 3; ++c) {
                    int v = int(std::lround(double(row[x * 4 + c]) * gain));
                    v = std::clamp(v, 0, 255);
                    if (invert) v = 255 - v;
                    row[x * 4 + c] = uchar(v);
                }
            }
        }
        return out;
    }
};

}  // namespace

class ParamSchemaTest final : public QObject {
    Q_OBJECT
private slots:
    void serializeAndValidateAllSevenControls();
    void validateParamsAcceptsValidAndRejectsInvalid();
    void invalidSchemaRejected();
    void editOperationBaseApplyBufferRoundTrip();
};

void ParamSchemaTest::serializeAndValidateAllSevenControls() {
    PluginParamSchema schema;
    schema.schemaVersion = 1;
    schema.toolId = "com.janus.test.all-controls";
    schema.supportsLivePreview = true;

    ParamControlSpec s1;
    s1.key = "exposure";
    s1.type = ParamControlType::Slider;
    s1.min = -2.0;
    s1.max = 2.0;
    s1.step = 0.05;
    s1.defaultJson = "0.0";
    s1.labelTrId = "曝光";
    s1.groupTrId = "基础";

    ParamControlSpec s2;
    s2.key = "enabled";
    s2.type = ParamControlType::Toggle;
    s2.defaultJson = "true";

    ParamControlSpec s3;
    s3.key = "blendMode";
    s3.type = ParamControlType::Enum;
    s3.defaultJson = "\"normal\"";
    s3.options = {{"normal", "正常"}, {"multiply", "正片叠底"}};

    ParamControlSpec s4;
    s4.key = "tintColor";
    s4.type = ParamControlType::Color;
    s4.defaultJson = "\"#FF8800\"";
    s4.visibleWhenKey = "enabled";
    s4.visibleWhenValueJson = "true";

    ParamControlSpec s5;
    s5.key = "crop";
    s5.type = ParamControlType::CropRect;
    s5.defaultJson = "{\"x\":0,\"y\":0,\"w\":1,\"h\":1}";

    ParamControlSpec s6;
    s6.key = "anchor";
    s6.type = ParamControlType::Point2d;
    s6.defaultJson = "{\"x\":0.5,\"y\":0.5}";

    ParamControlSpec s7;
    s7.key = "lutFile";
    s7.type = ParamControlType::File;
    s7.defaultJson = "\"\"";

    schema.controls = {s1, s2, s3, s4, s5, s6, s7};
    const std::string json = serializeParamSchemaJson(schema);
    QVERIFY(!json.empty());

    std::string err;
    QVERIFY2(validateParamSchemaJson(json, &err), err.c_str());

    const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(json));
    QVERIFY(doc.isObject());
    const QJsonArray controls = doc.object().value(QStringLiteral("controls")).toArray();
    QCOMPARE(controls.size(), 7);

    const std::array<const char*, 7> expectedTypes = {
        "slider", "toggle", "enum", "color", "cropRect", "point2d", "file"
    };
    for (int i = 0; i < 7; ++i) {
        QCOMPARE(controls.at(i).toObject().value(QStringLiteral("type")).toString(),
                 QString::fromLatin1(expectedTypes[size_t(i)]));
    }
    QVERIFY(controls.at(3).toObject().contains(QStringLiteral("visibleWhen")));
}

void ParamSchemaTest::validateParamsAcceptsValidAndRejectsInvalid() {
    PluginParamSchema schema;
    schema.toolId = "com.janus.test.validate";
    schema.controls = {
        {"amount", ParamControlType::Slider, 0.0, 100.0, 1.0, "50", "", "", "", "", {}},
        {"enabled", ParamControlType::Toggle, 0.0, 1.0, 0.01, "true", "", "", "", "", {}},
        {"mode", ParamControlType::Enum, 0.0, 1.0, 0.01, "\"fast\"", "", "", "", "", {{"fast", "Fast"}, {"hq", "HQ"}}},
        {"color", ParamControlType::Color, 0.0, 1.0, 0.01, "\"#112233\"", "", "", "", "", {}},
        {"crop", ParamControlType::CropRect, 0.0, 1.0, 0.01, "", "", "", "", "", {}},
        {"point", ParamControlType::Point2d, 0.0, 1.0, 0.01, "", "", "", "", "", {}},
        {"path", ParamControlType::File, 0.0, 1.0, 0.01, "\"\"", "", "", "", "", {}},
    };
    const std::string schemaJson = serializeParamSchemaJson(schema);

    const char* validParams = R"({
        "amount": 25.5,
        "enabled": true,
        "mode": "hq",
        "color": "#AABBCCDD",
        "crop": {"x": 10, "y": 20, "w": 100, "h": 50},
        "point": {"x": 0.25, "y": 0.75},
        "path": "sample.cube"
    })";
    std::string err;
    QVERIFY2(validateParamsAgainstSchema(schemaJson, validParams, &err), err.c_str());

    QVERIFY(!validateParamsAgainstSchema(schemaJson, "{not-json", &err));
    QVERIFY(!validateParamsAgainstSchema(schemaJson, "[1,2,3]", &err));
    QVERIFY(!validateParamsAgainstSchema(schemaJson, R"({"unknownKey": 1})", &err));
    QVERIFY(!validateParamsAgainstSchema(schemaJson, R"({"amount": 101})", &err));
    QVERIFY(!validateParamsAgainstSchema(schemaJson, R"({"amount": -1})", &err));
    QVERIFY(!validateParamsAgainstSchema(schemaJson, R"({"enabled": "yes"})", &err));
    QVERIFY(!validateParamsAgainstSchema(schemaJson, R"({"mode": "invalid"})", &err));
    QVERIFY(!validateParamsAgainstSchema(schemaJson, R"({"color": "not-a-color"})", &err));
    QVERIFY(!validateParamsAgainstSchema(schemaJson, R"({"crop": {"x":0,"y":0,"w":-5,"h":10}})", &err));
    QVERIFY(!validateParamsAgainstSchema(schemaJson, R"({"point": {"x":0}})", &err));
    QVERIFY(!validateParamsAgainstSchema(schemaJson, R"({"path": 123})", &err));
}

void ParamSchemaTest::invalidSchemaRejected() {
    std::string err;
    QVERIFY(!validateParamSchemaJson("", &err));
    QVERIFY(!validateParamSchemaJson("{bad", &err));
    QVERIFY(!validateParamSchemaJson(R"({"schemaVersion":0,"toolId":"a","controls":[]})", &err));
    QVERIFY(!validateParamSchemaJson(R"({"schemaVersion":1,"toolId":"","controls":[]})", &err));
    QVERIFY(!validateParamSchemaJson(R"({"schemaVersion":1,"toolId":"a","controls":{}})", &err));
    QVERIFY(!validateParamSchemaJson(
        R"({"schemaVersion":1,"toolId":"a","controls":[{"key":"x","type":"bogus"}]})", &err));
    QVERIFY(!validateParamSchemaJson(
        R"({"schemaVersion":1,"toolId":"a","controls":[{"key":"x","type":"slider","min":10,"max":1}]})",
        &err));
    QVERIFY(!validateParamSchemaJson(
        R"({"schemaVersion":1,"toolId":"a","controls":[{"key":"x","type":"enum","options":[]}]})",
        &err));
    QVERIFY(!validateParamSchemaJson(
        R"({"schemaVersion":1,"toolId":"a","controls":[{"key":"x","type":"toggle"},{"key":"x","type":"toggle"}]})",
        &err));
}

void ParamSchemaTest::editOperationBaseApplyBufferRoundTrip() {
    TintGainOperation op;
    std::string err;
    QVERIFY2(validateParamSchemaJson(op.parameterSchemaJson(), &err), err.c_str());

    std::array<uint8_t, 4 * 2 * 2> srcBytes{};
    for (size_t i = 0; i < srcBytes.size(); i += 4) {
        srcBytes[i + 0] = 20;
        srcBytes[i + 1] = 40;
        srcBytes[i + 2] = 60;
        srcBytes[i + 3] = 255;
    }

    janus::spi::PixelBufferView view;
    view.width = 2;
    view.height = 2;
    view.strideBytes = 8;
    view.format = janus::spi::PixelFormat::Rgba8888;
    view.bytes = srcBytes;

    const janus::spi::PixelBuffer out = op.applyBuffer(view, R"({"gain": 2.0, "invert": false})");
    QVERIFY(!out.empty());
    QCOMPARE(out.width, 2u);
    QCOMPARE(out.height, 2u);
    QCOMPARE(out.format, janus::spi::PixelFormat::Rgba8888);
    QCOMPARE(out.bytes[0], uint8_t(40));
    QCOMPARE(out.bytes[1], uint8_t(80));
    QCOMPARE(out.bytes[2], uint8_t(120));
    QCOMPARE(out.bytes[3], uint8_t(255));

    const janus::spi::PixelBuffer badJsonOut = op.applyBuffer(view, "{malformed");
    QVERIFY(badJsonOut.empty());
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ParamSchema, ParamSchemaTest)
#include "ParamSchemaTest.moc"
