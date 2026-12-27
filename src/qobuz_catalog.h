// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Carl Kittelberger <icedream@icedream.pw>
// SPDX-FileCopyrightText: 2026 yasudaz <https://github.com/yasudaz>

// What the plugin knows about Qobuz, and the rules it follows. Free of Windows and foobar2000 headers so it can be tested natively.

#pragma once

#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <numeric>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// ---- What Qobuz sends ----

// One track. With an empty `id` it stands for the whole album, as in search results for albums.
struct QobuzTrack {
    std::string id, title, artist, artist_id, album, album_id;
    double duration       = 0.0;
    int    bit_depth      = 16;
    double sampling_rate  = 44.1;

    std::string album_artist, album_artist_id;
    std::string date;           // YYYY-MM-DD from release_date_original
    std::string genre;
    std::string label;
    std::string isrc;
    std::string copyright;
    std::string upc;
    std::string composer;
    std::string performers;     // with their roles, as Qobuz words it. Of an album, every credited artist
    std::string cover_url;      // HTTPS URL to album cover JPEG (600px)
    int         track_number  = 0;
    int         total_tracks  = 0;
    int         disc_number   = 1;
    int         total_discs   = 1;
    int         channels      = 2;
    double      rg_track_gain = 0.0;
    double      rg_track_peak = 1.0;
    bool        has_rg        = false;
    bool        unavailable   = false;  // Qobuz does not stream it, because it was withdrawn or is not out yet

    // Why the album is in the Qobuz library. One that is not hearted is there because it was added by hand.
    bool        hearted       = false;
    bool        added_by_hand = false;
    bool        hearted_song  = false;  // hearted by itself, so the rest of its album is not here

    bool operator==(const QobuzTrack&) const = default;
};

inline bool is_hires(const QobuzTrack& item) { return item.bit_depth > 16 || item.sampling_rate > 44.1; }

// What can be hearted.
enum class HeartKind { Album, Track, Artist };

// Which of the account's hearts go into the library.
struct HeartChoice {
    bool albums = false;
    bool artists = false;  // everything they released
    bool songs = false;
};

struct Hearts {
    std::set<std::string> albums;
    std::vector<QobuzTrack> songs;
    bool complete = false;  // only then does something absent mean it was unhearted
};

inline std::string jstr(const nlohmann::json& obj, const char* key) {
    auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) return {};
    return it->is_string() ? it->get<std::string>() : std::string{};
}

inline std::string jstr_nested(const nlohmann::json& obj, const char* outer, const char* inner) {
    auto it = obj.find(outer);
    if (it == obj.end() || it->is_null() || !it->is_object()) return {};
    return jstr(*it, inner);
}

inline int jint(const nlohmann::json& obj, const char* key, int def = 0) {
    auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) return def;
    if (it->is_number()) return it->get<int>();
    if (it->is_string()) {
        try { return std::stoi(it->get<std::string>()); } catch (...) {}
    }
    return def;
}

inline double jdbl(const nlohmann::json& obj, const char* key, double def = 0.0) {
    auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) return def;
    if (it->is_number()) return it->get<double>();
    if (it->is_string()) {
        try { return std::stod(it->get<std::string>()); } catch (...) {}
    }
    return def;
}

// Albums have text ids, tracks and artists have numbers.
inline std::string json_id(const nlohmann::json& item) {
    if (!item.is_object()) return {};
    auto id = item.find("id");
    if (id == item.end()) return {};
    return id->is_string() ? id->get<std::string>() : id->is_number() ? std::to_string(id->get<long long>()) : "";
}

inline std::string cover_url(const nlohmann::json& album) {
    auto image = album.find("image");
    if (image == album.end() || !image->is_object()) return {};
    for (const char* size : {"extralarge", "large", "small", "thumbnail"})
        if (std::string url = jstr(*image, size); !url.empty()) return url;
    return {};
}

inline std::string genre_of(const nlohmann::json& album) {
    std::string genre = jstr_nested(album, "genre", "name");
    if (const auto list = album.find("genres_list"); genre.empty() && list != album.end() && list->is_array() && !list->empty() && (*list)[0].is_string())
        genre = (*list)[0].get<std::string>();
    return genre;
}

