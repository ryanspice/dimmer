#pragma once
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <highlevelmonitorconfigurationapi.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <memory>
#include <mutex>
#include <physicalmonitorenumerationapi.h>
#include <string>
#include <thread>
#include <vector>
#include <wbemidl.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
using std::vector;
using std::wstring;
constexpr UINT hardwareDone = WM_APP + 3;
enum Channel { Light, Contrast, Sdr, Raw, SetHdr };
struct Range {
    DWORD low{}, high{};
    int value = -1;
    BYTE vcp{};
    DWORD error{};
    int percent(DWORD n) const {
        if (high <= low || n < low || n > high)
            return -1;
        return int((100ULL * (n - low) + (high - low) / 2) / (high - low));
    }
    DWORD raw(int n) const { return low + (1ULL * (high - low) * std::clamp(n, 0, 100) + 50) / 100; }
};
enum class Hdr { Unknown, Unsupported, Off, Active, Mirrored, LegacyColor };
enum class DimChoice { Main, Pending, Manual, Inherited, Unknown };
struct Display {
    HMONITOR monitor{};
    RECT bounds{}, work{};
    wstring key, name, instance;
    Range range[3];
    bool clone{}, identified{};
    Hdr hdr = Hdr::Unknown;
    unsigned order{};
    int feature{}, featureMax = 100;
    int windowsLevel = -1, dimOffset = 0;
    bool follow = false;
    int floor = 0, ceiling = 100, midpoint = 50;
    bool primary{}, internal{};
    wstring mirror, dimSection;
    DimChoice choice = DimChoice::Main;
    const wstring &dimKey() const { return dimSection.empty() ? key : dimSection; }
    bool automatic() const { return choice == DimChoice::Main || choice == DimChoice::Inherited; }
};

inline BOOL CALLBACK collect(HMONITOR h, HDC, LPRECT, LPARAM data) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfo(h, &info))
        return TRUE;
    Display d{h, info.rcMonitor, info.rcWork, info.szDevice, info.szDevice};
    d.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    unsigned count = 0;
    vector<wstring> members;
    for (DWORD index = 0;; ++index) {
        DISPLAY_DEVICEW device{sizeof(device)};
        if (!EnumDisplayDevices(info.szDevice, index, &device, EDD_GET_DEVICE_INTERFACE_NAME))
            break;
        if (!(device.StateFlags & DISPLAY_DEVICE_ACTIVE))
            continue;
        ++count;
        if (count == 1 && *device.DeviceString)
            d.name = device.DeviceString;
        wstring id = device.DeviceID;
        // Translate the monitor interface path into the matching WMI instance prefix.
        if (id.starts_with(L"\\\\?\\DISPLAY#") && id.find(L"#{") != wstring::npos) {
            auto key = id.substr(4, id.find(L"#{") - 4);
            std::replace(key.begin(), key.end(), L'#', L'\\');
            if (count == 1)
                d.key = key;
            members.push_back(std::move(key));
        }
    }
    d.clone = count > 1;
    d.identified = count > 0 && count == members.size();
    if (d.clone && d.identified) {
        std::sort(members.begin(), members.end());
        for (auto &member : members)
            d.mirror += L"|" + member;
    }
    reinterpret_cast<vector<Display> *>(data)->push_back(d);
    return TRUE;
}
inline vector<Display> displays() {
    vector<Display> result;
    EnumDisplayMonitors(nullptr, nullptr, collect, reinterpret_cast<LPARAM>(&result));
    return result;
}

