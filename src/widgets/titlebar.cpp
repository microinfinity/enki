/// @file titlebar.cpp
/// @brief Modern Client-Side Decoration (CSD) TitleBar implementation.
///
/// @copyright ENKI Framework — Apache 2.0 License

#include "enki/widgets/titlebar.hpp"
#include "enki/widgets/gesture_detector.hpp"
#include "enki/widgets/container.hpp"
#include "enki/widgets/flexbox.hpp"
#include "enki/widgets/text.hpp"
#include "enki/widgets/icon.hpp"
#include "enki/widgets/detail/canvas_painter.hpp"
#include "enki/rendering/canvas.hpp"
#include "enki/rendering/image.hpp"
#include "enki/rendering/paint.hpp"
#include "enki/rendering/path.hpp"
#include "enki/app/app.hpp"
#include "enki/state/state.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace enki {

// ════════════════════════════════════════════════════════════════
// Button Type & Icon Resolver
// ════════════════════════════════════════════════════════════════

enum class WindowButtonType {
    Minimize,
    Maximize,
    Close
};

namespace {

struct EdgeLight {
    double depth;
    double added;
};

constexpr EdgeLight kDarkTopLight[] = {
    {0.25, 58.0}, {0.75, 38.0}, {1.25, 14.0}, {1.75, 11.0}, {2.25, 8.0},
    {2.75, 7.0},  {3.25, 5.5},  {3.75, 4.5},  {4.25, 3.0},  {5.25, 3.0},
    {6.25, 2.0},  {7.25, 1.0},  {8.00, 0.0}
};

constexpr EdgeLight kDarkBottomLight[] = {
    {0.25, 82.0}, {0.75, 41.0}, {1.25, 11.0}, {1.75, 9.0},  {2.25, 7.0},
    {2.75, 5.0},  {3.25, 4.0},  {3.75, 3.0},  {5.25, 2.0},  {6.25, 1.0},
    {8.00, 0.0}
};

template <size_t N>
double edgeLightAt(const EdgeLight (&table)[N], double depth) noexcept {
    if (depth <= table[0].depth) return table[0].added;
    for (size_t i = 1; i < N; ++i) {
        if (depth <= table[i].depth) {
            const double t = (depth - table[i - 1].depth) / (table[i].depth - table[i - 1].depth);
            return table[i - 1].added + t * (table[i].added - table[i - 1].added);
        }
    }
    return 0.0;
}

std::shared_ptr<Image> getCachedSovereignPlateEdge(int device_side, double scale, bool dark) {
    static std::unordered_map<uint64_t, std::shared_ptr<Image>> cache;
    const uint64_t scale_q = static_cast<uint64_t>(std::max(1L, std::lround(scale * 100.0)));
    const uint64_t key = (static_cast<uint64_t>(device_side) << 17) | (scale_q << 1) | (dark ? 1ULL : 0ULL);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;

    const int width = device_side + 2;
    const int height = device_side + 2;
    std::vector<uint8_t> rgba(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0u);

    const double half_w = device_side / 2.0;
    const double half_h = device_side / 2.0;
    const double radius = half_h;
    const double line_width = 0.5 * scale;
    const double reach = dark ? (8.0 * scale) : (line_width + 1.0);

    auto to_byte = [](double v) -> uint8_t {
        return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0));
    };

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double px = x - 1 + 0.5 - half_w;
            const double py = y - 1 + 0.5 - half_h;
            const double qx = std::abs(px) - (half_w - radius);
            const double qy = std::abs(py) - (half_h - radius);
            double distance = 0.0;
            double upright = 0.0;
            if (qx > 0.0 && qy > 0.0) {
                const double length = std::hypot(qx, qy);
                distance = length - radius;
                upright = (qy * qy) / (length * length);
            } else if (qx > qy) {
                distance = qx - radius;
                upright = 0.0;
            } else {
                distance = qy - radius;
                upright = 1.0;
            }

            if (distance > 1.5 || -distance > reach) continue;

            const double down = (py + half_h) / static_cast<double>(device_side);
            double grey = 0.0;
            double alpha = 0.0;

            if (dark) {
                const double band = std::clamp(std::min(distance + 0.5, line_width) - std::max(distance - 0.5, 0.0), 0.0, 1.0);
                const double dark_line = band * 0.65 * (1.0 - upright);

                const double inside = std::clamp(0.5 - distance, 0.0, 1.0);
                const double depth = std::max(-distance, 0.0) / scale;
                const double light = inside * upright *
                    (down < 0.5 ? edgeLightAt(kDarkTopLight, depth) / (255.0 - 50.0)
                                : edgeLightAt(kDarkBottomLight, depth) / (255.0 - 67.0));

                grey = light * (1.0 - dark_line);
                alpha = dark_line + light * (1.0 - dark_line);
            } else {
                const double band = std::clamp(std::min(distance + 0.5, 0.0) - std::max(distance - 0.5, -line_width), 0.0, 1.0);
                const double rim_a = (down < 0.5)
                    ? (0.10 + (0.32 - 0.10) * down / 0.5)
                    : (0.32 + (0.14 - 0.32) * (down - 0.5) / 0.5);
                grey = 0.0;
                alpha = band * rim_a;
            }

            uint8_t g = to_byte(grey);
            uint8_t a = to_byte(alpha);
            if (g > a) g = a;

            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4u;
            rgba[idx + 0] = g;
            rgba[idx + 1] = g;
            rgba[idx + 2] = g;
            rgba[idx + 3] = a;
        }
    }

    auto img = Image::createFromPixels(rgba.data(), width, height);
    auto [ins, _] = cache.emplace(key, std::move(img));
    return ins->second;
}

