// Main interface drawing: background, title bar, update banner, status row,
// footer, and the shared button / toggle / toast widgets.
//
// Visual language: neutral graphite surfaces, 1px borders, flat fills, a single
// amber accent used sparingly, and short purposeful transitions on interaction.
#include "ui/app_impl.h"

#include <cstdio>

#include "core/version.h"

namespace ui {

namespace {

constexpr float kBannerH = kUpdatePopupH + 8.0f;
constexpr float kPadX = 14.0f;

// Deterministic hash -> [0,1). Used to give each button/particle a stable but
// varied seed so the hover FX look random without any per-frame allocation.
inline float fx_rand(uint32_t s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return static_cast<float>(s % 100000u) * 0.00001f;
}

}  // namespace

// ============================================================================
// Premium hover FX: Magic Stardust + Electric Lightning + Crystal Shimmer.
// Drawn inside a rounded, clipped layer so every spark stays within the button
// bounds. Fully stateless — driven by hover_val(id) so it eases in on enter and
// fades out smoothly on leave. Skipped entirely when the button is not hovered.
// ============================================================================
void AppUi::Impl::draw_hover_fx(int id, const Rect& rc, float radius, float alpha) {
    const float hv = hover_val(id) * alpha;
    if (hv <= 0.01f || rc.w() < 10.0f || rc.h() < 8.0f) return;
    const float t = static_cast<float>(now_);
    const uint32_t seed = static_cast<uint32_t>(id + 131) * 2654435761u;

    canvas_.push_layer(rc, radius, 1.0f);

    // 1) Crystal Shimmer: a bright light streak sweeping across the surface.
    {
        const float period = 2.4f;
        const float ph = static_cast<float>(std::fmod(t * 0.9f + fx_rand(seed) * period, period)) / period;
        const float a = hv * std::sin(ph * 3.14159265f);
        const float sx = rc.l + rc.w() * (-0.30f + 1.60f * ph);
        canvas_.fill_glow(sx, rc.cy(), rc.w() * 0.16f + 8.0f, rc.h() * 0.85f, rgba(0x9BE8FF, 0.14f * a),
                          rgba(0x9BE8FF, 0.0f));
        canvas_.fill_glow(sx - 6.0f, rc.cy(), rc.w() * 0.07f + 4.0f, rc.h() * 0.62f, rgba(0xC7B6FF, 0.12f * a),
                          rgba(0xC7B6FF, 0.0f));
    }

    // 2) Magic Stardust: drifting, twinkling micro-stars in cyan/blue/violet.
    for (int i = 0; i < 8; ++i) {
        const uint32_t s2 = seed + static_cast<uint32_t>(i) * 977u;
        const float bx = fx_rand(s2), by = fx_rand(s2 + 1u), phz = fx_rand(s2 + 2u) * 6.2831853f;
        const float spd = 0.6f + fx_rand(s2 + 3u) * 1.1f;
        const float x = rc.l + 3.0f + bx * (rc.w() - 6.0f) + std::sin(t * 0.8f * spd + phz) * 2.6f;
        const float y = rc.t + 3.0f + by * (rc.h() - 6.0f) + std::cos(t * 0.65f * spd + phz * 1.7f) * 2.2f;
        const float twk = 0.5f + 0.5f * std::sin(t * (1.4f + fx_rand(s2 + 4u) * 2.2f) + phz * 2.3f);
        const float al = hv * (0.10f + 0.90f * twk * twk);
        const uint32_t cols[3] = {0x22D3EE, 0x5A9CF8, 0xA78BFA};
        const uint32_t c = cols[i % 3];
        canvas_.fill_glow(x, y, 2.6f + 2.2f * twk, 2.6f + 2.2f * twk, rgba(c, 0.30f * al), rgba(c, 0.0f));
        canvas_.fill_circle(x, y, 0.8f + 0.6f * twk, rgba(0xFFFFFF, 0.65f * al));
        if (twk > 0.88f) {  // sparkle cross flare at peak twinkle
            const float L = 1.8f + 2.6f * twk;
            canvas_.draw_line(x - L, y, x + L, y, rgba(c, 0.45f * al), 1.0f);
            canvas_.draw_line(x, y - L, x, y + L, rgba(c, 0.45f * al), 1.0f);
        }
    }

    // 3) Electric Lightning: short flickering jagged arcs inside the surface.
    {
        const float cycle = 1.7f;
        const float bt = static_cast<float>(std::fmod(t + fx_rand(seed + 555u) * cycle, cycle));
        if (bt < 0.22f) {
            const float life = 1.0f - bt / 0.22f;
            const float flick = 0.55f + 0.45f * std::sin(t * 47.0f);
            const float ba = hv * life * flick;
            const uint32_t shape = static_cast<uint32_t>(t * 24.0f) % 7u;
            const float y0 = rc.t + rc.h() * (0.30f + 0.40f * fx_rand(seed + 91u + shape));
            float px = rc.l + 2.0f;
            float py = y0 + (fx_rand(seed + shape + 11u) - 0.5f) * rc.h() * 0.30f;
            const int segs = 5;
            for (int sgi = 1; sgi <= segs; ++sgi) {
                const float nx = rc.l + 2.0f + (rc.w() - 4.0f) * (static_cast<float>(sgi) / segs);
                const float ny =
                    y0 + (fx_rand(seed + shape + static_cast<uint32_t>(sgi) * 31u) - 0.5f) * rc.h() * 0.55f;
                canvas_.draw_line(px, py, nx, ny, rgba(0x5A9CF8, 0.28f * ba), 2.2f);
                canvas_.draw_line(px, py, nx, ny, rgba(0xDFF6FF, 0.55f * ba), 1.0f);
                px = nx;
                py = ny;
            }
        }
    }

    canvas_.pop_layer();
}

// ============================================================================
// Frame orchestration
// ============================================================================
void AppUi::Impl::draw_all() {
    regions_.clear();
    // Cinematic startup: while the splash is fully opaque it is the only thing
    // drawn (and no hit regions are registered, so clicks are ignored).
    if (!splash_done_ && splash_fade_ >= 0.999f) {
        draw_splash();
        return;
    }
    draw_background();
    draw_titlebar();

    float bh = kBannerH * clampf(banner_anim_, 0.0f, 1.0f);
    if (banner_anim_ > 0.004f) draw_banner(bh);

    const float x = kPadX;
    const float w = W_ - kPadX * 2.0f;
    const float y0 = kTitleH + bh + 10.0f;
    const float hero_h = 28.0f;
    const float cards_h = 150.0f;
    const float options_h = 86.0f;
    const float hero_y = y0;
    const float cards_y = hero_y + hero_h + 8.0f;
    const float options_y = cards_y + cards_h + 8.0f;
    const float log_y = options_y + options_h + 8.0f;
    const float log_bottom = H_ - kFooterH - 8.0f;
    const float log_h = std::max(84.0f, log_bottom - log_y);

    // Staggered entrance: each section fades and slides up in turn.
    auto enter = [this](const Rect& clip, float delay, float lift, auto&& fn) {
        float e = intro_ease(now_, born_, delay, 0.36f);
        if (e >= 0.999f || !canvas_.rt()) {
            fn();
            return;
        }
        D2D1_MATRIX_3X2_F old_tf{};
        canvas_.rt()->GetTransform(&old_tf);
        D2D1_MATRIX_3X2_F tf = D2D1::Matrix3x2F::Translation(0.0f, (1.0f - e) * lift) * old_tf;
        canvas_.rt()->SetTransform(tf);
        canvas_.push_layer(clip, 0.0f, e);
        fn();
        canvas_.pop_layer();
        canvas_.rt()->SetTransform(old_tf);
    };
    enter(Rect{0.0f, hero_y - 2.0f, W_, hero_y + hero_h + 14.0f}, 0.00f, 10.0f,
          [&] { draw_hero(x, hero_y, w); });
    enter(Rect{0.0f, cards_y - 2.0f, W_, cards_y + cards_h + 14.0f}, 0.07f, 12.0f,
          [&] { draw_cards(x, cards_y, w, cards_h); });
    enter(Rect{0.0f, options_y - 2.0f, W_, options_y + options_h + 14.0f}, 0.14f, 12.0f,
          [&] { draw_options(x, options_y, w, options_h); });
    enter(Rect{0.0f, log_y - 2.0f, W_, log_y + log_h + 12.0f}, 0.21f, 12.0f,
          [&] { draw_log(x, log_y, w, log_h); });
    enter(Rect{0.0f, H_ - kFooterH - 2.0f, W_, H_}, 0.12f, 8.0f, [&] { draw_footer(); });

    if (modal_ != Modal::None || modal_anim_ > 0.004f) {
        regions_.clear();
        draw_modal();
    }
    // Splash dissolves over the freshly-entered main UI.
    if (!splash_done_) draw_splash();
    draw_toast();
}

void AppUi::Impl::draw_background() {
    Rect full{0.0f, 0.0f, W_, H_};
    canvas_.fill_rrect_vgrad(full, 0.0f, rgba(0x111419), rgba(0x0B0D11));

    // Slow drifting ambient glows keep the graphite backdrop alive.
    const float t = static_cast<float>(now_);
    const float gx = W_ * (0.26f + 0.17f * std::sin(t * 0.55f));
    const float gy = H_ * (0.22f + 0.13f * std::cos(t * 0.43f));
    const float gp = 0.5f + 0.5f * std::sin(t * 1.1f);
    canvas_.fill_glow(gx, gy, 320.0f, 230.0f, rgba(col::kGold, 0.10f + 0.06f * gp), rgba(col::kGold, 0.0f));
    const float bx = W_ * (0.78f + 0.15f * std::cos(t * 0.37f));
    const float by = H_ * (0.74f + 0.14f * std::sin(t * 0.47f));
    const float bp = 0.5f + 0.5f * std::cos(t * 0.85f + 1.0f);
    canvas_.fill_glow(bx, by, 300.0f, 220.0f, rgba(col::kAccent, 0.075f + 0.045f * bp), rgba(col::kAccent, 0.0f));
    const float rx = W_ * (0.55f + 0.30f * std::sin(t * 0.31f + 2.0f));
    const float ry = H_ * (0.40f + 0.26f * std::cos(t * 0.39f + 0.5f));
    const float rp = 0.5f + 0.5f * std::sin(t * 0.70f);
    canvas_.fill_glow(rx, ry, 210.0f, 160.0f, rgba(col::kRed, 0.040f + 0.030f * rp), rgba(col::kRed, 0.0f));
}

// ============================================================================
// Title bar
// ============================================================================
void AppUi::Impl::draw_titlebar() {
    Rect bar{0.0f, 0.0f, W_, kTitleH};
    canvas_.fill_rect(bar, rgba(0x0D0F13));
    canvas_.draw_line(0.0f, kTitleH - 0.5f, W_, kTitleH - 0.5f, rgba(col::kBorderSoft), 1.0f);

    const float cy = kTitleH * 0.5f;

    // Gold accent line under the title bar with a light that sweeps slowly across it.
    {
        const float t = static_cast<float>(now_);
        const float sweep = static_cast<float>(std::fmod(t * 0.16, 1.0));
        const float gx = -140.0f + (W_ + 280.0f) * ease_in_out(sweep);
        canvas_.fill_glow(gx, kTitleH - 0.5f, 140.0f, 3.2f, rgba(col::kGold, 0.65f), rgba(col::kGold, 0.0f));
    }

    // App mark: packaged logo when available, otherwise the flat bolt tile.
    Rect logo{12.0f, cy - 10.0f, 32.0f, cy + 10.0f};
    {
        const float lp = 0.5f + 0.5f * std::sin(static_cast<float>(now_) * 1.8f);
        canvas_.fill_glow(logo.cx(), logo.cy(), 26.0f, 20.0f, rgba(col::kGold, 0.10f + 0.12f * lp), rgba(col::kGold, 0.0f));
    }
    if (!canvas_.draw_png_resource(kResLogoApp, logo)) {
        Rect mark{12.0f, cy - 9.0f, 30.0f, cy + 9.0f};
        canvas_.fill_rrect(mark, 5.0f, rgba(col::kGold));
        canvas_.stroke_rrect(mark, 5.0f, rgba(0xFFFFFF, 0.18f), 1.0f);
        canvas_.fill_bolt(Rect{mark.l + 4.6f, mark.t + 3.0f, mark.l + 13.6f, mark.b - 3.0f}, rgba(0x1B1303));
    }

    // Title + version.
    const float title_w = tw(canvas_, "FF Guest Reset", 12.5f, 600, "Segoe UI");
    text_v(canvas_, "FF Guest Reset", 38.0f, cy, title_w + 12.0f, 12.5f, 600, "Segoe UI", rgba(col::kText));
    text_v(canvas_, std::string("v") + current_version(), 38.0f + title_w + 8.0f, cy + 0.5f, 80.0f, 10.0f, 400, "Segoe UI",
           rgba(col::kMuted));

    // Window buttons.
    struct TBtn {
        int id;
        int slot;
        const wchar_t* glyph;
        bool close;
    };
    const TBtn btns[2] = {
        {ID_TITLE_MIN, 0, L"\uE921", false},
        {ID_TITLE_CLOSE, 1, L"\uE8BB", true},
    };
    for (const auto& b : btns) {
        Rect rc = title_btn_rect(b.slot, W_);
        float hv = hover_val(b.id);
        float pv = press_val(b.id);
        if (b.close && hv > 0.01f) {
            canvas_.stroke_rrect(rc.inset(-1.5f), 7.5f, rgba(0xE5484D, 0.32f * hv), 3.0f);
        }
        D2D1_COLOR_F bg = b.close ? rgba(0xE5484D, 0.96f * hv) : rgba(0xFFFFFF, 0.08f * hv);
        if (pv > 0.01f) bg = b.close ? rgba(0xC93B40, 0.98f) : rgba(0xFFFFFF, 0.13f * std::max(hv, 0.55f));
        canvas_.fill_rrect(rc, 6.0f, bg);
        draw_hover_fx(b.id, rc, 6.0f);
        D2D1_COLOR_F gc = b.close ? mix(rgba(col::kTextSoft), rgba(0xFFFFFF), hv)
                                  : mix(rgba(col::kMuted), rgba(col::kText), hv);
        canvas_.draw_glyph(b.glyph, rc, gc, 9.5f);
        regions_.push_back({b.id, rc});
    }
}

// ============================================================================
// Update popup (top card that appears when a new update is available)
// ============================================================================
void AppUi::Impl::draw_banner(float h) {
    float e = ease_out_cubic(clampf(banner_anim_, 0.0f, 1.0f));
    float slide = (1.0f - e) * -8.0f;
    canvas_.push_axis_clip(Rect{0.0f, kTitleH, W_, kTitleH + h});

    Rect card{10.0f, kTitleH + 4.0f + slide, W_ - 10.0f, kTitleH + 4.0f + kUpdatePopupH + slide};
    auto A = [e](uint32_t c, float a) { return rgba(c, a * e); };
    auto AC = [e](const D2D1_COLOR_F& c, float a) { return fade(c, a * e); };
    const float cy = card.cy();

    // Shadow + card body + pulsing gold border.
    canvas_.fill_rrect(card.offset(0.0f, 3.0f), 10.0f, rgba(0x000000, 0.35f * e));
    canvas_.fill_rrect_vgrad(card, 10.0f, A(0x1D222B, 1.0f), A(0x151920, 1.0f));
    const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(now_) * 3.2f);
    canvas_.stroke_rrect(card, 10.0f, rgba(col::kGold, (0.45f + 0.30f * pulse) * e), 1.2f);
    canvas_.stroke_rrect(card.inset(-2.0f), 12.0f, rgba(col::kGold, (0.08f + 0.10f * pulse) * e), 3.0f);
    {
        // Warm light sweeping across the popup.
        const float sw = static_cast<float>(std::fmod(now_ * 0.40, 1.0));
        const float gx = card.l - 60.0f + (card.w() + 120.0f) * sw;
        canvas_.fill_glow(gx, cy, 110.0f, kUpdatePopupH * 0.8f, rgba(col::kGold, 0.12f * e), rgba(col::kGold, 0.0f));
    }
    const bool interactive = e > 0.9f;
    if (interactive) regions_.push_back({ID_BANNER_OPEN, card});