// Fills in what an album says about each of its tracks. What the track says itself stays.
inline void read_album(const nlohmann::json& album, QobuzTrack& tr) {
    tr.album        = jstr(album, "title");
    tr.album_id     = jstr(album, "id");
    tr.album_artist = jstr_nested(album, "artist", "name");
    if (auto by = album.find("artist"); by != album.end()) tr.album_artist_id = json_id(*by);
    tr.genre        = genre_of(album);
    tr.label        = jstr_nested(album, "label", "name");
    tr.upc          = jstr(album, "upc");
    tr.total_tracks = jint(album, "tracks_count");
    tr.total_discs  = jint(album, "media_count", 1);
    tr.cover_url    = cover_url(album);
    if (tr.copyright.empty()) tr.copyright = jstr(album, "copyright");
    if (tr.date.empty())      tr.date      = jstr(album, "release_date_original");
}

inline QobuzTrack track_from_json(const nlohmann::json& t) {
    QobuzTrack tr;
    tr.id      = json_id(t);
    tr.title   = jstr(t, "title");
    if (const auto version = jstr(t, "version"); !version.empty()) tr.title += " (" + version + ")";
    for (const char* key : {"performer", "artist"}) {
        tr.artist = jstr_nested(t, key, "name");
        if (tr.artist.empty()) continue;
        tr.artist_id = json_id(t[key]);
        break;
    }
    tr.composer      = jstr_nested(t, "composer", "name");
    tr.performers    = jstr(t, "performers");
    tr.isrc          = jstr(t, "isrc");
    tr.copyright     = jstr(t, "copyright");
    tr.date          = jstr(t, "release_date_original");
    tr.duration      = jdbl(t, "duration");
    tr.bit_depth     = jint(t, "maximum_bit_depth", 16);
    tr.sampling_rate = jdbl(t, "maximum_sampling_rate", 44.1);
    tr.channels      = jint(t, "maximum_channel_count", 2);
    tr.track_number  = jint(t, "track_number");
    tr.disc_number   = jint(t, "media_number", 1);
    if (auto it = t.find("streamable"); it != t.end() && it->is_boolean()) tr.unavailable = !it->get<bool>();

    if (auto info = t.find("audio_info"); info != t.end() && info->is_object()) {
        if (auto gain = info->find("replaygain_track_gain"); gain != info->end() && !gain->is_null()) {
            tr.rg_track_gain = jdbl(*info, "replaygain_track_gain");
            tr.rg_track_peak = jdbl(*info, "replaygain_track_peak", 1.0);
            tr.has_rg = true;
        }
    }

    if (auto album = t.find("album"); album != t.end() && album->is_object()) read_album(*album, tr);
    return tr;
}

// The date is what a list can sort and filter by, so an album without one takes the day it came to Qobuz.
inline QobuzTrack album_from_json(const nlohmann::json& a) {
    QobuzTrack al;
    al.bit_depth     = jint(a, "maximum_bit_depth", 0);
    al.sampling_rate = jdbl(a, "maximum_sampling_rate", 0.0);
    al.channels      = jint(a, "maximum_channel_count", 2);
    al.duration      = jdbl(a, "duration");
    read_album(a, al);
    al.artist    = al.album_artist;
    al.artist_id = al.album_artist_id;
    if (auto artists = a.find("artists"); artists != a.end() && artists->is_array())
        for (const auto& artist : *artists)
            if (artist.is_object()) al.performers += jstr(artist, "name") + ' ';
    if (auto it = a.find("released_at"); al.date.empty() && it != a.end() && it->is_number()) {
        const std::chrono::sys_seconds released{std::chrono::seconds{it->get<long long>()}};
        const std::chrono::year_month_day day{std::chrono::floor<std::chrono::days>(released)};
        char text[32];
        std::snprintf(text, sizeof(text), "%04d-%02u-%02u", (int)day.year(), (unsigned)day.month(), (unsigned)day.day());
        al.date = text;
    }
    return al;
}

inline std::vector<QobuzTrack> tracks_of_album(nlohmann::json album) {
    std::vector<QobuzTrack> out;
    const auto tracks = album.find("tracks");
    if (tracks == album.end() || !tracks->is_object() || !tracks->contains("items")) return out;
    const nlohmann::json items = std::move((*tracks)["items"]);
    album.erase("tracks");
    for (nlohmann::json item : items) {
        if (json_id(item).empty()) continue;
        item["album"] = album;
        QobuzTrack track = track_from_json(item);
        if (track.artist.empty()) {
            track.artist = track.album_artist;
            track.artist_id = track.album_artist_id;
        }
        out.push_back(std::move(track));
    }
    return out;
}

