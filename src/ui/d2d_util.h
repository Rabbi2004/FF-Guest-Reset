// Direct2D / DirectWrite drawing helpers for the custom-drawn modern UI.
#pragma once

#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <cstdint>
#include <cmath>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/util.h"

namespace ui {

using Microsoft::WRL::ComPtr;

struct Rect {
    float l = 0, t = 0, r = 0, b = 0;
    float w() const { return r - l; }
    float h() const { return b - t; }
    float cx() const { return (l + r) * 0.5f; }
    float cy() const { return (t + b) * 0.5f; }
    bool contains(float x, float y) const { return x >= l && x < r && y >= t && y < b; }
    bool valid() const { return r > l && b > t; }
    Rect inset(float dx, float dy) const { return {l + dx, t + dy, r - dx, b - dy}; }
    Rect inset(float d) const { return inset(d, d); }
    Rect inset_l(float dx) const { return {l + dx, t, r, b}; }
    Rect inset_r(float dx) const { return {l, t, r - dx, b}; }
    Rect inset_t(float dy) const { return {l, t + dy, r, b}; }
    Rect inset_b(float dy) const { return {l, t, r, b - dy}; }
    Rect offset(float dx, float dy) const { return {l + dx, t + dy, r + dx, b + dy}; }
    Rect centered_in(const Rect& o) const {
        float ww = w(), hh = h();
        return {o.cx() - ww * 0.5f, o.cy() - hh * 0.5f, o.cx() + ww * 0.5f, o.cy() + hh * 0.5f};
    }
    D2D1_RECT_F d2d() const { return D2D1::RectF(l, t, r, b); }
    D2D1_POINT_2F tl() const { return D2D1::Point2F(l, t); }
};

inline D2D1_COLOR_F rgba(uint32_t rgb, float alpha = 1.0f) {
    return D2D1::ColorF(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
                        static_cast<float>(rgb & 0xFF) / 255.0f, alpha);
}

inline D2D1_COLOR_F fade(const D2D1_COLOR_F& c, float alpha_mul) {
    return D2D1::ColorF(c.r, c.g, c.b, c.a * alpha_mul);
}

inline D2D1_COLOR_F mix(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float t) {
    return D2D1::ColorF(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t,
                        a.a + (b.a - a.a) * t);
}

// Smooth exponential approach helper.
inline void approach(float& v, float target, float dt, float speed = 14.0f) {
    float k = 1.0f - std::exp(-speed * dt);
    v += (target - v) * k;
    if (std::fabs(target - v) < 0.001f) v = target;
}

inline float ease_out_cubic(float t) {
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    float u = 1 - t;
    return 1 - u * u * u;
}
inline float ease_in_out(float t) {
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    return t * t * (3 - 2 * t);
}

enum class Align { Left, Center, Right };

struct TextStyle {
    float size = 12.0f;
    int weight = 400;  // 400 regular, 600 semibold, 700 bold, 800 extrabold
    std::string family = "Segoe UI";
    Align align = Align::Left;
    bool wrap = false;
    bool ellipsis = false;
    float line_height = 0.0f;
};

// Palette used across the app — neutral graphite with one amber brand accent.
namespace col {
inline constexpr uint32_t kBg0 = 0x0C0E12;
inline constexpr uint32_t kBg1 = 0x12151A;
inline constexpr uint32_t kSurface = 0x171B21;
inline constexpr uint32_t kSurfaceHi = 0x1E232B;
inline constexpr uint32_t kCardTop = 0x181C23;
inline constexpr uint32_t kCardBottom = 0x151920;
inline constexpr uint32_t kBorder = 0x2A3039;
inline constexpr uint32_t kBorderSoft = 0x20252D;
inline constexpr uint32_t kBorderHi = 0x3B4452;
inline constexpr uint32_t kText = 0xECEFF3;
inline constexpr uint32_t kTextSoft = 0xC3CAD4;
inline constexpr uint32_t kMuted = 0x8A93A1;
inline constexpr uint32_t kDim = 0x5F6876;
inline constexpr uint32_t kGold = 0xEFA22E;
inline constexpr uint32_t kGoldHi = 0xFFC15A;
inline constexpr uint32_t kGoldLo = 0xD98A14;
inline constexpr uint32_t kRed = 0xE5533D;
inline constexpr uint32_t kRedHi = 0xF07A66;
inline constexpr uint32_t kRedLo = 0xC9422E;
inline constexpr uint32_t kGreen = 0x3DB883;
inline constexpr uint32_t kGreenHi = 0x5ED3A0;
inline constexpr uint32_t kAmber = 0xE0A33A;
inline constexpr uint32_t kError = 0xE5484D;
inline constexpr uint32_t kBlue = 0x5A9CF8;
inline constexpr uint32_t kBlueHi = 0x7FB4FF;
inline constexpr uint32_t kAccent = 0x5A9CF8;
inline constexpr uint32_t kAccentLo = 0x3F7FE0;
inline constexpr uint32_t kIconBlue = 0x7FB4FF;
}  // namespace col

class Canvas {
public:
    bool create_factories();
    bool create_target(HWND hwnd, UINT width, UINT height, float dpi);
    void resize(UINT width, UINT height);
    void set_dpi(float dpi);
    void discard_target();
    bool has_target() const { return rt_ != nullptr; }

