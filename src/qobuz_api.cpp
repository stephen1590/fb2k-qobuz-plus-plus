// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Carl Kittelberger <icedream@icedream.pw>
// SPDX-FileCopyrightText: 2026 yasudaz <https://github.com/yasudaz>

#include "stdafx.h"
#include "common.h"
#include "qobuz_bundle.h"
#include <ctime>
#include <stdexcept>
#include <winhttp.h>

using json = nlohmann::json;

// ---- advconfig settings --------------------------------------------------
// These cfg_var objects persist settings across sessions.
// The advconfig branch is intentionally not registered here; the dedicated
// "Qobuz" page under File > Preferences > Tools provides the UI instead.

static constexpr GUID guid_advcfg_branch =
    { 0x3d8f2a4e, 0x5b1c, 0x4f7d, { 0xa6, 0x2e, 0x8c, 0x9f, 0x3b, 0x4e, 0x7a, 0x16 } };
static constexpr GUID guid_cfg_auth_token =
    { 0x7a2b5c8e, 0x1d4f, 0x4a3b, { 0x96, 0x2e, 0x3f, 0x8b, 0x5d, 0x4c, 0x1a, 0x7e } };
static constexpr GUID guid_cfg_app_id =
    { 0x4c1e8b7d, 0x2f5a, 0x4e3c, { 0xb4, 0x71, 0x9a, 0x3c, 0x6e, 0x2b, 0x8d, 0x4f } };
static constexpr GUID guid_cfg_secret =
    { 0x6f3d2c8a, 0x4b9e, 0x4f1d, { 0xa7, 0x83, 0x2e, 0x5c, 0x9b, 0x3f, 0x4d, 0x6a } };
static constexpr GUID guid_cfg_quality =
    { 0x9b4e3f7c, 0x2a1d, 0x4c8b, { 0x86, 0x94, 0x4f, 0x2a, 0x7d, 0x5c, 0x3e, 0x1b } };
static constexpr GUID guid_cfg_search_limit =
    { 0x1d2e3f4a, 0x5b6c, 0x7d8e, { 0x9f, 0x0a, 0x1b, 0x2c, 0x3d, 0x4e, 0x5f, 0x60 } };

// Note: guid_advcfg_branch is not registered as an advconfig_branch_factory,
// so these entries are hidden from the Advanced Preferences tree.
// Settings are managed via the dedicated Qobuz page in Preferences > Tools.
advconfig_string_factory g_cfg_auth_token(
    "User Auth Token",
    "foo_qobuz.auth_token", guid_cfg_auth_token, guid_advcfg_branch, 0, "");

advconfig_string_factory g_cfg_app_id(
    "App ID (leave blank to auto-fetch)",
    "foo_qobuz.app_id", guid_cfg_app_id, guid_advcfg_branch, 1, "");

advconfig_string_factory g_cfg_secret(
    "App Secret (leave blank to auto-fetch)",
    "foo_qobuz.secret", guid_cfg_secret, guid_advcfg_branch, 2, "");

advconfig_integer_factory g_cfg_quality(
    "Quality",
    "foo_qobuz.quality", guid_cfg_quality, guid_advcfg_branch, 3,
    27, 5, 27);

advconfig_integer_factory g_cfg_search_limit(
    "Search results limit",
    "foo_qobuz.search_limit", guid_cfg_search_limit, guid_advcfg_branch, 4,
    max_search_results, 1, max_search_results);

advconfig_string_factory&  cfg_auth_token() { return g_cfg_auth_token; }
advconfig_string_factory&  cfg_app_id()     { return g_cfg_app_id; }
advconfig_string_factory&  cfg_secret()     { return g_cfg_secret; }
advconfig_integer_factory& cfg_quality()    { return g_cfg_quality; }
advconfig_integer_factory& cfg_search_limit() { return g_cfg_search_limit; }

// ---- WinHTTP helpers --------------------------------------------------------

struct ApiWinHttpHandle {
    HINTERNET h = nullptr;
    ~ApiWinHttpHandle() { if (h) WinHttpCloseHandle(h); }
    operator HINTERNET() const { return h; }
};


