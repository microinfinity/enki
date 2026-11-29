/// @file theme.cpp
/// @brief Reactive OS-Connected Theme System & Sovereign Design Tokens implementation.

#include "enki/app/theme.hpp"
#include "enki/state/state.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__EMSCRIPTEN__)
#include <emscripten.h>
#elif !defined(__ANDROID__)
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace enki {

// ════════════════════════════════════════════════════════════════
// Color Parsing Helpers
// ════════════════════════════════════════════════════════════════

namespace theme_colors {

bool parseHexRgb(std::string_view hex, uint8_t& r, uint8_t& g, uint8_t& b) noexcept {
    if (!hex.empty() && hex.front() == '#') {
        hex.remove_prefix(1);
    }
    if (hex.size() < 6) return false;

    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };

    int n0 = nibble(hex[0]), n1 = nibble(hex[1]);
    int n2 = nibble(hex[2]), n3 = nibble(hex[3]);
    int n4 = nibble(hex[4]), n5 = nibble(hex[5]);
    if (n0 < 0 || n1 < 0 || n2 < 0 || n3 < 0 || n4 < 0 || n5 < 0) return false;

    r = static_cast<uint8_t>((n0 << 4) | n1);
    g = static_cast<uint8_t>((n2 << 4) | n3);
    b = static_cast<uint8_t>((n4 << 4) | n5);
    return true;
}

} // namespace theme_colors

// ════════════════════════════════════════════════════════════════
// ThemeData Factories & Interpolation
// ════════════════════════════════════════════════════════════════

ThemeData ThemeData::light(float opacity) {
    using theme_colors::withAlpha;
    ThemeData t;
    t.is_dark              = false;
    t.mode                 = ThemeMode::Light;
    t.apps_opacity         = std::clamp(opacity, 0.0f, 1.0f);
    t.background           = 0xFFF5F6FA;
    t.second_background    = 0xFFFFFFFF;
    t.alternate_background = 0xFFF2F4F5;
    t.text                 = 0xFF323238;
    t.disabled_text        = 0xFF64646E;
    t.accent               = theme_colors::accent::Blue;
    t.on_accent            = 0xFFFFFFFF;

    t.muted_plate              = withAlpha(0xFF000000, 0.03f);
    t.separator                = withAlpha(t.disabled_text, 0.10f);
    t.header_separator         = withAlpha(t.text, 0.07f);
    t.destructive              = 0xFFD92D20;
    t.control_track            = withAlpha(0xFF000000, 0.04f);
    t.control_plate            = t.second_background;
    t.control_plate_shadow     = withAlpha(0xFF000000, 0.12f);
    t.control_text_pressed     = withAlpha(t.text, 0.50f);
    t.scrollbar_thumb          = withAlpha(0xFF000000, 0.40f);
    t.scrollbar_thumb_dragging = withAlpha(0xFF000000, 0.50f);
    t.field_placeholder        = withAlpha(t.text, 0.40f);
    t.field_focus_ring         = withAlpha(t.accent, 0.25f);
    t.alert_background         = t.second_background;
    t.alert_text               = withAlpha(0xFF000000, 0.847f);
    t.dialog_button_bg         = withAlpha(0xFF000000, 0.0756f);
    t.dialog_button_bg_pressed = withAlpha(0xFF000000, 0.165f);
    t.dialog_destructive_text  = 0xFFEB4C46;
    t.dialog_destructive_bg    = withAlpha(0xFFEB4C46, 0.25f);
    t.menu_highlight           = withAlpha(t.accent, 0.90f);
    t.menu_separator           = withAlpha(0xFF000000, 0.10f);
    t.menu_disabled_text       = withAlpha(t.text, 0.40f);
    t.toast_shadow             = withAlpha(0xFF000000, 0.14f);

    t.colorScheme = ColorScheme{
        .primary      = t.accent,
        .onPrimary    = t.on_accent,
        .secondary    = theme_colors::accent::Green,
        .onSecondary  = 0xFFFFFFFF,
        .background   = t.background,
        .onBackground = t.text,
        .surface      = t.second_background,
        .onSurface    = t.text,
        .error        = t.destructive,
        .onError      = 0xFFFFFFFF,
        .outline      = t.separator,
        .shadow       = t.toast_shadow,
    };
    return t;
}

ThemeData ThemeData::dark(float opacity) {
    using theme_colors::withAlpha;
    ThemeData t;
    t.is_dark              = true;
    t.mode                 = ThemeMode::Dark;
    t.apps_opacity         = std::clamp(opacity, 0.0f, 1.0f);
    t.background           = 0xFF1C1C1D;
    t.second_background    = 0xFF2C2C2D;
    t.alternate_background = 0xFF3C3C3D;
    t.text                 = 0xFFFFFFFF;
    t.disabled_text        = 0xFF888888;
    t.accent               = theme_colors::accent::Blue;
    t.on_accent            = 0xFFFFFFFF;

    t.muted_plate              = withAlpha(0xFFFFFFFF, 0.05f);
    t.separator                = withAlpha(t.disabled_text, 0.30f);
    t.header_separator         = withAlpha(t.text, 0.07f);
    t.destructive              = 0xFFFF453A;
    t.control_track            = withAlpha(0xFFFFFFFF, 0.06f);
    t.control_plate            = 0xFF58585A;
    t.control_plate_shadow     = withAlpha(0xFF000000, 0.18f);
    t.control_text_pressed     = withAlpha(t.text, 0.50f);
    t.scrollbar_thumb          = withAlpha(0xFFFFFFFF, 0.50f);
    t.scrollbar_thumb_dragging = withAlpha(0xFFFFFFFF, 0.40f);
    t.field_placeholder        = withAlpha(t.text, 0.40f);
    t.field_focus_ring         = withAlpha(t.accent, 0.25f);
    t.alert_background         = 0xFF343434;
    t.alert_text               = withAlpha(0xFFFFFFFF, 0.847f);
    t.dialog_button_bg         = withAlpha(0xFFFFFFFF, 0.0756f);
    t.dialog_button_bg_pressed = withAlpha(0xFFFFFFFF, 0.165f);
    t.dialog_destructive_text  = 0xFFDC3929;
    t.dialog_destructive_bg    = withAlpha(0xFFEC544C, 0.25f);
    t.menu_highlight           = withAlpha(t.accent, 0.82f);
    t.menu_separator           = withAlpha(0xFFFFFFFF, 0.14f);
    t.menu_disabled_text       = withAlpha(t.text, 0.40f);
    t.toast_shadow             = withAlpha(0xFF000000, 0.14f);

    t.colorScheme = ColorScheme{
        .primary      = t.accent,
        .onPrimary    = t.on_accent,
        .secondary    = theme_colors::accent::Green,
        .onSecondary  = 0xFF000000,
        .background   = t.background,
        .onBackground = t.text,
        .surface      = t.second_background,
        .onSurface    = t.text,
        .error        = t.destructive,
        .onError      = 0xFFFFFFFF,
        .outline      = t.separator,
        .shadow       = t.toast_shadow,
    };
    return t;
}

