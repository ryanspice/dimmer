#pragma once
#include "hardware.hpp"
#include "commands.hpp"
#include <cmath>
#include <map>
#include <dwmapi.h>

inline bool above(HWND first, HWND second) {
    HWND h = GetTopWindow(nullptr);
    for (int i = 0; h && i < 4096; ++i, h = GetWindow(h, GW_HWNDNEXT)) {
        if (h == first)
            return true;
        if (h == second)
            return false;
    }
    return false;
}
inline constexpr const wchar_t *trayClasses[] = {
    L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"NotifyIconOverflowWindow",
    L"TopLevelWindowForOverflowXamlIsland"
};
inline vector<HWND> taskbars() {
    vector<HWND> bars;
    for (auto name : trayClasses) {
        HWND bar{};
        while ((bar = FindWindowEx(nullptr, bar, name, nullptr)))
            bars.push_back(bar);
    }
    return bars;
}
inline bool shellPanelHost(const wchar_t *path) {
    const auto *slash = wcsrchr(path, L'\\');
    auto name = slash ? slash + 1 : path;
    // Avoid treating unrelated CoreWindow, WinUI and WebView2 apps as shell panels.
    for (auto host : {L"ShellExperienceHost.exe", L"ShellHost.exe", L"Widgets.exe",
                      L"WidgetsBoard.exe", L"WindowsShellExperienceHost.exe", L"StartMenuExperienceHost.exe",
                      L"SearchHost.exe", L"SearchApp.exe"})
        if (!_wcsicmp(name, host))
            return true;
    return false;
}
struct PidShellCacheEntry {
    FILETIME created{};
    ULONGLONG expires{};
    bool matched{};
};
inline std::map<DWORD, PidShellCacheEntry> &shellPidCache() {
    static std::map<DWORD, PidShellCacheEntry> cache;
    return cache;
}
inline void clearShellPidCache() { shellPidCache().clear(); }
inline bool shellSurface(HWND h) {
    if (!h || h == GetDesktopWindow() || GetAncestor(h, GA_ROOT) != h)
        return false;
    wchar_t name[96]{};
    GetClassName(h, name, 96);
    for (auto cls : trayClasses)
        if (!wcscmp(name, cls))
            return true;
    DWORD pid{};
    GetWindowThreadProcessId(h, &pid);
    if (!pid || pid == GetCurrentProcessId())
        return false;
    auto now = GetTickCount64();
    auto &cache = shellPidCache();
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return false;
    FILETIME created{}, exited{}, kernel{}, user{};
    bool identified = GetProcessTimes(process, &created, &exited, &kernel, &user) != FALSE;
    if (auto it = cache.find(pid); identified && it != cache.end() && it->second.expires > now &&
        CompareFileTime(&created, &it->second.created) == 0) {
        CloseHandle(process);
        return it->second.matched;
    }
    wchar_t path[1024]{};
    DWORD size = 1024;
    bool queried = QueryFullProcessImageName(process, 0, path, &size) != FALSE;
    bool matched = queried && shellPanelHost(path);
    CloseHandle(process);
    if (cache.size() >= 256)
        std::erase_if(cache, [now](const auto &entry) { return entry.second.expires <= now; });
    if (cache.size() >= 256)
        cache.clear();
    if (identified && queried)
        cache[pid] = {created, now + 2000, matched};
    return matched;
}
inline bool visibleSurface(HWND h, RECT &area) {
    DWORD cloaked{};
    return IsWindowVisible(h) && !IsIconic(h) && GetWindowRect(h, &area) && !IsRectEmpty(&area) &&
           (FAILED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) || !cloaked);
}
// HDR output blends layers in another color space, so a black layer leaves more light than it does in
// SDR. Given the fraction a layer lets through, return the matching scale for sRGB values.
// Fitted to within 1% of captures on Windows 11 build 26300.
inline double hdrScale(double k) {
    double light = k * (.174 + k * (.691 + k * .135));
    return light > .0031308 ? 1.055 * std::pow(light, 1 / 2.4) - .055 : 12.92 * light;
}
struct Shades {
    COLORREF tint{};
    bool transparentTest = false, failTest = false;
    static LRESULT CALLBACK paintLayer(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg != WM_PAINT)
            return DefWindowProc(h, msg, wp, lp);
        PAINTSTRUCT ps{};
        auto dc = BeginPaint(h, &ps);
        SetDCBrushColor(dc, COLORREF(GetWindowLongPtr(h, GWLP_USERDATA)));
        FillRect(dc, &ps.rcPaint, HBRUSH(GetStockObject(DC_BRUSH)));
        EndPaint(h, &ps);
        return 0;
    }
    static HWND create() {
        WNDCLASS wc{};
        wc.hInstance = GetModuleHandle(nullptr);
        wc.lpfnWndProc = paintLayer;
        wc.lpszClassName = L"Canopy.Dimmer.Layer";
        if (!RegisterClass(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return nullptr;
        return CreateWindowEx(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW,
                              wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance,
                              nullptr);
    }

    struct LayerState {
        RECT rect{};
        BYTE alpha{};
        COLORREF tint{};
        bool shown = false;
    };
    std::map<wstring, HWND> windows;
    std::map<wstring, LayerState> states;
    void clear() {
        for (auto &[key, h] : windows)
            DestroyWindow(h);
        windows.clear();
        states.clear();
    }
    bool apply(const vector<Display> &screens, const std::map<wstring, int> &levels, bool includeBar,
               HWND panel) {
        if (failTest) {
            clear();
            return false;
        }
        std::map<wstring, bool> keep;
        bool stackChanged = false;
        for (const auto &d : screens) {
            auto it = levels.find(d.key);
            if (it == levels.end() || it->second <= 0)
                continue;
            keep[d.key] = true;
            HWND &h = windows[d.key];
            auto &st = states[d.key];
            if (!h) {
                h = create();
                st = {};
                stackChanged = true;
            }
            if (!h) {
                clear();
                return false;
            }
            if (!st.shown || st.tint != tint) {
                SetWindowLongPtr(h, GWLP_USERDATA, tint);
                InvalidateRect(h, nullptr, FALSE);
                st.tint = tint;
            }
            BYTE alpha = transparentTest ? 0 : BYTE((std::clamp(it->second, 0, maxShade) * 255 + 50) / 100);
            if (!st.shown || st.alpha != alpha) {
                if (!SetLayeredWindowAttributes(h, 0, alpha, LWA_ALPHA)) {
                    clear();
                    return false;
                }
                st.alpha = alpha;
            }
            RECT r = includeBar ? d.bounds : d.work;
            if (!st.shown || !EqualRect(&r, &st.rect)) {
                if (!SetWindowPos(h, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                                  SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW)) {
                    clear();
                    return false;
                }
                st.rect = r;
                st.shown = true;
                stackChanged = true;
            }
        }
        std::erase_if(windows, [&](auto &item) {
            if (keep.contains(item.first))
                return false;
            DestroyWindow(item.second);
            states.erase(item.first);
            stackChanged = true;
            return true;
        });
        if (stackChanged && panel && IsWindowVisible(panel))
            SetWindowPos(panel, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return true;
    }
    bool behindSurface(HWND surface) const {
        RECT area{};
        if (!visibleSurface(surface, area))
            return false;
        for (auto &[key, h] : windows) {
            RECT layer{}, overlap{};
            if (GetWindowRect(h, &layer) && IntersectRect(&overlap, &area, &layer) && above(surface, h))
                return true;
        }
        return false;
    }
    bool behindBar() const {
        for (auto bar : taskbars())
            if (behindSurface(bar))
                return true;
        return false;
    }
    bool behindShell() const {
        if (windows.empty())
            return false;
        // Single top-down Z-order pass covering both taskbars and shell flyouts.
        struct Layer {
            HWND hwnd{};
            RECT rect{};
            bool seen = false;
        };
        vector<Layer> layers;
        layers.reserve(windows.size());
        for (auto &[key, h] : windows) {
            RECT r{};
            if (GetWindowRect(h, &r))
                layers.push_back({h, r, false});
        }
        size_t remaining = layers.size();
        HWND h = GetTopWindow(nullptr);
        for (int i = 0; remaining && h && i < 1024; ++i, h = GetWindow(h, GW_HWNDNEXT)) {
            bool isOwnLayer = false;
            for (auto &layer : layers) {
                if (layer.hwnd == h) {
                    if (!layer.seen) {
                        layer.seen = true;
                        --remaining;
                    }
                    isOwnLayer = true;
                    break;
                }
            }
            if (isOwnLayer || !IsWindowVisible(h))
                continue;
            RECT area{};
            if (!visibleSurface(h, area))
                continue;
            bool overlapsShadeBelow = false;
            for (const auto &layer : layers) {
                RECT overlap{};
                if (!layer.seen && IntersectRect(&overlap, &area, &layer.rect)) {
                    overlapsShadeBelow = true;
                    break;
                }
            }
            if (overlapsShadeBelow && shellSurface(h))
                return true;
        }
        return false;
    }
    bool raise(HWND panel) const {
        bool ok = true;
        constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        for (auto &[key, h] : windows)
            ok &= SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, flags) != FALSE;
        if (panel && IsWindowVisible(panel))
            ok &= SetWindowPos(panel, HWND_TOPMOST, 0, 0, 0, 0, flags) != FALSE;
        return ok;
    }
};
