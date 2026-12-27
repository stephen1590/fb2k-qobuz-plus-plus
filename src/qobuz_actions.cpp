// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Carl Kittelberger <icedream@icedream.pw>
// SPDX-FileCopyrightText: 2026 yasudaz <https://github.com/yasudaz>

#include "stdafx.h"
#include "common.h"
#include "resource.h"

#include <shellapi.h>
#include <atomic>
#include <memory>
#include <set>

static const GUID guid_qobuz_context_menu = { 0xc91d5e07, 0x3a84, 0x4b6f, { 0x90, 0x2e, 0x7b, 0x58, 0xd6, 0x1f, 0x03, 0xa4 } };

// ---- What each action does -------------------------------------------------

static void add_tracks_to_playlist(const std::vector<QobuzTrack>& tracks, bool play_first) {
    if (tracks.empty()) return;

    pfc::list_t<metadb_handle_ptr> items;
    auto hint_list = metadb_hint_list::create();

    for (auto& t : tracks) {
        pfc::string8 path;
        path << "qobuz://track/" << t.id.c_str();
        metadb_handle_ptr h;
        metadb::get()->handle_create(h, make_playable_location(path, 0));
        items.add_item(h);

        file_info_impl info;
        track_to_info(t, info);
        hint_list->add_hint(h, info, filestats_invalid, true);
    }

    hint_list->on_done();

    auto pm = playlist_manager::get();
    t_size pl = pm->get_active_playlist();
    if (pl == pfc_infinite) {
        pm->create_playlist("Qobuz", pfc_infinite, pl);
        pl = 0;
    }

    t_size insert_pos = pm->playlist_get_item_count(pl);
    pm->playlist_add_items(pl, items, pfc::bit_array_false());

    if (play_first) {
        pm->set_active_playlist(pl);
        playback_control::get()->play_start(playback_control::track_command_settrack);
        pm->playlist_execute_default_action(pl, insert_pos);
    }
}

// Runs get(status, abort) in the background, then show(result, parent) on the main thread, which may open a window.
template <class Get, class Show>
static void fetch(const char* title, HWND parent, const Status& status, Get get, Show show) {
    using Result = decltype(get(std::declval<threaded_process_status&>(), std::declval<abort_callback&>()));
    status.busy("Loading from Qobuz...");
    auto result = std::make_shared<std::optional<Result>>();
    run_in_background(title,
        [=](threaded_process_status& progress, abort_callback& abort) { result->emplace(get(progress, abort)); },
        [=](const std::string& problem) {
            if (!*result) {
                status.done(problem.c_str());
                return;
            }
            fb2k::inMainThread([=] { show(**result, IsWindow(parent) ? parent : core_api::get_main_window()); });
        });
}

static void add_to_playlist(const std::vector<QobuzTrack>& items, bool play, HWND parent, const Status& status) {
    auto add = [play, status](const std::vector<QobuzTrack>& tracks, HWND) {
        add_tracks_to_playlist(tracks, play);
        status.done(tracks.empty() ? "Qobuz returned no tracks." : ("Added " + count_of(tracks.size(), "track") + " to the playlist.").c_str());
    };
    std::vector<QobuzTrack> tracks;
    for (const auto& item : items)
        if (!item.id.empty()) tracks.push_back(item);
    if (tracks.size() == items.size()) {
        add(tracks, parent);
        return;
    }
    fetch("Loading Qobuz album", parent, status, [items](threaded_process_status&, abort_callback& abort) {
        std::vector<QobuzTrack> all;
        for (const auto& item : items) {
            const auto more = item.id.empty() ? g_qobuz_api.get_album_tracks(item.album_id, abort) : std::vector{item};
            all.insert(all.end(), more.begin(), more.end());
        }
        return all;
    }, add);
}

