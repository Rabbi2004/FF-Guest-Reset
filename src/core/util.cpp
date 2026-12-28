#include "core/util.h"

#include <bcrypt.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>

namespace ffg {

// ---------------------------------------------------------------- strings ---
std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string wide_to_utf8(std::wstring_view s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string to_lower(std::string s) {
    for (char& c : s) {
        unsigned char u = static_cast<unsigned char>(c);
        if (u >= 'A' && u <= 'Z') c = static_cast<char>(u - 'A' + 'a');
    }
    return s;
}

std::string to_upper(std::string s) {
    for (char& c : s) {
        unsigned char u = static_cast<unsigned char>(c);
        if (u >= 'a' && u <= 'z') c = static_cast<char>(u - 'a' + 'A');
    }
    return s;
}

static bool is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

std::string trim(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && is_ws(s[a])) ++a;
    while (b > a && is_ws(s[b - 1])) --b;
    return std::string(s.substr(a, b - a));
}

std::string trim_right(std::string_view s) {
    size_t b = s.size();
    while (b > 0 && is_ws(s[b - 1])) --b;
    return std::string(s.substr(0, b));
}

bool starts_with(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

bool ends_with(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

bool contains(std::string_view s, std::string_view needle) {
    return s.find(needle) != std::string_view::npos;
}

bool contains_ci(std::string_view s, std::string_view needle) {
    return to_lower(std::string(s)).find(to_lower(std::string(needle))) != std::string::npos;
}

std::string replace_all(std::string s, std::string_view from, std::string_view to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::vector<std::string> split(std::string_view s, char delim) {
    std::vector<std::string> out;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == delim) {
            out.emplace_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    return out;
}

std::vector<std::string> split_lines(std::string_view s) {
    std::vector<std::string> out;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == '\n') {
            std::string line(s.substr(start, i - start));
            if (!line.empty() && line.back() == '\r') line.pop_back();
            out.push_back(std::move(line));
            start = i + 1;
        }
    }
    return out;
}

std::string join(const std::vector<std::string>& parts, std::string_view sep) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += sep;
        out += parts[i];
    }
    return out;
}

std::string ellipsize_middle(const std::string& s, size_t max_len) {
    if (s.size() <= max_len || max_len < 8) return s;
    size_t keep = max_len - 1;
    size_t left = keep / 2, right = keep - left;
    return s.substr(0, left) + "…" + s.substr(s.size() - right);
}

std::string ellipsize_end(const std::string& s, size_t max_len) {
    if (s.size() <= max_len) return s;
    if (max_len <= 1) return "…";
    return s.substr(0, max_len - 1) + "…";
}

std::string ensure_utf8(std::string_view raw) {
    // Fast path: valid UTF-8 stays untouched.
    bool ascii = true;
    for (unsigned char c : raw) {
        if (c >= 0x80) { ascii = false; break; }
    }
    if (ascii) return std::string(raw);

    // Validate UTF-8 with MB_ERR_INVALID_CHARS.
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    if (n > 0) {
        std::wstring w(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(), static_cast<int>(raw.size()), w.data(), n);
        return wide_to_utf8(w);
    }
    // Fall back to the active ANSI code page (e.g. cp1252 / cp437 output).
    int m = MultiByteToWideChar(CP_ACP, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    if (m <= 0) return std::string(raw);
    std::wstring w(static_cast<size_t>(m), L'\0');
    MultiByteToWideChar(CP_ACP, 0, raw.data(), static_cast<int>(raw.size()), w.data(), m);
    return wide_to_utf8(w);
}

// ------------------------------------------------------------------ paths ---
std::wstring exe_path() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return {};
        if (n < buf.size() - 1) {
            buf.resize(n);
            return buf;
        }
        buf.resize(buf.size() * 2);
    }
}

fs::path exe_dir() {
    return fs::path(exe_path()).parent_path();
}

fs::path known_folder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) {
        fs::path res(p);
        CoTaskMemFree(p);
        return res;
    }
    if (p) CoTaskMemFree(p);
    return {};
}

fs::path profile_dir() {
    fs::path p = known_folder(FOLDERID_Profile);
    if (!p.empty()) return p;
    auto up = get_env("USERPROFILE");
    return up ? path_from_utf8(*up) : fs::current_path();
}

