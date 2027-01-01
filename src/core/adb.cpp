#include "core/adb.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <regex>
#include <set>
#include <thread>

#include "core/config.h"
#include "core/crypto.h"
#include "core/json.h"
#include "core/process.h"

namespace ffg {

using namespace std::chrono_literals;

const std::vector<AppDef>& installed_apps() {
    static const std::vector<AppDef> apps = {
        {"ffmax", "com.dts.freefiremax", "Free Fire MAX", "FF MAX"},
        {"ff", "com.dts.freefireth", "Free Fire", "FF"},
    };
    return apps;
}

const AppDef* app_by_key(std::string_view key) {
    for (const auto& a : installed_apps()) {
        if (a.key == key) return &a;
    }
    return nullptr;
}

namespace {

const char* kMsdkPrefs[] = {
    "com.garena.msdk.persist.fallback.xml",
    "com.garena.msdk.token_cache.xml",
    "com.garena.msdk.SERVICE_PREF_crypto_v2.xml",
    "com.garena.msdk_crypto_v2.xml",
};

const char* kExtGuestDir = "/sdcard/com.garena.msdk";

const char* kAccountDbs[] = {
    "/data/system_ce/0/accounts_ce.db",
    "/data/system_de/0/accounts_de.db",
    "/data/system/users/0/accounts.db",
};

const char* kSuCandidates[] = {
    "/system/xbin/bstk/su", "su", "/system/xbin/su", "/su/bin/su", "/system/bin/su",
};

std::string sql_text(const std::string& s) {
    std::string out = "char(";
    for (size_t i = 0; i < s.size(); ++i) {
        if (i) out.push_back(',');
        out += std::to_string(static_cast<unsigned char>(s[i]));
    }
    out.push_back(')');
    return out;
}

std::string sanitize_guest_part(const std::string& s) {
    return sanitize_component(s);
}

// Android IDs are hex strings; restricting to [0-9a-f] keeps the value safe to
// pass to `settings put secure android_id <id>` without shell quoting.
bool is_hex_android_id(const std::string& s) {
    if (s.size() < 4 || s.size() > 64) return false;
    for (char ch : s) {
        bool ok = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        if (!ok) return false;
    }
    return true;
}

}  // namespace

// ============================================================================
// Adb
// ============================================================================
Adb::Result Adb::run(const std::vector<std::string>& args, int timeout_ms) {
    std::vector<std::wstring> wargs;
    wargs.reserve(args.size());
    for (const auto& a : args) wargs.push_back(utf8_to_wide(a));
    ProcessResult pr = run_process(utf8_to_wide(exe_), wargs, static_cast<DWORD>(timeout_ms));
    if (!pr.started) {
        throw CoreError("adb not found or could not be started: " + exe_ + " (error " + std::to_string(pr.last_error) + ")");
    }
    if (pr.timed_out) {
        throw CoreError("adb command timed out");
    }
    Result r;
    r.rc = static_cast<int>(pr.exit_code);
    r.out = ensure_utf8(pr.out);
    r.err = ensure_utf8(pr.err);
    return r;
}

std::vector<std::pair<std::string, std::string>> Adb::parse_devices(const std::string& out) {
    std::vector<std::pair<std::string, std::string>> res;
    for (const auto& raw : split_lines(out)) {
        std::string line = trim(raw);
        if (line.empty() || starts_with(line, "List of") || starts_with(line, "*")) continue;
        std::vector<std::string> parts;
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
            if (i >= line.size()) break;
            size_t j = i;
            while (j < line.size() && line[j] != ' ' && line[j] != '\t') ++j;
            parts.push_back(line.substr(i, j - i));
            i = j;
        }
        if (parts.size() >= 2) res.emplace_back(parts[0], parts[1]);
    }
    return res;
}

std::vector<std::pair<std::string, std::string>> Adb::devices() {
    auto r = run({"devices"}, 25000);
    return parse_devices(r.out);
}

Adb::Result Adb::shell(const std::string& serial, const std::string& cmd, int timeout_ms) {
    return run({"-s", serial, "shell", cmd}, timeout_ms);
}

Adb::RawResult Adb::exec_out(const std::string& serial, const std::string& cmd, int timeout_ms) {
    std::vector<std::wstring> wargs = {L"-s", utf8_to_wide(serial), L"exec-out", utf8_to_wide(cmd)};
    ProcessResult pr = run_process(utf8_to_wide(exe_), wargs, static_cast<DWORD>(timeout_ms));
    if (!pr.started) throw CoreError("adb not found or could not be started: " + exe_);
    if (pr.timed_out) throw CoreError("adb command timed out");
    RawResult r;
    r.rc = static_cast<int>(pr.exit_code);
    r.out.assign(pr.out.begin(), pr.out.end());
    r.err = ensure_utf8(pr.err);
    return r;
}

Adb::Result Adb::pull(const std::string& serial, const std::string& remote, const std::filesystem::path& local,
                      int timeout_ms) {
    return run({"-s", serial, "pull", remote, path_utf8(local)}, timeout_ms);
}

Adb::Result Adb::push(const std::string& serial, const std::filesystem::path& local, const std::string& remote,
                      int timeout_ms) {
    return run({"-s", serial, "push", path_utf8(local), remote}, timeout_ms);
}

// True when FFGR_OFFLINE asks for a device-free session. The value is read as a
// plain flag: empty / "0" / "false" / "no" / "off" mean "not offline".
bool offline_mode() {
    auto v = get_env("FFGR_OFFLINE");
    if (!v) return false;
    std::string s = to_lower(trim(*v));
    return !s.empty() && s != "0" && s != "false" && s != "no" && s != "off";
}