void drawSovereignControlGlyph(Canvas& canvas, WindowButtonType type, bool is_maximized,
                               const Rect& icon_rect, Color ink) {
    const float s = icon_rect.width / 14.0f;
    const float ox = icon_rect.x;
    const float oy = icon_rect.y;

    Path path;
    float stroke_w = 1.12f * s;

    switch (type) {
        case WindowButtonType::Close:
            path.moveTo(ox + 3.967f * s, oy + 3.967f * s);
            path.lineTo(ox + 10.033f * s, oy + 10.033f * s);
            path.moveTo(ox + 10.033f * s, oy + 3.967f * s);
            path.lineTo(ox + 3.967f * s, oy + 10.033f * s);
            break;

        case WindowButtonType::Minimize:
            path.moveTo(ox + 3.267f * s, oy + 6.4f * s);
            path.lineTo(ox + 10.733f * s, oy + 6.4f * s);
            break;

        case WindowButtonType::Maximize:
            if (is_maximized) {
                stroke_w = 1.20f * s;
                path.moveTo(ox + 8.45f * s, oy + 3.05f * s);
                path.lineTo(ox + 8.45f * s, oy + 5.55f * s);
                path.lineTo(ox + 10.95f * s, oy + 5.55f * s);
                path.moveTo(ox + 5.55f * s, oy + 10.95f * s);
                path.lineTo(ox + 5.55f * s, oy + 8.45f * s);
                path.lineTo(ox + 3.05f * s, oy + 8.45f * s);
            } else {
                path.moveTo(ox + 7.5f * s, oy + 3.6f * s);
                path.lineTo(ox + 10.4f * s, oy + 3.6f * s);
                path.lineTo(ox + 10.4f * s, oy + 6.5f * s);
                path.moveTo(ox + 6.5f * s, oy + 10.4f * s);
                path.lineTo(ox + 3.6f * s, oy + 10.4f * s);
                path.lineTo(ox + 3.6f * s, oy + 7.5f * s);
            }
            break;
    }

    Paint stroke;
    stroke.setAntiAlias(true);
    stroke.setStyle(PaintStyle::Stroke);
    stroke.setStrokeWidth(stroke_w);
    stroke.setStrokeCap(StrokeCap::Round);
    stroke.setStrokeJoin(StrokeJoin::Round);
    stroke.setColor(ink);
    canvas.drawPath(path, stroke);
}

