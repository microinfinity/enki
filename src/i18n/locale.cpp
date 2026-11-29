/// @file locale.cpp
/// @brief Native OS Locale querying, Obsidian Shell / systemd / POSIX / Win32 / macOS / Web detection.

#include "enki/i18n/locale.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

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
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace enki {

namespace {

std::string trimView(std::string_view sv) {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
    if (sv.size() >= 2 && ((sv.front() == '"' && sv.back() == '"') ||
                           (sv.front() == '\'' && sv.back() == '\''))) {
        sv.remove_prefix(1);
        sv.remove_suffix(1);
    }
    return std::string(sv);
}

bool isUsableLocaleTag(std::string_view raw) {
    std::string s = trimView(raw);
    if (s.empty()) return false;
    std::string lower = s;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower == "c" || lower == "posix" || lower == "c.utf-8" || lower == "c.utf8") {
        return false;
    }
    return true;
}

#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)

std::string homeDir() {
    const char* h = std::getenv("HOME");
    return (h && *h) ? std::string(h) : std::string();
}

std::string obsidianSocketPath() {
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    if (runtime && *runtime) {
        return std::string(runtime) + "/obsidian-shell.sock";
    }
    return "/tmp/obsidian-shell.sock";
}

bool queryObsidianLocaleViaSocket(std::string& out_tag) {
    const std::string path = obsidianSocketPath();
    if (path.size() >= sizeof(sockaddr_un::sun_path)) return false;

    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;

    struct timeval tv{0, 150000}; // 150ms fast timeout
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);

    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return false;
    }

    const char* cmds[] = {"GET system.locale\n", "GET locale\n", "GET language\n"};
    for (const char* cmd : cmds) {
        const size_t len = std::strlen(cmd);
        if (::send(fd, cmd, len, MSG_NOSIGNAL) != static_cast<ssize_t>(len)) {
            break;
        }
        char buf[256];
        ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
        if (n <= 0) break;
        buf[n] = '\0';
        std::string line = trimView(buf);
        if (line.rfind("OK ", 0) == 0) {
            std::string val = trimView(std::string_view(line).substr(3));
            if (isUsableLocaleTag(val)) {
                out_tag = std::move(val);
                ::close(fd);
                return true;
            }
        }
    }

    ::close(fd);
    return false;
}

bool parseLocaleKeyFile(const std::string& file_path, std::string& out_tag) {
    std::ifstream ifs(file_path);
    if (!ifs.is_open()) return false;

    std::string line;
    std::string lc_all, lc_messages, language, lang, custom_locale;
    while (std::getline(ifs, line)) {
        auto hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;

        std::string k = trimView(std::string_view(line).substr(0, eq));
        std::string v = trimView(std::string_view(line).substr(eq + 1));
        if (v.empty()) continue;

        if (k == "system.locale" || k == "locale" || k == "language") {
            if (isUsableLocaleTag(v)) custom_locale = v;
        } else if (k == "LC_ALL") {
            if (isUsableLocaleTag(v)) lc_all = v;
        } else if (k == "LC_MESSAGES") {
            if (isUsableLocaleTag(v)) lc_messages = v;
        } else if (k == "LANGUAGE") {
            auto colon = v.find(':');
            std::string first = (colon != std::string::npos) ? v.substr(0, colon) : v;
            if (isUsableLocaleTag(first)) language = first;
        } else if (k == "LANG") {
            if (isUsableLocaleTag(v)) lang = v;
        }
    }

    if (!custom_locale.empty()) { out_tag = custom_locale; return true; }
    if (!lc_all.empty())        { out_tag = lc_all; return true; }
    if (!lc_messages.empty())   { out_tag = lc_messages; return true; }
    if (!language.empty())      { out_tag = language; return true; }
    if (!lang.empty())          { out_tag = lang; return true; }
    return false;
}

#endif

