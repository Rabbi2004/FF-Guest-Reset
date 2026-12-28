#include "core/backup.h"

#include <algorithm>

#include "core/crypto.h"
#include "core/json.h"
#include "core/util.h"

namespace ffg {

std::string backup_manifest_json(const BackupRecord& rec) {
    Json j = Json::object();
    j.set("schema", rec.schema);
    j.set("app", rec.app.empty() ? "FF Guest Reset" : rec.app);
    j.set("app_version", rec.app_version);
    j.set("package", rec.package);
    j.set("app_name", rec.app_name);
    j.set("created_at", rec.created_at);
    j.set("created_unix", rec.created_unix);
    j.set("guest_uid", rec.guest_uid);
    j.set("guest_password", rec.guest_password);
    j.set("openid", rec.openid);
    j.set("backup_folder", rec.backup_folder);
    Json files = Json::array();
    for (const auto& f : rec.files) {
        Json fj = Json::object();
        fj.set("path", f.path);
        fj.set("size", f.size);
        fj.set("sha256", f.sha256);
        files.push(fj);
    }
    j.set("files", files);
    j.set("notes",
          "Verified snapshot of the guest login data taken before reset. Game files are not included.");
    return j.dump(2) + "\n";
}

std::string backup_info_json(const BackupRecord& rec) {
    // Compatible with the info.json written by the older Python version, plus extras.
    Json guest = Json::object();
    guest.set("guest_uid", rec.guest_uid.empty() ? Json(nullptr) : Json(rec.guest_uid));
    guest.set("guest_password", rec.guest_password.empty() ? Json(nullptr) : Json(rec.guest_password));
    guest.set("openid", rec.openid.empty() ? Json(nullptr) : Json(rec.openid));
    Json j = Json::object();
    j.set("package", rec.package);
    j.set("app_name", rec.app_name);
    j.set("backed_up_at", rec.created_at);
    j.set("created_unix", rec.created_unix);
    j.set("app_version", rec.app_version);
    j.set("guest_uid", rec.guest_uid);
    j.set("backup_schema", rec.schema);
    j.set("guest", guest);
    return j.dump(2) + "\n";
}

std::optional<BackupRecord> parse_backup_manifest(const std::string& json_text, std::string* error) {
    auto fail = [&](const std::string& e) -> std::optional<BackupRecord> {
        if (error) *error = e;
        return std::nullopt;
    };
    auto j = Json::parse(json_text);
    if (!j || !j->is_object()) return fail("manifest is not valid JSON");
    BackupRecord rec;
    rec.schema = static_cast<int>(j->get_int("schema", 0));
    if (rec.schema != 2) return fail("unsupported backup manifest schema");
    rec.app = j->get_string("app");
    rec.app_version = j->get_string("app_version");
    rec.package = j->get_string("package");
    rec.app_name = j->get_string("app_name");
    rec.created_at = j->get_string("created_at");
    rec.created_unix = j->get_int("created_unix", 0);
    rec.guest_uid = j->get_string("guest_uid");
    rec.guest_password = j->get_string("guest_password");
    rec.openid = j->get_string("openid");
    rec.backup_folder = j->get_string("backup_folder");
    const Json* files = j->find("files");
    if (rec.package.empty()) return fail("manifest has no package");
    if (!files || !files->is_array() || files->as_array().empty()) return fail("manifest has no files");
    for (const auto& fj : files->as_array()) {
        if (!fj.is_object()) return fail("invalid file entry");
        BackupFile f;
        f.path = fj.get_string("path");
        f.size = fj.get_uint("size", 0);
        f.sha256 = to_lower(fj.get_string("sha256"));
        if (f.path.empty() || f.path.find("..") != std::string::npos || f.path.find(':') != std::string::npos ||
            (!f.path.empty() && (f.path[0] == '/' || f.path[0] == '\\'))) {
            return fail("unsafe file path in manifest");
        }
        if (f.sha256.size() != 64) return fail("invalid file hash in manifest");
        rec.files.push_back(std::move(f));
    }
    return rec;
}

BackupVerifyResult verify_backup_dir(const std::filesystem::path& dir) {
    BackupVerifyResult res;
    auto fail = [&](const std::string& e) {
        res.ok = false;
        res.error = e;
        return res;
    };
    if (!dir_exists(dir)) return fail("Backup folder does not exist");
    fs::path manifest_path = dir / L"backup_manifest.json";
    fs::path manifest_hash_path = dir / L"manifest.sha256";
    auto manifest_text = read_file_text(manifest_path);
    if (!manifest_text) return fail("backup_manifest.json is missing or unreadable");

    res.manifest_sha256 = sha256_hex(*manifest_text);
    auto stored_hash = read_file_text(manifest_hash_path);
    if (!stored_hash) return fail("manifest.sha256 is missing");
    if (!constant_time_equal(to_lower(trim(*stored_hash)), res.manifest_sha256)) {
        return fail("backup manifest checksum does not match (the backup was modified or corrupted)");
    }
    std::string perr;
    auto rec = parse_backup_manifest(*manifest_text, &perr);
    if (!rec) return fail(perr);
    res.record = *rec;

    bool has_tar = false, has_info = false;
    for (const auto& f : rec->files) {
        fs::path p = dir / path_from_utf8(f.path);
        if (f.path == "shared_prefs.tar.gz") has_tar = true;
        if (f.path == "info.json") has_info = true;
        auto sz = ffg::file_size(p);
        if (!sz) return fail("Missing backup file: " + f.path);
        if (*sz != f.size) return fail("Size mismatch for " + f.path + " (expected " + std::to_string(f.size) +
                                       ", found " + std::to_string(*sz) + ")");
        std::string herr;
        auto h = sha256_file_hex(p, &herr);
        if (!h) return fail(herr);
        if (!constant_time_equal(*h, f.sha256)) return fail("SHA-256 mismatch for " + f.path);
        if (f.path == "shared_prefs.tar.gz") {
            auto bytes = read_file_bytes(p);
            if (!bytes || bytes->size() < 2 || (*bytes)[0] != 0x1F || (*bytes)[1] != 0x8B) {
                return fail("shared_prefs.tar.gz is not a valid gzip archive");
            }
        }
        res.files_checked++;
        res.total_bytes += *sz;
    }
    if (!has_tar) return fail("manifest does not list shared_prefs.tar.gz");
    if (!has_info) return fail("manifest does not list info.json");
    // info.json must itself parse and agree with the manifest.
    auto info_text = read_file_text(dir / L"info.json");
    if (!info_text) return fail("info.json is missing");
    auto info_j = Json::parse(*info_text);
    if (!info_j || !info_j->is_object()) return fail("info.json is not valid JSON");
    if (info_j->get_string("package") != rec->package) return fail("info.json package does not match manifest");
    res.ok = true;
    return res;
}

bool validate_old_guest(const BackupRecord& rec, const std::string& package, const std::string& wanted_uid,
                        const std::string& wanted_password, std::string* error) {
    auto fail = [&](const std::string& e) {
        if (error) *error = e;
        return false;
    };
    if (rec.schema != 2) return fail("Unsupported backup schema");
    if (rec.package.empty()) return fail("This backup does not record which game it belongs to.");
    if (!package.empty() && rec.package != package) {
        return fail("This backup belongs to " + (rec.app_name.empty() ? rec.package : rec.app_name) + " (" +
                    rec.package + "), not the selected game.");
    }
    if (rec.guest_uid.empty()) return fail("This backup does not contain a guest ID.");
    if (!wanted_uid.empty() && rec.guest_uid != wanted_uid) {
        return fail("The selected backup belongs to guest ID " + rec.guest_uid + ", not " + wanted_uid + ".");
    }
    if (!wanted_password.empty() && !rec.guest_password.empty() && wanted_password != rec.guest_password) {
        return fail("The guest password does not match the saved backup for guest ID " + rec.guest_uid + ".");
    }
    return true;
}

int64_t parse_unix_from_backup_name(const std::string& name) {
    // <package>_<guestUid|noguest>_<YYYYMMDD>-<HHMMSS>[-NN]
    size_t dash = name.rfind('-');
    if (dash == std::string::npos || dash < 8) return 0;
    std::string date = name.substr(dash - 8, 8);
    std::string time = name.substr(dash + 1, 6);
    if (date.find_first_not_of("0123456789") != std::string::npos) return 0;
    if (time.find_first_not_of("0123456789") != std::string::npos) return 0;
    std::tm tmv{};
    tmv.tm_year = std::stoi(date.substr(0, 4)) - 1900;
    tmv.tm_mon = std::stoi(date.substr(4, 2)) - 1;
    tmv.tm_mday = std::stoi(date.substr(6, 2));
    tmv.tm_hour = std::stoi(time.substr(0, 2));
    tmv.tm_min = std::stoi(time.substr(2, 2));
    tmv.tm_sec = std::stoi(time.substr(4, 2));
    tmv.tm_isdst = -1;
    std::time_t t = std::mktime(&tmv);
    return t > 0 ? static_cast<int64_t>(t) : 0;
}

std::vector<BackupSummary> scan_backups(const std::filesystem::path& root) {
    std::vector<BackupSummary> out;
    if (!dir_exists(root)) return out;
    for (const auto& d : list_subdirs(root)) {
        BackupSummary s;
        s.name = path_utf8(d.filename());
        s.path = path_utf8(d);
        fs::path manifest = d / L"backup_manifest.json";
        if (file_exists(manifest)) {
            auto r = verify_backup_dir(d);
            s.legacy = false;
            s.verified = r.ok;
            s.guest_uid = r.ok ? r.record.guest_uid : "";
            s.guest_password = r.ok ? r.record.guest_password : "";
            s.package = r.ok ? r.record.package : "";
            s.app_name = r.ok ? r.record.app_name : "";
            s.created_at = r.ok ? r.record.created_at : "";
            s.created_unix = r.ok ? r.record.created_unix : parse_unix_from_backup_name(s.name);
            if (!r.ok) continue;  // corrupted / incomplete backup folder is not counted
        } else if (file_exists(d / L"info.json")) {
            // Legacy backup written by the earlier Python version.
            auto text = read_file_text(d / L"info.json");
            if (!text) continue;
            auto j = Json::parse(*text);
            if (!j || !j->is_object()) continue;
            s.legacy = true;
            s.verified = true;
            s.package = j->get_string("package");
            s.app_name = j->get_string("app_name");
            s.created_at = j->get_string("backed_up_at");
            s.created_unix = parse_unix_from_backup_name(s.name);
            if (const Json* g = j->find("guest"); g && g->is_object()) {
                if (const Json* u = g->find("guest_uid"); u && u->is_string()) s.guest_uid = u->as_string();
                if (const Json* p = g->find("guest_password"); p && p->is_string()) s.guest_password = p->as_string();
            }
        } else {
            continue;
        }
        out.push_back(std::move(s));
    }
    std::sort(out.begin(), out.end(), [](const BackupSummary& a, const BackupSummary& b) {
        if (a.created_unix != b.created_unix) return a.created_unix > b.created_unix;
        return a.name > b.name;
    });
    return out;
}

}  // namespace ffg