// Make a WinHTTP request and return {http_status_code, response_body}.
// Custom headers are added as a vector of {name, value} pairs.
// Query strings in the URL are preserved (lpszExtraInfo is properly handled).
static std::pair<DWORD, std::string> send_request(
    const wchar_t* method, const char* url_utf8,
    const std::vector<std::pair<std::string, std::string>>& headers,
    const std::string& request_body = "")
{
    constexpr DWORD timeout_ms = 15000;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, url_utf8, -1, nullptr, 0);
    std::wstring wurl(wlen, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, url_utf8, -1, &wurl[0], wlen);

    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]   = {};
    wchar_t path[4096]  = {};
    wchar_t extra[4096] = {};
    uc.lpszHostName  = host;  uc.dwHostNameLength  = 256;
    uc.lpszUrlPath   = path;  uc.dwUrlPathLength   = 4096;
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 4096; // captures the ?query=... part
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc))
        throw std::runtime_error("winhttp_api_request: WinHttpCrackUrl failed");

    // Combine path and query string for WinHttpOpenRequest's pwszObjectName
    std::wstring full_path = std::wstring(path) + extra;

    ApiWinHttpHandle hSession, hConnect, hRequest;
    hSession.h = WinHttpOpen(
        L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession.h) throw std::runtime_error("winhttp_api_request: WinHttpOpen failed");

    WinHttpSetTimeouts(hSession.h, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    hConnect.h = WinHttpConnect(hSession.h, host, uc.nPort, 0);
    if (!hConnect.h) throw std::runtime_error("winhttp_api_request: WinHttpConnect failed");

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    hRequest.h = WinHttpOpenRequest(hConnect.h, method, full_path.c_str(), nullptr,
                                    WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest.h) throw std::runtime_error("winhttp_api_request: WinHttpOpenRequest failed");

    // Build combined header string: "Name: Value\r\nName2: Value2\r\n"
    std::wstring hdrs;
    for (auto& [name, val] : headers) {
        int n1 = MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, nullptr, 0);
        int n2 = MultiByteToWideChar(CP_UTF8, 0, val.c_str(),  -1, nullptr, 0);
        std::wstring wname(n1 - 1, L'\0'), wval(n2 - 1, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, &wname[0], n1);
        MultiByteToWideChar(CP_UTF8, 0, val.c_str(),  -1, &wval[0],  n2);
        hdrs += wname + L": " + wval + L"\r\n";
    }
    if (!hdrs.empty())
        WinHttpAddRequestHeaders(hRequest.h, hdrs.c_str(), (DWORD)hdrs.size(),
                                 WINHTTP_ADDREQ_FLAG_ADD);

    if (!WinHttpSendRequest(hRequest.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            request_body.empty() ? WINHTTP_NO_REQUEST_DATA : (void*)request_body.data(),
                            (DWORD)request_body.size(), (DWORD)request_body.size(), 0))
        throw std::runtime_error("winhttp_api_request: WinHttpSendRequest failed");

    if (!WinHttpReceiveResponse(hRequest.h, nullptr))
        throw std::runtime_error("winhttp_api_request: WinHttpReceiveResponse failed");

    DWORD status = 0, status_len = sizeof(status);
    WinHttpQueryHeaders(hRequest.h,
                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &status_len, WINHTTP_NO_HEADER_INDEX);

    DWORD expected = 0, expected_len = sizeof(expected);
    const bool length_known = WinHttpQueryHeaders(hRequest.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                                                  WINHTTP_HEADER_NAME_BY_INDEX, &expected, &expected_len, WINHTTP_NO_HEADER_INDEX);

    std::string body;
    char buf[65536];
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest.h, &avail)) throw std::runtime_error("The connection broke off.");
        if (avail == 0) break;
        DWORD to_read = (DWORD)std::min((size_t)avail, sizeof(buf));
        DWORD got = 0;
        if (!WinHttpReadData(hRequest.h, buf, to_read, &got)) throw std::runtime_error("The connection broke off.");
        if (got == 0) break;
        body.append(buf, got);
    }
    if (length_known && body.size() < expected) throw std::runtime_error("The connection broke off.");
    return {status, body};
}

