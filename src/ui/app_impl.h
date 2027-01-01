// Internal shared declarations for the AppUi implementation.  The UI code is
// split across app_ui.cpp (window, events, actions), app_draw.cpp (main
// interface drawing) and app_modal.cpp (modals and toast).
#pragma once

#include <windows.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/adb.h"
#include "core/backup.h"
#include "core/config.h"
#include "core/farm.h"
#include "core/updater.h"
#include "core/util.h"
#include "core/weather.h"
#include "ui/app_ui.h"
#include "ui/d2d_util.h"

// Cinematic startup splash timing (hold full-screen, then fade into the UI).
inline constexpr double kSplashHoldSec = 3.0;
inline constexpr double kSplashFadeSec = 0.8;

#ifndef IDI_APP
#define IDI_APP 101
#endif

// Optional RCDATA PNG logo resources (embedded by build.ps1 when the matching
// files exist in resources\).  The UI falls back to drawn artwork when absent.
inline constexpr int kResLogoApp = 102;     // resources\logo.png      (title bar + EXE icon)
inline constexpr int kResLogoFFMax = 103;   // resources\ffmax_logo.png (Free Fire MAX card)
inline constexpr int kResLogoFF = 104;      // resources\ff_logo.png    (Free Fire card)
inline constexpr int kResLogoUpdate = 105;  // resources\update_logo.png (update banner / dialog)
inline constexpr int kResSplash = 106;      // resources\splash.png (cinematic startup backdrop)

