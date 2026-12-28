// Guest ID backup format: per-backup manifest with SHA-256 for every file,
// strict verification, and scanning of the designated Backup folder.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ffg {

struct BackupFile {
    std::string path;  // relative to the backup folder, forward slashes
    uint64_t size = 0;
    std::string sha256;
};

struct BackupRecord {
    int schema = 2;
    std::string app;
    std::string app_version;
    std::string package;
    std::string app_name;
    std::string created_at;
    int64_t created_unix = 0;
    std::string guest_uid;
    std::string guest_password;
    std::string openid;
    std::string backup_folder;
    std::vector<BackupFile> files;
};

struct BackupVerifyResult {
    bool ok = false;
    bool legacy = false;
    std::string error;
    size_t files_checked = 0;
    uint64_t total_bytes = 0;
    std::string manifest_sha256;
    BackupRecord record;
};

struct BackupSummary {
    std::string name;
    std::string path;
    std::string package;
    std::string app_name;
    std::string guest_uid;
    std::string guest_password;
    std::string created_at;
    int64_t created_unix = 0;
    bool legacy = false;
    bool verified = false;
};

// Checks that a verified backup record belongs to `package` and can log in to
// the guest ID (and password, when given).  Returns false with a readable
// reason when the ids do not match.
bool validate_old_guest(const BackupRecord& rec, const std::string& package, const std::string& wanted_uid,
                        const std::string& wanted_password, std::string* error = nullptr);

std::string backup_manifest_json(const BackupRecord& rec);
std::string backup_info_json(const BackupRecord& rec);
std::optional<BackupRecord> parse_backup_manifest(const std::string& json_text, std::string* error = nullptr);

// Full integrity check of a backup folder: manifest checksum, every file's
// size + SHA-256, gzip/tar magic on shared_prefs.tar.gz, and presence of info.json.
BackupVerifyResult verify_backup_dir(const std::filesystem::path& dir);

// Scans the designated Backup folder; newest backups first.  Legacy backups
// from the Python version of the tool (only info.json) are also listed.
std::vector<BackupSummary> scan_backups(const std::filesystem::path& root);

int64_t parse_unix_from_backup_name(const std::string& name);

}  // namespace ffg
