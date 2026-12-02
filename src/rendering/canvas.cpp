/// @file canvas.cpp
/// @brief Canvas implementation backed by Nisaba (ICanvas / Canvas / GpuCanvas).

#include "enki/rendering/canvas.hpp"
#include "enki/rendering/font_manager.hpp"
#include "enki/rendering/image.hpp"
#include "enki/rendering/path.hpp"
#include "nisaba_interop.hpp"

#include <nisaba/canvas/canvas.hpp>
#include <nisaba/canvas/canvas_interface.hpp>
#include <nisaba/canvas/pixmap.hpp>
#include <nisaba/effects/mask_filter.hpp>
#include <nisaba/effects/path_effect.hpp>
#include <nisaba/gpu/gpu_canvas.hpp>
#include <nisaba/math/transform4x4.hpp>
#include <nisaba/path/dash.hpp>
#include <nisaba/path/path.hpp>
#include <nisaba/path/path_builder.hpp>
#include <nisaba/text/attrs.hpp>
#include <nisaba/text/buffer.hpp>
#include <nisaba/text/font_system.hpp>
#include <nisaba/text/glyph_cache.hpp>
#include <nisaba/text/layout.hpp>
#include <nisaba/text/text_blob.hpp>
#include <nisaba/text/ttf_font.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace enki {

namespace {

nisaba::text::FontSystem* getFontSystem() {
    return static_cast<nisaba::text::FontSystem*>(FontManager::getNativeFontCollection());
}

nisaba::text::GlyphCache& getCpuGlyphCache() {
    static nisaba::text::GlyphCache s_cache;
    return s_cache;
}

nisaba::text::Family toTextFamily(const char* font_family) {
    if (!font_family || font_family[0] == '\0') {
        return nisaba::text::Family::sans_serif();
    }
    std::string_view sv(font_family);
    if (sv == "sans-serif") return nisaba::text::Family::sans_serif();
    if (sv == "serif")      return nisaba::text::Family::serif();
    if (sv == "monospace")  return nisaba::text::Family::monospace();
    if (sv == "cursive")    return nisaba::text::Family::cursive();
    if (sv == "fantasy")    return nisaba::text::Family::fantasy();
    if (sv == "system-ui")  return nisaba::text::Family::system_ui();
    if (sv == "emoji")      return nisaba::text::Family::emoji();
    if (sv == "math")       return nisaba::text::Family::math();
    return nisaba::text::Family(sv);
}

bool isPureAscii(std::string_view text) noexcept {
    for (unsigned char c : text) {
        if (c >= 0x80 || c == '\n' || c == '\r' || c == '\t') {
            return false;
        }
    }
    return true;
}

const nisaba::text::TtfFont* getCachedFont(const char* font_family, bool bold) {
    static std::mutex s_font_cache_mutex;
    static std::unordered_map<std::string, const nisaba::text::TtfFont*> s_font_cache;

    std::string key;
    if (font_family && font_family[0] != '\0') {
        key.assign(font_family);
    }
    key.push_back(bold ? '#' : '_');

    {
        std::lock_guard<std::mutex> lock(s_font_cache_mutex);
        auto it = s_font_cache.find(key);
        if (it != s_font_cache.end()) {
            return it->second;
        }
    }

    auto* fs = getFontSystem();
    if (!fs) return nullptr;

    const auto weight = bold ? nisaba::text::Weight::Bold : nisaba::text::Weight::Normal;
    auto [id, font] = fs->match_font(toTextFamily(font_family), weight);
    (void)id;

    if (font) {
        std::lock_guard<std::mutex> lock(s_font_cache_mutex);
        s_font_cache.emplace(std::move(key), font);
    }
    return font;
}

float measureAsciiWidth(const nisaba::text::TtfFont& font, std::string_view text, float font_size) noexcept {
    const float scale = font.scale_for_size(font_size);
    float width = 0.0f;
    for (unsigned char c : text) {
        const uint16_t gid = font.ascii_glyph_index(c);
        int16_t adv = 0;
        font.get_glyph_metrics(gid, &adv, nullptr);
        width += static_cast<float>(adv) * scale;
    }
    return width;
}

nisaba::text::Buffer makeSingleLineTextBuffer(
    std::string_view text,
    float font_size,
    const char* font_family,
    bool bold,
    Color color
) {
    const float sz = font_size > 0.0f ? font_size : 14.0f;
    nisaba::text::Buffer buf(nisaba::text::Metrics(sz, sz * 1.25f));
    buf.set_shaping(nisaba::text::Shaping::Advanced);
    buf.set_wrap(nisaba::text::Wrap::None);

    nisaba::text::Attrs attrs;
    attrs.set_family(toTextFamily(font_family));
    attrs.weight = bold ? nisaba::text::Weight::Bold : nisaba::text::Weight::Normal;
    attrs.font_size_opt = sz;
    attrs.color_opt = nisaba::text::TextColor::from_u32(static_cast<uint32_t>(color));

    buf.set_text(text, attrs);
    if (auto* fs = getFontSystem()) {
        buf.shape_until_scroll(*fs);
    }
    return buf;
}

class NisabaCanvas final : public Canvas {
public:
    explicit NisabaCanvas(nisaba::ICanvas* canvas) : canvas_(canvas) {}

