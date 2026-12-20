#pragma once
// Exercise the effect lifetime without changing desktop colors in --check.
struct DesktopEffectTest {
    using Matrix = DesktopEffect::Matrix;
    inline static Matrix current{};
    inline static bool blockRestore{};
    static BOOL WINAPI read(Matrix *out) {
        *out = current;
        return TRUE;
    }
    static BOOL WINAPI write(Matrix *in) {
        if (blockRestore)
            return FALSE;
        current = *in;
        if (current.v[0][0] != 1.f)
            current.v[0][0] += 0.0000001f;
        return TRUE;
    }
    static BOOL WINAPI scale(float *factor, int *x, int *y) {
        *factor = 1.f;
        *x = *y = 0;
        return TRUE;
    }
    static bool run() {
        DesktopEffect effect;
        effect.initialized = effect.enabled = true;
        effect.get = read;
        effect.set = write;
        effect.zoom = scale;
        current = effect.identity;
        blockRestore = false;
        if (!effect.update(64, 0))
            return false;
        blockRestore = true;
        if (effect.release() || !effect.active)
            return false;
        blockRestore = false;
        if (!effect.release() || effect.active || !DesktopEffect::same(current, effect.identity))
            return false;
        if (!effect.update(32, 0))
            return false;
        auto external = DesktopEffect::shade(20, 0);
        current = external;
        return effect.release() && !effect.update(64, 0) && DesktopEffect::same(current, external);
    }
};
