// FF Guest Reset — application entry point.
//
// wWinMain runs either the self-contained updater helper mode
// (--apply-update ...) or the desktop UI.
#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>

#include "core/updater.h"
#include "core/util.h"
#include "ui/app_ui.h"

namespace {

void enable_dpi_awareness() {
    // Per-Monitor V2 (Windows 10 1703+), resolved dynamically so older systems keep working.
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetCtxFn = BOOL(WINAPI*)(HANDLE);
        auto set_ctx = reinterpret_cast<SetCtxFn>(reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
        if (set_ctx) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (HANDLE)-4
            if (set_ctx(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) return;
        }
    }
    HMODULE shcore = LoadLibraryW(L"shcore.dll");
    if (shcore) {
        using SetAwarenessFn = HRESULT(WINAPI*)(int);
        auto set_aw = reinterpret_cast<SetAwarenessFn>(reinterpret_cast<void*>(GetProcAddress(shcore, "SetProcessDpiAwareness")));
        if (set_aw && SUCCEEDED(set_aw(2))) return;  // PROCESS_PER_MONITOR_DPI_AWARE
    }
    SetProcessDPIAware();
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nShowCmd) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> args;
    if (argv) {
        args.reserve(static_cast<size_t>(argc));
        for (int i = 0; i < argc; ++i) args.emplace_back(argv[i]);
        LocalFree(argv);
    }

    // 1) Updater helper mode runs before any UI/COM initialization.
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == L"--apply-update") {
            return ffg::run_apply_update(args, static_cast<int>(i + 1));
        }
    }

    // 2) Normal desktop UI.
    enable_dpi_awareness();
    SetCurrentProcessExplicitAppUserModelID(L"FFGuestReset.Desktop");

    std::wstring updated_from;
    bool skip_update_check = false;
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == L"--updated-from" && i + 1 < args.size()) {
            updated_from = args[i + 1];
            ++i;
        } else if (args[i] == L"--skip-update-check") {
            skip_update_check = true;
        }
    }

    HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool com_ok = SUCCEEDED(com_hr);

    int rc = 1;
    {
        // Scoped so the UI (and any COM objects it holds, like the voice) is
        // released before COM is uninitialised.
        ui::AppUi app;
        if (!app.create(hInstance, nShowCmd, updated_from, skip_update_check)) {
            ffg::message_box(nullptr, L"FF Guest Reset could not create its main window.", L"FF Guest Reset",
                             MB_OK | MB_ICONERROR);
        } else {
            rc = app.run();
        }
    }
    if (com_ok) CoUninitialize();
    return rc;
}
