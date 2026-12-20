#pragma once
#include "hardware.hpp"
#include <map>

inline bool above(HWND first, HWND second) {
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (h == first)
            return true;
        if (h == second)
            return false;
    }
    return false;
}
inline vector<HWND> taskbars() {
    vector<HWND> bars;
    if (auto bar = FindWindow(L"Shell_TrayWnd", nullptr))
        bars.push_back(bar);
    HWND bar{};
    while ((bar = FindWindowEx(nullptr, bar, L"Shell_SecondaryTrayWnd", nullptr)))
        bars.push_back(bar);
    return bars;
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
    bool behindBar() const {
        for (auto bar : taskbars()) {
            RECT r{};
            if (!IsWindowVisible(bar) || !GetWindowRect(bar, &r))
                continue;
            for (auto &[key, h] : windows) {
                RECT layer{}, intersection{};
                if (GetWindowRect(h, &layer) && IntersectRect(&intersection, &r, &layer) && above(bar, h))
                    return true;
            }
        }
        return false;
    }
};
