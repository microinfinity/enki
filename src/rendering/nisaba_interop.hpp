#pragma once
/// @file nisaba_interop.hpp
/// @brief Private conversion and handle wrappers shared across ENKI's Nisaba rendering backend.

#include "enki/core/types.hpp"
#include "enki/rendering/color.hpp"
#include "enki/rendering/paint.hpp"

#include <nisaba/canvas/paint.hpp>
#include <nisaba/canvas/pixmap.hpp>
#include <nisaba/color/blend_mode.hpp>
#include <nisaba/color/color.hpp>
#include <nisaba/effects/color_filter.hpp>
#include <nisaba/effects/image_filter.hpp>
#include <nisaba/gpu/runtime_effect.hpp>
#include <nisaba/math/border_radius.hpp>
#include <nisaba/math/point.hpp>
#include <nisaba/math/rect.hpp>
#include <nisaba/math/rrect.hpp>
#include <nisaba/math/transform.hpp>
#include <nisaba/path/stroker.hpp>
#include <nisaba/shaders/shader.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

namespace enki::detail {

/// Converts ENKI 0xAARRGGBB uint32_t Color to Nisaba RGBA Color.
inline nisaba::Color toNisabaColor(Color c) noexcept {
    const uint8_t a = static_cast<uint8_t>((c >> 24) & 0xFF);
    const uint8_t r = static_cast<uint8_t>((c >> 16) & 0xFF);
    const uint8_t g = static_cast<uint8_t>((c >> 8) & 0xFF);
    const uint8_t b = static_cast<uint8_t>(c & 0xFF);
    return nisaba::Color::from_rgba8(r, g, b, a);
}

/// Converts Nisaba premultiplied RGBA8 pixel to ENKI 0xAARRGGBB Color (unpremultiplied like SkPixmap::getColor).
inline Color fromNisabaPremulU8(nisaba::PremultipliedColorU8 p) noexcept {
    const uint8_t a = p.alpha();
    if (a == 0) {
        return 0;
    }
    if (a == 255) {
        return (static_cast<uint32_t>(a) << 24) |
               (static_cast<uint32_t>(p.red()) << 16) |
               (static_cast<uint32_t>(p.green()) << 8) |
               static_cast<uint32_t>(p.blue());
    }
    const auto unpremul = [a](uint8_t c) noexcept -> uint8_t {
        const uint32_t v = (static_cast<uint32_t>(c) * 255u + (a / 2u)) / static_cast<uint32_t>(a);
        return static_cast<uint8_t>(v > 255u ? 255u : v);
    };
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(unpremul(p.red())) << 16) |
           (static_cast<uint32_t>(unpremul(p.green())) << 8) |
           static_cast<uint32_t>(unpremul(p.blue()));
}

inline nisaba::Rect toNisabaRect(const Rect& r) noexcept {
    const float w = std::isfinite(r.width) ? std::max(0.0f, r.width) : 0.0f;
    const float h = std::isfinite(r.height) ? std::max(0.0f, r.height) : 0.0f;
    const float x = std::isfinite(r.x) ? r.x : 0.0f;
    const float y = std::isfinite(r.y) ? r.y : 0.0f;
    auto opt = nisaba::Rect::from_xywh(x, y, w, h);
    if (opt) {
        return *opt;
    }
    return *nisaba::Rect::from_xywh(0.0f, 0.0f, 0.0f, 0.0f);
}

inline Rect fromNisabaRect(const nisaba::Rect& r) noexcept {
    return Rect{r.left(), r.top(), r.width(), r.height()};
}

inline nisaba::BorderRadius toNisabaBorderRadius(const BorderRadius& r) noexcept {
    return nisaba::BorderRadius(
        std::max(0.0f, r.top_left),
        std::max(0.0f, r.top_right),
        std::max(0.0f, r.bottom_right),
        std::max(0.0f, r.bottom_left)
    );
}

