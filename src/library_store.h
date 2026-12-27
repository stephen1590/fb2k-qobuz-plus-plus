// SPDX-License-Identifier: GPL-3.0-or-later

// Keeps albums as .qobuz files in a folder. Only ever deletes files that parse as ones this plugin wrote, and the covers it put beside them.

#pragma once

#include "qobuz_catalog.h"

#include <algorithm>
#include <array>
#include <concepts>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The .qobuz file: one track's details as JSON, so the Media Library can index it without going online.

// Each field is stored under its own name, so renaming one here loses it in files already saved.
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(QobuzTrack, id, album_id, title, artist, artist_id, album, album_artist, album_artist_id, date,
    genre, label, composer, performers, isrc, upc, copyright, cover_url, track_number, total_tracks, disc_number, total_discs, duration, bit_depth,
    sampling_rate, channels, has_rg, rg_track_gain, rg_track_peak, unavailable, hearted, added_by_hand, hearted_song)

inline std::string write_library_file(const QobuzTrack& track) {
    nlohmann::json out = track;
    out["qobuz_track"] = 1;
    // Qobuz text can hold broken UTF-8, which must not stop the album being saved.
    return out.dump(1, ' ', false, nlohmann::json::error_handler_t::replace);
}

// Empty for anything that is not a file this plugin wrote.
inline std::optional<QobuzTrack> parse_library_file(std::string_view text) {
    const auto in = nlohmann::json::parse(text, nullptr, false);
    if (!in.is_object() || !in.contains("qobuz_track")) return std::nullopt;
    try {
        auto track = in.get<QobuzTrack>();
        if (!track.id.empty() && !track.album_id.empty()) return track;
    } catch (const nlohmann::json::exception&) {
        // A field holds something else than it should.
    }
    return std::nullopt;
}

