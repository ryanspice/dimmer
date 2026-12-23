#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
#include "commands.hpp"

// A single desktop transform reaches shell surfaces outside the ordinary HWND stack.
// Never compose with, or restore over, a transform owned by another application.
struct DesktopEffect {
    struct Matrix { float v[5][5]{}; };
    static Matrix shade(int level, COLORREF tint) {
        Matrix m{};
        float a = std::clamp(level, 0, maxShade) / 100.f;
        for (int i = 0; i < 3; ++i)
            m.v[i][i] = 1.f - a;
        m.v[3][3] = m.v[4][4] = 1.f;
        m.v[4][0] = GetRValue(tint) * a / 255.f;
        m.v[4][1] = GetGValue(tint) * a / 255.f;
        m.v[4][2] = GetBValue(tint) * a / 255.f;
        return m;
    }
    static bool same(const Matrix &a, const Matrix &b) {
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 5; ++j)
                if (a.v[i][j] != b.v[i][j])
                    return false;
        return true;
    }
    // Allow roundoff only when confirming our own write. Subsequent ownership
    // checks compare the exact observed matrix, never a nearby external effect.
    static bool confirms(const Matrix &a, const Matrix &b) {
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 5; ++j)
                if (!(std::abs(a.v[i][j] - b.v[i][j]) <= 0.000001f))
                    return false;
        return true;
    }
    static bool eligible(size_t count, Hdr mode, bool clone, bool includeBar) {
        return includeBar && count == 1 && !clone && (mode == Hdr::Off || mode == Hdr::Unsupported);
    }
    bool enabled = false, active = false;
    bool start() {
        if (initialized)
            return true;
        if (GetTickCount64() < retryAfter)
            return false;
        retryAfter = GetTickCount64() + 5000;
        module = LoadLibraryExW(L"Magnification.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module)
            return false;
        auto init = reinterpret_cast<Simple>(GetProcAddress(module, "MagInitialize"));
        stop = reinterpret_cast<Simple>(GetProcAddress(module, "MagUninitialize"));
        get = reinterpret_cast<Color>(GetProcAddress(module, "MagGetFullscreenColorEffect"));
        set = reinterpret_cast<Color>(GetProcAddress(module, "MagSetFullscreenColorEffect"));
        zoom = reinterpret_cast<Zoom>(GetProcAddress(module, "MagGetFullscreenTransform"));
        initialized = init && stop && get && set && zoom && init();
        if (!initialized)
            unload();
        return initialized;
    }
    bool release() {
        if (!active)
            return true;
        if (!initialized)
            return false;
        Matrix now{};
        if (!get(&now))
            return false;
        if (owns(now)) {
            if (!set(&identity) || !get(&now) || owns(now))
                return false;
        }
        pending = false;
        active = false;
        return true;
    }
    bool update(int level, COLORREF tint) {
        if (!enabled || level <= 0 || !start())
            return false;
        Matrix now{};
        float factor{};
        int x{}, y{};
        if (!get(&now) || !zoom(&factor, &x, &y) || factor != 1.f || x || y)
            return false;
        if (active && !owns(now))
            active = false;
        if (!active && !same(now, identity))
            return false;
        Matrix next = shade(level, tint);
        if (active && same(now, next))
            return true;
        if (!set(&next))
            return false;
        own = next;
        active = pending = true;
        if (!get(&now) || !confirms(now, next))
            return false;
        own = now;
        pending = false;
        return true;
    }
    void shutdown() {
        release();
        if (initialized)
            stop();
        unload();
    }
  private:
    friend struct DesktopEffectTest;
    bool pending = false;
    ULONGLONG retryAfter = 0;
    bool owns(const Matrix &now) const {
        return pending ? confirms(now, own) : same(now, own);
    }
    void unload() {
        if (module)
            FreeLibrary(module);
        get = set = nullptr;
        stop = nullptr;
        zoom = nullptr;
        initialized = false;
        module = nullptr;
    }
    using Simple = BOOL (WINAPI *)();
    using Color = BOOL (WINAPI *)(Matrix *);
    using Zoom = BOOL (WINAPI *)(float *, int *, int *);
    HMODULE module{};
    bool initialized = false;
    Simple stop{};
    Color get{}, set{};
    Zoom zoom{};
    Matrix identity = shade(0, 0), own{};
};