inline nisaba::RRect toNisabaRRect(const Rect& rect, const BorderRadius& radius) noexcept {
    return nisaba::RRect::from_rect_and_radii(toNisabaRect(rect), toNisabaBorderRadius(radius));
}

inline nisaba::BlendMode toNisabaBlendMode(BlendMode mode) noexcept {
    return static_cast<nisaba::BlendMode>(static_cast<int>(mode));
}

inline nisaba::LineCap toNisabaLineCap(StrokeCap cap) noexcept {
    switch (cap) {
        case StrokeCap::Round:  return nisaba::LineCap::Round;
        case StrokeCap::Square: return nisaba::LineCap::Square;
        case StrokeCap::Butt:
        default:                return nisaba::LineCap::Butt;
    }
}

inline nisaba::LineJoin toNisabaLineJoin(StrokeJoin join) noexcept {
    switch (join) {
        case StrokeJoin::Round: return nisaba::LineJoin::Round;
        case StrokeJoin::Bevel: return nisaba::LineJoin::Bevel;
        case StrokeJoin::Miter:
        default:                return nisaba::LineJoin::Miter;
    }
}

/// Unified native handle returned by enki::Shader::getNativeHandle().
struct NisabaShaderHandle {
    bool is_custom{false};
    nisaba::Shader shader{};
    std::shared_ptr<nisaba::gpu::Shader> custom_shader{nullptr};
};

/// Unified native handle returned by enki::ImageFilter::getNativeHandle().
struct NisabaImageFilterHandle {
    nisaba::effects::ImageFilter filter{};
    float blur_sigma{0.0f};
};

/// Unified native handle returned by enki::ColorFilter::getNativeHandle().
struct NisabaColorFilterHandle {
    nisaba::effects::ColorEffect effect{};
};

struct ConvertedPaint {
    nisaba::Paint paint{};
    nisaba::Stroke stroke{};
};

inline ConvertedPaint toNisabaPaint(const Paint& p) {
    ConvertedPaint out;
    out.paint.set_color(toNisabaColor(p.getColor()));
    out.paint.anti_alias = p.isAntiAlias();
    out.paint.blend_mode = toNisabaBlendMode(p.getBlendMode());
    out.paint.stroke_width = p.getStrokeWidth();

    switch (p.getStyle()) {
        case PaintStyle::Fill:
            out.paint.style = nisaba::PaintStyle::Fill;
            break;
        case PaintStyle::Stroke:
            out.paint.style = nisaba::PaintStyle::Stroke;
            break;
        case PaintStyle::StrokeAndFill:
            out.paint.style = nisaba::PaintStyle::StrokeAndFill;
            break;
    }

    out.stroke.width = p.getStrokeWidth();
    out.stroke.line_cap = toNisabaLineCap(p.getStrokeCap());
    out.stroke.line_join = toNisabaLineJoin(p.getStrokeJoin());

    if (auto sh = p.getShader()) {
        if (auto* h = static_cast<const NisabaShaderHandle*>(sh->getNativeHandle())) {
            if (h->is_custom) {
                out.paint.set_shader(h->custom_shader);
            } else {
                out.paint.custom_shader = nullptr;
                out.paint.shader = h->shader;
            }
        }
    }

    if (auto flt = p.getImageFilter()) {
        if (auto* h = static_cast<const NisabaImageFilterHandle*>(flt->getNativeHandle())) {
            out.paint.set_image_filter(h->filter);
        }
    }

    if (auto cf = p.getColorFilter()) {
        if (auto* h = static_cast<const NisabaColorFilterHandle*>(cf->getNativeHandle())) {
            out.paint.set_color_filter(h->effect);
        }
    }

    if (p.hasShadow()) {
        out.paint.set_image_filter(nisaba::effects::ImageFilter::drop_shadow(
            p.getShadowDx(),
            p.getShadowDy(),
            p.getShadowBlur(),
            p.getShadowBlur(),
            toNisabaColor(p.getShadowColor()),
            false
        ));
    }

    return out;
}

} // namespace enki::detail
