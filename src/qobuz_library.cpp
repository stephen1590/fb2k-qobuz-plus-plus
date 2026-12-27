// SPDX-License-Identifier: GPL-3.0-or-later

// The Qobuz library: albums saved as .qobuz files, the actions on them and the settings page.

#include "stdafx.h"
#include "common.h"
#include "library_store.h"
#include "resource.h"

#include <chrono>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>

static const GUID guid_library_page = { 0x7e0c4b2d, 0x96a1, 0x4f38, { 0x8d, 0x57, 0x1c, 0xe3, 0x40, 0xb9, 0xfa, 0x62 } };

static constexpr const char* default_structure =
    "%album artist%/[$left(%date%,4) - ]%album%/[$if(%totaldiscs%,%discnumber%-,)]$num(%tracknumber%,2) - %title%";

static cfg_string cfg_folder({ 0x15b7f2c6, 0xe04d, 0x4a91, { 0xbb, 0x73, 0x92, 0x0f, 0x6e, 0xc8, 0x5a, 0x1d } }, "");
static cfg_string cfg_structure({ 0xa83e60f9, 0x5c12, 0x4d7e, { 0x86, 0xc4, 0x3f, 0xb1, 0x07, 0x9d, 0xe2, 0x58 } }, default_structure);

static cfg_bool cfg_hearted_albums({ 0x3d1c90ae, 0x82f7, 0x4b05, { 0x9e, 0x61, 0xd8, 0x2a, 0x47, 0xb3, 0x0c, 0xf6 } }, true);
static cfg_bool cfg_hearted_artists({ 0xb6402f7d, 0x1ec9, 0x4386, { 0xa7, 0x5b, 0x04, 0xfe, 0x93, 0x68, 0xd1, 0x2c } }, false);
static cfg_bool cfg_hearted_songs({ 0x59e8a713, 0xc06b, 0x4fd2, { 0x8c, 0x3e, 0x71, 0x95, 0xba, 0x20, 0x4d, 0xe8 } }, false);

static const CheckOption heart_options[] = {
    { IDC_LIB_ALBUMS, cfg_hearted_albums, true },
    { IDC_LIB_ARTISTS, cfg_hearted_artists, false },
    { IDC_LIB_SONGS, cfg_hearted_songs, false },
};

// The settings page while it is open. Settings changed elsewhere have to show there, or its next Apply would undo them.
static HWND g_page = nullptr;

// One change to the files at a time.
static std::timed_mutex g_files_mutex;

static std::unique_lock<std::timed_mutex> lock_files(threaded_process_status& status, abort_callback& abort) {
    std::unique_lock<std::timed_mutex> lock(g_files_mutex, std::defer_lock);
    while (!lock.try_lock_for(std::chrono::milliseconds(200))) {
        abort.check();
        status.set_item("Waiting for another change to the library to finish");
    }
    return lock;
}

static LibraryFolder library_folder() { return LibraryFolder(cfg_folder.get().c_str()); }

static std::string format_track(const QobuzTrack& track, const titleformat_object::ptr& script) {
    file_info_impl info;
    saved_track_to_info(track, info);
    const playable_location_impl location;
    titleformat_hook_impl_file_info hook(location, &info);
    // Keeps a slash inside a title or artist name from starting a new folder.
    titleformat_text_filter_impl_reserved_chars filter("/\\");
    pfc::string8 out;
    script->run(&hook, out, &filter);
    return out.c_str();
}

static auto compile_structure(const char* structure) {
    titleformat_object::ptr script;
    titleformat_compiler::get()->compile_safe(script, structure);
    return [script](const QobuzTrack& track) { return format_track(track, script); };
}

static pfc::string8 canonical_path(const std::filesystem::path& path) {
    pfc::string8 out;
    filesystem::g_get_canonical_path(path_text(std::filesystem::path(path).make_preferred()).c_str(), out);
    return out;
}