// A track's number, with the disc in front when there are several. Empty when Qobuz gives none.
inline std::string place_on_album(const QobuzTrack& track) {
    if (track.track_number <= 0) return {};
    const std::string number = std::to_string(track.track_number);
    if (track.total_discs < 2) return number;
    return std::to_string(track.disc_number) + (number.size() < 2 ? "-0" : "-") + number;
}

struct QobuzList {
    std::vector<nlohmann::json> items;
    int total = 0;  // matches Qobuz reports
    int fetched = 0;
    bool complete = false;
};

// Collects the items listed under `key` through fetch(offset, count), until there are `limit` or every match has arrived.
// fetch returns Qobuz's reply for one page, or null to give up. The next offset follows what actually came back,
// because the server may cap a page below the count asked for.
template <class Fetch>
QobuzList read_list(const char* key, int limit, Fetch&& fetch) {
    constexpr int max_page = 500;
    QobuzList out;
    while (out.fetched < limit) {
        const nlohmann::json reply = fetch(out.fetched, std::min(max_page, limit - out.fetched));
        if (reply.is_null()) return out;
        const auto list = reply.find(key);
        if (list == reply.end() || !list->is_object() || !list->contains("items") || !(*list)["items"].is_array() ||
            !list->contains("total") || !(*list)["total"].is_number())
            throw std::runtime_error("Qobuz did not return the list that was asked for.");
        const auto& page = (*list)["items"];
        for (const auto& item : page)
            if (!json_id(item).empty()) out.items.push_back(item);
        out.total = jint(*list, "total");
        out.fetched += (int)page.size();
        if (page.empty() || out.fetched >= out.total) break;
    }
    out.complete = out.fetched >= out.total && (int)out.items.size() == out.fetched;
    return out;
}

inline constexpr int no_limit = std::numeric_limits<int>::max();

// Adds everything these artists released. artist(id, offset, count) returns Qobuz's reply, or null for one that cannot
// be fetched, which leaves the result incomplete.
template <class Artist>
void add_releases(Hearts& out, const std::set<std::string>& artists, Artist&& artist) {
    for (const auto& id : artists) {
        const QobuzList releases = read_list("albums", no_limit, [&](int offset, int count) { return artist(id, offset, count); });
        out.complete &= releases.complete;
        // Qobuz also lists releases by others that the artist only guests on.
        for (const auto& album : releases.items)
            if (auto by = album.find("artist"); by != album.end() && json_id(*by) == id) out.albums.insert(json_id(album));
    }
}

// favourites(type, offset, count) returns Qobuz's reply, `artist` is as in add_releases.
template <class Favourites, class Artist>
Hearts read_hearts(const HeartChoice& choice, Favourites&& favourites, Artist&& artist) {
    Hearts out{ .complete = true };
    auto hearted = [&](const char* type) {
        QobuzList list = read_list(type, no_limit, [&](int offset, int count) { return favourites(std::string(type), offset, count); });
        out.complete &= list.complete;
        return std::move(list.items);
    };

    if (choice.albums)
        for (const auto& album : hearted("albums")) out.albums.insert(json_id(album));
    if (choice.artists) {
        std::set<std::string> ids;
        for (const auto& person : hearted("artists"))
            ids.insert(json_id(person));
        add_releases(out, ids, artist);
    }
    if (choice.songs)
        for (const auto& item : hearted("tracks")) {
            QobuzTrack track = track_from_json(item);
            if (track.album_id.empty()) out.complete = false;
            else out.songs.push_back(std::move(track));
        }
    return out;
}

// Qobuz builds a radio from a track, album or artist, and links to it as /track/<id>/radio.
// Without this check it would pass for that one track or album.
inline bool is_radio_link(std::string_view url) {
    url = url.substr(0, url.find_first_of("?#"));
    auto skip = [&](std::string_view prefix) {
        if (url.substr(0, prefix.size()) != prefix) return false;
        url.remove_prefix(prefix.size());
        return true;
    };
    if (!skip("https://play.qobuz.com/") && !skip("https://open.qobuz.com/") && !skip("https://www.qobuz.com/")) return false;
    if (!skip("track/") && !skip("album/") && !skip("artist/")) return false;
    const size_t id_end = url.find('/');
    if (id_end == std::string_view::npos) return false;
    url.remove_prefix(id_end);
    return url == "/radio" || url.substr(0, 7) == "/radio/";
}