std::optional<std::string> find_adb() {
    // Safety/QA switch: report "no adb" so the whole app stays device-free. The
    // environment overrides are deliberately skipped too — auto-discovery would
    // otherwise still find the emulator's HD-Adb next to its running process.
    if (offline_mode()) return std::nullopt;
    for (const char* env_name : {"FFGR_ADB", "FFG_ADB"}) {
        if (auto v = get_env(env_name); v && !v->empty()) {
            fs::path p = path_from_utf8(*v);
            if (file_exists(p)) return path_utf8(p);
        }
    }
    // Prefer the adb shipped next to a running emulator.
    auto running = running_process_paths({L"HD-Player", L"dnplayer", L"HD-Adb", L"Nox", L"MEmuPlayer", L"adb"});
    for (const auto& img : running) {
        fs::path dir = fs::path(img).parent_path();
        for (const wchar_t* name : {L"HD-Adb.exe", L"adb.exe", L"nox_adb.exe"}) {
            fs::path c = dir / name;
            if (file_exists(c)) return path_utf8(c);
        }
    }
    static const wchar_t* candidates[] = {
        L"C:\\Program Files\\BlueStacks_msi5\\HD-Adb.exe",
        L"C:\\Program Files\\BlueStacks_nxt\\HD-Adb.exe",
        L"C:\\Program Files\\BlueStacks\\HD-Adb.exe",
        L"C:\\Program Files (x86)\\BlueStacks_nxt\\HD-Adb.exe",
        L"C:\\Program Files (x86)\\BlueStacks\\HD-Adb.exe",
        L"C:\\LDPlayer\\LDPlayer9\\adb.exe",
        L"C:\\LDPlayer\\LDPlayer64\\adb.exe",
        L"C:\\LDPlayer\\LDPlayer4.0\\adb.exe",
        L"C:\\Program Files\\Microvirt\\MEmu\\adb.exe",
        L"C:\\Program Files\\Nox\\bin\\nox_adb.exe",
        L"C:\\Program Files (x86)\\Nox\\bin\\nox_adb.exe",
    };
    for (const auto* c : candidates) {
        if (file_exists(fs::path(c))) return path_utf8(fs::path(c));
    }
    for (const wchar_t* name : {L"adb", L"HD-Adb"}) {
        if (auto w = find_in_path(name)) return path_utf8(fs::path(*w));
    }
    return std::nullopt;
}

// ============================================================================
// Device — low level
// ============================================================================
Adb::Result Device::sh(const std::string& cmd, int timeout_ms) {
    return adb_->shell(serial_, cmd, timeout_ms);
}

Adb::Result Device::root_sh(const std::string& cmd, int timeout_ms) {
    if (cmd.find('\'') != std::string::npos) {
        throw CoreError("internal error: root command must not contain single quotes");
    }
    return adb_->shell(serial_, su_ + " -c '" + cmd + "'", timeout_ms);
}

std::optional<std::string> Device::root_cat(const std::string& path) {
    auto r = root_sh("cat " + path);
    if (r.rc == 0 && !r.out.empty() && r.err.find("No such file") == std::string::npos) return r.out;
    return std::nullopt;
}

void Device::reconnect_adb() {
    // Emulators such as MSI App Player / BlueStacks are reached over TCP, and a
    // framework restart drops that transport: it has to be re-opened with
    // `adb connect` before the serial shows up again.
    const bool tcp = serial_.find(':') != std::string::npos;
    try {
        adb_->run({"disconnect"}, 10000);
    } catch (...) {
    }
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (std::chrono::steady_clock::now() < deadline) {
        if (tcp) {
            try {
                adb_->run({"connect", serial_}, 8000);
            } catch (...) {
            }
        }
        try {
            auto r = adb_->run({"devices"}, 8000);
            for (const auto& [s, st] : Adb::parse_devices(r.out)) {
                if (s == serial_ && st == "device") return;
            }
        } catch (...) {
        }
        std::this_thread::sleep_for(1s);
    }
}

bool Device::package_installed(const std::string& pkg) {
    auto r = sh("pm path " + pkg);
    return r.rc == 0 && r.out.find("package:") != std::string::npos;
}

std::string Device::package_version(const std::string& pkg) {
    auto r = sh("dumpsys package " + pkg + " | grep -m1 versionName");
    std::smatch m;
    static const std::regex re(R"(versionName=(\S+))");
    if (std::regex_search(r.out, m, re)) return m[1].str();
    return {};
}

std::string Device::android_id() {
    auto r = sh("settings get secure android_id");
    return trim(r.out);
}

GuestInfo Device::get_guest(const std::string& pkg) {
    GuestInfo info;
    auto data = root_cat("/data/data/" + pkg + "/shared_prefs/com.garena.msdk.persist.fallback.xml");
    if (data) {
        static const std::regex re_uid(R"(name="com\.garena\.msdk\.guest_uid">([^<]+)<)");
        static const std::regex re_pw(R"(name="com\.garena\.msdk\.guest_password">([^<]+)<)");
        std::smatch m;
        if (std::regex_search(*data, m, re_uid)) info.uid = trim(m[1].str());
        if (std::regex_search(*data, m, re_pw)) info.password = trim(m[1].str());
    }
    auto tok = root_cat("/data/data/" + pkg + "/shared_prefs/com.garena.msdk.token_cache.xml");
    if (tok) {
        std::string txt = replace_all(*tok, "&quot;", "\"");
        static const std::regex re_open(R"re("openId"\s*:\s*"([0-9a-fA-F]+)")re");
        std::smatch m;
        if (std::regex_search(txt, m, re_open)) info.openid = m[1].str();
    }
    return info;
}

// ============================================================================
// External garena folder + AccountManager helpers
// ============================================================================
std::vector<ExtGuestFile> Device::parse_ext_listing(const std::string& listing) {
    std::vector<ExtGuestFile> out;
    static const std::regex re(R"(^guest\d+\.dat$)");
    for (const auto& raw : split_lines(listing)) {
        std::string name = trim(raw);
        if (std::regex_match(name, re)) out.push_back({name, {}});
    }
    return out;
}

std::vector<ExtGuestFile> Device::ext_guest_files() {
    auto r = root_sh(std::string("ls -1 ") + kExtGuestDir + " 2>/dev/null");
    auto files = parse_ext_listing(r.out);
    for (auto& f : files) {
        if (auto content = root_cat(std::string(kExtGuestDir) + "/" + f.name)) f.content = *content;
    }
    return files;
}