void paintSovereignWindowControl(Canvas& canvas, Size size, WindowButtonType type,
                                 bool is_maximized, bool dark, bool active,
                                 bool hovered, bool pressed) {
    const float side = std::round(std::min(size.width, size.height));
    if (side <= 0.0f) return;

    const float radius = side * 0.5f;
    const float px = std::round((size.width - side) * 0.5f);
    const float py = std::round((size.height - side) * 0.5f);
    const Rect plate{px, py, side, side};
    const BorderRadius plate_rad = BorderRadius::circular(radius);

    auto white_a = [](float a) -> Color {
        const uint8_t ab = static_cast<uint8_t>(std::lround(std::clamp(a, 0.0f, 1.0f) * 255.0f));
        return makeColorARGB(ab, 255, 255, 255);
    };
    auto black_a = [](float a) -> Color {
        const uint8_t ab = static_cast<uint8_t>(std::lround(std::clamp(a, 0.0f, 1.0f) * 255.0f));
        return makeColorARGB(ab, 0, 0, 0);
    };

    // 1. Outer shadow in Light Mode
    if (!dark) {
        canvas.drawRRectShadow(plate, plate_rad, black_a(0.04f), side * 0.10f, Point{0.0f, side * 0.06f});
    }

    // 2. Plate Body (clipped to circular plate)
    canvas.save();
    canvas.clipRRect(plate, plate_rad, true);

    const float body = dark ? 0.25f : 1.0f;

    // Horizontal middle glow
    {
        Paint p;
        p.setAntiAlias(true);
        p.setShader(Gradient::linear(
            Point{plate.x, plate.y},
            Point{plate.right(), plate.y},
            {white_a(body * 0.04f), white_a(body * 0.20f), white_a(body * 0.04f)},
            {0.0f, 0.5f, 1.0f}
        ));
        canvas.drawRect(plate, p);
    }

    // Vertical lower-half glow
    {
        Paint p;
        p.setAntiAlias(true);
        p.setShader(Gradient::linear(
            Point{plate.x, plate.y},
            Point{plate.x, plate.bottom()},
            {white_a(0.0f), white_a(body * 0.32f)},
            {0.30f, 0.75f}
        ));
        canvas.drawRect(plate, p);
    }

    // Light mode top/bottom inner highlight gradient
    if (!dark) {
        Paint p;
        p.setAntiAlias(true);
        p.setShader(Gradient::linear(
            Point{plate.x, plate.y},
            Point{plate.x, plate.bottom()},
            {
                white_a(1.0f), white_a(1.0f), white_a(0.50f), white_a(0.25f), white_a(0.0f),
                white_a(0.0f), white_a(0.30f), white_a(0.60f), white_a(1.0f), white_a(1.0f)
            },
            {0.000f, 0.035f, 0.070f, 0.120f, 0.250f, 0.850f, 0.930f, 0.955f, 0.970f, 1.000f}
        ));
        canvas.drawRect(plate, p);
    }

    // Hover / Pressed overlay
    if (hovered || pressed) {
        const float ov = pressed ? 0.08f : 0.04f;
        Paint p;
        p.setAntiAlias(true);
        p.setColor(dark ? white_a(ov) : black_a(ov));
        canvas.drawRect(plate, p);
    }
    canvas.restore();

    // 3. Cached Per-Pixel SDF Edge / Rim
    const int dev_side = std::max(4, static_cast<int>(std::lround(side)));
    if (auto edge_img = getCachedSovereignPlateEdge(dev_side, 1.0, dark)) {
        const float ew = static_cast<float>(edge_img->getWidth());
        const float eh = static_cast<float>(edge_img->getHeight());
        Paint edge_paint;
        edge_paint.setAntiAlias(true);
        edge_paint.setColor(Colors::White);
        canvas.drawImageRect(
            edge_img,
            Rect{0.0f, 0.0f, ew, eh},
            Rect{std::round(plate.x) - 1.0f, std::round(plate.y) - 1.0f, ew, eh},
            &edge_paint
        );
    }

    // 4. Crisp Stroke Control Glyph
    const bool strong = active || hovered;
    const uint8_t ia = static_cast<uint8_t>(std::lround((strong ? 1.0f : 0.5f) * 255.0f));
    const Color ink = dark ? makeColorARGB(ia, 255, 255, 255) : makeColorARGB(ia, 12, 12, 12);

    const float art_sz = std::round(14.0f * side / 22.0f);
    const float ix = std::round((size.width - art_sz) * 0.5f);
    const float iy = std::round((size.height - art_sz) * 0.5f);
    drawSovereignControlGlyph(canvas, type, is_maximized, Rect{ix, iy, art_sz, art_sz}, ink);
}

} // namespace