static std::pair<DWORD, std::string> winhttp_api_request(
    const wchar_t* method, const char* url, const std::vector<std::pair<std::string, std::string>>& headers, const std::string& body = "")
{
    if (!cfg_detailed_log) return send_request(method, url, headers, body);
    const std::string what = std::string(body.empty() ? "GET " : "POST ") + loggable_url(url);
    const ULONGLONG start = GetTickCount64();
    auto took = [start] { return " (" + std::to_string(GetTickCount64() - start) + " ms)"; };
    try {
        auto reply = send_request(method, url, headers, body);
        log_detail(what + ": " + std::to_string(reply.first) + ", " + std::to_string(reply.second.size()) + " bytes" + took());
        return reply;
    } catch (std::exception const& e) {
        log_detail(what + ": " + e.what() + took());
        throw;
    }
}

std::pair<DWORD, std::string> fetch_url(const std::string& url) { return winhttp_api_request(L"GET", url.c_str(), {}); }

// ---- QobuzAPI ---------------------------------------------------------------

QobuzAPI g_qobuz_api;

static const std::string k_api = "https://www.qobuz.com/api.json/0.2/";
static const std::string k_english = "&lang=en&locale=en_US";

std::string trim_token(const std::string& s) {
    auto start = s.find_first_not_of(" \t\r\n\"'");
    if (start == std::string::npos) return "";
    auto end = s.find_last_not_of(" \t\r\n\"'");
    return s.substr(start, end - start + 1);
}

static std::string account_token() {
    pfc::string8 auth_token;
    g_cfg_auth_token.get(auth_token);
    return trim_token(auth_token.c_str());
}

static std::string form_field(const char* name, const std::string& value) {
    pfc::string8 encoded;
    pfc::urlEncode(encoded, value.c_str());
    return std::string(name) + "=" + encoded.c_str();
}

static std::string account_of(const std::string& token) {
    const auto hash = hasher_md5::get()->process_single_string(token.c_str());
    return pfc::format_hexdump_lowercase(hash.m_data, sizeof(hash.m_data), "").get_ptr();
}

std::string current_account() { return account_of(account_token()); }

// The token to send something of `account` with.
static std::string token_for(const std::string& account) {
    const std::string token = account_token();
    if (account_of(token) != account) throw exception_qobuz_other_account();
    return token;
}

json QobuzAPI::do_get(const std::string& request, const std::string& token_str, const std::string& app_id) {
    auto [status, body] = winhttp_api_request(L"GET", (k_api + request).c_str(), {
        {"X-App-Id",          app_id},
        {"X-User-Auth-Token", token_str}
    });

    if (status == 404) throw exception_qobuz_not_found("Qobuz no longer has this.");
    if (status == 401) throw exception_qobuz_token_expired();
    if (status < 200 || status >= 300) {
        // Credentials may be stale — reset so the next call re-fetches from bundle. A busy server or one in trouble says nothing about them.
        if (status < 500 && status != 429) {
            std::lock_guard<std::mutex> lk(m_init_mutex);
            m_initialized = false;
            m_secret.clear();
        }
        throw std::runtime_error(request_problem(status, body));
    }
    return json::parse(body);
}

json QobuzAPI::ask(const std::string& request, abort_callback& abort) {
    abort.check();
    const std::string app_id = ensure_initialized(abort);
    return do_get(request + "&app_id=" + app_id, account_token(), app_id);
}

json QobuzAPI::ask_page(const std::string& request, int offset, int count, abort_callback& abort) {
    return ask(request + "&limit=" + std::to_string(count) + "&offset=" + std::to_string(offset), abort);
}

QobuzList QobuzAPI::ask_list(const std::string& request, const std::string& key, int limit, abort_callback& abort) {
    return read_list(key.c_str(), limit, [&](int offset, int count) { return ask_page(request, offset, count, abort); });
}

std::string QobuzAPI::do_post(const std::string& request, const char* content_type, const std::string& body, const std::string& token,
                              abort_callback& abort) {
    auto [status, reply] = winhttp_api_request(L"POST", (k_api + request).c_str(), {
        {"X-App-Id",          ensure_initialized(abort)},
        {"X-User-Auth-Token", token},
        {"Content-Type",      content_type}
    }, body);
    if (status >= 200 && status < 300) return reply;
    const std::string problem = request_problem(status, reply);
    if (status == 400 || status == 404 || status == 410 || status == 422) throw exception_qobuz_refused(problem);
    throw std::runtime_error(problem);
}

