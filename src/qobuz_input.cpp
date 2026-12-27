// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Carl Kittelberger <icedream@icedream.pw>
// SPDX-FileCopyrightText: 2026 yasudaz <https://github.com/yasudaz>

#include "stdafx.h"
#include "library_store.h"
#include "common.h"
#include <thread>
#include <atomic>

// ---- Qobuz input_singletrack_impl ------------------------------------------
//
// Handles qobuz://track/TRACK_ID URIs and .qobuz library files.
//
// open()              — fetches track metadata from the API (track/get), or
//                       reads it from the library file without going online
// get_info()          — exposes that metadata to foobar2000 (playlist display,
//                       Converter tagging, Properties dialog, …)
// decode_initialize() — resolves the HTTPS stream URL and opens an inner
//                       decoder (built-in FLAC/MP3 input) on it
// decode_run() etc.   — delegate to the inner decoder
//
// Because the inner decoder is opened on an HTTPS CDN URL there is no recursion.

// ---- URL helpers -----------------------------------------------------------

static constexpr const char* k_qobuz_uri_prefix  = "qobuz://track/";
static constexpr const char* k_qobuz_web_prefix   = "https://open.qobuz.com/track/";

bool is_qobuz_track_url(const char* path) {
    return pfc::string_has_prefix(path, k_qobuz_uri_prefix) ||
           (pfc::string_has_prefix(path, k_qobuz_web_prefix) && !is_radio_link(path));
}

// Extract the numeric track ID from either URL form.
// Strips any trailing query string (?) or fragment (#).
static pfc::string8 extract_track_id(const char* path) {
    const char* prefix = nullptr;
    if (pfc::string_has_prefix(path, k_qobuz_uri_prefix))
        prefix = k_qobuz_uri_prefix;
    else if (pfc::string_has_prefix(path, k_qobuz_web_prefix))
        prefix = k_qobuz_web_prefix;
    else
        throw exception_io_data("Unrecognised Qobuz track URL");

    const char* id_start = path + std::strlen(prefix);
    // Find end of ID: stop at '/', '?', '#', or '\0'
    const char* id_end = id_start;
    while (*id_end && *id_end != '/' && *id_end != '?' && *id_end != '#')
        ++id_end;
    if (id_end == id_start)
        throw exception_io_data("Empty track ID in Qobuz URL");
    return pfc::string8(id_start, id_end - id_start);
}

bool is_library_file(const char* path) {
    return !is_qobuz_track_url(path) && !_stricmp(pfc::string_extension(path), "qobuz");
}

QobuzTrack read_library_file(file::ptr opened, const char* path, abort_callback& abort) {
    if (opened.is_empty()) filesystem::g_open_read(opened, path, abort);
    constexpr t_filesize max_size = 1024 * 1024;
    const t_filesize size = opened->get_size_ex(abort);
    if (size > max_size) throw exception_io_unsupported_format();
    std::string text((size_t)size, '\0');
    opened->seek(0, abort);
    opened->read_object(text.data(), text.size(), abort);
    auto track = parse_library_file(text);
    if (!track) throw exception_io_unsupported_format();
    return *track;
}

// ---- Not asking Qobuz the same thing again and again --------------------------

static ShortMemory<std::string> g_refusals;
static ShortMemory<QobuzTrack>  g_linked_tracks;
static ShortMemory<std::string> g_covers;
static PlaybackFailures g_playback_failures;
static std::atomic<unsigned> g_playback_starts{0};

static ShortMemory<std::string>::Time now() { return std::chrono::steady_clock::now(); }

struct exception_refused_before : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Runs `ask`, unless Qobuz refused the same a moment ago.
template <class Ask>
static auto ask_once(const std::string& what, Ask ask) {
    if (const auto refusal = g_refusals.find(what, now())) throw exception_refused_before(*refusal);
    try {
        return ask();
    } catch (exception_qobuz_refused const& e) {
        g_refusals.keep(what, e.what(), now());
        throw;
    }
}

