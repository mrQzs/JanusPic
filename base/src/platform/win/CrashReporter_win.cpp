#include "BasePlatformHooks.h"

#include <QString>

#include <memory>
#include <mutex>

#ifndef JANUS_HAS_BREAKPAD
#define JANUS_HAS_BREAKPAD 0
#endif

#if JANUS_HAS_BREAKPAD
#include <client/windows/handler/exception_handler.h>
#endif

namespace janus::base::platform {
namespace {

#if JANUS_HAS_BREAKPAD
bool onUnhandledMinidumpWritten(const wchar_t* /*dumpPath*/,
                                const wchar_t* /*minidumpId*/,
                                void* /*context*/,
                                EXCEPTION_POINTERS* /*exinfo*/,
                                MDRawAssertionInfo* /*assertion*/,
                                bool /*succeeded*/) {
    return false;
}

bool onDiagnosticMinidumpWritten(const wchar_t* /*dumpPath*/,
                                 const wchar_t* /*minidumpId*/,
                                 void* /*context*/,
                                 EXCEPTION_POINTERS* /*exinfo*/,
                                 MDRawAssertionInfo* /*assertion*/,
                                 bool succeeded) {
    return succeeded;
}
#endif

class Win32CrashReporter final : public janus::spi::ICrashReporter {
public:
    bool initialize(std::string_view dumpDir, std::string_view /*appVersion*/) override {
#if JANUS_HAS_BREAKPAD
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_handler) return true;
        const QString dir = QString::fromUtf8(dumpDir.data(), qsizetype(dumpDir.size()));
        if (dir.isEmpty()) return false;
        m_dumpDir = dir.toStdWString();
        m_handler = std::make_unique<google_breakpad::ExceptionHandler>(
            m_dumpDir,
            nullptr,
            onUnhandledMinidumpWritten,
            nullptr,
            google_breakpad::ExceptionHandler::HANDLER_ALL);
        return true;
#else
        (void)dumpDir;
        return false;
#endif
    }

    bool writeDiagnosticDump(std::string_view /*reason*/) override {
#if JANUS_HAS_BREAKPAD
        std::wstring dir;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (!m_handler || m_dumpDir.empty()) return false;
            dir = m_dumpDir;
        }
        return google_breakpad::ExceptionHandler::WriteMinidump(
            dir, onDiagnosticMinidumpWritten, nullptr);
#else
        return false;
#endif
    }

    std::string backendName() const override {
#if JANUS_HAS_BREAKPAD
        return "breakpad";
#else
        return "unavailable";
#endif
    }

private:
#if JANUS_HAS_BREAKPAD
    std::mutex m_mutex;
    std::wstring m_dumpDir;
    std::unique_ptr<google_breakpad::ExceptionHandler> m_handler;
#endif
};

}  // namespace

std::shared_ptr<janus::spi::ICrashReporter> createDefaultCrashReporter() {
    return std::make_shared<Win32CrashReporter>();
}

}  // namespace janus::base::platform