static std::vector<std::filesystem::path> drives() {
    std::vector<std::filesystem::path> found;
    for (wchar_t root[] = L"A:\\"; root[0] <= L'Z'; ++root[0])
        // An offline network drive or a disc takes long to answer.
        if (const UINT type = GetDriveTypeW(root); type != DRIVE_NO_ROOT_DIR && type != DRIVE_REMOTE && type != DRIVE_CDROM) found.push_back(root);
    return found;
}

// What foobar2000 calls a folder it watches, or nothing if it does not. It keeps its own list, which components can check but
// not change, and only knows a folder by the drive letter in that list.
static std::optional<std::filesystem::path> watched_name(const std::filesystem::path& folder) {
    auto is_watched = [](const std::filesystem::path& file) { return library_manager::get()->is_path_addable(canonical_path(file)); };
    const auto file = folder / (std::string("x") + library_extension);
    if (is_watched(file)) return folder;
    for (const auto& name : names_on_drives(file, drives()))
        if (is_watched(name)) return name.parent_path();
    return std::nullopt;
}

static bool agreed(HWND parent, const std::string& question, UINT buttons = MB_YESNO) {
    const int answer = popup_message_v3::get()->messageBox(parent, question.c_str(), "Qobuz library", buttons | MB_ICONQUESTION);
    return answer == IDYES || answer == IDOK;
}

// Asks once per folder until foobar2000 is restarted.
static void offer_watching(const LibraryFolder& folder) {
    static std::set<std::filesystem::path> offered;
    if (!offered.insert(folder.root).second) return;
    fb2k::inMainThread([folder] {
        if (agreed(core_api::get_main_window(), "foobar2000 does not show your Qobuz library, because it does not watch the folder yet.\n\n"
                   "Only you can add it. Under Media Library, click + Folder and choose:\n" + path_text(folder.root) + "\n\nOpen Media Library now?"))
            ui_control::get()->show_preferences(preferences_page::guid_media_library);
    });
}

// Playlists would otherwise lose the files, which they can hold by the name we use or the one foobar2000 watches.
// The files were in the library folder `from_root` and are in `to_root`, mostly the same one. Main thread only.
static void tell_playlists(const MovedFiles& moved, const std::filesystem::path& from_root, const std::filesystem::path& to_root) {
    const auto moves = moved.list();
    if (moves.empty()) return;
    const auto from_name = watched_name(from_root).value_or(from_root), to_name = watched_name(to_root).value_or(to_root);
    pfc::string_list_impl from, to_between, between, to;
    metadb_handle_list tracks;
    for (const auto& [before, after] : moves) {
        const pfc::string8 watched = canonical_path(from_name / before.lexically_relative(from_root));
        const pfc::string8 target = canonical_path(to_name / after.lexically_relative(to_root));
        for (const auto& name : std::set<std::string>{ canonical_path(before).c_str(), watched.c_str() }) {
            from.add_item(name.c_str());
            to_between.add_item(target + ".moving");
        }
        between.add_item(target + ".moving");
        to.add_item(target);
        tracks.add_item(metadb::get()->handle_create(target, 0));
    }
    // In two steps, as foobar2000 takes every old path for deleted, also when another track has moved there.
    file_operation_callback::g_on_files_moved(from, to_between);
    file_operation_callback::g_on_files_moved(between, to);
    // foobar2000 knows no title for the new places, or that of the track that was there before.
    metadb_io_v2::get()->load_info_async(tracks, metadb_io::load_info_force, core_api::get_main_window(),
                                         metadb_io_v2::op_flag_background | metadb_io_v2::op_flag_no_errors, nullptr);
}

using Done = std::function<void(const char* result)>;

// What a job works with. The settings are read once, when it is asked for.
struct Library {
    LibraryFolder folder;
    FolderStructure structure;
    threaded_process_status& status;
    abort_callback& abort;
    MovedFiles& moved;

    const std::filesystem::path& root() const { return folder.root; }
};