std::string Device::ext_uid(const std::string& content) {
    auto j = Json::parse(content);
    if (j && j->is_object()) {
        if (const Json* g = j->find("guest_account_info"); g && g->is_object()) {
            if (const Json* u = g->find("com.garena.msdk.guest_uid")) {
                if (u->is_string()) return u->as_string();
                if (u->is_number()) return std::to_string(u->as_int());
            }
        }
    }
    static const std::regex re(R"re("com\.garena\.msdk\.guest_uid"\s*:\s*"(\d+)")re");
    std::smatch m;
    if (std::regex_search(content, m, re)) return m[1].str();
    return {};
}

std::vector<std::string> Device::parse_account_types(const std::string& dumpsys, const std::string& pkg) {
    std::vector<std::string> types;
    static const std::regex re(R"(AuthenticatorDescription \{type=([^}]+)\}, ComponentInfo\{([^/]+)/)");
    for (std::sregex_iterator it(dumpsys.begin(), dumpsys.end(), re), end; it != end; ++it) {
        std::string atype = (*it)[1].str();
        std::string comp = (*it)[2].str();
        if (comp == pkg && starts_with(atype, "com.garena.msdk")) {
            if (std::find(types.begin(), types.end(), atype) == types.end()) types.push_back(atype);
        }
    }
    if (types.empty()) {
        if (ends_with(pkg, "freefiremax")) types.push_back("com.garena.msdk100067max");
        else types.push_back("com.garena.msdk100067");
    }
    return types;
}

std::vector<std::string> Device::account_types_for_pkg(const std::string& pkg) {
    std::string out;
    try {
        auto r = sh("dumpsys account", 30000);
        out = r.out;
    } catch (...) {
    }
    return parse_account_types(out, pkg);
}

std::vector<AccountRow> Device::parse_account_rows(const std::string& out) {
    std::vector<AccountRow> rows;
    std::string db;
    for (const auto& raw : split_lines(out)) {
        std::string line = trim(raw);
        if (line.empty()) continue;
        if (starts_with(line, "DB:")) {
            db = line.substr(3);
            continue;
        }
        auto parts = split(line, '|');
        if (db.empty() || parts.size() != 3) continue;
        if (parts[0].empty() || parts[0].find_first_not_of("0123456789") != std::string::npos) continue;
        rows.push_back({db, parts[0], parts[1], parts[2]});
    }
    return rows;
}

std::vector<AccountRow> Device::account_rows() {
    std::string script = "for db in ";
    for (const char* db : kAccountDbs) {
        script += db;
        script.push_back(' ');
    }
    script +=
        "; do if [ -f \"$db\" ]; then echo DB:$db; sqlite3 \"$db\" \"select _id||char(124)||name||char(124)||type "
        "from accounts\" 2>/dev/null; fi; done";
    auto r = root_sh(script, 30000);
    if (r.rc != 0) return {};
    return parse_account_rows(r.out);
}

bool Device::is_garena_type(const std::string& type) {
    return starts_with(type, "com.garena.msdk");
}

std::vector<AccountRow> Device::garena_rows_for_pkg(const std::string& pkg) {
    auto types = account_types_for_pkg(pkg);
    bool is_max_pkg = ends_with(pkg, "freefiremax");
    std::vector<AccountRow> rows;
    for (const auto& row : account_rows()) {
        if (!is_garena_type(row.type)) continue;
        bool is_max_type = row.type.find("max") != std::string::npos;
        bool type_listed = std::find(types.begin(), types.end(), row.type) != types.end();
        if (type_listed || is_max_type == is_max_pkg) rows.push_back(row);
    }
    return rows;
}

std::vector<std::string> Device::delete_garena_accounts(const std::string& pkg) {
    auto types = account_types_for_pkg(pkg);
    auto rows = garena_rows_for_pkg(pkg);
    for (const auto& r : rows) {
        if (std::find(types.begin(), types.end(), r.type) == types.end()) types.push_back(r.type);
    }
    std::sort(types.begin(), types.end());
    types.erase(std::unique(types.begin(), types.end()), types.end());
    std::set<std::string> names;
    for (const auto& r : rows) names.insert(r.name);
    if (types.empty()) return {};
    std::string in_clause;
    for (size_t i = 0; i < types.size(); ++i) {
        if (i) in_clause.push_back(',');
        in_clause += sql_text(types[i]);
    }
    for (const char* db : kAccountDbs) {
        try {
            root_sh(std::string("if [ -f ") + db + " ]; then sqlite3 " + db + " \"delete from accounts where type in (" +
                        in_clause + ");\"; fi",
                    30000);
        } catch (...) {
        }
    }
    return std::vector<std::string>(names.begin(), names.end());
}

// ============================================================================
// Framework restart
// ============================================================================
void Device::stop_framework() {
    try {
        root_sh("stop", 15000);
    } catch (...) {
    }
    for (int i = 0; i < 15; ++i) {
        std::this_thread::sleep_for(700ms);
        try {
            auto r = sh("getprop init.svc.zygote", 8000);
            if (r.out.find("stopped") != std::string::npos) return;
        } catch (...) {
            reconnect_adb();
        }
    }
}

void Device::start_framework() {
    for (int i = 0; i < 3; ++i) {
        try {
            auto r = root_sh("start", 15000);
            if (r.rc == 0 || r.err.find("closed") != std::string::npos) break;
        } catch (...) {
        }
        reconnect_adb();
        std::this_thread::sleep_for(1s);
    }
    // The first boot after an account cleanup rebuilds caches and can take several
    // minutes on a slow host, so wait patiently and accept either readiness signal.
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(300);
    while (std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(2s);
        Adb::Result r;
        try {
            r = sh("getprop init.svc.zygote; getprop sys.boot_completed; service check activity; pm path android",
                   12000);
        } catch (...) {
            reconnect_adb();
            continue;
        }
        if (r.rc != 0 || r.err.find("error: closed") != std::string::npos ||
            r.err.find("device offline") != std::string::npos) {
            reconnect_adb();
            continue;
        }
        bool zygote = false, activity = false, framework = false, booted = false;
        for (const auto& raw : split_lines(r.out)) {
            const std::string line = trim(raw);
            if (line == "running")
                zygote = true;
            else if (line == "1")
                booted = true;
            else if (line == "Service activity: found")
                activity = true;
            else if (starts_with(line, "package:"))
                framework = true;
        }
        if (zygote && framework && (activity || booted)) {
            std::this_thread::sleep_for(2s);
            return;
        }
    }
    throw CoreError("Android framework did not come back after the account cleanup");
}

