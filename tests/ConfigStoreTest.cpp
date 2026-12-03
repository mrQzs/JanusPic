#include "janus/base/ConfigStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>
#include <QVariantMap>
#include <QtTest>

#include <atomic>
#include <latch>
#include <thread>
#include <vector>

class ConfigStoreTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void basicCrudAndPersistence();
    void concurrentReadWriteRemoveSync();
    void negativeAndBoundaryInputs();
    void concurrentGroupRemoveAndMultiInstanceContention();
    void typedDefaultsNullVariantAndSpecialCharsRoundTrip();
    void corruptIniFileRecoversGracefully();
    void unwritableIniPathDoesNotCrash();

private:
    QTemporaryDir m_tmpDir;
};

void ConfigStoreTest::initTestCase() {
    QVERIFY(m_tmpDir.isValid());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_tmpDir.path());
}

void ConfigStoreTest::basicCrudAndPersistence() {
    const QString app = QStringLiteral("ConfigStoreCrud");
    {
        janus::base::ConfigStore store(QStringLiteral("JanusPicTest"), app);
        QCOMPARE(store.get(QStringLiteral("ui/missingBool"), true).toBool(), true);
        QCOMPARE(store.get(QStringLiteral("ui/missingInt"), 42).toInt(), 42);

        store.set(QStringLiteral("ui/theme"), QStringLiteral("dark"));
        store.set(QStringLiteral("ui/count"), 7);
        QCOMPARE(store.get(QStringLiteral("ui/theme"), QStringLiteral("light")).toString(),
                 QStringLiteral("dark"));
        QCOMPARE(store.get(QStringLiteral("ui/count"), 0).toInt(), 7);

        store.set(QStringLiteral("ui/ephemeral"), QStringLiteral("gone"));
        QCOMPARE(store.get(QStringLiteral("ui/ephemeral"), QString()).toString(),
                 QStringLiteral("gone"));
        store.remove(QStringLiteral("ui/ephemeral"));
        QCOMPARE(store.get(QStringLiteral("ui/ephemeral"), QStringLiteral("fallback")).toString(),
                 QStringLiteral("fallback"));

        store.sync();
    }

    janus::base::ConfigStore reopened(QStringLiteral("JanusPicTest"), app);
    QCOMPARE(reopened.get(QStringLiteral("ui/theme"), QStringLiteral("light")).toString(),
             QStringLiteral("dark"));
    QCOMPARE(reopened.get(QStringLiteral("ui/count"), 0).toInt(), 7);
    QCOMPARE(reopened.get(QStringLiteral("ui/ephemeral"), QStringLiteral("fallback")).toString(),
             QStringLiteral("fallback"));
}

void ConfigStoreTest::concurrentReadWriteRemoveSync() {
    janus::base::ConfigStore store(QStringLiteral("JanusPicTest"),
                                   QStringLiteral("ConfigStoreStress"));
    constexpr int kThreads = 8;
    constexpr int kIters = 500;
    std::latch startLatch(kThreads);
    std::atomic<int> unexpectedDefaults{0};

    std::vector<std::thread> workers;
    workers.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([&store, &startLatch, &unexpectedDefaults, t] {
            startLatch.arrive_and_wait();
            const QString ownKey = QStringLiteral("worker/%1/value").arg(t);
            const QString sharedKey = QStringLiteral("shared/hotKey");
            const QString transientKey = QStringLiteral("shared/transient_%1").arg(t % 2);
            for (int i = 0; i < kIters; ++i) {
                store.set(ownKey, i);
                store.set(sharedKey, QStringLiteral("t%1_%2").arg(t).arg(i));
                if (i % 5 == 0) {
                    store.set(transientKey, i);
                    store.remove(transientKey);
                }
                const QVariant ownVal = store.get(ownKey, -1);
                if (!ownVal.isValid() || ownVal.toInt() != i) {
                    unexpectedDefaults.fetch_add(1, std::memory_order_relaxed);
                }
                (void)store.get(sharedKey, QStringLiteral("missing"));
                const QVariant removedVal = store.get(QStringLiteral("shared/neverSet"),
                                                      QStringLiteral("exactDefault"));
                if (removedVal.toString() != QLatin1String("exactDefault")) {
                    unexpectedDefaults.fetch_add(1, std::memory_order_relaxed);
                }
                if (i % 50 == 0) store.sync();
            }
            store.set(QStringLiteral("worker/%1/sentinel").arg(t), 1000 + t);
        });
    }
    for (auto& w : workers) w.join();

    QCOMPARE(unexpectedDefaults.load(), 0);
    store.sync();
    for (int t = 0; t < kThreads; ++t) {
        QCOMPARE(store.get(QStringLiteral("worker/%1/sentinel").arg(t), -1).toInt(), 1000 + t);
        QCOMPARE(store.get(QStringLiteral("worker/%1/value").arg(t), -1).toInt(), kIters - 1);
    }
}

