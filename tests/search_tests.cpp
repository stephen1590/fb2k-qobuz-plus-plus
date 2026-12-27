// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "library_store.h"
#include "qobuz_catalog.h"

#include <filesystem>
#include <fstream>
#include <numeric>
#include <optional>
#include <set>
#include <utility>
#include <vector>

using nlohmann::json;

namespace {

QobuzTrack album(std::string title, std::string artist, int year = 2000, int depth = 16, double rate = 44.1) {
    QobuzTrack a;
    a.album = std::move(title);
    a.artist = std::move(artist);
    if (year) a.date = std::to_string(year) + "-01-01";
    a.bit_depth = depth;
    a.sampling_rate = rate;
    return a;
}

std::vector<std::string> titles(const std::vector<QobuzTrack>& albums, const ResultFilter& f) {
    std::vector<std::string> out;
    for (const auto& a : filter_results(albums, f)) out.push_back(a.album);
    return out;
}

using Titles = std::vector<std::string>;

}  // namespace

TEST_CASE("an album without a release date takes the day it came to Qobuz") {
    CHECK(album_from_json(json{{"release_date_original", "1959-08-17"}, {"released_at", 1703980800}}).date == "1959-08-17");
    // 2023-12-31 00:00 UTC
    CHECK(album_from_json(json{{"released_at", 1703980800}}).date == "2023-12-31");
    // 1959-08-17, before the epoch
    CHECK(album_from_json(json{{"released_at", -327456000}}).date == "1959-08-17");
    CHECK(year_of(album_from_json(json::object())) == 0);
}

TEST_CASE("albums and tracks carry genre and label") {
    const json record = {{"genre", {{"name", "Jazz"}}}, {"label", {{"name", "Blue Note"}}}};
    const auto a = album_from_json(record);
    CHECK(a.genre == "Jazz");
    CHECK(a.label == "Blue Note");
    const auto t = track_from_json(json{{"title", "So What"}, {"album", record}});
    CHECK(t.genre == "Jazz");
    CHECK(t.label == "Blue Note");
    CHECK(album_from_json(json{{"genre", nullptr}}).genre.empty());
}

TEST_CASE("paging") {
    std::vector<std::pair<int, int>> asked;
    auto server = [&](int total, int cap) {
        return [&asked, total, cap](int offset, int count) {
            asked.push_back({offset, count});
            json items = json::array();
            for (int i = 0; i < std::min({count, cap, total - offset}); ++i) items.push_back({{"id", offset + i + 1}});
            return json{{"albums", {{"items", items}, {"total", total}}}};
        };
    };
    using Asked = std::vector<std::pair<int, int>>;

    SUBCASE("continues until everything is fetched") {
        const auto list = read_list("albums", 10000, server(1200, 500));
        CHECK(list.items.size() == 1200);
        CHECK(list.total == 1200);
        CHECK(list.complete);
        CHECK(asked == Asked{{0, 500}, {500, 500}, {1000, 500}});
    }
    SUBCASE("stops at the limit") {
        const auto list = read_list("albums", 700, server(5000, 500));
        CHECK(list.total == 5000);
        CHECK(list.fetched == 700);
        CHECK_FALSE(list.complete);
        CHECK(asked == Asked{{0, 500}, {500, 200}});
    }
    SUBCASE("follows the page size the server really uses") {
        read_list("albums", 250, server(5000, 100));
        CHECK(asked == Asked{{0, 250}, {100, 150}, {200, 50}});
    }
    SUBCASE("stops on an empty page even when the total promises more") {
        const auto list = read_list("albums", 10000, [&](int offset, int) {
            asked.push_back({offset, 0});
            return json{{"albums", {{"items", offset ? json::array() : json{{{"id", 1}}}}, {"total", 9000}}}};
        });
        CHECK(asked.size() == 2);
        CHECK_FALSE(list.complete);
    }
}

TEST_CASE("the tracks of an album know what only the album says") {
    const auto tracks = tracks_of_album(json::parse(R"({"id":"a","title":"Album","artist":{"id":7,"name":"Band"},"genre":{"name":"Jazz"},
        "tracks_count":2,"media_count":1,"copyright":"1959","release_date_original":"1959-08-17","image":{"large":"l.jpg"},
        "tracks":{"items":[{"id":1,"title":"One"},null,{"id":2,"title":"Two","performer":{"id":9,"name":"Guest"},"copyright":"2000"}]}})"));
    REQUIRE(tracks.size() == 2);
    CHECK(tracks[0].album_id == "a");
    CHECK(tracks[0].album == "Album");
    CHECK(tracks[0].artist == "Band");
    CHECK(tracks[0].artist_id == "7");
    CHECK(tracks[0].total_tracks == 2);
    CHECK(tracks[0].genre == "Jazz");
    CHECK(tracks[0].date == "1959-08-17");
    CHECK(tracks[0].cover_url == "l.jpg");
    CHECK(tracks[0].copyright == "1959");
    CHECK(tracks[1].artist == "Guest");
    CHECK(tracks[1].album_artist == "Band");
    CHECK(tracks[1].copyright == "2000");
    CHECK(tracks_of_album(json::object()).empty());
}

TEST_CASE("an empty filter keeps everything in order") {
    CHECK(titles({album("B", "x"), album("A", "y")}, {}) == Titles{"B", "A"});
}

TEST_CASE("the text box matches title or artist, ignoring case, accents and word order") {
    const std::vector<QobuzTrack> albums = {album("Homogenic", "Björk"), album("Kind of Blue", "Miles Davis")};
    ResultFilter f;
    f.text = "bjork";
    CHECK(titles(albums, f) == Titles{"Homogenic"});
    f.text = "BJÖRK";
    CHECK(titles(albums, f) == Titles{"Homogenic"});
    f.text = " blue  miles ";
    CHECK(titles(albums, f) == Titles{"Kind of Blue"});
    f.text = "miles homogenic";
    CHECK(titles(albums, f).empty());
}

TEST_CASE("letters outside Latin still match themselves") {
    ResultFilter f;
    f.text = "夜";
    CHECK(titles({album("夜に駆ける", "YOASOBI"), album("Night", "x")}, f) == Titles{"夜に駆ける"});
    f.text = "ÆON";
    CHECK(titles({album("æon", "x")}, f) == Titles{"æon"});
}

TEST_CASE("filters combine") {
    auto a = album("One", "X", 1999);
    a.genre = "Trance";
    a.label = "Black Hole";
    auto b = a;
    b.album = "Two";
    b.label = "Armada";
    ResultFilter f;
    f.genre = "trance";
    CHECK(titles({a, b}, f) == Titles{"One", "Two"});
    f.label = "armada";
    CHECK(titles({a, b}, f) == Titles{"Two"});
}

TEST_CASE("year range") {
    const std::vector<QobuzTrack> albums = {album("old", "x", 1990), album("mid", "x", 2005), album("new", "x", 2020),
                                            album("undated", "x", 0)};
    ResultFilter f;
    f.year_from = 2005;
    CHECK(titles(albums, f) == Titles{"mid", "new"});
    f.year_to = 2005;
    CHECK(titles(albums, f) == Titles{"mid"});
    f.year_from = 0;
    CHECK(titles(albums, f) == Titles{"old", "mid"});
    // A year still being typed must not blank the list.
    f.year_to = 20;
    CHECK(titles(albums, f).size() == 4);
}

TEST_CASE("quality") {
    const std::vector<QobuzTrack> albums = {album("cd", "x", 2000, 16, 44.1), album("24/44", "x", 2000, 24, 44.1),
                                            album("24/96", "x", 2000, 24, 96), album("24/192", "x", 2000, 24, 192),
                                            album("unknown", "x", 2000, 0, 0)};
    ResultFilter f;
    f.quality = QualityFilter::Cd;
    CHECK(titles(albums, f) == Titles{"cd"});
    f.quality = QualityFilter::Bit24;
    CHECK(titles(albums, f) == Titles{"24/44", "24/96", "24/192"});
    f.quality = QualityFilter::Khz96;
    CHECK(titles(albums, f) == Titles{"24/96", "24/192"});
    f.quality = QualityFilter::Khz192;
    CHECK(titles(albums, f) == Titles{"24/192"});
}

TEST_CASE("tracks filter on title, album and date") {
    QobuzTrack t;
    t.title = "So What";
    t.album = "Kind of Blue";
    t.date = "1959-08-17";
    ResultFilter f;
    f.text = "what blue";
    f.year_from = f.year_to = 1959;
    CHECK(filter_results(std::vector{t}, f).size() == 1);
    f.year_from = 1960;
    CHECK(filter_results(std::vector{t}, f).empty());
}

TEST_CASE("collaborators count as artists") {
    const auto a = album_from_json(json{{"title", "Pure Trance XI"},
                                        {"artist", {{"name", "Orkidea"}}},
                                        {"artists", {{{"name", "Orkidea"}}, {{"name", "Solarstone"}}}}});
    ResultFilter f;
    f.text = "solarstone";
    CHECK(titles({a}, f) == Titles{"Pure Trance XI"});
    CHECK(a.artist == "Orkidea");
}

TEST_CASE("one search field alone uses Qobuz's own field search") {
    CHECK(search_query({"coltrane", "", "", ""}) == "coltrane");
    CHECK(search_query({"", "Miles Davis", "", ""}) == "Miles Davis #ByMainArtist");
    CHECK(search_query({"", "", "Kind of Blue", ""}) == "Kind of Blue #ByReleaseName");
    CHECK(search_query({"", "", "", "Blue Note"}) == "Blue Note #ByLabel");
    CHECK(search_query({" ", "", "", ""}).empty());
}

TEST_CASE("several search fields go as plain words and are matched here") {
    const SearchTerms terms{"", "Miles Davis", "Kind of Blue", ""};
    CHECK(search_query(terms) == "Miles Davis Kind of Blue");
    const auto kept = matching_results(std::vector{album("Kind Of Blue", "Miles Davis"),
                                                   album("Lullaby Versions of Kind of Blue & Miles Davis", "Twinkle")}, terms);
    REQUIRE(kept.size() == 1);
    CHECK(kept[0].artist == "Miles Davis");
}

TEST_CASE("a lone field trusts Qobuz's spelling tolerance") {
    CHECK(matching_results(std::vector{album("Funhouse", "P!nk")}, {"", "pink", "", ""}).size() == 1);
}

TEST_CASE("columns scale to fill the width") {
    CHECK(fit_columns({100, 200, 100}, 800) == std::vector<int>{200, 400, 200});
    const auto odd = fit_columns({33, 33, 34}, 1001);
    CHECK(std::accumulate(odd.begin(), odd.end(), 0) == 1001);
    CHECK(fit_columns({}, 500).empty());
    CHECK(fit_columns({0, 0}, 100) == std::vector<int>{50, 50});
}

