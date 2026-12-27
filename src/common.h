// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 yasudaz <https://github.com/yasudaz>

// What the source files share: small helpers first, then what each of them offers the others.

#pragma once

#include "stdafx.h"
#include "qobuz_api.h"

#include <SDK/coreDarkMode.h>
#include <shellapi.h>
#include <cmath>
#include <memory>
#include <optional>
#include <set>

// Lines for foobar2000's console. Never the token, the account number or a stream's code.
extern cfg_bool cfg_detailed_log;

inline void log_problem(const std::string& text) { console::print(("Qobuz: " + text).c_str()); }
// Only shown with Detailed log ticked.
inline void log_detail(const std::string& text) { if (cfg_detailed_log) log_problem(text); }

inline std::wstring to_wide(const std::string& s) {
    if (s.empty()) return {};
    pfc::stringcvt::string_wide_from_utf8 cvt(s.c_str());
    return std::wstring(cvt.get_ptr());
}

inline std::wstring format_duration(double secs) {
    int s = (int)secs;
    wchar_t buf[32];
    _snwprintf_s(buf, 32, L"%d:%02d", s / 60, s % 60);
    return buf;
}

inline std::wstring format_quality_str(int bit_depth, double sampling_rate) {
    if (bit_depth == 0 || sampling_rate == 0.0) return L"";
    wchar_t buf[32];
    if (sampling_rate == std::floor(sampling_rate))
        _snwprintf_s(buf, 32, L"%dbit/%.0fkHz", bit_depth, sampling_rate);
    else
        _snwprintf_s(buf, 32, L"%dbit/%.1fkHz", bit_depth, sampling_rate);
    return buf;
}

// Where a job says how it went. `busy` comes first. `done` ends it, with an empty text when there is nothing to say.
struct Status {
    std::function<void(const char*)> busy, done;
};

// Runs work(status, abort) with a progress window that appears only if it takes a while. It belongs to the main window,
// because the one that asked may close first.
// `done` runs on the main thread, with an empty text when all went well. `cancelled` is that text when the user stops it.
inline void run_in_background(const char* title, std::function<void(threaded_process_status&, abort_callback&)> work,
                              std::function<void(const std::string& problem)> done, const char* cancelled = "Stopped.") {
    auto problem = std::make_shared<std::string>();
    auto run = [work, problem, cancelled](threaded_process_status& status, abort_callback& abort) {
        try {
            work(status, abort);
        } catch (exception_aborted const&) {
            *problem = cancelled;
        } catch (std::exception const& e) {
            *problem = e.what();
        }
    };
    threaded_process::g_run_modeless(
        threaded_process_callback_lambda::create([](fb2k::hwnd_t) {}, run, [problem, done](fb2k::hwnd_t, bool) { done(*problem); }),
        threaded_process::flag_show_abort | threaded_process::flag_show_progress | threaded_process::flag_show_item |
            threaded_process::flag_show_delayed,
        core_api::get_main_window(), title);
}

// ---- Actions and windows ------------------------------------------------

// `items` are of one selection. Those the action cannot work on are left out.
void run_action(Action action, std::vector<QobuzTrack> items, HWND parent, Status status);

// For a window with action buttons, which have the IDC_ACTION_* ids and an IDC_STATUS_TEXT to report in.
void name_action_buttons(HWND wnd);
// True when `control` was one of them. `item` is what the window is about, or has selected.
bool on_action_button(HWND wnd, int control, const std::optional<QobuzTrack>& item);
// Everything that can be done with the item, opened at a screen position.
void show_action_menu(HWND wnd, const QobuzTrack& item, POINT at);

// Each opens a window and waits for it to close. The first two show what Qobuz answered.
void show_album_window(HWND parent, const nlohmann::json& album);
void show_track_window(HWND parent, const nlohmann::json& track);
void show_art_window(HWND parent, const std::string& title, const std::string& cover_url);

// ---- Files, links, tags and covers of tracks (qobuz_input.cpp) --------------

// Fills in the tags and technical details foobar2000 shows for a track.
void track_to_info(const QobuzTrack& track, file_info& info);

// The same for a track in the library, with QOBUZ_SOURCE saying why it is there.
void saved_track_to_info(const QobuzTrack& track, file_info& info);

bool is_qobuz_track_url(const char* path);
bool is_library_file(const char* path);

// Reads a .qobuz file. Throws exception_io_unsupported_format when it is not one of ours.
QobuzTrack read_library_file(file::ptr opened, const char* path, abort_callback& abort);

// Reads a library file, or asks Qobuz about any other Qobuz track.
QobuzTrack load_track(file::ptr opened, const char* path, abort_callback& abort);

// Kept in memory for a few minutes, as several windows show the same one.
std::string download_cover(const std::string& url);

// ---- The library (qobuz_library.cpp) --------------------------------------

// Saves the albums as .qobuz files in the library folder. `done` gets a one-line result on the main thread.
void add_to_library(std::vector<std::string> album_ids, HWND parent, std::function<void(const char*)> done);

// Whether a sync brings hearts of this kind into the library.
bool syncs_hearts(HeartKind kind);

// Saves what was just hearted, as a sync would. Only adds. `songs` holds the tracks when those were hearted.
void save_hearted(HeartKind kind, std::set<std::string> ids, std::vector<QobuzTrack> songs, std::function<void(const char*)> done);

