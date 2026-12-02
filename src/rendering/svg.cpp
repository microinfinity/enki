/// @file svg.cpp
/// @brief Vector SVG parsing, 9-slice, and rendering backed by Nisaba SvgDocument.

#include "enki/rendering/svg.hpp"
#include "enki/rendering/canvas.hpp"
#include "enki/core/string_utils.hpp"
#include "nisaba_interop.hpp"

#include <nisaba/canvas/canvas.hpp>
#include <nisaba/canvas/canvas_interface.hpp>
#include <nisaba/gpu/gpu_canvas.hpp>
#include <nisaba/svg/path_parser.hpp>
#include <nisaba/svg/svg_document.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace enki {

namespace {

void drawElementsWithOverride(
    nisaba::ICanvas* canvas,
    const std::vector<nisaba::svg::SvgElement>& elements,
    const Paint* override_paint,
    bool is_stroke
) {
    for (const auto& el : elements) {
        canvas->save();
        if (!el.transform.is_identity()) {
            canvas->concat(el.transform);
        }

        if (el.type == nisaba::svg::SvgElementType::Group) {
            drawElementsWithOverride(canvas, el.children, override_paint, is_stroke);
        } else if (!el.path.is_empty()) {
            if (override_paint) {
                auto cp = detail::toNisabaPaint(*override_paint);
                if (is_stroke) {
                    if (cp.stroke.width <= 0.0f) {
                        cp.stroke.width = el.style.stroke_width > 0.0f ? el.style.stroke_width : 2.0f;
                    }
                    canvas->stroke_path(el.path, cp.paint, cp.stroke);
                } else if (override_paint->getStyle() == PaintStyle::Stroke) {
                    canvas->stroke_path(el.path, cp.paint, cp.stroke);
                } else if (override_paint->getStyle() == PaintStyle::StrokeAndFill) {
                    canvas->fill_path(el.path, cp.paint, el.style.fill_rule);
                    canvas->stroke_path(el.path, cp.paint, cp.stroke);
                } else {
                    canvas->fill_path(el.path, cp.paint, el.style.fill_rule);
                }
            } else if (is_stroke) {
                nisaba::Color stroke_col = nisaba::Color::WHITE;
                if (el.style.stroke.has_value()) {
                    stroke_col = *el.style.stroke;
                } else if (el.style.fill.has_value()) {
                    stroke_col = *el.style.fill;
                }
                nisaba::Paint p(stroke_col);
                p.anti_alias = true;
                nisaba::Stroke st(el.style.stroke_width > 0.0f ? el.style.stroke_width : 2.0f);
                canvas->stroke_path(el.path, p, st);
            }
        }

        canvas->restore();
    }
}

class NisabaSvgDocument final : public SvgDocument {
public:
    explicit NisabaSvgDocument(nisaba::svg::SvgDocument doc)
        : doc_(std::move(doc)) {
        const nisaba::Rect vb = doc_.view_box();
        if (vb.width() > 0.0f && vb.height() > 0.0f) {
            view_box_ = vb;
        } else {
            float w = doc_.width() > 0.0f ? doc_.width() : 100.0f;
            float h = doc_.height() > 0.0f ? doc_.height() : 100.0f;
            view_box_ = *nisaba::Rect::from_xywh(0.0f, 0.0f, w, h);
        }
    }

    bool isValid() const override {
        return !doc_.elements().empty();
    }

    Rect getBounds() const override {
        return detail::fromNisabaRect(view_box_);
    }