std::string QobuzAPI::download_url(const char* url) {
    auto [status, body] = fetch_url(url);
    if (status == 403 || status == 404) throw exception_qobuz_refused("HTTP " + std::to_string(status));
    if (status < 200 || status >= 300)
        throw std::runtime_error("download_url: HTTP " + std::to_string(status));
    return body;
}

std::string QobuzAPI::ensure_initialized(abort_callback& abort) {
    std::lock_guard<std::mutex> lock(m_init_mutex);
    if (account_token().empty())
        throw std::runtime_error(
            "Qobuz auth token is not configured. "
            "Go to File > Preferences > Tools > Qobuz.");
    if (m_initialized) return m_app_id;

    // Read manual overrides.
    pfc::string8 manual_app_id, manual_secret;
    g_cfg_app_id.get(manual_app_id);
    g_cfg_secret.get(manual_secret);

    std::string man_app_id_str = trim_token(manual_app_id.c_str());
    std::string man_secret_str = trim_token(manual_secret.c_str());

    // If user provided manual overrides for both App ID and Secret, prioritize them.
    if (!man_app_id_str.empty() && !man_secret_str.empty()) {
        m_app_id = man_app_id_str;
        m_secrets = { man_secret_str };
        m_initialized = true;
        return m_app_id;
    }

    // Otherwise, auto-fetch credentials from the web player bundle.
    try {
        BundleCredentials creds = fetch_bundle_credentials(abort);
        m_app_id  = creds.app_id;
        m_secrets = creds.secrets;
        m_initialized = true;
        return m_app_id;
    } catch (std::exception const& e) {
        // Bundle fetch failed — fall back to manual credentials if set.
        if (!man_app_id_str.empty()) m_app_id = man_app_id_str;
        if (!man_secret_str.empty()) m_secrets = { man_secret_str };

        if (m_app_id.empty() || m_secrets.empty()) {
            throw std::runtime_error(
                std::string("Failed to fetch Qobuz credentials from bundle: ") + e.what() +
                "\nYou can set App ID and Secret manually in "
                "Preferences > Tools > Qobuz as a fallback.");
        }
        m_initialized = true;
        return m_app_id;
    }
}

