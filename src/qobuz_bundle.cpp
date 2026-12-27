// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Carl Kittelberger <icedream@icedream.pw>
// SPDX-FileCopyrightText: 2026 yasudaz <https://github.com/yasudaz>

#include "stdafx.h"
#include "qobuz_api.h"
#include "qobuz_bundle.h"

#include <string>
#include <vector>
#include <map>
#include <stdexcept>
#include <cstring>

// ---- helpers ----------------------------------------------------------------

static std::string get_page(const std::string& url) {
    auto [status, body] = fetch_url(url);
    if (status < 200 || status >= 300) throw std::runtime_error(url + " answered HTTP " + std::to_string(status));
    return body;
}

static std::string base64_decode(const std::string& encoded) {
    const pfc::mem_block bytes = pfc::base64_decode(encoded.c_str());
    return std::string(reinterpret_cast<const char*>(bytes.ptr()), bytes.size());
}

// ---- main fetch logic -------------------------------------------------------

BundleCredentials fetch_bundle_credentials(abort_callback& abort) {
    BundleCredentials result;

    // ---- Step 1: fetch the login page to get the bundle.js URL --------------
    const char* login_url = "https://play.qobuz.com/login";
    std::string login_page = get_page(login_url);

    // Find: <script src="/resources/X.Y.Z-aXXX/bundle.js"></script>
    const char* bundle_tag = "<script src=\"/resources/";
    auto pos = login_page.find(bundle_tag);
    if (pos == std::string::npos)
        throw std::runtime_error("fetch_bundle_credentials: cannot find bundle script tag");
    pos += strlen("<script src=\"");
    auto end_quote = login_page.find('"', pos);
    if (end_quote == std::string::npos)
        throw std::runtime_error("fetch_bundle_credentials: malformed bundle script tag");
    std::string bundle_path = login_page.substr(pos, end_quote - pos);

    std::string bundle_url = "https://play.qobuz.com" + bundle_path;

    // ---- Step 2: fetch bundle.js ---------------------------------------------
    std::string bundle = get_page(bundle_url);
    if (bundle.size() < 100000)
        throw std::runtime_error("fetch_bundle_credentials: bundle too small, unexpected response");

    // ---- Step 3: extract app_id ---------------------------------------------
    // Pattern: production:{api:{appId:"<9-digit-id>",appSecret:"<32-char-hex>"
    const char* appid_marker = "production:{api:{appId:\"";
    auto ap = bundle.find(appid_marker);
    if (ap == std::string::npos)
        throw std::runtime_error("fetch_bundle_credentials: cannot find appId in bundle");
    ap += strlen(appid_marker);
    auto appid_end = bundle.find('"', ap);
    if (appid_end == std::string::npos)
        throw std::runtime_error("fetch_bundle_credentials: malformed appId");
    result.app_id = bundle.substr(ap, appid_end - ap);

    // ---- Step 4: extract seeds (timezone → seed) ----------------------------
    // Pattern: X.initialSeed("<seed>",window.utimezone.<timezone>)
    std::map<std::string, std::string> seed_map;
    std::vector<std::string> timezones;  // insertion order matters

    const char* seed_marker = ".initialSeed(\"";
    size_t search = 0;
    while (true) {
        auto sp = bundle.find(seed_marker, search);
        if (sp == std::string::npos) break;
        sp += strlen(seed_marker);
        auto seed_end = bundle.find('"', sp);
        if (seed_end == std::string::npos) break;
        std::string seed = bundle.substr(sp, seed_end - sp);

        // expect: ",window.utimezone.<tz>)
        const char* tz_prefix = ",window.utimezone.";
        auto tzp = bundle.find(tz_prefix, seed_end);
        if (tzp == std::string::npos || tzp - seed_end > 5) {
            search = seed_end + 1;
            continue;
        }
        tzp += strlen(tz_prefix);
        auto tz_end = bundle.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyz", tzp);
        std::string tz = bundle.substr(tzp, tz_end - tzp);

        if (!tz.empty() && seed_map.find(tz) == seed_map.end()) {
            seed_map[tz] = seed;
            timezones.push_back(tz);
        }
        search = tz_end;
    }

    if (timezones.size() < 2)
        throw std::runtime_error("fetch_bundle_credentials: not enough seeds found in bundle");

    // Python: secrets.move_to_end(keypairs[1][0], last=False)
    // → move timezones[1] to front
    {
        std::vector<std::string> reordered;
        reordered.push_back(timezones[1]);
        reordered.push_back(timezones[0]);
        for (size_t i = 2; i < timezones.size(); ++i)
            reordered.push_back(timezones[i]);
        timezones = reordered;
    }

    // ---- Step 5: for each timezone, find info + extras, compute secret ------
    // Pattern: name:"\w+/<Timezone>",info:"<info>",extras:"<extras>"
    for (auto& tz : timezones) {
        if (seed_map.find(tz) == seed_map.end()) continue;

        // Capitalize first letter for the pattern match
        std::string tz_cap = tz;
        tz_cap[0] = static_cast<char>(toupper((unsigned char)tz_cap[0]));

        // Search for: /<Timezone>",info:"<info>",extras:"<extras>"
        std::string ie_marker = "/" + tz_cap + "\",info:\"";
        auto ie_pos = bundle.find(ie_marker);
        if (ie_pos == std::string::npos) continue;

        ie_pos += ie_marker.size();
        auto info_end = bundle.find('"', ie_pos);
        if (info_end == std::string::npos) continue;
        std::string info = bundle.substr(ie_pos, info_end - ie_pos);

        const char* ext_prefix = "\",extras:\"";
        auto ex_pos = bundle.find(ext_prefix, info_end);
        if (ex_pos == std::string::npos || ex_pos - info_end > 5) continue;
        ex_pos += strlen(ext_prefix);
        auto extras_end = bundle.find('"', ex_pos);
        if (extras_end == std::string::npos) continue;
        std::string extras = bundle.substr(ex_pos, extras_end - ex_pos);

        // Concatenate seed + info + extras, strip last 44 chars, base64-decode
        std::string b64 = seed_map[tz] + info + extras;
        if (b64.size() <= 44) continue;
        b64.resize(b64.size() - 44);

        std::string secret = base64_decode(b64);
        if (!secret.empty())
            result.secrets.push_back(secret);
    }

    if (result.secrets.empty())
        throw std::runtime_error("fetch_bundle_credentials: could not derive any secrets from bundle");

    return result;
}