    ID2D1HwndRenderTarget* rt() const { return rt_.Get(); }
    ID2D1Factory* factory() const { return factory_.Get(); }

    void begin(const D2D1_COLOR_F& clear);
    void end();

    // Primitives -----------------------------------------------------------
    void fill_rect(const Rect& rc, const D2D1_COLOR_F& c);
    void fill_rrect(const Rect& rc, float radius, const D2D1_COLOR_F& c);
    void fill_rrect_vgrad(const Rect& rc, float radius, const D2D1_COLOR_F& top, const D2D1_COLOR_F& bottom);
    void fill_rrect_hgrad(const Rect& rc, float radius, const D2D1_COLOR_F& left, const D2D1_COLOR_F& right);
    void fill_rrect_diag(const Rect& rc, float radius, const D2D1_COLOR_F& tl, const D2D1_COLOR_F& br);
    void stroke_rrect(const Rect& rc, float radius, const D2D1_COLOR_F& c, float width = 1.0f);
    void fill_circle(float cx, float cy, float radius, const D2D1_COLOR_F& c);
    void stroke_circle(float cx, float cy, float radius, const D2D1_COLOR_F& c, float width = 1.0f);
    void draw_line(float x1, float y1, float x2, float y2, const D2D1_COLOR_F& c, float width = 1.0f);
    void draw_arc(float cx, float cy, float radius, float start_deg, float sweep_deg, const D2D1_COLOR_F& c,
                  float width = 2.0f);
    void fill_glow(float cx, float cy, float rx, float ry, const D2D1_COLOR_F& inner, const D2D1_COLOR_F& outer);
    void fill_bolt(const Rect& box, const D2D1_COLOR_F& c);

    // Clipping / layers ----------------------------------------------------
    void push_axis_clip(const Rect& rc);
    void pop_axis_clip();
    void push_round_clip(const Rect& rc, float radius);
    // Layer with rounded clipping and group opacity (used for modal fades).
    void push_layer(const Rect& rc, float radius, float opacity);
    void pop_layer();

    // Text -----------------------------------------------------------------
    void draw_text(const std::string& utf8, const Rect& rc, const TextStyle& style, const D2D1_COLOR_F& color);
    void draw_text(const std::string& utf8, float x, float y, float width, const TextStyle& style,
                   const D2D1_COLOR_F& color);
    // Wrapped text starting at (x, y) with given width; returns height consumed.  If max_height > 0, clips.
    float draw_wrapped(const std::string& utf8, float x, float y, float width, float max_height, const TextStyle& style,
                       const D2D1_COLOR_F& color, bool clip = true);
    float measure_wrapped(const std::string& utf8, float width, const TextStyle& style);
    float measure_text_width(const std::string& utf8, const TextStyle& style);
    // Caret x offset inside a single-line text (for the URL input).
    float caret_x(const std::string& utf8, size_t byte_index, float max_width, const TextStyle& style,
                  float* scroll_x = nullptr);
    size_t hit_text_index(const std::string& utf8, float rel_x, const TextStyle& style, float max_width,
                          float scroll_x = 0.0f);
    void draw_glyph(const wchar_t* glyph, const Rect& box, const D2D1_COLOR_F& color, float size,
                    float alpha = 1.0f);
    void draw_spinner(float cx, float cy, float radius, float angle_deg, const D2D1_COLOR_F& track,
                      const D2D1_COLOR_F& head, float width = 2.4f);

    // Images -----------------------------------------------------------------
    // Draws a PNG embedded as an RCDATA resource (id = resource id), scaled to
    // fit `box` while preserving its aspect ratio.  Returns false when the
    // resource is not compiled into the EXE (the caller draws a fallback).
    bool draw_png_resource(int res_id, const Rect& box, float radius = 0.0f, float opacity = 1.0f);
    // Like draw_png_resource but scales to COVER `box` (fills it, cropping the
    // overflow) — used for full-bleed backdrop art such as the splash.
    bool draw_png_cover(int res_id, const Rect& box, float opacity = 1.0f);
    // Pixel size of an embedded PNG resource (false when not compiled in).
    bool png_resource_size(int res_id, D2D1_SIZE_F& out);

private:
    ComPtr<IDWriteTextFormat> get_format(const TextStyle& style);
    ComPtr<IDWriteTextLayout> make_layout(const std::string& utf8, const TextStyle& style, float width, float height,
                                          bool apply_ellipsis = true);
    ID2D1SolidColorBrush* solid(const D2D1_COLOR_F& c);
    ID2D1Bitmap* png_bitmap(int res_id);
    void clear_brush_cache();
    void clear_bitmap_cache();

    ComPtr<ID2D1Factory> factory_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> scratch_;
    ComPtr<ID2D1StrokeStyle> round_stroke_;
    ComPtr<ID2D1PathGeometry> bolt_;

    std::unordered_map<uint32_t, ComPtr<ID2D1SolidColorBrush>> brushes_;
    std::unordered_map<int, ComPtr<ID2D1Bitmap>> bitmaps_;
    std::unordered_map<int, bool> bitmap_missing_;
    std::unordered_map<std::string, ComPtr<IDWriteTextFormat>> formats_;
    std::vector<ComPtr<IDWriteInlineObject>> ellipsis_signs_;
    std::unordered_map<std::string, float> width_cache_;
};

}  // namespace ui
