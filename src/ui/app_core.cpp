// AppUi core logic: background workers, event handling and user actions.
#include "ui/app_impl.h"

#include <objbase.h>
#include <sapi.h>

#include <cstdio>

#include "core/ocr.h"
#include "core/version.h"

namespace ui {

namespace {

// ---------------------------------------------------------------- workers ---
void snapshot_cards(Device& dev, Ev::CardSnap out[2]) {
    for (int i = 0; i < 2; ++i) {
        const auto& a = installed_apps()[i];
        try {
            out[i].installed = dev.package_installed(a.package);
            if (out[i].installed) {
                out[i].version = dev.package_version(a.package);
                out[i].guest = dev.get_guest(a.package);
            }
        } catch (...) {
            out[i].installed = false;
        }
    }
}

void do_connect_worker(std::shared_ptr<EventBus> bus) {
    FFManager mgr;
    auto dev = mgr.connect();
    Ev e;
    e.type = Ev::Type::Device;
    if (!dev) {
        e.dev_connected = false;
        e.error = mgr.error.empty() ? "Connection failed" : mgr.error;
        bus->post(std::move(e));
        return;
    }
    e.dev_connected = true;
    e.serial = dev->serial();
    e.su = dev->su();
    e.dev = dev;
    try {
        e.android_id = dev->android_id();
    } catch (...) {
    }
    e.cards_valid = true;
    snapshot_cards(*dev, e.cards);
    bus->post(std::move(e));
}

void do_reset_worker(std::shared_ptr<EventBus> bus, std::shared_ptr<Device> dev_in, int idx, AppConfig cfg) {
    const AppDef& app = installed_apps()[idx];
    auto log = [&](const std::string& level, const std::string& msg) { bus->post(log_ev(level, msg)); };
    auto stage = [&](ResetStage st, const std::string& label) {
        Ev e;
        e.type = Ev::Type::ResetStage;
        e.idx = idx;
        e.stage = st;
        e.label = label;
        bus->post(std::move(e));
    };
    Ev done;
    done.type = Ev::Type::ResetDone;
    done.idx = idx;
    try {
        std::shared_ptr<Device> dev = dev_in;
        if (!dev) {
            FFManager mgr;
            dev = mgr.connect();
            if (!dev) throw CoreError(mgr.error.empty() ? "Emulator not connected" : mgr.error);
            done.dev = dev;
            done.serial = dev->serial();
            done.su = dev->su();
        }
        fs::path root = effective_backup_dir(cfg);
        fs::path bdir = dev->backup(app.package, app.name, root, current_version(), log);
        done.backup_path = path_utf8(bdir);
        auto v = verify_backup_dir(bdir);
        if (v.ok) {
            done.backup_files = static_cast<int>(v.files_checked);
            done.backup_bytes = v.total_bytes;
        }

        ResetCallbacks cb;
        cb.log = log;
        cb.stage = stage;
        // Android ID is never rotated; cfg.rotate_gaid only controls the ad ID.
        ResetResult rr = dev->reset_guest(app.package, cfg.rotate_gaid, cb);
        done.ok = true;
        done.old_uid = rr.old_guest.uid;
        done.backups = scan_backups(root);
        done.cards_valid = true;
        snapshot_cards(*dev, done.cards);
        try {
            done.android_id = dev->android_id();
        } catch (...) {
        }
        if (!cfg.auto_open_game) {
            log("info", "Auto-open is off: open " + app.name + " and choose Guest login to create a new guest ID.");
        }
        bus->post(std::move(done));
    } catch (const BackupError& e) {
        log("error", std::string("Backup failed — reset cancelled before any change on the device: ") + e.what());
        done.ok = false;
        done.fail_kind = 1;
        done.error = e.what();
        done.stage = ResetStage::Backup;
        bus->post(std::move(done));
    } catch (const std::exception& e) {
        log("error", std::string("Reset failed: ") + e.what());
        done.ok = false;
        done.error = e.what();
        bus->post(std::move(done));
    }
}

void do_watch_worker(std::shared_ptr<EventBus> bus, std::shared_ptr<Device> dev, int idx, std::string old_uid,
                     std::shared_ptr<std::atomic_bool> cancel, int gen, bool for_old_login) {
    const AppDef& app = installed_apps()[idx];
    if (for_old_login) {
        bus->post(log_ev("info", "Opening " + app.name + " — waiting for guest ID " + old_uid + " to log in…"));
    } else {
        bus->post(log_ev("info", "Opening " + app.name + " — waiting for the new guest ID (up to 150 s)…"));
    }
    bool launched = false;
    try {
        launched = dev->launch(app.package);
    } catch (...) {
    }
    if (cancel->load()) return;
    Ev w;
    w.type = Ev::Type::WatchDone;
    w.idx = idx;
    w.watch_gen = gen;
    w.old_uid = old_uid;
    w.for_old_login = for_old_login;
    if (!launched) {
        bus->post(log_ev("warn", "Could not open the game automatically — open it and sign in as guest to finish."));
        w.watch_status = 4;
        bus->post(std::move(w));
        return;
    }
    WatchResult wr = dev->wait_guest_result(app.package, old_uid, 150.0, cancel.get(), 2.0);
    if (wr.status == WatchStatus::Cancelled) return;
    w.guest = wr.guest;
    w.watch_status = wr.status == WatchStatus::New ? 0 : (wr.status == WatchStatus::Same ? 1 : 2);
    bus->post(std::move(w));
}

// Guest Farm: repeats backup -> reset -> launch -> wait for the new guest ID,
// saves each new ID to the guest IDs folder, then starts the next cycle.
void do_farm_worker(std::shared_ptr<EventBus> bus, std::shared_ptr<Device> dev_in, int idx, AppConfig cfg,
                    FarmRunOptions opts, std::shared_ptr<std::atomic_bool> cancel) {
    const AppDef& app = installed_apps()[idx];
    const fs::path ids_dir = effective_guest_ids_dir(cfg);
    auto log = [&](const std::string& level, const std::string& msg) { bus->post(log_ev(level, msg)); };
    auto pause_ms = [&](int ms) {
        auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < until) {
            if (cancel->load()) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    };
    int cycle = 0;
    int created = 0;
    bool failed = false;
    Ev done;
    done.type = Ev::Type::FarmDone;
    done.idx = idx;
    try {
        std::shared_ptr<Device> dev = dev_in;
        if (!dev) {
            FFManager mgr;
            dev = mgr.connect();
            if (!dev) throw CoreError(mgr.error.empty() ? "Emulator not connected" : mgr.error);
            done.dev = dev;
            done.serial = dev->serial();
            done.su = dev->su();
        }
        auto stage = [&](int cyc, const std::string& label) {
            Ev e;
            e.type = Ev::Type::FarmStage;
            e.idx = idx;
            e.farm_cycle = cyc;
            e.label = label;
            bus->post(std::move(e));
        };
        log("info", "Guest farm started for " + app.name + " — saving new IDs to " + path_utf8(ids_dir) +
                        (opts.target_count > 0 ? " (" + std::to_string(opts.target_count) + " to create)."
                                               : " (until stopped)."));
        std::pair<int, int> screen{0, 0};
        const fs::path backups_root = effective_backup_dir(cfg);
        while (true) {
            if (cancel->load()) break;
            if (opts.target_count > 0 && created >= opts.target_count) break;
            ++cycle;
            const std::string ctag = "Cycle " + std::to_string(cycle) + ": ";
            stage(cycle, ctag + "backing up the current guest…");
            dev->backup(opts.package, opts.app_name, backups_root, current_version(), log);
            if (cancel->load()) break;

            stage(cycle, ctag + "resetting the guest identity…");
            ResetCallbacks cb;
            cb.log = log;
            cb.stage = [&](ResetStage, const std::string& label) { stage(cycle, ctag + label); };
            ResetResult rr = dev->reset_guest(opts.package, cfg.rotate_gaid, cb);
            const std::string old_uid = rr.old_guest.uid;
            if (cancel->load()) break;

            stage(cycle, ctag + "opening " + app.name + "…");
            bool launched = false;
            try {
                launched = dev->launch(opts.package);
            } catch (...) {
            }
            if (cancel->load()) break;
            if (!launched) throw CoreError("Could not open " + app.name + " automatically.");
            if (opts.auto_tap) {
                char spot[48];
                std::snprintf(spot, sizeof(spot), "%.0f%% × %.0f%%", opts.tap_x_pct, opts.tap_y_pct);
                log("info", std::string("Auto-tap is on — tapping the Guest login spot (") + spot + ") every " +
                                std::to_string(static_cast<int>(opts.tap_interval_sec + 0.5)) +
                                " s while waiting for the new guest ID…");
            }

            // Wait for the new guest ID; while waiting, optionally tap the
            // configured Guest-login spot so the game creates the account.
            GuestInfo found;
            bool got = false;
            auto start = std::chrono::steady_clock::now();
            double next_tap = opts.tap_first_delay_sec;
            while (true) {
                if (cancel->load()) break;
                const double elapsed =
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                if (elapsed >= opts.watch_timeout_sec) break;
                GuestInfo info;
                try {
                    info = dev->get_guest(opts.package);
                } catch (...) {
                }
                if (info.found() && (old_uid.empty() || info.uid != old_uid)) {
                    found = info;
                    got = true;
                    break;
                }
                if (opts.auto_tap && elapsed >= next_tap) {
                    if (screen.first <= 0 || screen.second <= 0) screen = dev->screen_size();
                    if (screen.first > 0 && screen.second > 0) {
                        const int tx = std::clamp(
                            static_cast<int>(std::lround(screen.first * opts.tap_x_pct / 100.0)), 0, screen.first - 1);
                        const int ty = std::clamp(
                            static_cast<int>(std::lround(screen.second * opts.tap_y_pct / 100.0)), 0,
                            screen.second - 1);
                        dev->tap(tx, ty);
                    }
                    next_tap = elapsed + opts.tap_interval_sec;
                }
                pause_ms(static_cast<int>(std::max(0.05, opts.poll_sec) * 1000.0));
            }
            if (cancel->load()) break;
            if (!got) {
                throw CoreError("No new guest ID appeared within " +
                                std::to_string(static_cast<int>(opts.watch_timeout_sec)) + " s (cycle " +
                                std::to_string(cycle) + "). " +
                                (opts.auto_tap ? "Adjust the tap position in Guest Farm settings and try again."
                                               : "Turn on auto-tap or tap Guest in the game manually."));
            }

            FarmedGuest fg;
            fg.uid = found.uid;
            fg.password = found.password;
            fg.openid = found.openid;
            fg.package = opts.package;
            fg.app_name = opts.app_name;
            fg.created_at = now_local("%Y-%m-%d %H:%M:%S");

            // ---- In-game naming + tutorial walk-through.  The game never reports its
            // UI state, so this is a timed tap sequence at measured screen positions,
            // followed by a proof screenshot stored next to the saved ID.
            const bool naming = !opts.nick_prefix.empty() && opts.nick_start > 0;
            std::vector<uint8_t> proof;  // grabbed while the lobby is still free of popups
            if (naming) {
                fg.nickname = nickname_for(opts.nick_prefix, opts.nick_start, cycle - 1, opts.nick_pad);
                if (screen.first <= 0 || screen.second <= 0) screen = dev->screen_size();
                auto pct_xy = [&](double xp, double yp, int& x, int& y) {
                    if (screen.first <= 0 || screen.second <= 0) return false;
                    x = std::clamp(static_cast<int>(std::lround(screen.first * xp / 100.0)), 0, screen.first - 1);
                    y = std::clamp(static_cast<int>(std::lround(screen.second * yp / 100.0)), 0, screen.second - 1);
                    return true;
                };
                auto tap_pct = [&](double xp, double yp) {
                    int x = 0, y = 0;
                    if (pct_xy(xp, yp, x, y)) dev->tap(x, y);
                };
                if (fg.nickname.empty()) {
                    log("warn", "Cannot name this guest (bad name series settings) - saving it unnamed.");
                    fg.nickname.clear();
                } else if (screen.first <= 0 || screen.second <= 0) {
                    log("warn", "Cannot name this guest (unknown emulator screen size) - saving it unnamed.");
                    fg.nickname.clear();
                } else {
                    stage(cycle, ctag + "naming the guest " + fg.nickname + "\xE2\x80\xA6");
                    pause_ms(static_cast<int>(std::max(0.0, opts.name_screen_wait_sec) * 1000.0));
                    tap_pct(opts.name_x_pct, opts.name_y_pct);  // focus the nickname field
                    pause_ms(900);
                    dev->key(kKeycodeDel, 24);  // clear a suggested name
                    pause_ms(400);
                    const bool typed = dev->type_text(fg.nickname);
                    pause_ms(static_cast<int>(std::max(0.0, opts.type_wait_sec) * 1000.0));
                    log(typed ? "info" : "warn", "Typed the name " + fg.nickname +
                                                     (typed ? "." : " - typing failed, the field may be empty."));

                    // "LET'S GO!" needs two taps: the first one only closes the keyboard.
                    const int go = opts.go_taps > 0 ? opts.go_taps : 1;
                    for (int t = 0; t < go; ++t) {
                        if (cancel->load()) break;
                        tap_pct(opts.go_x_pct, opts.go_y_pct);
                        pause_ms(static_cast<int>(std::max(0.0, opts.go_wait_sec) * 1000.0));
                    }
                    // Experience choice: the right-hand card skips the training mission.
                    stage(cycle, ctag + "finishing the intro screens\xE2\x80\xA6");
                    tap_pct(opts.exp_x_pct, opts.exp_y_pct);
                    pause_ms(2000);
                    tap_pct(opts.start_x_pct, opts.start_y_pct);
                    pause_ms(static_cast<int>(std::max(0.0, opts.load_wait_sec) * 1000.0));
                    // Capture here: the welcome dialog is centred, so the name badge in
                    // the top-left is already readable, whereas the Newbie Corner and
                    // Awesome Rewards popups that follow it cover the badge within a
                    // second or two of pressing CONFIRM.
                    proof = dev->screencap();
                    tap_pct(opts.info_x_pct, opts.info_y_pct);  // welcome dialog
                    pause_ms(3000);

                    if (opts.claim_taps > 0 && opts.claim_x_pct > 0.0 && opts.claim_y_pct > 0.0) {
                        stage(cycle, ctag + "claiming " + opts.claim_name + "\xE2\x80\xA6");
                        for (int t = 0; t < opts.claim_taps; ++t) {
                            if (cancel->load()) break;
                            tap_pct(opts.claim_x_pct, opts.claim_y_pct);
                            pause_ms(static_cast<int>(std::max(0.0, opts.claim_interval_sec) * 1000.0));
                        }
                    } else {
                        log("info", opts.claim_name + " ships equipped on a fresh guest - nothing to claim.");
                    }
                }
            }

            std::string serr;
            // The proof shot doubles as the level record: the lobby badge digit is
            // read off it here, while the badge is still uncovered by popups.
            if (naming && !proof.empty()) {
                fg.level = ffg::ocr_level_from_png(proof);
                if (fg.level > 0) log("info", "Level read from the proof shot: Lv " + std::to_string(fg.level));
            }
            const GuestSaveStatus st = save_farmed_guest(ids_dir, fg, &serr);
            if (st == GuestSaveStatus::Error) throw CoreError("Could not save guest ID " + fg.uid + ": " + serr);
            const bool dup = st == GuestSaveStatus::Duplicate;
            if (dup)
                log("warn", "Guest ID " + fg.uid + " is already saved — continuing with the next cycle.");
            else
                ++created;

            Ev g;
            g.type = Ev::Type::FarmGuest;
            g.idx = idx;
            g.farm_cycle = cycle;
            g.farm_saved = created;
            g.farm_duplicate = dup;
            g.farm_path = path_utf8(ids_dir);
            g.farm_name = fg.nickname;
            g.guest = found;
            g.new_guest_uid = fg.uid;
            bus->post(std::move(g));

            // Visual proof of the naming/claim result, saved with the ID.
            if (naming) {
                std::vector<uint8_t> png = proof;
                if (png.empty()) png = dev->screencap();
                if (!png.empty()) {
                    std::string perr;
                    const std::string label = fg.nickname.empty() ? ("guest_" + fg.uid) : fg.nickname;
                    if (save_guest_proof(ids_dir, label, png, &perr))
                        log("info", "Proof screenshot saved: " + label + " proof.png");
                    else
                        log("warn", "Could not save the proof screenshot: " + perr);
                }
            }
            log("ok", "Cycle " + std::to_string(cycle) + ": guest ID " + fg.uid +
                          (dup ? " detected (already saved)." : " created and saved to " + path_utf8(ids_dir)));
            if (opts.target_count > 0 && created >= opts.target_count) break;
            pause_ms(1500);
        }
    } catch (const std::exception& e) {
        failed = true;
        done.error = e.what();
        log("error", std::string("Guest farm stopped: ") + e.what());
    }
    done.ok = !failed;
    done.farm_cancelled = cancel->load() && !failed;
    done.farm_cycle = cycle;
    done.farm_saved = created;
    bus->post(std::move(done));
}

void do_scan_worker(std::shared_ptr<EventBus> bus, fs::path root) {
    Ev e;
    e.type = Ev::Type::BackupScan;
    try {
        e.backups = scan_backups(root);
    } catch (const std::exception& ex) {
        e.scan_error = ex.what();
    }
    bus->post(std::move(e));
}

void do_check_worker(std::shared_ptr<EventBus> bus, std::string url, bool manual, bool silent) {
    Ev e;
    e.type = Ev::Type::UpdateCheckEv;
    e.manual = manual;
    e.silent = silent;
    e.check = check_for_updates(url, current_version());
    bus->post(std::move(e));
}

void do_old_login_worker(std::shared_ptr<EventBus> bus, std::shared_ptr<Device> dev_in, BackupSummary backup,
                         AppConfig cfg) {
    auto log = [&](const std::string& level, const std::string& msg) { bus->post(log_ev(level, msg)); };
    auto stage = [&](const std::string& label) {
        Ev e;
        e.type = Ev::Type::OldLoginStage;
        e.label = label;
        bus->post(std::move(e));
    };
    Ev done;
    done.type = Ev::Type::OldLoginDone;
    done.backup_path = backup.path;
    try {
        std::shared_ptr<Device> dev = dev_in;
        if (!dev) {
            FFManager mgr;
            dev = mgr.connect();
            if (!dev) throw CoreError(mgr.error.empty() ? "Emulator not connected" : mgr.error);
            done.dev = dev;
            done.serial = dev->serial();
            done.su = dev->su();
        }
        const std::string pkg = backup.package;
        int app_idx = -1;
        for (size_t i = 0; i < installed_apps().size(); ++i) {
            if (installed_apps()[i].package == pkg) app_idx = static_cast<int>(i);
        }
        if (app_idx < 0) throw BackupError("The backup belongs to an unsupported game package: " + pkg);
        const AppDef& app = installed_apps()[app_idx];
        done.idx = app_idx;

        OldLoginRequest req;
        req.package = pkg;
        req.app_name = backup.app_name.empty() ? app.name : backup.app_name;
        req.guest_uid = backup.guest_uid;
        req.guest_password = backup.guest_password;
        req.backup_dir = path_from_utf8(backup.path);
        req.backups_root = effective_backup_dir(cfg);
        req.app_version = current_version();

        log("info", "Old guest login: restoring guest ID " + backup.guest_uid + " (" + req.app_name + ")…");
        OldLoginResult res = dev->login_old_guest(req, log, stage);
        done.old_uid = res.restored_guest.uid;
        done.new_guest_uid = res.restored_guest.uid;
        done.backups = scan_backups(req.backups_root);
        done.cards_valid = true;
        snapshot_cards(*dev, done.cards);
        try {
            done.android_id = dev->android_id();
        } catch (...) {
        }
        // Confirm the Android ID was never changed by the account cleanup.
        log("ok", "Guest ID " + res.restored_guest.uid + " restored — opening " + app.name + "…");
        done.ok = true;
        bus->post(std::move(done));
    } catch (const BackupError& e) {
        log("error", std::string("Old guest login cancelled — nothing on the device was changed: ") + e.what());
        done.ok = false;
        done.error = e.what();
        bus->post(std::move(done));
    } catch (const std::exception& e) {
        log("error", std::string("Old guest login failed: ") + e.what());
        done.ok = false;
        done.error = e.what();
        bus->post(std::move(done));
    }
}

void do_download_worker(std::shared_ptr<EventBus> bus, UpdateInfo info, std::shared_ptr<std::atomic_bool> cancel) {
    fs::path dest = staging_dir(info.version) / L"FF Guest Reset.exe";
    double last_push = 0.0;
    auto res = download_update(
        info, dest, [cancel] { return cancel->load(); },
        [bus, &last_push](uint64_t rec, uint64_t tot) {
            double n = mono_now();
            if (n - last_push >= 0.08 || rec == tot) {
                last_push = n;
                Ev e;
                e.type = Ev::Type::UpdateProgress;
                e.dl_received = rec;
                e.dl_total = tot;
                bus->post(std::move(e));
            }
        });
    Ev e;
    e.type = Ev::Type::UpdateDownload;
    e.dl_ok = res.status == DownloadResult::Status::Ok;
    e.dl_cancelled = res.status == DownloadResult::Status::Cancelled;
    e.dl_err = res.error;
    e.dl_path = res.path;
    bus->post(std::move(e));
}

}  // namespace

// ============================================================================
// Construction
// ============================================================================
AppUi::Impl::Impl() = default;

AppUi::Impl::~Impl() {
    if (sp_voice_) {
        static_cast<ISpVoice*>(sp_voice_)->Release();
        sp_voice_ = nullptr;
    }
    if (bus_) bus_->hwnd.store(nullptr);
    if (watch_cancel_) watch_cancel_->store(true);
    if (net_cancel_) net_cancel_->store(true);
    if (farm_cancel_) farm_cancel_->store(true);
    if (reset_thread_.joinable()) reset_thread_.join();
    if (old_login_thread_.joinable()) old_login_thread_.join();
    if (farm_thread_.joinable()) farm_thread_.join();
    for (auto* t : {&connect_thread_, &scan_thread_, &net_thread_, &post_thread_})
        if (t->joinable()) t->detach();
}

// ============================================================================
// Small helpers
// ============================================================================
float AppUi::Impl::hover_val(int id) {
    if (id <= 0) return 0.0f;
    float& v = anim_[id];
    approach(v, hot_ == id ? 1.0f : 0.0f, dt_, 18.0f);
    touched_.insert(id);
    return v;
}

float AppUi::Impl::press_val(int id) {
    if (id <= 0) return 0.0f;
    int key = id + 5000;
    float& v = anim_[key];
    approach(v, (active_press_ == id && hot_ == id) ? 1.0f : 0.0f, dt_, 26.0f);
    touched_.insert(key);
    return v;
}

float AppUi::Impl::toggle_val(int id, bool on) {
    float& v = toggle_anim_[id];
    approach(v, on ? 1.0f : 0.0f, dt_, 16.0f);
    touched_.insert(id + 9000);
    return v;
}

std::shared_ptr<Device> AppUi::Impl::device_snapshot() {
    std::lock_guard<std::mutex> lk(dev_mu_);
    return device_;
}

bool AppUi::Impl::popup_active() const {
    return update_available_ && !upd_info_.version.empty() && modal_ == Modal::None && popup_until_ > 0.0 &&
           now_ < popup_until_;
}

void AppUi::Impl::show_update_popup() {
    if (!update_available_ || upd_info_.version.empty()) return;
    if (modal_ != Modal::None) return;
    double n = mono_now();
    popup_started_ = n;
    popup_until_ = n + kPopupSec;
    next_popup_at_ = n + kPopupEverySec;
    kick();
}

float AppUi::Impl::banner_target() const {
    return popup_active() ? 1.0f : 0.0f;
}

void AppUi::Impl::toast(int kind, const std::string& text) {
    toast_.active = true;
    toast_.kind = kind;
    toast_.text = text;
    toast_.born = mono_now();
    toast_.dur = kind == 3 ? 5.2 : 3.8;
    toast_.anim = 0.0f;
    kick();
}

void AppUi::Impl::add_log(const std::string& level, const std::string& msg) {
    LogEntry e;
    e.time = now_local("%H:%M:%S");
    e.level = level;
    e.msg = msg;
    e.t_added = mono_now();
    log_.push_back(std::move(e));
    if (log_.size() > 800) log_.erase(log_.begin(), log_.begin() + 100);
    ++log_version_;
    if (busy_idx_ >= 0 && level == "info" && starts_with(msg, "Backing up guest data"))
        busy_label_ = "Backing up guest data…";
}

// ============================================================================
// Background starts
// ============================================================================
void AppUi::Impl::start_connect() {
    if (dev_.connecting) return;
    dev_.connecting = true;
    dev_.error.clear();
    if (connect_thread_.joinable()) connect_thread_.join();
    auto bus = bus_;
    connect_thread_ = std::thread([bus] { do_connect_worker(bus); });
    kick();
}

void AppUi::Impl::start_scan() {
    if (scan_thread_.joinable()) scan_thread_.join();
    backup_scanning_ = true;
    auto bus = bus_;
    fs::path root = effective_backup_dir(cfg_);
    scan_thread_ = std::thread([bus, root] { do_scan_worker(bus, root); });
    kick();
}

void AppUi::Impl::cancel_watch() {
    if (watch_cancel_) watch_cancel_->store(true);
    watch_active_ = false;
    watch_for_old_login_ = false;
}

void AppUi::Impl::start_watch(int idx, const std::string& old_uid, bool for_old_login) {
    cancel_watch();
    auto dev = device_snapshot();
    if (!dev) {
        add_log("warn", "Emulator connection lost — open the game and sign in as guest to finish.");
        return;
    }
    auto token = std::make_shared<std::atomic_bool>(false);
    watch_cancel_ = token;
    watch_idx_ = idx;
    watch_active_ = true;
    watch_for_old_login_ = for_old_login;
    watch_for_old_uid_ = old_uid;
    int gen = ++watch_gen_;
    if (post_thread_.joinable()) post_thread_.detach();
    auto bus = bus_;
    post_thread_ = std::thread([bus, dev, idx, old_uid, token, gen, for_old_login] {
        do_watch_worker(bus, dev, idx, old_uid, token, gen, for_old_login);
    });
    kick();
}

void AppUi::Impl::start_reset(int idx) {
    if (busy_idx_ >= 0 || dev_.connecting || reset_running_.load() || old_login_active() || farm_running_) return;
    cancel_watch();
    if (reset_thread_.joinable()) reset_thread_.join();
    busy_idx_ = idx;
    busy_stage_ = ResetStage::Backup;
    busy_label_ = "Preparing verified backup…";
    busy_since_ = mono_now();
    reset_running_.store(true);
    auto bus = bus_;
    auto dev = device_snapshot();
    AppConfig cfg = cfg_;
    reset_thread_ = std::thread([bus, dev, idx, cfg] { do_reset_worker(bus, dev, idx, cfg); });
    kick();
}

void AppUi::Impl::start_update_check(bool manual, bool silent) {
    if (net_busy_) return;
    next_check_at_ = mono_now() + kAutoCheckSec;
    std::string url = effective_update_url(cfg_);
    if (!manual) upd_error_.clear();
    if (url.empty()) {
        if (silent) return;
        upd_state_ = UpdState::NotConfigured;
        upd_error_ = "No update server is configured yet.";
        update_available_ = false;
        if (manual) add_log("info", "Update check skipped: no update server is configured.");
        kick();
        return;
    }
    std::string why;
    if (!is_valid_update_url(url, &why)) {
        if (silent) return;
        upd_state_ = UpdState::Error;
        upd_error_ = why;
        update_available_ = false;
        if (manual) add_log("error", "Update check failed: " + why);
        kick();
        return;
    }
    if (net_thread_.joinable()) net_thread_.join();
    if (!silent) {
        upd_state_ = UpdState::Checking;
        update_available_ = false;
        add_log("info", "Checking for updates: " + url);
    }
    net_busy_ = true;
    auto bus = bus_;
    net_thread_ = std::thread([bus, url, manual, silent] { do_check_worker(bus, url, manual, silent); });
    kick();
}

void AppUi::Impl::refresh_old_list() {
    old_list_.clear();
    for (const auto& b : backups_) {
        if (!b.verified || b.legacy || b.guest_uid.empty() || b.package.empty()) continue;
        bool dup = false;
        for (const auto& e : old_list_) {
            if (e.package == b.package && e.guest_uid == b.guest_uid) {
                dup = true;
                break;
            }
        }
        if (!dup) old_list_.push_back(b);
    }
    // Join the farm's nickname record onto each UID so the saved-guest list can show
    // the in-game name next to the ID it belongs to.
    old_nick_.clear();
    old_lvl_.clear();
    for (const auto& g : ffg::load_farmed_guests(ffg::effective_guest_ids_dir(cfg_)))
        if (!g.uid.empty()) {
            if (!g.nickname.empty()) old_nick_[g.uid] = g.nickname;
            if (g.level > 0) old_lvl_[g.uid] = g.level;
        }
    if (old_sel_ >= static_cast<int>(old_list_.size())) old_sel_ = -1;
    old_list_scroll_ = clampf(old_list_scroll_, 0.0f, old_list_max_scroll_);
}

void AppUi::Impl::select_old_row(int index) {
    if (index < 0 || index >= static_cast<int>(old_list_.size())) return;
    if (old_login_active()) return;
    const BackupSummary& b = old_list_[index];
    old_sel_ = index;
    old_uid_ = b.guest_uid;
    old_pass_ = b.guest_password;
    old_error_.clear();
    old_status_.clear();
    old_success_ = false;
    set_focus_ = 0;
    set_sel_all_ = false;
    set_caret_ = old_pass_.size();
    kick();
}

void AppUi::Impl::request_old_login() {
    if (old_login_active()) return;
    if (modal_ != Modal::Settings) return;
    old_uid_ = trim(old_uid_);
    old_pass_ = trim(old_pass_);
    old_error_.clear();
    old_status_.clear();
    old_success_ = false;
    if (old_uid_.empty()) {
        old_error_ = "Enter the guest UID (or pick one from the list above).";
        kick();
        return;
    }
    if (old_uid_.find_first_not_of("0123456789") != std::string::npos) {
        old_error_ = "A guest UID contains digits only.";
        kick();
        return;
    }
    int found = -1;
    for (size_t i = 0; i < old_list_.size(); ++i) {
        if (old_list_[i].guest_uid == old_uid_) {
            found = static_cast<int>(i);
            break;
        }
    }
    if (found < 0) {
        old_error_ = "No verified backup for guest ID " + old_uid_ + " was found in the Backup folder.";
        kick();
        return;
    }
    const BackupSummary backup = old_list_[found];
    if (!old_pass_.empty() && !backup.guest_password.empty() && old_pass_ != backup.guest_password) {
        old_error_ = "The guest password does not match the saved backup for guest ID " + backup.guest_uid + ".";
        kick();
        return;
    }
    if (!backup.guest_password.empty()) old_pass_ = backup.guest_password;
    if (dev_.connecting || !dev_.connected) {
        old_error_ = "Emulator not connected — start it and press Refresh first.";
        kick();
        return;
    }
    if (busy_idx_ >= 0 || reset_running_.load() || farm_running_) {
        old_error_ = farm_running_ ? "Wait for the guest farm to stop before logging in to an old guest ID."
                                   : "Wait for the current reset to finish before logging in to an old guest ID.";
        kick();
        return;
    }
    old_sel_ = found;
    cancel_watch();
    if (old_login_thread_.joinable()) old_login_thread_.join();
    old_busy_ = true;
    old_stage_ = "Preparing…";
    old_status_ = "Starting old guest login…";
    auto bus = bus_;
    auto dev = device_snapshot();
    AppConfig cfg = cfg_;
    old_login_thread_ = std::thread([bus, dev, backup, cfg] { do_old_login_worker(bus, dev, backup, cfg); });
    kick();
}

void AppUi::Impl::start_download() {
    if (upd_state_ != UpdState::Available || net_busy_) return;
    if (busy_idx_ >= 0) {
        upd_error_ = "Wait for the current reset to finish before installing an update.";
        toast(2, "Reset in progress — install the update afterwards");
        kick();
        return;
    }
    if (old_login_active()) {
        upd_error_ = "Wait for the old guest login to finish before installing an update.";
        toast(2, "Old guest login in progress — install the update afterwards");
        kick();
        return;
    }
    if (farm_running_) {
        upd_error_ = "Wait for the guest farm to finish before installing an update.";
        toast(2, "Guest farm in progress — install the update afterwards");
        kick();
        return;
    }
    if (net_thread_.joinable()) net_thread_.join();
    upd_state_ = UpdState::Downloading;
    upd_error_.clear();
    dl_cancelling_ = false;
    dl_received_ = 0;
    dl_total_ = upd_info_.size;
    download_progress_ = 0.0f;
    net_busy_ = true;
    auto token = std::make_shared<std::atomic_bool>(false);
    net_cancel_ = token;
    add_log("info", "Downloading update v" + upd_info_.version + " (" + format_bytes(upd_info_.size) + ")…");
    auto bus = bus_;
    UpdateInfo info = upd_info_;
    net_thread_ = std::thread([bus, info, token] { do_download_worker(bus, info, token); });
    kick();
}

void AppUi::Impl::cancel_download() {
    if (upd_state_ == UpdState::Downloading && net_cancel_) {
        net_cancel_->store(true);
        dl_cancelling_ = true;
        kick();
    }
}

// ============================================================================
// Event handling
// ============================================================================
void AppUi::Impl::drain_events() {
    Ev e;
    while (bus_->pop(e)) handle_event(e);
    kick();
}

void AppUi::Impl::handle_event(const Ev& e) {
    switch (e.type) {
        case Ev::Type::Log: add_log(e.level, e.msg); break;
        case Ev::Type::Device: on_device(e); break;
        case Ev::Type::ResetStage: on_reset_stage(e); break;
        case Ev::Type::ResetDone: on_reset_done(e); break;
        case Ev::Type::WatchDone: on_watch_done(e); break;
        case Ev::Type::BackupScan: on_backup_scan(e); break;
        case Ev::Type::UpdateCheckEv: on_update_check(e); break;
        case Ev::Type::UpdateProgress: on_update_progress(e); break;
        case Ev::Type::UpdateDownload: on_update_download(e); break;
        case Ev::Type::OldLoginStage: on_old_login_stage(e); break;
        case Ev::Type::OldLoginDone: on_old_login_done(e); break;
        case Ev::Type::FarmStage: on_farm_stage(e); break;
        case Ev::Type::FarmGuest: on_farm_guest(e); break;
        case Ev::Type::FarmDone: on_farm_done(e); break;
    }
}

void AppUi::Impl::on_device(const Ev& e) {
    bool was_connected = dev_.connected;
    dev_.connecting = false;
    dev_.connected = e.dev_connected;
    dev_.error = e.error;
    if (e.dev_connected) {
        dev_.serial = e.serial;
        dev_.su = e.su;
        dev_.android_id = e.android_id;
        if (e.cards_valid) {
            for (int i = 0; i < 2; ++i) {
                std::string old_uid = cards_[i].guest.uid;
                bool had_uid = cards_[i].installed && cards_[i].guest.found();
                cards_[i].installed = e.cards[i].installed;
                cards_[i].version = e.cards[i].version;
                cards_[i].guest = e.cards[i].guest;
                // Flash the value when a new guest ID appears.
                if (cards_[i].installed && cards_[i].guest.found() &&
                    (!had_uid || cards_[i].guest.uid != old_uid)) {
                    guest_changed_[i] = mono_now();
                }
            }
        }
        if (e.dev) {
            std::lock_guard<std::mutex> lk(dev_mu_);
            device_ = e.dev;
        }
        add_log("ok", "Emulator connected: " + dev_.serial + " (root: " + dev_.su + ")");
        for (int i = 0; i < 2; ++i) {
            const auto& app = installed_apps()[i];
            if (!cards_[i].installed) {
                add_log("warn", app.name + " is not installed on this emulator.");
                continue;
            }
            std::string line = app.name;
            if (!cards_[i].version.empty()) line += " v" + cards_[i].version;
            if (cards_[i].guest.found())
                line += " — current guest ID " + cards_[i].guest.uid;
            else
                line += " — no guest ID stored yet";
            add_log("info", line);
        }
        if (!was_connected) {
            if (!refreshed_ok_once_) {
                toast(1, "Emulator connected — ready");
                refreshed_ok_once_ = true;
            } else {
                toast(1, "Emulator connected");
            }
        }
    } else {
        if (watch_active_) {
            cancel_watch();
        }
        if (was_connected)
            add_log("warn", "Emulator connection lost: " + e.error);
        else
            add_log("warn", "Emulator not connected: " + e.error);
        if (!refreshed_ok_once_ && connect_attempts_ == 0)
            toast(2, "Emulator not connected — start MSI App Player / BlueStacks and press Refresh");
        else if (was_connected)
            toast(2, "Emulator disconnected");
    }
    ++connect_attempts_;
    kick();
}

void AppUi::Impl::on_reset_stage(const Ev& e) {
    if (e.idx != busy_idx_) return;
    busy_stage_ = e.stage;
    busy_label_ = e.label;
    add_log("step", e.label);
    kick();
}

void AppUi::Impl::on_reset_done(const Ev& e) {
    if (e.idx != busy_idx_) return;
    busy_idx_ = -1;
    busy_label_.clear();
    reset_running_.store(false);
    if (e.cards_valid) {
        for (int i = 0; i < 2; ++i) {
            cards_[i].installed = e.cards[i].installed;
            cards_[i].version = e.cards[i].version;
            cards_[i].guest = e.cards[i].guest;
        }
    }
    if (e.dev) {
        std::lock_guard<std::mutex> lk(dev_mu_);
        device_ = e.dev;
        dev_.connected = true;
        dev_.connecting = false;
        dev_.serial = e.serial;
        dev_.su = e.su;
    }
    if (!e.android_id.empty()) dev_.android_id = e.android_id;
    if (e.ok) {
        backups_ = e.backups;
        backup_error_.clear();
        refresh_old_list();
        if (e.fail_kind == 0) {
            std::string msg = "Guest reset complete — backup verified (";
            msg += e.backup_files > 0 ? std::to_string(e.backup_files) + " files, " + format_bytes(e.backup_bytes) : format_bytes(e.backup_bytes);
            msg += ")";
            toast(1, msg);
            if (e.idx >= 0 && e.idx < 2) reset_ok_at_[e.idx] = mono_now();
            announce_reset_done();
        }
        if (cfg_.auto_open_game) start_watch(e.idx, e.old_uid);
    } else if (e.fail_kind == 1) {
        toast(3, "Backup failed — reset cancelled. Nothing was changed.");
    } else {
        toast(3, "Reset failed: " + ellipsize_end(e.error, 70));
    }
    kick();
}

void AppUi::Impl::announce_reset_done() {
    // Short spoken confirmation through the Windows speech engine (SAPI).
    // Created lazily on first success; any failure stays silent so missing
    // audio devices or voices never interfere with the reset flow.
    ISpVoice* voice = static_cast<ISpVoice*>(sp_voice_);
    if (!voice) {
        HRESULT hr = CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_INPROC_SERVER, IID_ISpVoice,
                                      reinterpret_cast<void**>(&voice));
        if (FAILED(hr) || !voice) {
            sp_voice_ = nullptr;
            write_update_log("UI: voice feedback unavailable (no SAPI voice engine)");
            return;
        }
        sp_voice_ = voice;
    }
    voice->Speak(L"Guest reset done", SPF_ASYNC | SPF_IS_NOT_XML | SPF_PURGEBEFORESPEAK, nullptr);
}