static IconData getWindowButtonIconData(WindowButtonType type, bool is_maximized) {
    switch (type) {
        case WindowButtonType::Minimize:
            // Standard horizontal minus bar
            return IconData::svg("M4 11h16v2H4z");

        case WindowButtonType::Maximize:
            if (is_maximized) {
                // Restore icon: two overlapping square outlines
                return IconData::svg("M4 8h4V4h12v12h-4v4H4V8zm2 2v8h8v-8H6zm12-4H10v2h6v6h2V6z");
            } else {
                // Maximize icon: square outline
                return IconData::svg("M4 4h16v16H4V4zm2 2v12h12V6H6z");
            }

        case WindowButtonType::Close:
            // Standard crisp X
            return IconData::svg("M19 6.41L17.59 5 12 10.59 6.41 5 5 6.41 10.59 12 5 17.59 6.41 19 12 13.41 17.59 19 19 17.59 13.41 12z");
    }
    return {};
}

// ════════════════════════════════════════════════════════════════
// Window Button StatefulWidget
// ════════════════════════════════════════════════════════════════

class WindowButtonWidget : public StatefulWidget {
public:
    WindowButtonType type;
    bool is_maximized;
    Color normal_fg;
    Color hover_bg;
    Color hover_fg;
    std::function<void()> on_pressed;
    TitleBarStyle style = TitleBarStyle::Default;
    bool is_focused = true;
    bool dark_mode = true;

    WindowButtonWidget(WindowButtonType t, bool max, Color n_fg, Color h_bg, Color h_fg,
                       std::function<void()> cb, TitleBarStyle st = TitleBarStyle::Default,
                       bool focused = true, bool dark = true)
        : StatefulWidget(Key::none()),
          type(t), is_maximized(max), normal_fg(n_fg), hover_bg(h_bg), hover_fg(h_fg),
          on_pressed(std::move(cb)), style(st), is_focused(focused), dark_mode(dark) {}

    std::unique_ptr<State> createState() override;
    [[nodiscard]] std::string_view typeName() const override { return "WindowButtonWidget"; }
};

class WindowButtonState : public State {
public:
    bool is_hovered_ = false;
    bool is_pressed_ = false;

