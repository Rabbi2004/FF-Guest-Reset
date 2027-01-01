// ADB discovery, root device access, guest backup and selective guest reset.
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "core/backup.h"
#include "core/util.h"

namespace ffg {

struct AppDef {
    std::string key;
    std::string package;
    std::string name;
    std::string short_name;
};

const std::vector<AppDef>& installed_apps();
const AppDef* app_by_key(std::string_view key);

class CoreError : public std::runtime_error {
public:
    explicit CoreError(const std::string& msg) : std::runtime_error(msg) {}
};

class BackupError : public CoreError {
public:
    explicit BackupError(const std::string& msg) : CoreError(msg) {}
};

struct GuestInfo {
    std::string uid;
    std::string password;
    std::string openid;
    bool found() const { return !uid.empty(); }
};

struct AccountRow {
    std::string db;
    std::string id;
    std::string name;
    std::string type;
};

struct ExtGuestFile {
    std::string name;
    std::string content;
};

enum class ResetStage {
    Backup,
    Stopping,
    ClearingPrefs,
    RemovingAccount,
    RestartingFramework,
    RotatingGaid,
    OpeningGame,
    Done,
};

using LogFn = std::function<void(const std::string& level, const std::string& msg)>;
using StageFn = std::function<void(ResetStage stage, const std::string& label)>;

struct ResetCallbacks {
    LogFn log;
    StageFn stage;
};

struct ResetResult {
    GuestInfo old_guest;
    std::string new_gaid;
    std::vector<std::string> removed_ext;
    std::vector<std::string> accounts_removed;
    bool playerprefs_cleaned = false;
};

struct OldLoginRequest {
    std::string package;
    std::string app_name;
    std::string guest_uid;       // guest ID to log back in to (matches the backup)
    std::string guest_password;  // optional; checked against the backup when given
    std::filesystem::path backup_dir;
    std::filesystem::path backups_root;  // where the safety backup of the current guest is stored
    std::string app_version;
};

struct OldLoginResult {
    GuestInfo previous_guest;
    GuestInfo restored_guest;
    std::string safety_backup;
    std::vector<std::string> accounts_removed;
};

enum class WatchStatus { New, Same, Timeout, Cancelled };

struct WatchResult {
    WatchStatus status = WatchStatus::Timeout;
    GuestInfo guest;
};

// Android KEYCODE_* values used by the guest naming sequence.
inline constexpr int kKeycodeEnter = 66;
inline constexpr int kKeycodeDel = 67;
inline constexpr int kKeycodeBack = 4;

// ---------------------------------------------------------------- ADB -------
class Adb {
public:
    struct Result {
        int rc = -1;
        bool timed_out = false;
        std::string out;  // UTF-8
        std::string err;  // UTF-8
    };

    explicit Adb(std::string exe_utf8) : exe_(std::move(exe_utf8)) {}
    const std::string& exe() const { return exe_; }

    Result run(const std::vector<std::string>& args, int timeout_ms = 30000);
    std::vector<std::pair<std::string, std::string>> devices();
    Result shell(const std::string& serial, const std::string& cmd, int timeout_ms = 60000);
    struct RawResult {
        int rc = -1;
        bool timed_out = false;
        std::vector<uint8_t> out;
        std::string err;
    };
    RawResult exec_out(const std::string& serial, const std::string& cmd, int timeout_ms = 120000);
    Result pull(const std::string& serial, const std::string& remote, const std::filesystem::path& local,
                int timeout_ms = 120000);
    Result push(const std::string& serial, const std::filesystem::path& local, const std::string& remote,
                int timeout_ms = 120000);

    static std::vector<std::pair<std::string, std::string>> parse_devices(const std::string& out);

private:
    std::string exe_;
};

std::optional<std::string> find_adb();

// True when FFGR_OFFLINE disables every emulator connection (UI-only runs).
bool offline_mode();

// ---------------------------------------------------------------- Device ----
class Device {
public:
    Device(std::shared_ptr<Adb> adb, std::string serial, std::string su)
        : adb_(std::move(adb)), serial_(std::move(serial)), su_(std::move(su)) {}

