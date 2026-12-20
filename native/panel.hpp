#pragma once
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <string>
using std::wstring;
using namespace Gdiplus;
using std::to_wstring;
constexpr int width = 364, height = 482;
enum Control { None, Menu, Device, Brightness, WhiteLevel, Shade, Day, Evening, Night, Link, Clear, Count };
struct Box {
    int x, y, w, h;
};
constexpr Box boxes[Count] = {{},
                              {304, 12, 42, 36},
                              {18, 62, 328, 46},
                              {18, 124, 328, 61},
                              {18, 196, 328, 61},
                              {18, 268, 328, 61},
                              {18, 347, 104, 38},
                              {130, 347, 104, 38},
                              {242, 347, 104, 38},
                              {18, 429, 172, 36},
                              {202, 429, 144, 36}};
inline Control hit(int x, int y) {
    for (int i = 1; i < Count; i++) {
        auto b = boxes[i];
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h)
            return Control(i);
    }
    return None;
}
inline int sliderValue(int x, int maximum) {
    return std::clamp(((x - 28) * maximum + 154) / 308, 0, maximum);
}
constexpr DWORD ink = 0xfff3f5f8, muted = 0xffaab5c4, base = 0xff171b23, surface = 0xff242b36,
                raised = 0xff333d4c, amber = 0xffffc573, blue = 0xff8bdad6;
struct View {
    wstring name = L"Finding displays", note = L"Reading monitor controls…";
    int brightness = -1, shade = 0, white = -1;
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
inline void render(Graphics &g, const View &v, float scale) {
    const DWORD ink = v.light ? 0xff17212b : ::ink, muted = v.light ? 0xff455867 : ::muted,
                base = v.light ? 0xfff6f8fb : ::base, surface = v.light ? 0xffe7edf4 : ::surface,
                raised = v.light ? 0xffc7d3dc : ::raised, amber = v.light ? 0xff914400 : ::amber,
                blue = v.light ? 0xff006c69 : ::blue;
    g.Clear(Color(base));
    g.ScaleTransform(scale, scale);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    auto button = [&](Control c, DWORD fill) {
        Box b = boxes[c];
        if (v.focus == c)
            capsule(g, {b.x - 2, b.y - 2, b.w + 4, b.h + 4}, 11, blue);
        capsule(g, b, 9, v.hover == c ? raised : fill);
    };
    sun(g, 32, 31, amber);
    label(g, L"Dimmer", {56, 10, 205, 40}, 21, ink, true);
    DWORD violet = v.light ? 0xff6944aa : 0xffc6adff;
    capsule(g, {164, 17, 132, 27}, 12, surface);
    label(g, v.hdr, {164, 17, 132, 27}, 13, v.hdr == L"HDR on" ? violet : muted, true, StringAlignmentCenter);
    button(Menu, base);
    for (int i = 0; i < 3; i++)
        capsule(g, {315 + 8 * i, 28, 4, 4}, 2, ink);
    button(Device, surface);
    label(g, v.name, {32, 62, 268, 46}, 15, ink, true);
    Pen arrow(Color(muted), 1.8f);
    g.DrawLine(&arrow, 313, 83, 319, 89);
    g.DrawLine(&arrow, 319, 89, 325, 83);
    auto slider = [&](Control c, const wchar_t *title, int value, int max, DWORD tint) {
        auto b = boxes[c];
        if (v.focus == c)
            button(c, base);
        label(g, title, {24, b.y, 190, 25}, 15, ink);
        auto level = value < 0 ? wstring(L"Unavailable") : to_wstring(value) + L"%";
        if (c == WhiteLevel && value >= 0)
            level += L" · " + to_wstring(80 + 4 * value) + L" nits";
        label(g, level, {184, b.y, 156, 25}, 15, value < 0 ? muted : tint, true, StringAlignmentFar);
        int y = b.y + 44;
        capsule(g, {28, y - 3, 308, 6}, 3, raised);
        if (value < 0)
            return;
        int length = (308 * value + max / 2) / max;
        if (length >= 6)
            capsule(g, {28, y - 3, length, 6}, 3, tint);
        int r = v.hover == c ? 10 : 8;
        capsule(g, {28 + length - r, y - r, r * 2, r * 2}, r, tint);
        capsule(g, {25 + length, y - 3, 6, 6}, 3, base);
    };
    slider(Brightness, L"Brightness", v.brightness, 100, amber);
    slider(WhiteLevel, L"SDR brightness", v.white, 100, violet);
    slider(Shade, L"Extra dim", v.shade, 75, blue);
    for (auto c : {Day, Evening, Night}) {
        button(c, surface);
        label(g,
              c == Day       ? L"Day"
              : c == Evening ? L"Evening"
                             : L"Night",
              boxes[c], 14, ink, false, StringAlignmentCenter);
    }
    label(g, v.note, {20, 390, 324, 31}, 13, muted);
    SolidBrush rule{Color(raised)};
    g.FillRectangle(&rule, 18, 422, 328, 1);
    button(Link, base);
    capsule(g, {24, 438, 34, 18}, 9, v.linked ? blue : raised);
    capsule(g, {v.linked ? 42 : 26, 440, 14, 14}, 7, v.linked ? base : ink);
    label(g, L"Link displays", {68, 429, 120, 36}, 14, ink);
    button(Clear, surface);
    label(g, L"Clear dimming", boxes[Clear], 14, blue, true, StringAlignmentCenter);
}
