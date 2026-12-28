// Modal dialogs: confirm reset, settings and software updates.
#include "ui/app_impl.h"

#include <cstdio>

#include "core/version.h"

namespace ui {

void AppUi::Impl::state_icon(float cx, float cy, float r, uint32_t tint, const wchar_t* glyph) {
    canvas_.fill_circle(cx, cy, r, rgba(tint, 0.14f));
    canvas_.stroke_circle(cx, cy, r - 0.5f, rgba(tint, 0.38f), 1.0f);
    canvas_.draw_glyph(glyph, Rect{cx - r, cy - r, cx + r, cy + r}, rgba(tint, 1.0f), r * 0.60f);
}

// ============================================================================
// Modal host
// ============================================================================
void AppUi::Impl::draw_modal() {
    if (modal_ == Modal::None) return;
    float e = ease_out_cubic(clampf(modal_anim_, 0.0f, 1.0f));
    canvas_.fill_rect(Rect{0.0f, 0.0f, W_, H_}, rgba(0x05070A, 0.64f * e));

    // Backdrop swallows clicks, except the title-bar buttons which stay live.
    regions_.push_back({ID_MODAL_BACKDROP, Rect{0.0f, kTitleH, W_, H_}});
    regions_.push_back({ID_TITLE_MIN, title_btn_rect(0, W_)});
    regions_.push_back({ID_TITLE_CLOSE, title_btn_rect(1, W_)});

    float pw = 480.0f, ph = 384.0f;
    if (modal_ == Modal::Settings) {
        pw = 580.0f;
        ph = 446.0f;
    } else if (modal_ == Modal::Updates) {
        pw = 540.0f;
        ph = 368.0f;
    }
    pw = std::min(pw, W_ - 24.0f);
    ph = std::min(ph, H_ - 16.0f);
    float sc = 0.97f + 0.03f * e;
    float w2 = pw * sc, h2 = ph * sc;
    float slide = (1.0f - e) * 10.0f;
    Rect p{W_ * 0.5f - w2 * 0.5f, H_ * 0.5f - h2 * 0.5f + slide, W_ * 0.5f + w2 * 0.5f, H_ * 0.5f + h2 * 0.5f + slide};

    // Soft stacked shadow.
    for (int i = 5; i >= 1; --i) {
        Rect s{p.l - i * 4.0f, p.t + 10.0f - i * 1.5f, p.r + i * 4.0f, p.b + 12.0f + i * 4.0f};
        canvas_.fill_rrect(s, 14.0f + i * 4.0f, rgba(0x000000, 0.075f * e));
    }

    // The panel body swallows clicks too. Controls registered while drawing the
    // modal are appended after this entry, so they win hit-testing inside the panel.
    regions_.push_back({ID_MODAL_BLOCK, p});

    canvas_.push_layer(p, 12.0f, e);
    switch (modal_) {
        case Modal::Confirm: draw_modal_confirm(p); break;
        case Modal::Settings: draw_modal_settings(p); break;
        case Modal::Updates: draw_modal_updates(p); break;
        default: break;
    }
    canvas_.pop_layer();

    canvas_.stroke_rrect(p, 12.0f, rgba(col::kBorderHi, 0.9f * e), 1.0f);
    canvas_.stroke_rrect(p.inset(1.0f), 11.0f, rgba(0xFFFFFF, 0.04f * e), 1.0f);
}

// ============================================================================
// Confirm reset
// ============================================================================
void AppUi::Impl::draw_modal_confirm(const Rect& p) {
    const bool is_max = confirm_idx_ == 0;
    const int idx = is_max ? 0 : 1;
    const AppDef& app = installed_apps()[idx];
    const uint32_t accent = is_max ? col::kGold : col::kRed;

    canvas_.fill_rrect_vgrad(p, 12.0f, rgba(0x1B1F26), rgba(0x161A20));

    // Header.
    float hx = p.l + 18.0f, hy = p.t + 16.0f;
    Rect tile{hx, hy, hx + 30.0f, hy + 30.0f};
    if (!canvas_.draw_png_resource(is_max ? kResLogoFFMax : kResLogoFF, tile, 8.0f)) {
        canvas_.fill_rrect(tile, 8.0f, rgba(accent));
        canvas_.stroke_rrect(tile, 8.0f, rgba(0xFFFFFF, 0.16f), 1.0f);
        canvas_.fill_bolt(Rect{tile.l + 8.5f, tile.t + 5.5f, tile.r - 8.5f, tile.b - 5.5f},
                          rgba(is_max ? 0x1B1303 : 0xFFFFFF));
    }

    float htx = hx + 30.0f + 11.0f;
    float htw = p.r - 54.0f - htx;
    text_v(canvas_, "Reset " + app.name + " guest ID?", htx, hy + 9.0f, htw, 15.5f, 700, "Segoe UI", rgba(col::kText));
    text_v(canvas_, "A brand-new guest identity will be created for this game.", htx, hy + 25.0f, htw, 10.6f, 400, "Segoe UI",
           rgba(col::kMuted));
    {
        Rect xr{p.r - 18.0f - 26.0f, hy + 2.0f, p.r - 18.0f, hy + 28.0f};
        float hv = hover_val(ID_CONFIRM_CANCEL), pv = press_val(ID_CONFIRM_CANCEL);
        canvas_.fill_rrect(xr, 6.0f, rgba(0xFFFFFF, 0.07f * hv + (pv > 0.01f ? 0.03f : 0.0f)));
        canvas_.draw_glyph(L"\uE8BB", xr, mix(rgba(col::kMuted), rgba(col::kText), hv), 9.0f);
        regions_.push_back({ID_CONFIRM_CANCEL, xr});
    }

    // Steps.
    std::string r3_title = cfg_.rotate_gaid ? "3 · Rotate advertising ID (GAID)" : "3 · Keep advertising ID (GAID)";
    std::string r3_desc = cfg_.rotate_gaid ? "Android ID stays unchanged. Only the ad ID is refreshed."
                                           : "Android ID and advertising ID stay unchanged.";
    std::string r4_title = cfg_.auto_open_game ? "4 · Open game & wait for the new guest ID"
                                               : "4 · Open the game yourself afterwards";
    std::string r4_desc = cfg_.auto_open_game ? "Launches the game and detects the new guest ID (up to 150 s)."
                                              : "Choose Guest login in the game to create the new guest ID.";
    struct Row {
        const wchar_t* glyph;
        uint32_t tint;
        std::string title, desc;
    };
    Row rows[4] = {
        {L"\uE8B7", col::kGreen, "1 · Verified backup first",
         "Saved to your Backup folder and verified before anything changes."},
        {L"\uE72C", accent, "2 · Reset guest identity",
         "Clears guest prefs, removes the Garena account, restarts the framework."},
        {L"\uE72E", col::kTextSoft, r3_title, r3_desc},
        {L"\uE768", accent, r4_title, r4_desc},
    };
    const float ry = p.t + 62.0f, row_h = 42.0f;
    for (int i = 0; i < 4; ++i) {
        const Row& r = rows[i];
        float cy = ry + i * row_h + row_h * 0.5f;
        Rect ir{p.l + 18.0f, cy - 12.0f, p.l + 42.0f, cy + 12.0f};
        canvas_.fill_rrect(ir, 6.0f, rgba(r.tint, 0.12f));
        canvas_.draw_glyph(r.glyph, ir, rgba(r.tint, 0.95f), 9.5f);
        float tx = p.l + 52.0f;
        float twd = p.r - 18.0f - tx;
        text_v(canvas_, r.title, tx, cy - 7.5f, twd, 11.8f, 600, "Segoe UI", rgba(col::kText));
        text_v(canvas_, r.desc, tx, cy + 8.0f, twd, 10.1f, 400, "Segoe UI", rgba(col::kMuted));
    }

    // Info strip.
    float sy = p.t + 244.0f;
    Rect strip{p.l + 18.0f, sy, p.r - 18.0f, sy + 32.0f};
    canvas_.fill_rrect(strip, 7.0f, rgba(col::kAmber, 0.08f));
    canvas_.stroke_rrect(strip, 7.0f, rgba(col::kAmber, 0.24f), 1.0f);
    canvas_.draw_glyph(L"\uE7BA", Rect{strip.l + 7.0f, strip.t, strip.l + 28.0f, strip.b}, rgba(col::kAmber), 9.5f);
    const std::string& cur = cards_[idx].guest.uid;
    std::string note = cur.empty() ? "No guest ID is stored yet. A verified backup is still taken before the reset."
                                   : "Guest ID " + cur + " will be replaced. Its verified backup is kept in your Backup folder.";
    TextStyle nst = mk(10.4f, 400, "Segoe UI");
    float maxw = strip.w() - 46.0f;
    if (canvas_.measure_text_width(note, nst) > maxw) {
        size_t keep = note.size();
        while (keep > 16 && canvas_.measure_text_width(ellipsize_end(note, keep), nst) > maxw) keep -= 4;
        note = ellipsize_end(note, keep);
    }
    text_v(canvas_, note, strip.l + 34.0f, strip.cy(), strip.w() - 42.0f, 10.4f, 400, "Segoe UI", rgba(0xEBD6AE));

    // Footer buttons.
    float by = p.b - 16.0f - 34.0f;
    Rect ok_rc{p.r - 18.0f - 168.0f, by, p.r - 18.0f, by + 34.0f};
    Rect cancel_rc{ok_rc.l - 8.0f - 86.0f, by, ok_rc.l - 8.0f, by + 34.0f};
    draw_button(ID_CONFIRM_CANCEL, cancel_rc, "Cancel", BtnKind::Secondary, nullptr, true, 7.0f, 11.8f);
    draw_button(ID_CONFIRM_OK, ok_rc, "Back up & Reset", is_max ? BtnKind::PrimaryGold : BtnKind::PrimaryRed, nullptr, true,
                7.0f, 12.0f, true);
}

// ============================================================================
// Settings
// ============================================================================
void AppUi::Impl::draw_modal_settings(const Rect& p) {
    canvas_.fill_rrect_vgrad(p, 12.0f, rgba(0x1B1F26), rgba(0x161A20));

    // Header.
    float hx = p.l + 18.0f, hy = p.t + 16.0f;
    Rect it{hx, hy, hx + 30.0f, hy + 30.0f};
    canvas_.fill_rrect(it, 8.0f, rgba(col::kSurfaceHi));
    canvas_.stroke_rrect(it, 8.0f, rgba(col::kBorder), 1.0f);
    canvas_.draw_glyph(L"\uE713", it, rgba(col::kTextSoft), 11.5f);
    float htx = hx + 30.0f + 11.0f;
    text_v(canvas_, "Settings", htx, hy + 9.0f, 300.0f, 15.5f, 700, "Segoe UI", rgba(col::kText));
    text_v(canvas_, "Backup location, update feed and reset behavior.", htx, hy + 25.0f, p.r - 54.0f - htx, 10.6f, 400,
           "Segoe UI", rgba(col::kMuted));
    {
        Rect xr{p.r - 18.0f - 26.0f, hy + 2.0f, p.r - 18.0f, hy + 28.0f};
        float hv = hover_val(ID_SETTINGS_CLOSE), pv = press_val(ID_SETTINGS_CLOSE);
        canvas_.fill_rrect(xr, 6.0f, rgba(0xFFFFFF, 0.07f * hv + (pv > 0.01f ? 0.03f : 0.0f)));
        canvas_.draw_glyph(L"\uE8BB", xr, mix(rgba(col::kMuted), rgba(col::kText), hv), 9.0f);
        regions_.push_back({ID_SETTINGS_CLOSE, xr});
    }
    canvas_.draw_line(p.l + 18.0f, p.t + 58.0f, p.r - 18.0f, p.t + 58.0f, rgba(col::kBorderSoft), 1.0f);

    const float ix = p.l + 18.0f, ir = p.r - 18.0f, iw = ir - ix;
    float y = p.t + 70.0f;

    // ---- Section 1: backup folder.
    text_v(canvas_, "Backup folder", ix, y, 220.0f, 11.6f, 600, "Segoe UI", rgba(col::kText));
    text_v(canvas_, "Every reset is saved here and verified before anything changes on the device.", ix, y + 16.0f, iw,
           10.1f, 400, "Segoe UI", rgba(col::kMuted));
    float row1 = y + 28.0f;
    const float bfs = 11.0f;
    float browse_w = 10.0f + 14.0f + 6.0f + tw(canvas_, "Browse…", bfs, 600, "Segoe UI") + 10.0f;
    const float ofs = 10.6f;
    float open_w = 8.0f + 14.0f + 6.0f + tw(canvas_, "Open folder", ofs, 600, "Segoe UI") + 8.0f;
    Rect browse_rc{ir - browse_w, row1, ir, row1 + 32.0f};
    Rect open_rc{browse_rc.l - 6.0f - open_w, row1, browse_rc.l - 6.0f, row1 + 32.0f};
    Rect in_rc{ix, row1, open_rc.l - 8.0f, row1 + 32.0f};
    canvas_.fill_rrect(in_rc, 7.0f, rgba(0x0E1116));
    canvas_.stroke_rrect(in_rc, 7.0f, rgba(col::kBorder), 1.0f);
    TextStyle path_style = mk(10.6f, 400, "Consolas");
    std::string bpath = set_backup_dir_.empty() ? std::string("Not set") : set_backup_dir_;
    bpath = fit_middle(canvas_, bpath, in_rc.w() - 24.0f, path_style);
    text_v(canvas_, bpath, in_rc.l + 11.0f, in_rc.cy(), in_rc.w() - 16.0f, 10.6f, 400, "Consolas",
           rgba(set_backup_dir_.empty() ? col::kDim : col::kTextSoft));
    draw_button(ID_SETTINGS_OPEN_BACKUP, open_rc, "Open folder", BtnKind::Ghost, L"\uE8B7", !set_backup_dir_.empty(), 7.0f,
                ofs);
    draw_button(ID_SETTINGS_BROWSE, browse_rc, "Browse…", BtnKind::Secondary, L"\uE8B7", true, 7.0f, bfs);

    // ---- Section 2: update feed URL.
    y = row1 + 32.0f + 14.0f;
    text_v(canvas_, "Update feed URL", ix, y, 260.0f, 11.6f, 600, "Segoe UI", rgba(col::kText));
    text_v(canvas_, "HTTPS address of the signed latest.json manifest. Leave empty to turn online checks off.", ix, y + 16.0f,
           iw, 10.1f, 400, "Segoe UI", rgba(col::kMuted));
    float row2 = y + 28.0f;
    Rect url_rc{ix, row2, ir, row2 + 32.0f};
    url_input_rect_ = url_rc;
    {
        const bool focused = set_focus_ == 1;
        TextStyle ist = mk(11.5f, 400, "Segoe UI");
        if (focused) canvas_.stroke_rrect(url_rc.inset(-2.5f), 9.5f, rgba(col::kAccent, 0.24f), 2.0f);
        canvas_.fill_rrect(url_rc, 7.0f, rgba(0x0E1116));
        canvas_.stroke_rrect(url_rc, 7.0f, focused ? rgba(col::kAccent, 0.95f) : rgba(col::kBorder),
                             focused ? 1.5f : 1.0f);
        const float tx = url_rc.l + 11.0f;
        const float cyi = url_rc.cy();
        const float inner_w = url_rc.w() - 22.0f;
        if (set_update_url_.empty() && !focused) {
            text_v(canvas_, "https://example.com/ffguestreset/latest.json", tx, cyi, inner_w, 11.5f, 400, "Segoe UI",
                   rgba(0x505A68));
        } else {
            float scroll = url_text_scroll_;
            float caret_rel = canvas_.caret_x(set_update_url_, set_caret_, inner_w, ist, &scroll);
            url_text_scroll_ = scroll;
            float full_w = canvas_.measure_text_width(set_update_url_, ist);
            float draw_x = tx - scroll;
            canvas_.push_axis_clip(Rect{url_rc.l + 6.0f, url_rc.t + 1.0f, url_rc.r - 6.0f, url_rc.b - 1.0f});
            if (focused && set_sel_all_ && !set_update_url_.empty()) {
                canvas_.fill_rrect(Rect{draw_x - 2.0f, cyi - 9.5f, draw_x + full_w + 3.0f, cyi + 9.5f}, 3.5f,
                                   rgba(col::kAccent, 0.32f));
            }
            if (!set_update_url_.empty())
                text_v(canvas_, set_update_url_, draw_x, cyi, full_w + 16.0f, 11.5f, 400, "Segoe UI", rgba(col::kText));
            canvas_.pop_axis_clip();
            if (focused && !set_sel_all_ && std::fmod(now_, 1.06) < 0.56) {
                float cx = tx + caret_rel;
                canvas_.draw_line(cx, cyi - 9.0f, cx, cyi + 9.0f, rgba(col::kText, 0.95f), 1.5f);
            }
        }
        regions_.push_back({ID_SETTINGS_URL, url_rc});
    }
    text_v(canvas_, "Releases are verified with an embedded ECDSA signature and SHA-256 before installing.", ix + 2.0f,
           row2 + 42.0f, iw, 9.8f, 400, "Segoe UI", rgba(col::kDim));

    // ---- Section 3: behavior toggles.
    y = row2 + 32.0f + 30.0f;
    text_v(canvas_, "Behavior", ix, y, 200.0f, 11.6f, 600, "Segoe UI", rgba(col::kText));
    struct Row3 {
        int id;
        const char* label;
        bool on;
    };
    Row3 rows3[3] = {
        {ID_SETTINGS_AUTOCHECK, "Check for updates at startup", set_auto_check_},
        {ID_SETTINGS_AUTOOPEN, "Open the game and wait for the new guest ID after reset", set_auto_open_},
        {ID_SETTINGS_ROTATE, "Rotate advertising ID (GAID) — Android ID stays unchanged", set_rotate_},
    };
    float ry = y + 15.0f;
    for (int i = 0; i < 3; ++i) {
        Rect rr{ix - 4.0f, ry + i * 31.0f, ir + 4.0f, ry + i * 31.0f + 29.0f};
        float hv = hover_val(rows3[i].id);
        canvas_.fill_rrect(rr, 7.0f, rgba(0xFFFFFF, 0.04f * hv));
        float cyr = rr.cy();
        text_v(canvas_, rows3[i].label, ix + 4.0f, cyr, rr.w() - 82.0f, 11.4f, 400, "Segoe UI", rgba(col::kTextSoft));
        draw_toggle(rows3[i].id, ir - 8.0f - 38.0f, cyr, rows3[i].on, col::kGold);
        regions_.push_back({rows3[i].id, rr});
    }
    float rows_bottom = ry + 3.0f * 31.0f;

    // ---- Error line.
    if (!set_error_.empty()) {
        float ey = std::min(rows_bottom + 12.0f, p.b - 74.0f);
        canvas_.draw_glyph(L"\uE7BA", Rect{ix, ey - 8.5f, ix + 17.0f, ey + 8.5f}, rgba(col::kError), 9.5f);
        text_v(canvas_, set_error_, ix + 23.0f, ey, iw - 23.0f, 10.6f, 400, "Segoe UI", rgba(0xF0A9A5));
    }

    // ---- Footer.
    float by = p.b - 46.0f;
    canvas_.draw_line(ix, by - 9.0f, ir, by - 9.0f, rgba(col::kBorderSoft), 1.0f);
    Rect save_rc{ir - 122.0f, by, ir, by + 34.0f};
    Rect cancel_rc{save_rc.l - 8.0f - 82.0f, by, save_rc.l - 8.0f, by + 34.0f};
    draw_button(ID_SETTINGS_CANCEL, cancel_rc, "Cancel", BtnKind::Secondary, nullptr, true, 7.0f, 11.5f);
    draw_button(ID_SETTINGS_SAVE, save_rc, "Save changes", BtnKind::PrimaryGold, nullptr, true, 7.0f, 11.5f);
    float fw = cancel_rc.l - 14.0f - ix;
    if (fw > 60.0f) {
        TextStyle fst = mk(9.8f, 400, "Segoe UI");
        std::string fpath = "Saved to " + fit_middle(canvas_, path_utf8(config_file()), fw - 48.0f, fst);
        text_v(canvas_, fpath, ix, by + 17.0f, fw, 9.8f, 400, "Segoe UI", rgba(col::kDim));
    }
}

// ============================================================================
// Software updates
// ============================================================================
void AppUi::Impl::draw_modal_updates(const Rect& p) {
    canvas_.fill_rrect_vgrad(p, 12.0f, rgba(0x1B1F26), rgba(0x161A20));

    const UpdState st = upd_state_;

    // ---- Header.
    float hx = p.l + 18.0f, hy = p.t + 16.0f;
    Rect it{hx, hy, hx + 30.0f, hy + 30.0f};
    if (!canvas_.draw_png_resource(kResLogoUpdate, it, 8.0f) &&
        !canvas_.draw_png_resource(kResLogoApp, it, 8.0f)) {
        canvas_.fill_rrect(it, 8.0f, rgba(col::kSurfaceHi));
        canvas_.stroke_rrect(it, 8.0f, rgba(col::kBorder), 1.0f);
        canvas_.draw_glyph(L"\uE896", it, rgba(col::kGold), 11.5f);
    }
    float htx = hx + 30.0f + 11.0f;
    text_v(canvas_, "Software Updates", htx, hy + 9.0f, 320.0f, 15.5f, 700, "Segoe UI", rgba(col::kText));
    text_v(canvas_, "Signed online updates — settings, guest backups and logs are kept.", htx, hy + 25.0f, p.r - 54.0f - htx,
           10.6f, 400, "Segoe UI", rgba(col::kMuted));
    {
        Rect xr{p.r - 18.0f - 26.0f, hy + 2.0f, p.r - 18.0f, hy + 28.0f};
        float hv = hover_val(ID_UPDATES_CLOSE), pv = press_val(ID_UPDATES_CLOSE);
        canvas_.fill_rrect(xr, 6.0f, rgba(0xFFFFFF, 0.07f * hv + (pv > 0.01f ? 0.03f : 0.0f)));
        canvas_.draw_glyph(L"\uE8BB", xr, mix(rgba(col::kMuted), rgba(col::kText), hv), 9.0f);
        regions_.push_back({ID_UPDATES_CLOSE, xr});
    }
    canvas_.draw_line(p.l + 18.0f, p.t + 58.0f, p.r - 18.0f, p.t + 58.0f, rgba(col::kBorderSoft), 1.0f);

    // ---- Version boxes.
    const float ix = p.l + 18.0f, ir = p.r - 18.0f, iw = ir - ix;
    const float mid = p.cx();
    float vy = p.t + 68.0f, vh = 64.0f;
    float bw = (iw - 36.0f) * 0.5f;
    Rect b1{ix, vy, ix + bw, vy + vh};
    Rect b2{ir - bw, vy, ir, vy + vh};

    const std::string latest_ver = st == UpdState::UpToDate ? std::string(current_version())
                                 : ((st == UpdState::Available || st == UpdState::Downloading) ? upd_info_.version : std::string());
    auto box = [&](const Rect& rc, const char* label, const std::string& ver, const std::string& sub, uint32_t vcol,
                   uint32_t border_tint, float border_strength) {
        canvas_.fill_rrect(rc, 8.0f, rgba(0x12161B));
        canvas_.stroke_rrect(rc, 8.0f, mix(rgba(col::kBorderSoft), rgba(border_tint, 0.62f), border_strength), 1.0f);
        text_v(canvas_, label, rc.l + 12.0f, rc.t + 12.0f, rc.w() - 24.0f, 8.8f, 700, "Segoe UI", rgba(col::kMuted));
        text_v(canvas_, ver.empty() ? "—" : "v" + ver, rc.l + 12.0f, rc.t + 31.0f, rc.w() - 24.0f, 17.0f, 700, "Segoe UI",
               rgba(vcol));
        text_v(canvas_, sub, rc.l + 12.0f, rc.t + 50.0f, rc.w() - 24.0f, 9.4f, 400, "Segoe UI", rgba(col::kDim));
    };

    uint32_t latest_col = col::kDim, latest_tint = col::kBorder, latest_strength = 0.0f;
    std::string latest_sub = "Not checked";
    if (st == UpdState::Available || st == UpdState::Downloading) {
        latest_col = col::kGoldHi;
        latest_tint = col::kGold;
        latest_strength = 0.85f;
        latest_sub = upd_info_.published.empty() ? "Signed release" : "Published " + fmt_published(upd_info_.published);
    } else if (st == UpdState::UpToDate) {
        latest_col = col::kGreenHi;
        latest_tint = col::kGreen;
        latest_strength = 0.8f;
        latest_sub = "Newest release";
    } else if (st == UpdState::Checking || st == UpdState::Idle) {
        latest_sub = "Checking the feed…";
    } else if (st == UpdState::NotConfigured) {
        latest_sub = "No update server";
    } else if (st == UpdState::Error) {
        latest_sub = "Couldn't check";
    }
    box(b1, "INSTALLED", current_version(), "On this PC", col::kText, col::kBorder, 0.0f);
    box(b2, "LATEST", latest_ver, latest_sub, latest_col, latest_tint, latest_strength);
    text_c(canvas_, "\xE2\x86\x92", mid, vy + vh * 0.5f, 17.0f, 600, "Segoe UI", rgba(col::kMuted));

    // ---- Status area.
    const float y2 = p.t + 142.0f;
    switch (st) {
        case UpdState::Idle:
        case UpdState::Checking: {
            float ang = static_cast<float>(std::fmod(now_ * 300.0, 360.0));
            Rect sr{p.l + 18.0f, y2 + 8.0f, p.r - 18.0f, y2 + 64.0f};
            canvas_.fill_rrect(sr, 8.0f, rgba(0x12161B));
            canvas_.stroke_rrect(sr, 8.0f, rgba(col::kBorderSoft), 1.0f);
            canvas_.draw_spinner(p.l + 42.0f, y2 + 36.0f, 10.0f, ang, rgba(0x303845), rgba(col::kGold), 2.2f);
            text_v(canvas_, "Checking for updates…", p.l + 64.0f, y2 + 27.0f, p.r - 96.0f - (p.l + 64.0f), 13.5f, 600,
                   "Segoe UI", rgba(col::kText));
            std::string host = host_of_url(effective_update_url(cfg_));
            text_v(canvas_, "Contacting " + (host.empty() ? std::string("update server") : host) +
                                " and verifying the signed manifest over HTTPS.",
                   p.l + 64.0f, y2 + 45.0f, p.r - 84.0f - (p.l + 64.0f), 10.6f, 400, "Segoe UI", rgba(col::kMuted));
            break;
        }
        case UpdState::UpToDate: {
            state_icon(p.l + 42.0f, y2 + 24.0f, 18.0f, col::kGreen, L"\uE73E");
            text_v(canvas_, "You're up to date", p.l + 68.0f, y2 + 14.0f, p.r - 94.0f - (p.l + 68.0f), 14.5f, 700, "Segoe UI",
                   rgba(col::kText));
            text_v(canvas_, "v" + std::string(current_version()) + " is the newest release on the update server.",
                   p.l + 68.0f, y2 + 33.0f, p.r - 94.0f - (p.l + 68.0f), 10.8f, 400, "Segoe UI", rgba(col::kMuted));
            text_v(canvas_, "You'll be notified automatically when a newer signed release is published.", p.l + 68.0f,
                   y2 + 50.0f, p.r - 94.0f - (p.l + 68.0f), 10.2f, 400, "Segoe UI", rgba(col::kDim));
            break;
        }
        case UpdState::Available:
        case UpdState::Downloading: {
            {
                // Expanding pulse rings behind the icon while an update is ready.
                float t = static_cast<float>(now_);
                for (int k = 0; k < 2; ++k) {
                    float rp = static_cast<float>(std::fmod(t * 0.9 + k * 0.5, 1.0));
                    canvas_.stroke_circle(p.l + 42.0f, y2 + 16.0f, 17.0f + rp * 9.0f,
                                          rgba(col::kGold, 0.40f * (1.0f - rp)), 1.5f);
                }
            }
            state_icon(p.l + 42.0f, y2 + 16.0f, 17.0f, col::kGold, L"\uE896");
            if (st == UpdState::Available) {
                text_v(canvas_, "Version " + upd_info_.version + " is ready to install", p.l + 68.0f, y2 + 7.0f,
                       p.r - 94.0f - (p.l + 68.0f), 14.5f, 700, "Segoe UI", rgba(col::kText));
                std::string meta = format_bytes(upd_info_.size) + "  ·  Signed release";
                if (!upd_info_.min_version.empty()) meta += "  ·  Requires v" + upd_info_.min_version + "+";
                text_v(canvas_, meta, p.l + 68.0f, y2 + 26.0f, p.r - 94.0f - (p.l + 68.0f), 10.6f, 400, "Segoe UI",
                       rgba(col::kMuted));
                Rect nb{p.l + 18.0f, y2 + 42.0f, p.r - 18.0f, y2 + 118.0f};
                canvas_.fill_rrect(nb, 8.0f, rgba(0x12161B));
                canvas_.stroke_rrect(nb, 8.0f, rgba(col::kBorderSoft), 1.0f);
                text_v(canvas_, "WHAT'S NEW IN " + upd_info_.version, nb.l + 12.0f, nb.t + 12.0f, nb.w() - 24.0f, 8.8f, 700,
                       "Segoe UI", rgba(col::kMuted));
                std::string notes = trim(upd_info_.notes);
                if (notes.empty()) notes = "Bug fixes and performance improvements.";
                TextStyle nst = mk(10.8f, 400, "Segoe UI");
                nst.line_height = 15.0f;
                canvas_.draw_wrapped(notes, nb.l + 12.0f, nb.t + 22.0f, nb.w() - 24.0f, nb.h() - 28.0f, nst,
                                     rgba(col::kTextSoft), true);
                if (!upd_error_.empty()) {
                    // A previous download / verification attempt failed; keep the
                    // reason visible until the next attempt so the user knows why.
                    Rect eb{p.l + 18.0f, y2 + 124.0f, p.r - 18.0f, y2 + 156.0f};
                    canvas_.fill_rrect(eb, 7.0f, rgba(col::kError, 0.10f));
                    canvas_.stroke_rrect(eb, 7.0f, rgba(col::kError, 0.34f), 1.0f);
                    canvas_.draw_glyph(L"\uE783", Rect{eb.l + 7.0f, eb.t, eb.l + 28.0f, eb.b}, rgba(0xE57A7E), 9.5f);
                    text_v(canvas_, "Install failed: " + upd_error_, eb.l + 32.0f, eb.cy(), eb.w() - 40.0f, 10.4f, 400,
                           "Segoe UI", rgba(0xF0A9A5));
                }
            } else {
                text_v(canvas_, dl_cancelling_ ? "Cancelling download…" : "Downloading v" + upd_info_.version + "…",
                       p.l + 68.0f, y2 + 6.0f, p.r - 94.0f - (p.l + 68.0f), 14.5f, 700, "Segoe UI", rgba(col::kText));
                text_v(canvas_, "The update is verified (size, SHA-256, signature) before it is installed.", p.l + 68.0f,
                       y2 + 25.0f, p.r - 94.0f - (p.l + 68.0f), 10.6f, 400, "Segoe UI", rgba(col::kMuted));
                float prog = clampf(download_progress_, 0.0f, 1.0f);
                Rect bar{p.l + 18.0f, y2 + 46.0f, p.r - 18.0f, y2 + 52.0f};
                canvas_.fill_rrect(bar, 3.0f, rgba(0x252B35));
                if (prog > 0.002f) {
                    Rect fillr{bar.l, bar.t, std::max(bar.l + 8.0f, bar.l + bar.w() * prog), bar.b};
                    canvas_.fill_rrect(fillr, 3.0f, rgba(col::kGold));
                }
                std::string left = format_bytes(dl_received_) + " of " + format_bytes(dl_total_ > 0 ? dl_total_ : upd_info_.size);
                std::string right = std::to_string(static_cast<int>(prog * 100.0f + 0.5f)) + "%";
                float rw = tw(canvas_, right, 11.5f, 700, "Segoe UI");
                text_v(canvas_, left, bar.l + 2.0f, y2 + 66.0f, bar.w() - rw - 12.0f, 11.0f, 400, "Segoe UI",
                       rgba(col::kTextSoft));
                text_v(canvas_, right, bar.r - rw, y2 + 66.0f, rw + 6.0f, 11.5f, 700, "Segoe UI", rgba(col::kGoldHi));
                text_v(canvas_, "The app closes automatically and restarts into the new version once verification passes.",
                       bar.l + 2.0f, y2 + 86.0f, bar.w(), 10.2f, 400, "Segoe UI", rgba(col::kDim));
            }
            break;
        }
        case UpdState::NotConfigured: {
            state_icon(p.l + 42.0f, y2 + 24.0f, 18.0f, col::kBlue, L"\uE946");
            text_v(canvas_, "No update server configured", p.l + 68.0f, y2 + 14.0f, p.r - 94.0f - (p.l + 68.0f), 14.5f, 700,
                   "Segoe UI", rgba(col::kText));
            TextStyle bst = mk(11.0f, 400, "Segoe UI");
            bst.line_height = 16.2f;
            canvas_.draw_wrapped(
                "Add the HTTPS address of your signed latest.json manifest in Settings to receive new releases automatically. "
                "Existing backups, settings and this installation are never removed by updates.",
                p.l + 68.0f, y2 + 32.0f, p.r - 18.0f - (p.l + 68.0f), 92.0f, bst, rgba(col::kMuted), true);
            break;
        }
        case UpdState::Error: {
            state_icon(p.l + 42.0f, y2 + 24.0f, 18.0f, col::kError, L"\uE783");
            text_v(canvas_, "Couldn't check for updates", p.l + 68.0f, y2 + 14.0f, p.r - 94.0f - (p.l + 68.0f), 14.5f, 700,
                   "Segoe UI", rgba(col::kText));
            TextStyle bst = mk(10.8f, 400, "Segoe UI");
            bst.line_height = 15.5f;
            std::string msg = upd_error_.empty() ? "The update feed could not be reached or failed verification." : upd_error_;
            canvas_.draw_wrapped(msg, p.l + 68.0f, y2 + 32.0f, p.r - 18.0f - (p.l + 68.0f), 64.0f, bst, rgba(0xF0A9A5), true);
            text_v(canvas_, "Check your connection and the feed URL, then retry.", p.l + 68.0f, y2 + 100.0f,
                   p.r - 94.0f - (p.l + 68.0f), 10.2f, 400, "Segoe UI", rgba(col::kDim));
            break;
        }
    }

    // ---- Footer.
    float by = p.b - 44.0f;
    canvas_.draw_line(ix, p.b - 54.0f, ir, p.b - 54.0f, rgba(col::kBorderSoft), 1.0f);

    // Left: Close (not during download).
    if (st != UpdState::Downloading) {
        Rect close_rc{ix, by, ix + 72.0f, by + 32.0f};
        draw_button(ID_UPDATES_CLOSE, close_rc, "Close", BtnKind::Ghost, nullptr, true, 7.0f, 11.5f);
    }

    // Right: context-dependent primary action.
    auto put_primary = [&](int id, const std::string& label, BtnKind kind, const wchar_t* glyph, bool has_icon, bool enabled,
                           bool spinner) {
        float icon_w = has_icon ? 15.0f : 0.0f;
        int weight = 600;
        float font = 11.5f;
        float lw_ = tw(canvas_, label, font, weight, "Segoe UI");
        float wbtn = 14.0f + icon_w + (icon_w > 0.0f ? 7.0f : 0.0f) + lw_ + 14.0f;
        Rect rc{ir - wbtn, by, ir, by + 32.0f};
        draw_button(id, rc, label, kind, glyph, enabled, 7.0f, font, false, spinner);
    };

    switch (st) {
        case UpdState::Idle:
        case UpdState::Checking:
            put_primary(ID_UPDATES_RETRY, "Checking…", BtnKind::Secondary, nullptr, false, false, true);
            break;
        case UpdState::UpToDate:
            put_primary(ID_UPDATES_RETRY, "Check again", BtnKind::Secondary, nullptr, false, true, false);
            break;
        case UpdState::Error:
            put_primary(ID_UPDATES_RETRY, "Retry", BtnKind::PrimaryGold, nullptr, false, true, false);
            break;
        case UpdState::NotConfigured:
            put_primary(ID_UPDATES_OPEN_SETTINGS, "Open Settings", BtnKind::SecondaryGold, nullptr, false, true, false);
            break;
        case UpdState::Available:
            put_primary(ID_UPDATES_INSTALL, "Install update", BtnKind::PrimaryGold, L"\uE896", true, true, false);
            break;
        case UpdState::Downloading:
            put_primary(ID_UPDATES_CANCEL_DOWNLOAD, dl_cancelling_ ? "Cancelling…" : "Cancel download", BtnKind::Secondary,
                        nullptr, false, !dl_cancelling_, dl_cancelling_);
            break;
    }
}

}  // namespace ui
