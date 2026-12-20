#pragma once
#include <algorithm>

struct Dimming {
    int level = 0;
    bool paused = false;
    void set(int value) {
        level = std::clamp(value, 0, 75);
        paused = false;
    }
    double opacity() const { return paused ? 0.0 : level / 100.0; }
    static bool check() {
        Dimming d;
        d.set(95);
        if (d.opacity() != .75) return false;
        d.paused = true;
        if (d.opacity() != 0 || d.level != 75) return false;
        d.set(-2);
        return !d.paused && d.opacity() == 0;
    }
};
