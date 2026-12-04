#pragma once

// MSVC/Windows shared-Qt path. Included only when the worker's delay-load
// option is enabled; every QtGui import is resolved before normal worker work.
#if defined(_WIN32) && defined(JANUS_AI_DELAY_QTGUI_DLL)
#include <windows.h>
#include <delayimp.h>

namespace janus::ai::detail {

inline int qtGuiDelayExceptionFilter(DWORD code) noexcept {
    return code == VcppException(ERROR_SEVERITY_ERROR, ERROR_MOD_NOT_FOUND)
        || code == VcppException(ERROR_SEVERITY_ERROR, ERROR_PROC_NOT_FOUND)
        ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}

// Keep SEH in a POD-only function: /EHsc main owns objects with destructors.
// Resolve every import before arguments/GO so DLL/export failures cannot occur
// halfway through inference. Do not replace the standard DLL search mechanism.
inline DWORD loadWorkerQtGuiImports() noexcept {
    HRESULT result = E_FAIL;
    DWORD exception = 0;
    __try {
        result = __HrLoadAllImportsForDll(JANUS_AI_DELAY_QTGUI_DLL);
    } __except ((exception = GetExceptionCode(), qtGuiDelayExceptionFilter(exception))) {
        // Only expected delay-loader failures are converted. Other SEH faults
        // continue through the normal Windows failure path.
    }
    if (!exception && SUCCEEDED(result)) return 0;
    if (exception == VcppException(ERROR_SEVERITY_ERROR, ERROR_PROC_NOT_FOUND)
        || (!exception && result == HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND)))
        return 0xC0000139UL; // STATUS_ENTRYPOINT_NOT_FOUND
    if (exception == VcppException(ERROR_SEVERITY_ERROR, ERROR_MOD_NOT_FOUND)
        || (!exception && result == HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND)))
        return 0xC0000135UL; // STATUS_DLL_NOT_FOUND
    return 0xC0000142UL; // STATUS_DLL_INIT_FAILED: any other unsuccessful HRESULT
}

} // namespace janus::ai::detail
#endif // defined(_WIN32) && defined(JANUS_AI_DELAY_QTGUI_DLL)
