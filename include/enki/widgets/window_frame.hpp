#pragma once
/// @file window_frame.hpp
/// @brief Comprehensive Client-Side Decoration (CSD) WindowFrame container widget.
///
/// Features:
///   - Integrates TitleBar at top and user application content below.
///   - 8-direction interactive native resize handles (Top, Bottom, Left, Right, 4 corners)
///   - Automatic dynamic cursor switching (ResizeHorizontal, ResizeVertical, ResizeTopLeft, etc.)
///   - State-aware styling: rounded corners when floating, square when maximized
///   - Seamless compositor resize initiation via window->beginResize()
///
/// @copyright ENKI Framework — Apache 2.0 License

#include "enki/core/types.hpp"
#include "enki/tree/widget.hpp"
#include "enki/rendering/color.hpp"
#include "enki/platform/window.hpp"
#include "enki/widgets/titlebar.hpp"
#include "enki/rendering/svg.hpp"
#include <string>
#include <memory>

namespace enki {

// ════════════════════════════════════════════════════════════════
// WindowFrame Props
// ════════════════════════════════════════════════════════════════

struct WindowFrameProps {
    Key key = Key::none();
    Window* window = nullptr;                   ///< Target window
    WidgetPtr content = nullptr;                ///< Application root content widget
    WidgetPtr titlebar = nullptr;               ///< Custom TitleBar widget (auto-created if null)
    WidgetPtr titlebar_leading = nullptr;       ///< Optional interactive leading widget in auto-created TitleBar
    WidgetPtr titlebar_title_widget = nullptr;  ///< Optional interactive custom title widget (e.g. tabs, search bar)
    WidgetPtr titlebar_trailing = nullptr;      ///< Optional interactive trailing widget before window buttons
    std::string title = "ENKI Application";     ///< Title text (used if titlebar and titlebar_title_widget are null)

    float border_radius = 10.0f;                ///< Floating window corner radius (0 when maximized)
    Color border_color = 0x26FFFFFF;            ///< Subtle outer window border
    float border_width = 1.0f;                  ///< Border stroke width
    Color background_color = 0xFF0F1117;        ///< Window content background color
    std::string background_shader = "";         ///< SkSL background shader for entire window frame
    std::string border_shader = "";             ///< SkSL border shader for outer window frame
    std::string inactive_border_shader = "";    ///< Optional SkSL border shader when window is inactive
    std::string background_svg = "";            ///< Custom SVG background for window body
    std::string border_svg = "";                ///< Custom SVG border for outer window frame
    std::optional<SvgSlice> border_svg_slice = std::nullopt; ///< Optional 9-slice insets for SVG border
    std::optional<Color> titlebar_background_color = std::nullopt;          ///< Custom active titlebar background color
    std::optional<Color> titlebar_inactive_background_color = std::nullopt; ///< Custom inactive titlebar background color
    std::optional<float> titlebar_height = std::nullopt;                    ///< Custom titlebar height (auto: 48px for Sovereign, 38px otherwise)
    TitleBarStyle titlebar_style = TitleBarStyle::VAXPOS;                  ///< Titlebar style (Default, VAXPOS, or Sovereign)
    std::optional<bool> dark_mode = std::nullopt;                           ///< Dark/light polarity (std::nullopt = auto-follow ThemeManager::isDark())
    std::optional<float> window_opacity = std::nullopt;                     ///< Window background opacity (std::nullopt = auto: Obsidian apps_opacity on Obsidian Shell, 1.0f elsewhere)

    float resize_thickness = 6.0f;              ///< Grab thickness of edge resize handles
    float corner_size = 14.0f;                  ///< Grab dimension of corner resize handles
    bool enable_resize = true;                  ///< Enable edge resizing
};

// ════════════════════════════════════════════════════════════════
// WindowFrame Widget
// ════════════════════════════════════════════════════════════════

class WindowFrame : public StatefulWidget {
public:
    WindowFrameProps props;

    explicit WindowFrame(WindowFrameProps p = {})
        : StatefulWidget(p.key), props(std::move(p)) {}

    [[nodiscard]] std::unique_ptr<State> createState() override;
    [[nodiscard]] std::string_view typeName() const override { return "WindowFrame"; }
};

/// Helper to create a WindowFrame widget
inline std::shared_ptr<WindowFrame> windowFrame(WindowFrameProps props = {}) {
    return std::make_shared<WindowFrame>(std::move(props));
}

inline std::shared_ptr<WindowFrame> windowFrame(Window* window, WidgetPtr content, std::string title = "") {
    WindowFrameProps p;
    p.window = window;
    p.content = std::move(content);
    if (!title.empty()) p.title = std::move(title);
    return std::make_shared<WindowFrame>(std::move(p));
}

} // namespace enki