    void render(Canvas& canvas, const Rect& dst, SvgFit fit,
                const Paint* override_paint, bool is_stroke) override {
        auto* nb_canvas = static_cast<nisaba::ICanvas*>(canvas.getNativeHandle());
        if (!nb_canvas || !isValid() || dst.width <= 0.0f || dst.height <= 0.0f) return;

        const float vw = view_box_.width() > 0.0f ? view_box_.width() : 100.0f;
        const float vh = view_box_.height() > 0.0f ? view_box_.height() : 100.0f;

        float sx = 1.0f, sy = 1.0f, tx = 0.0f, ty = 0.0f;
        if (fit == SvgFit::Stretch) {
            sx = dst.width / vw;
            sy = dst.height / vh;
            tx = dst.x - view_box_.left() * sx;
            ty = dst.y - view_box_.top() * sy;
        } else if (fit == SvgFit::Contain) {
            float s = std::min(dst.width / vw, dst.height / vh);
            sx = sy = s;
            tx = dst.x + (dst.width - vw * s) * 0.5f - view_box_.left() * s;
            ty = dst.y + (dst.height - vh * s) * 0.5f - view_box_.top() * s;
        } else if (fit == SvgFit::Cover) {
            float s = std::max(dst.width / vw, dst.height / vh);
            sx = sy = s;
            tx = dst.x + (dst.width - vw * s) * 0.5f - view_box_.left() * s;
            ty = dst.y + (dst.height - vh * s) * 0.5f - view_box_.top() * s;
        }

        nb_canvas->save();
        if (fit == SvgFit::Cover) {
            nb_canvas->clip_rect(detail::toNisabaRect(dst), nisaba::ClipOp::Intersect);
        }
        nb_canvas->concat(nisaba::Transform::from_row(sx, 0.0f, 0.0f, sy, tx, ty));
        renderInternal(nb_canvas, override_paint, is_stroke);
        nb_canvas->restore();
    }

    void renderNineSlice(Canvas& canvas, const Rect& dst, const SvgSlice& slice,
                         const Paint* override_paint, bool is_stroke) override {
        auto* nb_canvas = static_cast<nisaba::ICanvas*>(canvas.getNativeHandle());
        if (!nb_canvas || !isValid() || dst.width <= 0.0f || dst.height <= 0.0f) return;

        const float vx = view_box_.left();
        const float vy = view_box_.top();
        const float vw = view_box_.width();
        const float vh = view_box_.height();
        if (vw <= 0.0f || vh <= 0.0f) return;

        const float sL = slice.left;
        const float sR = slice.right;
        const float sT = slice.top;
        const float sB = slice.bottom;

        if (sL + sR >= vw || sT + sB >= vh || sL + sR >= dst.width || sT + sB >= dst.height) {
            render(canvas, dst, SvgFit::Stretch, override_paint, is_stroke);
            return;
        }

        const float src_x[4] = { vx, vx + sL, vx + vw - sR, vx + vw };
        const float src_y[4] = { vy, vy + sT, vy + vh - sB, vy + vh };

        const float dst_x[4] = { dst.x, dst.x + sL, dst.right() - sR, dst.right() };
        const float dst_y[4] = { dst.y, dst.y + sT, dst.bottom() - sB, dst.bottom() };

        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                const float sx_min = src_x[col];
                const float sx_max = src_x[col + 1];
                const float sy_min = src_y[row];
                const float sy_max = src_y[row + 1];
                const float sw = sx_max - sx_min;
                const float sh = sy_max - sy_min;

                const float dx_min = dst_x[col];
                const float dx_max = dst_x[col + 1];
                const float dy_min = dst_y[row];
                const float dy_max = dst_y[row + 1];
                const float dw = dx_max - dx_min;
                const float dh = dy_max - dy_min;

                if (sw <= 0.0f || sh <= 0.0f || dw <= 0.0f || dh <= 0.0f) continue;

                nb_canvas->save();
                if (auto clip = nisaba::Rect::from_ltrb(dx_min, dy_min, dx_max, dy_max)) {
                    nb_canvas->clip_rect(*clip, nisaba::ClipOp::Intersect);
                }

                const float scale_x = dw / sw;
                const float scale_y = dh / sh;
                const float tx = dx_min - sx_min * scale_x;
                const float ty = dy_min - sy_min * scale_y;
                nb_canvas->concat(nisaba::Transform::from_row(scale_x, 0.0f, 0.0f, scale_y, tx, ty));

                renderInternal(nb_canvas, override_paint, is_stroke);
                nb_canvas->restore();
            }
        }
    }

