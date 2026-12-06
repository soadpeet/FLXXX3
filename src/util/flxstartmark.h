#pragma once
// FLXXX3: start time measuring. With the environment variable FLXXX3_START_TIMES=1 writes
// "<ms since the process was created> label" to %TEMP%\flxxx3_start.txt (Windows only).
#if defined(_WIN32)
#include <windows.h>

#include <cstdio>
#include <cstdlib>

inline void flxStartMark(const char* label) {
    static const bool enabled = [] {
        char value[4] = {};
        return GetEnvironmentVariableA("FLXXX3_START_TIMES", value, sizeof(value)) > 0 &&
                value[0] == '1';
    }();
    if (!enabled) {
        return;
    }
    FILETIME created, exited, kernel, user, now;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        return;
    }
    GetSystemTimeAsFileTime(&now);
    const auto toInt = [](const FILETIME& f) {
        return (static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
    };
    const double ms = (toInt(now) - toInt(created)) / 10000.0;
    char path[MAX_PATH];
    const DWORD n = GetEnvironmentVariableA("TEMP", path, MAX_PATH);
    if (n == 0 || n > MAX_PATH - 24) {
        return;
    }
    strcat_s(path, "\\flxxx3_start.txt");
    FILE* f = nullptr;
    if (fopen_s(&f, path, "a") == 0 && f) {
        fprintf(f, "%8.1f %s\n", ms, label);
        fclose(f);
    }
}
#else
inline void flxStartMark(const char*) {
}
#endif