    // Left icon with expanding pulse rings.
    {
        const float t = static_cast<float>(now_);
        for (int k = 0; k < 2; ++k) {
            float rp = static_cast<float>(std::fmod(t * 0.9 + k * 0.5, 1.0));
            canvas_.stroke_circle(card.l + 25.0f, cy, 9.0f + rp * 7.0f, rgba(col::kGold, 0.45f * (1.0f - rp) * e),
                                  1.3f);
        }
        Rect logo_rc{card.l + 13.0f, cy - 11.0f, card.l + 37.0f, cy + 11.0f};
        if (!canvas_.draw_png_resource(kResLogoUpdate, logo_rc, 0.0f, e) &&
            !canvas_.draw_png_resource(kResLogoApp, logo_rc, 0.0f, e)) {
            canvas_.draw_glyph(L"\uE896", logo_rc, A(col::kGold, 1.0f), 11.0f);
        }
    }

    // Right: close (X) and "Install update".
    float rx = card.r - 8.0f;
    Rect close_rc{rx - 26.0f, cy - 13.0f, rx, cy + 13.0f};
    {
        float hv = interactive ? hover_val(ID_BANNER_CLOSE) : 0.0f;
        float pv = interactive ? press_val(ID_BANNER_CLOSE) : 0.0f;
        canvas_.fill_rrect(close_rc, 6.0f, rgba(0xFFFFFF, (0.07f * hv + (pv > 0.01f ? 0.03f : 0.0f)) * e));
        draw_hover_fx(ID_BANNER_CLOSE, close_rc, 6.0f, e);
        canvas_.draw_glyph(L"\uE8BB", close_rc, AC(mix(rgba(col::kMuted), rgba(col::kText), hv), 1.0f), 9.0f);
        if (interactive) regions_.push_back({ID_BANNER_CLOSE, close_rc});
    }
    std::string t_install = "Install update";
    float iw = tw(canvas_, t_install, 11.0f, 600, "Segoe UI") + 24.0f;
    Rect inst_rc{close_rc.l - 6.0f - iw, cy - 12.0f, close_rc.l - 6.0f, cy + 12.0f};
    {
        float hv = interactive ? hover_val(ID_BANNER_INSTALL) : 0.0f;
        float pv = interactive ? press_val(ID_BANNER_INSTALL) : 0.0f;
        D2D1_COLOR_F bg = mix(rgba(col::kGold), rgba(0xFFFFFF), 0.12f * hv);
        if (pv > 0.01f) bg = mix(bg, rgba(0x000000), 0.08f * pv);
        canvas_.fill_rrect(inst_rc, 6.0f, AC(bg, 1.0f));
        draw_hover_fx(ID_BANNER_INSTALL, inst_rc, 6.0f, e);
        text_v(canvas_, t_install, inst_rc.l, cy, inst_rc.w(), 11.0f, 600, "Segoe UI", A(0x1B1303, 1.0f), Align::Center);
        if (interactive) regions_.push_back({ID_BANNER_INSTALL, inst_rc});
    }