TEST_CASE("columns read their extra details") {
    const auto a = album_from_json(json{{"upc", "123"}, {"duration", 90}, {"release_date_original", "1959-08-17"}});
    CHECK(a.upc == "123");
    CHECK(a.duration == 90);
    CHECK(a.date == "1959-08-17");
    const auto t = track_from_json(json{{"isrc", "US1"}, {"composer", {{"name", "Evans"}}}});
    CHECK(t.isrc == "US1");
    CHECK(t.composer == "Evans");
}

TEST_CASE("fields flow onto as many rows as the width needs") {
    const std::vector<FlowItem> items = {{100, 1}, {100, 1}, {50, 0}};
    CHECK(flow(items, 270, 10) == std::vector<FlowCell>{{0, 0, 100}, {0, 110, 100}, {0, 220, 50}});
    // The spare width goes to the fields that stretch.
    CHECK(flow(items, 310, 10) == std::vector<FlowCell>{{0, 0, 120}, {0, 130, 120}, {0, 260, 50}});
    CHECK(flow(items, 215, 10) == std::vector<FlowCell>{{0, 0, 102}, {0, 112, 103}, {1, 0, 50}});
    CHECK(flow(items, 120, 10) == std::vector<FlowCell>{{0, 0, 120}, {1, 0, 120}, {2, 0, 50}});
}

TEST_CASE("a field wider than the space shrinks to it") {
    CHECK(flow({{300, 0}, {40, 0}}, 80, 10) == std::vector<FlowCell>{{0, 0, 80}, {1, 0, 40}});
    CHECK(flow({}, 80, 10).empty());
}

TEST_CASE("a track carries everything Qobuz sends with it") {
    const auto t = track_from_json(json::parse(R"({"id":13176083,"title":"So What","version":"Live","isrc":"USSM15900113",
        "duration":547,"track_number":1,"media_number":2,"maximum_bit_depth":24,"maximum_sampling_rate":192,
        "maximum_channel_count":6,"copyright":"1959","performers":"Miles Davis, Trumpet","performer":{"name":"Miles Davis"},
        "composer":{"name":"Miles Davis"},"audio_info":{"replaygain_track_peak":0.87,"replaygain_track_gain":0.13},
        "album":{"id":"5099749522428","title":"Kind Of Blue","upc":"5099749522428","tracks_count":5,"media_count":2,
        "artist":{"id":42,"name":"Miles Davis"},"genre":{"name":"Jazz"},"label":{"name":"Columbia"},
        "release_date_original":"1959-08-17","image":{"small":"s.jpg","large":"l.jpg"}}})"));
    CHECK(t.id == "13176083");
    CHECK(t.title == "So What (Live)");
    CHECK(t.album_artist == "Miles Davis");
    CHECK(t.album_artist_id == "42");
    CHECK(t.performers == "Miles Davis, Trumpet");
    CHECK(t.copyright == "1959");
    CHECK(t.total_tracks == 5);
    CHECK(t.total_discs == 2);
    CHECK(t.channels == 6);
    CHECK(t.upc == "5099749522428");
    CHECK(t.date == "1959-08-17");
    CHECK(t.cover_url == "l.jpg");
    CHECK(t.has_rg);
    CHECK(t.rg_track_gain == doctest::Approx(0.13));

    SUBCASE("and a library file gives all of it back") {
        const auto back = parse_library_file(write_library_file(t));
        REQUIRE(back);
        CHECK(*back == t);
    }
}

TEST_CASE("files that are not library files are refused") {
    CHECK_FALSE(parse_library_file(""));
    CHECK_FALSE(parse_library_file("not json"));
    CHECK_FALSE(parse_library_file("[]"));
    CHECK_FALSE(parse_library_file(R"({"title":"x"})"));
    CHECK_FALSE(parse_library_file(R"({"qobuz_track":1,"id":"","album_id":"1"})"));
}

TEST_CASE("folder structures become paths Windows accepts") {
    CHECK(library_path("Björk/1997 - Homogenic/01 - Hunter") == "Björk\\1997 - Homogenic\\01 - Hunter");
    CHECK(library_path("a/b\\c") == "a\\b\\c");
    CHECK(library_path("What?/A: B*") == "What_\\A_ B_");
    CHECK(library_path("R.E.M./ Vol. 1... /x") == "R.E.M\\Vol. 1\\x");
    CHECK(library_path("//a///b/") == "a\\b");
    CHECK(library_path("CON/aux.x/console") == "_CON\\_aux.x\\console");
    CHECK(library_path("../../etc") == "etc");
    CHECK(library_path("").empty());
    // Cut between characters, never inside one.
    const std::string cut = library_path(std::string(79, 'a') + "éé");
    CHECK(cut == std::string(79, 'a'));
}

namespace {

namespace fs = std::filesystem;

void no_report(const std::string&, const char*) {}

struct TempLibrary {
    fs::path root = fs::temp_directory_path() / ("qobuz-library-test-" + std::to_string(std::rand()));
    TempLibrary() { fs::create_directories(root); }
    ~TempLibrary() { fs::remove_all(root); }

    void write(const std::string& name, const std::string& text) const {
        fs::create_directories((root / name).parent_path());
        std::ofstream(root / name, std::ios::binary) << text;
    }
    std::set<std::string> files() const {
        std::set<std::string> found;
        for (const auto& e : fs::recursive_directory_iterator(root)) found.insert(fs::relative(e.path(), root).generic_string());
        return found;
    }
};

QobuzTrack library_track(std::string album, int number, std::string title) {
    QobuzTrack t;
    t.id = album + "-" + std::to_string(number);
    t.album_id = std::move(album);
    t.album = "Album";
    t.track_number = number;
    t.title = std::move(title);
    return t;
}

std::string by_title(const QobuzTrack& t) { return t.album + "/" + t.title; }
std::string flat(const QobuzTrack& t) { return t.title; }

void save_album(const fs::path& root, const std::vector<QobuzTrack>& tracks, const FolderStructure& structure) {
    save_album(root, tracks, structure, read_library(root));
}

using Files = std::set<std::string>;

}  // namespace

TEST_CASE("a cut-short artist list does not count as complete") {
    const auto hearts = read_hearts({.artists = true},
        [](const std::string&, int, int) { return json::parse(R"({"artists":{"total":1,"items":[{"id":7}]}})"); },
        [](const std::string&, int offset, int) {
            return offset ? json::parse(R"({"albums":{"total":2,"items":[]}})")
                          : json::parse(R"({"albums":{"total":2,"items":[{"id":"a","artist":{"id":7}}]}})");
        });
    CHECK(hearts.albums == std::set<std::string>{"a"});
    CHECK_FALSE(hearts.complete);
}

TEST_CASE("saving an album writes one file per track") {
    TempLibrary lib;
    save_album(lib.root, {library_track("1", 1, "One"), library_track("1", 2, "Two")}, by_title);
    CHECK(lib.files() == Files{"Album", "Album/One.qobuz", "Album/Two.qobuz"});
    const auto found = read_library(lib.root);
    REQUIRE(found.size() == 2);
    CHECK(found[0].track.album_id == "1");
}

TEST_CASE("saving again replaces the album instead of duplicating it") {
    TempLibrary lib;
    save_album(lib.root, {library_track("1", 1, "One"), library_track("1", 2, "Two")}, by_title);
    save_album(lib.root, {library_track("1", 1, "One"), library_track("1", 2, "Renamed")}, by_title);
    CHECK(lib.files() == Files{"Album", "Album/One.qobuz", "Album/Renamed.qobuz"});
}

TEST_CASE("an unchanged file is not rewritten, so foobar2000 need not reread it") {
    TempLibrary lib;
    save_album(lib.root, {library_track("1", 1, "One")}, by_title);
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(5);
    fs::last_write_time(lib.root / "Album/One.qobuz", old);
    const auto before = fs::last_write_time(lib.root / "Album/One.qobuz");
    save_album(lib.root, {library_track("1", 1, "One")}, by_title);
    CHECK(fs::last_write_time(lib.root / "Album/One.qobuz") == before);
}

TEST_CASE("a new structure moves the files and clears emptied folders") {
    TempLibrary lib;
    save_album(lib.root, {library_track("1", 1, "One")}, by_title);
    save_album(lib.root, {library_track("1", 1, "One")}, flat);
    CHECK(lib.files() == Files{"One.qobuz"});
}

TEST_CASE("two tracks wanting one name both survive") {
    TempLibrary lib;
    save_album(lib.root, {library_track("1", 1, "Same"), library_track("1", 2, "same")}, flat);
    save_album(lib.root, {library_track("2", 1, "Same")}, flat);
    CHECK(read_library(lib.root).size() == 3);
    // Saving once more must not shuffle names between them.
    const auto before = lib.files();
    save_album(lib.root, {library_track("2", 1, "Same")}, flat);
    CHECK(lib.files() == before);
}

TEST_CASE("removing an album leaves everything else alone") {
    TempLibrary lib;
    save_album(lib.root, {library_track("1", 1, "One")}, by_title);
    save_album(lib.root, {library_track("2", 1, "Other")}, by_title);
    lib.write("Album/cover.jpg", "picture");
    lib.write("Album/notes.qobuz", "not one of ours");
    lib.write("song.flac", "music");
    CHECK(remove_albums(lib.root, {"1"}, no_report) == 1);
    CHECK(lib.files() == Files{"Album", "Album/Other.qobuz", "Album/cover.jpg", "Album/notes.qobuz", "song.flac"});
    CHECK(remove_albums(lib.root, {"2"}, no_report) == 1);
    CHECK(lib.files() == Files{"Album", "Album/cover.jpg", "Album/notes.qobuz", "song.flac"});
}

TEST_CASE("the library folder itself is never removed, and a foreign file is never overwritten") {
    TempLibrary lib;
    lib.write("One.qobuz", "someone else's");
    save_album(lib.root, {library_track("1", 1, "One")}, flat);
    CHECK(lib.files() == Files{"One (2).qobuz", "One.qobuz"});
    remove_albums(lib.root, {"1"}, no_report);
    fs::remove(lib.root / "One.qobuz");
    CHECK(remove_albums(lib.root, {"1"}, no_report) == 0);
    CHECK(fs::exists(lib.root));
}

TEST_CASE("an empty album or a missing folder changes nothing") {
    TempLibrary lib;
    save_album(lib.root, {library_track("1", 1, "One")}, flat);
    CHECK_THROWS(save_album(lib.root, {}, flat));
    CHECK(lib.files() == Files{"One.qobuz"});
    CHECK_THROWS(read_library(lib.root / "nowhere"));
    CHECK_THROWS(save_album(lib.root / "nowhere", {library_track("1", 1, "One")}, flat));
}

TEST_CASE("a trailing slash on the library folder does not get the folder deleted") {
    TempLibrary lib;
    const fs::path root = lib.root / "";
    save_album(root, {library_track("1", 1, "One")}, by_title);
    remove_albums(root, {"1"}, no_report);
    CHECK(lib.files().empty());
    CHECK(fs::exists(lib.root));
}