void Device::restart_framework(const std::function<void()>& between) {
    stop_framework();
    if (between) between();
    start_framework();
}

// ============================================================================
// Backup
// ============================================================================
std::filesystem::path Device::backup(const std::string& pkg, const std::string& app_name,
                                     const std::filesystem::path& backups_root, const std::string& app_version,
                                     const LogFn& log) {
    auto say = [&](const std::string& level, const std::string& msg) {
        if (log) log(level, msg);
    };
    try {
        if (!ensure_dir(backups_root)) {
            throw BackupError("Backup folder could not be created: " + path_utf8(backups_root));
        }
        // Probe the designated folder first: a read-only / disconnected folder fails here.
        fs::path probe = backups_root / path_from_utf8(".ffgr_write_test_" + random_hex(4) + ".tmp");
        const std::string probe_data = "ffgr-backup-probe";
        if (!write_file_text(probe, probe_data)) {
            throw BackupError("Backup folder is not writable: " + path_utf8(backups_root));
        }
        auto probe_read = read_file_text(probe);
        remove_all_quiet(probe);
        if (!probe_read || *probe_read != probe_data) {
            throw BackupError("Backup folder failed the write test: " + path_utf8(backups_root));
        }

        GuestInfo guest = get_guest(pkg);
        auto ext = ext_guest_files();
        std::vector<AccountRow> acct_rows;
        try {
            acct_rows = garena_rows_for_pkg(pkg);
        } catch (...) {
        }

        std::string ts = now_local("%Y%m%d-%H%M%S");
        std::string label = guest.found() ? sanitize_guest_part(guest.uid) : "noguest";
        std::string base = pkg + "_" + label + "_" + ts;
        fs::path dest = unique_path(backups_root, base);
        if (!ensure_dir(dest)) throw BackupError("Could not create the backup folder: " + path_utf8(dest));
        bool keep_folder = false;
        struct FolderGuard {
            fs::path p;
            bool* keep;
            ~FolderGuard() {
                if (!*keep) remove_all_quiet(p);
            }
        } folder_guard{dest, &keep_folder};

        say("info", "Backing up guest data to " + path_utf8(dest) + " ...");

        // 1) shared_prefs archive via root tar, pulled over adb.
        std::string remote_tar = "/data/local/tmp/ffg_backup_" + random_hex(4) + ".tgz";
        struct RemoteGuard {
            Device* dev;
            std::string path;
            ~RemoteGuard() {
                try {
                    dev->root_sh("rm -f " + path, 15000);
                } catch (...) {
                }
            }
        } remote_guard{this, remote_tar};

        auto tar = root_sh("tar -czf " + remote_tar + " -C /data/data/" + pkg +
                               " shared_prefs && chmod 644 " + remote_tar,
                           60000);
        if (tar.rc != 0) {
            throw BackupError("Could not archive shared_prefs on the device (tar failed): " + trim(tar.err));
        }
        auto listing = root_sh("tar -tzf " + remote_tar, 30000);
        if (listing.rc != 0 || trim(listing.out).empty()) {
            throw BackupError("The preferences archive on the device is empty or unreadable");
        }
        fs::path local_tar = dest / L"shared_prefs.tar.gz";
        auto pull = adb_->pull(serial_, remote_tar, local_tar, 120000);
        if (pull.rc != 0 || !file_exists(local_tar)) {
            throw BackupError("Could not copy shared_prefs.tar.gz to the backup folder: " + trim(pull.err));
        }
        {
            auto bytes = read_file_bytes(local_tar);
            if (!bytes || bytes->size() < 16 || (*bytes)[0] != 0x1F || (*bytes)[1] != 0x8B) {
                throw BackupError("The pulled preferences archive is not a valid gzip file");
            }
        }

        // 2) shared-storage guest*.dat copies.
        for (const auto& f : ext) {
            if (f.content.empty()) continue;
            fs::path ext_dir = dest / L"garena_ext";
            if (!ensure_dir(ext_dir)) throw BackupError("Could not create the garena_ext folder in the backup");
            if (!write_file_bytes(ext_dir / path_from_utf8(f.name), f.content.data(), f.content.size())) {
                throw BackupError("Could not write garena_ext/" + f.name + " to the backup folder");
            }
        }

        // 3) account rows (text summary; credentials stay in shared_prefs).
        if (!acct_rows.empty()) {
            std::string lines;
            for (const auto& r : acct_rows) lines += r.db + "\t" + r.name + "\t" + r.type + "\n";
            if (!write_file_text(dest / L"garena_accounts.txt", lines)) {
                throw BackupError("Could not write garena_accounts.txt to the backup folder");
            }
        }

        BackupRecord rec;
        rec.schema = 2;
        rec.app = "FF Guest Reset";
        rec.app_version = app_version;
        rec.package = pkg;
        rec.app_name = app_name;
        rec.created_at = now_local("%Y-%m-%dT%H:%M:%S");
        rec.created_unix = static_cast<int64_t>(unix_now());
        rec.guest_uid = guest.uid;
        rec.guest_password = guest.password;
        rec.openid = guest.openid;
        rec.backup_folder = path_utf8(dest.filename());

        auto add_file = [&](const std::string& rel, const fs::path& p) {
            auto bytes = read_file_bytes(p);
            auto sz = ffg::file_size(p);
            if (!bytes || !sz || bytes->size() != *sz) throw BackupError("Backup file disappeared while hashing: " + rel);
            BackupFile bf;
            bf.path = rel;
            bf.size = *sz;
            bf.sha256 = sha256_hex(bytes->data(), bytes->size());
            rec.files.push_back(bf);
        };

        add_file("shared_prefs.tar.gz", local_tar);
        for (const auto& f : ext) {
            if (f.content.empty()) continue;
            add_file("garena_ext/" + f.name, dest / L"garena_ext" / path_from_utf8(f.name));
        }
        if (!acct_rows.empty()) add_file("garena_accounts.txt", dest / L"garena_accounts.txt");

        // 4) info.json (compatible with the Python version) then manifest + manifest hash.
        fs::path info_path = dest / L"info.json";
        if (!write_file_text(info_path, backup_info_json(rec))) {
            throw BackupError("Could not write info.json to the backup folder");
        }
        add_file("info.json", info_path);

        std::string manifest_text = backup_manifest_json(rec);
        fs::path manifest_path = dest / L"backup_manifest.json";
        if (!write_file_text(manifest_path, manifest_text)) {
            throw BackupError("Could not write backup_manifest.json to the backup folder");
        }
        if (!write_file_text(dest / L"manifest.sha256", sha256_hex(manifest_text) + "\n")) {
            throw BackupError("Could not write manifest.sha256 to the backup folder");
        }

        // 5) Read everything back from disk and verify integrity before the reset may start.
        auto verify = verify_backup_dir(dest);
        if (!verify.ok) throw BackupError("Backup verification failed: " + verify.error);
        if (!guest.uid.empty() && verify.record.guest_uid != guest.uid) {
            throw BackupError("Backup verification failed: guest ID mismatch in manifest");
        }
        keep_folder = true;
        say("ok", "Backup verified: " + std::to_string(verify.files_checked) + " files, " +
                      format_bytes(verify.total_bytes) + " (manifest " + verify.manifest_sha256.substr(0, 12) +
                      "...)");
        return dest;
    } catch (const BackupError&) {
        throw;
    } catch (const std::exception& e) {
        throw BackupError(std::string("Backup failed: ") + e.what());
    }
}

