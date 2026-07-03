#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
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
    void fullDecodeModeRejectsCorruptToo();   // A6:完整解码模式回退链
};

void RawImageSourceTest::registersRawSource() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawSource"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    const QStringList names = ctx.imageSources()->sourceNames();
    QVERIFY(names.contains(QStringLiteral("QtImageSource")));
    QVERIFY(names.contains(QStringLiteral("RawImageSource")));
    QVERIFY(names.indexOf(QStringLiteral("RawImageSource")) < names.indexOf(QStringLiteral("QtImageSource")));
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

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    RawImageSourceTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "RawImageSourceTest.moc"
