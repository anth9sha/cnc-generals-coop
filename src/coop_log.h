#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

inline void CoopLogInit(const char* path) {
    FILE* f = std::fopen(path, "w");
    if (f) {
        std::fprintf(f, "=== Generals Co-op Log ===\n");
        std::fclose(f);
    }
}

inline void CoopLog(const char* fmt, ...) {
    static CRITICAL_SECTION cs;
    static bool csInit = false;
    if (!csInit) {
        InitializeCriticalSection(&cs);
        csInit = true;
    }
    EnterCriticalSection(&cs);
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    static char logPath[MAX_PATH] = {};
    if (logPath[0] == '\0') {
        const char* envLog = std::getenv("GENERALS_COOP_LOG");
        if (envLog && envLog[0]) {
            std::snprintf(logPath, sizeof(logPath), "%s", envLog);
        } else {
            GetModuleFileNameA(nullptr, logPath, MAX_PATH);
            char* slash = std::strrchr(logPath, '\\');
            if (slash) std::snprintf(slash + 1, MAX_PATH - (slash + 1 - logPath), "coop_log.txt");
            else std::snprintf(logPath, sizeof(logPath), "coop_log.txt");
        }
    }
    FILE* f = std::fopen(logPath, "a");
    if (f) {
        std::fprintf(f, "[%lu] %s\n", GetTickCount(), buf);
        std::fclose(f);
    }
    OutputDebugStringA(buf);
    LeaveCriticalSection(&cs);
}