    WidgetPtr build(BuildContext& /*ctx*/) override {
        const auto* btn = static_cast<const WindowButtonWidget*>(widget());
        auto on_click = btn->on_pressed;

        WidgetPtr btn_content;

        if (btn->style == TitleBarStyle::VAXPOS) {
            Color circle_color = 0;
            Color glow_color = 0;
            Color glyph_color = 0;

            switch (btn->type) {
                case WindowButtonType::Close:
                    circle_color = (btn->is_focused || is_hovered_) ? 0xFFFF5F56 : 0xFF5C6068;
                    glow_color   = 0xB3FF5F56;
                    glyph_color  = 0xEE4C0000;
                    break;
                case WindowButtonType::Minimize:
                    circle_color = (btn->is_focused || is_hovered_) ? 0xFFFFBD2E : 0xFF5C6068;
                    glow_color   = 0xB3FFBD2E;
                    glyph_color  = 0xEE5C3C00;
                    break;
                case WindowButtonType::Maximize:
                    circle_color = (btn->is_focused || is_hovered_) ? 0xFF27C93F : 0xFF5C6068;
                    glow_color   = 0xB327C93F;
                    glyph_color  = 0xEE004000;
                    break;
            }

            if (is_pressed_) {
                glow_color = (glow_color & 0x00FFFFFF) | 0x66000000;
            }

            WidgetPtr icon_child = nullptr;
            if (is_hovered_) {
                icon_child = icon(getWindowButtonIconData(btn->type, btn->is_maximized), 7.5f, glyph_color);
            }

            std::vector<BoxShadow> shadows;
            if (is_hovered_) {
                shadows.push_back(BoxShadow::glow(glow_color, 8.0f, 1.5f));
            }

            auto circle = container(ContainerProps{
                .color = circle_color,
                .border_radius = BorderRadius::circular(6.5f),
                .border = Border(0x33000000, 0.5f),
                .box_shadow = std::move(shadows),
                .align = Alignment::Center,
                .width = StyleValue::point(13.0f),
                .height = StyleValue::point(13.0f),
                .child = icon_child,
            });

            btn_content = circle;
        } else if (btn->style == TitleBarStyle::Sovereign) {
            const WindowButtonType btype = btn->type;
            const bool is_max = btn->is_maximized;
            const bool dark = btn->dark_mode;
            const bool focused = btn->is_focused;
            const bool hovered = is_hovered_;
            const bool pressed = is_pressed_;

            btn_content = detail::canvasPainter({
                .painter = [btype, is_max, dark, focused, hovered, pressed](Canvas& canvas, Size size) {
                    paintSovereignWindowControl(canvas, size, btype, is_max, dark, focused, hovered, pressed);
                },
                .width = StyleValue::point(22.0f),
                .height = StyleValue::point(22.0f),
            });
        } else {
            Color current_bg = is_hovered_ ? btn->hover_bg : Colors::Transparent;
            Color current_fg = is_hovered_ ? btn->hover_fg : btn->normal_fg;

            auto icon_widget = icon(getWindowButtonIconData(btn->type, btn->is_maximized), 11.0f, current_fg);

            btn_content = container(ContainerProps{
                .color = current_bg,
                .align = Alignment::Center,
                .width = StyleValue::point(46.0f),
                .height = StyleValue::percent(100.0f),
                .child = icon_widget
            });
        }

        GestureDetectorProps gp;
        gp.hit_test_behavior = HitTestBehavior::Opaque;
        gp.cursor_type = SystemCursor::Default;

        gp.on_hover_enter = [this](const PointerEvent&) {
            if (!mounted()) return;
            setState([this]() { is_hovered_ = true; });
        };
        gp.on_hover_exit = [this](const PointerEvent&) {
            if (!mounted()) return;
            setState([this]() { is_hovered_ = false; is_pressed_ = false; });
        };
        gp.on_tap_down = [this](const TapDownDetails&) {
            if (!mounted()) return;
            setState([this]() { is_pressed_ = true; });
        };
        gp.on_tap_up = [this](const TapUpDetails&) {
            if (!mounted()) return;
            setState([this]() { is_pressed_ = false; });
        };
        gp.on_tap = [on_click]() {
            if (on_click) on_click();
        };

        gp.child = btn_content;
        return std::make_shared<GestureDetector>(gp);
    }
};

std::unique_ptr<State> WindowButtonWidget::createState() {
    return std::make_unique<WindowButtonState>();
}

// ════════════════════════════════════════════════════════════════
// TitleBar State Implementation
// ════════════════════════════════════════════════════════════════

class TitleBarState : public State {
public:
    bool is_maximized_ = false;
    bool is_focused_ = true;
    Window* window_ = nullptr;

    SlotId max_slot_ = 0;
    SlotId focus_slot_ = 0;
    SlotId state_slot_ = 0;

    void initState() override {
        State::initState();
        const auto* tb = static_cast<const TitleBar*>(widget());
        window_ = tb->props.window;
        if (!window_ && App::instance()) {
            window_ = &App::instance()->window();
        }
        if (window_) {
            is_maximized_ = window_->isMaximized();
            is_focused_ = window_->isActivated();

            max_slot_ = window_->onMaximized().connect([this](bool max) {
                if (!mounted()) return;
                setState([this, max]() { is_maximized_ = max; });
            });
            focus_slot_ = window_->onFocus().connect([this](bool focus) {
                if (!mounted()) return;
                setState([this, focus]() { is_focused_ = focus; });
            });
            state_slot_ = window_->onStateChanged().connect([this](WindowState state) {
                if (!mounted()) return;
                setState([this, state]() {
                    is_maximized_ = hasWindowState(state, WindowState::Maximized);
                    is_focused_ = hasWindowState(state, WindowState::Activated);
                });
            });
        }
    }

