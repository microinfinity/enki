/// @file path.cpp
/// @brief Path implementation using Nisaba.

#include "enki/rendering/path.hpp"
#include "nisaba_interop.hpp"

#include <nisaba/path/path.hpp>
#include <nisaba/path/path_builder.hpp>
#include <nisaba/svg/path_parser.hpp>

#include <string>

namespace enki {

struct Path::Impl {
    nisaba::PathBuilder builder;
    mutable nisaba::Path cached_path;
    mutable bool dirty = true;

    const nisaba::Path& materialize() const {
        if (dirty) {
            nisaba::PathBuilder copy = builder;
            auto finished = copy.finish();
            if (finished) {
                cached_path = std::move(*finished);
            } else {
                cached_path.reset();
            }
            dirty = false;
        }
        return cached_path;
    }

    void resetFromPath(const nisaba::Path& p) {
        builder.clear();
        if (!p.is_empty()) {
            builder.push_path(p);
        }
        cached_path = p;
        dirty = false;
    }
};

Path::Path() : impl_(std::make_unique<Impl>()) {}

Path::~Path() = default;

Path::Path(Path&& other) noexcept = default;
Path& Path::operator=(Path&& other) noexcept = default;

void Path::moveTo(float x, float y) {
    impl_->builder.move_to(x, y);
    impl_->dirty = true;
}

void Path::lineTo(float x, float y) {
    impl_->builder.line_to(x, y);
    impl_->dirty = true;
}

void Path::quadTo(float x1, float y1, float x2, float y2) {
    impl_->builder.quad_to(x1, y1, x2, y2);
    impl_->dirty = true;
}

void Path::cubicTo(float x1, float y1, float x2, float y2, float x3, float y3) {
    impl_->builder.cubic_to(x1, y1, x2, y2, x3, y3);
    impl_->dirty = true;
}

void Path::close() {
    impl_->builder.close();
    impl_->dirty = true;
}

void Path::addRect(const Rect& rect) {
    impl_->builder.push_rect(detail::toNisabaRect(rect));
    impl_->dirty = true;
}

void Path::addCircle(float x, float y, float radius) {
    if (radius > 0.0f) {
        impl_->builder.push_circle(x, y, radius);
        impl_->dirty = true;
    }
}

void Path::addRoundRect(const Rect& rect, const BorderRadius& radius) {
    impl_->builder.push_rrect(detail::toNisabaRRect(rect, radius));
    impl_->dirty = true;
}

std::optional<Path> Path::fromSvgString(std::string_view svg_d) {
    if (svg_d.empty()) return std::nullopt;
    auto parsed = nisaba::svg::PathParser::parse(svg_d);
    if (!parsed) {
        return std::nullopt;
    }
    Path out;
    out.impl_->resetFromPath(*parsed);
    return out;
}

void Path::reset() {
    impl_->builder.clear();
    impl_->cached_path.reset();
    impl_->dirty = false;
}

void Path::transform(float sx, float sy, float tx, float ty) {
    const nisaba::Path& cur = impl_->materialize();
    if (cur.is_empty()) return;
    nisaba::Transform ts = nisaba::Transform::from_row(sx, 0.0f, 0.0f, sy, tx, ty);
    auto transformed = cur.transform(ts);
    if (transformed) {
        impl_->resetFromPath(*transformed);
    }
}

bool Path::isEmpty() const {
    return impl_->materialize().is_empty();
}

Rect Path::getBounds() const {
    const nisaba::Path& p = impl_->materialize();
    if (p.is_empty()) return Rect{0.0f, 0.0f, 0.0f, 0.0f};
    return detail::fromNisabaRect(p.bounds());
}

Rect Path::computeTightBounds() const {
    const nisaba::Path& p = impl_->materialize();
    if (p.is_empty()) return Rect{0.0f, 0.0f, 0.0f, 0.0f};
    if (auto tight = p.compute_tight_bounds()) {
        return detail::fromNisabaRect(*tight);
    }
    return detail::fromNisabaRect(p.bounds());
}

void* Path::getNativeHandle() const {
    return const_cast<nisaba::Path*>(&impl_->materialize());
}

}  // namespace enki