    // Text block: "New update coming!" + version.
    float tx = card.l + 48.0f;
    float max_x = inst_rc.l - 10.0f;
    std::string title = "New update coming!";
    float tw_title = tw(canvas_, title, 12.0f, 700, "Segoe UI");
    std::string meta = "v" + upd_info_.version + "  ·  " + format_bytes(upd_info_.size);
    if (tx + tw_title + 10.0f + tw(canvas_, meta, 10.8f, 400, "Segoe UI") > max_x) {
        meta = "v" + upd_info_.version;
        if (tx + tw_title + 10.0f + tw(canvas_, meta, 10.8f, 400, "Segoe UI") > max_x) meta.clear();
    }
    const float text_cy = cy - 1.0f;
    text_v(canvas_, title, tx, text_cy, tw_title + 8.0f, 12.0f, 700, "Segoe UI", A(col::kText, 1.0f));
    if (!meta.empty()) {
        float mx = tx + tw_title + 10.0f;
        text_v(canvas_, meta, mx, text_cy, max_x - mx, 10.8f, 400, "Segoe UI", A(col::kGoldHi, 1.0f));
    }

    // Auto-close progress line along the bottom edge.
    {
        float left = static_cast<float>(std::max(0.0, popup_until_ - now_));
        float frac = clampf(left / static_cast<float>(kPopupSec), 0.0f, 1.0f);
        Rect track{card.l + 12.0f, card.b - 5.5f, card.r - 12.0f, card.b - 3.5f};
        canvas_.fill_rrect(track, 1.0f, rgba(0xFFFFFF, 0.06f * e));
        if (frac > 0.01f) {
            Rect fillr{track.l, track.t, track.l + track.w() * frac, track.b};
            canvas_.fill_rrect(fillr, 1.0f, rgba(col::kGold, 0.75f * e));
        }
    }

