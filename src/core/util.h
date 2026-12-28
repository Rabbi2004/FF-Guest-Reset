// FF Guest Reset — utility helpers (UTF-8/UTF-16, files, time, random, paths)
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ffg {

namespace fs = std::filesystem;

// ---------------------------------------------------------------- strings ---
std::wstring utf8_to_wide(std::string_view s);
std::string wide_to_utf8(std::wstring_view s);
std::string to_lower(std::string s);
std::string to_upper(std::string s);
std::string trim(std::string_view s);
std::string trim_right(std::string_view s);
bool starts_with(std::string_view s, std::string_view prefix);
bool ends_with(std::string_view s, std::string_view suffix);
bool contains(std::string_view s, std::string_view needle);
bool contains_ci(std::string_view s, std::string_view needle);
std::string replace_all(std::string s, std::string_view from, std::string_view to);
std::vector<std::string> split(std::string_view s, char delim);
std::vector<std::string> split_lines(std::string_view s);
std::string join(const std::vector<std::string>& parts, std::string_view sep);
std::string ellipsize_middle(const std::string& s, size_t max_len);
std::string ellipsize_end(const std::string& s, size_t max_len);

// UTF-8 helpers --------------------------------------------------------------
// Convert possibly non-UTF-8 console/ADB text (Windows ANSI or UTF-8) to UTF-8.
std::string ensure_utf8(std::string_view raw);

// ------------------------------------------------------------------ paths ---
std::wstring exe_path();
fs::path exe_dir();
fs::path known_folder(REFKNOWNFOLDERID id);
fs::path profile_dir();
fs::path roaming_appdata_dir();
fs::path local_appdata_dir();
std::string path_utf8(const fs::path& p);
fs::path path_from_utf8(std::string_view s);
std::optional<std::string> get_env(std::string_view name);

bool file_exists(const fs::path& p);
bool dir_exists(const fs::path& p);
std::optional<uint64_t> file_size(const fs::path& p);
std::optional<std::vector<uint8_t>> read_file_bytes(const fs::path& p);
std::optional<std::string> read_file_text(const fs::path& p);
bool write_file_bytes(const fs::path& p, const void* data, size_t len);
bool write_file_bytes(const fs::path& p, const std::vector<uint8_t>& data);
bool write_file_text(const fs::path& p, std::string_view text);
bool write_file_atomic(const fs::path& p, std::string_view text);
bool write_file_atomic(const fs::path& p, const std::vector<uint8_t>& data);
bool ensure_dir(const fs::path& p);
void remove_all_quiet(const fs::path& p);
std::vector<fs::path> list_subdirs(const fs::path& dir);
fs::path unique_path(const fs::path& parent, const std::string& base);
std::string sanitize_component(std::string_view s);

// ---------------------------------------------------------------- time/hex ---
std::string format_time(const char* fmt, std::time_t t);
std::string format_time_local(const char* fmt, std::time_t t);
std::string now_local(const char* fmt);
std::string now_iso8601_utc();
std::time_t unix_now();

std::string to_hex(const uint8_t* data, size_t len);
std::string to_hex(const std::vector<uint8_t>& data);
std::optional<std::vector<uint8_t>> from_hex(std::string_view hex);
bool constant_time_equal(std::string_view a, std::string_view b);

// ---------------------------------------------------------------- random ----
std::vector<uint8_t> random_bytes(size_t n);
std::string random_hex(size_t nbytes);
std::string uuid4();

// ------------------------------------------------------------------ misc ----
void shell_open(const fs::path& p);
void copy_to_clipboard(HWND hwnd, const std::string& utf8);
void message_box(HWND hwnd, const std::wstring& text, const std::wstring& caption, UINT flags);
std::string format_bytes(uint64_t bytes);
uint64_t now_unix_ms();
std::string current_username();

}  // namespace ffg
