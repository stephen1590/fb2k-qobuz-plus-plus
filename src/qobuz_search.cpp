// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Carl Kittelberger <icedream@icedream.pw>
// SPDX-FileCopyrightText: 2026 yasudaz <https://github.com/yasudaz>

#include "stdafx.h"
#include "common.h"
#include "qobuz_html_view.h"
#include "resource.h"

#include <columns_ui-sdk/ui_extension.h>
#include <gdiplus.h>
#include <windowsx.h>
#include <thread>
#include <memory>
#include <mutex>
#include <algorithm>
#include <set>

// GUIDs for menu registration
static constexpr GUID guid_mainmenu_group =
    { 0x5a7b3a0c, 0x1f8e, 0x4d2b, { 0xa3, 0x51, 0x7c, 0x9e, 0x2d, 0x4b, 0x6f, 0x88 } };
static constexpr GUID guid_cmd_search =
    { 0x8e2f1b9d, 0x4c7a, 0x4e3f, { 0xb2, 0x64, 0x1a, 0x8d, 0x5c, 0x3e, 0x7b, 0x95 } };
static constexpr GUID guid_cmd_sync =
    { 0x47f0c6b8, 0xd215, 0x4a9e, { 0xb3, 0x7c, 0x60, 0x1e, 0x8f, 0xa9, 0x54, 0x22 } };
static constexpr GUID guid_cmd_reports =
    { 0xf15a83c7, 0x7e02, 0x4b94, { 0x8d, 0x6a, 0x29, 0xc0, 0x5f, 0xe7, 0x41, 0xd3 } };

#define WM_ART_LOADED (WM_APP + 1)  // LPARAM = new std::string* (raw image data)

// ---- GDI+ Image Helpers --------------------------------------------------

static ULONG_PTR g_gdiplusToken = 0;
static void ensure_gdiplus() {
    static std::once_flag flag;
    std::call_once(flag, []() {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&g_gdiplusToken, &input, nullptr);
    });
}

static Gdiplus::Bitmap* load_bitmap_from_memory(const void* data, size_t size) {
    if (!data || size == 0) return nullptr;
    HGLOBAL hGlobal = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!hGlobal) return nullptr;
    void* pMem = GlobalLock(hGlobal);
    if (!pMem) {
        GlobalFree(hGlobal);
        return nullptr;
    }
    memcpy(pMem, data, size);
    GlobalUnlock(hGlobal);

    IStream* pStream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(hGlobal, TRUE, &pStream))) {
        GlobalFree(hGlobal);
        return nullptr;
    }
    ensure_gdiplus();
    Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromStream(pStream);
    pStream->Release();
    if (bmp && bmp->GetLastStatus() != Gdiplus::Ok) {
        delete bmp;
        return nullptr;
    }
    return bmp;
}

static void draw_bitmap_fitted(HDC hdc, Gdiplus::Bitmap* bmp, const RECT& rcDest) {
    if (!bmp) return;
    int destW = rcDest.right - rcDest.left;
    int destH = rcDest.bottom - rcDest.top;
    if (destW <= 0 || destH <= 0) return;

    int bmpW = bmp->GetWidth();
    int bmpH = bmp->GetHeight();
    if (bmpW <= 0 || bmpH <= 0) return;

    float scale = (std::min)((float)destW / bmpW, (float)destH / bmpH);
    int drawW = (int)(bmpW * scale);
    int drawH = (int)(bmpH * scale);
    int drawX = rcDest.left + (destW - drawW) / 2;
    int drawY = rcDest.top + (destH - drawH) / 2;

    ensure_gdiplus();
    Gdiplus::Graphics g(hdc);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.DrawImage(bmp, drawX, drawY, drawW, drawH);
}

// Downloads a cover and posts it to the window as WM_ART_LOADED.
static void load_cover(HWND window, const std::string& url) {
    std::thread([url, window]() {
        try {
            auto* data = new std::string(download_cover(url));
            if (!PostMessageW(window, WM_ART_LOADED, 0, (LPARAM)data)) delete data;
        } catch (...) {}
    }).detach();
}

// Takes over what WM_ART_LOADED brought.
static void show_loaded(Gdiplus::Bitmap*& shown, std::string* data) {
    delete shown;
    shown = load_bitmap_from_memory(data->data(), data->size());
    delete data;
}

static void run_dialog(int id, HWND parent, DLGPROC proc, void* state) {
    DialogBoxParamW(core_api::get_my_instance(), MAKEINTRESOURCEW(id), parent, proc, (LPARAM)state);
}

// ---- Art Viewer Dialog Proc ---------------------------------------------

struct ArtViewerState {
    std::string title;
    std::string cover_url;
    Gdiplus::Bitmap* bmp = nullptr;
    fb2k::CCoreDarkModeHooks dark_mode;
};

// Shows around a cover that is not square, and until it has loaded.
static void fill_like_dialog(HWND dialog, const DRAWITEMSTRUCT& item) {
    auto brush = (HBRUSH)SendMessageW(dialog, WM_CTLCOLORSTATIC, (WPARAM)item.hDC, (LPARAM)item.hwndItem);
    FillRect(item.hDC, &item.rcItem, brush ? brush : GetSysColorBrush(COLOR_BTNFACE));
}

static INT_PTR CALLBACK ArtViewerDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<ArtViewerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG: {
        state = reinterpret_cast<ArtViewerState*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)state);
        if (!state) return TRUE;
        state->dark_mode.AddDialogWithControls(hwnd);

        std::wstring wtitle = L"Album Art";
        if (!state->title.empty()) {
            wtitle += L" - " + to_wide(state->title);
        }
        SetWindowTextW(hwnd, wtitle.c_str());

        if (!state->cover_url.empty()) {
            load_cover(hwnd, state->cover_url);
        }
        return TRUE;
    }

    case WM_ART_LOADED: {
        auto* data = reinterpret_cast<std::string*>(lParam);
        if (state && data) {
            show_loaded(state->bmp, data);
            InvalidateRect(hwnd, NULL, TRUE);
        }
        return 0;
    }

    case WM_DRAWITEM: {
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (dis->CtlID == IDC_ART_VIEWER_IMAGE) {
            fill_like_dialog(hwnd, *dis);
            if (state && state->bmp) {
                draw_bitmap_fitted(dis->hDC, state->bmp, dis->rcItem);
            }
            return TRUE;
        }
        break;
    }

    case WM_SIZE: {
        HWND hImg = GetDlgItem(hwnd, IDC_ART_VIEWER_IMAGE);
        if (hImg) {
            MoveWindow(hImg, 0, 0, LOWORD(lParam), HIWORD(lParam), TRUE);
        }
        InvalidateRect(hwnd, NULL, TRUE);
        return 0;
    }

    case WM_COMMAND: {
        if (LOWORD(wParam) == IDCANCEL || LOWORD(wParam) == IDOK) {
            EndDialog(hwnd, 0);
            return TRUE;
        }
        break;
    }

    case WM_DESTROY: {
        if (state) {
            delete state->bmp;
            state->bmp = nullptr;
        }
        return 0;
    }
    }
    return FALSE;
}

void show_art_window(HWND parent, const std::string& title, const std::string& cover_url) {
    ArtViewerState state{ title, cover_url };
    run_dialog(IDD_QOBUZ_ART_VIEWER, parent, ArtViewerDlgProc, &state);
}

// ---- Lists of tracks and albums ------------------------------------------

static void set_lv_item_text(HWND lv, int row, int col, const std::wstring& text) {
    LVITEMW item = {};
    item.mask      = LVIF_TEXT;
    item.iItem     = row;
    item.iSubItem  = col;
    item.pszText   = (LPWSTR)text.c_str();
    if (col == 0)
        ListView_InsertItem(lv, &item);
    else
        ListView_SetItem(lv, &item);
}

