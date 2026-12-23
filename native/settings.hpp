#pragma once
#include <shobjidl.h>

namespace storage {
constexpr wchar_t key[] = L"Software\\Canopy\\DimmerNative";
inline wstring configuredFolder() {
    wchar_t folder[MAX_PATH]{};
    DWORD bytes = sizeof folder;
    if (RegGetValueW(HKEY_CURRENT_USER, key, L"SettingsFolder", RRF_RT_REG_SZ,
                     nullptr, folder, &bytes) != ERROR_SUCCESS)
        return {};
    return folder;
}
inline bool selectFolder(const wstring &folder) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, key, L"SettingsFolder", REG_SZ, folder.c_str(),
                          DWORD((folder.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
inline wstring localFolder(bool create) {
    wchar_t path[MAX_PATH]{};
    if (FAILED(SHGetFolderPath(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, path)))
        return {};
    auto folder = wstring(path) + L"\\DimmerNative";
    if (create)
        CreateDirectoryW(folder.c_str(), nullptr);
    return folder;
}
inline wstring fileIn(const wstring &folder) {
    if (folder.empty() || !std::filesystem::path(folder).is_absolute())
        return {};
    auto path = (std::filesystem::path(folder) / L"settings.ini").wstring();
    return path.size() < MAX_PATH ? path : wstring{};
}
inline bool usable(const wstring &path) {
    if (path.empty())
        return false;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    // An online-only file opens even when its contents cannot be downloaded yet.
    BYTE first{};
    DWORD count{};
    bool readable = ReadFile(h, &first, 1, &count, nullptr) != FALSE;
    CloseHandle(h);
    return readable;
}
inline bool seed(const wstring &source, const wstring &dest) {
    if (dest.empty() || source.empty())
        return false;
    if (GetFileAttributesW(source.c_str()) != INVALID_FILE_ATTRIBUTES)
        return CopyFileW(source.c_str(), dest.c_str(), TRUE) != FALSE;
    if (GetLastError() != ERROR_FILE_NOT_FOUND)
        return false;
    HANDLE h = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    CloseHandle(h);
    return true;
}
inline wstring pick(HWND owner) {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))))
        return {};
    DWORD flags{};
    if (FAILED(dialog->GetOptions(&flags)) ||
        FAILED(dialog->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST)))
        return {};
    dialog->SetTitle(L"Choose a folder for Dimmer settings.ini");
    ComPtr<IShellItem> item;
    PWSTR path{};
    if (FAILED(dialog->Show(owner)) || FAILED(dialog->GetResult(&item)) ||
        FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        return {};
    wstring result(path);
    CoTaskMemFree(path);
    return result;
}
}
