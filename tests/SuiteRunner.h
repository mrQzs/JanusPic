#pragma once

#include <QCoreApplication>
#ifdef QT_GUI_LIB
#include <QGuiApplication>
#endif
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QtTest/QtTest>

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef JANUS_SUITE_BUILD
#define JANUS_TEST_MAIN(Key, TestObject)                                       \
    int run_##Key(int argc, char** argv) {                                     \
        QT_PREPEND_NAMESPACE(QTest::Internal::callInitMain)<TestObject>();     \
        QTEST_MAIN_SETUP()                                                     \
        TestObject tc;                                                         \
        QTEST_SET_MAIN_SOURCE_PATH                                             \
        return QTest::qExec(&tc, argc, argv);                                  \
    }
#define JANUS_TEST_GUI_MAIN(Key, TestObject)                                   \
    int run_##Key(int argc, char** argv) {                                     \
        QT_PREPEND_NAMESPACE(QTest::Internal::callInitMain)<TestObject>();     \
        QTEST_QAPP_SETUP(QGuiApplication)                                      \
        TestObject tc;                                                         \
        QTEST_SET_MAIN_SOURCE_PATH                                             \
        return QTest::qExec(&tc, argc, argv);                                  \
    }
#define JANUS_TEST_GUILESS_MAIN(Key, TestObject)                               \
    int run_##Key(int argc, char** argv) {                                     \
        QT_PREPEND_NAMESPACE(QTest::Internal::callInitMain)<TestObject>();     \
        QTEST_QAPP_SETUP(QCoreApplication)                                     \
        TestObject tc;                                                         \
        QTEST_SET_MAIN_SOURCE_PATH                                             \
        return QTest::qExec(&tc, argc, argv);                                  \
    }
#define JANUS_TEST_APPLESS_MAIN(Key, TestObject)                               \
    int run_##Key(int argc, char** argv) {                                     \
        QT_PREPEND_NAMESPACE(QTest::Internal::callInitMain)<TestObject>();     \
        TestObject tc;                                                         \
        QTEST_SET_MAIN_SOURCE_PATH                                             \
        return QTest::qExec(&tc, argc, argv);                                  \
    }
#define JANUS_SUITE_MAIN_FUNC(Key) int run_##Key(int argc, char** argv)
#else
#define JANUS_TEST_MAIN(Key, TestObject) QTEST_MAIN(TestObject)
#define JANUS_TEST_GUI_MAIN(Key, TestObject) QTEST_MAIN(TestObject)
#define JANUS_TEST_GUILESS_MAIN(Key, TestObject) QTEST_GUILESS_MAIN(TestObject)
#define JANUS_TEST_APPLESS_MAIN(Key, TestObject) QTEST_APPLESS_MAIN(TestObject)
#define JANUS_SUITE_MAIN_FUNC(Key) int main(int argc, char** argv)
#endif

namespace janus::test {

struct SuiteEntry {
    const char* key = nullptr;
    int (*fn)(int, char**) = nullptr;
};

#define JANUS_SUITE_ENTRY(Key) ::janus::test::SuiteEntry{ #Key, &run_##Key }

inline int runSuiteMain(int argc,
                        char** argv,
                        const SuiteEntry* entries,
                        std::size_t count) {
    if (argc >= 2 && std::strcmp(argv[1], "--list") == 0) {
        for (std::size_t i = 0; i < count; ++i) {
            std::printf("%s\n", entries[i].key);
        }
        return 0;
    }

    int suiteArgIndex = -1;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--suite") == 0) {
            suiteArgIndex = i;
            break;
        }
    }

    if (suiteArgIndex >= 0) {
        if (suiteArgIndex + 1 >= argc) {
            std::fprintf(stderr, "Missing suite key after --suite\n");
            return 2;
        }
        const char* requestedKey = argv[suiteArgIndex + 1];
        for (std::size_t i = 0; i < count; ++i) {
            if (std::strcmp(entries[i].key, requestedKey) == 0) {
                std::vector<char*> subArgv;
                subArgv.reserve(static_cast<std::size_t>(argc));
                if (argc > 0) subArgv.push_back(argv[0]);
                for (int j = 1; j < argc; ++j) {
                    if (j == suiteArgIndex || j == suiteArgIndex + 1) continue;
                    subArgv.push_back(argv[j]);
                }
                const int subArgc = static_cast<int>(subArgv.size());
                subArgv.push_back(nullptr);
                return entries[i].fn(subArgc, subArgv.data());
            }
        }
        std::fprintf(stderr, "Unknown suite '%s'. Available suites:\n", requestedKey);
        for (std::size_t i = 0; i < count; ++i) {
            std::fprintf(stderr, "  %s\n", entries[i].key);
        }
        return 2;
    }

    QString executablePath;
    {
        int appArgc = argc > 0 ? 1 : 0;
        char* appArgv[] = {argc > 0 ? argv[0] : nullptr, nullptr};
        QCoreApplication app(appArgc, appArgv);
        executablePath = QCoreApplication::applicationFilePath();
    }
    if (executablePath.isEmpty() && argc > 0 && argv[0]) {
        executablePath = QString::fromLocal8Bit(argv[0]);
    }

    QStringList forwardedArgs;
    for (int i = 1; i < argc; ++i) {
        forwardedArgs.append(QString::fromLocal8Bit(argv[i]));
    }

    int failedCount = 0;
    for (std::size_t i = 0; i < count; ++i) {
        QProcess proc;
        proc.setProcessChannelMode(QProcess::ForwardedChannels);
        QStringList childArgs{
            QStringLiteral("--suite"),
            QString::fromLatin1(entries[i].key),
        };
        childArgs.append(forwardedArgs);
        proc.start(executablePath, childArgs);
        if (!proc.waitForStarted(-1) || !proc.waitForFinished(-1)) {
            std::fprintf(stderr, "Suite '%s' failed to execute\n", entries[i].key);
            ++failedCount;
            continue;
        }
        if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
            std::fprintf(stderr,
                         "Suite '%s' exited with code %d\n",
                         entries[i].key,
                         proc.exitCode());
            ++failedCount;
        }
    }
    return failedCount == 0 ? 0 : 1;
}

template <std::size_t N>
inline int runSuiteMain(int argc, char** argv, const SuiteEntry (&entries)[N]) {
    return runSuiteMain(argc, argv, entries, N);
}

}  // namespace janus::test