// What Qobuz answers can differ between accounts.
static QobuzStream find_stream(const std::string& track_id, int format_id, abort_callback& abort) {
    return ask_once("stream/" + current_account() + "/" + std::to_string(format_id) + "/" + track_id,
                    [&] { return g_qobuz_api.get_track_stream(track_id.c_str(), format_id, abort); });
}

// Runs a step of playing a track, and stops playback if it only goes round in tracks that fail.
template <class Step>
static auto play_step(bool for_playback, const char* path, abort_callback& abort, Step step) {
    const unsigned start = g_playback_starts;
    try {
        return step();
    } catch (exception_aborted const&) {
        throw;
    } catch (std::exception const&) {
        if (for_playback && !abort.is_aborting() && g_playback_failures.failed(path, now()))
            fb2k::inMainThread([start] {
                const auto playback = playback_control::get();
                if (start == g_playback_starts && !playback->is_paused()) playback->stop();
            });
        throw;
    }
}

QobuzTrack load_track(file::ptr opened, const char* path, abort_callback& abort) {
    if (is_library_file(path)) return read_library_file(opened, path, abort);
    const std::string id = extract_track_id(path).c_str();
    const std::string key = "track/" + current_account() + "/" + id;
    if (const auto known = g_linked_tracks.find(key, now())) return *known;
    const QobuzTrack track = ask_once(key, [&] { return track_from_json(g_qobuz_api.get_track(id, abort)); });
    g_linked_tracks.keep(key, track, now());
    return track;
}

void track_to_info(const QobuzTrack& t, file_info& info) {
    if (!t.title.empty())        info.meta_add("TITLE",        t.title.c_str());
    if (!t.artist.empty())       info.meta_add("ARTIST",       t.artist.c_str());
    if (!t.album_artist.empty()) info.meta_add("ALBUM ARTIST", t.album_artist.c_str());
    if (!t.album.empty())        info.meta_add("ALBUM",        t.album.c_str());
    if (t.track_number > 0)
        info.meta_add("TRACKNUMBER", std::to_string(t.track_number).c_str());
    if (t.total_tracks > 0)
        info.meta_add("TOTALTRACKS", std::to_string(t.total_tracks).c_str());
    if (t.disc_number > 0)
        info.meta_add("DISCNUMBER",  std::to_string(t.disc_number).c_str());
    if (t.total_discs > 1)
        info.meta_add("TOTALDISCS",  std::to_string(t.total_discs).c_str());
    if (!t.date.empty())       info.meta_add("DATE",        t.date.c_str());
    if (!t.genre.empty())      info.meta_add("GENRE",       t.genre.c_str());
    if (!t.composer.empty())   info.meta_add("COMPOSER",    t.composer.c_str());
    if (!t.label.empty())      info.meta_add("LABEL",       t.label.c_str());
    if (!t.isrc.empty())       info.meta_add("ISRC",        t.isrc.c_str());
    if (!t.copyright.empty())  info.meta_add("COPYRIGHT",   t.copyright.c_str());
    if (!t.upc.empty())        info.meta_add("UPC",         t.upc.c_str());
    if (!t.performers.empty()) info.meta_add("PERFORMERS",  t.performers.c_str());
    if (t.unavailable)         info.meta_add("QOBUZ_STATUS", "unavailable");

    if (t.has_rg) {
        pfc::string8 gain_str, peak_str;
        gain_str << t.rg_track_gain << " dB";
        peak_str << t.rg_track_peak;
        info.meta_add("REPLAYGAIN_TRACK_GAIN", gain_str);
        info.meta_add("REPLAYGAIN_TRACK_PEAK", peak_str);
    }

    // Technical info
    const bool mp3 = cfg_quality().get() == 5;  // every other setting is FLAC
    info.set_length(t.duration);
    if (t.sampling_rate > 0)
        info.info_set_int("samplerate", (t_int64)(t.sampling_rate * 1000.0 + 0.5));
    if (t.bit_depth > 0 && !mp3)
        info.info_set_int("bitspersample", t.bit_depth);
    if (t.channels > 0)
        info.info_set_int("channels", t.channels);
    info.info_set("codec",    mp3 ? "MP3" : "FLAC");
    info.info_set("encoding", mp3 ? "lossy" : "lossless");
}

