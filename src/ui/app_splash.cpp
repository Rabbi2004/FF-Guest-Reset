// Rajshahi cinematic startup screen.
//
// The sky is driven by the real Asia/Dhaka clock plus a NOAA solar model for
// Rajshahi, so dawn / morning / midday / afternoon / sunset / evening / night /
// midnight all blend continuously through the seasons.  Live Open-Meteo weather
// (fog, dew, cloud, rain, thunderstorm, temperature, visibility, humidity) then
// layers realistic atmosphere on top.  Everything is a pure function of time so
// transitions are smooth and flicker-free, and the whole scene is drawn inside
// one faded layer so it dissolves cleanly into the main UI.
#include "ui/app_impl.h"

#include <cmath>
#include <cstdio>

#include "core/weather.h"

namespace ui {

namespace {

constexpr float kPi = 3.14159265f;

inline float frand(uint32_t s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return static_cast<float>(s % 100000u) * 0.00001f;
}

inline float smooth(float a, float b, float x) {
    float t = clampf((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Sky gradient keyframes indexed by solar elevation (degrees).
struct SkyStop {
    float el;
    uint32_t top, mid, hor;
};
const SkyStop kSky[] = {
    {-90.0f, 0x04060D, 0x080D1C, 0x0D1428},  // deep night / midnight
    {-12.0f, 0x060A18, 0x0C1330, 0x16203F},  // astronomical twilight
    {-6.0f, 0x0E1633, 0x2A2A55, 0x4A3A66},   // civil twilight / dawn & dusk
    {-1.0f, 0x1E3060, 0x6A4A78, 0xE08A54},   // golden hour (sunrise / sunset)
    {6.0f, 0x2E62AC, 0x6FA0D8, 0xF2C48A},    // low morning / afternoon sun
    {25.0f, 0x2A72C8, 0x7FB4E8, 0xDCEBF6},   // midday
    {90.0f, 0x2A72C8, 0x7FB4E8, 0xDCEBF6},
};

void sky_palette(float el, D2D1_COLOR_F& top, D2D1_COLOR_F& mid, D2D1_COLOR_F& hor) {
    size_t i = 0;
    while (i + 1 < sizeof(kSky) / sizeof(kSky[0]) && el > kSky[i + 1].el) ++i;
    const SkyStop& a = kSky[i];
    const SkyStop& b = kSky[i + 1 < sizeof(kSky) / sizeof(kSky[0]) ? i + 1 : i];
    float t = (b.el > a.el) ? clampf((el - a.el) / (b.el - a.el), 0.0f, 1.0f) : 0.0f;
    t = t * t * (3.0f - 2.0f * t);
    top = mix(rgba(a.top), rgba(b.top), t);
    mid = mix(rgba(a.mid), rgba(b.mid), t);
    hor = mix(rgba(a.hor), rgba(b.hor), t);
}

}  // namespace

void AppUi::Impl::draw_splash() {
    const float fa = ease_in_out(clampf(splash_fade_, 0.0f, 1.0f));
    if (fa <= 0.002f) return;

    int yy = 0, mo = 0, dd = 0;
    double hh = 12.0;
    ffg::dhaka_now(yy, mo, dd, hh);
    const ffg::SolarInfo sun = ffg::solar_info(yy, mo, dd, hh);
    const ffg::WeatherSnapshot wx = ffg::weather_snapshot();
    const float t = static_cast<float>(now_);
    const float el = static_cast<float>(sun.elevation_deg);

    // Weather modulation factors.
    const float cloud = clampf(static_cast<float>(wx.cloud_cover) / 100.0f, 0.0f, 1.0f);
    const float rain_amt = wx.kind == ffg::SkyKind::Thunderstorm ? 1.0f
                          : wx.kind == ffg::SkyKind::Rain        ? 0.7f
                          : wx.kind == ffg::SkyKind::Drizzle     ? 0.35f
                                                                 : 0.0f;
    const float fog_amt = clampf((wx.kind == ffg::SkyKind::Fog ? 0.85f : 0.0f) +
                                     (1.0f - clampf(static_cast<float>(wx.visibility_m) / 9000.0f, 0.0f, 1.0f)) * 0.5f,
                                 0.0f, 1.0f);
    const float night = 1.0f - smooth(-8.0f, 2.0f, el);      // 1 at night
    const float dayl = smooth(-2.0f, 12.0f, el);             // 1 in daylight

    Rect full{0.0f, 0.0f, W_, H_};
    canvas_.push_layer(full, 0.0f, fa);

    // ---- Sky ---------------------------------------------------------------
    D2D1_COLOR_F top, mid, hor;
    sky_palette(el, top, mid, hor);
    // Cloud / rain wash the sky toward cool grey.
    const float grey = clampf(cloud * 0.55f + rain_amt * 0.35f, 0.0f, 0.8f);
    top = mix(top, rgba(0x2A3038), grey);
    mid = mix(mid, rgba(0x3A4149), grey);
    hor = mix(hor, rgba(0x555C64), grey * 0.8f);
    const float horizon_y = H_ * 0.66f;
    canvas_.fill_rrect_vgrad(Rect{0, 0, W_, horizon_y}, 0.0f, top, mid);
    canvas_.fill_rrect_vgrad(Rect{0, horizon_y - H_ * 0.20f, W_, horizon_y}, 0.0f,
                             fade(mid, 0.0f), hor);

    // ---- Stars -------------------------------------------------------------
    if (night > 0.02f) {
        const float sa = night * (1.0f - cloud * 0.85f);
        for (int i = 0; i < 70; ++i) {
            const float sx = frand(i * 91u + 7u) * W_;
            const float sy = frand(i * 57u + 3u) * horizon_y * 0.85f;
            const float tw = 0.5f + 0.5f * std::sin(t * (0.8f + frand(i + 400u) * 2.0f) + i);
            const float a = sa * (0.25f + 0.75f * tw * tw);
            canvas_.fill_circle(sx, sy, 0.7f + 0.7f * tw, rgba(0xEAF2FF, a));
        }
    }

    // ---- Moon --------------------------------------------------------------
    if (night > 0.05f) {
        const float mp = clampf(static_cast<float>((hh - 18.0 + 24.0) / 12.0), 0.0f, 1.0f);  // rises ~18:00
        const float mx = W_ * (0.15f + 0.70f * mp);
        const float my = horizon_y * (0.62f - 0.42f * std::sin(mp * kPi));
        const float ma = night * (1.0f - cloud * 0.6f);
        canvas_.fill_glow(mx, my, 46.0f, 46.0f, rgba(0xDCE8FF, 0.30f * ma), rgba(0xDCE8FF, 0.0f));
        canvas_.fill_circle(mx, my, 15.0f, rgba(0xF2F6FF, 0.95f * ma));
        canvas_.fill_circle(mx - 5.0f, my - 3.0f, 3.2f, rgba(0xC9D4E8, 0.5f * ma));
        canvas_.fill_circle(mx + 4.0f, my + 4.0f, 2.4f, rgba(0xC9D4E8, 0.45f * ma));
        canvas_.fill_circle(mx + 2.0f, my - 6.0f, 1.8f, rgba(0xC9D4E8, 0.4f * ma));
    }

    // ---- Sun ---------------------------------------------------------------
    if (el > -7.0f) {
        const float dp = clampf(static_cast<float>(sun.day_fraction), 0.0f, 1.0f);
        const float sx = W_ * (0.12f + 0.76f * dp);
        const float sy = horizon_y - (horizon_y * 0.72f) * smooth(-6.0f, 45.0f, el) - 4.0f;
        const float warm = 1.0f - smooth(4.0f, 26.0f, el);  // 1 near horizon
        D2D1_COLOR_F sc = mix(rgba(0xFFF6D8), rgba(0xFF9A3C), warm);
        canvas_.fill_glow(sx, sy, 90.0f, 80.0f, fade(sc, 0.42f), fade(sc, 0.0f));
        canvas_.fill_glow(sx, sy, 34.0f, 34.0f, fade(sc, 0.75f), fade(sc, 0.0f));
        canvas_.fill_circle(sx, sy, 13.0f, fade(mix(sc, rgba(0xFFFFFF), 0.35f), 0.98f));
    }

    // ---- Clouds ------------------------------------------------------------
    {
        const int n = static_cast<int>(2.0f + cloud * 6.0f);
        for (int i = 0; i < n; ++i) {
            const float spd = 6.0f + frand(i + 900u) * 10.0f;
            float cx = std::fmod(frand(i * 31u + 11u) * (W_ + 260.0f) + t * spd, W_ + 260.0f) - 130.0f;
            const float cy = horizon_y * (0.16f + frand(i * 17u + 5u) * 0.5f);
            const float s = 0.7f + frand(i * 23u + 9u) * 0.8f;
            D2D1_COLOR_F cc = mix(rgba(0xFFFFFF), rgba(0x8E979F), clampf(grey + night * 0.5f, 0.0f, 1.0f));
            const float ca = (0.30f + 0.45f * cloud) * (0.5f + 0.5f * dayl + 0.25f);
            for (int k = 0; k < 4; ++k) {
                const float ox = (k - 1.5f) * 26.0f * s;
                const float oy = (k % 2) * -7.0f * s;
                canvas_.fill_glow(cx + ox, cy + oy, 40.0f * s, 16.0f * s, fade(cc, ca), fade(cc, 0.0f));
            }
        }
    }

    // ---- Lightning (thunderstorm) -----------------------------------------
    float flash = 0.0f;
    if (wx.kind == ffg::SkyKind::Thunderstorm) {
        const float cyc = std::fmod(t, 5.5f);
        if (cyc < 0.30f) flash = (1.0f - cyc / 0.30f) * (0.6f + 0.4f * std::sin(t * 60.0f));
        if (flash > 0.05f) {
            canvas_.fill_rect(full, rgba(0xDCE8FF, 0.20f * flash));
            float bx = W_ * (0.2f + frand(static_cast<uint32_t>(t / 5.5f) + 3u) * 0.6f);
            float by = horizon_y * 0.2f;
            for (int s = 0; s < 6; ++s) {
                const float nx = bx + (frand(static_cast<uint32_t>(s) + 71u) - 0.5f) * 60.0f;
                const float ny = by + horizon_y * 0.13f;
                canvas_.draw_line(bx, by, nx, ny, rgba(0xEAF4FF, 0.75f * flash), 2.0f);
                bx = nx;
                by = ny;
            }
        }
    }

    // ---- Padma river with reflections -------------------------------------
    {
        Rect riv{0, horizon_y, W_, H_};
        D2D1_COLOR_F rtop = mix(hor, rgba(0x0A1220), 0.45f + 0.35f * night);
        D2D1_COLOR_F rbot = mix(rgba(0x060B14), rgba(0x0A1524), dayl * 0.5f);
        canvas_.fill_rrect_vgrad(riv, 0.0f, rtop, rbot);
        // Shimmering horizontal ripple lines.
        for (int i = 0; i < 16; ++i) {
            const float ry = horizon_y + 6.0f + i * ((H_ - horizon_y) / 16.0f);
            const float ph = t * (0.6f + frand(i + 500u) * 0.8f) + i;
            const float rx = W_ * 0.5f + std::sin(ph) * W_ * 0.30f;
            const float rw = 40.0f + frand(i + 600u) * 90.0f;
            const float ra = (0.05f + 0.10f * dayl + 0.06f * night) * (1.0f - i / 20.0f);
            canvas_.fill_glow(rx, ry, rw, 1.4f, rgba(0xCFE3F2, ra), rgba(0xCFE3F2, 0.0f));
        }
        // Sun / moon glitter column.
        if (el > -4.0f) {
            const float dp = clampf(static_cast<float>(sun.day_fraction), 0.0f, 1.0f);
            const float gx = W_ * (0.12f + 0.76f * dp);
            for (int i = 0; i < 10; ++i) {
                const float gy = horizon_y + 8.0f + i * 9.0f;
                const float jx = gx + std::sin(t * 2.0f + i) * 8.0f;
                canvas_.fill_glow(jx, gy, 16.0f - i, 1.6f, rgba(0xFFD9A0, 0.20f * (1.0f - i / 12.0f)),
                                  rgba(0xFFD9A0, 0.0f));
            }
        } else if (night > 0.1f) {
            const float mp = clampf(static_cast<float>((hh - 18.0 + 24.0) / 12.0), 0.0f, 1.0f);
            const float gx = W_ * (0.15f + 0.70f * mp);
            for (int i = 0; i < 8; ++i) {
                const float gy = horizon_y + 8.0f + i * 9.0f;
                canvas_.fill_glow(gx + std::sin(t * 1.6f + i) * 6.0f, gy, 12.0f - i, 1.4f,
                                  rgba(0xDCE8FF, 0.14f * night * (1.0f - i / 10.0f)), rgba(0xDCE8FF, 0.0f));
            }
        }
        // Far tree line on the horizon.
        for (int i = 0; i < 40; ++i) {
            const float tx = i * (W_ / 40.0f);
            const float th = 5.0f + frand(i + 700u) * 7.0f;
            canvas_.fill_circle(tx, horizon_y, th, mix(rgba(0x0B1410), rgba(0x1E3326), dayl * 0.6f));
        }
        // Cable-stayed bridge silhouette (left), lit at night.
        {
            const float by = horizon_y - 2.0f;
            D2D1_COLOR_F bc = mix(rgba(0x0A0F16), rgba(0x2A3038), dayl * 0.5f);
            canvas_.fill_rect(Rect{0, by, W_ * 0.34f, by + 3.0f}, bc);
            const float px = W_ * 0.16f;
            canvas_.fill_rect(Rect{px - 2.0f, by - 46.0f, px + 2.0f, by}, bc);
            for (int c = 0; c < 7; ++c) {
                const float cx0 = px - 60.0f + c * 20.0f;
                canvas_.draw_line(px, by - 44.0f, cx0, by, fade(bc, 0.9f), 1.0f);
            }
            if (night > 0.2f) {
                for (int l = 0; l < 8; ++l) {
                    canvas_.fill_circle(8.0f + l * (W_ * 0.34f / 8.0f), by - 1.0f, 1.1f,
                                        rgba(0xFFD9A0, 0.8f * night));
                }
            }
        }
        // Country boat silhouette (right).
        {
            const float bx = W_ * 0.80f + std::sin(t * 0.4f) * 6.0f;
            const float by = horizon_y + 26.0f + std::sin(t * 0.9f) * 1.5f;
            D2D1_COLOR_F bc = mix(rgba(0x0A0F16), rgba(0x232A32), dayl * 0.5f);
            canvas_.fill_rrect(Rect{bx - 26.0f, by, bx + 26.0f, by + 6.0f}, 3.0f, bc);
            canvas_.fill_rrect(Rect{bx - 8.0f, by - 8.0f, bx + 8.0f, by}, 3.0f, bc);
            if (night > 0.2f) canvas_.fill_circle(bx + 20.0f, by - 2.0f, 1.4f, rgba(0xFFC46B, 0.9f * night));
        }
    }

    // ---- Fog / dew haze ----------------------------------------------------
    if (fog_amt > 0.02f) {
        for (int i = 0; i < 4; ++i) {
            const float fy = horizon_y - 30.0f + i * 26.0f + std::sin(t * 0.3f + i) * 4.0f;
            const float fx = W_ * 0.5f + std::sin(t * 0.16f + i * 2.0f) * W_ * 0.2f;
            canvas_.fill_glow(fx, fy, W_ * 0.6f, 20.0f, rgba(0xDCE6EE, 0.16f * fog_amt),
                              rgba(0xDCE6EE, 0.0f));
        }
        canvas_.fill_rect(full, rgba(0xC9D6DE, 0.10f * fog_amt));
    }

    // ---- Rain --------------------------------------------------------------
    if (rain_amt > 0.02f) {
        const int n = static_cast<int>(40.0f + 90.0f * rain_amt);
        for (int i = 0; i < n; ++i) {
            const float spd = 420.0f + frand(i + 800u) * 260.0f;
            const float rx = std::fmod(frand(i * 13u + 1u) * W_ + t * 60.0f, W_);
            const float ry = std::fmod(frand(i * 29u + 2u) * H_ + t * spd, H_);
            canvas_.draw_line(rx, ry, rx - 3.0f, ry + 12.0f, rgba(0xBFD8EA, 0.28f * rain_amt), 1.2f);
        }
    }

    // ---- Foreground foliage (corners) -------------------------------------
    {
        D2D1_COLOR_F lc = mix(rgba(0x0A1A10), rgba(0x20402A), dayl * 0.7f);
        for (int i = 0; i < 7; ++i) {
            const float a = frand(i + 50u) * kPi * 0.5f;
            canvas_.fill_glow(6.0f + std::cos(a) * 26.0f, 6.0f + std::sin(a) * 22.0f, 20.0f, 14.0f, lc, lc);
            canvas_.fill_glow(W_ - 6.0f - std::cos(a) * 26.0f, H_ - 6.0f - std::sin(a) * 22.0f, 20.0f, 14.0f, lc, lc);
        }
    }

    draw_splash_branding(sun, wx, hh, dayl, night);

    canvas_.pop_layer();
}

// ============================================================================
// Branding: gold ring, landmark, mango, welcome plate, title, loading bar.
// ============================================================================
void AppUi::Impl::draw_splash_branding(const ffg::SolarInfo& sun, const ffg::WeatherSnapshot& wx, double hh,
                                       float dayl, float night) {
    const float t = static_cast<float>(now_);
    const float cx = W_ * 0.5f;
    const float ring_cy = H_ * 0.30f;
    const float ring_r = 62.0f;

    // Orbiting energy rings (like the reference artwork).
    for (int k = 0; k < 2; ++k) {
        const float a0 = t * (k ? -40.0f : 55.0f) + k * 140.0f;
        D2D1_COLOR_F rc = k ? rgba(0x7FB4FF) : rgba(0xB08CFF);
        canvas_.draw_arc(cx, ring_cy, ring_r + 16.0f + k * 8.0f, a0, 130.0f, fade(rc, 0.55f), 2.4f);
        canvas_.draw_arc(cx, ring_cy, ring_r + 16.0f + k * 8.0f, a0 + 180.0f, 90.0f, fade(rc, 0.30f), 1.6f);
    }

    // Gold ring with a travelling shimmer.
    canvas_.stroke_circle(cx, ring_cy, ring_r, rgba(0xEFA22E, 0.95f), 4.0f);
    canvas_.stroke_circle(cx, ring_cy, ring_r + 3.0f, rgba(0xFFD98A, 0.35f), 1.5f);
    {
        const float sa = t * 70.0f;
        canvas_.draw_arc(cx, ring_cy, ring_r, sa, 60.0f, rgba(0xFFF3D0, 0.9f), 4.0f);
    }

    // Landmark inside the ring (clipped), lit windows at night.
    canvas_.push_layer(Rect{cx - ring_r, ring_cy - ring_r, cx + ring_r, ring_cy + ring_r}, ring_r, 1.0f);
    {
        D2D1_COLOR_F skyin = mix(rgba(0x16305A), rgba(0x8FC0E8), dayl);
        canvas_.fill_rect(Rect{cx - ring_r, ring_cy - ring_r, cx + ring_r, ring_cy + ring_r}, skyin);
        D2D1_COLOR_F brick = mix(rgba(0x4A2A24), rgba(0xB0523F), 0.35f + 0.65f * dayl);
        const float by = ring_cy + ring_r * 0.55f;
        canvas_.fill_rect(Rect{cx - 34, by - 26, cx + 34, by + 20}, brick);
        canvas_.fill_rect(Rect{cx - 8, by - 44, cx + 8, by - 26}, brick);
        canvas_.fill_circle(cx, by - 44, 8.0f, brick);
        canvas_.fill_circle(cx - 26, by - 26, 6.0f, brick);
        canvas_.fill_circle(cx + 26, by - 26, 6.0f, brick);
        for (int w = 0; w < 5; ++w) {
            const float wxp = cx - 26 + w * 13.0f;
            D2D1_COLOR_F wc = night > 0.3f ? rgba(0xFFD98A, 0.9f) : rgba(0x2A1A16, 0.7f);
            canvas_.fill_rrect(Rect{wxp, by - 18, wxp + 6, by - 8}, 2.0f, wc);
        }
    }
    canvas_.pop_layer();

    // Mango emblem overlapping the ring's left.
    {
        const float mx = cx - ring_r - 6.0f, my = ring_cy + 6.0f;
        canvas_.fill_glow(mx, my, 20.0f, 20.0f, rgba(0xFFC15A, 0.35f), rgba(0xFFC15A, 0.0f));
        canvas_.fill_circle(mx, my, 15.0f, rgba(0xF5A623));
        canvas_.fill_circle(mx - 4.0f, my - 4.0f, 6.0f, rgba(0xFFD98A, 0.7f));
        canvas_.fill_circle(mx + 5.0f, my + 5.0f, 5.0f, rgba(0xE07B39, 0.6f));
        canvas_.fill_rrect(Rect{mx - 12, my - 22, mx + 2, my - 12}, 4.0f, rgba(0x2E7D4F));
        canvas_.fill_rrect(Rect{mx - 2, my - 24, mx + 12, my - 14}, 4.0f, rgba(0x3B9463));
    }

    // "WELCOME TO" plate.
    {
        Rect plate{cx - 92, ring_cy + ring_r - 6, cx + 92, ring_cy + ring_r + 22};
        canvas_.fill_rrect(plate, 6.0f, rgba(0x101A33, 0.95f));
        canvas_.stroke_rrect(plate, 6.0f, rgba(0xEFA22E, 0.9f), 1.6f);
        text_v(canvas_, "\xE2\x98\x85  W E L C O M E   T O  \xE2\x98\x85", plate.l, plate.cy(), plate.w(), 12.0f, 700,
               "Segoe UI", rgba(0xFFD98A), Align::Center);
    }

    // Big metallic RAJSHAHI title.
    {
        const float ty = ring_cy + ring_r + 52.0f;
        TextStyle ts = mk(40.0f, 800, "Segoe UI");
        ts.align = Align::Center;
        const std::string title = "RAJSHAHI";
        const float twd = canvas_.measure_text_width(title, ts);
        canvas_.draw_text(title, cx - twd / 2, ty + 2.5f, twd + 4, ts, rgba(0x0A1020, 0.85f));
        canvas_.draw_text(title, cx - twd / 2, ty, twd + 4, ts, rgba(0xF2F6FB));
        canvas_.draw_text(title, cx - twd / 2, ty - 1.0f, twd + 4, ts, rgba(0xFFFFFF, 0.55f));
        // Gold swoosh: a shallow smile hugging the title's baseline.
        const float R = twd * 1.1f;
        canvas_.draw_arc(cx, ty + 58.0f - R, R, 60.0f, 60.0f, rgba(0xEFA22E, 0.9f), 3.0f);
        canvas_.draw_arc(cx, ty + 62.0f - R, R, 66.0f, 48.0f, rgba(0xFFD98A, 0.5f), 1.5f);
    }

    // Subtitle.
    {
        const float sy = ring_cy + ring_r + 122.0f;
        text_v(canvas_, "A   N E W   E X P E R I E N C E   B E G I N S", cx - 150, sy, 300.0f, 11.0f, 600, "Segoe UI",
               rgba(0xE8EEF6), Align::Center);
        canvas_.draw_line(cx - 190, sy, cx - 158, sy, rgba(0xE8EEF6, 0.6f), 1.0f);
        canvas_.draw_line(cx + 158, sy, cx + 190, sy, rgba(0xE8EEF6, 0.6f), 1.0f);
    }

    // Loading bar.
    {
        const float p = clampf(static_cast<float>((now_ - splash_start_) / kSplashHoldSec), 0.0f, 1.0f);
        Rect bar{cx - 110, H_ - 62.0f, cx + 70, H_ - 48.0f};
        canvas_.fill_rrect(bar, 7.0f, rgba(0x0A1020, 0.8f));
        canvas_.stroke_rrect(bar, 7.0f, rgba(0x7FB4FF, 0.5f), 1.2f);
        Rect fill{bar.l + 2, bar.t + 2, bar.l + 2 + (bar.w() - 4) * p, bar.b - 2};
        if (fill.w() > 2.0f) canvas_.fill_rrect_hgrad(fill, 5.0f, rgba(0x22D3EE), rgba(0xD24BFF));
        const float sh = std::fmod(t * 0.6f, 1.0f);
        canvas_.fill_glow(bar.l + bar.w() * sh, bar.cy(), 14.0f, 6.0f, rgba(0xFFFFFF, 0.5f), rgba(0xFFFFFF, 0.0f));
        text_v(canvas_, "Loading…", bar.r + 10, bar.cy(), 80.0f, 11.0f, 600, "Segoe UI", rgba(0xE8EEF6));
    }

    // Live status line: place, local time, sunrise, temperature, condition.
    {
        char buf[160];
        const int hi = static_cast<int>(hh);
        const int mi = static_cast<int>((hh - hi) * 60);
        const int sri = static_cast<int>(sun.sunrise_hour);
        const int srm = static_cast<int>((sun.sunrise_hour - sri) * 60);
        std::snprintf(buf, sizeof(buf), "Rajshahi · %02d:%02d · Sunrise %02d:%02d · %.0f°C · %s · %s", hi, mi, sri, srm,
                      wx.temp_c, wx.label.c_str(), ffg::weather_source_text().c_str());
        text_v(canvas_, buf, 0, H_ - 26.0f, W_, 10.0f, 400, "Segoe UI", rgba(0xBFD0E0, 0.9f), Align::Center);
    }
}

}  // namespace ui
