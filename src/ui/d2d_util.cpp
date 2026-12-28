#include "ui/d2d_util.h"

#include <windows.h>
#include <shlwapi.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>

using Microsoft::WRL::ComPtr;

namespace ui {

using ffg::utf8_to_wide;
using ffg::wide_to_utf8;

namespace {
constexpr float kPi = 3.14159265358979323846f;

D2D1_POINT_2F pt_on_circle(float cx, float cy, float r, float deg) {
    float a = deg * kPi / 180.0f;
    return D2D1::Point2F(cx + std::cos(a) * r, cy + std::sin(a) * r);
}
}  // namespace

// ============================================================================
// Lifecycle
// ============================================================================
bool Canvas::create_factories() {
    if (factory_ && dwrite_) return true;
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                                   reinterpret_cast<void**>(factory_.GetAddressOf()));
    if (FAILED(hr)) return false;
    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                             reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()));
    if (FAILED(hr)) return false;

    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, 10.0f,
        D2D1_DASH_STYLE_SOLID, 0.0f);
    factory_->CreateStrokeStyle(&sp, nullptr, 0, &round_stroke_);

    // Lightning bolt geometry in a 100 x 100 unit box.
    const D2D1_POINT_2F pts[] = {
        {60.0f, 2.0f},  {22.0f, 56.0f}, {47.0f, 56.0f}, {38.0f, 98.0f},
        {80.0f, 42.0f}, {54.0f, 42.0f}, {70.0f, 2.0f},
    };
    if (SUCCEEDED(factory_->CreatePathGeometry(&bolt_))) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(bolt_->Open(&sink))) {
            sink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLines(pts + 1, 6);
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
        }
    }
    return true;
}

bool Canvas::create_target(HWND hwnd, UINT width, UINT height, float dpi) {
    if (!create_factories()) return false;
    if (width == 0 || height == 0) return false;
    if (rt_) {
        rt_.Reset();
        clear_brush_cache();
        clear_bitmap_cache();
    }
    D2D1_RENDER_TARGET_PROPERTIES rp = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), dpi, dpi,
        D2D1_RENDER_TARGET_USAGE_NONE, D2D1_FEATURE_LEVEL_DEFAULT);
    D2D1_HWND_RENDER_TARGET_PROPERTIES hp =
        D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU(width, height), D2D1_PRESENT_OPTIONS_NONE);
    ComPtr<ID2D1HwndRenderTarget> rt;
    if (FAILED(factory_->CreateHwndRenderTarget(&rp, &hp, &rt))) return false;
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt_ = rt;
    return true;
}

void Canvas::resize(UINT width, UINT height) {
    if (rt_ && width > 0 && height > 0) rt_->Resize(D2D1::SizeU(width, height));
}

void Canvas::set_dpi(float dpi) {
    if (rt_) rt_->SetDpi(dpi, dpi);
}

void Canvas::discard_target() {
    rt_.Reset();
    clear_brush_cache();
    clear_bitmap_cache();
}

void Canvas::begin(const D2D1_COLOR_F& clear) {
    if (!rt_) return;
    rt_->BeginDraw();
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    rt_->Clear(clear);
}

void Canvas::end() {
    if (!rt_) return;
    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        discard_target();
    }
}

void Canvas::clear_brush_cache() {
    brushes_.clear();
    scratch_.Reset();
}

void Canvas::clear_bitmap_cache() {
    bitmaps_.clear();
    bitmap_missing_.clear();
}