namespace ui {

using namespace ffg;

constexpr UINT WM_APP_EVENTS = WM_APP + 1;
constexpr UINT_PTR kAnimTimer = 1;
inline constexpr float kTitleH = 40.0f;
inline constexpr float kFooterH = 38.0f;
inline constexpr float kUpdatePopupH = 44.0f;
// The window is locked to this compact logical size (scaled by the monitor DPI).
inline constexpr float kWinW = 660.0f;
inline constexpr float kWinH = 500.0f;
inline constexpr float kTitleBtnW = 36.0f;
inline constexpr float kTitleBtnGap = 2.0f;
inline constexpr float kTitleBtnRight = 6.0f;
inline constexpr float kTitleBtnH = 28.0f;
inline constexpr float kTitleBtnTop = 6.0f;

// One of the two custom title-bar buttons (0 = minimise, 1 = close).
inline Rect title_btn_rect(int slot, float W) {
    float r = W - kTitleBtnRight - kTitleBtnW - (1 - slot) * (kTitleBtnW + kTitleBtnGap);
    return Rect{r, kTitleBtnTop, r + kTitleBtnW, kTitleBtnTop + kTitleBtnH};
}
inline float title_btn_area_left(float W) {
    return W - kTitleBtnRight - 2.0f * kTitleBtnW - 1.0f * kTitleBtnGap;
}

// 0..1 intro animation progress (entrance fade/slide).
inline float intro_ease(double now, double born, float delay, float dur) {
    float t = static_cast<float>((now - born) - delay) / dur;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return ease_out_cubic(t);
}

// ----------------------------------------------------------------------------
// Control ids
// ----------------------------------------------------------------------------
enum : int {
    ID_NONE = 0,
    ID_MODAL_BLOCK = -1,
    ID_TITLE_MIN = 1,
    ID_TITLE_CLOSE,
    ID_REFRESH,
    ID_INJECT_FFMAX,
    ID_INJECT_FF,
    ID_TOGGLE_AUTOOPEN,
    ID_TOGGLE_ROTATE,
    ID_COPY_LOG,
    ID_CLEAR_LOG,
    ID_BACKUP_FOLDER,
    ID_SETTINGS,
    ID_CHECK_UPDATES,
    ID_BANNER_INSTALL,
    ID_BANNER_OPEN,
    ID_BANNER_CLOSE,
    ID_OPEN_FARM,
    ID_MODAL_BACKDROP = 100,
    ID_CONFIRM_CANCEL,
    ID_CONFIRM_OK,
    ID_SETTINGS_CLOSE,
    ID_SETTINGS_BROWSE,
    ID_SETTINGS_OPEN_BACKUP,
    ID_SETTINGS_URL,
    ID_SETTINGS_AUTOCHECK,
    ID_SETTINGS_AUTOOPEN,
    ID_SETTINGS_ROTATE,
    ID_SETTINGS_SAVE,
    ID_SETTINGS_CANCEL,
    ID_SETTINGS_TAB_GENERAL,
    ID_SETTINGS_TAB_OLD,
    ID_SETTINGS_OLD_UID,
    ID_SETTINGS_OLD_PASS,
    ID_SETTINGS_OLD_LOGIN,
    ID_UPDATES_CLOSE,
    ID_UPDATES_RETRY,
    ID_UPDATES_INSTALL,
    ID_UPDATES_CANCEL_DOWNLOAD,
    ID_UPDATES_OPEN_SETTINGS,
    // Guest Farm dialog
    ID_FARM_CLOSE,
    ID_FARM_START,
    ID_FARM_STOP,
    ID_FARM_OPEN_FOLDER,
    ID_FARM_GAME_FFMAX,
    ID_FARM_GAME_FF,
    ID_FARM_AUTOTAP,
    ID_FARM_COUNT,
    ID_FARM_TAP_X,
    ID_FARM_TAP_Y,
    ID_FARM_NICK_PREFIX,
    ID_FARM_NICK_START,
    // Must stay clear of the ids above: rows occupy OLD_ROW + [0..99].
    ID_SETTINGS_OLD_ROW = 400,
};

enum class BtnKind { PrimaryGold, PrimaryRed, PrimaryBlue, Secondary, SecondaryGold, Ghost, DangerGhost };

// ----------------------------------------------------------------------------
// Small helpers shared by the UI translation units
// ----------------------------------------------------------------------------
inline double mono_now() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline TextStyle mk(float size, int weight = 400, const char* fam = "Segoe UI", Align align = Align::Left) {
    TextStyle s;
    s.size = size;
    s.weight = weight;
    s.family = fam;
    s.align = align;
    return s;
}

// Single-line text vertically centred on `cy` (top-anchored inside a box).
inline void text_v(Canvas& c, const std::string& t, float x, float cy, float width, float size, int weight,
                   const char* fam, const D2D1_COLOR_F& color, Align align = Align::Left) {
    if (width <= 0.0f || t.empty()) return;
    TextStyle s = mk(size, weight, fam, align);
    float y = cy - (std::string(fam) == "Consolas" ? size * 0.49f : size * 0.73f);
    c.draw_text(t, Rect{x, y, x + width, y + size * 1.7f + 2.0f}, s, color);
}

inline void text_c(Canvas& c, const std::string& t, float cx, float cy, float size, int weight, const char* fam,
                   const D2D1_COLOR_F& color) {
    text_v(c, t, cx - 340.0f, cy, 680.0f, size, weight, fam, color, Align::Center);
}

inline float tw(Canvas& c, const std::string& t, float size, int weight, const char* fam) {
    return c.measure_text_width(t, mk(size, weight, fam));
}

// Shortens a long string in the middle with an ellipsis until it fits `max_w`.
inline std::string fit_middle(Canvas& c, const std::string& s, float max_w, const TextStyle& st) {
    if (c.measure_text_width(s, st) <= max_w) return s;
    size_t keep = s.size() * 9 / 10;
    while (keep >= 10) {
        size_t left = keep * 55 / 100;
        while (left > 0 && (static_cast<unsigned char>(s[left]) & 0xC0) == 0x80) --left;
        size_t rstart = s.size() - (keep - left);
        while (rstart < s.size() && (static_cast<unsigned char>(s[rstart]) & 0xC0) == 0x80) ++rstart;
        std::string cand = s.substr(0, left) + "\xE2\x80\xA6" + s.substr(rstart);
        if (c.measure_text_width(cand, st) <= max_w) return cand;
        keep = keep * 9 / 10;
    }
    return "\xE2\x80\xA6";
}

// Greedy word-wrap using measured text widths.
inline std::vector<std::string> wrap_paragraphs(Canvas& c, const std::string& text, float width, const TextStyle& st) {
    std::vector<std::string> out;
    for (const auto& para : split_lines(text)) {
        if (para.empty()) {
            out.push_back("");
            continue;
        }
        std::string line;
        size_t i = 0;
        while (i < para.size()) {
            size_t j = i;
            while (j < para.size() && para[j] != ' ') ++j;
            while (j < para.size() && para[j] == ' ') ++j;
            std::string word = para.substr(i, j - i);
            i = j;
            std::string cand = line + word;
            if (!line.empty() && c.measure_text_width(trim_right(cand), st) > width) {
                out.push_back(trim_right(line));
                line = word;
            } else {
                line = cand;
            }
            // Hard-split a single token that is wider than the available width.
            while (line.size() > 1 && c.measure_text_width(trim_right(line), st) > width) {
                std::string cur;
                size_t split_at = line.size();
                for (size_t k = 0; k < line.size(); ++k) {
                    cur.push_back(line[k]);
                    if (c.measure_text_width(trim_right(cur), st) > width && cur.size() > 1) {
                        cur.pop_back();
                        split_at = k;
                        break;
                    }
                }
                if (split_at == 0 || split_at >= line.size()) break;
                out.push_back(cur);
                line = line.substr(split_at);
            }
        }
        if (!trim_right(line).empty()) out.push_back(trim_right(line));
    }
    if (out.empty()) out.push_back("");
    return out;
}

inline std::string host_of_url(const std::string& url) {
    size_t p = url.find("://");
    std::string rest = p == std::string::npos ? url : url.substr(p + 3);
    size_t slash = rest.find('/');
    return slash == std::string::npos ? rest : rest.substr(0, slash);
}

inline std::string fmt_published(const std::string& iso) {
    if (iso.size() >= 16 && iso[10] == 'T') return iso.substr(0, 10) + " " + iso.substr(11, 5) + " UTC";
    return iso.size() >= 10 ? iso.substr(0, 10) : iso;
}

inline const char* level_name(const std::string& level) {
    if (level == "ok") return "OK";
    if (level == "warn") return "WARN";
    if (level == "error") return "ERROR";
    if (level == "step") return "STEP";
    return "INFO";
}

inline uint32_t level_color(const std::string& level) {
    if (level == "ok") return 0x3DB883;
    if (level == "warn") return 0xE0A33A;
    if (level == "error") return 0xE5484D;
    if (level == "step") return 0xEFA22E;
    return 0x6FA8F5;
}

inline uint32_t toast_tint(int kind) {
    switch (kind) {
        case 1: return 0x3DB883;
        case 2: return 0xE0A33A;
        case 3: return 0xE5484D;
        default: return 0x5A9CF8;
    }
}

inline const wchar_t* toast_glyph(int kind) {
    switch (kind) {
        case 1: return L"\uE73E";
        case 2: return L"\uE7BA";
        case 3: return L"\uE783";
        default: return L"\uE946";
    }
}

// ----------------------------------------------------------------------------
// Worker -> UI events
// ----------------------------------------------------------------------------
struct Ev {
    enum class Type {
        Log,
        Device,
        ResetStage,
        ResetDone,
        WatchDone,
        BackupScan,
        UpdateCheckEv,
        UpdateProgress,
        UpdateDownload,
        OldLoginStage,
        OldLoginDone,
        FarmStage,
        FarmGuest,
        FarmDone
    };
    Type type = Type::Log;

