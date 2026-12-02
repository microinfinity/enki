/// @file image.cpp
/// @brief Image implementation using Nisaba.

#include "enki/rendering/image.hpp"
#include "enki/core/string_utils.hpp"

#include <nisaba/canvas/pixmap.hpp>
#include <nisaba/image/image_io.hpp>

#include <cstring>
#include <span>

namespace enki {

struct Image::Impl {
    nisaba::Pixmap pixmap;
};

Image::Image() : impl_(std::make_unique<Impl>()) {}
Image::~Image() = default;

Result<std::shared_ptr<Image>> Image::loadFromFile(std::string_view path) {
    std::string resolved = resolveAssetPath(path);
    auto decoded = nisaba::image::load_image_file(resolved);
    if (!decoded) {
        return Result<std::shared_ptr<Image>>::err(
            ErrorCode::IOError, "Failed to load image file: " + std::string(path));
    }

    auto img = std::shared_ptr<Image>(new Image());
    img->impl_->pixmap = std::move(*decoded);
    return Result<std::shared_ptr<Image>>::ok(img);
}

Result<std::shared_ptr<Image>> Image::loadFromMemory(const std::vector<uint8_t>& data) {
    auto decoded = nisaba::image::load_image_from_memory(
        std::span<const uint8_t>(data.data(), data.size()));
    if (!decoded) {
        return Result<std::shared_ptr<Image>>::err(
            ErrorCode::RenderingError, "Failed to decode image from memory");
    }

    auto img = std::shared_ptr<Image>(new Image());
    img->impl_->pixmap = std::move(*decoded);
    return Result<std::shared_ptr<Image>>::ok(img);
}

std::shared_ptr<Image> Image::createFromPixels(const uint8_t* rgba, int width, int height, size_t rowBytes) {
    if (!rgba || width <= 0 || height <= 0) return nullptr;
    const size_t tight_row = static_cast<size_t>(width) * 4;
    if (rowBytes == 0) rowBytes = tight_row;

    auto pm = nisaba::Pixmap::create(
        static_cast<uint32_t>(width),
        static_cast<uint32_t>(height),
        nisaba::PixelFormat::RGBA8888
    );
    if (!pm) return nullptr;

    uint8_t* dst = pm->data_mut();
    for (int y = 0; y < height; ++y) {
        std::memcpy(dst + static_cast<size_t>(y) * tight_row,
                    rgba + static_cast<size_t>(y) * rowBytes,
                    tight_row);
    }

    auto img = std::shared_ptr<Image>(new Image());
    img->impl_->pixmap = std::move(*pm);
    return img;
}

int Image::getWidth() const {
    return impl_ ? static_cast<int>(impl_->pixmap.width()) : 0;
}

int Image::getHeight() const {
    return impl_ ? static_cast<int>(impl_->pixmap.height()) : 0;
}

Size Image::getSize() const {
    return {static_cast<float>(getWidth()), static_cast<float>(getHeight())};
}

void* Image::getNativeHandle() const {
    return impl_ && impl_->pixmap.width() > 0 && impl_->pixmap.height() > 0
        ? &impl_->pixmap
        : nullptr;
}

}  // namespace enki
