#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QScopeGuard>
#include <QTemporaryDir>

using namespace janus;

namespace {

QString makeCorruptRaw(const QDir& dir, const QString& name) {
    const QString path = dir.absoluteFilePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))       // 前置失败必须炸,含 release
        qFatal("cannot write corrupt raw fixture: %s", qPrintable(path));
    file.write("not a valid raw file");
    return path;
}

}  // namespace

class RawImageSourceTest : public QObject {
    Q_OBJECT
private slots:
    void registersRawSource();
    void advertisesCommonRawExtensions();
    void rejectsCorruptRawWithoutFallback();
    void rejectsCorruptRawWithTiffMagicWithoutFallback();
    void fullDecodeModeRejectsCorruptToo();   // A6:完整解码模式回退链
    void realRawPreviewOpensViaRegistry();    // 5DS CR2 回归(JANUS_REAL_RAW_DIR 门控)
};

void RawImageSourceTest::registersRawSource() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawSource"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    const QStringList names = ctx.imageSources()->sourceNames();
    QVERIFY(names.contains(QStringLiteral("QtImageSource")));
    QVERIFY(names.contains(QStringLiteral("RawImageSource")));
    QVERIFY(names.indexOf(QStringLiteral("RawImageSource")) < names.indexOf(QStringLiteral("QtImageSource")));
    // 5DS CR2 回归:TIFF 容器 RAW 自带 TIFF 魔数,TiffImageSource 会按魔数
    // 认领且 open 仅读尺寸必成功——专用 RAW 源必须排在其前(RawImageSource.h
    // priority 注释),否则 registry 停止探测,RAW 永远轮不到。
    const int tiffIdx = names.indexOf(QStringLiteral("TiffImageSource"));
    if (tiffIdx >= 0)
        QVERIFY(names.indexOf(QStringLiteral("RawImageSource")) < tiffIdx);
}

void RawImageSourceTest::advertisesCommonRawExtensions() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawExtensions"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    const QStringList extensions = ctx.imageSources()->supportedExtensions();
    QVERIFY(extensions.contains(QStringLiteral("cr2")));
    QVERIFY(extensions.contains(QStringLiteral("nef")));
    QVERIFY(extensions.contains(QStringLiteral("arw")));
    QVERIFY(extensions.contains(QStringLiteral("dng")));
    QVERIFY(extensions.contains(QStringLiteral("rw2")));
}

void RawImageSourceTest::rejectsCorruptRawWithoutFallback() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = makeCorruptRaw(dir, QStringLiteral("broken.cr2"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawCorrupt"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    QVERIFY(!ctx.imageSources()->open(path));
}

void RawImageSourceTest::rejectsCorruptRawWithTiffMagicWithoutFallback() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("broken.pef"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray payload = QByteArray::fromHex("49492A0008000000");
        QCOMPARE(file.write(payload), payload.size());
    }

    static QtMessageHandler prevHandler = nullptr;
    static QStringList tiffCriticals;
    tiffCriticals.clear();
    prevHandler = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& ctx, const QString& msg) {
        if (type >= QtCriticalMsg && ctx.category
            && QLatin1String(ctx.category).startsWith(QLatin1String("qt.imageformats.tiff"))) {
            tiffCriticals.append(msg);
        }
        if (prevHandler) prevHandler(type, ctx, msg);
    });
    const auto restoreHandler = qScopeGuard([] {
        qInstallMessageHandler(prevHandler);
        prevHandler = nullptr;
    });

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawTiffMagicCorrupt"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    QVERIFY(!ctx.imageSources()->open(path));
    QVERIFY2(tiffCriticals.isEmpty(), qPrintable(tiffCriticals.join(QLatin1Char('\n'))));
}

// A6:perf/rawFullDecode=true 时注册完整解码模式,损坏文件在
// 完整解码 → 回退预览的全链路上仍被干净拒绝(不崩、不误开)。
// 合法 RAW 的全像素验证需真实样张,留人工验收。
void RawImageSourceTest::fullDecodeModeRejectsCorruptToo() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = makeCorruptRaw(dir, QStringLiteral("broken2.arw"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("RawFullDecode"));
    cfg.set(QStringLiteral("perf/rawFullDecode"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    QVERIFY(!ctx.imageSources()->open(path));
}

// 5DS CR2 真机回归(环境变量门控,与 H5b 同款):修复前 CR2 的 TIFF 魔数被
// TiffImageSource(优先级曾高于 RAW)抢单,open 仅读 IFD0 尺寸必成功 →
// registry 停止回退;readFrame 才撞旧式 JPEG-in-TIFF(libtiff 未配 OJPEG)
// 出空帧 → 看图通道恒黑。RAW 源提级后由 LibRaw 直取内嵌预览。逐张断言
// registry 能开且首帧非空。设 JANUS_REAL_RAW_DIR=<真RAW目录> 才跑。
void RawImageSourceTest::realRawPreviewOpensViaRegistry() {
    const QByteArray rawDir = qgetenv("JANUS_REAL_RAW_DIR");
    if (rawDir.isEmpty())
        QSKIP("设 JANUS_REAL_RAW_DIR=<真RAW目录> 后运行(样张见 raw.pixls.us CC0)");
    QDir dir(QString::fromLocal8Bit(rawDir));
    const QStringList raws = dir.entryList(
        {QStringLiteral("*.arw"), QStringLiteral("*.cr2"),
         QStringLiteral("*.nef"), QStringLiteral("*.dng")},
        QDir::Files, QDir::Name);
    QVERIFY2(!raws.isEmpty(), "目录内无 RAW 样张");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("RawRealPreview"));
    // Codex 复审(中):显式钉死预览模式,不依赖默认值/残留配置。
    cfg.set(QStringLiteral("perf/rawFullDecode"), false);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    for (const QString& name : raws) {
        auto stream = ctx.imageSources()->open(dir.absoluteFilePath(name));
        QVERIFY2(stream != nullptr, qPrintable(name + QStringLiteral(" 打不开")));
        const QImage frame = stream->readFrame(0);
        QVERIFY2(!frame.isNull() && frame.width() > 0 && frame.height() > 0,
                 qPrintable(name + QStringLiteral(" 首帧为空")));
    }
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    RawImageSourceTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "RawImageSourceTest.moc"