ThemeData ThemeData::live(uint8_t seed_r, uint8_t seed_g, uint8_t seed_b, float opacity) {
    using theme_colors::withAlpha;

    const float rf = static_cast<float>(seed_r) / 255.0f;
    const float gf = static_cast<float>(seed_g) / 255.0f;
    const float bf = static_cast<float>(seed_b) / 255.0f;
    const float cmax = std::max({rf, gf, bf});
    const float cmin = std::min({rf, gf, bf});
    const float delta = cmax - cmin;
    float h = 190.0f;
    float s = 0.0f;
    const float l = (cmax + cmin) * 0.5f;
    if (delta > 1e-4f) {
        s = (l > 0.5f) ? (delta / (2.0f - cmax - cmin)) : (delta / (cmax + cmin));
        if (cmax == rf)      h = 60.0f * std::fmod(((gf - bf) / delta) + 6.0f, 6.0f);
        else if (cmax == gf) h = 60.0f * (((bf - rf) / delta) + 2.0f);
        else                 h = 60.0f * (((rf - gf) / delta) + 4.0f);
    }

    auto hsl = [](float hh, float ss, float ll, uint8_t a = 255) -> Color {
        const float c = (1.0f - std::abs(2.0f * ll - 1.0f)) * ss;
        const float x = c * (1.0f - std::abs(std::fmod(hh / 60.0f, 2.0f) - 1.0f));
        const float m = ll - c * 0.5f;
        float r1 = 0.0f, g1 = 0.0f, b1 = 0.0f;
        if      (hh < 60.0f)  { r1 = c; g1 = x; }
        else if (hh < 120.0f) { r1 = x; g1 = c; }
        else if (hh < 180.0f) { g1 = c; b1 = x; }
        else if (hh < 240.0f) { g1 = x; b1 = c; }
        else if (hh < 300.0f) { r1 = x; b1 = c; }
        else                  { r1 = c; b1 = x; }
        auto ch = [m](float v) {
            return static_cast<uint8_t>(std::clamp((v + m) * 255.0f + 0.5f, 0.0f, 255.0f));
        };
        return makeColorARGB(a, ch(r1), ch(g1), ch(b1));
    };

    const bool is_achromatic = (s < 0.07f);
    const float accent_h = is_achromatic ? 205.0f : h;
    const float sec_h    = is_achromatic ? 215.0f : std::fmod(h + 15.0f, 360.0f);
    const float sec_s    = is_achromatic ? 0.20f : std::clamp(s * 1.08f, 0.65f, 0.86f);
    const float surf_s   = is_achromatic ? 0.06f : std::clamp(s * 0.48f, 0.24f, 0.45f);

    ThemeData t = dark(opacity);
    t.is_dark              = true;
    t.mode                 = ThemeMode::Live;
    t.seed_color           = makeColorRGB(seed_r, seed_g, seed_b);
    t.background           = hsl(accent_h, surf_s, 0.065f);
    t.second_background    = hsl(accent_h, surf_s, 0.098f);
    t.alternate_background = hsl(accent_h, surf_s, 0.140f);
    t.text                 = hsl(accent_h, is_achromatic ? 0.04f : 0.16f, 0.96f);
    t.disabled_text        = hsl(accent_h, is_achromatic ? 0.06f : 0.20f, 0.72f);
    t.accent               = hsl(sec_h,    sec_s,  0.68f);
    t.on_accent            = hsl(accent_h, 0.42f,  0.08f);
    t.separator            = withAlpha(t.accent, 0.16f);
    t.header_separator     = withAlpha(t.accent, 0.12f);
    t.control_track        = hsl(accent_h, surf_s, 0.115f);
    t.control_plate        = hsl(accent_h, surf_s * 0.9f, 0.22f);
    t.field_focus_ring     = withAlpha(t.accent, 0.30f);
    t.alert_background     = t.second_background;
    t.menu_highlight       = withAlpha(t.accent, 0.85f);

    t.colorScheme = ColorScheme{
        .primary      = t.accent,
        .onPrimary    = t.on_accent,
        .secondary    = t.accent,
        .onSecondary  = t.on_accent,
        .background   = t.background,
        .onBackground = t.text,
        .surface      = t.second_background,
        .onSurface    = t.text,
        .error        = t.destructive,
        .onError      = 0xFFFFFFFF,
        .outline      = t.separator,
        .shadow       = t.toast_shadow,
    };
    return t;
}

