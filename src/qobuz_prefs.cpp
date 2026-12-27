// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Carl Kittelberger <icedream@icedream.pw>
// SPDX-FileCopyrightText: 2026 yasudaz <https://github.com/yasudaz>

#include "stdafx.h"
#include "common.h"
#include "resource.h"

#include <chrono>
#include <map>
#include <mutex>
#include <optional>

cfg_bool cfg_detailed_log({ 0x6f1b39e8, 0x52c4, 0x4d07, { 0x9b, 0x83, 0xe1, 0x0d, 0xa6, 0x74, 0x5c, 0x92 } }, false);

// ---- Quality combo entries --------------------------------------------------

struct QualityEntry { const wchar_t* label; uint64_t format_id; };
static constexpr QualityEntry k_qualities[] = {
    { L"Studio Master (24-bit, up to 192\u00A0kHz FLAC)", 27 },
    { L"Hi-Res (24-bit, up to 96\u00A0kHz FLAC)",          7 },
    { L"CD Quality (16-bit, 44.1\u00A0kHz FLAC)",          6 },
    { L"MP3 320\u00A0kbps",                                5 },
};

static int format_id_to_index(uint64_t id) {
    for (int i = 0; i < (int)std::size(k_qualities); ++i)
        if (k_qualities[i].format_id == id) return i;
    return 0; // default to Studio Master
}

static const CheckOption log_option[] = { { IDC_PREFS_LOG_CHK, cfg_detailed_log, false } };

// ---- Preferences page -------------------------------------------------------

// {A4C27E31-8B5D-4F2A-9E6D-3C1B7A8F5E20}
const GUID guid_qobuz_page = { 0xa4c27e31, 0x8b5d, 0x4f2a, { 0x9e, 0x6d, 0x3c, 0x1b, 0x7a, 0x8f, 0x5e, 0x20 } };

class QobuzPage : public SettingsPage {
public:
    static constexpr const char* name = "Qobuz";
    static constexpr const GUID& guid = guid_qobuz_page;

    QobuzPage(HWND parent, preferences_page_callback::ptr callback) : SettingsPage(callback) { open(IDD_QOBUZ_PREFS, parent); }

    void apply() override {
        for (const auto& field : fields) field.saved().set(trimmed(field.control).c_str());
        cfg_quality().set(k_qualities[quality()].format_id);
        BOOL translated = FALSE;
        const UINT limit = GetDlgItemInt(m_wnd, IDC_PREFS_LIMIT_EDT, &translated, FALSE);
        if (translated) cfg_search_limit().set(limit);
        save(log_option);
        log_detail("foo_qobuz " FOO_QOBUZ_VERSION ", detailed log on");
        m_changed = false;
        m_callback->on_state_changed();
    }
    void reset() override {
        for (const auto& field : fields) uSetDlgItemText(m_wnd, field.control, "");
        SendDlgItemMessageW(m_wnd, IDC_PREFS_QUAL_CMB, CB_SETCURSEL, 0, 0);
        SetDlgItemInt(m_wnd, IDC_PREFS_LIMIT_EDT, max_search_results, FALSE);
        show_defaults(log_option);
        on_command(IDC_PREFS_LOG_CHK, BN_CLICKED);
    }

private:
    struct TextField {
        int control;
        advconfig_string_factory& (*saved)();
    };
    static constexpr TextField fields[] = {
        { IDC_PREFS_AUTH_EDIT, cfg_auth_token }, { IDC_PREFS_APPID_EDT, cfg_app_id }, { IDC_PREFS_SECRET_EDT, cfg_secret } };

    bool is_changed() override { return m_changed; }
    void on_init() override {
        for (const auto& entry : k_qualities) SendDlgItemMessageW(m_wnd, IDC_PREFS_QUAL_CMB, CB_ADDSTRING, 0, (LPARAM)entry.label);
        SendDlgItemMessageW(m_wnd, IDC_PREFS_QUAL_CMB, CB_SETCURSEL, format_id_to_index(cfg_quality().get()), 0);
        for (const auto& field : fields) {
            pfc::string8 saved;
            field.saved().get(saved);
            uSetDlgItemText(m_wnd, field.control, saved);
        }
        SetDlgItemInt(m_wnd, IDC_PREFS_LIMIT_EDT, (UINT)cfg_search_limit().get(), FALSE);
        show_saved(log_option);
    }
    void on_command(int control, int notification) override {
        if (notification != (control == IDC_PREFS_QUAL_CMB ? CBN_SELCHANGE : control == IDC_PREFS_LOG_CHK ? BN_CLICKED : EN_CHANGE)) return;
        m_changed = true;
        m_callback->on_state_changed();
    }

    int quality() const { return (std::max)(0, (int)SendDlgItemMessageW(m_wnd, IDC_PREFS_QUAL_CMB, CB_GETCURSEL, 0, 0)); }
    std::string trimmed(int control) const { return trim_token(text(control).c_str()); }

