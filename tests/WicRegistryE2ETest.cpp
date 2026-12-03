// R1/T6.3:WicImageSource 注册接线 E2E——经 CoreContext 内建 registry
// 验证兜底回退链:JXR(WIC encoder 运行期生成,链路自证)、BC1 DDS
// (手拼)、错后缀魔数嗅探、超限声明头分配前拒绝(手拼 400MP 头 DDS,
// 文件 KB 级——读头即拒,数据截断无妨,恰证「回退到兜底不绕护栏」)。
#include "WicRuntime.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"

#include <QtTest>

#include <QDataStream>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

#include <wincodec.h>

using Microsoft::WRL::ComPtr;

namespace {

// BC1 DDS(设计前置实证):声明尺寸可与数据解耦——超限用例只需改头。
QByteArray buildBc1Dds(quint32 width, quint32 height, int blockCount) {
    QByteArray dds;
    QDataStream s(&dds, QIODevice::WriteOnly);
    s.setByteOrder(QDataStream::LittleEndian);
    s.writeRawData("DDS ", 4);
    const quint32 kFlags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x80000;
    // linearSize = 顶层全部块字节数(T6.2 复核低级项:此前少算 height 维)。
    s << quint32(124) << kFlags << height << width
      << quint32((width / 4) * (height / 4) * 8) << quint32(0) << quint32(0);
    for (int i = 0; i < 11; ++i) s << quint32(0);
    s << quint32(32) << quint32(0x4);
    s.writeRawData("DXT1", 4);
    s << quint32(0) << quint32(0) << quint32(0) << quint32(0) << quint32(0);
    s << quint32(0x1000) << quint32(0) << quint32(0) << quint32(0) << quint32(0);
    const quint16 c565 = quint16((25 << 11) | (25 << 5) | 6);   // ≈(200,100,50)
    for (int b = 0; b < blockCount; ++b) s << c565 << c565 << quint32(0);
    return dds;
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

// WIC 自身 encoder 生成 JXR(内建编码器;同库自证仅用于回退链路验证,
// 格式覆盖真值由 PicTest 人工样张兜底——设计 §5)。
bool writeJxr(const QString& path, const QImage& src) {
    janus::core::wic::ComCallGuard com;
    if (!com.usable()) return false;
    auto factory = janus::core::wic::createFactory();
    if (!factory) return false;

    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatWmp, nullptr,
                                      &encoder)))
        return false;
    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream))) return false;
    if (FAILED(stream->InitializeFromFilename(
            reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_WRITE)))
        return false;
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)))
        return false;

    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2>         props;
    if (FAILED(encoder->CreateNewFrame(&frame, &props))) return false;
    if (FAILED(frame->Initialize(props.Get()))) return false;
    if (FAILED(frame->SetSize(UINT(src.width()), UINT(src.height()))))
        return false;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&fmt))) return false;
    if (!IsEqualGUID(fmt, GUID_WICPixelFormat32bppBGRA)) return false;

    QImage bgra = src.convertToFormat(QImage::Format_ARGB32);
    if (FAILED(frame->WritePixels(UINT(bgra.height()),
                                  UINT(bgra.bytesPerLine()),
                                  UINT(bgra.sizeInBytes()),
                                  const_cast<uchar*>(bgra.constBits()))))
        return false;
    return SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

}  // namespace

