// AppUi window lifecycle, Win32 message handling, animation timer and input.
#include "ui/app_impl.h"

#include <windowsx.h>

#include <cstdio>

#include "core/version.h"

namespace ui {

namespace {

constexpr wchar_t kWindowClass[] = L"FFGuestResetMainWindow";
constexpr UINT kDwmwaUseImmersiveDarkMode = 20;
constexpr UINT kDwmwaWindowCornerPreference = 33;
constexpr UINT kDwmwaBorderColor = 34;

size_t utf8_prev_char(const std::string& s, size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return i;
}

size_t utf8_next_char(const std::string& s, size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) ++i;
    return i;
}

}  // namespace

// ============================================================================
// Public wrapper
// ============================================================================
AppUi::AppUi() : impl_(std::make_unique<Impl>()) {}
AppUi::~AppUi() = default;

bool AppUi::create(void* instance, int show_cmd, std::wstring updated_from, bool skip_update_check) {
    return impl_->create(static_cast<HINSTANCE>(instance), show_cmd, std::move(updated_from), skip_update_check);
}

int AppUi::run() { return impl_->run_loop(); }

// ============================================================================
// Window creation
// ============================================================================
bool AppUi::Impl::create(HINSTANCE inst, int show_cmd, std::wstring updated_from, bool skip_update_check) {
    inst_ = inst;
    updated_from_ = wide_to_utf8(updated_from);
    cfg_ = AppConfig::load();
    backup_dir_ = effective_backup_dir(cfg_);
    update_url_ = effective_update_url(cfg_);

    HDC screen = GetDC(nullptr);
    int sys_dpi = screen ? GetDeviceCaps(screen, LOGPIXELSX) : 96;
    if (screen) ReleaseDC(nullptr, screen);
    dpi_ = sys_dpi > 0 ? static_cast<float>(sys_dpi) : 96.0f;
    scale_ = dpi_ / 96.0f;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Impl::wnd_proc;
    wc.hInstance = inst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = static_cast<HICON>(LoadImageW(inst_, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                             GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    wc.hIconSm = static_cast<HICON>(LoadImageW(inst_, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);  // May already exist if a second window is created; harmless.

    RECT work{0, 0, 1280, 800};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int work_w = work.right - work.left;
    int work_h = work.bottom - work.top;

    // Fixed compact size: the window cannot be resized or maximised.
    int cw = static_cast<int>(std::lround(kWinW * scale_));
    int ch = static_cast<int>(std::lround(kWinH * scale_));
    int px = work.left + (work_w - cw) / 2;
    int py = work.top + (work_h - ch) / 3;

    DWORD style = WS_POPUP | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    HWND hwnd = CreateWindowExW(0, kWindowClass, L"FF Guest Reset", style, px, py, cw, ch, nullptr, nullptr, inst_, this);
    if (!hwnd) return false;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    px_w_ = std::max(1L, rc.right - rc.left);
    px_h_ = std::max(1L, rc.bottom - rc.top);
    W_ = px_w_ / scale_;
    H_ = px_h_ / scale_;

    canvas_.create_target(hwnd, static_cast<UINT>(px_w_), static_cast<UINT>(px_h_), dpi_);
    bus_->hwnd.store(hwnd);
    now_ = mono_now();
    last_frame_ = now_;
    born_ = now_;
    splash_start_ = now_;
    apply_dwm();

    // Startup housekeeping & log.
    cleanup_old_updates(current_version());
    if (!updated_from_.empty()) {
        add_log("ok", "Updated to v" + current_version() + " from v" + updated_from_ +
                          ". Settings and guest backups were kept.");
    }
    add_log("info", std::string("FF Guest Reset v") + current_version() + " started.");
    add_log("info", "Backup folder: " + path_utf8(backup_dir_));
    refresh_farm_total();

    ShowWindow(hwnd, show_cmd == SW_HIDE ? SW_SHOWNORMAL : show_cmd);
    UpdateWindow(hwnd);

    if (!updated_from_.empty()) toast(1, "Updated to v" + current_version() + " — settings and backups kept");

    start_scan();
    start_connect();
    ffg::weather_start_refresh();  // background; never blocks startup
    if (!skip_update_check && cfg_.auto_check_updates && !update_url_.empty()) start_update_check(false);
    next_check_at_ = cfg_.auto_check_updates && !update_url_.empty() ? mono_now() + kAutoCheckSec : 0.0;
    kick();
    return true;
}

void AppUi::Impl::apply_dwm() {
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));
    DWORD corner = 2;  // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd_, kDwmwaWindowCornerPreference, &corner, sizeof(corner));
    COLORREF border = RGB(0x27, 0x3A, 0x5A);
    DwmSetWindowAttribute(hwnd_, kDwmwaBorderColor, &border, sizeof(border));
}

int AppUi::Impl::run_loop() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

// ============================================================================
// Message handling
// ============================================================================
LRESULT CALLBACK AppUi::Impl::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        auto* self = static_cast<Impl*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) {
            self->hwnd_ = hwnd;
            self->inst_ = cs->hInstance;
        }
        return TRUE;
    }
    auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
    return self->handle_msg(hwnd, msg, wp, lp);
}