    canvas_.pop_axis_clip();
}

// ============================================================================
// Status row: emulator state, locked Android ID and Refresh
// ============================================================================
float AppUi::Impl::draw_hero(float x, float y, float w) {
    const float row_h = 28.0f;
    const float cy = y + row_h * 0.5f;
    const float r = x + w;

    // ---- Right: Refresh button.
    const bool connecting = dev_.connecting;
    const float font = 11.5f;
    const char* rlabel = connecting ? "Connecting" : "Refresh";
    float rw = 10.0f + 14.0f + 6.0f + tw(canvas_, rlabel, font, 600, "Segoe UI") + 10.0f;
    Rect refresh_rc{r - rw, y, r, y + row_h};
    draw_button(ID_REFRESH, refresh_rc, rlabel, BtnKind::Secondary, connecting ? nullptr : L"\uE72C",
                !connecting && busy_idx_ < 0, 7.0f, font, false, connecting);

    // ---- Android ID (stays identical across every reset).
    std::string aid = dev_.android_id.empty() ? std::string("—") : to_lower(trim(dev_.android_id));
    if (aid.size() > 18) aid = ellipsize_middle(aid, 18);
    const float asz = 11.0f;
    const float aw = tw(canvas_, aid, asz, 400, "Consolas");
    const char* alabel = "Android ID";
    const float alw = tw(canvas_, alabel, 11.0f, 400, "Segoe UI");
    const float chip_w = 13.0f + 5.0f + alw + 8.0f + aw + 2.0f;
    const float chip_r = refresh_rc.l - 10.0f;
    float ax = chip_r - chip_w;
    canvas_.draw_glyph(L"\uE72E", Rect{ax, cy - 7.5f, ax + 13.0f, cy + 7.5f}, rgba(col::kMuted), 9.5f);
    ax += 13.0f + 5.0f;
    text_v(canvas_, alabel, ax, cy, alw + 6.0f, 11.0f, 400, "Segoe UI", rgba(col::kMuted));
    ax += alw + 8.0f;
    text_v(canvas_, aid, ax, cy, aw + 6.0f, asz, 400, "Consolas", rgba(col::kTextSoft));

    // ---- Left: emulator status line.
    std::string main_txt = connecting ? "Connecting…" : (dev_.connected ? "Emulator connected" : "Not connected");
    std::string suffix;
    if (dev_.connected && !connecting) {
        suffix = (dev_.serial.empty() ? std::string("device") : dev_.serial);
        if (!dev_.su.empty()) suffix += " · rooted";
    } else if (!connecting) {
        suffix = "start the emulator, then refresh";
    }
    const float main_w = tw(canvas_, main_txt, 12.0f, 600, "Segoe UI");
    const float dot_x = x + 4.0f;
    if (connecting) {
        float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(now_) * 5.5f);
        canvas_.fill_circle(dot_x, cy, 3.0f + 2.5f * pulse, rgba(col::kGold, 0.22f * (1.0f - pulse)));
        canvas_.fill_circle(dot_x, cy, 3.0f, rgba(col::kGold));
    } else if (dev_.connected) {
        // Breathing halo around the connected dot.
        const float bp = static_cast<float>(std::fmod(now_ * 1.0, 1.0));
        canvas_.stroke_circle(dot_x, cy, 3.0f + bp * 5.0f, rgba(col::kGreen, 0.55f * (1.0f - bp)), 1.3f);
        canvas_.fill_circle(dot_x, cy, 3.0f, rgba(col::kGreen));
    } else {
        canvas_.fill_circle(dot_x, cy, 3.0f, rgba(col::kRed));
    }
    const float tx = x + 13.0f;
    text_v(canvas_, main_txt, tx, cy, main_w + 4.0f, 12.0f, 600, "Segoe UI", rgba(col::kText));
    if (!suffix.empty()) {
        const float sx = tx + main_w + 7.0f;
        const float sw = (chip_r - chip_w - 10.0f) - sx;
        if (sw > 16.0f) {
            TextStyle st = mk(11.0f, 400, "Segoe UI");
            std::string sf = canvas_.measure_text_width(suffix, st) > sw ? fit_middle(canvas_, suffix, sw, st) : suffix;
            text_v(canvas_, sf, sx, cy, sw + 2.0f, 11.0f, 400, "Segoe UI", rgba(col::kMuted));
        }
    }
    return row_h;
}