namespace {

// Stands in for Qobuz: two tracks for any album, nothing for one that is withdrawn, an error for one it cannot reach.
struct FakeQobuz {
    std::vector<std::string> asked;
    std::set<std::string> withdrawn, unreachable;
    std::optional<std::vector<QobuzTrack>> operator()(const std::string& id) {
        asked.push_back(id);
        if (unreachable.count(id)) throw std::runtime_error("no connection");
        if (withdrawn.count(id)) return std::nullopt;
        return std::vector{library_track(id, 1, "One " + id), library_track(id, 2, "Two " + id)};
    }
};

void no_progress(size_t, size_t) {}

SyncResult sync(const TempLibrary& lib, FakeQobuz& qobuz, std::set<std::string> ids, bool complete = true,
                std::vector<QobuzTrack> songs = {}) {
    return sync_hearted(lib.root, {std::move(ids), std::move(songs), complete}, flat, std::ref(qobuz), no_progress, no_report);
}

QobuzTrack song(std::string album, int number, std::string title, std::string isrc = "") {
    QobuzTrack t = library_track(std::move(album), number, std::move(title));
    t.isrc = std::move(isrc);
    return t;
}

}  // namespace

TEST_CASE("hearted albums are fetched once and leave when unhearted") {
    TempLibrary lib;
    FakeQobuz qobuz;
    auto result = sync(lib, qobuz, {"1", "2"});
    CHECK(result.added == 2);
    CHECK(lib.files() == Files{"One 1.qobuz", "One 2.qobuz", "Two 1.qobuz", "Two 2.qobuz"});

    qobuz.asked.clear();
    result = sync(lib, qobuz, {"2"});
    CHECK(result.added == 0);
    CHECK(result.removed == 1);
    CHECK(qobuz.asked == std::vector<std::string>{"1"});  // to tell unhearted from withdrawn
    CHECK(lib.files() == Files{"One 2.qobuz", "Two 2.qobuz"});
}

TEST_CASE("hearting and unhearting an album added by hand leaves its files where they are") {
    TempLibrary lib;
    FakeQobuz qobuz;
    save_album(lib.root, {library_track("1", 1, "One")}, flat);
    save_album(lib.root, {library_track("9", 1, "Mine")}, flat);
    sync(lib, qobuz, {"1"});
    CHECK(qobuz.asked.empty());
    CHECK(lib.files() == Files{"One.qobuz", "Mine.qobuz"});
    sync(lib, qobuz, {"1"});
    const auto result = sync(lib, qobuz, {});
    CHECK(result.removed == 0);
    CHECK(lib.files() == Files{"Mine.qobuz", "One.qobuz"});
    CHECK_FALSE(saved_albums(lib.root).at("1").front().track.hearted);
}

TEST_CASE("an incomplete list of hearts adds albums but takes none away") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {"1"});
    const auto result = sync(lib, qobuz, {"2"}, false);
    CHECK(result.added == 1);
    CHECK(result.removed == 0);
    CHECK(read_library(lib.root).size() == 4);
}

TEST_CASE("a hearted album Qobuz cannot supply does not stop the others") {
    TempLibrary lib;
    FakeQobuz qobuz;
    qobuz.withdrawn = {"1"};
    const auto result = sync(lib, qobuz, {"1", "2"});
    CHECK(result.failed == 1);
    CHECK(result.added == 1);
    CHECK(read_library(lib.root).size() == 2);
}

TEST_CASE("adding a hearted album by hand keeps it after it is unhearted") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {"1"});
    add_album(lib.root, *qobuz("1"), flat);
    CHECK(lib.files() == Files{"One 1.qobuz", "Two 1.qobuz"});
    sync(lib, qobuz, {});
    CHECK(lib.files() == Files{"One 1.qobuz", "Two 1.qobuz"});
}

TEST_CASE("fresh details keep what is known about an album") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {"1"});
    update_album(lib.root, {library_track("1", 1, "Renamed")}, flat, read_library(lib.root));
    CHECK(lib.files() == Files{"Renamed.qobuz", "Two 1.qobuz"});
    CHECK(sync(lib, qobuz, {}).removed == 1);
}

TEST_CASE("a hearted song is saved alone and leaves when unhearted") {
    TempLibrary lib;
    FakeQobuz qobuz;
    auto result = sync(lib, qobuz, {}, true, {song("1", 1, "One 1"), song("1", 2, "Two 1")});
    CHECK(result.songs_added == 2);
    CHECK(qobuz.asked.empty());
    CHECK(lib.files() == Files{"One 1.qobuz", "Two 1.qobuz"});
    result = sync(lib, qobuz, {}, true, {song("1", 2, "Two 1")});
    CHECK(result.songs_added == 0);
    CHECK(result.songs_removed == 1);
    CHECK(lib.files() == Files{"Two 1.qobuz"});
    sync(lib, qobuz, {});
    CHECK(lib.files().empty());
}

TEST_CASE("a hearted song is not repeated when its album or recording is there already") {
    TempLibrary lib;
    FakeQobuz qobuz;
    save_album(lib.root, {song("5", 1, "Mine", "REC5")}, flat);
    const auto result = sync(lib, qobuz, {"1"}, true,
                             {song("1", 1, "One 1"), song("5", 1, "Mine", "REC5"), song("6", 1, "Mine as a single", "REC5"),
                              song("7", 1, "New", "REC7"), song("8", 1, "New again", "REC7")});
    CHECK(result.songs_added == 1);
    CHECK(lib.files() == Files{"New.qobuz", "One 1.qobuz", "Two 1.qobuz", "Mine.qobuz"});
}

TEST_CASE("a song gives way to its album and returns when only the album is unhearted") {
    TempLibrary lib;
    FakeQobuz qobuz;
    const std::vector<QobuzTrack> songs = {song("1", 1, "One 1")};
    sync(lib, qobuz, {}, true, songs);
    CHECK(sync(lib, qobuz, {"1"}, true, songs).songs_removed == 0);
    CHECK(lib.files() == Files{"One 1.qobuz", "Two 1.qobuz"});
    sync(lib, qobuz, {}, true, songs);
    CHECK(lib.files() == Files{"One 1.qobuz"});
}

TEST_CASE("an incomplete list of hearts takes no songs away") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {}, true, {song("1", 1, "One 1"), song("2", 1, "Other")});
    const auto result = sync(lib, qobuz, {}, false, {song("1", 2, "Two 1")});
    CHECK(result.songs_removed == 0);
    CHECK(lib.files() == Files{"One 1.qobuz", "Other.qobuz", "Two 1.qobuz"});
}

TEST_CASE("adding the album of a hearted song by hand saves the whole album and keeps it") {
    TempLibrary lib;
    FakeQobuz qobuz;
    const std::vector<QobuzTrack> songs = {song("1", 1, "One 1")};
    sync(lib, qobuz, {}, true, songs);
    add_album(lib.root, *qobuz("1"), flat);
    CHECK(lib.files() == Files{"One 1.qobuz", "Two 1.qobuz"});
    sync(lib, qobuz, {}, true, songs);
    CHECK(lib.files() == Files{"One 1.qobuz", "Two 1.qobuz"});
}

TEST_CASE("fresh details for a hearted song do not bring in the rest of its album") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {}, true, {song("1", 1, "Old name")});
    update_album(lib.root, *qobuz("1"), flat, read_library(lib.root));
    CHECK(lib.files() == Files{"One 1.qobuz"});
    CHECK(sync(lib, qobuz, {}).songs_removed == 1);
}

namespace {

std::set<std::string> unavailable_titles(const TempLibrary& lib) {
    std::set<std::string> titles;
    for (const auto& entry : read_library(lib.root))
        if (entry.track.unavailable) titles.insert(entry.track.title);
    return titles;
}

}  // namespace

TEST_CASE("an album Qobuz withdrew stays when it drops off the hearts list") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {"1", "2"});
    qobuz.withdrawn = {"1"};
    auto result = sync(lib, qobuz, {});
    CHECK(result.removed == 1);
    CHECK(result.kept == 1);
    CHECK(lib.files() == Files{"One 1.qobuz", "Two 1.qobuz"});
    CHECK(unavailable_titles(lib) == std::set<std::string>{"One 1", "Two 1"});

    CHECK(remove_albums(lib.root, {"1"}, no_report) == 2);
    CHECK(lib.files().empty());
}

TEST_CASE("a hearted song Qobuz withdrew stays when it drops off the hearts list") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {}, true, {song("1", 1, "One 1"), song("2", 1, "One 2")});
    qobuz.withdrawn = {"1"};
    const auto result = sync(lib, qobuz, {});
    CHECK(result.songs_removed == 1);
    CHECK(result.kept == 1);
    CHECK(lib.files() == Files{"One 1.qobuz"});
    CHECK(unavailable_titles(lib) == std::set<std::string>{"One 1"});
}

TEST_CASE("nothing is removed when Qobuz cannot be asked why it left the list") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {"1"}, true, {song("2", 1, "One 2")});
    qobuz.unreachable = {"1", "2"};
    const auto result = sync(lib, qobuz, {});
    CHECK(result.removed == 0);
    CHECK(result.songs_removed == 0);
    CHECK(result.failed == 2);
    CHECK(read_library(lib.root).size() == 3);
    CHECK(unavailable_titles(lib).empty());
}

TEST_CASE("an album that cannot be saved is reported, leaves nothing behind and does not stop the others") {
    TempLibrary lib;
    FakeQobuz qobuz;
    lib.write("Blocked", "a file where a folder has to go");
    const auto structure = [](const QobuzTrack& t) { return (t.title == "Two 1" ? "Blocked/" : "") + t.title; };
    std::vector<std::string> reported;
    const auto result = sync_hearted(lib.root, {{"1", "2"}, {}, true}, structure, std::ref(qobuz), no_progress,
                                     [&](const std::string& id, const char*) { reported.push_back(id); });
    CHECK(result.added == 1);
    CHECK(result.failed == 1);
    CHECK(reported == std::vector<std::string>{"1"});
    CHECK(lib.files() == Files{"Blocked", "One 2.qobuz", "Two 2.qobuz"});
}

TEST_CASE("cancelling stops a sync even while an album is failing") {
    TempLibrary lib;
    FakeQobuz qobuz;
    qobuz.unreachable = {"1"};
    struct Cancelled {};
    CHECK_THROWS_AS(sync_hearted(lib.root, {{"1", "2"}, {}, true}, flat, std::ref(qobuz), no_progress,
                                 [](const std::string&, const char*) { throw Cancelled(); }), Cancelled);
    CHECK(qobuz.asked.size() == 1);
}

TEST_CASE("long names are cut to fit Windows' path limit, and an album stays in one folder") {
    const std::string artist(100, 'a'), album(100, 'b');
    const size_t room = 100;
    const std::string brief = library_path(artist + "/" + album + "/01", room);
    const std::string lengthy = library_path(artist + "/" + album + "/" + std::string(100, 'c'), room);
    CHECK(lengthy.size() <= room);
    CHECK(brief.substr(0, brief.rfind('\\')) == lengthy.substr(0, lengthy.rfind('\\')));
    CHECK(library_path("Artist/Album/Song", room) == "Artist\\Album\\Song");

    TempLibrary lib;
    auto track = library_track("1", 1, std::string(100, 'c'));
    save_album(lib.root, {track}, [&](const QobuzTrack& t) { return artist + "/" + album + "/" + t.title; });
    REQUIRE(read_library(lib.root).size() == 1);
    CHECK(path_text(fs::absolute(read_library(lib.root)[0].path)).size() + std::string(".part").size() < 260);
}

