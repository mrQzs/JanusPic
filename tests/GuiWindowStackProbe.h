#pragma once

// Test-only receiving-thread evidence. No hooks, event pumping, symbol lookup,
// thread suspension, module pinning, file I/O or window-handle creation.
#ifndef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
#error GuiWindowStackProbe requires the dedicated diagnostic target
#endif

#include "janus/base/PerfTrace.h"
#include <QApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QThread>
#include <array>
#include <chrono>
#include <cwchar>
#include <memory>
#include <new>
#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#include <psapi.h>
#endif

class GuiWindowStackProbe final {
public:
    static constexpr auto Environment = "JANUS_PERF_GUI_WINDOW_STACK_DIAGNOSTICS";
    static constexpr size_t StateBudget = 64, CloseBudget = 32, MaximumFrames = 48;
    static constexpr size_t MaximumModules = 64, MaximumModulePath = 512, MaximumQueriesPerCapture = 8;
    enum class Bucket : quint8 { State, Close };
    enum class Trigger : quint8 { Fixture = 1, NativeMessage = 2, QtNotification = 3 };
    enum class Mapping : quint8 { Unknown, CaptureTimeImageQuery };
    struct Observation {
        Bucket bucket = Bucket::State;
        Trigger trigger = Trigger::Fixture;
        janus::base::PerfContext context;
        quint64 rootSerial = 0, snapshotSerial = 0, notifySerial = 0;
        qint64 rootRole = 0, hwndGeneration = -1, notifyDepth = 0;
        quintptr rootWidget = 0, receiver = 0, hwnd = 0, wParam = 0, lParam = 0;
        quint32 eventType = 0, nativeChannel = 0; // 0 unknown, 1 generic, 2 dispatcher
    };
    struct Frame {
        quintptr pc = 0, rva = 0;
        quint16 module = 0; // One-based dictionary ID; 0 is explicitly unknown.
        Mapping mapping = Mapping::Unknown;
    };
    struct Record {
        Observation observation;
        quint64 serial = 0, closeSerial = 0;
        quintptr closeRoot = 0;
        qint64 startedNs = 0, stackEndedNs = 0, endedNs = 0;
        quint32 processId = 0, threadId = 0, inSendMessageFlags = 0;
        quint16 frameCount = 0, imageQueries = 0, unknownFrames = 0;
        bool frameLimitReached = false;
        std::array<Frame, MaximumFrames> frames{};
    };

    explicit GuiWindowStackProbe(QApplication* application) : m_application(application) {}
    GuiWindowStackProbe(const GuiWindowStackProbe&) = delete;
    GuiWindowStackProbe& operator=(const GuiWindowStackProbe&) = delete;
    static constexpr bool supported() noexcept {
#ifdef Q_OS_WIN
        return true;
#else
        return false;
#endif
    }
    bool active() const noexcept { return m_active && m_session && m_session == janus::base::perfSessionId(); }
    bool enable() noexcept {
        if (!guiThread()) return false;
        if (!supported() || !janus::base::perfEnabled() || qgetenv(Environment) != "1") { disable(); return false; }
        if (active()) return true;
        ++m_epoch;
        m_active = false;
        const auto session = janus::base::perfSessionId();
        if (session != m_session) {
            m_storage.reset(new (std::nothrow) Storage);
            m_session = session; m_state = {}; m_close = {};
            m_count = 0; m_moduleCount = 0; m_zeroFrames = 0; m_unknownFrames = 0;
            m_reentrant = 0; m_moduleCapacityExceeded = 0; m_captureFailed = 0;
            m_closeSerial = 0; m_nextCloseSerial = 0; m_closeRoot = 0; m_announced = false;
        }
        if (!m_storage) { ++m_captureFailed; return false; }
        m_active = true;
        if (!m_announced) {
            m_announced = true;
            janus::base::perfInstant("ui.window_stack.enabled", {}, 1);
        }
        return true;
    }
    void disable() noexcept { if (guiThread()) { ++m_epoch; m_active = false; m_closeRoot = 0; m_closeSerial = 0; } }