void AppUi::Impl::on_watch_done(const Ev& e) {
    if (e.watch_gen != watch_gen_) return;
    watch_active_ = false;
    const int widx = e.idx == 1 ? 1 : 0;
    const AppDef& app = installed_apps()[widx];
    if (e.for_old_login) {
        watch_for_old_login_ = false;
        const std::string target = e.old_uid;
        switch (e.watch_status) {
            case 1: {
                cards_[widx].guest = e.guest;
                guest_changed_[widx] = mono_now();
                reset_ok_at_[widx] = mono_now();
                old_success_ = true;
                old_error_.clear();
                old_status_ = "Logged in to guest ID " + (e.guest.uid.empty() ? target : e.guest.uid) + " — game is open.";
                add_log("ok", app.name + ": logged in to old guest ID " + (e.guest.uid.empty() ? target : e.guest.uid));
                toast(1, "Logged in to guest ID " + (e.guest.uid.empty() ? target : e.guest.uid));
                break;
            }
            case 0:
                cards_[widx].guest = e.guest;
                guest_changed_[widx] = mono_now();
                old_success_ = false;
                old_status_.clear();
                old_error_ = "The game logged in as guest ID " + e.guest.uid + " instead of " + target + ".";
                add_log("warn", app.name + ": game is using guest ID " + e.guest.uid + " instead of restored " + target);
                toast(3, "Game opened a different guest ID — try again");
                break;
            case 2:
                old_success_ = false;
                old_status_.clear();
                old_error_ = "Timed out waiting for the game to load guest ID " + target +
                             ". Open the game and check the guest login.";
                add_log("warn", app.name + ": timed out waiting for guest ID " + target + " to load in the game");
                toast(2, "Waiting for guest ID " + target + " — open the game to check");
                break;
            case 4:
                old_success_ = false;
                old_status_.clear();
                old_error_ = "Guest ID " + target + " was restored, but the game could not be opened automatically.";
                add_log("warn", "Could not open the game automatically — open it manually to finish the old guest login.");
                toast(2, "Old guest restored — open the game manually");
                break;
            default: break;
        }
        kick();
        return;
    }
    switch (e.watch_status) {
        case 0:
            cards_[widx].guest = e.guest;
            guest_changed_[widx] = mono_now();
            add_log("ok", app.name + ": new guest ID created → " + e.guest.uid);
            toast(1, app.name + " guest ID: " + e.guest.uid);
            break;
        case 1:
            add_log("warn", app.name + ": guest ID is still " + e.guest.uid + " — open the game and sign in as guest to finish.");
            toast(2, "Still the same guest ID — sign in as guest in the game");
            break;
        case 2:
            add_log("warn", app.name + ": timed out waiting for a new guest ID — open the game and sign in as guest to finish.");
            toast(2, "Waiting for the new guest ID — open the game and log in as guest");
            break;
        case 4:
            toast(2, "Could not open the game automatically — start it manually");
            break;
        default: break;
    }
    kick();
}