ID2D1SolidColorBrush* Canvas::solid(const D2D1_COLOR_F& c) {
    if (!rt_) return nullptr;
    auto clamp8 = [](float v) -> uint32_t {
        int i = static_cast<int>(v * 255.0f + 0.5f);
        if (i < 0) i = 0;
        if (i > 255) i = 255;
        return static_cast<uint32_t>(i);
    };
    uint32_t key = (clamp8(c.r) << 24) | (clamp8(c.g) << 16) | (clamp8(c.b) << 8) | clamp8(c.a);
    auto it = brushes_.find(key);
    if (it != brushes_.end()) return it->second.Get();
    ComPtr<ID2D1SolidColorBrush> b;
    if (FAILED(rt_->CreateSolidColorBrush(c, &b))) return nullptr;
    ID2D1SolidColorBrush* raw = b.Get();
    brushes_.emplace(key, std::move(b));
    return raw;
}

// ============================================================================
// Primitives
// ============================================================================
void Canvas::fill_rect(const Rect& rc, const D2D1_COLOR_F& c) {
    if (!rt_ || !rc.valid() || c.a <= 0.0f) return;
    rt_->FillRectangle(rc.d2d(), solid(c));
}

void Canvas::fill_rrect(const Rect& rc, float radius, const D2D1_COLOR_F& c) {
    if (!rt_ || !rc.valid() || c.a <= 0.0f) return;
    float r = std::min(radius, std::min(rc.w(), rc.h()) * 0.5f);
    if (r <= 0.01f) {
        rt_->FillRectangle(rc.d2d(), solid(c));
        return;
    }
    rt_->FillRoundedRectangle(D2D1::RoundedRect(rc.d2d(), r, r), solid(c));
}

void Canvas::fill_rrect_vgrad(const Rect& rc, float radius, const D2D1_COLOR_F& top, const D2D1_COLOR_F& bottom) {
    if (!rt_ || !rc.valid()) return;
    D2D1_GRADIENT_STOP stops[2] = {{0.0f, top}, {1.0f, bottom}};
    ComPtr<ID2D1GradientStopCollection> sc;
    if (FAILED(rt_->CreateGradientStopCollection(stops, 2, &sc))) return;
    D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES gp =
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(rc.l, rc.t), D2D1::Point2F(rc.l, rc.b));
    ComPtr<ID2D1LinearGradientBrush> brush;
    if (FAILED(rt_->CreateLinearGradientBrush(gp, sc.Get(), brush.GetAddressOf()))) return;
    float r = std::min(radius, std::min(rc.w(), rc.h()) * 0.5f);
    if (r <= 0.01f) {
        rt_->FillRectangle(rc.d2d(), brush.Get());
    } else {
        rt_->FillRoundedRectangle(D2D1::RoundedRect(rc.d2d(), r, r), brush.Get());
    }
}

void Canvas::fill_rrect_hgrad(const Rect& rc, float radius, const D2D1_COLOR_F& left, const D2D1_COLOR_F& right) {
    if (!rt_ || !rc.valid()) return;
    D2D1_GRADIENT_STOP stops[2] = {{0.0f, left}, {1.0f, right}};
    ComPtr<ID2D1GradientStopCollection> sc;
    if (FAILED(rt_->CreateGradientStopCollection(stops, 2, &sc))) return;
    D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES gp =
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(rc.l, rc.t), D2D1::Point2F(rc.r, rc.t));
    ComPtr<ID2D1LinearGradientBrush> brush;
    if (FAILED(rt_->CreateLinearGradientBrush(gp, sc.Get(), brush.GetAddressOf()))) return;
    float r = std::min(radius, std::min(rc.w(), rc.h()) * 0.5f);
    if (r <= 0.01f) {
        rt_->FillRectangle(rc.d2d(), brush.Get());
    } else {
        rt_->FillRoundedRectangle(D2D1::RoundedRect(rc.d2d(), r, r), brush.Get());
    }
}

