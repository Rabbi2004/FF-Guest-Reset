#include "core/process.h"

#include <tlhelp32.h>

#include <algorithm>
#include <thread>

#include "core/util.h"

namespace ffg {

std::wstring quote_windows_arg(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    bool need = false;
    for (wchar_t c : arg) {
        if (c == L' ' || c == L'\t' || c == L'"') {
            need = true;
            break;
        }
    }
    if (!need) return arg;
    std::wstring out;
    out.reserve(arg.size() + 4);
    out.push_back(L'"');
    size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            backslashes = 0;
            out.push_back(c);
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::wstring build_command_line(const std::wstring& exe, const std::vector<std::wstring>& args) {
    std::wstring cmd = quote_windows_arg(exe);
    for (const auto& a : args) {
        cmd.push_back(L' ');
        cmd += quote_windows_arg(a);
    }
    return cmd;
}

namespace {

struct PipeReader {
    HANDLE h = INVALID_HANDLE_VALUE;
    std::string data;

    void drain() {
        if (h == INVALID_HANDLE_VALUE) return;
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) break;
            if (avail == 0) break;
            char buf[8192];
            DWORD want = avail < sizeof(buf) ? avail : static_cast<DWORD>(sizeof(buf));
            DWORD got = 0;
            if (!ReadFile(h, buf, want, &got, nullptr) || got == 0) break;
            data.append(buf, got);
        }
    }
};

}  // namespace

ProcessResult run_process(const std::wstring& exe, const std::vector<std::wstring>& args, DWORD timeout_ms,
                          const std::wstring& workdir, bool hide_window) {
    ProcessResult res;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE out_r = nullptr, out_w = nullptr, err_r = nullptr, err_w = nullptr;
    if (!CreatePipe(&out_r, &out_w, &sa, 0)) {
        res.last_error = GetLastError();
        return res;
    }
    if (!CreatePipe(&err_r, &err_w, &sa, 0)) {
        res.last_error = GetLastError();
        CloseHandle(out_r);
        CloseHandle(out_w);
        return res;
    }
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);

    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<unsigned char> attr_buf(attr_size);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
    bool have_attrs = InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size);
    HANDLE inherit_list[2] = {out_w, err_w};
    if (have_attrs) {
        UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit_list, sizeof(inherit_list),
                                  nullptr, nullptr);
    }

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = have_attrs ? sizeof(STARTUPINFOEXW) : sizeof(STARTUPINFOW);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.StartupInfo.wShowWindow = hide_window ? SW_HIDE : SW_SHOWNORMAL;
    si.StartupInfo.hStdInput = nullptr;
    si.StartupInfo.hStdOutput = out_w;
    si.StartupInfo.hStdError = err_w;
    if (have_attrs) si.lpAttributeList = attrs;

    std::wstring cmd = build_command_line(exe, args);
    std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
    cmd_buf.push_back(L'\0');

    PROCESS_INFORMATION pi{};
    DWORD flags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT;
    if (have_attrs) flags |= EXTENDED_STARTUPINFO_PRESENT;
    BOOL ok = CreateProcessW(exe.c_str(), cmd_buf.data(), nullptr, nullptr, TRUE, flags, nullptr,
                             workdir.empty() ? nullptr : workdir.c_str(), &si.StartupInfo, &pi);
    DWORD create_err = ok ? 0 : GetLastError();
    if (have_attrs) DeleteProcThreadAttributeList(attrs);
    CloseHandle(out_w);
    CloseHandle(err_w);

    if (!ok) {
        CloseHandle(out_r);
        CloseHandle(err_r);
        res.last_error = create_err;
        return res;
    }
    res.started = true;

    PipeReader ro{out_r}, re{err_r};
    ULONGLONG start = GetTickCount64();
    bool exited = false;
    for (;;) {
        ro.drain();
        re.drain();
        DWORD w = WaitForSingleObject(pi.hProcess, 8);
        if (w == WAIT_OBJECT_0) {
            exited = true;
            break;
        }
        if (timeout_ms != INFINITE && GetTickCount64() - start >= timeout_ms) {
            res.timed_out = true;
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 3000);
            exited = true;
            break;
        }
    }
    // Drain whatever is left in the pipes.
    for (int i = 0; i < 200; ++i) {
        ro.drain();
        re.drain();
        // After process exit, remaining buffered data is immediately readable.
        if (ro.data.size() > 0 || re.data.size() > 0) {
            // one more pass to catch trailing chunks
        }
        DWORD dummy = 0;
        if (!PeekNamedPipe(out_r, nullptr, 0, nullptr, &dummy, nullptr) && !PeekNamedPipe(err_r, nullptr, 0, nullptr, &dummy, nullptr)) {
            break;
        }
        if (dummy == 0) {
            // give the writer side a moment to flush and check a few times
            static thread_local int quiet_spins = 0;
            (void)quiet_spins;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (i > 30) break;
    }
    ro.drain();
    re.drain();

    DWORD code = 1;
    if (exited && GetExitCodeProcess(pi.hProcess, &code)) res.exit_code = code;
    res.out = std::move(ro.data);
    res.err = std::move(re.data);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(out_r);
    CloseHandle(err_r);
    return res;
}

std::optional<std::wstring> find_in_path(const std::wstring& name) {
    wchar_t buf[32768];
    DWORD n = SearchPathW(nullptr, name.c_str(), L".exe", 32768, buf, nullptr);
    if (n > 0 && n < 32768) return std::wstring(buf, n);
    return std::nullopt;
}

std::vector<std::wstring> running_process_paths(const std::vector<std::wstring>& base_names) {
    std::vector<std::wstring> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            std::wstring exe_name = pe.szExeFile;
            std::wstring base = exe_name;
            size_t dot = base.rfind(L'.');
            if (dot != std::wstring::npos) base.resize(dot);
            bool match = false;
            for (const auto& want : base_names) {
                if (_wcsicmp(base.c_str(), want.c_str()) == 0) {
                    match = true;
                    break;
                }
            }
            if (!match) continue;
            HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!hp) continue;
            std::wstring path(32768, L'\0');
            DWORD sz = static_cast<DWORD>(path.size());
            if (QueryFullProcessImageNameW(hp, 0, path.data(), &sz)) {
                path.resize(sz);
                if (std::find(out.begin(), out.end(), path) == out.end()) out.push_back(path);
            }
            CloseHandle(hp);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return out;
}

bool spawn_detached(const std::wstring& exe, const std::vector<std::wstring>& args, DWORD* pid_out) {
    std::wstring cmd = build_command_line(exe, args);
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), buf.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    if (pid_out) *pid_out = pi.dwProcessId;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

}  // namespace ffg