// ============================================================================
// Reset pipeline
// ============================================================================
bool Device::clean_playerprefs(const std::string& pkg) {
    std::string path = "/data/data/" + pkg + "/shared_prefs/" + pkg + ".v2.playerprefs.xml";
    auto st = root_sh("stat -c %u:%g " + path + " 2>/dev/null");
    std::string owner = trim(st.out);
    if (st.rc != 0 || owner.find(':') == std::string::npos) return false;
    std::string cmd =
        "sed -i \"/name=.*OpenID/d; /name=.*RNM_FIREBASE_USER_ID/d; /name=.*AND_DEV_ID_0/d\" " + path + " && chown " +
        owner + " " + path + " && chmod 660 " + path;
    auto r = root_sh(cmd);
    return r.rc == 0;
}

std::optional<std::string> Device::rotate_gaid() {
    std::string adid_path = "/data/data/com.google.android.gms/shared_prefs/adid_settings.xml";
    auto st = root_sh("stat -c %u:%g " + adid_path + " 2>/dev/null");
    std::string owner = trim(st.out);
    if (st.rc != 0 || owner.find(':') == std::string::npos) return std::nullopt;
    auto cat = root_sh("cat " + adid_path);
    static const std::regex re(R"(<string name="adid_key">([^<]+)</string>)");
    std::smatch m;
    if (!std::regex_search(cat.out, m, re)) return std::nullopt;
    std::string old = m[1].str();
    std::string neu = uuid4();
    try {
        sh("am force-stop com.google.android.gms");
    } catch (...) {
    }
    std::this_thread::sleep_for(500ms);
    auto r = root_sh("sed -i \"s/" + old + "/" + neu + "/\" " + adid_path + " && chown " + owner + " " + adid_path +
                     " && chmod 660 " + adid_path);
    if (r.rc != 0) return std::nullopt;
    return neu;
}

bool Device::restore_android_id(const std::string& want) {
    if (!is_hex_android_id(want)) return false;
    for (int attempt = 0; attempt < 5; ++attempt) {
        try {
            root_sh("settings put secure android_id " + want, 15000);
        } catch (...) {
        }
        std::this_thread::sleep_for(attempt == 0 ? 500ms : 900ms);
        try {
            if (to_lower(trim(android_id())) == want) return true;
        } catch (...) {
        }
    }
    return false;
}