fs::path roaming_appdata_dir() {
    fs::path p = known_folder(FOLDERID_RoamingAppData);
    if (!p.empty()) return p;
    auto e = get_env("APPDATA");
    return e ? path_from_utf8(*e) : profile_dir() / L"AppData" / L"Roaming";
}

fs::path local_appdata_dir() {
    fs::path p = known_folder(FOLDERID_LocalAppData);
    if (!p.empty()) return p;
    auto e = get_env("LOCALAPPDATA");
    return e ? path_from_utf8(*e) : profile_dir() / L"AppData" / L"Local";
}

std::string path_utf8(const fs::path& p) {
    return wide_to_utf8(p.wstring());
}

fs::path path_from_utf8(std::string_view s) {
    return fs::path(utf8_to_wide(s));
}

std::optional<std::string> get_env(std::string_view name) {
    std::wstring wname = utf8_to_wide(name);
    DWORD n = GetEnvironmentVariableW(wname.c_str(), nullptr, 0);
    if (n == 0) return std::nullopt;
    std::wstring buf(n, L'\0');
    DWORD got = GetEnvironmentVariableW(wname.c_str(), buf.data(), n);
    if (got == 0) return std::nullopt;
    buf.resize(got);
    return wide_to_utf8(buf);
}

bool file_exists(const fs::path& p) {
    std::error_code ec;
    return fs::exists(p, ec) && fs::is_regular_file(p, ec);
}

bool dir_exists(const fs::path& p) {
    std::error_code ec;
    return fs::exists(p, ec) && fs::is_directory(p, ec);
}

std::optional<uint64_t> file_size(const fs::path& p) {
    std::error_code ec;
    auto n = fs::file_size(p, ec);
    if (ec) return std::nullopt;
    return static_cast<uint64_t>(n);
}

std::optional<std::vector<uint8_t>> read_file_bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return std::nullopt;
    f.seekg(0, std::ios::end);
    std::streamoff n = f.tellg();
    if (n < 0) return std::nullopt;
    f.seekg(0, std::ios::beg);
    std::vector<uint8_t> data(static_cast<size_t>(n));
    if (n > 0 && !f.read(reinterpret_cast<char*>(data.data()), n)) return std::nullopt;
    return data;
}

std::optional<std::string> read_file_text(const fs::path& p) {
    auto b = read_file_bytes(p);
    if (!b) return std::nullopt;
    return std::string(b->begin(), b->end());
}

bool write_file_bytes(const fs::path& p, const void* data, size_t len) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    if (len > 0) f.write(static_cast<const char*>(data), static_cast<std::streamsize>(len));
    f.flush();
    return static_cast<bool>(f);
}

bool write_file_bytes(const fs::path& p, const std::vector<uint8_t>& data) {
    return write_file_bytes(p, data.data(), data.size());
}

bool write_file_text(const fs::path& p, std::string_view text) {
    return write_file_bytes(p, text.data(), text.size());
}

bool write_file_atomic(const fs::path& p, const std::vector<uint8_t>& data) {
    fs::path tmp = p;
    tmp += L".tmp";
    if (!write_file_bytes(tmp, data)) {
        remove_all_quiet(tmp);
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        remove_all_quiet(tmp);
        return false;
    }
    return true;
}

bool write_file_atomic(const fs::path& p, std::string_view text) {
    std::vector<uint8_t> data(text.begin(), text.end());
    return write_file_atomic(p, data);
}

bool ensure_dir(const fs::path& p) {
    std::error_code ec;
    if (fs::is_directory(p, ec)) return true;
    fs::create_directories(p, ec);
    return !ec && fs::is_directory(p, ec);
}

void remove_all_quiet(const fs::path& p) {
    std::error_code ec;
    fs::remove_all(p, ec);
}

std::vector<fs::path> list_subdirs(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return out;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
        std::error_code ec2;
        if (it->is_directory(ec2)) out.push_back(it->path());
    }
    return out;
}

fs::path unique_path(const fs::path& parent, const std::string& base) {
    fs::path p = parent / path_from_utf8(base);
    if (!fs::exists(p)) return p;
    for (int i = 2; i < 10000; ++i) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "-%02d", i);
        fs::path c = parent / path_from_utf8(base + buf);
        if (!fs::exists(c)) return c;
    }
    return parent / path_from_utf8(base + "-" + random_hex(3));
}