// ============================================================================
// Shared widgets
// ============================================================================
bool AppUi::Impl::draw_button(int id, const Rect& rcIn, const std::string& label, BtnKind kind, const wchar_t* glyph,
                              bool enabled, float radius, float font, bool bolt, bool spinner, bool red_dot) {
    const bool live = enabled || spinner;
    const float hv = (enabled && !spinner) ? hover_val(id) : 0.0f;
    const float pv = (enabled && !spinner) ? press_val(id) : 0.0f;
    Rect rc = rcIn.offset(0.0f, pv * 0.5f);
    if (pv > 0.001f) rc = rc.inset(pv * 0.8f, pv * 0.4f);  // slight press-in scale

    bool filled = false, bordered = false;
    D2D1_COLOR_F c_bg{}, c_border{}, c_text{};
    D2D1_COLOR_F glow_c = rgba(col::kGold);
    int weight = 600;

    switch (kind) {
        case BtnKind::PrimaryGold:
            filled = true;
            c_bg = rgba(col::kGold);
            glow_c = c_bg;
            c_text = rgba(0x1B1303);
            break;
        case BtnKind::PrimaryRed:
            filled = true;
            c_bg = rgba(col::kRed);
            glow_c = c_bg;
            c_text = rgba(0xFFFFFF);
            break;
        case BtnKind::PrimaryBlue:
            filled = true;
            c_bg = rgba(0x3F7FE0);
            glow_c = c_bg;
            c_text = rgba(0xFFFFFF);
            break;
        case BtnKind::Secondary:
            bordered = true;
            c_bg = mix(rgba(0x1C2129), rgba(0x242A34), hv);
            c_border = mix(rgba(col::kBorder), rgba(col::kBorderHi), hv);
            c_text = mix(rgba(col::kTextSoft), rgba(col::kText), hv);
            break;
        case BtnKind::SecondaryGold: {
            bordered = true;
            const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(now_) * 3.4f);
            c_bg = rgba(col::kGold, 0.10f + 0.05f * pulse + 0.08f * hv);
            c_border = rgba(col::kGold, 0.36f + 0.24f * pulse + 0.22f * hv);
            c_text = rgba(col::kGoldHi);
            break;
        }
        case BtnKind::Ghost:
            c_bg = rgba(0xFFFFFF, 0.07f * hv + (pv > 0.01f ? 0.03f : 0.0f));
            c_text = mix(rgba(col::kMuted), rgba(col::kText), hv);
            break;
        case BtnKind::DangerGhost:
            c_bg = rgba(col::kError, 0.13f * hv);
            c_text = mix(rgba(col::kMuted), rgba(0xE57A7E), hv);
            break;
    }

    if (!live) {
        filled = false;
        bordered = true;
        c_bg = rgba(0x1A1E25, 0.92f);
        c_border = rgba(col::kBorderSoft);
        c_text = rgba(0x5A6372);
    }

    // Pulsing halo for the "update available" buttons.
    if (live && kind == BtnKind::SecondaryGold) {
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(now_) * 3.4f);
        canvas_.stroke_rrect(rc.inset(-2.0f), radius + 2.0f,
                             rgba(col::kGold, (0.14f + 0.14f * pulse) * (0.55f + 0.45f * hv)), 3.0f);
    }

    if (filled) {
        D2D1_COLOR_F bgc = c_bg;
        bgc = mix(bgc, rgba(0xFFFFFF), 0.10f * hv);
        if (pv > 0.01f) bgc = mix(bgc, rgba(0x000000), 0.08f * pv);
        // Main action buttons breathe with a soft glow; hover/press brightens it.
        float halo = 0.0f;
        if (!spinner) {
            const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(now_) * 2.6f);
            halo = 0.10f + 0.14f * pulse + 0.18f * std::max(hv, pv);
            canvas_.stroke_rrect(rc.inset(-2.5f), radius + 2.5f, fade(glow_c, halo), 4.0f);
        }
        canvas_.fill_rrect(rc, radius, bgc);
        // Sheen band sweeping across the button, clipped to its rounded shape.
        canvas_.push_layer(rc, radius, 1.0f);
        const float ph = static_cast<float>(std::fmod(now_ * 0.42, 1.0));
        const float band_x = rc.l - 24.0f + (rc.w() + 48.0f) * ph;
        canvas_.fill_glow(band_x, rc.cy(), 16.0f + rc.h() * 0.25f, rc.h() * 0.95f, rgba(0xFFFFFF, 0.30f + 0.10f * hv),
                          rgba(0xFFFFFF, 0.0f));
        canvas_.pop_layer();
    } else {
        canvas_.fill_rrect(rc, radius, c_bg);
        if (bordered) canvas_.stroke_rrect(rc, radius, c_border, 1.0f);
    }

    // Premium hover FX layered over the button surface (clipped to its shape).
    if (live) draw_hover_fx(id, rc, radius);

    // Content: [spinner | red dot | bolt | glyph] + label, centred.
    const float icon_w = spinner ? 15.0f : (red_dot ? 14.0f : (bolt ? 14.0f : (glyph ? 15.0f : 0.0f)));
    const float gap = icon_w > 0.0f ? 7.0f : 0.0f;
    const float lw = tw(canvas_, label, font, weight, "Segoe UI");
    const float total = icon_w + gap + lw;
    const float sx = rc.cx() - total * 0.5f;
    const float cy = rc.cy();

    if (spinner) {
        canvas_.draw_spinner(sx + 7.5f, cy, 5.5f, static_cast<float>(std::fmod(now_ * 300.0, 360.0)),
                             fade(c_text, 0.3f), c_text, 1.8f);
    } else if (red_dot && icon_w > 0) {
        // Blinking red light: breathing glow, expanding ring and a bright core.
        const float bl = 0.5f + 0.5f * std::sin(static_cast<float>(now_) * 6.0f);
        const float dx = sx + 7.0f;
        canvas_.fill_glow(dx, cy, 10.0f + 3.0f * bl, 9.0f + 2.5f * bl,
                          rgba(col::kError, 0.50f + 0.35f * bl), rgba(col::kError, 0.0f));
        const float rp = static_cast<float>(std::fmod(now_ * 1.1, 1.0));
        canvas_.stroke_circle(dx, cy, 3.6f + rp * 4.6f, rgba(col::kError, 0.70f * (1.0f - rp)), 1.4f);
        canvas_.fill_circle(dx, cy, 3.6f, mix(rgba(0xD93A40), rgba(0xFF6B6E), 0.35f + 0.65f * bl));
        canvas_.fill_circle(dx - 1.0f, cy - 1.1f, 1.1f, rgba(0xFFFFFF, 0.55f + 0.30f * bl));
    } else if (bolt && icon_w > 0) {
        canvas_.fill_bolt(Rect{sx + 0.5f, cy - 7.0f, sx + 13.5f, cy + 7.0f}, c_text);
    } else if (glyph && icon_w > 0) {
        canvas_.draw_glyph(glyph, Rect{sx, cy - 8.0f, sx + 15.0f, cy + 8.0f}, c_text, 10.0f);
    }
    text_v(canvas_, label, sx + icon_w + gap, cy - 0.5f, lw + 24.0f, font, weight, "Segoe UI", c_text);

    if (enabled && !spinner) regions_.push_back({id, rc});
    return enabled && !spinner;
}