ResetResult Device::reset_guest(const std::string& pkg, bool rotate_gaid, const ResetCallbacks& cb) {
    auto say = [&](const std::string& level, const std::string& msg) {
        if (cb.log) cb.log(level, msg);
    };
    auto stage = [&](ResetStage s, const std::string& label) {
        if (cb.stage) cb.stage(s, label);
    };
    if (!package_installed(pkg)) throw CoreError(pkg + " is not installed on this emulator");

    ResetResult result;
    GuestInfo old = get_guest(pkg);
    result.old_guest = old;
    std::string android_id_before;
    try {
        android_id_before = to_lower(trim(android_id()));
    } catch (...) {
    }
    if (old.found()) {
        say("info", "Current guest UID: " + old.uid);
    } else {
        say("info", "No stored guest UID in app prefs yet");
    }
    if (!android_id_before.empty()) {
        say("info", "Android ID protected (never changed by a reset): " + android_id_before);
    }

    // 1) stop the game (files stay on disk)
    stage(ResetStage::Stopping, "Stopping the game...");
    say("info", "Stopping the game (game files and downloaded data stay intact)...");
    sh("am force-stop " + pkg);
    std::this_thread::sleep_for(1s);

    // 2) remove internal MSDK guest prefs
    stage(ResetStage::ClearingPrefs, "Clearing guest login data...");
    std::string pref_paths;
    for (const char* n : kMsdkPrefs) {
        if (!pref_paths.empty()) pref_paths.push_back(' ');
        pref_paths += "/data/data/" + pkg + "/shared_prefs/" + n;
    }
    auto rm = root_sh("rm -f " + pref_paths);
    if (rm.rc != 0 && rm.rc != 1) throw CoreError("Failed to remove guest preferences");
    say("ok", "Removed MSDK guest prefs (fallback / token cache / crypto)");

    // 3) remove shared-storage guest<id>.dat copies for this account
    for (const auto& f : ext_guest_files()) {
        std::string uid = ext_uid(f.content);
        if (old.uid.empty() || uid == old.uid) {
            root_sh(std::string("rm -f ") + kExtGuestDir + "/" + f.name);
            result.removed_ext.push_back(f.name);
        }
    }
    if (!result.removed_ext.empty()) {
        say("ok", "Removed shared-storage guest backup: " + join(result.removed_ext, ", "));
    }

    // 4) drop cached account / device keys from the game's playerprefs
    result.playerprefs_cleaned = clean_playerprefs(pkg);
    if (result.playerprefs_cleaned) {
        say("ok", "Removed cached account keys (OpenID / Firebase UID / device ID) from playerprefs");
    } else {
        say("warn", "playerprefs not found - skipped that step");
    }

    // 5) remove the Garena account from Android AccountManager (needs framework restart)
    std::vector<AccountRow> acct_rows;
    try {
        acct_rows = garena_rows_for_pkg(pkg);
    } catch (...) {
    }
    if (!acct_rows.empty()) {
        std::set<std::string> names;
        for (const auto& r : acct_rows) names.insert(r.name);
        std::string joined;
        for (const auto& n : names) {
            if (!joined.empty()) joined += ", ";
            joined += n;
        }
        say("info", "Found saved Garena account in Android AccountManager (" + joined + ")");
        say("info", "Clearing it and restarting the Android framework (~20-40s)...");
        stage(ResetStage::RestartingFramework, "Restarting Android framework...");
        restart_framework([&]() {
            auto removed = delete_garena_accounts(pkg);
            result.accounts_removed.insert(result.accounts_removed.end(), removed.begin(), removed.end());
        });
        auto left = garena_rows_for_pkg(pkg);
        if (!left.empty()) throw CoreError("Could not remove the Garena account from Android AccountManager");
        say("ok", "Removed Garena account from Android AccountManager: " + join(result.accounts_removed, ", "));
    } else {
        say("info", "No Garena account stored in Android AccountManager");
    }

    // The framework restart above must never leave the emulator with a new
    // Android ID.  Some emulators regenerate it on a soft reboot, so compare
    // and write the original value back before anything else reads it.
    if (!android_id_before.empty()) {
        std::string cur;
        try {
            cur = to_lower(trim(android_id()));
        } catch (...) {
        }
        if (cur != android_id_before) {
            say("warn", "Android ID changed after the framework restart (" +
                            (cur.empty() ? std::string("unreadable") : cur) + ") - restoring the original value...");
            if (restore_android_id(android_id_before)) {
                say("ok", "Android ID restored: " + android_id_before);
            } else {
                say("error", "Could not restore the Android ID (expected " + android_id_before + ")");
            }
        }
    }

    // 6) optionally rotate the Google Advertising ID.  The Android ID is
    //    deliberately never written, so it stays identical across resets.
    if (rotate_gaid) {
        stage(ResetStage::RotatingGaid, "Rotating advertising ID...");
        try {
            auto rotated = this->rotate_gaid();
            if (rotated) {
                result.new_gaid = *rotated;
                say("ok", "Google Advertising ID rotated -> " + *rotated);
            } else {
                say("warn", "Could not rotate Google Advertising ID (step skipped)");
            }
        } catch (...) {
            say("warn", "Could not rotate Google Advertising ID (step skipped)");
        }
    } else {
        say("info", "Advertising ID rotation is off (step skipped)");
    }

    // Confirm the Android ID was not touched by the reset.
    try {
        std::string android_id_after = to_lower(trim(android_id()));
        if (!android_id_before.empty() && android_id_after != android_id_before) {
            say("warn", "Android ID changed unexpectedly: " + android_id_before + " -> " + android_id_after);
        } else if (!android_id_after.empty()) {
            say("ok", "Android ID kept unchanged: " + android_id_after);
        }
    } catch (...) {
    }

    say("ok", "Guest reset complete");
    stage(ResetStage::Done, "Guest reset complete");
    return result;
}