    void save() override {
        canvas_->save();
    }

    void restore() override {
        canvas_->restore();
    }

    void saveLayerAlpha(float alpha, const Rect* bounds = nullptr) override {
        float clamped = std::clamp(alpha, 0.0f, 1.0f);
        if (bounds) {
            canvas_->save_layer_alpha(detail::toNisabaRect(*bounds), clamped);
        } else {
            canvas_->save_layer_alpha(clamped);
        }
    }

    void saveLayer(const Rect* bounds, const Paint* paint) override {
        nisaba::Paint nb_paint(nisaba::Color::WHITE);
        if (paint) {
            nb_paint = detail::toNisabaPaint(*paint).paint;
        }
        if (bounds) {
            canvas_->save_layer_bounds(detail::toNisabaRect(*bounds), nb_paint);
        } else {
            canvas_->save_layer(nb_paint);
        }
    }

    void saveLayerWithBackdrop(const Rect* bounds, const Paint* paint, const ImageFilter* backdrop) override {
        nisaba::Paint nb_paint(nisaba::Color::WHITE);
        if (paint) {
            nb_paint = detail::toNisabaPaint(*paint).paint;
        }
        float blur_sigma = 0.0f;
        if (backdrop) {
            if (auto* h = static_cast<const detail::NisabaImageFilterHandle*>(backdrop->getNativeHandle())) {
                blur_sigma = h->blur_sigma;
            }
        }
        std::optional<nisaba::Rect> nb_bounds;
        if (bounds) {
            nb_bounds = detail::toNisabaRect(*bounds);
        }
        canvas_->save_layer_backdrop(nb_bounds, nb_paint, blur_sigma);
    }

    void translate(float dx, float dy) override {
        canvas_->translate(dx, dy);
    }

    void scale(float sx, float sy) override {
        canvas_->scale(sx, sy);
    }

    void rotate(float degrees) override {
        canvas_->rotate(degrees);
    }

    void concat(const float matrix[9]) override {
        if (!matrix) return;
        // SkMatrix::set9 order: [scaleX, skewX, transX, skewY, scaleY, transY, persp0, persp1, persp2]
        const bool has_persp = (std::abs(matrix[6]) > 1e-6f) ||
                               (std::abs(matrix[7]) > 1e-6f) ||
                               (std::abs(matrix[8] - 1.0f) > 1e-6f);
        if (has_persp) {
            nisaba::Transform4x4 m4;
            m4.m[0]  = matrix[0]; m4.m[1]  = matrix[1]; m4.m[2]  = 0.0f; m4.m[3]  = matrix[2];
            m4.m[4]  = matrix[3]; m4.m[5]  = matrix[4]; m4.m[6]  = 0.0f; m4.m[7]  = matrix[5];
            m4.m[8]  = 0.0f;      m4.m[9]  = 0.0f;      m4.m[10] = 1.0f; m4.m[11] = 0.0f;
            m4.m[12] = matrix[6]; m4.m[13] = matrix[7]; m4.m[14] = 0.0f; m4.m[15] = matrix[8];
            canvas_->concat(m4);
        } else {
            nisaba::Transform ts = nisaba::Transform::from_row(
                matrix[0], matrix[3], matrix[1], matrix[4], matrix[2], matrix[5]
            );
            canvas_->concat(ts);
        }
    }

    void skew(float sx, float sy) override {
        canvas_->skew(sx, sy);
    }