void saved_track_to_info(const QobuzTrack& track, file_info& info) {
    track_to_info(track, info);
    for (const auto& source : library_sources(track)) info.meta_add("QOBUZ_SOURCE", source.c_str());
}

class qobuz_input_impl : public input_stubs {
public:
    // ---- static entry-point methods -----------------------------------------

    static bool g_is_our_path(const char* p_path, const char* /*p_ext*/) {
        return is_qobuz_track_url(p_path) || is_library_file(p_path);
    }

    static bool g_is_our_content_type(const char* /*p_type*/) { return false; }

    static bool g_is_low_merit() { return false; }

    static GUID g_get_guid() {
        // {B3C14A7E-2D5F-4E8B-A631-9C4D7B3E5F12}
        static constexpr GUID guid =
            { 0xb3c14a7e, 0x2d5f, 0x4e8b, { 0xa6, 0x31, 0x9c, 0x4d, 0x7b, 0x3e, 0x5f, 0x12 } };
        return guid;
    }

    static const char* g_get_name() { return "Qobuz streaming input"; }

    // ---- open ---------------------------------------------------------------

    void open(service_ptr_t<file> p_filehint, const char* p_path,
              t_input_open_reason p_reason, abort_callback& p_abort)
    {
        if (p_reason == input_open_info_write) throw exception_tagging_unsupported();
        m_path = p_path;
        // Loaded here so get_info() works even if decode_initialize() is
        // never called (e.g., properties dialog).
        play_step(p_reason == input_open_decode, p_path, p_abort, [&] {
            if (is_library_file(p_path)) {
                if (p_filehint.is_empty()) filesystem::g_open_read(p_filehint, p_path, p_abort);
                m_from_library = true;
                m_stats = p_filehint->get_stats2_(stats2_all, p_abort);
            }
            m_track = load_track(p_filehint, p_path, p_abort);
        });
        m_track_id = m_track.id.c_str();
    }

    // ---- file stats ---------------------------------------------------------

    t_filestats2 get_stats2(uint32_t /*p_flags*/, abort_callback& /*p_abort*/) {
        // The Media Library rereads a file when these change.
        return m_stats;
    }

    // ---- metadata -----------------------------------------------------------

    void get_info(file_info& p_info, abort_callback& /*p_abort*/) {
        if (m_from_library) saved_track_to_info(m_track, p_info);
        else track_to_info(m_track, p_info);
    }

    // ---- decoding -----------------------------------------------------------

    void decode_initialize(unsigned p_flags, abort_callback& p_abort) {
        m_for_playback = (p_flags & input_flag_playback) != 0;
        play_step(m_for_playback, m_path, p_abort, [&] { open_stream(p_flags, p_abort); });
    }

    bool decode_run(audio_chunk& p_chunk, abort_callback& p_abort) {
        return play_step(m_for_playback, m_path, p_abort, [&] { return m_inner->run(p_chunk, p_abort); });
    }

    void decode_seek(double p_seconds, abort_callback& p_abort) {
        m_inner->seek(p_seconds, p_abort);
    }

    bool decode_can_seek() {
        return m_inner.is_valid() && m_inner->can_seek();
    }

    bool decode_get_dynamic_info(file_info& p_out, double& p_timestamp_delta) {
        return m_inner.is_valid() &&
               m_inner->get_dynamic_info(p_out, p_timestamp_delta);
    }

    bool decode_get_dynamic_info_track(file_info& p_out, double& p_timestamp_delta) {
        return m_inner.is_valid() &&
               m_inner->get_dynamic_info_track(p_out, p_timestamp_delta);
    }

    void decode_on_idle(abort_callback& p_abort) {
        if (m_inner.is_valid()) m_inner->on_idle(p_abort);
    }

    // ---- tag writing (not supported for streaming tracks) -------------------

    void retag(const file_info& /*p_info*/, abort_callback& /*p_abort*/) {
        throw exception_tagging_unsupported();
    }

