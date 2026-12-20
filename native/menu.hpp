#pragma once
#include <deque>

// Native popup tracking, keyboard handling and submenus. Keep strings for accessibility.
struct PopupStyle {
    struct Item { wstring text; bool separator; };
    std::deque<Item> items;
    HFONT font{};
    HBRUSH background{};
    COLORREF bg{}, fg{}, hover{}, disabled{}, accent{};
    UINT dpi = 96;
    int px(int n) const { return MulDiv(n, dpi, 96); }
    ~PopupStyle() {
        if (font) DeleteObject(font);
        if (background) DeleteObject(background);
    }
    static COLORREF blend(COLORREF color, COLORREF tint, BYTE alpha) {
        auto mix = [alpha](int c, int t) { return (c * (255 - alpha) + t * alpha + 127) / 255; };
        return RGB(mix(GetRValue(color), GetRValue(tint)), mix(GetGValue(color), GetGValue(tint)),
                   mix(GetBValue(color), GetBValue(tint)));
    }
    void prepare(HMENU root, POINT p, bool light, COLORREF tint = 0, BYTE alpha = 0) {
        HIGHCONTRAST hc{sizeof(hc)};
        if (SystemParametersInfo(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON))
            return;
        UINT y{};
        GetDpiForMonitor(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dpi, &y);
        bg = light ? RGB(246,248,251) : RGB(23,27,35);
        fg = light ? RGB(23,33,43) : RGB(243,245,248);
        hover = light ? RGB(225,233,243) : RGB(51,61,76);
        disabled = light ? RGB(91,105,121) : RGB(153,165,180);
        accent = light ? RGB(0,108,105) : RGB(139,218,214);
        for (auto color : {&bg, &fg, &hover, &disabled, &accent})
            *color = blend(*color, tint, alpha);
        font = CreateFont(-px(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,
                          CLEARTYPE_QUALITY,0,L"Segoe UI");
        background = CreateSolidBrush(bg);
        if (font && background)
            attach(root);
    }
    void attach(HMENU menu) {
        MENUINFO info{sizeof(info), MIM_BACKGROUND};
        info.hbrBack = background;
        SetMenuInfo(menu, &info);
        for (int i=0; i<GetMenuItemCount(menu); ++i) {
            if (auto child = GetSubMenu(menu, i))
                attach(child);
            wchar_t title[512]{};
            MENUITEMINFO mi{sizeof(mi)};
            mi.fMask = MIIM_FTYPE | MIIM_STRING;
            mi.dwTypeData = title;
            mi.cch = 511;
            if (!GetMenuItemInfo(menu, i, TRUE, &mi)) continue;
            items.push_back({title, (mi.fType & MFT_SEPARATOR) != 0});
            mi.fMask = MIIM_FTYPE | MIIM_DATA;
            mi.fType |= MFT_OWNERDRAW;
            mi.dwItemData = items.size();
            SetMenuItemInfo(menu, i, TRUE, &mi);
        }
    }
    bool measure(MEASUREITEMSTRUCT *m) {
        if (!m || m->CtlType != ODT_MENU || !m->itemData || m->itemData > items.size()) return false;
        auto &item = items[m->itemData-1];
        HDC dc = GetDC(nullptr);
        auto old = SelectObject(dc, font);
        SIZE extent{};
        GetTextExtentPoint32(dc, item.text.c_str(), int(item.text.size()), &extent);
        SelectObject(dc, old);
        ReleaseDC(nullptr, dc);
        m->itemWidth = extent.cx + px(52);
        m->itemHeight = px(item.separator ? 9 : 32);
        return true;
    }
    bool draw(DRAWITEMSTRUCT *d) {
        if (!d || d->CtlType != ODT_MENU || !d->itemData || d->itemData > items.size()) return false;
        auto &item = items[d->itemData-1];
        HDC dc = d->hDC;
        int saved = SaveDC(dc);
        RECT r = d->rcItem;
        FillRect(dc, &r, background);
        bool off = (d->itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
        if (item.separator || (!off && (d->itemState & ODS_SELECTED))) {
            SelectObject(dc, GetStockObject(NULL_PEN));
            SelectObject(dc, GetStockObject(DC_BRUSH));
            SetDCBrushColor(dc, hover);
            RECT area = r;
            InflateRect(&area, -px(4), -px(1));
            if (item.separator) {
                area.top = (r.bottom + r.top)/2;
                area.bottom = area.top + 1;
            }
            RoundRect(dc, area.left, area.top, area.right, area.bottom, px(9), px(9));
        }
        if (!item.separator) {
            SelectObject(dc, font);
            SetBkMode(dc, TRANSPARENT);
            UINT flags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX;
            if (d->itemState & ODS_CHECKED) {
                SetTextColor(dc, accent);
                RECT check = r;
                check.left += px(10);
                DrawText(dc, L"\u2713", 1, &check, flags);
            }
            SetTextColor(dc, off ? disabled : fg);
            r.left += px(32);
            DrawText(dc, item.text.c_str(), -1, &r, flags);
        }
        RestoreDC(dc, saved);
        return true;
    }
};