ThemeData ThemeData::live(Color seed_color, float opacity) {
    uint8_t r = static_cast<uint8_t>((seed_color >> 16) & 0xFF);
    uint8_t g = static_cast<uint8_t>((seed_color >> 8)  & 0xFF);
    uint8_t b = static_cast<uint8_t>(seed_color & 0xFF);
    return live(r, g, b, opacity);
}

ThemeData ThemeData::lerp(const ThemeData& a, const ThemeData& b, float t) {
    using theme_colors::lerpColor;
    t = std::clamp(t, 0.0f, 1.0f);
    ThemeData res = (t < 0.5f) ? a : b;
    res.is_dark      = b.is_dark;
    res.apps_opacity = a.apps_opacity + (b.apps_opacity - a.apps_opacity) * t;
    res.seed_color   = lerpColor(a.seed_color, b.seed_color, t);

    res.background               = lerpColor(a.background,               b.background,               t);
    res.second_background        = lerpColor(a.second_background,        b.second_background,        t);
    res.alternate_background     = lerpColor(a.alternate_background,     b.alternate_background,     t);
    res.text                     = lerpColor(a.text,                     b.text,                     t);
    res.disabled_text            = lerpColor(a.disabled_text,            b.disabled_text,            t);
    res.accent                   = lerpColor(a.accent,                   b.accent,                   t);
    res.on_accent                = lerpColor(a.on_accent,                b.on_accent,                t);
    res.muted_plate              = lerpColor(a.muted_plate,              b.muted_plate,              t);
    res.separator                = lerpColor(a.separator,                b.separator,                t);
    res.header_separator         = lerpColor(a.header_separator,         b.header_separator,         t);
    res.destructive              = lerpColor(a.destructive,              b.destructive,              t);
    res.control_track            = lerpColor(a.control_track,            b.control_track,            t);
    res.control_plate            = lerpColor(a.control_plate,            b.control_plate,            t);
    res.control_plate_shadow     = lerpColor(a.control_plate_shadow,     b.control_plate_shadow,     t);
    res.control_text_pressed     = lerpColor(a.control_text_pressed,     b.control_text_pressed,     t);
    res.scrollbar_thumb          = lerpColor(a.scrollbar_thumb,          b.scrollbar_thumb,          t);
    res.scrollbar_thumb_dragging = lerpColor(a.scrollbar_thumb_dragging, b.scrollbar_thumb_dragging, t);
    res.field_placeholder        = lerpColor(a.field_placeholder,        b.field_placeholder,        t);
    res.field_focus_ring         = lerpColor(a.field_focus_ring,         b.field_focus_ring,         t);
    res.alert_background         = lerpColor(a.alert_background,         b.alert_background,         t);
    res.alert_text               = lerpColor(a.alert_text,               b.alert_text,               t);
    res.dialog_button_bg         = lerpColor(a.dialog_button_bg,         b.dialog_button_bg,         t);
    res.dialog_button_bg_pressed = lerpColor(a.dialog_button_bg_pressed, b.dialog_button_bg_pressed, t);
    res.dialog_destructive_bg    = lerpColor(a.dialog_destructive_bg,    b.dialog_destructive_bg,    t);
    res.dialog_destructive_text  = lerpColor(a.dialog_destructive_text,  b.dialog_destructive_text,  t);
    res.menu_highlight           = lerpColor(a.menu_highlight,           b.menu_highlight,           t);
    res.menu_separator           = lerpColor(a.menu_separator,           b.menu_separator,           t);
    res.menu_disabled_text       = lerpColor(a.menu_disabled_text,       b.menu_disabled_text,       t);
    res.toast_shadow             = lerpColor(a.toast_shadow,             b.toast_shadow,             t);

    res.colorScheme = ColorScheme{
        .primary      = res.accent,
        .onPrimary    = res.on_accent,
        .secondary    = lerpColor(a.colorScheme.secondary,   b.colorScheme.secondary,   t),
        .onSecondary  = lerpColor(a.colorScheme.onSecondary, b.colorScheme.onSecondary, t),
        .background   = res.background,
        .onBackground = res.text,
        .surface      = res.second_background,
        .onSurface    = res.text,
        .error        = res.destructive,
        .onError      = lerpColor(a.colorScheme.onError,     b.colorScheme.onError,     t),
        .outline      = res.separator,
        .shadow       = res.toast_shadow,
    };
    return res;
}

// ════════════════════════════════════════════════════════════════
// OS-Specific Theme Detection & Live Watchers
// ════════════════════════════════════════════════════════════════

namespace {

std::string trimString(std::string_view sv) {
    size_t a = sv.find_first_not_of(" \t\r\n");
    if (a == std::string_view::npos) return {};
    size_t b = sv.find_last_not_of(" \t\r\n");
    return std::string(sv.substr(a, b - a + 1));
}

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

ThemeMode normalizeObsidianMode(const std::string& raw) {
    const std::string low = toLowerCopy(trimString(raw));
    if (low == "light" || low == "retro") return ThemeMode::Light;
    if (low == "live" || low == "dynamic" || low == "material") return ThemeMode::Live;
    return ThemeMode::Dark;
}

#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)

std::string runCommandOutput(const char* cmd) {
    FILE* pipe = ::popen(cmd, "r");
    if (!pipe) return {};
    std::string out;
    char buf[256];
    while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
        out += buf;
        if (out.size() > 2048) break;
    }
    ::pclose(pipe);
    return trimString(out);
}

std::string xdgConfigBase() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && xdg[0] != '\0') {
        return std::string(xdg);
    }
    if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
        return std::string(home) + "/.config";
    }
    return "/tmp";
}