    void dispose() override {
        if (window_) {
            if (max_slot_ != 0) window_->onMaximized().disconnect(max_slot_);
            if (focus_slot_ != 0) window_->onFocus().disconnect(focus_slot_);
            if (state_slot_ != 0) window_->onStateChanged().disconnect(state_slot_);
        }
        State::dispose();
    }

    WidgetPtr build(BuildContext& /*ctx*/) override {
        const auto* tb = static_cast<const TitleBar*>(widget());
        const auto& p = tb->props;
        Window* win = window_;

        Color bg_color = is_focused_ ? p.background_color : p.inactive_background_color;
        Color fg_title_color = is_focused_ ? p.title_color : p.inactive_title_color;

        auto make_btn = [&](WindowButtonType type) -> WidgetPtr {
            switch (type) {
                case WindowButtonType::Close: {
                    auto on_cls = p.on_close;
                    return std::make_shared<WindowButtonWidget>(
                        WindowButtonType::Close,
                        is_maximized_,
                        p.button_fg,
                        p.close_hover_bg,
                        p.close_hover_fg,
                        [win, on_cls]() {
                            if (on_cls) on_cls();
                            else if (win) win->onClose().emit();
                        },
                        p.style,
                        is_focused_,
                        p.dark_mode
                    );
                }
                case WindowButtonType::Minimize: {
                    auto on_min = p.on_minimize;
                    return std::make_shared<WindowButtonWidget>(
                        WindowButtonType::Minimize,
                        is_maximized_,
                        p.button_fg,
                        p.button_hover_bg,
                        p.button_hover_fg,
                        [win, on_min]() {
                            if (on_min) on_min();
                            else if (win) win->setMinimized(true);
                        },
                        p.style,
                        is_focused_,
                        p.dark_mode
                    );
                }
                case WindowButtonType::Maximize: {
                    auto on_max = p.on_maximize;
                    return std::make_shared<WindowButtonWidget>(
                        WindowButtonType::Maximize,
                        is_maximized_,
                        p.button_fg,
                        p.button_hover_bg,
                        p.button_hover_fg,
                        [win, on_max]() {
                            if (on_max) on_max();
                            else if (win) win->toggleMaximize();
                        },
                        p.style,
                        is_focused_,
                        p.dark_mode
                    );
                }
            }
            return nullptr;
        };

        auto make_drag_gesture = [&](WidgetPtr child) -> WidgetPtr {
            GestureDetectorProps drag_gesture;
            drag_gesture.hit_test_behavior = HitTestBehavior::Opaque;
            drag_gesture.child = std::move(child);

            drag_gesture.on_pan_start = [win](const DragStartDetails& d) {
                if (win) {
                    win->beginMove(d.global_position.x, d.global_position.y, 1);
                }
            };

            if (p.double_click_maximize) {
                drag_gesture.on_double_tap = [win]() {
                    if (win) {
                        win->toggleMaximize();
                    }
                };
            }

            if (p.right_click_menu) {
                drag_gesture.on_secondary_tap_down = [win](const TapDownDetails& d) {
                    if (win) {
                        win->showWindowMenu(d.local_position.x, d.local_position.y, 3);
                    }
                };
            }

            return std::make_shared<GestureDetector>(drag_gesture);
        };

        WidgetPtr content_row;

        if (p.style == TitleBarStyle::VAXPOS) {
            // VAXPOS layout:
            // Centered Title, Circular buttons (Minimize, Maximize, Close) on Right
            std::vector<WidgetPtr> buttons;
            if (p.show_minimize) buttons.push_back(make_btn(WindowButtonType::Minimize));
            if (p.show_maximize) buttons.push_back(make_btn(WindowButtonType::Maximize));
            if (p.show_close)    buttons.push_back(make_btn(WindowButtonType::Close));

            auto buttons_container = container(ContainerProps{
                .height = StyleValue::percent(100.0f),
                .margin = StyleInsets::only(0.0f, 14.0f, 0.0f, 8.0f),
                .child = row(RowProps{
                    .align_items = Align::Center,
                    .gap = 8.0f,
                    .height = StyleValue::percent(100.0f),
                    .children = std::move(buttons)
                })
            });

            // Title widget: custom title_widget stays interactive; plain title text is draggable
            WidgetPtr center_title = p.title_widget
                ? p.title_widget
                : make_drag_gesture(container(ContainerProps{
                    .align = Alignment::Center,
                    .height = StyleValue::percent(100.0f),
                    .child = std::make_shared<Text>(
                        p.title,
                        TextStyle{
                            .color = fg_title_color,
                            .font_size = p.font_size,
                            .font_weight = FontWeight::Medium,
                        }
                    )
                }));

            // Left spacer matching the 77px width of buttons_container to ensure exact centering
            WidgetPtr left_spacer = p.leading ? container(ContainerProps{
                .align = Alignment::CenterLeft,
                .height = StyleValue::percent(100.0f),
                .padding = StyleInsets::only(0.0f, 8.0f, 0.0f, 14.0f),
                .child = p.leading
            }) : make_drag_gesture(container(ContainerProps{
                .width = StyleValue::point(77.0f),
                .height = StyleValue::percent(100.0f),
            }));

            auto left_drag = expanded(make_drag_gesture(container(ContainerProps{
                .height = StyleValue::percent(100.0f)
            })));

            auto right_drag = expanded(make_drag_gesture(container(ContainerProps{
                .height = StyleValue::percent(100.0f)
            })));

            std::vector<WidgetPtr> vaxpos_children = {
                left_spacer,
                left_drag,
                center_title,
                right_drag,
            };
            if (p.trailing) {
                vaxpos_children.push_back(container(ContainerProps{
                    .align = Alignment::Center,
                    .height = StyleValue::percent(100.0f),
                    .margin = StyleInsets::only(0.0f, 4.0f, 0.0f, 0.0f),
                    .child = p.trailing
                }));
            }
            vaxpos_children.push_back(buttons_container);

            content_row = row(RowProps{
                .align_items = Align::Center,
                .height = StyleValue::percent(100.0f),
                .children = std::move(vaxpos_children)
            });
        } else if (p.style == TitleBarStyle::Sovereign) {
            // Sovereign (ProUI/Obsidian) layout:
            // Interactive leading & custom title_widget (e.g. tabs, search, buttons),
            // draggable empty middle space (and plain title text), interactive trailing,
            // and 22px glass circular plates on right (6px gap, 12px margin).
            std::vector<WidgetPtr> row_children;

            if (p.leading) {
                row_children.push_back(container(ContainerProps{
                    .align = Alignment::Center,
                    .height = StyleValue::percent(100.0f),
                    .margin = StyleInsets::only(0.0f, 8.0f, 0.0f, 12.0f),
                    .child = p.leading
                }));
            } else {
                row_children.push_back(make_drag_gesture(container(ContainerProps{
                    .width = StyleValue::point(16.0f),
                    .height = StyleValue::percent(100.0f),
                })));
            }

            if (p.title_widget) {
                // Keep custom title widget outside drag gesture so buttons/tabs/inputs work natively
                row_children.push_back(container(ContainerProps{
                    .align = Alignment::Center,
                    .height = StyleValue::percent(100.0f),
                    .child = p.title_widget
                }));
            } else {
                row_children.push_back(make_drag_gesture(container(ContainerProps{
                    .align = Alignment::Center,
                    .height = StyleValue::percent(100.0f),
                    .child = std::make_shared<Text>(
                        p.title,
                        TextStyle{
                            .color = fg_title_color,
                            .font_size = p.font_size,
                            .font_weight = FontWeight::Medium,
                        }
                    )
                })));
            }

            // Flexible empty space handles native window drag, double-click maximize & right-click menu
            row_children.push_back(expanded(make_drag_gesture(container(ContainerProps{
                .height = StyleValue::percent(100.0f)
            }))));

            if (p.trailing) {
                row_children.push_back(container(ContainerProps{
                    .align = Alignment::Center,
                    .height = StyleValue::percent(100.0f),
                    .margin = StyleInsets::only(0.0f, 8.0f, 0.0f, 0.0f),
                    .child = p.trailing
                }));
            }

            std::vector<WidgetPtr> buttons;
            if (p.show_minimize) buttons.push_back(make_btn(WindowButtonType::Minimize));
            if (p.show_maximize) buttons.push_back(make_btn(WindowButtonType::Maximize));
            if (p.show_close)    buttons.push_back(make_btn(WindowButtonType::Close));

            auto buttons_container = container(ContainerProps{
                .height = StyleValue::percent(100.0f),
                .margin = StyleInsets::only(0.0f, 12.0f, 0.0f, 8.0f),
                .child = row(RowProps{
                    .align_items = Align::Center,
                    .gap = 6.0f,
                    .height = StyleValue::percent(100.0f),
                    .children = std::move(buttons)
                })
            });
            row_children.push_back(buttons_container);

            content_row = row(RowProps{
                .align_items = Align::Center,
                .height = StyleValue::percent(100.0f),
                .children = std::move(row_children)
            });
        } else {
            // Default layout: Interactive leading / title_widget / trailing, draggable empty space, Buttons on Right
            std::vector<WidgetPtr> row_children;

            if (p.leading) {
                row_children.push_back(container(ContainerProps{
                    .align = Alignment::Center,
                    .height = StyleValue::percent(100.0f),
                    .margin = StyleInsets::only(0.0f, 8.0f, 0.0f, 12.0f),
                    .child = p.leading
                }));
            } else {
                row_children.push_back(make_drag_gesture(container(ContainerProps{
                    .width = StyleValue::point(16.0f),
                    .height = StyleValue::percent(100.0f),
                })));
            }

            if (p.title_widget) {
                row_children.push_back(container(ContainerProps{
                    .align = Alignment::Center,
                    .height = StyleValue::percent(100.0f),
                    .child = p.title_widget
                }));
            } else {
                row_children.push_back(make_drag_gesture(container(ContainerProps{
                    .align = Alignment::Center,
                    .height = StyleValue::percent(100.0f),
                    .child = std::make_shared<Text>(
                        p.title,
                        TextStyle{
                            .color = fg_title_color,
                            .font_size = p.font_size,
                            .font_weight = FontWeight::Medium,
                        }
                    )
                })));
            }

            row_children.push_back(expanded(make_drag_gesture(container(ContainerProps{
                .height = StyleValue::percent(100.0f)
            }))));

            if (p.trailing) {
                row_children.push_back(container(ContainerProps{
                    .align = Alignment::Center,
                    .height = StyleValue::percent(100.0f),
                    .margin = StyleInsets::only(0.0f, 8.0f, 0.0f, 0.0f),
                    .child = p.trailing
                }));
            }

            std::vector<WidgetPtr> buttons;
            if (p.show_minimize) buttons.push_back(make_btn(WindowButtonType::Minimize));
            if (p.show_maximize) buttons.push_back(make_btn(WindowButtonType::Maximize));
            if (p.show_close)    buttons.push_back(make_btn(WindowButtonType::Close));

            auto buttons_row = row(RowProps{
                .align_items = Align::Center,
                .height = StyleValue::percent(100.0f),
                .children = std::move(buttons)
            });
            row_children.push_back(buttons_row);

            content_row = row(RowProps{
                .align_items = Align::Center,
                .height = StyleValue::percent(100.0f),
                .children = std::move(row_children)
            });
        }

        return container(ContainerProps{
            .color = bg_color,
            .width = StyleValue::percent(100.0f),
            .height = StyleValue::point(p.height),
            .child = content_row
        });
    }
};

std::unique_ptr<State> TitleBar::createState() {
    return std::make_unique<TitleBarState>();
}

} // namespace enki