void Canvas::fill_rrect_diag(const Rect& rc, float radius, const D2D1_COLOR_F& tl, const D2D1_COLOR_F& br) {
    if (!rt_ || !rc.valid()) return;
    D2D1_GRADIENT_STOP stops[2] = {{0.0f, tl}, {1.0f, br}};
    ComPtr<ID2D1GradientStopCollection> sc;
    if (FAILED(rt_->CreateGradientStopCollection(stops, 2, &sc))) return;
    D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES gp =
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(rc.l, rc.t), D2D1::Point2F(rc.r, rc.b));
    ComPtr<ID2D1LinearGradientBrush> brush;
    if (FAILED(rt_->CreateLinearGradientBrush(gp, sc.Get(), brush.GetAddressOf()))) return;
    float r = std::min(radius, std::min(rc.w(), rc.h()) * 0.5f);
    if (r <= 0.01f) {
        rt_->FillRectangle(rc.d2d(), brush.Get());
    } else {
        rt_->FillRoundedRectangle(D2D1::RoundedRect(rc.d2d(), r, r), brush.Get());
    }
}

void Canvas::stroke_rrect(const Rect& rc, float radius, const D2D1_COLOR_F& c, float width) {
    if (!rt_ || !rc.valid() || c.a <= 0.0f) return;
    float r = std::min(radius, std::min(rc.w(), rc.h()) * 0.5f);
    D2D1_RECT_F rect = D2D1::RectF(rc.l + width * 0.5f, rc.t + width * 0.5f, rc.r - width * 0.5f, rc.b - width * 0.5f);
    if (rect.right <= rect.left || rect.bottom <= rect.top) return;
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(rect, std::max(0.0f, r - width * 0.5f), std::max(0.0f, r - width * 0.5f)),
                              solid(c), width);
}

void Canvas::fill_circle(float cx, float cy, float radius, const D2D1_COLOR_F& c) {
    if (!rt_ || radius <= 0.0f || c.a <= 0.0f) return;
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), solid(c));
}

void Canvas::stroke_circle(float cx, float cy, float radius, const D2D1_COLOR_F& c, float width) {
    if (!rt_ || radius <= 0.0f || c.a <= 0.0f) return;
    rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), solid(c), width);
}

void Canvas::draw_line(float x1, float y1, float x2, float y2, const D2D1_COLOR_F& c, float width) {
    if (!rt_ || c.a <= 0.0f) return;
    rt_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), solid(c), width, round_stroke_.Get());
}

void Canvas::draw_arc(float cx, float cy, float radius, float start_deg, float sweep_deg, const D2D1_COLOR_F& c,
                      float width) {
    if (!rt_ || c.a <= 0.0f || radius <= 0.0f || std::fabs(sweep_deg) < 0.01f) return;
    ComPtr<ID2D1PathGeometry> geo;
    if (FAILED(factory_->CreatePathGeometry(&geo))) return;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink))) return;
    D2D1_POINT_2F p0 = pt_on_circle(cx, cy, radius, start_deg);
    D2D1_POINT_2F p1 = pt_on_circle(cx, cy, radius, start_deg + sweep_deg);
    sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
    D2D1_ARC_SEGMENT arc{};
    arc.point = p1;
    arc.size = D2D1::SizeF(radius, radius);
    arc.rotationAngle = 0.0f;
    arc.sweepDirection = sweep_deg >= 0.0f ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE;
    arc.arcSize = std::fabs(sweep_deg) > 180.0f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL;
    sink->AddArc(&arc);
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    rt_->DrawGeometry(geo.Get(), solid(c), width, round_stroke_.Get());
}

void Canvas::fill_glow(float cx, float cy, float rx, float ry, const D2D1_COLOR_F& inner, const D2D1_COLOR_F& outer) {
    if (!rt_ || rx <= 0.0f || ry <= 0.0f) return;
    D2D1_GRADIENT_STOP stops[2] = {{0.0f, inner}, {1.0f, outer}};
    ComPtr<ID2D1GradientStopCollection> sc;
    if (FAILED(rt_->CreateGradientStopCollection(stops, 2, &sc))) return;
    D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES gp = D2D1::RadialGradientBrushProperties(
        D2D1::Point2F(cx, cy), D2D1::Point2F(0.0f, 0.0f), rx, ry);
    ComPtr<ID2D1RadialGradientBrush> brush;
    if (FAILED(rt_->CreateRadialGradientBrush(gp, sc.Get(), brush.GetAddressOf()))) return;
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), brush.Get());
}