std::string obsidianSocketPath() {
    if (const char* rt = std::getenv("XDG_RUNTIME_DIR"); rt && rt[0] != '\0') {
        return std::string(rt) + "/obsidian-shell.sock";
    }
    return "/tmp/obsidian-shell-" + std::to_string(::getuid()) + ".sock";
}

int connectUnixSocket(const std::string& path) {
    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.size() >= sizeof(addr.sun_path)) {
        ::close(fd);
        return -1;
    }
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
    if (::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

bool sendAllUnix(int fd, std::string_view data) {
    size_t off = 0;
    while (off < data.size()) {
        ssize_t n = ::send(fd, data.data() + off, data.size() - off, MSG_NOSIGNAL);
        if (n > 0) off += static_cast<size_t>(n);
        else if (n < 0 && errno == EINTR) continue;
        else return false;
    }
    return true;
}

bool loadObsidianSeedFromDisk(SystemThemeInfo& info) {
    std::ifstream in(xdgConfigBase() + "/obsidian/theme_state.conf");
    if (!in.is_open()) return false;
    std::string line, section;
    while (std::getline(in, line)) {
        std::string s = trimString(line);
        if (s.empty() || s[0] == '#' || s[0] == ';') continue;
        if (s.front() == '[' && s.back() == ']') {
            section = trimString(std::string_view(s).substr(1, s.size() - 2));
            continue;
        }
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trimString(std::string_view(s).substr(0, eq));
        std::string v = trimString(std::string_view(s).substr(eq + 1));
        if (section == "theme" && k == "seed") {
            uint8_t r = 0, g = 0, b = 0;
            if (theme_colors::parseHexRgb(v, r, g, b)) {
                info.seed_color = makeColorRGB(r, g, b);
                return true;
            }
        }
    }
    return false;
}

bool fetchObsidianViaSocket(SystemThemeInfo& info) {
    int fd = connectUnixSocket(obsidianSocketPath());
    if (fd < 0) return false;
    if (!sendAllUnix(fd, "GET\n")) {
        ::close(fd);
        return false;
    }

    std::string buf;
    char tmp[4096];
    bool got_end = false;
    while (!got_end) {
        struct pollfd pfd{fd, POLLIN, 0};
        if (::poll(&pfd, 1, 300) <= 0) break;
        ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
        if (n <= 0) break;
        buf.append(tmp, static_cast<size_t>(n));
        if (buf.find("\nEND\n") != std::string::npos || buf == "END\n") {
            got_end = true;
        }
    }
    ::close(fd);
    if (!got_end) return false;

    std::istringstream iss(buf);
    std::string line;
    bool saw_seed = false;
    while (std::getline(iss, line)) {
        line = trimString(line);
        if (line == "END") break;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (k == "appearance.theme") {
            info.mode = normalizeObsidianMode(v);
        } else if (k == "theme.seed") {
            uint8_t r = 0, g = 0, b = 0;
            if (theme_colors::parseHexRgb(v, r, g, b)) {
                info.seed_color = makeColorRGB(r, g, b);
                saw_seed = true;
            }
        } else if (k == "appearance.apps_opacity") {
            try {
                info.apps_opacity = std::clamp(std::stof(v), 0.0f, 1.0f);
            } catch (...) {}
        }
    }
    if (!saw_seed) {
        loadObsidianSeedFromDisk(info);
    }
    info.source = ThemeSource::ObsidianSocket;
    return true;
}

bool loadObsidianFromDisk(SystemThemeInfo& info) {
    std::ifstream in(xdgConfigBase() + "/obsidian/shell.conf");
    if (!in.is_open()) return false;

    bool found_theme = false;
    std::string line, section;
    while (std::getline(in, line)) {
        std::string s = trimString(line);
        if (s.empty() || s[0] == '#' || s[0] == ';') continue;
        if (s.front() == '[' && s.back() == ']') {
            section = trimString(std::string_view(s).substr(1, s.size() - 2));
            continue;
        }
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trimString(std::string_view(s).substr(0, eq));
        std::string v = trimString(std::string_view(s).substr(eq + 1));
        if (section == "appearance") {
            if (k == "theme") {
                info.mode = normalizeObsidianMode(v);
                found_theme = true;
            } else if (k == "apps_opacity") {
                try {
                    info.apps_opacity = std::clamp(std::stof(v), 0.0f, 1.0f);
                } catch (...) {}
            }
        }
    }
    if (!found_theme) return false;
    loadObsidianSeedFromDisk(info);
    info.source = ThemeSource::ObsidianConfig;
    return true;
}

bool detectXdgPortalTheme(SystemThemeInfo& info) {
    // Official XDG Desktop Portal spec: 1 = prefer dark, 2 = prefer light, 0 = no preference
    std::string out = runCommandOutput(
        "gdbus call --session --dest org.freedesktop.portal.Desktop "
        "--object-path /org/freedesktop/portal/desktop "
        "--method org.freedesktop.portal.Settings.Read "
        "org.freedesktop.appearance color-scheme 2>/dev/null");
    if (out.empty()) return false;

    if (out.find("uint32 1") != std::string::npos) {
        info.mode = ThemeMode::Dark;
        info.source = ThemeSource::XdgPortal;
        return true;
    }
    if (out.find("uint32 2") != std::string::npos) {
        info.mode = ThemeMode::Light;
        info.source = ThemeSource::XdgPortal;
        return true;
    }
    return false;
}

bool detectGtkSettingsTheme(SystemThemeInfo& info) {
    // 1. GNOME gsettings color-scheme
    std::string gs = toLowerCopy(runCommandOutput(
        "gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null"));
    if (gs.find("prefer-dark") != std::string::npos) {
        info.mode = ThemeMode::Dark;
        info.source = ThemeSource::GtkSettings;
        return true;
    }
    if (gs.find("prefer-light") != std::string::npos) {
        info.mode = ThemeMode::Light;
        info.source = ThemeSource::GtkSettings;
        return true;
    }

    // 2. GTK settings.ini files
    const std::string cfg = xdgConfigBase();
    const char* files[] = {"/gtk-4.0/settings.ini", "/gtk-3.0/settings.ini"};
    for (const char* rel : files) {
        std::ifstream in(cfg + rel);
        if (!in.is_open()) continue;
        std::string line;
        while (std::getline(in, line)) {
            std::string s = toLowerCopy(trimString(line));
            if (s.rfind("gtk-application-prefer-dark-theme", 0) == 0) {
                size_t eq = s.find('=');
                if (eq != std::string::npos) {
                    std::string v = trimString(std::string_view(s).substr(eq + 1));
                    info.mode = (v == "1" || v == "true") ? ThemeMode::Dark : ThemeMode::Light;
                    info.source = ThemeSource::GtkSettings;
                    return true;
                }
            } else if (s.rfind("gtk-theme-name", 0) == 0) {
                size_t eq = s.find('=');
                if (eq != std::string::npos) {
                    std::string v = trimString(std::string_view(s).substr(eq + 1));
                    if (v.find("dark") != std::string::npos) {
                        info.mode = ThemeMode::Dark;
                        info.source = ThemeSource::GtkSettings;
                        return true;
                    }
                }
            }
        }
    }

    // 3. GTK_THEME environment variable
    if (const char* env_theme = std::getenv("GTK_THEME"); env_theme && env_theme[0] != '\0') {
        std::string low = toLowerCopy(env_theme);
        info.mode = (low.find("dark") != std::string::npos) ? ThemeMode::Dark : ThemeMode::Light;
        info.source = ThemeSource::GtkSettings;
        return true;
    }

    return false;
}

bool detectKdeGlobalsTheme(SystemThemeInfo& info) {
    std::ifstream in(xdgConfigBase() + "/kdeglobals");
    if (!in.is_open()) return false;

    std::string line, section;
    while (std::getline(in, line)) {
        std::string s = trimString(line);
        if (s.empty() || s[0] == '#' || s[0] == ';') continue;
        if (s.front() == '[' && s.back() == ']') {
            section = trimString(std::string_view(s).substr(1, s.size() - 2));
            continue;
        }
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trimString(std::string_view(s).substr(0, eq));
        std::string v = trimString(std::string_view(s).substr(eq + 1));
        if (section == "Colors:Window" && k == "BackgroundNormal") {
            int r = 0, g = 0, b = 0;
            if (std::sscanf(v.c_str(), "%d,%d,%d", &r, &g, &b) == 3) {
                float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                info.mode = (lum < 128.0f) ? ThemeMode::Dark : ThemeMode::Light;
                info.source = ThemeSource::KdeGlobals;
                return true;
            }
        } else if (section == "General" && k == "ColorScheme") {
            std::string low = toLowerCopy(v);
            if (low.find("dark") != std::string::npos) {
                info.mode = ThemeMode::Dark;
                info.source = ThemeSource::KdeGlobals;
                return true;
            }
            if (low.find("light") != std::string::npos) {
                info.mode = ThemeMode::Light;
                info.source = ThemeSource::KdeGlobals;
                return true;
            }
        }
    }
    return false;
}

#endif // Linux / POSIX

SystemThemeInfo detectSystemThemeImpl() {
    SystemThemeInfo info;

#if defined(_WIN32)
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme",
                     RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS) {
        info.mode = (value == 0) ? ThemeMode::Dark : ThemeMode::Light;
        info.source = ThemeSource::WindowsRegistry;
    }
    DWORD dwm_col = 0;
    DWORD dwm_size = sizeof(dwm_col);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\DWM",
                     L"ColorizationColor",
                     RRF_RT_REG_DWORD, nullptr, &dwm_col, &dwm_size) == ERROR_SUCCESS) {
        info.seed_color = 0xFF000000u | (dwm_col & 0x00FFFFFFu);
    }