inline bool isCancelled(const std::atomic<unsigned> *active, unsigned generation) {
    return active && active->load() != generation;
}
struct Bstr {
    BSTR s;
    explicit Bstr(const wchar_t *text) : s(SysAllocString(text)) {}
    ~Bstr() { SysFreeString(s); }
    operator BSTR() const { return s; }
    Bstr(const Bstr &) = delete;
};
struct Wmi {
    ComPtr<IWbemServices> service;
    Wmi() { connect(); }
    // Dimmer can start before the WMI service at sign-in. A restarted service also drops the connection.
    bool connect() {
        if (service)
            return true;
        ComPtr<IWbemLocator> locator;
        ComPtr<IWbemServices> next;
        if (FAILED(
                CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&locator))) ||
            FAILED(locator->ConnectServer(Bstr(L"ROOT\\WMI"), nullptr, nullptr, nullptr,
                                          WBEM_FLAG_CONNECT_USE_MAX_WAIT, nullptr, nullptr, &next)) ||
            FAILED(CoSetProxyBlanket(next.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                                     RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE)))
            return false;
        service = next;
        return true;
    }
    // Reconnect next time after a broken connection, but not when the PC simply has no such panel.
    HRESULT checked(HRESULT hr) {
        if (FAILED(hr) && (HRESULT_FACILITY(hr) != FACILITY_ITF || hr == HRESULT(WBEM_E_TRANSPORT_FAILURE) ||
                           hr == HRESULT(WBEM_E_SHUTTING_DOWN)))
            service.Reset();
        return hr;
    }
    void read(vector<Display> &list, const std::atomic<unsigned> *active = nullptr,
              unsigned generation = 0) {
        if (isCancelled(active, generation) || !connect())
            return;
        ComPtr<IEnumWbemClassObject> query;
        if (FAILED(checked(service->ExecQuery(
                Bstr(L"WQL"),
                Bstr(L"SELECT InstanceName, CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE"),
                WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &query))))
            return;
        for (int waits = 0;;) {
            if (isCancelled(active, generation))
                break;
            ULONG count = 0;
            ComPtr<IWbemClassObject> row;
            HRESULT hr = checked(query->Next(1500, 1, row.GetAddressOf(), &count));
            if (hr == WBEM_S_TIMEDOUT && ++waits < 4)
                continue; // A busy PC can need several seconds, for example at sign-in.
            if (hr != S_OK || !count)
                break;
            VARIANT id{}, level{};
            if (SUCCEEDED(row->Get(L"InstanceName", 0, &id, nullptr, nullptr)) && id.vt == VT_BSTR &&
                SUCCEEDED(row->Get(L"CurrentBrightness", 0, &level, nullptr, nullptr)) &&
                level.vt == VT_UI1 && level.bVal <= 100) {
                for (auto &d : list) {
                    auto prefix = d.key + L"_";
                    if (d.clone || _wcsnicmp(id.bstrVal, prefix.c_str(), prefix.size()))
                        continue;
                    d.windowsLevel = level.bVal;
                    d.instance = id.bstrVal;
                    d.range[Light] = {0, 100, level.bVal};
                    d.name = L"Built-in display";
                }
            }
            VariantClear(&id);
            VariantClear(&level);
        }
    }
    bool set(const wstring &instance, int value) {
        if (!connect())
            return false;
        ComPtr<IWbemClassObject> cls, signature, args, result;
        Bstr method(L"WmiSetBrightness");
        if (FAILED(checked(service->GetObject(Bstr(L"WmiMonitorBrightnessMethods"), 0, nullptr, &cls, nullptr))) ||
            FAILED(cls->GetMethod(method, 0, &signature, nullptr)) ||
            FAILED(signature->SpawnInstance(0, &args)))
            return false;
        VARIANT timeout{}, level{};
        timeout.vt = VT_I4;
        timeout.lVal = 0;
        level.vt = VT_UI1;
        level.bVal = BYTE(value);
        if (FAILED(args->Put(L"Timeout", 0, &timeout, 0)) || FAILED(args->Put(L"Brightness", 0, &level, 0)))
            return false;
        wstring path = L"WmiMonitorBrightnessMethods.InstanceName=\"";
        for (auto c : instance) {
            if (c == L'\\' || c == L'"')
                path += L'\\';
            path += c;
        }
        path += L'"';
        // Providers differ on ReturnValue (Boolean on the Book). Verify by reading the panel back.
        return SUCCEEDED(checked(
            service->ExecMethod(Bstr(path.c_str()), method, 0, nullptr, args.Get(), &result, nullptr)));
    }
};