TEST_CASE("the folders shown, watched and written to are the same ones") {
    TempLibrary lib;
    const LibraryFolder folder(path_text(lib.root) + "/");
    CHECK(folder.root == lib.root / "Qobuz");
    CHECK(folder.relative(folder.root / "One") == path_text(fs::path("Qobuz") / "One"));
    auto hearted = library_track("1", 1, "One");
    hearted.hearted = true;
    folder.create();
    save_album(folder.root, {hearted, library_track("1", 2, "Two")}, flat);
    CHECK(fs::exists(folder.root / "One.qobuz"));
    CHECK(fs::exists(folder.root / "Two.qobuz"));
    CHECK_THROWS(LibraryFolder(path_text(lib.root / "nowhere")).create());
}

TEST_CASE("Qobuz says which tracks it no longer streams") {
    CHECK(track_from_json(json{{"id", 1}, {"streamable", false}}).unavailable);
    CHECK_FALSE(track_from_json(json{{"id", 1}, {"streamable", true}}).unavailable);
    CHECK_FALSE(track_from_json(json{{"id", 1}}).unavailable);
}

TEST_CASE("withdrawn tracks are marked where they are and reported once") {
    using Titles = std::set<std::string>;
    TempLibrary lib;
    save_album(lib.root, {library_track("1", 1, "One"), library_track("1", 2, "Two")}, flat);
    save_album(lib.root, {library_track("2", 1, "Other")}, flat);
    const auto before = lib.files();
    auto check = [&](const std::optional<std::vector<QobuzTrack>>& now) {
        return mark_availability(saved_albums(lib.root).at("1"), now);
    };
    auto two = library_track("1", 2, "Two");

    SUBCASE("one track withdrawn, then back") {
        two.unavailable = true;
        const std::vector<QobuzTrack> now = {library_track("1", 1, "One"), two};
        CHECK(check(now) == 1);
        CHECK(unavailable_titles(lib) == Titles{"Two"});
        CHECK(check(now) == 0);
        two.unavailable = false;
        CHECK(check(std::vector{library_track("1", 1, "One"), two}) == 0);
        CHECK(unavailable_titles(lib).empty());
    }
    SUBCASE("a track no longer listed") {
        CHECK(check(std::vector{two}) == 1);
        CHECK(unavailable_titles(lib) == Titles{"One"});
    }
    SUBCASE("the whole album deleted") {
        CHECK(check(std::nullopt) == 2);
        CHECK(unavailable_titles(lib) == Titles{"One", "Two"});
    }
    CHECK(lib.files() == before);
}

TEST_CASE("fresh details keep a track Qobuz dropped, unless it came back under a new id") {
    TempLibrary lib;
    save_album(lib.root, {song("1", 1, "One", "REC1"), song("1", 2, "Two", "REC2")}, flat);
    auto reissued = song("1", 9, "One again", "REC1");
    update_album(lib.root, {reissued}, flat, read_library(lib.root));
    CHECK(lib.files() == Files{"One again.qobuz", "Two.qobuz"});
    CHECK(unavailable_titles(lib) == std::set<std::string>{"Two"});
    add_album(lib.root, {reissued}, flat);
    CHECK(unavailable_titles(lib) == std::set<std::string>{"Two"});
}

TEST_CASE("a hearted song is saved when the album copy of it no longer plays") {
    TempLibrary lib;
    FakeQobuz qobuz;
    auto gone = song("5", 1, "Gone", "REC5");
    gone.unavailable = true;
    save_album(lib.root, {gone}, flat);
    CHECK(sync(lib, qobuz, {}, true, {song("6", 1, "Playable", "REC5")}).songs_added == 1);
}

namespace {

json page_of(const char* key, std::vector<json> items, int total) { return json{{key, {{"items", items}, {"total", total}}}}; }

json song_json(int id, const char* album) { return json{{"id", id}, {"title", "Song"}, {"album", {{"id", album}}}}; }

// An account with one hearted album, artist and song. The artist released two albums and guests on another.
struct FakeAccount {
    std::vector<std::string> asked;
    json favourites(const std::string& type, int, int) {
        asked.push_back(type);
        if (type == "albums") return page_of("albums", {{{"id", "a"}}}, 1);
        if (type == "artists") return page_of("artists", {{{"id", 7}, {"name", "Kygo"}}}, 1);
        return page_of("tracks", {song_json(1, "s")}, 1);
    }
    json artist(const std::string& id, int, int) {
        asked.push_back("artist " + id);
        return page_of("albums", {{{"id", "k1"}, {"artist", {{"id", 7}}}}, {{"id", "k2"}, {"artist", {{"id", 7}}}},
                                  {{"id", "guest"}, {"artist", {{"id", 8}}}}}, 3);
    }
    Hearts read(HeartChoice choice) {
        return read_hearts(choice, [this](auto&&... args) { return favourites(args...); },
                           [this](auto&&... args) { return artist(args...); });
    }
};

}  // namespace

TEST_CASE("only the chosen kinds of heart are read") {
    using Ids = std::set<std::string>;
    using Asked = std::vector<std::string>;
    FakeAccount account;

    SUBCASE("albums") {
        const auto hearts = account.read({.albums = true});
        CHECK(hearts.albums == Ids{"a"});
        CHECK(hearts.songs.empty());
        CHECK(hearts.complete);
        CHECK(account.asked == Asked{"albums"});
    }
    SUBCASE("artists bring their own releases, not those they guest on") {
        const auto hearts = account.read({.artists = true});
        CHECK(hearts.albums == Ids{"k1", "k2"});
        CHECK(account.asked == Asked{"artists", "artist 7"});
    }
    SUBCASE("songs") {
        const auto hearts = account.read({.songs = true});
        CHECK(hearts.albums.empty());
        REQUIRE(hearts.songs.size() == 1);
        CHECK(hearts.songs[0].id == "1");
        CHECK(hearts.songs[0].album_id == "s");
    }
    SUBCASE("all together") {
        const auto hearts = account.read({.albums = true, .artists = true, .songs = true});
        CHECK(hearts.albums == Ids{"a", "k1", "k2"});
        CHECK(hearts.songs.size() == 1);
        CHECK(hearts.complete);
    }
}

TEST_CASE("the list of hearts knows whether it is complete") {
    using Ids = std::set<std::string>;
    auto no_artist = [](const std::string&, int, int) { return json(); };
    auto albums = [&](auto fetch) {
        return read_hearts({.albums = true}, [&](const std::string&, int offset, int) { return fetch(offset); }, no_artist);
    };
    const json a = {{"id", "a"}}, b = {{"id", "b"}};

    SUBCASE("all pages arrived") {
        const auto hearts = albums([&](int offset) { return page_of("albums", {offset ? b : a}, 2); });
        CHECK(hearts.albums == Ids{"a", "b"});
        CHECK(hearts.complete);
    }
    SUBCASE("no hearts at all") {
        const auto hearts = albums([&](int) { return page_of("albums", {}, 0); });
        CHECK(hearts.albums.empty());
        CHECK(hearts.complete);
    }
    SUBCASE("fewer albums than promised") {
        CHECK_FALSE(albums([&](int offset) { return offset ? page_of("albums", {}, 2) : page_of("albums", {a}, 2); }).complete);
    }
    SUBCASE("an entry without an id") {
        CHECK_FALSE(albums([&](int) { return page_of("albums", {nullptr, a}, 2); }).complete);
    }
    SUBCASE("a reply that is not a list of hearts") {
        CHECK_THROWS(albums([](int) { return json::object(); }));
        CHECK_THROWS(albums([](int) { return json{{"albums", {{"items", json::array()}}}}; }));
    }
    SUBCASE("an artist whose releases could not be fetched") {
        const auto hearts = read_hearts({.artists = true},
            [&](const std::string&, int, int) { return page_of("artists", {{{"id", 7}}}, 1); }, no_artist);
        CHECK(hearts.albums.empty());
        CHECK_FALSE(hearts.complete);
    }
}

namespace {

json reports(int from, int to) {
    json events = json::array();
    for (int i = from; i < to; ++i) events.push_back({{"n", i}});
    return events;
}

ReportQueue queue_of(int count, const std::string& account = "me") {
    ReportQueue queue;
    queue.use(account);
    for (const auto& report : reports(0, count)) queue.add(report);
    return queue;
}

Listen listen_to(double length, bool wanted = true) { return Listen({"42", 7, "token", "me"}, 1'794'877'141'250, length, wanted); }

}  // namespace

TEST_CASE("listening time counts what was heard, not what was skipped") {
    Listen listen = listen_to(200);
    for (int second = 1; second <= 10; ++second) listen.moved(second);
    listen.seeked(150);
    listen.moved(151);
    listen.moved(152.9);
    listen.seeked(5);
    listen.moved(6);
    CHECK(listen.heard() == 13);

    Listen repeated = listen_to(10);
    for (int round = 0; round < 3; ++round) {
        repeated.seeked(0);
        repeated.moved(9);
    }
    CHECK(repeated.heard() == 10);  // never more than the track
}

TEST_CASE("a position that jumps back never takes listening time away") {
    Listen listen = listen_to(200);
    listen.moved(20);
    listen.moved(3);
    CHECK(listen.heard() == 20);
    listen.moved(5);
    CHECK(listen.heard() == 22);
}

TEST_CASE("play reports hold only what the settings page says") {
    const json play = play_report({"42", 7, "token", "me"}, 1'794'877'141'250);
    CHECK(play == json::parse(R"({"track_id":42,"date":1794877141,"format_id":7})"));
    CHECK(with_user(json::array({play}), 99) == json::parse(R"([{"track_id":42,"date":1794877141,"user_id":99,"format_id":7}])"));
    Listen listen = listen_to(200);
    CHECK_FALSE(length_report(listen));  // nothing heard
    listen.moved(30.7);
    CHECK(length_report(listen) == json::parse(R"({"blob":"token","track_context_uuid":"","start_stream":"2026-11-17T00:59:01.250Z",
                                                   "online":true,"local":false,"duration":30})"));
    listen.stream.token.clear();
    CHECK_FALSE(length_report(listen));  // Qobuz could not tell what it is about
}

TEST_CASE("a track that started before the box was ticked is not reported") {
    Listen listen = listen_to(200, false);
    listen.moved(30);
    CHECK_FALSE(length_report(listen));
}