// Where to open the menu of a list. The keyboard's menu key gives no position, so it goes under the selected row.
static POINT menu_position(HWND list, LPARAM lp) {
    if (lp != -1) return { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    const int selected = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    ListView_EnsureVisible(list, selected, FALSE);
    RECT row = {};
    ListView_GetItemRect(list, selected, &row, LVIR_LABEL);
    POINT at = { row.left, row.bottom };
    ClientToScreen(list, &at);
    return at;
}

static std::optional<QobuzTrack> selected_row(HWND list, const std::vector<QobuzTrack>& rows) {
    const int row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    return row < 0 || row >= (int)rows.size() ? std::nullopt : std::optional(rows[row]);
}

// ---- Album Details Dialog Proc -------------------------------------------

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

static inline POINT dlu_to_px(HWND hwnd, int dluX, int dluY) {
    RECT rc = { 0, 0, dluX, dluY };
    MapDialogRect(hwnd, &rc);
    return { rc.right, rc.bottom };
}

// Places the buttons along the bottom edge with the status line above them, in as many rows as they need.
// Returns where the status line starts.
static int place_action_row(HWND hwnd, const std::vector<int>& buttons) {
    RECT client;
    GetClientRect(hwnd, &client);
    const POINT margin = dlu_to_px(hwnd, 10, 10), gap = dlu_to_px(hwnd, 4, 4), padding = dlu_to_px(hwnd, 12, 10);
    const int height = dlu_to_px(hwnd, 0, 16).y, width = (std::max)(1, (int)(client.right - 2 * margin.x));

    HDC dc = GetDC(hwnd);
    HGDIOBJ previous = SelectObject(dc, (HFONT)SendMessageW(hwnd, WM_GETFONT, 0, 0));
    std::vector<FlowItem> items;
    for (int id : buttons) {
        wchar_t text[64] = {};
        GetDlgItemTextW(hwnd, id, text, 64);
        SIZE size = {};
        GetTextExtentPoint32W(dc, text, (int)wcslen(text), &size);
        items.push_back({ (int)(size.cx + padding.x), 0 });
    }
    SelectObject(dc, previous);
    ReleaseDC(hwnd, dc);

    const auto cells = flow(items, width, gap.x);
    const int rows = cells.back().row + 1, top = client.bottom - margin.y - rows * height - (rows - 1) * gap.y;
    for (size_t i = 0; i < buttons.size(); ++i)
        MoveWindow(GetDlgItem(hwnd, buttons[i]), margin.x + cells[i].x, top + cells[i].row * (height + gap.y), cells[i].width, height, TRUE);
    const int status_top = top - gap.y - padding.y;
    MoveWindow(GetDlgItem(hwnd, IDC_STATUS_TEXT), margin.x, status_top, width, padding.y, TRUE);
    return status_top;
}

static std::string strip_html_tags(const std::string& input) {
    if (input.empty()) return "";

    std::string s;
    s.reserve(input.size());

    size_t i = 0;
    while (i < input.size()) {
        if (input[i] == '<') {
            size_t close = input.find('>', i);
            if (close == std::string::npos) break;

            std::string tag = input.substr(i + 1, close - i - 1);
            for (auto& c : tag) c = (char)tolower((unsigned char)c);

            if (tag == "br" || tag == "br/" || tag == "br /") {
                s += "\r\n";
            } else if (tag == "/p" || tag == "/div" || tag == "p" || tag == "div") {
                s += "\r\n";
            } else if (tag == "li") {
                s += "\r\n• ";
            }
            i = close + 1;
        } else if (input[i] == '&') {
            size_t semi = input.find(';', i);
            if (semi != std::string::npos && semi - i < 10) {
                std::string ent = input.substr(i, semi - i + 1);
                if (ent == "&amp;") s += '&';
                else if (ent == "&lt;") s += '<';
                else if (ent == "&gt;") s += '>';
                else if (ent == "&quot;") s += '"';
                else if (ent == "&#39;" || ent == "&apos;") s += '\'';
                else if (ent == "&nbsp;") s += ' ';
                else s += ' ';
                i = semi + 1;
            } else {
                s += input[i++];
            }
        } else {
            s += input[i++];
        }
    }

    std::string cleaned;
    cleaned.reserve(s.size());
    int consecutive_newlines = 0;
    for (char c : s) {
        if (c == '\r') continue;
        if (c == '\n') {
            consecutive_newlines++;
            if (consecutive_newlines <= 2) {
                cleaned += "\r\n";
            }
        } else {
            consecutive_newlines = 0;
            cleaned += c;
        }
    }

    size_t start = cleaned.find_first_not_of(" \t\r\n");
    if (start != std::string::npos) {
        cleaned = cleaned.substr(start);
    }
    size_t end = cleaned.find_last_not_of(" \t\r\n");
    if (end != std::string::npos) {
        cleaned = cleaned.substr(0, end + 1);
    }
    return cleaned;
}

static std::wstring format_specs(const QobuzTrack& item) {
    std::wstring specs = format_quality_str(item.bit_depth, item.sampling_rate);
    if (specs.empty()) return specs;
    if (item.channels > 0) specs += item.channels == 1 ? L" Mono" : item.channels == 2 ? L" Stereo" : L" Multi-ch";
    if (is_hires(item)) specs += L" (Hi-Res)";
    return specs;
}

struct AlbumDetailsDlgState {
    const nlohmann::json& reply;
    QobuzTrack         item = album_from_json(reply);
    std::vector<QobuzTrack> tracks = tracks_of_album(reply);
    fb2k::CCoreDarkModeHooks dark_mode;
    Gdiplus::Bitmap*   art_bmp = nullptr;
    HWND               hHtmlHost = nullptr;
};

// The part of the window's screen that the taskbar leaves free
static RECT free_screen(HWND hwnd) {
    MONITORINFO screen = { sizeof(screen) };
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &screen);
    return screen.rcWork;
}

