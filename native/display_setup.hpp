#pragma once
#include "hardware.hpp"
#include <cwctype>
#include <map>

// Hardware requests always use Display::key. Only software dimming and linking
// are scoped to the set of connected outputs. The main display keeps its old INI section.
struct DisplaySetup {
    wstring mainKey, linkSection = L"Dimmer";
    bool desktop = true;
    bool needsSave = false, retryDiscovery = false;

    // Keep failed writes under their original INI section, even after a dock is
    // disconnected. Reading a different settings file resets this entire setup.
    std::map<std::pair<wstring, wstring>, int> pending;
    int value(const wstring &ini, const wstring &section, const wchar_t *field, int fallback = 0) const {
        auto it = pending.find({section, field});
        return it != pending.end() ? it->second : int(GetPrivateProfileInt(section.c_str(), field, fallback, ini.c_str()));
    }
    bool flush(const wstring &ini) {
        if (!ini.empty())
            std::erase_if(pending, [&](const auto &entry) {
                const auto &[section, field] = entry.first;
                return WritePrivateProfileString(section.c_str(), field.c_str(), std::to_wstring(entry.second).c_str(),
                                                 ini.c_str()) != FALSE;
            });
        return pending.empty();
    }

    static DisplayTopology findPanels() { return DisplayTopology::query(nullptr, 0, true); }
    void discover(const DisplayTopology &panels) {
        desktop = panels.valid && panels.entries.empty();
        retryDiscovery = !panels.valid;
        if (!panels.valid)
            return;
        for (const auto &panel : panels.entries)
            if (!panel.key.empty() && (mainKey.empty() || !_wcsicmp(mainKey.c_str(), panel.key.c_str()))) {
                mainKey = panel.key;
                needsSave = true;
                break;
            }
        retryDiscovery = !desktop && mainKey.empty();
    }

    void read(const wstring &ini, DisplayTopology (*query)() = findPanels) {
        *this = {};
        auto knownPanel = [&](const wchar_t *key) {
            return GetPrivateProfileInt(key, L"BuiltIn", 0, ini.c_str()) == 1 ||
                   GetPrivateProfileInt(key, L"FollowWindows", 0, ini.c_str()) == 1 ||
                   GetPrivateProfileInt(key, L"WindowsLevel", -1, ini.c_str()) <= 100;
        };
        wchar_t saved[512]{};
        if (GetPrivateProfileString(L"Dimmer", L"MainDisplay", L"", saved, 512, ini.c_str())) {
            mainKey = saved;
            // Windows may temporarily omit every internal path with the lid closed.
            if (knownPanel(saved)) {
                desktop = false;
                return;
            }
        }
        discover(query());
        // Older versions saved the Book's WMI reading even when there was no MainDisplay key.
        if (mainKey.empty()) {
            vector<wchar_t> sections(32768);
            GetPrivateProfileSectionNames(sections.data(), DWORD(sections.size()), ini.c_str());
            for (auto key = sections.data(); *key; key += wcslen(key) + 1)
                if (!_wcsnicmp(key, L"DISPLAY\\", 8) && knownPanel(key)) {
                    mainKey = key;
                    needsSave = true;
                    desktop = false;
                    retryDiscovery = false;
                    break;
                }
        }
    }

    // A change in resolution, enumeration order or Windows primary is not a new setup.
    static wstring identity(const Display &d) {
        auto id = d.clone ? d.mirror : d.key;
        for (auto &c : id)
            c = wchar_t(std::towupper(c));
        return id;
    }
    static wstring section(const vector<wstring> &ids) {
        // Keep INI section names short even on large multi-monitor docks.
        unsigned long long hash = 14695981039346656037ull;
        for (auto &id : ids)
            for (wchar_t c : id + L"\n")
                hash = (hash ^ c) * 1099511628211ull;
        return L"Setup-" + std::to_wstring(hash);
    }

    bool assign(vector<Display> &list, const wstring &ini, DisplayTopology (*query)() = findPanels) {
        if (retryDiscovery)
            discover(query());
        const Display *primary = nullptr, *panel = nullptr;
        vector<wstring> ids;
        for (auto &d : list) {
            auto id = identity(d);
            if (!d.identified || id.empty())
                continue;
            ids.push_back(std::move(id));
            if (d.clone)
                continue;
            // WMI can identify the built-in backlight before display-config is ready.
            if (d.internal && (!panel || !panel->internal || d.key == mainKey || (d.primary && panel->key != mainKey)))
                panel = &d;
            else if (!panel && mainKey.empty() && !d.instance.empty() && d.instance != L"saved")
                panel = &d;
            if (d.primary)
                primary = &d;
        }
        std::sort(ids.begin(), ids.end());
        auto unique = [&](const Display &d) {
            auto matches = std::equal_range(ids.begin(), ids.end(), identity(d));
            return matches.second - matches.first == 1;
        };
        auto source = panel ? panel : (desktop && mainKey.empty() ? primary : nullptr);
        if (source && unique(*source)) {
            if (mainKey != source->key || (panel && (desktop || retryDiscovery))) {
                mainKey = source->key;
                needsSave = true;
            }
            if (panel) {
                desktop = false;
                retryDiscovery = false;
            }
        }
        if (needsSave && (desktop || WritePrivateProfileString(mainKey.c_str(), L"BuiltIn", L"1", ini.c_str())) &&
            WritePrivateProfileString(L"Dimmer", L"MainDisplay", mainKey.c_str(), ini.c_str()))
            needsSave = false;
        bool stable = !ids.empty() && ids.size() == list.size() &&
                      std::adjacent_find(ids.begin(), ids.end()) == ids.end();
        linkSection = stable ? section(ids) : L"";
        for (auto &d : list) {
            if (d.identified && !d.clone && !mainKey.empty() && !_wcsicmp(d.key.c_str(), mainKey.c_str()) &&
                unique(d)) {
                d.dimSection.clear();
                d.choice = DimChoice::Main;
                if (list.size() == 1)
                    linkSection = L"Dimmer";
            } else if (!stable) {
                // Never read from or write to a recycled Windows display number.
                d.dimSection = L"Temporary-" + d.key;
                d.choice = DimChoice::Unknown;
            } else {
                auto index = std::lower_bound(ids.begin(), ids.end(), identity(d)) - ids.begin();
                d.dimSection = linkSection + L"-" + std::to_wstring(index);
                auto mode = value(ini, d.dimKey(), L"Mode");
                d.choice = mode == 2 ? DimChoice::Inherited : mode == 1 ? DimChoice::Manual : DimChoice::Pending;
            }
        }
        return !needsSave;
    }
};