QobuzStream QobuzAPI::get_track_stream(const char* track_id, int format_id,
                                       abort_callback& abort) {
    if (track_id && *track_id) {
        std::lock_guard<std::mutex> lk(m_cache_mutex);
        auto it = m_stream_url_cache.find({track_id, format_id});
        if (it != m_stream_url_cache.end()) {
            if (std::time(nullptr) < it->second.expires_at && it->second.stream.info.account == current_account()) {
                return it->second.stream;
            } else {
                m_stream_url_cache.erase(it);
            }
        }
    }

    ensure_initialized(abort);
    const std::string auth_token_str = account_token();

    // Build ordered list of secrets to try: cached winner first, then rest.
    std::vector<std::string> to_try;
    std::string app_id;
    {
        // The next track is looked up while another one starts.
        std::lock_guard<std::mutex> lk(m_init_mutex);
        app_id = m_app_id;
        if (!m_secret.empty()) to_try.push_back(m_secret);
        for (auto& s : m_secrets)
            if (s != m_secret) to_try.push_back(s);
    }

    std::string last_error = "no secrets available";
    const std::string could_not = "Qobuz: could not get stream URL (";

    for (auto& sec : to_try) {
        long unix_ts = (long)std::time(nullptr);

        char sig_input[2048];
        std::snprintf(sig_input, sizeof(sig_input),
            "trackgetFileUrlformat_id%dintentstreamtrack_id%s%ld%s",
            format_id, track_id, unix_ts, sec.c_str());

        auto md5res = hasher_md5::get()->process_single_string(sig_input);
        // Qobuz requires lowercase hex for request_sig
        pfc::string8 sig_hex = pfc::format_hexdump_lowercase(
            md5res.m_data, sizeof(md5res.m_data), "");

        std::string url =
            k_api + "track/getFileUrl"
            + "?track_id="    + track_id
            + "&format_id="   + std::to_string(format_id)
            + "&intent=stream"
            + "&request_ts="  + std::to_string(unix_ts)
            + "&request_sig=" + sig_hex.c_str();

        try {
            // Use winhttp_api_request directly so we can read 400 response bodies
            // without throwing — needed to detect wrong-secret vs rights errors.
            const auto [status, body] = winhttp_api_request(L"GET", url.c_str(), {
                {"X-App-Id",          app_id},
                {"X-User-Auth-Token", auth_token_str}
            });

            if (status == 400) {
                last_error = "HTTP 400: " +
                    (body.size() > 150 ? body.substr(0, 150) + "..." : body);
                continue; // wrong secret or signature — try next
            }
            if (status == 401) throw exception_qobuz_token_expired();
            if (status < 200 || status >= 300) {
                last_error = "HTTP " + std::to_string(status);
                if (refuses_track(status)) throw exception_qobuz_refused(could_not + last_error + ")");
                continue;
            }
            if (body.empty()) { last_error = "empty response"; continue; }

            auto j = json::parse(body);

            if (j.contains("status") && j["status"].is_string() &&
                j["status"].get<std::string>() == "error") {
                last_error = j.value("message", "API error");
                continue;
            }

            if (!j.contains("url")) {
                last_error = "no URL in response: " + body.substr(0, 200);
                throw exception_qobuz_refused(could_not + last_error + ")");
            }

            {
                std::lock_guard<std::mutex> lk(m_init_mutex);
                m_secret = sec; // cache the working secret
            }
            if (j.value("sample", false)) throw exception_qobuz_sample_only();
            const QobuzStream stream = { j["url"].get<std::string>().c_str(), { track_id, jint(j, "format_id", format_id), jstr(j, "blob"), account_of(auth_token_str) } };
            if (track_id && *track_id) {
                std::lock_guard<std::mutex> lk(m_cache_mutex);
                m_stream_url_cache[{track_id, format_id}] = {
                    stream,
                    std::time(nullptr) + 900 // 15 minutes TTL
                };
            }
            return stream;

        } catch (exception_qobuz_refused const&) {
            throw;
        } catch (exception_qobuz_token_expired const&) {
            throw;
        } catch (std::exception const& e) {
            last_error = e.what();
        }
    }

    // All secrets exhausted — reset so the next call re-fetches from bundle.
    {
        std::lock_guard<std::mutex> lk(m_init_mutex);
        m_initialized = false;
        m_secret.clear();
    }
    throw std::runtime_error(could_not + last_error + ")");
}

void QobuzAPI::forget_stream(const std::string& track_id) {
    std::lock_guard<std::mutex> lock(m_cache_mutex);
    std::erase_if(m_stream_url_cache, [&](const auto& entry) { return entry.first.first == track_id; });
}

// ---- Details, search and lists ------------------------------------------------

json QobuzAPI::get_track(const std::string& track_id, abort_callback& abort) {
    json track = ask("track/get?track_id=" + track_id + k_english, abort);
    track["id"] = track_id;
    return track;
}

json QobuzAPI::get_album(const std::string& album_id, abort_callback& abort) {
    json album = ask("album/get?album_id=" + album_id + k_english, abort);
    album["id"] = album_id;
    return album;
}

std::vector<QobuzTrack> QobuzAPI::get_album_tracks(const std::string& album_id, abort_callback& abort) {
    return tracks_of_album(get_album(album_id, abort));
}

SearchResults QobuzAPI::search(const std::string& type, const std::string& query, int limit, abort_callback& abort) {
    const QobuzList list = ask_list("catalog/search?" + form_field("query", query) + "&type=" + type + k_english, type, limit, abort);
    SearchResults out{ {}, list.total, list.fetched };
    for (const auto& item : list.items) out.items.push_back(type == "albums" ? album_from_json(item) : track_from_json(item));
    return out;
}

