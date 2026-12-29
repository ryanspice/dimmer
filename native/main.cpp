#include "commands.hpp"
#include "panel.hpp"
#include "shade.hpp"
#include "desktop_effect.hpp"
#include "desktop_effect_test.hpp"
#include <dwmapi.h>
#include <dbt.h>
#include <fstream>
#include <filesystem>
#include <set>
#include <shlwapi.h>
#include <cstring>
#include <utility>
#include "rules.hpp"
#include "startup.hpp"
#include "pointer.hpp"
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shlobj.h>
#include <wtsapi32.h>
#include "menu.hpp"
#include "settings.hpp"
#include "display_setup.hpp"
#include "lifecycle.hpp"

namespace {
constexpr UINT trayEvent = WM_APP + 1;
constexpr wchar_t className[] = L"Canopy.Dimmer.Native";
HWND window{};
UINT restartMsg{};
NOTIFYICONDATA tray{sizeof(tray)};
Worker worker;
Shades shades;
DesktopEffect desktopEffect;
PointerDim pointer;
int pointerTarget = 0;
unsigned overlayFailures = 0, pointerFailures = 0;
bool shadesDirty = false;
constexpr UINT_PTR pointerTimer = 22, overlayTimer = 23, settingsTimer = 24, saveRetryTimer = 25;
constexpr wchar_t saveRetryNote[] = L"Could not save dimming. Will retry.";
constexpr wchar_t overlayNote[] = L"Overlay failed. Trying again…";
constexpr wchar_t fallbackNote[] = L"Settings folder unavailable. Using local settings.";
bool selfTest = false;
unsigned trayFailures = 0;
vector<Display> screens;
DisplaySetup setup;
std::map<wstring, int> levels, paused;
std::map<std::pair<wstring, Channel>, unsigned> requests;
View view;
PopupStyle *activeStyle{};
unsigned generation = 0, serial = 0;
size_t selected = 0;
bool shortcuts = true;
bool allowRawVcp = false;
// Preserve the three existing INI values. Command 74 belongs to the offset editor.
constexpr int autoMaterial = 3, autoCommand = 75;
int theme = 0, material = autoMaterial;
int backdropType(int choice, bool effectsAllowed, bool savingPower) {
    if (!effectsAllowed || choice == 2 || (choice == autoMaterial && savingPower))
        return 1;
    // DWMSBT_AUTO is title-bar-only. This borderless popup needs the system transient role.
    return choice == 1 ? 2 : 3;
}
bool useBackdrop = false;
bool allowMotion() {
    BOOL enabled = FALSE;
    return SystemParametersInfo(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) && enabled &&
           !GetSystemMetrics(SM_REMOTESESSION);
}
void updateBackdrop() {
    HIGHCONTRAST contrast{sizeof(contrast)};
    DWORD transparency = 1, size = sizeof transparency;
    RegGetValueW(HKEY_CURRENT_USER, LR"(Software\Microsoft\Windows\CurrentVersion\Themes\Personalize)",
                 L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &transparency, &size);
    bool solid = !transparency || GetSystemMetrics(SM_REMOTESESSION) ||
        (SystemParametersInfo(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
         (contrast.dwFlags & HCF_HIGHCONTRASTON));
    // DWMWA_SYSTEMBACKDROP_TYPE, transient flyout or main window (Mica).
    SYSTEM_POWER_STATUS power{};
    bool saving = material == autoMaterial && GetSystemPowerStatus(&power) && power.SystemStatusFlag == 1;
    int type = backdropType(material, !solid, saving);
    MARGINS glass{-1, -1, -1, -1};
    useBackdrop = type != 1 && SUCCEEDED(DwmSetWindowAttribute(window, 38, &type, sizeof type)) &&
                  SUCCEEDED(DwmExtendFrameIntoClientArea(window, &glass));
    if (!useBackdrop) {
        MARGINS clear{};
        type = 1;
        DwmSetWindowAttribute(window, 38, &type, sizeof type);
        DwmExtendFrameIntoClientArea(window, &clear);
    }
}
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
void refreshIcon();
void updateTheme() {
    DWORD light = 0, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    if (mono && tray.hIcon)
        refreshIcon();
    view.light = theme == 1 || (theme == 0 && light != 0);
    if (window)
        updateBackdrop();
    BOOL dark = !view.light;
    if (window && FAILED(DwmSetWindowAttribute(window, 20, &dark, sizeof(dark))))
        DwmSetWindowAttribute(window, 19, &dark, sizeof(dark));
    InvalidateRect(window, nullptr, FALSE);
}
bool locked = false, includeBar = true, scanning = false, menuOpen = false, idle = false, autoIdle = false,
     schedule = false;
bool profiles = false, solar = false;
int lat = 99999, lon = 99999, idleMinutes = 5, idleShade = 55, profile = -1;
std::map<wstring, int> savedLight, savedShade;
std::map<wstring, int> scheduledSlots;
std::set<wstring> profiled;
Control dragging = None;
int lastDragSample = -1;
std::vector<DWORD> paintPixels;
bool fgHookActive = false;
HPOWERNOTIFY brightnessNotify = nullptr;
// GUID_VIDEO_CURRENT_MONITOR_BRIGHTNESS is absent from older MinGW headers.
constexpr GUID guidCurrentMonitorBrightness = {
    0x8ffee2c6, 0x2d01, 0x46be, {0xad, 0xb9, 0x39, 0x8a, 0xdd, 0xc5, 0xb4, 0xff}};
UINT followTimerInterval(bool hasFollow, bool eventDriven) {
    if (!hasFollow)
        return 0;
    return eventDriven ? 15000 : 1500;
}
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
void sortByOrder(vector<Display> &list) {
    std::stable_sort(list.begin(), list.end(), [](auto &a, auto &b) { return a.order < b.order; });
}
void sortDisplays(vector<Display> &list) {
    for (auto &d : list)
        d.order = GetPrivateProfileInt(d.key.c_str(), L"Order", 1000, ini.c_str());
    sortByOrder(list);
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
wstring settingsFolder() { return selfTest ? wstring{} : storage::configuredFolder(); }
void settingsPath(bool create = false, const wstring &exe = executablePath(),
                  const wstring &folder = settingsFolder()) {
    if (!folder.empty()) {
        ini = storage::fileIn(folder);
        if (storage::usable(ini))
            return;
        message = fallbackNote;
    }
    ini = exe.substr(0, exe.rfind(L'\\') + 1) + L"DimmerNative.ini";
    if (GetFileAttributes(ini.c_str()) == INVALID_FILE_ATTRIBUTES)
        ini = storage::fileIn(storage::localFolder(create));
}
void preferences(const wstring &exe = executablePath(), const wstring &folder = settingsFolder()) {
    settingsPath(true, exe, folder);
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
    idleShade = std::clamp(read(L"IdleShade", 55), 0, maxShade);
    shades.tint = COLORREF(read(L"Tint", 0) & 0xffffff);
    mono = read(L"MonoIcon", 0) != 0;
    slim = read(L"Slim", 0) != 0;
    normalMask = read(L"HiddenParts", 0);
    hidden = slim ? int(GetPrivateProfileInt(L"Dimmer", L"SlimHiddenParts", slimMask, ini.c_str())) : normalMask;
    material = std::clamp(read(L"Backdrop", autoMaterial), 0, autoMaterial);
    theme = read(L"Theme", 0);
    updateTheme();
    allowRawVcp = read(L"AllowRawVcp", 0) == 1;
    shortcuts = read(L"Shortcuts", 1);
    includeBar = read(L"IncludeTaskbar", 1);
    desktopEffect.enabled = !selfTest && read(L"DimSystemPopups", 0) == 1;
    pointer.enabled = !selfTest && read(L"DimPointer", 0) == 1;
    setup.read(ini);
    autoIdle = read(L"Idle", 0);
    schedule = read(L"Schedule", 0);
    for (int i = 0; i < 3; i++) {
        auto key = to_wstring(i);
        presets[i][0] = std::clamp(read((L"Brightness" + key).c_str(), presets[i][0]), 0, 100);
        presets[i][1] = std::clamp(read((L"Shade" + key).c_str(), presets[i][1]), 0, maxShade);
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
bool sampling = false, sampleAgain = false, confirmReading = false, editOffset = false;
// Follow mode is on, even if Windows has not reported this panel yet.
bool wantsReading(const Display &d) { return d.follow && !d.clone; }
bool follows(const Display &d) { return wantsReading(d) && !d.instance.empty(); }
constexpr int followCap = 75;
bool tracking(const Display &d) {
    return follows(d) && d.windowsLevel >= 0 && d.windowsLevel <= 100;
}
// Cap the base before the offset so + and - still work at low Windows brightness.
int followBase(const Display &d) { return std::min(100 - d.windowsLevel, followCap); }
// The level in use, or the one a pause will return to.
int chosenShade(const Display &d, int fallback = 0) {
    if (tracking(d))
        return std::clamp(followBase(d) + d.dimOffset, 0, maxShade);
    auto &source = paused.empty() ? levels : paused;
    return source.contains(d.dimKey()) ? source.at(d.dimKey()) : fallback;
}
int shadeFor(const Display &d) { return paused.empty() ? chosenShade(d) : 0; }
int effectiveShade(const Display &d) {
    int shade = shadeFor(d);
    return idle && d.automatic() && paused.empty() ? std::max(idleShade, shade) : shade;
}
void manualChoice(Display &d) {
    if (d.choice == DimChoice::Pending) {
        d.choice = DimChoice::Manual;
        shadesDirty = true;
    }
}
void setOffset(Display &d, int offset) {
    d.dimOffset = offset;
    if (d.choice != DimChoice::Unknown) {
        setup.pending[{d.dimKey(), L"DimOffset"}] = offset;
        // Keep the offset effective if the entire file is unavailable during a scan.
        setup.pending[{d.dimKey(), L"FollowWindows"}] = d.follow;
    }
}
// While following Windows, a manual level becomes the offset instead of ending follow mode.
void setShade(Display &d, int n) {
    manualChoice(d);
    n = std::clamp(n, 0, maxShade);
    if (tracking(d))
        setOffset(d, n - followBase(d));
    else
        levels[d.dimKey()] = n;
}
// A Windows security prompt opens on its own desktop, where no shade applies.
bool onOwnDesktop() {
    wchar_t current[64]{}, own[64]{};
    HDESK input = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!input)
        return false;
    bool named = GetUserObjectInformationW(input, UOI_NAME, current, sizeof current, nullptr) &&
                 GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, own, sizeof own, nullptr);
    CloseDesktop(input);
    return named && !wcscmp(current, own);
}
bool mixedScales() {
    UINT first = 0;
    for (auto &d : screens) {
        UINT x = 0, y = 0;
        if (FAILED(GetDpiForMonitor(d.monitor, MDT_EFFECTIVE_DPI, &x, &y)))
            continue;
        if (first && x != first)
            return true;
        first = x;
    }
    return false;
}
int pointerLevel(int level, Hdr mode) {
    return mode == Hdr::Active ? int(std::lround(100 * (1 - hdrScale(1 - level / 100.)))) : level;
}
// Rebuilding pointers takes tens of milliseconds, so let the shade land first.
void dimPointer(int level) {
    pointerTarget = level;
    bool dim = pointer.enabled && level && onOwnDesktop();
    if (dim || !pointer.restore())
        SetTimer(window, pointerTimer, dim ? 80 : 1000, nullptr);
    else
        KillTimer(window, pointerTimer);
}
void refreshPointer() {
    if (locked || !onOwnDesktop())
        return; // Unlocking or closing the prompt comes back here.
    if (pointer.update(pointerTarget, shades.tint)) {
        pointerFailures = 0;
        if (pointer.active && mixedScales())
            SetTimer(window, pointerTimer, 500, nullptr); // It may move to a monitor with another scale.
    } else if (++pointerFailures <= 4) {
        lifecycle::record("pointer-dim-failed", pointerFailures);
        SetTimer(window, pointerTimer, 1000 * pointerFailures, nullptr);
    }
}
void CALLBACK desktopEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) { dimPointer(pointerTarget); }
void followTimer() {
    bool hasFollow = std::any_of(screens.begin(), screens.end(), wantsReading);
    if (hasFollow) {
        if (brightnessNotify)
            return;
        if (window)
            brightnessNotify = RegisterPowerSettingNotification(window, &guidCurrentMonitorBrightness,
                                                                DEVICE_NOTIFY_WINDOW_HANDLE);
        // Registration can succeed on a driver that never sends a notification.
        SetTimer(window, 13, followTimerInterval(true, false), nullptr);
    } else {
        if (brightnessNotify) {
            UnregisterPowerSettingNotification(brightnessNotify);
            brightnessNotify = nullptr;
        }
        KillTimer(window, 20);
        KillTimer(window, 13);
    }
}
void flushDimming() {
    if (!setup.flush(ini)) {
        message = saveRetryNote;
        SetTimer(window, saveRetryTimer, 5000, nullptr);
    } else {
        KillTimer(window, saveRetryTimer);
        if (message == saveRetryNote)
            message.clear();
    }
}
void setFollow(Display &d, bool enabled) {
    if (d.follow == enabled)
        return;
    d.follow = enabled;
    if (enabled)
        manualChoice(d);
    if (d.choice != DimChoice::Unknown) {
        setup.pending[{d.dimKey(), L"FollowWindows"}] = enabled;
        if (d.choice == DimChoice::Manual)
            setup.pending[{d.dimKey(), L"Mode"}] = 1;
        flushDimming();
    }
    followTimer();
}
bool releaseEffect() {
    if (desktopEffect.release()) {
        if (message == L"Windows could not restore desktop colors")
            message.clear();
        return true;
    }
    message = L"Windows could not restore desktop colors";
    paint();
    SetTimer(window, 19, 1000, nullptr);
    return false;
}
void overlayRecovered() {
    if (!overlayFailures)
        return;
    overlayFailures = 0;
    KillTimer(window, overlayTimer);
    if (message == overlayNote)
        message.clear();
}
void apply() {
    KillTimer(window, 19);
    if (locked || trayFailures) {
        KillTimer(window, overlayTimer);
        dimPointer(0);
        releaseEffect();
        shades.clear();
        return;
    }
    std::map<wstring, int> effective;
    for (auto &d : screens)
        effective[d.key] = effectiveShade(d);
    // One pointer serves every display. Use the lightest shade so it never gets lost.
    int lightest = screens.empty() ? 0 : maxShade;
    for (auto &d : screens)
        lightest = std::min(lightest, pointerLevel(effective[d.key], d.hdr));
    dimPointer(lightest);
    if (desktopEffect.enabled && !screens.empty() && !scanning &&
        DesktopEffect::eligible(screens.size(), screens.front().hdr, screens.front().clone, includeBar) &&
        GetSystemMetrics(SM_CMONITORS) == 1 && desktopEffect.update(effective[screens.front().key], shades.tint)) {
        if (!shades.windows.empty())
            shades.clear();
        overlayRecovered();
        paint();
        return;
    }
    if (!releaseEffect())
        return; // Never stack a second shade over an unconfirmed desktop effect.
    if (!shades.apply(screens, effective, includeBar, window)) {
        // Display changes can reject a window briefly. Keep every setting and try again.
        static constexpr UINT delays[] = {500, 2000, 10000, 30000};
        dimPointer(0);
        lifecycle::record("overlay-failed", ++overlayFailures);
        message = overlayNote;
        SetTimer(window, overlayTimer, delays[std::min(overlayFailures - 1, 3u)], nullptr);
    } else
        overlayRecovered();
    paint();
}
bool probing = false;
wstring hdrPending;
int desiredHdr = -1;
unsigned recoveryStep = 0;
wstring preferredDisplay;
std::set<wstring> knownHardware;
bool logEnabled = false;
void displayEvent(const char *reason) {
    if (!logEnabled || ini.empty())
        return;
    static const auto logs = storage::localFolder(true);
    if (logs.empty())
        return;
    auto path = std::filesystem::path(logs) / L"display-events.log";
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
                          : d.hdr == Hdr::LegacyColor ? "legacy-color"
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
    lastDragSample = -1;
    if (GetCapture() == window)
        ReleaseCapture();
    sampling = sampleAgain = false;
    scanning = true;
    requests.clear();
    worker.cancel(++generation);
}
ULONGLONG restoreStarted = 0;
// Every display identified this session. After standby they can come back one at a time.
vector<Display> seen;
void noteScreens() {
    for (auto &d : screens) {
        if (!d.identified || d.clone)
            continue;
        auto it = std::find_if(seen.begin(), seen.end(), [&](auto &s) { return s.key == d.key; });
        if (it == seen.end())
            seen.push_back(d);
        else
            *it = d;
    }
}
// Reuse the last confirmed state on current monitor geometry. After standby, WMI and
// DDC can take many seconds. The inventory still replaces everything here when it lands.
vector<Display> rebase(const vector<Display> &known, const vector<Display> &current) {
    vector<Display> next;
    for (auto &n : current)
        for (auto &d : known)
            if (n.identified && !n.clone && !d.clone && d.key == n.key) {
                auto kept = d;
                kept.monitor = n.monitor;
                kept.bounds = n.bounds;
                kept.work = n.work;
                kept.primary = n.primary;
                next.push_back(std::move(kept));
                break;
            }
    sortByOrder(next);
    return next;
}
// After standby WMI can omit the internal panel for a while. Keep following its last
// reading, and leave brightness marked unread so the inventory retries.
void keepReadings(vector<Display> &next, const vector<Display> &known) {
    for (auto &n : next)
        for (auto &d : known)
            if (n.key == d.key && n.identified && !n.clone && n.instance.empty() && !d.instance.empty() &&
                n.range[Light].value < 0) {
                n.instance = d.instance;
                n.internal |= d.internal;
                n.windowsLevel = d.windowsLevel;
                n.name = d.name;
            }
}
void persist();
void loadLimits(Display &d);
void saveBeforeScan(const vector<Display> &next) {
    // Windows brightness events change the reading without moving our slider.
    // Keep the last one when a panel goes offline, including when switching to a mirror.
    auto leaving = [&](const Display &d) {
        return tracking(d) && std::none_of(next.begin(), next.end(), [&](auto &n) {
            return !n.clone && d.key == n.key;
        });
    };
    if (shadesDirty || !setup.pending.empty() || std::any_of(screens.begin(), screens.end(), leaving))
        persist();
}
bool probeMatches(const vector<Display> &old, const vector<Display> &next);
void prepareSetup(vector<Display> &list) {
    // An unidentifiable monitor can keep a manual shade across driver retries,
    // but its display number may be reused as soon as the layout changes.
    if (!probeMatches(screens, list)) {
        for (auto &d : screens) {
            if (d.choice != DimChoice::Unknown)
                continue;
            levels.erase(d.dimKey());
            // Paused state is represented by a nonempty snapshot, even for one screen.
            if (auto it = paused.find(d.dimKey()); it != paused.end())
                it->second = 0;
        }
    }
    if (!setup.assign(list, ini))
        message = L"Could not save the main display. Will retry.";
    else if (message == L"Could not save the main display. Will retry.")
        message.clear();
    view.linked = !setup.linkSection.empty() &&
                  GetPrivateProfileInt(setup.linkSection.c_str(), L"Link", 0, ini.c_str()) != 0;
}
void toggleLink() {
    view.linked = !view.linked;
    if (!setup.linkSection.empty() &&
        !WritePrivateProfileString(setup.linkSection.c_str(), L"Link", view.linked ? L"1" : L"0", ini.c_str()))
        message = L"Could not save link preference";
}
void restoreKnown(vector<Display> current = displays()) {
    if (locked)
        return;
    endEntry();
    noteScreens();
    saveBeforeScan(current);
    // Match using the full topology, including new screens and mirrors. Never
    // flash a previous setup's shade while waiting for the hardware scan.
    keepReadings(current, seen);
    auto known = rebase(seen, current);
    prepareSetup(current);
    for (auto &n : current) {
        auto it = std::find_if(known.begin(), known.end(), [&](auto &d) {
            return d.key == n.key && d.dimKey() == n.dimKey() && d.choice == n.choice;
        });
        if (it != known.end())
            n = *it;
        else {
            n.order = GetPrivateProfileInt(n.key.c_str(), L"Order", 1000, ini.c_str());
            loadLimits(n);
        }
    }
    sortByOrder(current);
    auto key = screens.empty() ? preferredDisplay : screens[selected].key;
    if (preferredDisplay.empty())
        preferredDisplay = key;
    screens = std::move(current);
    selected = 0;
    for (size_t i = 0; i < screens.size(); i++)
        if (screens[i].key == key)
            selected = i;
    apply();
}
void resumeDisplays(vector<Display> current = displays()) {
    // A second resume notification can arrive after the first scan has already started.
    // Its result belongs to the previous layout, even if no suspend was delivered.
    invalidateInventory();
    restoreKnown(std::move(current));
}
void rescan() {
    if (locked)
        return;
    if (GetCapture() == window)
        ReleaseCapture();
    dragging = None;
    lastDragSample = -1;
    sampling = sampleAgain = false;
    scanning = true;
    requests.clear();
    cancelPending();
    worker.submit({++generation, {}});
    paint();
}
void persist() {
    for (auto &d : screens) {
        if (d.choice == DimChoice::Pending || d.choice == DimChoice::Unknown)
            continue;
        auto &key = d.dimKey();
        auto &snapshot = profile >= 0 && d.automatic() ? savedShade : (paused.empty() ? levels : paused);
        if (snapshot.contains(key))
            setup.pending[{key, L"Shade"}] = snapshot.at(key);
        if (tracking(d))
            setup.pending[{key, L"WindowsLevel"}] = d.windowsLevel;
        if (d.choice != DimChoice::Main)
            setup.pending[{key, L"Mode"}] = d.choice == DimChoice::Inherited ? 2 : 1;
    }
    shadesDirty = false;
    flushDimming();
}
void remember() {
    shadesDirty = true;
    SetTimer(window, 8, 400, nullptr);
}
void readFollowSettings(Display &d) {
    const auto &key = d.dimKey();
    d.dimOffset = std::clamp(setup.value(ini, key, L"DimOffset"), -maxShade, maxShade);
    d.follow = setup.value(ini, key, L"FollowWindows") == 1;
    if (d.follow && d.identified && !d.clone && d.instance.empty()) {
        // Windows can list the panel late, mostly at sign-in. Use the last saved reading until it does.
        int saved = setup.value(ini, key, L"WindowsLevel", -1);
        if (saved >= 0 && saved <= 100) {
            d.instance = L"saved";
            d.windowsLevel = saved;
        }
    }
}
int storedShade(const Display &d) {
    return std::clamp(setup.value(ini, d.dimKey(), L"Shade"), 0, maxShade);
}
void loadDimming(Display &d) {
    auto &key = d.dimKey();
    auto &target = paused.empty() ? levels : paused;
    if (d.choice == DimChoice::Pending || d.choice == DimChoice::Unknown) {
        d.dimOffset = 0;
        d.follow = false;
        if (d.choice == DimChoice::Unknown)
            target.try_emplace(key, 0);
        else
            target[key] = 0;
        return;
    }
    readFollowSettings(d);
    if (!target.contains(key))
        target[key] = storedShade(d);
}
void loadLimits(Display &d) {
    loadDimming(d);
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
        auto it = std::find_if(next.begin(), next.end(), [&](auto &n) {
            return n.key == d.key && n.monitor == d.monitor;
        });
        if (it == next.end() || it->clone != d.clone ||
            it->identified != d.identified || it->mirror != d.mirror || !EqualRect(&it->bounds, &d.bounds) ||
            !EqualRect(&it->work, &d.work))
            return false;
    }
    return true;
}
// Windows sends the new level with its notification, so the shade need not wait for WMI.
// The notification names no panel, so there must be exactly one.
bool adoptLevel(DWORD level) {
    if (level > 100 || scanning || !requests.empty() || dragging != None)
        return false;
    Display *panel = nullptr;
    for (auto &d : screens)
        if (!d.instance.empty() && !d.clone) {
            if (panel)
                return false;
            panel = &d;
        }
    if (!panel || !panel->follow)
        return false;
    ++serial; // Drops a reading that started before this change.
    if (panel->windowsLevel != int(level)) {
        panel->windowsLevel = int(level);
        if (panel->range[Light].value >= 0)
            panel->range[Light].value = inverseLevel(int(level), panel->midpoint);
        apply();
    }
    return true;
}
bool sampleWindows(bool fromEvent = false) {
    if (sampling || locked || scanning || !paused.empty() || !requests.empty() || dragging != None)
        return false;
    Job job{generation, {}};
    job.serial = serial;
    job.sample = true;
    job.fromBrightnessEvent = fromEvent;
    for (auto &d : screens)
        if (wantsReading(d)) {
            Display target{};
            target.key = d.key;
            job.result.push_back(target);
        }
    if (!job.result.empty()) {
        sampling = true;
        worker.submit(std::move(job));
        return true;
    }
    return false;
}
void queueProbe(bool retryBusy = false) {
    if (locked)
        return;
    if (scanning || probing || !requests.empty() || dragging != None || menuOpen) {
        if (retryBusy)
            SetTimer(window, 12, 600, nullptr);
        return;
    }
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
    if (j.sample) {
        sampling = false;
        bool pendingEvent = std::exchange(sampleAgain, false);
        // WMI can fail or lag just after a change, so check once more.
        bool confirm = !pendingEvent && j.fromBrightnessEvent && std::exchange(confirmReading, false);
        if ((pendingEvent || confirm) && brightnessNotify && !locked)
            SetTimer(window, 20, confirm ? 1500 : 80, nullptr);
        if (locked || scanning || !paused.empty() || j.serial != serial || dragging != None)
            return;
        bool changed = false;
        for (auto &d : screens)
            for (auto &n : j.result)
                if (wantsReading(d) && d.key == n.key && n.windowsLevel >= 0 && n.windowsLevel <= 100 &&
                    (d.range[Light].value < 0 || (d.instance == n.instance && n.windowsLevel != d.windowsLevel))) {
                    d.instance = n.instance;
                    d.windowsLevel = n.windowsLevel;
                    d.range[Light] = n.range[Light];
                    d.range[Light].value = inverseLevel(n.windowsLevel, d.midpoint);
                    changed = true;
                }
        if (changed) {
            if (!j.fromBrightnessEvent && !pendingEvent)
                SetTimer(window, 13, followTimerInterval(true, false), nullptr);
            apply();
        }
        return;
    }
    if (j.probe) {
        probing = false;
        if (locked)
            return;
        if (scanning || j.serial != serial || dragging != None || !requests.empty() || menuOpen) {
            SetTimer(window, 12, 600, nullptr);
            return;
        }
        if (!probeMatches(screens, j.result)) {
            rescan();
            restoreKnown(std::move(j.result));
            return;
        }
        for (auto &d : screens)
            for (auto &n : j.result)
                if (n.key == d.key) {
                    if (d.hdr != n.hdr || d.range[Sdr].value != n.range[Sdr].value) {
                        bool modeChanged = d.hdr != n.hdr;
                        d.hdr = n.hdr;
                        d.range[Sdr] = n.range[Sdr];
                        if (modeChanged) {
                            displayEvent("mode-change");
                            if (desktopEffect.enabled || pointer.enabled)
                                apply();
                        }
                        paint();
                    }
                    if (unhealthy(d) && !recoveryStep)
                        retryInventory();
                }
        return;
    }
    if (j.channel == SetHdr) {
        if (j.actual < 0) {
            hdrPending.clear();
            message = L"Windows declined the HDR change";
        }
        SetTimer(window, 2, 650, nullptr);
        paint();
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
        saveBeforeScan(j.result);
        noteScreens();
        keepReadings(j.result, seen);
        prepareSetup(j.result);
        screens = std::move(j.result);
        sortDisplays(screens);
        for (auto &d : screens)
            loadLimits(d);
        selected = 0;
        for (size_t i = 0; i < screens.size(); i++)
            if (screens[i].key == old)
                selected = i;
        scanning = false;
        if (!hdrPending.empty()) {
            bool confirmed = std::any_of(screens.begin(), screens.end(), [](const Display &d) {
                return d.key == hdrPending && canToggle(d) && int(d.hdr == Hdr::Active) == desiredHdr;
            });
            message = confirmed ? L"" : L"HDR change not confirmed";
            hdrPending.clear();
        }
        followTimer();
        if (profiles || schedule || autoIdle)
            SetTimer(window, 4, 100, nullptr);
        displayEvent("inventory");
        if (restoreStarted) {
            lifecycle::record("inventory-ready-ms", DWORD(GetTickCount64() - restoreStarted));
            restoreStarted = 0;
        }
        KillTimer(window, 11);
        bool warming = recoveryStep < 3 &&
                       std::any_of(
                           screens.begin(), screens.end(),
                           [](auto &d) { return d.identified && !d.clone && d.range[Light].value < 0; });
        if (screens.empty() || lostHardware || warming || setup.retryDiscovery || setup.needsSave ||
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
                if (j.channel == Light && !d.instance.empty() && j.actual >= 0) {
                    d.windowsLevel = j.actual;
                    if (follows(d))
                        apply();
                }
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
void resumePaused() {
    if (paused.empty())
        return;
    levels.swap(paused);
    paused.clear();
    if (profiles || schedule || autoIdle)
        SetTimer(window, 4, 100, nullptr);
}
void adjust(Control control, int n, bool all = false) {
    message.clear();
    if (screens.empty() || locked)
        return;
    if (control == WhiteLevel && !all && !view.linked && screens[selected].range[Sdr].value < 0)
        return;
    if (control == Shade)
        resumePaused();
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
                setShade(d, n);
        }
    if (control == Shade) {
        remember();
        apply();
    }
    paint();
}
// A display can join after a schedule boundary or after the foreground app
// changed. Catch up once, without resetting manual adjustments on its peers.
bool needsPreset(const Display &d, int slot) {
    if (!d.automatic())
        return false;
    auto &key = d.dimKey();
    if (profile >= 0) {
        if (!profiled.insert(key).second)
            return false;
        savedShade.try_emplace(key, levels[key]);
        if (d.choice == DimChoice::Main)
            savedLight.try_emplace(d.key, d.range[Light].value);
    } else {
        auto [it, first] = scheduledSlots.try_emplace(key, slot);
        if (!first && it->second == slot)
            return false;
        it->second = slot;
    }
    return true;
}
void preset(int i, bool automatic = false) {
    if (locked || scanning || screens.empty())
        return;
    resumePaused();
    auto index = to_wstring(i);
    bool changed = false;
    for (auto &d : screens) {
        if (automatic ? !needsPreset(d, i) : (!view.linked && &d != &screens[selected]))
            continue;
        changed = true;
        manualChoice(d);
        auto &source = automatic && d.choice == DimChoice::Inherited ? setup.mainKey : d.key;
        int shade = GetPrivateProfileInt(source.c_str(), (L"Shade" + index).c_str(), presets[i][1], ini.c_str());
        levels[d.dimKey()] = std::clamp(shade, 0, maxShade);
        // Consent covers software dimming only. Hardware writes require the
        // original main display or an explicit manual adjustment.
        if (!automatic || d.choice == DimChoice::Main) {
            int light = GetPrivateProfileInt(d.key.c_str(), (L"Brightness" + index).c_str(), presets[i][0],
                                             ini.c_str());
            writeLevel(d, Light, light);
        }
    }
    if (!changed)
        return;
    if (profile < 0 || !automatic)
        remember();
    apply();
}
void clearShade() {
    for (auto &d : screens)
        setFollow(d, false);
    resumePaused();
    for (auto &d : screens) {
        levels[d.dimKey()] = 0;
        if (savedShade.contains(d.dimKey()))
            savedShade[d.dimKey()] = 0;
    }
    persist();
    idle = false;
    message.clear();
    dimPointer(0);
    overlayRecovered();
    releaseEffect();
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
    SetTimer(window, 4, 100, nullptr);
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
int currentSlot() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    return scheduledSlot(now);
}
void changeProfile(int next) {
    if (next < 0 || next > 2)
        next = -1;
    if (next == profile && next < 0)
        return;
    if (next != profile)
        profiled.clear();
    if (profile < 0) {
        persist();
        savedShade.clear();
        savedLight.clear();
    }
    profile = next;
    if (next >= 0)
        preset(next, true);
    else {
        // Restore the main display's baseline even if it disconnected during the profile.
        for (auto &[key, shade] : savedShade)
            levels[key] = shade;
        for (auto &d : screens) {
            if (d.choice == DimChoice::Main && savedLight.contains(d.key) && savedLight[d.key] >= 0)
                writeLevel(d, Light, savedLight[d.key]);
        }
        apply();
    }
}
void updateProfile() {
    if (locked || scanning || !paused.empty())
        return;
    auto app = foregroundApp();
    changeProfile(app.empty() ? profile : int(GetPrivateProfileInt(L"Profiles", app.c_str(), -1, ini.c_str())));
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
    if (scanning || screens.empty() || !paused.empty())
        return;
    if (profiles)
        updateProfile();
    if (schedule && profile < 0)
        preset(currentSlot(), true);
}
UINT nextAutomationDelayMs() {
    if (locked || scanning)
        return 0;
    if (!paused.empty())
        return (autoIdle || profiles || schedule) ? 15000 : 0;
    UINT delay = profiles ? (fgHookActive ? 15000 : 1000) : 0;
    auto consider = [&](UINT ms) {
        if (!delay || ms < delay)
            delay = ms;
    };
    if (autoIdle) {
        if (idle) {
            consider(1000);
        } else {
            LASTINPUTINFO input{sizeof(input)};
            if (GetLastInputInfo(&input)) {
                DWORD elapsed = GetTickCount() - input.dwTime;
                DWORD target = DWORD(idleMinutes) * 60000;
                if (elapsed >= target)
                    consider(100);
                else
                    consider(std::clamp<UINT>(target - elapsed, 1000, 60000));
            } else {
                consider(1000);
            }
        }
    }
    if (schedule && profile < 0) {
        SYSTEMTIME t{};
        GetLocalTime(&t);
        // Fixed and solar schedule boundaries both use whole local minutes.
        consider(60000 - t.wSecond * 1000 - t.wMilliseconds);
    }
    return delay;
}
void timers() {
    UINT autoDelay = nextAutomationDelayMs();
    if (autoDelay)
        SetTimer(window, 4, autoDelay, nullptr);
    else
        KillTimer(window, 4);
}
bool offerDim() {
    return std::any_of(screens.begin(), screens.end(), [](auto &d) { return d.choice == DimChoice::Pending; });
}
void refreshView() {
    view.note = message;
    view.following = false;
    view.hdrEnabled = false;
    view.white = -1;
    view.hdr = L"Checking HDR";
    if (editing != None)
        view.note = (editing == Shade        ? L"Extra dim (0–90): "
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
                   : d.hdr == Hdr::LegacyColor ? L"Advanced color"
                   : d.hdr == Hdr::Unsupported ? L"SDR display"
                   : d.hdr == Hdr::Mirrored    ? L"Mirrored"
                                               : L"Checking HDR";
        view.hdrEnabled = canToggle(d) && !scanning && !locked && hdrPending.empty();
        if (hdrPending == d.key)
            view.hdr = L"Switching HDR…";
        if (unhealthy(d) && view.note.empty())
            view.note = L"Rechecking display connection…";
        view.offset = d.dimOffset;
        view.following = follows(d) && paused.empty();
        view.shade = shadeFor(d);
        if (view.note.empty()) {
            view.note = view.brightness < 0  ? (view.white >= 0 ? L"Windows HDR" : L"Software dimming only")
                        : d.instance.empty() ? L"DDC/CI"
                                             : L"Windows backlight";
            if (d.floor || d.ceiling < 100)
                view.note += L"   ·   " + to_wstring(d.floor) + L"–" + to_wstring(d.ceiling) + L"%";
            if (schedule && d.automatic())
                view.note += L"   ·   Scheduled";
            if (autoIdle && d.automatic())
                view.note += L"   ·   Idle dim";
        }
    }
    if (scanning)
        view.note = L"Reading monitor controls…";
    else if (!requests.empty())
        view.note = L"Adjusting monitor…";
    else if (message.empty() && (view.hover == InheritDim || view.focus == InheritDim) &&
             offerDim() && editing == None)
        view.note = L"Use the main display’s dimming on new screens?";
}
BYTE monitorOpacity(HMONITOR monitor) {
    for (auto &d : screens) {
        if (d.monitor != monitor)
            continue;
        auto layer = shades.windows.find(d.key);
        BYTE alpha{};
        if (layer != shades.windows.end() && GetLayeredWindowAttributes(layer->second, nullptr, &alpha, nullptr))
            return d.hdr == Hdr::Active ? BYTE(std::lround(255 * (1 - hdrScale(1 - alpha / 255.)))) : alpha;
    }
    return 0;
}
void shadePanel(Graphics &g, int w, int h, COLORREF tint, BYTE opacity) {
    if (!opacity)
        return;
    g.ResetTransform();
    SolidBrush brush(Color(opacity, GetRValue(tint), GetGValue(tint), GetBValue(tint)));
    g.FillRectangle(&brush, 0, 0, w, h);
}
void arrange() {
    refreshView();
    if (trayFailures && editing == None)
        view.note = L"Tray unavailable. Retrying… Right-click for Exit.";
    // Keep the thumb under the pointer for the whole first manual adjustment.
    bool offer = dragging == Shade ? boxes[InheritDim].w != 0 : offerDim();
    layout(view.white >= 0, trayFailures || editing != None || !message.empty(), editOffset && view.following, offer);
    if (view.about) {
        std::fill_n(boxes, Count, Box{});
        boxes[AboutBack] = {18, 310, 328, 38};
        height = 366;
    }
    if (!boxes[view.focus].w)
        view.focus = None;
    if (!boxes[view.hover].w)
        view.hover = None;
}
ULONGLONG motionStart = 0;
int restingY{}, offsetY{};
void place(bool animate = false) {
    KillTimer(window, 14);
    motionStart = 0;
    arrange();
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
    restingY = y;
    if (animate && allowMotion() && SetTimer(window, 14, 15, nullptr)) {
        motionStart = GetTickCount64();
        offsetY = y == a.top + gap ? -gap : gap;
        y += offsetY;
    }
    SetWindowPos(window, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}
void openPanel(bool about = false) {
    view.about = about;
    endEntry();
    if (material == autoMaterial)
        updateTheme();
    queueProbe();
    KillTimer(window, 7);

    place(!IsWindowVisible(window));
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
enum StorageCommand { OpenFolder = 16, ChooseFolder, DefaultFolder };
enum AppearanceCommand { SlimMode = 80, MonoIcon, ResetAppearance, SelectDisplay, ToggleLink, FirstPart };
constexpr int makeMainCommand = 99;
static_assert(SlimMode > 79 && int(FirstPart) + int(Parts) <= makeMainCommand);
bool leadingRepair = false, deferredRepair = false, hookFallback = false;
void requestRepair() {
    if (!includeBar || locked || shades.windows.empty())
        return;
    if (menuOpen) {
        deferredRepair = true;
        return;
    }
    // Don't reset the first deadline during a stream of shell events.
    if (!leadingRepair)
        leadingRepair = SetTimer(window, 17, 40, nullptr) != 0;
    SetTimer(window, 15, 380, nullptr);
    SetTimer(window, 18, 900, nullptr);
}
void finishMenu() {
    menuOpen = false;
    if (deferredRepair) {
        deferredRepair = false;
        requestRepair();
    }
}
int mainShade(int *baseline = nullptr) {
    auto read = [&](const Display &d, int fallback = 0) {
        int shade = chosenShade(d, fallback);
        if (baseline) {
            auto saved = savedShade.find(d.dimKey());
            *baseline = profile >= 0 && !tracking(d) && saved != savedShade.end() ? saved->second : shade;
        }
        return shade;
    };
    for (auto &d : screens)
        if (d.choice == DimChoice::Main)
            return read(d);
    // An external-only setup can still use the last level of the closed Book.
    for (auto &d : seen)
        if (d.choice == DimChoice::Main && d.key == setup.mainKey)
            return read(d);
    Display saved{};
    saved.identified = true;
    saved.key = setup.mainKey;
    // A preview must not seed levels or paused before the panel actually connects.
    readFollowSettings(saved);
    return read(saved, storedShade(saved));
}
struct DimOffer {
    unsigned scan;
    wstring section, source;
    int activeProfile, shade, baseline;
};
DimOffer dimOffer() {
    DimOffer offer{generation, setup.linkSection, setup.mainKey, profile};
    offer.shade = mainShade(&offer.baseline);
    return offer;
}
void choiceExpired() {
    message = L"Displays changed. Choose again.";
    paint();
}
void rememberAutomation(const Display &d, int baseline) {
    if (schedule)
        scheduledSlots[d.dimKey()] = currentSlot();
    if (profile >= 0) {
        profiled.insert(d.dimKey());
        savedShade[d.dimKey()] = baseline;
    }
}
void applyDimChoice(int answer, const DimOffer &offer) {
    if (answer != IDYES && answer != IDNO)
        return;
    // The modal loop can process a fast resume before the next hardware scan starts.
    if (locked || scanning || generation != offer.scan ||
        offer.section != setup.linkSection || offer.source != setup.mainKey)
        return choiceExpired();
    if (profile != offer.activeProfile) {
        message = L"App profile changed. Choose again.";
        paint();
        return;
    }
    message.clear();
    auto &target = paused.empty() ? levels : paused;
    for (auto &d : screens) {
        if (d.choice != DimChoice::Pending)
            continue;
        d.choice = answer == IDYES ? DimChoice::Inherited : DimChoice::Manual;
        target[d.dimKey()] = answer == IDYES ? offer.shade : 0;
        if (d.automatic())
            rememberAutomation(d, offer.baseline);
    }
    persist();
    apply();
}
void askDimChoice() {
    if (locked || scanning || menuOpen || !offerDim())
        return;
    if (setup.mainKey.empty()) {
        message = L"Connect the main display first to copy its settings.";
        paint();
        return;
    }
    auto offer = dimOffer();
    wstring name;
    int count = 0;
    for (auto &d : screens)
        if (d.choice == DimChoice::Pending) {
            ++count;
            name = d.clone ? L"the mirrored screens" : d.name;
        }
    if (count > 1)
        name = L"the " + to_wstring(count) + L" new displays";
    auto question = L"Use the main display’s dimming settings for " + name + L" in this setup?\n\n"
                    L"Choose Yes to start at " + to_wstring(offer.shade) + L"% Extra dim and use the main display’s "
                    L"schedule, app and idle dimming rules. Hardware brightness stays unchanged.\n\n"
                    L"Choose No to keep 0% Extra dim with automatic dimming off.";
    menuOpen = true;
    auto answer = MessageBoxW(window, question.c_str(), L"Dimmer · New display setup",
                              MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    finishMenu();
    applyDimChoice(answer, offer);
}
bool canMakeMain() {
    // A temporarily closed Book must never be treated as a desktop replacement.
    return setup.desktop && !setup.mainKey.empty() && !setup.linkSection.empty() &&
           !locked && !scanning && !screens.empty() &&
           std::none_of(screens.begin(), screens.end(), [](const Display &d) {
               return d.choice == DimChoice::Main || d.internal || !d.instance.empty() || d.clone || !d.identified;
           });
}
void makeMain(const wstring &key, unsigned scan) {
    if (generation != scan || !canMakeMain() || screens[selected].key != key)
        return choiceExpired();
    auto &d = screens[selected];
    auto shade = chosenShade(d);
    auto saved = savedShade.find(d.dimKey());
    auto baseline = profile >= 0 && saved != savedShade.end() ? saved->second : shade;
    persist();
    if (!WritePrivateProfileString(L"Dimmer", L"MainDisplay", key.c_str(), ini.c_str())) {
        message = L"Could not save the main display.";
        paint();
        return;
    }
    setup.mainKey = key;
    setup.needsSave = false;
    prepareSetup(screens);
    (paused.empty() ? levels : paused)[key] = shade;
    rememberAutomation(d, baseline);
    persist();
    apply();
}
void askMakeMain() {
    if (!canMakeMain() || menuOpen)
        return;
    auto scan = generation;
    auto key = screens[selected].key;
    auto question = L"Use " + screens[selected].name + L" as the main display on this PC?\n\n"
                    L"It will keep its current dimming. Schedules and app profiles can adjust its hardware "
                    L"brightness. The previous main display will keep its saved settings.";
    menuOpen = true;
    auto answer = MessageBoxW(window, question.c_str(), L"Dimmer · Replace main display",
                              MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    finishMenu();
    if (answer == IDYES)
        makeMain(key, scan);
}
// WMI and DDC can take seconds at sign-in. Show the saved shade first. The inventory replaces this list.
void restoreSaved(vector<Display> list = displays()) {
    endEntry();
    prepareSetup(list);
    std::erase_if(list, [](auto &d) { return !d.identified; });
    sortDisplays(list);
    for (auto &d : list)
        loadLimits(d);
    screens = std::move(list);
    selected = 0;
    apply();
}
void refreshTimer() {
    if (refreshSeconds)
        SetTimer(window, 9, std::max(5, refreshSeconds) * 1000, nullptr);
    else
        KillTimer(window, 9);
}
// Dimmer can start before OneDrive or a network drive. Switch to the chosen settings once they are readable.
bool retrySettings(const wstring &exe = executablePath(), const wstring &folder = settingsFolder()) {
    static unsigned attempts = 0;
    auto wanted = storage::fileIn(folder);
    if (wanted.empty() || ini == wanted)
        return false;
    if (locked || menuOpen || dragging != None || editing != None || !requests.empty()) {
        SetTimer(window, settingsTimer, 1000, nullptr);
        return false;
    }
    if (!storage::usable(wanted)) {
        if (++attempts < 120)
            SetTimer(window, settingsTimer, 5000, nullptr);
        return false;
    }
    // Levels from the fallback file must not reach the chosen one.
    KillTimer(window, 8);
    KillTimer(window, saveRetryTimer);
    levels.clear();
    paused.clear();
    savedShade.clear();
    savedLight.clear();
    seen.clear();
    shadesDirty = idle = false;
    profile = -1;
    profiled.clear();
    scheduledSlots.clear();
    if (message == fallbackNote || message == saveRetryNote)
        message.clear();
    preferences(exe, folder);
    refreshIcon();
    stopWheel();
    bindKeys();
    refreshTimer();
    return true;
}
void changeSettingsFolder(bool reset) {
    auto notice = [](const wchar_t *text) {
        MessageBoxW(window, text, L"Dimmer settings", MB_OK | MB_ICONINFORMATION);
    };
    if (reset) {
        notice(storage::selectFolder(L"") ? L"Restart Dimmer to use your original portable or local settings."
                                          : L"Could not reset the settings location.");
        return;
    }
    auto folder = storage::pick(window);
    if (folder.empty())
        return;
    auto target = storage::fileIn(folder);
    if (target.empty()) {
        notice(L"Choose a shorter folder path.");
        return;
    }
    bool exists = GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (exists) {
        if (MessageBoxW(window, L"Use the existing settings.ini on next launch? Only use settings you trust.",
                        L"Dimmer settings", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
            return;
    } else {
        persist();
        if (!setup.pending.empty() || !storage::seed(ini, target)) {
            notice(L"Could not copy settings. The current location is unchanged.");
            return;
        }
    }
    if (!storage::usable(target) || !storage::selectFolder(folder)) {
        notice(L"Could not switch settings folders. The current location is unchanged.");
        return;
    }
    if (exists)
        notice(L"Restart Dimmer to load the selected settings.");
    else {
        ini = target;
        notice(L"Dimmer now saves here. Your original settings were kept.");
    }
}
void menu(bool devices) {
    if (menuOpen || locked)
        return;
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
        HMENU appearance = CreatePopupMenu();
        auto option = [&](int id, const wchar_t *name, bool checked) {
            AppendMenu(appearance, MF_STRING | (checked ? MF_CHECKED : 0), id, name);
        };
        HMENU materials = CreatePopupMenu();
        AppendMenu(materials, MF_STRING | (material == autoMaterial ? MF_CHECKED : 0), autoCommand,
                   L"Auto (system)");
        const wchar_t *choices[] = {L"Windows flyout", L"Mica", L"Solid"};
        for (int i = 0; i < 3; ++i)
            AppendMenu(materials, MF_STRING | (material == i ? MF_CHECKED : 0), 71 + i, choices[i]);
        AppendMenu(appearance, MF_POPUP, UINT_PTR(materials), L"Backdrop");
        option(SlimMode, L"Slim mode", slim);
        option(MonoIcon, L"Monochrome tray icon", mono);
        AppendMenu(appearance, MF_SEPARATOR, 0, nullptr);
        const wchar_t *names[Parts] = {L"Popup icon", L"Title", L"HDR / SDR button", L"Display selector",
            L"Brightness", L"SDR brightness when available", L"Extra dim", L"Presets",
            L"Status line", L"Link displays", L"Clear dimming", L"Three-dot menu", L"Slider titles", L"Slider percentages"};
        for (int i = 0; i < Parts; ++i)
            option(FirstPart + i, names[i], shown(Part(i)));
        AppendMenu(appearance, MF_SEPARATOR, 0, nullptr);
        AppendMenu(appearance, MF_STRING, ResetAppearance, L"Reset appearance");
        AppendMenu(root, MF_POPUP, UINT_PTR(appearance), L"Appearance");
        if (!shown(Selector))
            add(SelectDisplay, L"Select display…");
        if (!shown(Linking))
            add(ToggleLink, L"Link displays", view.linked);
        if (!shown(Extra) && offerDim())
            add(79, L"Use main display dimming…", false, !scanning);
        if (canMakeMain())
            add(makeMainCommand, L"Use as main display…");
        add(2, L"Refresh displays");
        if (!screens.empty()) {
            auto &d = screens[selected];
            add(38, L"Extra dim follows Windows brightness", d.follow,
                d.follow || (!d.clone && !d.instance.empty() && !scanning));
        }
        if (!screens.empty() && follows(screens[selected]))
            add(74, L"Edit dim offset", editOffset, paused.empty());
        add(3, L"Include taskbar", includeBar);
        add(77, L"Dim system popups (single SDR display)", desktopEffect.enabled, includeBar);
        add(78, L"Dim mouse pointer", pointer.enabled);
        add(37, L"Scroll over tray icon", wheelEnabled);
        add(12, L"Global keyboard shortcuts", shortcuts);
        add(4, L"Dim after " + to_wstring(idleMinutes) + L" min idle", autoIdle);
        add(36, theme == 0   ? L"Theme: Windows → Light"
                : theme == 1 ? L"Theme: Light → Dark"
                             : L"Theme: Dark → Windows");
        add(30, L"Start with Windows", startup::enabled());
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
        add(5, L"Schedule presets", schedule);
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
        HMENU storageMenu = CreatePopupMenu();
        AppendMenu(storageMenu, MF_STRING, OpenFolder, L"Open current folder");
        AppendMenu(storageMenu, MF_STRING, ChooseFolder, L"Choose folder…");
        AppendMenu(storageMenu, MF_STRING, DefaultFolder, L"Use default on next launch");
        AppendMenu(root, MF_POPUP, UINT_PTR(storageMenu), L"Settings location");
        add(76, L"About Dimmer Native");
        add(11, L"Exit Dimmer");
    }
    POINT p;
    GetCursorPos(&p);
    menuOpen = true;
    SetForegroundWindow(window);
    unsigned menuGeneration = generation;
    PopupStyle style;
    style.prepare(root, p, view.light, shades.tint,
                  monitorOpacity(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST)));
    activeStyle = &style;
    int id = TrackPopupMenuEx(root, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, window, nullptr);
    activeStyle = nullptr;
    DestroyMenu(root);
    finishMenu();
    if (!id && GetForegroundWindow() != window)
        ShowWindow(window, SW_HIDE);
    PostMessage(window, WM_NULL, 0, 0);
    message.clear();
    if ((menuGeneration != generation || locked) && id != 11 && id != 9)
        return;
    if (id >= FirstPart && id < int(FirstPart) + int(Parts)) {
        hidden ^= 1 << (id - FirstPart);
        save(slim ? L"SlimHiddenParts" : L"HiddenParts", hidden);
        if (!slim)
            normalMask = hidden;
    }
    if (id >= 100 && size_t(id - 100) < screens.size()) {
        selected = id - 100;
        preferredDisplay = screens[selected].key;
    }
    if (id >= 20 && id <= 22 && !screens.empty()) {
        int i = id - 20;
        auto &d = screens[selected];
        if (d.range[Light].value >= 0)
            presets[i][0] = d.range[Light].value;
        presets[i][1] = chosenShade(d);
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
    case 74:
        editOffset = !editOffset;
        if (editOffset && !IsWindowVisible(window))
            openPanel();
        break;
    case autoCommand:
    case 71:
    case 72:
    case 73:
        material = id == autoCommand ? autoMaterial : id - 71;
        save(L"Backdrop", material);
        updateTheme();
        break;
    case SlimMode:
        slim = !slim;
        hidden = slim ? int(GetPrivateProfileInt(L"Dimmer", L"SlimHiddenParts", slimMask, ini.c_str())) : normalMask;
        save(L"Slim", slim);
        break;
    case MonoIcon:
        mono = !mono;
        save(L"MonoIcon", mono);
        refreshIcon();
        break;
    case ResetAppearance:
        material = autoMaterial;
        save(L"Backdrop", material);
        updateTheme();
        hidden = normalMask = 0;
        mono = slim = false;
        save(L"SlimHiddenParts", slimMask);
        save(L"HiddenParts", 0);
        save(L"MonoIcon", 0);
        save(L"Slim", 0);
        refreshIcon();
        break;
    case SelectDisplay:
        menu(true);
        break;
    case ToggleLink:
        toggleLink();
        break;
    case 38:
        if (!screens.empty()) {
            auto &d = screens[selected];
            setFollow(d, !d.follow);
            sampleWindows();
            apply();
        }
        break;
    case 78:
        pointer.enabled = !pointer.enabled;
        save(L"DimPointer", pointer.enabled);
        apply();
        break;
    case 79:
        askDimChoice();
        break;
    case makeMainCommand:
        askMakeMain();
        break;
    case 37:
        wheelEnabled = !wheelEnabled;
        save(L"Scroll", wheelEnabled);
        if (!wheelEnabled)
            stopWheel();
        break;
    case 30:
        if (auto problem = startup::toggle()) {
            menuOpen = true;
            MessageBoxW(window, problem, L"Start with Windows", MB_OK | MB_ICONINFORMATION);
            finishMenu();
        }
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
    case 77:
        desktopEffect.enabled = !desktopEffect.enabled;
        save(L"DimSystemPopups", desktopEffect.enabled);
        apply();
        break;
    case 3:
        includeBar = !includeBar;
        save(L"IncludeTaskbar", includeBar);
        apply();
        break;
    case 4:
        autoIdle = !autoIdle;
        save(L"Idle", autoIdle);
        tick();
        timers();
        break;
    case 5:
        schedule = !schedule;
        save(L"Schedule", schedule);
        scheduledSlots.clear();
        tick();
        timers();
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
    case OpenFolder:
        if (!ini.empty())
            ShellExecuteW(window, L"open", std::filesystem::path(ini).parent_path().c_str(),
                          nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case ChooseFolder:
    case DefaultFolder:
        menuOpen = true;
        changeSettingsFolder(id == DefaultFolder);
        finishMenu();
        break;
    case 76:
        openPanel(true);
        break;
    case 11:
        lifecycle::record("menu-exit");
        PostMessage(window, WM_CLOSE, 0, 0);
        break;
    }
    paint();
}

void activate(Control c) {
    switch (c) {
    case InheritDim:
        askDimChoice();
        break;
    case AboutBack:
        openPanel();
        break;
    case LessDim:
    case MoreDim:
    case ResetOffset: {
        if (locked || scanning || !editOffset || screens.empty() || !paused.empty())
            return;
        auto &d = screens[selected];
        if (!follows(d))
            return;
        int next = c == ResetOffset ? 0 : std::clamp(d.dimOffset + (c == MoreDim ? 1 : -1), -maxShade, maxShade);
        setOffset(d, next);
        flushDimming();
        apply();
        break;
    }
    case HdrButton: {
        if (locked || scanning || !hdrPending.empty() || screens.empty())
            break;
        auto &d = screens[selected];
        if (!canToggle(d)) {
            message = L"HDR unavailable on this display";
            paint();
            break;
        }
        message.clear();
        hdrPending = d.key;
        desiredHdr = d.hdr == Hdr::Off ? 1 : 0;
        worker.submit({generation, d.key, SetHdr, desiredHdr, ++serial});
        paint();
        break;
    }
    case Device:
        menu(true);
        break;
    case Menu:
        menu(false);
        break;
    case Link:
        toggleLink();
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
        c == Shade ? chosenShade(d) : d.range[c == WhiteLevel ? Sdr : Light].value;
    if (n >= 0)
        adjust(c, n + delta);
}
HICON icon() {
    Bitmap image(32, 32, PixelFormat32bppARGB);
    Graphics g(&image);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.Clear(Color(0, 0, 0, 0));
    g.ScaleTransform(1.25f, 1.25f);
    DWORD light = 0, size = sizeof light;
    if (mono)
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    sun(g, 13, 13, mono ? (light ? 0xff151515 : 0xffffffff) : amber);
    HICON h{};
    image.GetHICON(&h);
    return h;
}
void refreshIcon() {
    auto next = icon();
    if (!next)
        return;
    auto old = tray.hIcon;
    tray.hIcon = next;
    auto update = tray;
    update.uFlags = NIF_ICON;
    Shell_NotifyIcon(NIM_MODIFY, &update);
    if (old)
        DestroyIcon(old);
}
bool registerTray() {
    tray.hWnd = window;
    tray.uID = 1;
    tray.uCallbackMessage = trayEvent;
    tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    wcscpy_s(tray.szTip, L"Dimmer · Brightness and extra dim");
    if (!Shell_NotifyIcon(NIM_ADD, &tray) && !Shell_NotifyIcon(NIM_MODIFY, &tray))
        return false;
    tray.uVersion = NOTIFYICON_VERSION_4;
    if (Shell_NotifyIcon(NIM_SETVERSION, &tray))
        return true;
    Shell_NotifyIcon(NIM_DELETE, &tray);
    return false;
}
constexpr UINT trayRetryDelay(unsigned failures) {
    return std::min(30000u, 1000u << std::min(5u, failures - 1));
}
constexpr UINT_PTR trayNoticeTimer = 21;
bool trayNotice = false;
void cancelTrayNotice(bool dismiss) {
    if (!trayNotice)
        return;
    trayNotice = false;
    KillTimer(window, trayNoticeTimer);
    if (dismiss && GetForegroundWindow() != window && !menuOpen)
        ShowWindow(window, SW_HIDE);
}
void handleTrayResult(bool registered) {
    KillTimer(window, 5);
    if (registered) {
        lifecycle::record("tray-ready", trayFailures);
        if (trayFailures) {
            trayFailures = 0;
            cancelTrayNotice(true);
            if (IsWindowVisible(window))
                place(false);
            apply();
            paint();
        }
        return;
    }
    // Leave saved levels intact, but never strand a user behind a dark overlay.
    if (!trayFailures) {
        dimPointer(0);
        releaseEffect();
        shades.clear();
    }
    ++trayFailures;
    if (trayFailures == 1)
        paint();
    if (trayFailures == 6 || (trayFailures > 6 && (trayFailures - 6) % 60 == 0))
        lifecycle::record("tray-retrying-30s", trayFailures);
    if (trayFailures == 6 && !selfTest && !locked && !menuOpen && !IsWindowVisible(window)) {
        view.about = false;
        place(false);
        ShowWindow(window, SW_SHOWNOACTIVATE);
        trayNotice = true;
        if (!SetTimer(window, trayNoticeTimer, 10000, nullptr))
            cancelTrayNotice(true);
    }
    if (trayFailures <= 5)
        lifecycle::record("tray-unavailable", trayFailures);
    if (!SetTimer(window, 5, trayRetryDelay(trayFailures), nullptr)) {
        lifecycle::record("tray-timer-failed");
        PostQuitMessage(1);
    }
}
// Listen only while the panel is visible or the icon is being hovered.
// Explorer may handle taskbar clicks without changing the foreground window.
RECT wheelRect{};
bool wheelActive = false, mouseListening = false;
int wheelRemainder = 0;
void listenForMouse(bool needed) {
    if (mouseListening == needed)
        return;
    RAWINPUTDEVICE mouse{1, 2, DWORD(needed ? RIDEV_INPUTSINK : RIDEV_REMOVE), needed ? window : nullptr};
    if (RegisterRawInputDevices(&mouse, 1, sizeof(mouse)))
        mouseListening = needed;
}
void stopWheel() {
    KillTimer(window, 6);
    wheelActive = false;
    wheelRemainder = 0;
    listenForMouse(!locked && IsWindowVisible(window));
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
    listenForMouse(true);
    wheelActive = mouseListening;
    if (wheelActive)
        SetTimer(window, 6, 150, nullptr);
}
void dismissPanel() {
    if (!IsWindowVisible(window))
        return;
    endEntry();
    view.about = false;
    dismissed = GetTickCount64();
    SetTimer(window, 3, 120, nullptr);
    SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOACTIVATE | SWP_NOMOVE |
                 SWP_NOSIZE | SWP_NOZORDER);
    listenForMouse(!locked && wheelActive);
    motionStart = 0;
    KillTimer(window, 14);
}
void outsidePress(POINT point) {
    RECT panel{};
    if (!IsWindowVisible(window) || menuOpen || dragging != None || GetCapture() == window ||
        !GetWindowRect(window, &panel) || PtInRect(&panel, point))
        return;
    dismissPanel();
}
void mouseInput(LPARAM lp) {
    RAWINPUT input{};
    UINT bytes = sizeof(input);
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &input, &bytes, sizeof(RAWINPUTHEADER)) ==
            UINT(-1) || input.header.dwType != RIM_TYPEMOUSE)
        return;
    const auto flags = input.data.mouse.usButtonFlags;
    if (flags & (RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN | RI_MOUSE_MIDDLE_BUTTON_DOWN |
                 RI_MOUSE_BUTTON_4_DOWN | RI_MOUSE_BUTTON_5_DOWN)) {
        DWORD pos = GetMessagePos();
        outsidePress({short(LOWORD(pos)), short(HIWORD(pos))});
    }
    if (!(flags & RI_MOUSE_WHEEL) || !wheelActive || !onIcon())
        return;
    wheelRemainder += short(input.data.mouse.usButtonData);
    int steps = wheelRemainder / WHEEL_DELTA;
    wheelRemainder %= WHEEL_DELTA;
    if (steps)
        step((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? Shade : Brightness, stepSize * steps);
}
void CALLBACK shellEvent(HWINEVENTHOOK, DWORD event, HWND h, LONG object, LONG, DWORD, DWORD) {
    if (!h || object != OBJID_WINDOW)
        return;
    if (event == EVENT_OBJECT_HIDE)
        return;
    if (event == EVENT_SYSTEM_FOREGROUND && profiles && !locked && !scanning && !screens.empty() &&
        paused.empty())
        SetTimer(window, 4, 80, nullptr);
    if (shades.windows.empty() || !includeBar)
        return;
    HWND root = GetAncestor(h, GA_ROOT);
    if (event != EVENT_SYSTEM_FOREGROUND && h != GetDesktopWindow() && !shellSurface(root))
        return;
    requestRepair();
}
LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (restartMsg && msg == restartMsg) {
        lifecycle::record("taskbar-created");
        handleTrayResult(registerTray());
        SetTimer(h, 2, 450, nullptr);
        return 0;
    }
    int x = int(short(LOWORD(lp)) / scale), y = int(short(HIWORD(lp)) / scale);
    switch (msg) {
    case WM_MEASUREITEM:
        if (activeStyle && activeStyle->measure(reinterpret_cast<MEASUREITEMSTRUCT *>(lp)))
            return TRUE;
        break;
    case WM_DRAWITEM:
        if (activeStyle && activeStyle->draw(reinterpret_cast<DRAWITEMSTRUCT *>(lp)))
            return TRUE;
        break;
    case WM_DWMCOMPOSITIONCHANGED:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
    case WM_THEMECHANGED:
        if (window)
            updateTheme();
        break;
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
                    resumePaused();
                    setShade(d, c.value);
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
        int oldHeight = height;
        arrange();
        if (height != oldHeight && IsWindowVisible(h))
            place();
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        if (r.right && r.bottom) {
            // Preserve premultiplied alpha when copying to the extended DWM frame.
            size_t needed = size_t(r.right) * size_t(r.bottom);
            if (paintPixels.size() != needed)
                paintPixels.resize(needed);
            Bitmap bitmap(r.right, r.bottom, r.right * 4, PixelFormat32bppPARGB,
                          reinterpret_cast<BYTE *>(paintPixels.data()));
            {
                Graphics buffer(&bitmap);
                render(buffer, view, scale, useBackdrop);
                // The flyout sits above the passive shade. Match its actual monitor, not the selected one.
                auto monitor = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
                shadePanel(buffer, r.right, r.bottom, shades.tint, monitorOpacity(monitor));
            }
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), r.right, -r.bottom, 1, 32, BI_RGB};
            SetDIBitsToDevice(dc, 0, 0, r.right, r.bottom, 0, 0, 0, r.bottom, paintPixels.data(), &info,
                              DIB_RGB_COLORS);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SHOWWINDOW:
        if (!wp) {
            cancelTrayNotice(false);
            view.about = false;
            KillTimer(h, 14);
            motionStart = 0;
        }
        listenForMouse(!locked && (wp || wheelActive));
        if (!wp)
            endEntry();
        break;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE)
            cancelTrayNotice(false);
        if (LOWORD(wp) == WA_INACTIVE && !menuOpen)
            dismissPanel();
        return 0;
    case WM_MOUSEMOVE: {
        Control c = hit(x, y);
        if (c != view.hover) {
            view.hover = c;
            paint();
        }
        TRACKMOUSEEVENT e{sizeof(e), TME_LEAVE, h, 0};
        TrackMouseEvent(&e);
        if (dragging != None) {
            int value = sliderValue(x, dragging == Shade ? maxShade : 100, dragging);
            if (value != lastDragSample) {
                lastDragSample = value;
                adjust(dragging, value);
            }
        }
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
            if (valueHit(c, x, y)) {
                editing = c;
                view.focus = c;
                paint();
                return 0;
            }
            if (shown(SliderTitles) && y < boxes[c].y + 28)
                return 0;
            dragging = c;
            SetCapture(h);
            lastDragSample = sliderValue(x, c == Shade ? maxShade : 100, c);
            adjust(c, lastDragSample);
        } else
            activate(c);
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        if (dragging == Shade)
            paint();
        dragging = None;
        lastDragSample = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        return 0;
    case WM_MOUSEWHEEL: {
        POINT cursor{short(LOWORD(lp)), short(HIWORD(lp))};
        if (ScreenToClient(h, &cursor)) {
            auto c = hit(int(cursor.x / scale), int(cursor.y / scale));
            if (c == Shade || c == WhiteLevel || c == Brightness)
                step(c, GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 5 : -5);
        }
        return 0;
    }
    case WM_CONTEXTMENU:
        if (!menuOpen)
            menu(false);
        return 0;
    case WM_KEYDOWN:
        if (view.about && (wp == VK_ESCAPE || wp == VK_BACK)) {
            openPanel();
            return 0;
        }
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
                if (value > (control == Shade ? maxShade : 100))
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
            int direction = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
            do {
                int i = view.focus + direction;
                view.focus = Control(i < 1 ? Count - 1 : i >= Count ? 1 : i);
            } while (!boxes[view.focus].w);
            paint();
        }
        if ((wp == VK_RETURN || wp == VK_SPACE) && !(lp & (1LL << 30)))
            activate(view.focus);
        if ((view.focus == Shade || view.focus == Brightness || view.focus == WhiteLevel) &&
            (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP || wp == VK_DOWN))
            step(view.focus == Shade        ? Shade
                 : view.focus == WhiteLevel ? WhiteLevel
                                            : Brightness,
                 wp == VK_LEFT || wp == VK_DOWN ? -5 : 5);
        return 0;
    case WM_HOTKEY:
        if (wp == 1)
            clearShade();
        else if (wp >= 2 && wp <= 5 && !locked && (wp >= 4 || !scanning)) {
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
                            resumePaused();
                            setShade(d, shadeFor(d) + delta);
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
        mouseInput(lp);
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
        // Dock hubs, keyboards and mice send the same notifications. Probe the
        // layout before interrupting a gesture, a confirmation or a hardware write.
        if (window && (wp == DBT_DEVNODES_CHANGED || wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE))
            SetTimer(h, 12, 600, nullptr);
        return TRUE;
    case WM_DISPLAYCHANGE:
        releaseEffect();
        [[fallthrough]];
    case WM_SETTINGCHANGE:
        // 0x2029 is the undocumented pointer size change sent by Windows Settings.
        if (msg == WM_SETTINGCHANGE && (wp == SPI_SETCURSORS || wp == 0x2029)) {
            pointer.schemeChanged();
            dimPointer(pointerTarget);
            return 0;
        }
        if (msg == WM_SETTINGCHANGE && window)
            updateTheme();
        if (msg == WM_SETTINGCHANGE && wp != SPI_SETWORKAREA) {
            if (window)
                SetTimer(h, 12, 600, nullptr);
            return 0;
        }
        if (window) {
            invalidateInventory();
            if (msg == WM_DISPLAYCHANGE)
                restoreKnown();
            SetTimer(h, 2, 400, nullptr);
        }
        return 0;
    case WM_TIMECHANGE:
        if (window && !locked) {
            tick();
            timers();
        }
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_POWERSETTINGCHANGE && lp) {
            auto ps = reinterpret_cast<const POWERBROADCAST_SETTING *>(lp);
            if (brightnessNotify && !locked && IsEqualGUID(ps->PowerSetting, guidCurrentMonitorBrightness)) {
                DWORD level = MAXDWORD;
                if (ps->DataLength >= sizeof level)
                    memcpy(&level, ps->Data, sizeof level);
                confirmReading = !adoptLevel(level);
                SetTimer(h, 13, followTimerInterval(true, true), nullptr);
                // Coalesce rapid key repeats and read the authoritative value after the driver settles.
                SetTimer(h, 20, confirmReading ? 80 : 1000, nullptr);
            }
            return TRUE;
        }
        if (material == autoMaterial && (wp == PBT_APMPOWERSTATUSCHANGE || wp == PBT_APMRESUMEAUTOMATIC))
            updateTheme();
        if (wp == PBT_APMSUSPEND) {
            lifecycle::record("suspend");
            if (brightnessNotify) {
                UnregisterPowerSettingNotification(brightnessNotify);
                brightnessNotify = nullptr;
                KillTimer(h, 13);
                KillTimer(h, 20);
            }
            releaseEffect();
            invalidateInventory();
        }
        if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            lifecycle::record("resume");
            if (!locked && !restoreStarted)
                restoreStarted = GetTickCount64();
            resumeDisplays();
            SetTimer(h, 2, 750, nullptr);
            timers();
        }
        return TRUE;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK) {
            lifecycle::record("lock");
            locked = true;
            invalidateInventory();
            stopWheel();
            dimPointer(0);
            releaseEffect();
            shades.clear();
            ShowWindow(h, SW_HIDE);
        }
        if (wp == WTS_SESSION_UNLOCK) {
            lifecycle::record("unlock");
            locked = false;
            restoreStarted = GetTickCount64();
            rescan();
            restoreKnown();
            tick();
            lifecycle::record("shade-restored-ms", DWORD(GetTickCount64() - restoreStarted));
        }
        return 0;
    case WM_TIMER:
        if (wp == trayNoticeTimer) {
            cancelTrayNotice(true);
            return 0;
        }
        if (wp == 14) {
            if (motionStart && IsWindowVisible(h)) {
                double left = std::max(0.0, 1.0 - (GetTickCount64() - motionStart) / 140.0);
                RECT bounds{};
                GetWindowRect(h, &bounds);
                int nextY = restingY + int(offsetY * left * left * left);
                if (nextY != bounds.top)
                    SetWindowPos(h, nullptr, bounds.left, nextY, 0, 0,
                                 SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
                if (left > 0)
                    return 0;
            }
            motionStart = 0;
            KillTimer(h, 14);
            return 0;
        }
        if (wp != 4 && wp != 6 && wp != 9 && wp != 10 && wp != 13)
            KillTimer(h, wp);
        if (wp == pointerTimer)
            refreshPointer();
        if (wp == settingsTimer && retrySettings()) {
            lifecycle::record("settings-ready");
            restoreSaved();
            rescan();
            timers();
        }
        if (wp == overlayTimer && !locked)
            apply();
        if (wp == 19 && desktopEffect.active) {
            if (locked || scanning)
                releaseEffect();
            else
                apply();
        }
        if (wp == 10 || wp == 13)
            for (auto &job : worker.take())
                complete(job);
        if (wp == 13 || wp == 20) {
            // A second key press during WMI I/O needs one trailing read, not fast polling.
            if (wp == 20 && sampling)
                sampleAgain = true;
            else if (!sampleWindows(wp == 20) && wp == 20 && brightnessNotify && confirmReading)
                SetTimer(h, 20, 1500, nullptr);
        }
        if (wp == 10 && desktopEffect.enabled && !scanning && !locked && !menuOpen && dragging == None)
            apply();
        if (wp == 10 || wp == 12)
            queueProbe(wp == 12);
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
        if (wp == saveRetryTimer) {
            flushDimming();
            paint();
        }
        if (wp == 7 && GetForegroundWindow() != h)
            ShowWindow(h, SW_HIDE);
        if (wp == 6 && !onIcon())
            stopWheel();
        if (wp == 2) {
            rescan();
            if (IsWindowVisible(h))
                place();
        }
        if (wp == 17)
            leadingRepair = false;
        if ((wp == 3 || wp == 15 || wp == 17 || wp == 18 || (wp == 10 && hookFallback)) &&
            includeBar && !locked && !shades.windows.empty()) {
            if (menuOpen)
                deferredRepair = true;
            else if (shades.behindShell()) {
                bool raised = shades.raise(h);
                if (wp == 18 && (!raised || shades.behindShell()))
                    displayEvent(raised ? "shell-still-above" : "shell-raise-failed");
            }
        }
        if (wp == 4) {
            tick();
            timers();
        }
        if (wp == 5 && trayFailures)
            handleTrayResult(registerTray());
        return 0;
    case WM_ENDSESSION:
        if (!wp)
            return 0;
        pointer.restore();
        releaseEffect();
        persist();
        lifecycle::record("session-end", DWORD(lp));
        PostQuitMessage(0);
        return 0;
    case WM_CLOSE:
        lifecycle::record("close");
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}

#include "display_setup_test.hpp"

int check(bool overlay, bool verifyBacklight) {
    std::ofstream out("Dimmer-check.txt");
    int errors = 0;
    auto expect = [&](bool ok, const char *name) {
        out << (ok ? "PASS " : "FAIL ") << name << "\n";
        if (!ok)
            errors++;
    };
    Job inventory{1, {}}, probeJob{1, {}};
    probeJob.probe = true;
    expect(!Worker::supersedes(probeJob, inventory) && !Worker::supersedes(inventory, probeJob) &&
           Worker::supersedes(probeJob, probeJob), "probes never coalesce with inventory reads");
    expect(DesktopEffectTest::run(), "retry failed color restore without touching external transforms");
    auto neutral = DesktopEffect::shade(0, 0);
    auto dimmed = DesktopEffect::shade(64, 0);
    auto rounded = dimmed;
    rounded.v[1][0] = -0.f;
    expect(DesktopEffect::same(dimmed, rounded), "negative zero retains desktop effect ownership");
    rounded.v[0][0] += 0.0000001f;
    expect(DesktopEffect::confirms(dimmed, rounded) && !DesktopEffect::same(dimmed, rounded) &&
           !DesktopEffect::confirms(dimmed, neutral), "readback tolerance does not weaken ownership checks");
    expect(DesktopEffect::same(neutral, DesktopEffect::shade(0, RGB(60,19,0))) &&
           !DesktopEffect::same(neutral, dimmed) && dimmed.v[0][0] > .359f && dimmed.v[0][0] < .361f &&
           dimmed.v[3][3] == 1 && DesktopEffect::shade(99, 0).v[1][1] == 1.f - .9f,
           "desktop dimming maps RGB and preserves alpha and visibility cap");
    expect(DesktopEffect::eligible(1, Hdr::Unsupported, false, true) &&
           !DesktopEffect::eligible(1, Hdr::Active, false, true) &&
           !DesktopEffect::eligible(2, Hdr::Off, false, true) &&
           !DesktopEffect::eligible(1, Hdr::Off, true, true) &&
           !DesktopEffect::eligible(1, Hdr::Off, false, false) && !desktopEffect.enabled,
           "desktop color effect excludes HDR, clones, separate monitors and self-tests");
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
    layout(true);
    expect(view.hdrEnabled && hit(265, 30) == HdrButton, "HDR button enabled and hit tested");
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
    expect(view.hdrEnabled, "HDR capable display can switch back on");
    for (auto mode : {Hdr::Unsupported, Hdr::Mirrored, Hdr::Unknown, Hdr::LegacyColor}) {
        screens[0].hdr = mode;
        activate(HdrButton);
        expect(hdrPending.empty(), "unsupported HDR switch blocked");
    }
    KillTimer(window, 11);
    recoveryStep = 0;
    screens.clear();
    levels.clear();
    message.clear();
    expect(sliderValue(-30, 75) == 0 && sliderValue(336, 75) == 75 && sliderValue(600, 100) == 100 &&
               hit(20, 351) == Day && hit(20, 215) == WhiteLevel,
           "panel mapping");
    wchar_t exe[] = L"DimmerNative", all[] = L"--All", offset[] = L"--Offset=-10", invalid[] = L"--Dim=91";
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
    expect(PopupStyle::blend(RGB(255, 255, 255), 0, 143) == RGB(112, 112, 112),
           "menu follows panel shade");
    expect(shellPanelHost(L"C:\\Windows\\System32\\ShellHost.exe") &&
           shellPanelHost(L"ShellExperienceHost.exe") && shellPanelHost(L"WIDGETS.EXE") &&
           !shellPanelHost(L"msedgewebview2.exe") && !shellPanelHost(L"otherWidgets.exe") &&
           !shellSurface(window), "recognize notification and Widgets hosts without generic app windows");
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
    SendMessage(window, WM_KEYDOWN, '9', 0);
    SendMessage(window, WM_KEYDOWN, '1', 0);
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
    {
        auto &d = screens[1];
        d.instance = L"internal";
        setFollow(d, true);
        d.follow = false;
        loadLimits(d);
        d.windowsLevel = 38;
        expect(follows(d) && shadeFor(d) == 62 && levels[d.key] == 37 && !follows(screens[0]),
               "Windows follow persists per panel and preserves manual dim");
        d.dimOffset = -12;
        expect(shadeFor(d) == 50, "negative offset brightens without hardware change");
        d.dimOffset = 75;
        expect(shadeFor(d) == 90, "offset remains bounded");
        WritePrivateProfileString(d.key.c_str(), L"DimOffset", L"-12", ini.c_str());
        loadLimits(d);
        expect(d.dimOffset == -12, "signed offset round trip");
        WritePrivateProfileString(d.key.c_str(), L"DimOffset", L"0", ini.c_str());
        d.dimOffset = 0;
        d.windowsLevel = 0;
        expect(shadeFor(d) == 75, "Windows follow respects visibility cap");
        d.windowsLevel = 3;
        d.dimOffset = 1;
        bool darker = shadeFor(d) == 76;
        d.dimOffset = -1;
        expect(darker && shadeFor(d) == 74, "each offset step works at minimum Windows brightness");
        d.dimOffset = 17;
        auto live = d;
        live.identified = true;
        live.windowsLevel = -1;
        live.instance.clear();
        live.bounds = {10, 20, 810, 620};
        auto absent = d;
        absent.key = L"absent";
        auto kept = rebase({d, absent}, {live});
        expect(kept.size() == 1 && shadeFor(kept[0]) == 90 && kept[0].bounds.left == 10 &&
                   kept[0].instance == d.instance,
               "resume reuses known levels on current geometry before hardware replies");
        {
            vector<Display> held;
            held.swap(screens);
            auto first = live, second = live;
            first.key = L"dock-1", first.order = 2, first.bounds = first.work = {};
            second.key = L"dock-2", second.order = 1, second.bounds = second.work = {};
            screens = {first, second};
            screens[1].instance = L"internal", screens[1].windowsLevel = 40;
            screens[1].follow = true;
            setShade(screens[1], 69);
            restoreKnown({first});
            bool alone = screens.size() == 1 && setup.pending.empty() &&
                         GetPrivateProfileInt(L"dock-2", L"DimOffset", 0, ini.c_str()) == 9;
            restoreKnown({first, second});
            expect(alone && screens.size() == 2 && screens[0].key == L"dock-2" && shadeFor(screens[0]) == 69,
                   "displays returning one at a time keep their levels, offsets and order");
            seen.clear();
            shades.clear();
            preferredDisplay.clear();
            selected = 0;
            held.swap(screens);
        }
        live.clone = true;
        expect(rebase({d}, {live}).empty(), "resume restore skips mirrored displays");
        d.windowsLevel = 60;
        setShade(d, 55);
        bool tracked = follows(d) && shadeFor(d) == 55 && d.dimOffset == 15;
        d.windowsLevel = 80;
        expect(tracked && shadeFor(d) == 35 && levels[d.key] == 37, "slider adjusts the offset without ending follow");
        remember();
        persist();
        KillTimer(window, 8);
        d.dimOffset = 0;
        loadLimits(d);
        expect(d.dimOffset == 15 && setup.pending.empty(), "slider offset saved");
        {
            Display early{};
            early.key = d.key;
            early.identified = true;
            loadLimits(early);
            bool held = shadeFor(early) == 35 && early.range[Light].value < 0;
            vector<Display> others{early};
            others.swap(screens);
            Job report{generation, {}};
            report.sample = true;
            report.serial = serial;
            report.result = {early};
            report.result[0].instance = L"internal_0";
            report.result[0].windowsLevel = report.result[0].range[Light].value = 60;
            complete(report);
            expect(held && screens[0].instance == L"internal_0" && screens[0].range[Light].value == 60 &&
                       shadeFor(screens[0]) == 55,
                   "the saved reading sets the shade at sign-in until Windows reports one");
            screens[0].instance.clear();
            screens[0].windowsLevel = screens[0].range[Light].value = -1;
            complete(report);
            expect(tracking(screens[0]) && shadeFor(screens[0]) == 55,
                   "a following panel that Windows lists late starts tracking on the first reading");
            shades.clear();
            others.swap(screens);
        }
        paused = levels;
        expect(shadeFor(d) == 0 && chosenShade(d) == 35, "preset saved while paused keeps the chosen dim");
        paused.clear();
        live.clone = false;
        vector<Display> silent{live};
        keepReadings(silent, {d});
        silent[0].follow = true;
        silent[0].dimOffset = 15;
        expect(shadeFor(silent[0]) == 35 && silent[0].range[Light].value < 0,
               "missing reading after wake keeps the last level and retries");
        shades.failTest = true;
        auto before = levels;
        apply();
        bool retrying = overlayFailures == 1 && d.follow && levels == before && KillTimer(window, overlayTimer);
        shades.failTest = false;
        apply();
        expect(retrying && !overlayFailures && message.empty(), "overlay failure keeps settings and recovers");
        shades.clear();
        {
            // Opaque white, screen-inverting and half-transparent black over transparent.
            vector<uint32_t> black(16), white(16, 0xffffff);
            black[0] = 0xffffff;
            black[5] = 0xffffff, white[5] = 0;
            white[15] = 0x7f7f7f;
            PointerDim::Shape s{32512, 4, {1, 2}, {PointerDim::combine(black, white, 4)}, {3, 5}};
            auto &px = s.frames[0].pixels;
            expect(PointerDim::dim(px[0], 75, 0) == 0xff404040 && px[5] == 0xffffffff && px[6] == 0xff000000 &&
                       px[15] >> 24 == 128 && !(px[3] >> 24),
                   "pointer dims like the shade and inverting pointers get an edge");
            s.frames.push_back(s.frames[0]);
            auto ani = PointerDim::aniFile(s, 50, 0);
            expect(PointerDim::steps(ani) == s.rates && PointerDim::steps({ani.begin(), ani.begin() + 20}).empty() &&
                       PointerDim::steps(PointerDim::curFile(s, s.frames[0], 50, 0)).empty(),
                   "animated pointers keep frames and timing");
        }
        d.dimOffset = 0;
        WritePrivateProfileString(d.key.c_str(), L"DimOffset", L"0", ini.c_str());
        auto xml = startup::taskXml(L"C:\\A & B\\DimmerNative.exe", startup::userSid());
        expect(xml.find(L"A &amp; B") != wstring::npos && xml.find(L"PT0S") != wstring::npos &&
                   xml.find(L"<UserId>S-1-") != wstring::npos &&
                   xml.find(L"<DisallowStartIfOnBatteries>false") != wstring::npos,
               "sign-in task runs on battery without a time limit");
        d.windowsLevel = 100;
        expect(shadeFor(d) == 0, "full Windows brightness clears extra dim");
        d.windowsLevel = -1;
        expect(shadeFor(d) == 37, "missing reading falls back to manual dim");
        d.windowsLevel = 38;
        d.clone = true;
        expect(shadeFor(d) == 37, "mirrored display excluded");
        d.clone = false;
        paused = levels;
        expect(shadeFor(d) == 0, "pause overrides Windows follow");
        paused.clear();
        setFollow(d, false);
        loadLimits(d);
        expect(!d.follow && shadeFor(d) == 37, "manual dim restored on leaving Windows follow");
        d.instance.clear();
    }
    levels.clear();
    autoIdle = true;
    KillTimer(window, 4);
    paused = {{screens[0].key, 5}, {screens[1].key, 0}};
    WritePrivateProfileString(L"Hotkeys", L"Target5", screens[0].key.c_str(), ini.c_str());
    SendMessage(window, WM_HOTKEY, 5, 0);
    expect(paused.empty() && levels.size() == 2 && levels[screens[0].key] == 0,
           "targeted hotkey retains paused peers");
    expect(KillTimer(window, 4), "hotkey resume schedules automation");
    KillTimer(window, 8);
    levels.clear();
    scanning = true;
    SendMessage(window, WM_HOTKEY, 4, 0);
    expect(levels[screens[selected].key] == stepSize, "extra dim hotkeys work while displays are being read");
    scanning = false;
    KillTimer(window, 8);
    shades.clear();
    levels.clear();
    expect(std::abs(hdrScale(.5) - .562) < .01 && std::abs(hdrScale(.25) - .331) < .01 &&
               std::abs(hdrScale(.1) - .168) < .01 && pointerLevel(75, Hdr::Off) == 75 &&
               pointerLevel(0, Hdr::Active) == 0 && pointerLevel(75, Hdr::Active) == 67,
           "pointer and panel match measured HDR blending");
    paused = {{screens[0].key, 5}, {screens[1].key, 0}};
    step(Shade, -5);
    expect(paused.empty() && levels.size() == 2 && levels[screens[0].key] == 0,
           "shade step restores paused peers");
    expect(KillTimer(window, 4), "slider resume schedules automation");
    KillTimer(window, 8);
    levels.clear();

    // No hardware or visible shade on the synthetic selected display.
    paused = {{screens[0].key, 12}, {screens[1].key, 0}, {L"disconnected", 37}};
    selected = 0;
    view.linked = false;
    screens[0].identified = false;
    WritePrivateProfileString(screens[0].key.c_str(), L"Shade0", L"0", ini.c_str());
    preset(0);
    expect(paused.empty() && levels.contains(screens[1].key) && levels[L"disconnected"] == 37,
           "preset resumes paused peers and preserves disconnected shades");
    expect(KillTimer(window, 4), "preset resume schedules automation");
    paused = levels;
    levels.clear();
    cmd = {cli::Dim};
    cmd.monitor = 1;
    expect(deliver() && paused.empty() && KillTimer(window, 4), "CLI resume schedules automation");
    autoIdle = false;
    int originalHidden = hidden;
    hidden = 1 << SliderPercentages;
    layout(false);
    SendMessage(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(300, boxes[Shade].y + 10));
    expect(dragging == None && editing == None && levels[screens[0].key] == 0,
           "hidden percentage title area does not change dimming");
    hidden = originalHidden;
    // A test sentinel enables the notification path without registering with Windows.
    brightnessNotify = reinterpret_cast<HPOWERNOTIFY>(window);
    KillTimer(window, 13);
    KillTimer(window, 20);
    sampling = true;
    SendMessage(window, WM_TIMER, 20, 0);
    expect(sampleAgain, "overlapping brightness event queues a trailing read");
    Job pendingSample{generation, {}};
    pendingSample.sample = pendingSample.fromBrightnessEvent = true;
    complete(pendingSample);
    expect(!sampling && !sampleAgain && KillTimer(window, 20) && !KillTimer(window, 13),
           "brightness completion schedules trailing read without fast polling");
    {
        struct { // POWERBROADCAST_SETTING with a DWORD of data
            GUID setting = guidCurrentMonitorBrightness;
            DWORD size = sizeof(DWORD), level{};
        } notice;
        auto notify = [&](DWORD level) {
            notice.level = level;
            SendMessage(window, WM_POWERBROADCAST, PBT_POWERSETTINGCHANGE, reinterpret_cast<LPARAM>(&notice));
        };
        Display panel{};
        panel.key = L"panel", panel.instance = L"panel_0";
        panel.identified = panel.follow = true;
        panel.windowsLevel = panel.range[Light].value = 60;
        vector<Display> held{panel};
        held.swap(screens);
        Job reading{generation, {}};
        reading.sample = reading.fromBrightnessEvent = true;
        reading.serial = serial;
        reading.result = {panel};
        notify(45);
        bool moved = shadeFor(screens[0]) == 55 && screens[0].range[Light].value == 45;
        complete(reading);
        expect(moved && shadeFor(screens[0]) == 55 && KillTimer(window, 20) && KillTimer(window, 13),
               "a brightness notification moves the shade at once and outranks an earlier reading");
        screens.push_back(panel);
        screens[1].key = L"other", screens[1].instance = L"other_0";
        notify(30);
        bool unnamed = shadeFor(screens[0]) == 55 && shadeFor(screens[1]) == 40 && KillTimer(window, 20);
        reading.serial = serial;
        reading.result.clear();
        complete(reading);
        bool again = KillTimer(window, 20);
        complete(reading);
        expect(unnamed && again && !KillTimer(window, 20),
               "with two such panels, Dimmer reads them and checks once more");
        KillTimer(window, 13);
        shades.clear();
        held.swap(screens);
    }
    brightnessNotify = nullptr;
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
        auto custom = storage::fileIn(dir.wstring());
        expect(storage::seed(portable, custom) && !storage::seed(portable, custom),
               "custom settings seed never overwrites an existing file");
        settingsPath(false, testExe, dir.wstring());
        expect(ini == custom && GetPrivateProfileInt(L"Dimmer", L"Minute0", 0, ini.c_str()) == 99,
               "custom settings folder takes precedence and preserves values");
        settingsPath(false, testExe, (dir / L"missing").wstring());
        expect(ini == portable && !message.empty(), "missing custom settings fall back to portable");
        auto late = dir / L"late";
        auto lateFile = storage::fileIn(late.wstring());
        CreateDirectoryW(late.c_str(), nullptr);
        WritePrivateProfileString(L"Dimmer", L"Step", L"7", lateFile.c_str());
        WritePrivateProfileString(L"Dimmer", L"Shortcuts", L"0", lateFile.c_str());
        levels[L"fallback"] = 50;
        setup.pending[{L"fallback", L"Shade"}] = 50;
        auto deferred = [&] {
            return !retrySettings(testExe, late.wstring()) && ini == portable && levels[L"fallback"] == 50 &&
                   KillTimer(window, settingsTimer);
        };
        locked = true;
        expect(deferred(), "late settings wait for unlock");
        locked = false;
        menuOpen = true;
        expect(deferred(), "late settings wait for a menu or confirmation to close");
        menuOpen = false;
        dragging = Shade;
        expect(deferred(), "late settings wait for the active slider");
        dragging = None;
        editing = Shade;
        expect(deferred(), "late settings wait for numeric input");
        endEntry();
        expect(retrySettings(testExe, late.wstring()) && ini == lateFile && stepSize == 7 && levels.empty() &&
                   message.empty() && setup.pending.empty() &&
                   !GetPrivateProfileInt(L"fallback", L"Shade", 0, ini.c_str()),
               "settings that appear late replace the fallback without inheriting its levels");
        ini = portable;
        message.clear();
        save(L"Hour1", 3);
        preferences(testExe);
        expect(boundary(0) == 420 && boundary(1) == 1080 && boundary(2) == 1320,
               "reversed INI schedule resets hours and minutes");
        idleMinutes = 5;
    } else {
        expect(false, "create isolated portable test directory");
    }
    checkDisplaySetups(dir, expect);
    ini.clear();
    Wmi wmi;
    wmi.service.Reset();
    vector<Display> none;
    wmi.read(none);
    expect(wmi.service != nullptr, "a dropped WMI connection is restored on the next read");
    wmi.checked(HRESULT(WBEM_E_NOT_SUPPORTED));
    bool kept = wmi.service != nullptr;
    wmi.checked(HRESULT_FROM_WIN32(RPC_S_SERVER_UNAVAILABLE));
    expect(kept && !wmi.service, "only a broken connection triggers a reconnect");
    std::atomic<unsigned> current{2};
    expect(change(wmi, Job{1, L"test"}, &current) == -1, "cancel stale write before hardware access");
    expect(scan(wmi, &current, 1).empty() && !DisplayTopology::query(&current, 1).valid,
           "cancel stale scan and probe before driver work");
#ifdef _MSC_VER
    expect(IsEqualGUID(guidCurrentMonitorBrightness, GUID_VIDEO_CURRENT_MONITOR_BRIGHTNESS),
           "brightness notification matches Windows SDK");
#endif
    expect(followTimerInterval(false, true) == 0 && followTimerInterval(true, true) == 15000 &&
               followTimerInterval(true, false) == 1500,
           "follow brightness uses slow reconciliation poll when event-driven and 1.5s fallback otherwise");
    {
        bool savedProfiles = profiles, savedIdle = autoIdle, savedSchedule = schedule, savedFg = fgHookActive;
        profiles = true;
        autoIdle = false;
        schedule = false;
        fgHookActive = true;
        expect(nextAutomationDelayMs() == 15000, "foreground hook retains a slow profile watchdog");
        fgHookActive = false;
        expect(nextAutomationDelayMs() == 1000, "profiles falls back to 1s poll without foreground hook");
        profiles = false;
        schedule = true;
        int prevProfile = profile;
        profile = -1;
        UINT schedDelay = nextAutomationDelayMs();
        expect(schedDelay >= 1 && schedDelay <= 60000, "schedule uses bounded deadline delay");
        profile = prevProfile;
        profiles = savedProfiles;
        autoIdle = savedIdle;
        schedule = savedSchedule;
        fgHookActive = savedFg;
    }
    clearShellPidCache();
    expect(shellPidCache().empty(), "shell PID cache clears cleanly");
    screens = scan(wmi);
    expect(!screens.empty(), "monitor inventory");
    {
        // Exercise first-launch discovery on this machine without using its live preferences.
        auto file = (dir / L"connected-displays.ini").wstring();
        DisplaySetup machine;
        machine.read(file);
        auto early = displays(), actual = screens;
        bool ok = machine.assign(early, file) && machine.assign(actual, file);
        int mains = 0, pending = 0;
        for (auto &d : actual) {
            mains += d.choice == DimChoice::Main;
            pending += d.choice == DimChoice::Pending;
            if (d.clone || !d.identified)
                ok &= !d.automatic();
            if (!d.clone && d.identified && (d.internal || !d.instance.empty()) && actual.size() == 1)
                ok &= d.choice == DimChoice::Main;
        }
        out << "Real setup: main=" << mains << " pending=" << pending
            << " unidentified=" << actual.size() - mains - pending << "\n";
        expect(ok && mains <= 1 && probeMatches(early, actual), "connected display setup and first-launch identity");
    }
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
    for (auto &d : screens) {
        if (d.instance.empty())
            continue;
        Job sample{3, {}};
        sample.sample = true;
        sample.result.resize(1);
        sample.result[0].key = d.key;
        reader.submit(std::move(sample));
        auto end = GetTickCount64() + 5000;
        bool matched = false;
        while (!matched && GetTickCount64() < end) {
            for (auto &j : reader.take())
                if (j.sample && j.result.size() == 1) {
                    auto &n = j.result.front();
                    n.follow = true;
                    matched = n.instance == d.instance && n.windowsLevel >= 0 && n.windowsLevel <= 100;
                    out << "Windows brightness=" << n.windowsLevel << " mapped dim=" << shadeFor(n) << "\n";
                }
            Sleep(10);
        }
        expect(matched, "read-only Windows follow worker matches built-in panel");
    }
    // Ignore the posted notification and drain explicitly, just like the timer fallback.
    Job missed{3, {}};
    missed.probe = true;
    reader.submit(std::move(missed));
    bool recovered = false;
    auto limit = GetTickCount64() + 5000;
    while (!recovered && GetTickCount64() < limit) {
        for (auto &j : reader.take())
            recovered |= j.generation == 3 && j.probe;
        Sleep(10);
    }
    expect(recovered && reader.take().empty(), "missed worker wakeup drains once");
    reader.stop();
    expect(delivered, "worker cancel, rescan, completion and stop");
    auto live = probeHdr(displays());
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
    layout(false);
    expect(!boxes[WhiteLevel].w && hit(25, 216) == Shade && height == 410, "SDR row collapses on SDR panel");
    for (bool light : {false, true}) {
        PopupStyle style;
        HMENU root = CreatePopupMenu();
        AppendMenu(root, MF_STRING | MF_CHECKED, 1, L"Appearance");
        style.prepare(root, {}, light);
        MEASUREITEMSTRUCT m{ODT_MENU};
        m.itemData = 1;
        bool ok = style.items.empty() || style.measure(&m);
        if (!style.items.empty() && ok) {
            Bitmap bmp(m.itemWidth, m.itemHeight);
            Graphics g(&bmp);
            auto target = g.GetHDC();
            DRAWITEMSTRUCT d{ODT_MENU};
            d.hDC = target;
            d.itemData = 1;
            d.itemState = ODS_CHECKED;
            d.rcItem = {0, 0, LONG(m.itemWidth), LONG(m.itemHeight)};
            ok = style.draw(&d) && GetPixel(target, 0, 0) == style.bg;
            g.ReleaseHDC(target);
        }
        DestroyMenu(root);
        expect(ok, light ? "light dropdown" : "dark dropdown");
    }
    CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
    bool valid = true;
    for (hidden = 0; hidden < (1 << Parts); ++hidden)
        for (bool available : {false, true}) {
            layout(available);
            valid &= (boxes[Menu].w || !shown(Dots)) &&
                     std::any_of(boxes + 1, boxes + Count, [](Box b) { return b.w > 0; }) &&
                     bool(boxes[WhiteLevel].w) == (available && shown(PaperWhite));
            for (int i = 1; i < Count; ++i) {
                auto b = boxes[i];
                if (b.w)
                    valid &= b.y >= 0 && b.y + b.h <= height && hit(b.x + b.w / 2, b.y + b.h / 2) == i;
            }
        }
    expect(valid, "all 32768 appearance and SDR layouts have reachable visible controls");
    hidden = slimMask | (1 << Selector) | (1 << Dots) | (1 << SliderTitles) | (1 << Backlight);
    layout(false);
    layout(false, false, true);
    expect(hit(40, 68) == LessDim && hit(150, 68) == ResetOffset && hit(320, 68) == MoreDim,
           "inline offset editor hit targets");
    layout(false);
    expect(height == 73 && hit(120, 30) == Shade && sliderValue(246, 75) == 75,
           "title-free single shade slider mapping");
    expect(valueHit(Shade, 300, 30), "visible percentage accepts numeric entry");
    hidden |= 1 << SliderPercentages;
    layout(false);
    expect(height == 65 && hit(336, 28) == Shade && !valueHit(Shade, 300, 28) &&
               sliderValue(28, 100) == 0 && sliderValue(182, 100) == 50 && sliderValue(336, 75) == 75,
           "bare slider reclaims the percentage column and keeps the full input range");
    {
        Bitmap compactTest(width, height);
        Graphics g(&compactTest);
        View demo{};
        demo.shade = 65;
        render(g, demo, 1, true);
        Color corner;
        compactTest.GetPixel(0, 0, &corner);
        expect(corner.GetAlpha() == 0, "DWM material remains visible behind compact slider");
        render(g, demo, 1, false);
        compactTest.GetPixel(0, 0, &corner);
        expect(corner.GetAlpha() == 255, "opaque fallback when transparency disabled");
        expect(compactTest.Save(L"Dimmer-bare.png", &png, nullptr) == Ok, "render bare slider");
    }
    expect(backdropType(autoMaterial, true, false) == 3 && backdropType(autoMaterial, false, false) == 1 &&
           backdropType(autoMaterial, true, true) == 1 && backdropType(0, true, true) == 3 &&
           backdropType(1, true, false) == 2 && backdropType(2, true, false) == 1,
           "Auto follows system effects and power saver, preserves manual modes");
    material = 2;
    updateBackdrop();
    expect(!useBackdrop, "solid backdrop explicitly disables DWM glass");
    for (int choice : {autoMaterial, 1, 0}) {
        material = choice;
        updateBackdrop();
        out << (choice == autoMaterial ? "Auto" : choice ? "Mica" : "Flyout") << (useBackdrop ? " DWM accepted" : " solid fallback") << '\n';
    }
    hidden = slimMask | (1 << Selector) | (1 << Dots);
    layout(false);
    expect(!boxes[Menu].w && boxes[Brightness].y == 12 && hit(315, 30) == Brightness,
           "hidden dots remove header and hit target");
    {
        Bitmap sample(16, 16);
        {
            Graphics g(&sample);
            g.Clear(Color(255, 255, 255));
            g.ScaleTransform(.5f, .5f);
            shadePanel(g, 16, 16, RGB(0, 0, 0), 143);
        }
        Color pixel;
        sample.GetPixel(15, 15, &pixel);
        expect(pixel.GetRed() == 112 && pixel.GetGreen() == 112 && pixel.GetBlue() == 112,
               "popup matches 56 percent shade across scaled surface");
    }
    hidden = slimMask;
    layout(false);
    expect(!boxes[HdrButton].w && !boxes[Link].w && height == 235 && hit(316, 30) == Menu,
           "slim mode keeps menu and removes hidden targets");
    hidden = 0;
    arrange();
    Bitmap bmp(width, height);
    {
        Graphics g(&bmp);
        render(g, view, 1);
    }
    view.about = true;
    arrange();
    Bitmap credits(width, height);
    {
        Graphics g(&credits);
        render(g, view, 1);
    }
    expect(hit(120, 320) == AboutBack && hit(50, 180) == None &&
           credits.Save(L"Dimmer-about.png", &png, nullptr) == Ok, "About credits and isolated back control");
    view.about = false;
    arrange();
    expect(bmp.Save(L"Dimmer-panel.png", &png, nullptr) == Ok, "render production panel");
    hidden = slimMask;
    layout(false);
    Bitmap compact(width, height);
    {
        Graphics g(&compact);
        render(g, view, 1);
    }
    expect(compact.Save(L"Dimmer-slim.png", &png, nullptr) == Ok, "render slim mode");
    hidden = 0;
    arrange();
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
        expect(registerTray(), "repeat tray registration");
        auto beforeLoss = levels;
        handleTrayResult(false);
        handleTrayResult(false);
        expect(trayFailures == 2 && levels == beforeLoss && shades.windows.empty(),
               "repeated tray failure preserves levels and releases overlays");
        bool backoff = trayRetryDelay(1) == 1000 && trayRetryDelay(2) == 2000;
        for (UINT delay : {4000u, 8000u, 16000u, 30000u, 30000u}) {
            handleTrayResult(false);
            backoff &= trayRetryDelay(trayFailures) == delay;
        }
        expect(backoff && trayFailures == 7 && levels == beforeLoss, "tray backoff caps without losing levels");
        SetWindowPos(window, nullptr, -30000, -30000, width, height, SWP_NOACTIVATE | SWP_NOZORDER);
        ShowWindow(window, SW_SHOWNOACTIVATE);
        trayNotice = true;
        SetTimer(window, trayNoticeTimer, 10000, nullptr);
        SendMessage(window, WM_TIMER, 5, 0);
        expect(!trayNotice && !IsWindowVisible(window), "tray recovery dismisses temporary notice");
        expect(!trayFailures && levels == beforeLoss, "tray retry restores access without resetting levels");
        NOTIFYICONIDENTIFIER id{sizeof(id), window, 1};
        RECT rect{};
        expect(SUCCEEDED(Shell_NotifyIconGetRect(&id, &rect)), "Explorer icon rectangle");
        auto foreground = GetForegroundWindow();
        auto recordFocus = [&](const char *stage) {
            HWND current = GetForegroundWindow();
            DWORD pid{};
            GetWindowThreadProcessId(current, &pid);
            out << stage << " foreground=" << (current == foreground ? "original" :
                current == window ? "panel" : !current ? "none" :
                pid == GetCurrentProcessId() ? "own window" : "external") << "\n";
        };
        // Exercise a visible but off-screen, non-activating panel. No simulated system input.
        SetWindowPos(window, nullptr, -30000, -30000, width, height, SWP_NOACTIVATE | SWP_NOZORDER);
        ShowWindow(window, SW_SHOWNOACTIVATE);
        SendMessage(window, WM_TIMER, trayNoticeTimer, 0);
        expect(IsWindowVisible(window), "stale notice timer leaves user panel open");
        recordFocus("show");
        RECT popup{};
        GetWindowRect(window, &popup);
        outsidePress({popup.left + 3, popup.top + 3});
        expect(mouseListening && IsWindowVisible(window), "inside click keeps panel open");
        menuOpen = true;
        outsidePress({rect.left, rect.top});
        menuOpen = false;
        expect(IsWindowVisible(window), "menu interaction keeps panel open");
        dragging = Shade;
        outsidePress({rect.left, rect.top});
        dragging = None;
        expect(IsWindowVisible(window), "slider drag keeps panel open");
        outsidePress({rect.left, rect.top});
        expect(!IsWindowVisible(window) && !mouseListening, "taskbar click dismisses without activation");
        ShowWindow(window, SW_SHOWNOACTIVATE);
        outsidePress({popup.right + 1, popup.bottom + 1});
        expect(!IsWindowVisible(window), "outside desktop click dismisses");
        recordFocus("dismiss");
        HWND primaryBar = FindWindow(L"Shell_TrayWnd", nullptr);
        RECT bounds{};
        GetWindowRect(primaryBar, &bounds);
        POINT center{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
        auto hitRoot = [&] { return GetAncestor(WindowFromPoint(center), GA_ROOT); };
        HWND beforeHit = hitRoot();
        adjust(Shade, 2, true);
        if (primaryBar && beforeHit == primaryBar)
            expect(hitRoot() == primaryBar, "initial taskbar hit through shade");
        DwmFlush();
        recordFocus("shade");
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
        if (!screens.empty()) {
            // Simulate a new topmost flyout without opening personal notifications.
            HWND panel = Shades::create();
            auto r = screens.front().bounds;
            bool ready = panel && SetLayeredWindowAttributes(panel, 0, 0, LWA_ALPHA) &&
                SetWindowPos(panel, HWND_TOPMOST, r.left + 4, r.top + 4, 100, 100,
                             SWP_NOACTIVATE | SWP_SHOWWINDOW);
            expect(ready && shades.behindSurface(panel), "detect overlapping topmost sidebar");
            shades.raise(window);
            expect(ready && !shades.behindSurface(panel), "recover sidebar without activating shade");
            if (panel)
                DestroyWindow(panel);
        }
        if (auto bar = FindWindow(L"Shell_TrayWnd", nullptr)) {
            HWND afterHit = hitRoot();
            if (afterHit == bar)
                expect(bar == primaryBar, "taskbar hit test through shade");
            else {
                // A fullscreen app can reclaim the taskbar point during composition.
                // Compare against the same desktop with only our test layers hidden.
                for (auto &[key, layer] : shades.windows)
                    ShowWindow(layer, SW_HIDE);
                DwmFlush();
                HWND uncovered = hitRoot();
                expect(afterHit && afterHit == uncovered, "same hit target with and without test layers");
                if (uncovered != bar)
                    out << "SKIP composed taskbar hit (taskbar point covered without shade)\n";
                for (auto &[key, layer] : shades.windows)
                    ShowWindow(layer, SW_SHOWNOACTIVATE);
                shades.raise(window);
            }
            // Reproduce the ordering failure by lowering only our own temporary windows.
            for (auto &[key, layer] : shades.windows)
                SetWindowPos(layer, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            expect(shades.behindBar(), "reproduced taskbar above shade");
            menuOpen = true;
            shellEvent(nullptr, EVENT_OBJECT_SHOW, bar, OBJID_WINDOW, 0, 0, 0);
            expect(deferredRepair && shades.behindBar(), "defer shell recovery during menu tracking");
            finishMenu();
            expect(leadingRepair && !deferredRepair, "closing menu schedules deferred repair");
            auto until = GetTickCount64() + 500;
            MSG timer{};
            while (leadingRepair && GetTickCount64() < until) {
                shellEvent(nullptr, EVENT_OBJECT_REORDER, bar, OBJID_WINDOW, 0, 0, 0);
                if (PeekMessage(&timer, window, WM_TIMER, WM_TIMER, PM_REMOVE))
                    DispatchMessage(&timer);
                Sleep(5);
            }
            expect(!leadingRepair && !shades.behindBar(), "event burst preserves first taskbar recovery");
            KillTimer(window, 15);
            KillTimer(window, 18);
        }
        recordFocus("recover");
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
    if (argc == 2 && (command == L"--startup-on" || command == L"--startup-off" ||
                      command == L"--startup-upgrade")) {
        LocalFree(argv);
        return startup::command(command);
    }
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
    selfTest = testing;
    if (!testing) {
        HANDLE singleton = CreateMutex(nullptr, FALSE, L"Local\\Canopy.Dimmer.Native");
        if (!singleton) {
            DWORD error = GetLastError();
            lifecycle::start(command == L"--tray");
            return lifecycle::failure("mutex-failed", error);
        }
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            // A duplicate sign-in launch must not pop the panel open.
            if (command == L"--tray")
                return 0;
            if (HWND h = FindWindow(className, nullptr))
                PostMessage(h, trayEvent, 0, MAKELPARAM(NIN_SELECT, 1));
            return 0;
        }
        lifecycle::start(command == L"--tray");
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    GdiplusStartupInput input;
    ULONG_PTR token{};
    if (auto status = GdiplusStartup(&token, &input, nullptr); status != Ok)
        return lifecycle::failure("gdiplus-failed", DWORD(status));
    WNDCLASS cls{};
    cls.lpfnWndProc = proc;
    cls.hInstance = instance;
    cls.lpszClassName = testing ? L"Canopy.Dimmer.Check" : className;
    cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
    if (!RegisterClass(&cls))
        return lifecycle::failure("class-failed", GetLastError());
    window = CreateWindowEx(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, cls.lpszClassName, L"Dimmer", WS_POPUP, 0, 0,
                            width, height, nullptr, nullptr, instance, nullptr);
    if (!window)
        return lifecycle::failure("window-failed", GetLastError());
    DWORD rounded = 2;
    DwmSetWindowAttribute(window, 33, &rounded, sizeof(rounded));
    tray.hIcon = icon();
    int result = 0;
    if (testing) {
        shades.transparentTest = command == L"--check-transparent";
        result =
            check(shades.transparentTest || command == L"--check-overlay", command == L"--check-backlight");
    } else {
        if (PointerDim::recover())
            lifecycle::record("pointer-recovered");
        preferences();
        logEnabled = true;
        auto configured = storage::configuredFolder();
        if (!configured.empty())
            displayEvent(ini == storage::fileIn(configured) ? "settings-custom" : "settings-fallback");
        restartMsg = RegisterWindowMessage(L"TaskbarCreated");
        if (!restartMsg)
            lifecycle::record("taskbar-message-failed", GetLastError());
        handleTrayResult(registerTray());
        if (!WTSRegisterSessionNotification(window, NOTIFY_FOR_THIS_SESSION))
            lifecycle::record("session-notify-failed", GetLastError());
        auto fg = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, shellEvent, 0, 0,
                                  WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        auto shellShow = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, shellEvent, 0, 0,
                                         WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        auto shellReorder = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, nullptr, shellEvent,
                                            0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        auto uncloaked = SetWinEventHook(EVENT_OBJECT_UNCLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr,
                                         shellEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        auto desktop = SetWinEventHook(EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH, nullptr,
                                       desktopEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        fgHookActive = fg != nullptr;
        hookFallback = !fg || !shellShow || !shellReorder || !uncloaked;
        if (hookFallback)
            displayEvent("shell-hook-fallback");
        bindKeys();
        restoreSaved();
        lifecycle::record("saved-shade", DWORD(shades.windows.size()));
        worker.start(window);
        refreshTimer();
        SetTimer(window, settingsTimer, 5000, nullptr);
        SetTimer(window, 10, 15000, nullptr);
        restoreStarted = GetTickCount64();
        rescan();
        timers();
        if (wcscmp(args, L"--tray"))
            openPanel();
        MSG msg{};
        lifecycle::record("ready");
        BOOL received;
        while ((received = GetMessage(&msg, nullptr, 0, 0)) > 0) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
            if (worker.needsDrain())
                for (auto &job : worker.take())
                    complete(job);
        }
        if (received < 0)
            lifecycle::record("message-loop-failed", GetLastError());
        result = received < 0 ? 1 : int(msg.wParam);
        lifecycle::record("stopping", DWORD(result));
        stopWheel();
        if (brightnessNotify) {
            UnregisterPowerSettingNotification(brightnessNotify);
            brightnessNotify = nullptr;
        }
        if (fg)
            UnhookWinEvent(fg);
        if (shellShow)
            UnhookWinEvent(shellShow);
        if (shellReorder)
            UnhookWinEvent(shellReorder);
        if (uncloaked)
            UnhookWinEvent(uncloaked);
        if (desktop)
            UnhookWinEvent(desktop);
        WTSUnRegisterSessionNotification(window);
        for (int i = 1; i <= 5; i++)
            UnregisterHotKey(window, i);
        pointer.restore();
        releaseEffect();
        shades.clear();
        ShowWindow(window, SW_HIDE);
        Shell_NotifyIcon(NIM_DELETE, &tray);
        persist();
        worker.stop();
    }
    desktopEffect.shutdown();
    DestroyWindow(window);
    DestroyIcon(tray.hIcon);
    GdiplusShutdown(token);
    CoUninitialize();
    lifecycle::record("exit", DWORD(result));
    return result;
}