// A request as the log may show it. People paste logs in public, so only details known to be harmless are kept.
inline std::string loggable_url(std::string_view url) {
    constexpr std::string_view api = "/api.json/0.2/";
    static constexpr std::array<std::string_view, 11> harmless = {"track_id", "album_id", "artist_id", "playlist_id", "format_id", "intent",
                                                                  "query",    "type",     "limit",     "offset",      "extra"};
    if (const size_t scheme = url.find("://"); scheme != std::string_view::npos) url.remove_prefix(scheme + 3);
    const size_t mark = url.find('?');
    std::string_view query = mark == std::string_view::npos ? std::string_view{} : url.substr(mark + 1);
    url = url.substr(0, mark);
    const size_t call = url.find(api);
    if (call == std::string_view::npos) return std::string(url);

    std::string out(url.substr(call + api.size()));
    char separator = '?';
    while (!query.empty()) {
        const size_t end = query.find('&');
        const std::string_view field = query.substr(0, end);
        query = end == std::string_view::npos ? std::string_view{} : query.substr(end + 1);
        if (std::find(harmless.begin(), harmless.end(), field.substr(0, field.find('='))) == harmless.end()) continue;
        out += separator;
        out += field;
        separator = '&';
    }
    return out;
}

// A request that failed, as the user reads it.
inline std::string request_problem(long status, const std::string& body) {
    if (status == 401) return "Your Qobuz token has expired. Paste a new one in Preferences > Tools > Qobuz.";
    return "HTTP " + std::to_string(status) + ": " + (body.size() > 300 ? body.substr(0, 300) + "..." : body);
}

inline std::string count_of(size_t n, const std::string& noun, const std::string& plural = "") {
    return std::to_string(n) + " " + (n == 1 ? noun : plural.empty() ? noun + "s" : plural);
}

// ---- Searching and filtering ----

enum class QualityFilter { Any, Cd, Bit24, Khz96, Khz192 };

// What to look up on Qobuz.
struct SearchTerms {
    std::string keywords, artist, title, label;
};

// What to keep of the results already loaded.
struct ResultFilter {
    std::string text, genre, label;
    int year_from = 0, year_to = 0;  // 0 = open-ended
    QualityFilter quality = QualityFilter::Any;

    bool operator==(const ResultFilter&) const = default;
};

// Lowercases and strips accents from UTF-8 Latin text, so "bjork" finds "Björk".
// Every other script passes through unchanged.
inline std::string fold_text(std::string_view text) {
    // Base letters for U+00C0..U+017F. '*' marks a character with no single base letter.
    static constexpr std::string_view base =
        "aaaaaa*ceeeeiiii*nooooo*ouuuuy**"
        "aaaaaa*ceeeeiiii*nooooo*ouuuuy*y"
        "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii**jjkkkllllllllll"
        "nnnnnnnnnoooooo**rrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
    static_assert(base.size() == 0x180 - 0xC0);

    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        const auto c = (unsigned char)text[i];
        if (c >= 'A' && c <= 'Z') {
            out += (char)(c + 32);
        } else if (c >= 0xC3 && c <= 0xC5 && i + 1 < text.size()) {
            const auto next = (unsigned char)text[++i];
            const int code = ((c & 0x1F) << 6) | (next & 0x3F);
            if (base[code - 0xC0] != '*') {
                out += base[code - 0xC0];
            } else {
                const bool upper_latin1 = code < 0xDF && code != 0xD7;
                out += (char)c;
                out += (char)(upper_latin1 ? next + 0x20 : code >= 0x100 ? next | 1 : next);
            }
        } else {
            out += (char)c;
        }
    }
    return out;
}

inline std::vector<std::string> folded_words(std::string_view text) {
    std::vector<std::string> words;
    std::string word;
    for (char c : fold_text(text) + ' ') {
        if (c != ' ' && c != '\t') {
            word += c;
        } else if (!word.empty()) {
            words.push_back(std::move(word));
            word.clear();
        }
    }
    return words;
}

inline bool has_words(std::string_view field, const std::vector<std::string>& words) {
    if (words.empty()) return true;
    const std::string folded = fold_text(field);
    return std::all_of(words.begin(), words.end(),
                       [&](const std::string& w) { return folded.find(w) != std::string::npos; });
}

// Every name an artist filter may match. Only an album lists the artists it credits.
inline std::string artists_of(const QobuzTrack& item) { return item.id.empty() ? item.artist + ' ' + item.performers : item.artist; }