    // log
    std::string level, msg;

    // device snapshot
    bool dev_connected = false;
    std::string serial, su, android_id, error;
    struct CardSnap {
        bool installed = false;
        std::string version;
        GuestInfo guest;
    } cards[2];
    bool cards_valid = false;
    std::shared_ptr<Device> dev;

    // reset
    int idx = -1;
    ResetStage stage = ResetStage::Backup;
    std::string label;
    bool ok = false;
    std::string backup_path;
    std::vector<BackupSummary> backups;
    uint64_t backup_bytes = 0;
    int backup_files = 0;
    int fail_kind = 0;  // 1 = backup failure (reset cancelled, nothing changed)
    std::string old_uid;
    std::string new_guest_uid;

    // watch
    int watch_gen = 0;
    int watch_status = -1;  // 0 New, 1 Same, 2 Timeout, 3 Cancelled, 4 LaunchFailed
    GuestInfo guest;
    bool for_old_login = false;

    // backup scan
    std::string scan_error;

    // updates
    UpdateCheckResult check;
    bool manual = false;
    bool silent = false;
    uint64_t dl_received = 0, dl_total = 0;
    bool dl_ok = false, dl_cancelled = false;
    std::string dl_err;
    fs::path dl_path;

    // guest farm
    int farm_cycle = 0;
    int farm_saved = 0;
    bool farm_cancelled = false;
    bool farm_duplicate = false;
    std::string farm_path;
    std::string farm_name;  // in-game nickname given to this guest (empty = unnamed)
};

struct EventBus {
    std::mutex mu;
    std::deque<Ev> q;
    std::atomic<HWND> hwnd{nullptr};
    void post(Ev e) {
        {
            std::lock_guard<std::mutex> lk(mu);
            q.push_back(std::move(e));
        }
        if (HWND h = hwnd.load()) PostMessageW(h, WM_APP_EVENTS, 0, 0);
    }
    bool pop(Ev& out) {
        std::lock_guard<std::mutex> lk(mu);
        if (q.empty()) return false;
        out = std::move(q.front());
        q.pop_front();
        return true;
    }
};

inline Ev log_ev(const std::string& level, const std::string& msg) {
    Ev e;
    e.type = Ev::Type::Log;
    e.level = level;
    e.msg = msg;
    return e;
}

// ----------------------------------------------------------------------------
// Impl
// ----------------------------------------------------------------------------
struct AppUi::Impl {
    enum class UpdState { Idle, Checking, UpToDate, Available, NotConfigured, Error, Downloading };
    enum class Modal { None, Confirm, Settings, Updates, Farm };

