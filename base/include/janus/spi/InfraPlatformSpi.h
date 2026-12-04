#pragma once

#include "SpiTypes.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace janus::spi {

enum class HotkeyModifier : uint32_t {
    None = 0,
    Alt = 1 << 0,
    Control = 1 << 1,
    Shift = 1 << 2,
    Meta = 1 << 3
};

class IGlobalHotkeyService {
public:
    using Callback = std::function<void(int hotkeyId)>;
    virtual ~IGlobalHotkeyService() = default;
    virtual bool registerHotkey(int id, uint32_t portableKeyCode, uint32_t modifiers) = 0;
    virtual void unregisterHotkey(int id) = 0;
    virtual void setCallback(Callback cb) = 0;
    virtual bool isSupportedOnCurrentSession() const noexcept = 0;
    virtual uint64_t nativeHandle() const noexcept { return 0; }
    virtual uint32_t effectiveModifiers(int id) const noexcept {
        (void)id;
        return 0;
    }
};

class IAutostartService {
public:
    enum class Status { Absent, EnabledHere, StaleOrForeign, Unsupported };
    virtual ~IAutostartService() = default;
    virtual Status      status(std::string_view appId, std::string_view executablePath) const = 0;
    virtual bool        setEnabled(std::string_view appId, std::string_view executablePath, bool on) = 0;
    virtual bool        clearStaleEntry(std::string_view appId) = 0;
    virtual std::string registeredCommand(std::string_view appId) const = 0;
};

class ICrashReporter {
public:
    virtual ~ICrashReporter() = default;
    virtual bool        initialize(std::string_view dumpDir, std::string_view appVersion) = 0;
    virtual bool        writeDiagnosticDump(std::string_view reason) = 0;
    virtual std::string backendName() const = 0;
};

struct ProcessPerfSample {
    uint64_t workingSetBytes = 0;
    uint64_t privateBytes = 0;
    uint64_t cpuUserNs = 0;
    uint64_t cpuKernelNs = 0;
    uint64_t ioReadBytes = 0;
    uint64_t ioWriteBytes = 0;
    bool     supported = false;
};

class IProcessPerfSampler {
public:
    virtual ~IProcessPerfSampler() = default;
    virtual ProcessPerfSample sampleCurrentProcess() const = 0;
};

struct SandboxLaunchSpec {
    std::string              executablePath;
    std::vector<std::string> arguments;
    uint64_t                 memoryLimitBytes = 4ULL * 1024 * 1024 * 1024;
    bool                     killOnParentExit = true;
    bool                     hideConsoleWindow = true;
};

class IProcessSandbox {
public:
    virtual ~IProcessSandbox() = default;
    virtual int64_t  spawnManagedWorker(const SandboxLaunchSpec& spec) = 0;
    virtual bool     terminateWorker(int64_t pid) = 0;
    virtual uint64_t peakMemoryBytes(int64_t pid) const = 0;
};

struct GpuAdapterDesc {
    int32_t     index = 0;
    std::string name;
    uint64_t    dedicatedMemoryBytes = 0;
    bool        isSoftware = false;
    std::string preferredEp; // "dml" / "coreml" / "openvino" / "nnrt" / "cpu"
};

class IGpuAdapterEnumerator {
public:
    virtual ~IGpuAdapterEnumerator() = default;
    virtual std::vector<GpuAdapterDesc> enumerate() const = 0;
};

class IAiExecutionProviderFactory {
public:
    virtual ~IAiExecutionProviderFactory() = default;
    virtual std::string              platformTriplet() const = 0;
    virtual std::string              onnxRuntimeLibraryName() const = 0;
    virtual std::vector<std::string> availableProviders() const = 0;
    virtual bool                     configureSessionOptions(void*            ortSessionOptions,
                                                             std::string_view providerId,
                                                             int32_t          deviceId,
                                                             std::string&     outError) const = 0;
};

class ISignatureVerifier {
public:
    virtual ~ISignatureVerifier() = default;
    virtual bool verifyDetachedPackage(std::string_view packagePath,
                                       std::string_view sigPath,
                                       std::string&     outSigner,
                                       std::string&     outError) const = 0;
};

} // namespace janus::spi