inline int year_of(const QobuzTrack& item) { return std::atoi(item.date.c_str()); }

inline bool matches_quality(QualityFilter wanted, int bit_depth, double sampling_rate) {
    switch (wanted) {
    case QualityFilter::Any:    return true;
    case QualityFilter::Cd:     return bit_depth == 16;
    case QualityFilter::Bit24:  return bit_depth >= 24;
    case QualityFilter::Khz96:  return bit_depth >= 24 && sampling_rate >= 96;
    case QualityFilter::Khz192: return bit_depth >= 24 && sampling_rate >= 192;
    }
    return true;
}

inline std::vector<QobuzTrack> filter_results(const std::vector<QobuzTrack>& items, const ResultFilter& filter) {
    const auto text = folded_words(filter.text), genre = folded_words(filter.genre), label = folded_words(filter.label);
    // Shorter numbers are a year still being typed.
    auto is_year = [](int y) { return y >= 1000; };

    std::vector<QobuzTrack> kept;
    std::copy_if(items.begin(), items.end(), std::back_inserter(kept), [&](const QobuzTrack& item) {
        const int year = year_of(item);
        if (is_year(filter.year_from) && year < filter.year_from) return false;
        if (is_year(filter.year_to) && (year == 0 || year > filter.year_to)) return false;
        if (!matches_quality(filter.quality, item.bit_depth, item.sampling_rate)) return false;
        if (!has_words(item.genre, genre) || !has_words(item.label, label)) return false;
        return text.empty() || has_words(item.title + ' ' + artists_of(item) + ' ' + item.album, text);
    });
    return kept;
}

struct SearchField {
    const std::string& text;
    const char* tag;
};

inline std::vector<SearchField> filled_fields(const SearchTerms& terms) {
    std::vector<SearchField> filled;
    for (const SearchField& field : {SearchField{terms.keywords, ""}, SearchField{terms.artist, " #ByMainArtist"},
                                     SearchField{terms.title, " #ByReleaseName"}, SearchField{terms.label, " #ByLabel"}})
        if (field.text.find_first_not_of(" \t") != std::string::npos) filled.push_back(field);
    return filled;
}

// Qobuz applies a field tag to the whole query, so several fields can only go as plain words.
inline std::string search_query(const SearchTerms& terms) {
    const auto fields = filled_fields(terms);
    if (fields.size() == 1) return fields[0].text + fields[0].tag;
    std::string query;
    for (const auto& field : fields) {
        if (!query.empty()) query += ' ';
        query += field.text;
    }
    return query;
}

// Drops results where a plain-word search matched the wrong field. A lone field was already matched by Qobuz,
// which tolerates spellings this cannot ("pink" for "P!nk").
inline std::vector<QobuzTrack> matching_results(std::vector<QobuzTrack> items, const SearchTerms& terms) {
    if (filled_fields(terms).size() < 2) return items;
    const auto artist = folded_words(terms.artist), title = folded_words(terms.title), label = folded_words(terms.label);
    std::erase_if(items, [&](const QobuzTrack& item) {
        return !has_words(artists_of(item), artist) || !has_words(item.id.empty() ? item.album : item.title, title) || !has_words(item.label, label);
    });
    return items;
}

// ---- Actions. Every button and menu takes its names and its choice of actions from here ----

enum class Action {
    add_to_playlist, play_now, add_to_library,
    heart_track, heart_album, heart_artist,
    track_properties, album_properties, show_art, open_web,
    remove_from_library, update_from_qobuz, get_new_releases,
};

enum class Needs {
    track, album, artist, track_or_album,
    saved_files,  // so only foobar2000's own menu, where files are selected, has it
};

struct ActionInfo {
    Action action;
    int group;  // menus draw a line between groups
    Needs needs;
    bool several;  // makes sense for more than one item at once
    const char* name;
    const char* description;
};