    struct CardUi {
        bool installed = false;
        std::string version;
        GuestInfo guest;
    };
    struct DevUi {
        bool connected = false, connecting = false;
        std::string serial, su, android_id, error;
    };
    struct LogEntry {
        std::string time, level, msg;
        double t_added = 0.0;
    };
    struct VisLine {
        int entry = 0;
        std::string text;
        bool first = false;
    };
    struct ToastState {
        bool active = false;
        int kind = 0;
        std::string text;
        double born = 0.0, dur = 3.8;
        float anim = 0.f;
    };
    struct Region {
        int id;
        Rect rc;
    };

    // ---- window & canvas
    HWND hwnd_ = nullptr;
    HINSTANCE inst_ = nullptr;
    Canvas canvas_;
    float dpi_ = 96.0f;
    float scale_ = 1.0f;
    int px_w_ = 660, px_h_ = 500;
    float W_ = 660.0f, H_ = 500.0f;
    bool timer_on_ = false;
    double last_frame_ = 0.0, now_ = 0.0;
    double born_ = 0.0;
    double splash_start_ = 0.0;
    double splash_fade_begin_ = 0.0;
    float splash_fade_ = 1.0f;
    bool splash_done_ = false;
    float dt_ = 0.016f;

    // ---- config & data
    AppConfig cfg_;
    fs::path backup_dir_;
    std::string update_url_;
    std::string updated_from_;
    std::vector<BackupSummary> backups_;
    std::string backup_error_;
    bool backup_scanning_ = false;

    CardUi cards_[2];
    double guest_changed_[2] = {0.0, 0.0};
    double reset_ok_at_[2] = {0.0, 0.0};  // last successful reset per card (success glow)
    void* sp_voice_ = nullptr;            // lazily created ISpVoice for the completion voice
    DevUi dev_;
    std::shared_ptr<Device> device_;
    std::mutex dev_mu_;
    int connect_attempts_ = 0;
    bool refreshed_ok_once_ = false;

    std::shared_ptr<EventBus> bus_ = std::make_shared<EventBus>();
    std::thread connect_thread_, scan_thread_, reset_thread_, post_thread_, net_thread_, old_login_thread_,
        farm_thread_;

    // ---- reset
    int busy_idx_ = -1;
    ResetStage busy_stage_ = ResetStage::Backup;
    std::string busy_label_;
    double busy_since_ = 0.0;
    std::atomic_bool reset_running_{false};
    int confirm_idx_ = 0;

    // ---- watch for new guest
    std::shared_ptr<std::atomic_bool> watch_cancel_;
    int watch_idx_ = -1;
    int watch_gen_ = 0;
    bool watch_active_ = false;
    bool watch_for_old_login_ = false;
    std::string watch_for_old_uid_;