LRESULT AppUi::Impl::handle_msg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCCALCSIZE:
            if (wp) return 0;  // Client area covers the entire window: custom chrome.
            break;

        case WM_NCACTIVATE:
            return TRUE;  // Avoid the default frame being painted.

        case WM_NCHITTEST: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &pt);
            float sx = pt.x / scale_;
            float sy = pt.y / scale_;
            // Fixed-size window: no resize borders, the title bar drags the window.
            if (sy < kTitleH && sy >= 0.0f) {
                // Leave the window buttons clickable, everything else drags the window.
                if (sx >= title_btn_area_left(W_) && sx < W_) return HTCLIENT;
                return HTCAPTION;
            }
            return HTCLIENT;
        }

        case WM_NCLBUTTONDBLCLK:
            // Double-clicking the title bar must not maximise the fixed-size window.
            return 0;

        case WM_WINDOWPOSCHANGING: {
            // Locked size: any attempt to resize (including programmatic ones)
            // is forced back to the fixed logical size for the current DPI.
            auto* pos = reinterpret_cast<WINDOWPOS*>(lp);
            if (pos && !(pos->flags & SWP_NOSIZE)) {
                const int lw = static_cast<int>(std::lround(kWinW * scale_));
                const int lh = static_cast<int>(std::lround(kWinH * scale_));
                pos->cx = lw;
                pos->cy = lh;
            }
            break;
        }

        case WM_SYSCOMMAND:
            // Block maximise / restore-size commands.
            if ((wp & 0xFFF0) == SC_MAXIMIZE) return 0;
            break;

        case WM_NCRBUTTONUP:
            // Swallow the system menu on the caption; not needed for this custom chrome.
            return 0;

        case WM_SIZE: {
            if (wp == SIZE_MAXIMIZED) {
                // The fixed-size window must never enter the maximised state.
                ShowWindow(hwnd, SW_RESTORE);
                return 0;
            }
            int nw = LOWORD(lp);
            int nh = HIWORD(lp);
            if (wp != SIZE_MINIMIZED && nw > 0 && nh > 0) {
                px_w_ = nw;
                px_h_ = nh;
                scale_ = dpi_ / 96.0f;
                W_ = px_w_ / scale_;
                H_ = px_h_ / scale_;
                canvas_.resize(static_cast<UINT>(px_w_), static_cast<UINT>(px_h_));
                InvalidateRect(hwnd, nullptr, FALSE);
                kick();
            }
            return 0;
        }

        case WM_DPICHANGED: {
            dpi_ = static_cast<float>(HIWORD(wp));
            scale_ = dpi_ / 96.0f;
            canvas_.set_dpi(dpi_);
            const RECT* rec = reinterpret_cast<const RECT*>(lp);
            if (rec) {
                // Keep the locked logical size on the new monitor's DPI.
                int nw = static_cast<int>(std::lround(kWinW * scale_));
                int nh = static_cast<int>(std::lround(kWinH * scale_));
                SetWindowPos(hwnd, nullptr, rec->left, rec->top, nw, nh, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            kick();
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            if (canvas_.has_target()) {
                paint();
            } else if (hdc) {
                FillRect(hdc, &ps.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            }
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_TIMER:
            if (wp == kAnimTimer) {
                update_timer();
                return 0;
            }
            break;

        case WM_APP_EVENTS:
            drain_events();
            return 0;

        case WM_MOUSEMOVE: {
            if (!mouse_tracking_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                mouse_tracking_ = true;
            }
            mouse_x_ = GET_X_LPARAM(lp) / scale_;
            mouse_y_ = GET_Y_LPARAM(lp) / scale_;
            if (log_dragging_) {
                drag_scrollbar(mouse_y_);
                kick();
                return 0;
            }
            update_hot();
            kick();
            return 0;
        }

        case WM_MOUSELEAVE:
            mouse_tracking_ = false;
            mouse_x_ = mouse_y_ = -1.0f;
            if (!log_dragging_) {
                hot_ = 0;
                kick();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            SetFocus(hwnd);
            float mx = GET_X_LPARAM(lp) / scale_;
            float my = GET_Y_LPARAM(lp) / scale_;
            mouse_x_ = mx;
            mouse_y_ = my;
            if (modal_ == Modal::None && log_has_scroll_ && scrollbar_hit(mx, my)) {
                log_dragging_ = true;
                SetCapture(hwnd);
                drag_scrollbar(my);
                kick();
                return 0;
            }
            int id = hit_test(mx, my);
            bool is_input = (id == ID_SETTINGS_URL || id == ID_SETTINGS_OLD_UID || id == ID_SETTINGS_OLD_PASS ||
                             id == ID_FARM_COUNT || id == ID_FARM_TAP_X || id == ID_FARM_TAP_Y ||
                             id == ID_FARM_NICK_PREFIX || id == ID_FARM_NICK_START);
            if ((modal_ == Modal::Settings || modal_ == Modal::Farm) && set_focus_ >= 1 && !is_input) {
                set_focus_ = 0;
                set_sel_all_ = false;
            }
            if (!is_input) set_sel_all_ = false;
            active_press_ = id;
            hot_ = id;
            kick();
            return 0;
        }

        case WM_LBUTTONUP: {
            if (log_dragging_) {
                log_dragging_ = false;
                ReleaseCapture();
                kick();
                return 0;
            }
            int id = hit_test(mouse_x_, mouse_y_);
            int press = active_press_;
            active_press_ = 0;
            if (press != 0 && press == id) {
                on_click(press);
            }
            update_hot();
            kick();
            return 0;
        }

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (modal_ == Modal::None && log_has_scroll_ && log_max_scroll_ > 0.0f) {
                log_scroll_from_bottom_ =
                    clampf(log_scroll_from_bottom_ - (delta / 120.0f) * 64.0f, 0.0f, log_max_scroll_);
                kick();
            } else if (modal_ == Modal::Settings && set_tab_ == 1 && old_list_max_scroll_ > 0.0f &&
                       old_list_rc_.contains(mouse_x_, mouse_y_)) {
                old_list_scroll_ = clampf(old_list_scroll_ - (delta / 120.0f) * 48.0f, 0.0f, old_list_max_scroll_);
                kick();
            }
            return 0;
        }

        case WM_KEYDOWN: {
            if (modal_ == Modal::None) {
                if (wp == VK_F5 && busy_idx_ < 0 && !dev_.connecting && !old_login_active() && !farm_running_)
                    start_connect();
                return 0;
            }
            if (wp == VK_ESCAPE) {
                if (modal_ == Modal::Settings || modal_ == Modal::Farm) {
                    set_focus_ = 0;
                    set_sel_all_ = false;
                }
                close_modal();
                return 0;
            }
            if (wp == VK_RETURN) {
                if (modal_ == Modal::Settings) {
                    if (set_tab_ == 1) request_old_login();
                    else save_settings();
                } else if (modal_ == Modal::Confirm) {
                    on_click(ID_CONFIRM_OK);
                } else if (modal_ == Modal::Updates) {
                    if (upd_state_ == UpdState::Available) start_download();
                    else if (upd_state_ == UpdState::Error || upd_state_ == UpdState::UpToDate ||
                             upd_state_ == UpdState::NotConfigured || upd_state_ == UpdState::Idle)
                        start_update_check(true);
                } else if (modal_ == Modal::Farm) {
                    if (!farm_running_) start_farm();
                }
                return 0;
            }
            std::string* at = (modal_ == Modal::Settings || modal_ == Modal::Farm) ? active_text() : nullptr;
            if (at) {
                auto clear_err = [&]() {
                    if (modal_ == Modal::Farm)
                        farm_error_.clear();
                    else if (set_focus_ == 1)
                        set_error_.clear();
                    else
                        old_error_.clear();
                };
                bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                if (ctrl) {
                    switch (wp) {
                        case 'A':
                            set_sel_all_ = true;
                            kick();
                            return 0;
                        case 'C':
                            copy_active(false);
                            return 0;
                        case 'X':
                            copy_active(true);
                            return 0;
                        case 'V':
                            paste_active();
                            return 0;
                        default:
                            return 0;
                    }
                }
                switch (wp) {
                    case VK_LEFT:
                        if (set_sel_all_) {
                            set_sel_all_ = false;
                            set_caret_ = 0;
                        } else {
                            set_caret_ = utf8_prev_char(*at, set_caret_);
                        }
                        kick();
                        return 0;
                    case VK_RIGHT:
                        if (set_sel_all_) {
                            set_sel_all_ = false;
                            set_caret_ = at->size();
                        } else {
                            set_caret_ = utf8_next_char(*at, set_caret_);
                        }
                        kick();
                        return 0;
                    case VK_HOME:
                        set_sel_all_ = false;
                        set_caret_ = 0;
                        kick();
                        return 0;
                    case VK_END:
                        set_sel_all_ = false;
                        set_caret_ = at->size();
                        kick();
                        return 0;
                    case VK_BACK:
                        if (set_sel_all_) {
                            at->clear();
                            set_caret_ = 0;
                            set_sel_all_ = false;
                        } else if (set_caret_ > 0) {
                            size_t prev = utf8_prev_char(*at, set_caret_);
                            at->erase(prev, set_caret_ - prev);
                            set_caret_ = prev;
                        }
                        clear_err();
                        kick();
                        return 0;
                    case VK_DELETE:
                        if (set_sel_all_) {
                            at->clear();
                            set_caret_ = 0;
                            set_sel_all_ = false;
                        } else if (set_caret_ < at->size()) {
                            size_t next = utf8_next_char(*at, set_caret_);
                            at->erase(set_caret_, next - set_caret_);
                        }
                        clear_err();
                        kick();
                        return 0;
                    case VK_TAB:
                        return 0;
                    default:
                        break;
                }
            }
            return 0;
        }

        case WM_CHAR: {
            std::string* at = (modal_ == Modal::Settings || modal_ == Modal::Farm) ? active_text() : nullptr;
            if (!at) return 0;
            wchar_t ch = static_cast<wchar_t>(wp);
            if (ch < 0x20 || ch == 0x7F) return 0;
            if (ch >= 0xD800 && ch <= 0xDBFF) {
                high_surrogate_ = ch;
                return 0;
            }
            std::string text;
            if (ch >= 0xDC00 && ch <= 0xDFFF) {
                if (!high_surrogate_) return 0;
                wchar_t pair[2] = {high_surrogate_, ch};
                high_surrogate_ = 0;
                text = wide_to_utf8(std::wstring_view(pair, 2));
            } else {
                high_surrogate_ = 0;
                text = wide_to_utf8(std::wstring_view(&ch, 1));
            }
            if (set_sel_all_) {
                at->clear();
                set_caret_ = 0;
                set_sel_all_ = false;
            }
            active_insert(text);
            return 0;
        }

        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                set_focus_ = 0;
                set_sel_all_ = false;
                high_surrogate_ = 0;
                kick();
            }
            break;

        case WM_CLOSE:
            on_close();
            return 0;

        case WM_DESTROY:
            if (timer_on_) {
                KillTimer(hwnd, kAnimTimer);
                timer_on_ = false;
            }
            if (bus_) bus_->hwnd.store(nullptr);
            canvas_.discard_target();
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================================
// Painting / animation loop
// ============================================================================
void AppUi::Impl::paint() {
    if (!canvas_.has_target()) return;
    canvas_.begin(rgba(0x080D18));
    draw_all();
    canvas_.end();
}

void AppUi::Impl::kick() {
    if (!hwnd_) return;
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (!timer_on_) {
        timer_on_ = true;
        last_frame_ = mono_now();
        SetTimer(hwnd_, kAnimTimer, 15, nullptr);
    }
}

void AppUi::Impl::update_timer() {
    double n = mono_now();
    double d = n - last_frame_;
    last_frame_ = n;
    now_ = n;
    dt_ = clampf(static_cast<float>(d), 0.001f, 0.05f);
    bool busy = false;

    // Cinematic splash: hold full-screen, then fade into the main UI.  The main
    // entrance animation (born_) restarts as the fade begins so it plays under it.
    if (!splash_done_) {
        busy = true;
        if (now_ - splash_start_ >= kSplashHoldSec) {
            if (splash_fade_begin_ <= 0.0) {
                splash_fade_begin_ = now_;
                born_ = now_;
            }
            splash_fade_ = 1.0f - clampf(static_cast<float>((now_ - splash_fade_begin_) / kSplashFadeSec), 0.0f, 1.0f);
            if (splash_fade_ <= 0.001f) {
                splash_fade_ = 0.0f;
                splash_done_ = true;
            }
        }
    }
    ffg::weather_maybe_refresh(600.0);

    float mt = modal_ != Modal::None ? 1.0f : 0.0f;
    approach(modal_anim_, mt, dt_, 20.0f);
    if (std::fabs(modal_anim_ - mt) > 0.002f) busy = true;

    // Update popup: auto-closes after kPopupSec and re-appears every kPopupEverySec.
    if (popup_until_ > 0.0) {
        if (now_ < popup_until_) {
            busy = true;
        } else if (banner_anim_ <= 0.004f) {
            popup_until_ = 0.0;
            popup_started_ = 0.0;
        } else {
            busy = true;
        }
    }
    if (update_available_ && !upd_info_.version.empty() && modal_ == Modal::None && !closing_for_update_ &&
        now_ >= next_popup_at_ && now_ >= popup_until_) {
        show_update_popup();
        busy = true;
    }
    // Background update check every 5 minutes (silent, no log spam).
    if (next_check_at_ > 0.0 && now_ >= next_check_at_ && cfg_.auto_check_updates && !update_url_.empty() &&
        !net_busy_ && upd_state_ != UpdState::Downloading && !closing_for_update_) {
        start_update_check(false, true);
    }

    float bt = banner_target();
    approach(banner_anim_, bt, dt_, 14.0f);
    if (std::fabs(banner_anim_ - bt) > 0.002f) busy = true;

    bool toast_showing = toast_.active && (now_ - toast_.born) < toast_.dur;
    float tt = toast_showing ? 1.0f : 0.0f;
    approach(toast_.anim, tt, dt_, 15.0f);
    if (std::fabs(toast_.anim - tt) > 0.002f) busy = true;
    if (toast_.active && !toast_showing && toast_.anim <= 0.003f) {
        toast_.active = false;
        toast_.anim = 0.0f;
    }
    if (toast_.active) busy = true;

    for (auto& kv : anim_) {
        int key = kv.first;
        float target;
        float speed;
        if (key > 5000) {
            int id = key - 5000;
            target = (active_press_ == id && hot_ == id) ? 1.0f : 0.0f;
            speed = 26.0f;
        } else {
            target = (hot_ == key) ? 1.0f : 0.0f;
            speed = 18.0f;
        }
        approach(kv.second, target, dt_, speed);
        if (std::fabs(kv.second - target) > 0.003f) busy = true;
    }
    for (auto& kv : toggle_anim_) {
        if (kv.second > 0.003f && kv.second < 0.997f) busy = true;
    }

    // Entrance animation keeps the timer alive for a short moment.
    if (now_ - born_ < 0.95) busy = true;

    // Smooth log scrolling and freshly added log lines.
    float sdiff = log_scroll_from_bottom_ - log_scroll_view_;
    if (std::fabs(sdiff) > 0.1f) {
        approach(log_scroll_view_, log_scroll_from_bottom_, dt_, 24.0f);
        if (std::fabs(log_scroll_from_bottom_ - log_scroll_view_) > 0.25f) busy = true;
    } else {
        log_scroll_view_ = log_scroll_from_bottom_;
    }
    if (!log_.empty() && now_ - log_.back().t_added < 0.40) busy = true;

    if (dev_.connecting || busy_idx_ >= 0 || old_busy_ || farm_running_ || upd_state_ == UpdState::Checking) busy = true;

    // Short success bursts after a reset and when a new guest ID appears.
    for (int i = 0; i < 2; ++i) {
        if (reset_ok_at_[i] > 0.0 && now_ - reset_ok_at_[i] < 1.30) busy = true;
        if (guest_changed_[i] > 0.0 && now_ - guest_changed_[i] < 0.80) busy = true;
    }

    // Ambient motion (drifting background glows, accent sweep, breathing status
    // dot) animates continuously whenever the window is visible on screen.
    if (IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) busy = true;

    if (busy) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (timer_on_) {
        KillTimer(hwnd_, kAnimTimer);
        timer_on_ = false;
    }
}

// ============================================================================
// Input helpers
// ============================================================================
int AppUi::Impl::hit_test(float x, float y) const {
    for (auto it = regions_.rbegin(); it != regions_.rend(); ++it) {
        if (it->rc.contains(x, y)) return it->id;
    }
    return ID_NONE;
}

void AppUi::Impl::update_hot() {
    if (log_dragging_) return;
    int h = hit_test(mouse_x_, mouse_y_);
    if (h != hot_) {
        hot_ = h;
        kick();
    }
}

bool AppUi::Impl::scrollbar_hit(float x, float y) const {
    return log_sb_hit_.valid() && log_sb_hit_.contains(x, y);
}

void AppUi::Impl::drag_scrollbar(float y) {
    if (!log_sb_track_.valid() || log_max_scroll_ <= 0.0f) return;
    float usable = (log_sb_track_.b - log_sb_track_.t) - log_sb_thumb_h_;
    if (usable < 1.0f) usable = 1.0f;
    float ratio = clampf((y - log_sb_track_.t - log_sb_thumb_h_ * 0.5f) / usable, 0.0f, 1.0f);
    log_scroll_from_bottom_ = (1.0f - ratio) * log_max_scroll_;
    log_scroll_view_ = log_scroll_from_bottom_;
}

// ============================================================================
// Closing
// ============================================================================
void AppUi::Impl::on_close() {
    // While installing an update the updater waits for this process to exit,
    // so the normal close guards (reset running / download in progress) must
    // not keep the window alive.
    if (!closing_for_update_) {
        if (busy_idx_ >= 0 || reset_running_.load()) {
            toast(2, "Reset in progress — wait until it finishes");
            kick();
            return;
        }
        if (old_login_active()) {
            toast(2, "Old guest login in progress — wait until it finishes");
            kick();
            return;
        }
        if (farm_running_) {
            toast(2, "Guest farm in progress — stop it first");
            kick();
            return;
        }
        if (modal_ == Modal::Updates && upd_state_ == UpdState::Downloading) {
            cancel_download();
            toast(2, "Cancelling the update download…");
            kick();
            return;
        }
    }
    std::string err;
    if (!cfg_.save(&err)) {
        // Not fatal on exit; the update log records it for diagnostics.
        write_update_log("UI: could not save settings on exit: " + err);
    }
    cancel_watch();
    if (bus_) bus_->hwnd.store(nullptr);
    DestroyWindow(hwnd_);
}

void AppUi::Impl::copy_active(bool cut) {
    std::string* at = active_text();
    if (!at) return;
    copy_to_clipboard(hwnd_, *at);
    if (cut) {
        at->clear();
        set_caret_ = 0;
        set_sel_all_ = false;
        if (set_focus_ == 1)
            set_error_.clear();
        else if (set_focus_ >= 4 && set_focus_ <= 6)
            farm_error_.clear();
        else
            old_error_.clear();
    }
    kick();
}

}  // namespace ui