// In the order menus show them.
inline constexpr ActionInfo action_list[] = {
    {Action::add_to_playlist,  0, Needs::track_or_album, true,  "Add to Playlist",      "Adds the track, or every track of the album, to the current playlist."},
    {Action::play_now,         0, Needs::track_or_album, true,  "Play Now",             "Adds the track or album to the current playlist and plays it."},
    {Action::add_to_library,   0, Needs::album,          true,  "Add Album to Library", "Saves the album in your Qobuz library folder."},
    {Action::heart_track,      1, Needs::track,          true,  "Heart Track",          "Hearts the track on your Qobuz account."},
    {Action::heart_album,      1, Needs::album,          true,  "Heart Album",          "Hearts the album on your Qobuz account."},
    {Action::heart_artist,     1, Needs::artist,         true,  "Heart Artist",         "Hearts the artist on your Qobuz account."},
    {Action::track_properties, 2, Needs::track,          false, "Track Properties...",  "Shows what Qobuz knows about the track."},
    {Action::album_properties, 2, Needs::album,          false, "Album Properties...",  "Shows what Qobuz knows about the album."},
    {Action::show_art,         2, Needs::album,          false, "Show Album Art",       "Shows the album cover."},
    {Action::open_web,         2, Needs::track_or_album, false, "Open in Web",          "Opens the track or album on the Qobuz website."},
    {Action::remove_from_library, 3, Needs::saved_files, true, "Remove from Qobuz Library",
     "Deletes the .qobuz files of the selected albums. Asks first, and unhearts them on Qobuz if the next sync would bring them back."},
    {Action::update_from_qobuz, 3, Needs::saved_files,   true, "Update from Qobuz",
     "Downloads details of the selected albums again and marks tracks that no longer play."},
    {Action::get_new_releases, 3, Needs::saved_files,    true, "Get New Releases by This Artist",
     "Adds releases you do not have yet by the selected artists."},
};

inline const ActionInfo& action_info(Action action) {
    for (const auto& info : action_list)
        if (info.action == action) return info;
    return action_list[0];
}

inline bool applies(Action action, const QobuzTrack& item) {
    const bool track = !item.id.empty(), album = !item.album_id.empty();
    switch (action_info(action).needs) {
    case Needs::track:  return track;
    case Needs::album:  return album;
    case Needs::artist: return !item.artist_id.empty();
    case Needs::track_or_album: return track || album;
    case Needs::saved_files: return false;
    }
    return false;
}

inline std::vector<Action> actions_for(const QobuzTrack& item) {
    std::vector<Action> actions;
    for (const auto& info : action_list)
        if (applies(info.action, item)) actions.push_back(info.action);
    return actions;
}

inline std::string web_address(const QobuzTrack& item) {
    return "https://open.qobuz.com/" + (item.id.empty() ? "album/" + item.album_id : "track/" + item.id);
}

inline const char* noun_of(HeartKind kind) { return kind == HeartKind::Album ? "album" : kind == HeartKind::Track ? "track" : "artist"; }

struct HeartTargets {
    std::map<std::string, std::string> names;  // by Qobuz id
    size_t unknown = 0;  // items without the id this needs
};

inline HeartTargets heart_targets(HeartKind kind, const std::vector<QobuzTrack>& items) {
    HeartTargets targets;
    for (const auto& item : items) {
        const std::string id = kind == HeartKind::Album ? item.album_id : kind == HeartKind::Artist ? item.artist_id : item.id;
        if (id.empty()) ++targets.unknown;
        else targets.names[id] = kind == HeartKind::Album ? item.album : kind == HeartKind::Artist ? item.artist : item.title;
    }
    return targets;
}

// `done` counts what Qobuz took before `problem`, which is empty when all went well.
inline std::string heart_result(HeartKind kind, const HeartTargets& targets, size_t done, const std::string& problem) {
    const std::string noun = noun_of(kind), why = "Qobuz does not say who the " + noun + " is.";
    const size_t total = targets.names.size();
    if (!total) return "Nothing hearted. " + why;
    const std::string what = total == 1 ? "the " + noun + " " + targets.names.begin()->second : count_of(total, noun);
    if (!done) return "Could not heart " + what + " on Qobuz: " + problem;
    std::string text = problem.empty() ? "Hearted " + what + " on Qobuz."
                                       : "Hearted " + std::to_string(done) + " of " + what + " on Qobuz, then stopped: " + problem;
    if (targets.unknown) text += " " + count_of(targets.unknown, "selected item was", "selected items were") + " left out, because " + why;
    return text;
}

// ---- Play reports, in the form Qobuz's web player uses. Sending is up to the caller ----

// What Qobuz said about the stream it handed out.
struct StreamInfo {
    std::string track_id;
    int format_id = 0;
    std::string token;  // names this stream in the report on how long it was played
    std::string account;  // that asked for the stream, and the only one that may report it
};