    void clipRect(const Rect& rect, bool anti_alias = true) override {
        (void)anti_alias;
        canvas_->clip_rect(detail::toNisabaRect(rect), nisaba::ClipOp::Intersect);
    }

    void clipRRect(const Rect& rect, const BorderRadius& radius, bool anti_alias = true) override {
        (void)anti_alias;
        canvas_->clip_rrect(detail::toNisabaRRect(rect, radius), nisaba::ClipOp::Intersect);
    }

    void clipOval(const Rect& rect, bool anti_alias = true) override {
        (void)anti_alias;
        canvas_->clip_oval(detail::toNisabaRect(rect), nisaba::ClipOp::Intersect);
    }

    void clipPath(const Path& path, bool anti_alias = true) override {
        (void)anti_alias;
        if (const auto* nb_path = static_cast<const nisaba::Path*>(path.getNativeHandle())) {
            canvas_->clip_path(*nb_path, nisaba::FillRule::Winding, nisaba::ClipOp::Intersect);
        }
    }

    void clear(Color color) override {
        const nisaba::Color c = detail::toNisabaColor(color);
        if (canvas_->canvas_kind() == nisaba::CanvasKind::Gpu) {
            static_cast<nisaba::gpu::GpuCanvas*>(canvas_)->clear(c);
        } else {
            static_cast<nisaba::Canvas*>(canvas_)->clear(c);
        }
    }

    void drawLine(Point p1, Point p2, const Paint& paint) override {
        auto cp = detail::toNisabaPaint(paint);
        nisaba::PathBuilder pb;
        pb.move_to(p1.x, p1.y);
        pb.line_to(p2.x, p2.y);
        if (auto p = pb.finish()) {
            canvas_->stroke_path(*p, cp.paint, cp.stroke);
        }
    }

    void drawRect(const Rect& rect, const Paint& paint) override {
        auto cp = detail::toNisabaPaint(paint);
        const nisaba::Rect r = detail::toNisabaRect(rect);
        if (paint.getStyle() == PaintStyle::Fill) {
            canvas_->fill_rect(r, cp.paint);
        } else if (paint.getStyle() == PaintStyle::Stroke) {
            canvas_->stroke_rect(r, cp.paint, cp.stroke);
        } else {
            canvas_->fill_rect(r, cp.paint);
            canvas_->stroke_rect(r, cp.paint, cp.stroke);
        }
    }

    void drawRRect(const Rect& rect, const BorderRadius& radius, const Paint& paint) override {
        auto cp = detail::toNisabaPaint(paint);
        const nisaba::RRect rr = detail::toNisabaRRect(rect, radius);
        if (paint.getStyle() == PaintStyle::Fill) {
            canvas_->fill_rrect(rr, cp.paint);
        } else if (paint.getStyle() == PaintStyle::Stroke) {
            canvas_->stroke_rrect(rr, cp.paint, cp.stroke);
        } else {
            canvas_->fill_rrect(rr, cp.paint);
            canvas_->stroke_rrect(rr, cp.paint, cp.stroke);
        }
    }

    void drawCircle(Point center, float radius, const Paint& paint) override {
        if (radius <= 0.0f) return;
        auto cp = detail::toNisabaPaint(paint);
        const nisaba::Rect oval = detail::toNisabaRect(
            Rect{center.x - radius, center.y - radius, radius * 2.0f, radius * 2.0f}
        );
        if (paint.getStyle() == PaintStyle::Fill) {
            canvas_->fill_oval(oval, cp.paint);
        } else if (paint.getStyle() == PaintStyle::Stroke) {
            canvas_->stroke_oval(oval, cp.paint, cp.stroke);
        } else {
            canvas_->fill_oval(oval, cp.paint);
            canvas_->stroke_oval(oval, cp.paint, cp.stroke);
        }
    }

    void drawPath(const Path& path, const Paint& paint) override {
        const auto* nb_path = static_cast<const nisaba::Path*>(path.getNativeHandle());
        if (!nb_path || nb_path->is_empty()) return;
        auto cp = detail::toNisabaPaint(paint);
        if (paint.getStyle() == PaintStyle::Fill) {
            canvas_->fill_path(*nb_path, cp.paint);
        } else if (paint.getStyle() == PaintStyle::Stroke) {
            canvas_->stroke_path(*nb_path, cp.paint, cp.stroke);
        } else {
            canvas_->fill_path(*nb_path, cp.paint);
            canvas_->stroke_path(*nb_path, cp.paint, cp.stroke);
        }
    }