    bool m_changed = false;
};

class QobuzPageEntry : public SettingsPageEntry<QobuzPage> {
    GUID get_parent_guid() override { return preferences_page::guid_tools; }
};
static preferences_page_factory_t<QobuzPageEntry> g_qobuz_prefs_page;

// ---- Play reports: watching playback, sending, and their page. Nothing is sent unless it is ticked there ----

const GUID guid_reports_page = { 0x1f6d92c4, 0xb07a, 0x4e35, { 0xa9, 0x48, 0x5e, 0xd1, 0x73, 0x0c, 0x86, 0xbf } };

static cfg_bool cfg_report_starts({ 0x8a35ce10, 0x4f9b, 0x47d2, { 0xb6, 0x0d, 0x72, 0xe8, 0x1a, 0xc5, 0x39, 0x64 } }, false);
static cfg_bool cfg_report_lengths({ 0xd2704bf6, 0x631e, 0x4c8a, { 0x85, 0xf7, 0x0b, 0x9c, 0xe4, 0x26, 0xad, 0x51 } }, false);
static cfg_string cfg_waiting_lengths({ 0x5be8170d, 0xc249, 0x4f63, { 0x9a, 0x3e, 0xc7, 0x54, 0x8d, 0x01, 0xf2, 0xb8 } }, "");

static cfg_string cfg_waiting_starts({ 0x27c4e9b1, 0x8f5a, 0x4d36, { 0xb4, 0x1c, 0x6a, 0xe0, 0x93, 0x7d, 0x58, 0x0f } }, "");

static const CheckOption report_options[] = {
    { IDC_REP_STARTS, cfg_report_starts, false },
    { IDC_REP_LENGTHS, cfg_report_lengths, false },
};

static std::mutex g_opened_mutex;
static std::map<std::string, StreamInfo> g_opened;  // by path, until playback reaches the file

void stream_opened(const char* path, const StreamInfo& stream) {
    if (!cfg_report_starts && !cfg_report_lengths) return;
    std::lock_guard<std::mutex> lock(g_opened_mutex);
    g_opened[path] = stream;
}

static std::optional<StreamInfo> take_opened(const char* path) {
    std::lock_guard<std::mutex> lock(g_opened_mutex);
    const auto node = g_opened.extract(path);
    if (node.empty()) return std::nullopt;
    return node.mapped();
}

// Reports of one kind that wait in a setting until Qobuz takes them. Main thread only, and it lives as long as the plugin.
class Outbox {
public:
    using Send = void (QobuzAPI::*)(const nlohmann::json&, const std::string&, abort_callback&);

    Outbox(cfg_bool& wanted, cfg_string& stored, size_t batch, Send send) : m_wanted(wanted), m_stored(stored), m_batch(batch), m_send(send) {}

    size_t size() { return waiting().size(); }
    const std::string& last_result() const { return m_last_result; }

    void add(const nlohmann::json& report) {
        waiting().add(report);
        store();
    }
    void forget() {
        m_waiting = ReportQueue();
        store();
    }

    void send_waiting() {
        if (m_sending || !size() || !m_wanted) return;
        m_sending = true;
        fb2k::splitTask([this, reports = waiting().next(m_batch), account = current_account()] {
            std::string problem;
            auto answer = ReportAnswer::none;
            try {
                (g_qobuz_api.*m_send)(reports, account, fb2k::mainAborter());
                answer = ReportAnswer::accepted;
            } catch (exception_qobuz_refused const& e) {
                problem = e.what();
                answer = ReportAnswer::refused;
            } catch (std::exception const& e) {
                problem = e.what();
            }
            fb2k::inMainThread([=, this] { answered(reports, answer, problem); });
        });
    }

private:
    void answered(const nlohmann::json& reports, ReportAnswer answer, const std::string& problem) {
        m_sending = false;
        if (!problem.empty()) log_problem("play report: " + problem);
        m_last_result = answer == ReportAnswer::accepted ? "Qobuz accepted the last one."
                      : answer == ReportAnswer::refused  ? "Qobuz refused one - see the console."
                                                         : "The last one could not be sent - see the console.";
        waiting().answered(reports, answer);
        store();
        // Without an answer, the next play tries again.
        if (answer != ReportAnswer::none) send_waiting();
    }

    ReportQueue& waiting() {
        if (!m_waiting) m_waiting.emplace(m_stored.get().c_str());
        m_waiting->use(current_account());
        return *m_waiting;
    }
    void store() { m_stored.set(waiting().text().c_str()); }

    cfg_bool& m_wanted;
    cfg_string& m_stored;
    size_t m_batch;
    Send m_send;
    std::optional<ReportQueue> m_waiting;
    std::string m_last_result;
    bool m_sending = false;
};