void AppUi::Impl::draw_toggle(int id, float x, float cy, bool on, uint32_t accent) {
    float t = clampf(toggle_val(id, on), 0.0f, 1.0f);
    float hv = hover_val(id);
    const float w = 38.0f, h = 22.0f;
    Rect tr{x, cy - h * 0.5f, x + w, cy + h * 0.5f};
    float kx = x + 11.0f + t * (w - 22.0f);

    D2D1_COLOR_F track = mix(rgba(0x2B323D), rgba(accent, 0.95f), t);
    track = mix(track, rgba(0xFFFFFF), 0.08f * hv);
    canvas_.fill_rrect(tr, h * 0.5f, track);
    canvas_.stroke_rrect(tr, h * 0.5f, rgba(0xFFFFFF, 0.08f + 0.06f * hv), 1.0f);

    // Soft pulsing glow around the knob when the switch is on.
    if (t > 0.01f) {
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(now_) * 3.0f);
        canvas_.fill_glow(kx, cy, 13.0f, 11.0f, rgba(accent, (0.22f + 0.12f * pulse) * t), rgba(accent, 0.0f));
    }

    canvas_.fill_circle(kx, cy + 0.8f, 8.3f, rgba(0x000000, 0.30f));
    canvas_.fill_circle(kx, cy, 8.3f, rgba(0xF4F6F9));
}

