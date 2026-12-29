#pragma once
#include "version.h"
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <string>
using std::wstring;
using namespace Gdiplus;
using std::to_wstring;
constexpr int width = 364;
inline int height = 482;
enum Control { None, HdrButton, Menu, Device, Brightness, WhiteLevel, Shade, InheritDim, Day, Evening, Night, Link, Clear, LessDim, ResetOffset, MoreDim, AboutBack, Count };
struct Box {
    int x, y, w, h;
};
constexpr Box full[Count] = {{},
                              {164, 14, 132, 32},
                              {304, 12, 42, 36},
                              {18, 62, 328, 46},
                              {18, 124, 328, 61},
                              {18, 196, 328, 61},
                              {18, 268, 328, 61},
                              {},
                              {18, 347, 104, 38},
                              {130, 347, 104, 38},
                              {242, 347, 104, 38},
                              {18, 429, 172, 36},
                              {202, 429, 144, 36}};
enum Part { Logo, Title, Badge, Selector, Backlight, PaperWhite, Extra, Presets, StatusRow, Linking, Reset, Dots, SliderTitles, SliderPercentages, Parts };
constexpr int slimMask = (1 << Logo) | (1 << Title) | (1 << Badge) | (1 << Presets) |
                         (1 << StatusRow) | (1 << Linking) | (1 << Reset);
inline int hidden = 0, normalMask = 0, noteY = 390;
inline bool mono = false, slim = false;
inline bool shown(Part part) { return !(hidden & (1 << part)); }
inline Box boxes[Count]{};
inline int sliderInset(Control c) { return c == Shade && boxes[InheritDim].w ? 40 : 0; }
inline int sliderSpan(Control c) {
    return (!shown(SliderTitles) && shown(SliderPercentages) ? 218 : 308) - sliderInset(c);
}
inline bool valueHit(Control c, int x, int y) {
    return shown(SliderPercentages) &&
           (shown(SliderTitles) ? x >= 250 - sliderInset(c) && y < boxes[c].y + 28
                                : x >= 264 - sliderInset(c));
}
inline void layout(bool available, bool important = false, bool editOffset = false, bool offerDim = false) {
    std::copy_n(full, Count, boxes);
    bool compact = !shown(Logo) && !shown(Title) && !shown(Badge);
    if (!shown(Badge))
        boxes[HdrButton] = {};
    if (!shown(Dots))
        boxes[Menu] = {};
    int y = compact ? 12 : 62;
    if (shown(Selector)) {
        boxes[Device].y = y;
        if (compact && shown(Dots)) {
            boxes[Device].w = 276;
            boxes[Menu].y = 17;
        }
        y += 62;
    } else {
        boxes[Device] = {};
        y = compact ? (shown(Dots) ? 54 : 12) : 62;
    }
    auto row = [&](Control c, bool show) {
        if (show) {
            boxes[c].y = y;
            boxes[c].h = shown(SliderTitles) ? 61 : (shown(SliderPercentages) ? 40 : 32);
            y += boxes[c].h + (shown(SliderTitles) ? 11 : 4);
        } else
            boxes[c] = {};
    };
    row(Brightness, shown(Backlight));
    row(WhiteLevel, shown(PaperWhite) && available);
    row(Shade, shown(Extra));
    if (offerDim && boxes[Shade].w) {
        auto &b = boxes[Shade];
        boxes[InheritDim] = {314, b.y + (shown(SliderTitles) ? 28 : (b.h - 32) / 2), 32, 32};
        b.w -= sliderInset(Shade);
    }
    if (editOffset) {
        boxes[LessDim] = {18, y, 48, 34};
        boxes[ResetOffset] = {74, y, 216, 34};
        boxes[MoreDim] = {298, y, 48, 34};
        y += 42;
    }
    for (auto c : {Day, Evening, Night})
        if (shown(Presets))
            boxes[c].y = y + 7;
        else
            boxes[c] = {};
    if (shown(Presets))
        y += 50;
    noteY = shown(StatusRow) || important ? y : -1;
    if (noteY >= 0)
        y += 32;
    boxes[Link].y = boxes[Clear].y = y + 7;
    if (!shown(Linking))
        boxes[Link] = {};
    if (!shown(Reset))
        boxes[Clear] = {};
    if (shown(Linking) || shown(Reset))
        y += 43;
    // Keep a recovery control if every interactive row was hidden.
    if (std::none_of(boxes + 1, boxes + Count, [](Box b) { return b.w != 0; })) {
        boxes[Menu] = full[Menu];
        if (noteY >= 0) {
            noteY = std::max(noteY, 54);
            y = noteY + 32;
        } else
            y = std::max(y, 54);
    }
    height = y + 17;
}
inline Control hit(int x, int y) {
    for (int i = 1; i < Count; i++) {
        auto b = boxes[i];
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h)
            return Control(i);
    }
    return None;
}
inline int sliderValue(int x, int maximum, Control c = None) {
    int span = sliderSpan(c);
    return std::clamp(((x - 28) * maximum + span / 2) / span, 0, maximum);
}
constexpr DWORD ink = 0xfff3f5f8, muted = 0xffaab5c4, base = 0xff171b23, surface = 0xff242b36,
                raised = 0xff333d4c, amber = 0xffffc573, blue = 0xff8bdad6;