static INT_PTR CALLBACK AlbumDetailsDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<AlbumDetailsDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG: {
        state = reinterpret_cast<AlbumDetailsDlgState*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)state);
        name_action_buttons(hwnd);
        state->dark_mode.AddDialogWithControls(hwnd);
        const nlohmann::json& album = state->reply;
        const QobuzTrack& item = state->item;
        auto show = [hwnd](int control, const std::string& text) { SetDlgItemTextW(hwnd, control, to_wide(text).c_str()); };

        const std::string subtitle = jstr(album, "subtitle");
        show(IDC_ALBUM_INFO_TITLE, subtitle.empty() ? item.album : item.album + " (" + subtitle + ")");
        show(IDC_ALBUM_INFO_ARTIST, item.artist);
        show(IDC_ALBUM_INFO_COMPOSER, jstr_nested(album, "composer", "name"));
        show(IDC_ALBUM_INFO_LABEL, item.label);
        show(IDC_ALBUM_INFO_GENRE, item.genre);
        show(IDC_ALBUM_INFO_UPC, item.upc);
        show(IDC_ALBUM_INFO_COPYRIGHT, item.copyright);

        std::string released = jstr(album, "release_date_original"), type = jstr(album, "release_type");
        if (released.empty()) released = jstr(album, "release_date_stream");
        if (type.empty()) type = jstr(album, "product_type");
        if (!type.empty()) released += (released.empty() ? "[" : " [") + type + "]";
        show(IDC_ALBUM_INFO_RELEASE_DATE, released);

        SetDlgItemTextW(hwnd, IDC_ALBUM_INFO_SPECS, format_specs(item).c_str());

        std::wstring volume = to_wide(count_of(item.total_tracks, "track"));
        if (item.total_discs > 1) volume += L" (" + std::to_wstring(item.total_discs) + L" discs)";
        if (item.duration > 0.0) volume += L" - " + format_duration(item.duration);
        SetDlgItemTextW(hwnd, IDC_ALBUM_INFO_TRACKS_DUR, volume.c_str());

        std::string credits;
        if (const auto artists = album.find("artists"); artists != album.end() && artists->is_array())
            for (const auto& artist : *artists) {
                if (!artist.is_object() || jstr(artist, "name").empty()) continue;
                std::string roles;
                if (const auto list = artist.find("roles"); list != artist.end() && list->is_array())
                    for (const auto& role : *list)
                        if (role.is_string()) roles += (roles.empty() ? "" : ", ") + role.get<std::string>();
                credits += jstr(artist, "name") + (roles.empty() ? "" : " (" + roles + ")") + "\r\n";
            }
        show(IDC_ALBUM_INFO_CREDITS, credits);

        HWND list = GetDlgItem(hwnd, IDC_ALBUM_INFO_TRACKS);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        for (const wchar_t* name : { L"#", L"Title", L"Artist", L"Duration" }) {
            LVCOLUMNW column = { LVCF_TEXT };
            column.pszText = (LPWSTR)name;
            ListView_InsertColumn(list, Header_GetItemCount(ListView_GetHeader(list)), &column);
        }
        for (int row = 0; row < (int)state->tracks.size(); ++row) {
            const QobuzTrack& track = state->tracks[row];
            set_lv_item_text(list, row, 0, to_wide(place_on_album(track)));
            set_lv_item_text(list, row, 1, to_wide(track.title));
            set_lv_item_text(list, row, 2, to_wide(track.artist));
            set_lv_item_text(list, row, 3, format_duration(track.duration));
        }

        const std::string description = jstr(album, "description");
        show(IDC_ALBUM_INFO_DESC, strip_html_tags(description));

        if (description.empty()) ShowWindow(GetDlgItem(hwnd, IDC_ALBUM_INFO_DESC), SW_HIDE);

        // Dynamically create HTML host window overlaid over the EDIT control
        if (!description.empty()) {
            HWND hDesc = GetDlgItem(hwnd, IDC_ALBUM_INFO_DESC);
            if (hDesc) {
                RECT rc = {};
                GetWindowRect(hDesc, &rc);
                MapWindowPoints(NULL, hwnd, (LPPOINT)&rc, 2);

                RegisterHtmlHostWindowClass(core_api::get_my_instance());

                HWND hHtml = CreateWindowExW(
                    WS_EX_CLIENTEDGE,
                    L"QobuzHtmlHostWindow",
                    L"",
                    WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                    rc.left, rc.top,
                    rc.right - rc.left, rc.bottom - rc.top,
                    hwnd,
                    (HMENU)(UINT_PTR)IDC_ALBUM_INFO_DESC_HTML,
                    core_api::get_my_instance(),
                    nullptr
                );

                if (hHtml && SendMessageW(hHtml, WM_HTMLVIEW_SETHTML, 0, (LPARAM)description.c_str())) {
                    state->hHtmlHost = hHtml;
                    ShowWindow(hDesc, SW_HIDE);
                } else if (hHtml) {
                    DestroyWindow(hHtml);
                }
            }
        }

        // Cover art download
        if (!item.cover_url.empty()) {
            load_cover(hwnd, item.cover_url);
        } else {
            EnableWindow(GetDlgItem(hwnd, IDC_ACTION_ART), FALSE);
        }

        // At high scaling the window can be larger than the screen, which would put the buttons out of reach
        RECT rc = {};
        GetWindowRect(hwnd, &rc);
        const RECT screen = free_screen(hwnd);
        const LONG width = (std::min)(rc.right - rc.left, screen.right - screen.left), height = (std::min)(rc.bottom - rc.top, screen.bottom - screen.top);
        SetWindowPos(hwnd, nullptr, (std::max)(screen.left, (std::min)(rc.left, screen.right - width)),
                     (std::max)(screen.top, (std::min)(rc.top, screen.bottom - height)), width, height, SWP_NOZORDER | SWP_NOACTIVATE);

        // Trigger initial layout
        GetClientRect(hwnd, &rc);
        SendMessageW(hwnd, WM_SIZE, 0, MAKELPARAM(rc.right, rc.bottom));

        return TRUE;
    }

    case WM_ART_LOADED: {
        auto* data = reinterpret_cast<std::string*>(lParam);
        if (state && data) {
            show_loaded(state->art_bmp, data);
            HWND hArt = GetDlgItem(hwnd, IDC_ALBUM_INFO_ART);
            if (hArt) InvalidateRect(hArt, NULL, TRUE);
        }
        return 0;
    }

    case WM_DRAWITEM: {
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (dis->CtlID == IDC_ALBUM_INFO_ART) {
            fill_like_dialog(hwnd, *dis);
            if (state && state->art_bmp) {
                draw_bitmap_fitted(dis->hDC, state->art_bmp, dis->rcItem);
            }
            return TRUE;
        }
        break;
    }

    case WM_DPICHANGED: {
        auto* prc = reinterpret_cast<RECT*>(lParam);
        if (prc) {
            SetWindowPos(hwnd, NULL,
                         prc->left, prc->top,
                         prc->right - prc->left, prc->bottom - prc->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }

    case WM_GETMINMAXINFO: {
        // Room for the details, some tracks and some of the review, but never more than the screen, or the buttons would be out of reach
        RECT window, client;
        GetWindowRect(hwnd, &window);
        GetClientRect(hwnd, &client);
        const RECT screen = free_screen(hwnd);
        const POINT least = dlu_to_px(hwnd, 480, 340);
        reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {
            (std::min)(least.x + (window.right - window.left) - client.right, screen.right - screen.left),
            (std::min)(least.y + (window.bottom - window.top) - client.bottom, screen.bottom - screen.top) };
        return 0;
    }

    case WM_SIZE: {
        int cx = LOWORD(lParam);
        int cy = HIWORD(lParam);
        if (!state || cx <= 0 || cy <= 0) return 0;

        // DLU conversion measurements using the dialog's current DPI font context
        POINT ptMargin   = dlu_to_px(hwnd, 10, 10);
        POINT ptRow      = dlu_to_px(hwnd, 55, 16);   // lblW: 55 DLU, rowPitch: 16 DLU
        POINT ptEditH    = dlu_to_px(hwnd, 0, 14);    // editH: 14 DLU
        POINT ptLblH     = dlu_to_px(hwnd, 0, 10);    // lblH: 10 DLU
        POINT ptBtnH     = dlu_to_px(hwnd, 0, 16);    // buttonH: 16 DLU
        POINT ptGap      = dlu_to_px(hwnd, 6, 6);
        POINT ptLeftW    = dlu_to_px(hwnd, 150, 0);   // base left pane width
        POINT ptBtnArt   = dlu_to_px(hwnd, 85, 0);    // Show Album Art button width
        POINT ptMinDesc  = dlu_to_px(hwnd, 0, 40);    // review area height the track list leaves free
        POINT ptMinCred  = dlu_to_px(hwnd, 0, 45);    // minimum credits area height

        int mX = ptMargin.x;
        int mY = ptMargin.y;
        int rowPitch = ptRow.y;
        int editH = ptEditH.y;
        int lblH = ptLblH.y;
        int lblW = ptRow.x;
        int btnH = ptBtnH.y;

        const int btnY = place_action_row(hwnd, { IDC_ACTION_PLAYLIST, IDC_ACTION_PLAY, IDC_ACTION_LIBRARY, IDC_ACTION_HEART, IDC_ACTION_WEB, IDCANCEL });

        // ---- Left Pane (Album Art & Credits) ----
        int leftW = (std::max)(int(ptLeftW.x), int(cx * 32 / 100));

        // Album art: square at top-left, top-aligned (Y = mY)
        // Ensure credits area below has at least ptMinCred.y
        int maxArtH = btnY - ptGap.y - int(ptMinCred.y) - lblH - ptGap.y - btnH - ptGap.y - mY;
        int artSize = leftW;
        if (artSize > maxArtH) artSize = (std::max)(int(dlu_to_px(hwnd, 60, 0).x), maxArtH);

        HWND hArt = GetDlgItem(hwnd, IDC_ALBUM_INFO_ART);
        if (hArt) MoveWindow(hArt, mX, mY, artSize, artSize, TRUE);

        // "Show Album Art" button below the cover art
        int artBtnY = mY + artSize + ptGap.y;
        int artBtnW = (std::min)(int(ptBtnArt.x), leftW);
        int artBtnX = mX + (leftW - artBtnW) / 2;
        HWND hArtBtn = GetDlgItem(hwnd, IDC_ACTION_ART);
        if (hArtBtn) MoveWindow(hArtBtn, artBtnX, artBtnY, artBtnW, btnH, TRUE);

        // Credits & Performers label & edit
        int credLblY = artBtnY + btnH + ptGap.y;
        HWND hCredLbl = GetDlgItem(hwnd, IDC_ALBUM_INFO_LBL_CREDITS);
        if (hCredLbl) MoveWindow(hCredLbl, mX, credLblY, leftW, lblH, TRUE);

        int credEditY = credLblY + lblH + (ptGap.y / 2);
        int credEditH = (btnY - ptGap.y) - credEditY;
        if (credEditH < int(ptMinCred.y)) credEditH = int(ptMinCred.y);
        HWND hCred = GetDlgItem(hwnd, IDC_ALBUM_INFO_CREDITS);
        if (hCred) MoveWindow(hCred, mX, credEditY, leftW, credEditH, TRUE);

        // ---- Right Pane (Properties & Description) ----
        int rightX = mX + leftW + (ptGap.x * 2);
        int rightW = cx - rightX - mX;
        if (rightW < int(dlu_to_px(hwnd, 150, 0).x)) rightW = int(dlu_to_px(hwnd, 150, 0).x);

        int editX = rightX + lblW + ptGap.x;
        int editW = rightW - lblW - ptGap.x;
        if (editW < int(dlu_to_px(hwnd, 50, 0).x)) editW = int(dlu_to_px(hwnd, 50, 0).x);

        struct PropRow {
            int lblId;
            int editId;
        };
        const PropRow rows[] = {
            { IDC_ALBUM_INFO_LBL_TITLE,        IDC_ALBUM_INFO_TITLE },
            { IDC_ALBUM_INFO_LBL_ARTIST,       IDC_ALBUM_INFO_ARTIST },
            { IDC_ALBUM_INFO_LBL_COMPOSER,     IDC_ALBUM_INFO_COMPOSER },
            { IDC_ALBUM_INFO_LBL_LABEL,        IDC_ALBUM_INFO_LABEL },
            { IDC_ALBUM_INFO_LBL_GENRE,        IDC_ALBUM_INFO_GENRE },
            { IDC_ALBUM_INFO_LBL_RELEASE_DATE, IDC_ALBUM_INFO_RELEASE_DATE },
            { IDC_ALBUM_INFO_LBL_UPC,          IDC_ALBUM_INFO_UPC },
            { IDC_ALBUM_INFO_LBL_SPECS,        IDC_ALBUM_INFO_SPECS },
            { IDC_ALBUM_INFO_LBL_TRACKS_DUR,   IDC_ALBUM_INFO_TRACKS_DUR },
            { IDC_ALBUM_INFO_LBL_COPYRIGHT,    IDC_ALBUM_INFO_COPYRIGHT }
        };

        int curY = mY;
        int lblOffset = (editH - lblH) / 2;

        for (const auto& r : rows) {
            HWND hLbl = GetDlgItem(hwnd, r.lblId);
            if (hLbl) MoveWindow(hLbl, rightX, curY + lblOffset, lblW, lblH, TRUE);

            HWND hEd = GetDlgItem(hwnd, r.editId);
            if (hEd) MoveWindow(hEd, editX, curY, editW, editH, TRUE);

            curY += rowPitch;
        }

        // Tracks: as high as they need. A review below them gets a third of the space or more, unless that leaves too few tracks in view.
        HWND list = GetDlgItem(hwnd, IDC_ALBUM_INFO_TRACKS);
        RECT header = {}, row = {};
        GetWindowRect(ListView_GetHeader(list), &header);
        ListView_GetItemRect(list, 0, &row, LVIR_BOUNDS);
        // Three lines: the border above and below, and the one foobar2000 draws under the headings
        const int needed = (header.bottom - header.top) + (row.bottom - row.top) * ListView_GetItemCount(list) + 3 * GetSystemMetrics(SM_CYBORDER);
        const int space = btnY - ptGap.y - curY, review = ptGap.y + lblH + ptGap.y / 2 + ptMinDesc.y;
        const bool has_review = !jstr(state->reply, "description").empty();
        const int most = !has_review ? space : (std::min)(space * 2 / 3, space - review);
        const int listH = (std::max)({ 0, (std::min)((int)dlu_to_px(hwnd, 0, 45).y, space), (std::min)(needed, most) });
        MoveWindow(list, rightX, curY, rightW, listH, TRUE);
        const auto widths = fit_columns({ 8, 42, 32, 14 }, rightW - GetSystemMetrics(SM_CXVSCROLL) - 4);
        for (int i = 0; i < (int)widths.size(); ++i) ListView_SetColumnWidth(list, i, widths[i]);
        curY += listH + ptGap.y;

        // Description / Review label & text
        HWND hDescLbl = GetDlgItem(hwnd, IDC_ALBUM_INFO_LBL_DESC);
        if (hDescLbl) MoveWindow(hDescLbl, rightX, curY, rightW, lblH, TRUE);

        int descY = curY + lblH + (ptGap.y / 2);
        int descH = (std::max)(0, int(btnY - ptGap.y - descY));
        ShowWindow(hDescLbl, has_review && descH > 0 ? SW_SHOWNA : SW_HIDE);

        HWND hDesc = GetDlgItem(hwnd, IDC_ALBUM_INFO_DESC);
        if (hDesc) MoveWindow(hDesc, rightX, descY, rightW, descH, TRUE);

        if (state->hHtmlHost) {
            MoveWindow(state->hHtmlHost, rightX, descY, rightW, descH, TRUE);
        }

        // Invalidating only this window would leave the headings inside the track list blank.
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        return 0;
    }

    case WM_COMMAND: {
        int ctrl = LOWORD(wParam);

        HWND list = GetDlgItem(hwnd, IDC_ALBUM_INFO_TRACKS);
        if (ctrl == IDOK && state && GetFocus() == list) return on_action_button(hwnd, IDC_ACTION_PLAY, selected_row(list, state->tracks));
        if (ctrl == IDCANCEL || ctrl == IDOK) {
            EndDialog(hwnd, 0);
            return TRUE;
        }

        if (state && on_action_button(hwnd, ctrl, state->item)) return TRUE;
        break;
    }

    case WM_CONTEXTMENU: {
        HWND list = GetDlgItem(hwnd, IDC_ALBUM_INFO_TRACKS);
        if ((HWND)wParam != list) break;
        if (const auto track = selected_row(list, state->tracks)) show_action_menu(hwnd, *track, menu_position(list, lParam));
        return TRUE;
    }

    case WM_NOTIFY: {
        const auto* sender = reinterpret_cast<const NMHDR*>(lParam);
        if (sender->idFrom != IDC_ALBUM_INFO_TRACKS || sender->code != NM_DBLCLK) break;
        if (const auto track = selected_row(sender->hwndFrom, state->tracks)) on_action_button(hwnd, IDC_ACTION_PLAY, track);
        return TRUE;
    }

    case WM_DESTROY: {
        if (state) {
            delete state->art_bmp;
            state->art_bmp = nullptr;
            if (state->hHtmlHost) {
                DestroyWindow(state->hHtmlHost);
                state->hHtmlHost = nullptr;
            }
        }
        return 0;
    }
    }
    return FALSE;
}