    void drawRRectShadow(const Rect& rect, const BorderRadius& radius, Color shadow_color, float blur, Point offset) override {
        const nisaba::Color nb_col = detail::toNisabaColor(shadow_color);
        const float sigma = std::max(0.0f, blur * 0.5f);
        if (canvas_->canvas_kind() == nisaba::CanvasKind::Gpu) {
            nisaba::effects::DropShadow ds(offset.x, offset.y, sigma, nb_col);
            static_cast<nisaba::gpu::GpuCanvas*>(canvas_)->draw_rrect_shadow(
                detail::toNisabaRRect(rect, radius), ds
            );
            return;
        }
        const Rect shifted{rect.x + offset.x, rect.y + offset.y, rect.width, rect.height};
        nisaba::Paint shadow_paint(nb_col);
        shadow_paint.anti_alias = true;
        if (sigma > 0.0f) {
            shadow_paint.set_mask_filter(
                nisaba::effects::MaskFilter::blur(nisaba::effects::BlurStyle::Normal, sigma)
            );
        }
        canvas_->fill_rrect(detail::toNisabaRRect(shifted, radius), shadow_paint);
    }

    void drawRectShadow(const Rect& rect, Color shadow_color, float blur, Point offset) override {
        const nisaba::Color nb_col = detail::toNisabaColor(shadow_color);
        const float sigma = std::max(0.0f, blur * 0.5f);
        if (canvas_->canvas_kind() == nisaba::CanvasKind::Gpu) {
            nisaba::effects::DropShadow ds(offset.x, offset.y, sigma, nb_col);
            static_cast<nisaba::gpu::GpuCanvas*>(canvas_)->draw_rect_shadow(
                detail::toNisabaRect(rect), ds
            );
            return;
        }
        const Rect shifted{rect.x + offset.x, rect.y + offset.y, rect.width, rect.height};
        nisaba::Paint shadow_paint(nb_col);
        shadow_paint.anti_alias = true;
        if (sigma > 0.0f) {
            shadow_paint.set_mask_filter(
                nisaba::effects::MaskFilter::blur(nisaba::effects::BlurStyle::Normal, sigma)
            );
        }
        canvas_->fill_rect(detail::toNisabaRect(shifted), shadow_paint);
    }

    void drawCircleShadow(Point center, float radius, Color shadow_color, float blur, Point offset) override {
        if (radius <= 0.0f) return;
        const nisaba::Color nb_col = detail::toNisabaColor(shadow_color);
        const float sigma = std::max(0.0f, blur * 0.5f);
        if (canvas_->canvas_kind() == nisaba::CanvasKind::Gpu) {
            nisaba::effects::DropShadow ds(offset.x, offset.y, sigma, nb_col);
            static_cast<nisaba::gpu::GpuCanvas*>(canvas_)->draw_circle_shadow(
                center.x, center.y, radius, ds
            );
            return;
        }
        const Rect oval{
            center.x + offset.x - radius,
            center.y + offset.y - radius,
            radius * 2.0f,
            radius * 2.0f
        };
        nisaba::Paint shadow_paint(nb_col);
        shadow_paint.anti_alias = true;
        if (sigma > 0.0f) {
            shadow_paint.set_mask_filter(
                nisaba::effects::MaskFilter::blur(nisaba::effects::BlurStyle::Normal, sigma)
            );
        }
        canvas_->fill_oval(detail::toNisabaRect(oval), shadow_paint);
    }

    void drawGlassPanel(const Rect& rect, const BorderRadius& radius, float blur_sigma, Color tint_color, Color border_highlight) override {
        const nisaba::RRect rr = detail::toNisabaRRect(rect, radius);

        if (blur_sigma > 0.0f) {
            if (canvas_->canvas_kind() == nisaba::CanvasKind::Gpu) {
                static_cast<nisaba::gpu::GpuCanvas*>(canvas_)->draw_backdrop_blur(rr, blur_sigma);
            } else {
                canvas_->save();
                canvas_->clip_rrect(rr, nisaba::ClipOp::Intersect);
                canvas_->save_layer_backdrop(rr.rect, nisaba::Paint(nisaba::Color::WHITE), blur_sigma);
                canvas_->restore();
                canvas_->restore();
            }
        }

        if (tint_color != 0) {
            nisaba::Paint tint_paint(detail::toNisabaColor(tint_color));
            tint_paint.anti_alias = true;
            canvas_->fill_rrect(rr, tint_paint);
        }

        if (border_highlight != 0) {
            nisaba::Paint border_paint(detail::toNisabaColor(border_highlight));
            border_paint.anti_alias = true;
            nisaba::Stroke border_stroke(1.0f);
            canvas_->stroke_rrect(rr, border_paint, border_stroke);
        }
    }

