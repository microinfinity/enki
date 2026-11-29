#pragma once
/// @file theme.hpp
/// @brief Reactive OS-Connected Theme System & Sovereign Design Tokens for ENKI.
///
/// Features:
///   - Live OS theme detection across Linux (Obsidian Shell AF_UNIX socket, XDG Desktop Portal,
///     GNOME/GTK, KDE Plasma), Windows (Registry AppsUseLightTheme + DWM accent),
///     Android, WebAssembly (prefers-color-scheme), and macOS.
///   - Built-in Light, Dark, and Live Monet (HSL dynamic wallpaper seed) palettes.
///   - Smooth ThemeData::lerp() interpolation for animated theme transitions.
///   - Thread-safe background OS/socket watcher with main-thread Signal dispatch.
///   - Declarative `themeBuilder(...)` reactive widget for automatic UI updates.
///
/// @copyright ENKI Framework — Apache 2.0 License

#include "enki/core/types.hpp"
#include "enki/core/signal.hpp"
#include "enki/rendering/color.hpp"
#include "enki/tree/widget.hpp"
#include "enki/tree/build_context.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace enki {

// ════════════════════════════════════════════════════════════════
// Theme Enumerations & Color Helpers
// ════════════════════════════════════════════════════════════════

enum class ThemeMode {
    System,  ///< Automatically follow OS / desktop shell preference (Light, Dark, or Live)
    Light,   ///< Force Light Mode
    Dark,    ///< Force Dark Mode
    Live,    ///< Force Live Monet dynamic palette derived from seed color
};

enum class ThemeSource {
    Default,
    ObsidianSocket,
    ObsidianConfig,
    XdgPortal,
    GtkSettings,
    KdeGlobals,
    WindowsRegistry,
    WebMediaQuery,
    AndroidConfig,
    MacOSDefaults,
    Manual,
};

struct SystemThemeInfo {
    ThemeMode   mode         = ThemeMode::Dark;   ///< Detected mode (Light, Dark, or Live)
    Color       seed_color   = 0xFF50E3C2;        ///< Monet / OS accent seed (0xAARRGGBB)
    float       apps_opacity = 0.85f;             ///< Live glass opacity (0.0..1.0)
    ThemeSource source       = ThemeSource::Default;

    [[nodiscard]] bool isDark()  const noexcept { return mode != ThemeMode::Light; }
    [[nodiscard]] bool isLight() const noexcept { return mode == ThemeMode::Light; }
    [[nodiscard]] bool isLive()  const noexcept { return mode == ThemeMode::Live; }
};

namespace theme_colors {

[[nodiscard]] constexpr Color withAlpha(Color c, float alpha) noexcept {
    float a = alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha);
    uint8_t ab = static_cast<uint8_t>(a * 255.0f + 0.5f);
    return (static_cast<Color>(ab) << 24) | (c & 0x00FFFFFFu);
}

[[nodiscard]] inline Color lerpColor(Color a, Color b, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    auto mix = [t](uint8_t x, uint8_t y) -> uint8_t {
        float v = static_cast<float>(x) + (static_cast<float>(y) - static_cast<float>(x)) * t;
        return static_cast<uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f));
    };
    uint8_t aa = static_cast<uint8_t>((a >> 24) & 0xFF);
    uint8_t ar = static_cast<uint8_t>((a >> 16) & 0xFF);
    uint8_t ag = static_cast<uint8_t>((a >> 8)  & 0xFF);
    uint8_t ab = static_cast<uint8_t>(a & 0xFF);

    uint8_t ba = static_cast<uint8_t>((b >> 24) & 0xFF);
    uint8_t br = static_cast<uint8_t>((b >> 16) & 0xFF);
    uint8_t bg = static_cast<uint8_t>((b >> 8)  & 0xFF);
    uint8_t bb = static_cast<uint8_t>(b & 0xFF);

    return makeColorARGB(mix(aa, ba), mix(ar, br), mix(ag, bg), mix(ab, bb));
}

[[nodiscard]] inline Color tintColor(Color base, Color overlay) noexcept {
    uint8_t ba = static_cast<uint8_t>((base >> 24) & 0xFF);
    uint8_t br = static_cast<uint8_t>((base >> 16) & 0xFF);
    uint8_t bg = static_cast<uint8_t>((base >> 8)  & 0xFF);
    uint8_t bb = static_cast<uint8_t>(base & 0xFF);

    uint8_t oa = static_cast<uint8_t>((overlay >> 24) & 0xFF);
    uint8_t or_ = static_cast<uint8_t>((overlay >> 16) & 0xFF);
    uint8_t og = static_cast<uint8_t>((overlay >> 8)  & 0xFF);
    uint8_t ob = static_cast<uint8_t>(overlay & 0xFF);

    float alpha = static_cast<float>(oa) / 255.0f;
    auto mix = [alpha](uint8_t from, uint8_t to) -> uint8_t {
        float v = static_cast<float>(from) + (static_cast<float>(to) - static_cast<float>(from)) * alpha;
        return static_cast<uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f));
    };
    return makeColorARGB(ba, mix(br, or_), mix(bg, og), mix(bb, ob));
}