void ConfigStoreTest::negativeAndBoundaryInputs() {
    janus::base::ConfigStore store(QStringLiteral("JanusPicTest"),
                                   QStringLiteral("ConfigStoreBoundary"));

    // Empty key must not crash and follows QSettings invalid-variant contract.
    QVERIFY(!store.get(QString(), QStringLiteral("emptyDefault")).isValid());
    store.set(QString(), QStringLiteral("v"));
    store.remove(QString());

    // Invalid QVariant stored and removed cleanly.
    store.set(QStringLiteral("boundary/invalid"), QVariant());
    store.remove(QStringLiteral("boundary/invalid"));
    QCOMPARE(store.get(QStringLiteral("boundary/invalid"), 99).toInt(), 99);

    // Nested slash keys & group removal.
    store.set(QStringLiteral("a/b/c"), QStringLiteral("nested"));
    QCOMPARE(store.get(QStringLiteral("a/b/c"), QString()).toString(),
             QStringLiteral("nested"));
    store.remove(QStringLiteral("a"));
    QCOMPARE(store.get(QStringLiteral("a/b/c"), QStringLiteral("afterRemove")).toString(),
             QStringLiteral("afterRemove"));

    // Concurrent reads on a removed key always receive the exact caller default.
    store.set(QStringLiteral("race/removed"), QStringLiteral("initial"));
    store.remove(QStringLiteral("race/removed"));
    std::latch latch(4);
    std::atomic<int> mismatch{0};
    std::vector<std::thread> readers;
    for (int t = 0; t < 4; ++t) {
        readers.emplace_back([&store, &latch, &mismatch, t] {
            latch.arrive_and_wait();
            const QString def = QStringLiteral("def_%1").arg(t);
            for (int i = 0; i < 200; ++i) {
                if (store.get(QStringLiteral("race/removed"), def).toString() != def)
                    mismatch.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (auto& r : readers) r.join();
    QCOMPARE(mismatch.load(), 0);
}

void ConfigStoreTest::concurrentGroupRemoveAndMultiInstanceContention() {
    const QString org = QStringLiteral("JanusPicTest");
    const QString app = QStringLiteral("ConfigStoreGroupRace");
    janus::base::ConfigStore shared(org, app);

    constexpr int kSharedThreads = 4;
    constexpr int kLocalInstanceThreads = 4;
    constexpr int kTotal = kSharedThreads + kLocalInstanceThreads;
    constexpr int kIters = 150;
    std::latch startLatch(kTotal);
    std::atomic<int> badTypes{0};

    std::vector<std::thread> workers;
    workers.reserve(kTotal);
    for (int t = 0; t < kSharedThreads; ++t) {
        workers.emplace_back([&shared, &startLatch, &badTypes, t] {
            startLatch.arrive_and_wait();
            for (int i = 0; i < kIters; ++i) {
                if (t == 0 && i % 4 == 0) {
                    shared.remove(QStringLiteral("group"));
                } else {
                    shared.set(QStringLiteral("group/child_%1").arg(t), i);
                    shared.set(QStringLiteral("group/nested/sub_%1").arg(t), QStringLiteral("v%1").arg(i));
                }
                const QVariant v = shared.get(QStringLiteral("group/child_%1").arg(t), -999);
                bool ok = false;
                const int iv = v.toInt(&ok);
                if (!ok || (iv != -999 && (iv < 0 || iv >= kIters))) {
                    badTypes.fetch_add(1, std::memory_order_relaxed);
                }
                if (i % 25 == 0) shared.sync();
            }
        });
    }
    for (int t = 0; t < kLocalInstanceThreads; ++t) {
        workers.emplace_back([&org, &app, &startLatch, t] {
            startLatch.arrive_and_wait();
            for (int i = 0; i < 60; ++i) {
                janus::base::ConfigStore local(org, app);
                local.set(QStringLiteral("multi/%1/step").arg(t), i);
                (void)local.get(QStringLiteral("group/child_1"), QStringLiteral("fallback"));
                if (i % 15 == 0) local.remove(QStringLiteral("multi/%1").arg(t));
                local.sync();
            }
        });
    }
    for (auto& w : workers) w.join();

    QCOMPARE(badTypes.load(), 0);
    shared.set(QStringLiteral("group/finalSentinel"), 777);
    shared.sync();

    janus::base::ConfigStore reopened(org, app);
    QCOMPARE(reopened.get(QStringLiteral("group/finalSentinel"), -1).toInt(), 777);
}

void ConfigStoreTest::typedDefaultsNullVariantAndSpecialCharsRoundTrip() {
    const QString org = QStringLiteral("JanusPicTest");
    const QString app = QStringLiteral("ConfigStoreTypedRoundTrip");
    {
        janus::base::ConfigStore store(org, app);

        // Missing bool with true default vs explicitly stored false (AGENT_LEARNINGS #15)
        QCOMPARE(store.get(QStringLiteral("bools/neverWritten"), true).toBool(), true);
        store.set(QStringLiteral("bools/explicitFalse"), false);
        QCOMPARE(store.get(QStringLiteral("bools/explicitFalse"), true).toBool(), false);

        // set(key, QVariant()) without remove()
        store.set(QStringLiteral("edge/nullVar"), QStringLiteral("before"));
        store.set(QStringLiteral("edge/nullVar"), QVariant());
        QVERIFY(!store.get(QStringLiteral("edge/nullVar"), QStringLiteral("fallback")).isValid());

        // Typed values + CJK + INI special characters
        const QStringList listVal{QStringLiteral("alpha"), QStringLiteral("中文项"), QStringLiteral("a=b;c")};
        const QByteArray binVal("\x00\x01\x02\r\n\x7F\xFF", 7);
        const QVariantMap mapVal{{QStringLiteral("k1"), 42}, {QStringLiteral("k2"), QStringLiteral("值")}};
        const QString specialStr = QStringLiteral("中文值=1;2\n#3\"[sec]\\end");

        store.set(QStringLiteral("types/list"), listVal);
        store.set(QStringLiteral("types/bytes"), binVal);
        store.set(QStringLiteral("types/map"), mapVal);
        store.set(QStringLiteral("中文组/特殊键"), specialStr);
        store.sync();
    }

    janus::base::ConfigStore reopened(org, app);
    QCOMPARE(reopened.get(QStringLiteral("bools/explicitFalse"), true).toBool(), false);
    QVERIFY(!reopened.get(QStringLiteral("edge/nullVar"), QStringLiteral("fallback")).isValid());
    QCOMPARE(reopened.get(QStringLiteral("types/list"), QStringList{}).toStringList(),
             (QStringList{QStringLiteral("alpha"), QStringLiteral("中文项"), QStringLiteral("a=b;c")}));
    QCOMPARE(reopened.get(QStringLiteral("types/bytes"), QByteArray{}).toByteArray(),
             QByteArray("\x00\x01\x02\r\n\x7F\xFF", 7));
    const QVariantMap roundMap = reopened.get(QStringLiteral("types/map"), QVariantMap{}).toMap();
    QCOMPARE(roundMap.value(QStringLiteral("k1")).toInt(), 42);
    QCOMPARE(roundMap.value(QStringLiteral("k2")).toString(), QStringLiteral("值"));
    QCOMPARE(reopened.get(QStringLiteral("中文组/特殊键"), QString()).toString(),
             QStringLiteral("中文值=1;2\n#3\"[sec]\\end"));
}

void ConfigStoreTest::corruptIniFileRecoversGracefully() {
    const QString org = QStringLiteral("JanusPicTest");
    const QString app = QStringLiteral("ConfigStoreCorrupt");
    QString iniPath;
    {
        QSettings probe(QSettings::IniFormat, QSettings::UserScope, org, app);
        iniPath = probe.fileName();
    }
    QVERIFY(QDir().mkpath(QFileInfo(iniPath).absolutePath()));
    {
        QFile f(iniPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("[unclosed_section\n=missing_key\nbad_line_without_equals\n"
                "\xFF\xFE\x80\x81[broken]\nk=\\x\nunterminated=\"abc\n");
        f.close();
    }

    janus::base::ConfigStore store(org, app);
    QCOMPARE(store.get(QStringLiteral("missing/afterCorrupt"), QStringLiteral("safeDefault")).toString(),
             QStringLiteral("safeDefault"));
    store.set(QStringLiteral("recovered/flag"), true);
    store.set(QStringLiteral("recovered/value"), 123);
    store.remove(QStringLiteral("nonexistent/key"));
    store.sync();

    janus::base::ConfigStore reopened(org, app);
    QCOMPARE(reopened.get(QStringLiteral("recovered/flag"), false).toBool(), true);
    QCOMPARE(reopened.get(QStringLiteral("recovered/value"), -1).toInt(), 123);
}

void ConfigStoreTest::unwritableIniPathDoesNotCrash() {
    const QString org = QStringLiteral("JanusPicTest");
    const QString app = QStringLiteral("ConfigStoreUnwritable");
    QString iniPath;
    {
        QSettings probe(QSettings::IniFormat, QSettings::UserScope, org, app);
        iniPath = probe.fileName();
    }
    // Block the INI file path with a directory so QSettings::sync() fails to write
    QVERIFY(QDir().mkpath(iniPath));
    QVERIFY(QFileInfo(iniPath).isDir());

    janus::base::ConfigStore store(org, app);
    QCOMPARE(store.get(QStringLiteral("unwritable/missing"), QStringLiteral("def")).toString(),
             QStringLiteral("def"));
    store.set(QStringLiteral("unwritable/k"), QStringLiteral("v"));
    store.sync();
    store.remove(QStringLiteral("unwritable/k"));
    store.sync();
    QCOMPARE(store.get(QStringLiteral("unwritable/k"), QStringLiteral("defAfterRemove")).toString(),
             QStringLiteral("defAfterRemove"));
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(ConfigStore, ConfigStoreTest)
#include "ConfigStoreTest.moc"
