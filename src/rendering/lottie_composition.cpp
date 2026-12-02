/// @file lottie_composition.cpp
/// @brief High-performance Lottie & dotLottie animation composition backed by Nisaba Lottie.

#include "enki/rendering/lottie_composition.hpp"
#include "enki/rendering/canvas.hpp"
#include "enki/rendering/font_manager.hpp"
#include "enki/core/string_utils.hpp"
#include "nisaba_interop.hpp"

#include <nisaba/canvas/canvas_interface.hpp>
#include <nisaba/lottie/animation.hpp>
#include <nisaba/text/font_system.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <span>
#include <unordered_map>

namespace enki {

namespace {

std::shared_ptr<nisaba::text::FontSystem> getSharedFontSystem() {
    auto* raw = static_cast<nisaba::text::FontSystem*>(FontManager::getNativeFontCollection());
    if (!raw) return nullptr;
    // Non-owning shared_ptr aliasing the FontManager singleton lifetime
    return std::shared_ptr<nisaba::text::FontSystem>(std::shared_ptr<void>{}, raw);
}

std::vector<LottieMarker> extractMarkers(const nisaba::lottie::Animation& anim) {
    std::vector<LottieMarker> out;
    const float fps = anim.frame_rate() > 0.0f ? anim.frame_rate() : 60.0f;
    const auto& nb_markers = anim.markers();
    out.reserve(nb_markers.size());
    for (const auto& m : nb_markers) {
        LottieMarker lm;
        lm.name = m.name;
        lm.start_time = m.time / fps;
        lm.end_time = (m.time + m.duration) / fps;
        out.push_back(std::move(lm));
    }
    return out;
}

} // namespace

struct LottieComposition::Impl {
    std::shared_ptr<nisaba::lottie::Animation> animation;
    std::vector<LottieMarker> markers;
    std::string source_path;
    float current_progress = 0.0f;
};

LottieComposition::LottieComposition() : impl_(std::make_unique<Impl>()) {}
LottieComposition::~LottieComposition() = default;

Result<std::shared_ptr<LottieComposition>> LottieComposition::loadFromFile(std::string_view path) {
    std::string path_str = resolveAssetPath(path);
    if (!std::filesystem::exists(path_str)) {
        return Result<std::shared_ptr<LottieComposition>>::err(
            ErrorCode::IOError, "Failed to read Lottie file: " + std::string(path));
    }

    auto anim = nisaba::lottie::Animation::load_from_file(path_str);
    if (!anim) {
        return Result<std::shared_ptr<LottieComposition>>::err(
            ErrorCode::RenderingError, "Failed to parse Lottie animation: " + std::string(path));
    }

    if (auto fs = getSharedFontSystem()) {
        anim->set_font_system(std::move(fs));
    }

    auto comp = std::shared_ptr<LottieComposition>(new LottieComposition());
    comp->impl_->markers = extractMarkers(*anim);
    comp->impl_->animation = std::move(anim);
    comp->impl_->source_path = path_str;
    comp->seek(0.0f);

    return Result<std::shared_ptr<LottieComposition>>::ok(comp);
}

Result<std::shared_ptr<LottieComposition>> LottieComposition::loadFromJson(std::string_view json_content) {
    if (json_content.empty()) {
        return Result<std::shared_ptr<LottieComposition>>::err(
            ErrorCode::InvalidArgument, "JSON content is empty");
    }
    return loadFromMemory(json_content.data(), json_content.size());
}

Result<std::shared_ptr<LottieComposition>> LottieComposition::loadFromMemory(const std::vector<uint8_t>& data) {
    if (data.empty()) {
        return Result<std::shared_ptr<LottieComposition>>::err(
            ErrorCode::InvalidArgument, "Memory data is empty");
    }
    return loadFromMemory(data.data(), data.size());
}

Result<std::shared_ptr<LottieComposition>> LottieComposition::loadFromMemory(const void* data, size_t size) {
    if (!data || size == 0) {
        return Result<std::shared_ptr<LottieComposition>>::err(
            ErrorCode::InvalidArgument, "Invalid data pointer or size");
    }

    auto bytes = std::span<const uint8_t>(static_cast<const uint8_t*>(data), size);
    auto anim = nisaba::lottie::Animation::load_from_bytes(bytes);
    if (!anim) {
        return Result<std::shared_ptr<LottieComposition>>::err(
            ErrorCode::RenderingError, "Failed to parse Lottie animation memory buffer");
    }

    if (auto fs = getSharedFontSystem()) {
        anim->set_font_system(std::move(fs));
    }

    auto comp = std::shared_ptr<LottieComposition>(new LottieComposition());
    comp->impl_->markers = extractMarkers(*anim);
    comp->impl_->animation = std::move(anim);
    comp->seek(0.0f);

    return Result<std::shared_ptr<LottieComposition>>::ok(comp);
}

double LottieComposition::duration() const {
    return impl_->animation ? static_cast<double>(impl_->animation->duration_seconds()) : 0.0;
}

double LottieComposition::durationMs() const {
    return duration() * 1000.0;
}

double LottieComposition::fps() const {
    return impl_->animation ? static_cast<double>(impl_->animation->frame_rate()) : 0.0;
}

double LottieComposition::inPoint() const {
    return impl_->animation ? static_cast<double>(impl_->animation->in_point()) : 0.0;
}

double LottieComposition::outPoint() const {
    return impl_->animation ? static_cast<double>(impl_->animation->out_point()) : 0.0;
}

double LottieComposition::frameCount() const {
    if (!impl_->animation) return 0.0;
    return static_cast<double>(impl_->animation->total_frames());
}

Size LottieComposition::getSize() const {
    if (!impl_->animation) return Size{0.0f, 0.0f};
    return Size{impl_->animation->width(), impl_->animation->height()};
}

float LottieComposition::getWidth() const {
    return getSize().width;
}

float LottieComposition::getHeight() const {
    return getSize().height;
}

const std::vector<LottieMarker>& LottieComposition::getMarkers() const {
    return impl_->markers;
}

std::optional<LottieMarker> LottieComposition::getMarker(std::string_view name) const {
    for (const auto& marker : impl_->markers) {
        if (marker.name == name) {
            return marker;
        }
    }
    return std::nullopt;
}

void LottieComposition::seek(float progress) {
    if (!impl_->animation) return;
    float clamped = std::clamp(progress, 0.0f, 1.0f);
    impl_->current_progress = clamped;
    const float frame = impl_->animation->in_point() + clamped * impl_->animation->total_frames();
    impl_->animation->seek_frame(frame);
}

void LottieComposition::seekFrame(double frame_index) {
    if (!impl_->animation) return;
    impl_->animation->seek_frame(static_cast<float>(frame_index));
}

void LottieComposition::seekTime(double seconds) {
    if (!impl_->animation) return;
    const float frame = impl_->animation->in_point() +
        static_cast<float>(seconds * static_cast<double>(impl_->animation->frame_rate()));
    impl_->animation->seek_frame(frame);
}

void LottieComposition::setColor(std::string_view node_name, Color color) {
    if (!impl_->animation) return;
    (void)impl_->animation->set_color_override(node_name, detail::toNisabaColor(color));
}

void LottieComposition::setOpacity(std::string_view node_name, float opacity) {
    if (!impl_->animation) return;
    const float clamped_op = std::clamp(opacity, 0.0f, 1.0f) * 100.0f;
    (void)impl_->animation->set_scalar_override(node_name, clamped_op);
}

void LottieComposition::render(Canvas& canvas, const Rect& dst, uint32_t render_flags) const {
    (void)render_flags;
    if (!impl_->animation) return;
    auto* nb_canvas = static_cast<nisaba::ICanvas*>(canvas.getNativeHandle());
    if (!nb_canvas) return;

    impl_->animation->render(
        *nb_canvas,
        impl_->animation->sought_frame(),
        detail::toNisabaRect(dst),
        true
    );
}

void* LottieComposition::getNativeAnimation() const {
    return impl_->animation.get();
}

// ════════════════════════════════════════════════════════════════
// LottieCache Implementation
// ════════════════════════════════════════════════════════════════

namespace {
    std::mutex g_lottie_cache_mutex;
    std::unordered_map<std::string, std::shared_ptr<LottieComposition>> g_lottie_cache;
}

std::shared_ptr<LottieComposition> LottieCache::getOrLoad(std::string_view path) {
    std::string key(path);
    {
        std::lock_guard<std::mutex> lock(g_lottie_cache_mutex);
        auto it = g_lottie_cache.find(key);
        if (it != g_lottie_cache.end()) {
            return it->second;
        }
    }

    auto res = LottieComposition::loadFromFile(path);
    if (res.isOk()) {
        std::lock_guard<std::mutex> lock(g_lottie_cache_mutex);
        g_lottie_cache[key] = res.value();
        return res.value();
    }

    return nullptr;
}

void LottieCache::put(std::string_view key, std::shared_ptr<LottieComposition> comp) {
    std::lock_guard<std::mutex> lock(g_lottie_cache_mutex);
    g_lottie_cache[std::string(key)] = std::move(comp);
}

std::shared_ptr<LottieComposition> LottieCache::get(std::string_view key) {
    std::lock_guard<std::mutex> lock(g_lottie_cache_mutex);
    auto it = g_lottie_cache.find(std::string(key));
    if (it != g_lottie_cache.end()) {
        return it->second;
    }
    return nullptr;
}

void LottieCache::clear() {
    std::lock_guard<std::mutex> lock(g_lottie_cache_mutex);
    g_lottie_cache.clear();
}

size_t LottieCache::count() {
    std::lock_guard<std::mutex> lock(g_lottie_cache_mutex);
    return g_lottie_cache.size();
}

} // namespace enki