void AppUi::Impl::on_backup_scan(const Ev& e) {
    backup_scanning_ = false;
    if (!e.scan_error.empty()) {
        backup_error_ = e.scan_error;
        add_log("warn", "Backup folder scan failed: " + e.scan_error);
    } else {
        backups_ = e.backups;
        backup_error_.clear();
        refresh_old_list();
    }
    kick();
}

void AppUi::Impl::on_update_check(const Ev& e) {
    net_busy_ = false;
    upd_ever_checked_ = true;
    const UpdState prev = upd_state_;
    const bool was_available = upd_state_ == UpdState::Available && update_available_ && !upd_info_.version.empty();
    const std::string prev_ver = upd_info_.version;
    if (!e.silent) upd_error_.clear();
    switch (e.check.status) {
        case UpdateCheckStatus::UpdateAvailable: {
            upd_state_ = UpdState::Available;
            upd_info_ = e.check.info;
            update_available_ = true;
            upd_error_.clear();
            if (!was_available || prev_ver != upd_info_.version) {
                add_log("ok", "Update available: v" + upd_info_.version + " (installed v" + current_version() + ", " +
                                  format_bytes(upd_info_.size) + ")");
                show_update_popup();
            }
            break;
        }
        case UpdateCheckStatus::UpToDate:
            upd_state_ = UpdState::UpToDate;
            upd_info_ = UpdateInfo{};
            update_available_ = false;
            popup_until_ = 0.0;
            if (!e.silent || prev != UpdState::UpToDate) add_log("ok", "You are up to date (v" + current_version() + ").");
            break;
        case UpdateCheckStatus::NotConfigured:
            if (e.silent) break;
            upd_state_ = UpdState::NotConfigured;
            upd_error_ = e.check.error;
            update_available_ = false;
            if (e.manual) add_log("info", "Update check skipped: no update server is configured.");
            break;
        default:
            if (e.silent) {
                // A background check must never hide a known update because of a transient network error.
                if (prev == UpdState::Available || prev == UpdState::UpToDate) {
                    upd_state_ = prev;
                } else {
                    upd_state_ = UpdState::Error;
                    upd_error_ = e.check.error.empty() ? "Update check failed" : e.check.error;
                }
                break;
            }
            upd_state_ = UpdState::Error;
            upd_error_ = e.check.error.empty() ? "Update check failed" : e.check.error;
            update_available_ = false;
            add_log(e.manual ? "error" : "warn", "Update check failed: " + upd_error_);
            break;
    }
    kick();
}