    // ---- guest farm (automatic guest ID creation)
    bool farm_running_ = false;
    std::shared_ptr<std::atomic_bool> farm_cancel_;
    int farm_idx_ = 0;
    int farm_cycle_ = 0;
    int farm_target_ = 0;
    int farm_created_ = 0;
    int farm_total_saved_ = 0;
    std::string farm_stage_;
    std::string farm_last_uid_;
    std::string farm_last_name_;
    std::string farm_error_;
    bool farm_auto_tap_ = true;
    int farm_game_sel_ = 0;
    std::string farm_count_str_, farm_tap_x_str_, farm_tap_y_str_;
    std::string farm_nick_prefix_str_, farm_nick_start_str_;

    // ---- activity log
    std::vector<LogEntry> log_;
    int log_version_ = 0;
    std::vector<VisLine> log_lines_;
    int log_cache_ver_ = -1;
    float log_cache_w_ = -1.0f;
    float log_content_h_ = 0.0f;
    float log_scroll_from_bottom_ = 0.0f;
    float log_scroll_view_ = 0.0f;
    Rect log_panel_rc_;
    Rect log_sb_hit_;
    Rect log_sb_track_;
    float log_sb_thumb_h_ = 0.0f;
    float log_max_scroll_ = 0.0f;
    bool log_has_scroll_ = false;
    bool log_dragging_ = false;

    // ---- updates
    UpdState upd_state_ = UpdState::Idle;
    UpdateInfo upd_info_;
    std::string upd_error_;
    bool upd_ever_checked_ = false;
    bool update_available_ = false;
    bool net_busy_ = false;
    std::shared_ptr<std::atomic_bool> net_cancel_;
    bool dl_cancelling_ = false;
    float download_progress_ = 0.0f;
    uint64_t dl_received_ = 0, dl_total_ = 0;
    bool closing_for_update_ = false;
    // Update popup: shows for kPopupSec when a newer release is detected, then
    // re-appears every kPopupEverySec while the update is still available.
    // Silent update checks run every kAutoCheckSec in the background.
    static constexpr double kPopupSec = 7.0;
    static constexpr double kPopupEverySec = 300.0;
    static constexpr double kAutoCheckSec = 300.0;
    double popup_started_ = 0.0;
    double popup_until_ = 0.0;
    double next_popup_at_ = 0.0;
    double next_check_at_ = 0.0;

    // ---- modal
    Modal modal_ = Modal::None;
    float modal_anim_ = 0.0f;
    std::string set_backup_dir_, set_update_url_, set_error_;
    bool set_auto_check_ = true, set_auto_open_ = true, set_rotate_ = false;
    int set_focus_ = 0;
    size_t set_caret_ = 0;
    Rect input_rect_[9];
    float input_scroll_[9] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    wchar_t high_surrogate_ = 0;
    bool set_sel_all_ = false;

    // ---- settings: Old Guest ID Login tab
    int set_tab_ = 0;  // 0 = General, 1 = Old Guest ID Login
    std::vector<BackupSummary> old_list_;
    int old_sel_ = -1;
    float old_list_scroll_ = 0.0f;
    float old_list_max_scroll_ = 0.0f;
    Rect old_list_rc_;
    // uid -> in-game nickname recorded by the farm (guest_ids.csv), joined onto the
    // saved-guest rows so each UID shows the name it was created with.
    std::unordered_map<std::string, std::string> old_nick_;
    // uid -> lobby level read off the proof shot (absent = never recorded).
    std::unordered_map<std::string, int> old_lvl_;
    std::string old_uid_, old_pass_, old_status_, old_error_, old_stage_;
    bool old_busy_ = false;
    bool old_success_ = false;

    // ---- banner & toast
    float banner_anim_ = 0.0f;
    ToastState toast_;

    // ---- input & hover animation
    std::vector<Region> regions_;
    int hot_ = 0;
    int active_press_ = 0;
    float mouse_x_ = -1.0f, mouse_y_ = -1.0f;
    bool mouse_tracking_ = false;
    std::unordered_map<int, float> anim_;
    std::unordered_set<int> touched_;
    std::unordered_map<int, float> toggle_anim_;

    // ========================================================================
    // Lifecycle / window (app_ui.cpp)
    // ========================================================================
    Impl();
    ~Impl();
    bool create(HINSTANCE inst, int show_cmd, std::wstring updated_from, bool skip_update_check);
    int run_loop();
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_msg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void apply_dwm();
    void on_close();
    void paint();
    void kick();
    void update_timer();
    void update_hot();
    int hit_test(float x, float y) const;
    bool scrollbar_hit(float x, float y) const;
    void drag_scrollbar(float y);

