/// @file font_manager.cpp
/// @brief Custom font loading and FontSystem singleton backed by Nisaba.

#include "enki/rendering/font_manager.hpp"
#include "enki/core/string_utils.hpp"

#include <nisaba/text/font_system.hpp>

#include <cstdint>
#include <memory>
#include <span>

namespace enki {

namespace {

std::unique_ptr<nisaba::text::FontSystem> g_font_system;

nisaba::text::FontSystem& ensureFontSystem() {
    if (!g_font_system) {
#if defined(__EMSCRIPTEN__)
        g_font_system = std::make_unique<nisaba::text::FontSystem>();
        (void)g_font_system->load_font_file("/assets/fonts/Enki-Regular.ttf", 0, "sans-serif");
        (void)g_font_system->load_font_file("/assets/fonts/Enki-Bold.ttf", 0, "sans-serif");
#else
        g_font_system = std::make_unique<nisaba::text::FontSystem>(
            nisaba::text::FontSystem::with_system_fonts(true)
        );
#endif
    }
    return *g_font_system;
}

} // namespace

bool FontManager::loadFont(const std::string& path, const std::string& alias) {
    auto& fs = ensureFontSystem();
    std::string resolved = resolveAssetPath(path);
    return fs.load_font_file(resolved, 0, alias).has_value();
}

bool FontManager::loadFontFromMemory(const void* data, size_t size, const std::string& alias) {
    if (!data || size == 0) return false;
    auto& fs = ensureFontSystem();
    auto bytes = std::span<const uint8_t>(static_cast<const uint8_t*>(data), size);
    return fs.load_font_data(bytes, 0, alias).has_value();
}

void* FontManager::getNativeFontCollection() {
    return &ensureFontSystem();
}

} // namespace enki