[[nodiscard]] bool parseHexRgb(std::string_view hex, uint8_t& r, uint8_t& g, uint8_t& b) noexcept;

namespace accent {
    inline constexpr Color Blue   = 0xFF3385FF;
    inline constexpr Color Red    = 0xFFFF5C6D;
    inline constexpr Color Green  = 0xFF35BF56;
    inline constexpr Color Purple = 0xFF8266FF;
    inline constexpr Color Pink   = 0xFFCA64AC;
    inline constexpr Color Orange = 0xFFFEA042;
    inline constexpr Color Grey   = 0xFF4F596B;
} // namespace accent

} // namespace theme_colors

// ════════════════════════════════════════════════════════════════
// ColorScheme — Semantic Surface & Content Palette
// ════════════════════════════════════════════════════════════════

struct ColorScheme {
    Color primary        = 0xFF3385FF;
    Color onPrimary      = 0xFFFFFFFF;
    Color secondary      = 0xFF35BF56;
    Color onSecondary    = 0xFFFFFFFF;
    Color background     = 0xFFF5F6FA;
    Color onBackground   = 0xFF323238;
    Color surface        = 0xFFFFFFFF;
    Color onSurface      = 0xFF323238;
    Color error          = 0xFFD92D20;
    Color onError        = 0xFFFFFFFF;
    Color outline        = 0x1A64646E;
    Color shadow         = 0x24000000;

    static ColorScheme light() {
        return ColorScheme{};
    }

    static ColorScheme dark() {
        return ColorScheme{
            .primary      = 0xFF3385FF,
            .onPrimary    = 0xFFFFFFFF,
            .secondary    = 0xFF35BF56,
            .onSecondary  = 0xFF000000,
            .background   = 0xFF1C1C1D,
            .onBackground = 0xFFFFFFFF,
            .surface      = 0xFF2C2C2D,
            .onSurface    = 0xFFFFFFFF,
            .error        = 0xFFFF453A,
            .onError      = 0xFFFFFFFF,
            .outline      = 0x4D888888,
            .shadow       = 0x60000000,
        };
    }
};

// ════════════════════════════════════════════════════════════════
// ThemeData — Complete Sovereign Light / Dark / Live Theme Model
// ════════════════════════════════════════════════════════════════

struct ThemeData {
    // Metadata
    bool        is_dark                = true;
    ThemeMode   mode                   = ThemeMode::Dark;
    ThemeSource source                 = ThemeSource::Default;
    bool        has_compositor_opacity = false; ///< True ONLY when connected to Obsidian Shell compositor
    float       apps_opacity           = 1.0f;
    Color       seed_color             = 0xFF50E3C2;

    // Classic ColorScheme (synchronized with tokens below)
    ColorScheme colorScheme  = ColorScheme::dark();

    // Core Appearance Colors
    Color background           = 0xFF1C1C1D;
    Color second_background    = 0xFF2C2C2D;
    Color alternate_background = 0xFF3C3C3D;
    Color text                 = 0xFFFFFFFF;
    Color disabled_text        = 0xFF888888;
    Color accent               = theme_colors::accent::Blue;
    Color on_accent            = 0xFFFFFFFF;

    // Semantic & Widget Tokens
    Color muted_plate                = 0x0DFFFFFF;
    Color separator                  = 0x4D888888;
    Color header_separator           = 0x12FFFFFF;
    Color destructive                = 0xFFFF453A;
    Color control_track              = 0x0FFFFFFF;
    Color control_plate              = 0xFF58585A;
    Color control_plate_shadow       = 0x2E000000;
    Color control_text_pressed       = 0x80FFFFFF;
    Color scrollbar_thumb            = 0x80FFFFFF;
    Color scrollbar_thumb_dragging   = 0x66FFFFFF;
    Color field_placeholder          = 0x66FFFFFF;
    Color field_focus_ring           = 0x403385FF;
    Color alert_background           = 0xFF343434;
    Color alert_text                 = 0xD8FFFFFF;
    Color dialog_button_bg           = 0x13FFFFFF;
    Color dialog_button_bg_pressed   = 0x2AFFFFFF;
    Color dialog_destructive_bg      = 0x40EC544C;
    Color dialog_destructive_text    = 0xFFDC3929;
    Color menu_highlight             = 0xD13385FF;
    Color menu_separator             = 0x24FFFFFF;
    Color menu_disabled_text         = 0x66FFFFFF;
    Color toast_shadow               = 0x24000000;

    // Metrics (logical pixels)
    float defaultBorderRadius = 12.0f;
    EdgeInsets defaultPadding = EdgeInsets::all(16.0f);
    float elevation           = 4.0f;

    float small_radius   = 8.0f;
    float medium_radius  = 10.0f;
    float big_radius     = 12.0f;
    float huge_radius    = 14.0f;
    float window_radius  = 14.0f;

