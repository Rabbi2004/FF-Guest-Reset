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
        pw = 636.0f;
        ph = 470.0f;
    } else if (modal_ == Modal::Updates) {
        pw = 540.0f;
        ph = 368.0f;
    } else if (modal_ == Modal::Farm) {
        pw = 560.0f;
        ph = 470.0f;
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
        case Modal::Farm: draw_modal_farm(p); break;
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
        draw_hover_fx(ID_CONFIRM_CANCEL, xr, 6.0f);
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
void AppUi::Impl::draw_input_field(int id, const Rect& rc, const std::string& text, const std::string& placeholder,
                                   int focus_id, float font, const char* fam) {
    input_rect_[focus_id] = rc;
    const bool focused = set_focus_ == focus_id;
    TextStyle ist = mk(font, 400, fam);
    if (focused) canvas_.stroke_rrect(rc.inset(-2.5f), 9.5f, rgba(col::kAccent, 0.24f), 2.0f);
    canvas_.fill_rrect(rc, 7.0f, rgba(0x0E1116));
    canvas_.stroke_rrect(rc, 7.0f, focused ? rgba(col::kAccent, 0.95f) : rgba(col::kBorder), focused ? 1.5f : 1.0f);
    const float tx = rc.l + 11.0f;
    const float cyi = rc.cy();
    const float inner_w = rc.w() - 22.0f;
    if (inner_w > 4.0f) {
        if (text.empty() && !focused) {
            text_v(canvas_, placeholder, tx, cyi, inner_w, font, 400, fam, rgba(0x505A68));
        } else {
            float scroll = input_scroll_[focus_id];
            float caret_rel = 0.0f;
            if (focused) {
                caret_rel = canvas_.caret_x(text, set_caret_, inner_w, ist, &scroll);
                input_scroll_[focus_id] = scroll;
            }
            float full_w = canvas_.measure_text_width(text, ist);
            float draw_x = tx - scroll;
            canvas_.push_axis_clip(Rect{rc.l + 6.0f, rc.t + 1.0f, rc.r - 6.0f, rc.b - 1.0f});
            if (focused && set_sel_all_ && !text.empty()) {
                canvas_.fill_rrect(Rect{draw_x - 2.0f, cyi - font * 0.82f, draw_x + full_w + 3.0f, cyi + font * 0.82f}, 3.5f,
                                   rgba(col::kAccent, 0.32f));
            }
            if (!text.empty())
                text_v(canvas_, text, draw_x, cyi, full_w + 16.0f, font, 400, fam, rgba(col::kText));
            canvas_.pop_axis_clip();
            if (focused && !set_sel_all_ && std::fmod(now_, 1.06) < 0.56) {
                float cx = tx + caret_rel;
                canvas_.draw_line(cx, cyi - font * 0.78f, cx, cyi + font * 0.78f, rgba(col::kText, 0.95f), 1.5f);
            }
        }
    }
    regions_.push_back({id, rc});
}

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
    text_v(canvas_, "Backup location, update feed, reset behavior and old guest login.", htx, hy + 25.0f, p.r - 54.0f - htx,
           10.6f, 400, "Segoe UI", rgba(col::kMuted));
    {
        Rect xr{p.r - 18.0f - 26.0f, hy + 2.0f, p.r - 18.0f, hy + 28.0f};
        float hv = hover_val(ID_SETTINGS_CLOSE), pv = press_val(ID_SETTINGS_CLOSE);
        canvas_.fill_rrect(xr, 6.0f, rgba(0xFFFFFF, 0.07f * hv + (pv > 0.01f ? 0.03f : 0.0f)));
        draw_hover_fx(ID_SETTINGS_CLOSE, xr, 6.0f);
        canvas_.draw_glyph(L"\uE8BB", xr, mix(rgba(col::kMuted), rgba(col::kText), hv), 9.0f);
        regions_.push_back({ID_SETTINGS_CLOSE, xr});
    }
    canvas_.draw_line(p.l + 18.0f, p.t + 58.0f, p.r - 18.0f, p.t + 58.0f, rgba(col::kBorderSoft), 1.0f);

    // ---- Left sidebar: settings sections.
    Rect sb{p.l + 12.0f, p.t + 66.0f, p.l + 160.0f, p.b - 12.0f};
    canvas_.fill_rrect(sb, 10.0f, rgba(0x12161B));
    canvas_.stroke_rrect(sb, 10.0f, rgba(col::kBorderSoft), 1.0f);
    struct TabDef {
        int id;
        int tab;
        const wchar_t* glyph;
        const char* title;
        const char* sub;
    };
    const TabDef tabs[2] = {
        {ID_SETTINGS_TAB_GENERAL, 0, L"\uE713", "General", "Backup & updates"},
        {ID_SETTINGS_TAB_OLD, 1, L"\uE77B", "Old Guest ID", "Restore a backup"},
    };
    for (int i = 0; i < 2; ++i) {
        Rect tr{sb.l + 8.0f, sb.t + 8.0f + i * 56.0f, sb.r - 8.0f, sb.t + 8.0f + i * 56.0f + 50.0f};
        const bool sel = set_tab_ == tabs[i].tab;
        const float hv = hover_val(tabs[i].id);
        if (sel) {
            canvas_.fill_rrect(tr, 8.0f, rgba(col::kGold, 0.13f));
            canvas_.stroke_rrect(tr, 8.0f, rgba(col::kGold, 0.34f), 1.0f);
            canvas_.fill_rrect(Rect{tr.l, tr.t + 10.0f, tr.l + 3.0f, tr.b - 10.0f}, 1.5f, rgba(col::kGold));
        } else {
            canvas_.fill_rrect(tr, 8.0f, rgba(0xFFFFFF, 0.045f * hv));
        }
        draw_hover_fx(tabs[i].id, tr, 8.0f);
        Rect ic{tr.l + 11.0f, tr.cy() - 11.0f, tr.l + 33.0f, tr.cy() + 11.0f};
        canvas_.fill_rrect(ic, 6.0f, rgba(sel ? col::kGold : 0xFFFFFF, sel ? 0.16f : 0.06f));
        canvas_.draw_glyph(tabs[i].glyph, ic, sel ? rgba(col::kGoldHi) : mix(rgba(col::kMuted), rgba(col::kText), hv),
                           10.5f);
        const float ttx = ic.r + 9.0f;
        const float twd = tr.r - 8.0f - ttx;
        text_v(canvas_, tabs[i].title, ttx, tr.cy() - 7.0f, twd, 11.4f, 600, "Segoe UI",
               sel ? rgba(col::kText) : mix(rgba(col::kTextSoft), rgba(col::kText), hv));
        text_v(canvas_, tabs[i].sub, ttx, tr.cy() + 8.0f, twd, 9.4f, 400, "Segoe UI",
               sel ? rgba(col::kGoldHi) : rgba(col::kMuted));
        regions_.push_back({tabs[i].id, tr});
    }
    {
        // Small note pinned to the bottom of the sidebar.
        Rect hb{sb.l + 12.0f, sb.b - 74.0f, sb.r - 10.0f, sb.b - 12.0f};
        canvas_.draw_glyph(L"\uE72E", Rect{hb.l, hb.t, hb.l + 14.0f, hb.t + 14.0f}, rgba(col::kDim), 9.0f);
        TextStyle hst = mk(9.4f, 400, "Segoe UI");
        hst.line_height = 13.2f;
        canvas_.draw_wrapped("Old guest IDs stay saved in your Backup folder — never lost after a reset.", hb.l, hb.t + 19.0f,
                             hb.w(), 40.0f, hst, rgba(col::kDim), true);
    }

    const float ix = sb.r + 14.0f, ir = p.r - 16.0f, iw = ir - ix;
    float y = p.t + 70.0f;

    // ========================================================================
    // Old Guest ID Login
    // ========================================================================
    if (set_tab_ == 1) {
        text_v(canvas_, "Old Guest ID Login", ix, y + 6.0f, iw, 13.0f, 700, "Segoe UI", rgba(col::kText));
        text_v(canvas_, "Restore a guest ID saved in your Backup folder and log straight back into it.", ix, y + 24.0f, iw,
               10.1f, 400, "Segoe UI", rgba(col::kMuted));
        text_v(canvas_, "SAVED GUEST IDS", ix + 1.0f, y + 46.0f, iw, 8.8f, 700, "Segoe UI", rgba(col::kMuted));

        // ---- Saved guest list (scrollable), with a caption row that lines up with
        // the fixed columns inside every row: UID, nickname, saved-on date, game.
        Rect lrc{ix, y + 66.0f, ir, y + 190.0f};
        old_list_rc_ = lrc;
        const float pad = 4.0f, row_h = 28.0f, step = 30.0f;
        const float view_h = lrc.h() - pad * 2.0f;
        const int n = static_cast<int>(old_list_.size());
        old_list_max_scroll_ = std::max(0.0f, static_cast<float>(n) * step - view_h);
        const float cap_ux = lrc.l + pad + 21.0f;
        const float cap_nx = cap_ux + 78.0f;
        const float cap_ax = lrc.r - pad - (old_list_max_scroll_ > 0.0f ? 8.0f : 1.0f) - 8.0f - 104.0f;
        const float cap_dx = cap_ax - 6.0f - 66.0f;
        const float cap_lx = cap_dx - 8.0f - 40.0f;
        text_v(canvas_, "UID", cap_ux, y + 56.0f, 70.0f, 8.2f, 600, "Segoe UI", rgba(col::kDim));
        text_v(canvas_, "NICKNAME", cap_nx, y + 56.0f, std::max(20.0f, cap_lx - 10.0f - cap_nx), 8.2f, 600, "Segoe UI",
               rgba(col::kDim));
        text_v(canvas_, "LEVEL", cap_lx, y + 56.0f, 40.0f, 8.2f, 600, "Segoe UI", rgba(col::kDim), Align::Right);
        text_v(canvas_, "SAVED ON", cap_dx, y + 56.0f, 66.0f, 8.2f, 600, "Segoe UI", rgba(col::kDim), Align::Right);
        text_v(canvas_, "GAME", cap_ax, y + 56.0f, 104.0f, 8.2f, 600, "Segoe UI", rgba(col::kDim), Align::Right);
        canvas_.fill_rrect(lrc, 8.0f, rgba(0x12161B));
        canvas_.stroke_rrect(lrc, 8.0f, rgba(col::kBorderSoft), 1.0f);
        old_list_scroll_ = clampf(old_list_scroll_, 0.0f, old_list_max_scroll_);
        if (n == 0) {
            canvas_.draw_glyph(L"\uE77B", Rect{lrc.cx() - 10.0f, lrc.t + 24.0f, lrc.cx() + 10.0f, lrc.t + 44.0f},
                               rgba(col::kDim), 13.0f);
            text_v(canvas_, backup_scanning_ ? "Scanning the Backup folder…" : "No verified guest backups found yet.",
                   lrc.l + 12.0f, lrc.t + 57.0f, lrc.w() - 24.0f, 11.0f, 600, "Segoe UI", rgba(col::kTextSoft),
                   Align::Center);
            text_v(canvas_, "Reset a game once (or add a backup) and its guest ID will appear here.", lrc.l + 12.0f,
                   lrc.t + 76.0f, lrc.w() - 24.0f, 9.8f, 400, "Segoe UI", rgba(col::kMuted), Align::Center);
        } else {
            const bool scrollable = old_list_max_scroll_ > 0.0f;
            Rect inner{lrc.l + pad + 1.0f, lrc.t + pad, lrc.r - pad - (scrollable ? 8.0f : 1.0f), lrc.b - pad};
            canvas_.push_axis_clip(inner);
            for (int i = 0; i < n; ++i) {
                const float rt = inner.t + static_cast<float>(i) * step - old_list_scroll_;
                Rect rr{inner.l, rt + 1.0f, inner.r, rt + row_h - 1.0f};
                if (rr.b < inner.t || rr.t > inner.b) continue;
                const BackupSummary& b = old_list_[i];
                const int rid = ID_SETTINGS_OLD_ROW + i;
                const bool sel = old_sel_ == i;
                const float hv = hover_val(rid);
                if (sel) {
                    canvas_.fill_rrect(rr, 6.0f, rgba(col::kGold, 0.13f));
                    canvas_.stroke_rrect(rr, 6.0f, rgba(col::kGold, 0.34f), 1.0f);
                } else if (hv > 0.01f) {
                    canvas_.fill_rrect(rr, 6.0f, rgba(0xFFFFFF, 0.05f * hv));
                }
                draw_hover_fx(rid, rr, 6.0f);
                canvas_.fill_circle(rr.l + 11.0f, rr.cy(), 2.6f, sel ? rgba(col::kGold) : rgba(col::kMuted, 0.8f));
                const float app_x = rr.r - 8.0f - 104.0f;
                const float date_x = app_x - 6.0f - 66.0f;
                const float ux = rr.l + 21.0f;
                text_v(canvas_, b.guest_uid, ux, rr.cy(), 70.0f, 11.2f, 600, "Consolas",
                       sel ? rgba(col::kText) : rgba(col::kTextSoft));
                // The nickname the farm recorded for this exact UID; a dash means the
                // backup predates naming - nothing is ever guessed or invented.
                const float nx = ux + 78.0f;
                const float lv_x = date_x - 8.0f - 40.0f;
                const float nw = std::max(20.0f, lv_x - 10.0f - nx);
                const auto nit = old_nick_.find(b.guest_uid);
                std::string nick = nit == old_nick_.end() ? std::string() : nit->second;
                if (!nick.empty() && canvas_.measure_text_width(nick, mk(10.2f, 600, "Segoe UI")) > nw)
                    nick = ellipsize_end(nick, 18);
                text_v(canvas_, nick.empty() ? "\xE2\x80\x94" : nick, nx, rr.cy(), nw, 10.2f, 600, "Segoe UI",
                       nick.empty() ? rgba(col::kDim) : (sel ? rgba(col::kGoldHi) : rgba(col::kTextSoft)));
                // Level read off the proof shot when the ID was farmed; a dash means
                // it was never recorded (backup predates the level reader).
                const auto lit = old_lvl_.find(b.guest_uid);
                const int lvl = lit == old_lvl_.end() ? 0 : lit->second;
                text_v(canvas_, lvl > 0 ? "Lv " + std::to_string(lvl) : std::string("\xE2\x80\x94"), lv_x, rr.cy(),
                       40.0f, 9.6f, 600, "Consolas",
                       lvl > 0 ? (sel ? rgba(col::kGoldHi) : rgba(col::kTextSoft)) : rgba(col::kDim), Align::Right);
                std::string dt = b.created_at.size() >= 10 ? b.created_at.substr(0, 10) : b.created_at;
                text_v(canvas_, dt, date_x, rr.cy(), 66.0f, 8.8f, 400, "Consolas", rgba(col::kDim), Align::Right);
                std::string appn = b.app_name.empty() ? b.package : b.app_name;
                TextStyle ast = mk(9.6f, 400, "Segoe UI");
                if (canvas_.measure_text_width(appn, ast) > 104.0f) appn = ellipsize_end(appn, 18);
                text_v(canvas_, appn, app_x, rr.cy(), 104.0f, 9.6f, 400, "Segoe UI",
                       sel ? rgba(col::kGoldHi) : rgba(col::kMuted), Align::Right);
                // Only the visible part of a row reacts to clicks.
                Rect vr{rr.l, std::max(rr.t, inner.t), rr.r, std::min(rr.b, inner.b)};
                if (vr.h() > 4.0f) regions_.push_back({rid, vr});
            }
            canvas_.pop_axis_clip();
            if (scrollable) {
                const float tt = lrc.t + 6.0f, tb = lrc.b - 6.0f;
                const float frac = view_h / (static_cast<float>(n) * step);
                float th = std::max(24.0f, (tb - tt) * frac);
                float ty = tt + (tb - tt - th) * (old_list_scroll_ / old_list_max_scroll_);
                canvas_.fill_rrect(Rect{lrc.r - 6.0f, tt, lrc.r - 3.0f, tb}, 1.5f, rgba(0xFFFFFF, 0.05f));
                canvas_.fill_rrect(Rect{lrc.r - 6.0f, ty, lrc.r - 3.0f, ty + th}, 1.5f, rgba(col::kGold, 0.55f));
            }
        }

        // ---- Guest UID + password fields.
        const float uid_w = 150.0f;
        Rect uid_rc{ix, y + 208.0f, ix + uid_w, y + 240.0f};
        Rect pass_rc{uid_rc.r + 10.0f, y + 208.0f, ir, y + 240.0f};
        text_v(canvas_, "Guest UID", ix + 1.0f, y + 196.0f, uid_w, 10.4f, 600, "Segoe UI", rgba(col::kTextSoft));
        text_v(canvas_, "Guest password", pass_rc.l + 1.0f, y + 196.0f, pass_rc.w(), 10.4f, 600, "Segoe UI",
               rgba(col::kTextSoft));
        draw_input_field(ID_SETTINGS_OLD_UID, uid_rc, old_uid_, "10-digit guest ID", 2, 12.0f, "Consolas");
        draw_input_field(ID_SETTINGS_OLD_PASS, pass_rc, old_pass_, "Password from the backup (optional)", 3, 10.6f,
                         "Consolas");

        // ---- Status / error / hint panel.
        Rect st_rc{ix, y + 250.0f, ir, y + 326.0f};
        const bool busy = old_login_active();
        if (busy) {
            canvas_.fill_rrect(st_rc, 8.0f, rgba(col::kGold, 0.08f));
            canvas_.stroke_rrect(st_rc, 8.0f, rgba(col::kGold, 0.26f), 1.0f);
            float ang = static_cast<float>(std::fmod(now_ * 300.0, 360.0));
            canvas_.draw_spinner(st_rc.l + 20.0f, st_rc.t + 22.0f, 7.5f, ang, rgba(0x303845), rgba(col::kGold), 2.0f);
            std::string head = old_busy_ ? (old_stage_.empty() ? old_status_ : old_stage_) : old_status_;
            if (head.empty()) head = "Working…";
            text_v(canvas_, head, st_rc.l + 36.0f, st_rc.t + 22.0f, st_rc.w() - 48.0f, 11.4f, 600, "Segoe UI",
                   rgba(col::kText));
            std::string sub = old_busy_
                                  ? (old_status_.empty() || old_status_ == old_stage_
                                         ? std::string("Restoring the saved guest profile — keep the emulator connected.")
                                         : old_status_)
                                  : std::string("Opening the game — waiting for the guest ID to log in…");
            text_v(canvas_, sub, st_rc.l + 36.0f, st_rc.t + 40.0f, st_rc.w() - 48.0f, 9.8f, 400, "Segoe UI",
                   rgba(col::kMuted));
        } else if (!old_error_.empty()) {
            canvas_.fill_rrect(st_rc, 8.0f, rgba(col::kError, 0.09f));
            canvas_.stroke_rrect(st_rc, 8.0f, rgba(col::kError, 0.32f), 1.0f);
            canvas_.draw_glyph(L"\uE783", Rect{st_rc.l + 12.0f, st_rc.t + 12.0f, st_rc.l + 28.0f, st_rc.t + 28.0f},
                               rgba(0xE57A7E), 9.5f);
            TextStyle est = mk(10.4f, 400, "Segoe UI");
            est.line_height = 14.8f;
            canvas_.draw_wrapped(old_error_, st_rc.l + 36.0f, st_rc.t + 10.0f, st_rc.w() - 48.0f, st_rc.h() - 16.0f, est,
                                 rgba(0xF0A9A5), true);
        } else if (old_success_ && !old_status_.empty()) {
            canvas_.fill_rrect(st_rc, 8.0f, rgba(col::kGreen, 0.08f));
            canvas_.stroke_rrect(st_rc, 8.0f, rgba(col::kGreen, 0.28f), 1.0f);
            canvas_.draw_glyph(L"\uE73E", Rect{st_rc.l + 12.0f, st_rc.t + 12.0f, st_rc.l + 28.0f, st_rc.t + 28.0f},
                               rgba(col::kGreen), 9.5f);
            TextStyle sst = mk(10.6f, 400, "Segoe UI");
            sst.line_height = 15.0f;
            canvas_.draw_wrapped(old_status_, st_rc.l + 36.0f, st_rc.t + 10.0f, st_rc.w() - 48.0f, st_rc.h() - 16.0f, sst,
                                 rgba(col::kTextSoft), true);
        } else {
            canvas_.fill_rrect(st_rc, 8.0f, rgba(0x12161B));
            canvas_.stroke_rrect(st_rc, 8.0f, rgba(col::kBorderSoft), 1.0f);
            canvas_.draw_glyph(L"\uE946", Rect{st_rc.l + 12.0f, st_rc.t + 12.0f, st_rc.l + 28.0f, st_rc.t + 28.0f},
                               rgba(col::kDim), 9.5f);
            TextStyle hst = mk(9.8f, 400, "Segoe UI");
            hst.line_height = 14.2f;
            canvas_.draw_wrapped(
                "Pick a saved guest ID above or type its UID and password, then press Login. The current guest is backed up "
                "first, so you can always switch back again.",
                st_rc.l + 36.0f, st_rc.t + 10.0f, st_rc.w() - 48.0f, st_rc.h() - 16.0f, hst, rgba(col::kMuted), true);
        }

        // ---- Footer.
        float by = p.b - 44.0f;
        canvas_.draw_line(ix, p.b - 54.0f, ir, p.b - 54.0f, rgba(col::kBorderSoft), 1.0f);
        Rect close_rc{ix, by, ix + 76.0f, by + 32.0f};
        draw_button(ID_SETTINGS_CLOSE, close_rc, "Close", BtnKind::Ghost, nullptr, true, 7.0f, 11.5f);
        std::string llabel = busy ? "Logging in…" : "Login to this Guest ID";
        float lwbtn = 14.0f + 15.0f + 7.0f + tw(canvas_, llabel, 11.8f, 600, "Segoe UI") + 14.0f;
        Rect login_rc{ir - lwbtn, by, ir, by + 32.0f};
        draw_button(ID_SETTINGS_OLD_LOGIN, login_rc, llabel, BtnKind::PrimaryGold, busy ? nullptr : L"\uE77B", !busy,
                    7.0f, 11.8f, false, busy);
        return;
    }

    // ========================================================================
    // General
    // ========================================================================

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
    draw_input_field(ID_SETTINGS_URL, url_rc, set_update_url_, "https://example.com/ffguestreset/latest.json", 1, 12.5f,
                     "Segoe UI");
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
        draw_hover_fx(ID_UPDATES_CLOSE, xr, 6.0f);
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

// ============================================================================
// Guest Farm
// ============================================================================
void AppUi::Impl::draw_modal_farm(const Rect& p) {
    canvas_.fill_rrect_vgrad(p, 12.0f, rgba(0x1B1F26), rgba(0x161A20));

    auto trunc = [&](const std::string& s, float maxw, float size, int weight) -> std::string {
        TextStyle st = mk(size, weight, "Segoe UI");
        if (canvas_.measure_text_width(s, st) <= maxw) return s;
        size_t keep = s.size();
        while (keep > 12 && canvas_.measure_text_width(ellipsize_end(s, keep), st) > maxw) keep -= 3;
        return ellipsize_end(s, keep);
    };

    // ---- Header.
    float hx = p.l + 18.0f, hy = p.t + 16.0f;
    Rect it{hx, hy, hx + 30.0f, hy + 30.0f};
    canvas_.fill_rrect(it, 8.0f, rgba(col::kGold, 0.15f));
    canvas_.stroke_rrect(it, 8.0f, rgba(col::kGold, 0.36f), 1.0f);
    canvas_.draw_glyph(L"\uE77B", it, rgba(col::kGold), 11.5f);
    float htx = hx + 30.0f + 11.0f;
    text_v(canvas_, "Guest Farm", htx, hy + 9.0f, 320.0f, 15.5f, 700, "Segoe UI", rgba(col::kText));
    text_v(canvas_, "Create new Free Fire guest IDs one by one and save every ID to a folder.", htx, hy + 25.0f,
           p.r - 54.0f - htx, 10.6f, 400, "Segoe UI", rgba(col::kMuted));
    {
        Rect xr{p.r - 18.0f - 26.0f, hy + 2.0f, p.r - 18.0f, hy + 28.0f};
        float hv = hover_val(ID_FARM_CLOSE), pv = press_val(ID_FARM_CLOSE);
        canvas_.fill_rrect(xr, 6.0f, rgba(0xFFFFFF, 0.07f * hv + (pv > 0.01f ? 0.03f : 0.0f)));
        draw_hover_fx(ID_FARM_CLOSE, xr, 6.0f);
        canvas_.draw_glyph(L"\uE8BB", xr, mix(rgba(col::kMuted), rgba(col::kText), hv), 9.0f);
        regions_.push_back({ID_FARM_CLOSE, xr});
    }
    canvas_.draw_line(p.l + 18.0f, p.t + 58.0f, p.r - 18.0f, p.t + 58.0f, rgba(col::kBorderSoft), 1.0f);

    const float ix = p.l + 18.0f, ir = p.r - 18.0f, iw = ir - ix;
    const float y0 = p.t + 68.0f;
    const bool running = farm_running_;

    // ---- Game selector.
    text_v(canvas_, "Game to farm", ix + 1.0f, y0 + 7.0f, 220.0f, 10.4f, 600, "Segoe UI", rgba(col::kTextSoft));
    struct GameOpt {
        int id;
        const char* label;
        int sel;
    };
    const GameOpt gs[2] = {
        {ID_FARM_GAME_FFMAX, "Free Fire MAX", 0},
        {ID_FARM_GAME_FF, "Free Fire", 1},
    };
    const float seg_gap = 8.0f;
    const float seg_w = (iw - seg_gap) * 0.5f;
    for (int i = 0; i < 2; ++i) {
        Rect sr{ix + i * (seg_w + seg_gap), y0 + 18.0f, ix + i * (seg_w + seg_gap) + seg_w, y0 + 48.0f};
        const bool sel = farm_game_sel_ == gs[i].sel;
        const float ghv = running ? 0.0f : hover_val(gs[i].id);
        if (sel) {
            canvas_.fill_rrect(sr, 8.0f, rgba(col::kGold, 0.14f + 0.04f * ghv));
            canvas_.stroke_rrect(sr, 8.0f, rgba(col::kGold, 0.42f + 0.25f * ghv), 1.2f);
        } else {
            canvas_.fill_rrect(sr, 8.0f, rgba(0xFFFFFF, 0.035f + 0.04f * ghv));
            canvas_.stroke_rrect(sr, 8.0f, rgba(col::kBorder), 1.0f);
        }
        if (!running) draw_hover_fx(gs[i].id, sr, 8.0f, 0.7f);
        text_v(canvas_, gs[i].label, sr.l, sr.cy(), sr.w(), 11.4f, 600, "Segoe UI",
               sel ? rgba(col::kGoldHi) : mix(rgba(col::kMuted), rgba(col::kText), ghv), Align::Center);
        if (!running) regions_.push_back({gs[i].id, sr});
    }

    // ---- Inputs: count + tap percentages.
    const float lbl_y = y0 + 58.0f;
    const float fy = y0 + 72.0f;
    const float count_w = 172.0f;
    const float gap = 10.0f;
    const float xy_w = (iw - count_w - gap * 2.0f) * 0.5f;
    Rect count_rc{ix, fy, ix + count_w, fy + 32.0f};
    Rect x_rc{count_rc.r + gap, fy, count_rc.r + gap + xy_w, fy + 32.0f};
    Rect y_rc{x_rc.r + gap, fy, ir, fy + 32.0f};
    text_v(canvas_, "Guest IDs to create", ix + 1.0f, lbl_y + 7.0f, count_w, 10.4f, 600, "Segoe UI",
           rgba(col::kTextSoft));
    text_v(canvas_, "Tap X (% width)", x_rc.l + 1.0f, lbl_y + 7.0f, x_rc.w(), 10.4f, 600, "Segoe UI",
           rgba(col::kTextSoft));
    text_v(canvas_, "Tap Y (% height)", y_rc.l + 1.0f, lbl_y + 7.0f, y_rc.w(), 10.4f, 600, "Segoe UI",
           rgba(col::kTextSoft));
    draw_input_field(ID_FARM_COUNT, count_rc, farm_count_str_, "0 = until stopped", 4, 12.0f, "Consolas");
    draw_input_field(ID_FARM_TAP_X, x_rc, farm_tap_x_str_, "43", 5, 12.0f, "Consolas");
    draw_input_field(ID_FARM_TAP_Y, y_rc, farm_tap_y_str_, "89", 6, 12.0f, "Consolas");

    // ---- Auto-tap toggle.
    const float ay = y0 + 112.0f;
    Rect ar{ix - 4.0f, ay, ir + 4.0f, ay + 32.0f};
    const float ahv = hover_val(ID_FARM_AUTOTAP);
    canvas_.fill_rrect(ar, 7.0f, rgba(0xFFFFFF, 0.04f * ahv));
    const float acy = ar.cy();
    text_v(canvas_, "Auto-tap the Guest login button", ix + 4.0f, acy - 7.5f, ar.w() - 82.0f, 11.4f, 600, "Segoe UI",
           rgba(col::kTextSoft));
    text_v(canvas_, "Taps your marked spot on the login screen until the new guest ID appears", ix + 4.0f, acy + 8.0f,
           ar.w() - 82.0f, 9.5f, 400, "Segoe UI", rgba(col::kMuted));
    draw_toggle(ID_FARM_AUTOTAP, ir - 8.0f - 38.0f, acy, farm_auto_tap_, col::kGold);
    regions_.push_back({ID_FARM_AUTOTAP, ar});

    // ---- Name series: every new guest is typed in-game with the next number.
    const float nly = y0 + 152.0f;
    const float ny = y0 + 166.0f;
    const float pre_w = 300.0f;
    Rect pre_rc{ix, ny, ix + pre_w, ny + 32.0f};
    Rect num_rc{pre_rc.r + gap, ny, ir, ny + 32.0f};
    text_v(canvas_, "Name series (empty = no naming)", ix + 1.0f, nly + 7.0f, pre_w, 10.4f, 600, "Segoe UI",
           rgba(col::kTextSoft));
    text_v(canvas_, "First number", num_rc.l + 1.0f, nly + 7.0f, num_rc.w(), 10.4f, 600, "Segoe UI",
           rgba(col::kTextSoft));
    draw_input_field(ID_FARM_NICK_PREFIX, pre_rc, farm_nick_prefix_str_, "Rajshahi-", 7, 12.0f, "Consolas");
    draw_input_field(ID_FARM_NICK_START, num_rc, farm_nick_start_str_, "0", 8, 12.0f, "Consolas");

    // ---- Status panel.
    const float sy = y0 + 208.0f;
    const float by = p.b - 16.0f - 34.0f;
    Rect st_rc{ix, sy, ir, by - 18.0f};
    TextStyle path_st = mk(9.4f, 400, "Consolas");
    TextStyle note_st = mk(9.9f, 400, "Segoe UI");
    note_st.line_height = 14.5f;
    TextStyle err_st = mk(10.6f, 400, "Segoe UI");
    err_st.line_height = 15.4f;

    const std::string run_hint =
        "Each cycle: verified backup → reset guest → open the game → wait for the new guest ID → type the "
        "next name of the series → tap through the intro screens → save the ID, configuration and proof shot.";
    const std::string idle_hint =
        "Every cycle takes a verified backup, resets the guest, opens the game and waits for the new guest ID. With a "
        "name series set, each ID is typed in-game (Rajshahi-041, 042, …), the intro screens are tapped through, and a "
        "\"<name> Configuration\" file plus a proof screenshot are saved. The Android ID is never changed.";

    // Measure first, then centre the block inside the panel: a short message must
    // not leave a dead band between the text and the folder line.
    float head_h = 0.0f;  // height of the text block above the folder line
    if (running) {
        head_h = 42.0f + canvas_.measure_wrapped(run_hint, st_rc.w() - 48.0f, note_st);
    } else if (!farm_error_.empty()) {
        head_h = canvas_.measure_wrapped(farm_error_, st_rc.w() - 48.0f, err_st);
    } else {
        head_h = 24.0f + canvas_.measure_wrapped(idle_hint, st_rc.w() - 24.0f, note_st);
    }
    const float top = st_rc.t + clampf((st_rc.h() - (head_h + 34.0f)) * 0.5f, 12.0f, st_rc.h());

    auto draw_folder_line = [&]() {
        const float fcy = std::min(st_rc.b - 16.0f, top + head_h + 18.0f);
        canvas_.draw_glyph(L"\uE8B7", Rect{st_rc.l + 12.0f, fcy - 8.0f, st_rc.l + 28.0f, fcy + 8.0f}, rgba(col::kDim),
                           9.0f);
        std::string fp = fit_middle(canvas_, path_utf8(effective_guest_ids_dir(cfg_)), st_rc.w() - 52.0f, path_st);
        text_v(canvas_, fp, st_rc.l + 36.0f, fcy, st_rc.w() - 48.0f, 9.4f, 400, "Consolas", rgba(col::kDim));
    };
    if (running) {
        canvas_.fill_rrect(st_rc, 8.0f, rgba(col::kGold, 0.08f));
        canvas_.stroke_rrect(st_rc, 8.0f, rgba(col::kGold, 0.26f), 1.0f);
        float ang = static_cast<float>(std::fmod(now_ * 300.0, 360.0));
        canvas_.draw_spinner(st_rc.l + 20.0f, top + 8.0f, 7.5f, ang, rgba(0x303845), rgba(col::kGold), 2.0f);
        std::string head = farm_stage_.empty() ? std::string("Working…") : farm_stage_;
        text_v(canvas_, trunc(head, st_rc.w() - 48.0f, 11.4f, 600), st_rc.l + 36.0f, top + 8.0f, st_rc.w() - 48.0f,
               11.4f, 600, "Segoe UI", rgba(col::kText));
        std::string l2 = "Cycle " + std::to_string(farm_cycle_) + "  ·  " + std::to_string(farm_created_) +
                         " new ID(s) saved this run";
        l2 += farm_target_ > 0 ? "  ·  target " + std::to_string(farm_target_) : std::string("  ·  until stopped");
        text_v(canvas_, l2, st_rc.l + 36.0f, top + 28.0f, st_rc.w() - 48.0f, 9.8f, 400, "Segoe UI",
               rgba(col::kMuted));
        canvas_.draw_wrapped(run_hint, st_rc.l + 36.0f, top + 42.0f, st_rc.w() - 48.0f, head_h, note_st,
                             rgba(col::kMuted), true);
        draw_folder_line();
    } else if (!farm_error_.empty()) {
        canvas_.fill_rrect(st_rc, 8.0f, rgba(col::kError, 0.09f));
        canvas_.stroke_rrect(st_rc, 8.0f, rgba(col::kError, 0.32f), 1.0f);
        canvas_.draw_glyph(L"\uE783", Rect{st_rc.l + 12.0f, top, st_rc.l + 28.0f, top + 16.0f}, rgba(0xE57A7E), 9.5f);
        canvas_.draw_wrapped(farm_error_, st_rc.l + 36.0f, top, st_rc.w() - 48.0f, head_h + 20.0f, err_st,
                             rgba(0xF0A9A5), true);
        draw_folder_line();
    } else {
        canvas_.fill_rrect(st_rc, 8.0f, rgba(0x12161B));
        canvas_.stroke_rrect(st_rc, 8.0f, rgba(col::kBorderSoft), 1.0f);
        std::string head = "Saved guest IDs: " + std::to_string(farm_total_saved_);
        if (!farm_last_uid_.empty())
            head += "  ·  last created " + (farm_last_name_.empty() ? farm_last_uid_ : farm_last_name_);
        text_v(canvas_, trunc(head, st_rc.w() - 24.0f, 11.4f, 600), st_rc.l + 12.0f, top + 8.0f, st_rc.w() - 24.0f,
               11.4f, 600, "Segoe UI", rgba(col::kText));
        canvas_.draw_wrapped(idle_hint, st_rc.l + 12.0f, top + 24.0f, st_rc.w() - 24.0f, head_h, note_st,
                             rgba(col::kMuted), true);
        draw_folder_line();
    }

    // ---- Footer.
    canvas_.draw_line(ix, by - 9.0f, ir, by - 9.0f, rgba(col::kBorderSoft), 1.0f);
    {
        const float fs = 10.8f;
        const float wbtn = 8.0f + 14.0f + 6.0f + tw(canvas_, "Open folder", fs, 600, "Segoe UI") + 8.0f;
        Rect orc{ix, by, ix + wbtn, by + 34.0f};
        draw_button(ID_FARM_OPEN_FOLDER, orc, "Open folder", BtnKind::Ghost, L"\uE8B7", true, 7.0f, fs);
    }
    auto btn_w = [&](const std::string& label, float fnt, bool has_icon) {
        float icon_w = has_icon ? 15.0f : 0.0f;
        return 14.0f + icon_w + (has_icon ? 7.0f : 0.0f) + tw(canvas_, label, fnt, 600, "Segoe UI") + 14.0f;
    };
    if (running) {
        std::string sl = "Stop farm";
        float sw_ = btn_w(sl, 11.8f, true);
        Rect stop_rc{ir - sw_, by, ir, by + 34.0f};
        draw_button(ID_FARM_STOP, stop_rc, sl, BtnKind::PrimaryRed, L"\uE71A", true, 8.0f, 11.8f);
        float cw_ = btn_w("Close", 11.5f, false);
        Rect close_rc{stop_rc.l - 8.0f - cw_, by, stop_rc.l - 8.0f, by + 34.0f};
        draw_button(ID_FARM_CLOSE, close_rc, "Close", BtnKind::Secondary, nullptr, true, 8.0f, 11.5f);
    } else {
        std::string stl = "Start farm";
        float sw_ = btn_w(stl, 12.0f, true);
        Rect start_rc{ir - sw_, by, ir, by + 34.0f};
        draw_button(ID_FARM_START, start_rc, stl, BtnKind::PrimaryGold, L"\uE768", true, 8.0f, 12.0f);
        float cw_ = btn_w("Close", 11.5f, false);
        Rect close_rc{start_rc.l - 8.0f - cw_, by, start_rc.l - 8.0f, by + 34.0f};
        draw_button(ID_FARM_CLOSE, close_rc, "Close", BtnKind::Secondary, nullptr, true, 8.0f, 11.5f);
    }
}

}  // namespace ui