    void remove_tags(abort_callback& /*p_abort*/) {
        throw exception_tagging_unsupported();
    }

private:
    void open_stream(unsigned p_flags, abort_callback& p_abort) {
        QobuzStream stream;
        try {
            stream = find_stream(m_track_id.c_str(), (int)cfg_quality().get(), p_abort);
        } catch (exception_aborted const&) {
            throw;
        } catch (exception_qobuz_token_expired const&) {
            throw;
        } catch (exception_refused_before const&) {
            if (m_track.unavailable) throw std::runtime_error(not_available);
            throw;
        } catch (std::exception const&) {
            if (m_track.unavailable) throw std::runtime_error(not_available);
            if (m_from_library) check_album_availability(m_track);
            throw;
        }
        if (m_track.unavailable && m_from_library) check_album_availability(m_track);

        // Open the inner decoder (built-in FLAC/MP3 input) on the HTTPS CDN URL.
        try {
            input_entry::g_open_for_decoding(m_inner, nullptr, stream.url, p_abort);
            m_inner->initialize(0, p_flags, p_abort);
        } catch (...) {
            // The next try needs a new address, as this one may have run out.
            g_qobuz_api.forget_stream(m_track_id.c_str());
            throw;
        }
        // Converting or scanning a track is not listening to it.
        if (m_for_playback) stream_opened(m_path.c_str(), stream.info);
    }

    static constexpr const char* not_available = "This track is not available on Qobuz right now.";

    // The library file itself is not kept open, as Windows would then refuse to update or move it during playback.
    bool                          m_from_library = false, m_for_playback = false;
    t_filestats2                  m_stats = filestats2_invalid;
    pfc::string8                  m_path, m_track_id;
    QobuzTrack                    m_track;
    service_ptr_t<input_decoder>  m_inner;
};

static input_singletrack_factory_t<qobuz_input_impl> g_qobuz_input_factory;

// Without this the Media Library would not look at .qobuz files.
DECLARE_FILE_TYPE_EX("qobuz", "Qobuz track", "Qobuz tracks");

// ---- Album art extractor ----------------------------------------------------

std::string download_cover(const std::string& url) {
    if (const auto known = g_covers.find(url, now())) return *known;
    const std::string bytes = ask_once(url, [&] {
        const std::string answer = g_qobuz_api.download_url(url.c_str());
        if (!is_picture(answer)) throw std::runtime_error("The cover is not a picture.");
        return answer;
    });
    g_covers.keep(url, bytes, now());
    return bytes;
}

// A saved album keeps its cover in its own folder.
static std::string saved_cover(const char* library_file, const std::string& url) {
    const std::string name = cover_file_name(url);
    if (name.empty()) return download_cover(url);
    const auto path = utf8_path(filesystem::g_get_native_path(library_file).c_str()).parent_path() / utf8_path(name);
    if (const auto saved = read_text(path); saved && is_picture(*saved)) return *saved;
    const std::string bytes = download_cover(url);
    if (save_cover(library_file, name, bytes)) g_covers.forget(url);
    return bytes;
}

class qobuz_album_art_extractor : public album_art_extractor {
public:
    bool is_our_path(const char* p_path, const char* /*p_extension*/) override {
        return is_qobuz_track_url(p_path) || is_library_file(p_path);
    }

    album_art_extractor_instance_ptr open(file_ptr p_filehint,
                                          const char* p_path,
                                          abort_callback& p_abort) override
    {
        const QobuzTrack track = load_track(p_filehint, p_path, p_abort);

        if (track.cover_url.empty())
            throw exception_album_art_not_found();

        const std::string bytes = is_library_file(p_path) ? saved_cover(p_path, track.cover_url) : download_cover(track.cover_url);
        auto inst = fb2k::service_new<album_art_extractor_instance_simple>();
        inst->set(album_art_ids::cover_front, album_art_data_impl::g_create(bytes.data(), bytes.size()));
        return inst;
    }
};

static service_factory_single_t<qobuz_album_art_extractor> g_qobuz_art_extractor;