    float small_spacing  = 6.0f;
    float medium_spacing = 9.0f;
    float large_spacing  = 12.0f;

    /// Converts point size to logical pixels (96 DPI: pt * 4 / 3)
    [[nodiscard]] static constexpr float points(float pt) noexcept {
        return pt * 4.0f / 3.0f;
    }

    /// Effective window background opacity:
    /// Returns live `apps_opacity` ONLY when connected to Obsidian Shell;
    /// returns 1.0f (solid) on all other platforms and desktop environments.
    [[nodiscard]] float windowOpacity() const noexcept {
        return has_compositor_opacity ? std::clamp(apps_opacity, 0.0f, 1.0f) : 1.0f;
    }

    /// Window background color with `windowOpacity()` applied.
    [[nodiscard]] Color windowBackground() const noexcept {
        const float op = windowOpacity();
        return (op < 0.999f) ? theme_colors::withAlpha(background, op) : background;
    }

    [[nodiscard]] static ThemeData light(float opacity = 0.85f);
    [[nodiscard]] static ThemeData dark(float opacity = 0.85f);
    [[nodiscard]] static ThemeData live(uint8_t seed_r, uint8_t seed_g, uint8_t seed_b, float opacity = 0.85f);
    [[nodiscard]] static ThemeData live(Color seed_color, float opacity = 0.85f);
    [[nodiscard]] static ThemeData lerp(const ThemeData& a, const ThemeData& b, float t);
};

// ════════════════════════════════════════════════════════════════
// ThemeManager — Live OS-Connected Theme Engine
// ════════════════════════════════════════════════════════════════

class ThemeManager {
public:
    /// Start background OS / Obsidian Shell theme watcher and perform initial OS detection.
    /// Automatically called by App::create(). Safe to call multiple times.
    static void startWatching();

    /// Stop background watcher thread cleanly. Automatically called by App::~App().
    static void stopWatching();

    /// Drain pending OS/socket theme changes on the UI thread and emit onThemeChanged().
    /// Automatically called every frame inside App::run().
    /// @return true if the active theme changed on this poll.
    static bool pollPendingUpdates();

    /// Perform an immediate synchronous OS theme detection (without starting a background thread).
    [[nodiscard]] static SystemThemeInfo detectSystemTheme();

    /// Set the configured theme mode (System follows OS/Shell; Light/Dark/Live overrides manually).
    static void setMode(ThemeMode mode);

    /// Apply a completely custom ThemeData override.
    static void setCustomTheme(const ThemeData& theme);

    /// Update the Monet seed color used in ThemeMode::Live.
    static void setLiveSeed(uint8_t r, uint8_t g, uint8_t b);
    static void setLiveSeed(Color seed_color);

    /// Update application glass opacity (0.0..1.0).
    static void setAppsOpacity(float opacity);

    /// Hook for platform layers (e.g. Android onConfigurationChanged / JS matchMedia) to push OS dark-mode changes.
    static void notifySystemThemeChanged(bool is_dark, ThemeSource source = ThemeSource::AndroidConfig);

    /// Reset ThemeManager back to System mode (useful for tests).
    static void reset();

    [[nodiscard]] static ThemeMode mode();
    [[nodiscard]] static ThemeMode resolvedMode();
    [[nodiscard]] static bool isDark();
    [[nodiscard]] static bool isLight();
    [[nodiscard]] static bool isLive();
    [[nodiscard]] static bool isObsidianEnvironment();
    [[nodiscard]] static float appsOpacity();
    [[nodiscard]] static float windowOpacity();
    [[nodiscard]] static Color liveSeed();
    [[nodiscard]] static ThemeSource source();
    [[nodiscard]] static std::string_view sourceName(ThemeSource src) noexcept;
    [[nodiscard]] static std::string_view modeName(ThemeMode m) noexcept;
    [[nodiscard]] static const ThemeData& current();

    /// Signal emitted on the UI thread whenever the active ThemeData changes.
    static Signal<const ThemeData&>& onThemeChanged();
};

// ════════════════════════════════════════════════════════════════
// ThemeBuilder — Declarative Reactive Theme Widget
// ════════════════════════════════════════════════════════════════

class ThemeBuilder : public StatefulWidget {
public:
    using BuilderFn = std::function<WidgetPtr(BuildContext&, const ThemeData&)>;

    BuilderFn builder;

    explicit ThemeBuilder(BuilderFn fn, Key key = Key::none())
        : StatefulWidget(std::move(key)), builder(std::move(fn)) {}

    [[nodiscard]] std::unique_ptr<State> createState() override;
    [[nodiscard]] std::string_view typeName() const override { return "ThemeBuilder"; }
};

/// Declarative helper: rebuilds its subtree automatically whenever OS or app theme changes.
inline WidgetPtr themeBuilder(ThemeBuilder::BuilderFn builder, Key key = Key::none()) {
    return std::make_shared<ThemeBuilder>(std::move(builder), std::move(key));
}

} // namespace enki