    void drawBackdropBlur(const Rect& rect, const BorderRadius& radius, float sigma_x, float sigma_y) override {
        if (sigma_x <= 0.0f && sigma_y <= 0.0f) return;
        const float sigma = std::max(sigma_x, sigma_y);
        const nisaba::RRect rr = detail::toNisabaRRect(rect, radius);

        if (canvas_->canvas_kind() == nisaba::CanvasKind::Gpu) {
            static_cast<nisaba::gpu::GpuCanvas*>(canvas_)->draw_backdrop_blur(rr, sigma);
        } else {
            canvas_->save();
            canvas_->clip_rrect(rr, nisaba::ClipOp::Intersect);
            canvas_->save_layer_backdrop(rr.rect, nisaba::Paint(nisaba::Color::WHITE), sigma);
            canvas_->restore();
            canvas_->restore();
        }
    }

    void drawGlow(const Rect& rect, const BorderRadius& radius, Color glow_color, float radius_extent) override {
        const nisaba::RRect rr = detail::toNisabaRRect(rect, radius);
        const nisaba::Color nb_col = detail::toNisabaColor(glow_color);
        if (canvas_->canvas_kind() == nisaba::CanvasKind::Gpu) {
            nisaba::effects::DropShadow ds(0.0f, 0.0f, std::max(0.0f, radius_extent), nb_col);
            static_cast<nisaba::gpu::GpuCanvas*>(canvas_)->draw_rrect_shadow(rr, ds);
            return;
        }
        nisaba::Paint glow_paint(nb_col);
        glow_paint.anti_alias = true;
        if (radius_extent > 0.0f) {
            glow_paint.set_mask_filter(
                nisaba::effects::MaskFilter::blur(nisaba::effects::BlurStyle::Normal, radius_extent)
            );
        }
        nisaba::Stroke glow_stroke(radius_extent * 2.0f);
        canvas_->stroke_rrect(rr, glow_paint, glow_stroke);
    }

    void drawDashedLine(Point p1, Point p2, const Paint& paint, float dash_len, float gap_len, float phase) override {
        auto cp = detail::toNisabaPaint(paint);
        if (auto dash = nisaba::StrokeDash::create({dash_len, gap_len}, phase)) {
            cp.stroke.dash = std::move(dash);
        }
        nisaba::PathBuilder pb;
        pb.move_to(p1.x, p1.y);
        pb.line_to(p2.x, p2.y);
        if (auto p = pb.finish()) {
            canvas_->stroke_path(*p, cp.paint, cp.stroke);
        }
    }

    void drawDashedRRect(const Rect& rect, const BorderRadius& radius, const Paint& paint, float dash_len, float gap_len, float phase) override {
        auto cp = detail::toNisabaPaint(paint);
        if (auto dash = nisaba::StrokeDash::create({dash_len, gap_len}, phase)) {
            cp.stroke.dash = std::move(dash);
        }
        canvas_->stroke_rrect(detail::toNisabaRRect(rect, radius), cp.paint, cp.stroke);
    }

    void drawDashedPath(const Path& path, const Paint& paint, float dash_len, float gap_len, float phase) override {
        const auto* nb_path = static_cast<const nisaba::Path*>(path.getNativeHandle());
        if (!nb_path || nb_path->is_empty()) return;
        auto cp = detail::toNisabaPaint(paint);
        if (auto dash = nisaba::StrokeDash::create({dash_len, gap_len}, phase)) {
            cp.stroke.dash = std::move(dash);
        }
        canvas_->stroke_path(*nb_path, cp.paint, cp.stroke);
    }

