/// @file paint.cpp
/// @brief Paint, Gradient, ImageFilter, and ColorFilter implementation using Nisaba.

#include "enki/rendering/paint.hpp"
#include "nisaba_interop.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace enki {

namespace {

class NisabaShaderWrapper : public Shader {
public:
    explicit NisabaShaderWrapper(nisaba::Shader shader) {
        handle_.is_custom = false;
        handle_.shader = std::move(shader);
    }
    void* getNativeHandle() const override { return const_cast<detail::NisabaShaderHandle*>(&handle_); }
private:
    detail::NisabaShaderHandle handle_;
};

class NisabaImageFilterWrapper : public ImageFilter {
public:
    NisabaImageFilterWrapper(nisaba::effects::ImageFilter filter, float blur_sigma = 0.0f) {
        handle_.filter = std::move(filter);
        handle_.blur_sigma = blur_sigma;
    }
    void* getNativeHandle() const override { return const_cast<detail::NisabaImageFilterHandle*>(&handle_); }
private:
    detail::NisabaImageFilterHandle handle_;
};

class NisabaColorFilterWrapper : public ColorFilter {
public:
    explicit NisabaColorFilterWrapper(nisaba::effects::ColorEffect effect) {
        handle_.effect = std::move(effect);
    }
    void* getNativeHandle() const override { return const_cast<detail::NisabaColorFilterHandle*>(&handle_); }
private:
    detail::NisabaColorFilterHandle handle_;
};

std::vector<nisaba::GradientStop> buildStops(
    const std::vector<Color>& colors,
    const std::vector<float>& stops
) {
    std::vector<nisaba::GradientStop> out;
    out.reserve(colors.size());
    const size_t n = colors.size();
    for (size_t i = 0; i < n; ++i) {
        float pos = 0.0f;
        if (stops.size() == n) {
            pos = stops[i];
        } else if (n > 1) {
            pos = static_cast<float>(i) / static_cast<float>(n - 1);
        }
        out.push_back(nisaba::GradientStop::create(pos, detail::toNisabaColor(colors[i])));
    }
    return out;
}

} // namespace

Paint::Paint() = default;

// ════════════════════════════════════════════════════════════════
// Gradient Implementations
// ════════════════════════════════════════════════════════════════

std::shared_ptr<Shader> Gradient::linear(
    Point start,
    Point end,
    const std::vector<Color>& colors,
    const std::vector<float>& stops
) {
    if (colors.empty()) return nullptr;
    auto nb_stops = buildStops(colors, stops);
    auto grad = nisaba::LinearGradient::create(
        nisaba::Point::from_xy(start.x, start.y),
        nisaba::Point::from_xy(end.x, end.y),
        std::move(nb_stops),
        nisaba::SpreadMode::Pad
    );
    if (!grad) {
        return std::make_shared<NisabaShaderWrapper>(
            nisaba::Shader::from_color(detail::toNisabaColor(colors.front()))
        );
    }
    return std::make_shared<NisabaShaderWrapper>(nisaba::Shader(std::move(*grad)));
}

std::shared_ptr<Shader> Gradient::radial(
    Point center,
    float radius,
    const std::vector<Color>& colors,
    const std::vector<float>& stops
) {
    if (colors.empty() || radius <= 0.0f) return nullptr;
    auto nb_stops = buildStops(colors, stops);
    auto grad = nisaba::RadialGradient::create(
        nisaba::Point::from_xy(center.x, center.y),
        radius,
        std::move(nb_stops),
        nisaba::SpreadMode::Pad
    );
    if (!grad) {
        return std::make_shared<NisabaShaderWrapper>(
            nisaba::Shader::from_color(detail::toNisabaColor(colors.front()))
        );
    }
    return std::make_shared<NisabaShaderWrapper>(nisaba::Shader(std::move(*grad)));
}