// ---- Track Details Dialog Proc -------------------------------------------

struct TrackDetailsDlgState {
    const nlohmann::json& reply;
    QobuzTrack item = track_from_json(reply);
    fb2k::CCoreDarkModeHooks dark_mode;
};

static INT_PTR CALLBACK TrackDetailsDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<TrackDetailsDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG: {
        state = reinterpret_cast<TrackDetailsDlgState*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)state);
        name_action_buttons(hwnd);
        state->dark_mode.AddDialogWithControls(hwnd);
        const QobuzTrack& track = state->item;
        auto show = [hwnd](int control, const std::string& text) { SetDlgItemTextW(hwnd, control, to_wide(text).c_str()); };

        show(IDC_TRACK_INFO_TITLE, track.title);
        show(IDC_TRACK_INFO_ARTIST, track.artist);
        show(IDC_TRACK_INFO_COMPOSER, track.composer);
        show(IDC_TRACK_INFO_WORK, jstr(state->reply, "work"));
        show(IDC_TRACK_INFO_ALBUM, track.album_artist.empty() || track.album_artist == track.artist ? track.album : track.album + " (" + track.album_artist + ")");
        show(IDC_TRACK_INFO_LABEL, track.label);
        show(IDC_TRACK_INFO_GENRE, track.genre);
        show(IDC_TRACK_INFO_RELEASE_DATE, track.date);
        show(IDC_TRACK_INFO_UPC, track.upc);
        show(IDC_TRACK_INFO_ISRC, track.isrc);
        show(IDC_TRACK_INFO_COPYRIGHT, track.copyright);
        show(IDC_TRACK_INFO_PERFORMERS, track.performers);
        SetDlgItemTextW(hwnd, IDC_TRACK_INFO_SPECS, format_specs(track).c_str());

        std::wstring trk_disc;
        if (track.track_number > 0) {
            trk_disc += L"Track " + std::to_wstring(track.track_number);
            if (track.total_tracks > 0) trk_disc += L"/" + std::to_wstring(track.total_tracks);
        }
        if (track.disc_number > 0) {
            if (!trk_disc.empty()) trk_disc += L", ";
            trk_disc += L"Disc " + std::to_wstring(track.disc_number);
            if (track.total_discs > 1) trk_disc += L"/" + std::to_wstring(track.total_discs);
        }
        if (track.duration > 0.0) {
            if (!trk_disc.empty()) trk_disc += L" - ";
            trk_disc += format_duration(track.duration);
        }
        SetDlgItemTextW(hwnd, IDC_TRACK_INFO_TRACK_DISC, trk_disc.c_str());

        if (track.has_rg) {
            wchar_t rg_buf[64];
            _snwprintf_s(rg_buf, 64, L"%.2f dB (Peak: %.4f)", track.rg_track_gain, track.rg_track_peak);
            SetDlgItemTextW(hwnd, IDC_TRACK_INFO_REPLAYGAIN, rg_buf);
        }

        if (track.cover_url.empty()) EnableWindow(GetDlgItem(hwnd, IDC_ACTION_ART), FALSE);
        SendMessageW(hwnd, WM_SIZE, 0, 0);
        return TRUE;
    }

    case WM_SIZE: {
        const int bottom = place_action_row(hwnd, { IDC_ACTION_PLAYLIST, IDC_ACTION_PLAY, IDC_ACTION_LIBRARY, IDC_ACTION_HEART, IDC_ACTION_ALBUM,
                                                    IDC_ACTION_ART, IDC_ACTION_WEB, IDCANCEL });
        const POINT top = dlu_to_px(hwnd, 10, 178), gap = dlu_to_px(hwnd, 0, 4);
        RECT client;
        GetClientRect(hwnd, &client);
        MoveWindow(GetDlgItem(hwnd, IDC_TRACK_INFO_PERFORMERS), top.x, top.y, (std::max)(0, (int)(client.right - 2 * top.x)),
                   (std::max)(0, (int)(bottom - gap.y - top.y)), TRUE);
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }

    case WM_COMMAND: {
        int ctrl = LOWORD(wParam);
        if (ctrl == IDCANCEL || ctrl == IDOK) {
            EndDialog(hwnd, 0);
            return TRUE;
        }

        if (state && on_action_button(hwnd, ctrl, state->item)) return TRUE;
        break;
    }
    }
    return FALSE;
}

void show_album_window(HWND parent, const nlohmann::json& album) {
    AlbumDetailsDlgState state{ album };
    run_dialog(IDD_QOBUZ_ALBUM_INFO, parent, AlbumDetailsDlgProc, &state);
}

void show_track_window(HWND parent, const nlohmann::json& track) {
    TrackDetailsDlgState state{ track };
    run_dialog(IDD_QOBUZ_TRACK_INFO, parent, TrackDetailsDlgProc, &state);
}

// ---- Search dialog -------------------------------------------------------

#define WM_COLUMN_MENU     (WM_APP + 8)

static HWND g_popup = nullptr;

// Remembered between sessions. A column mask of -1 means the default columns.
static cfg_int  cfg_track_columns({ 0x2c5e8f13, 0x7a46, 0x4d0b, { 0x91, 0x3e, 0x58, 0xc4, 0x0f, 0xa2, 0x6d, 0x71 } }, -1);
static cfg_int  cfg_album_columns({ 0xe07b41d6, 0x15f9, 0x4c83, { 0xa8, 0x62, 0x3b, 0x9d, 0x74, 0x1e, 0xc5, 0x0a } }, -1);
static cfg_bool cfg_filters_open({ 0x94d3a62f, 0xb80e, 0x4517, { 0x8c, 0xf1, 0x26, 0x7a, 0xe9, 0x53, 0x0b, 0xd8 } }, false);

struct Column {
    const wchar_t* name;
    int  chars;
    bool on_by_default;
    std::wstring (*text)(const QobuzTrack&);
    int (*compare)(const QobuzTrack&, const QobuzTrack&);
};

// Albums and tracks each have their columns, their filter and their results, so opening an album's tracks loses nothing of the albums.
struct ResultView {
    const char* type;  // as Qobuz calls it, and the user
    const std::vector<Column>& columns;
    cfg_int& saved_columns;
    ResultFilter filter = {};
    SearchResults results = {};
    std::vector<QobuzTrack> rows = {};  // the results the filter keeps, in the order shown
};

// The list font of the running interface, and what the view measures with it.
class ViewFont {
public:
    void load(HWND wnd) {
        m_font = ui_config_manager::get()->query_font(ui_font_lists);

        HDC dc = GetDC(wnd);
        HGDIOBJ previous = SelectObject(dc, m_font);
        TEXTMETRICW metrics = {};
        GetTextMetricsW(dc, &metrics);
        m_line = metrics.tmHeight;
        m_dpi = GetDeviceCaps(dc, LOGPIXELSY);
        SelectObject(dc, previous);
        ReleaseDC(wnd, dc);
    }

    HFONT handle() const { return m_font; }
    int  scaled(int pixels) const { return MulDiv(pixels, m_dpi, 96); }
    int  field_height() const { return m_line + scaled(8); }
    int  text_width(const std::wstring& text) const {
        HDC dc = GetDC(nullptr);
        HGDIOBJ previous = SelectObject(dc, m_font);
        SIZE size = {};
        GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &size);
        SelectObject(dc, previous);
        ReleaseDC(nullptr, dc);
        return size.cx;
    }

private:
    HFONT m_font = nullptr;
    int   m_dpi = 96, m_line = 16;
};

struct DialogData : ui_config_callback_impl {
    explicit DialogData(HWND wnd);
    void ui_fonts_changed() override;

    HWND window;
    fb2k::CCoreDarkModeHooks dark_mode;

    bool is_panel = false;
    std::function<bool()> editing_layout = [] { return false; };
    ViewFont font;
    // The search or album load in progress, if any. Once aborted, whatever it still brings is ignored.
    std::shared_ptr<abort_callback_impl> ticket;
    bool filters_open = cfg_filters_open.get();

    ResultView tracks, albums;
    ResultView* view = &albums;  // the one shown

