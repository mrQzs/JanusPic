#pragma once

#include <cstdarg>

enum LogType {
    LOG_APP = 0,
};

enum LogLevel {
    LOG_DEBUG = 3,
    LOG_INFO = 4,
    LOG_WARN = 5,
    LOG_ERROR = 6,
    LOG_FATAL = 7,
};

inline int OH_LOG_Print(LogType, LogLevel, unsigned int, const char*, const char*, ...) {
    return 0;
}