OldLoginResult Device::login_old_guest(const OldLoginRequest& req, const LogFn& log,
                                       const std::function<void(const std::string& stage)>& stage) {
    auto say = [&](const std::string& level, const std::string& msg) {
        if (log) log(level, msg);
    };
    auto step = [&](const std::string& label) {
        if (stage) stage(label);
    };
    const std::string& pkg = req.package;
    if (!package_installed(pkg)) throw CoreError(pkg + " is not installed on this emulator");
    if (req.backups_root.empty()) throw BackupError("Backup folder is not configured");

    step("Verifying the saved guest backup...");
    if (!file_exists(req.backup_dir / L"backup_manifest.json")) {
        throw BackupError("Legacy backups (info.json only) cannot be restored. Create a new backup first.");
    }
    auto verify = verify_backup_dir(req.backup_dir);
    if (!verify.ok) throw BackupError("Backup verification failed: " + verify.error);
    const BackupRecord& rec = verify.record;
    std::string why;
    if (!validate_old_guest(rec, pkg, req.guest_uid, req.guest_password, &why)) throw BackupError(why);
    const std::string target_uid = rec.guest_uid;
    say("ok", "Backup verified for guest ID " + target_uid + " (" + std::to_string(verify.files_checked) +
                  " files, " + format_bytes(verify.total_bytes) + ")");

    OldLoginResult result;
    result.previous_guest = get_guest(pkg);
    std::string android_id_before;
    try {
        android_id_before = to_lower(trim(android_id()));
    } catch (...) {
    }

    // 1) safety backup of whatever guest is logged in right now
    step("Creating a safety backup of the current guest...");
    {
        fs::path safety = backup(pkg, req.app_name, req.backups_root, req.app_version, log);
        result.safety_backup = path_utf8(safety);
        say("ok", "Safety backup saved: " + result.safety_backup);
    }

    // 2) stop the game
    step("Stopping the game...");
    sh("am force-stop " + pkg);
    std::this_thread::sleep_for(1s);

    // 3) remove stale Garena account rows so the game cannot pick the current guest
    std::vector<AccountRow> acct_rows;
    try {
        acct_rows = garena_rows_for_pkg(pkg);
    } catch (...) {
    }
    if (!acct_rows.empty()) {
        std::set<std::string> names;
        for (const auto& r : acct_rows) names.insert(r.name);
        say("info", "Clearing the saved Garena account row (" + join(std::vector<std::string>(names.begin(), names.end()), ", ") +
                        ") and restarting the Android framework...");
        step("Clearing the saved Garena account...");
        restart_framework([&]() {
            auto removed = delete_garena_accounts(pkg);
            result.accounts_removed.insert(result.accounts_removed.end(), removed.begin(), removed.end());
        });
        // never let the framework restart rotate the Android ID
        if (!android_id_before.empty()) {
            std::string cur;
            try {
                cur = to_lower(trim(android_id()));
            } catch (...) {
            }
            if (cur != android_id_before) {
                say("warn", "Android ID changed after the framework restart - restoring the original value...");
                if (restore_android_id(android_id_before)) {
                    say("ok", "Android ID restored: " + android_id_before);
                } else {
                    say("error", "Could not restore the Android ID (expected " + android_id_before + ")");
                }
            }
        }
        auto left = garena_rows_for_pkg(pkg);
        if (!left.empty()) throw CoreError("Could not remove the saved Garena account from Android AccountManager");
    } else {
        say("info", "No Garena account stored in Android AccountManager");
    }

    // 4) push the backup files to a temp folder on the device
    const std::string token = "ffg_login_" + random_hex(6);
    const std::string tmp_prefix = "/data/local/tmp/" + token;
    const std::string remote_tar = tmp_prefix + ".tgz";
    const std::string stage_dir = tmp_prefix + "_stage";
    const std::string old_dir = tmp_prefix + "_old";

    struct TempGuard {
        Device* dev;
        std::string tar, stage, old;
        std::vector<std::string> files;
        ~TempGuard() {
            try {
                std::string cmd = "rm -f " + tar;
                for (const auto& f : files) cmd += " " + f;
                cmd += "; rm -rf " + stage + " " + old;
                dev->root_sh(cmd, 20000);
            } catch (...) {
            }
        }
    } guard{this, remote_tar, stage_dir, old_dir, {}};

    step("Copying the backup to the emulator...");
    fs::path local_tar = req.backup_dir / L"shared_prefs.tar.gz";
    {
        auto bytes = read_file_bytes(local_tar);
        if (!bytes || bytes->size() < 16 || (*bytes)[0] != 0x1F || (*bytes)[1] != 0x8B) {
            throw BackupError("shared_prefs.tar.gz in the backup is not a valid gzip archive");
        }
    }
    auto push_tar = adb_->push(serial_, local_tar, remote_tar, 120000);
    if (push_tar.rc != 0) throw CoreError("Could not copy shared_prefs.tar.gz to the emulator: " + trim(push_tar.err));
    root_sh("chmod 644 " + remote_tar, 15000);

    // Make sure the archive only contains expected shared_prefs entries.
    auto listing = root_sh("tar -tzf " + remote_tar, 30000);
    if (listing.rc != 0 || trim(listing.out).empty()) {
        throw BackupError("The preferences archive is unreadable on the emulator");
    }
    for (const auto& raw : split_lines(listing.out)) {
        std::string e = trim(raw);
        if (e.empty()) continue;
        if (starts_with(e, "./")) e = e.substr(2);
        if (!starts_with(e, "shared_prefs/") || e.find("..") != std::string::npos) {
            throw BackupError("Unexpected entry in shared_prefs archive: " + e);
        }
    }

    // 5) restore shared-storage guest*.dat copies first (non-fatal warnings only)
    step("Restoring shared-storage guest files...");
    fs::path ext_dir = req.backup_dir / L"garena_ext";
    if (dir_exists(ext_dir)) {
        for (const auto& f : rec.files) {
            if (!starts_with(f.path, "garena_ext/")) continue;
            std::string name = f.path.substr(std::string("garena_ext/").size());
            if (name.empty() || name != sanitize_component(name)) continue;
            fs::path local = ext_dir / path_from_utf8(name);
            if (!file_exists(local)) continue;
            std::string rtmp = tmp_prefix + "_" + name;
            auto push_ext = adb_->push(serial_, local, rtmp, 60000);
            if (push_ext.rc != 0) {
                say("warn", "Could not copy garena_ext/" + name + " to the emulator");
                continue;
            }
            guard.files.push_back(rtmp);
            std::string cmd = std::string("mkdir -p ") + kExtGuestDir + "; cp " + rtmp + " " + kExtGuestDir + "/" + name +
                              " || exit 21; O=$(stat -c %u:%g " + kExtGuestDir + "); chown $O " + kExtGuestDir + "/" + name +
                              " 2>/dev/null; chmod 660 " + kExtGuestDir + "/" + name +
                              "; restorecon " + kExtGuestDir + "/" + name + " 2>/dev/null; exit 0";
            auto r = root_sh(cmd, 20000);
            if (r.rc != 0) {
                say("warn", "Could not restore shared-storage file " + name);
            } else {
                say("ok", "Restored shared-storage file: " + name);
            }
        }
    }

    // 6) atomically swap shared_prefs with the backed up copy (rollback on failure)
    step("Restoring guest preferences...");
    {
        std::string cmd = "D=/data/data/" + pkg + "; T=" + tmp_prefix +
                          "; OWNER=$(stat -c %u:%g $D); rm -rf ${T}_stage ${T}_old; mkdir -p ${T}_stage; "
                          "tar -xzf ${T}.tgz -C ${T}_stage || exit 11; test -d ${T}_stage/shared_prefs || exit 12; "
                          "if [ -d $D/shared_prefs ]; then mv $D/shared_prefs ${T}_old || exit 13; fi; "
                          "if ! mv ${T}_stage/shared_prefs $D/shared_prefs; then "
                          "if [ -d ${T}_old ]; then mv ${T}_old $D/shared_prefs; fi; exit 14; fi; "
                          "if ! chown -R $OWNER $D/shared_prefs; then rm -rf $D/shared_prefs; "
                          "if [ -d ${T}_old ]; then mv ${T}_old $D/shared_prefs; fi; exit 15; fi; "
                          "chmod 771 $D/shared_prefs; find $D/shared_prefs -type d -exec chmod 771 {} +; "
                          "find $D/shared_prefs -type f -exec chmod 660 {} +; "
                          "restorecon -R $D/shared_prefs 2>/dev/null; exit 0";
        auto r = root_sh(cmd, 90000);
        if (r.rc != 0) {
            throw CoreError("Could not restore shared_prefs on the emulator (code " + std::to_string(r.rc) + ")" +
                            (trim(r.err).empty() ? "" : ": " + trim(r.err)));
        }
        say("ok", "Guest preferences restored from backup");
    }

    // 7) confirm the restored prefs read back as the wanted guest ID
    step("Verifying the restored guest ID...");
    result.restored_guest = get_guest(pkg);
    if (result.restored_guest.uid != target_uid) {
        throw CoreError("Restored preferences show guest ID " +
                        (result.restored_guest.uid.empty() ? std::string("(none)") : result.restored_guest.uid) +
                        " instead of " + target_uid);
    }
    say("ok", "Restored guest ID verified: " + result.restored_guest.uid);
    return result;
}