struct Physical {
    PHYSICAL_MONITOR item{};
    bool acquired = false;
    DWORD failure{};
    explicit Physical(HMONITOR monitor) {
        DWORD count{};
        if (!GetNumberOfPhysicalMonitorsFromHMONITOR(monitor, &count))
            failure = GetLastError();
        else if (count != 1)
            failure = ERROR_NOT_SUPPORTED;
        else if (GetPhysicalMonitorsFromHMONITOR(monitor, 1, &item))
            acquired = true;
        else
            failure = GetLastError();
    }
    ~Physical() {
        if (acquired)
            DestroyPhysicalMonitor(item.hPhysicalMonitor);
    }
    Physical(const Physical &) = delete;
    Range read(Channel c, const std::atomic<unsigned> *active = nullptr, unsigned generation = 0) {
        Range r;
        if (isCancelled(active, generation))
            return r;
        DWORD n{};
        auto get = c == Light ? GetMonitorBrightness : GetMonitorContrast;
        if (acquired && get(item.hPhysicalMonitor, &r.low, &n, &r.high))
            r.value = r.percent(n);
        if (acquired && r.value < 0 && !isCancelled(active, generation)) {
            r.low = 0;
            r.vcp = c == Light ? 0x10 : 0x12;
            if (GetVCPFeatureAndVCPFeatureReply(item.hPhysicalMonitor, r.vcp, nullptr, &n, &r.high))
                r.value = r.percent(n);
        }
        if (r.value < 0 && !isCancelled(active, generation))
            r.error = acquired ? GetLastError() : failure;
        return r;
    }
};
inline bool canToggle(const Display &d) {
    return d.identified && !d.clone && (d.hdr == Hdr::Off || d.hdr == Hdr::Active);
}
// One active display-config snapshot shared across a read-only batch. Writes always re-query fresh.
struct DisplayTopology {
    struct Path {
        LUID adapterId{};
        UINT32 targetId{};
        wstring gdiName;
        wstring key;
        bool internal{};
    };
    vector<Path> entries;
    bool valid = false;
    static DisplayTopology query(const std::atomic<unsigned> *active = nullptr, unsigned generation = 0,
                                 bool findPanel = false) {
        DisplayTopology topo;
        if (isCancelled(active, generation))
            return topo;
        UINT32 n{}, m{};
        vector<DISPLAYCONFIG_PATH_INFO> paths;
        vector<DISPLAYCONFIG_MODE_INFO> modes;
        // A laptop may first start Dimmer with its lid closed and only a dock active.
        UINT32 flags = findPanel ? QDC_ALL_PATHS : QDC_ONLY_ACTIVE_PATHS;
        for (int attempt = 0;; ++attempt) {
            if (isCancelled(active, generation))
                return topo;
            if (GetDisplayConfigBufferSizes(flags, &n, &m) != ERROR_SUCCESS || !n)
                return topo;
            paths.resize(n);
            modes.resize(m);
            LONG result = QueryDisplayConfig(flags, &n, paths.data(), &m, modes.data(), nullptr);
            if (result == ERROR_SUCCESS)
                break;
            if (result != ERROR_INSUFFICIENT_BUFFER || attempt >= 2)
                return topo;
        }
        topo.entries.reserve(n);
        for (UINT32 i = 0; i < n; ++i) {
            if (isCancelled(active, generation))
                return topo;
            auto &src = paths[i].sourceInfo;
            auto &dst = paths[i].targetInfo;
            auto tech = dst.outputTechnology;
            bool internal = tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL ||
                            tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS ||
                            tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED ||
                            tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED;
            if (findPanel && !internal)
                continue;
            DISPLAYCONFIG_SOURCE_DEVICE_NAME name{};
            name.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof name, src.adapterId, src.id};
            if (!findPanel && DisplayConfigGetDeviceInfo(&name.header))
                continue;
            Path entry{dst.adapterId, dst.id, name.viewGdiDeviceName, {}, internal};
            // A recycled GDI display name must never redirect a write to another target.
            DISPLAYCONFIG_TARGET_DEVICE_NAME monitorName{};
            monitorName.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof monitorName,
                                  dst.adapterId, dst.id};
            if (!DisplayConfigGetDeviceInfo(&monitorName.header)) {
                wstring key = monitorName.monitorDevicePath;
                if (key.starts_with(L"\\\\?\\") && key.find(L"#{") != wstring::npos) {
                    key = key.substr(4, key.find(L"#{") - 4);
                    std::replace(key.begin(), key.end(), L'#', L'\\');
                    entry.key = std::move(key);
                }
            }
            topo.entries.push_back(std::move(entry));
        }
        topo.valid = true;
        return topo;
    }
};
// Resolve the active path again before each write. Read batches may pass a shared snapshot.
inline int sdrLevel(Display &display, int target = -1, const std::atomic<unsigned> *active = nullptr,
                    unsigned generation = 0, int hdrTarget = -1, const DisplayTopology *snapshot = nullptr) {
    display.hdr = display.clone ? Hdr::Mirrored : Hdr::Unknown;
    if (display.clone || isCancelled(active, generation))
        return -1;
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    if (!GetMonitorInfo(display.monitor, &info))
        return -1;
    bool writing = target >= 0 || hdrTarget >= 0;
    DisplayTopology fresh;
    const DisplayTopology *topo = (!writing && snapshot) ? snapshot : nullptr;
    if (!topo) {
        fresh = DisplayTopology::query(active, generation);
        topo = &fresh;
    }
    if (!topo->valid)
        return -1;
    for (const auto &entry : topo->entries) {
        if (isCancelled(active, generation))
            return -1;
        if (_wcsicmp(entry.gdiName.c_str(), info.szDevice))
            continue;
        if (entry.key.empty())
            return -1;
        if (_wcsicmp(entry.key.c_str(), display.key.c_str()))
            continue;
        display.internal |= entry.internal;
        // GET_ADVANCED_COLOR_INFO_2, also build with SDKs predating the declaration.
        struct Mode {
            DISPLAYCONFIG_DEVICE_INFO_HEADER header;
            UINT32 flags, encoding, bits, active;
        } mode{};
        mode.header = {static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(15), sizeof mode, entry.adapterId,
                       entry.targetId};
        LONG status = DisplayConfigGetDeviceInfo(&mode.header);
        if (status != ERROR_SUCCESS) {
            // Earlier Windows builds cannot distinguish wide gamut from HDR.
            if (status == ERROR_INVALID_PARAMETER || status == ERROR_NOT_SUPPORTED ||
                status == ERROR_CALL_NOT_IMPLEMENTED) {
                DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO legacy{};
                legacy.header = {DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO, sizeof legacy,
                                 entry.adapterId, entry.targetId};
                if (DisplayConfigGetDeviceInfo(&legacy.header) == ERROR_SUCCESS)
                    display.hdr = legacy.advancedColorSupported ? Hdr::LegacyColor : Hdr::Unsupported;
            }
            return -1;
        }
        display.hdr = mode.active == 2 ? Hdr::Active : (mode.flags & 16) ? Hdr::Off : Hdr::Unsupported;
        if (hdrTarget >= 0) {
            if (!canToggle(display) || hdrTarget > 1 || (mode.flags & 8))
                return -1;
            if ((display.hdr == Hdr::Active) == bool(hdrTarget))
                return hdrTarget;
            // DISPLAYCONFIG_SET_HDR_STATE layout for older MinGW headers.
            struct HdrState {
                DISPLAYCONFIG_DEVICE_INFO_HEADER header;
                UINT32 enableHdr;
            } change{};
            change.header = {static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(16), sizeof change,
                             entry.adapterId, entry.targetId};
            change.enableHdr = UINT32(hdrTarget);
            if (isCancelled(active, generation) || DisplayConfigSetDeviceInfo(&change.header))
                return -1;
            return hdrTarget; // Accepted. The subsequent inventory supplies the actual state.
        }
        if (display.hdr != Hdr::Active)
            return -1;
        DISPLAYCONFIG_SDR_WHITE_LEVEL read{};
        read.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL, sizeof read, entry.adapterId,
                       entry.targetId};
        if (isCancelled(active, generation) || DisplayConfigGetDeviceInfo(&read.header))
            return -1;
        if (target >= 0) {
            // Undocumented SET_SDR_WHITE_LEVEL packet used by Twinkle Tray 1.17.2.
            struct White {
                DISPLAYCONFIG_DEVICE_INFO_HEADER header;
                UINT32 level;
                BYTE commit;
            } change{};
            change.header = {static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(0xffffffeeu), sizeof change,
                             entry.adapterId, entry.targetId};
            change.level = 1000 + 50 * std::clamp(target, 0, 100);
            change.commit = 1;
            if (isCancelled(active, generation) || DisplayConfigSetDeviceInfo(&change.header) ||
                DisplayConfigGetDeviceInfo(&read.header))
                return -1;
        }
        return Range{1000, 6000}.percent(read.SDRWhiteLevel);
    }
    return -1;
}
inline vector<Display> probeHdr(vector<Display> list, const std::atomic<unsigned> *active = nullptr,
                                unsigned generation = 0) {
    if (isCancelled(active, generation) || list.empty())
        return list;
    auto topo = DisplayTopology::query(active, generation);
    for (auto &d : list) {
        if (isCancelled(active, generation))
            break;
        d.range[Sdr].value = sdrLevel(d, -1, active, generation, -1, &topo);
    }
    return list;
}
inline vector<Display> scan(Wmi &wmi, const std::atomic<unsigned> *active = nullptr,
                            unsigned generation = 0) {
    if (isCancelled(active, generation))
        return {};
    auto list = displays();
    if (isCancelled(active, generation))
        return {};
    wmi.read(list, active, generation);
    for (auto &d : list) {
        if (isCancelled(active, generation))
            return {};
        if (d.identified && d.instance.empty() && !d.clone) {
            Physical p(d.monitor);
            d.range[Light] = p.read(Light, active, generation);
            if (isCancelled(active, generation))
                return {};
            d.range[Contrast] = p.read(Contrast, active, generation);
        }
    }
    if (isCancelled(active, generation))
        return {};
    return probeHdr(std::move(list), active, generation);
}
struct Job {
    unsigned generation;
    wstring key; // empty requests a fresh inventory
    Channel channel = Light;
    int target{};
    unsigned serial{};
    vector<Display> result;
    int actual = -1;
    BYTE code{};
    Range cached{};
    wstring instance;
    unsigned ticket{};
    bool probe{}, sample{}, fromBrightnessEvent{};
};
inline int change(Wmi &wmi, const Job &job, const std::atomic<unsigned> *active = nullptr) {
    auto cancelled = [&] { return active && active->load() != job.generation; };
    if (cancelled())
        return -1;
    // Resolve again before a write. A recycled HMONITOR can belong to another device.
    auto list = displays();
    for (auto &d : list)
        if (d.key == job.key && d.identified && !d.clone) {
            if (cancelled())
                return -1;
            if (job.channel == SetHdr)
                return sdrLevel(d, -1, active, job.generation, job.target);
            if (job.channel == Sdr)
                return sdrLevel(d, job.target, active, job.generation);
            if (!job.instance.empty()) {
                d.instance = job.instance;
                if (job.channel != Light || cancelled() || !wmi.set(d.instance, job.target))
                    return -1;
                d.range[Light].value = -1;
                wmi.read(list, active, job.generation);
                return d.range[Light].value;
            }
            Physical p(d.monitor);
            if (job.channel == Raw) {
                auto h = p.item.hPhysicalMonitor;
                if (!p.acquired || cancelled() || !SetVCPFeature(h, job.code, job.target))
                    return -1;
                DWORD current{}, maxValue{};
                return GetVCPFeatureAndVCPFeatureReply(h, job.code, nullptr, &current, &maxValue)
                           ? int(current)
                           : -1;
            }
            if (!p.acquired)
                return -1;
            Range r = job.cached.value >= 0 ? job.cached : p.read(job.channel, active, job.generation);
            if (r.value < 0)
                return -1;
            auto set = job.channel == Light ? SetMonitorBrightness : SetMonitorContrast;
            if (cancelled() || !(r.vcp ? SetVCPFeature(p.item.hPhysicalMonitor, r.vcp, r.raw(job.target))
                                       : set(p.item.hPhysicalMonitor, r.raw(job.target))))
                return -1;
            return p.read(job.channel, active, job.generation).value;
        }
    return -1;
}

