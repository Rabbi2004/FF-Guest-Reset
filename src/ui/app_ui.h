// Main application window: custom-drawn modern Win32 + Direct2D interface.
#pragma once

#include <memory>
#include <string>

namespace ui {

class AppUi {
public:
    AppUi();
    ~AppUi();
    AppUi(const AppUi&) = delete;
    AppUi& operator=(const AppUi&) = delete;

    // Creates the main window.  `updated_from` is the previous version when the
    // updater just relaunched the app (otherwise empty).  Returns false if the
    // window could not be created.
    bool create(void* instance, int show_cmd, std::wstring updated_from, bool skip_update_check);

    // Runs the message loop and returns the process exit code.
    int run();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace ui