void AppUi::Impl::draw_toast() {
    if (!toast_.active && toast_.anim < 0.01f) return;
    float e = clampf(toast_.anim, 0.0f, 1.0f);
    float ew = ease_out_cubic(e);
    float a = e;
    uint32_t tint = toast_tint(toast_.kind);
    std::string text = ellipsize_end(toast_.text, 110);
    TextStyle ts = mk(11.8f, 600, "Segoe UI");
    float text_w = std::min(canvas_.measure_text_width(text, ts), W_ - 150.0f);
    const float h = 34.0f;
    const float w = 12.0f + 16.0f + 9.0f + text_w + 16.0f;
    const float cx = W_ * 0.5f;
    const float top = H_ - kFooterH - 14.0f - h + (1.0f - ew) * 12.0f;
    Rect pill{cx - w * 0.5f, top, cx + w * 0.5f, top + h};

    canvas_.fill_rrect(pill.offset(0.0f, 4.0f), 8.0f, rgba(0x000000, 0.28f * a));
    canvas_.fill_rrect(pill, 8.0f, rgba(0x1E232B, 0.98f * a));
    canvas_.stroke_rrect(pill, 8.0f, rgba(col::kBorderHi, 0.9f * a), 1.0f);

    const float icy = pill.cy();
    canvas_.draw_glyph(toast_glyph(toast_.kind), Rect{pill.l + 12.0f, icy - 8.0f, pill.l + 28.0f, icy + 8.0f},
                       rgba(tint, a), 10.5f);
    text_v(canvas_, text, pill.l + 37.0f, icy - 0.5f, pill.w() - 48.0f, 11.8f, 600, "Segoe UI",
           rgba(col::kText, a));
}