// ---- Prefetch callback for next track ---------------------------------------

class qobuz_play_callback : public play_callback_static {
public:
    unsigned get_flags() override {
        return flag_on_playback_starting | flag_on_playback_new_track | flag_on_playback_stop | flag_on_playback_seek | flag_on_playback_time;
    }

    void on_playback_starting(play_control::t_track_command, bool) noexcept override {
        ++g_playback_starts;
        g_playback_failures.begin();
    }

    void on_playback_new_track(metadb_handle_ptr p_track) noexcept override {
        m_prefetched = false;
        m_current_track_path = p_track.is_valid() ? p_track->get_path() : "";
    }

    void on_playback_stop(play_control::t_stop_reason) noexcept override {
        m_prefetched = false;
        m_current_track_path.reset();
    }

    void on_playback_seek(double p_time) noexcept override {
        double length = 0;
        try {
            length = playback_control::get()->playback_get_length_ex();
        } catch (...) {
            return;
        }
        if (length > p_time + 10.0) {
            m_prefetched = false;
        }
    }

    void on_playback_pause(bool) noexcept override {}
    void on_playback_edited(metadb_handle_ptr) noexcept override {}
    void on_playback_dynamic_info(const file_info&) noexcept override {}
    void on_playback_dynamic_info_track(const file_info&) noexcept override {}
    void on_volume_change(float) noexcept override {}

    void on_playback_time(double p_time) noexcept override {
        if (p_time > 0) g_playback_failures.heard(now());
        if (m_prefetched) return;
        if (!is_qobuz_track_url(m_current_track_path) && !is_library_file(m_current_track_path)) return;

        double length = 0;
        try {
            length = playback_control::get()->playback_get_length_ex();
        } catch (...) {
            return;
        }

        if (length <= 0 || length - p_time > 10.0) return;

        m_prefetched = true;

        try {
            auto pm = playlist_manager::get();

            // Check playback queue first
            metadb_handle_ptr next_handle;
            if (pm->queue_get_count() > 0) {
                pfc::list_t<t_playback_queue_item> queue_items;
                pm->queue_get_contents(queue_items);
                if (queue_items.get_count() > 0) {
                    next_handle = queue_items[0].m_handle;
                }
            }

            // If queue is empty, check playlist next item
            if (next_handle.is_empty()) {
                t_size pl = pm->get_playing_playlist();
                if (pl == pfc_infinite) pl = pm->get_active_playlist();
                if (pl != pfc_infinite) {
                    t_size playing_item = pfc_infinite;
                    if (pm->get_playing_item_location(&pl, &playing_item)) {
                        t_size next_item = playing_item + 1;
                        if (next_item < pm->playlist_get_item_count(pl)) {
                            pm->playlist_get_item_handle(next_handle, pl, next_item);
                        }
                    }
                }
            }

            if (next_handle.is_valid()) {
                const pfc::string8 next_path = next_handle->get_path();
                if (is_qobuz_track_url(next_path) || is_library_file(next_path)) {
                    int format_id = (int)cfg_quality().get();
                    std::thread([next_path, format_id]() {
                        try {
                            if (!is_library_file(next_path)) {
                                find_stream(extract_track_id(next_path).c_str(), format_id, fb2k::noAbort);
                                return;
                            }
                            const QobuzTrack next = read_library_file(nullptr, next_path, fb2k::noAbort);
                            try {
                                find_stream(next.id, format_id, fb2k::noAbort);
                            } catch (exception_qobuz_refused const&) {
                                // Playback only gets the remembered refusal, which does not check the album.
                                if (!next.unavailable) check_album_availability(next);
                            }
                        } catch (std::exception const&) {
                            // Playback reports the error itself.
                        }
                    }).detach();
                }
            }
        } catch (...) {
            // Ignore prefetch exceptions
        }
    }

private:
    std::atomic<bool> m_prefetched{ false };
    pfc::string8      m_current_track_path;
};

static play_callback_static_factory_t<qobuz_play_callback> g_qobuz_play_callback_factory;