TEST_CASE("reports wait until Qobuz takes them, also across a restart") {
    ReportQueue queue = queue_of(60);
    CHECK(queue.next().size() == 50);
    CHECK(queue.next(1) == reports(0, 1));
    ReportQueue restarted(queue.text());
    restarted.use("me");
    CHECK(restarted.size() == 60);
    restarted.answered(restarted.next(), ReportAnswer::accepted);
    CHECK(restarted.next() == reports(50, 60));
    restarted.answered(restarted.next(), ReportAnswer::none);
    CHECK(restarted.next() == reports(50, 60));
    for (int i = 0; i < 2000; ++i) restarted.add({{"n", i}});
    CHECK(restarted.size() == ReportQueue::max_size);
    CHECK(restarted.next().front()["n"] == 2000 - (int)ReportQueue::max_size);  // the oldest go first
    CHECK(ReportQueue("damaged").size() == 0);
    CHECK(ReportQueue(R"({"n":1})").size() == 0);
    CHECK(ReportQueue(R"([{"n":1}])").size() == 0);
}

TEST_CASE("one report Qobuz refuses does not take the others with it") {
    ReportQueue queue = queue_of(60);
    json accepted = json::array();
    for (int round = 0; round < 200 && queue.size(); ++round) {
        const json batch = queue.next();
        const bool bad = std::any_of(batch.begin(), batch.end(), [](const json& report) { return report["n"] == 7; });
        if (!bad) accepted.insert(accepted.end(), batch.begin(), batch.end());
        queue.answered(batch, bad ? ReportAnswer::refused : ReportAnswer::accepted);
    }
    CHECK(queue.size() == 0);
    CHECK(accepted.size() == 59);
}

TEST_CASE("reports of one account never go out under another") {
    ReportQueue queue = queue_of(3);
    const json sent = queue.next();
    queue.use("someone else");
    CHECK(queue.size() == 0);
    queue.add({{"n", 100}});
    queue.answered(sent, ReportAnswer::accepted);  // an answer that comes after the switch
    CHECK(queue.next() == reports(100, 101));
    ReportQueue restarted(queue.text());
    restarted.use("me");
    CHECK(restarted.size() == 0);
}

TEST_CASE("an answer removes the reports it is about, even when the oldest were dropped meanwhile") {
    ReportQueue queue = queue_of((int)ReportQueue::max_size);
    const json sent = queue.next();
    for (int i = 0; i < 10; ++i) queue.add({{"n", 1000 + i}});
    queue.answered(sent, ReportAnswer::accepted);
    CHECK(queue.size() == ReportQueue::max_size - 40);
    CHECK(queue.next().front()["n"] == 50);
}

TEST_CASE("an album knows its artist, so the artist can be hearted") {
    CHECK(album_from_json(json::parse(R"({"id":"x","artist":{"id":7,"name":"A"}})")).artist_id == "7");
}

TEST_CASE("a track's artist is who performs it, not whose album it is on") {
    const auto track = track_from_json(json::parse(
        R"({"id":1,"performer":{"id":7,"name":"Kygo"},"album":{"id":"x","artist":{"id":145383,"name":"Various Artists"}}})"));
    CHECK(track.artist_id == "7");
    CHECK(track.album_artist_id == "145383");
    const auto unnamed = track_from_json(json::parse(R"({"id":1,"artist":{"id":9,"name":"B"}})"));
    CHECK(unnamed.artist == "B");
    CHECK(unnamed.artist_id == "9");
    QobuzTrack saved = track;
    CHECK(parse_library_file(write_library_file(saved))->artist_id == "7");
}

TEST_CASE("hearting goes by the performer of a track and the artist of an album") {
    QobuzTrack track = library_track("x", 1, "Firestone");
    track.artist = "Kygo";
    track.artist_id = "7";
    track.album_artist = "Various Artists";
    track.album_artist_id = "145383";
    CHECK(heart_targets(HeartKind::Artist, {track}).names == std::map<std::string, std::string>{{"7", "Kygo"}});
    CHECK(heart_targets(HeartKind::Track, {track}).names == std::map<std::string, std::string>{{"x-1", "Firestone"}});
    CHECK(heart_targets(HeartKind::Album, {track, track}).names == std::map<std::string, std::string>{{"x", "Album"}});

    QobuzTrack release = album("Cloud Nine", "Kygo");
    release.album_id = "c";
    release.artist_id = "7";
    CHECK(heart_targets(HeartKind::Artist, {release}).names == std::map<std::string, std::string>{{"7", "Kygo"}});
    release.artist_id.clear();
    const auto unknown = heart_targets(HeartKind::Artist, {release, track});
    CHECK(unknown.names.size() == 1);
    CHECK(unknown.unknown == 1);
}

TEST_CASE("every action is offered wherever it can work") {
    using Actions = std::vector<Action>;
    QobuzTrack track = library_track("x", 1, "Firestone");
    track.artist_id = "7";
    CHECK(actions_for(track) ==
          Actions{Action::add_to_playlist, Action::play_now, Action::add_to_library, Action::heart_track, Action::heart_album, Action::heart_artist,
                  Action::track_properties, Action::album_properties, Action::show_art, Action::open_web});
    QobuzTrack release = album("Cloud Nine", "Kygo");
    release.album_id = "c";
    CHECK(actions_for(release) ==
          Actions{Action::add_to_playlist, Action::play_now, Action::add_to_library, Action::heart_album, Action::album_properties, Action::show_art,
                  Action::open_web});
    CHECK(actions_for(QobuzTrack{}).empty());
    for (const Action action : {Action::remove_from_library, Action::update_from_qobuz, Action::get_new_releases}) {
        CHECK(action_info(action).needs == Needs::saved_files);
        CHECK(action_info(action).several);
        CHECK_FALSE(applies(action, track));
    }
    for (const ActionInfo& info : action_list) CHECK(&action_info(info.action) == &info);
}

TEST_CASE("links open the track or the album on Qobuz") {
    CHECK(web_address(library_track("x", 1, "One")) == "https://open.qobuz.com/track/x-1");
    QobuzTrack release = album("Cloud Nine", "Kygo");
    release.album_id = "c";
    CHECK(web_address(release) == "https://open.qobuz.com/album/c");
}

TEST_CASE("hearting says what it did, including what it could not do") {
    const HeartTargets one{{{"7", "Kygo"}}, 0};
    CHECK(heart_result(HeartKind::Artist, one, 1, "") == "Hearted the artist Kygo on Qobuz.");
    CHECK(heart_result(HeartKind::Artist, one, 0, "HTTP 500") == "Could not heart the artist Kygo on Qobuz: HTTP 500");
    const HeartTargets three{{{"1", "A"}, {"2", "B"}, {"3", "C"}}, 0};
    CHECK(heart_result(HeartKind::Track, three, 3, "") == "Hearted 3 tracks on Qobuz.");
    CHECK(heart_result(HeartKind::Track, three, 2, "no connection") == "Hearted 2 of 3 tracks on Qobuz, then stopped: no connection");
    CHECK(heart_result(HeartKind::Artist, {{}, 2}, 0, "") == "Nothing hearted. Qobuz does not say who the artist is.");
    CHECK(heart_result(HeartKind::Artist, {{{"7", "Kygo"}}, 2}, 1, "") ==
          "Hearted the artist Kygo on Qobuz. 2 selected items were left out, because Qobuz does not say who the artist is.");
}

TEST_CASE("an album Qobuz still lists but no longer streams is kept by a sync") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {"1"});
    const auto listed_only = [&](const std::string& id) {
        auto tracks = qobuz(id);
        for (auto& track : *tracks) track.unavailable = true;
        return tracks;
    };
    const auto result = sync_hearted(lib.root, {{}, {}, true}, flat, listed_only, no_progress, no_report);
    CHECK(result.removed == 0);
    CHECK(result.kept == 1);
    CHECK(unavailable_titles(lib) == std::set<std::string>{"One 1", "Two 1"});
}

TEST_CASE("a save that fails half-way keeps the files that were there") {
    TempLibrary lib;
    save_album(lib.root, {library_track("1", 1, "One"), library_track("1", 2, "Two")}, flat);
    lib.write("New Two.qobuz.part/x", "");  // no file can be written under the name of this folder
    CHECK_THROWS(save_album(lib.root, {library_track("1", 1, "New One"), library_track("1", 2, "New Two")}, flat));
    CHECK(lib.files() == Files{"New Two.qobuz.part", "New Two.qobuz.part/x", "One.qobuz", "Two.qobuz"});
    // A file that keeps its name is written over, not new, so it must survive as well.
    CHECK_THROWS(save_album(lib.root, {library_track("1", 1, "One"), library_track("1", 2, "New Two")}, flat));
    CHECK(fs::exists(lib.root / "One.qobuz"));
    // Its marks say what a sync may remove, so they must be the old ones too.
    auto marked = std::vector{library_track("1", 1, "One"), library_track("1", 2, "New Two")};
    mark_album(marked, true, false);
    CHECK_THROWS(save_album(lib.root, marked, flat));
    for (const auto& entry : read_library(lib.root)) CHECK_FALSE(entry.track.hearted);
}

TEST_CASE("cancelling while albums are being removed keeps the rest") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {"1", "2"});
    struct Cancelled {};
    CHECK_THROWS_AS(sync_hearted(lib.root, {{}, {}, true}, flat, std::ref(qobuz),
                                 [](size_t position, size_t) { if (position == 1) throw Cancelled(); }, no_report), Cancelled);
    CHECK(lib.files() == Files{"One 2.qobuz", "Two 2.qobuz"});
}

TEST_CASE("a token that Qobuz does not accept is reported with what to do about it") {
    CHECK(request_problem(401, R"({"status":"error","code":401,"message":"User authentication is required"})") ==
          "Your Qobuz token has expired. Paste a new one in Preferences > Tools > Qobuz.");
    CHECK(request_problem(500, "Oops") == "HTTP 500: Oops");
    CHECK(request_problem(500, std::string(400, 'x')) == "HTTP 500: " + std::string(300, 'x') + "...");
}

TEST_CASE("the log shows what was asked without anything that belongs to the account") {
    CHECK(loggable_url("https://www.qobuz.com/api.json/0.2/track/getFileUrl?track_id=42&format_id=7&intent=stream&request_ts=1&request_sig=abc") ==
          "track/getFileUrl?track_id=42&format_id=7&intent=stream");
    CHECK(loggable_url("https://www.qobuz.com/api.json/0.2/catalog/search?query=a%20b&app_id=123&limit=5") == "catalog/search?query=a%20b&limit=5");
    CHECK(loggable_url("https://www.qobuz.com/api.json/0.2/user/get") == "user/get");
    CHECK(loggable_url("https://www.qobuz.com/api.json/0.2/new/call?user_auth_token=secret&whatever=1") == "new/call");
    CHECK(loggable_url("https://static.qobuz.com/images/a.jpg?key=secret") == "static.qobuz.com/images/a.jpg");
}