void Canvas::fill_bolt(const Rect& box, const D2D1_COLOR_F& c) {
    if (!rt_ || !bolt_ || c.a <= 0.0f) return;
    D2D1_MATRIX_3X2_F old;
    rt_->GetTransform(&old);
    D2D1_MATRIX_3X2_F m = D2D1::Matrix3x2F::Scale(box.w() / 100.0f, box.h() / 100.0f) *
                         D2D1::Matrix3x2F::Translation(box.l, box.t);
    rt_->SetTransform(m * old);
    rt_->FillGeometry(bolt_.Get(), solid(c));
    rt_->SetTransform(old);
}

// ============================================================================
// Clipping / layers
// ============================================================================
void Canvas::push_axis_clip(const Rect& rc) {
    if (!rt_) return;
    rt_->PushAxisAlignedClip(rc.d2d(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
}

void Canvas::pop_axis_clip() {
    if (rt_) rt_->PopAxisAlignedClip();
}

void Canvas::push_round_clip(const Rect& rc, float radius) {
    if (!rt_ || !factory_) return;
    float r = std::min(radius, std::min(rc.w(), rc.h()) * 0.5f);
    ComPtr<ID2D1RoundedRectangleGeometry> geo;
    if (FAILED(factory_->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rc.d2d(), r, r), &geo))) {
        rt_->PushAxisAlignedClip(rc.d2d(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        return;
    }
    D2D1_LAYER_PARAMETERS params = D2D1::LayerParameters(
        D2D1::InfiniteRect(), geo.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), 1.0f, nullptr,
        D2D1_LAYER_OPTIONS_NONE);
    rt_->PushLayer(&params, nullptr);
}

void Canvas::push_layer(const Rect& rc, float radius, float opacity) {
    if (!rt_ || !factory_) return;
    D2D1_LAYER_PARAMETERS params = D2D1::LayerParameters();
    params.contentBounds = D2D1::InfiniteRect();
    params.opacity = opacity;
    ComPtr<ID2D1RoundedRectangleGeometry> geo;
    float r = radius > 0.0f ? std::min(radius, std::min(rc.w(), rc.h()) * 0.5f) : 0.0f;
    if (radius > 0.0f) {
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rc.d2d(), r, r);
        if (SUCCEEDED(factory_->CreateRoundedRectangleGeometry(rr, &geo))) params.geometricMask = geo.Get();
    } else if (rc.valid()) {
        ComPtr<ID2D1RectangleGeometry> rect_geo;
        D2D1_RECT_F rf = rc.d2d();
        if (SUCCEEDED(factory_->CreateRectangleGeometry(rf, rect_geo.GetAddressOf()))) {
            params.geometricMask = rect_geo.Get();
            rt_->PushLayer(&params, nullptr);
            return;
        }
    }
    params.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
    params.maskTransform = D2D1::IdentityMatrix();
    rt_->PushLayer(&params, nullptr);
}

void Canvas::pop_layer() {
    if (rt_) rt_->PopLayer();
}

