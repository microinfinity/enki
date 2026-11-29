/// @file csd_window_demo.cpp
/// @brief Interactive showcase for ENKI Client-Side Decorations (CSD) & Live OS ThemeManager.
/// Demonstrates Sovereign/VAXPOS/Default TitleBar, native window dragging, 8-direction resizing,
/// live OS dark/light/Monet theme detection, and reactive ThemeBuilder updates.

#include "enki/app/app.hpp"
#include "enki/app/theme.hpp"
#include "enki/widgets/flexbox.hpp"
#include "enki/widgets/container.hpp"
#include "enki/widgets/text.hpp"
#include "enki/widgets/button.hpp"
#include "enki/widgets/titlebar.hpp"
#include "enki/widgets/window_frame.hpp"
#include "enki/state/state.hpp"

#include <iostream>
#include <memory>
#include <string>

using namespace enki;

class CsdDemoState : public State {
public:
    bool is_max_ = false;
    bool is_focused_ = true;
    int style_mode_ = 0;  // 0: Sovereign, 1: VAXPOS, 2: Default
    int theme_cycle_ = 0; // 0: System (Auto), 1: Dark, 2: Light, 3: Live Monet

    SlotId max_slot_ = 0;
    SlotId focus_slot_ = 0;

    void initState() override {
        State::initState();
        if (App::instance()) {
            auto& win = App::instance()->window();
            is_max_ = win.isMaximized();
            is_focused_ = win.isActivated();

            max_slot_ = win.onMaximized().connect([this](bool max) {
                if (!mounted()) return;
                setState([this, max]() { is_max_ = max; });
            });
            focus_slot_ = win.onFocus().connect([this](bool focus) {
                if (!mounted()) return;
                setState([this, focus]() { is_focused_ = focus; });
            });
        }
    }

    void dispose() override {
        if (App::instance()) {
            auto& win = App::instance()->window();
            if (max_slot_ != 0) win.onMaximized().disconnect(max_slot_);
            if (focus_slot_ != 0) win.onFocus().disconnect(focus_slot_);
        }
        State::dispose();
    }

