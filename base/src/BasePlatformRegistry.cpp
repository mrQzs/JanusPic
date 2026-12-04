#include "janus/base/BasePlatformRegistry.h"

#include "BasePlatformHooks.h"

#include <mutex>

namespace janus::base {
namespace {

struct RegistryState {
    std::mutex mutex;
    std::shared_ptr<janus::spi::IPathCasePolicy> pathCasePolicy;
    std::shared_ptr<janus::spi::IAutostartService> autostartService;
    BasePlatformRegistry::GlobalHotkeyServiceFactory hotkeyFactory;
    std::shared_ptr<janus::spi::ICrashReporter> crashReporter;
    std::shared_ptr<janus::spi::IProcessPerfSampler> perfSampler;
};

RegistryState& state() {
    static RegistryState s;
    return s;
}

}  // namespace

void BasePlatformRegistry::initializeDefaults() {
    (void)pathCasePolicy();
    (void)autostartService();
    (void)crashReporter();
    (void)processPerfSampler();
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.hotkeyFactory) {
        st.hotkeyFactory = &platform::createDefaultGlobalHotkeyService;
    }
}

void BasePlatformRegistry::setPathCasePolicy(std::shared_ptr<janus::spi::IPathCasePolicy> policy) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.pathCasePolicy = std::move(policy);
}

std::shared_ptr<janus::spi::IPathCasePolicy> BasePlatformRegistry::pathCasePolicy() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.pathCasePolicy) {
        st.pathCasePolicy = platform::createDefaultPathCasePolicy();
    }
    return st.pathCasePolicy;
}

void BasePlatformRegistry::setAutostartService(std::shared_ptr<janus::spi::IAutostartService> service) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.autostartService = std::move(service);
}

std::shared_ptr<janus::spi::IAutostartService> BasePlatformRegistry::autostartService() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.autostartService) {
        st.autostartService = platform::createDefaultAutostartService();
    }
    return st.autostartService;
}

void BasePlatformRegistry::setGlobalHotkeyServiceFactory(GlobalHotkeyServiceFactory factory) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.hotkeyFactory = std::move(factory);
}

std::unique_ptr<janus::spi::IGlobalHotkeyService> BasePlatformRegistry::createGlobalHotkeyService() {
    GlobalHotkeyServiceFactory factory;
    {
        auto& st = state();
        std::lock_guard<std::mutex> lock(st.mutex);
        if (!st.hotkeyFactory) {
            st.hotkeyFactory = &platform::createDefaultGlobalHotkeyService;
        }
        factory = st.hotkeyFactory;
    }
    return factory ? factory() : nullptr;
}

void BasePlatformRegistry::setCrashReporter(std::shared_ptr<janus::spi::ICrashReporter> reporter) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.crashReporter = std::move(reporter);
}

std::shared_ptr<janus::spi::ICrashReporter> BasePlatformRegistry::crashReporter() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.crashReporter) {
        st.crashReporter = platform::createDefaultCrashReporter();
    }
    return st.crashReporter;
}

void BasePlatformRegistry::setProcessPerfSampler(std::shared_ptr<janus::spi::IProcessPerfSampler> sampler) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.perfSampler = std::move(sampler);
}

std::shared_ptr<janus::spi::IProcessPerfSampler> BasePlatformRegistry::processPerfSampler() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.perfSampler) {
        st.perfSampler = platform::createDefaultProcessPerfSampler();
    }
    return st.perfSampler;
}

}  // namespace janus::base