// ============================================================================
// Text
// ============================================================================
ComPtr<IDWriteTextFormat> Canvas::get_format(const TextStyle& style) {
    std::string key = style.family + "|" + std::to_string(static_cast<int>(style.size * 4.0f)) + "|" +
                      std::to_string(style.weight) + "|" + std::to_string(static_cast<int>(style.align)) + "|" +
                      std::to_string(style.wrap ? 1 : 0) + "|" + std::to_string(static_cast<int>(style.line_height * 4.0f));
    auto it = formats_.find(key);
    if (it != formats_.end()) return it->second;

    ComPtr<IDWriteTextFormat> fmt;
    HRESULT hr = dwrite_->CreateTextFormat(utf8_to_wide(style.family).c_str(), nullptr,
                                           static_cast<DWRITE_FONT_WEIGHT>(style.weight), DWRITE_FONT_STYLE_NORMAL,
                                           DWRITE_FONT_STRETCH_NORMAL, style.size, L"en-us", &fmt);
    if (FAILED(hr)) return nullptr;
    switch (style.align) {
        case Align::Left: fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); break;
        case Align::Center: fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); break;
        case Align::Right: fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING); break;
    }
    if (style.family == "Segoe MDL2 Assets") {
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    }
    if (style.line_height > 0.0f) {
        fmt->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, style.line_height, style.line_height * 0.8f);
    }
    if (style.wrap) {
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    } else {
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        ComPtr<IDWriteInlineObject> sign;
        if (SUCCEEDED(dwrite_->CreateEllipsisTrimmingSign(fmt.Get(), &sign))) {
            fmt->SetTrimming(&trimming, sign.Get());
        }
    }
    formats_.emplace(key, fmt);
    return fmt;
}

ComPtr<IDWriteTextLayout> Canvas::make_layout(const std::string& utf8, const TextStyle& style, float width,
                                               float height, bool apply_ellipsis) {
    ComPtr<IDWriteTextLayout> layout;
    auto fmt = get_format(style);
    if (!fmt) return layout;
    std::wstring w = utf8_to_wide(utf8);
    dwrite_->CreateTextLayout(w.c_str(), static_cast<UINT32>(w.size()), fmt.Get(), std::max(width, 1.0f),
                              std::max(height, 1.0f), &layout);
    if (layout && !apply_ellipsis && !style.wrap) {
        DWRITE_TRIMMING none{DWRITE_TRIMMING_GRANULARITY_NONE, 0, 0};
        layout->SetTrimming(&none, nullptr);
    }
    return layout;
}

