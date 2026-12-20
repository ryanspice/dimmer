#pragma once
#include "hardware.hpp"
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
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return false;
    wchar_t path[1024]{};
    DWORD size = 1024;
    bool matched = QueryFullProcessImageName(process, 0, path, &size) && shellPanelHost(path);
    CloseHandle(process);
    return matched;
}
inline bool visibleSurface(HWND h, RECT &area) {
    DWORD cloaked{};
    return IsWindowVisible(h) && !IsIconic(h) && GetWindowRect(h, &area) && !IsRectEmpty(&area) &&
           (FAILED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) || !cloaked);
}
struct Shades {
    COLORREF tint{};
    bool transparentTest = false;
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

    std::map<wstring, HWND> windows;
    void clear() {
        for (auto &[key, h] : windows)
            DestroyWindow(h);
        windows.clear();
    }
    bool apply(const vector<Display> &screens, const std::map<wstring, int> &levels, bool includeBar,
               HWND panel) {
        std::map<wstring, bool> keep;
        for (const auto &d : screens) {
            auto it = levels.find(d.key);
            if (it == levels.end() || it->second <= 0)
                continue;
            keep[d.key] = true;
            HWND &h = windows[d.key];
            if (!h)
                h = create();
            if (h && COLORREF(GetWindowLongPtr(h, GWLP_USERDATA)) != tint) {
                SetWindowLongPtr(h, GWLP_USERDATA, tint);
                InvalidateRect(h, nullptr, FALSE);
            }
            RECT r = includeBar ? d.bounds : d.work;
            if (!h ||
                !SetLayeredWindowAttributes(
                    h, 0, transparentTest ? 0 : BYTE((std::clamp(it->second, 0, 75) * 255 + 50) / 100),
                    LWA_ALPHA) ||
                !SetWindowPos(h, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                              SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW)) {
                clear();
                return false;
            }
        }
        std::erase_if(windows, [&](auto &item) {
            if (keep.contains(item.first))
                return false;
            DestroyWindow(item.second);
            return true;
        });
        if (panel && IsWindowVisible(panel))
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
        if (behindBar())
            return true;
        // Walk only as far as the lowest shade. Some shell flyouts never take focus.
        size_t remaining = windows.size();
        HWND h = GetTopWindow(nullptr);
        for (int i = 0; remaining && h && i < 512; ++i, h = GetWindow(h, GW_HWNDNEXT)) {
            if (std::any_of(windows.begin(), windows.end(), [h](auto &item) { return item.second == h; })) {
                --remaining;
                continue;
            }
            if (IsWindowVisible(h) && shellSurface(h) && behindSurface(h))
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