void AppUi::Impl::on_old_login_stage(const Ev& e) {
    if (!old_busy_) return;
    old_stage_ = e.label;
    old_status_ = e.label;
    add_log("step", e.label);
    kick();
}

void AppUi::Impl::on_old_login_done(const Ev& e) {
    old_busy_ = false;
    old_stage_.clear();
    if (e.cards_valid) {
        for (int i = 0; i < 2; ++i) {
            cards_[i].installed = e.cards[i].installed;
            cards_[i].version = e.cards[i].version;
            cards_[i].guest = e.cards[i].guest;
        }
    }
    if (e.dev) {
        std::lock_guard<std::mutex> lk(dev_mu_);
        device_ = e.dev;
        dev_.connected = true;
        dev_.connecting = false;
        dev_.serial = e.serial;
        dev_.su = e.su;
    }
    if (!e.android_id.empty()) dev_.android_id = e.android_id;
    if (e.ok) {
        backups_ = e.backups;
        backup_error_.clear();
        refresh_old_list();
        old_success_ = true;
        old_error_.clear();
        const std::string restored = e.old_uid.empty() ? e.new_guest_uid : e.old_uid;
        old_status_ = "Guest ID " + restored + " restored — opening the game…";
        if (e.idx >= 0 && e.idx < 2) {
            cards_[e.idx].guest.uid = restored;
            start_watch(e.idx, restored, true);
        }
        toast(1, "Guest ID " + restored + " restored — opening the game");
    } else {
        old_success_ = false;
        old_status_.clear();
        old_error_ = e.error.empty() ? "Old guest login failed." : e.error;
        toast(3, "Old guest login failed: " + ellipsize_end(old_error_, 64));
    }
    kick();
}