#elif defined(__EMSCRIPTEN__)
    int is_dark = EM_ASM_INT({
        return (typeof window !== 'undefined' && window.matchMedia &&
                window.matchMedia('(prefers-color-scheme: dark)').matches) ? 1 : 0;
    });
    info.mode = is_dark ? ThemeMode::Dark : ThemeMode::Light;
    info.source = ThemeSource::WebMediaQuery;
#elif defined(__ANDROID__)
    info.mode = ThemeMode::Dark;
    info.source = ThemeSource::AndroidConfig;
#elif defined(__APPLE__)
    std::string out = runCommandOutput("defaults read -g AppleInterfaceStyle 2>/dev/null");
    info.mode = (out.find("Dark") != std::string::npos) ? ThemeMode::Dark : ThemeMode::Light;
    info.source = ThemeSource::MacOSDefaults;
#else
    if (fetchObsidianViaSocket(info)) return info;
    if (loadObsidianFromDisk(info))   return info;
    if (detectXdgPortalTheme(info))   return info;
    if (detectGtkSettingsTheme(info)) return info;
    if (detectKdeGlobalsTheme(info))  return info;
#endif

    return info;
}

// ════════════════════════════════════════════════════════════════
// ThemeManager Internal State
// ════════════════════════════════════════════════════════════════

struct ThemeEngineState {
    std::mutex mutex;
    bool initialized = false;
    bool has_custom_theme = false;

    ThemeMode configured_mode = ThemeMode::System;
    SystemThemeInfo system_info{};
    ThemeData active_theme = ThemeData::dark();

