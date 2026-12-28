#include "core/config.h"

#include <algorithm>

#include "core/json.h"
#include "core/util.h"

namespace ffg {

fs::path config_dir() {
    if (auto env = get_env("FFGR_CONFIG_DIR"); env && !env->empty()) return path_from_utf8(*env);
    return roaming_appdata_dir() / L"FFGuestReset";
}

fs::path config_file() {
    return config_dir() / L"config.json";
}

fs::path app_data_dir() {
    if (auto env = get_env("FFGR_DATA_DIR"); env && !env->empty()) return path_from_utf8(*env);
    return local_appdata_dir() / L"FFGuestReset";
}

fs::path default_backup_dir() {
    return profile_dir() / L"FF_Guest_Reset_Backups";
}

AppConfig AppConfig::defaults() {
    AppConfig c;
    c.backup_dir = path_utf8(default_backup_dir());
    c.update_url = FFGR_DEFAULT_UPDATE_URL;
    return c;
}

AppConfig AppConfig::load() {
    AppConfig c = defaults();
    auto text = read_file_text(config_file());
    if (!text) return c;
    auto j = Json::parse(*text);
    if (!j || !j->is_object()) return c;

    std::string bd = j->get_string("backup_dir");
    if (!bd.empty()) c.backup_dir = bd;
    const int cfg_version = static_cast<int>(j->get_int("config_version", 1));
    if (cfg_version >= 4) {
        c.update_url = j->get_string("update_url", c.update_url);
        c.rotate_gaid = j->get_bool("rotate_gaid", c.rotate_gaid);
    } else {
        // v4 migration: the update feed defaults to the URL embedded at build
        // time when the saved URL is empty, and ad-ID rotation becomes opt-in
        // so a reset changes nothing except the guest identity.
        const std::string saved_url = j->get_string("update_url", "");
        if (!saved_url.empty()) c.update_url = saved_url;
        c.rotate_gaid = false;
    }
    c.auto_check_updates = j->get_bool("auto_check_updates", c.auto_check_updates);
    c.auto_open_game = j->get_bool("auto_open_game", c.auto_open_game);
    if (const Json* d = j->find("dismissed_updates"); d && d->is_array()) {
        for (const auto& v : d->as_array()) {
            if (v.is_string() && !v.as_string().empty()) c.dismissed_updates.push_back(v.as_string());
        }
    }
    // Window size is only restored from configs written by the compact UI
    // (config_version >= 3); older saved sizes belonged to larger layouts.
    if (cfg_version >= 3) {
        int w = static_cast<int>(j->get_int("window_width", c.window_width));
        int h = static_cast<int>(j->get_int("window_height", c.window_height));
        if (w >= 660 && w <= 6000) c.window_width = w;
        if (h >= 500 && h <= 4000) c.window_height = h;
    }
    return c;
}

bool AppConfig::save(std::string* error) const {
    fs::path dir = config_dir();
    if (!ensure_dir(dir)) {
        if (error) *error = "Cannot create settings folder: " + path_utf8(dir);
        return false;
    }
    Json j = Json::object();
    j.set("config_version", 4);
    j.set("backup_dir", backup_dir);
    j.set("update_url", update_url);
    j.set("auto_check_updates", auto_check_updates);
    j.set("auto_open_game", auto_open_game);
    j.set("rotate_gaid", rotate_gaid);
    // Kept false so an older build reading this file cannot rotate the Android ID either.
    j.set("rotate_ids", false);
    Json arr = Json::array();
    for (const auto& s : dismissed_updates) arr.push(std::string(s));
    j.set("dismissed_updates", arr);
    j.set("window_width", static_cast<int64_t>(window_width));
    j.set("window_height", static_cast<int64_t>(window_height));
    if (!write_file_atomic(config_file(), j.dump(2) + "\n")) {
        if (error) *error = "Cannot write settings file: " + path_utf8(config_file());
        return false;
    }
    return true;
}

fs::path effective_backup_dir(const AppConfig& cfg) {
    if (auto env = get_env("FFGR_BACKUP_DIR"); env && !env->empty()) return path_from_utf8(*env);
    if (!cfg.backup_dir.empty()) return path_from_utf8(cfg.backup_dir);
    return default_backup_dir();
}

std::string effective_update_url(const AppConfig& cfg) {
    if (auto env = get_env("FFGR_UPDATE_URL"); env) return *env;  // may be empty to disable
    return cfg.update_url;
}

bool is_valid_update_url(std::string_view url, std::string* reason) {
    std::string low = to_lower(std::string(url));
    if (starts_with(low, "https://")) {
        if (url.size() <= 8) {
            if (reason) *reason = "URL is incomplete";
            return false;
        }
        return true;
    }
    if (starts_with(low, "http://")) {
        // Plain HTTP is accepted only for loopback addresses (local test feeds).
        std::string rest(low.substr(7));
        size_t slash = rest.find('/');
        std::string host = slash == std::string::npos ? rest : rest.substr(0, slash);
        size_t colon = host.rfind(':');
        if (colon != std::string::npos) host = host.substr(0, colon);
        if (host == "127.0.0.1" || host == "localhost" || host == "[::1]") return true;
        if (reason) *reason = "Insecure update URL: use HTTPS (plain HTTP is only allowed for localhost)";
        return false;
    }
    if (reason) *reason = "Update URL must start with https://";
    return false;
}

}  // namespace ffg
