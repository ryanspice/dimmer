#include "commands.hpp"
#include "panel.hpp"
#include "shade.hpp"
#include <dwmapi.h>
#include <dbt.h>
#include <fstream>
#include <filesystem>
#include <set>
#include <shlwapi.h>
#include <cstring>
#include "rules.hpp"
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shlobj.h>
#include <wtsapi32.h>

namespace {
constexpr UINT trayEvent = WM_APP + 1, repair = WM_APP + 2;
constexpr wchar_t className[] = L"Canopy.Dimmer.Native";
HWND window{};
UINT restartMsg{};
NOTIFYICONDATA tray{sizeof(tray)};
Worker worker;
Shades shades;
vector<Display> screens;
std::map<wstring, int> levels, paused;
std::map<std::pair<wstring, Channel>, unsigned> requests;
View view;
unsigned generation = 0, serial = 0;
size_t selected = 0;
bool shortcuts = true;
bool allowRawVcp = false;
int theme = 0;
struct Receipt {
    unsigned remaining{};
    bool failed{};
    ULONGLONG expires{};
};
std::map<unsigned, Receipt> receipts;
unsigned ticketNumber = 1;
void accept(Job &job, unsigned ticket) {
    if (!ticket)
        return;
    job.ticket = ticket;
    auto &receipt = receipts[ticket];
    ++receipt.remaining;
    receipt.expires = GetTickCount64() + 12000;
}
int receiptState(unsigned ticket) {
    auto it = receipts.find(ticket);
    if (it == receipts.end())
        return 2;
    if (it->second.remaining && it->second.expires > GetTickCount64())
        return 0;
    int state = it->second.failed || it->second.remaining ? 2 : 1;
    receipts.erase(it);
    return state;
}
void updateTheme() {
    DWORD light = 0, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    view.light = theme == 1 || (theme == 0 && light != 0);
    InvalidateRect(window, nullptr, FALSE);
}
bool locked = false, includeBar = true, scanning = false, menuOpen = false, idle = false, autoIdle = false,
     schedule = false;
bool profiles = false, solar = false;
int lat = 99999, lon = 99999, idleMinutes = 5, idleShade = 55, profile = -1;
std::map<wstring, int> savedLight, savedShade;
int lastSlot = -1;
Control dragging = None;
float scale = 1;
wstring ini, message, digits;
Control editing = None;
void endEntry() {
    editing = None;
    digits.clear();
}
ULONGLONG dismissed = 0;
int presets[3][2] = {{80, 0}, {45, 20}, {20, 55}};
int times[3] = {7, 18, 22};
int startMinutes[3]{};
int refreshSeconds = 0, stepSize = 5;
bool wheelEnabled = true;
void sortDisplays(vector<Display> &list) {
    for (auto &d : list)
        d.order = GetPrivateProfileInt(d.key.c_str(), L"Order", 1000, ini.c_str());
    std::stable_sort(list.begin(), list.end(), [](auto &a, auto &b) { return a.order < b.order; });
}
int boundary(int i) { return times[i] * 60 + startMinutes[i]; }
bool orderedTimes() { return boundary(0) < boundary(1) && boundary(1) < boundary(2); }
int slot(int hour, int minute = 0) {
    int m = hour * 60 + minute;
    return m < boundary(0) || m >= boundary(2) ? 2 : m >= boundary(1) ? 1 : 0;
}
void paint() { InvalidateRect(window, nullptr, FALSE); }
void save(const wchar_t *key, int n) {
    if (!WritePrivateProfileString(L"Dimmer", key, to_wstring(n).c_str(), ini.c_str()))
        message = L"Could not save preferences";
}
void settingsPath(bool create = false, const wstring &exe = executablePath()) {
    ini = exe.substr(0, exe.rfind(L'\\') + 1) + L"DimmerNative.ini";
    if (GetFileAttributes(ini.c_str()) == INVALID_FILE_ATTRIBUTES) {
        wchar_t path[MAX_PATH]{};
        if (FAILED(SHGetFolderPath(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, path))) {
            ini.clear();
            return;
        }
        ini = wstring(path) + L"\\DimmerNative";
        if (create)
            CreateDirectory(ini.c_str(), nullptr);
        ini += L"\\settings.ini";
    }
}
void preferences(const wstring &exe = executablePath()) {
    settingsPath(true, exe);
    auto read = [](const wchar_t *key, int def) {
        return int(GetPrivateProfileInt(L"Dimmer", key, def, ini.c_str()));
    };
    wheelEnabled = read(L"Scroll", 1);
    stepSize = std::clamp(read(L"Step", 5), 1, 50);
    refreshSeconds = std::clamp(read(L"RefreshSeconds", 0), 0, 3600);
    profiles = read(L"Profiles", 0);
    solar = read(L"Solar", 0);
    lat = read(L"Latitude100", 99999);
    lon = read(L"Longitude100", 99999);
    idleMinutes = std::clamp(read(L"IdleMinutes", 5), 1, 1440);
    idleShade = std::clamp(read(L"IdleShade", 55), 0, 75);
    shades.tint = COLORREF(read(L"Tint", 0) & 0xffffff);
    theme = read(L"Theme", 0);
    updateTheme();
    allowRawVcp = read(L"AllowRawVcp", 0) == 1;
    shortcuts = read(L"Shortcuts", 1);
    includeBar = read(L"IncludeTaskbar", 1);
    view.linked = read(L"Link", 0);
    autoIdle = read(L"Idle", 0);
    schedule = read(L"Schedule", 0);
    for (int i = 0; i < 3; i++) {
        auto key = to_wstring(i);
        presets[i][0] = std::clamp(read((L"Brightness" + key).c_str(), presets[i][0]), 0, 100);
        presets[i][1] = std::clamp(read((L"Shade" + key).c_str(), presets[i][1]), 0, 75);
        startMinutes[i] = std::clamp(read((L"Minute" + key).c_str(), 0), 0, 59);
        times[i] = std::clamp(read((L"Hour" + key).c_str(), times[i]), 0, 23);
    }
    if (!orderedTimes()) {
        std::fill_n(startMinutes, 3, 0);
        times[0] = 7;
        times[1] = 18;
        times[2] = 22;
    }
}
void apply() {
    if (locked) {
        shades.clear();
        return;
    }
    auto effective = levels;
    if (idle)
        for (auto &d : screens)
            effective[d.key] = std::max(idleShade, effective[d.key]);
    if (!shades.apply(screens, effective, includeBar, window)) {
        levels.clear();
        idle = false;
        message = L"Overlay failed. Dimming cleared.";
    }
    paint();
}
bool probing = false;
unsigned recoveryStep = 0;
wstring preferredDisplay;
std::set<wstring> knownHardware;
bool logEnabled = false;
void displayEvent(const char *reason) {
    if (!logEnabled || ini.empty())
        return;
    auto path = std::filesystem::path(ini).parent_path() / L"display-events.log";
    std::error_code ec;
    auto size = std::filesystem::file_size(path, ec);
    std::ofstream file(path, (!ec && size > 262144) ? std::ios::trunc : std::ios::app);
    SYSTEMTIME now{};
    GetSystemTime(&now);
    char time[40]{};
    sprintf_s(time, sizeof time, "%04u-%02u-%02uT%02u:%02u:%02uZ", now.wYear, now.wMonth, now.wDay, now.wHour,
              now.wMinute, now.wSecond);
    file << time << " " << reason << " generation=" << generation << " count=" << screens.size();
    for (auto &d : screens) {
        const char *hdr = d.hdr == Hdr::Active        ? "on"
                          : d.hdr == Hdr::Off         ? "off"
                          : d.hdr == Hdr::Mirrored    ? "mirror"
                          : d.hdr == Hdr::Unsupported ? "sdr"
                                                      : "unknown";
        file << " [path=" << d.identified << " hdr=" << hdr << " white=" << d.range[Sdr].value
             << " light=" << (d.range[Light].value >= 0) << " error=" << d.range[Light].error << "]";
    }
    file << "\n";
}
void cancelPending() {
    probing = false;
    for (auto &[id, r] : receipts)
        if (r.remaining) {
            r.remaining = 0;
            r.failed = true;
        }
}
void invalidateInventory() {
    recoveryStep = 0;
    KillTimer(window, 11);
    cancelPending();
    dragging = None;
    if (GetCapture() == window)
        ReleaseCapture();
    scanning = true;
    requests.clear();
    worker.cancel(++generation);
}
void rescan() {
    if (locked)
        return;
    if (GetCapture() == window)
        ReleaseCapture();
    dragging = None;
    scanning = true;
    requests.clear();
    cancelPending();
    worker.submit({++generation, {}});
    paint();
}
void persist() {
    if (ini.empty())
        return;
    auto &snapshot = profile >= 0 ? savedShade : (paused.empty() ? levels : paused);
    for (auto &[key, n] : snapshot)
        if (!WritePrivateProfileString(key.c_str(), L"Shade", to_wstring(n).c_str(), ini.c_str()))
            message = L"Could not save shade";
}
void remember() { SetTimer(window, 8, 400, nullptr); }
void loadLimits(Display &d) {
    if (!levels.contains(d.key) && !paused.contains(d.key)) {
        auto &target = paused.empty() ? levels : paused;
        target[d.key] = std::clamp(int(GetPrivateProfileInt(d.key.c_str(), L"Shade", 0, ini.c_str())), 0, 75);
    }
    wchar_t alias[128]{};
    if (GetPrivateProfileString(d.key.c_str(), L"Name", L"", alias, 128, ini.c_str()))
        d.name = alias;
    d.feature = GetPrivateProfileInt(d.key.c_str(), L"VcpCode", 0, ini.c_str());
    if (d.feature < 1 || d.feature > 255 || d.feature == 0xd6)
        d.feature = 0;
    d.featureMax =
        std::clamp(int(GetPrivateProfileInt(d.key.c_str(), L"VcpMax", 100, ini.c_str())), 1, 65535);
    d.midpoint = std::clamp(int(GetPrivateProfileInt(d.key.c_str(), L"Midpoint", 50, ini.c_str())), 1, 99);
    d.range[Light].value = inverseLevel(d.range[Light].value, d.midpoint);
    int low = int(GetPrivateProfileInt(d.key.c_str(), L"Minimum", 0, ini.c_str()));
    int high = int(GetPrivateProfileInt(d.key.c_str(), L"Maximum", 100, ini.c_str()));
    if (low >= 0 && low < high && high <= 100) {
        d.floor = low;
        d.ceiling = high;
    }
}
void limit(int id) {
    if (screens.empty())
        return;
    auto &d = screens[selected];
    int n = d.range[Light].value;
    if (id == 13 && n >= 0 && n < d.ceiling)
        d.floor = n;
    else if (id == 14 && n > d.floor)
        d.ceiling = n;
    else if (id == 15) {
        d.floor = 0;
        d.ceiling = 100;
    } else {
        message = L"Minimum must be below maximum";
        return;
    }
    if (!WritePrivateProfileString(d.key.c_str(), L"Minimum", to_wstring(d.floor).c_str(), ini.c_str()) ||
        !WritePrivateProfileString(d.key.c_str(), L"Maximum", to_wstring(d.ceiling).c_str(), ini.c_str()))
        message = L"Could not save brightness limits";
}
bool unhealthy(const Display &d) {
    return !d.identified || d.hdr == Hdr::Unknown || (d.hdr == Hdr::Active && d.range[Sdr].value < 0);
}
bool probeMatches(const vector<Display> &old, const vector<Display> &next) {
    if (old.size() != next.size())
        return false;
    for (auto &d : old) {
        auto it = std::find_if(next.begin(), next.end(), [&](auto &n) { return n.key == d.key; });
        if (it == next.end() || it->monitor != d.monitor || it->clone != d.clone ||
            it->identified != d.identified || !EqualRect(&it->bounds, &d.bounds) ||
            !EqualRect(&it->work, &d.work))
            return false;
    }
    return true;
}
void queueProbe() {
    if (locked || scanning || probing || !requests.empty() || dragging != None || menuOpen)
        return;
    Job job{generation, {}};
    job.probe = true;
    job.serial = serial;
    probing = true;
    worker.submit(std::move(job));
}
void retryInventory() {
    static constexpr UINT delays[] = {1000, 3000, 10000, 30000, 60000};
    SetTimer(window, 11, delays[std::min(recoveryStep, 4u)], nullptr);
    if (recoveryStep < 4)
        ++recoveryStep;
}
void complete(Job &j) {
    if (auto it = receipts.find(j.ticket); it != receipts.end() && it->second.remaining) {
        --it->second.remaining;
        it->second.failed |= j.generation != generation || j.actual != j.target;
    }
    if (j.generation != generation)
        return;
    if (j.probe) {
        probing = false;
        if (locked || scanning || j.serial != serial || dragging != None || !requests.empty() || menuOpen)
            return;
        if (!probeMatches(screens, j.result)) {
            rescan();
            return;
        }
        for (auto &d : screens)
            for (auto &n : j.result)
                if (n.key == d.key) {
                    if (d.hdr != n.hdr || d.range[Sdr].value != n.range[Sdr].value) {
                        bool modeChanged = d.hdr != n.hdr;
                        d.hdr = n.hdr;
                        d.range[Sdr] = n.range[Sdr];
                        if (modeChanged)
                            displayEvent("mode-change");
                        paint();
                    }
                    if (unhealthy(d) && !recoveryStep)
                        retryInventory();
                }
        return;
    }
    if (j.key.empty()) {
        endEntry();
        if (preferredDisplay.empty() && !screens.empty())
            preferredDisplay = screens[selected].key;
        wstring old = preferredDisplay;
        bool lostHardware = false;
        for (auto &next : j.result) {
            if (next.range[Light].value >= 0)
                knownHardware.insert(next.key);
            else if (knownHardware.contains(next.key) && !next.clone)
                lostHardware = true;
        }
        screens = std::move(j.result);
        sortDisplays(screens);
        for (auto &d : screens)
            loadLimits(d);
        selected = 0;
        for (size_t i = 0; i < screens.size(); i++)
            if (screens[i].key == old)
                selected = i;
        scanning = false;
        displayEvent("inventory");
        KillTimer(window, 11);
        bool warming = recoveryStep < 3 &&
                       std::any_of(
                           screens.begin(), screens.end(),
                           [](auto &d) { return d.identified && !d.clone && d.range[Light].value < 0; });
        if (screens.empty() || lostHardware || warming ||
            std::any_of(screens.begin(), screens.end(), unhealthy))
            retryInventory();
        else {
            recoveryStep = 0;
            if (message == L"Monitor did not confirm. Checking again…")
                message.clear();
        }
        apply();
    } else {
        if (j.channel == Raw) {
            message = j.actual == j.target ? L"Monitor confirmed VCP" : L"VCP not confirmed";
            paint();
            return;
        }
        auto key = std::make_pair(j.key, j.channel);
        if (!requests.contains(key) || requests.at(key) != j.serial)
            return;
        requests.erase(key);
        for (auto &d : screens)
            if (d.key == j.key) {
                if (j.actual < 0) {
                    message = L"Monitor did not confirm. Checking again…";
                    retryInventory();
                } else if (j.actual != j.target)
                    message = L"Monitor returned " + to_wstring(j.actual) + L"%";
                d.range[j.channel].value = j.channel == Light ? inverseLevel(j.actual, d.midpoint) : j.actual;
            }
    }
    paint();
}
void writeLevel(Display &d, Channel c, int n, unsigned ticket = 0) {
    if (scanning || locked || !d.identified || d.clone || c == Raw || d.range[c].value < 0 ||
        (c == Sdr && d.hdr != Hdr::Active))
        return;
    n = c == Light ? std::clamp(n, d.floor, d.ceiling) : std::clamp(n, 0, 100);
    d.range[c].value = n;
    requests[{d.key, c}] = ++serial;
    Job job{generation, d.key, c, c == Light ? interpolate(n, d.midpoint) : n, serial};
    job.cached = d.range[c];
    job.instance = d.instance;
    accept(job, ticket);
    worker.submit(std::move(job));
}
void adjust(Control control, int n, bool all = false) {
    message.clear();
    if (screens.empty() || locked)
        return;
    if (control == WhiteLevel && !all && !view.linked && screens[selected].range[Sdr].value < 0)
        return;
    if (control == Shade && !paused.empty()) {
        levels.swap(paused);
        paused.clear();
    }
    if (control != Shade && scanning) {
        message = L"Reading displays. Try again shortly.";
        paint();
        return;
    }
    for (auto &d : screens)
        if (all || view.linked || &d == &screens[selected]) {
            if (control == Brightness)
                writeLevel(d, Light, n);
            else if (control == WhiteLevel)
                writeLevel(d, Sdr, n);
            else
                levels[d.key] = std::clamp(n, 0, 75);
        }
    if (control == Shade) {
        remember();
        paused.clear();
        apply();
    }
    paint();
}
void preset(int i, bool all = false) {
    if (locked || scanning || screens.empty())
        return;
    auto index = to_wstring(i);
    for (auto &d : screens)
        if (all || view.linked || &d == &screens[selected]) {
            int shade =
                GetPrivateProfileInt(d.key.c_str(), (L"Shade" + index).c_str(), presets[i][1], ini.c_str());
            int light = GetPrivateProfileInt(d.key.c_str(), (L"Brightness" + index).c_str(), presets[i][0],
                                             ini.c_str());
            levels[d.key] = std::clamp(shade, 0, 75);
            writeLevel(d, Light, light);
        }
    paused.clear();
    if (profile < 0)
        remember();
    apply();
}
void clearShade() {
    for (auto &[key, n] : paused)
        levels[key] = 0;
    paused.clear();
    for (auto &[key, n] : levels)
        n = 0;
    for (auto &[key, n] : savedShade)
        n = 0;
    persist();
    idle = false;
    message.clear();
    shades.clear();
    paint();
}
void pauseShade() {
    if (!paused.empty()) {
        levels.swap(paused);
        paused.clear();
    } else {
        paused = levels;
        levels.clear();
    }
    idle = false;
    apply();
}
int scheduledSlot(SYSTEMTIME t) {
    if (solar) {
        auto now = std::time(nullptr);
        std::tm local{};
        localtime_s(&local, &now);
        int y = t.wYear;
        TIME_ZONE_INFORMATION zone{};
        DWORD state = GetTimeZoneInformation(&zone);
        int offset = -zone.Bias - (state == TIME_ZONE_ID_DAYLIGHT ? zone.DaylightBias : zone.StandardBias);
        auto sun = solarTimes(local.tm_yday, 365 + (y % 4 == 0 && (y % 100 || y % 400 == 0)), lat / 100.,
                              lon / 100., offset);
        if (sun && sun->second < (times[2] * 60 + startMinutes[2])) {
            int m = t.wHour * 60 + t.wMinute;
            return m < sun->first || m >= (times[2] * 60 + startMinutes[2]) ? 2 : m >= sun->second ? 1 : 0;
        }
    }
    return slot(t.wHour, t.wMinute);
}
void updateProfile() {
    if (locked || scanning || !paused.empty())
        return;
    auto app = foregroundApp();
    if (app.empty())
        return;
    int next = int(GetPrivateProfileInt(L"Profiles", app.c_str(), -1, ini.c_str()));
    if (next < 0 || next > 2)
        next = -1;
    if (next == profile)
        return;
    if (profile < 0) {
        persist();
        savedShade = levels;
        savedLight.clear();
        for (auto &d : screens)
            savedLight[d.key] = d.range[Light].value;
    }
    profile = next;
    if (next >= 0)
        preset(next, true);
    else {
        levels = savedShade;
        for (auto &d : screens)
            if (savedLight.contains(d.key) && savedLight[d.key] >= 0)
                writeLevel(d, Light, savedLight[d.key]);
        apply();
    }
}
void tick() {
    if (locked)
        return;
    LASTINPUTINFO input{sizeof(input)};
    bool nowIdle =
        autoIdle && GetLastInputInfo(&input) && GetTickCount() - input.dwTime >= DWORD(idleMinutes) * 60000;
    nowIdle = nowIdle && paused.empty();
    if (idle != nowIdle) {
        idle = nowIdle;
        apply();
    }
    SYSTEMTIME t{};
    GetLocalTime(&t);
    if (scanning || screens.empty() || !paused.empty())
        return;
    if (profiles)
        updateProfile();
    if (profile >= 0)
        return;
    int next = schedule ? scheduledSlot(t) : -1;
    if (schedule && lastSlot != next) {
        lastSlot = next;
        preset(lastSlot, true);
    }
}
void timers() {
    if (refreshSeconds)
        SetTimer(window, 9, std::max(5, refreshSeconds) * 1000, nullptr);
    if (autoIdle || schedule || profiles)
        SetTimer(window, 4, (autoIdle || profiles) ? 1000 : 15000, nullptr);
    else
        KillTimer(window, 4);
}
void refreshView() {
    view.note = message;
    view.white = -1;
    view.hdr = L"Checking HDR";
    if (editing != None)
        view.note = (editing == Shade        ? L"Extra dim (0–75): "
                     : editing == WhiteLevel ? L"SDR brightness (0–100): "
                                             : L"Brightness (0–100): ") +
                    digits + L"_   Enter to apply";
    if (screens.empty()) {
        view.name = scanning ? L"Finding displays…" : L"No display found";
        view.brightness = -1;
        view.shade = 0;
    } else {
        auto &d = screens[selected];
        view.name = (screens.size() > 1 ? to_wstring(selected + 1) + L"   " : L"") + d.name;
        view.brightness = d.range[Light].value;
        view.white = d.range[Sdr].value;
        view.hdr = d.hdr == Hdr::Active        ? L"HDR on"
                   : d.hdr == Hdr::Off         ? L"HDR off"
                   : d.hdr == Hdr::Unsupported ? L"SDR display"
                   : d.hdr == Hdr::Mirrored    ? L"Mirrored"
                                               : L"Checking HDR";
        if (unhealthy(d) && view.note.empty())
            view.note = L"Rechecking display connection…";
        view.shade = levels[d.key];
        if (view.note.empty()) {
            view.note = view.brightness < 0  ? (view.white >= 0 ? L"Windows HDR" : L"Software dimming only")
                        : d.instance.empty() ? L"DDC/CI"
                                             : L"Windows backlight";
            if (d.floor || d.ceiling < 100)
                view.note += L"   ·   " + to_wstring(d.floor) + L"–" + to_wstring(d.ceiling) + L"%";
            if (schedule)
                view.note += L"   ·   Scheduled";
            if (autoIdle)
                view.note += L"   ·   Idle dim";
        }
    }
    if (scanning)
        view.note = L"Reading monitor controls…";
    else if (!requests.empty())
        view.note = L"Adjusting monitor…";
}
void place() {
    NOTIFYICONIDENTIFIER id{sizeof(id), window, 1};
    RECT icon{};
    POINT p{};
    if (SUCCEEDED(Shell_NotifyIconGetRect(&id, &icon)))
        p = {(icon.left + icon.right) / 2, (icon.top + icon.bottom) / 2};
    else
        GetCursorPos(&p);
    auto monitor = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    MONITORINFO m{sizeof(m)};
    GetMonitorInfo(monitor, &m);
    UINT xdpi = 96, ydpi = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &xdpi, &ydpi);
    auto a = m.rcWork;
    scale = std::min(
        {xdpi / 96.f, (a.right - a.left - 12) / float(width), (a.bottom - a.top - 12) / float(height)});
    int w = int(width * scale + .5f), h = int(height * scale + .5f), gap = int(9 * scale);
    int x = std::clamp<int>(p.x - w / 2, a.left + gap, std::max<int>(a.left + gap, a.right - w - gap));
    int y = p.y < (a.top + a.bottom) / 2 ? a.top + gap : a.bottom - h - gap;
    SetWindowPos(window, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}
void openPanel() {
    queueProbe();
    KillTimer(window, 7);

    place();
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    paint();
}
void toggle() {
    if (IsWindowVisible(window))
        ShowWindow(window, SW_HIDE);
    else if (!dismissed || GetTickCount64() - dismissed > 200)
        openPanel();
}
void bindKeys() {
    UINT keys[] = {VK_HOME, VK_UP, VK_DOWN, VK_RIGHT, VK_LEFT};
    for (int i = 0; i < 5; i++) {
        UnregisterHotKey(window, i + 1);
        UINT key =
            GetPrivateProfileInt(L"Hotkeys", (L"Key" + to_wstring(i + 1)).c_str(), keys[i], ini.c_str());
        UINT modifiers = GetPrivateProfileInt(L"Hotkeys", (L"Modifiers" + to_wstring(i + 1)).c_str(),
                                              MOD_CONTROL | MOD_ALT, ini.c_str());
        if (shortcuts && key &&
            (key > 254 || modifiers > 15 || !RegisterHotKey(window, i + 1, modifiers | MOD_NOREPEAT, key)))
            message = L"Some shortcuts are already in use";
    }
}
void stopWheel();
void menu(bool devices) {
    HMENU root = CreatePopupMenu();
    auto add = [&](int id, const wstring &title, bool checked = false, bool enabled = true) {
        AppendMenu(root, MF_STRING | (checked ? MF_CHECKED : 0) | (enabled ? 0 : MF_GRAYED), id,
                   title.c_str());
    };
    auto sep = [&] { AppendMenu(root, MF_SEPARATOR, 0, nullptr); };
    if (devices) {
        for (size_t i = 0; i < screens.size(); i++)
            add(100 + int(i), to_wstring(i + 1) + L"   " + screens[i].name, i == selected);
        sep();
        add(2, L"Refresh displays");
    } else {
        add(1, L"Open Dimmer");
        add(2, L"Refresh displays");
        add(3, L"Include taskbar", includeBar);
        add(37, L"Scroll over tray icon", wheelEnabled);
        add(12, L"Global keyboard shortcuts", shortcuts);
        add(4, L"Dim after " + to_wstring(idleMinutes) + L" min idle", autoIdle);
        add(36, theme == 0   ? L"Theme: Windows → Light"
                : theme == 1 ? L"Theme: Light → Dark"
                             : L"Theme: Dark → Windows");
        add(30, L"Start with Windows", startsWithWindows());
        add(31, L"Warm tint", shades.tint != 0);
        if (!screens.empty() && screens[selected].range[Sdr].value >= 0) {
            auto n = to_wstring(screens[selected].range[Sdr].value);
            add(34, L"SDR brightness −5 (" + n + L"%)");
            add(35, L"SDR brightness +5");
        }
        add(32, L"Windows HDR and SDR brightness…");
        if (!screens.empty() && screens[selected].identified && !screens[selected].clone &&
            screens[selected].instance.empty()) {
            auto &display = screens[selected];
            if (display.feature > 0) {
                auto custom = CreatePopupMenu();
                for (int i = 0; i <= 10; ++i)
                    AppendMenu(custom, MF_STRING, 60 + i,
                               to_wstring((i * display.featureMax + 5) / 10).c_str());
                auto title = L"Custom VCP " + to_wstring(display.feature);
                AppendMenu(root, MF_POPUP, UINT_PTR(custom), title.c_str());
            }
            auto audio = CreatePopupMenu();
            for (int i = 0; i <= 10; i++)
                AppendMenu(audio, MF_STRING, 40 + i, (to_wstring(i * 10) + L"%").c_str());
            AppendMenu(root, MF_POPUP, UINT_PTR(audio), L"Monitor volume (DDC/CI)");
            add(33, L"Power off selected monitor (DDC/CI)");
        }
        add(5, L"Schedule presets on all displays", schedule);
        HMENU saveMenu = CreatePopupMenu();
        for (int i = 0; i < 3; i++) {
            wstring title = i == 0 ? L"Day" : i == 1 ? L"Evening" : L"Night";
            title += L"   " + to_wstring(times[i]) + L":" + (startMinutes[i] < 10 ? L"0" : L"") +
                     to_wstring(startMinutes[i]);
            AppendMenu(saveMenu, MF_STRING, 20 + i, title.c_str());
        }
        AppendMenu(root, MF_POPUP | (screens.empty() ? MF_GRAYED : 0), UINT_PTR(saveMenu),
                   L"Save current levels as");
        if (!screens.empty() && screens[selected].range[Light].value >= 0) {
            auto &d = screens[selected];
            HMENU limits = CreatePopupMenu();
            AppendMenu(limits, MF_STRING, 13, L"Use current brightness as minimum");
            AppendMenu(limits, MF_STRING, 14, L"Use current brightness as maximum");
            AppendMenu(limits, MF_STRING, 15, L"Reset to 0–100%");
            wstring title = L"Display limits   " + to_wstring(d.floor) + L"–" + to_wstring(d.ceiling) + L"%";
            AppendMenu(root, MF_POPUP, UINT_PTR(limits), title.c_str());
        }
        if (!screens.empty() && screens[selected].range[Contrast].value >= 0) {
            auto n = to_wstring(screens[selected].range[Contrast].value);
            add(6, L"Contrast −5  (" + n + L"%)");
            add(7, L"Contrast +5");
        }
        sep();
        add(8, L"Pause / resume dimming");
        add(9, L"Clear dimming");
        add(10, L"Turn displays off");
        sep();
        add(11, L"Exit Dimmer");
    }
    POINT p;
    GetCursorPos(&p);
    menuOpen = true;
    SetForegroundWindow(window);
    unsigned menuGeneration = generation;
    int id = TrackPopupMenu(root, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, window, nullptr);
    DestroyMenu(root);
    menuOpen = false;
    PostMessage(window, WM_NULL, 0, 0);
    message.clear();
    if ((menuGeneration != generation || locked) && id != 11 && id != 9)
        return;
    if (id >= 100 && size_t(id - 100) < screens.size()) {
        selected = id - 100;
        preferredDisplay = screens[selected].key;
    }
    if (id >= 20 && id <= 22 && !screens.empty()) {
        int i = id - 20;
        auto &d = screens[selected];
        if (d.range[Light].value >= 0)
            presets[i][0] = d.range[Light].value;
        presets[i][1] = levels[d.key];
        save((L"Brightness" + to_wstring(i)).c_str(), presets[i][0]);
        save((L"Shade" + to_wstring(i)).c_str(), presets[i][1]);
        message = L"Preset saved";
    }
    if ((id == 33 || (id >= 40 && id <= 50) || (id >= 60 && id <= 70)) && !screens.empty() && !locked &&
        !scanning) {
        auto &d = screens[selected];
        if (d.identified && !d.clone && d.instance.empty()) {
            Job job{generation, d.key, Raw, id == 33 ? 5 : (id - 40) * 10, ++serial};
            job.code = id == 33 ? 0xd6 : 0x62;
            if (id >= 60) {
                if (!d.feature)
                    return;
                job.code = BYTE(d.feature);
                job.target = ((id - 60) * d.featureMax + 5) / 10;
            }
            worker.submit(std::move(job));
        }
    }
    switch (id) {
    case 36:
        theme = (theme + 1) % 3;
        save(L"Theme", theme);
        updateTheme();
        break;
    case 37:
        wheelEnabled = !wheelEnabled;
        save(L"Scroll", wheelEnabled);
        if (!wheelEnabled)
            stopWheel();
        break;
    case 30:
        if (!toggleStartup())
            message = L"Startup entry unchanged";
        break;
    case 31:
        shades.tint = shades.tint ? 0 : RGB(60, 19, 0);
        save(L"Tint", shades.tint);
        apply();
        break;
    case 34:
    case 35:
        if (!screens.empty()) {
            auto &d = screens[selected];
            writeLevel(d, Sdr, d.range[Sdr].value + (id == 34 ? -5 : 5));
        }
        break;
    case 32:
        ShellExecute(window, L"open", L"ms-settings:display", nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case 1:
        openPanel();
        break;
    case 2:
        rescan();
        break;
    case 3:
        includeBar = !includeBar;
        save(L"IncludeTaskbar", includeBar);
        apply();
        break;
    case 4:
        autoIdle = !autoIdle;
        save(L"Idle", autoIdle);
        timers();
        tick();
        break;
    case 5:
        schedule = !schedule;
        save(L"Schedule", schedule);
        lastSlot = -1;
        timers();
        tick();
        break;
    case 6:
    case 7:
        if (!screens.empty()) {
            auto &d = screens[selected];
            writeLevel(d, Contrast, d.range[Contrast].value + (id == 6 ? -5 : 5));
        }
        break;
    case 8:
        pauseShade();
        break;
    case 9:
        clearShade();
        break;
    case 10:
        ShowWindow(window, SW_HIDE);
        PostMessage(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2);
        break;
    case 13:
    case 14:
    case 15:
        limit(id);
        break;
    case 12:
        shortcuts = !shortcuts;
        save(L"Shortcuts", shortcuts);
        bindKeys();
        break;
    case 11:
        PostMessage(window, WM_CLOSE, 0, 0);
        break;
    }
    paint();
}

void activate(Control c) {
    switch (c) {
    case Device:
        menu(true);
        break;
    case Menu:
        menu(false);
        break;
    case Link:
        view.linked = !view.linked;
        save(L"Link", view.linked);
        paint();
        break;
    case Clear:
        clearShade();
        break;
    case Day:
    case Evening:
    case Night:
        preset(c - Day);
        break;
    default:
        break;
    }
}
void step(Control c, int delta) {
    if (screens.empty())
        return;
    auto &d = screens[selected];
    int n =
        c == Shade ? (paused.empty() ? levels : paused)[d.key] : d.range[c == WhiteLevel ? Sdr : Light].value;
    if (n >= 0)
        adjust(c, n + delta);
}
HICON icon() {
    Bitmap image(32, 32, PixelFormat32bppARGB);
    Graphics g(&image);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.Clear(Color(0, 0, 0, 0));
    g.ScaleTransform(1.25f, 1.25f);
    sun(g, 13, 13, amber);
    HICON h{};
    image.GetHICON(&h);
    return h;
}
bool registerTray() {
    tray.hWnd = window;
    tray.uID = 1;
    tray.uCallbackMessage = trayEvent;
    tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    wcscpy_s(tray.szTip, L"Dimmer · Brightness and extra dim");
    if (!Shell_NotifyIcon(NIM_ADD, &tray))
        return false;
    tray.uVersion = NOTIFYICON_VERSION_4;
    return Shell_NotifyIcon(NIM_SETVERSION, &tray);
}
// Only subscribe while the pointer is over our tray rectangle. Explorer owns the
// icon, so ordinary WM_MOUSEWHEEL notifications go to Explorer, not this window.
RECT wheelRect{};
bool wheelActive = false;
int wheelRemainder = 0;
void stopWheel() {
    if (!wheelActive)
        return;
    RAWINPUTDEVICE mouse{1, 2, RIDEV_REMOVE, nullptr};
    RegisterRawInputDevices(&mouse, 1, sizeof(mouse));
    KillTimer(window, 6);
    wheelActive = false;
    wheelRemainder = 0;
}
bool onIcon() {
    POINT cursor{};
    return GetCursorPos(&cursor) && PtInRect(&wheelRect, cursor);
}
void watchWheel() {
    if (!wheelEnabled || wheelActive || locked)
        return;
    NOTIFYICONIDENTIFIER id{sizeof(id), window, 1};
    if (FAILED(Shell_NotifyIconGetRect(&id, &wheelRect)) || !onIcon())
        return;
    RAWINPUTDEVICE mouse{1, 2, RIDEV_INPUTSINK, window};
    wheelActive = RegisterRawInputDevices(&mouse, 1, sizeof(mouse)) != FALSE;
    if (wheelActive)
        SetTimer(window, 6, 150, nullptr);
}
void wheelInput(LPARAM lp) {
    if (!wheelActive || !onIcon()) {
        stopWheel();
        return;
    }
    RAWINPUT input{};
    UINT bytes = sizeof(input);
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &input, &bytes, sizeof(RAWINPUTHEADER)) ==
            UINT(-1) ||
        input.header.dwType != RIM_TYPEMOUSE || !(input.data.mouse.usButtonFlags & RI_MOUSE_WHEEL))
        return;
    wheelRemainder += short(input.data.mouse.usButtonData);
    int steps = wheelRemainder / WHEEL_DELTA;
    wheelRemainder %= WHEEL_DELTA;
    if (steps)
        step((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? Shade : Brightness, stepSize * steps);
}
void CALLBACK shellEvent(HWINEVENTHOOK, DWORD event, HWND h, LONG object, LONG, DWORD, DWORD) {
    if (!h || shades.windows.empty() || !includeBar || object != OBJID_WINDOW)
        return;
    if (event != EVENT_SYSTEM_FOREGROUND && h != GetDesktopWindow()) {
        wchar_t name[64]{};
        GetClassName(h, name, 64);
        if (wcscmp(name, L"Shell_TrayWnd") && wcscmp(name, L"Shell_SecondaryTrayWnd"))
            return;
    }
    PostMessage(window, repair, 0, 0);
}
LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (restartMsg && msg == restartMsg) {
        if (!registerTray())
            SetTimer(h, 5, 2000, nullptr);
        SetTimer(h, 2, 450, nullptr);
        return 0;
    }
    int x = int(short(LOWORD(lp)) / scale), y = int(short(HIWORD(lp)) / scale);
    switch (msg) {
    case cli::resultMessage:
        return receiptState(unsigned(wp));
    case WM_COPYDATA: {
        auto data = reinterpret_cast<const COPYDATASTRUCT *>(lp);
        if (!data || data->dwData != cli::protocol || data->cbData != sizeof(cli::Command) || !data->lpData)
            return 0;
        cli::Command c;
        memcpy(&c, data->lpData, sizeof c);
        if (!cli::valid(c) || c.action == cli::List || locked ||
            (c.action == cli::Vcp && !allowRawVcp))
            return 0;
        std::erase_if(receipts, [](auto &entry) { return entry.second.expires <= GetTickCount64(); });
        if (receipts.size() >= 256 && c.action != cli::Clear)
            return 0;
        if (++ticketNumber < 2)
            ticketNumber = 2;
        unsigned ticket = ticketNumber;
        bool changed = c.action == cli::Show || c.action == cli::Clear;
        if (c.action == cli::Clear)
            clearShade();
        if (!changed) {
            if (scanning)
                return 0;
            int target = c.monitor;
            if (*c.id) {
                for (size_t i = 0; i < screens.size(); ++i) {
                    if (!StrStrIW(screens[i].key.c_str(), c.id))
                        continue;
                    if (target)
                        return 0;
                    target = int(i + 1);
                }
                if (!target)
                    return 0;
            }
            for (size_t i = 0; i < screens.size(); ++i) {
                if (target && target != int(i + 1))
                    continue;
                auto &d = screens[i];
                if (c.action == cli::Dim) {
                    if (!paused.empty())
                        levels.swap(paused);
                    paused.clear();
                    levels[d.key] = c.value;
                } else if (c.action == cli::Vcp) {
                    if (!d.identified || d.clone || !d.instance.empty())
                        continue;
                    Job job{generation, d.key, Raw, c.value, ++serial};
                    job.code = BYTE(c.code);
                    accept(job, ticket);
                    worker.submit(std::move(job));
                } else {
                    if (d.range[Light].value < 0)
                        continue;
                    writeLevel(d, Light, c.value + (c.action == cli::Offset ? d.range[Light].value : 0),
                               ticket);
                }
                if (target && (c.panel || c.overlay)) {
                    selected = i;
                    preferredDisplay = d.key;
                }
                changed = true;
            }
            if (c.action == cli::Dim && changed) {
                remember();
                apply();
            }
        }
        if (changed && c.panel)
            openPanel();
        else if (changed && c.overlay && !IsWindowVisible(h)) {
            place();
            ShowWindow(h, SW_SHOWNOACTIVATE);
            SetTimer(h, 7, 1800, nullptr);
        }
        paint();
        return receipts.contains(ticket) ? ticket : unsigned(changed);
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        if (r.right && r.bottom) {
            Bitmap bitmap(r.right, r.bottom);
            {
                Graphics buffer(&bitmap);
                refreshView();
                render(buffer, view, scale);
            }
            Graphics screen(dc);
            screen.DrawImage(&bitmap, 0, 0, r.right, r.bottom);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE)
            endEntry();
        if (LOWORD(wp) == WA_INACTIVE && !menuOpen && IsWindowVisible(h)) {
            SetTimer(h, 3, 120, nullptr);
            dismissed = GetTickCount64();
            ShowWindow(h, SW_HIDE);
        }
        return 0;
    case WM_MOUSEMOVE: {
        Control c = hit(x, y);
        if (c != view.hover) {
            view.hover = c;
            paint();
        }
        TRACKMOUSEEVENT e{sizeof(e), TME_LEAVE, h, 0};
        TrackMouseEvent(&e);
        if (dragging != None)
            adjust(dragging, sliderValue(x, dragging == Shade ? 75 : 100));
        return 0;
    }
    case WM_MOUSELEAVE:
        view.hover = None;
        paint();
        return 0;
    case WM_LBUTTONDOWN: {
        endEntry();
        auto c = hit(x, y);
        view.focus = None;
        if (c == Brightness || c == Shade || c == WhiteLevel) {
            if (screens.empty() ||
                (c != Shade && screens[selected].range[c == WhiteLevel ? Sdr : Light].value < 0))
                return 0;
            if (x >= 250 && y < boxes[c].y + 28) {
                editing = c;
                view.focus = c;
                paint();
                return 0;
            }
            dragging = c;
            SetCapture(h);
            adjust(c, sliderValue(x, c == Shade ? 75 : 100));
        } else
            activate(c);
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        dragging = None;
        if (GetCapture() == h)
            ReleaseCapture();
        return 0;
    case WM_MOUSEWHEEL:
        step(view.hover == Shade        ? Shade
             : view.hover == WhiteLevel ? WhiteLevel
                                        : Brightness,
             GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 5 : -5);
        return 0;
    case WM_KEYDOWN:
        if (wp >= VK_NUMPAD0 && wp <= VK_NUMPAD9)
            wp = wp - VK_NUMPAD0 + '0';
        if ((view.focus == Brightness || view.focus == Shade || view.focus == WhiteLevel) && wp >= '0' &&
            wp <= '9') {
            editing = view.focus;
            if (digits.size() < 3)
                digits += wchar_t(wp);
            paint();
            return 0;
        }
        if (editing != None) {
            if (wp == VK_BACK) {
                if (!digits.empty())
                    digits.pop_back();
                paint();
                return 0;
            }
            if (wp == VK_RETURN && !digits.empty()) {
                int value = _wtoi(digits.c_str());
                auto control = editing;
                endEntry();
                if (value > (control == Shade ? 75 : 100))
                    message = L"Outside the allowed range";
                else
                    adjust(control, value);
            } else
                endEntry();
            paint();
            if (wp != VK_TAB)
                return 0;
        }
        if (wp == VK_ESCAPE)
            ShowWindow(h, SW_HIDE);
        if (wp == VK_TAB) {
            int i = view.focus + (GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
            view.focus = Control(i < 1 ? Count - 1 : i >= Count ? 1 : i);
            paint();
        }
        if (wp == VK_RETURN || wp == VK_SPACE)
            activate(view.focus);
        if (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP || wp == VK_DOWN)
            step(view.focus == Shade        ? Shade
                 : view.focus == WhiteLevel ? WhiteLevel
                                            : Brightness,
                 wp == VK_LEFT || wp == VK_DOWN ? -5 : 5);
        return 0;
    case WM_HOTKEY:
        if (wp == 1)
            clearShade();
        else if (wp >= 2 && wp <= 5 && !locked && !scanning) {
            wchar_t target[256]{};
            GetPrivateProfileString(L"Hotkeys", (L"Target" + to_wstring(wp)).c_str(), L"", target, 256,
                                    ini.c_str());
            auto control = wp >= 4 ? Shade : Brightness;
            int delta = wp == 2 || wp == 4 ? stepSize : -stepSize;
            if (!*target)
                step(control, delta);
            else {
                for (auto &d : screens)
                    if (!wcscmp(target, L"*") || !_wcsicmp(target, d.key.c_str())) {
                        if (control == Brightness)
                            writeLevel(d, Light, d.range[Light].value + delta);
                        else {
                            if (!paused.empty())
                                levels.swap(paused);
                            levels[d.key] = std::clamp(levels[d.key] + delta, 0, 75);
                            paused.clear();
                            remember();
                        }
                    }
                if (control == Shade)
                    apply();
                paint();
            }
        }
        return 0;
    case WM_INPUT:
        wheelInput(lp);
        return DefWindowProc(h, msg, wp, lp);
    case trayEvent:
        switch (LOWORD(lp)) {
        case WM_MOUSEMOVE:
            watchWheel();
            break;
        case NIN_SELECT:
        case NIN_KEYSELECT:
            toggle();
            break;
        case WM_CONTEXTMENU:
            menu(false);
            break;
        case WM_MBUTTONUP:
            pauseShade();
            break;
        }
        return 0;
    case hardwareDone: {
        for (auto &job : worker.take())
            complete(job);
        return 0;
    }
    case WM_DEVICECHANGE:
        if (wp != DBT_DEVNODES_CHANGED && wp != DBT_DEVICEARRIVAL && wp != DBT_DEVICEREMOVECOMPLETE)
            return TRUE;
        [[fallthrough]];
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
        if (msg == WM_SETTINGCHANGE && window)
            updateTheme();
        if (msg == WM_SETTINGCHANGE && wp != SPI_SETWORKAREA) {
            if (window)
                SetTimer(h, 12, 600, nullptr);
            return 0;
        }
        if (window) {
            invalidateInventory();
            SetTimer(h, 2, 400, nullptr);
        }
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMSUSPEND)
            invalidateInventory();
        if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND)
            SetTimer(h, 2, 750, nullptr);
        return TRUE;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK) {
            locked = true;
            invalidateInventory();
            stopWheel();
            shades.clear();
            ShowWindow(h, SW_HIDE);
        }
        if (wp == WTS_SESSION_UNLOCK) {
            locked = false;
            rescan();
        }
        return 0;
    case repair:
        SetTimer(h, 3, 120, nullptr);
        return 0;
    case WM_TIMER:
        if (wp != 4 && wp != 6 && wp != 9 && wp != 10)
            KillTimer(h, wp);
        if (wp == 10 || wp == 12)
            queueProbe();
        if (wp == 11 && !locked) {
            if (scanning || !requests.empty() || dragging != None || menuOpen)
                SetTimer(h, 11, 1500, nullptr);
            else
                rescan();
        }
        if (wp == 9 && !locked && !scanning && requests.empty() && dragging == None && !menuOpen)
            rescan();
        if (wp == 8)
            persist();
        if (wp == 7 && GetForegroundWindow() != h)
            ShowWindow(h, SW_HIDE);
        if (wp == 6 && !onIcon())
            stopWheel();
        if (wp == 2) {
            rescan();
            if (IsWindowVisible(h))
                place();
        }
        if (wp == 3 && includeBar && shades.behindBar())
            apply();
        if (wp == 4)
            tick();
        if (wp == 5 && !registerTray()) {
            clearShade();
            PostQuitMessage(1);
        }
        return 0;
    case WM_ENDSESSION:
        if (!wp)
            return 0;
        persist();
        [[fallthrough]];
    case WM_CLOSE:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}

int check(bool overlay, bool verifyBacklight) {
    std::ofstream out("Dimmer-check.txt");
    int errors = 0;
    auto expect = [&](bool ok, const char *name) {
        out << (ok ? "PASS " : "FAIL ") << name << "\n";
        if (!ok)
            errors++;
    };
    Range r{10, 210, 50};
    expect(r.raw(50) == 110 && r.percent(110) == 50 && r.raw(-1) == 10 && r.raw(112) == 210 &&
               Range{}.percent(0) == -1,
           "DDC range conversion");
    expect(slot(0) == 2 && slot(7) == 0 && slot(17) == 0 && slot(18) == 1 && slot(22) == 2,
           "schedule boundaries");
    times[1] = 7;
    startMinutes[0] = 30;
    startMinutes[1] = 45;
    expect(orderedTimes() && slot(7, 29) == 2 && slot(7, 30) == 0 && slot(7, 45) == 1, "same hour schedule");
    startMinutes[1] = 29;
    expect(!orderedTimes(), "reversed schedule");
    times[1] = 18;
    startMinutes[0] = startMinutes[1] = 0;
    Job first{generation, L"fake", Raw, 12}, second = first;
    accept(first, 99);
    accept(second, 99);
    first.actual = 12;
    complete(first);
    expect(receiptState(99) == 0, "CLI waits for all readbacks");
    second.actual = 11;
    complete(second);
    expect(receiptState(99) == 2, "CLI rejects mismatch");
    accept(first, 100);
    complete(first);
    expect(receiptState(100) == 1, "CLI confirms readback");
    accept(first, 101);
    cancelPending();
    expect(receiptState(101) == 2, "rescan settles pending receipt");
    Display mock{};
    mock.key = L"mock-A";
    mock.identified = true;
    mock.hdr = Hdr::Active;
    mock.range[Sdr].value = 25;
    screens = {mock};
    expect(!unhealthy(mock) && probeMatches(screens, {mock}), "healthy HDR identity");
    Job probe{generation, {}};
    probe.probe = true;
    probe.serial = serial;
    probe.result = {mock};
    probe.result[0].hdr = Hdr::Unknown;
    probe.result[0].range[Sdr].value = -1;
    complete(probe);
    expect(unhealthy(screens.front()) && recoveryStep == 1, "temporary HDR failure schedules recovery");
    probe.result[0] = mock;
    complete(probe);
    refreshView();
    expect(view.white == 25 && view.hdr == L"HDR on", "HDR restored without restart");
    mock.key = L"mock-B";
    expect(!probeMatches(screens, {mock}) && !probeMatches(screens, {}),
           "removed or replaced monitor invalidates inventory");
    probe.result[0].hdr = Hdr::Off;
    probe.result[0].range[Sdr].value = -1;
    complete(probe);
    refreshView();
    expect(view.white == -1 && view.hdr == L"HDR off" && !unhealthy(screens[0]),
           "HDR off distinct from transient failure");
    KillTimer(window, 11);
    recoveryStep = 0;
    screens.clear();
    levels.clear();
    message.clear();
    expect(sliderValue(-30, 75) == 0 && sliderValue(336, 75) == 75 && sliderValue(600, 100) == 100 &&
               hit(20, 351) == Day && hit(20, 215) == WhiteLevel,
           "panel mapping");
    wchar_t exe[] = L"DimmerNative", all[] = L"--All", offset[] = L"--Offset=-10", invalid[] = L"--Dim=76";
    wchar_t *validArgs[] = {exe, all, offset}, *invalidArgs[] = {exe, all, invalid};
    auto parsed = cli::parse(3, validArgs);
    expect(parsed && parsed->action == cli::Offset && parsed->value == -10 && !cli::parse(3, invalidArgs) &&
               !cli::parse(2, validArgs),
           "command validation");
    wchar_t id[] = L"--MonitorID=UID123", vcp[] = L"--VCP=0xD6:5", panel[] = L"--Panel",
            bad[] = L"--VCP=256:1";
    wchar_t *vargs[] = {exe, id, vcp, panel}, *bargs[] = {exe, id, bad}, *dup[] = {exe, all, id, vcp};
    auto v = cli::parse(4, vargs);
    expect(v && v->code == 214 && v->value == 5 && v->panel && !cli::parse(3, bargs) && !cli::parse(4, dup),
           "VCP syntax and selector conflicts");
    auto sun = solarTimes(79, 365, 0, 0, 0);
    expect(sun && abs(sun->first - 364) < 5 && abs(sun->second - 1091) < 5 && !solarTimes(171, 365, 85, 0, 0),
           "solar equinox and polar day");
    bool curve = true;
    for (int mid = 1; mid < 100; ++mid)
        for (int n = 0; n <= 100; ++n) {
            auto raw = interpolate(n, mid);
            curve &= raw >= 0 && raw <= 100 && (!n || raw >= interpolate(n - 1, mid)) &&
                     abs(interpolate(inverseLevel(raw, mid), mid) - raw) <= 1;
        }
    expect(curve && interpolate(50, 35) == 35 && inverseLevel(-1, 35) == -1, "calibration curves");
    Worker pending;
    pending.submit({1, L"test", Light, 5});
    pending.cancel(2);
    expect(pending.take().empty() && !SendMessage(window, hardwareDone, 0, 123), "empty completion message");
    screens.resize(2);
    screens[0].key = L"DISPLAY\\UID111";
    screens[1].key = L"DISPLAY\\UID112";
    cli::Command cmd{cli::Dim};
    COPYDATASTRUCT packet{cli::protocol, sizeof cmd, &cmd};
    auto deliver = [&] { return SendMessage(window, WM_COPYDATA, 0, LPARAM(&packet)); };
    cmd = {cli::Vcp, 1, 5, 0xd6};
    screens[0].identified = true;
    expect(!deliver() && receipts.empty(), "raw monitor commands require explicit opt-in");
    cmd = {cli::Dim};
    packet.dwData = 0;
    expect(!deliver(), "reject unknown IPC protocol");
    packet.dwData = cli::protocol;
    cmd.id[255] = L'x';
    expect(!deliver(), "reject malformed monitor selector");
    cmd.id[255] = 0;
    wcscpy_s(cmd.id, 256, L"UID11");
    expect(!deliver(), "reject ambiguous ID");
    wcscpy_s(cmd.id, 256, L"uid112");
    expect(deliver() && levels.size() == 1 && levels.contains(screens[1].key),
           "unique partial ID targets one display");
    KillTimer(window, 8);
    view.focus = Shade;
    SendMessage(window, WM_KEYDOWN, '7', 0);
    SendMessage(window, WM_KEYDOWN, '6', 0);
    SendMessage(window, WM_KEYDOWN, VK_RETURN, 0);
    expect(editing == None && levels.size() == 1, "reject excessive keyboard shade");
    SendMessage(window, WM_KEYDOWN, '0', 0);
    SendMessage(window, WM_KEYDOWN, VK_RETURN, 0);
    expect(levels.contains(screens[0].key) && levels[screens[0].key] == 0, "numeric shade entry");
    view.focus = None;
    KillTimer(window, 8);
    packet.cbData--;
    expect(!deliver(), "reject truncated IPC");
    packet.cbData++;
    locked = true;
    expect(!deliver(), "reject commands during lock");
    locked = false;
    wchar_t testDir[MAX_PATH]{};
    GetCurrentDirectory(MAX_PATH, testDir);
    ini = wstring(testDir) + L"\\Dimmer-test-" + to_wstring(GetCurrentProcessId()) + L".ini";
    levels[screens[1].key] = 37;
    persist();
    levels.clear();
    loadLimits(screens[1]);
    expect(levels[screens[1].key] == 37, "per-display shade round trip");
    levels.clear();
    paused = {{screens[0].key, 5}, {screens[1].key, 0}};
    WritePrivateProfileString(L"Hotkeys", L"Target5", screens[0].key.c_str(), ini.c_str());
    SendMessage(window, WM_HOTKEY, 5, 0);
    expect(paused.empty() && levels.size() == 2 && levels[screens[0].key] == 0,
           "targeted hotkey retains paused peers");
    KillTimer(window, 8);
    levels.clear();
    paused = {{screens[0].key, 5}, {screens[1].key, 0}};
    step(Shade, -5);
    expect(paused.empty() && levels.size() == 2 && levels[screens[0].key] == 0,
           "shade step restores paused peers");
    KillTimer(window, 8);
    levels.clear();

    // Use a fresh synthetic executable directory, never the live app's portable file.
    auto dir = std::filesystem::path(testDir) / (L"portable-" + to_wstring(GetCurrentProcessId()) +
                                                 L"-" + to_wstring(GetTickCount64()));
    auto portable = (dir / L"DimmerNative.ini").wstring();
    auto testExe = (dir / L"DimmerNative.exe").wstring();
    if (CreateDirectoryW(dir.c_str(), nullptr)) {
        settingsPath(false, testExe);
        expect(ini != portable && !ini.empty(), "missing portable INI selects user settings");
        ini = portable;
        save(L"Minute0", 99);
        save(L"Hour2", 24);
        save(L"IdleMinutes", 0);
        preferences(testExe);
        expect(ini == portable && startMinutes[0] == 59 && times[2] == 23 && idleMinutes == 1,
               "portable INI takes precedence and clamps invalid values");
        save(L"Hour1", 3);
        preferences(testExe);
        expect(boundary(0) == 420 && boundary(1) == 1080 && boundary(2) == 1320,
               "reversed INI schedule resets hours and minutes");
        idleMinutes = 5;
    } else {
        expect(false, "create isolated portable test directory");
    }
    ini.clear();
    Wmi wmi;
    std::atomic<unsigned> current{2};
    expect(change(wmi, Job{1, L"test"}, &current) == -1, "cancel stale write before hardware access");
    screens = scan(wmi);
    expect(!screens.empty(), "monitor inventory");
    for (auto &d : screens) {
        out << (d.instance.empty() ? "DDC / software" : "WMI") << " brightness=" << d.range[Light].value
            << " DDC_error=" << d.range[Light].error << " cloned=" << d.clone << " SDR=" << d.range[Sdr].value
            << " contrast=" << d.range[Contrast].value << " dimensions=" << d.bounds.right - d.bounds.left
            << "x" << d.bounds.bottom - d.bounds.top << "\n";
    }
    auto beforeCount = screens.size();
    Worker reader;
    reader.start(window);
    reader.submit({1, {}});
    reader.cancel(2);
    reader.submit({3, {}});
    auto deadline = GetTickCount64() + 15000;
    bool delivered = false;
    while (!delivered && GetTickCount64() < deadline) {
        MSG m{};
        if (PeekMessage(&m, window, hardwareDone, hardwareDone, PM_REMOVE)) {
            for (auto &j : reader.take())
                if (j.generation == 3)
                    delivered = j.result.size() == beforeCount;
        } else
            Sleep(10);
    }
    reader.stop();
    expect(delivered, "worker cancel, rescan, completion and stop");
    auto live = displays();
    for (auto &display : live)
        display.range[Sdr].value = sdrLevel(display);
    expect(probeMatches(screens, live), "monitor probe identity after rescan");
    if (verifyBacklight) {
        bool tested = false;
        for (auto &d : screens)
            if (!d.instance.empty() && d.range[Light].value >= 0) {
                int before = d.range[Light].value;
                Job test{1, d.key, Light, before};
                test.instance = d.instance;
                expect(change(wmi, test) == before, "WMI write current value and read back");
                tested = true;
            }
        expect(tested, "internal backlight present");
    }
    updateTheme();
    refreshView();
    Bitmap bmp(width, height);
    {
        Graphics g(&bmp);
        render(g, view, 1);
    }
    CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
    expect(bmp.Save(L"Dimmer-panel.png", &png, nullptr) == Ok, "render production panel");
    Bitmap alternate(width, height);
    {
        Graphics g(&alternate);
        auto other = view;
        other.light = !view.light;
        render(g, other, 1);
    }
    expect(alternate.Save(L"Dimmer-alternate.png", &png, nullptr) == Ok, "render alternate theme");
    if (overlay) {
        if (shades.transparentTest)
            out << "Transparent test only. No visible shade.\n";
        expect(registerTray(), "tray registration");
        NOTIFYICONIDENTIFIER id{sizeof(id), window, 1};
        RECT rect{};
        expect(SUCCEEDED(Shell_NotifyIconGetRect(&id, &rect)), "Explorer icon rectangle");
        auto foreground = GetForegroundWindow();
        HWND primaryBar = FindWindow(L"Shell_TrayWnd", nullptr);
        RECT bounds{};
        GetWindowRect(primaryBar, &bounds);
        POINT center{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
        HWND beforeHit = GetAncestor(WindowFromPoint(center), GA_ROOT);
        adjust(Shade, 2, true);
        DwmFlush();
        expect(shades.windows.size() == screens.size(), "one shade per screen");
        for (auto &d : screens) {
            HWND h = shades.windows[d.key];
            RECT area{};
            BYTE alpha{};
            expect(GetLayeredWindowAttributes(h, nullptr, &alpha, nullptr) &&
                       alpha == (shades.transparentTest ? 0 : 5),
                   "layer alpha");
            constexpr DWORD flags = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
            expect(h && GetWindowRect(h, &area) && EqualRect(&area, &d.bounds) &&
                       (GetWindowLong(h, GWL_EXSTYLE) & flags) == flags,
                   "full monitor and passive styles");
        }
        expect(!taskbars().empty() && !shades.behindBar(), "shade above taskbar");
        if (auto bar = FindWindow(L"Shell_TrayWnd", nullptr)) {
            if (beforeHit == bar)
                expect(GetAncestor(WindowFromPoint(center), GA_ROOT) == bar,
                       "taskbar hit test through shade");
            else
                out << "SKIP taskbar hit test (taskbar not reachable before shade)\n";
            // Reproduce the ordering failure by lowering only our own temporary windows.
            for (auto &[key, layer] : shades.windows)
                SetWindowPos(layer, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            expect(shades.behindBar(), "reproduced taskbar above shade");
            SendMessage(window, WM_TIMER, 3, 0);
            expect(!shades.behindBar(), "recovered taskbar coverage");
        }
        expect(foreground == GetForegroundWindow(), "foreground preserved");
        includeBar = false;
        apply();
        for (auto &d : screens) {
            RECT area{};
            expect(GetWindowRect(shades.windows[d.key], &area) && EqualRect(&area, &d.work),
                   "exclude taskbar work area");
        }
        clearShade();
        expect(shades.windows.empty(), "clear shades");
        Shell_NotifyIcon(NIM_DELETE, &tray);
    }
    return errors ? 1 : 0;
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    // Resolve dynamically loaded Windows components only from System32.
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32))
        return 1;
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv)
        return 1;
    wstring command = argc > 1 ? argv[1] : L"";
    bool standalone =
        argc == 1 ||
        (argc == 2 && (command == L"--tray" || command == L"--check" || command == L"--check-transparent" ||
                       command == L"--check-overlay" || command == L"--check-backlight"));
    auto request = cli::parse(argc, argv);
    LocalFree(argv);
    if (request && request->action == cli::List) {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (!GetStdHandle(STD_OUTPUT_HANDLE))
            AttachConsole(ATTACH_PARENT_PROCESS);
        HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
        unsigned i = 0;
        settingsPath();
        auto inventory = displays();
        sortDisplays(inventory);
        for (auto &d : inventory) {
            wstring line = to_wstring(++i) + L"\t" + d.key + L"\t" + d.name + L"\r\n";
            DWORD count{};
            if (!WriteConsoleW(output, line.data(), DWORD(line.size()), &count, nullptr)) {
                char buf[4096];
                int len = WideCharToMultiByte(CP_UTF8, 0, line.data(), int(line.size()), buf, sizeof buf,
                                              nullptr, nullptr);
                if (!len || !WriteFile(output, buf, len, &count, nullptr))
                    return 4;
            }
        }
        return i ? 0 : 5;
    }
    if (!standalone)
        return request ? cli::send(*request) : 2;
    auto args = command.c_str();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    bool testing = command.starts_with(L"--check");
    if (!testing) {
        HANDLE singleton = CreateMutex(nullptr, FALSE, L"Local\\Canopy.Dimmer.Native");
        if (!singleton || GetLastError() == ERROR_ALREADY_EXISTS) {
            if (HWND h = FindWindow(className, nullptr))
                PostMessage(h, trayEvent, 0, MAKELPARAM(NIN_SELECT, 1));
            return 0;
        }
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    GdiplusStartupInput input;
    ULONG_PTR token{};
    if (GdiplusStartup(&token, &input, nullptr) != Ok)
        return 1;
    WNDCLASS cls{};
    cls.lpfnWndProc = proc;
    cls.hInstance = instance;
    cls.lpszClassName = testing ? L"Canopy.Dimmer.Check" : className;
    cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
    if (!RegisterClass(&cls))
        return 1;
    window = CreateWindowEx(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, cls.lpszClassName, L"Dimmer", WS_POPUP, 0, 0,
                            width, height, nullptr, nullptr, instance, nullptr);
    if (!window)
        return 1;
    DWORD rounded = 2;
    DwmSetWindowAttribute(window, 33, &rounded, sizeof(rounded));
    tray.hIcon = icon();
    int result = 0;
    if (testing) {
        shades.transparentTest = command == L"--check-transparent";
        result =
            check(shades.transparentTest || command == L"--check-overlay", command == L"--check-backlight");
    } else if (!registerTray()) {
        MessageBox(nullptr, L"Explorer could not register the tray icon.", L"Dimmer", MB_ICONERROR);
        result = 1;
    } else {
        preferences();
        logEnabled = true;
        restartMsg = RegisterWindowMessage(L"TaskbarCreated");
        WTSRegisterSessionNotification(window, NOTIFY_FOR_THIS_SESSION);
        auto fg = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, shellEvent, 0, 0,
                                  WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        auto shell = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_REORDER, nullptr, shellEvent, 0, 0,
                                     WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        bindKeys();
        worker.start(window);
        SetTimer(window, 10, 15000, nullptr);
        rescan();
        timers();
        if (wcscmp(args, L"--tray"))
            openPanel();
        MSG msg{};
        while (GetMessage(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        result = int(msg.wParam);
        stopWheel();
        if (fg)
            UnhookWinEvent(fg);
        if (shell)
            UnhookWinEvent(shell);
        WTSUnRegisterSessionNotification(window);
        for (int i = 1; i <= 5; i++)
            UnregisterHotKey(window, i);
        shades.clear();
        ShowWindow(window, SW_HIDE);
        Shell_NotifyIcon(NIM_DELETE, &tray);
        persist();
        worker.stop();
    }
    DestroyWindow(window);
    DestroyIcon(tray.hIcon);
    GdiplusShutdown(token);
    CoUninitialize();
    return result;
}