void Canvas::draw_text(const std::string& utf8, const Rect& rc, const TextStyle& style, const D2D1_COLOR_F& color) {
    if (!rt_ || utf8.empty() || color.a <= 0.0f) return;
    if (style.wrap) {
        auto layout = make_layout(utf8, style, rc.w(), 1.0e6f, false);
        if (layout) rt_->DrawTextLayout(rc.tl(), layout.Get(), solid(color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    } else {
        auto layout = make_layout(utf8, style, rc.w(), std::max(rc.h(), 1.0f) + 1000.0f, true);
        if (layout) rt_->DrawTextLayout(rc.tl(), layout.Get(), solid(color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
}

void Canvas::draw_text(const std::string& utf8, float x, float y, float width, const TextStyle& style,
                       const D2D1_COLOR_F& color) {
    draw_text(utf8, Rect{x, y, x + width, y + 1000.0f}, style, color);
}

float Canvas::draw_wrapped(const std::string& utf8, float x, float y, float width, float max_height,
                           const TextStyle& style, const D2D1_COLOR_F& color, bool clip) {
    if (!rt_ || utf8.empty()) return 0.0f;
    TextStyle st = style;
    st.wrap = true;
    auto layout = make_layout(utf8, st, width, 1.0e6f, false);
    if (!layout) return 0.0f;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    float h = m.height;
    bool need_clip = clip && max_height > 0.0f && h > max_height + 0.5f;
    if (max_height > 0.0f && clip) {
        // Restrict drawing to the requested height so long notes never overflow.
        Rect clip_rc{x, y, x + width, y + max_height};
        push_axis_clip(clip_rc);
        rt_->DrawTextLayout(D2D1::Point2F(x, y), layout.Get(), solid(color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        pop_axis_clip();
    } else {
        rt_->DrawTextLayout(D2D1::Point2F(x, y), layout.Get(), solid(color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    (void)need_clip;
    return h;
}

float Canvas::measure_wrapped(const std::string& utf8, float width, const TextStyle& style) {
    if (utf8.empty()) return 0.0f;
    TextStyle st = style;
    st.wrap = true;
    auto layout = make_layout(utf8, st, width, 1.0e6f, false);
    if (!layout) return 0.0f;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    return m.height;
}

float Canvas::measure_text_width(const std::string& utf8, const TextStyle& style) {
    if (utf8.empty()) return 0.0f;
    std::string key = style.family + "|" + std::to_string(style.size) + "|" + std::to_string(style.weight) + "|" + utf8;
    auto it = width_cache_.find(key);
    if (it != width_cache_.end()) return it->second;
    TextStyle st = style;
    st.wrap = false;
    auto layout = make_layout(utf8, st, 1.0e6f, 1.0e6f, false);
    if (!layout) return 0.0f;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    float w = m.widthIncludingTrailingWhitespace;
    if (width_cache_.size() > 6000) width_cache_.clear();
    width_cache_.emplace(std::move(key), w);
    return w;
}

float Canvas::caret_x(const std::string& utf8, size_t byte_index, float max_width, const TextStyle& style,
                      float* scroll_x) {
    if (byte_index > utf8.size()) byte_index = utf8.size();
    TextStyle st = style;
    st.wrap = false;
    auto layout_width = [&](const std::string& text) -> float {
        if (text.empty()) return 0.0f;
        auto layout = make_layout(text, st, 1.0e6f, 1.0e6f, false);
        if (!layout) return 0.0f;
        DWRITE_TEXT_METRICS m{};
        layout->GetMetrics(&m);
        return m.widthIncludingTrailingWhitespace;
    };
    float caret = layout_width(utf8.substr(0, byte_index));
    float full = layout_width(utf8);
    float scroll = scroll_x ? *scroll_x : 0.0f;
    float margin = 4.0f;
    if (full <= max_width - margin * 2.0f) {
        scroll = 0.0f;
    } else {
        float max_scroll = std::max(0.0f, full - (max_width - margin) + 2.0f);
        if (caret - scroll > max_width - margin) scroll = caret - (max_width - margin);
        if (caret - scroll < margin) scroll = caret - margin;
        if (scroll < 0.0f) scroll = 0.0f;
        if (scroll > max_scroll) scroll = max_scroll;
    }
    if (scroll_x) *scroll_x = scroll;
    return caret - scroll;
}

size_t Canvas::hit_text_index(const std::string& utf8, float rel_x, const TextStyle& style, float max_width,
                              float scroll_x) {
    (void)max_width;
    TextStyle st = style;
    st.wrap = false;
    auto layout = make_layout(utf8, st, 1.0e6f, 1.0e6f, false);
    if (!layout) return 0;
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS m{};
    layout->HitTestPoint(rel_x + scroll_x, style.size * 0.7f, &trailing, &inside, &m);
    UINT32 pos = m.textPosition + (trailing ? m.length : 0);
    std::wstring w = utf8_to_wide(utf8);
    if (pos > w.size()) pos = static_cast<UINT32>(w.size());
    // Convert UTF-16 index to UTF-8 byte index.
    std::wstring prefix = w.substr(0, pos);
    std::string u8 = wide_to_utf8(prefix);
    return std::min(u8.size(), utf8.size());
}

void Canvas::draw_glyph(const wchar_t* glyph, const Rect& box, const D2D1_COLOR_F& color, float size, float alpha) {
    if (!rt_ || !glyph || !*glyph) return;
    TextStyle st;
    st.family = "Segoe MDL2 Assets";
    st.size = size;
    st.weight = 400;
    st.align = Align::Center;
    std::string text = wide_to_utf8(glyph);
    auto layout = make_layout(text, st, box.w(), box.h(), false);
    if (!layout) return;
    D2D1_COLOR_F c = color;
    c.a *= alpha;
    rt_->DrawTextLayout(box.tl(), layout.Get(), solid(c), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void Canvas::draw_spinner(float cx, float cy, float radius, float angle_deg, const D2D1_COLOR_F& track,
                          const D2D1_COLOR_F& head, float width) {
    stroke_circle(cx, cy, radius, track, width);
    draw_arc(cx, cy, radius, angle_deg, 86.0f, head, width);
    D2D1_COLOR_F tail = head;
    tail.a *= 0.45f;
    draw_arc(cx, cy, radius, angle_deg - 52.0f, 52.0f, tail, width);
}

// ============================================================================
// Images (RCDATA PNG resources decoded with WIC)
// ============================================================================
ID2D1Bitmap* Canvas::png_bitmap(int res_id) {
    if (!rt_) return nullptr;
    auto it = bitmaps_.find(res_id);
    if (it != bitmaps_.end()) return it->second.Get();
    if (bitmap_missing_.count(res_id)) return nullptr;

    auto miss = [&]() -> ID2D1Bitmap* {
        bitmap_missing_[res_id] = true;
        return nullptr;
    };

    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(res_id), RT_RCDATA);
    if (!res) return miss();
    const DWORD size = SizeofResource(nullptr, res);
    HGLOBAL handle = LoadResource(nullptr, res);
    const void* data = handle ? LockResource(handle) : nullptr;
    if (!data || size == 0) return miss();

    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
        return miss();
    }
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(static_cast<const BYTE*>(data), size));
    if (!stream) return miss();

    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec))) {
        return miss();
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame))) return miss();

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(&conv))) return miss();
    if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                WICBitmapPaletteTypeCustom))) {
        return miss();
    }

    ComPtr<ID2D1Bitmap> bmp;
    if (FAILED(rt_->CreateBitmapFromWicBitmap(conv.Get(), nullptr, &bmp))) return miss();
    ID2D1Bitmap* raw = bmp.Get();
    bitmaps_.emplace(res_id, std::move(bmp));
    return raw;
}