    int sort_column = -1;  // index into the view's columns
    bool sort_ascending = true;

    std::vector<int> shown_columns;
    int columns_width = 0;  // total at which every column is comfortably readable
};

static constexpr UINT_PTR FILTER_TIMER = 1;
static constexpr UINT     FILTER_DELAY_MS = 200;  // redrawing thousands of rows per keystroke would make typing lag

static void cancel_search(DialogData* dd) {
    if (dd->ticket) dd->ticket->abort();
    dd->ticket.reset();
}

static void update_header_sort_icon(HWND lv, int sort_col, bool ascending) {
    HWND header = ListView_GetHeader(lv);
    if (!header) return;

    int count = Header_GetItemCount(header);
    for (int i = 0; i < count; ++i) {
        HDITEMW hdi = {};
        hdi.mask = HDI_FORMAT;
        Header_GetItem(header, i, &hdi);

        hdi.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == sort_col) hdi.fmt |= ascending ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(header, i, &hdi);
    }
}

static std::wstring get_wide_text(HWND wnd) {
    std::wstring text(GetWindowTextLengthW(wnd) + 1, L'\0');
    text.resize(GetWindowTextW(wnd, text.data(), (int)text.size()));
    return text;
}

static int compare_text(const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()); }

template <class T>
static int compare_number(T a, T b) { return a < b ? -1 : a > b ? 1 : 0; }

static std::wstring positive(int n) { return n > 0 ? std::to_wstring(n) : L""; }

template <std::string QobuzTrack::*Field>
static constexpr Column text_column(const wchar_t* name, int chars, bool on) {
    return { name, chars, on, [](const QobuzTrack& i) { return to_wide(i.*Field); },
             [](const QobuzTrack& a, const QobuzTrack& b) { return compare_text(a.*Field, b.*Field); } };
}

template <int QobuzTrack::*Field>
static constexpr Column number_column(const wchar_t* name, int chars, bool on) {
    return { name, chars, on, [](const QobuzTrack& i) { return positive(i.*Field); },
             [](const QobuzTrack& a, const QobuzTrack& b) { return compare_number(a.*Field, b.*Field); } };
}

static constexpr Column duration_column(bool on) {
    return { L"Duration", 8, on, [](const QobuzTrack& i) { return format_duration(i.duration); },
             [](const QobuzTrack& a, const QobuzTrack& b) { return compare_number(a.duration, b.duration); } };
}

static constexpr Column hires_column = {
    L"Hi-Res", 6, true, [](const QobuzTrack& i) { return std::wstring(is_hires(i) ? L"Hi-Res" : L""); },
    [](const QobuzTrack& a, const QobuzTrack& b) { return compare_number((int)is_hires(a), (int)is_hires(b)); } };

static constexpr Column quality_column = {
    L"Quality", 12, true, [](const QobuzTrack& i) { return format_quality_str(i.bit_depth, i.sampling_rate); },
    [](const QobuzTrack& a, const QobuzTrack& b) {
        const int depth = compare_number(a.bit_depth, b.bit_depth);
        return depth ? depth : compare_number(a.sampling_rate, b.sampling_rate);
    } };

static constexpr Column year_column = {
    L"Year", 5, true, [](const QobuzTrack& i) { return positive(year_of(i)); },
    [](const QobuzTrack& a, const QobuzTrack& b) { return compare_number(year_of(a), year_of(b)); } };

// The saved masks store positions in these tables, so new columns go at the end.
static const std::vector<Column> track_columns = {
    text_column<&QobuzTrack::title>(L"Title", 30, true),
    text_column<&QobuzTrack::artist>(L"Artist", 20, true),
    text_column<&QobuzTrack::album>(L"Album", 20, true),
    duration_column(true),
    hires_column,
    quality_column,
    text_column<&QobuzTrack::date>(L"Date", 10, true),
    text_column<&QobuzTrack::genre>(L"Genre", 14, false),
    text_column<&QobuzTrack::label>(L"Label", 18, false),
    text_column<&QobuzTrack::composer>(L"Composer", 18, false),
    number_column<&QobuzTrack::track_number>(L"Track #", 7, false),
    number_column<&QobuzTrack::disc_number>(L"Disc #", 6, false),
    text_column<&QobuzTrack::isrc>(L"ISRC", 14, false),
};

static const std::vector<Column> album_columns = {
    text_column<&QobuzTrack::album>(L"Title", 30, true),
    text_column<&QobuzTrack::artist>(L"Artist", 20, true),
    number_column<&QobuzTrack::total_tracks>(L"Tracks", 6, true),
    year_column,
    hires_column,
    quality_column,
    text_column<&QobuzTrack::genre>(L"Genre", 14, false),
    text_column<&QobuzTrack::label>(L"Label", 18, false),
    text_column<&QobuzTrack::date>(L"Release date", 11, false),
    duration_column(false),
    text_column<&QobuzTrack::upc>(L"UPC", 14, false),
};

DialogData::DialogData(HWND wnd) : window(wnd), tracks{ "tracks", track_columns, cfg_track_columns }, albums{ "albums", album_columns, cfg_album_columns } {}

static void fit_list_columns(HWND hwnd, const DialogData* dd) {
    HWND lv = GetDlgItem(hwnd, IDC_RESULTS_LIST);
    RECT rc;
    GetWindowRect(lv, &rc);
    // Always leave room for the scroll bar, so its arrival does not push the last column out of view.
    const int available = rc.right - rc.left - GetSystemMetrics(SM_CXVSCROLL) - 4;
    // In a narrow panel, scroll sideways instead of squashing the columns until nothing is readable.
    const int total = (std::max)(available, dd->columns_width * 3 / 5);
    std::vector<int> widths(Header_GetItemCount(ListView_GetHeader(lv)));
    for (size_t i = 0; i < widths.size(); ++i) widths[i] = ListView_GetColumnWidth(lv, (int)i);
    widths = fit_columns(widths, total);
    for (size_t i = 0; i < widths.size(); ++i) ListView_SetColumnWidth(lv, (int)i, widths[i]);
}

static void setup_columns(HWND hwnd, DialogData* dd) {
    HWND lv = GetDlgItem(hwnd, IDC_RESULTS_LIST);
    ListView_DeleteAllItems(lv);
    while (ListView_DeleteColumn(lv, 0)) {}
    dd->shown_columns.clear();
    dd->columns_width = 0;
    const auto& columns = dd->view->columns;
    const int mask = (int)dd->view->saved_columns.get();
    for (int i = 0; i < (int)columns.size(); ++i) {
        if (mask == -1 ? !columns[i].on_by_default : !(mask & (1 << i))) continue;
        LVCOLUMNW col = {};
        col.mask    = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        col.fmt     = LVCFMT_LEFT;
        col.cx      = dd->font.text_width(std::wstring(columns[i].chars, L'0')) + dd->font.scaled(16);
        col.pszText = (LPWSTR)columns[i].name;
        ListView_InsertColumn(lv, (int)dd->shown_columns.size(), &col);
        dd->shown_columns.push_back(i);
        dd->columns_width += col.cx;
    }
    fit_list_columns(hwnd, dd);
}

static std::string get_text(HWND hwnd, int ctrl) {
    return pfc::stringcvt::string_utf8_from_wide(get_wide_text(GetDlgItem(hwnd, ctrl)).c_str()).get_ptr();
}

static SearchTerms read_terms(HWND hwnd) {
    return { get_text(hwnd, IDC_SEARCH_EDIT), get_text(hwnd, IDC_SEARCH_ARTIST),
             get_text(hwnd, IDC_SEARCH_TITLE), get_text(hwnd, IDC_SEARCH_LABEL) };
}

static ResultFilter read_filter(HWND hwnd) {
    ResultFilter f;
    f.text      = get_text(hwnd, IDC_FILTER_TEXT);
    f.genre     = get_text(hwnd, IDC_FILTER_GENRE);
    f.label     = get_text(hwnd, IDC_FILTER_LABEL);
    f.year_from = (int)GetDlgItemInt(hwnd, IDC_FILTER_YEAR_FROM, nullptr, FALSE);
    f.year_to   = (int)GetDlgItemInt(hwnd, IDC_FILTER_YEAR_TO, nullptr, FALSE);
    f.quality   = (QualityFilter)(std::max)(0, (int)SendDlgItemMessageW(hwnd, IDC_FILTER_QUALITY, CB_GETCURSEL, 0, 0));
    return f;
}

static void fill_choices(HWND hwnd, int ctrl, const std::vector<QobuzTrack>& items, std::string QobuzTrack::*field, const std::string& chosen) {
    std::set<std::string> values;
    for (const auto& item : items)
        if (!(item.*field).empty()) values.insert(item.*field);
    SendDlgItemMessageW(hwnd, ctrl, CB_RESETCONTENT, 0, 0);
    for (const auto& value : values)
        SendDlgItemMessageW(hwnd, ctrl, CB_ADDSTRING, 0, (LPARAM)to_wide(value).c_str());
    // Refilling a combo box clears its text.
    SetDlgItemTextW(hwnd, ctrl, to_wide(chosen).c_str());
}

// Offers the genres and labels found in the results.
static void show_choices(HWND hwnd, DialogData* dd) {
    const ResultView& view = *dd->view;
    fill_choices(hwnd, IDC_FILTER_GENRE, view.results.items, &QobuzTrack::genre, view.filter.genre);
    fill_choices(hwnd, IDC_FILTER_LABEL, view.results.items, &QobuzTrack::label, view.filter.label);
}