TEST_CASE("a link to a radio is not taken for the track or album it starts from") {
    CHECK(is_radio_link("https://open.qobuz.com/track/42/radio"));
    CHECK(is_radio_link("https://play.qobuz.com/album/abc123/radio?from=page"));
    CHECK(is_radio_link("https://play.qobuz.com/artist/7/radio/artists"));
    CHECK_FALSE(is_radio_link("https://open.qobuz.com/track/42"));
    CHECK_FALSE(is_radio_link("https://play.qobuz.com/album/radio"));
    CHECK_FALSE(is_radio_link("https://www.qobuz.com/us-en/playlists/radio/42"));
    CHECK_FALSE(is_radio_link("https://play.qobuz.com/album/abc123?from=/track/42/radio"));
    CHECK_FALSE(is_radio_link("https://example.com/track/42/radio"));
}

TEST_CASE("a track counts as played after half of it or 4 minutes, once") {
    Listen song = listen_to(200);
    song.moved(99);
    CHECK_FALSE(song.take_played());
    song.seeked(190);  // skipping ahead is not listening
    song.moved(190.5);
    CHECK_FALSE(song.take_played());
    song.moved(191.5);
    CHECK(song.take_played());
    song.moved(195);
    CHECK_FALSE(song.take_played());

    Listen lengthy = listen_to(3600);
    lengthy.moved(239);
    CHECK_FALSE(lengthy.take_played());
    lengthy.moved(240);
    CHECK(lengthy.take_played());

    Listen unknown_length = listen_to(0);
    unknown_length.moved(100);
    CHECK_FALSE(unknown_length.take_played());
    unknown_length.moved(240);
    CHECK(unknown_length.take_played());

    CHECK_FALSE(listen_to(200).take_played());
}

TEST_CASE("something just hearted is added to the library and nothing is taken away") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {"1"});
    save_album(lib.root, {library_track("9", 1, "Mine")}, flat);
    qobuz.asked.clear();
    auto save = [&](Hearts hearts) { return sync_hearted(lib.root, hearts, flat, std::ref(qobuz), no_progress, no_report); };

    CHECK(library_text(save({.albums = {"2"}})) == "Added 1 album to your library.");
    CHECK(qobuz.asked == std::vector<std::string>{"2"});
    CHECK(library_text(save({.albums = {"2"}})) == "Nothing new to add to your library.");
    CHECK(library_text(save({.songs = {song("3", 1, "One 3")}})) == "Added 1 song to your library.");
    CHECK(library_text(save({.albums = {"9"}})) == "Nothing new to add to your library.");
    CHECK(lib.files() == Files{"Mine.qobuz", "One 1.qobuz", "One 2.qobuz", "One 3.qobuz",
                               "Two 1.qobuz", "Two 2.qobuz"});
    qobuz.unreachable = {"4"};
    CHECK(library_text(save({.albums = {"4", "5"}})) == "Added 1 album to your library. 1 could not be added - see the console.");
}

TEST_CASE("one file that cannot be deleted does not stop the rest") {
    TempLibrary lib;
    save_album(lib.root, {library_track("1", 1, "One")}, by_title);
    save_album(lib.root, {library_track("2", 1, "Two")}, flat);
    fs::permissions(lib.root / "Album", fs::perms::owner_read | fs::perms::owner_exec);
    std::vector<std::string> reported;
    const int removed = remove_albums(lib.root, {"1", "2"}, [&](const std::string& id, const char*) { reported.push_back(id); });
    fs::permissions(lib.root / "Album", fs::perms::owner_all);
    CHECK(removed == 1);
    CHECK(reported == std::vector<std::string>{"1"});
    CHECK(lib.files() == Files{"Album", "Album/One.qobuz"});
}

TEST_CASE("a result says when Qobuz could not be read") {
    CHECK(library_text({}, false) == "Qobuz could not be read in full, so something may be missing - see the console.");
    CHECK(library_text({.added = 2}, false) == "Added 2 albums to your library. Qobuz could not be read in full, so something may be missing - see the console.");
}

TEST_CASE("a hearted artist whose releases cannot be read is not taken for one without any") {
    FakeAccount account;
    const auto favourites = [&](auto&&... args) { return account.favourites(args...); };
    const auto hearts = read_hearts({.artists = true}, favourites, [](const std::string&, int, int) { return json(nullptr); });
    CHECK(hearts.albums.empty());
    CHECK_FALSE(hearts.complete);
}

TEST_CASE("the whole album keeps a hearted song that Qobuz no longer lists") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {}, true, {song("1", 9, "Dropped")});
    sync(lib, qobuz, {"1"});
    const auto saved = saved_albums(lib.root).at("1");
    REQUIRE(saved.size() == 3);
    for (const auto& entry : saved) {
        CHECK(entry.track.unavailable == (entry.track.title == "Dropped"));
        CHECK_FALSE(entry.track.hearted_song);
    }
}

TEST_CASE("an incomplete list keeps saved songs without letting them block or double others") {
    TempLibrary lib;
    FakeQobuz qobuz;
    auto dead = song("7", 1, "Dead");
    dead.isrc = "DEAD";
    dead.unavailable = true;
    auto live = song("6", 1, "Live");
    live.isrc = "LIVE";
    sync(lib, qobuz, {}, true, {dead, live});
    auto replacement = song("8", 1, "Replacement");
    replacement.isrc = "DEAD";
    auto again = song("9", 1, "Again");
    again.isrc = "LIVE";
    // Album 6 arrives whole, so its song is not kept beside it.
    sync(lib, qobuz, {"6"}, false, {replacement});
    CHECK(fs::exists(lib.root / "Dead.qobuz"));
    CHECK(fs::exists(lib.root / "Replacement.qobuz"));
    CHECK_FALSE(saved_albums(lib.root).at("6").front().track.hearted_song);

    TempLibrary other;
    sync(other, qobuz, {}, true, {live});
    sync(other, qobuz, {}, false, {again});
    CHECK(other.files() == Files{"Live.qobuz"});
}

TEST_CASE("hearting never takes a saved song away") {
    TempLibrary lib;
    FakeQobuz qobuz;
    auto old_song = library_track("7", 1, "Old release");
    old_song.isrc = "SAME";
    auto save = [&](Hearts hearts) { return sync_hearted(lib.root, hearts, flat, std::ref(qobuz), no_progress, no_report); };
    save({.songs = {old_song}});
    CHECK(lib.files() == Files{"Old release.qobuz"});
    auto reissue = library_track("8", 1, "Reissue");
    reissue.isrc = "SAME";
    save({.songs = {reissue}});
    CHECK(fs::exists(lib.root / "Old release.qobuz"));
}

TEST_CASE("merging keeps what both copies know") {
    const auto entries = [](bool hearted, bool by_hand, bool one_song) {
        auto tracks = std::vector{library_track("1", 1, "One")};
        mark_album(tracks, hearted, by_hand, one_song);
        return std::vector<LibraryEntry>{{"", tracks.front()}};
    };
    const auto merged = [](std::vector<LibraryEntry> a, const std::vector<LibraryEntry>& b) {
        a.insert(a.end(), b.begin(), b.end());
        return one_album(a);
    };
    const auto song_and_hearted_album = merged(entries(true, false, true), entries(true, false, false)).front();
    CHECK(song_and_hearted_album.hearted);
    CHECK_FALSE(song_and_hearted_album.hearted_song);
    // A file from before the mark was kept is not hearted, so it was added by hand.
    CHECK(merged(entries(true, false, false), entries(false, false, false)).front().added_by_hand);
    CHECK_FALSE(merged(entries(true, false, false), entries(true, false, false)).front().added_by_hand);
    CHECK(merged(entries(true, false, true), entries(true, false, true)).front().hearted_song);
}

TEST_CASE("a hearted song without an album makes the list incomplete") {
    const auto favourites = [](const std::string&, int, int) { return page_of("tracks", {json{{"id", 1}, {"title", "Lost"}}}, 1); };
    const auto hearts = read_hearts({.songs = true}, favourites, [](const std::string&, int, int) { return json(nullptr); });
    CHECK_FALSE(hearts.complete);
}

namespace {

// One album saved twice in one tree: whole and added by hand, and as a single hearted song.
void save_twice(const fs::path& root, const fs::path& inner) {
    fs::create_directories(inner);
    auto whole = std::vector{library_track("1", 1, "One"), library_track("1", 2, "Two"), library_track("1", 3, "Three")};
    auto one = std::vector{library_track("1", 1, "One")};
    mark_album(whole, true, true);
    mark_album(one, true, false, true);
    save_album(root, whole, flat, {});
    save_album(inner, one, flat, {});
}

}  // namespace

TEST_CASE("an album saved twice in the library keeps what was added by hand") {
    TempLibrary lib;
    FakeQobuz qobuz;
    bool refresh = false;
    SUBCASE("syncing") {}
    SUBCASE("refreshing") { refresh = true; }
    for (const char* inner : {"a", "z"}) {
        const fs::path root = lib.root / inner;
        const auto titles = [&] {
            std::set<std::string> found;
            for (const auto& entry : read_library(root)) found.insert(entry.track.title);
            return found;
        };
        save_twice(root, root / inner / "Qobuz");
        if (refresh)
            update_album(root, {library_track("1", 1, "One"), library_track("1", 2, "Two"), library_track("1", 3, "Three")}, flat, read_library(root));
        else sync_hearted(root, {{}, {}, true}, flat, std::ref(qobuz), no_progress, no_report);
        CHECK(titles() == std::set<std::string>{"One", "Two", "Three"});
        if (refresh)
            for (const auto& entry : read_library(root)) {
                CHECK(entry.track.added_by_hand);
                CHECK_FALSE(entry.track.hearted_song);
            }
    }
}

TEST_CASE("a withdrawn song does not keep out the release that replaced it") {
    for (const bool dead_first : {true, false}) {
        TempLibrary lib;
        FakeQobuz qobuz;
        auto dead = song("7", 1, "Dead", "SAME"), live = song("8", 1, "Live", "SAME");
        dead.unavailable = true;
        const auto songs = dead_first ? std::vector{dead, live} : std::vector{live, dead};
        for (int i = 0; i < 2; ++i) {
            sync(lib, qobuz, {}, true, songs);
            CHECK(fs::exists(lib.root / "Live.qobuz"));
        }
    }
}

TEST_CASE("nothing is changed in a library that cannot be read in full") {
    TempLibrary lib;
    FakeQobuz qobuz;
    sync(lib, qobuz, {"1"});
    const auto before = lib.files();
    const fs::path locked = lib.root / "One 1.qobuz";
    fs::permissions(locked, fs::perms::none);
    CHECK_THROWS(sync(lib, qobuz, {"1"}));
    CHECK_THROWS(add_album(lib.root, {library_track("1", 1, "One 1")}, flat));
    CHECK_THROWS(remove_albums(lib.root, {"1"}, no_report));
    fs::permissions(locked, fs::perms::owner_all);
    CHECK(lib.files() == before);
}

TEST_CASE("a file that reads shorter or longer than it is was not read") {
    TempLibrary lib;
    // Files here say that they are empty, and are not.
    fs::create_symlink("/proc/self/status", lib.root / "x.qobuz");
    CHECK_THROWS_WITH(read_library(lib.root), doctest::Contains("x.qobuz"));
}