    void drawText(std::string_view text, Point pos, const Paint& paint, float font_size,
                  const char* font_family, bool bold) override {
        if (text.empty()) return;
        const float sz = font_size > 0.0f ? font_size : 14.0f;
        auto cp = detail::toNisabaPaint(paint);

        // Fast path: pure ASCII single-line text uses cached TtfFont + zero-alloc draw_glyphs (GPU GlyphAtlas batch)
        if (isPureAscii(text)) {
            if (const auto* font = getCachedFont(font_family, bold)) {
                const float scale = font->scale_for_size(sz);
                const size_t n = text.size();
                if (n <= 256) {
                    uint16_t gids[256];
                    nisaba::Point positions[256];
                    float pen_x = pos.x;
                    for (size_t i = 0; i < n; ++i) {
                        const uint16_t gid = font->ascii_glyph_index(static_cast<uint8_t>(text[i]));
                        gids[i] = gid;
                        positions[i] = nisaba::Point::from_xy(pen_x, pos.y);
                        int16_t adv = 0;
                        font->get_glyph_metrics(gid, &adv, nullptr);
                        pen_x += static_cast<float>(adv) * scale;
                    }
                    canvas_->draw_glyphs(
                        std::span<const uint16_t>(gids, n),
                        std::span<const nisaba::Point>(positions, n),
                        *font,
                        sz,
                        cp.paint
                    );
                    return;
                }
                auto blob = nisaba::TextBlob::from_text(text, *font, sz);
                if (blob && !blob->is_empty()) {
                    canvas_->draw_text_blob(*blob, pos.x, pos.y, cp.paint);
                    return;
                }
            }
        }

        auto* fs = getFontSystem();
        if (!fs) return;

        auto buf = makeSingleLineTextBuffer(text, sz, font_family, bold, paint.getColor());
        const float baseline = buf.alphabetic_baseline();
        const float draw_y = pos.y - baseline;

        if (canvas_->canvas_kind() == nisaba::CanvasKind::Gpu) {
            static_cast<nisaba::gpu::GpuCanvas*>(canvas_)->draw_text_buffer(
                buf, *fs, nisaba::Point::from_xy(pos.x, draw_y), cp.paint
            );
        } else {
            buf.draw(
                *static_cast<nisaba::Canvas*>(canvas_),
                getCpuGlyphCache(),
                *fs,
                cp.paint,
                pos.x,
                draw_y
            );
        }
    }

    float measureText(std::string_view text, float font_size,
                      const char* font_family, bool bold) override {
        if (text.empty()) return 0.0f;
        const float sz = font_size > 0.0f ? font_size : 14.0f;
        if (isPureAscii(text)) {
            if (const auto* font = getCachedFont(font_family, bold)) {
                return measureAsciiWidth(*font, text, sz);
            }
        }
        auto buf = makeSingleLineTextBuffer(text, sz, font_family, bold, 0xFF000000);
        return buf.longest_line_width();
    }

    Rect measureTextBounds(std::string_view text, float font_size,
                           const char* font_family, bool bold) override {
        if (text.empty()) return Rect{};
        const float sz = font_size > 0.0f ? font_size : 14.0f;
        if (isPureAscii(text)) {
            if (const auto* font = getCachedFont(font_family, bold)) {
                const float w = measureAsciiWidth(*font, text, sz);
                const float asc = font->ascent(sz);
                const float desc = std::abs(font->descent(sz));
                return Rect::fromLTRB(0.0f, -asc, w, desc);
            }
        }
        auto buf = makeSingleLineTextBuffer(text, sz, font_family, bold, 0xFF000000);
        const float w = buf.longest_line_width();
        const float baseline = buf.alphabetic_baseline();
        const float h = buf.total_height();
        // Relative to alphabetic baseline (y=0), matching SkFont::measureText(&bounds)
        return Rect::fromLTRB(0.0f, -baseline, w, h - baseline);
    }

    void drawArc(const Rect& rect, float startAngle, float sweepAngle,
                 bool useCenter, const Paint& paint) override {
        auto cp = detail::toNisabaPaint(paint);
        const nisaba::Rect oval = detail::toNisabaRect(rect);
        if (paint.getStyle() == PaintStyle::Fill) {
            canvas_->fill_arc(oval, startAngle, sweepAngle, useCenter, cp.paint);
        } else if (paint.getStyle() == PaintStyle::Stroke) {
            canvas_->stroke_arc(oval, startAngle, sweepAngle, useCenter, cp.paint, cp.stroke);
        } else {
            canvas_->fill_arc(oval, startAngle, sweepAngle, useCenter, cp.paint);
            canvas_->stroke_arc(oval, startAngle, sweepAngle, useCenter, cp.paint, cp.stroke);
        }
    }