struct View {
    wstring name = L"Finding displays", note = L"Reading monitor controls…";
    int offset = 0;
    int brightness = -1, shade = 0, white = -1;
    bool hdrEnabled = false, following = false, about = false;
    wstring hdr = L"Checking HDR";
    bool linked = false, light = false;
    Control hover = None, focus = None;
};
inline void capsule(Graphics &g, Box b, int r, DWORD color) {
    GraphicsPath path;
    int s = 2 * r;
    path.AddArc(b.x, b.y, s, s, 180, 90);
    path.AddArc(b.x + b.w - s, b.y, s, s, 270, 90);
    path.AddArc(b.x + b.w - s, b.y + b.h - s, s, s, 0, 90);
    path.AddArc(b.x, b.y + b.h - s, s, s, 90, 90);
    path.CloseFigure();
    SolidBrush brush{Color(color)};
    g.FillPath(&brush, &path);
}
inline void label(Graphics &g, const wstring &text, Box b, int size, DWORD color, bool bold = false,
                  StringAlignment align = StringAlignmentNear) {
    Font font(L"Segoe UI", REAL(size), bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    StringFormat fmt;
    fmt.SetAlignment(align);
    fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    fmt.SetTrimming(StringTrimmingEllipsisCharacter);
    SolidBrush brush{Color(color)};
    g.DrawString(text.c_str(), -1, &font, RectF(REAL(b.x), REAL(b.y), REAL(b.w), REAL(b.h)), &fmt, &brush);
}
inline void sun(Graphics &g, int x, int y, DWORD color) {
    SolidBrush brush{Color(color)};
    g.FillEllipse(&brush, x - 6, y - 6, 12, 12);
    Pen pen(Color(color), 2.f);
    for (int i = 0; i < 8; i++) {
        auto state = g.Save();
        g.TranslateTransform(REAL(x), REAL(y));
        g.RotateTransform(45.f * i);
        g.DrawLine(&pen, 0, -9, 0, -12);
        g.Restore(state);
    }
}
inline void render(Graphics &g, const View &v, float scale, bool backdrop = false) {
    const DWORD ink = v.light ? 0xff17212b : ::ink, muted = v.light ? 0xff455867 : ::muted,
                base = v.light ? 0xfff6f8fb : ::base, surface = v.light ? 0xffe7edf4 : ::surface,
                raised = v.light ? 0xffc7d3dc : ::raised, amber = v.light ? 0xff914400 : ::amber,
                blue = v.light ? 0xff006c69 : ::blue;
    g.Clear(Color(backdrop ? 0u : base));
    g.ScaleTransform(scale, scale);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    auto button = [&](Control c, DWORD fill) {
        Box b = boxes[c];
        if (v.focus == c)
            capsule(g, {b.x - 2, b.y - 2, b.w + 4, b.h + 4}, 11, blue);
        capsule(g, b, 9, v.hover == c ? raised : fill);
    };
    if (v.about) {
        sun(g, 34, 34, amber);
        label(g, L"Dimmer Native  " DIMMER_VERSION, {60, 14, 276, 40}, 21, ink, true);
        label(g, L"Adjust monitor brightness and add a soft", {22, 64, 322, 22}, 15, ink);
        label(g, L"shade when the lowest setting is too bright.", {22, 86, 322, 22}, 15, ink);
        label(g, L"Inspired by", {22, 125, 320, 22}, 14, muted, true);
        capsule(g, {18, 156, 328, 138}, 12, surface);
        label(g, L"Dimmer  ·  Nelson Pires", {32, 165, 302, 24}, 15, ink, true);
        label(g, L"Software dimming for each display", {32, 190, 300, 22}, 14, muted);
        label(g, L"Twinkle Tray  ·  Alexander Frangos", {32, 231, 306, 24}, 15, ink, true);
        label(g, L"Monitor controls in the Windows tray", {32, 256, 300, 22}, 14, muted);
        button(AboutBack, surface);
        label(g, L"Back to controls", boxes[AboutBack], 14, blue, true, StringAlignmentCenter);
        return;
    }
    if (shown(Logo))
        sun(g, 32, 31, amber);
    if (shown(Title))
        label(g, L"Dimmer", {shown(Logo) ? 56 : 20, 10, 106, 40}, 21, ink, true);
    DWORD violet = v.light ? 0xff6944aa : 0xffc6adff;
    if (shown(Badge) && v.hdrEnabled) {
        button(HdrButton, surface);
        bool on = v.hdr == L"HDR on";
        label(g, L"HDR", {178, 14, 56, 32}, 14, ink, true);
        capsule(g, {243, 21, 39, 18}, 9, on ? violet : raised);
        capsule(g, {on ? 266 : 245, 23, 14, 14}, 7, on ? base : ink);
    } else if (shown(Badge)) {
        capsule(g, boxes[HdrButton], 12, surface);
        label(g, v.hdr, boxes[HdrButton], 13, muted, true, StringAlignmentCenter);
    }
    if (boxes[Menu].w) {
        button(Menu, base);
        for (int i = 0; i < 3; i++)
            capsule(g, {315 + 8 * i, boxes[Menu].y + 16, 4, 4}, 2, ink);
    }
    if (shown(Selector)) {
        auto b = boxes[Device];
        button(Device, surface);
        label(g, v.name, {32, b.y, b.w - 60, 46}, 15, ink, true);
        Pen arrow(Color(muted), 1.8f);
        int x = b.x + b.w - 27;
        g.DrawLine(&arrow, x - 6, b.y + 21, x, b.y + 27);
        g.DrawLine(&arrow, x, b.y + 27, x + 6, b.y + 21);
    }
    auto slider = [&](Control c, const wchar_t *title, int value, int max, DWORD tint) {
        auto b = boxes[c];
        if (!b.w)
            return;
        if (v.focus == c)
            button(c, base);
        bool titles = shown(SliderTitles);
        if (titles)
            label(g, title, {24, b.y, 190, 25}, 15, ink);
        if (shown(SliderPercentages) || (titles && value < 0)) {
            auto level = value < 0 ? wstring(titles ? L"Unavailable" : L"—") : to_wstring(value) + L"%";
            if (titles && c == WhiteLevel && value >= 0)
                level += L" · " + to_wstring(80 + 4 * value) + L" nits";
            label(g, level, {184 - sliderInset(c), b.y + (titles ? 0 : 7), 156, 25}, 15,
                  value < 0 ? muted : tint, true, StringAlignmentFar);
        }
        int y = b.y + (titles ? 44 : b.h / 2);
        int span = sliderSpan(c);
        capsule(g, {28, y - 3, span, 6}, 3, raised);
        if (value < 0)
            return;
        int length = (span * value + max / 2) / max;
        if (length >= 6)
            capsule(g, {28, y - 3, length, 6}, 3, tint);
        int r = v.hover == c ? 10 : 8;
        capsule(g, {28 + length - r, y - r, r * 2, r * 2}, r, tint);
        capsule(g, {25 + length, y - 3, 6, 6}, 3, base);
    };
    slider(Brightness, L"Brightness", v.brightness, 100, amber);
    slider(WhiteLevel, L"SDR brightness", v.white, 100, violet);
    slider(Shade, v.following ? L"Extra dim · Windows" : L"Extra dim", v.shade, maxShade, blue);
    if (boxes[InheritDim].w) {
        button(InheritDim, surface);
        label(g, L"?", boxes[InheritDim], 18, blue, true, StringAlignmentCenter);
    }
    if (boxes[ResetOffset].w) {
        for (auto c : {LessDim, ResetOffset, MoreDim})
            button(c, surface);
        label(g, L"−", boxes[LessDim], 18, ink, true, StringAlignmentCenter);
        label(g, L"+", boxes[MoreDim], 18, ink, true, StringAlignmentCenter);
        wstring value = v.offset > 0 ? L"+" : L"";
        label(g, L"Dim offset  " + value + to_wstring(v.offset) + L"%   ·   Reset", boxes[ResetOffset],
              14, blue, true, StringAlignmentCenter);
    }
    for (auto c : {Day, Evening, Night}) {
        if (!boxes[c].w)
            continue;
        button(c, surface);
        label(g,
              c == Day       ? L"Day"
              : c == Evening ? L"Evening"
                             : L"Night",
              boxes[c], 14, ink, false, StringAlignmentCenter);
    }
    if (noteY >= 0)
        label(g, v.note, {20, noteY, 324, 31}, 13, muted);
    if (shown(Linking) || shown(Reset)) {
        SolidBrush rule{Color(raised)};
        g.FillRectangle(&rule, 18, height - 60, 328, 1);
    }
    if (shown(Linking)) {
        int y = boxes[Link].y;
        button(Link, base);
        capsule(g, {24, y + 9, 34, 18}, 9, v.linked ? blue : raised);
        capsule(g, {v.linked ? 42 : 26, y + 11, 14, 14}, 7, v.linked ? base : ink);
        label(g, L"Link displays", {68, y, 120, 36}, 14, ink);
    }
    if (shown(Reset)) {
        button(Clear, surface);
        label(g, L"Clear dimming", boxes[Clear], 14, blue, true, StringAlignmentCenter);
    }
}