// Runs work that changes the files in the library folder. It returns the line to show.
static void run_library_task(const char* title, std::function<std::string(Library&)> work, Done done, const char* cancelled = "Stopped.",
                             const char* failed = "", std::filesystem::path old_root = {}) {
    auto result = std::make_shared<std::string>();
    auto moved = std::make_shared<MovedFiles>();
    const LibraryFolder folder = library_folder();
    const auto naming = compile_structure(cfg_structure.get());
    run_in_background(title,
        [=](threaded_process_status& status, abort_callback& abort) {
            const auto lock = lock_files(status, abort);
            if (library_folder().root != folder.root) throw std::runtime_error("The library folder was changed meanwhile, so nothing was done.");
            folder.create();
            Library library{ folder, FolderStructure(naming, *moved), status, abort, *moved };
            *result = work(library);
        },
        [=](const std::string& problem) {
            tell_playlists(*moved, old_root.empty() ? folder.root : old_root, folder.root);
            done((problem.empty() ? *result : failed + problem).c_str());
            if (problem.empty() && !watched_name(folder.root)) offer_watching(folder);
        },
        cancelled);
}

// Lets the user choose a folder when there is none yet. False when they do not.
static bool has_folder(HWND parent, const Done& done) {
    if (!cfg_folder.get().is_empty()) return true;
    pfc::string8 folder;
    if (!agreed(parent, "Your Qobuz library needs a folder first. Your normal music folder works.\n\nChoose one now?") ||
        !uBrowseForFolder(parent, "Folder for your Qobuz library", folder) || folder.is_empty()) {
        done("Nothing was added, because no library folder was chosen.");
        return false;
    }
    cfg_folder.set(folder);
    if (g_page) uSetDlgItemText(g_page, IDC_LIB_FOLDER, folder);
    return true;
}

// Runs work(id) for each. One failing album does not stop the rest, but a single one says what is wrong. Returns how many went well.
static size_t each_album(Library& library, const std::set<std::string>& ids, const std::function<void(const std::string&)>& work) {
    size_t done = 0, position = 0;
    for (const auto& id : ids) {
        library.abort.check();
        library.status.set_progress(position++, ids.size());
        try {
            work(id);
            ++done;
        } catch (exception_aborted const&) {
            throw;
        } catch (exception_qobuz_token_expired const&) {
            throw;  // every other album would fail the same way
        } catch (std::exception const& e) {
            if (ids.size() == 1) throw;
            log_problem("album " + id + ": " + e.what());
        }
    }
    return done;
}

static std::string failures(size_t failed) { return failed ? " " + count_of(failed, "album") + " failed - see the console." : ""; }

static std::string add_albums(Library& library, const std::set<std::string>& ids) {
    const size_t added = each_album(library, ids, [&](const std::string& id) {
        const auto tracks = g_qobuz_api.get_album_tracks(id, library.abort);
        if (!tracks.empty()) library.status.set_item(tracks.front().album.c_str());
        add_album(library.root(), tracks, library.structure);
    });
    return "Added " + count_of(added, "album") + " to your Qobuz library." + failures(ids.size() - added);
}

void add_to_library(std::vector<std::string> album_ids, HWND parent, Done done) {
    if (!has_folder(parent, done)) return;
    run_library_task("Adding to Qobuz library",
        [ids = std::set(album_ids.begin(), album_ids.end())](Library& library) { return add_albums(library, ids); }, done);
}

// What Qobuz lists for the album now, or nothing when the album is gone.
static std::optional<std::vector<QobuzTrack>> current_tracks(const std::string& album_id, abort_callback& abort) {
    try {
        auto tracks = g_qobuz_api.get_album_tracks(album_id, abort);
        if (tracks.empty()) throw std::runtime_error("Qobuz returned no tracks for this album.");
        return tracks;
    } catch (exception_qobuz_not_found const&) {
        return std::nullopt;
    }
}

bool syncs_hearts(HeartKind kind) {
    if (cfg_folder.get().is_empty()) return false;
    return kind == HeartKind::Album ? cfg_hearted_albums : kind == HeartKind::Artist ? cfg_hearted_artists : cfg_hearted_songs;
}

