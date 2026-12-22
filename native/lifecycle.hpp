#pragma once

// UI thread only. Keep diagnostics local even when preferences are synced.
namespace lifecycle {
inline wstring path;
inline void record(const char *event, DWORD detail = 0) {
    if (path.empty())
        return;
    static unsigned long long skipped = 0;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) &&
        (info.nFileSizeHigh || info.nFileSizeLow >= 256 * 1024)) {
        if (!MoveFileExW(path.c_str(), (path + L".1").c_str(), MOVEFILE_REPLACE_EXISTING) &&
            (info.nFileSizeHigh || info.nFileSizeLow >= 512 * 1024)) {
            // A reader can pin the backup. Allow bounded growth until it closes.
            if (!skipped)
                OutputDebugStringA("Dimmer: log rotation blocked at size limit");
            ++skipped;
            return;
        }
    }
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        ++skipped;
        OutputDebugStringA("Dimmer: lifecycle log unavailable");
        return;
    }
    SYSTEMTIME t{};
    GetSystemTime(&t);
    char line[240];
    int n = snprintf(line, sizeof line,
                     "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ v=" DIMMER_VERSION
                     " pid=%lu uptime_ms=%llu event=%s detail=%lu skipped=%llu\r\n",
                     t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
                     GetCurrentProcessId(), GetTickCount64(), event, detail, skipped);
    DWORD written{};
    if (n > 0 && size_t(n) < sizeof line && WriteFile(file, line, DWORD(n), &written, nullptr) &&
        written == DWORD(n)) {
        skipped = 0;
    } else {
        ++skipped;
        OutputDebugStringA("Dimmer: incomplete lifecycle log entry");
    }
    CloseHandle(file);
}
inline void start(bool trayOnly) {
    auto folder = storage::localFolder(true);
    if (folder.empty())
        return;
    path = folder + L"\\lifecycle.log";
    record(trayOnly ? "start-tray" : "start-panel");
}
inline int failure(const char *event, DWORD error) {
    record(event, error);
    record("exit", 1);
    return 1;
}
} // namespace lifecycle