    bool pending_emit = false;
    ThemeData pending_theme = ThemeData::dark();

    Signal<const ThemeData&> on_theme_changed;

    std::atomic<bool> watching{false};
    std::thread worker;
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    int stop_pipe[2]{-1, -1};
#elif defined(_WIN32)
    HANDLE stop_event = nullptr;
#endif

    static ThemeData buildThemeFromInfo(ThemeMode configured, const SystemThemeInfo& sys,
                                        bool custom_flag, const ThemeData& custom_val) {
        if (custom_flag) return custom_val;

        ThemeMode effective = (configured == ThemeMode::System) ? sys.mode : configured;
        const bool is_obsidian = (sys.source == ThemeSource::ObsidianSocket ||
                                  sys.source == ThemeSource::ObsidianConfig);
        const float effective_opacity = is_obsidian ? std::clamp(sys.apps_opacity, 0.0f, 1.0f) : 1.0f;

        ThemeData out;
        if (effective == ThemeMode::Light) {
            out = ThemeData::light(effective_opacity);
        } else if (effective == ThemeMode::Live) {
            out = ThemeData::live(sys.seed_color, effective_opacity);
        } else {
            out = ThemeData::dark(effective_opacity);
        }
        out.has_compositor_opacity = is_obsidian;
        out.apps_opacity = std::clamp(sys.apps_opacity, 0.0f, 1.0f);
        out.seed_color = sys.seed_color;
        out.source = (configured == ThemeMode::System) ? sys.source : ThemeSource::Manual;
        return out;
    }

    static bool themeChangedSignificantly(const ThemeData& a, const ThemeData& b) noexcept {
        return a.is_dark != b.is_dark ||
               a.mode != b.mode ||
               a.has_compositor_opacity != b.has_compositor_opacity ||
               a.seed_color != b.seed_color ||
               a.background != b.background ||
               a.accent != b.accent ||
               std::abs(a.apps_opacity - b.apps_opacity) > 1e-3f;
    }

    void ensureInitializedLocked() {
        if (initialized) return;
        initialized = true;
        system_info = detectSystemThemeImpl();
        active_theme = buildThemeFromInfo(configured_mode, system_info, has_custom_theme, active_theme);
    }

    void applySystemUpdateFromWorker(const SystemThemeInfo& new_info) {
        std::lock_guard<std::mutex> lock(mutex);
        system_info = new_info;
        if (has_custom_theme) return;

        const ThemeData& baseline = pending_emit ? pending_theme : active_theme;
        ThemeData next = buildThemeFromInfo(configured_mode, system_info, false, baseline);
        if (themeChangedSignificantly(baseline, next)) {
            pending_theme = next;
            pending_emit = true;
        }
    }

    void workerLoop() {
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
        while (watching.load(std::memory_order_acquire)) {
            int fd = connectUnixSocket(obsidianSocketPath());
            if (fd >= 0) {
                // Connected to live Obsidian Shell theme socket
                SystemThemeInfo current_sys;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    current_sys = system_info;
                }
                if (fetchObsidianViaSocket(current_sys)) {
                    applySystemUpdateFromWorker(current_sys);
                }

                if (!sendAllUnix(fd, "SUB\n")) {
                    ::close(fd);
                    continue;
                }

                std::string buf;
                char tmp[1024];
                while (watching.load(std::memory_order_acquire)) {
                    struct pollfd pfds[2];
                    pfds[0] = {fd, POLLIN, 0};
                    pfds[1] = {stop_pipe[0], POLLIN, 0};
                    int nfds = (stop_pipe[0] >= 0) ? 2 : 1;

                    int ret = ::poll(pfds, nfds, 1000);
                    if (ret < 0) {
                        if (errno == EINTR) continue;
                        break;
                    }
                    if (ret == 0) continue;
                    if (nfds == 2 && (pfds[1].revents & POLLIN)) {
                        ::close(fd);
                        return;
                    }
                    if (pfds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) break;
                    if (pfds[0].revents & POLLIN) {
                        ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
                        if (n <= 0) break;
                        buf.append(tmp, static_cast<size_t>(n));
                        size_t nl = 0;
                        while ((nl = buf.find('\n')) != std::string::npos) {
                            std::string line = trimString(std::string_view(buf).substr(0, nl));
                            buf.erase(0, nl + 1);
                            if (line.rfind("EVT ", 0) == 0) {
                                std::string kv = line.substr(4);
                                size_t eq = kv.find('=');
                                if (eq == std::string::npos) continue;
                                std::string k = kv.substr(0, eq);
                                std::string v = kv.substr(eq + 1);

                                SystemThemeInfo next_sys;
                                {
                                    std::lock_guard<std::mutex> lock(mutex);
                                    next_sys = system_info;
                                }
                                bool touched = false;
                                if (k == "appearance.theme") {
                                    next_sys.mode = normalizeObsidianMode(v);
                                    next_sys.source = ThemeSource::ObsidianSocket;
                                    touched = true;
                                } else if (k == "theme.seed") {
                                    uint8_t r = 0, g = 0, b = 0;
                                    if (theme_colors::parseHexRgb(v, r, g, b)) {
                                        next_sys.seed_color = makeColorRGB(r, g, b);
                                        next_sys.source = ThemeSource::ObsidianSocket;
                                        touched = true;
                                    }
                                } else if (k == "appearance.apps_opacity") {
                                    try {
                                        next_sys.apps_opacity = std::clamp(std::stof(v), 0.0f, 1.0f);
                                        next_sys.source = ThemeSource::ObsidianSocket;
                                        touched = true;
                                    } catch (...) {}
                                }
                                if (touched) {
                                    applySystemUpdateFromWorker(next_sys);
                                }
                            }
                        }
                    }
                }
                ::close(fd);
                continue;
            }

            // No Obsidian socket active: poll OS desktop theme cleanly every 2s
            struct pollfd pfd{stop_pipe[0], POLLIN, 0};
            if (stop_pipe[0] >= 0) {
                if (::poll(&pfd, 1, 2000) > 0) break;
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(2000));
            }
            if (!watching.load(std::memory_order_acquire)) break;

