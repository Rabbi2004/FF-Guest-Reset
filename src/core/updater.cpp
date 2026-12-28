#include "core/updater.h"

#include "core/config.h"
#include "core/crypto.h"
#include "core/json.h"
#include "core/process.h"
#include "core/update_pubkey.h"
#include "core/util.h"
#include "core/version.h"

#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <fstream>
#include <thread>

namespace ffg {

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x00002000
#endif

std::string current_version() {
    return FFGR_VERSION_STR;
}

std::string build_update_payload(const UpdateInfo& info) {
    std::string p = "ffgr-update-v1\n";
    p += info.version + "\n";
    p += info.published + "\n";
    p += to_lower(info.sha256) + "\n";
    p += std::to_string(info.size) + "\n";
    p += info.url + "\n";
    p += info.min_version + "\n";
    p += info.notes;
    return p;
}

bool is_valid_version(const std::string& v) {
    if (v.empty() || v.size() > 24) return false;
    int dots = 0;
    bool digit_seen = false, last_dot = true;
    for (char c : v) {
        if (c >= '0' && c <= '9') {
            digit_seen = true;
            last_dot = false;
        } else if (c == '.') {
            if (last_dot || !digit_seen) return false;
            ++dots;
            last_dot = true;
        } else {
            return false;
        }
    }
    return !last_dot && dots >= 1 && dots <= 3;
}

int compare_versions(const std::string& a, const std::string& b) {
    auto parts = [](const std::string& v) {
        std::vector<long long> out;
        for (const auto& s : split(v, '.')) {
            long long n = 0;
            for (char c : s) {
                if (c >= '0' && c <= '9') n = n * 10 + (c - '0');
            }
            out.push_back(n);
        }
        return out;
    };
    auto pa = parts(a), pb = parts(b);
    size_t n = std::max(pa.size(), pb.size());
    for (size_t i = 0; i < n; ++i) {
        long long x = i < pa.size() ? pa[i] : 0;
        long long y = i < pb.size() ? pb[i] : 0;
        if (x < y) return -1;
        if (x > y) return 1;
    }
    return 0;
}

bool parse_update_manifest(const std::string& json_text, UpdateInfo& out, std::string* error) {
    auto fail = [&](const std::string& e) {
        if (error) *error = e;
        return false;
    };
    auto j = Json::parse(json_text);
    if (!j || !j->is_object()) return fail("manifest is not valid JSON");
    int64_t schema = j->get_int("schema", 0);
    if (schema != 1) return fail("unsupported manifest schema");
    UpdateInfo info;
    info.version = j->get_string("version");
    info.published = j->get_string("published");
    info.notes = j->get_string("notes");
    info.url = j->get_string("url");
    info.sha256 = to_lower(j->get_string("sha256"));
    info.min_version = j->get_string("min_version");
    info.signature = j->get_string("signature");
    const Json* sz = j->find("size");
    if (!sz || !sz->is_number()) return fail("missing size");
    info.size = sz->as_uint(0);
    if (!is_valid_version(info.version)) return fail("invalid version in manifest");
    if (!is_valid_version(current_version())) return fail("invalid current version");
    if (info.sha256.size() != 64 || !from_hex(info.sha256)) return fail("invalid sha256 in manifest");
    if (info.size == 0 || info.size > 512ULL * 1024 * 1024) return fail("invalid size in manifest");
    if (!is_valid_update_url(info.url)) {
        std::string why;
        is_valid_update_url(info.url, &why);
        return fail("unsafe download URL: " + why);
    }
    if (!info.min_version.empty() && !is_valid_version(info.min_version)) return fail("invalid min_version in manifest");
    auto sig = base64_decode(info.signature);
    if (!sig || sig->empty()) return fail("missing or invalid signature");
    std::string payload = build_update_payload(info);
    if (!ecdsa_p256_verify_der(kUpdatePublicKeyX, kUpdatePublicKeyY, payload, *sig)) {
        return fail("manifest signature verification failed (not signed by the pinned release key)");
    }
    out = std::move(info);
    return true;
}

namespace {

struct HttpUrl {
    bool https = false;
    std::wstring host;
    INTERNET_PORT port = 0;
    std::wstring path;
};

bool parse_url(const std::string& url, HttpUrl& out, std::string& err) {
    if (!is_valid_update_url(url, &err)) return false;
    std::wstring wurl = utf8_to_wide(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = static_cast<DWORD>(-1);
    uc.dwHostNameLength = static_cast<DWORD>(-1);
    uc.dwUrlPathLength = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        err = "Invalid update URL (WinHTTP could not parse it)";
        return false;
    }
    out.https = uc.nScheme == INTERNET_SCHEME_HTTPS;
    out.host.assign(uc.lpszHostName, uc.dwHostNameLength);
    out.port = uc.nPort;
    out.path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength) out.path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    if (out.path.empty()) out.path = L"/";
    return true;
}

struct HttpHandle {
    HINTERNET h = nullptr;
    HttpHandle() = default;
    explicit HttpHandle(HINTERNET x) : h(x) {}
    ~HttpHandle() {
        if (h) WinHttpCloseHandle(h);
    }
    HttpHandle(const HttpHandle&) = delete;
    HttpHandle& operator=(const HttpHandle&) = delete;
    HttpHandle(HttpHandle&& o) noexcept : h(o.h) { o.h = nullptr; }
    HttpHandle& operator=(HttpHandle&& o) noexcept {
        if (this != &o) {
            if (h) WinHttpCloseHandle(h);
            h = o.h;
            o.h = nullptr;
        }
        return *this;
    }
    explicit operator bool() const { return h != nullptr; }
};

struct HttpResponse {
    HttpHandle session, connect, request;
    DWORD status = 0;
    uint64_t content_length = 0;
};

bool http_get(const std::string& url, HttpResponse& res, std::string& err) {
    HttpUrl u;
    if (!parse_url(url, u, err)) return false;
    res.session = HttpHandle(WinHttpOpen(L"FFGuestReset/" FFGR_VERSION_WSTR, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!res.session) {
        res.session = HttpHandle(WinHttpOpen(L"FFGuestReset/" FFGR_VERSION_WSTR, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                             WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    }
    if (!res.session) {
        err = "WinHTTP initialization failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
    WinHttpSetOption(res.session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
    WinHttpSetTimeouts(res.session.h, 10000, 10000, 20000, 30000);

    res.connect = HttpHandle(WinHttpConnect(res.session.h, u.host.c_str(), u.port, 0));
    if (!res.connect) {
        err = "Could not connect to the update server (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    DWORD flags = WINHTTP_FLAG_REFRESH | (u.https ? WINHTTP_FLAG_SECURE : 0);
    res.request = HttpHandle(
        WinHttpOpenRequest(res.connect.h, L"GET", u.path.c_str(), nullptr, WINHTTP_NO_REFERER,
                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!res.request) {
        err = "Could not create the HTTP request";
        return false;
    }
    std::wstring headers = L"Accept: */*\r\nUser-Agent: FFGuestReset/" FFGR_VERSION_WSTR L"\r\nCache-Control: no-cache\r\n";
    WinHttpAddRequestHeaders(res.request.h, headers.c_str(), static_cast<DWORD>(-1),
                             WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    if (!WinHttpSendRequest(res.request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        err = "Could not send the request to the update server (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (!WinHttpReceiveResponse(res.request.h, nullptr)) {
        err = "No response from the update server (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    DWORD status = 0, len = sizeof(status);
    if (!WinHttpQueryHeaders(res.request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX)) {
        err = "Could not read the HTTP status";
        return false;
    }
    res.status = status;
    ULONGLONG clen = 0;
    len = sizeof(clen);
    if (WinHttpQueryHeaders(res.request.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER64,
                            WINHTTP_HEADER_NAME_BY_INDEX, &clen, &len, WINHTTP_NO_HEADER_INDEX)) {
        res.content_length = clen;
    }
    if (status < 200 || status >= 300) {
        err = "Update server returned HTTP " + std::to_string(status);
        return false;
    }
    return true;
}

// Reads the response body in chunks.  `on_data` returns false to abort.
bool http_read_body(HttpResponse& res, size_t max_bytes, const std::function<bool(const uint8_t*, size_t)>& on_data,
                    const std::function<bool()>& cancelled, std::string& err) {
    std::vector<uint8_t> buf(64 * 1024);
    uint64_t total = 0;
    for (;;) {
        if (cancelled && cancelled()) {
            err = "cancelled";
            return false;
        }
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(res.request.h, &avail)) {
            err = "Connection lost while reading from the update server (" + std::to_string(GetLastError()) + ")";
            return false;
        }
        if (avail == 0) break;
        DWORD want = std::min<DWORD>(avail, static_cast<DWORD>(buf.size()));
        DWORD got = 0;
        if (!WinHttpReadData(res.request.h, buf.data(), want, &got)) {
            err = "Error reading data from the update server (" + std::to_string(GetLastError()) + ")";
            return false;
        }
        if (got == 0) break;
        total += got;
        if (total > max_bytes) {
            err = "Update server response is too large";
            return false;
        }
        if (!on_data(buf.data(), got)) return false;
    }
    return true;
}

}  // namespace

UpdateCheckResult check_for_updates(const std::string& feed_url, const std::string& cur_version) {
    UpdateCheckResult result;
    result.current_version = cur_version;
    std::string url = trim(feed_url);
    if (url.empty()) {
        result.status = UpdateCheckStatus::NotConfigured;
        result.error = "No update server is configured yet.";
        return result;
    }
    std::string why;
    if (!is_valid_update_url(url, &why)) {
        result.status = UpdateCheckStatus::Error;
        result.error = why;
        return result;
    }
    HttpResponse res;
    std::string err;
    if (!http_get(url, res, err)) {
        result.status = UpdateCheckStatus::Error;
        result.error = err;
        return result;
    }
    std::string body;
    if (!http_read_body(
            res, 2 * 1024 * 1024,
            [&](const uint8_t* p, size_t n) {
                body.append(reinterpret_cast<const char*>(p), n);
                return true;
            },
            nullptr, err)) {
        result.status = UpdateCheckStatus::Error;
        result.error = err;
        return result;
    }
    UpdateInfo info;
    std::string parse_err;
    if (!parse_update_manifest(body, info, &parse_err)) {
        result.status = UpdateCheckStatus::Error;
        result.error = "Update manifest rejected: " + parse_err;
        return result;
    }
    result.info = info;
    if (compare_versions(info.version, cur_version) > 0) {
        result.status = UpdateCheckStatus::UpdateAvailable;
    } else {
        result.status = UpdateCheckStatus::UpToDate;
    }
    return result;
}

std::filesystem::path updates_root() {
    return app_data_dir() / L"updates";
}

std::filesystem::path staging_dir(const std::string& version) {
    return updates_root() / path_from_utf8(sanitize_component(version));
}

DownloadResult download_update(const UpdateInfo& info, const std::filesystem::path& dest_exe,
                               const std::function<bool()>& cancelled,
                               const std::function<void(uint64_t, uint64_t)>& progress) {
    DownloadResult out;
    auto fail = [&](const std::string& e) {
        out.status = DownloadResult::Status::Failed;
        out.error = e;
        return out;
    };
    if (!info.url.empty() && !is_valid_update_url(info.url)) {
        return fail("Refusing to download from an insecure URL (HTTPS required)");
    }
    std::error_code ec;
    std::filesystem::create_directories(dest_exe.parent_path(), ec);
    std::filesystem::path part = dest_exe;
    part += L".part";
    std::error_code ec2;
    std::filesystem::remove(part, ec2);

    HttpResponse res;
    std::string err;
    if (!http_get(info.url, res, err)) return fail(err);
    if (res.content_length != 0 && info.size != 0 && res.content_length != info.size) {
        return fail("Update file size on the server does not match the signed manifest");
    }

    HANDLE file = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return fail("Cannot create the download file (" + std::to_string(GetLastError()) + ")");
    }

    Sha256 hash;
    uint64_t received = 0;
    bool write_ok = true;
    std::string read_err;
    uint64_t total = info.size ? info.size : res.content_length;
    bool ok = http_read_body(
        res, std::max<uint64_t>(info.size + 1, 512ULL * 1024 * 1024),
        [&](const uint8_t* p, size_t n) {
            DWORD written = 0;
            if (!WriteFile(file, p, static_cast<DWORD>(n), &written, nullptr) || written != n) {
                write_ok = false;
                read_err = "Disk write failed (disk full?): " + std::to_string(GetLastError());
                return false;
            }
            hash.update(p, n);
            received += n;
            if (progress) progress(received, total);
            return true;
        },
        cancelled, read_err);
    CloseHandle(file);

    auto cleanup_part = [&]() {
        std::error_code e;
        std::filesystem::remove(part, e);
    };
    if (!ok) {
        bool was_cancelled = read_err == "cancelled" || (cancelled && cancelled());
        cleanup_part();
        if (was_cancelled) {
            out.status = DownloadResult::Status::Cancelled;
            out.error = "Download cancelled";
            return out;
        }
        return fail(write_ok ? read_err : read_err);
    }
    if (received != info.size) {
        cleanup_part();
        return fail("Download incomplete: expected " + std::to_string(info.size) + " bytes, received " +
                    std::to_string(received));
    }
    std::string actual = hash.finish_hex();
    if (!constant_time_equal(actual, to_lower(info.sha256))) {
        cleanup_part();
        return fail("SHA-256 verification failed — the downloaded file does not match the signed manifest");
    }
    // Make sure the downloaded artifact is a Windows executable.
    {
        std::ifstream f(part, std::ios::binary);
        char mz[2] = {0, 0};
        f.read(mz, 2);
        if (!f || mz[0] != 'M' || mz[1] != 'Z') {
            cleanup_part();
            return fail("Downloaded file is not a valid Windows executable");
        }
    }
    if (!MoveFileExW(part.c_str(), dest_exe.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD e = GetLastError();
        cleanup_part();
        return fail("Could not finalize the downloaded update (error " + std::to_string(e) + ")");
    }
    out.status = DownloadResult::Status::Ok;
    out.sha256 = actual;
    out.path = dest_exe;
    return out;
}

void write_update_log(const std::string& line) {
    std::error_code ec;
    std::filesystem::create_directories(app_data_dir(), ec);
    std::ofstream f(app_data_dir() / L"update.log", std::ios::binary | std::ios::app);
    if (f) f << now_local("%Y-%m-%d %H:%M:%S") << "  " << line << "\n";
}

bool launch_updater(const UpdateInfo& info, const std::filesystem::path& staged_exe, std::string* error) {
    std::filesystem::path root = updates_root();
    if (!ensure_dir(root)) {
        if (error) *error = "Cannot create the update folder: " + path_utf8(root);
        return false;
    }
    // The updater is a temporary copy of the running EXE.  It lives at the root
    // of the updates folder so the download staging folder only holds the
    // downloaded artifact (which the updater removes after a successful swap).
    std::filesystem::path updater = root / L"updater.exe";
    std::filesystem::path me(exe_path());
    if (!CopyFileW(me.c_str(), updater.c_str(), FALSE)) {
        updater = root / path_from_utf8("updater-" + random_hex(4) + ".exe");
        if (!CopyFileW(me.c_str(), updater.c_str(), TRUE)) {
            if (error) *error = "Cannot prepare the updater (" + std::to_string(GetLastError()) + ")";
            return false;
        }
    }
    std::vector<std::wstring> args = {
        L"--apply-update",
        staged_exe.wstring(),
        me.wstring(),
        std::to_wstring(GetCurrentProcessId()),
        utf8_to_wide(info.sha256),
        utf8_to_wide(info.version),
        utf8_to_wide(current_version()),
    };
    write_update_log("launch updater: staging=" + path_utf8(staged_exe) + " target=" + path_utf8(me) + " version=" +
                     info.version);
    if (!spawn_detached(updater.wstring(), args)) {
        if (error) *error = "Cannot start the updater process (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    return true;
}

int run_apply_update(const std::vector<std::wstring>& args, int idx) {
    auto arg = [&](int i) -> std::wstring {
        return (idx + i) < static_cast<int>(args.size()) ? args[idx + i] : L"";
    };
    std::wstring staged = arg(0), target = arg(1), pid_s = arg(2), expected_sha = arg(3), new_ver = arg(4),
                  old_ver = arg(5);
    DWORD pid = static_cast<DWORD>(_wtoi(pid_s.c_str()));
    auto fail_and_exit = [&](const std::string& msg) {
        write_update_log("apply-update FAILED: " + msg);
        std::wstring text = L"The update could not be installed.\n\n" + utf8_to_wide(msg) +
                            L"\n\nYour existing version and all data/backups were left untouched.";
        message_box(nullptr, text, L"FF Guest Reset — Update failed", MB_OK | MB_ICONERROR);
        return 2;
    };
    if (staged.empty() || target.empty() || expected_sha.empty() || new_ver.empty()) {
        return fail_and_exit("Updater arguments are incomplete");
    }
    write_update_log("apply-update: waiting for pid " + std::to_string(pid) + " new=" + wide_to_utf8(new_ver));
    if (pid != 0) {
        HANDLE hp = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (hp) {
            WaitForSingleObject(hp, 90000);
            CloseHandle(hp);
        }
        Sleep(350);  // let file handles / sockets drain after process exit
    }
    if (!file_exists(staged)) return fail_and_exit("The downloaded update file is missing");
    std::string hash_err;
    auto hash = sha256_file_hex(staged, &hash_err);
    if (!hash) return fail_and_exit(hash_err.empty() ? "Could not hash the downloaded update" : hash_err);
    if (!constant_time_equal(to_lower(*hash), to_lower(wide_to_utf8(expected_sha)))) {
        return fail_and_exit("The downloaded update failed its SHA-256 integrity check");
    }

    std::filesystem::path tgt(target);
    std::filesystem::path temp = tgt;
    temp += L".update-new";
    if (!CopyFileW(staged.c_str(), temp.c_str(), FALSE)) {
        return fail_and_exit("Cannot write the new version next to the installed application (error " +
                             std::to_string(GetLastError()) + ")");
    }
    // Verify the local copy as well before replacing the running EXE.
    auto hash2 = sha256_file_hex(temp, &hash_err);
    if (!hash2 || !constant_time_equal(to_lower(*hash2), to_lower(wide_to_utf8(expected_sha)))) {
        std::error_code ec;
        std::filesystem::remove(temp, ec);
        return fail_and_exit("Local copy verification failed; installation aborted");
    }
    bool replaced = false;
    for (int attempt = 0; attempt < 24 && !replaced; ++attempt) {
        if (MoveFileExW(temp.c_str(), tgt.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            replaced = true;
            break;
        }
        Sleep(250);
    }
    if (!replaced) {
        std::error_code ec;
        std::filesystem::remove(temp, ec);
        // Best effort: start the existing version again so the user is not stranded.
        if (file_exists(tgt)) {
            spawn_detached(tgt.wstring(), {L"--skip-update-check"});
        }
        return fail_and_exit("Windows refused to replace the application file (error " +
                             std::to_string(GetLastError()) + ")");
    }
    write_update_log("apply-update: replaced " + wide_to_utf8(target) + " with v" + wide_to_utf8(new_ver));

    std::vector<std::wstring> new_args = {L"--updated-from", old_ver};
    if (!spawn_detached(target, new_args)) {
        write_update_log("apply-update: failed to relaunch new version (" + std::to_string(GetLastError()) + ")");
    }
    // Clean up the staged download; the updater copy itself is removed on the next start.
    std::error_code ec;
    std::filesystem::remove(staged, ec);
    return 0;
}

void cleanup_old_updates(const std::string& keep_version) {
    std::error_code ec;
    auto root = updates_root();
    if (!std::filesystem::is_directory(root, ec)) return;
    std::string keep = sanitize_component(keep_version);
    for (const auto& p : list_subdirs(root)) {
        // Leave the folder for the version that is currently running.
        if (path_utf8(p.filename()) == keep) continue;
        remove_all_quiet(p);
    }
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        std::string name = to_lower(path_utf8(entry.path().filename()));
        // Stale updater helper copies from earlier updates (a running helper
        // stays locked and is skipped; it is retried on the next start).
        if (starts_with(name, "updater")) std::filesystem::remove(entry.path(), ec);
    }
}

}  // namespace ffg