TEST_CASE("a folder is inside another under any of its names") {
    TempLibrary lib;
    const fs::path real = lib.root / "real", link = lib.root / "link";
    fs::create_directories(real / "sub");
    fs::create_directory_symlink(real, link);
    CHECK(is_inside(link / "One.qobuz", real));
    CHECK(is_inside(real / "sub/not there/x", link));
    CHECK_FALSE(is_inside(real, link));
    CHECK_FALSE(is_inside(lib.root / "really", real));
    CHECK_FALSE(is_inside(real / "../other", real));
    CHECK_FALSE(is_inside("", real));
}

TEST_CASE("a track's place on its album names the disc when there are several") {
    QobuzTrack track;
    track.track_number = 7;
    CHECK(place_on_album(track) == "7");
    track.total_discs = 2;
    track.disc_number = 2;
    CHECK(place_on_album(track) == "2-07");
    track.track_number = 0;
    CHECK(place_on_album(track) == "");
}

TEST_CASE("a file has another name on every drive that starts at one of its folders") {
    TempLibrary lib;
    const fs::path home = lib.root / "home", music = home / "Music", h = lib.root / "h", m = lib.root / "m", other = lib.root / "other";
    fs::create_directories(music / "Qobuz");
    fs::create_directories(other);
    fs::create_directory_symlink(home, h);
    fs::create_directory_symlink(music, m);
    const std::vector<fs::path> drives = {other, h, m, lib.root / "no such drive"};
    CHECK(names_on_drives(music / "Qobuz/x.qobuz", drives) == std::vector<fs::path>{h / "Music/Qobuz/x.qobuz", m / "Qobuz/x.qobuz"});
    CHECK(names_on_drives(music / "gone/x.qobuz", drives) == std::vector<fs::path>{h / "Music/gone/x.qobuz", m / "gone/x.qobuz"});
    CHECK(names_on_drives(lib.root / "x.qobuz", drives).empty());
}

TEST_CASE("the library moves as a whole, and only to where none is yet") {
    TempLibrary lib;
    const fs::path from = lib.root / "old/Qobuz", to = lib.root / "new/Qobuz";
    fs::create_directories(from);
    fs::create_directories(to.parent_path());
    save_album(from, {library_track("1", 1, "One")}, by_title);
    lib.write("old/Qobuz/Album/qobuz-cover-1.jpg", "picture");

    SUBCASE("covers and all, and says where each track went") {
        SUBCASE("to a place without the folder") {}
        SUBCASE("to one that is there and empty") { fs::create_directories(to); }
        MovedFiles moved;
        move_library(from, to, moved);
        CHECK(lib.files() == Files{"new", "new/Qobuz", "new/Qobuz/Album", "new/Qobuz/Album/One.qobuz", "new/Qobuz/Album/qobuz-cover-1.jpg", "old"});
        CHECK(moved.list() == std::vector{std::pair(from / "Album/One.qobuz", to / "Album/One.qobuz")});
        save_album(to, {library_track("1", 1, "One")}, FolderStructure(flat, moved));
        CHECK(moved.list() == std::vector{std::pair(from / "Album/One.qobuz", to / "One.qobuz")});
    }
    SUBCASE("not onto another library") {
        save_album((fs::create_directories(to), to), {library_track("2", 1, "Two")}, flat);
        const auto before = lib.files();
        MovedFiles moved;
        CHECK_THROWS(move_library(from, to, moved));
        CHECK(lib.files() == before);
        CHECK(moved.list().empty());
    }
    SUBCASE("not when a track in it cannot be read") {
        fs::permissions(from / "Album/One.qobuz", fs::perms::none);
        const auto before = lib.files();
        fs::create_directories(to);  // a job makes it before it starts
        MovedFiles moved;
        CHECK_THROWS(move_library(from, to, moved));
        CHECK(lib.files() == before);
    }
    SUBCASE("not into itself") {
        const auto before = lib.files();
        MovedFiles moved;
        CHECK_THROWS(move_library(from, from / "Album/Qobuz", moved));
        CHECK(lib.files() == before);
    }
}

TEST_CASE("playlists hear about files that a job moves, not about others") {
    TempLibrary lib;
    MovedFiles moved;
    const std::vector tracks{library_track("1", 1, "One"), library_track("1", 2, "Two")};
    save_album(lib.root, tracks, FolderStructure(flat, moved));
    save_album(lib.root, {tracks[0]}, FolderStructure(flat, moved));
    CHECK(moved.list().empty());
    save_album(lib.root, {tracks[0]}, FolderStructure(by_title, moved));
    CHECK(moved.list() == std::vector{std::pair(lib.root / "One.qobuz", lib.root / "Album/One.qobuz")});
    save_album(lib.root, {tracks[0]}, FolderStructure(flat, moved));
    CHECK(moved.list().empty());
}

TEST_CASE("playlists follow tracks that swap names") {
    TempLibrary lib;
    MovedFiles moved;
    auto by_number = [](const QobuzTrack& track) { return std::to_string(track.track_number); };
    std::vector tracks{library_track("1", 1, "One"), library_track("1", 2, "Two")};
    save_album(lib.root, tracks, by_number);
    std::swap(tracks[0].track_number, tracks[1].track_number);
    save_album(lib.root, tracks, FolderStructure(by_number, moved));
    const auto moves = moved.list();
    CHECK(std::set(moves.begin(), moves.end()) == std::set{std::pair(lib.root / "1.qobuz", lib.root / "2.qobuz"), std::pair(lib.root / "2.qobuz", lib.root / "1.qobuz")});
}

TEST_CASE("playlists follow the tracks that did move when an old file cannot be deleted") {
    TempLibrary lib;
    MovedFiles moved;
    const std::vector tracks{library_track("1", 1, "One"), library_track("1", 2, "Two")};
    save_album(lib.root, tracks, [](const QobuzTrack& track) { return track.title + "/" + track.title; });
    fs::permissions(lib.root / "Two", fs::perms::owner_read | fs::perms::owner_exec);
    CHECK_THROWS(save_album(lib.root, tracks, FolderStructure(flat, moved)));
    fs::permissions(lib.root / "Two", fs::perms::owner_all);
    CHECK(moved.list().size() == 2);
}

TEST_CASE("playlists follow a track that Qobuz gave a new id and title") {
    TempLibrary lib;
    MovedFiles moved;
    save_album(lib.root, {song("1", 1, "Old", "SAME")}, flat);
    save_album(lib.root, {song("1", 2, "New", "SAME")}, FolderStructure(flat, moved));
    CHECK(moved.list() == std::vector{std::pair(lib.root / "Old.qobuz", lib.root / "New.qobuz")});
}

TEST_CASE("playlists keep apart two tracks of one recording that got new ids") {
    TempLibrary lib;
    MovedFiles moved;
    auto numbered = [](const QobuzTrack& track) { return std::to_string(track.track_number); };
    std::vector tracks{song("1", 1, "One", "SAME"), song("1", 2, "One", "SAME")};
    save_album(lib.root, tracks, numbered);
    tracks[0].id = "new 1";
    tracks[1].id = "new 2";
    save_album(lib.root, tracks, FolderStructure(numbered, moved));
    CHECK(moved.list().empty());
}

TEST_CASE("a saved song stays when the same recording is hearted on another release") {
    TempLibrary lib;
    FakeQobuz qobuz;
    const auto saved = song("7", 1, "Saved", "SAME"), other = song("8", 1, "Other", "SAME");
    sync(lib, qobuz, {}, true, {saved});
    for (const auto& hearted : {std::vector{saved, other}, std::vector{other, saved}}) {
        const auto result = sync(lib, qobuz, {}, true, hearted);
        CHECK(result.songs_added + result.songs_removed == 0);
        CHECK(lib.files() == Files{"Saved.qobuz"});
    }
}

TEST_CASE("a song that plays is not given up for a withdrawn album") {
    TempLibrary lib;
    FakeQobuz qobuz;
    const auto plays = song("7", 1, "Plays", "SAME");
    sync(lib, qobuz, {}, true, {plays});
    std::vector album{song("9", 1, "Album", "SAME")};
    mark_album(album, true, false);
    save_album(lib.root, album, flat);
    qobuz.withdrawn = {"9"};
    CHECK(sync(lib, qobuz, {}, true, {plays}).songs_removed == 0);
    CHECK(lib.files() == Files{"Album.qobuz", "Plays.qobuz"});
}

TEST_CASE("a song that cannot be deleted is not counted as removed") {
    TempLibrary lib;
    const std::vector both{song("7", 1, "One"), song("7", 2, "Two")};
    auto look_up = [&](const std::string&) { return std::optional(both); };
    auto by_folder = [](const QobuzTrack& track) { return track.title + "/" + track.title; };
    auto run = [&](std::vector<QobuzTrack> songs) { return sync_hearted(lib.root, {{}, std::move(songs), true}, by_folder, look_up, no_progress, no_report); };
    run(both);
    fs::permissions(lib.root / "Two", fs::perms::owner_read | fs::perms::owner_exec);
    SyncResult result;
    SUBCASE("when it was the last of its album") {
        run({both[1]});
        result = run({});
    }
    SUBCASE("when another song of the album stays") { result = run({both[0]}); }
    fs::permissions(lib.root / "Two", fs::perms::owner_all);
    CHECK(result.failed == 1);
    CHECK(result.songs_removed == 0);
}

TEST_CASE("a withdrawn song stays until its replacement is saved") {
    TempLibrary lib;
    FakeQobuz qobuz;
    auto dead = song("7", 1, "Dead", "SAME");
    const auto live = song("8", 1, "Live", "SAME");
    sync(lib, qobuz, {}, true, {dead});
    dead.unavailable = true;
    lib.write("Live.qobuz.part/x", "");
    const auto result = sync(lib, qobuz, {}, true, {dead, live});
    CHECK(result.songs_removed == 0);
    CHECK(fs::exists(lib.root / "Dead.qobuz"));
    fs::remove_all(lib.root / "Live.qobuz.part");
    CHECK(sync(lib, qobuz, {}, true, {dead, live}).songs_removed == 1);
    CHECK(lib.files() == Files{"Live.qobuz"});
}

TEST_CASE("a track saved twice does not come out doubled") {
    TempLibrary lib;
    FakeQobuz qobuz;
    SUBCASE("when Qobuz dropped it") {
        for (const auto& root : {lib.root, lib.root / "sub"}) {
            fs::create_directories(root);
            save_album(root, {library_track("1", 1, "One"), library_track("1", 2, "Dropped")}, flat, {});
        }
        update_album(lib.root, {library_track("1", 1, "One")}, flat, read_library(lib.root));
        CHECK(read_library(lib.root).size() == 2);
    }
    SUBCASE("when the list is incomplete") {
        auto one = std::vector{song("5", 1, "One")};
        mark_album(one, true, false, true);
        for (const auto& root : {lib.root, lib.root / "sub"}) {
            fs::create_directories(root);
            save_album(root, one, flat, {});
        }
        sync(lib, qobuz, {}, false);
        CHECK(read_library(lib.root).size() == 1);
    }
}