// ============================================================================
// Guest Farm events
// ============================================================================
void AppUi::Impl::on_farm_stage(const Ev& e) {
    if (!farm_running_) return;
    farm_cycle_ = e.farm_cycle;
    farm_stage_ = e.label;
    add_log("step", e.label);
    kick();
}

void AppUi::Impl::on_farm_guest(const Ev& e) {
    const int widx = e.idx == 1 ? 1 : 0;
    const AppDef& app = installed_apps()[widx];
    farm_last_uid_ = e.new_guest_uid.empty() ? e.guest.uid : e.new_guest_uid;
    farm_last_name_ = e.farm_name;
    farm_created_ = e.farm_saved;
    if (e.guest.found()) {
        cards_[widx].guest = e.guest;
        guest_changed_[widx] = mono_now();
        reset_ok_at_[widx] = mono_now();
    }
    farm_error_.clear();
    if (e.farm_duplicate) {
        add_log("warn", app.name + ": guest ID " + farm_last_uid_ + " was already saved.");
    } else {
        add_log("ok", app.name + ": new guest ID created \xE2\x86\x92 " + farm_last_uid_ +
                          (farm_last_name_.empty() ? "" : " named " + farm_last_name_) + " (" +
                          std::to_string(e.farm_saved) + " saved this run)");
        toast(1, "Guest ID " + (farm_last_name_.empty() ? farm_last_uid_ : farm_last_name_) + " saved");
    }
    refresh_farm_total();
    kick();
}

void AppUi::Impl::on_farm_done(const Ev& e) {
    farm_running_ = false;
    farm_cancel_.reset();
    farm_stage_.clear();
    if (e.cards_valid) {
        for (int i = 0; i < 2; ++i) {
            cards_[i].installed = e.cards[i].installed;
            cards_[i].version = e.cards[i].version;
            cards_[i].guest = e.cards[i].guest;
        }
    }
    if (e.dev) {
        std::lock_guard<std::mutex> lk(dev_mu_);
        device_ = e.dev;
        dev_.connected = true;
        dev_.connecting = false;
        dev_.serial = e.serial;
        dev_.su = e.su;
    }
    if (!e.android_id.empty()) dev_.android_id = e.android_id;
    const std::string saved = std::to_string(e.farm_saved);
    if (!e.ok) {
        farm_error_ = e.error.empty() ? "Guest farm failed." : e.error;
        add_log("error", "Guest farm stopped: " + farm_error_);
        toast(3, "Guest farm failed: " + ellipsize_end(farm_error_, 64));
    } else if (e.farm_cancelled) {
        add_log("info", "Guest farm stopped \xE2\x80\x94 " + saved + " new guest ID(s) saved.");
        toast(0, "Guest farm stopped \xE2\x80\x94 " + saved + " guest ID(s) saved");
    } else {
        add_log("ok", "Guest farm finished \xE2\x80\x94 " + saved + " new guest ID(s) saved to " +
                          path_utf8(effective_guest_ids_dir(cfg_)));
        toast(1, "Guest farm finished \xE2\x80\x94 " + saved + " guest ID(s) saved");
    }
    refresh_farm_total();
    start_scan();
    kick();
}