// ============================================================================
// Footer
// ============================================================================
void AppUi::Impl::draw_footer() {
    float top = H_ - kFooterH;
    Rect bar{0.0f, top, W_, H_};
    canvas_.fill_rect(bar, rgba(0x0D0F13));
    canvas_.draw_line(0.0f, top + 0.5f, W_, top + 0.5f, rgba(col::kBorderSoft), 1.0f);
    const float cy = top + kFooterH * 0.5f;

    // ---- Right cluster: version, settings, updates.
    float rx = W_ - 12.0f;
    std::string ver = std::string("v") + current_version();
    float vw = tw(canvas_, ver, 10.0f, 400, "Consolas");
    text_v(canvas_, ver, rx - vw, cy, vw + 4.0f, 10.0f, 400, "Consolas", rgba(col::kDim));
    rx -= vw + 8.0f;

    Rect gear{rx - 28.0f, cy - 13.0f, rx, cy + 13.0f};
    {
        float hv = hover_val(ID_SETTINGS);
        float pv = press_val(ID_SETTINGS);
        canvas_.fill_rrect(gear, 6.0f, rgba(0xFFFFFF, 0.07f * hv + (pv > 0.01f ? 0.03f : 0.0f)));
        draw_hover_fx(ID_SETTINGS, gear, 6.0f);
        canvas_.draw_glyph(L"\uE713", gear, mix(rgba(col::kMuted), rgba(col::kText), hv), 11.0f);
        regions_.push_back({ID_SETTINGS, gear});
    }
    rx = gear.l - 6.0f;

    std::string ulabel;
    BtnKind uk = BtnKind::Ghost;
    bool ubolt = false, uspin = false, uenabled = true, udot = false;
    if (upd_state_ == UpdState::Checking) {
        ulabel = "Checking…";
        uspin = true;
        uenabled = false;
    } else if (upd_state_ == UpdState::Available && update_available_) {
        ulabel = "Update available";
        uk = BtnKind::SecondaryGold;
        udot = true;
    } else {
        ulabel = "Check for updates";
    }
    const float ufont = 11.0f;
    const float uw = 9.0f + 14.0f + 6.0f + tw(canvas_, ulabel, ufont, 600, "Segoe UI") + 9.0f;
    Rect urc{rx - uw, cy - 13.0f, rx, cy + 13.0f};
    draw_button(ID_CHECK_UPDATES, urc, ulabel, uk, udot ? nullptr : L"\uE896", uenabled, 6.0f, ufont, ubolt, uspin,
                udot);
    rx = urc.l - 4.0f;

    // ---- Left cluster: backup folder link.
    Rect chip{6.0f, cy - 13.0f, rx - 2.0f, cy + 13.0f};
    if (chip.w() < 120.0f) chip.r = chip.l + 120.0f;
    float hv = hover_val(ID_BACKUP_FOLDER);
    float pv = press_val(ID_BACKUP_FOLDER);
    canvas_.fill_rrect(chip, 6.0f, rgba(0xFFFFFF, 0.065f * hv + (pv > 0.01f ? 0.03f : 0.0f)));
    draw_hover_fx(ID_BACKUP_FOLDER, chip, 6.0f);

    float x = chip.l + 8.0f;
    canvas_.draw_glyph(L"\uE8B7", Rect{x, cy - 8.0f, x + 15.0f, cy + 8.0f},
                       mix(rgba(col::kMuted), rgba(col::kText), hv), 10.5f);
    x += 15.0f + 6.0f;
    const char* btxt = "Backups";
    float bw = tw(canvas_, btxt, 11.3f, 600, "Segoe UI");
    text_v(canvas_, btxt, x, cy, bw + 6.0f, 11.3f, 600, "Segoe UI", mix(rgba(col::kTextSoft), rgba(col::kText), hv));
    x += bw + 7.0f;

    int n_ver = 0, n_legacy = 0;
    for (const auto& b : backups_) {
        if (b.legacy)
            ++n_legacy;
        else if (b.verified)
            ++n_ver;
        else
            ++n_legacy;
    }
    std::string ctxt;
    uint32_t ccol = col::kMuted;
    if (backup_scanning_) {
        ctxt = "Scanning…";
    } else if (backups_.empty()) {
        ctxt = "no backups yet";
    } else if (n_ver > 0) {
        ctxt = std::to_string(n_ver) + " verified";
        if (n_legacy > 0) ctxt += " · " + std::to_string(n_legacy) + " legacy";
        ccol = col::kMuted;
    } else {
        ctxt = std::to_string(n_legacy) + " legacy";
    }
    float cw = tw(canvas_, ctxt, 10.8f, 400, "Segoe UI");
    text_v(canvas_, ctxt, x, cy, cw + 6.0f, 10.8f, 400, "Segoe UI", rgba(ccol));
    x += cw + 10.0f;

    float path_w = (chip.r - 10.0f) - x;
    if (path_w > 44.0f) {
        TextStyle pst = mk(10.0f, 400, "Consolas");
        std::string p = fit_middle(canvas_, path_utf8(backup_dir_), path_w, pst);
        text_v(canvas_, p, x, cy, path_w + 4.0f, 10.0f, 400, "Consolas", rgba(col::kDim));
    }
    regions_.push_back({ID_BACKUP_FOLDER, chip});
}

}  // namespace ui
