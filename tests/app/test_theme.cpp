/// @file test_theme.cpp
/// @brief Unit tests for ENKI Sovereign ThemeData, OS ThemeManager, and ThemeBuilder.

#include "enki/app/theme.hpp"
#include "enki/tree/element.hpp"
#include "enki/widgets/container.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>

using namespace enki;

namespace {
inline uint8_t colA(Color c) { return static_cast<uint8_t>((c >> 24) & 0xFF); }
inline uint8_t colR(Color c) { return static_cast<uint8_t>((c >> 16) & 0xFF); }
inline uint8_t colG(Color c) { return static_cast<uint8_t>((c >> 8)  & 0xFF); }
inline uint8_t colB(Color c) { return static_cast<uint8_t>(c & 0xFF); }
} // namespace

void test_color_utilities() {
    uint8_t r = 0, g = 0, b = 0;
    assert(theme_colors::parseHexRgb("#3B82F6", r, g, b));
    assert(r == 0x3B && g == 0x82 && b == 0xF6);

    assert(theme_colors::parseHexRgb("FF00AA", r, g, b));
    assert(r == 0xFF && g == 0x00 && b == 0xAA);

    assert(!theme_colors::parseHexRgb("bad", r, g, b));

    Color c = theme_colors::withAlpha(0xFF112233, 0.5f);
    assert(colR(c) == 0x11 && colG(c) == 0x22 && colB(c) == 0x33);
    assert(colA(c) >= 127 && colA(c) <= 128);

    Color mid = theme_colors::lerpColor(0xFF000000, 0xFFFFFFFF, 0.5f);
    assert(colR(mid) >= 127 && colR(mid) <= 128);
    assert(colG(mid) >= 127 && colG(mid) <= 128);
    assert(colB(mid) >= 127 && colB(mid) <= 128);

    printf("  [PASS] color utilities\n");
}

void test_theme_factories_and_lerp() {
    auto light = ThemeData::light();
    assert(light.mode == ThemeMode::Light);
    assert(!light.is_dark);
    assert(light.colorScheme.background == light.background);

    auto dark = ThemeData::dark();
    assert(dark.mode == ThemeMode::Dark);
    assert(dark.is_dark);
    assert(dark.colorScheme.background == dark.background);

    auto live = ThemeData::live(0x3B, 0x82, 0xF6, 0.85f);
    assert(live.mode == ThemeMode::Live);
    assert(live.is_dark);
    assert(colR(live.seed_color) == 0x3B && colG(live.seed_color) == 0x82 && colB(live.seed_color) == 0xF6);
    assert(std::fabs(live.apps_opacity - 0.85f) < 0.01f);

    auto blended = ThemeData::lerp(light, dark, 0.5f);
    assert(blended.background != light.background);
    assert(blended.background != dark.background);

    auto at_zero = ThemeData::lerp(light, dark, 0.0f);
    assert(at_zero.background == light.background);

    auto at_one = ThemeData::lerp(light, dark, 1.0f);
    assert(at_one.background == dark.background);

    printf("  [PASS] theme factories (light/dark/live) & lerp\n");
}

void test_os_detection_and_modes() {
    SystemThemeInfo sys = ThemeManager::detectSystemTheme();
    assert(sys.mode == ThemeMode::Dark || sys.mode == ThemeMode::Light || sys.mode == ThemeMode::Live);
    assert(!ThemeManager::sourceName(sys.source).empty());
    assert(!ThemeManager::modeName(sys.mode).empty());
    printf("  [INFO] Detected OS theme: mode=%.*s, source=%.*s, opacity=%.2f\n",
           static_cast<int>(ThemeManager::modeName(sys.mode).size()),
           ThemeManager::modeName(sys.mode).data(),
           static_cast<int>(ThemeManager::sourceName(sys.source).size()),
           ThemeManager::sourceName(sys.source).data(),
           sys.apps_opacity);

    int notifications = 0;
    ThemeMode last_mode = ThemeMode::System;
    SlotId slot = ThemeManager::onThemeChanged().connect([&](const ThemeData& t) {
        ++notifications;
        last_mode = t.mode;
    });

    ThemeManager::setMode(ThemeMode::Dark);
    assert(ThemeManager::isDark());
    assert(ThemeManager::mode() == ThemeMode::Dark);

    ThemeManager::setMode(ThemeMode::Light);
    assert(ThemeManager::isLight());
    assert(last_mode == ThemeMode::Light);
    assert(notifications >= 1);

    ThemeManager::setLiveSeed(0x10, 0xB9, 0x81);
    ThemeManager::setAppsOpacity(0.75f);
    ThemeManager::setMode(ThemeMode::Live);
    assert(ThemeManager::current().mode == ThemeMode::Live);
    assert(colR(ThemeManager::current().seed_color) == 0x10);
    assert(std::fabs(ThemeManager::current().apps_opacity - 0.75f) < 0.01f);

    // Custom theme override
    ThemeData custom = ThemeData::dark();
    custom.background = 0xFF123456;
    ThemeManager::setCustomTheme(custom);
    assert(ThemeManager::current().background == 0xFF123456);
    assert(ThemeManager::current().source == ThemeSource::Manual);

    // Return to System mode
    ThemeManager::setMode(ThemeMode::System);
    assert(ThemeManager::mode() == ThemeMode::System);

    ThemeManager::onThemeChanged().disconnect(slot);
    printf("  [PASS] OS detection, modes, live seed & custom theme\n");
}

