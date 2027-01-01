// Compact game cards, options strip and animated activity log.
#include "ui/app_impl.h"

#include <cstdio>

namespace ui {

namespace {

// Rough progress (0..1) for the thin bar under a busy card button.
float stage_progress(ResetStage st) {
    switch (st) {
        case ResetStage::Backup: return 0.08f;
        case ResetStage::Stopping: return 0.22f;
        case ResetStage::ClearingPrefs: return 0.40f;
        case ResetStage::RemovingAccount: return 0.56f;
        case ResetStage::RestartingFramework: return 0.68f;
        case ResetStage::RotatingGaid: return 0.86f;
        case ResetStage::OpeningGame: return 0.94f;
        case ResetStage::Done: return 1.0f;
    }
    return 0.1f;
}

}  // namespace

// ============================================================================
// Game cards
// ============================================================================
float AppUi::Impl::draw_cards(float x, float y, float w, float h) {
    const float gap = 10.0f;
    const float cw = (w - gap) * 0.5f;
    draw_card(0, Rect{x, y, x + cw, y + h});
    draw_card(1, Rect{x + cw + gap, y, x + w, y + h});
    return h;
}

void AppUi::Impl::draw_card(int idx, const Rect& rc) {
    const bool is_max = idx == 0;
    const uint32_t accent = is_max ? col::kGold : col::kRed;
    const int btn_id = is_max ? ID_INJECT_FFMAX : ID_INJECT_FF;
    const int hover_id = btn_id + 200;
    const AppDef& app = installed_apps()[idx];
    const CardUi& card = cards_[idx];
    const bool busy = busy_idx_ == idx;
    const bool other_busy = busy_idx_ >= 0 && busy_idx_ != idx;
    const bool connecting = dev_.connecting;

    // The whole card highlights on hover; the button is registered later and wins hit-testing.
    regions_.push_back({hover_id, rc});
    const float hv = (modal_ == Modal::None) ? hover_val(hover_id) : 0.0f;
    Rect body = rc.offset(0.0f, -hv * 1.5f);  // lifts slightly on hover

    // Success flash shortly after a completed reset on this card.
    const float ok_age = reset_ok_at_[idx] > 0.0 ? static_cast<float>(now_ - reset_ok_at_[idx]) : 99.0f;
    const float ok_flash = ok_age < 1.25f ? clampf(1.0f - ok_age / 1.25f, 0.0f, 1.0f) : 0.0f;
    const float busy_pulse = busy ? (0.5f + 0.5f * std::sin(static_cast<float>(now_) * 5.0f)) : 0.0f;

    // Soft drop shadow that deepens on hover, plus an accent halo when active.
    canvas_.fill_rrect(body.offset(0.0f, 3.0f + hv * 2.0f), 10.0f, rgba(0x000000, 0.22f + 0.12f * hv));
    if (hv > 0.01f || busy) {
        canvas_.fill_glow(body.cx(), body.cy(), body.w() * 0.62f, body.h() * 0.68f,
                          rgba(accent, 0.07f * hv + 0.06f * busy_pulse), rgba(accent, 0.0f));
    }

    // Flat panel with a 1px border that brightens on hover and pulses while busy.
    canvas_.fill_rrect(body, 10.0f, mix(rgba(col::kCardTop), rgba(0x1C2129), hv));
    if (ok_flash > 0.001f) canvas_.fill_rrect(body, 10.0f, rgba(col::kGreen, 0.10f * ok_flash));
    D2D1_COLOR_F border = mix(mix(rgba(col::kBorder), rgba(col::kBorderHi), hv), rgba(accent, 0.50f + 0.40f * busy_pulse),
                              busy ? 1.0f : 0.0f);
    if (ok_flash > 0.001f) border = mix(border, rgba(col::kGreenHi, 0.90f), ok_flash * 0.85f);
    canvas_.stroke_rrect(body, 10.0f, border, 1.0f);
    if (busy) canvas_.stroke_rrect(body.inset(-2.0f), 12.0f, rgba(accent, 0.18f + 0.22f * busy_pulse), 2.0f);

    const float left = body.l + 14.0f;
    const float right = body.r - 14.0f;
    const float top = body.t + 12.0f;

    // ---- Header: game tile, name, package and status.
    Rect tile{left, top, left + 32.0f, top + 32.0f};
    const float ts = 1.0f + hv * 0.10f + busy_pulse * 0.04f;
    Rect tile_draw{tile.cx() - 16.0f * ts, tile.cy() - 16.0f * ts, tile.cx() + 16.0f * ts, tile.cy() + 16.0f * ts};
    if (hv > 0.01f || busy) {
        canvas_.fill_glow(tile.cx(), tile.cy(), 24.0f, 22.0f, rgba(accent, 0.10f * hv + 0.10f * busy_pulse),
                          rgba(accent, 0.0f));
    }
    if (!canvas_.draw_png_resource(is_max ? kResLogoFFMax : kResLogoFF, tile_draw, 8.0f)) {
        if (is_max) {
            canvas_.fill_rrect(tile_draw, 8.0f, rgba(col::kGold));
            canvas_.stroke_rrect(tile_draw, 8.0f, rgba(0xFFFFFF, 0.16f), 1.0f);
            text_c(canvas_, "MAX", tile_draw.cx(), tile_draw.cy(), 10.0f, 800, "Segoe UI", rgba(0x1B1303));
        } else {
            canvas_.fill_rrect(tile_draw, 8.0f, rgba(col::kRed));
            canvas_.stroke_rrect(tile_draw, 8.0f, rgba(0xFFFFFF, 0.16f), 1.0f);
            text_c(canvas_, "FF", tile_draw.cx(), tile_draw.cy(), 13.0f, 800, "Segoe UI", rgba(0xFFFFFF));
        }
    }

    std::string stat_txt;
    uint32_t stat_col = col::kMuted;
    uint32_t stat_dot = col::kDim;
    if (connecting) {
        stat_txt = "Checking…";
        stat_col = col::kMuted;
        stat_dot = col::kMuted;
    } else if (!dev_.connected) {
        stat_txt = "Offline";
        stat_col = col::kMuted;
        stat_dot = col::kDim;
    } else if (!card.installed) {
        stat_txt = "Not installed";
        stat_col = 0xE57A70;
        stat_dot = col::kRed;
    } else {
        stat_txt = "Installed";
        if (!card.version.empty()) stat_txt += " · v" + card.version;
        stat_col = col::kTextSoft;
        stat_dot = col::kGreen;
    }
    const float stat_font = 10.2f;
    const float stat_w = tw(canvas_, stat_txt, stat_font, 600, "Segoe UI");
    Rect stat_rc{right - stat_w, top + 1.0f, right, top + 18.0f};
    canvas_.fill_circle(stat_rc.l - 8.0f, stat_rc.cy(), 2.6f, rgba(stat_dot, 0.95f));
    text_v(canvas_, stat_txt, stat_rc.l, stat_rc.cy(), stat_w + 4.0f, stat_font, 600, "Segoe UI", rgba(stat_col));

    const float nx = tile.r + 10.0f;
    const float nw = std::max(40.0f, right - nx);
    text_v(canvas_, app.name, nx, top + 9.0f, nw, 14.0f, 700, "Segoe UI", rgba(col::kText));
    text_v(canvas_, app.package, nx, top + 25.0f, nw, 9.6f, 400, "Consolas", rgba(col::kMuted));

    // ---- Guest ID field + button + progress bar.
    const float btn_h = 34.0f;
    Rect btn{left, body.b - 12.0f - btn_h, right, body.b - 12.0f};
    Rect gp{left, top + 40.0f, right, btn.t - 8.0f};
    canvas_.fill_rrect(gp, 8.0f, rgba(0x0F1216, 0.9f));
    canvas_.stroke_rrect(gp, 8.0f, rgba(col::kBorderSoft), 1.0f);
    if (ok_flash > 0.001f) {
        canvas_.fill_rrect(gp, 8.0f, rgba(col::kGreen, 0.10f * ok_flash));
        canvas_.stroke_rrect(gp, 8.0f, rgba(col::kGreenHi, 0.70f * ok_flash), 1.2f);
    }

    const float gcy = gp.cy();
    const float gx = gp.l + 11.0f;
    const bool found = card.installed && card.guest.found();
    Rect icon_rc{gp.r - 11.0f - 15.0f, gcy - 7.5f, gp.r - 11.0f, gcy + 7.5f};
    canvas_.draw_glyph(L"\uE72E", icon_rc, found ? rgba(accent, 0.90f) : rgba(0x47505E), 10.0f);

    const float tw_max = std::max(60.0f, icon_rc.l - 8.0f - gx);
    text_v(canvas_, busy ? "GUEST ID · RESETTING" : "GUEST ID", gx, gcy - 9.0f, tw_max, 8.6f, 700, "Segoe UI",
           rgba(col::kMuted));

    // Value. When a new ID arrives it flashes from the game accent to normal.
    float flash = 1.0f;
    if (guest_changed_[idx] > 0.0) {
        float age = static_cast<float>(now_ - guest_changed_[idx]);
        if (age < 0.7f) flash = ease_out_cubic(clampf(age / 0.7f, 0.0f, 1.0f));
    }
    std::string val;
    D2D1_COLOR_F vcol = mix(rgba(accent), rgba(col::kText), flash);
    float vsize = 18.0f;
    int vweight = 700;
    const char* vfam = "Consolas";
    if (!dev_.connected && !dev_.connecting) {
        val = "—";
        vcol = rgba(col::kDim);
        vsize = 12.5f;
        vweight = 600;
        vfam = "Segoe UI";
    } else if (!card.installed) {
        val = "Not installed";
        vcol = rgba(col::kDim);
        vsize = 12.5f;
        vweight = 600;
        vfam = "Segoe UI";
    } else if (!found) {
        val = "No guest ID yet";
        vcol = rgba(col::kMuted);
        vsize = 12.5f;
        vweight = 600;
        vfam = "Segoe UI";
    } else {
        val = card.guest.uid;
    }
    text_v(canvas_, val, gx, gcy + 8.0f, tw_max, vsize, vweight, vfam, vcol);
    if (found) {
        float uw = std::min(tw_max, tw(canvas_, val, vsize, vweight, "Consolas"));
        uw *= (0.35f + 0.65f * flash);
        if (uw > 4.0f) {
            float uy = std::min(gp.b - 4.0f, gcy + 19.0f);
            canvas_.fill_rrect(Rect{gx, uy, gx + uw, uy + 2.0f}, 1.0f, rgba(accent, 0.80f * flash));
        }
    }

    const bool disabled = !card.installed || connecting || other_busy;
    const BtnKind kind = is_max ? BtnKind::PrimaryGold : BtnKind::PrimaryRed;
    std::string label;
    if (busy) {
        label = busy_label_.empty() ? "Working…" : ellipsize_middle(busy_label_, 34);
    } else {
        label = "Reset Guest ID";
    }
    draw_button(btn_id, btn, label, kind, nullptr, !disabled && !busy, 8.0f, 12.5f, !busy, busy);

    if (busy) {
        Rect bar{left, body.b - 7.0f, right, body.b - 4.0f};
        canvas_.fill_rrect(bar, 1.5f, rgba(0xFFFFFF, 0.06f));
        float prog = stage_progress(busy_stage_);
        prog += clampf(static_cast<float>((now_ - busy_since_) / 90.0), 0.0f, 0.04f);
        prog = clampf(prog, 0.02f, 1.0f);
        float fx = bar.l + bar.w() * prog;
        if (fx - bar.l > 3.0f) {
            canvas_.fill_rrect(Rect{bar.l, bar.t, fx, bar.b}, 1.5f, rgba(accent, 0.92f));
            float sh = static_cast<float>(std::fmod(now_ * 0.9, 1.0));
            float sx = bar.l + (fx - bar.l) * sh;
            canvas_.fill_glow(sx, bar.cy(), 16.0f, 3.5f, rgba(0xFFFFFF, 0.34f), rgba(0xFFFFFF, 0.0f));
        }
    }

    // Green ring expanding away from the card when the reset succeeds.
    if (ok_flash > 0.001f) {
        const float p = clampf(ok_age / 1.25f, 0.0f, 1.0f);
        const float ep = ease_out_cubic(p);
        Rect ring = body.inset(-1.0f - ep * 5.0f);
        canvas_.stroke_rrect(ring, 11.0f + ep * 4.0f, rgba(col::kGreenHi, 0.80f * (1.0f - ep)), 2.0f);
    }
}

// ============================================================================
// Options strip
// ============================================================================
void AppUi::Impl::draw_options(float x, float y, float w, float h) {
    Rect rc{x, y, x + w, y + h};
    canvas_.fill_rrect(rc, 10.0f, rgba(0x161A20));
    canvas_.stroke_rrect(rc, 10.0f, rgba(col::kBorder), 1.0f);

    const float row1_h = 44.0f;
    float mid = x + w * 0.5f;
    canvas_.draw_line(mid, y + 11.0f, mid, y + row1_h - 11.0f, rgba(col::kBorderSoft), 1.0f);

    struct Opt {
        int id;
        float l, r;
        const char* title;
        const char* sub;
        bool on;
    };
    Opt opts[2] = {
        {ID_TOGGLE_AUTOOPEN, x, mid, "Auto-open game after reset", "Launch the game and wait for the new guest ID",
         cfg_.auto_open_game},
        {ID_TOGGLE_ROTATE, mid, x + w, "Rotate advertising ID (GAID)", "Android ID is never changed by a reset",
         cfg_.rotate_gaid},
    };
    const float cy = y + row1_h * 0.5f;
    for (const auto& o : opts) {
        Rect hov{o.l + 4.0f, y + 4.0f, o.r - 4.0f, y + row1_h - 4.0f};
        float hv = hover_val(o.id);
        canvas_.fill_rrect(hov, 8.0f, rgba(0xFFFFFF, 0.04f * hv));
        float pad = 14.0f;
        float sw_x = o.r - pad - 38.0f;
        float tx = o.l + pad;
        float text_w = std::max(60.0f, sw_x - 10.0f - tx);
        text_v(canvas_, o.title, tx, cy - 7.5f, text_w, 11.6f, 600, "Segoe UI", rgba(col::kText));
        text_v(canvas_, o.sub, tx, cy + 8.5f, text_w, 10.0f, 400, "Segoe UI", rgba(col::kMuted));
        draw_toggle(o.id, sw_x, cy, o.on, col::kGold);
        regions_.push_back({o.id, hov});
    }

    // ---- Row 2: Guest Farm bar.
    canvas_.draw_line(x + 1.0f, y + row1_h + 0.5f, x + w - 1.0f, y + row1_h + 0.5f, rgba(col::kBorderSoft), 1.0f);
    Rect fr{x + 4.0f, y + row1_h + 3.0f, x + w - 4.0f, y + h - 3.0f};
    const float fhv = hover_val(ID_OPEN_FARM);
    canvas_.fill_rrect(fr, 8.0f, rgba(0xFFFFFF, 0.04f * fhv));
    canvas_.stroke_rrect(fr, 8.0f, rgba(col::kGold, 0.34f * fhv), 1.0f);
    draw_hover_fx(ID_OPEN_FARM, fr, 8.0f);

    const bool running = farm_running_;
    Rect tile{fr.l + 11.0f, fr.cy() - 12.0f, fr.l + 35.0f, fr.cy() + 12.0f};
    canvas_.fill_rrect(tile, 7.0f, rgba(running ? col::kGreen : col::kGold, 0.15f));
    canvas_.stroke_rrect(tile, 7.0f, rgba(running ? col::kGreen : col::kGold, 0.36f), 1.0f);
    if (running) {
        float ang = static_cast<float>(std::fmod(now_ * 300.0, 360.0));
        canvas_.draw_spinner(tile.cx(), tile.cy(), 7.0f, ang, rgba(0x2A3039), rgba(col::kGreenHi), 2.0f);
    } else {
        canvas_.draw_glyph(L"\uE77B", tile, rgba(col::kGold), 11.5f);
    }

    auto fit_end = [&](const std::string& s, float maxw, float size, int weight) -> std::string {
        TextStyle st = mk(size, weight, "Segoe UI");
        if (canvas_.measure_text_width(s, st) <= maxw) return s;
        size_t keep = s.size();
        while (keep > 12 && canvas_.measure_text_width(ellipsize_end(s, keep), st) > maxw) keep -= 3;
        return ellipsize_end(s, keep);
    };

    const std::string chip = running ? "View" : "Open";
    const float chip_font = 10.2f;
    const float chip_w = 11.0f + tw(canvas_, chip, chip_font, 600, "Segoe UI") + 11.0f;
    Rect chip_rc{fr.r - 10.0f - chip_w, fr.cy() - 11.0f, fr.r - 10.0f, fr.cy() + 11.0f};
    canvas_.fill_rrect(chip_rc, 6.0f, rgba(col::kGold, 0.10f + 0.08f * fhv));
    canvas_.stroke_rrect(chip_rc, 6.0f, rgba(col::kGold, 0.30f + 0.25f * fhv), 1.0f);
    text_v(canvas_, chip, chip_rc.l, chip_rc.cy(), chip_rc.w(), chip_font, 600, "Segoe UI",
           mix(rgba(col::kGoldHi), rgba(0xFFFFFF), 0.35f * fhv), Align::Center);

    const float tx = tile.r + 10.0f;
    const float text_w = std::max(60.0f, chip_rc.l - 10.0f - tx);
    std::string title = running ? "Guest Farm \xE2\x80\x94 running" : "Guest Farm";
    std::string sub;
    if (running) {
        sub = farm_stage_.empty() ? std::string("Working\xE2\x80\xA6") : farm_stage_;
    } else if (farm_total_saved_ > 0) {
        sub = "Create guest IDs automatically \xC2\xB7 " + std::to_string(farm_total_saved_) + " saved";
        if (!farm_last_uid_.empty()) sub += " \xC2\xB7 last " + farm_last_uid_;
    } else {
        sub = "Create Free Fire guest IDs automatically and save them to a folder";
    }
    text_v(canvas_, title, tx, fr.cy() - 7.0f, text_w, 11.4f, 600, "Segoe UI", rgba(col::kText));
    text_v(canvas_, fit_end(sub, text_w, 9.8f, 400), tx, fr.cy() + 8.0f, text_w, 9.8f, 400, "Segoe UI",
           rgba(col::kMuted));

    regions_.push_back({ID_OPEN_FARM, fr});
}

// ============================================================================
// Activity log
// ============================================================================
void AppUi::Impl::rebuild_log_lines(float msg_w) {
    if (log_cache_ver_ == log_version_ && std::fabs(log_cache_w_ - msg_w) < 0.5f) return;
    log_lines_.clear();
    TextStyle st = mk(11.2f, 400, "Segoe UI");
    log_lines_.reserve(log_.size());
    for (size_t i = 0; i < log_.size(); ++i) {
        auto parts = wrap_paragraphs(canvas_, log_[i].msg, msg_w, st);
        for (size_t k = 0; k < parts.size(); ++k) {
            VisLine vl;
            vl.entry = static_cast<int>(i);
            vl.text = std::move(parts[k]);
            vl.first = k == 0;
            log_lines_.push_back(std::move(vl));
        }
    }
    log_cache_ver_ = log_version_;
    log_cache_w_ = msg_w;
}

void AppUi::Impl::draw_log(float x, float y, float w, float h) {
    Rect rc{x, y, x + w, y + h};
    log_panel_rc_ = rc;
    canvas_.fill_rrect(rc, 10.0f, rgba(0x121519));
    canvas_.stroke_rrect(rc, 10.0f, rgba(col::kBorder), 1.0f);

    const float head_h = 30.0f;
    const float hcy = rc.t + head_h * 0.5f;

    // ---- Header.
    const char* title = "Activity";
    float tw_title = tw(canvas_, title, 11.5f, 600, "Segoe UI");
    text_v(canvas_, title, rc.l + 12.0f, hcy, tw_title + 8.0f, 11.5f, 600, "Segoe UI", rgba(col::kText));

    std::string cnt = std::to_string(log_.size());
    float cw = tw(canvas_, cnt, 9.5f, 600, "Segoe UI") + 12.0f;
    Rect cnt_rc{rc.l + 12.0f + tw_title + 7.0f, hcy - 8.0f, rc.l + 12.0f + tw_title + 7.0f + cw, hcy + 8.0f};
    canvas_.fill_rrect(cnt_rc, 4.0f, rgba(col::kSurfaceHi));
    text_v(canvas_, cnt, cnt_rc.l, hcy, cw, 9.5f, 600, "Segoe UI", rgba(col::kMuted), Align::Center);

    const bool has_log = !log_.empty();
    const float bfont = 10.2f;
    float clear_w = 8.0f + 14.0f + 6.0f + tw(canvas_, "Clear", bfont, 600, "Segoe UI") + 8.0f;
    float copy_w = 8.0f + 14.0f + 6.0f + tw(canvas_, "Copy", bfont, 600, "Segoe UI") + 8.0f;
    Rect clear_rc{rc.r - 8.0f - clear_w, hcy - 11.0f, rc.r - 8.0f, hcy + 11.0f};
    Rect copy_rc{clear_rc.l - 2.0f - copy_w, hcy - 11.0f, clear_rc.l - 2.0f, hcy + 11.0f};
    draw_button(ID_COPY_LOG, copy_rc, "Copy", BtnKind::Ghost, L"\uE8C8", has_log, 6.0f, bfont);
    draw_button(ID_CLEAR_LOG, clear_rc, "Clear", BtnKind::Ghost, L"\uE74D", has_log, 6.0f, bfont);

    canvas_.draw_line(rc.l + 1.0f, rc.t + head_h + 0.5f, rc.r - 1.0f, rc.t + head_h + 0.5f, rgba(col::kBorderSoft), 1.0f);

    // ---- Body geometry.
    Rect body{rc.l, rc.t + head_h + 1.0f, rc.r, rc.b};
    const float pad_x = 12.0f, pad_y = 7.0f, line_h = 18.5f;
    const float msg_x = rc.l + pad_x + 52.0f + 42.0f;
    float msg_w = (rc.r - 22.0f) - msg_x;
    if (msg_w < 80.0f) msg_w = std::max(40.0f, rc.r - 8.0f - msg_x);

    float prev_content_h = log_content_h_;
    int prev_ver = log_cache_ver_;
    rebuild_log_lines(msg_w);
    float content_h = pad_y * 2.0f + static_cast<float>(log_lines_.size()) * line_h;
    log_content_h_ = content_h;

    float vis = body.h();
    float max_scroll = std::max(0.0f, content_h - vis);
    // Keep the reading position stable when new entries arrive while scrolled up.
    if (prev_ver >= 0 && prev_ver != log_cache_ver_ && log_scroll_from_bottom_ > 1.0f && content_h > prev_content_h) {
        log_scroll_from_bottom_ += content_h - prev_content_h;
    }
    log_max_scroll_ = max_scroll;
    log_has_scroll_ = max_scroll > 0.5f;
    log_scroll_from_bottom_ = clampf(log_scroll_from_bottom_, 0.0f, max_scroll);
    if (!log_has_scroll_) log_scroll_from_bottom_ = 0.0f;
    log_scroll_view_ = clampf(log_scroll_view_, 0.0f, max_scroll);

    const float scroll_top = max_scroll - log_scroll_view_;

    if (log_.empty()) {
        text_c(canvas_, "No activity yet — logs will appear here.", rc.cx(), body.cy(), 11.0f, 400, "Segoe UI",
               rgba(col::kDim));
    } else {
        canvas_.push_axis_clip(Rect{body.l + 1.0f, body.t + 1.0f, body.r - (log_has_scroll_ ? 12.0f : 2.0f), body.b - 2.0f});
        size_t n = log_lines_.size();
        size_t start = 0;
        if (scroll_top > pad_y + line_h) start = static_cast<size_t>((scroll_top - pad_y) / line_h);
        if (start >= n) start = n ? n - 1 : 0;
        while (start > 0 && !log_lines_[start].first) --start;

        for (size_t i = start; i < n; ++i) {
            float yc = body.t + pad_y + static_cast<float>(i) * line_h + line_h * 0.5f - scroll_top;
            if (yc - line_h * 0.5f > body.b) break;
            if (yc + line_h * 0.5f < body.t) continue;
            const VisLine& vl = log_lines_[i];
            const LogEntry& en = log_[vl.entry];
            // Fresh entries fade and slide in from the left.
            float age = static_cast<float>(now_ - en.t_added);
            float le = age < 0.28f ? ease_out_cubic(clampf(age / 0.28f, 0.0f, 1.0f)) : 1.0f;
            float dx = (1.0f - le) * 8.0f;
            float ra = 0.2f + 0.8f * le;
            if (vl.first) {
                text_v(canvas_, en.time, rc.l + pad_x + dx, yc, 54.0f, 9.6f, 400, "Consolas",
                       rgba(0x596274, 0.95f * ra));
                uint32_t lc = level_color(en.level);
                canvas_.fill_circle(rc.l + pad_x + 56.0f + dx, yc + 0.5f, 2.2f, rgba(lc, 0.95f * ra));
                text_v(canvas_, level_name(en.level), rc.l + pad_x + 62.0f + dx, yc, 38.0f, 9.0f, 700, "Consolas",
                       rgba(lc, 0.95f * ra));
            }
            uint32_t mhex = col::kTextSoft;
            if (en.level == "ok") mhex = 0xCBEEDD;
            else if (en.level == "warn") mhex = 0xF2D9AE;
            else if (en.level == "error") mhex = 0xF5B4B6;
            else if (en.level == "step") mhex = 0xEADFC6;
            else mhex = 0xB9C1CD;
            text_v(canvas_, vl.text, msg_x + dx, yc, msg_w + 8.0f, 11.2f, 400, "Segoe UI", rgba(mhex, ra));
        }
        canvas_.pop_axis_clip();
    }

    // ---- Scrollbar (thin overlaid indicator).
    log_sb_hit_ = Rect{};
    if (log_has_scroll_) {
        float track_top = body.t + 6.0f;
        float track_bot = body.b - 6.0f;
        float track_h = std::max(10.0f, track_bot - track_top);
        float thumb_h = clampf(vis * (vis / std::max(content_h, 1.0f)), 22.0f, track_h);
        float ratio = max_scroll > 0.01f ? scroll_top / max_scroll : 0.0f;
        float ty = track_top + (track_h - thumb_h) * ratio;
        log_sb_thumb_h_ = thumb_h;
        log_sb_track_ = Rect{rc.r - 12.0f, track_top, rc.r - 4.0f, track_bot};
        log_sb_hit_ = Rect{rc.r - 16.0f, body.t, rc.r, body.b};
        bool hot_sb = modal_ == Modal::None && log_sb_hit_.contains(mouse_x_, mouse_y_);
        float sba = (log_dragging_ || hot_sb) ? 0.55f : 0.30f;
        float sx = rc.r - 8.0f;
        float sw = log_dragging_ ? 5.0f : 3.0f;
        canvas_.fill_rrect(Rect{sx - sw * 0.5f, ty, sx + sw * 0.5f, ty + thumb_h}, sw * 0.5f, rgba(0xD5DBE4, sba));
    } else {
        log_sb_track_ = Rect{};
        log_sb_thumb_h_ = 0.0f;
    }
}

}  // namespace ui