            SystemThemeInfo polled = detectSystemThemeImpl();
            applySystemUpdateFromWorker(polled);
        }
#elif defined(_WIN32)
        HKEY hkey = nullptr;
        const bool has_key = (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0, KEY_NOTIFY, &hkey) == ERROR_SUCCESS);
        HANDLE reg_event = has_key ? CreateEventW(nullptr, TRUE, FALSE, nullptr) : nullptr;

        while (watching.load(std::memory_order_acquire)) {
            if (has_key && reg_event) {
                ResetEvent(reg_event);
                if (RegNotifyChangeKeyValue(hkey, FALSE, REG_NOTIFY_CHANGE_LAST_SET, reg_event, TRUE) == ERROR_SUCCESS) {
                    HANDLE handles[2] = {stop_event, reg_event};
                    DWORD wait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                    if (wait == WAIT_OBJECT_0) break;
                    if (wait == WAIT_OBJECT_0 + 1) {
                        applySystemUpdateFromWorker(detectSystemThemeImpl());
                    }
                    continue;
                }
            }
            if (stop_event && WaitForSingleObject(stop_event, 2000) == WAIT_OBJECT_0) break;
            applySystemUpdateFromWorker(detectSystemThemeImpl());
        }

        if (reg_event) CloseHandle(reg_event);
        if (hkey) RegCloseKey(hkey);
#endif
    }
};

ThemeEngineState& engineState() {
    static ThemeEngineState s_state;
    return s_state;
}

} // namespace

// ════════════════════════════════════════════════════════════════
// ThemeManager Public API
// ════════════════════════════════════════════════════════════════

void ThemeManager::startWatching() {
    auto& st = engineState();
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        st.ensureInitializedLocked();
    }
    if (st.watching.exchange(true)) return;

#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    if (::pipe(st.stop_pipe) != 0) {
        st.stop_pipe[0] = st.stop_pipe[1] = -1;
    }
    st.worker = std::thread([&st]() { st.workerLoop(); });
#elif defined(_WIN32)
    st.stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    st.worker = std::thread([&st]() { st.workerLoop(); });
#endif
}

void ThemeManager::stopWatching() {
    auto& st = engineState();
    if (!st.watching.exchange(false)) return;

#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    if (st.stop_pipe[1] >= 0) {
        char b = 1;
        ssize_t n = ::write(st.stop_pipe[1], &b, 1);
        (void)n;
    }
    if (st.worker.joinable()) st.worker.join();
    if (st.stop_pipe[0] >= 0) ::close(st.stop_pipe[0]);
    if (st.stop_pipe[1] >= 0) ::close(st.stop_pipe[1]);
    st.stop_pipe[0] = st.stop_pipe[1] = -1;
#elif defined(_WIN32)
    if (st.stop_event) SetEvent(st.stop_event);
    if (st.worker.joinable()) st.worker.join();
    if (st.stop_event) {
        CloseHandle(st.stop_event);
        st.stop_event = nullptr;
    }
#endif
}

bool ThemeManager::pollPendingUpdates() {
    auto& st = engineState();
    ThemeData snapshot;
    bool should_emit = false;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        st.ensureInitializedLocked();
        if (st.pending_emit) {
            st.pending_emit = false;
            st.active_theme = st.pending_theme;
            snapshot = st.active_theme;
            should_emit = true;
        }
    }
    if (should_emit) {
        st.on_theme_changed.emit(snapshot);
    }
    return should_emit;
}

SystemThemeInfo ThemeManager::detectSystemTheme() {
    return detectSystemThemeImpl();
}

void ThemeManager::setMode(ThemeMode mode) {
    auto& st = engineState();
    ThemeData snapshot;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        st.ensureInitializedLocked();
        st.configured_mode = mode;
        st.has_custom_theme = false;
        ThemeData next = ThemeEngineState::buildThemeFromInfo(st.configured_mode, st.system_info, false, st.active_theme);
        if (ThemeEngineState::themeChangedSignificantly(st.active_theme, next) || st.active_theme.source != next.source) {
            st.active_theme = next;
            snapshot = next;
            changed = true;
        }
    }
    if (changed) {
        st.on_theme_changed.emit(snapshot);
    }
}

void ThemeManager::setCustomTheme(const ThemeData& theme) {
    auto& st = engineState();
    ThemeData snapshot = theme;
    snapshot.source = ThemeSource::Manual;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        st.ensureInitializedLocked();
        st.has_custom_theme = true;
        st.active_theme = snapshot;
    }
    st.on_theme_changed.emit(snapshot);
}

void ThemeManager::setLiveSeed(uint8_t r, uint8_t g, uint8_t b) {
    setLiveSeed(makeColorRGB(r, g, b));
}

void ThemeManager::setLiveSeed(Color seed_color) {
    auto& st = engineState();
    ThemeData snapshot;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        st.ensureInitializedLocked();
        st.system_info.seed_color = 0xFF000000u | (seed_color & 0x00FFFFFFu);
        if (!st.has_custom_theme) {
            ThemeData next = ThemeEngineState::buildThemeFromInfo(st.configured_mode, st.system_info, false, st.active_theme);
            if (ThemeEngineState::themeChangedSignificantly(st.active_theme, next)) {
                st.active_theme = next;
                snapshot = next;
                changed = true;
            }
        }
    }
    if (changed) {
        st.on_theme_changed.emit(snapshot);
    }
}

