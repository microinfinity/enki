/// @file paragraph.cpp
/// @brief Rich multi-style text paragraph layout backed by Nisaba text::Buffer.

#include "enki/rendering/paragraph.hpp"
#include "enki/rendering/font_manager.hpp"
#include "nisaba_interop.hpp"

#include <nisaba/text/attrs.hpp>
#include <nisaba/text/buffer.hpp>
#include <nisaba/text/font_system.hpp>
#include <nisaba/text/layout.hpp>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace enki {

namespace {

nisaba::text::FontSystem* getFontSystem() {
    return static_cast<nisaba::text::FontSystem*>(FontManager::getNativeFontCollection());
}

nisaba::text::Align toNisabaAlign(ParagraphAlign align) noexcept {
    switch (align) {
        case ParagraphAlign::Left:    return nisaba::text::Align::Left;
        case ParagraphAlign::Right:   return nisaba::text::Align::Right;
        case ParagraphAlign::Center:  return nisaba::text::Align::Center;
        case ParagraphAlign::Justify: return nisaba::text::Align::Justified;
        case ParagraphAlign::Start:   return nisaba::text::Align::Start;
        case ParagraphAlign::End:     return nisaba::text::Align::End;
    }
    return nisaba::text::Align::Start;
}

nisaba::text::TextDirection toNisabaDirection(ParagraphDirection dir) noexcept {
    return dir == ParagraphDirection::RTL
        ? nisaba::text::TextDirection::RTL
        : nisaba::text::TextDirection::LTR;
}

nisaba::text::DecorationStyle toNisabaDecorationStyle(ParagraphDecorationStyle style) noexcept {
    switch (style) {
        case ParagraphDecorationStyle::Solid:  return nisaba::text::DecorationStyle::Solid;
        case ParagraphDecorationStyle::Double: return nisaba::text::DecorationStyle::Double;
        case ParagraphDecorationStyle::Dotted: return nisaba::text::DecorationStyle::Dotted;
        case ParagraphDecorationStyle::Dashed: return nisaba::text::DecorationStyle::Dashed;
        case ParagraphDecorationStyle::Wavy:   return nisaba::text::DecorationStyle::Wavy;
    }
    return nisaba::text::DecorationStyle::Solid;
}

nisaba::text::Weight toNisabaWeight(int w) noexcept {
    if (w <= 150) return nisaba::text::Weight::Thin;
    if (w <= 250) return nisaba::text::Weight::ExtraLight;
    if (w <= 350) return nisaba::text::Weight::Light;
    if (w <= 450) return nisaba::text::Weight::Normal;
    if (w <= 550) return nisaba::text::Weight::Medium;
    if (w <= 650) return nisaba::text::Weight::SemiBold;
    if (w <= 750) return nisaba::text::Weight::Bold;
    if (w <= 850) return nisaba::text::Weight::ExtraBold;
    return nisaba::text::Weight::Black;
}

/// Resolves generic font families ("sans-serif", "serif", "monospace", etc.) to their
/// concrete system family name ONCE and caches the result. This avoids FontSystem's
/// ~1.5 ms generic Fontconfig scan on every Buffer::shape_until_scroll() call (>100x speedup).
nisaba::text::Family resolveGenericFamilyCached(nisaba::text::Family generic_fam) {
    static std::mutex s_cache_mutex;
    static std::unordered_map<uint8_t, nisaba::text::Family> s_resolved_cache;

    const uint8_t key = static_cast<uint8_t>(generic_fam.kind);
    {
        std::lock_guard<std::mutex> lock(s_cache_mutex);
        auto it = s_resolved_cache.find(key);
        if (it != s_resolved_cache.end()) {
            return it->second;
        }
    }

    nisaba::text::Family resolved = generic_fam;
    if (auto* fs = getFontSystem()) {
        auto match = fs->match_font_styled(generic_fam);
        if (match.font) {
            if (auto info = fs->get_face_info(match.font_id); info && !info->family_name.empty()) {
                resolved = nisaba::text::Family(info->family_name);
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(s_cache_mutex);
        s_resolved_cache[key] = resolved;
    }
    return resolved;
}

nisaba::text::Family toNisabaFamily(std::string_view name) {
    if (name.empty() || name == "sans-serif") return resolveGenericFamilyCached(nisaba::text::Family::sans_serif());
    if (name == "serif")      return resolveGenericFamilyCached(nisaba::text::Family::serif());
    if (name == "monospace")  return resolveGenericFamilyCached(nisaba::text::Family::monospace());
    if (name == "cursive")    return resolveGenericFamilyCached(nisaba::text::Family::cursive());
    if (name == "fantasy")    return resolveGenericFamilyCached(nisaba::text::Family::fantasy());
    if (name == "system-ui")  return resolveGenericFamilyCached(nisaba::text::Family::system_ui());
    if (name == "emoji")      return resolveGenericFamilyCached(nisaba::text::Family::emoji());
    if (name == "math")       return resolveGenericFamilyCached(nisaba::text::Family::math());
    return nisaba::text::Family(name);
}

nisaba::text::Attrs toNisabaAttrs(const ParagraphTextStyle& s) {
    nisaba::text::Attrs attrs;
    attrs.color_opt = nisaba::text::TextColor::from_u32(static_cast<uint32_t>(s.color));
    attrs.font_size_opt = s.font_size;
    attrs.weight = toNisabaWeight(s.font_weight);
    attrs.style = s.italic ? nisaba::text::Style::Italic : nisaba::text::Style::Normal;

    if (!s.font_families.empty()) {
        std::vector<nisaba::text::Family> families;
        families.reserve(s.font_families.size());
        for (const auto& f : s.font_families) {
            families.push_back(toNisabaFamily(f));
        }
        attrs.set_font_families(std::move(families));
    } else {
        attrs.set_family(resolveGenericFamilyCached(nisaba::text::Family::sans_serif()));
    }

    attrs.letter_spacing = s.letter_spacing;
    attrs.word_spacing = s.word_spacing;

    attrs.underline = (s.decoration & ParagraphDecoration::Underline) != 0;
    attrs.overline = (s.decoration & ParagraphDecoration::Overline) != 0;
    attrs.strikethrough = (s.decoration & ParagraphDecoration::LineThrough) != 0;
    attrs.decoration_color_opt = nisaba::text::TextColor::from_u32(static_cast<uint32_t>(s.decoration_color));
    attrs.decoration_style = toNisabaDecorationStyle(s.decoration_style);
    attrs.decoration_thickness = s.decoration_thickness;

    attrs.shadows.reserve(s.shadows.size());
    for (const auto& sh : s.shadows) {
        nisaba::text::TextShadow nb_sh;
        nb_sh.color = nisaba::text::TextColor::from_u32(static_cast<uint32_t>(sh.color));
        nb_sh.offset_x = sh.offset.x;
        nb_sh.offset_y = sh.offset.y;
        nb_sh.blur_sigma = sh.blur_sigma;
        attrs.shadows.push_back(nb_sh);
    }

    return attrs;
}

} // namespace

struct TextParagraph::Impl {
    nisaba::text::Buffer buffer;
    bool laid_out = false;
    bool last_unwrapped = false;
    float last_layout_width = -1.0f;
    ParagraphAlign text_align = ParagraphAlign::Start;
    ParagraphDirection text_direction = ParagraphDirection::LTR;
    mutable std::optional<float> cached_max_intrinsic_width;
    mutable std::optional<float> cached_min_intrinsic_width;
};

TextParagraph::TextParagraph(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
TextParagraph::~TextParagraph() = default;

void TextParagraph::layout(float available_width) {
    if (!impl_) return;
    auto* fs = getFontSystem();
    if (!fs) return;

    const bool is_unbounded = !std::isfinite(available_width) || available_width <= 0.0f || available_width >= 1e9f;
    const float norm_width = is_unbounded ? -1.0f : available_width;

    // Fast path 1: exact same width as last layout
    if (impl_->laid_out && std::abs(norm_width - impl_->last_layout_width) < 0.01f) {
        return;
    }

    // Fast path 2: text fits on a single unwrapped line and alignment is Left/Start (LTR)
    const bool align_left = (impl_->text_align == ParagraphAlign::Left) ||
                            (impl_->text_align == ParagraphAlign::Start && impl_->text_direction == ParagraphDirection::LTR);
    if (impl_->laid_out && impl_->last_unwrapped && align_left &&
        impl_->cached_max_intrinsic_width.has_value() &&
        (is_unbounded || available_width >= *impl_->cached_max_intrinsic_width)) {
        impl_->last_layout_width = norm_width;
        return;
    }

    if (is_unbounded) {
        impl_->buffer.set_size(std::nullopt, std::nullopt);
    } else {
        impl_->buffer.set_size(available_width, std::nullopt);
    }
    impl_->buffer.shape_until_scroll(*fs);
    impl_->laid_out = true;
    impl_->last_layout_width = norm_width;

    if (is_unbounded) {
        const float w = impl_->buffer.longest_line_width();
        impl_->cached_max_intrinsic_width = w;
        impl_->last_unwrapped = true;
    } else if (impl_->cached_max_intrinsic_width.has_value()) {
        impl_->last_unwrapped = (available_width >= *impl_->cached_max_intrinsic_width) &&
                                !impl_->buffer.did_exceed_max_lines();
    } else {
        impl_->last_unwrapped = false;
    }
}

float TextParagraph::getHeight() const {
    return impl_ ? impl_->buffer.total_height() : 0.0f;
}

float TextParagraph::getMaxIntrinsicWidth() const {
    if (!impl_) return 0.0f;
    if (impl_->cached_max_intrinsic_width.has_value()) {
        return *impl_->cached_max_intrinsic_width;
    }
    auto* fs = getFontSystem();
    if (!fs) return 0.0f;
    const float w = impl_->buffer.max_intrinsic_width(*fs);
    impl_->cached_max_intrinsic_width = w;
    return w;
}

float TextParagraph::getMinIntrinsicWidth() const {
    if (!impl_) return 0.0f;
    if (impl_->cached_min_intrinsic_width.has_value()) {
        return *impl_->cached_min_intrinsic_width;
    }
    auto* fs = getFontSystem();
    if (!fs) return 0.0f;
    const float w = impl_->buffer.min_intrinsic_width(*fs);
    impl_->cached_min_intrinsic_width = w;
    return w;
}

float TextParagraph::getLongestLine() const {
    return impl_ ? impl_->buffer.longest_line_width() : 0.0f;
}

std::vector<Rect> TextParagraph::getRectsForRange(size_t start, size_t end) const {
    std::vector<Rect> out;
    if (!impl_) return out;

    auto rects = impl_->buffer.range_rects(
        start,
        end,
        0.0f,
        0.0f,
        nisaba::text::RectHeightStyle::Tight
    );
    out.reserve(rects.size());
    for (const auto& r : rects) {
        out.push_back(detail::fromNisabaRect(r));
    }
    return out;
}

size_t TextParagraph::getGlyphIndexAtCoordinate(float x, float y) const {
    if (!impl_) return 0;
    auto pos = impl_->buffer.glyph_position_at(x, y);
    return pos.position;
}

std::pair<size_t, size_t> TextParagraph::getWordBoundary(size_t offset) const {
    if (!impl_) return {0, 0};
    auto range = impl_->buffer.word_range_at(offset);
    return {range.start, range.end};
}

void TextParagraph::paint(Canvas& canvas, float x, float y) const {
    if (impl_) {
        canvas.drawParagraph(&impl_->buffer, x, y);
    }
}

void* TextParagraph::getNativeHandle() const {
    return impl_ ? &impl_->buffer : nullptr;
}

struct TextParagraphBuilder::Impl {
    ParagraphStyle paragraph_style;
    std::vector<ParagraphTextStyle> style_stack;
    nisaba::text::Buffer buffer;
};

TextParagraphBuilder::TextParagraphBuilder(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
TextParagraphBuilder::~TextParagraphBuilder() = default;

std::unique_ptr<TextParagraphBuilder> TextParagraphBuilder::make(const ParagraphStyle& style) {
    auto impl = std::make_unique<Impl>();
    impl->paragraph_style = style;
    impl->style_stack.push_back(style.default_style);

    const float font_size = style.default_style.font_size > 0.0f ? style.default_style.font_size : 14.0f;
    const float line_height = style.default_style.height.has_value()
        ? font_size * (*style.default_style.height)
        : font_size * 1.25f;

    impl->buffer.set_metrics(nisaba::text::Metrics(font_size, line_height));
    impl->buffer.set_shaping(nisaba::text::Shaping::Advanced);
    impl->buffer.set_wrap(nisaba::text::Wrap::Word);
    impl->buffer.set_align(toNisabaAlign(style.text_align));
    impl->buffer.set_text_direction(toNisabaDirection(style.text_direction));

    if (style.max_lines.has_value()) {
        impl->buffer.set_max_lines(*style.max_lines);
    }
    if (!style.ellipsis.empty()) {
        impl->buffer.set_overflow(nisaba::text::Overflow::Ellipsis);
        impl->buffer.set_ellipsis(style.ellipsis);
    } else if (style.max_lines.has_value()) {
        impl->buffer.set_overflow(nisaba::text::Overflow::Clip);
    } else {
        impl->buffer.set_overflow(nisaba::text::Overflow::Visible);
    }

    return std::unique_ptr<TextParagraphBuilder>(new TextParagraphBuilder(std::move(impl)));
}

void TextParagraphBuilder::pushStyle(const ParagraphTextStyle& style) {
    if (impl_) {
        impl_->style_stack.push_back(style);
    }
}

void TextParagraphBuilder::pop() {
    if (impl_ && impl_->style_stack.size() > 1) {
        impl_->style_stack.pop_back();
    }
}

void TextParagraphBuilder::addText(std::string_view text) {
    if (!impl_ || text.empty()) return;
    const auto& cur_style = impl_->style_stack.back();
    impl_->buffer.add_text(text, toNisabaAttrs(cur_style));
}

std::unique_ptr<TextParagraph> TextParagraphBuilder::build() {
    if (!impl_) return nullptr;
    auto p_impl = std::make_unique<TextParagraph::Impl>();
    p_impl->buffer = std::move(impl_->buffer);
    p_impl->text_align = impl_->paragraph_style.text_align;
    p_impl->text_direction = impl_->paragraph_style.text_direction;
    return std::unique_ptr<TextParagraph>(new TextParagraph(std::move(p_impl)));
}

} // namespace enki