// One track being played. Positions are in seconds.
struct Listen {
    StreamInfo stream;
    long long started_ms = 0;  // since 1970, UTC
    double length = 0;
    bool wanted = false;  // whether its length was to be reported when it started

    Listen(StreamInfo info, long long started, double track_length, bool report_length)
        : stream(std::move(info)), started_ms(started), length(track_length), wanted(report_length) {}

    void moved(double position) {
        m_heard += (std::max)(0.0, position - m_position);
        m_position = position;
    }
    void seeked(double position) { m_position = position; }
    int heard() const { return (int)(length > 0 ? (std::min)(m_heard, length) : m_heard); }

    // True once, when enough was heard to count as a play. The rule is Last.fm's: half the track or 4 minutes.
    bool take_played() {
        constexpr double enough = 4 * 60;
        if (m_played || m_heard < (length > 0 ? (std::min)(length / 2, enough) : enough)) return false;
        return m_played = true;
    }

private:
    double m_position = 0, m_heard = 0;
    bool m_played = false;
};

inline std::string utc_text(long long ms) {
    using namespace std::chrono;
    const sys_time<milliseconds> time{milliseconds{ms}};
    const auto day = floor<days>(time);
    const year_month_day date{day};
    const hh_mm_ss clock{time - day};
    char text[32];
    std::snprintf(text, sizeof(text), "%04d-%02u-%02uT%02d:%02d:%02d.%03dZ", (int)date.year(), (unsigned)date.month(), (unsigned)date.day(),
                  (int)clock.hours().count(), (int)clock.minutes().count(), (int)clock.seconds().count(), (int)clock.subseconds().count());
    return text;
}

inline nlohmann::json play_report(const StreamInfo& stream, long long started_ms) {
    return {{"track_id", std::stoll(stream.track_id)}, {"date", started_ms / 1000}, {"format_id", stream.format_id}};
}

inline nlohmann::json with_user(nlohmann::json plays, long long user_id) {
    for (auto& play : plays) play["user_id"] = user_id;
    return plays;
}

// Nothing when it was not wanted, nothing was heard, or Qobuz gave no token.
inline std::optional<nlohmann::json> length_report(const Listen& listen) {
    if (!listen.wanted || listen.heard() <= 0 || listen.stream.token.empty()) return std::nullopt;
    return nlohmann::json{{"blob", listen.stream.token},
                          {"track_context_uuid", ""},
                          {"start_stream", utc_text(listen.started_ms)},
                          {"online", true},
                          {"local", false},
                          {"duration", listen.heard()}};
}

enum class ReportAnswer {
    accepted,
    refused,  // at least one of them, and it would be refused again
    none,     // Qobuz could not be reached, or could not answer
};

// Reports Qobuz has not taken yet, oldest first. All belong to one account.
class ReportQueue {
public:
    static constexpr size_t max_size = 500, batch = 50;

    ReportQueue() = default;
    explicit ReportQueue(std::string_view text) {
        auto saved = nlohmann::json::parse(text, nullptr, false);
        if (!saved.is_object() || !saved.contains("account") || !saved["account"].is_string() || !saved.contains("reports") || !saved["reports"].is_array())
            return;
        m_account = saved["account"];
        m_reports = std::move(saved["reports"]);
    }

    std::string text() const { return m_reports.empty() ? "" : nlohmann::json{{"account", m_account}, {"reports", m_reports}}.dump(); }
    size_t size() const { return m_reports.size(); }

    // Drops what waits for any other account.
    void use(const std::string& account) {
        if (account == m_account) return;
        *this = ReportQueue();
        m_account = account;
    }

    void add(nlohmann::json report) {
        m_reports.push_back(std::move(report));
        if (size() > max_size) m_reports.erase(m_reports.begin(), m_reports.begin() + (std::ptrdiff_t)(size() - max_size));
    }
    nlohmann::json next(size_t most = batch) const {
        nlohmann::json reports = nlohmann::json::array();
        for (size_t i = 0; i < (std::min)(size(), m_one_by_one ? 1 : most); ++i) reports.push_back(m_reports[i]);
        return reports;
    }
    // Qobuz refuses a batch as a whole, so its reports then go one by one until the bad one shows.
    void answered(const nlohmann::json& reports, ReportAnswer answer) {
        if (answer == ReportAnswer::none) return;
        if (answer == ReportAnswer::refused && reports.size() > 1) {
            m_one_by_one = reports.size();
            return;
        }
        if (m_one_by_one) m_one_by_one -= (std::min)(m_one_by_one, reports.size());
        nlohmann::json left = nlohmann::json::array();
        for (auto& report : m_reports)
            if (std::find(reports.begin(), reports.end(), report) == reports.end()) left.push_back(std::move(report));
        m_reports = std::move(left);
    }

private:
    std::string m_account;
    nlohmann::json m_reports = nlohmann::json::array();
    size_t m_one_by_one = 0;  // how many still go alone
};

