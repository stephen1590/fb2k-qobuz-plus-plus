// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Carl Kittelberger <icedream@icedream.pw>
// SPDX-FileCopyrightText: 2026 yasudaz <https://github.com/yasudaz>

#pragma once

#include "stdafx.h"
#include "qobuz_catalog.h"
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>
#include <map>
#include <ctime>

// Qobuz understood a request and will not carry it out, so repeating it is no use.
struct exception_qobuz_refused : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct exception_qobuz_not_found : exception_qobuz_refused {
    using exception_qobuz_refused::exception_qobuz_refused;
};

// Qobuz answers with a 30-second sample, not an error, when an album was withdrawn or the account has no subscription.
struct exception_qobuz_sample_only : exception_qobuz_refused {
    exception_qobuz_sample_only() : exception_qobuz_refused("Qobuz only offers a sample of this track.") {}
};

struct exception_qobuz_token_expired : std::runtime_error {
    exception_qobuz_token_expired() : std::runtime_error(request_problem(401, {})) {}
};

// The account was switched since this was put together, so sending it now would credit the wrong one.
struct exception_qobuz_other_account : std::runtime_error {
    exception_qobuz_other_account() : std::runtime_error("It belongs to another Qobuz account.") {}
};

// Qobuz serves no more than this for one search, however many match.
inline constexpr int max_search_results = 1000;

struct SearchResults {
    std::vector<QobuzTrack> items;
    int total = 0;  // matches Qobuz reports, never above max_search_results
    int fetched = 0;
};

struct QobuzStream {
    pfc::string8 url;
    StreamInfo info;
};

class QobuzAPI {
public:
    QobuzStream  get_track_stream(const char* track_id, int format_id, abort_callback& abort);
    std::string  download_url(const char* url);   // unauthenticated GET (CDN images etc.)
    // `type` is "albums" or "tracks".
    SearchResults search(const std::string& type, const std::string& query, int limit, abort_callback& abort);
    // What Qobuz answers, as it is.
    nlohmann::json get_track(const std::string& track_id, abort_callback& abort);
    nlohmann::json get_album(const std::string& album_id, abort_callback& abort);
    std::vector<QobuzTrack> get_album_tracks(const std::string& album_id, abort_callback& abort);
    std::vector<QobuzTrack> get_playlist_tracks(const std::string& playlist_id, abort_callback& abort);

    Hearts get_hearts(HeartChoice choice, abort_callback& abort);
    // Everything these artists released, whether or not they are hearted.
    Hearts get_releases(const std::set<std::string>& artist_ids, abort_callback& abort);
    // Calls taken(count) as Qobuz accepts them, so a failure part of the way can say how far it got.
    void   add_hearts(HeartKind kind, const std::vector<std::string>& ids, const std::function<void(size_t)>& taken, abort_callback& abort);
    void   remove_hearts(HeartKind kind, const std::vector<std::string>& ids, abort_callback& abort);

    void   report_plays(const nlohmann::json& plays, const std::string& account, abort_callback& abort);
    void   report_lengths(const nlohmann::json& reports, const std::string& account, abort_callback& abort);
    // The next play asks for a new stream.
    void   forget_stream(const std::string& track_id);

private:
    std::string              m_app_id;
    std::vector<std::string> m_secrets;
    std::string              m_secret;   // last known-good secret (cache)
    std::mutex               m_init_mutex;
    bool                     m_initialized = false;
    std::mutex               m_user_mutex;
    std::string              m_user_token;   // whose account number m_user_id is
    long long                m_user_id = 0;

    struct StreamUrlCacheEntry {
        QobuzStream  stream;
        std::time_t  expires_at = 0;
    };
    std::mutex m_cache_mutex;
    std::map<std::pair<std::string, int>, StreamUrlCacheEntry> m_stream_url_cache;

    // Fetches what is needed to talk to Qobuz, unless that is done, and returns the app id.
    std::string ensure_initialized(abort_callback& abort);
    // `request` is what follows the API's address, with at least one field.
    nlohmann::json ask(const std::string& request, abort_callback& abort);
    nlohmann::json ask_page(const std::string& request, int offset, int count, abort_callback& abort);
    // Reads the list under `key` page by page.
    QobuzList ask_list(const std::string& request, const std::string& key, int limit, abort_callback& abort);
    nlohmann::json get_artist_page(const std::string& id, int offset, int count, abort_callback& abort);
    void send_hearts(const char* request, HeartKind kind, const std::vector<std::string>& ids, const std::function<void(size_t)>& taken,
                     abort_callback& abort);
    nlohmann::json do_get(const std::string& request, const std::string& token, const std::string& app_id);
    std::string do_post(const std::string& request, const char* content_type, const std::string& body, const std::string& token, abort_callback& abort);
};

extern QobuzAPI g_qobuz_api;

// A plain request, with its status and what came back.
std::pair<unsigned long, std::string> fetch_url(const std::string& url);

// Without the spaces and quotes that come along when a token is copied.
std::string trim_token(const std::string& text);

// Tells accounts apart without giving away the token. It changes whenever the token does.
std::string current_account();

extern const GUID guid_qobuz_page;

advconfig_string_factory&  cfg_auth_token();
advconfig_string_factory&  cfg_app_id();
advconfig_string_factory&  cfg_secret();
advconfig_integer_factory& cfg_quality();
advconfig_integer_factory& cfg_search_limit();