std::string sanitize_component(std::string_view s) {
    std::string out;
    for (char c : s) {
        unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' ||
            c == '?' || c == '*') {
            out.push_back('_');
        } else {
            out.push_back(c);
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    if (out.empty()) out = "backup";
    return out;
}

// ---------------------------------------------------------------- time/hex ---
std::string format_time(const char* fmt, std::time_t t) {
    std::tm tmv{};
    if (localtime_s(&tmv, &t) != 0) return {};
    char buf[128];
    if (std::strftime(buf, sizeof(buf), fmt, &tmv) == 0) return {};
    return buf;
}

std::string format_time_local(const char* fmt, std::time_t t) {
    return format_time(fmt, t);
}

std::string now_local(const char* fmt) {
    return format_time(fmt, std::time(nullptr));
}

std::string now_iso8601_utc() {
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
    gmtime_s(&tmv, &t);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmv);
    return buf;
}

std::time_t unix_now() {
    return std::time(nullptr);
}

std::string to_hex(const uint8_t* data, size_t len) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out[i * 2] = digits[data[i] >> 4];
        out[i * 2 + 1] = digits[data[i] & 0x0F];
    }
    return out;
}

std::string to_hex(const std::vector<uint8_t>& data) {
    return to_hex(data.data(), data.size());
}

std::optional<std::vector<uint8_t>> from_hex(std::string_view hex) {
    if (hex.size() % 2 != 0) return std::nullopt;
    auto val = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::vector<uint8_t> out;
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        int a = val(hex[i]), b = val(hex[i + 1]);
        if (a < 0 || b < 0) return std::nullopt;
        out.push_back(static_cast<uint8_t>((a << 4) | b));
    }
    return out;
}

bool constant_time_equal(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

// ---------------------------------------------------------------- random ----
std::vector<uint8_t> random_bytes(size_t n) {
    std::vector<uint8_t> out(n);
    if (n == 0) return out;
    if (BCryptGenRandom(nullptr, out.data(), static_cast<ULONG>(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        // Extremely unlikely fallback; still better than zeros.
        for (size_t i = 0; i < n; ++i) out[i] = static_cast<uint8_t>(rand() & 0xFF);
    }
    return out;
}

std::string random_hex(size_t nbytes) {
    return to_hex(random_bytes(nbytes));
}

std::string uuid4() {
    auto b = random_bytes(16);
    b[6] = static_cast<uint8_t>((b[6] & 0x0F) | 0x40);
    b[8] = static_cast<uint8_t>((b[8] & 0x3F) | 0x80);
    std::string h = to_hex(b);
    return h.substr(0, 8) + "-" + h.substr(8, 4) + "-" + h.substr(12, 4) + "-" + h.substr(16, 4) + "-" + h.substr(20);
}

// ------------------------------------------------------------------ misc ----
void shell_open(const fs::path& p) {
    ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void copy_to_clipboard(HWND hwnd, const std::string& utf8) {
    std::wstring w = utf8_to_wide(utf8);
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* dst = GlobalLock(mem);
        if (dst) {
            memcpy(dst, w.c_str(), bytes);
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

void message_box(HWND hwnd, const std::wstring& text, const std::wstring& caption, UINT flags) {
    MessageBoxW(hwnd, text.c_str(), caption.c_str(), flags | MB_TOPMOST);
}

std::string format_bytes(uint64_t bytes) {
    char buf[64];
    if (bytes < 1024) {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ULL * 1024) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", bytes / 1024.0);
    } else if (bytes < 1024ULL * 1024 * 1024) {
        std::snprintf(buf, sizeof(buf), "%.2f MB", bytes / (1024.0 * 1024.0));
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
    }
    return buf;
}

uint64_t now_unix_ms() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ui;
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    // 100ns intervals since 1601 -> Unix epoch offset.
    return (ui.QuadPart - 116444736000000000ULL) / 10000ULL;
}

std::string current_username() {
    wchar_t buf[256];
    DWORD n = 256;
    if (GetUserNameW(buf, &n)) return wide_to_utf8(buf);
    return "user";
}

}  // namespace ffg