void test_external_os_notification_and_polling() {
    ThemeManager::setMode(ThemeMode::System);
    ThemeManager::pollPendingUpdates(); // drain any prior pending

    int received = 0;
    bool saw_light = false;
    SlotId slot = ThemeManager::onThemeChanged().connect([&](const ThemeData& t) {
        ++received;
        saw_light = !t.is_dark;
    });

    // Simulate OS switching to Dark, then Light (emits immediately on caller/UI thread)
    ThemeManager::notifySystemThemeChanged(true, ThemeSource::XdgPortal);
    assert(ThemeManager::isDark());

    // Switch to non-Obsidian source -> windowOpacity() MUST be solid 1.0f!
    ThemeManager::setAppsOpacity(0.65f);
    int before = received;
    ThemeManager::notifySystemThemeChanged(false, ThemeSource::XdgPortal);
    assert(received == before + 1);
    assert(saw_light);
    assert(ThemeManager::isLight());
    assert(ThemeManager::current().source == ThemeSource::XdgPortal);
    assert(!ThemeManager::isObsidianEnvironment());
    assert(std::fabs(ThemeManager::windowOpacity() - 1.0f) < 0.001f);

    // Switch to Obsidian Shell source -> windowOpacity() MUST follow apps_opacity (0.65f)!
    ThemeManager::notifySystemThemeChanged(true, ThemeSource::ObsidianSocket);
    assert(received == before + 2);
    assert(ThemeManager::isDark());
    assert(ThemeManager::current().source == ThemeSource::ObsidianSocket);
    assert(ThemeManager::isObsidianEnvironment());
    assert(std::fabs(ThemeManager::windowOpacity() - 0.65f) < 0.001f);
    assert(colA(ThemeManager::current().windowBackground()) < 200);

    // Poll should return false when nothing is queued from worker thread
    assert(!ThemeManager::pollPendingUpdates());

    ThemeManager::onThemeChanged().disconnect(slot);
    printf("  [PASS] external OS notification & UI-thread polling\n");
}

void test_theme_builder_reactive_widget() {
    ThemeManager::setMode(ThemeMode::Dark);

    int build_count = 0;
    bool built_dark = false;

    auto w = themeBuilder([&](BuildContext&, const ThemeData& t) -> WidgetPtr {
        ++build_count;
        built_dark = t.is_dark;
        return container(ContainerProps{.color = t.background});
    });

    BuildOwner owner;
    auto root = w->createElement();
    root->setOwner(&owner);
    root->mount(nullptr, 0);

    assert(build_count == 1);
    assert(built_dark == true);

    // Changing theme should mark ThemeBuilder dirty and rebuild on buildScope
    ThemeManager::setMode(ThemeMode::Light);
    owner.buildScope(root.get());

    assert(build_count == 2);
    assert(built_dark == false);

    root->unmount();

    // After unmount, theme changes must not crash or rebuild unmounted widget
    ThemeManager::setMode(ThemeMode::Dark);
    owner.buildScope(root.get());
    assert(build_count == 2);

    printf("  [PASS] ThemeBuilder reactive widget lifecycle\n");
}

void test_watcher_start_stop() {
    ThemeManager::startWatching();
    ThemeManager::startWatching(); // idempotent
    ThemeManager::pollPendingUpdates();
    ThemeManager::stopWatching();
    ThemeManager::stopWatching(); // idempotent
    printf("  [PASS] watcher thread start/stop lifecycle\n");
}

int main() {
    printf("=== ENKI Theme System Unit Tests ===\n");
    test_color_utilities();
    test_theme_factories_and_lerp();
    test_os_detection_and_modes();
    test_external_os_notification_and_polling();
    test_theme_builder_reactive_widget();
    test_watcher_start_stop();
    printf("=== ALL THEME TESTS PASSED ===\n");
    return 0;
}