std::vector<QobuzTrack> QobuzAPI::get_playlist_tracks(const std::string& playlist_id, abort_callback& abort) {
    std::vector<QobuzTrack> out;
    for (const auto& item : ask_list("playlist/get?playlist_id=" + playlist_id + "&extra=tracks", "tracks", no_limit, abort).items)
        out.push_back(track_from_json(item));
    return out;
}

// Null when the artist cannot be fetched.
json QobuzAPI::get_artist_page(const std::string& id, int offset, int count, abort_callback& abort) {
    try {
        return ask_page("artist/get?artist_id=" + id + "&extra=albums", offset, count, abort);
    } catch (exception_aborted const&) {
        throw;
    } catch (std::exception const& e) {
        log_problem("artist " + id + ": " + e.what());
        return nullptr;
    }
}

Hearts QobuzAPI::get_hearts(HeartChoice choice, abort_callback& abort) {
    return read_hearts(choice,
        [&](const std::string& type, int offset, int count) { return ask_page("favorite/getUserFavorites?type=" + type, offset, count, abort); },
        [&](const std::string& id, int offset, int count) { return get_artist_page(id, offset, count, abort); });
}

Hearts QobuzAPI::get_releases(const std::set<std::string>& artist_ids, abort_callback& abort) {
    Hearts out{ .complete = true };
    add_releases(out, artist_ids, [&](const std::string& id, int offset, int count) { return get_artist_page(id, offset, count, abort); });
    return out;
}

// ---- What the plugin sends to the account ------------------------------------

static constexpr const char* k_form = "application/x-www-form-urlencoded";

static void expect_success(const std::string& reply) {
    const auto j = json::parse(reply, nullptr, false);
    if (!j.is_object() || jstr(j, "status") != "success") throw exception_qobuz_refused("Unexpected reply: " + reply.substr(0, 200));
}

void QobuzAPI::send_hearts(const char* request, HeartKind kind, const std::vector<std::string>& ids, const std::function<void(size_t)>& taken,
                           abort_callback& abort) {
    const char* field = kind == HeartKind::Album ? "album_ids" : kind == HeartKind::Track ? "track_ids" : "artist_ids";
    constexpr size_t batch = 50;
    const std::string token = account_token();
    for (size_t first = 0; first < ids.size(); first += batch) {
        abort.check();
        const size_t end = std::min(first + batch, ids.size());
        std::string list;
        for (size_t i = first; i < end; ++i) list += (list.empty() ? "" : ",") + ids[i];
        expect_success(do_post(request, k_form, form_field(field, list), token, abort));
        taken(end);
    }
}

void QobuzAPI::add_hearts(HeartKind kind, const std::vector<std::string>& ids, const std::function<void(size_t)>& taken, abort_callback& abort) {
    send_hearts("favorite/create", kind, ids, taken, abort);
}

void QobuzAPI::remove_hearts(HeartKind kind, const std::vector<std::string>& ids, abort_callback& abort) {
    send_hearts("favorite/delete", kind, ids, [](size_t) {}, abort);
}

void QobuzAPI::report_plays(const json& plays, const std::string& account, abort_callback& abort) {
    const std::string token = token_for(account);
    const std::string app_id = ensure_initialized(abort);
    long long user_id;
    {
        std::lock_guard<std::mutex> lock(m_user_mutex);
        if (token != m_user_token) {
            const auto user = do_get("user/get", token, app_id);
            m_user_id = std::stoll(json_id(user));
            m_user_token = token;
        }
        user_id = m_user_id;
    }
    const std::string reply = do_post("track/reportStreamingStart", k_form, form_field("events", with_user(plays, user_id).dump()), token, abort);
    // What a good reply holds is not known, but one that names another status is no success.
    if (const auto j = json::parse(reply, nullptr, false); j.is_object() && j.contains("status")) expect_success(reply);
}

void QobuzAPI::report_lengths(const json& reports, const std::string& account, abort_callback& abort) {
    const std::string token = token_for(account);
    const json body = {{"events", reports}, {"renderer_context", {{"software_version", "foo_qobuz " FOO_QOBUZ_VERSION}}}};
    expect_success(do_post("track/reportStreamingEndJson", "application/json", body.dump(), token, abort));
}