    class ScopedClose final {
    public:
        ScopedClose(GuiWindowStackProbe& probe, quintptr root) noexcept {
            if (!probe.guiThread() || !probe.active() || !root) return;
            m_probe = &probe; m_session = probe.m_session; m_epoch = probe.m_epoch;
            m_previousRoot = probe.m_closeRoot; m_previousSerial = probe.m_closeSerial;
            probe.m_closeRoot = root; probe.m_closeSerial = ++probe.m_nextCloseSerial;
        }
        ~ScopedClose() {
            if (m_probe && m_probe->guiThread() && m_probe->m_session == m_session && m_probe->m_epoch == m_epoch) {
                m_probe->m_closeRoot = m_previousRoot; m_probe->m_closeSerial = m_previousSerial;
            }
        }
        ScopedClose(const ScopedClose&) = delete;
        ScopedClose& operator=(const ScopedClose&) = delete;
        ScopedClose(ScopedClose&& other) noexcept
            : m_probe(other.m_probe), m_session(other.m_session), m_epoch(other.m_epoch),
              m_previousSerial(other.m_previousSerial), m_previousRoot(other.m_previousRoot) {
            other.m_probe = nullptr;
        }
        ScopedClose& operator=(ScopedClose&&) = delete;
    private:
        GuiWindowStackProbe* m_probe = nullptr;
        quint64 m_session = 0, m_epoch = 0, m_previousSerial = 0;
        quintptr m_previousRoot = 0;
    };
    ScopedClose scopedClose(quintptr root) noexcept { return ScopedClose(*this, root); }
    bool observesClose(quintptr root) const noexcept { return active() && m_closeSerial && root == m_closeRoot; }
    bool closeObservationActive() const noexcept { return active() && m_closeSerial; }

    // Caller supplies an already selected, explicit observation. Production
    // adapters must require the root-state switch as well as this switch.
    bool capture(Observation observation) noexcept {
        if (!guiThread() || !active() || !m_storage) return false;
#ifdef Q_OS_WIN
        struct RestoreLastError { DWORD value = GetLastError(); ~RestoreLastError() { SetLastError(value); } } restoreLastError;
#endif
        if (m_capturing) { ++m_reentrant; return false; }
        auto& budget = observation.bucket == Bucket::Close ? m_close : m_state;
        const size_t limit = observation.bucket == Bucket::Close ? CloseBudget : StateBudget;
        ++budget.eligible;
        if (budget.accepted >= limit) {
            if (!budget.truncated) {
                budget.truncated = true;
                janus::base::perfInstant(observation.bucket == Bucket::Close
                    ? "ui.window_stack.close_truncated" : "ui.window_stack.state_truncated", {}, qint64(limit));
            }
            return false;
        }
        ++budget.accepted;
        m_capturing = true;
        auto& record = m_storage->records[m_count++];
        record = {}; record.observation = observation; record.serial = m_count;
        record.closeSerial = observation.bucket == Bucket::Close ? m_closeSerial : 0;
        record.closeRoot = observation.bucket == Bucket::Close ? m_closeRoot : 0;
        if (!record.observation.context.operationId) record.observation.context = janus::base::perfNewContext();
        record.startedNs = nowNs();
#ifdef Q_OS_WIN
        record.processId = GetCurrentProcessId(); record.threadId = GetCurrentThreadId();
        record.inSendMessageFlags = InSendMessageEx(nullptr);
        std::array<void*, MaximumFrames> addresses{};
        record.frameCount = CaptureStackBackTrace(0, ULONG(MaximumFrames), addresses.data(), nullptr);
        record.stackEndedNs = nowNs();
        record.frameLimitReached = record.frameCount == MaximumFrames;
        struct Query { quintptr base = 0; quint16 module = 0; };
        std::array<Query, MaximumQueriesPerCapture> queries{};
        size_t queryCount = 0;
        for (size_t i = 0; i < record.frameCount; ++i) {
            auto& frame = record.frames[i]; frame.pc = quintptr(addresses[i]);
            MEMORY_BASIC_INFORMATION memory{};
            if (VirtualQuery(addresses[i], &memory, sizeof(memory)) == sizeof(memory)
                    && memory.State == MEM_COMMIT && memory.Type == MEM_IMAGE && memory.AllocationBase) {
                const auto base = quintptr(memory.AllocationBase);
                quint16 module = 0; bool queried = false;
                for (size_t q = 0; q < queryCount; ++q) if (queries[q].base == base) {
                    module = queries[q].module; queried = true; break;
                }
                if (!queried && queryCount < MaximumQueriesPerCapture) {
                    module = queryModule(base);
                    queries[queryCount++] = {base, module};
                }
                if (module) {
                    const auto& image = m_storage->modules[module - 1];
                    if (frame.pc >= image.base && frame.pc - image.base < image.imageSize) {
                        frame.module = module; frame.rva = frame.pc - image.base;
                        frame.mapping = Mapping::CaptureTimeImageQuery;
                    }
                }
            }
            if (!frame.module) ++record.unknownFrames;
        }
        record.imageQueries = quint16(queryCount);
#else
        record.stackEndedNs = nowNs();
#endif
        record.endedNs = nowNs();
        if (!record.frameCount) ++m_zeroFrames;
        m_unknownFrames += record.unknownFrames;
        janus::base::perfCounterForSession("ui.window_stack.sample_serial", qint64(record.serial),
            record.observation.context, m_session);
        janus::base::perfInstant("ui.window_stack.capture", record.observation.context, qint64(record.serial));
        m_capturing = false;
        return true; // Accepted record, even if its stack is empty/unknown.
    }
    const Record* record(size_t index) const noexcept {
        return guiThread() && m_storage && index < m_count ? &m_storage->records[index] : nullptr;
    }
    size_t recordCount() const noexcept { return guiThread() ? m_count : 0; }