    // ========================================================================
    // Events & actions (app_ui.cpp)
    // ========================================================================
    void drain_events();
    void handle_event(const Ev& e);
    void on_device(const Ev& e);
    void on_reset_stage(const Ev& e);
    void on_reset_done(const Ev& e);
    void on_watch_done(const Ev& e);
    void on_backup_scan(const Ev& e);
    void on_update_check(const Ev& e);
    void on_update_progress(const Ev& e);
    void on_update_download(const Ev& e);
    void on_old_login_stage(const Ev& e);
    void on_old_login_done(const Ev& e);
    void on_farm_stage(const Ev& e);
    void on_farm_guest(const Ev& e);
    void on_farm_done(const Ev& e);

    void start_connect();
    void start_scan();
    void start_reset(int idx);
    void cancel_watch();
    void start_watch(int idx, const std::string& old_uid, bool for_old_login = false);
    void start_update_check(bool manual, bool silent = false);
    void start_download();
    void cancel_download();
    void request_inject(int idx);
    void request_old_login();
    void open_farm_modal();
    void start_farm();
    void stop_farm();
    void open_guest_ids_folder();
    void refresh_farm_total();
    bool farm_active() const { return farm_running_; }
    void refresh_old_list();
    void select_old_row(int index);
    bool old_login_active() const { return old_busy_ || (watch_active_ && watch_for_old_login_); }
    void on_click(int id);
    void open_modal(Modal m);
    void close_modal();
    void open_settings_modal();
    void open_updates_modal();
    void toggle_cfg_auto_open();
    void toggle_cfg_rotate();
    void save_settings();
    void browse_folder();
    void show_update_popup();
    bool popup_active() const;
    void open_backup_folder(const std::string& dir);
    void copy_log();
    void clear_log();
    std::string* active_text();
    void active_insert(const std::string& t);
    void paste_active();
    void copy_active(bool cut);
    void add_log(const std::string& level, const std::string& msg);
    void toast(int kind, const std::string& text);
    void announce_reset_done();
    std::shared_ptr<Device> device_snapshot();
    float banner_target() const;
    float hover_val(int id);
    float press_val(int id);
    float toggle_val(int id, bool on);

    // ========================================================================
    // Drawing (app_draw.cpp / app_modal.cpp)
    // ========================================================================
    void draw_all();
    void draw_background();
    void draw_titlebar();
    void draw_banner(float h);
    float draw_hero(float x, float y, float w);
    float draw_cards(float x, float y, float w, float h);
    void draw_card(int idx, const Rect& rc);
    void draw_options(float x, float y, float w, float h);
    void draw_log(float x, float y, float w, float h);
    void draw_footer();
    void rebuild_log_lines(float msg_w);
    bool draw_button(int id, const Rect& rc, const std::string& label, BtnKind kind, const wchar_t* glyph = nullptr,
                     bool enabled = true, float radius = 10.0f, float font = 12.5f, bool bolt = false,
                     bool spinner = false, bool red_dot = false);
    // Premium hover FX (stardust + lightning + crystal shimmer), clipped inside the button.
    void draw_hover_fx(int id, const Rect& rc, float radius, float alpha = 1.0f);
    void draw_toggle(int id, float x, float cy, bool on, uint32_t accent);
    void draw_input_field(int id, const Rect& rc, const std::string& text, const std::string& placeholder, int focus_id,
                          float font, const char* fam);
    void draw_modal();
    void draw_modal_confirm(const Rect& p);
    void draw_modal_settings(const Rect& p);
    void draw_modal_updates(const Rect& p);
    void draw_modal_farm(const Rect& p);
    void draw_splash();
    void draw_splash_weather(const ffg::WeatherSnapshot& wx, float cloud, float rain_amt, float fog_amt, float grey,
                             float night, float dayl, float horizon_y);
    void draw_splash_hud(const Rect& panel, const Rect& bar, float load_tx, float load_ty, const ffg::SolarInfo& sun,
                         const ffg::WeatherSnapshot& wx, double hh);
    void draw_splash_branding(const ffg::SolarInfo& sun, const ffg::WeatherSnapshot& wx, double hh, float dayl,
                              float night);
    void draw_toast();
    void state_icon(float cx, float cy, float r, uint32_t tint, const wchar_t* glyph);
};

}  // namespace ui