    void drawOval(const Rect& rect, const Paint& paint) override {
        auto cp = detail::toNisabaPaint(paint);
        const nisaba::Rect oval = detail::toNisabaRect(rect);
        if (paint.getStyle() == PaintStyle::Fill) {
            canvas_->fill_oval(oval, cp.paint);
        } else if (paint.getStyle() == PaintStyle::Stroke) {
            canvas_->stroke_oval(oval, cp.paint, cp.stroke);
        } else {
            canvas_->fill_oval(oval, cp.paint);
            canvas_->stroke_oval(oval, cp.paint, cp.stroke);
        }
    }

    void drawPoints(const Point* points, size_t count, const Paint& paint) override {
        if (!points || count == 0) return;
        std::vector<nisaba::Point> nb_pts;
        nb_pts.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            nb_pts.push_back(nisaba::Point::from_xy(points[i].x, points[i].y));
        }
        auto cp = detail::toNisabaPaint(paint);
        canvas_->draw_points(nisaba::PointMode::Points, nb_pts, cp.paint, cp.stroke);
    }

    void drawImageRect(std::shared_ptr<Image> image, const Rect& src, const Rect& dst, const Paint* paint) override {
        if (!image) return;
        auto* pixmap = static_cast<const nisaba::Pixmap*>(image->getNativeHandle());
        if (!pixmap) return;

        nisaba::PixmapPaint pp;
        pp.quality = nisaba::FilterQuality::Bilinear;
        if (paint) {
            pp.blend_mode = detail::toNisabaBlendMode(paint->getBlendMode());
            const uint8_t a = static_cast<uint8_t>((paint->getColor() >> 24) & 0xFF);
            pp.opacity = static_cast<float>(a) / 255.0f;
            if (auto cf = paint->getColorFilter()) {
                if (auto* h = static_cast<const detail::NisabaColorFilterHandle*>(cf->getNativeHandle())) {
                    if (h->effect.has_blend) {
                        pp.tint = h->effect.blend_color;
                    }
                }
            }
        }

        canvas_->draw_pixmap_rect(
            pixmap->as_ref(),
            detail::toNisabaRect(src),
            detail::toNisabaRect(dst),
            pp
        );
    }

    void drawDRRect(const Rect& outer, const BorderRadius& outerRadius,
                    const Rect& inner, const BorderRadius& innerRadius, const Paint& paint) override {
        auto cp = detail::toNisabaPaint(paint);
        const nisaba::RRect rr_outer = detail::toNisabaRRect(outer, outerRadius);
        const nisaba::RRect rr_inner = detail::toNisabaRRect(inner, innerRadius);
        if (paint.getStyle() == PaintStyle::Fill) {
            canvas_->fill_drrect(rr_outer, rr_inner, cp.paint);
        } else if (paint.getStyle() == PaintStyle::Stroke) {
            canvas_->stroke_drrect(rr_outer, rr_inner, cp.paint, cp.stroke);
        } else {
            canvas_->fill_drrect(rr_outer, rr_inner, cp.paint);
            canvas_->stroke_drrect(rr_outer, rr_inner, cp.paint, cp.stroke);
        }
    }

    void drawParagraph(void* paragraph, float x, float y) override {
        if (!paragraph) return;
        auto* fs = getFontSystem();
        if (!fs) return;
        auto* buf = static_cast<nisaba::text::Buffer*>(paragraph);
        if (canvas_->canvas_kind() == nisaba::CanvasKind::Gpu) {
            static_cast<nisaba::gpu::GpuCanvas*>(canvas_)->draw_text_buffer(
                *buf, *fs, nisaba::Point::from_xy(x, y), nisaba::Color::BLACK
            );
        } else {
            buf->draw(
                *static_cast<nisaba::Canvas*>(canvas_),
                getCpuGlyphCache(),
                *fs,
                nisaba::Color::BLACK,
                x,
                y
            );
        }
    }

    void* getNativeHandle() override { return canvas_; }

private:
    nisaba::ICanvas* canvas_;
};

} // namespace

std::unique_ptr<Canvas> createCanvasWrapper(void* nisaba_icanvas) {
    if (!nisaba_icanvas) return nullptr;
    return std::make_unique<NisabaCanvas>(static_cast<nisaba::ICanvas*>(nisaba_icanvas));
}

}  // namespace enki