// Brings the library in line with the hearts chosen in the settings.
void sync_library(HWND parent, std::function<void(const char*)> done);

// Asks Qobuz in the background whether the track's album still plays, and marks its saved tracks accordingly.
// Tells the user when some became unavailable. A failed connection changes nothing.
void check_album_availability(const QobuzTrack& track);

// Carries out an action that needs saved files, on the albums or artists these belong to.
void run_on_saved(Action action, std::vector<std::string> paths);

// Keeps the cover of a saved track in its folder. False if it could not now, as when the library is being changed.
bool save_cover(const char* library_file, const std::string& name, const std::string& bytes);

// ---- Play reports (qobuz_prefs.cpp) --------------------------------------

extern const GUID guid_reports_page;

// Tells the play reports which stream belongs to a file that is about to play. Any thread.
void stream_opened(const char* path, const StreamInfo& stream);

// ---- What the pages under Preferences > Tools > Qobuz have in common -------

struct CheckOption {
    int control;
    cfg_bool& saved;
    bool by_default;
};

class SettingsPage : public preferences_page_instance {
public:
    HWND get_wnd() override { return m_wnd; }

    t_uint32 get_state() override {
        return preferences_state::resettable | preferences_state::dark_mode_supported | (is_changed() ? preferences_state::changed : 0);
    }

protected:
    explicit SettingsPage(preferences_page_callback::ptr callback) : m_callback(callback) {}
    ~SettingsPage() {
        if (!m_wnd) return;
        SetWindowLongPtrW(m_wnd, GWLP_USERDATA, 0);  // closing sends messages to a page that is half gone
        DestroyWindow(m_wnd);
    }

    // For the constructor of the page itself, as its overrides have to be in place.
    void open(int dialog, HWND parent) {
        CreateDialogParamW(core_api::get_my_instance(), MAKEINTRESOURCEW(dialog), parent, dialog_proc, (LPARAM)this);
        m_dark_mode.AddDialogWithControls(m_wnd);
    }

    virtual bool is_changed() = 0;
    virtual void on_init() = 0;
    virtual void on_command(int control, int notification) = 0;
    virtual void on_timer() {}
    virtual void on_shown() {}
    virtual void on_closed() {}

    pfc::string8 text(int control) const { return uGetDlgItemText(m_wnd, control).c_str(); }
    bool ticked(int control) const { return IsDlgButtonChecked(m_wnd, control) == BST_CHECKED; }
    void tick(int control, bool on) { CheckDlgButton(m_wnd, control, on ? BST_CHECKED : BST_UNCHECKED); }

    template <class Options> void show_saved(const Options& options) { for (const auto& o : options) tick(o.control, o.saved); }
    template <class Options> void show_defaults(const Options& options) { for (const auto& o : options) tick(o.control, o.by_default); }
    template <class Options> void save(const Options& options) { for (const auto& o : options) o.saved = ticked(o.control); }
    template <class Options> bool differs(const Options& options) const {
        return std::any_of(std::begin(options), std::end(options), [this](const CheckOption& o) { return ticked(o.control) != o.saved.get(); });
    }

    HWND m_wnd = nullptr;
    preferences_page_callback::ptr m_callback;

private:
    fb2k::CCoreDarkModeHooks m_dark_mode;

    static INT_PTR CALLBACK dialog_proc(HWND wnd, UINT message, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<SettingsPage*>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
        if (message == WM_INITDIALOG) {
            self = reinterpret_cast<SettingsPage*>(lp);
            self->m_wnd = wnd;
            // Filling the page in must not look like the user typing.
            self->on_init();
            SetWindowLongPtrW(wnd, GWLP_USERDATA, lp);
            return FALSE;
        }
        if (!self) return FALSE;
        switch (message) {
        case WM_TIMER:
            KillTimer(wnd, wp);
            self->on_timer();
            break;
        case WM_WINDOWPOSCHANGED:
            if (reinterpret_cast<const WINDOWPOS*>(lp)->flags & SWP_SHOWWINDOW) self->on_shown();
            break;
        case WM_NCDESTROY:
            self->m_wnd = nullptr;
            self->on_closed();
            break;
        case WM_COMMAND:
            self->on_command(LOWORD(wp), HIWORD(wp));
            break;
        case WM_NOTIFY: {
            const auto* sender = reinterpret_cast<const NMHDR*>(lp);
            wchar_t type[16] = {};
            GetClassNameW(sender->hwndFrom, type, 16);
            if ((sender->code == NM_CLICK || sender->code == NM_RETURN) && !wcscmp(type, L"SysLink"))
                ShellExecuteW(wnd, L"open", reinterpret_cast<const NMLINK*>(lp)->item.szUrl, nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        }
        return FALSE;
    }
};

// Lists Page, which has a static `name` and `guid`, under the Qobuz page.
template <class Page>
class SettingsPageEntry : public preferences_page_v3 {
public:
    const char* get_name() override { return Page::name; }
    GUID get_guid() override { return Page::guid; }
    GUID get_parent_guid() override { return guid_qobuz_page; }
    preferences_page_instance::ptr instantiate(HWND parent, preferences_page_callback::ptr callback) override {
        return fb2k::service_new<Page>(parent, callback);
    }
};