TEST_CASE("an album keeps its order whatever order its files are found in") {
    const auto tracks = one_album({{"", library_track("1", 3, "C")}, {"", library_track("1", 1, "A")}, {"", library_track("1", 2, "B")}});
    CHECK(tracks.front().title == "A");
    CHECK(tracks.back().title == "C");
}

TEST_CASE("a library with separate folders for hearted and added albums becomes one folder") {
    TempLibrary lib;
    auto hearted = library_track("1", 1, "One"), added = library_track("2", 1, "Two");
    hearted.hearted = true;
    added.added_by_hand = true;
    lib.write("Hearted/Artist/One.qobuz", write_library_file(hearted));
    lib.write("Added/Artist/Two.qobuz", write_library_file(added));
    for (const auto& [id, entries] : saved_albums(lib.root)) save_album(lib.root, one_album(entries), flat, entries);
    CHECK(lib.files() == Files{"One.qobuz", "Two.qobuz"});
    CHECK(saved_albums(lib.root).at("1").front().track.hearted);
    CHECK(saved_albums(lib.root).at("2").front().track.added_by_hand);
}

TEST_CASE("a saved track says why it is in the library") {
    using Sources = std::vector<std::string>;
    QobuzTrack track;
    CHECK(library_sources(track) == Sources{"added"});
    track.added_by_hand = true;
    CHECK(library_sources(track) == Sources{"added"});
    track.hearted = true;
    CHECK(library_sources(track) == Sources{"hearted", "added"});
    track.added_by_hand = false;
    CHECK(library_sources(track) == Sources{"hearted"});
}

TEST_CASE("a hearted song of an album that left does not touch another edition saved under the same names") {
    TempLibrary lib;
    const auto edition = [](const std::string& id, int count) {
        std::vector<QobuzTrack> tracks;
        for (int n = 1; n <= count; ++n) tracks.push_back(library_track(id, n, "Track " + std::to_string(n)));
        return tracks;
    };
    const LookUpAlbum look_up = [&](const std::string& id) { return std::optional(edition(id, id == "A" ? 2 : 4)); };
    const auto run = [&](Hearts hearts) { sync_hearted(lib.root, hearts, flat, look_up, no_progress, no_report); };
    run({{"A"}, {}, true});
    run({{"B"}, {edition("A", 1).front()}, true});
    const auto saved = saved_albums(lib.root);
    REQUIRE(saved.count("A"));
    CHECK(saved.at("A").size() == 1);
    CHECK(saved.at("B").size() == 4);
}

TEST_CASE("an album that left and was saved twice does not take the files of the edition that replaced it") {
    TempLibrary lib;
    const auto edition = [](const std::string& id, int count) {
        std::vector<QobuzTrack> tracks;
        for (int n = 1; n <= count; ++n) tracks.push_back(library_track(id, n, "Track " + std::to_string(n)));
        return tracks;
    };
    const LookUpAlbum look_up = [&](const std::string& id) { return std::optional(edition(id, id == "A" ? 2 : 4)); };
    const auto run = [&](Hearts hearts) { sync_hearted(lib.root, hearts, flat, look_up, no_progress, no_report); };
    run({{"A"}, {}, true});
    auto song = edition("A", 1).front();
    song.hearted = song.hearted_song = true;
    // Whichever file is read first, one of these comes before the album's own.
    for (const char* name : {"0.qobuz", "Z.qobuz"}) lib.write(name, write_library_file(song));
    run({{"B"}, {}, true});
    const auto saved = saved_albums(lib.root);
    CHECK_FALSE(saved.count("A"));
    CHECK(saved.at("B").size() == 4);
}

TEST_CASE("two editions with the same names stay apart when separate folders become one") {
    TempLibrary lib;
    auto hearted = library_track("1", 1, "One"), added = library_track("2", 1, "One");
    hearted.hearted = true;
    lib.write("Hearted/One.qobuz", write_library_file(hearted));
    lib.write("Added/One.qobuz", write_library_file(added));
    for (int i = 0; i < 2; ++i)
        for (const auto& [id, entries] : saved_albums(lib.root)) save_album(lib.root, one_album(entries), flat, entries);
    CHECK(lib.files() == Files{"One (2).qobuz", "One.qobuz"});
    CHECK(saved_albums(lib.root).size() == 2);
}

TEST_CASE("an answer from Qobuz is kept for five minutes") {
    using namespace std::chrono_literals;
    const std::chrono::steady_clock::time_point start{1h};
    ShortMemory<std::string> memory;
    CHECK_FALSE(memory.find("1", start));
    memory.keep("1", "gone", start);
    CHECK(memory.find("1", start + 4min) == "gone");
    CHECK_FALSE(memory.find("2", start));
    CHECK_FALSE(memory.find("1", start + 5min));
    memory.keep("1", "back", start + 6min);
    CHECK(memory.find("1", start + 7min) == "back");
    memory.forget("1");
    CHECK_FALSE(memory.find("1", start + 7min));
}

TEST_CASE("playback stops when only tracks that fail are left") {
    using namespace std::chrono_literals;
    const std::chrono::steady_clock::time_point start{1h};
    PlaybackFailures failures;
    SUBCASE("one track on repeat") {
        CHECK_FALSE(failures.failed("a", start));
        CHECK(failures.failed("a", start + 1s));
    }
    SUBCASE("a playlist where nothing plays") {
        CHECK_FALSE(failures.failed("a", start));
        CHECK_FALSE(failures.failed("b", start));
        CHECK(failures.failed("a", start + 1s));
    }
    SUBCASE("starting it again after it stopped") {
        failures.failed("a", start);
        CHECK(failures.failed("a", start + 1s));
        CHECK_FALSE(failures.failed("a", start + 1min));
        CHECK(failures.failed("a", start + 1min + 1s));
    }
    SUBCASE("one broken track among others, on repeat") {
        CHECK_FALSE(failures.failed("a", start));
        failures.heard(start + 5s);
        CHECK_FALSE(failures.failed("a", start + 1min));
    }
    SUBCASE("the user starts playback again") {
        failures.heard(start);
        CHECK_FALSE(failures.failed("a", start + 1s));
        failures.begin();
        CHECK_FALSE(failures.failed("a", start + 2s));
        CHECK(failures.failed("a", start + 2s));
    }
    SUBCASE("the next tracks are tried early while the last one can still be heard") {
        failures.heard(start + 10s);
        CHECK_FALSE(failures.failed("a", start + 10s));
        CHECK_FALSE(failures.failed("a", start + 11s));
        CHECK(failures.failed("a", start + 20s));
    }
}

TEST_CASE("only an answer about the track itself counts as a refusal") {
    CHECK(refuses_track(403));
    CHECK(refuses_track(404));
    for (const long other : {0, 200, 400, 401, 429, 500, 503}) CHECK_FALSE(refuses_track(other));
}

TEST_CASE("only a picture is kept as a cover") {
    CHECK(is_picture("\xFF\xD8\xFF\xE0 rest"));
    CHECK(is_picture("\x89PNG\r\n\x1A\n rest"));
    CHECK_FALSE(is_picture(""));
    CHECK_FALSE(is_picture("<html>Sign in</html>"));
}

TEST_CASE("a cover is kept beside the album and leaves with it") {
    TempLibrary lib;
    const std::string cover = cover_file_name("https://static.qobuz.com/images/covers/50/06/0724384960650_600.jpg");
    CHECK(cover == "qobuz-cover-0724384960650_600.jpg");
    CHECK(cover_file_name("https://static.qobuz.com/a/b.jpg?x=1") == "qobuz-cover-b.jpg");
    CHECK(cover_file_name("").empty());
    CHECK(cover_file_name("https://static.qobuz.com/covers/").empty());
    CHECK(cover_file_name("https://static.qobuz.com/..\\x:y.jpg").find_first_of("\\:/") == std::string::npos);

    save_album(lib.root, {library_track("1", 1, "One"), library_track("1", 2, "Two")}, by_title);
    lib.write("Album/" + cover, "picture");
    lib.write("other/qobuz-cover-x.jpg", "in a folder that is not touched");
    SUBCASE("one track of the album leaves") {
        save_album(lib.root, {library_track("1", 1, "One")}, by_title);
        CHECK(fs::exists(lib.root / "Album" / cover));
    }
    SUBCASE("the whole album leaves") {
        for (const auto& entry : read_library(lib.root)) remove_library_file(lib.root, entry.path);
        CHECK(lib.files() == Files{"other", "other/qobuz-cover-x.jpg"});
    }
    SUBCASE("the album moves") {
        save_album(lib.root, {library_track("1", 1, "One"), library_track("1", 2, "Two")}, flat);
        CHECK(lib.files() == Files{"One.qobuz", "Two.qobuz", "other", "other/qobuz-cover-x.jpg"});
    }
    SUBCASE("a picture of the user's own stays") {
        lib.write("Album/cover.jpg", "mine");
        for (const auto& entry : read_library(lib.root)) remove_library_file(lib.root, entry.path);
        CHECK(lib.files() == Files{"Album", "Album/cover.jpg", "other", "other/qobuz-cover-x.jpg"});
    }
}

TEST_CASE("a library file of an earlier version still loads, and is not written again without need") {
    const std::string saved = R"({
 "qobuz_track": 1,
 "id": "31",
 "album_id": "kob",
 "title": "So What",
 "artist": "Miles Davis",
 "artist_id": "8",
 "album": "Kind Of Blue",
 "album_artist": "Miles Davis",
 "track_number": 1,
 "duration": 547.5,
 "sampling_rate": 192.0,
 "has_rg": true,
 "rg_track_gain": -3.21,
 "unavailable": true,
 "hearted": true
})";
    const auto track = parse_library_file(saved);
    REQUIRE(track);
    QobuzTrack expected;
    expected.id = "31", expected.album_id = "kob", expected.title = "So What", expected.artist = expected.album_artist = "Miles Davis";
    expected.artist_id = "8", expected.album = "Kind Of Blue", expected.track_number = 1, expected.duration = 547.5;
    expected.sampling_rate = 192, expected.has_rg = true, expected.rg_track_gain = -3.21, expected.unavailable = expected.hearted = true;
    CHECK(*track == expected);
    TempLibrary lib;
    lib.write("One.qobuz", saved);
    write_track(lib.root / "One.qobuz", *track);
    CHECK(read_text(lib.root / "One.qobuz") == saved);
    write_track(lib.root / "One.qobuz", library_track("x", 1, "Two"));
    CHECK(parse_library_file(*read_text(lib.root / "One.qobuz"))->title == "Two");
    CHECK_FALSE(parse_library_file(R"({"qobuz_track":1,"id":"1","album_id":"1","title":5})"));
    CHECK_FALSE(parse_library_file(R"({"qobuz_track":1,"id":"1","album_id":"1","title":null})"));
}
