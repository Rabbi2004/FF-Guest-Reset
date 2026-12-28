// Online update system: signed manifest, HTTPS download, SHA-256 verification
// and a self-contained updater mode (--apply-update) that swaps the EXE and
// relaunches the new version without touching user data or backups.
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ffg {

struct UpdateInfo {
    std::string version;
    std::string published;
    std::string notes;
    std::string url;
    std::string sha256;       // lowercase hex
    uint64_t size = 0;
    std::string min_version;  // optional
    std::string signature;    // base64 DER ECDSA P-256
};

enum class UpdateCheckStatus { UpdateAvailable, UpToDate, NotConfigured, Error };

struct UpdateCheckResult {
    UpdateCheckStatus status = UpdateCheckStatus::Error;
    UpdateInfo info;
    std::string error;
    std::string current_version;
};

// Canonical byte string that is signed by the release key.
std::string build_update_payload(const UpdateInfo& info);

// Validate and verify a parsed manifest (schema, fields, pinned ECDSA signature).
bool parse_update_manifest(const std::string& json_text, UpdateInfo& out, std::string* error = nullptr);

// Compare dotted numeric versions: -1 if a<b, 0 if equal, +1 if a>b.
int compare_versions(const std::string& a, const std::string& b);
bool is_valid_version(const std::string& v);

// Fetch + verify the feed (blocking, run from a worker thread).
UpdateCheckResult check_for_updates(const std::string& feed_url, const std::string& current_version);

struct DownloadResult {
    enum class Status { Ok, Cancelled, Failed } status = Status::Failed;
    std::string error;
    std::string sha256;
    std::filesystem::path path;
};

// Download the update to `dest_exe` and verify size + SHA-256 + PE header.
DownloadResult download_update(const UpdateInfo& info, const std::filesystem::path& dest_exe,
                               const std::function<bool()>& cancelled,
                               const std::function<void(uint64_t, uint64_t)>& progress);

std::filesystem::path updates_root();
std::filesystem::path staging_dir(const std::string& version);

// Copy the running EXE to a temporary updater and launch it.  On success the
// caller should exit the message loop immediately.
bool launch_updater(const UpdateInfo& info, const std::filesystem::path& staged_exe, std::string* error = nullptr);

// Updater helper mode.  Returns true when the process handled --apply-update
// and should exit with the returned code.
int run_apply_update(const std::vector<std::wstring>& args, int start_index);

void cleanup_old_updates(const std::string& keep_version);
void write_update_log(const std::string& line);
std::string current_version();

}  // namespace ffg