    const std::string& serial() const { return serial_; }
    const std::string& su() const { return su_; }

    Adb::Result sh(const std::string& cmd, int timeout_ms = 60000);
    Adb::Result root_sh(const std::string& cmd, int timeout_ms = 60000);
    std::optional<std::string> root_cat(const std::string& path);

    bool package_installed(const std::string& pkg);
    std::string package_version(const std::string& pkg);
    std::string android_id();
    GuestInfo get_guest(const std::string& pkg);

    // Backup: creates a timestamped folder (package, guest UID, time), pulls
    // shared_prefs.tar.gz + guest*.dat + account info, writes info.json,
    // backup_manifest.json and manifest.sha256, then verifies everything from
    // disk before returning.  Throws BackupError on any failure (nothing in
    // the app/device has been modified at that point).
    std::filesystem::path backup(const std::string& pkg, const std::string& app_name,
                                 const std::filesystem::path& backups_root, const std::string& app_version,
                                 const LogFn& log = {});

    // Selectively resets the guest login.  The Android ID is never modified;
    // `rotate_gaid` optionally gives Google Play services a fresh ad ID.
    ResetResult reset_guest(const std::string& pkg, bool rotate_gaid, const ResetCallbacks& cb = {});

    // Logs back in to a guest ID saved in a verified backup folder.  The
    // current guest is backed up first, stale Garena account rows are removed
    // (Android ID protected), then the saved shared_prefs + guest*.dat files
    // are restored so the game opens with the old guest ID.  Does not launch
    // the game (the caller launches + watches).
    OldLoginResult login_old_guest(const OldLoginRequest& req, const LogFn& log = {},
                                   const std::function<void(const std::string& stage)>& stage = {});

    bool launch(const std::string& pkg);
    WatchResult wait_guest_result(const std::string& pkg, const std::string& old_uid, double timeout_sec,
                                  const std::atomic_bool* cancel, double poll_sec = 2.0);

    // Input automation used by the Guest Farm: taps a screen point and reports
    // the emulator's display size (Override size wins over Physical size).
    bool tap(int x, int y);
    std::pair<int, int> screen_size();
    static std::pair<int, int> parse_wm_size(const std::string& out);

    // Typing / key events for the in-game naming sequence, plus a PNG screenshot
    // of the display used as proof that a step really happened.
    bool type_text(const std::string& text);
    bool key(int keycode, int count = 1);
    std::vector<uint8_t> screencap();
    static std::string escape_input_text(const std::string& text);

    // Helpers exposed for tests.
    static std::vector<ExtGuestFile> parse_ext_listing(const std::string& listing);
    static std::string ext_uid(const std::string& content);
    static std::vector<std::string> parse_account_types(const std::string& dumpsys, const std::string& pkg);
    static std::vector<AccountRow> parse_account_rows(const std::string& out);
    static bool is_garena_type(const std::string& type);

private:
    void reconnect_adb();
    std::vector<ExtGuestFile> ext_guest_files();
    std::vector<std::string> account_types_for_pkg(const std::string& pkg);
    std::vector<AccountRow> account_rows();
    std::vector<AccountRow> garena_rows_for_pkg(const std::string& pkg);
    std::vector<std::string> delete_garena_accounts(const std::string& pkg);
    void stop_framework();
    void start_framework();
    void restart_framework(const std::function<void()>& between);
    bool clean_playerprefs(const std::string& pkg);
    std::optional<std::string> rotate_gaid();
    // Writes the captured Android ID back after a framework restart if the
    // boot regenerated it. Returns true once the value reads back identical.
    bool restore_android_id(const std::string& want);

    std::shared_ptr<Adb> adb_;
    std::string serial_;
    std::string su_;
};

// ---------------------------------------------------------------- Manager ---
class FFManager {
public:
    std::optional<std::string> adb_path;
    std::string error;
    std::shared_ptr<Device> device;

    // Re-discovers adb, picks the first online device with root.  Thread-safe
    // when called under the caller's mutex.
    std::shared_ptr<Device> connect();

private:
    std::optional<std::string> detect_su(Adb& adb, const std::string& serial);
    std::shared_ptr<Adb> adb_;
};

}  // namespace ffg