// ---- Answers kept for a while, and tracks that fail to play ----

// Values that are asked for again and again, kept for a while.
template <class Value>
class ShortMemory {
public:
    using Time = std::chrono::steady_clock::time_point;
    static constexpr auto kept = std::chrono::minutes(5);

    void keep(const std::string& key, Value value, Time now) {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::erase_if(m_values, [&](const auto& entry) { return now - entry.second.since >= kept; });
        m_values.insert_or_assign(key, Kept{std::move(value), now});
    }
    std::optional<Value> find(const std::string& key, Time now) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto found = m_values.find(key);
        if (found == m_values.end() || now - found->second.since >= kept) return std::nullopt;
        return found->second.value;
    }
    void forget(const std::string& key) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_values.erase(key);
    }

private:
    struct Kept {
        Value value;
        Time since;
    };
    mutable std::mutex m_mutex;
    std::map<std::string, Kept> m_values;
};

// Whether an answer to a request for a stream is about the track. Qobuz answers 400 to a wrong app secret, whatever the track.
inline bool refuses_track(long status) { return status == 403 || status == 404; }

// Tells when playback only goes round in tracks that fail. With Repeat on, foobar2000 would try them forever.
class PlaybackFailures {
public:
    using Time = std::chrono::steady_clock::time_point;

    // The user started playback.
    void begin() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_failed.clear();
        m_heard.reset();
    }
    // Called every second while something can be heard. That a track started is no sign of it: foobar2000 says so of
    // one that fails to open as well.
    void heard(Time now) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_failed.clear();
        m_heard = now;
    }
    // True when playback should stop.
    bool failed(const std::string& track, Time now) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_failed.insert(track).second) return false;
        // The next track is opened before the current one ends, which must not be cut short.
        if (m_heard && now - *m_heard < std::chrono::seconds(3)) return false;
        m_failed.clear();
        return true;
    }

private:
    std::mutex m_mutex;
    std::set<std::string> m_failed;  // since something last played
    std::optional<Time> m_heard;
};

// ---- How windows fit their contents: column widths and wrapping rows ----

// Scales column widths in proportion so together they fill exactly `total`.
inline std::vector<int> fit_columns(std::vector<int> widths, int total) {
    if (widths.empty() || total <= 0) return widths;
    long long sum = std::accumulate(widths.begin(), widths.end(), 0LL);
    if (sum == 0) {
        widths.assign(widths.size(), 1);
        sum = (long long)widths.size();
    }
    long long before = 0;
    int used = 0;
    for (int& width : widths) {
        before += width;
        const int edge = (int)(before * total / sum);
        width = edge - used;
        used = edge;
    }
    return widths;
}

struct FlowItem {
    int width;    // narrowest useful width
    int stretch;  // share of the row's spare width, 0 to stay at `width`
};

struct FlowCell {
    int row, x, width;
    bool operator==(const FlowCell&) const = default;
};

// Lays items left to right, starting a new row when the next one no longer fits.
inline std::vector<FlowCell> flow(const std::vector<FlowItem>& items, int total, int gap) {
    std::vector<FlowCell> cells;
    int row = 0;
    for (size_t first = 0; first < items.size(); ++row) {
        size_t end = first;
        int used = 0, stretch = 0;
        while (end < items.size()) {
            const int needed = std::min(items[end].width, total) + (end > first ? gap : 0);
            if (end > first && used + needed > total) break;
            used += needed;
            stretch += items[end].stretch;
            ++end;
        }
        int spare = std::max(0, total - used), x = 0;
        for (; first < end; ++first) {
            int width = std::min(items[first].width, total);
            if (items[first].stretch > 0) {
                const int share = spare * items[first].stretch / stretch;
                width += share;
                spare -= share;
                stretch -= items[first].stretch;
            }
            cells.push_back({row, x, width});
            x += width + gap;
        }
    }
    return cells;
}