private:
    void renderInternal(nisaba::ICanvas* nb_canvas, const Paint* override_paint, bool is_stroke) const {
        // Use custom path traversal when stroking or when a custom shader/stroke Paint override is supplied
        const bool needs_custom_override = is_stroke ||
            (override_paint != nullptr && (
                override_paint->getShader() != nullptr ||
                override_paint->getStyle() != PaintStyle::Fill ||
                override_paint->getImageFilter() != nullptr ||
                override_paint->getColorFilter() != nullptr ||
                override_paint->hasShadow()
            ));

        if (needs_custom_override) {
            drawElementsWithOverride(nb_canvas, doc_.elements(), override_paint, is_stroke);
            return;
        }

        std::optional<nisaba::Color> tint;
        if (override_paint != nullptr) {
            tint = detail::toNisabaColor(override_paint->getColor());
        }

        if (nb_canvas->canvas_kind() == nisaba::CanvasKind::Gpu) {
            doc_.render_gpu(*static_cast<nisaba::gpu::GpuCanvas*>(nb_canvas), nullptr, tint);
        } else {
            doc_.render(*static_cast<nisaba::Canvas*>(nb_canvas), nullptr, tint);
        }
    }

    nisaba::svg::SvgDocument doc_;
    nisaba::Rect view_box_{};
};

} // namespace

std::shared_ptr<SvgDocument> SvgDocument::parse(std::string_view input) {
    std::string s(enki::trim(input));
    if (s.empty()) return nullptr;

    // 1. File path detection (.svg or relative/absolute path without '<')
    if (s.find('<') == std::string::npos &&
        (s.find(".svg") != std::string::npos || s.find('/') != std::string::npos)) {
        std::string resolved = resolveAssetPath(s);
        if (auto doc = nisaba::svg::SvgDocument::from_file(resolved)) {
            if (!doc->elements().empty()) {
                return std::make_shared<NisabaSvgDocument>(std::move(*doc));
            }
        }
        // Also try reading raw file in case it contains a plain path or fragment
        std::ifstream f(resolved);
        if (f.is_open()) {
            std::stringstream ss;
            ss << f.rdbuf();
            std::string raw = ss.str();
            s = std::string(enki::trim(raw));
            if (s.empty()) return nullptr;
        }
    }

    // 2. Raw SVG path data string ('M ... Z') without XML tags
    if (s.find('<') == std::string::npos) {
        auto parsed_path = nisaba::svg::PathParser::parse(s);
        if (!parsed_path || parsed_path->is_empty()) {
            return nullptr;
        }
        nisaba::Rect bounds = parsed_path->compute_tight_bounds().value_or(parsed_path->bounds());
        if (bounds.width() <= 0.0f && bounds.height() <= 0.0f) {
            bounds = *nisaba::Rect::from_xywh(0.0f, 0.0f, 100.0f, 100.0f);
        }

        nisaba::svg::SvgDocument doc;
        doc.set_view_box(bounds);
        doc.set_dimensions(bounds.width(), bounds.height());

        nisaba::svg::SvgElement elem;
        elem.type = nisaba::svg::SvgElementType::Path;
        elem.path = std::move(*parsed_path);
        elem.style.fill = nisaba::Color::WHITE;
        doc.add_element(std::move(elem));

        return std::make_shared<NisabaSvgDocument>(std::move(doc));
    }

    // 3. Full SVG XML or SVG XML fragment
    std::string xml = s;
    if (xml.find("<svg") == std::string::npos && xml.find("<SVG") == std::string::npos) {
        xml = "<svg xmlns=\"http://www.w3.org/2000/svg\">" + xml + "</svg>";
    }

    auto doc = nisaba::svg::SvgDocument::parse(xml);
    if (!doc || doc->elements().empty()) {
        return nullptr;
    }
    return std::make_shared<NisabaSvgDocument>(std::move(*doc));
}

} // namespace enki
