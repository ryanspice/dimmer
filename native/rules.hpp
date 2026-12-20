#pragma once
#include <cmath>
#include <ctime>
#include <optional>
#include <utility>
#include <numbers>

// NOAA General Solar Position Calculations, local minutes at the current UTC offset.
inline std::optional<std::pair<int, int>> solarTimes(int day, int days, double lat, double lon, int offset) {
    if (std::abs(lat) >= 90 || std::abs(lon) > 180)
        return {};
    constexpr double rad = std::numbers::pi / 180;
    double g = 360 * rad * day / days;
    double eq = 229.18 *
                (.000075 + .001868 * cos(g) - .032077 * sin(g) - .014615 * cos(2 * g) - .040849 * sin(2 * g));
    double dec = .006918 - .399912 * cos(g) + .070257 * sin(g) - .006758 * cos(2 * g) + .000907 * sin(2 * g) -
                 .002697 * cos(3 * g) + .00148 * sin(3 * g);
    double x = cos(90.833 * rad) / (cos(lat * rad) * cos(dec)) - tan(lat * rad) * tan(dec);
    if (std::abs(x) > 1)
        return {};
    double noon = 720 - 4 * lon - eq + offset, delta = 4 * acos(x) / rad;
    if (noon - delta < 0 || noon + delta >= 1440)
        return {};
    return std::pair{int(lround(noon - delta)), int(lround(noon + delta))};
}
inline int interpolate(int n, int midpoint) {
    n = std::clamp(n, 0, 100);
    return n <= 50 ? (n * midpoint + 25) / 50 : midpoint + ((n - 50) * (100 - midpoint) + 25) / 50;
}
inline int inverseLevel(int n, int midpoint) {
    if (n < 0)
        return -1;
    return n <= midpoint ? (50 * n + midpoint / 2) / midpoint
                         : 50 + ((n - midpoint) * 50 + (100 - midpoint) / 2) / (100 - midpoint);
}
inline std::wstring foregroundApp() {
    DWORD pid{};
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (!pid || pid == GetCurrentProcessId())
        return {};
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc)
        return {};
    wchar_t path[1024];
    DWORD size = 1024;
    bool ok = QueryFullProcessImageNameW(proc, 0, path, &size) != 0;
    CloseHandle(proc);
    return ok ? PathFindFileNameW(path) : L"";
}
inline std::wstring executablePath() {
    wchar_t path[32768];
    DWORD count = GetModuleFileNameW(nullptr, path, 32768);
    return count && count < 32768 ? std::wstring(path, count) : L"";
}
constexpr auto runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline std::wstring startupCommand() { return L"\"" + executablePath() + L"\" --tray"; }
inline bool startsWithWindows() {
    wchar_t value[512]{};
    DWORD bytes = sizeof value;
    return RegGetValueW(HKEY_CURRENT_USER, runKey, L"DimmerNative", RRF_RT_REG_SZ, nullptr, value, &bytes) ==
               ERROR_SUCCESS &&
           startupCommand() == value;
}
inline bool toggleStartup() {
    if (startsWithWindows())
        return RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, L"DimmerNative") == ERROR_SUCCESS;
    auto cmd = startupCommand();
    DWORD size{};
    if (cmd.size() >= 260 || RegGetValueW(HKEY_CURRENT_USER, runKey, L"DimmerNative", RRF_RT_ANY, nullptr,
                                          nullptr, &size) != ERROR_FILE_NOT_FOUND)
        return false;
    return RegSetKeyValueW(HKEY_CURRENT_USER, runKey, L"DimmerNative", REG_SZ, cmd.c_str(),
                           DWORD((cmd.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