static void heart(HeartKind kind, const std::vector<QobuzTrack>& items, HWND parent, const Status& status) {
    const HeartTargets targets = heart_targets(kind, items);
    const size_t count = targets.names.size();
    if (count > 1 && popup_message_v3::get()->messageBox(parent, ("Heart " + count_of(count, noun_of(kind)) + " on your Qobuz account?").c_str(), "Qobuz",
                                 MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
        return;
    if (!count) {
        status.done(heart_result(kind, targets, 0, "").c_str());
        return;
    }
    std::vector<std::string> ids;
    for (const auto& [id, name] : targets.names) ids.push_back(id);
    status.busy("Hearting on Qobuz...");
    auto taken = std::make_shared<std::atomic<size_t>>(0);
    run_in_background("Hearting on Qobuz",
        [=](threaded_process_status& progress, abort_callback& abort) {
            g_qobuz_api.add_hearts(kind, ids, [&](size_t done) {
                *taken = done;
                progress.set_progress(done, ids.size());
            }, abort);
        },
        [=](const std::string& problem) {
            const std::string hearted = heart_result(kind, targets, *taken, problem);
            if (!*taken || !syncs_hearts(kind)) {
                status.done(hearted.c_str());
                return;
            }
            const std::set<std::string> saved(ids.begin(), ids.begin() + (std::ptrdiff_t)taken->load());
            std::vector<QobuzTrack> songs;
            for (const auto& item : items)
                if (kind == HeartKind::Track && !item.album_id.empty() && saved.count(item.id)) songs.push_back(item);
            status.busy((hearted + " Adding to your library...").c_str());
            save_hearted(kind, saved, songs, [=](const char* result) { status.done((hearted + " " + result).c_str()); });
        },
        "you cancelled it.");
}

static void show_track_properties(const QobuzTrack& item, HWND parent, const Status& status) {
    fetch("Loading Qobuz track", parent, status,
        [id = item.id](threaded_process_status&, abort_callback& abort) { return g_qobuz_api.get_track(id, abort); },
        [status](const nlohmann::json& track, HWND owner) {
            status.done("");
            show_track_window(owner, track);
        });
}

static void show_album_properties(const QobuzTrack& item, HWND parent, const Status& status) {
    fetch("Loading Qobuz album", parent, status,
        [id = item.album_id](threaded_process_status&, abort_callback& abort) { return g_qobuz_api.get_album(id, abort); },
        [status](const nlohmann::json& album, HWND owner) {
            status.done("");
            show_album_window(owner, album);
        });
}

static void show_art(const QobuzTrack& item, HWND parent, const Status& status) {
    fetch("Loading album art", parent, status,
        [item](threaded_process_status&, abort_callback& abort) {
            return item.cover_url.empty() ? cover_url(g_qobuz_api.get_album(item.album_id, abort)) : item.cover_url;
        },
        [item, status](const std::string& cover, HWND owner) {
            status.done(cover.empty() ? "Qobuz has no cover for this album." : "");
            if (!cover.empty()) show_art_window(owner, item.album, cover);
        });
}

void run_action(Action action, std::vector<QobuzTrack> items, HWND parent, Status status) {
    // Hearting says itself how many it had to leave out.
    const bool hearting = action == Action::heart_track || action == Action::heart_album || action == Action::heart_artist;
    if (!hearting) std::erase_if(items, [action](const QobuzTrack& item) { return !applies(action, item); });
    if (items.empty()) {
        status.done("Nothing here that this works on.");
        return;
    }
    switch (action) {
    case Action::add_to_playlist:  add_to_playlist(items, false, parent, status); break;
    case Action::play_now:         add_to_playlist(items, true, parent, status); break;
    case Action::heart_track:      heart(HeartKind::Track, items, parent, status); break;
    case Action::heart_album:      heart(HeartKind::Album, items, parent, status); break;
    case Action::heart_artist:     heart(HeartKind::Artist, items, parent, status); break;
    case Action::track_properties: show_track_properties(items.front(), parent, status); break;
    case Action::album_properties: show_album_properties(items.front(), parent, status); break;
    case Action::show_art:         show_art(items.front(), parent, status); break;
    case Action::open_web:
        ShellExecuteW(parent, L"open", to_wide(web_address(items.front())).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case Action::add_to_library: {
        std::set<std::string> albums;
        for (const auto& item : items) albums.insert(item.album_id);
        status.busy("Adding to your library...");
        add_to_library({albums.begin(), albums.end()}, parent, status.done);
        break;
    }
    case Action::remove_from_library: case Action::update_from_qobuz: case Action::get_new_releases:
        break;  // work on files, through run_on_saved
    }
}

// ---- Buttons and menus of our own windows ----------------------------------

static constexpr int control_of(Action action) { return IDC_ACTION_FIRST + (int)action; }
static_assert(control_of(Action::add_to_playlist) == IDC_ACTION_PLAYLIST && control_of(Action::play_now) == IDC_ACTION_PLAY &&
              control_of(Action::add_to_library) == IDC_ACTION_LIBRARY && control_of(Action::album_properties) == IDC_ACTION_ALBUM &&
              control_of(Action::show_art) == IDC_ACTION_ART && control_of(Action::open_web) == IDC_ACTION_WEB);

static Status status_in(HWND wnd) {
    auto show = [wnd](const char* text) {
        if (IsWindow(wnd)) uSetDlgItemText(wnd, IDC_STATUS_TEXT, text);
    };
    return {show, show};
}

void name_action_buttons(HWND wnd) {
    for (const auto& info : action_list)
        if (HWND button = GetDlgItem(wnd, control_of(info.action))) uSetWindowText(button, info.name);
    if (HWND button = GetDlgItem(wnd, IDC_ACTION_HEART)) SetWindowTextW(button, L"Heart \u25BE");
    if (HWND button = GetDlgItem(wnd, IDC_ACTION_MORE)) SetWindowTextW(button, L"More \u25BE");
}

static void show_menu(HWND wnd, const QobuzTrack& item, const std::vector<Action>& actions, POINT at) {
    HMENU menu = CreatePopupMenu();
    int group = -1;
    for (const Action action : actions) {
        const ActionInfo& info = action_info(action);
        if (group >= 0 && group != info.group) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        group = info.group;
        AppendMenuW(menu, MF_STRING, control_of(action), to_wide(info.name).c_str());
    }
    const int chosen = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD, at.x, at.y, 0, wnd, nullptr);
    DestroyMenu(menu);
    if (chosen) run_action((Action)(chosen - IDC_ACTION_FIRST), {item}, wnd, status_in(wnd));
}

void show_action_menu(HWND wnd, const QobuzTrack& item, POINT at) {
    show_menu(wnd, item, actions_for(item), at);
}

bool on_action_button(HWND wnd, int control, const std::optional<QobuzTrack>& item) {
    const bool menu = control == IDC_ACTION_HEART || control == IDC_ACTION_MORE;
    if (!menu && (control < IDC_ACTION_FIRST || control >= IDC_ACTION_FIRST + (int)std::size(action_list))) return false;
    if (!item) {
        status_in(wnd).done("Select something in the list first.");
        return true;
    }
    if (!menu) {
        run_action((Action)(control - IDC_ACTION_FIRST), {*item}, wnd, status_in(wnd));
        return true;
    }
    auto actions = actions_for(*item);
    if (control == IDC_ACTION_HEART)
        std::erase_if(actions, [](Action a) { return a != Action::heart_track && a != Action::heart_album && a != Action::heart_artist; });
    RECT button;
    GetWindowRect(GetDlgItem(wnd, control), &button);
    show_menu(wnd, *item, actions, { button.left, button.bottom });
    return true;
}

// ---- foobar2000's own right-click menu ----------------------------------------

// foobar2000 brings its own commands for playing and playlists.
class ActionsMenu : public contextmenu_item_simple {
    struct Entry {
        Action action;
        GUID guid;
    };
    static constexpr Entry entries[] = {
        { Action::add_to_library,   { 0x5c0e72d9, 0xa1f4, 0x4b36, { 0x8a, 0x91, 0x37, 0xdc, 0x60, 0xe5, 0x4f, 0x1b } } },
        { Action::heart_track,      { 0x3b92e6d0, 0x5c17, 0x4a8e, { 0x8f, 0xd4, 0x61, 0x0a, 0xb7, 0x9e, 0x23, 0xc8 } } },
        { Action::heart_album,      { 0x9d04a7f5, 0xe268, 0x4153, { 0xb0, 0x7c, 0xf3, 0x85, 0x1b, 0x4d, 0xc6, 0x2a } } },
        { Action::heart_artist,     { 0x74c1f83e, 0x09ab, 0x4d60, { 0x96, 0x25, 0xae, 0x5f, 0xd8, 0x10, 0x7b, 0xe4 } } },
        { Action::track_properties, { 0xb27d4c18, 0x6e93, 0x4f0a, { 0x9c, 0x5d, 0xe2, 0x48, 0x13, 0xfa, 0x76, 0x80 } } },
        { Action::album_properties, { 0x18f6a3b5, 0xd04c, 0x4279, { 0xb8, 0x2e, 0x95, 0x01, 0xc7, 0x6d, 0x3a, 0xef } } },
        { Action::show_art,         { 0xe4395d02, 0x27b8, 0x4c61, { 0xa3, 0xf7, 0x0c, 0x8e, 0x59, 0xb4, 0xd1, 0x26 } } },
        { Action::open_web,         { 0x6a81ce74, 0xf30d, 0x4d95, { 0x84, 0x1a, 0xbe, 0x72, 0x26, 0x09, 0xe8, 0x5c } } },
        { Action::remove_from_library, { 0x2fd8a0e3, 0x71bc, 0x4965, { 0xa2, 0x0d, 0x4e, 0x96, 0xc7, 0x3b, 0x18, 0xf5 } } },
        { Action::update_from_qobuz,   { 0x60c3179b, 0xad52, 0x4e07, { 0x97, 0xf8, 0xd4, 0x2a, 0x05, 0x6c, 0xeb, 0x31 } } },
        { Action::get_new_releases,    { 0xe19f5c42, 0x08bd, 0x47a3, { 0xb1, 0x6e, 0x3c, 0x80, 0xf2, 0x57, 0x9a, 0x0d } } },
    };

public:
    GUID get_parent() override { return guid_qobuz_context_menu; }
    unsigned get_num_items() override { return (unsigned)std::size(entries); }
    void get_item_name(unsigned index, pfc::string_base& out) override { out = action_info(entries[index].action).name; }
    GUID get_item_guid(unsigned index) override { return entries[index].guid; }
    bool get_item_description(unsigned index, pfc::string_base& out) override {
        out = action_info(entries[index].action).description;
        return true;
    }
    bool context_get_display(unsigned index, metadb_handle_list_cref items, pfc::string_base& out, unsigned&, const GUID&) override {
        if (items.get_count() > 1 && !action_info(entries[index].action).several) return false;
        for (size_t i = 0; i < items.get_count(); ++i) {
            if (!takes(entries[index].action, items[i]->get_path())) continue;
            get_item_name(index, out);
            return true;
        }
        return false;
    }

    void context_command(unsigned index, metadb_handle_list_cref items, const GUID&) override {
        const Action action = entries[index].action;
        std::vector<std::string> paths;
        for (size_t i = 0; i < items.get_count(); ++i)
            if (takes(action, items[i]->get_path())) paths.push_back(items[i]->get_path());
        if (action_info(action).needs == Needs::saved_files) return run_on_saved(action, paths);
        const Status status = { [](const char*) {}, [](const char* text) { if (*text) popup_message::g_show(text, "Qobuz"); } };
        fetch("Reading the selected tracks", core_api::get_main_window(), status,
            [=](threaded_process_status& progress, abort_callback& abort) { return read_items(action, paths, progress, abort); },
            [=](const Selection& chosen, HWND parent) {
                if (chosen.unreadable) status.done((count_of(chosen.unreadable, "track") + " could not be read - see the console.").c_str());
                if (!chosen.items.empty()) run_action(action, chosen.items, parent, status);
            });
    }

private:
    static bool takes(Action action, const char* path) {
        return is_library_file(path) || (action_info(action).needs != Needs::saved_files && is_qobuz_track_url(path));
    }

    struct Selection {
        std::vector<QobuzTrack> items;
        size_t unreadable = 0;
    };

    static Selection read_items(Action action, const std::vector<std::string>& paths, threaded_process_status& progress,
                                abort_callback& abort) {
        Selection selection;
        for (size_t i = 0; i < paths.size(); ++i) {
            abort.check();
            progress.set_progress(i, paths.size());
            try {
                QobuzTrack track = load_track(nullptr, paths[i].c_str(), abort);
                // A file saved before the artist's id was kept does not have it.
                if (action == Action::heart_artist && track.artist_id.empty())
                    track.artist_id = track_from_json(g_qobuz_api.get_track(track.id, abort)).artist_id;
                selection.items.push_back(std::move(track));
            } catch (exception_aborted const&) {
                throw;
            } catch (std::exception const& e) {
                ++selection.unreadable;
                log_problem(paths[i] + ": " + e.what());
            }
        }
        return selection;
    }
};

static contextmenu_group_popup_factory g_menu_group(guid_qobuz_context_menu, contextmenu_groups::root, "Qobuz");
static contextmenu_item_factory_t<ActionsMenu> g_actions_menu;