bool Device::launch(const std::string& pkg) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        try {
            auto r = sh("monkey -p " + pkg + " -c android.intent.category.LAUNCHER 1", 40000);
            if (r.out.find("Events injected") != std::string::npos) return true;
        } catch (...) {
        }
        std::this_thread::sleep_for(2s);
    }
    return false;
}

WatchResult Device::wait_guest_result(const std::string& pkg, const std::string& old_uid, double timeout_sec,
                                      const std::atomic_bool* cancel, double poll_sec) {
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<long long>(timeout_sec * 1000));
    std::optional<std::chrono::steady_clock::time_point> same_since;
    while (std::chrono::steady_clock::now() < end) {
        if (cancel && cancel->load()) return {WatchStatus::Cancelled, {}};
        GuestInfo info;
        try {
            info = get_guest(pkg);
        } catch (...) {
        }
        if (info.found()) {
            if (old_uid.empty() || info.uid != old_uid) return {WatchStatus::New, info};
            auto now = std::chrono::steady_clock::now();
            if (!same_since) {
                same_since = now;
            } else if (std::chrono::duration_cast<std::chrono::milliseconds>(now - *same_since).count() >= 6000) {
                return {WatchStatus::Same, info};
            }
        } else {
            same_since.reset();
        }
        // Sleep in small slices so cancellation is quick.
        auto wake = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<long long>(poll_sec * 1000));
        while (std::chrono::steady_clock::now() < wake) {
            if (cancel && cancel->load()) return {WatchStatus::Cancelled, {}};
            std::this_thread::sleep_for(100ms);
        }
    }
    return {WatchStatus::Timeout, {}};
}

std::pair<int, int> Device::parse_wm_size(const std::string& out) {
    static const std::regex re(R"((Override|Physical) size:\s*(\d+)x(\d+))");
    std::pair<int, int> physical{0, 0}, overridden{0, 0};
    for (std::sregex_iterator it(out.begin(), out.end(), re), end; it != end; ++it) {
        const int w = std::atoi((*it)[2].str().c_str());
        const int h = std::atoi((*it)[3].str().c_str());
        if (w <= 0 || h <= 0) continue;
        if ((*it)[1].str() == "Override")
            overridden = {w, h};
        else
            physical = {w, h};
    }
    return overridden.first > 0 ? overridden : physical;
}

std::pair<int, int> Device::screen_size() {
    try {
        auto r = sh("wm size", 10000);
        return parse_wm_size(r.out);
    } catch (...) {
        return {0, 0};
    }
}

bool Device::tap(int x, int y) {
    try {
        auto r = sh("input tap " + std::to_string(x) + " " + std::to_string(y), 15000);
        return r.rc == 0;
    } catch (...) {
        return false;
    }
}

// The typed text is parsed once more by the device shell, so it is wrapped in
// single quotes: spaces survive and every metacharacter becomes inert. A literal
// apostrophe is written as the classic '\'' sequence. Plain names such as
// "Rajshahi-041" pass through untouched apart from the surrounding quotes.
std::string Device::escape_input_text(const std::string& text) {
    std::string body;
    body.reserve(text.size() + 8);
    for (char ch : text) {
        if (ch == '\n' || ch == '\r' || ch == '\t') continue;
        if (ch == '\'') {
            body += "'\\''";
        } else {
            body.push_back(ch);
        }
    }
    if (body.empty()) return std::string();
    return "'" + body + "'";
}

bool Device::type_text(const std::string& text) {
    const std::string esc = escape_input_text(text);
    if (esc.empty()) return false;
    try {
        auto r = sh("input text " + esc, 15000);
        return r.rc == 0;
    } catch (...) {
        return false;
    }
}

bool Device::key(int keycode, int count) {
    if (keycode < 0) return false;
    const int times = count > 0 ? count : 1;
    try {
        for (int i = 0; i < times; ++i) {
            auto r = sh("input keyevent " + std::to_string(keycode), 10000);
            if (r.rc != 0) return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

std::vector<uint8_t> Device::screencap() {
    try {
        auto r = adb_->exec_out(serial_, "screencap -p", 30000);
        if (r.rc != 0 || r.out.empty()) return {};
        return r.out;
    } catch (...) {
        return {};
    }
}

// ============================================================================
// FFManager
// ============================================================================
std::optional<std::string> FFManager::detect_su(Adb& adb, const std::string& serial) {
    for (const char* su : kSuCandidates) {
        try {
            auto r = adb.shell(serial, std::string(su) + " -c id", 20000);
            if (r.out.find("uid=0") != std::string::npos) return std::string(su);
        } catch (...) {
        }
    }
    return std::nullopt;
}

std::shared_ptr<Device> FFManager::connect() {
    error.clear();
    adb_path = find_adb();
    if (!adb_path) {
        error = offline_mode()
                    ? "Offline mode (FFGR_OFFLINE) - the emulator will not be touched"
                    : "adb not found - is MSI App Player / BlueStacks running?";
        adb_.reset();
        device.reset();
        return nullptr;
    }
    adb_ = std::make_shared<Adb>(*adb_path);
    std::vector<std::pair<std::string, std::string>> devs;
    try {
        devs = adb_->devices();
    } catch (const std::exception& e) {
        error = e.what();
        device.reset();
        return nullptr;
    }
    std::vector<std::string> online;
    for (const auto& [serial, state] : devs) {
        if (state == "device") online.push_back(serial);
    }
    if (online.empty()) {
        error = "No emulator connected - start MSI App Player / BlueStacks";
        device.reset();
        return nullptr;
    }
    for (const auto& serial : online) {
        if (auto su = detect_su(*adb_, serial)) {
            device = std::make_shared<Device>(adb_, serial, *su);
            return device;
        }
    }
    error = "Root (su) not found - enable Root access in the emulator settings";
    device.reset();
    return nullptr;
}

}  // namespace ffg