// Serialize monitor I/O off the window thread. Coalesce pending slider updates.
class Worker {
    std::deque<Job> jobs, finished;
    std::atomic<unsigned> active{};
    std::mutex mutex;
    std::condition_variable ready;
    std::atomic<bool> lostWake{};
    bool stopping = false;
    std::thread thread;

  public:
    void start(HWND hwnd) {
        thread = std::thread([this, hwnd] {
            HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            {
                Wmi wmi;
                for (;;) {
                    std::unique_lock lock(mutex);
                    ready.wait(lock, [&] { return stopping || !jobs.empty(); });
                    if (stopping)
                        break;
                    Job job = std::move(jobs.front());
                    jobs.pop_front();
                    lock.unlock();
                    if (job.sample) {
                        wmi.read(job.result, &active, job.generation);
                    } else if (job.probe) {
                        if (!isCancelled(&active, job.generation))
                            job.result = probeHdr(displays(), &active, job.generation);
                    } else if (job.key.empty())
                        job.result = scan(wmi, &active, job.generation);
                    else
                        job.actual = change(wmi, job, &active);
                    lock.lock();
                    if (!stopping && job.generation == active) {
                        finished.push_back(std::move(job));
                        lock.unlock();
                        // The UI also drains on its existing periodic timers. Never hold up
                        // the worker retrying a full window queue.
                        if (!PostMessage(hwnd, hardwareDone, 0, 0))
                            lostWake = true;
                    }
                }
            }
            if (SUCCEEDED(hr))
                CoUninitialize();
        });
    }
    bool needsDrain() { return lostWake.exchange(false); }
    static bool supersedes(const Job &job, const Job &j) {
        return j.generation != job.generation ||
               (!j.ticket && j.sample == job.sample && j.probe == job.probe && j.key == job.key &&
                j.channel == job.channel && j.code == job.code);
    }
    std::deque<Job> take() {
        std::lock_guard lock(mutex);
        std::deque<Job> batch;
        batch.swap(finished);
        return batch;
    }
    void cancel(unsigned generation) {
        std::lock_guard lock(mutex);
        active = generation;
        jobs.clear();
        finished.clear();
    }
    void submit(Job job) {
        std::lock_guard lock(mutex);
        active = job.generation;
        std::erase_if(jobs, [&](const Job &j) { return supersedes(job, j); });
        jobs.push_back(std::move(job));
        ready.notify_one();
    }
    void stop() {
        {
            std::lock_guard lock(mutex);
            stopping = true;
            ++active;
            jobs.clear();
        }
        ready.notify_one();
        if (thread.joinable())
            thread.join();
    }
};