static SyncResult apply_hearts(Library& library, const Hearts& hearts) {
    log_detail("sync: " + std::to_string(hearts.albums.size()) + " albums and " + std::to_string(hearts.songs.size()) + " songs" +
               (hearts.complete ? "" : ", only adding") + "; saving in " + path_text(library.root()));
    return sync_hearted(library.root(), hearts, library.structure,
        [&](const std::string& id) {
            auto tracks = current_tracks(id, library.abort);
            if (tracks) library.status.set_item(tracks->front().album.c_str());
            return tracks;
        },
        [&](size_t position, size_t total) {
            library.abort.check();
            library.status.set_progress(position, total);
        },
        [&](const std::string& id, const char* problem) {
            library.abort.check();
            log_problem("hearted album " + id + ": " + problem);
        });
}

void save_hearted(HeartKind kind, std::set<std::string> ids, std::vector<QobuzTrack> songs, Done done) {
    run_library_task("Adding to Qobuz library",
        [=](Library& library) {
            Hearts hearts{ .complete = true };
            if (kind == HeartKind::Artist) hearts = g_qobuz_api.get_releases(ids, library.abort);
            else if (kind == HeartKind::Album) hearts.albums = ids;
            else hearts.songs = songs;
            const bool read_in_full = std::exchange(hearts.complete, false);  // these are not all hearts, so nothing may be removed
            return library_text(apply_hearts(library, hearts), read_in_full);
        },
        done, "you stopped it. The next sync adds the rest.", "Not all of it is in your library yet: ");
}

static std::string sync_hearts(Library& library, HeartChoice choice) {
    library.status.set_item("Reading your hearts");
    const Hearts hearts = g_qobuz_api.get_hearts(choice, library.abort);
    const SyncResult result = apply_hearts(library, hearts);
    std::string text = "Added " + count_of((size_t)result.added, "album") + " and " + count_of((size_t)result.songs_added, "song") +
                       ", removed " + count_of((size_t)result.removed, "album") + " and " +
                       count_of((size_t)result.songs_removed, "song") + ".";
    log_detail("sync: " + text);
    if (result.kept) text += " Kept " + count_of((size_t)result.kept, "album or song", "albums and songs") + " that Qobuz withdrew.";
    if (result.failed) text += " " + count_of((size_t)result.failed, "problem") + " - see the console.";
    if (!hearts.complete) text += " Qobuz sent an incomplete list, so nothing was removed.";
    return text;
}

// What a sync brings in.
static HeartChoice heart_choice() { return { cfg_hearted_albums, cfg_hearted_artists, cfg_hearted_songs }; }