    // Export once outside measured work while the session is still active.
    // It does not capture another stack or query any module/window state.
    QJsonObject diagnostics() const noexcept {
        if (!guiThread()) return {};
        try {
            QJsonArray records, modules;
            if (m_storage) {
                for (size_t i = 0; i < m_count; ++i) {
                    const auto& r = m_storage->records[i]; const auto& o = r.observation;
                    QJsonArray frames;
                    for (size_t f = 0; f < r.frameCount; ++f) frames.append(QJsonObject{
                        {"pc", hex(r.frames[f].pc)}, {"moduleId", int(r.frames[f].module)},
                        {"rva", r.frames[f].module ? QJsonValue(hex(r.frames[f].rva)) : QJsonValue(QJsonValue::Null)},
                        {"mapping", r.frames[f].module ? "capture-time-sequential-image-query" : "unknown"}});
                    records.append(QJsonObject{{"serial", qint64(r.serial)},
                        {"bucket", o.bucket == Bucket::Close ? "close" : "state"}, {"trigger", int(o.trigger)},
                        {"operationId", QString::number(o.context.operationId)}, {"parentId", QString::number(o.context.parentId)},
                        {"rootSerial", QString::number(o.rootSerial)}, {"rootRole", o.rootRole},
                        {"snapshotSerial", QString::number(o.snapshotSerial)}, {"hwndGeneration", o.hwndGeneration},
                        {"notifySerial", QString::number(o.notifySerial)}, {"notifyDepth", o.notifyDepth},
                        {"rootWidget", hex(o.rootWidget)}, {"receiver", hex(o.receiver)}, {"hwnd", hex(o.hwnd)},
                        {"eventType", qint64(o.eventType)}, {"nativeChannel", int(o.nativeChannel)},
                        {"wParam", hex(o.wParam)}, {"lParam", hex(o.lParam)},
                        {"closeSerial", QString::number(r.closeSerial)}, {"closeRoot", hex(r.closeRoot)}, {"processId", qint64(r.processId)},
                        {"threadId", qint64(r.threadId)}, {"inSendMessageFlags", qint64(r.inSendMessageFlags)},
                        {"startedSteadyNs", QString::number(r.startedNs)}, {"stackEndedSteadyNs", QString::number(r.stackEndedNs)},
                        {"endedSteadyNs", QString::number(r.endedNs)}, {"stackCaptureNs", QString::number(r.stackEndedNs - r.startedNs)},
                        {"captureAndMappingNs", QString::number(r.endedNs - r.startedNs)},
                        {"frameCount", r.frameCount}, {"frameLimitReached", r.frameLimitReached},
                        {"imageQueries", r.imageQueries}, {"unknownFrames", r.unknownFrames}, {"frames", frames}});
                }
                for (size_t i = 0; i < m_moduleCount; ++i) {
                    const auto& module = m_storage->modules[i];
                    modules.append(QJsonObject{{"id", int(i + 1)}, {"base", hex(module.base)},
                        {"imageSize", QString::number(module.imageSize)}, {"path", QString::fromWCharArray(module.path.data())},
                        {"peTimestamp", qint64(module.peTimestamp)}, {"firstQuerySteadyNs", QString::number(module.firstQueryNs)},
                        {"lastQuerySteadyNs", QString::number(module.lastQueryNs)},
                        {"identity", "loaded-path-base-size-pe-timestamp; not a binary hash or lifetime guarantee"}});
                }
            }
            return {{"schema", 1}, {"observerPresent", true}, {"supported", supported()}, {"active", active()},
                {"environmentSwitch", Environment}, {"exactSwitchEnabled", qgetenv(Environment) == "1"},
                {"session", QString::number(m_session)}, {"storageAllocated", bool(m_storage)},
                {"storageBytes", qint64(m_storage ? sizeof(Storage) : 0)},
                {"stateBudget", int(StateBudget)}, {"closeBudget", int(CloseBudget)}, {"maximumFrames", int(MaximumFrames)},
                {"moduleBudget", int(MaximumModules)}, {"maximumImageQueriesPerCapture", int(MaximumQueriesPerCapture)},
                {"stateEligible", qint64(m_state.eligible)}, {"stateAccepted", qint64(m_state.accepted)},
                {"closeEligible", qint64(m_close.eligible)}, {"closeAccepted", qint64(m_close.accepted)},
                {"stateTruncated", m_state.truncated}, {"closeTruncated", m_close.truncated},
                {"skippedReentrant", qint64(m_reentrant)}, {"zeroFrameRecords", qint64(m_zeroFrames)},
                {"unknownFrames", qint64(m_unknownFrames)}, {"moduleCapacityExceeded", qint64(m_moduleCapacityExceeded)},
                {"captureFailed", qint64(m_captureFailed)}, {"records", records}, {"modules", modules},
                {"semantics", "Current receiving-thread stacks, not CPU sampling or initiating-caller proof. Image queries are sequential at capture time, not atomic with stack PCs; unload/reuse and exact binary identity remain unproved. No online symbols. Native filter invocations may repeat across Qt dispatch layers; records are never deduplicated."}};
        } catch (...) { return {{"schema", 1}, {"exportFailed", true}}; }
    }

private:
    struct Budget { size_t eligible = 0, accepted = 0; bool truncated = false; };
    struct Module {
        quintptr base = 0; quint64 imageSize = 0; quint32 peTimestamp = 0;
        qint64 firstQueryNs = 0, lastQueryNs = 0;
        std::array<wchar_t, MaximumModulePath> path{};
    };
    struct Storage {
        std::array<Record, StateBudget + CloseBudget> records{};
        std::array<Module, MaximumModules> modules{};
    };
#ifdef Q_OS_WIN
    static_assert(sizeof(Storage) <= 256 * 1024, "Stack diagnostic storage must remain bounded");
#endif
    bool guiThread() const noexcept { return m_application && QThread::currentThread() == m_application->thread(); }
    static qint64 nowNs() noexcept { return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count(); }
    static QString hex(quintptr value) { return QStringLiteral("0x") + QString::number(quint64(value), 16); }
#ifdef Q_OS_WIN
    quint16 queryModule(quintptr base) noexcept {
        Module value; value.base = base; value.firstQueryNs = nowNs();
        MODULEINFO information{};
        const auto module = reinterpret_cast<HMODULE>(base);
        if (!GetModuleInformation(GetCurrentProcess(), module, &information, sizeof(information))
                || quintptr(information.lpBaseOfDll) != base || !information.SizeOfImage) return 0;
        const DWORD length = GetModuleFileNameW(module, value.path.data(), DWORD(value.path.size()));
        if (!length || length >= value.path.size()) return 0;
        // Never dereference an image that can unload concurrently. A failed or
        // inconsistent read leaves mapping unknown rather than pinning it.
        IMAGE_DOS_HEADER dos{}; SIZE_T read = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(base), &dos, sizeof(dos), &read)
                || read != sizeof(dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0
                || quint64(dos.e_lfanew) + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) > information.SizeOfImage) return 0;
        struct Header { DWORD signature; IMAGE_FILE_HEADER file; } header{};
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(base + quintptr(dos.e_lfanew)),
                &header, sizeof(header), &read) || read != sizeof(header) || header.signature != IMAGE_NT_SIGNATURE) return 0;
        value.imageSize = information.SizeOfImage; value.peTimestamp = header.file.TimeDateStamp;
        value.lastQueryNs = nowNs();
        for (size_t i = 0; i < m_moduleCount; ++i) {
            auto& existing = m_storage->modules[i];
            if (existing.base == value.base && existing.imageSize == value.imageSize
                    && existing.peTimestamp == value.peTimestamp && existing.path == value.path) {
                existing.lastQueryNs = value.lastQueryNs; return quint16(i + 1);
            }
        }
        if (m_moduleCount == MaximumModules) { ++m_moduleCapacityExceeded; return 0; }
        m_storage->modules[m_moduleCount++] = value;
        return quint16(m_moduleCount);
    }
#endif
    QPointer<QApplication> m_application;
    std::unique_ptr<Storage> m_storage;
    quint64 m_session = 0, m_epoch = 0, m_closeSerial = 0, m_nextCloseSerial = 0;
    quintptr m_closeRoot = 0;
    Budget m_state, m_close;
    size_t m_count = 0, m_moduleCount = 0, m_zeroFrames = 0, m_unknownFrames = 0;
    size_t m_reentrant = 0, m_moduleCapacityExceeded = 0, m_captureFailed = 0;
    bool m_active = false, m_capturing = false, m_announced = false;
};