// One file or folder name Windows accepts, at most `max_size` bytes long. Empty when nothing usable is left.
inline std::string library_name(std::string_view text, size_t max_size) {
    std::string name(text);
    for (char& c : name)
        if ((unsigned char)c < 0x20 || std::string_view("<>:\"|?*").find(c) != std::string_view::npos) c = '_';
    if (name.size() > max_size) {
        size_t end = max_size;
        while (end > 0 && ((unsigned char)name[end] & 0xC0) == 0x80) --end;
        name.resize(end);
    }
    // Windows drops trailing dots and spaces, which would make two names for one folder.
    name.erase(name.find_last_not_of(". ") + 1);
    name.erase(0, name.find_first_not_of(' '));

    std::string stem = name.substr(0, name.find('.'));
    for (char& c : stem)
        if (c >= 'a' && c <= 'z') c -= 32;
    static constexpr std::array<std::string_view, 22> reserved = {
        "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
        "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    if (std::find(reserved.begin(), reserved.end(), stem) != reserved.end()) name.insert(0, 1, '_');
    return name;
}

// Turns a formatted folder structure into a relative path Windows accepts. Never leaves the library folder.
// Names are shortened to fit `room` bytes. How far folders are cut never depends on the file name, which keeps an album together.
inline std::string library_path(std::string_view formatted, size_t room = std::string::npos) {
    constexpr size_t max_name = 80, min_name = 8, min_file = 40;
    std::vector<std::string_view> parts;
    while (!formatted.empty()) {
        const size_t slash = formatted.find_first_of("/\\");
        const std::string_view part = formatted.substr(0, slash);
        formatted = slash == std::string_view::npos ? std::string_view{} : formatted.substr(slash + 1);
        if (!library_name(part, max_name).empty()) parts.push_back(part);
    }
    if (parts.empty()) return "";

    const std::string_view file = parts.back();
    parts.pop_back();
    std::string path;
    for (size_t size = max_name;; size -= min_name) {
        path.clear();
        for (const auto& part : parts)
            if (const std::string name = library_name(part, size); !name.empty()) path += name + '\\';
        if (path.size() + min_file <= room || size <= min_name) break;
    }
    const size_t left = room > path.size() ? room - path.size() : 0;
    return path + library_name(file, std::clamp(left, min_name, max_name));
}

// Why a saved track is in the library. Files written before the marks were kept have none, and were all added by hand.
inline std::vector<std::string> library_sources(const QobuzTrack& track) {
    std::vector<std::string> sources;
    if (track.hearted) sources.push_back("hearted");
    if (track.added_by_hand || !track.hearted) sources.push_back("added");
    return sources;
}

struct LibraryEntry {
    std::filesystem::path path;
    QobuzTrack track;
};

inline std::filesystem::path utf8_path(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

inline std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

inline constexpr const char* library_extension = ".qobuz";
inline constexpr const char* cover_prefix = "qobuz-cover-";

// Where the library lives. Everything that saves, reads, checks or shows a library path takes it from here.
struct LibraryFolder {
    std::filesystem::path root;

    explicit LibraryFolder(const std::string& chosen) : root(utf8_path(chosen) / "Qobuz") {}

    // As shown to the user: Qobuz\Artist rather than the full path.
    std::string relative(const std::filesystem::path& path) const { return path_text(path.lexically_relative(root.parent_path())); }

    void create() const {
        if (!std::filesystem::is_directory(root.parent_path())) throw std::runtime_error("The Qobuz library folder does not exist.");
        std::filesystem::create_directory(root);
    }
};

// Nothing when the file cannot be read.
inline std::optional<std::string> read_text(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    if (in.peek() != std::ifstream::traits_type::eof()) text << in.rdbuf();
    if (!in.is_open() || in.bad() || text.bad()) return std::nullopt;
    return text.str();
}

// Everything saved in `root`. Refuses what it cannot read in full, because a file taken for missing would be saved a second time.
inline std::vector<LibraryEntry> read_library(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    constexpr std::uintmax_t max_size = 1024 * 1024;
    auto unreadable = [](const std::string& what) {
        return std::runtime_error("The library folder cannot be read in full, so it was left alone. Its drive may be missing, or a file may be locked: " + what + ".");
    };
    std::vector<LibraryEntry> entries;
    try {
        for (const auto& file : fs::recursive_directory_iterator(root)) {
            if (file.path().extension() != library_extension || file.is_directory()) continue;
            const auto size = file.file_size();
            if (size > max_size) continue;
            const auto text = read_text(file.path());
            // A read that fails half-way can look like the end of the file.
            if (!text || text->size() != size) throw unreadable(path_text(file.path()));
            if (auto track = parse_library_file(*text)) entries.push_back({file.path(), std::move(*track)});
        }
    } catch (const fs::filesystem_error& e) {
        throw unreadable(path_text(e.path1().empty() ? root : e.path1()));
    }
    return entries;
}

inline bool same_folder(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code error;
    return a == b || std::filesystem::equivalent(a, b, error);
}

// Compares on disk at every level, as one folder can have several names. What cannot be read is not inside.
inline bool is_inside(const std::filesystem::path& path, const std::filesystem::path& folder) {
    std::filesystem::path dir = path.lexically_normal();
    while (dir != dir.parent_path()) {
        dir = dir.parent_path();
        if (same_folder(dir, folder)) return true;
    }
    return false;
}

// What else `path` is called, as when H: is another name for Z:\home. The file need not exist.
inline std::vector<std::filesystem::path> names_on_drives(const std::filesystem::path& path, const std::vector<std::filesystem::path>& drives) {
    std::vector<std::filesystem::path> names;
    for (const auto& drive : drives)
        for (std::filesystem::path dir = path; dir != dir.parent_path();) {
            dir = dir.parent_path();
            if (!same_folder(dir, drive)) continue;
            names.push_back(drive / path.lexically_relative(dir));
            break;
        }
    return names;
}

// The name a cover is kept under in its album's folder.
inline std::string cover_file_name(const std::string& url) {
    std::string name = url.substr(0, url.find_first_of("?#"));
    name.erase(0, name.rfind('/') + 1);
    for (char& c : name)
        if (!std::isalnum((unsigned char)c) && c != '.' && c != '-' && c != '_') c = '_';
    return name.empty() ? name : cover_prefix + name;
}

// Tells a cover from the web page that a sign-in screen or a proxy sends in its place.
inline bool is_picture(const std::string& bytes) { return bytes.starts_with("\xFF\xD8\xFF") || bytes.starts_with("\x89PNG"); }

// Deletes the covers in a folder that no longer holds any track. Pictures from elsewhere have other names and stay.
inline void remove_unused_covers(const std::filesystem::path& folder) {
    namespace fs = std::filesystem;
    std::vector<fs::path> covers;
    std::error_code error;
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        if (it->path().extension() == library_extension) return;
        if (path_text(it->path().filename()).starts_with(cover_prefix)) covers.push_back(it->path());
    }
    if (error) return;
    for (const auto& cover : covers) fs::remove(cover, error);
}

inline void remove_library_file(const std::filesystem::path& root, const std::filesystem::path& file) {
    namespace fs = std::filesystem;
    fs::remove(file);
    std::error_code error;
    // A delete can report success and still leave the file.
    if (fs::exists(file, error)) throw std::runtime_error("The file could not be deleted.");
    remove_unused_covers(file.parent_path());
    // Compared on disk rather than as text, which a trailing slash would defeat.
    for (fs::path dir = file.parent_path(); !fs::equivalent(dir, root, error) && !error && fs::is_empty(dir, error) && !error;
         dir = dir.parent_path())
        if (!fs::remove(dir, error)) break;
}

// Replaces a file in one step, so that nobody ever reads half of one.
inline void write_whole(const std::filesystem::path& path, const std::string& text) {
    namespace fs = std::filesystem;
    fs::path partial = path;
    partial += ".part";
    std::ofstream out(partial, std::ios::binary);
    out << text;
    out.close();
    std::error_code failed;
    if (out) fs::rename(partial, path, failed);
    if (!out || failed) {
        std::error_code ignored;
        fs::remove(partial, ignored);
        throw std::runtime_error("Could not write to the Qobuz library folder." + (failed ? " " + failed.message() : ""));
    }
}

inline void write_track(const std::filesystem::path& path, const QobuzTrack& track) {
    if (const auto saved = read_text(path); saved && parse_library_file(*saved) == track) return;
    std::filesystem::create_directories(path.parent_path());
    write_whole(path, write_library_file(track));
}

// Where the files of a job went, so that playlists can follow them.
class MovedFiles {
public:
    using Moves = std::vector<std::pair<std::filesystem::path, std::filesystem::path>>;  // from, to

    // Takes all moves of one step together, as two files can swap names.
    void add(const Moves& moves) {
        std::vector<std::pair<std::filesystem::path, std::filesystem::path>> added;  // now, at first
        for (const auto& [from, to] : moves) {
            const auto [first, last] = m_origins.equal_range(from);
            if (first == last) added.emplace_back(to, from);
            for (auto it = first; it != last; ++it) added.emplace_back(to, it->second);
        }
        for (const auto& move : moves) m_origins.erase(move.first);
        m_origins.insert(added.begin(), added.end());
    }
    Moves list() const {
        Moves moves;
        for (const auto& [now, origin] : m_origins)
            if (now != origin) moves.emplace_back(origin, now);
        return moves;
    }

private:
    std::multimap<std::filesystem::path, std::filesystem::path> m_origins;  // by where the file is now
};

// How files are named and sorted into folders, and who is told when that moves one.
struct FolderStructure {
    std::function<std::string(const QobuzTrack&)> name;
    MovedFiles* moved = nullptr;

    template <class Name> requires std::invocable<Name, const QobuzTrack&>
    FolderStructure(Name naming) : name(std::move(naming)) {}
    template <class Name>
    FolderStructure(Name naming, MovedFiles& hears) : name(std::move(naming)), moved(&hears) {}
};

// Qobuz may give a recording a new id when it reissues an album.
inline bool same_recording(const QobuzTrack& a, const QobuzTrack& b) {
    return a.id == b.id || (!a.isrc.empty() && a.isrc == b.isrc);
}

// Writes the album's files where `structure` puts them, then removes this album's files from anywhere else.
// Everything new is on disk before anything old is deleted, so a failure half-way loses nothing.
// `saved` holds what is on disk already, at least for this album.
inline void save_album(const std::filesystem::path& root, const std::vector<QobuzTrack>& tracks,
                       const FolderStructure& structure, const std::vector<LibraryEntry>& saved) {
    namespace fs = std::filesystem;
    if (tracks.empty()) throw std::runtime_error("Qobuz returned no tracks for this album.");
    if (!fs::is_directory(root)) throw std::runtime_error("The Qobuz library folder does not exist.");

    std::vector<fs::path> old;
    for (const auto& entry : saved)
        if (entry.track.album_id == tracks.front().album_id) old.push_back(entry.path);

    auto holds = [](const std::vector<fs::path>& paths, const fs::path& path) {
        return std::any_of(paths.begin(), paths.end(), [&](const fs::path& other) {
            // Also true for names differing only by case where the disk ignores case.
            std::error_code error;
            return other == path || (fs::equivalent(other, path, error) && !error);
        });
    };

    std::vector<fs::path> written;
    try {
        for (const auto& track : tracks) {
            constexpr size_t max_path = 259;
            const size_t taken = path_text(fs::absolute(root)).size() + std::string_view("/ (999).qobuz.part").size();
            std::string name = library_path(structure.name(track), taken < max_path ? max_path - taken : 0);
            if (name.empty()) name = track.id;
            std::replace(name.begin(), name.end(), '\\', '/');
            fs::path path = root / utf8_path(name + library_extension);
            for (int n = 2; holds(written, path) || (fs::exists(path) && !holds(old, path)); ++n)
                path = root / utf8_path(name + " (" + std::to_string(n) + ")" + library_extension);
            write_track(path, track);
            written.push_back(path);
        }
    } catch (...) {
        // Half an album would count as saved, and never be completed.
        std::error_code ignored;
        for (const auto& path : written)
            if (!holds(old, path)) fs::remove(path, ignored);
        for (const auto& entry : saved) {
            if (!holds(written, entry.path)) continue;
            try {
                write_track(entry.path, entry.track);
            } catch (const std::exception&) {
                // The first failure is the one to report.
            }
        }
        throw;
    }

    if (structure.moved) {
        MovedFiles::Moves moves;
        for (const auto& entry : saved) {
            if (entry.track.album_id != tracks.front().album_id) continue;
            // Tracks can have new ids, and an album can hold one recording twice.
            auto likeness = [&](const QobuzTrack& t) {
                if (t.id == entry.track.id) return 3;
                if (!same_recording(t, entry.track)) return 0;
                return t.disc_number == entry.track.disc_number && t.track_number == entry.track.track_number ? 2 : 1;
            };
            const auto track = std::max_element(tracks.begin(), tracks.end(), [&](const auto& a, const auto& b) { return likeness(a) < likeness(b); });
            if (!likeness(*track)) continue;
            const fs::path& now = written[(size_t)(track - tracks.begin())];
            if (!holds({now}, entry.path)) moves.emplace_back(entry.path, now);
        }
        structure.moved->add(moves);
    }

    for (const auto& path : old)
        if (!holds(written, path)) remove_library_file(root, path);
}

inline void mark_album(std::vector<QobuzTrack>& tracks, bool hearted, bool added_by_hand, bool hearted_song = false) {
    for (auto& track : tracks) {
        track.hearted = hearted;
        track.added_by_hand = added_by_hand;
        track.hearted_song = hearted_song;
    }
}

// Adds the saved tracks Qobuz no longer lists for this album, so that saving it does not delete them.
inline void keep_dropped_tracks(std::vector<QobuzTrack>& tracks, const std::vector<LibraryEntry>& saved) {
    if (tracks.empty()) return;
    const std::string album_id = tracks.front().album_id;
    const auto listed = tracks;
    std::set<std::string> kept;
    for (const auto& entry : saved) {
        if (entry.track.album_id != album_id) continue;
        if (std::any_of(listed.begin(), listed.end(), [&](const QobuzTrack& t) { return same_recording(t, entry.track); })) continue;
        if (!kept.insert(entry.track.id).second) continue;
        tracks.push_back(entry.track);
        tracks.back().unavailable = true;
    }
}

// Marks an album's saved tracks by what Qobuz lists now, or all of them when the album is gone. Files stay where they are.
// Returns how many tracks became unavailable.
inline int mark_availability(const std::vector<LibraryEntry>& entries, const std::optional<std::vector<QobuzTrack>>& now) {
    int lost = 0;
    for (const auto& entry : entries) {
        const bool playable = now && std::any_of(now->begin(), now->end(), [&](const QobuzTrack& t) {
            return !t.unavailable && same_recording(t, entry.track);
        });
        if (playable != entry.track.unavailable) continue;
        QobuzTrack track = entry.track;
        track.unavailable = !playable;
        write_track(entry.path, track);
        lost += !playable;
    }
    return lost;
}

// One album from all its files, in order. The first file of a track wins. An album can be saved in two places, and then
// the whole album beats a single song of it, and what was added by hand stays so.
inline std::vector<QobuzTrack> one_album(const std::vector<LibraryEntry>& entries) {
    std::vector<QobuzTrack> tracks;
    bool only_songs = true, hearted = false, by_hand = false;
    for (const auto& entry : entries) {
        const QobuzTrack& track = entry.track;
        only_songs &= track.hearted_song;
        hearted |= track.hearted && !track.hearted_song;
        by_hand |= track.added_by_hand || !track.hearted;
        if (std::none_of(tracks.begin(), tracks.end(), [&](const QobuzTrack& t) { return t.id == track.id; })) tracks.push_back(track);
    }
    std::sort(tracks.begin(), tracks.end(), [](const QobuzTrack& a, const QobuzTrack& b) {
        return std::pair(a.disc_number, a.track_number) < std::pair(b.disc_number, b.track_number);
    });
    mark_album(tracks, only_songs || hearted, by_hand, only_songs);
    return tracks;
}

// Saves fresh details for an album. Of an album with only hearted songs saved, only those are kept.
inline void update_album(const std::filesystem::path& root, std::vector<QobuzTrack> tracks, const FolderStructure& structure,
                         const std::vector<LibraryEntry>& saved) {
    keep_dropped_tracks(tracks, saved);
    std::vector<LibraryEntry> album;
    for (const auto& entry : saved)
        if (!tracks.empty() && entry.track.album_id == tracks.front().album_id) album.push_back(entry);
    if (!album.empty()) {
        const QobuzTrack known = one_album(album).front();
        mark_album(tracks, known.hearted, known.added_by_hand, known.hearted_song);
        if (known.hearted_song)
            std::erase_if(tracks, [&](const QobuzTrack& track) {
                return std::none_of(album.begin(), album.end(), [&](const LibraryEntry& entry) { return same_recording(track, entry.track); });
            });
    }
    save_album(root, tracks, structure, saved);
}

// Adds an album by hand, so that it stays when it is unhearted.
inline void add_album(const std::filesystem::path& root, std::vector<QobuzTrack> tracks, const FolderStructure& structure) {
    const auto saved = read_library(root);
    const bool hearted = !tracks.empty() && std::any_of(saved.begin(), saved.end(), [&](const LibraryEntry& entry) {
        return entry.track.album_id == tracks.front().album_id && entry.track.hearted && !entry.track.hearted_song;
    });
    keep_dropped_tracks(tracks, saved);
    mark_album(tracks, hearted, true);
    save_album(root, tracks, structure, saved);
}

using AlbumEntries = std::map<std::string, std::vector<LibraryEntry>>;

inline AlbumEntries saved_albums(const std::filesystem::path& root) {
    AlbumEntries albums;
    for (auto& entry : read_library(root)) albums[entry.track.album_id].push_back(std::move(entry));
    return albums;
}

// Returns how many tracks were removed. What cannot be deleted stays, and its album goes to `report`.
inline int remove_albums(const std::filesystem::path& root, const std::set<std::string>& album_ids,
                         const std::function<void(const std::string&, const char*)>& report) {
    int removed = 0;
    AlbumEntries albums;
    for (const auto& entry : read_library(root))
        if (album_ids.count(entry.track.album_id)) albums[entry.track.album_id].push_back(entry);
    for (const auto& [id, album] : albums) {
        std::string problem;
        for (const auto& entry : album) {
            try {
                remove_library_file(root, entry.path);
                ++removed;
            } catch (const std::exception& e) {
                problem = e.what();
            }
        }
        if (!problem.empty()) report(id, problem.c_str());
    }
    return removed;
}

// Moves the whole library, covers and all, to another place on the same drive.
inline void move_library(const std::filesystem::path& from, const std::filesystem::path& to, MovedFiles& moved) {
    namespace fs = std::filesystem;
    std::error_code error;
    if (fs::exists(to, error) && !fs::is_empty(to, error))
        throw std::runtime_error("There is a Qobuz folder in the new place already, so yours was not moved.");
    fs::remove(to, error);
    MovedFiles::Moves moves;
    for (const auto& entry : read_library(from)) moves.emplace_back(entry.path, to / entry.path.lexically_relative(from));
    fs::rename(from, to, error);
    if (error)
        throw std::runtime_error("Your Qobuz folder could not be moved: " + error.message() + ". You can move it yourself, to " + path_text(to) + ".");
    moved.add(moves);
}

struct SyncResult {
    int added = 0, removed = 0, failed = 0;  // albums
    int kept = 0;  // albums and songs no longer in the hearts, but withdrawn by Qobuz
    int songs_added = 0, songs_removed = 0;
};

// What became of hearts that were to be added to the library.
inline std::string library_text(const SyncResult& result, bool read_in_full = true) {
    std::string added;
    if (result.added) added = count_of((size_t)result.added, "album");
    if (result.songs_added) added += (added.empty() ? "" : " and ") + count_of((size_t)result.songs_added, "song");
    std::string text = !added.empty() ? "Added " + added + " to your library." : result.failed || !read_in_full ? "" : "Nothing new to add to your library.";
    if (result.failed) text += (text.empty() ? "" : " ") + std::to_string(result.failed) + " could not be added - see the console.";
    if (!read_in_full) text += (text.empty() ? "" : " ") + std::string("Qobuz could not be read in full, so something may be missing - see the console.");
    return text;
}

// What Qobuz lists for an album now, or nothing when the album is gone. Throws when that cannot be told.
using LookUpAlbum = std::function<std::optional<std::vector<QobuzTrack>>(const std::string&)>;

// Makes the hearted albums and songs match `hearts`. What was added by hand stays. Albums already saved are not fetched again.
// Qobuz may drop what it withdraws from the hearts, so anything that left them is looked up before it is removed.
// A hearted song is saved only when neither its album nor the same recording is in the library.
// `progress` is called before each lookup. A failing album goes to `report` and the rest carry on.
// Either may throw something of its own to stop the sync.
inline SyncResult sync_hearted(const std::filesystem::path& root, const Hearts& hearts, const FolderStructure& structure,
                               const LookUpAlbum& look_up, const std::function<void(size_t, size_t)>& progress,
                               const std::function<void(const std::string&, const char*)>& report) {
    SyncResult result;
    AlbumEntries saved = saved_albums(root);
    std::set<std::string> whole_albums, recordings;
    auto now_present = [&](const std::string& id, const std::vector<QobuzTrack>& tracks) {
        whole_albums.insert(id);
        for (const auto& track : tracks)
            if (!track.isrc.empty() && !track.unavailable) recordings.insert(track.isrc);
    };
    auto entries_of = [&](const std::string& id) {
        const auto found = saved.find(id);
        return found == saved.end() ? std::vector<LibraryEntry>{} : found->second;
    };
    auto attempt = [&](const std::string& id, auto&& work) {
        try {
            work();
            return true;
        } catch (const std::exception& e) {
            report(id, e.what());
            ++result.failed;
            return false;
        }
    };
    // Whether Qobuz still plays any of these tracks of one album. Marks them when it does not.
    auto still_offered = [&](const std::string& id, const std::vector<LibraryEntry>& entries) {
        auto playable = [](const LibraryEntry& entry) { return !entry.track.unavailable; };
        if (std::none_of(entries.begin(), entries.end(), playable)) return false;
        const auto now = look_up(id);
        const bool offered = now && std::any_of(entries.begin(), entries.end(), [&](const LibraryEntry& entry) {
            return std::any_of(now->begin(), now->end(), [&](const QobuzTrack& t) { return !t.unavailable && same_recording(t, entry.track); });
        });
        if (!offered) mark_availability(entries, now);
        return offered;
    };

    std::vector<std::string> leaving, missing;
    for (const auto& [id, entries] : saved) {
        auto tracks = one_album(entries);
        const QobuzTrack first = tracks.front();
        if (first.hearted_song) continue;
        const bool by_hand = !first.hearted || first.added_by_hand;
        const bool hearted = hearts.albums.count(id) || (first.hearted && !hearts.complete);
        if (!hearted && !by_hand) {
            leaving.push_back(id);
            continue;
        }
        now_present(id, tracks);
        if (hearted == first.hearted) continue;
        attempt(id, [&] {
            mark_album(tracks, hearted, by_hand);
            save_album(root, tracks, structure, entries);
        });
    }
    for (const auto& id : hearts.albums)
        if (!whole_albums.count(id)) missing.push_back(id);

    size_t position = 0;
    const size_t total = leaving.size() + missing.size();
    for (const auto& id : leaving) {
        progress(position++, total);
        const auto& entries = saved.at(id);
        bool offered = false;
        const bool done = attempt(id, [&] {
            offered = still_offered(id, entries);
            if (offered)
                for (const auto& entry : entries) remove_library_file(root, entry.path);
        });
        if (done && offered) {
            ++result.removed;
            // Another album can take its paths, so nothing may go by this list any more.
            saved.erase(id);
            continue;
        }
        // What Qobuz withdrew does not play, so it must not take the place of a song that does.
        now_present(id, offered || done ? std::vector<QobuzTrack>{} : one_album(entries));
        result.kept += done;
    }
    for (const auto& id : missing) {
        progress(position++, total);
        attempt(id, [&] {
            auto tracks = look_up(id);
            if (!tracks || tracks->empty()) throw std::runtime_error("Qobuz does not have this album.");
            keep_dropped_tracks(*tracks, entries_of(id));
            mark_album(*tracks, true, false);
            save_album(root, *tracks, structure, entries_of(id));
            now_present(id, *tracks);
            ++result.added;
        });
    }

    std::set<std::string> songs_before, songs_after;
    std::map<std::string, std::vector<QobuzTrack>> songs;  // by album
    auto want_song = [&](const QobuzTrack& song) {
        if (whole_albums.count(song.album_id) || songs_after.count(song.id)) return false;
        if (!song.isrc.empty() && !recordings.insert(song.isrc).second) return false;
        songs_after.insert(song.id);
        songs[song.album_id].push_back(song);
        return true;
    };
    if (!hearts.complete)
        for (const auto& [id, entries] : saved)
            for (const auto& entry : entries) {
                if (!entry.track.hearted_song || whole_albums.count(id)) continue;
                if (!songs_after.insert(entry.track.id).second) continue;
                songs[id].push_back(entry.track);
                if (!entry.track.isrc.empty() && !entry.track.unavailable) recordings.insert(entry.track.isrc);
            }
    auto is_saved = [&](const QobuzTrack& song) {
        const auto entries = entries_of(song.album_id);
        return std::any_of(entries.begin(), entries.end(), [&](const LibraryEntry& entry) { return entry.track.id == song.id; });
    };
    // One that plays goes first, so that its withdrawn release does not take its place. Then one that is here already.
    for (const bool unavailable : {false, true})
        for (const bool here : {true, false})
            for (const auto& song : hearts.songs)
                if (song.unavailable == unavailable && is_saved(song) == here) want_song(song);
    for (const auto& [id, entries] : saved)
        for (const auto& entry : entries) {
            // A song whose whole album arrived was not removed.
            if (!entry.track.hearted_song || whole_albums.count(id)) continue;
            songs_before.insert(entry.track.id);
            if (songs_after.count(entry.track.id)) continue;
            progress(position, std::max(position + 1, total));
            QobuzTrack song = entry.track;
            bool withdrawn = false;
            const bool done = attempt(id, [&] { withdrawn = !still_offered(id, {entry}); });
            if (withdrawn) song.unavailable = true;
            if (!done || withdrawn) result.kept += want_song(song) && withdrawn;
        }

    std::set<std::string> unsaved, unsaved_recordings;
    for (auto& [id, tracks] : songs)
        if (!attempt(id, [&] {
                mark_album(tracks, true, false, true);
                save_album(root, tracks, structure, entries_of(id));
            })) {
            for (const auto& track : tracks) {
                unsaved.insert(track.id);
                if (!track.isrc.empty()) unsaved_recordings.insert(track.isrc);
            }
            for (const auto& entry : entries_of(id)) songs_after.insert(entry.track.id);
        }
    for (const auto& [id, entries] : saved)
        if (entries.front().track.hearted_song && !whole_albums.count(id) && !songs.count(id)) {
            // A song stays while the release that replaces it could not be saved.
            if (std::any_of(entries.begin(), entries.end(), [&](const LibraryEntry& e) { return unsaved_recordings.count(e.track.isrc); })) {
                for (const auto& entry : entries) songs_after.insert(entry.track.id);
                continue;
            }
            if (!attempt(id, [&] {
                    for (const auto& entry : entries) remove_library_file(root, entry.path);
                }))
                for (const auto& entry : entries) songs_after.insert(entry.track.id);
        }
    for (const auto& id : songs_after) result.songs_added += !songs_before.count(id) && !unsaved.count(id);
    for (const auto& id : songs_before) result.songs_removed += !songs_after.count(id);
    return result;
}