// Puts the filter of the view into the controls.
static void show_filter(HWND hwnd, DialogData* dd) {
    show_choices(hwnd, dd);
    const ResultFilter f = dd->view->filter;
    auto set_year = [&](int ctrl, int year) {
        SetDlgItemTextW(hwnd, ctrl, year > 0 ? std::to_wstring(year).c_str() : L"");
    };
    SetDlgItemTextW(hwnd, IDC_FILTER_TEXT, to_wide(f.text).c_str());
    set_year(IDC_FILTER_YEAR_FROM, f.year_from);
    set_year(IDC_FILTER_YEAR_TO, f.year_to);
    SendDlgItemMessageW(hwnd, IDC_FILTER_QUALITY, CB_SETCURSEL, (WPARAM)f.quality, 0);
    // Setting the text above counts as a change, but the caller already refreshes the list.
    KillTimer(hwnd, FILTER_TIMER);
}

static void show_result_count(HWND hwnd, const DialogData* dd) {
    if (dd->ticket) return;  // the status still says what is being loaded
    const SearchResults& results = dd->view->results;
    std::string status = "Showing " + std::to_string(dd->view->rows.size()) + " of " + std::to_string(results.items.size()) + " " + dd->view->type + ".";
    if (results.total > results.fetched)
        status += " Raise the limit in Preferences to load all " + std::to_string(results.total) + ".";
    else if (results.total >= max_search_results)
        status += " Qobuz stops at " + std::to_string(max_search_results) + " - search for something narrower.";
    uSetDlgItemText(hwnd, IDC_STATUS_TEXT, status.c_str());
}

static void show_toggle_text(HWND hwnd, DialogData* dd) {
    std::wstring text = dd->filters_open ? L"\u25B2 Narrow results" : L"\u25BC Narrow results";
    if (dd->view->filter != ResultFilter{}) text += L" (on)";
    SetDlgItemTextW(hwnd, IDC_FILTER_TOGGLE, text.c_str());
}

static void apply_filter_and_refresh(HWND hwnd, DialogData* dd) {
    const auto& columns = dd->view->columns;
    auto& rows = dd->view->rows;
    rows = filter_results(dd->view->results.items, dd->view->filter);
    if (dd->sort_column >= 0) {
        const auto compare = columns[dd->sort_column].compare;
        const bool ascending = dd->sort_ascending;
        std::stable_sort(rows.begin(), rows.end(), [&](const QobuzTrack& a, const QobuzTrack& b) {
            return ascending ? compare(a, b) < 0 : compare(a, b) > 0;
        });
    }

    HWND lv = GetDlgItem(hwnd, IDC_RESULTS_LIST);
    SetWindowRedraw(lv, FALSE);
    ListView_DeleteAllItems(lv);
    for (int row = 0; row < (int)rows.size(); ++row)
        for (int col = 0; col < (int)dd->shown_columns.size(); ++col)
            set_lv_item_text(lv, row, col, columns[dd->shown_columns[col]].text(rows[row]));
    SetWindowRedraw(lv, TRUE);
    InvalidateRect(lv, nullptr, TRUE);

    const auto shown = std::find(dd->shown_columns.begin(), dd->shown_columns.end(), dd->sort_column);
    update_header_sort_icon(lv, shown == dd->shown_columns.end() ? -1 : (int)(shown - dd->shown_columns.begin()),
                            dd->sort_ascending);
    show_result_count(hwnd, dd);
    show_toggle_text(hwnd, dd);
}

// Loads results for a view on a worker thread and shows them, unless something else was started or the window closed meanwhile.
static void start_loading(HWND hwnd, DialogData* dd, ResultView& view, const wchar_t* busy, std::function<SearchResults(abort_callback&)> load) {
    cancel_search(dd);
    auto ticket = std::make_shared<abort_callback_impl>();
    dd->ticket = ticket;
    SetDlgItemTextW(hwnd, IDC_STATUS_TEXT, busy);
    std::thread([=, &view] {
        auto results = std::make_shared<SearchResults>();
        std::string problem;
        try {
            *results = load(*ticket);
        } catch (std::exception const& e) {
            problem = e.what();
        }
        if (ticket->is_aborting()) return;
        fb2k::inMainThread([=, &view] {
            if (ticket->is_aborting()) return;  // also true once `dd` is gone
            dd->ticket.reset();
            if (!problem.empty()) {
                uSetDlgItemText(hwnd, IDC_STATUS_TEXT, problem.c_str());
                return;
            }
            view.results = std::move(*results);
            dd->view->filter = read_filter(hwnd);
            show_choices(hwnd, dd);
            apply_filter_and_refresh(hwnd, dd);
        });
    }).detach();
}

// Controls that stay together when a row wraps.
struct FieldPart {
    int id, width, stretch;
};
using Field = std::vector<FieldPart>;

static int field_width(const Field& field, int gap) {
    int width = gap * ((int)field.size() - 1);
    for (const auto& part : field) width += part.width;
    return width;
}

static bool is_combo(int id) { return id == IDC_FILTER_GENRE || id == IDC_FILTER_LABEL || id == IDC_FILTER_QUALITY; }