void AppUi::Impl::on_update_progress(const Ev& e) {
    dl_received_ = e.dl_received;
    dl_total_ = e.dl_total;
    download_progress_ = dl_total_ > 0 ? clampf(static_cast<float>(static_cast<double>(dl_received_) / static_cast<double>(dl_total_)), 0.0f, 1.0f) : 0.0f;
    kick();
}

void AppUi::Impl::on_update_download(const Ev& e) {
    net_busy_ = false;
    dl_cancelling_ = false;
    if (e.dl_ok) {
        add_log("ok", "Update v" + upd_info_.version + " downloaded and verified (SHA-256 matches the signed manifest).");
        std::string err;
        if (launch_updater(upd_info_, e.dl_path, &err)) {
            add_log("ok", "Restarting into v" + upd_info_.version + "…");
            write_update_log("UI: update v" + upd_info_.version + " verified; launching updater");
            closing_for_update_ = true;
            PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        } else {
            upd_state_ = UpdState::Available;
            upd_error_ = "Could not start the updater: " + err;
            add_log("error", "Update launch failed: " + err);
            toast(3, "Could not start the updater");
        }
    } else if (e.dl_cancelled) {
        upd_state_ = UpdState::Available;
        upd_error_.clear();
        add_log("info", "Update download cancelled.");
    } else {
        upd_state_ = UpdState::Available;
        upd_error_ = e.dl_err.empty() ? "Download failed" : e.dl_err;
        add_log("error", "Update download failed: " + upd_error_);
        toast(3, "Update download failed");
    }
    kick();
}

// ============================================================================
// User actions
// ============================================================================
void AppUi::Impl::open_modal(Modal m) {
    modal_ = m;
    modal_anim_ = 0.0f;
    hot_ = 0;
    active_press_ = 0;
    // Hide the update popup while a dialog is open and schedule the next one.
    popup_until_ = 0.0;
    popup_started_ = 0.0;
    if (update_available_) next_popup_at_ = mono_now() + kPopupEverySec;
    kick();
}

void AppUi::Impl::close_modal() {
    if (modal_ == Modal::None) return;
    if (modal_ == Modal::Updates && upd_state_ == UpdState::Downloading) return;
    modal_ = Modal::None;
    modal_anim_ = 0.0f;
    set_focus_ = 0;
    set_sel_all_ = false;
    high_surrogate_ = 0;
    hot_ = 0;
    active_press_ = 0;
    kick();
}

void AppUi::Impl::open_settings_modal() {
    set_backup_dir_ = path_utf8(effective_backup_dir(cfg_));
    set_update_url_ = cfg_.update_url;
    set_auto_check_ = cfg_.auto_check_updates;
    set_auto_open_ = cfg_.auto_open_game;
    set_rotate_ = cfg_.rotate_gaid;
    set_error_.clear();
    set_focus_ = 0;
    set_caret_ = set_update_url_.size();
    for (float& s : input_scroll_) s = 0.0f;
    set_sel_all_ = false;
    high_surrogate_ = 0;
    set_tab_ = 0;
    if (!old_login_active()) {
        old_uid_.clear();
        old_pass_.clear();
        old_status_.clear();
        old_error_.clear();
        old_sel_ = -1;
        old_list_scroll_ = 0.0f;
        old_success_ = false;
    }
    refresh_old_list();
    open_modal(Modal::Settings);
}

void AppUi::Impl::open_updates_modal() {
    open_modal(Modal::Updates);
    if (upd_state_ == UpdState::Idle) start_update_check(true);
}

void AppUi::Impl::refresh_farm_total() {
    farm_total_saved_ = static_cast<int>(load_farmed_guests(effective_guest_ids_dir(cfg_)).size());
}

void AppUi::Impl::open_farm_modal() {
    auto fmt_pct = [](double v) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.1f", v);
        std::string s = buf;
        if (s.size() >= 2 && s.substr(s.size() - 2) == ".0") s.erase(s.size() - 2);
        return s;
    };
    if (!farm_running_) {
        farm_game_sel_ = cfg_.farm_game == 1 ? 1 : 0;
        farm_count_str_ = std::to_string(cfg_.farm_count);
        farm_auto_tap_ = cfg_.farm_auto_tap;
        farm_tap_x_str_ = fmt_pct(cfg_.farm_tap_x);
        farm_tap_y_str_ = fmt_pct(cfg_.farm_tap_y);
        farm_nick_prefix_str_ = cfg_.farm_nick_prefix;
        farm_nick_start_str_ = cfg_.farm_nick_start > 0 ? std::to_string(cfg_.farm_nick_start) : std::string();
        farm_error_.clear();
        set_focus_ = 0;
        set_sel_all_ = false;
        high_surrogate_ = 0;
        for (float& s : input_scroll_) s = 0.0f;
    }
    refresh_farm_total();
    open_modal(Modal::Farm);
}

void AppUi::Impl::start_farm() {
    if (farm_running_) return;
    farm_error_.clear();
    if (busy_idx_ >= 0 || reset_running_.load() || dev_.connecting || old_login_active()) {
        farm_error_ = "Wait for the current operation to finish before starting the farm.";
        kick();
        return;
    }
    if (!dev_.connected) {
        farm_error_ = "Emulator not connected \xE2\x80\x94 start MSI App Player / BlueStacks and press Refresh first.";
        kick();
        return;
    }
    const int idx = farm_game_sel_ == 1 ? 1 : 0;
    const AppDef& app = installed_apps()[idx];
    if (!cards_[idx].installed) {
        farm_error_ = app.name + " is not installed on this emulator.";
        kick();
        return;
    }
    int count = 0;
    const std::string cnt_s = trim(farm_count_str_);
    if (!cnt_s.empty()) {
        if (cnt_s.find_first_not_of("0123456789") != std::string::npos) {
            farm_error_ = "Guest IDs to create must be a number (0 = until stopped).";
            kick();
            return;
        }
        try {
            count = std::stoi(cnt_s);
        } catch (...) {
            count = 0;
        }
        if (count < 0) count = 0;
        if (count > 999) count = 999;
    }
    auto parse_pct = [&](const std::string& raw, double def, double& out, const char* what) -> bool {
        std::string s = trim(raw);
        if (s.empty()) {
            out = def;
            return true;
        }
        if (s.find_first_not_of("0123456789.") != std::string::npos) {
            farm_error_ = std::string(what) + " must be a number between 0 and 100.";
            return false;
        }
        try {
            out = std::stod(s);
        } catch (...) {
            farm_error_ = std::string(what) + " must be a number between 0 and 100.";
            return false;
        }
        if (!(out >= 0.0 && out <= 100.0)) {
            farm_error_ = std::string(what) + " must be between 0 and 100.";
            return false;
        }
        return true;
    };
    double tx = cfg_.farm_tap_x, ty = cfg_.farm_tap_y;
    if (!parse_pct(farm_tap_x_str_, 43.0, tx, "Tap X")) {
        kick();
        return;
    }
    if (!parse_pct(farm_tap_y_str_, 89.0, ty, "Tap Y")) {
        kick();
        return;
    }

    // Name series: prefix + running number typed in-game for each new guest.
    std::string nick_prefix;
    for (char ch : trim(farm_nick_prefix_str_)) {
        const bool ok = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        ch == '-' || ch == '_' || ch == '.' || ch == ' ';
        if (ok) nick_prefix.push_back(ch);
    }
    if (nick_prefix.size() > 24) nick_prefix.resize(24);
    int nick_start = 0;
    if (!nick_prefix.empty()) {
        const std::string ns = trim(farm_nick_start_str_);
        if (ns.empty() || ns.find_first_not_of("0123456789") != std::string::npos) {
            farm_error_ = "The first number of the name series must be digits only (for example 41).";
            kick();
            return;
        }
        try {
            nick_start = std::stoi(ns);
        } catch (...) {
            nick_start = 0;
        }
        if (nick_start < 1 || nick_start > 999999) {
            farm_error_ = "The first number of the name series must be between 1 and 999999.";
            kick();
            return;
        }
    }

    cfg_.farm_game = idx;
    cfg_.farm_count = count;
    cfg_.farm_auto_tap = farm_auto_tap_;
    cfg_.farm_tap_x = tx;
    cfg_.farm_tap_y = ty;
    cfg_.farm_nick_prefix = nick_prefix;
    cfg_.farm_nick_start = nick_prefix.empty() ? 0 : nick_start;
    {
        std::string err;
        if (!cfg_.save(&err)) add_log("warn", "Could not save Guest Farm settings: " + err);
    }
    cancel_watch();
    if (farm_thread_.joinable()) farm_thread_.join();

    FarmRunOptions opts;
    opts.package = app.package;
    opts.app_name = app.name;
    opts.target_count = count;
    opts.auto_tap = farm_auto_tap_;
    opts.tap_x_pct = tx;
    opts.tap_y_pct = ty;
    opts.nick_prefix = nick_prefix;
    opts.nick_start = nick_start;

    auto token = std::make_shared<std::atomic_bool>(false);
    farm_cancel_ = token;
    farm_running_ = true;
    farm_idx_ = idx;
    farm_cycle_ = 0;
    farm_target_ = count;
    farm_created_ = 0;
    farm_last_uid_.clear();
    farm_last_name_.clear();
    farm_stage_ = "Starting\xE2\x80\xA6";
    set_focus_ = 0;
    set_sel_all_ = false;
    auto bus = bus_;
    auto dev = device_snapshot();
    AppConfig cfg = cfg_;
    farm_thread_ = std::thread([bus, dev, idx, cfg, opts, token] {
        do_farm_worker(bus, dev, idx, cfg, opts, token);
    });
    kick();
}

