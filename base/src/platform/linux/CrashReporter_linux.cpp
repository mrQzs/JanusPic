#include "BasePlatformHooks.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>

namespace janus::base::platform {
namespace {

constexpr size_t kMaxPathLen = 1024;
constexpr size_t kMaxVerLen = 64;
constexpr int kMaxFrames = 64;

char g_dumpDir[kMaxPathLen] = {};
char g_appVersion[kMaxVerLen] = {};
std::atomic<bool> g_installed{false};

void writeStr(int fd, const char* s) {
    if (fd < 0 || !s) return;
    size_t len = 0;
    while (s[len] != '\0') ++len;
    if (len > 0) {
        const ssize_t unused = ::write(fd, s, len);
        (void)unused;
    }
}

void writeUInt(int fd, unsigned long long v) {
    char buf[32];
    int idx = 0;
    if (v == 0) {
        buf[idx++] = '0';
    } else {
        char rev[32];
        int r = 0;
        while (v > 0 && r < 31) {
            rev[r++] = char('0' + (v % 10));
            v /= 10;
        }
        while (r > 0) buf[idx++] = rev[--r];
    }
    const ssize_t unused = ::write(fd, buf, size_t(idx));
    (void)unused;
}

bool buildCrashFilePath(char* out, size_t outSize, const char* prefix, unsigned long long seq) {
    if (!out || outSize == 0 || g_dumpDir[0] == '\0') return false;
    const int n = std::snprintf(out, outSize, "%s/%s-%llu-%llu.dmp",
                                g_dumpDir, prefix,
                                static_cast<unsigned long long>(::getpid()), seq);
    return n > 0 && size_t(n) < outSize;
}

void crashSignalHandler(int sig, siginfo_t* info, void* /*ucontext*/) {
    char filePath[kMaxPathLen] = {};
    // Async-signal-safe path formatting without snprintf/malloc:
    size_t pos = 0;
    while (pos < kMaxPathLen - 64 && g_dumpDir[pos] != '\0') {
        filePath[pos] = g_dumpDir[pos];
        ++pos;
    }
    if (pos > 0) {
        const char suffix[] = "/januspic-crash.dmp";
        for (size_t i = 0; i < sizeof(suffix) && pos + i < kMaxPathLen; ++i) {
            filePath[pos + i] = suffix[i];
        }
        const int fd = ::open(filePath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            writeStr(fd, "JanusPic Linux Crash Report\nVersion: ");
            writeStr(fd, g_appVersion);
            writeStr(fd, "\nSignal: ");
            writeUInt(fd, static_cast<unsigned long long>(sig));
            if (info) {
                writeStr(fd, " Code: ");
                writeUInt(fd, static_cast<unsigned long long>(info->si_code));
            }
            writeStr(fd, "\nBacktrace:\n");
            void* frames[kMaxFrames];
            const int frameCount = ::backtrace(frames, kMaxFrames);
            if (frameCount > 0) {
                ::backtrace_symbols_fd(frames, frameCount, fd);
            }
            ::close(fd);
        }
    }

    std::signal(sig, SIG_DFL);
    ::raise(sig);
}

class LinuxCrashReporter final : public janus::spi::ICrashReporter {
public:
    bool initialize(std::string_view dumpDir, std::string_view appVersion) override {
        while (dumpDir.size() > 1 && dumpDir.back() == '/') {
            dumpDir.remove_suffix(1);
        }
        if (dumpDir.empty() || dumpDir.size() >= kMaxPathLen - 64) {
            return false;
        }
        const QString qDir = QString::fromUtf8(dumpDir.data(), qsizetype(dumpDir.size()));
        if (!QDir().mkpath(qDir)) {
            return false;
        }
        const QFileInfo fi(qDir);
        if (!fi.exists() || !fi.isDir()) {
            return false;
        }
        const QByteArray nativeDir = QFile::encodeName(fi.absoluteFilePath());
        if (nativeDir.isEmpty() || size_t(nativeDir.size()) >= kMaxPathLen - 64) {
            return false;
        }
        if (::access(nativeDir.constData(), W_OK | X_OK) != 0) {
            return false;
        }
        char probePath[kMaxPathLen] = {};
        const int pn = std::snprintf(probePath, sizeof(probePath),
                                     "%s/.januspic-probe-XXXXXX",
                                     nativeDir.constData());
        if (pn <= 0 || size_t(pn) >= sizeof(probePath)) {
            return false;
        }
        const int pfd = ::mkstemp(probePath);
        if (pfd < 0) {
            return false;
        }
        ::close(pfd);
        ::unlink(probePath);

        std::memset(g_dumpDir, 0, sizeof(g_dumpDir));
        std::memcpy(g_dumpDir, nativeDir.constData(), size_t(nativeDir.size()));
        g_dumpDir[nativeDir.size()] = '\0';

        std::memset(g_appVersion, 0, sizeof(g_appVersion));
        const size_t verLen = appVersion.size() < kMaxVerLen - 1 ? appVersion.size() : kMaxVerLen - 1;
        if (verLen > 0) {
            std::memcpy(g_appVersion, appVersion.data(), verLen);
        }
        g_appVersion[verLen] = '\0';

        if (!g_installed.exchange(true)) {
            struct sigaction sa {};
            sa.sa_sigaction = &crashSignalHandler;
            sigemptyset(&sa.sa_mask);
            sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
            const int kSignals[] = {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL};
            for (int sig : kSignals) {
                ::sigaction(sig, &sa, nullptr);
            }
        }
        return true;
    }

    bool writeDiagnosticDump(std::string_view reason) override {
        if (!g_installed.load() || g_dumpDir[0] == '\0') {
            return false;
        }
        char filePath[kMaxPathLen] = {};
        const unsigned long long stamp = static_cast<unsigned long long>(
            QDateTime::currentMSecsSinceEpoch());
        if (!buildCrashFilePath(filePath, sizeof(filePath), "januspic-diag", stamp)) {
            return false;
        }
        const int fd = ::open(filePath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) return false;

        writeStr(fd, "JanusPic Linux Diagnostic Dump\nVersion: ");
        writeStr(fd, g_appVersion);
        writeStr(fd, "\nReason: ");
        if (!reason.empty()) {
            const ssize_t unused = ::write(fd, reason.data(), reason.size());
            (void)unused;
        }
        writeStr(fd, "\nBacktrace:\n");
        void* frames[kMaxFrames];
        const int frameCount = ::backtrace(frames, kMaxFrames);
        if (frameCount > 0) {
            ::backtrace_symbols_fd(frames, frameCount, fd);
        }
        ::close(fd);
        return true;
    }

    std::string backendName() const override {
        return "posix-backtrace";
    }
};

}  // namespace

std::shared_ptr<janus::spi::ICrashReporter> createDefaultCrashReporter() {
    return std::make_shared<LinuxCrashReporter>();
}

}  // namespace janus::base::platform