void ThemeManager::setAppsOpacity(float opacity) {
    auto& st = engineState();
    ThemeData snapshot;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        st.ensureInitializedLocked();
        st.system_info.apps_opacity = std::clamp(opacity, 0.0f, 1.0f);
        if (!st.has_custom_theme) {
            ThemeData next = ThemeEngineState::buildThemeFromInfo(st.configured_mode, st.system_info, false, st.active_theme);
            if (ThemeEngineState::themeChangedSignificantly(st.active_theme, next)) {
                st.active_theme = next;
                snapshot = next;
                changed = true;
            }
        }
    }
    if (changed) {
        st.on_theme_changed.emit(snapshot);
    }
}

void ThemeManager::notifySystemThemeChanged(bool is_dark, ThemeSource src) {
    auto& st = engineState();
    ThemeData snapshot;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        st.ensureInitializedLocked();
        st.system_info.mode = is_dark ? ThemeMode::Dark : ThemeMode::Light;
        st.system_info.source = src;
        if (!st.has_custom_theme && st.configured_mode == ThemeMode::System) {
            ThemeData next = ThemeEngineState::buildThemeFromInfo(st.configured_mode, st.system_info, false, st.active_theme);
            if (ThemeEngineState::themeChangedSignificantly(st.active_theme, next)) {
                st.active_theme = next;
                snapshot = next;
                changed = true;
            }
        }
    }
    if (changed) {
        st.on_theme_changed.emit(snapshot);
    }
}

void ThemeManager::reset() {
    stopWatching();
    auto& st = engineState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.initialized = false;
    st.has_custom_theme = false;
    st.configured_mode = ThemeMode::System;
    st.pending_emit = false;
    st.ensureInitializedLocked();
}

ThemeMode ThemeManager::mode() {
    auto& st = engineState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.ensureInitializedLocked();
    return st.configured_mode;
}

ThemeMode ThemeManager::resolvedMode() {
    auto& st = engineState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.ensureInitializedLocked();
    return st.active_theme.mode;
}

bool ThemeManager::isDark() {
    auto& st = engineState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.ensureInitializedLocked();
    return st.active_theme.is_dark;
}

bool ThemeManager::isLight() {
    return !isDark();
}

bool ThemeManager::isLive() {
    return resolvedMode() == ThemeMode::Live;
}

bool ThemeManager::isObsidianEnvironment() {
    auto& st = engineState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.ensureInitializedLocked();
    return st.active_theme.has_compositor_opacity;
}

float ThemeManager::appsOpacity() {
    auto& st = engineState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.ensureInitializedLocked();
    return st.active_theme.apps_opacity;
}

float ThemeManager::windowOpacity() {
    auto& st = engineState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.ensureInitializedLocked();
    return st.active_theme.windowOpacity();
}

Color ThemeManager::liveSeed() {
    auto& st = engineState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.ensureInitializedLocked();
    return st.active_theme.seed_color;
}

ThemeSource ThemeManager::source() {
    auto& st = engineState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.ensureInitializedLocked();
    return st.active_theme.source;
}

std::string_view ThemeManager::sourceName(ThemeSource src) noexcept {
    switch (src) {
        case ThemeSource::Default:         return "Default";
        case ThemeSource::ObsidianSocket:  return "Obsidian Shell Socket";
        case ThemeSource::ObsidianConfig:  return "Obsidian Config";
        case ThemeSource::XdgPortal:       return "XDG Desktop Portal";
        case ThemeSource::GtkSettings:     return "GTK / GNOME Settings";
        case ThemeSource::KdeGlobals:      return "KDE Plasma Globals";
        case ThemeSource::WindowsRegistry: return "Windows Registry";
        case ThemeSource::WebMediaQuery:   return "Web prefers-color-scheme";
        case ThemeSource::AndroidConfig:   return "Android Configuration";
        case ThemeSource::MacOSDefaults:   return "macOS Appearance";
        case ThemeSource::Manual:          return "Manual Override";
    }
    return "Unknown";
}

std::string_view ThemeManager::modeName(ThemeMode m) noexcept {
    switch (m) {
        case ThemeMode::System: return "System";
        case ThemeMode::Light:  return "Light";
        case ThemeMode::Dark:   return "Dark";
        case ThemeMode::Live:   return "Live";
    }
    return "Unknown";
}

const ThemeData& ThemeManager::current() {
    auto& st = engineState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.ensureInitializedLocked();
    return st.active_theme;
}

Signal<const ThemeData&>& ThemeManager::onThemeChanged() {
    return engineState().on_theme_changed;
}

// ════════════════════════════════════════════════════════════════
// ThemeBuilder Reactive Widget
// ════════════════════════════════════════════════════════════════

class ThemeBuilderState : public State {
public:
    SlotId slot_ = 0;

    void initState() override {
        State::initState();
        slot_ = ThemeManager::onThemeChanged().connect([this](const ThemeData&) {
            if (!mounted()) return;
            setState([] {});
        });
    }

    void dispose() override {
        if (slot_ != 0) {
            ThemeManager::onThemeChanged().disconnect(slot_);
            slot_ = 0;
        }
        State::dispose();
    }

    WidgetPtr build(BuildContext& ctx) override {
        const auto* w = static_cast<const ThemeBuilder*>(widget());
        if (w && w->builder) {
            return w->builder(ctx, ThemeManager::current());
        }
        return nullptr;
    }
};

std::unique_ptr<State> ThemeBuilder::createState() {
    return std::make_unique<ThemeBuilderState>();
}

} // namespace enki
