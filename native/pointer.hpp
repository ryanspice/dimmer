#pragma once
#include <windows.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#include "commands.hpp"

// Windows composes the pointer above overlays and outside the desktop color effect.
// Substitute darker copies of the user's own pointers, never editing their scheme:
// SPI_SETCURSORS reloads the originals from the registry at any time.
struct PointerDim {
    struct Frame {
        int size = 0;
        std::vector<uint32_t> pixels; // top-down straight-alpha BGRA
    };
    struct Shape {
        DWORD id{};
        int size = 0;
        POINT hot{};
        std::vector<Frame> frames;
        std::vector<DWORD> rates; // 1/60 second
    };
    // Recover straight alpha from renders over black and white. A pixel that turns darker over
    // white is a screen-inverting one: draw it light with a dark edge, as it cannot be dimmed.
    static Frame combine(const std::vector<uint32_t> &black, const std::vector<uint32_t> &white, int size) {
        Frame f{size, std::vector<uint32_t>(black.size())};
        std::vector<bool> inverted(black.size());
        for (size_t i = 0; i < black.size(); ++i) {
            int diff = int(white[i] >> 8 & 255) - int(black[i] >> 8 & 255);
            if (diff < -64) {
                inverted[i] = true;
                f.pixels[i] = 0xffffffff;
                continue;
            }
            uint32_t a = uint32_t(255 - std::clamp(diff, 0, 255)), out = a << 24;
            if (a)
                for (int s : {0, 8, 16})
                    out |= std::min(255u, ((black[i] >> s & 255) * 255 + a / 2) / a) << s;
            f.pixels[i] = out;
        }
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                auto &p = f.pixels[size_t(y) * size + x];
                if (p >> 24)
                    continue;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int nx = x + dx, ny = y + dy;
                        if (nx >= 0 && ny >= 0 && nx < size && ny < size && inverted[size_t(ny) * size + nx])
                            p = 0xff000000;
                    }
            }
        return f;
    }
    // Same blend as the overlay: color * (1 - level) + tint * level.
    static uint32_t dim(uint32_t p, int level, COLORREF tint) {
        level = std::clamp(level, 0, maxShade);
        const uint32_t t[] = {GetBValue(tint), GetGValue(tint), GetRValue(tint)};
        uint32_t out = p & 0xff000000;
        for (int i = 0; i < 3; ++i)
            out |= (((p >> (i * 8) & 255) * (100 - level) + t[i] * level + 50) / 100) << (i * 8);
        return out;
    }
    static void put(std::vector<BYTE> &out, const void *data, size_t n) {
        auto p = static_cast<const BYTE *>(data);
        out.insert(out.end(), p, p + n);
    }
    static void put32(std::vector<BYTE> &out, DWORD v) { put(out, &v, 4); }
    static void put16(std::vector<BYTE> &out, WORD v) { put(out, &v, 2); }
    static std::vector<BYTE> curFile(const Shape &s, const Frame &f, int level, COLORREF tint) {
        std::vector<BYTE> out;
        DWORD stride = DWORD((f.size + 31) / 32 * 4), bytes = 40 + DWORD(f.pixels.size()) * 4 + stride * f.size;
        put16(out, 0), put16(out, 2), put16(out, 1);
        out.push_back(BYTE(f.size)), out.push_back(BYTE(f.size)), put16(out, 0); // 256 is stored as 0
        put16(out, WORD(s.hot.x)), put16(out, WORD(s.hot.y)), put32(out, bytes), put32(out, 22);
        BITMAPINFOHEADER h{sizeof h, f.size, f.size * 2, 1, 32};
        put(out, &h, sizeof h);
        for (int y = f.size - 1; y >= 0; --y)
            for (int x = 0; x < f.size; ++x)
                put32(out, dim(f.pixels[size_t(y) * f.size + x], level, tint));
        for (int y = f.size - 1; y >= 0; --y) {
            std::vector<BYTE> row(stride);
            for (int x = 0; x < f.size; ++x)
                if (!(f.pixels[size_t(y) * f.size + x] >> 24))
                    row[x / 8] |= BYTE(0x80 >> (x % 8));
            put(out, row.data(), stride);
        }
        return out;
    }
    static std::vector<BYTE> aniFile(const Shape &s, int level, COLORREF tint) {
        std::vector<BYTE> list, out;
        put(list, "fram", 4);
        for (auto &f : s.frames) {
            auto cur = curFile(s, f, level, tint);
            put(list, "icon", 4), put32(list, DWORD(cur.size())), put(list, cur.data(), cur.size());
        }
        DWORD n = DWORD(s.frames.size()), head[9] = {36, n, n, 0, 0, 0, 0, s.rates[0], 1};
        put(out, "RIFF", 4), put32(out, 0), put(out, "ACONanih", 8), put32(out, 36), put(out, head, 36);
        put(out, "rate", 4), put32(out, n * 4), put(out, s.rates.data(), n * 4);
        put(out, "LIST", 4), put32(out, DWORD(list.size())), put(out, list.data(), list.size());
        DWORD total = DWORD(out.size()) - 8;
        memcpy(out.data() + 4, &total, 4);
        return out;
    }
    // Step rates from an .ani file. Empty for a static or malformed pointer.
    static std::vector<DWORD> steps(const std::vector<BYTE> &d) {
        auto u32 = [&](size_t at) { DWORD v{}; memcpy(&v, d.data() + at, 4); return v; };
        if (d.size() < 12 || memcmp(d.data(), "RIFF", 4) || memcmp(d.data() + 8, "ACON", 4))
            return {};
        std::vector<DWORD> rates;
        for (size_t at = 12; at + 8 <= d.size();) {
            size_t n = u32(at + 4), body = at + 8;
            if (n > d.size() - body)
                break;
            if (!memcmp(d.data() + at, "anih", 4) && n >= 36 && rates.empty()) {
                DWORD count = u32(body + 8);
                if (count < 2 || count > 256)
                    return {};
                rates.assign(count, std::max<DWORD>(1, u32(body + 28)));
            } else if (!memcmp(d.data() + at, "rate", 4) && n >= rates.size() * 4)
                for (size_t i = 0; i < rates.size(); ++i)
                    rates[i] = std::max<DWORD>(1, u32(body + i * 4));
            at = body + n + (n & 1);
        }
        return rates;
    }
    static std::vector<uint32_t> render(HCURSOR h, int size, UINT step, bool white) {
        BITMAPINFO info{{sizeof(BITMAPINFOHEADER), size, -size, 1, 32}};
        void *bits{};
        auto dc = CreateCompatibleDC(nullptr);
        auto bmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        std::vector<uint32_t> out;
        if (dc && bmp && bits) {
            auto old = SelectObject(dc, bmp);
            memset(bits, white ? 255 : 0, size_t(size) * size * 4);
            if (DrawIconEx(dc, 0, 0, h, size, size, step, nullptr, DI_NORMAL)) {
                GdiFlush();
                auto p = static_cast<uint32_t *>(bits);
                out.assign(p, p + size_t(size) * size);
            }
            SelectObject(dc, old);
        }
        if (bmp)
            DeleteObject(bmp);
        if (dc)
            DeleteDC(dc);
        return out;
    }
    static bool load(Shape &s, const wchar_t *name) {
        wchar_t path[MAX_PATH]{};
        DWORD bytes = sizeof path;
        // RRF_RT_REG_SZ also expands REG_EXPAND_SZ scheme paths.
        RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", name, RRF_RT_REG_SZ, nullptr, path, &bytes);
        HCURSOR h{};
        std::vector<DWORD> rates;
        if (*path) {
            h = HCURSOR(LoadImageW(nullptr, path, IMAGE_CURSOR, s.size, s.size, LR_LOADFROMFILE));
            std::ifstream file(path, std::ios::binary);
            rates = steps({std::istreambuf_iterator<char>(file), {}});
        }
        if (!h)
            h = HCURSOR(CopyImage(LoadCursorW(nullptr, MAKEINTRESOURCEW(s.id)), IMAGE_CURSOR, s.size, s.size,
                                  LR_COPYFROMRESOURCE));
        if (!h)
            return false;
        ICONINFO info{};
        bool ok = GetIconInfo(h, &info) != FALSE;
        if (info.hbmColor)
            DeleteObject(info.hbmColor);
        if (info.hbmMask)
            DeleteObject(info.hbmMask);
        s.hot = {LONG(info.xHotspot), LONG(info.yHotspot)};
        s.rates = rates.empty() ? std::vector<DWORD>{1} : rates;
        for (UINT i = 0; ok && i < s.rates.size(); ++i) {
            auto b = render(h, s.size, i, false), w = render(h, s.size, i, true);
            ok = !b.empty() && b.size() == w.size();
            if (ok)
                s.frames.push_back(combine(b, w, s.size));
        }
        DestroyCursor(h);
        return ok;
    }
    static HCURSOR build(const Shape &s, int level, COLORREF tint) {
        if (s.frames.size() == 1) {
            auto file = curFile(s, s.frames[0], level, tint);
            // The resource form is the image preceded by its hotspot.
            std::vector<BYTE> res;
            put16(res, WORD(s.hot.x)), put16(res, WORD(s.hot.y)), put(res, file.data() + 22, file.size() - 22);
            return HCURSOR(CreateIconFromResourceEx(res.data(), DWORD(res.size()), FALSE, 0x30000, s.size, s.size, 0));
        }
        auto file = aniFile(s, level, tint);
        return HCURSOR(CreateIconFromResourceEx(file.data(), DWORD(file.size()), FALSE, 0x30000, s.size, s.size, 0));
    }
    static int pointerSize() {
        // Windows applies the accessibility pointer size to replacements itself. Supply only the DPI size.
        POINT p{};
        GetCursorPos(&p);
        UINT x = 96, y = 96;
        GetDpiForMonitor(MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY), MDT_EFFECTIVE_DPI, &x, &y);
        return std::clamp(GetSystemMetricsForDpi(SM_CXCURSOR, x), 32, 256);
    }
    static std::wstring scheme() {
        std::wstring out;
        for (auto name : {L"Arrow", L"IBeam", L"Wait", L"AppStarting", L"Hand"}) {
            wchar_t path[MAX_PATH]{};
            DWORD bytes = sizeof path;
            RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", name, RRF_RT_REG_SZ, nullptr, path, &bytes);
            out += path;
            out += L'|';
        }
        return out;
    }
    static bool original() { return SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0) != FALSE; }
    static void mark(bool on) {
        DWORD value = on;
        RegSetKeyValueW(HKEY_CURRENT_USER, stateKey, L"PointerDimmed", REG_DWORD, &value, sizeof value);
    }
    // A killed process leaves its pointers in place until something reloads the scheme.
    static bool recover() {
        DWORD value{}, bytes = sizeof value;
        if (RegGetValueW(HKEY_CURRENT_USER, stateKey, L"PointerDimmed", RRF_RT_REG_DWORD, nullptr, &value, &bytes) !=
                ERROR_SUCCESS || !value)
            return false;
        if (!original())
            return false;
        mark(false);
        return true;
    }
    static constexpr wchar_t stateKey[] = L"Software\\Canopy\\DimmerNative";
    bool enabled = false;
    int active = 0, activeSize = 0;
    COLORREF activeTint = 0;
    std::map<int, std::vector<Shape>> cache; // By pixel size. Monitors can have different scales.
    std::wstring loaded;
    // Windows can refuse while a security prompt or the lock screen is up. Stay active and try again later.
    bool restore() {
        if (active && original()) {
            mark(false);
            active = 0;
        }
        return !active;
    }
    // Keep the active state. The next update must reload the originals before copying them.
    void schemeChanged() { cache.clear(); }
    bool update(int level, COLORREF tint, int size = 0) {
        level = std::clamp(level, 0, maxShade);
        if (!enabled || !level)
            return restore();
        if (!size)
            size = pointerSize();
        if (auto current = scheme(); current != loaded) {
            cache.clear();
            loaded = current;
        }
        auto &shapes = cache[size];
        if (!shapes.empty() && active == level && activeSize == size && activeTint == tint)
            return true;
        if (shapes.empty()) {
            if (!restore()) // A default pointer is copied from the live one, which must not be our own copy.
                return false;
            static constexpr struct { DWORD id; const wchar_t *name; } ids[] = {
                {32512, L"Arrow"}, {32513, L"IBeam"}, {32514, L"Wait"}, {32515, L"Crosshair"}, {32516, L"UpArrow"},
                {32642, L"SizeNWSE"}, {32643, L"SizeNESW"}, {32644, L"SizeWE"}, {32645, L"SizeNS"},
                {32646, L"SizeAll"}, {32648, L"No"}, {32649, L"Hand"}, {32650, L"AppStarting"}, {32651, L"Help"}};
            for (auto &i : ids) {
                Shape s{i.id, size};
                if (load(s, i.name))
                    shapes.push_back(std::move(s));
            }
        }
        mark(true);
        active = level;
        activeSize = size;
        activeTint = tint;
        size_t replaced = 0;
        for (auto &s : shapes) {
            auto h = build(s, level, tint);
            if (h && SetSystemCursor(h, s.id)) // Success transfers ownership.
                ++replaced;
            else if (h)
                DestroyCursor(h);
        }
        // One odd pointer can stay bright. Undo everything only when nothing worked.
        if (!replaced)
            restore();
        return replaced > 0;
    }
};