#if defined(__APPLE__)
bool queryMacOSLocale(std::string& out_tag) {
    FILE* pipe = ::popen("defaults read -g AppleLocale 2>/dev/null", "r");
    if (!pipe) return false;
    char buf[128] = {0};
    std::string result;
    if (std::fgets(buf, sizeof(buf), pipe)) {
        result = trimView(buf);
    }
    ::pclose(pipe);
    if (isUsableLocaleTag(result)) {
        out_tag = result;
        return true;
    }
    return false;
}
#endif

} // namespace

Locale Locale::fromTag(std::string_view tag) {
    std::string cleaned = trimView(tag);
    if (cleaned.empty() || !isUsableLocaleTag(cleaned)) {
        return Locale("en", "US");
    }

    std::string_view sv = cleaned;
    // Strip trailing codeset like ".UTF-8" or "@euro"
    auto dot_pos = sv.find('.');
    if (dot_pos != std::string_view::npos) {
        sv = sv.substr(0, dot_pos);
    }
    auto at_pos = sv.find('@');
    if (at_pos != std::string_view::npos) {
        sv = sv.substr(0, at_pos);
    }

    // Split by '-' or '_' (handles lang, lang-CTRY, lang-Script-CTRY)
    auto sep1 = sv.find_first_of("-_");
    if (sep1 == std::string_view::npos) {
        std::string lang(sv);
        for (char& c : lang) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return Locale(lang);
    }

    std::string lang(sv.substr(0, sep1));
    for (char& c : lang) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    std::string_view rest = sv.substr(sep1 + 1);
    auto sep2 = rest.find_first_of("-_");
    if (sep2 != std::string_view::npos) {
        std::string mid(rest.substr(0, sep2));
        std::string tail(rest.substr(sep2 + 1));
        if (mid.size() == 4) {
            // BCP-47 script (e.g. "Arab", "Latn", "Hans")
            mid[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(mid[0])));
            for (size_t i = 1; i < mid.size(); ++i) {
                mid[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(mid[i])));
            }
            for (char& c : tail) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return Locale(lang, tail, mid);
        }
        for (char& c : mid) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return Locale(lang, mid);
    }

    std::string second(rest);
    if (second.size() == 4) {
        second[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(second[0])));
        for (size_t i = 1; i < second.size(); ++i) {
            second[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(second[i])));
        }
        return Locale(lang, "", second);
    }
    for (char& c : second) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return Locale(lang, second);
}

std::string_view Locale::sourceName(LocaleSource src) noexcept {
    switch (src) {
        case LocaleSource::Default:         return "Default";
        case LocaleSource::ObsidianSocket:  return "Obsidian Shell Socket";
        case LocaleSource::ObsidianConfig:  return "Obsidian Config";
        case LocaleSource::SystemdLocale:   return "System Locale Config";
        case LocaleSource::PosixEnv:        return "POSIX Environment";
        case LocaleSource::WindowsRegistry: return "Windows User Locale";
        case LocaleSource::MacOSDefaults:   return "macOS Locale";
        case LocaleSource::WebNavigator:    return "Browser navigator.language";
        case LocaleSource::AndroidConfig:   return "Android Configuration";
        case LocaleSource::Manual:          return "Manual Override";
    }
    return "Unknown";
}