class WicRegistryE2ETest : public QObject {
    Q_OBJECT

    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;

private slots:
    void initTestCase() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"),
                                             QStringLiteral("WicRegistryE2E"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(),
                                             m_cfg);
        m_ctx->registerBuiltinImageSources();
    }
    void cleanupTestCase() {
        delete m_ctx;
        delete m_cfg;
    }

    void builtinRegistersWicAsLastResort() {
        const QStringList names = m_ctx->imageSources()->sourceNames();
        QVERIFY2(names.contains(QStringLiteral("WicImageSource")),
                 qPrintable(names.join(QLatin1Char(','))));
        // priority −10 兜底:回退次序上必须排最末(registry 按优先级降序)。
        QCOMPARE(names.last(), QStringLiteral("WicImageSource"));

        const QStringList exts = m_ctx->imageSources()->supportedExtensions();
        QVERIFY(exts.contains(QStringLiteral("jxr")));
        QVERIFY(exts.contains(QStringLiteral("dds")));
        // F19:avif 由 HeifImageSource 在有 AV1 能力时合法上报——聚合面
        // 含 avif 时 HEIF 源必须在册;「WIC 恒不报 avif/heic」的假可用
        // 防线本体由 tWicImageSource::supportedExtensionsScope 源级锁死,
        // 此处不再对聚合面做恒不含断言(无 libheif/无 AV1 构建自然不含)。
        if (exts.contains(QStringLiteral("avif")))
            QVERIFY2(names.contains(QStringLiteral("HeifImageSource")),
                     "avif 上报却无 HEIF 源:假可用防线(T6 §2.6)被破");
    }

    // F20 §5.1:JXL 能力硬门——JXL 的静默失效面在配置期(3rdparty 缺失
    // → 源不编入 → tJxlImageSource 不存在 → ctest -R 零匹配仍返回 0)。
    // 本用例挂在无条件构建的测试里,JANUS_REQUIRE_JXL=1 时硬断言聚合面
    // 含 jxl,静默禁用的构建在此必红;日常跑 QSKIP 优雅降级。验收命令:
    // cmake -E env JANUS_REQUIRE_JXL=1 ctest -C Release
    //   -R "WicRegistryE2E|JxlImageSource" --no-tests=error
    void jxlCapabilityHardGate() {
        if (qEnvironmentVariable("JANUS_REQUIRE_JXL") != QStringLiteral("1"))
            QSKIP("设 JANUS_REQUIRE_JXL=1 启用 JXL 能力硬门(交付验收用)");
        const QStringList exts = m_ctx->imageSources()->supportedExtensions();
        QVERIFY2(exts.contains(QStringLiteral("jxl")),
                 "JANUS_REQUIRE_JXL=1 但聚合扩展名无 jxl——libjxl 在配置期"
                 "被静默禁用(3rdparty 缺失/找错路径),核对构建说明文档");
        QVERIFY(m_ctx->imageSources()->sourceNames().contains(
            QStringLiteral("JxlImageSource")));
    }

    void opensJxrThroughRegistry() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QImage src(24, 16, QImage::Format_ARGB32);
        src.fill(QColor(200, 100, 50));
        const QString path = tmp.filePath(QStringLiteral("gen.jxr"));
        QVERIFY2(writeJxr(path, src), "WIC JXR 编码(前置实证)应可用");

        auto stream = m_ctx->imageSources()->open(path);
        QVERIFY2(stream != nullptr, "registry 应经 WIC 兜底打开 JXR");
        QCOMPARE(stream->size(), QSize(24, 16));
        const QImage got = stream->readFrame(0);
        QVERIFY(!got.isNull());
        const QColor c = got.pixelColor(12, 8);
        QVERIFY2(qAbs(c.red() - 200) <= 8 && qAbs(c.green() - 100) <= 8 &&
                     qAbs(c.blue() - 50) <= 8,
                 qPrintable(c.name()));
    }

    void opensBc1DdsThroughRegistry() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("gen.dds"));
        QVERIFY(writeFile(path, buildBc1Dds(8, 8, 4)));

        auto stream = m_ctx->imageSources()->open(path);
        QVERIFY2(stream != nullptr, "registry 应经 WIC 兜底打开 BC1 DDS");
        QCOMPARE(stream->size(), QSize(8, 8));
        const QColor c = stream->readFrame(0).pixelColor(4, 4);
        QVERIFY(qAbs(c.red() - 200) <= 8 && qAbs(c.green() - 100) <= 8 &&
                qAbs(c.blue() - 50) <= 8);
    }

    void wrongExtensionJxrSniffedByMagic() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QImage src(10, 10, QImage::Format_ARGB32);
        src.fill(QColor(30, 60, 90));
        const QString real = tmp.filePath(QStringLiteral("real.jxr"));
        QVERIFY(writeJxr(real, src));
        const QString disguised = tmp.filePath(QStringLiteral("photo.bin"));
        QVERIFY(QFile::copy(real, disguised));

        auto stream = m_ctx->imageSources()->open(disguised);
        QVERIFY2(stream != nullptr, "JXR 魔数(49 49 BC)应被兜底认领");
        QCOMPARE(stream->size(), QSize(10, 10));
    }

    void oversizedHeaderRejectedBeforeAllocation() {
        // 400MP 声明头 + 单块数据(KB 级文件):WIC 读头 GetSize 报声明
        // 尺寸 → kMaxWicPixels(128MP)分配前拒绝 → open null。这同时
        // 锁定「专用源拒绝后回退到兜底,不绕过像素护栏」的设计契约
        // (imagesource-registry-fallback-bypasses-guards 正向应用)。
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("huge.dds"));
        QVERIFY(writeFile(path, buildBc1Dds(20000, 20000, 1)));   // 400MP 头

        QVERIFY2(m_ctx->imageSources()->open(path) == nullptr,
                 "超限声明头必须在分配前拒绝(open null 走错误态)");
    }

    void pngStillHandledByPreferredSources() {
        // 主力格式不受兜底影响:PNG 照常可开(QtImageSource priority 0
        // 在 WIC −10 之前)。
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QImage src(12, 12, QImage::Format_RGB32);
        src.fill(Qt::darkCyan);
        const QString path = tmp.filePath(QStringLiteral("plain.png"));
        QVERIFY(src.save(path, "png"));
        auto stream = m_ctx->imageSources()->open(path);
        QVERIFY(stream != nullptr);
        QCOMPARE(stream->size(), QSize(12, 12));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(WicRegistryE2E, WicRegistryE2ETest)
#include "WicRegistryE2ETest.moc"
