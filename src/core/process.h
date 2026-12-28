// Child process execution with captured output, timeout and no console window.
#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ffg {

struct ProcessResult {
    bool started = false;
    DWORD exit_code = 0xFFFFFFFFu;
    bool timed_out = false;
    DWORD last_error = 0;
    std::string out;  // raw bytes (caller decodes with ensure_utf8 when needed)
    std::string err;
};

std::wstring quote_windows_arg(const std::wstring& arg);
std::wstring build_command_line(const std::wstring& exe, const std::vector<std::wstring>& args);

ProcessResult run_process(const std::wstring& exe, const std::vector<std::wstring>& args, DWORD timeout_ms = 30000,
                          const std::wstring& workdir = L"", bool hide_window = true);

// Search PATH for an executable (adds .exe automatically).
std::optional<std::wstring> find_in_path(const std::wstring& name);

// Full image paths of currently running processes whose base names match (case-insensitive, without .exe).
std::vector<std::wstring> running_process_paths(const std::vector<std::wstring>& base_names);

// Spawn a detached process (no window, inherits nothing).
bool spawn_detached(const std::wstring& exe, const std::vector<std::wstring>& args, DWORD* pid_out = nullptr);

}  // namespace ffg