bool Canvas::draw_png_resource(int res_id, const Rect& box, float radius, float opacity) {
    ID2D1Bitmap* bmp = png_bitmap(res_id);
    if (!bmp || !rt_ || !box.valid()) return false;
    const D2D1_SIZE_F sz = bmp->GetSize();
    if (sz.width <= 0.0f || sz.height <= 0.0f) return false;
    const float scale = std::min(box.w() / sz.width, box.h() / sz.height);
    const float w = sz.width * scale, h = sz.height * scale;
    Rect dest{box.cx() - w * 0.5f, box.cy() - h * 0.5f, box.cx() + w * 0.5f, box.cy() + h * 0.5f};
    const bool clipped = radius > 0.0f;
    if (clipped) push_round_clip(box, radius);
    rt_->DrawBitmap(bmp, dest.d2d(), opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    if (clipped) pop_layer();
    return true;
}

bool Canvas::draw_png_cover(int res_id, const Rect& box, float opacity) {
    ID2D1Bitmap* bmp = png_bitmap(res_id);
    if (!bmp || !rt_ || !box.valid()) return false;
    const D2D1_SIZE_F sz = bmp->GetSize();
    if (sz.width <= 0.0f || sz.height <= 0.0f) return false;
    // Scale so the image fills the box, then crop the centred overflow.
    const float scale = std::max(box.w() / sz.width, box.h() / sz.height);
    const float sw = box.w() / scale, sh = box.h() / scale;
    const D2D1_RECT_F src{(sz.width - sw) * 0.5f, (sz.height - sh) * 0.5f, (sz.width + sw) * 0.5f,
                          (sz.height + sh) * 0.5f};
    rt_->DrawBitmap(bmp, box.d2d(), opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src);
    return true;
}

bool Canvas::png_resource_size(int res_id, D2D1_SIZE_F& out) {
    ID2D1Bitmap* bmp = png_bitmap(res_id);
    if (!bmp) return false;
    out = bmp->GetSize();
    return out.width > 0.0f && out.height > 0.0f;
}

}  // namespace ui