void AppUi::Impl::stop_farm() {
    if (!farm_running_) return;
    if (farm_cancel_) farm_cancel_->store(true);
    farm_stage_ = "Stopping after the current step\xE2\x80\xA6";
    add_log("info", "Stopping the guest farm\xE2\x80\xA6");
    kick();
}

void AppUi::Impl::open_guest_ids_folder() {
    const fs::path dir = effective_guest_ids_dir(cfg_);
    if (!ensure_dir(dir)) {
        add_log("error", "Cannot create the guest IDs folder: " + path_utf8(dir));
        toast(3, "Cannot create the guest IDs folder");
        return;
    }
    shell_open(dir);
}

void AppUi::Impl::request_inject(int idx) {
    if (busy_idx_ >= 0 || dev_.connecting || modal_ != Modal::None || old_login_active() || farm_running_) return;
    const AppDef& app = installed_apps()[idx];
    if (!dev_.connected) {
        toast(2, "Emulator not connected — start it and press Refresh first");
        return;
    }
    if (!cards_[idx].installed) {
        toast(2, app.name + " is not installed on this emulator");
        return;
    }
    confirm_idx_ = idx;
    open_modal(Modal::Confirm);
}

void AppUi::Impl::toggle_cfg_auto_open() {
    cfg_.auto_open_game = !cfg_.auto_open_game;
    std::string err;
    if (!cfg_.save(&err)) {
        add_log("warn", "Could not save settings: " + err);
        toast(2, "Could not save settings");
    }
    add_log("info", std::string("Auto-open game after reset: ") + (cfg_.auto_open_game ? "On" : "Off"));
    kick();
}

void AppUi::Impl::toggle_cfg_rotate() {
    cfg_.rotate_gaid = !cfg_.rotate_gaid;
    std::string err;
    if (!cfg_.save(&err)) {
        add_log("warn", "Could not save settings: " + err);
        toast(2, "Could not save settings");
    }
    add_log("info", std::string("Rotate advertising ID (GAID) on reset: ") + (cfg_.rotate_gaid ? "On" : "Off"));
    kick();
}

void AppUi::Impl::save_settings() {
    std::string url = trim(set_update_url_);
    std::string new_bdir = trim(set_backup_dir_);
    if (new_bdir.empty()) {
        set_error_ = "Choose a backup folder.";
        kick();
        return;
    }
    std::string why;
    if (!url.empty() && !is_valid_update_url(url, &why)) {
        set_error_ = why;
        kick();
        return;
    }
    AppConfig old = cfg_;
    cfg_.backup_dir = new_bdir;
    cfg_.update_url = url;
    cfg_.auto_check_updates = set_auto_check_;
    cfg_.auto_open_game = set_auto_open_;
    cfg_.rotate_gaid = set_rotate_;
    std::string err;
    if (!cfg_.save(&err)) {
        cfg_ = old;
        set_error_ = err.empty() ? "Could not save settings." : err;
        add_log("error", "Could not save settings: " + set_error_);
        kick();
        return;
    }
    backup_dir_ = effective_backup_dir(cfg_);
    update_url_ = effective_update_url(cfg_);
    bool url_changed = trim(old.update_url) != cfg_.update_url;
    bool bdir_changed = old.backup_dir != cfg_.backup_dir;
    close_modal();
    add_log("ok", "Settings saved (backup folder: " + path_utf8(backup_dir_) + ").");
    toast(1, "Settings saved");
    if (bdir_changed) start_scan();
    if (!cfg_.auto_check_updates || update_url_.empty()) {
        next_check_at_ = 0.0;
    } else if (next_check_at_ <= 0.0) {
        next_check_at_ = mono_now() + kAutoCheckSec;
    }
    if (url_changed) {
        update_available_ = false;
        upd_state_ = UpdState::Idle;
        upd_error_.clear();
        upd_info_ = UpdateInfo{};
        upd_ever_checked_ = false;
        popup_until_ = 0.0;
        popup_started_ = 0.0;
        if (cfg_.auto_check_updates && !update_url_.empty()) start_update_check(false);
    }
}

void AppUi::Impl::browse_folder() {
    ComPtr<IFileOpenDialog> dlg;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IFileOpenDialog),
                                  reinterpret_cast<void**>(dlg.GetAddressOf()));
    if (FAILED(hr)) {
        set_error_ = "The folder picker is not available on this system.";
        kick();
        return;
    }
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(L"Choose the Backup folder");
    if (!set_backup_dir_.empty() && dir_exists(path_from_utf8(set_backup_dir_))) {
        ComPtr<IShellItem> folder;
        if (SUCCEEDED(SHCreateItemFromParsingName(path_from_utf8(set_backup_dir_).c_str(), nullptr, __uuidof(IShellItem),
                                                  reinterpret_cast<void**>(folder.GetAddressOf())))) {
            dlg->SetFolder(folder.Get());
        }
    }
    if (SUCCEEDED(dlg->Show(hwnd_))) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
                set_backup_dir_ = wide_to_utf8(p);
                CoTaskMemFree(p);
                set_error_.clear();
            }
        }
    }
    set_focus_ = 0;
    hot_ = 0;
    kick();
}

std::string* AppUi::Impl::active_text() {
    if (modal_ == Modal::Farm) {
        if (set_focus_ == 4) return &farm_count_str_;
        if (set_focus_ == 5) return &farm_tap_x_str_;
        if (set_focus_ == 6) return &farm_tap_y_str_;
        if (set_focus_ == 7) return &farm_nick_prefix_str_;
        if (set_focus_ == 8) return &farm_nick_start_str_;
        return nullptr;
    }
    if (set_focus_ == 1) return &set_update_url_;
    if (set_focus_ == 2) return &old_uid_;
    if (set_focus_ == 3) return &old_pass_;
    return nullptr;
}

void AppUi::Impl::active_insert(const std::string& t) {
    std::string* dst = active_text();
    if (!dst) return;
    std::string filtered;
    filtered.reserve(t.size());
    for (char ch : t) {
        unsigned char u = static_cast<unsigned char>(ch);
        if (u < 0x20 || u == 0x7F) continue;
        if (set_focus_ == 2 || set_focus_ == 4) {
            // Guest UID / farm count: digits only.
            if (ch < '0' || ch > '9') continue;
        } else if (set_focus_ == 3) {
            // Guest password: hex letters and digits only.
            bool ok = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
            if (!ok) continue;
        } else if (set_focus_ == 5 || set_focus_ == 6) {
            // Tap percentages: digits and a decimal point.
            if (!((ch >= '0' && ch <= '9') || ch == '.')) continue;
        } else if (set_focus_ == 7) {
            // Name series prefix: what the game nickname field accepts.
            bool ok = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                      ch == '-' || ch == '_' || ch == '.' || ch == ' ';
            if (!ok) continue;
        } else if (set_focus_ == 8) {
            if (ch < '0' || ch > '9') continue;
        }
        filtered.push_back(ch);
    }
    if (filtered.empty()) return;
    size_t limit = set_focus_ == 2 ? 24
                   : (set_focus_ == 3 ? 128
                      : (set_focus_ == 4 ? 3 : (set_focus_ == 5 || set_focus_ == 6 ? 5
                                                : (set_focus_ == 7 ? 24 : (set_focus_ == 8 ? 6 : 800)))));
    if (set_caret_ > dst->size()) set_caret_ = dst->size();
    size_t room = dst->size() >= limit ? 0 : limit - dst->size();
    if (filtered.size() > room) filtered.resize(room);
    if (filtered.empty()) return;
    dst->insert(set_caret_, filtered);
    set_caret_ += filtered.size();
    if (set_focus_ == 1)
        set_error_.clear();
    else if (set_focus_ >= 4 && set_focus_ <= 8)
        farm_error_.clear();
    else
        old_error_.clear();
    kick();
}

void AppUi::Impl::paste_active() {
    if (!active_text()) return;
    if (!OpenClipboard(hwnd_)) return;
    std::string text;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h))) {
            text = wide_to_utf8(p);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    std::string clean;
    for (char ch : text) {
        if (ch != '\r' && ch != '\n' && ch != '\t') clean.push_back(ch);
    }
    clean = trim(clean);
    if (!clean.empty()) active_insert(clean);
}

void AppUi::Impl::open_backup_folder(const std::string& dir) {
    fs::path p = path_from_utf8(dir);
    if (!ensure_dir(p)) {
        add_log("error", "Cannot create the backup folder: " + dir);
        toast(3, "Cannot create the backup folder");
        return;
    }
    shell_open(p);
}

void AppUi::Impl::copy_log() {
    if (log_.empty()) return;
    std::string text;
    for (const auto& e : log_) {
        text += "[" + e.time + "] ";
        text += level_name(e.level);
        text += "  " + e.msg + "\r\n";
    }
    copy_to_clipboard(hwnd_, text);
    toast(0, "Activity log copied to clipboard");
}

void AppUi::Impl::clear_log() {
    if (log_.empty()) return;
    log_.clear();
    ++log_version_;
    log_scroll_from_bottom_ = 0.0f;
    log_scroll_view_ = 0.0f;
    kick();
}