// Main thread only.
class Reporter {
public:
    void started(const char* path, double length) {
        ended();
        const auto stream = take_opened(path);
        if (!stream) return;
        g_qobuz_api.forget_stream(stream->track_id);
        const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        m_listen.emplace(*stream, now, length, cfg_report_lengths);
        if (cfg_report_lengths && stream->token.empty()) log_problem("play report: Qobuz gave no code for this stream, so how long you listen cannot be reported.");
        m_report_play = cfg_report_starts;
    }
    void moved(double position) {
        if (!m_listen) return;
        m_listen->moved(position);
        if (!m_listen->take_played() || !m_report_play || m_listen->stream.account != current_account()) return;
        m_plays.add(play_report(m_listen->stream, m_listen->started_ms));
        m_plays.send_waiting();
    }
    void seeked(double position) { if (m_listen) m_listen->seeked(position); }

    void ended() {
        if (!m_listen) return;
        const Listen listen = *m_listen;
        m_listen.reset();
        if (const auto report = length_report(listen); report && listen.stream.account == current_account()) m_lengths.add(*report);
    }

    void send_waiting() {
        m_plays.send_waiting();
        m_lengths.send_waiting();
    }

    // Unticking a box also covers the track that is playing.
    void forget_unticked() {
        if (!cfg_report_starts) {
            m_report_play = false;
            m_plays.forget();
        }
        if (!cfg_report_lengths) {
            if (m_listen) m_listen->wanted = false;
            m_lengths.forget();
        }
    }

    std::string status() { return line("Plays", m_plays) + line("Listening time", m_lengths); }

private:
    static std::string line(const char* name, Outbox& outbox) {
        const size_t count = outbox.size();
        if (outbox.last_result().empty() && !count) return "";
        return std::string(name) + ":" + (outbox.last_result().empty() ? "" : " " + outbox.last_result()) +
               (count ? " " + std::to_string(count) + " waiting to be sent." : "") + "\n";
    }

    std::optional<Listen> m_listen;
    bool m_report_play = false;  // whether it was ticked when the track started
    // Plays go one at a time, so a refused one never holds up another.
    Outbox m_plays{ cfg_report_starts, cfg_waiting_starts, 1, &QobuzAPI::report_plays };
    Outbox m_lengths{ cfg_report_lengths, cfg_waiting_lengths, ReportQueue::batch, &QobuzAPI::report_lengths };
};

static Reporter& reporter() {
    static Reporter instance;
    return instance;
}

class ReportPlayback : public play_callback_static {
public:
    unsigned get_flags() override { return flag_on_playback_new_track | flag_on_playback_stop | flag_on_playback_seek | flag_on_playback_time; }

    void on_playback_new_track(metadb_handle_ptr track) noexcept override {
        reporter().started(track->get_path(), track->get_length());
        reporter().send_waiting();
    }
    void on_playback_stop(play_control::t_stop_reason reason) noexcept override {
        reporter().ended();
        // What is still waiting is stored, and goes out after the next start.
        if (reason != play_control::stop_reason_shutting_down) reporter().send_waiting();
    }
    void on_playback_seek(double position) noexcept override { reporter().seeked(position); }
    void on_playback_time(double position) noexcept override { reporter().moved(position); }

    void on_playback_starting(play_control::t_track_command, bool) noexcept override {}
    void on_playback_pause(bool) noexcept override {}
    void on_playback_edited(metadb_handle_ptr) noexcept override {}
    void on_playback_dynamic_info(const file_info&) noexcept override {}
    void on_playback_dynamic_info_track(const file_info&) noexcept override {}
    void on_volume_change(float) noexcept override {}
};
static play_callback_static_factory_t<ReportPlayback> g_report_playback;

class ReportsPage : public SettingsPage {
public:
    static constexpr const char* name = "Play reports";
    static constexpr const GUID& guid = guid_reports_page;

    ReportsPage(HWND parent, preferences_page_callback::ptr callback) : SettingsPage(callback) {
        const INITCOMMONCONTROLSEX links = { sizeof(links), ICC_LINK_CLASS };
        InitCommonControlsEx(&links);
        open(IDD_QOBUZ_REPORTS, parent);
    }

    void apply() override {
        save(report_options);
        reporter().forget_unticked();
        m_callback->on_state_changed();
        on_timer();
    }
    void reset() override {
        show_defaults(report_options);
        m_callback->on_state_changed();
    }

private:
    bool is_changed() override { return differs(report_options); }
    void on_init() override {
        show_saved(report_options);
        on_timer();
    }
    void on_command(int, int) override { m_callback->on_state_changed(); }
    void on_timer() override {
        uSetDlgItemText(m_wnd, IDC_REP_STATUS, reporter().status().c_str());
        SetTimer(m_wnd, 1, 2000, nullptr);
    }
};
static preferences_page_factory_t<SettingsPageEntry<ReportsPage>> g_reports_page;
