/// @file path_morph.cpp
/// @brief Vector SVG path morphing engine implementation using Nisaba.

#include "enki/animation/path_morph.hpp"
#include "../rendering/nisaba_interop.hpp"

#include <nisaba/canvas/canvas_interface.hpp>
#include <nisaba/path/path.hpp>
#include <nisaba/path/path_measure.hpp>
#include <nisaba/svg/path_parser.hpp>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <string>
#include <unordered_map>

namespace enki {

namespace {

std::vector<Point> sampleNisabaPath(const nisaba::Path& path, size_t count) {
    std::vector<Point> points;
    points.reserve(count);

    if (path.is_empty() || count < 2) {
        return points;
    }

    // Pass 1: Compute total path length across all contours
    nisaba::PathMeasure measure(path, false);
    std::vector<float> contour_lengths;
    float total_length = 0.0f;

    do {
        float len = measure.length();
        contour_lengths.push_back(len);
        total_length += len;
    } while (measure.next_contour());

    if (total_length <= 0.0f) {
        const nisaba::Rect b = path.bounds();
        const float cx = (b.left() + b.right()) * 0.5f;
        const float cy = (b.top() + b.bottom()) * 0.5f;
        for (size_t i = 0; i < count; ++i) {
            points.push_back({cx, cy});
        }
        return points;
    }

    // Pass 2: Single-pass linear sampling across contours
    measure.set_path(path, false);
    size_t current_contour_idx = 0;
    float current_contour_start = 0.0f;
    float current_contour_len = contour_lengths.empty() ? 0.0f : contour_lengths[0];

    for (size_t i = 0; i < count; ++i) {
        float target_d = (static_cast<float>(i) / static_cast<float>(count - 1)) * total_length;
        if (target_d >= total_length) target_d = std::max(0.0f, total_length - 0.001f);

        while (current_contour_idx + 1 < contour_lengths.size() &&
               target_d > current_contour_start + current_contour_len) {
            current_contour_start += current_contour_len;
            current_contour_idx++;
            measure.next_contour();
            current_contour_len = contour_lengths[current_contour_idx];
        }

        float dist_in_contour = std::clamp(target_d - current_contour_start, 0.0f, current_contour_len);
        nisaba::Point pos{0.0f, 0.0f};
        (void)measure.get_pos_tan(dist_in_contour, &pos, nullptr);
        points.push_back({pos.x, pos.y});
    }

    return points;
}

struct SampledSvgEntry {
    std::vector<Point> points;
    Rect bounds{0, 0, 100, 100};
    bool is_closed = false;
};

static std::unordered_map<std::string, SampledSvgEntry> s_svg_sample_cache;
static std::mutex s_svg_sample_mutex;

static bool getOrSampleSvg(std::string_view svg_str, size_t count, SampledSvgEntry& out_entry) {
    std::string key;
    key.reserve(svg_str.size() + 16);
    key.append(svg_str);
    key.push_back('#');
    key.append(std::to_string(count));

    {
        std::lock_guard<std::mutex> lock(s_svg_sample_mutex);
        auto it = s_svg_sample_cache.find(key);
        if (it != s_svg_sample_cache.end()) {
            out_entry = it->second;
            return true;
        }
    }

    auto parsed = nisaba::svg::PathParser::parse(svg_str);
    if (!parsed) {
        return false;
    }

    SampledSvgEntry entry;
    entry.points = sampleNisabaPath(*parsed, count);
    nisaba::Rect b = parsed->bounds();
    if (b.width() <= 0.0f && b.height() <= 0.0f) {
        entry.bounds = Rect{0.0f, 0.0f, 100.0f, 100.0f};
    } else {
        entry.bounds = Rect{b.left(), b.top(), b.width(), b.height()};
    }
    entry.is_closed = (svg_str.find('Z') != std::string_view::npos ||
                       svg_str.find('z') != std::string_view::npos);

    {
        std::lock_guard<std::mutex> lock(s_svg_sample_mutex);
        s_svg_sample_cache.emplace(std::move(key), entry);
    }

    out_entry = std::move(entry);
    return true;
}

} // namespace

PathMorph::PathMorph(std::string_view from_svg_path, std::string_view to_svg_path, size_t sample_points) {
    size_t count = std::clamp(sample_points, static_cast<size_t>(10), static_cast<size_t>(300));
    SampledSvgEntry entry_a, entry_b;
    if (getOrSampleSvg(from_svg_path, count, entry_a) && getOrSampleSvg(to_svg_path, count, entry_b)) {
        points_a_ = std::move(entry_a.points);
        points_b_ = std::move(entry_b.points);
        is_closed_ = entry_a.is_closed && entry_b.is_closed;

        float min_x = std::min(entry_a.bounds.x, entry_b.bounds.x);
        float min_y = std::min(entry_a.bounds.y, entry_b.bounds.y);
        float max_x = std::max(entry_a.bounds.right(), entry_b.bounds.right());
        float max_y = std::max(entry_a.bounds.bottom(), entry_b.bounds.bottom());
        bounds_union_ = Rect{min_x, min_y, std::max(1.0f, max_x - min_x), std::max(1.0f, max_y - min_y)};
        is_valid_ = (points_a_.size() == count && points_b_.size() == count);
    }
}

PathMorph::PathMorph(const Path& from_path, const Path& to_path, size_t sample_points) {
    const auto* path_a = static_cast<const nisaba::Path*>(from_path.getNativeHandle());
    const auto* path_b = static_cast<const nisaba::Path*>(to_path.getNativeHandle());

    if (path_a && path_b) {
        resample(path_a, path_b, sample_points);
    }
}

void PathMorph::resample(const void* path_a_ptr, const void* path_b_ptr, size_t samples) {
    const auto& pa = *static_cast<const nisaba::Path*>(path_a_ptr);
    const auto& pb = *static_cast<const nisaba::Path*>(path_b_ptr);

    size_t count = std::clamp(samples, static_cast<size_t>(10), static_cast<size_t>(300));

    points_a_ = sampleNisabaPath(pa, count);
    points_b_ = sampleNisabaPath(pb, count);

    if (points_a_.size() == count && points_b_.size() == count) {
        is_valid_ = true;

        nisaba::PathMeasure ma(pa, false);
        nisaba::PathMeasure mb(pb, false);
        is_closed_ = ma.is_closed() && mb.is_closed();

        const nisaba::Rect ba = pa.bounds();
        const nisaba::Rect bb = pb.bounds();
        const float min_x = std::min(ba.left(), bb.left());
        const float min_y = std::min(ba.top(), bb.top());
        const float max_x = std::max(ba.right(), bb.right());
        const float max_y = std::max(ba.bottom(), bb.bottom());
        if (max_x <= min_x && max_y <= min_y) {
            bounds_union_ = Rect{0.0f, 0.0f, 100.0f, 100.0f};
        } else {
            bounds_union_ = Rect{min_x, min_y, max_x - min_x, max_y - min_y};
        }
    }
}

std::shared_ptr<Path> PathMorph::evaluate(float t) const {
    if (!is_valid_ || points_a_.empty() || points_b_.empty()) {
        return std::make_shared<Path>();
    }

    float clamped_t = std::clamp(t, 0.0f, 1.0f);
    auto res = std::make_shared<Path>();

    size_t n = points_a_.size();
    for (size_t i = 0; i < n; ++i) {
        float x = (1.0f - clamped_t) * points_a_[i].x + clamped_t * points_b_[i].x;
        float y = (1.0f - clamped_t) * points_a_[i].y + clamped_t * points_b_[i].y;

        if (i == 0) {
            res->moveTo(x, y);
        } else {
            res->lineTo(x, y);
        }
    }

    if (is_closed_) {
        res->close();
    }

    return res;
}

void PathMorph::render(Canvas& canvas, const Rect& dst, float t, const Paint& paint, bool is_stroke) const {
    if (!is_valid_ || dst.size().isEmpty()) return;

    auto morphed_path = evaluate(t);
    if (!morphed_path) return;

    auto* nb_canvas = static_cast<nisaba::ICanvas*>(canvas.getNativeHandle());
    if (!nb_canvas) return;

    const auto* nb_path = static_cast<const nisaba::Path*>(morphed_path->getNativeHandle());
    if (!nb_path || nb_path->is_empty()) return;

    nb_canvas->save();

    // Scale and center into dst
    float bw = std::max(1.0f, bounds_union_.width);
    float bh = std::max(1.0f, bounds_union_.height);

    float sx = dst.width / bw;
    float sy = dst.height / bh;
    float scale = std::min(sx, sy);

    float ox = dst.x + (dst.width - bw * scale) * 0.5f;
    float oy = dst.y + (dst.height - bh * scale) * 0.5f;

    nb_canvas->translate(ox, oy);
    nb_canvas->scale(scale, scale);
    nb_canvas->translate(-bounds_union_.x, -bounds_union_.y);

    nisaba::Paint nb_paint(detail::toNisabaColor(paint.getColor()));
    nb_paint.anti_alias = true;

    if (is_stroke) {
        nisaba::Stroke stroke;
        float sw = paint.getStrokeWidth();
        stroke.width = (sw > 0.0f ? sw / scale : 2.0f / scale);
        stroke.line_cap = nisaba::LineCap::Round;
        stroke.line_join = nisaba::LineJoin::Round;
        nb_canvas->stroke_path(*nb_path, nb_paint, stroke);
    } else {
        nb_canvas->fill_path(*nb_path, nb_paint);
    }

    nb_canvas->restore();
}

} // namespace enki