std::shared_ptr<Shader> Gradient::sweep(
    Point center,
    const std::vector<Color>& colors,
    const std::vector<float>& stops
) {
    if (colors.empty()) return nullptr;
    auto nb_stops = buildStops(colors, stops);
    auto grad = nisaba::SweepGradient::create(
        nisaba::Point::from_xy(center.x, center.y),
        0.0f,
        360.0f,
        std::move(nb_stops),
        nisaba::SpreadMode::Pad
    );
    if (!grad) {
        return std::make_shared<NisabaShaderWrapper>(
            nisaba::Shader::from_color(detail::toNisabaColor(colors.front()))
        );
    }
    return std::make_shared<NisabaShaderWrapper>(nisaba::Shader(std::move(*grad)));
}

std::shared_ptr<ImageFilter> ImageFilter::blur(float sigmaX, float sigmaY) {
    struct BlurKey {
        float x, y;
        bool operator==(const BlurKey& o) const noexcept { return x == o.x && y == o.y; }
    };
    struct BlurHash {
        size_t operator()(const BlurKey& k) const noexcept {
            return std::hash<float>()(k.x) ^ (std::hash<float>()(k.y) << 1);
        }
    };
    static std::unordered_map<BlurKey, std::shared_ptr<ImageFilter>, BlurHash> s_blur_cache;

    BlurKey key{sigmaX, sigmaY};
    auto it = s_blur_cache.find(key);
    if (it != s_blur_cache.end()) {
        return it->second;
    }

    auto filter = nisaba::effects::ImageFilter::blur(sigmaX, sigmaY);
    auto res = std::make_shared<NisabaImageFilterWrapper>(std::move(filter), std::max(sigmaX, sigmaY));
    s_blur_cache[key] = res;
    return res;
}

std::shared_ptr<ColorFilter> ColorFilter::mode(Color color, BlendMode mode) {
    auto eff = nisaba::effects::ColorEffect::mode(
        detail::toNisabaColor(color),
        detail::toNisabaBlendMode(mode)
    );
    return std::make_shared<NisabaColorFilterWrapper>(std::move(eff));
}

std::shared_ptr<ColorFilter> ColorFilter::matrix(const float matrix[20]) {
    if (!matrix) return nullptr;
    std::array<float, 20> arr{};
    for (int i = 0; i < 20; ++i) {
        arr[i] = matrix[i];
    }
    // Preserve compatibility with Skia-style 0..255 translation offsets in column 4.
    if (std::abs(arr[4]) > 1.0f || std::abs(arr[9]) > 1.0f ||
        std::abs(arr[14]) > 1.0f || std::abs(arr[19]) > 1.0f) {
        arr[4] /= 255.0f;
        arr[9] /= 255.0f;
        arr[14] /= 255.0f;
        arr[19] /= 255.0f;
    }
    auto eff = nisaba::effects::ColorEffect::from_matrix(nisaba::effects::ColorMatrix(arr));
    return std::make_shared<NisabaColorFilterWrapper>(std::move(eff));
}

std::shared_ptr<ColorFilter> ColorFilter::matrix(const std::vector<float>& matrix) {
    if (matrix.size() < 20) return nullptr;
    return ColorFilter::matrix(matrix.data());
}

std::shared_ptr<ColorFilter> ColorFilter::grayscale() {
    return std::make_shared<NisabaColorFilterWrapper>(nisaba::effects::ColorEffect::grayscale());
}

std::shared_ptr<ColorFilter> ColorFilter::sepia() {
    return std::make_shared<NisabaColorFilterWrapper>(nisaba::effects::ColorEffect::sepia());
}

std::shared_ptr<ColorFilter> ColorFilter::invert() {
    return std::make_shared<NisabaColorFilterWrapper>(nisaba::effects::ColorEffect::invert());
}

std::shared_ptr<ColorFilter> ColorFilter::tint(Color color, float strength) {
    (void)strength;
    return ColorFilter::mode(color, BlendMode::SrcATop);
}

std::shared_ptr<ColorFilter> ColorFilter::linearToSrgbGamma() {
    return std::make_shared<NisabaColorFilterWrapper>(nisaba::effects::ColorEffect::linear_to_srgb());
}

std::shared_ptr<ColorFilter> ColorFilter::srgbToLinearGamma() {
    return std::make_shared<NisabaColorFilterWrapper>(nisaba::effects::ColorEffect::srgb_to_linear());
}

} // namespace enki
