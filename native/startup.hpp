#pragma once
#include <windows.h>
#include <sddl.h>
#include <shlwapi.h>
#include <taskschd.h>
#include <wrl/client.h>
#include <string>
#include "rules.hpp"

// Explorer queues Run entries behind its own sign-in work, often for tens of seconds.
// A per-user sign-in task starts immediately and needs no elevation.
// Keep the Run entry as the fallback where policy blocks task registration.
namespace startup {
using Microsoft::WRL::ComPtr;
struct Text {
    BSTR s;
    explicit Text(const std::wstring &v) : s(SysAllocStringLen(v.data(), UINT(v.size()))) {}
    ~Text() { SysFreeString(s); }
    operator BSTR() const { return s; }
    Text(const Text &) = delete;
    Text &operator=(const Text &) = delete;
};
inline std::wstring taskName() {
    wchar_t user[256]{};
    DWORD n = GetEnvironmentVariableW(L"USERNAME", user, 256);
    return n && n < 256 ? std::wstring(L"DimmerNative-") + user : L"";
}
// Account names can be renamed or ambiguous. The SID always identifies this user.
inline std::wstring userSid() {
    HANDLE token{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return {};
    alignas(TOKEN_USER) BYTE data[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
    DWORD size{};
    PWSTR text{};
    std::wstring sid;
    if (GetTokenInformation(token, TokenUser, data, sizeof data, &size) &&
        ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(data)->User.Sid, &text)) {
        sid = text;
        LocalFree(text);
    }
    CloseHandle(token);
    return sid;
}
inline std::wstring escape(const std::wstring &text) {
    std::wstring out;
    for (wchar_t c : text)
        out += c == L'&' ? L"&amp;" : c == L'<' ? L"&lt;" : c == L'>' ? L"&gt;" : std::wstring(1, c);
    return out;
}
// Default task settings would skip battery power and stop the app after three days.
inline std::wstring taskXml(const std::wstring &exe, const std::wstring &user) {
    auto id = L"<UserId>" + escape(user) + L"</UserId>";
    return LR"(<Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">)"
           L"<RegistrationInfo><Description>Starts Dimmer Native at sign-in.</Description></RegistrationInfo>"
           L"<Triggers><LogonTrigger><Enabled>true</Enabled>" + id + L"</LogonTrigger></Triggers>"
           L"<Principals><Principal id=\"Author\">" + id +
           L"<LogonType>InteractiveToken</LogonType><RunLevel>LeastPrivilege</RunLevel></Principal></Principals>"
           L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
           L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
           L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
           L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit><Priority>5</Priority></Settings>"
           L"<Actions Context=\"Author\"><Exec><Command>" + escape(exe) +
           L"</Command><Arguments>--tray</Arguments></Exec></Actions></Task>";
}
inline ComPtr<ITaskFolder> folder() {
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> root;
    VARIANT none{};
    if (FAILED(CoCreateInstance(__uuidof(TaskScheduler), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service))) ||
        FAILED(service->Connect(none, none, none, none)) || FAILED(service->GetFolder(Text(L"\\"), &root)))
        return {};
    return root;
}
inline std::wstring taskTarget(IRegisteredTask *task) {
    ComPtr<ITaskDefinition> definition;
    ComPtr<IActionCollection> actions;
    ComPtr<IAction> action;
    ComPtr<IExecAction> exec;
    BSTR path{};
    if (FAILED(task->get_Definition(&definition)) || FAILED(definition->get_Actions(&actions)) ||
        FAILED(actions->get_Item(1, &action)) || FAILED(action.As(&exec)) || FAILED(exec->get_Path(&path)) || !path)
        return {};
    std::wstring result(path, SysStringLen(path));
    SysFreeString(path);
    return result;
}
// Only recognize a task that launches this executable.
inline bool taskOwned(ITaskFolder *root, bool &enabled) {
    ComPtr<IRegisteredTask> task;
    BSTR xml{};
    enabled = false;
    if (!root || FAILED(root->GetTask(Text(taskName()), &task)) || FAILED(task->get_Xml(&xml)) || !xml)
        return false;
    std::wstring text(xml, SysStringLen(xml));
    SysFreeString(xml);
    VARIANT_BOOL on{};
    enabled = SUCCEEDED(task->get_Enabled(&on)) && on;
    return StrStrIW(text.c_str(), (L"<Command>" + escape(executablePath()) + L"</Command>").c_str()) != nullptr;
}
inline bool runSuppressed() {
    // Task Manager records a disabled Run entry with an odd first byte.
    BYTE state[32]{};
    DWORD size = sizeof state;
    return RegGetValueW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run",
                        L"DimmerNative", RRF_RT_REG_BINARY, nullptr, state, &size) == ERROR_SUCCESS &&
           size && (state[0] & 1);
}
inline bool enabled() {
    bool on = false;
    return (taskOwned(folder().Get(), on) && on) || (startsWithWindows() && !runSuppressed());
}
// Another working copy can own the task or the Run entry. Setup may take over. The menu may not.
inline bool otherCopy(ITaskFolder *root) {
    auto other = [](const std::wstring &path) {
        return !path.empty() && _wcsicmp(path.c_str(), executablePath().c_str()) &&
               GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    };
    ComPtr<IRegisteredTask> task;
    if (root && SUCCEEDED(root->GetTask(Text(taskName()), &task)) && other(taskTarget(task.Get())))
        return true;
    wchar_t command[1024]{};
    DWORD size = sizeof command;
    if (runSuppressed() || RegGetValueW(HKEY_CURRENT_USER, runKey, L"DimmerNative", RRF_RT_REG_SZ, nullptr,
                                        command, &size) != ERROR_SUCCESS)
        return false;
    PathRemoveArgsW(command);
    PathUnquoteSpacesW(command);
    return other(command);
}
// Returns what to tell the user, or nullptr on success.
inline const wchar_t *enable(bool takeover) {
    auto root = folder();
    if (!takeover && otherCopy(root.Get()))
        return L"Another copy of Dimmer already manages startup. Change it from that copy.";
    ComPtr<IRegisteredTask> task;
    VARIANT none{};
    bool on = false;
    auto sid = userSid();
    if (root && !sid.empty() && !taskName().empty() &&
        SUCCEEDED(root->RegisterTask(Text(taskName()), Text(taskXml(executablePath(), sid)),
                                     TASK_CREATE_OR_UPDATE, none, none, TASK_LOGON_INTERACTIVE_TOKEN, none,
                                     &task)) &&
        taskOwned(root.Get(), on) && on) {
        if (startsWithWindows())
            removeRunEntry(); // A leftover entry is harmless. The second launch exits.
        return nullptr;
    }
    if (!startsWithWindows() && !addRunEntry())
        return L"Windows did not allow a startup entry.";
    return runSuppressed() ? L"Dimmer is turned off in Task Manager. Turn it on there under Startup apps." : nullptr;
}
inline bool disable() {
    auto root = folder();
    bool on = false;
    bool ok = !taskOwned(root.Get(), on) || SUCCEEDED(root->DeleteTask(Text(taskName()), 0));
    return (!startsWithWindows() || removeRunEntry()) && ok;
}
inline const wchar_t *toggle() {
    if (!enabled())
        return enable(false);
    return disable() ? nullptr : L"Could not turn off startup.";
}
// An upgrade must not undo a choice made in Task Manager or Task Scheduler.
inline bool turnedOff() {
    if (startsWithWindows())
        return runSuppressed();
    auto root = folder();
    ComPtr<IRegisteredTask> task;
    VARIANT_BOOL on = VARIANT_TRUE;
    return root && SUCCEEDED(root->GetTask(Text(taskName()), &task)) && SUCCEEDED(task->get_Enabled(&on)) && !on;
}
// Installer entry points: 0 success, 1 failure.
inline int command(const std::wstring &arg) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = arg == L"--startup-off" ? disable()
              : (arg == L"--startup-upgrade" && turnedOff()) || !enable(true) || startsWithWindows();
    if (SUCCEEDED(hr))
        CoUninitialize();
    return ok ? 0 : 1;
}
} // namespace startup
