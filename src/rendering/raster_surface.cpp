/// @file raster_surface.cpp
/// @brief Offscreen CPU raster surface implementation using Nisaba.

#include "enki/rendering/raster_surface.hpp"
#include "nisaba_interop.hpp"

#include <nisaba/canvas/canvas.hpp>
#include <nisaba/canvas/pixmap.hpp>

#include <utility>

namespace enki {

extern std::unique_ptr<Canvas> createCanvasWrapper(void* nisaba_icanvas);

struct RasterSurface::Impl {
    int width = 0;
    int height = 0;
    nisaba::Pixmap pixmap;
    std::unique_ptr<nisaba::Canvas> nb_canvas;
    std::unique_ptr<Canvas> canvas_wrapper;
};

RasterSurface::RasterSurface(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
RasterSurface::~RasterSurface() = default;

std::unique_ptr<RasterSurface> RasterSurface::create(int width, int height) {
    if (width <= 0 || height <= 0) {
        return nullptr;
    }
    auto pm = nisaba::Pixmap::create(
        static_cast<uint32_t>(width),
        static_cast<uint32_t>(height),
        nisaba::PixelFormat::RGBA8888
    );
    if (!pm) {
        return nullptr;
    }

    auto impl = std::make_unique<Impl>();
    impl->width = width;
    impl->height = height;
    impl->pixmap = std::move(*pm);
    impl->nb_canvas = std::make_unique<nisaba::Canvas>(impl->pixmap);
    impl->canvas_wrapper = createCanvasWrapper(static_cast<nisaba::ICanvas*>(impl->nb_canvas.get()));
    if (!impl->canvas_wrapper) {
        return nullptr;
    }
    return std::unique_ptr<RasterSurface>(new RasterSurface(std::move(impl)));
}

Canvas& RasterSurface::canvas() {
    return *impl_->canvas_wrapper;
}

int RasterSurface::width() const {
    return impl_ ? impl_->width : 0;
}

int RasterSurface::height() const {
    return impl_ ? impl_->height : 0;
}

Color RasterSurface::readPixel(int x, int y) const {
    if (!impl_) {
        return 0;
    }
    if (x < 0 || y < 0 || x >= impl_->width || y >= impl_->height) {
        return 0;
    }
    auto px = impl_->pixmap.pixel(
        static_cast<uint32_t>(x),
        static_cast<uint32_t>(y)
    );
    if (!px) {
        return 0;
    }
    return detail::fromNisabaPremulU8(*px);
}

bool RasterSurface::savePng(const std::string& path) const {
    if (!impl_ || path.empty()) {
        return false;
    }
    return impl_->pixmap.save_png(path);
}

} // namespace enki