// Places fields in the given area, wrapping as needed, and returns the height they took.
static int place_fields(HWND hwnd, const ViewFont& font, const std::vector<Field>& fields, int left, int top, int width) {
    const int gap = font.scaled(12), inner = font.scaled(5), row_gap = font.scaled(6), height = font.field_height();
    std::vector<FlowItem> items;
    for (const auto& field : fields) {
        int stretch = 0;
        for (const auto& part : field) stretch += part.stretch;
        items.push_back({ field_width(field, inner), stretch });
    }
    const auto cells = flow(items, width, gap);
    for (size_t i = 0; i < fields.size(); ++i) {
        std::vector<FlowItem> parts;
        for (const auto& part : fields[i]) parts.push_back({ part.width, part.stretch });
        // Shrink the last part when even a row of its own is too narrow.
        const int excess = items[i].width - cells[i].width;
        if (excess > 0) parts.back().width = (std::max)(font.scaled(20), parts.back().width - excess);
        const auto placed = flow(parts, (std::max)(cells[i].width, 1), inner);
        for (size_t p = 0; p < parts.size(); ++p) {
            const int id = fields[i][p].id;
            const int x = left + cells[i].x + placed[p].x, y = top + cells[i].row * (height + row_gap);
            HWND control = GetDlgItem(hwnd, id);
            // A combo box's height covers its open list.
            SetWindowPos(control, nullptr, x, y, placed[p].width, is_combo(id) ? height + font.scaled(260) : height,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    return cells.empty() ? 0 : (cells.back().row + 1) * (height + row_gap) - row_gap;
}

// Lays the whole view out for the current size.
static void layout_view(HWND hwnd, DialogData* dd) {
    const ViewFont& font = dd->font;
    RECT client;
    GetClientRect(hwnd, &client);
    const int pad = font.scaled(8), height = font.field_height();
    const int inside = (std::max)(1, (int)client.right - 4 * pad), outside = (std::max)(1, (int)client.right - 2 * pad);
    auto label = [&](int id) { return FieldPart{ id, font.text_width(get_wide_text(GetDlgItem(hwnd, id))) + 1, 0 }; };
    auto button = [&](int id) {
        return FieldPart{ id, font.text_width(get_wide_text(GetDlgItem(hwnd, id))) + font.scaled(24), 0 };
    };
    auto box = [&](int id, int width, int stretch) { return FieldPart{ id, font.scaled(width), stretch }; };

    int y = pad;
    auto group = [&](int content_top, const std::vector<Field>& fields) {
        const int used = place_fields(hwnd, font, fields, 2 * pad, content_top, inside);
        y = content_top + used + 2 * pad;
    };

    SetWindowPos(GetDlgItem(hwnd, IDC_SEARCH_HEADING), nullptr, 2 * pad, y + pad / 2, inside, height, SWP_NOZORDER | SWP_NOACTIVATE);
    group(y + pad / 2 + height, {
        { label(IDC_SEARCH_LBL_KEYS), box(IDC_SEARCH_EDIT, 180, 3) },
        { label(IDC_SEARCH_LBL_ARTIST), box(IDC_SEARCH_ARTIST, 110, 1) },
        { label(IDC_SEARCH_LBL_TITLE), box(IDC_SEARCH_TITLE, 110, 1) },
        { label(IDC_SEARCH_LBL_LABEL), box(IDC_SEARCH_LABEL, 110, 1) },
        { button(IDC_TYPE_ALBUMS), button(IDC_TYPE_TRACKS) },
        { button(IDC_SEARCH_BTN) },
    });

    // Wide enough for its longest text, so it does not jump about as filters go on and off.
    const FieldPart toggle = { IDC_FILTER_TOGGLE, font.text_width(L"\u25BC Narrow results (on)") + font.scaled(24), 0 };
    y += place_fields(hwnd, font, { { toggle }, { box(IDC_STATUS_TEXT, 160, 1) } }, pad, y, outside) + pad;

    for (int id = IDC_FILTER_FIRST; id <= IDC_FILTER_LAST; ++id)
        if (HWND control = GetDlgItem(hwnd, id)) ShowWindow(control, dd->filters_open ? SW_SHOW : SW_HIDE);
    if (dd->filters_open)
        group(y + pad, {
            { label(IDC_FILTER_LBL_TEXT), box(IDC_FILTER_TEXT, 100, 1) },
            { label(IDC_FILTER_LBL_GENRE), box(IDC_FILTER_GENRE, 110, 1) },
            { label(IDC_FILTER_LBL_LABEL), box(IDC_FILTER_LABEL, 110, 1) },
            { label(IDC_FILTER_LBL_YEAR), box(IDC_FILTER_YEAR_FROM, 46, 0), label(IDC_FILTER_LBL_TO), box(IDC_FILTER_YEAR_TO, 46, 0) },
            { label(IDC_FILTER_LBL_QUAL), box(IDC_FILTER_QUALITY, 125, 0) },
            { button(IDC_FILTER_CLEAR) },
        });

    std::vector<Field> actions = { { button(IDC_ACTION_PLAYLIST) }, { button(IDC_ACTION_PLAY) }, { button(IDC_ACTION_LIBRARY) },
                                   { button(IDC_ACTION_HEART) }, { button(IDC_ACTION_ALBUM) }, { button(IDC_ACTION_MORE) } };
    if (!dd->is_panel) actions.push_back({ button(IDC_CLOSE_BTN) });
    // The first pass only finds the height, so the buttons can then sit on the bottom edge.
    const int actions_height = place_fields(hwnd, font, actions, pad, 0, outside);
    const int actions_top = (std::max)(y + pad, (int)client.bottom - pad - actions_height);
    place_fields(hwnd, font, actions, pad, actions_top, outside);
    SetWindowPos(GetDlgItem(hwnd, IDC_RESULTS_LIST), nullptr, pad, y, outside, (std::max)(0, actions_top - pad - y),
                 SWP_NOZORDER | SWP_NOACTIVATE);

    fit_list_columns(hwnd, dd);
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void restyle_view(HWND hwnd, DialogData* dd) {
    const std::wstring status = get_wide_text(GetDlgItem(hwnd, IDC_STATUS_TEXT));
    dd->font.load(hwnd);
    EnumChildWindows(hwnd, [](HWND child, LPARAM font) -> BOOL {
        SendMessageW(child, WM_SETFONT, (WPARAM)font, FALSE);
        return TRUE;
    }, (LPARAM)dd->font.handle());
    for (int id : { IDC_FILTER_GENRE, IDC_FILTER_LABEL, IDC_FILTER_QUALITY })
        SendDlgItemMessageW(hwnd, id, CB_SETITEMHEIGHT, (WPARAM)-1, dd->font.field_height() - 6);
    setup_columns(hwnd, dd);
    layout_view(hwnd, dd);
    apply_filter_and_refresh(hwnd, dd);
    SetDlgItemTextW(hwnd, IDC_STATUS_TEXT, status.c_str());  // the results are still the same
}

// The old font goes away right after this, so it cannot wait.
void DialogData::ui_fonts_changed() {
    if (IsWindow(window)) restyle_view(window, this);
}

static void show_type(HWND hwnd, const DialogData* dd) {
    CheckRadioButton(hwnd, IDC_TYPE_TRACKS, IDC_TYPE_ALBUMS, dd->view == &dd->albums ? IDC_TYPE_ALBUMS : IDC_TYPE_TRACKS);
}

static void switch_to(HWND hwnd, DialogData* dd, ResultView& view) {
    dd->view = &view;
    dd->sort_column = -1;
    dd->sort_ascending = true;
    show_type(hwnd, dd);
    show_filter(hwnd, dd);
    setup_columns(hwnd, dd);
    apply_filter_and_refresh(hwnd, dd);
}

static void show_column_menu(HWND hwnd, DialogData* dd) {
    const auto& columns = dd->view->columns;
    HMENU menu = CreatePopupMenu();
    int mask = 0;
    for (int i : dd->shown_columns) mask |= 1 << i;
    for (int i = 0; i < (int)columns.size(); ++i) {
        const bool shown = mask & (1 << i);
        const bool last_one = shown && dd->shown_columns.size() == 1;
        AppendMenuW(menu, MF_STRING | (shown ? MF_CHECKED : 0) | (last_one ? MF_GRAYED : 0), i + 1, columns[i].name);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, columns.size() + 1, L"Reset to default");
    POINT pt;
    GetCursorPos(&pt);
    const int picked = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    if (picked == 0) return;
    dd->view->saved_columns = picked > (int)columns.size() ? -1 : mask ^ (1 << (picked - 1));
    setup_columns(hwnd, dd);
    apply_filter_and_refresh(hwnd, dd);
}

// The list keeps its header's right-clicks to itself, so catch them on the header.
static LRESULT CALLBACK HeaderProc(HWND header, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR dialog) {
    if (msg == WM_RBUTTONDOWN) return 0;
    if (msg == WM_RBUTTONUP) {
        PostMessageW((HWND)dialog, WM_COLUMN_MENU, 0, 0);
        return 0;
    }
    return DefSubclassProc(header, msg, wp, lp);
}

// A window around the panel would otherwise take Enter for its own default button.
static LRESULT CALLBACK EnterProc(HWND wnd, UINT message, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (wp == VK_RETURN) {
        if (message == WM_GETDLGCODE) return DefSubclassProc(wnd, message, wp, lp) | DLGC_WANTMESSAGE;
        if (message == WM_KEYDOWN) return SendMessageW(GetParent(wnd), WM_COMMAND, IDOK, 0);
        if (message == WM_CHAR) return 0;
    }
    return DefSubclassProc(wnd, message, wp, lp);
}

// ---- Dialog Proc ---------------------------------------------------------

static INT_PTR CALLBACK SearchDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    DialogData* dd = reinterpret_cast<DialogData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG: {
        name_action_buttons(hwnd);

        dd = new DialogData(hwnd);
        if (const auto* editing_layout = reinterpret_cast<const std::function<bool()>*>(lParam)) {
            dd->is_panel = true;
            dd->editing_layout = *editing_layout;
        }
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)dd);

        INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES };
        InitCommonControlsEx(&icc);

        // Same order as QualityFilter
        for (const wchar_t* name : { L"Any", L"CD (16-bit)", L"24-bit", L"24-bit, 96 kHz+", L"24-bit, 192 kHz" })
            SendDlgItemMessageW(hwnd, IDC_FILTER_QUALITY, CB_ADDSTRING, 0, (LPARAM)name);
        show_filter(hwnd, dd);

        // This puts foobar2000's own list in place of the one in the dialog, so nothing may be set on the list before it.
        dd->dark_mode.AddDialogWithControls(hwnd);
        HWND lv = GetDlgItem(hwnd, IDC_RESULTS_LIST);
        ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        SetWindowSubclass(ListView_GetHeader(lv), HeaderProc, 0, (DWORD_PTR)hwnd);
        if (dd->is_panel) ShowWindow(GetDlgItem(hwnd, IDC_CLOSE_BTN), SW_HIDE);
        show_type(hwnd, dd);
        for (int id : { IDC_SEARCH_EDIT, IDC_SEARCH_ARTIST, IDC_SEARCH_TITLE, IDC_SEARCH_LABEL })
            SetWindowSubclass(GetDlgItem(hwnd, id), EnterProc, 2, 0);
        restyle_view(hwnd, dd);

        // Register with fb2k's modeless dialog manager so keyboard input works
        modeless_dialog_manager::g_add(hwnd);
        return TRUE;
    }

    case WM_DESTROY:
        modeless_dialog_manager::g_remove(hwnd);
        if (dd) cancel_search(dd);
        if (hwnd == g_popup) g_popup = nullptr;
        return 0;

    case WM_NCDESTROY:
        // Not right now, as foobar2000's dark mode is still handling this message.
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        fb2k::inMainThread([dd] { delete dd; });
        return 0;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_SIZE:
        if (dd && wParam != SIZE_MINIMIZED) layout_view(hwnd, dd);
        return 0;

    case WM_GETMINMAXINFO:
        if (dd && !dd->is_panel) {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize = { dd->font.scaled(560), dd->font.scaled(420) };
        }
        return 0;

    case WM_CONTEXTMENU:
        if (dd && dd->editing_layout()) return FALSE;
        if (dd && (HWND)wParam == GetDlgItem(hwnd, IDC_RESULTS_LIST))
            if (const auto item = selected_row(GetDlgItem(hwnd, IDC_RESULTS_LIST), dd->view->rows)) show_action_menu(hwnd, *item, menu_position((HWND)wParam, lParam));
        // Otherwise a right-click beside the results opens the menu of whatever is around the panel.
        return TRUE;

    case WM_COLUMN_MENU:
        if (dd) show_column_menu(hwnd, dd);
        return 0;

    case WM_TIMER:
        if (wParam == FILTER_TIMER && dd) {
            KillTimer(hwnd, FILTER_TIMER);
            dd->view->filter = read_filter(hwnd);
            apply_filter_and_refresh(hwnd, dd);
        }
        return 0;

    case WM_COMMAND: {
        int ctrl = LOWORD(wParam);
        int notification = HIWORD(wParam);

        if (ctrl == IDC_CLOSE_BTN) {
            DestroyWindow(hwnd);
            return TRUE;
        }

        if (ctrl == IDC_FILTER_TOGGLE) {
            if (dd) {
                dd->filters_open = !dd->filters_open;
                cfg_filters_open = dd->filters_open;
                show_toggle_text(hwnd, dd);
                layout_view(hwnd, dd);
            }
            return TRUE;
        }

        if (ctrl == IDC_FILTER_CLEAR) {
            if (dd) {
                dd->view->filter = {};
                show_filter(hwnd, dd);
                apply_filter_and_refresh(hwnd, dd);
            }
            return TRUE;
        }

        if (ctrl >= IDC_FILTER_TEXT && ctrl <= IDC_FILTER_QUALITY) {
            if (is_combo(ctrl) ? (notification == CBN_EDITCHANGE || notification == CBN_SELCHANGE)
                         : notification == EN_CHANGE)
                SetTimer(hwnd, FILTER_TIMER, FILTER_DELAY_MS, nullptr);
            return TRUE;
        }

        if (ctrl == IDC_TYPE_TRACKS || ctrl == IDC_TYPE_ALBUMS) {
            if (!dd) return TRUE;
            ResultView& view = ctrl == IDC_TYPE_TRACKS ? dd->tracks : dd->albums;
            if (&view != dd->view) {
                dd->view->filter = read_filter(hwnd);
                switch_to(hwnd, dd, view);
            }
            return TRUE;
        }

        if (ctrl == IDC_SEARCH_BTN || ctrl == IDOK) {
            if (!dd) return TRUE;
            // Enter in the narrowing panel must not start a new search.
            HWND focus = GetFocus();
            if (ctrl == IDOK && (IsChild(GetDlgItem(hwnd, IDC_FILTER_GENRE), focus) || IsChild(GetDlgItem(hwnd, IDC_FILTER_LABEL), focus) ||
                                 (GetDlgCtrlID(focus) >= IDC_FILTER_FIRST && GetDlgCtrlID(focus) <= IDC_FILTER_LAST)))
                return TRUE;
            const SearchTerms terms = read_terms(hwnd);
            const std::string query = search_query(terms);
            if (query.empty()) return TRUE;

            dd->sort_column = -1;
            dd->sort_ascending = true;
            start_loading(hwnd, dd, *dd->view, L"Searching...", [query, terms, type = dd->view->type, limit = (int)cfg_search_limit().get()](abort_callback& abort) {
                SearchResults results = g_qobuz_api.search(type, query, limit, abort);
                results.items = matching_results(std::move(results.items), terms);
                return results;
            });
            return TRUE;
        }

        if (dd && on_action_button(hwnd, ctrl, selected_row(GetDlgItem(hwnd, IDC_RESULTS_LIST), dd->view->rows))) return TRUE;
        break;
    }

    case WM_NOTIFY: {
        auto* nm = reinterpret_cast<NMHDR*>(lParam);
        if (nm->idFrom == IDC_RESULTS_LIST && nm->code == NM_DBLCLK) {
            const auto item = dd ? selected_row(GetDlgItem(hwnd, IDC_RESULTS_LIST), dd->view->rows) : std::nullopt;
            if (!item) return 0;
            if (!item->id.empty()) {
                on_action_button(hwnd, IDC_ACTION_PLAY, item);
                return 0;
            }
            // Show the tracks of the album.
            dd->view->filter = read_filter(hwnd);
            dd->tracks.filter = {};
            dd->tracks.results = {};
            switch_to(hwnd, dd, dd->tracks);
            start_loading(hwnd, dd, dd->tracks, L"Loading album...", [id = item->album_id](abort_callback& abort) {
                SearchResults album{ g_qobuz_api.get_album_tracks(id, abort) };
                album.total = album.fetched = (int)album.items.size();
                return album;
            });
            return 0;
        }
        else if (nm->idFrom == IDC_RESULTS_LIST && nm->code == LVN_COLUMNCLICK) {
            auto* nmlv = reinterpret_cast<LPNMLISTVIEW>(lParam);
            if (!dd) return 0;

            const int column = dd->shown_columns[nmlv->iSubItem];
            if (dd->sort_column == column) {
                dd->sort_ascending = !dd->sort_ascending;
            } else {
                dd->sort_column = column;
                dd->sort_ascending = true;
            }

            apply_filter_and_refresh(hwnd, dd);
            return 0;
        }
        break;
    }

    } // switch
    return FALSE;
}