    WidgetPtr build(BuildContext&) override {
        return themeBuilder([this](BuildContext&, const ThemeData& theme) -> WidgetPtr {
            auto make_tag = [&theme](const std::string& label, Color bg, Color fg) {
                return container(ContainerProps{
                    .color = bg,
                    .border_radius = BorderRadius::circular(12.0f),
                    .border = Border(theme.separator, 1.0f),
                    .padding = StyleInsets::symmetric(4.0f, 12.0f),
                    .child = text(label, TextStyle{
                        .color = fg,
                        .font_size = 12.0f,
                        .font_weight = FontWeight::SemiBold,
                    })
                });
            };

            auto status_tag = make_tag(
                is_max_ ? "State: Maximized" : "State: Floating",
                theme.muted_plate,
                theme.text
            );

            auto focus_tag = make_tag(
                is_focused_ ? "Active / Focused" : "Inactive",
                theme.muted_plate,
                theme.disabled_text
            );

            std::string os_theme_label = std::string("Theme: ") +
                std::string(ThemeManager::modeName(theme.mode)) + " (" +
                std::string(ThemeManager::sourceName(theme.source));
            if (theme.has_compositor_opacity) {
                os_theme_label += " · " + std::to_string(static_cast<int>(std::round(theme.windowOpacity() * 100.0f))) + "%";
            }
            os_theme_label += ")";
            auto theme_tag = make_tag(
                os_theme_label,
                theme_colors::withAlpha(theme.accent, 0.16f),
                theme.accent
            );

            auto header = column(ColumnProps{
                .align_items = Align::Center,
                .margin = StyleInsets::only(0.0f, 0.0f, 20.0f, 0.0f),
                .children = {
                    text("Client-Side Decorations & Live OS Theme", TextStyle{
                        .color = theme.text,
                        .font_size = 24.0f,
                        .font_weight = FontWeight::Bold,
                    }),
                    container(ContainerProps{.height = 6.0f}),
                    text("Auto-synced with Obsidian Shell, XDG Portal, GTK, KDE, Windows & macOS", TextStyle{
                        .color = theme.disabled_text,
                        .font_size = 13.5f,
                        .font_weight = FontWeight::Medium,
                    }),
                }
            });

            auto badges_row = row(RowProps{
                .justify_content = Justify::Center,
                .gap = 10.0f,
                .margin = StyleInsets::only(0.0f, 0.0f, 22.0f, 0.0f),
                .children = { status_tag, focus_tag, theme_tag }
            });

            static constexpr const char* kThemeCycleNames[] = {
                "Mode: System (Auto)",
                "Mode: Dark",
                "Mode: Light",
                "Mode: Live Monet"
            };

            auto btn_theme = Button {
                .child = text(kThemeCycleNames[theme_cycle_], TextStyle{
                    .color = theme.on_accent,
                    .font_size = 13.0f,
                    .font_weight = FontWeight::SemiBold,
                }),
                .on_pressed = [this]() {
                    setState([this]() {
                        theme_cycle_ = (theme_cycle_ + 1) % 4;
                        if (theme_cycle_ == 0) {
                            ThemeManager::setMode(ThemeMode::System);
                        } else if (theme_cycle_ == 1) {
                            ThemeManager::setMode(ThemeMode::Dark);
                        } else if (theme_cycle_ == 2) {
                            ThemeManager::setMode(ThemeMode::Light);
                        } else {
                            ThemeManager::setLiveSeed(0x63, 0x66, 0xF1);
                            ThemeManager::setMode(ThemeMode::Live);
                        }
                    });
                }
            };

            static constexpr const char* kStyleNames[] = {
                "CSD: Sovereign",
                "CSD: VAXPOS",
                "CSD: Default"
            };

            auto btn_style = Button {
                .child = text(kStyleNames[style_mode_], TextStyle{
                    .color = theme.on_accent,
                    .font_size = 13.0f,
                    .font_weight = FontWeight::SemiBold,
                }),
                .on_pressed = [this]() {
                    setState([this]() { style_mode_ = (style_mode_ + 1) % 3; });
                }
            };

            auto btn_maximize = Button {
                .child = text(is_max_ ? "Restore" : "Maximize", TextStyle{
                    .color = theme.on_accent,
                    .font_size = 13.0f,
                    .font_weight = FontWeight::SemiBold,
                }),
                .on_pressed = []() {
                    if (App::instance()) {
                        App::instance()->window().toggleMaximize();
                    }
                }
            };

            auto btn_fullscreen = Button {
                .child = text("Fullscreen", TextStyle{
                    .color = theme.on_accent,
                    .font_size = 13.0f,
                    .font_weight = FontWeight::SemiBold,
                }),
                .on_pressed = []() {
                    if (App::instance()) {
                        auto& w = App::instance()->window();
                        w.setFullscreen(!w.isFullscreen());
                    }
                }
            };

            auto actions_row = row(RowProps{
                .justify_content = Justify::Center,
                .gap = 12.0f,
                .margin = StyleInsets::only(0.0f, 0.0f, 26.0f, 0.0f),
                .children = { btn_theme, btn_style, btn_maximize, btn_fullscreen }
            });

            auto make_card = [&theme](const std::string& title, Color title_col, const std::string& body) {
                return container(ContainerProps{
                    .color = theme.second_background,
                    .border_radius = BorderRadius::circular(theme.medium_radius),
                    .border = Border(theme.separator, 1.0f),
                    .width = 240.0f,
                    .padding = StyleInsets::all(16.0f),
                    .child = column(ColumnProps{
                        .align_items = Align::Start,
                        .children = {
                            text(title, TextStyle{
                                .color = title_col,
                                .font_size = 15.0f,
                                .font_weight = FontWeight::Bold,
                            }),
                            container(ContainerProps{.height = 6.0f}),
                            text(body, TextStyle{
                                .color = theme.disabled_text,
                                .font_size = 12.0f,
                            })
                        }
                    })
                });
            };

            auto cards_row = row(RowProps{
                .justify_content = Justify::Center,
                .gap = 16.0f,
                .children = {
                    make_card("OS Theme Sync", theme.accent,
                              "Detects live Dark/Light/Monet mode from Obsidian Shell socket, XDG Portal, GTK, KDE, Windows & macOS."),
                    make_card("Sovereign CSD", theme_colors::accent::Green,
                              "Circular glass control plates with SDF specular rim, crisp stroke glyphs, and auto theme polarity."),
                    make_card("Reactive UI", theme_colors::accent::Orange,
                              "ThemeBuilder and WindowFrame automatically rebuild on the UI thread whenever OS theme changes.")
                }
            });

            auto main_content = column(ColumnProps{
                .justify_content = Justify::Center,
                .align_items = Align::Center,
                .children = { header, badges_row, actions_row, cards_row }
            });

            TitleBarStyle cur_style = TitleBarStyle::Sovereign;
            if (style_mode_ == 1) cur_style = TitleBarStyle::VAXPOS;
            else if (style_mode_ == 2) cur_style = TitleBarStyle::Default;

            auto app_body = container(ContainerProps{
                .color = Colors::Transparent,
                .width = StyleValue::percent(100.0f),
                .height = StyleValue::percent(100.0f),
                .padding = StyleInsets::all(24.0f),
                .child = main_content
            });

            // dark_mode left as std::nullopt -> WindowFrame auto-follows ThemeManager::isDark()!
            return windowFrame(WindowFrameProps{
                .content = app_body,
                .title = "ENKI — Sovereign CSD & OS ThemeManager",
                .border_radius = theme.window_radius,
                .background_color = theme.background,
                .titlebar_style = cur_style,
            });
        });
    }
};

class CsdDemoApp : public StatefulWidget {
public:
    std::unique_ptr<State> createState() override {
        return std::make_unique<CsdDemoState>();
    }
    [[nodiscard]] std::string_view typeName() const override { return "CsdDemoApp"; }
};

int main() {
    AppConfig config;
    config.title = "ENKI — CSD & Theme Showcase";
    config.width = 940;
    config.height = 620;
    config.enable_csd = true;
    config.target_fps  = 0;
    config.vsync       = false;
    config.show_performance_overlay = false;
    config.clear_color = 0x00000000;
    config.app_id = "org.enki.csd_demo";

    auto app_res = App::create(std::make_shared<CsdDemoApp>(), config);
    if (!app_res.isOk()) {
        std::cerr << "Failed to create ENKI App: " << app_res.error().message << "\n";
        return 1;
    }

    return app_res.value()->run();
}