SystemLocaleInfo detectSystemLocale() {
    SystemLocaleInfo info;
    info.locale = Locale("en", "US");
    info.source = LocaleSource::Default;

#if defined(_WIN32)
    WCHAR buffer[LOCALE_NAME_MAX_LENGTH] = {0};
    if (GetUserDefaultLocaleName(buffer, LOCALE_NAME_MAX_LENGTH) > 0) {
        char utf8[128] = {0};
        WideCharToMultiByte(CP_UTF8, 0, buffer, -1, utf8, sizeof(utf8), nullptr, nullptr);
        if (isUsableLocaleTag(utf8)) {
            info.locale = Locale::fromTag(utf8);
            info.source = LocaleSource::WindowsRegistry;
            return info;
        }
    }
#elif defined(__EMSCRIPTEN__)
    char* lang_ptr = reinterpret_cast<char*>(EM_ASM_INT({
        var l = (typeof navigator !== 'undefined' && navigator.language) ? navigator.language : '';
        var len = lengthBytesUTF8(l) + 1;
        var ptr = _malloc(len);
        stringToUTF8(l, ptr, len);
        return ptr;
    }));
    if (lang_ptr) {
        std::string tag(lang_ptr);
        std::free(lang_ptr);
        if (isUsableLocaleTag(tag)) {
            info.locale = Locale::fromTag(tag);
            info.source = LocaleSource::WebNavigator;
            return info;
        }
    }
#elif defined(__APPLE__)
    std::string mac_tag;
    if (queryMacOSLocale(mac_tag)) {
        info.locale = Locale::fromTag(mac_tag);
        info.source = LocaleSource::MacOSDefaults;
        return info;
    }
#elif !defined(__ANDROID__)
    // 1. Live Obsidian Shell socket (if shell exposes locale/language)
    std::string tag;
    if (queryObsidianLocaleViaSocket(tag)) {
        info.locale = Locale::fromTag(tag);
        info.source = LocaleSource::ObsidianSocket;
        return info;
    }

    // 2. Obsidian disk config (~/.config/obsidian/shell.conf & locale.conf)
    const std::string home = homeDir();
    if (!home.empty()) {
        if (parseLocaleKeyFile(home + "/.config/obsidian/locale.conf", tag) ||
            parseLocaleKeyFile(home + "/.config/obsidian/shell.conf", tag)) {
            info.locale = Locale::fromTag(tag);
            info.source = LocaleSource::ObsidianConfig;
            return info;
        }
        // 3. Per-user systemd / XDG locale.conf (updates live when user changes OS language)
        if (parseLocaleKeyFile(home + "/.config/locale.conf", tag)) {
            info.locale = Locale::fromTag(tag);
            info.source = LocaleSource::SystemdLocale;
            return info;
        }
    }

    // 4. POSIX environment variables: LC_ALL -> LC_MESSAGES -> LANGUAGE -> LANG
    const char* env_vars[] = {"LC_ALL", "LC_MESSAGES", "LANGUAGE", "LANG"};
    for (const char* name : env_vars) {
        const char* val = std::getenv(name);
        if (!val || !*val) continue;
        std::string_view sv(val);
        if (std::strcmp(name, "LANGUAGE") == 0) {
            // Colon-separated priority list (e.g. "ar:en_US:en")
            while (!sv.empty()) {
                auto colon = sv.find(':');
                std::string_view part = (colon == std::string_view::npos) ? sv : sv.substr(0, colon);
                if (isUsableLocaleTag(part)) {
                    info.locale = Locale::fromTag(part);
                    info.source = LocaleSource::PosixEnv;
                    return info;
                }
                if (colon == std::string_view::npos) break;
                sv.remove_prefix(colon + 1);
            }
        } else if (isUsableLocaleTag(sv)) {
            info.locale = Locale::fromTag(sv);
            info.source = LocaleSource::PosixEnv;
            return info;
        }
    }

    // 5. System-wide /etc/locale.conf fallback
    if (parseLocaleKeyFile("/etc/locale.conf", tag)) {
        info.locale = Locale::fromTag(tag);
        info.source = LocaleSource::SystemdLocale;
        return info;
    }
#else
    // Android: fallback to POSIX env until JNI calls I18n::notifySystemLocaleChanged()
    const char* env = std::getenv("LANG");
    if (env && isUsableLocaleTag(env)) {
        info.locale = Locale::fromTag(env);
        info.source = LocaleSource::AndroidConfig;
        return info;
    }
#endif

    return info;
}

Locale Locale::system() {
    return detectSystemLocale().locale;
}

} // namespace enki
