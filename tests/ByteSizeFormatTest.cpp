#include "janus/base/ByteSizeFormat.h"
#include "janus/base/TranslationManager.h"
#ifdef Q_OS_WIN
#include "../base/src/platform/win/Win32ComScope.h"
#endif

#include <QtTest/QtTest>

using namespace janus::base;

class ByteSizeFormatTest final : public QObject {
    Q_OBJECT

private slots:
    void formatsStandardBinaryUnits() {
        BinarySizeFormatOptions opts;
        opts.kbDecimals = 1;
        opts.mbDecimals = 1;
        opts.gbDecimals = 1;
        QCOMPARE(formatBinaryDataSize(0, opts), QStringLiteral("0 B"));
        QCOMPARE(formatBinaryDataSize(512, opts), QStringLiteral("512 B"));
        QCOMPARE(formatBinaryDataSize(1536, opts), QStringLiteral("1.5 KB"));
        QCOMPARE(formatBinaryDataSize(4009754, opts), QStringLiteral("3.8 MB"));
        QCOMPARE(humanReadableBytes(2LL * 1024 * 1024 * 1024, opts), QStringLiteral("2.0 GB"));
    }

    void handlesMinUnitsCapsAndNegativeBoundaries() {
        BinarySizeFormatOptions minKb;
        minKb.minUnitKb = true;
        minKb.clampMinOneKb = true;
        minKb.emptyOnNonPositive = true;
        minKb.capAtMegabytes = true;
        QCOMPARE(formatBinaryDataSize(0, minKb), QString());
        QCOMPARE(formatBinaryDataSize(-5, minKb), QString());
        QCOMPARE(formatBinaryDataSize(100, minKb), QStringLiteral("1 KB"));
        QCOMPARE(formatBinaryDataSize(2048, minKb), QStringLiteral("2 KB"));
        QCOMPARE(formatBinaryDataSize(2LL * 1024 * 1024 * 1024, minKb), QStringLiteral("2048.0 MB"));

        BinarySizeFormatOptions urlOpts;
        urlOpts.minUnitKb = true;
        urlOpts.negativeText = QStringLiteral("—");
        urlOpts.capAtMegabytes = true;
        QCOMPARE(formatBinaryDataSize(-1, urlOpts), QStringLiteral("—"));
        QCOMPARE(formatBinaryDataSize(0, urlOpts), QStringLiteral("0 KB"));
        QCOMPARE(formatBinaryDataSize(qint64(2.4 * 1024 * 1024), urlOpts), QStringLiteral("2.4 MB"));

        BinarySizeFormatOptions compact;
        compact.compactOver100Mb = true;
        QCOMPARE(formatBinaryDataSize(50 * 1024, compact), QStringLiteral("50 KB"));
        QCOMPARE(formatBinaryDataSize(512 * 1024, compact), QStringLiteral("0.5 MB"));
        QCOMPARE(formatBinaryDataSize(150LL * 1024 * 1024, compact), QStringLiteral("150 MB"));

        BinarySizeFormatOptions minMb;
        minMb.minUnitMb = true;
        minMb.gbDecimals = 1;
        QCOMPARE(formatBinaryDataSize(256LL * 1024 * 1024, minMb), QStringLiteral("256 MB"));
        QCOMPARE(formatBinaryDataSize(2LL * 1024 * 1024 * 1024, minMb), QStringLiteral("2.0 GB"));
    }

    void ceilAndFixedUnitHelpers() {
        QCOMPARE(ceilMegabytes(-10), qint64(0));
        QCOMPARE(ceilMegabytes(0), qint64(0));
        QCOMPARE(ceilMegabytes(1), qint64(1));
        QCOMPARE(ceilMegabytes(1000000), qint64(1));
        QCOMPARE(ceilMegabytes(1000001), qint64(2));
        QCOMPARE(ceilMegabytesText(1000001), QStringLiteral("2"));
        QCOMPARE(formatMegabytes(1572864, 1, false), QStringLiteral("1.5 MB"));
        QCOMPARE(formatGigabytes(2LL * 1024 * 1024 * 1024, 0, false), QStringLiteral("2 GB"));
    }

    void tryNormalizePreferenceHandlesValidAndInvalidTags() {
        QCOMPARE(TranslationManager::tryNormalizePreference(QStringLiteral("system")),
                 std::optional<QString>(QStringLiteral("system")));
        QCOMPARE(TranslationManager::tryNormalizePreference(QStringLiteral("zh-Hans")),
                 std::optional<QString>(QStringLiteral("zh_CN")));
        QCOMPARE(TranslationManager::tryNormalizePreference(QStringLiteral("zh_hans")),
                 std::optional<QString>(QStringLiteral("zh_CN")));
        QCOMPARE(TranslationManager::tryNormalizePreference(QStringLiteral("en-US")),
                 std::optional<QString>(QStringLiteral("en_US")));
        QCOMPARE(TranslationManager::tryNormalizePreference(QStringLiteral("fr")),
                 std::nullopt);
        QCOMPARE(TranslationManager::tryNormalizePreference(QString()),
                 std::nullopt);
    }

    void win32ComScopeAndHresultFormatting() {
#ifdef Q_OS_WIN
        ComApartmentScope sta(ComApartmentModel::Sta);
        QVERIFY(sta.usable());
        QCOMPARE(hresultCode(0x80070005L, false), QStringLiteral("0x80070005"));
        QCOMPARE(hresultCode(0x80004005L, true), QStringLiteral("0x80004005"));
        QCOMPARE(hresultCode(0x8007000EL, true), QStringLiteral("0x8007000E"));
        QVERIFY(!hresultMessage(0x80070005L).isEmpty());
#endif
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(ByteSizeFormat, ByteSizeFormatTest)
#include "ByteSizeFormatTest.moc"