void AppUi::Impl::on_click(int id) {
    if (id == ID_MODAL_BLOCK || id == ID_NONE) return;
    if (modal_ == Modal::Settings && id != ID_SETTINGS_URL && id != ID_SETTINGS_OLD_UID && id != ID_SETTINGS_OLD_PASS)
        set_focus_ = 0;
    if (modal_ == Modal::Farm && id != ID_FARM_COUNT && id != ID_FARM_TAP_X && id != ID_FARM_TAP_Y &&
        id != ID_FARM_NICK_PREFIX && id != ID_FARM_NICK_START)
        set_focus_ = 0;

    switch (id) {
        // ---- title bar
        case ID_TITLE_MIN: ShowWindow(hwnd_, SW_MINIMIZE); return;
        case ID_TITLE_CLOSE: PostMessageW(hwnd_, WM_CLOSE, 0, 0); return;

        // ---- main controls
        case ID_REFRESH:
            if (busy_idx_ < 0 && !dev_.connecting && !old_login_active() && !farm_running_) start_connect();
            return;
        case ID_INJECT_FFMAX:
            if (modal_ == Modal::None) request_inject(0);
            return;
        case ID_INJECT_FF:
            if (modal_ == Modal::None) request_inject(1);
            return;
        case ID_TOGGLE_AUTOOPEN:
            if (modal_ == Modal::None) toggle_cfg_auto_open();
            return;
        case ID_TOGGLE_ROTATE:
            if (modal_ == Modal::None) toggle_cfg_rotate();
            return;
        case ID_BACKUP_FOLDER:
            if (modal_ == Modal::None) open_backup_folder(path_utf8(effective_backup_dir(cfg_)));
            return;
        case ID_SETTINGS:
            if (modal_ == Modal::None) open_settings_modal();
            return;
        case ID_CHECK_UPDATES:
            if (modal_ == Modal::None) open_updates_modal();
            return;
        case ID_BANNER_OPEN:
        case ID_BANNER_INSTALL:
            if (modal_ == Modal::None) open_updates_modal();
            return;
        case ID_BANNER_CLOSE:
            if (modal_ == Modal::None) {
                popup_until_ = 0.0;
                popup_started_ = 0.0;
                next_popup_at_ = mono_now() + kPopupEverySec;
                kick();
            }
            return;
        case ID_COPY_LOG:
            if (modal_ == Modal::None) copy_log();
            return;
        case ID_CLEAR_LOG:
            if (modal_ == Modal::None) clear_log();
            return;
        case ID_OPEN_FARM:
            if (modal_ == Modal::None) open_farm_modal();
            return;

        // ---- modal backdrop
        case ID_MODAL_BACKDROP:
            close_modal();
            return;

        // ---- confirm modal
        case ID_CONFIRM_CANCEL:
            close_modal();
            return;
        case ID_CONFIRM_OK: {
            int idx = confirm_idx_ == 1 ? 1 : 0;
            modal_ = Modal::None;
            modal_anim_ = 0.0f;
            add_log("info", std::string("INJECT requested for ") + installed_apps()[idx].name + " — starting with a verified backup.");
            start_reset(idx);
            return;
        }

        // ---- settings modal
        case ID_SETTINGS_CLOSE:
        case ID_SETTINGS_CANCEL:
            close_modal();
            return;
        case ID_SETTINGS_TAB_GENERAL:
            if (modal_ == Modal::Settings) {
                set_tab_ = 0;
                set_focus_ = 0;
                set_sel_all_ = false;
                set_error_.clear();
                kick();
            }
            return;
        case ID_SETTINGS_TAB_OLD:
            if (modal_ == Modal::Settings) {
                set_tab_ = 1;
                set_focus_ = 0;
                set_sel_all_ = false;
                old_error_.clear();
                refresh_old_list();
                kick();
            }
            return;
        case ID_SETTINGS_BROWSE:
            browse_folder();
            return;
        case ID_SETTINGS_OPEN_BACKUP:
            if (!set_backup_dir_.empty() && dir_exists(path_from_utf8(set_backup_dir_)))
                shell_open(path_from_utf8(set_backup_dir_));
            else
                toast(2, "That backup folder does not exist yet");
            return;
        case ID_SETTINGS_URL: {
            if (modal_ != Modal::Settings || set_tab_ != 0) return;
            set_focus_ = 1;
            set_sel_all_ = false;
            TextStyle ist = mk(12.5f, 400, "Segoe UI");
            float inner_x = input_rect_[1].l + 11.0f;
            float inner_w = input_rect_[1].w() - 22.0f;
            float rel = mouse_x_ - inner_x + input_scroll_[1];
            set_caret_ = canvas_.hit_text_index(set_update_url_, rel, ist, inner_w, 0.0f);
            kick();
            return;
        }
        case ID_SETTINGS_OLD_UID: {
            if (modal_ != Modal::Settings || set_tab_ != 1) return;
            set_focus_ = 2;
            set_sel_all_ = false;
            TextStyle ist = mk(12.0f, 400, "Consolas");
            float inner_x = input_rect_[2].l + 11.0f;
            float inner_w = input_rect_[2].w() - 22.0f;
            float rel = mouse_x_ - inner_x + input_scroll_[2];
            set_caret_ = canvas_.hit_text_index(old_uid_, rel, ist, inner_w, 0.0f);
            kick();
            return;
        }
        case ID_SETTINGS_OLD_PASS: {
            if (modal_ != Modal::Settings || set_tab_ != 1) return;
            set_focus_ = 3;
            set_sel_all_ = false;
            TextStyle ist = mk(10.6f, 400, "Consolas");
            float inner_x = input_rect_[3].l + 11.0f;
            float inner_w = input_rect_[3].w() - 22.0f;
            float rel = mouse_x_ - inner_x + input_scroll_[3];
            set_caret_ = canvas_.hit_text_index(old_pass_, rel, ist, inner_w, 0.0f);
            kick();
            return;
        }
        case ID_SETTINGS_OLD_LOGIN:
            request_old_login();
            return;
        case ID_SETTINGS_AUTOCHECK:
            set_auto_check_ = !set_auto_check_;
            set_error_.clear();
            kick();
            return;
        case ID_SETTINGS_AUTOOPEN:
            set_auto_open_ = !set_auto_open_;
            set_error_.clear();
            kick();
            return;
        case ID_SETTINGS_ROTATE:
            set_rotate_ = !set_rotate_;
            set_error_.clear();
            kick();
            return;
        case ID_SETTINGS_SAVE:
            save_settings();
            return;

        // ---- updates modal
        case ID_UPDATES_CLOSE:
            close_modal();
            return;
        case ID_UPDATES_RETRY:
            if (!net_busy_) start_update_check(true);
            return;
        case ID_UPDATES_INSTALL:
            start_download();
            return;
        case ID_UPDATES_CANCEL_DOWNLOAD:
            cancel_download();
            return;
        case ID_UPDATES_OPEN_SETTINGS:
            open_settings_modal();
            return;

        // ---- guest farm modal
        case ID_FARM_CLOSE:
            close_modal();
            return;
        case ID_FARM_START:
            if (!farm_running_) start_farm();
            return;
        case ID_FARM_STOP:
            stop_farm();
            return;
        case ID_FARM_OPEN_FOLDER:
            open_guest_ids_folder();
            return;
        case ID_FARM_GAME_FFMAX:
            if (modal_ == Modal::Farm && !farm_running_) {
                farm_game_sel_ = 0;
                farm_error_.clear();
                kick();
            }
            return;
        case ID_FARM_GAME_FF:
            if (modal_ == Modal::Farm && !farm_running_) {
                farm_game_sel_ = 1;
                farm_error_.clear();
                kick();
            }
            return;
        case ID_FARM_AUTOTAP:
            if (modal_ == Modal::Farm && !farm_running_) {
                farm_auto_tap_ = !farm_auto_tap_;
                farm_error_.clear();
                kick();
            }
            return;
        case ID_FARM_COUNT: {
            if (modal_ != Modal::Farm || farm_running_) return;
            set_focus_ = 4;
            set_sel_all_ = false;
            TextStyle ist = mk(12.0f, 400, "Consolas");
            float inner_x = input_rect_[4].l + 11.0f;
            float inner_w = input_rect_[4].w() - 22.0f;
            float rel = mouse_x_ - inner_x + input_scroll_[4];
            set_caret_ = canvas_.hit_text_index(farm_count_str_, rel, ist, inner_w, 0.0f);
            kick();
            return;
        }
        case ID_FARM_TAP_X: {
            if (modal_ != Modal::Farm || farm_running_) return;
            set_focus_ = 5;
            set_sel_all_ = false;
            TextStyle ist = mk(12.0f, 400, "Consolas");
            float inner_x = input_rect_[5].l + 11.0f;
            float inner_w = input_rect_[5].w() - 22.0f;
            float rel = mouse_x_ - inner_x + input_scroll_[5];
            set_caret_ = canvas_.hit_text_index(farm_tap_x_str_, rel, ist, inner_w, 0.0f);
            kick();
            return;
        }
        case ID_FARM_TAP_Y: {
            if (modal_ != Modal::Farm || farm_running_) return;
            set_focus_ = 6;
            set_sel_all_ = false;
            TextStyle ist = mk(12.0f, 400, "Consolas");
            float inner_x = input_rect_[6].l + 11.0f;
            float inner_w = input_rect_[6].w() - 22.0f;
            float rel = mouse_x_ - inner_x + input_scroll_[6];
            set_caret_ = canvas_.hit_text_index(farm_tap_y_str_, rel, ist, inner_w, 0.0f);
            kick();
            return;
        }
        case ID_FARM_NICK_PREFIX: {
            if (modal_ != Modal::Farm || farm_running_) return;
            set_focus_ = 7;
            set_sel_all_ = false;
            TextStyle ist = mk(12.0f, 400, "Consolas");
            float inner_x = input_rect_[7].l + 11.0f;
            float inner_w = input_rect_[7].w() - 22.0f;
            float rel = mouse_x_ - inner_x + input_scroll_[7];
            set_caret_ = canvas_.hit_text_index(farm_nick_prefix_str_, rel, ist, inner_w, 0.0f);
            kick();
            return;
        }
        case ID_FARM_NICK_START: {
            if (modal_ != Modal::Farm || farm_running_) return;
            set_focus_ = 8;
            set_sel_all_ = false;
            TextStyle ist = mk(12.0f, 400, "Consolas");
            float inner_x = input_rect_[8].l + 11.0f;
            float inner_w = input_rect_[8].w() - 22.0f;
            float rel = mouse_x_ - inner_x + input_scroll_[8];
            set_caret_ = canvas_.hit_text_index(farm_nick_start_str_, rel, ist, inner_w, 0.0f);
            kick();
            return;
        }
        default:
            if (id >= ID_SETTINGS_OLD_ROW && id < ID_SETTINGS_OLD_ROW + 100) {
                select_old_row(id - ID_SETTINGS_OLD_ROW);
            }
            return;
    }
}

}  // namespace ui
