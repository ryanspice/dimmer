#pragma once
#include <windows.h>
#include <cwchar>
#include <optional>
#include <string_view>
#include <algorithm>
// Leave enough light to find the controls.
constexpr int maxShade = 90;
namespace cli {
constexpr ULONG_PTR protocol = 0x44494D33;
constexpr UINT resultMessage = WM_APP + 11;
enum Action : int { Show = 1, Clear, Set, Offset, Dim, Vcp, List };
struct Command {
    int action = Show, monitor = 0, value = 0, code = 0, panel = 0, overlay = 0;
    wchar_t id[256]{};
};
inline bool valid(const Command &c) {
    if ((c.panel && c.overlay) || c.monitor < 0 || c.monitor > 100 || c.id[255] || (c.monitor && c.id[0]) ||
        (c.panel != 0 && c.panel != 1) || (c.overlay != 0 && c.overlay != 1))
        return false;
    switch (c.action) {
    case Set:
        return c.value >= 0 && c.value <= 100;
    case Offset:
        return c.value >= -100 && c.value <= 100;
    case Dim:
        return c.value >= 0 && c.value <= maxShade;
    case Vcp:
        return c.code >= 0 && c.code <= 255 && c.value >= 0 && c.value <= 65535;
    case Show:
    case List:
    case Clear:
        return !c.monitor && !c.id[0];
    default:
        return false;
    }
}
inline std::optional<Command> parse(int argc, wchar_t **argv) {
    Command c;
    bool operation = false, selector = false;
    for (int i = 1; i < argc; i++) {
        std::wstring_view arg = argv[i];
        if (arg == L"--Panel" || arg == L"--Overlay") {
            if (c.panel || c.overlay)
                return {};
            (arg == L"--Panel" ? c.panel : c.overlay) = 1;
            continue;
        }
        if (arg == L"--clear" || arg == L"--List") {
            if (operation)
                return {};
            operation = true;
            c.action = arg == L"--clear" ? Clear : List;
            continue;
        }
        if (arg == L"--All") {
            if (selector)
                return {};
            selector = true;
            continue;
        }
        auto eq = arg.find(L'=');
        if (eq == arg.npos || eq + 1 == arg.size())
            return {};
        auto key = arg.substr(0, eq);
        auto s = argv[i] + eq + 1;
        if (key == L"--MonitorID") {
            if (selector || wcslen(s) >= 256)
                return {};
            wcscpy_s(c.id, 256, s);
            selector = true;
            continue;
        }
        wchar_t *end{};
        if (key == L"--VCP") {
            long code = wcstol(s, &end, _wcsnicmp(s, L"0x", 2) ? 10 : 16);
            if (end == s || *end != L':' || code < 0 || code > 255)
                return {};
            c.code = int(code);
            s = end + 1;
        }
        long n = wcstol(s, &end, key == L"--VCP" && !_wcsnicmp(s, L"0x", 2) ? 16 : 10);
        if (end == s || *end || n < -100 || n > 65535)
            return {};
        if (key == L"--MonitorNum") {
            if (selector || n < 1)
                return {};
            c.monitor = int(n);
            selector = true;
            continue;
        }
        if (operation)
            return {};
        operation = true;
        if (key == L"--Set")
            c.action = Set;
        else if (key == L"--Offset")
            c.action = Offset;
        else if (key == L"--Dim")
            c.action = Dim;
        else if (key == L"--VCP")
            c.action = Vcp;
        else
            return {};
        c.value = int(n);
    }
    if (c.action == List && (c.panel || c.overlay))
        return {};
    if (!operation && !c.panel && !c.overlay)
        return {};
    if (selector != (c.action == Set || c.action == Dim || c.action == Offset || c.action == Vcp) ||
        !valid(c))
        return {};
    return c;
}
inline int send(Command c) {
    auto hwnd = FindWindow(L"Canopy.Dimmer.Native", nullptr);
    if (!hwnd)
        return 3;
    DWORD_PTR result{};
    COPYDATASTRUCT data{protocol, sizeof(c), &c};
    if (!SendMessageTimeout(hwnd, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data),
                            SMTO_ABORTIFHUNG | SMTO_BLOCK, 1500, &result))
        return 4;
    if (!result)
        return 5;
    if (result == 1)
        return 0;
    // The host processes completions in its normal message loop while this client waits.
    auto deadline = GetTickCount64() + 10000;
    do {
        Sleep(40);
        DWORD_PTR state{};
        if (!SendMessageTimeout(hwnd, resultMessage, result, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 500, &state))
            return 4;
        if (state)
            return state == 1 ? 0 : 6;
    } while (GetTickCount64() < deadline);
    return 7;
}
} // namespace cli