void sync_library(HWND parent, Done done) {
    if (!has_folder(parent, done)) return;
    const HeartChoice choice = heart_choice();
    if (!choice.albums && !choice.artists && !choice.songs &&
        popup_message_v3::get()->messageBox(parent, "Albums, Artists and Songs are all unticked, so this sync removes everything that is in your library only because you hearted it."
                    "\n\nAlbums you added yourself and albums Qobuz withdrew stay. Remove the rest?",
                    "Qobuz library", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK)
        return;
    run_library_task("Syncing Qobuz hearts", [choice](Library& library) { return sync_hearts(library, choice); }, done);
}

// Adds them as if by hand, so that a sync leaves them alone.
static void get_new_releases(const std::set<std::string>& artist_ids, Done done) {
    run_library_task("Getting new Qobuz releases",
        [artist_ids](Library& library) {
            library.status.set_item("Reading what they released");
            Hearts found = g_qobuz_api.get_releases(artist_ids, library.abort);
            // An album with only hearted songs saved is not here yet.
            for (const auto& entry : read_library(library.root()))
                if (!entry.track.hearted_song) found.albums.erase(entry.track.album_id);
            return (found.albums.empty() ? "There is nothing new." : add_albums(library, found.albums)) +
                   (found.complete ? "" : " Qobuz could not be read in full, so something may be missing - see the console.");
        },
        done);
}

void check_album_availability(const QobuzTrack& track) {
    static std::mutex checking_mutex;
    static std::set<std::string> checking;  // albums, as a playlist can fail track after track
    {
        std::lock_guard<std::mutex> lock(checking_mutex);
        if (!checking.insert(track.album_id).second) return;
    }
    fb2k::splitTask([track] {
        try {
            threaded_process_status unseen;
            const auto lock = lock_files(unseen, fb2k::mainAborter());
            const auto now = current_tracks(track.album_id, fb2k::mainAborter());
            const auto albums = saved_albums(library_folder().root);
            if (const auto album = albums.find(track.album_id); album != albums.end()) {
                if (const int lost = mark_availability(album->second, now)) {
                    const std::string text = track.album + " by " + track.album_artist + "\n" + std::to_string(lost) + " of " +
                                             count_of(album->second.size(), "saved track") +
                                             " cannot be played from Qobuz right now. They stay in your library, marked as unavailable.";
                    fb2k::inMainThread([text] { popup_message::g_show(text.c_str(), "Qobuz library", popup_message::icon_information); });
                }
            }
        } catch (std::exception const& e) {
            log_problem("could not check " + track.album + ": " + e.what());
        }
        std::lock_guard<std::mutex> lock(checking_mutex);
        checking.erase(track.album_id);
    });
}

bool save_cover(const char* library_file, const std::string& name, const std::string& bytes) {
    // A sync can take minutes, and a cover must not wait for it.
    const std::unique_lock<std::timed_mutex> lock(g_files_mutex, std::try_to_lock);
    if (!lock) return false;
    const auto file = utf8_path(filesystem::g_get_native_path(library_file).c_str());
    // Removed or moved while the cover was on its way.
    if (std::error_code error; !std::filesystem::exists(file, error)) return false;
    try {
        write_whole(file.parent_path() / utf8_path(name), bytes);
        return true;
    } catch (std::exception const& e) {
        log_problem("could not save the cover " + name + ": " + e.what());
        return false;
    }
}

// Fetches every album again, or only those listed.
static void refresh_library(std::set<std::string> only, Done done) {
    run_library_task("Refreshing Qobuz library",
        [only](Library& library) {
            const auto albums = saved_albums(library.root());
            std::set<std::string> ids;
            for (const auto& [id, entries] : albums)
                if (only.empty() || only.count(id)) ids.insert(id);
            const size_t refreshed = each_album(library, ids, [&](const std::string& id) {
                const auto& entries = albums.at(id);
                library.status.set_item(entries.front().track.album.c_str());
                if (const auto now = current_tracks(id, library.abort)) update_album(library.root(), *now, library.structure, entries);
                else mark_availability(entries, now);
            });
            size_t unavailable = 0;
            for (const auto& entry : read_library(library.root())) unavailable += entry.track.unavailable && ids.count(entry.track.album_id);
            return "Refreshed " + count_of(refreshed, "album") + "." +
                   (unavailable ? " " + count_of(unavailable, "track") + " cannot be played from Qobuz right now." : "") + failures(ids.size() - refreshed);
        },
        done);
}

// Puts the files where the folder structure wants them, without going online.
static std::string rebuild_folders(Library& library) {
    const auto albums = saved_albums(library.root());
    std::set<std::string> ids;
    for (const auto& [id, entries] : albums) ids.insert(id);
    const size_t rebuilt = each_album(library, ids, [&](const std::string& id) {
        save_album(library.root(), one_album(albums.at(id)), library.structure, albums.at(id));
    });
    return "Rebuilt the folders of " + count_of(rebuilt, "album") + "." + failures(ids.size() - rebuilt);
}

// What a change to the settings leaves to be done.
struct SettingsChange {
    LibraryFolder old_folder;
    bool structure, hearts;
    bool unticked = false;  // one of the hearts
};

static void follow_through(const SettingsChange& change, HWND parent, Done done) {
    if (cfg_folder.get().is_empty()) return;
    const LibraryFolder now = library_folder();
    std::error_code error;
    // Without a folder chosen, the path is a relative one.
    const auto from = change.old_folder.root;
    const bool move = from.is_absolute() && std::filesystem::exists(from, error) && !same_folder(from, now.root);
    const bool rebuild = change.structure && (move || std::filesystem::exists(now.root, error));
    std::string steps;
    if (move) steps += "\n\nMove your Qobuz folder\nfrom " + path_text(from) + "\nto " + path_text(now.root);
    if (rebuild) steps += "\n\nMove the files in it to match the new folder structure";
    if (change.hearts) steps += std::string("\n\nSync your Qobuz hearts, so the library matches the boxes") +
                                (change.unticked ? ". This removes what is there only because of a box you unticked" : "");
    if (steps.empty()) return;
    if (!agreed(parent, "Your library does not match the new settings yet. Do this now?" + steps)) {
        done(move ? ("Your albums are still in " + path_text(from) + ".").c_str() : "Nothing was changed in your library.");
        return;
    }
    run_library_task("Updating Qobuz library",
        [=, sync = change.hearts, choice = heart_choice()](Library& library) {
            std::string text;
            auto tell = [&](const std::string& result) { text += (text.empty() ? "" : " ") + result; };
            if (move) {
                library.status.set_item("Moving the folder");
                move_library(from, library.root(), library.moved);
                tell("Moved your Qobuz folder.");
            }
            try {
                // Names are cut to fit the length Windows allows, which the new place can change.
                if (move || rebuild) tell(rebuild_folders(library));
                if (sync) tell(sync_hearts(library, choice));
            } catch (std::exception const& e) {
                tell(library.abort.is_aborting() ? "Stopped." : e.what());
                throw std::runtime_error(text);  // with what did work
            }
            return text;
        },
        [=](const char* result) {
            std::error_code error;
            const bool left = move && std::filesystem::exists(from, error);
            done((result + (left ? " Your albums are still in " + path_text(from) + "." : "")).c_str());
        },
        "Stopped.", "", move ? from : std::filesystem::path());
}

static void remove_from_library(const std::set<std::string>& ids, HWND parent, Done done) {
    const HeartChoice choice = heart_choice();
    const bool unheart = choice.albums || choice.songs;
    std::string question = "Remove " + count_of(ids.size(), "album") + " from your Qobuz library?";
    if (unheart) {
        const std::string albums = ids.size() == 1 ? "the album" : "the albums", songs = ids.size() == 1 ? "its songs" : "their songs";
        question += "\n\nThis also unhearts " + (!choice.albums ? songs : !choice.songs ? albums : albums + " and " + songs) +
                    " on your Qobuz account, if you hearted them. Otherwise the next sync would bring them back.";
    }
    if (choice.artists) question += "\n\nAlbums by an artist you hearted come back with the next sync, until you unheart the artist on Qobuz.";
    if (!agreed(parent, question, MB_OKCANCEL | MB_DEFBUTTON2)) return;
    auto hearts_gone = std::make_shared<bool>(false);  // some may be, although no file is
    run_library_task("Removing from Qobuz library",
        [=](Library& library) {
            if (unheart) {
                read_library(library.root());  // throws before anything is unhearted
                library.status.set_item("Unhearting on Qobuz");
                const Hearts hearts = g_qobuz_api.get_hearts({ .albums = choice.albums, .songs = choice.songs }, library.abort);
                if (!hearts.complete) throw std::runtime_error("Your Qobuz hearts could not be read in full. The console may say why.");
                std::vector<std::string> albums, songs;
                std::copy_if(hearts.albums.begin(), hearts.albums.end(), std::back_inserter(albums), [&](const std::string& id) { return ids.count(id); });
                for (const auto& song : hearts.songs)
                    if (ids.count(song.album_id)) songs.push_back(song.id);
                *hearts_gone = !albums.empty() || !songs.empty();
                g_qobuz_api.remove_hearts(HeartKind::Album, albums, library.abort);
                g_qobuz_api.remove_hearts(HeartKind::Track, songs, library.abort);
            }
            size_t failed = 0;
            const int removed = remove_albums(library.root(), ids, [&](const std::string& id, const char* problem) {
                ++failed;
                log_problem("could not remove album " + id + ": " + problem);
            });
            *hearts_gone = false;
            return "Removed " + count_of((size_t)removed, "track") + "." +
                   (failed ? " Some files of " + count_of(failed, "album") + " could not be deleted - see the console." : "");
        },
        [=](const char* result) { done((result + std::string(*hearts_gone ? " Some of their hearts on Qobuz may be gone already." : "")).c_str()); },
        "you stopped it.", "Nothing was removed from your library: ");
}

// ---- Actions on saved files --------------------------------------------------

void run_on_saved(Action action, std::vector<std::string> paths) {
    struct Selection {
        std::set<std::string> albums, artists;
        size_t elsewhere = 0;  // files outside the library folder, which are left alone
    };
    HWND parent = core_api::get_main_window();
    auto report = [](const std::string& result) { popup_message::g_show(result.c_str(), "Qobuz library"); };
    auto chosen = std::make_shared<Selection>();
    // A whole branch can be selected, on a slow drive.
    run_in_background("Reading the selected files", [=, root = library_folder().root](threaded_process_status& status, abort_callback& abort) {
        std::map<std::filesystem::path, bool> in_library;  // by folder
        for (size_t i = 0; i < paths.size(); ++i) {
            abort.check();
            status.set_progress(i, paths.size());
            try {
                const QobuzTrack track = load_track(nullptr, paths[i].c_str(), abort);
                // The same album can also be saved in another folder, whose files are not the ones these work on.
                const auto path = utf8_path(filesystem::g_get_native_path(paths[i].c_str()).c_str());
                const auto [known, is_new] = in_library.try_emplace(path.parent_path());
                if (is_new) known->second = is_inside(path, root);
                if (!known->second) {
                    ++chosen->elsewhere;
                    continue;
                }
                chosen->albums.insert(track.album_id);
                if (!track.album_artist_id.empty()) chosen->artists.insert(track.album_artist_id);
            } catch (exception_aborted const&) {
                throw;
            } catch (std::exception const&) {
                // Already deleted, or not a file of ours.
            }
        }
    }, [=](const std::string& problem) {
        if (!problem.empty()) return report(problem);
        const std::string left_alone = !chosen->elsewhere ? "" : count_of(chosen->elsewhere, "selected track") + " outside your Qobuz library folder " +
                                                                 (chosen->elsewhere == 1 ? "was" : "were") + " left alone.";
        if (chosen->albums.empty()) return report(chosen->elsewhere ? left_alone : "The selected files cannot be read. Their folder or drive may be missing.");
        const Done done = [=](const char* result) { report(result + (left_alone.empty() ? "" : "\n\n" + left_alone)); };
        fb2k::inMainThread([=] {
            if (action == Action::update_from_qobuz) refresh_library(chosen->albums, done);
            else if (action == Action::remove_from_library) remove_from_library(chosen->albums, parent, done);
            else if (chosen->artists.empty()) done("Qobuz does not say who the artist is.");
            else get_new_releases(chosen->artists, done);
        });
    });
}

// ---- Settings page -------------------------------------------------------

class LibraryPage : public SettingsPage {
public:
    static constexpr const char* name = "Library";
    static constexpr const GUID& guid = guid_library_page;

    LibraryPage(HWND parent, preferences_page_callback::ptr callback) : SettingsPage(callback) { open(IDD_QOBUZ_LIBRARY, parent); }

    void apply() override {
        const bool had_folder = !cfg_folder.get().is_empty();
        SettingsChange change = { library_folder(), strcmp(cfg_structure.get(), text(IDC_LIB_STRUCTURE)) != 0, differs(heart_options) };
        for (const auto& o : heart_options) {
            change.unticked |= o.saved && !ticked(o.control);
            change.hearts |= !had_folder && ticked(o.control);
        }
        const bool moved = strcmp(cfg_folder.get(), text(IDC_LIB_FOLDER)) != 0;
        cfg_folder.set(text(IDC_LIB_FOLDER));
        cfg_structure.set(text(IDC_LIB_STRUCTURE));
        save(heart_options);
        on_change();
        show_status();
        if (moved || change.structure || change.hearts) follow_through(change, m_wnd, show_result());
    }

    void reset() override {
        uSetDlgItemText(m_wnd, IDC_LIB_FOLDER, "");
        uSetDlgItemText(m_wnd, IDC_LIB_STRUCTURE, default_structure);
        show_defaults(heart_options);
        on_change();
    }

private:
    bool is_changed() override {
        return strcmp(cfg_folder.get(), text(IDC_LIB_FOLDER)) || strcmp(cfg_structure.get(), text(IDC_LIB_STRUCTURE)) || differs(heart_options);
    }

    void on_init() override {
        g_page = m_wnd;
        uSetDlgItemText(m_wnd, IDC_LIB_FOLDER, cfg_folder.get());
        uSetDlgItemText(m_wnd, IDC_LIB_STRUCTURE, cfg_structure.get());
        show_saved(heart_options);
        on_change();
    }

    // The folder may have been added to the Media Library since.
    void on_shown() override { show_status(); }
    void on_closed() override { g_page = nullptr; }

    void on_change() {
        QobuzTrack sample;
        sample.artist = sample.album_artist = "Avicii";
        sample.album = "True";
        sample.title = "Wake Me Up";
        sample.date = "2013-09-13";
        sample.genre = "Dance";
        sample.label = "PRMD";
        sample.track_number = 1;
        const LibraryFolder folder(text(IDC_LIB_FOLDER).c_str());
        const std::string file = library_path(compile_structure(text(IDC_LIB_STRUCTURE))(sample)) + library_extension;
        uSetDlgItemText(m_wnd, IDC_LIB_EXAMPLE, ("Example: " + folder.relative(folder.root / utf8_path(file))).c_str());
        // The buttons work on the saved settings, so applying comes first.
        const bool ready = !cfg_folder.get().is_empty() && !is_changed();
        for (int id : { IDC_LIB_SYNC, IDC_LIB_REBUILD, IDC_LIB_REFRESH }) EnableWindow(GetDlgItem(m_wnd, id), ready);
        m_callback->on_state_changed();
    }

    void show_status() {
        const LibraryFolder folder = library_folder();
        const bool unseen = !cfg_folder.get().is_empty() && !watched_name(folder.root);
        uSetDlgItemText(m_wnd, IDC_LIB_STATUS, !unseen ? "" : ("foobar2000 does not show these tracks yet. In Preferences > Media Library, add the " +
                                                               folder.relative(folder.root) + " folder inside your library folder.").c_str());
    }

    Done show_result() const {
        return [wnd = m_wnd](const char* result) {
            if (!IsWindow(wnd)) {
                popup_message::g_show(result, "Qobuz library");
                return;
            }
            uSetDlgItemText(wnd, IDC_LIB_RESULT, result);
        };
    }

    void on_command(int control, int notification) override {
        const auto show = show_result();
        switch (control) {
        case IDC_LIB_FOLDER: case IDC_LIB_STRUCTURE:
            if (notification == EN_CHANGE) on_change();
            break;
        case IDC_LIB_ALBUMS: case IDC_LIB_ARTISTS: case IDC_LIB_SONGS: on_change(); break;
        case IDC_LIB_BROWSE: {
            pfc::string8 folder = text(IDC_LIB_FOLDER);
            if (uBrowseForFolder(m_wnd, "Folder for your Qobuz library", folder)) uSetDlgItemText(m_wnd, IDC_LIB_FOLDER, folder);
            break;
        }
        case IDC_LIB_SYNC: sync_library(m_wnd, show); break;
        case IDC_LIB_REBUILD: run_library_task("Rebuilding Qobuz library folders", rebuild_folders, show); break;
        case IDC_LIB_REFRESH: refresh_library({}, show); break;
        }
    }
};

static preferences_page_factory_t<SettingsPageEntry<LibraryPage>> g_library_page;
