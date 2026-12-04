#pragma once

#include <QStringList>

namespace janus::app {

class AppPlatformBootstrap final {
public:
    class Scope final {
    public:
        Scope() = default;
        explicit Scope(void (*cleanup)()) noexcept : m_cleanup(cleanup) {}
        ~Scope() { afterApplicationInit(); }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
        Scope(Scope&& other) noexcept : m_cleanup(other.m_cleanup) { other.m_cleanup = nullptr; }
        Scope& operator=(Scope&&) = delete;

        void afterApplicationInit() {
            if (auto fn = m_cleanup) {
                m_cleanup = nullptr;
                fn();
            }
        }

    private:
        void (*m_cleanup)() = nullptr;
    };

    static Scope beforeApplicationInit(int& argc, char** argv);
    static bool  hasCommandLineOutput(bool error);
};

class PlatformPaths final {
public:
    static QStringList pluginSearchDirectories();
};

}  // namespace janus::app