// ---- Main-menu command ---------------------------------------------------

// Creates the view from the dialog template, turned into a borderless child when `editing_layout` marks it as a panel.
static HWND create_view(HWND parent, const std::function<bool()>* editing_layout) {
    HINSTANCE instance = core_api::get_my_instance();
    HRSRC resource = FindResourceW(instance, MAKEINTRESOURCEW(IDD_QOBUZ_SEARCH), (LPCWSTR)RT_DIALOG);
    if (!resource) return nullptr;
    const auto* bytes = (const BYTE*)LockResource(LoadResource(instance, resource));
    std::vector<BYTE> dialog(bytes, bytes + SizeofResource(instance, resource));

    constexpr size_t style_offset = 12;  // in DLGTEMPLATEEX, after dlgVer, signature, helpID and exStyle
    DWORD style;
    memcpy(&style, &dialog[style_offset], sizeof(style));
    style |= WS_CLIPCHILDREN;
    if (editing_layout) {
        style &= ~(WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX);
        style |= WS_CHILD | WS_VISIBLE | DS_CONTROL;
    }
    memcpy(&dialog[style_offset], &style, sizeof(style));
    return CreateDialogIndirectParamW(instance, (LPCDLGTEMPLATEW)dialog.data(), parent, SearchDlgProc, (LPARAM)editing_layout);
}

// Creates the search view as a child that fills a panel. While `editing_layout` says so, right-clicks go to the interface.
static HWND create_search_child(HWND parent, std::function<bool()> editing_layout = [] { return false; }) {
    return create_view(parent, &editing_layout);
}

static void open_search_dialog() {
    if (g_popup) {
        SetForegroundWindow(g_popup);
        return;
    }
    g_popup = create_view(core_api::get_main_window(), nullptr);
    if (g_popup)
        ShowWindow(g_popup, SW_SHOW);
    else
        popup_message::g_show("Failed to create Qobuz search dialog.", "Qobuz", popup_message::icon_error);
}

// Main-menu group: under "View" → "Qobuz"
static mainmenu_group_popup_factory g_mainmenu_group(
    guid_mainmenu_group, mainmenu_groups::view,
    mainmenu_commands::sort_priority_dontcare, "Qobuz");

class qobuz_mainmenu_commands : public mainmenu_commands {
public:
    enum { cmd_search = 0, cmd_sync, cmd_reports, cmd_total };

    t_uint32 get_command_count() override { return cmd_total; }

    GUID get_command(t_uint32 idx) override {
        if (idx == cmd_search) return guid_cmd_search;
        if (idx == cmd_sync) return guid_cmd_sync;
        if (idx == cmd_reports) return guid_cmd_reports;
        uBugCheck();
    }

    void get_name(t_uint32 idx, pfc::string_base& out) override {
        if (idx == cmd_search) out = "Search...";
        else if (idx == cmd_sync) out = "Sync hearts to library";
        else if (idx == cmd_reports) out = "Play reports...";
        else uBugCheck();
    }

    bool get_description(t_uint32 idx, pfc::string_base& out) override {
        if (idx == cmd_search) {
            out = "Search Qobuz for tracks and albums and add them to a playlist.";
            return true;
        }
        if (idx == cmd_sync) {
            out = "Updates your Qobuz library to match your hearts.";
            return true;
        }
        if (idx == cmd_reports) {
            out = "Choose what Qobuz is told about the tracks you play.";
            return true;
        }
        return false;
    }

    GUID get_parent() override { return guid_mainmenu_group; }

    void execute(t_uint32 idx, service_ptr_t<service_base>) override {
        if (idx == cmd_search) open_search_dialog();
        else if (idx == cmd_sync) sync_library(core_api::get_main_window(), [](const char* result) { popup_message::g_show(result, "Qobuz library"); });
        else if (idx == cmd_reports) ui_control::get()->show_preferences(guid_reports_page);
        else uBugCheck();
    }
};

static mainmenu_commands_factory_t<qobuz_mainmenu_commands> g_qobuz_mainmenu_factory;

// ---- The search view as a panel. Each interface has its own way to register one ----

namespace {

constexpr const char* panel_name = "Qobuz Search";
constexpr GUID guid_panel = { 0x6b1f0c92, 0xd35e, 0x47a8, { 0xb4, 0x1d, 0x87, 0x2e, 0x5a, 0xf6, 0x09, 0xc3 } };

class ColumnsPanel : public uie::container_uie_window_v3 {
public:
    const GUID& get_extension_guid() const override { return guid_panel; }
    void get_name(pfc::string_base& out) const override { out = panel_name; }
    void get_category(pfc::string_base& out) const override { out = "Panels"; }
    unsigned get_type() const override { return uie::type_panel; }
    uie::container_window_v3_config get_window_config() override { return { L"foo_qobuz_search_panel", false }; }

    LRESULT on_message(HWND wnd, UINT message, WPARAM wp, LPARAM lp) override {
        switch (message) {
        case WM_CREATE:
            m_view = create_search_child(wnd);
            return m_view ? 0 : -1;
        case WM_DESTROY:
            m_view = nullptr;
            return 0;
        case WM_SIZE:
            SetWindowPos(m_view, nullptr, 0, 0, LOWORD(lp), HIWORD(lp), SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        case WM_SETFOCUS:
            SetFocus(m_view);
            return 0;
        case WM_ERASEBKGND:
            return TRUE;
        }
        return DefWindowProcW(wnd, message, wp, lp);
    }

private:
    HWND m_view = nullptr;
};

uie::window_factory<ColumnsPanel> g_columns_panel;

class DefaultPanelInstance : public ui_element_instance {
public:
    DefaultPanelInstance(HWND parent, ui_element_instance_callback::ptr host)
        : m_view(create_search_child(parent, [host] { return host->is_edit_mode_enabled(); })) {}
    ~DefaultPanelInstance() {
        if (IsWindow(m_view)) DestroyWindow(m_view);
    }
    HWND get_wnd() override { return m_view; }
    void set_configuration(ui_element_config::ptr) override {}
    ui_element_config::ptr get_configuration() override { return ui_element_config::g_create_empty(guid_panel); }
    GUID get_guid() override { return guid_panel; }
    GUID get_subclass() override { return ui_element_subclass_utility; }

private:
    HWND m_view;
};

class DefaultPanel : public ui_element {
public:
    GUID get_guid() override { return guid_panel; }
    GUID get_subclass() override { return ui_element_subclass_utility; }
    void get_name(pfc::string_base& out) override { out = panel_name; }
    bool get_description(pfc::string_base& out) override {
        out = "Searches Qobuz for albums and tracks.";
        return true;
    }
    ui_element_instance::ptr instantiate(HWND parent, ui_element_config::ptr, ui_element_instance_callback::ptr host) override {
        return fb2k::service_new<DefaultPanelInstance>(parent, host);
    }
    ui_element_config::ptr get_default_configuration() override { return ui_element_config::g_create_empty(guid_panel); }
    ui_element_children_enumerator_ptr enumerate_children(ui_element_config::ptr) override { return nullptr; }
};

service_factory_single_t<DefaultPanel> g_default_panel;

}  // namespace
