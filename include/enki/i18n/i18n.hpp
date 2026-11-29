#pragma once
/// @file i18n.hpp
/// @brief Master Internationalization (i18n) Engine, GNU Gettext (.po/.mo) Loader,
///        Live OS Locale Watcher, and Declarative Translation API.
///
/// Features:
///   - Native zero-dependency GNU Gettext (.po & .mo) file, string, and directory loading.
///   - Automatic OS locale detection & live watching (Obsidian Shell, systemd, POSIX, Win32, macOS, Web, Android).
///   - Context-aware translations (`msgctxt` via `trContext`), parameter interpolation (`{name}`),
///     and full Unicode CLDR pluralization (`trPlural`).
///   - Reactive `i18nBuilder(...)` & `localizedText(...)` widgets with automatic RTL/LTR detection.
///   - 100% backward compatible with `I18n::define(...)` and `I18n::addTranslations(...)`.
///
/// @copyright ENKI Framework — Apache 2.0 License

#include "enki/core/types.hpp"
#include "enki/core/signal.hpp"
#include "enki/i18n/locale.hpp"
#include "enki/i18n/plural_rules.hpp"
#include "enki/i18n/po_parser.hpp"
#include "enki/widgets/text.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace enki {

/// Arguments map for dynamic text parameter interpolation: {{"name", "Ali"}, {"count", "5"}}
using TranslationArgs = std::unordered_map<std::string, std::string>;

/// @brief Declarative master configuration structure for I18n.
struct I18nConfig {
    Locale default_locale  = Locale("en", "US");
    Locale fallback_locale = Locale("en", "US");

    /// Multi-language string table: [lang_code -> [key -> localized_text]]
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> translations;

    /// Multi-language plural table: [lang_code -> [key -> PluralForms]]
    std::unordered_map<std::string, std::unordered_map<std::string, PluralForms>> plurals;
};

/// @brief Central Internationalization & Translation Manager.
class I18n {
public:
    // ── Lifecycle & OS Locale Watching ──────────────────────────

    /// Start background OS / Obsidian Shell locale watcher and perform initial OS detection.
    /// Automatically called by App::create(). Safe to call multiple times.
    static void startWatching();

    /// Stop background locale watcher thread cleanly. Automatically called by App::~App().
    static void stopWatching();

    /// Drain pending OS locale changes on the UI thread and emit onLocaleChanged().
    /// Automatically called every frame inside App::run().
    /// @return true if the active locale changed on this poll.
    static bool pollPendingUpdates();

    /// Switch between following the OS locale (`LocaleMode::System`) and manual selection.
    static void setMode(LocaleMode mode);

    /// Current locale mode (`System` or `Manual`).
    [[nodiscard]] static LocaleMode mode();

    /// Provenance of the currently active locale.
    [[nodiscard]] static LocaleSource source();

    /// Hook for platform layers (Android JNI / JS) to push live OS locale changes on the UI thread.
    static void notifySystemLocaleChanged(std::string_view tag,
                                          LocaleSource src = LocaleSource::AndroidConfig);

    // ── Catalog Loading (.po / .mo / Directory / In-Memory) ────

    /// Declaratively initialize or bulk-register the i18n configuration.
    static void define(const I18nConfig& config);

    /// Add or update a translation map for a specific language code (e.g. "ar", "en").
    static void addTranslations(std::string_view lang,
                                const std::unordered_map<std::string, std::string>& strings);

    /// Add a declarative plural form definition for a specific language and key.
    static void addPlural(std::string_view lang,
                          std::string_view key,
                          const PluralForms& forms);

    /// Load a GNU Gettext .po file for a language (if `lang` is empty, uses PO `Language:` header).
    static bool loadPoFile(std::string_view lang, const std::string& path, bool skip_fuzzy = true);

    /// Load a GNU Gettext .po catalog from an in-memory UTF-8 string.
    static bool loadPoString(std::string_view lang, std::string_view content, bool skip_fuzzy = true);

    /// Load a compiled binary GNU Gettext .mo file for a language.
    static bool loadMoFile(std::string_view lang, const std::string& path);

    /// Load a compiled binary GNU Gettext .mo catalog from memory.
    static bool loadMoMemory(std::string_view lang, const uint8_t* data, size_t size);

    /// Scan a directory and load all .po / .mo catalogs.
    /// Supports both flat (`locales/ar.po`, `locales/en.po`) and GNU (`locales/ar/LC_MESSAGES/<domain>.mo`) layouts.
    /// @return Number of catalog files successfully loaded.
    static size_t loadDirectory(const std::string& dir, std::string_view domain = "");

    /// Load catalogs for a Gettext text domain from `local_dir` (if provided) and `/usr/share/locale`.
    /// @return Number of catalog files successfully loaded.
    static size_t bindTextDomain(std::string_view domain, const std::string& local_dir = "");

    // ── Active Locale & Queries ─────────────────────────────────

    /// Set the active locale manually (switches mode to `LocaleMode::Manual` and emits onLocaleChanged).
    static void setLocale(const Locale& locale);

    /// Convenience overload to set locale by language tag (e.g. "ar", "ar-IQ", "en-US").
    static void setLocale(std::string_view lang);

    /// Get the current active locale.
    [[nodiscard]] static const Locale& currentLocale();

    /// Get the fallback locale used when a key is missing in the current locale.
    [[nodiscard]] static const Locale& fallbackLocale();

    /// Set the fallback locale.
    static void setFallbackLocale(const Locale& locale);

    /// Check if current locale has Right-to-Left (RTL) directionality.
    [[nodiscard]] static bool isRTL();

    /// Get `TextDirection::RTL` or `TextDirection::LTR` for the current locale.
    [[nodiscard]] static TextDirection textDirection();

    /// Signal emitted on the UI thread when active locale changes.
    static Signal<const Locale&>& onLocaleChanged();

    // ── Translation API ─────────────────────────────────────────

    /// Translate a key into the active locale, with optional `{param}` interpolation.
    [[nodiscard]] static std::string translate(std::string_view key,
                                               const TranslationArgs& args = {});

    /// Translate a key disambiguated by a Gettext `msgctxt` context.
    [[nodiscard]] static std::string translateContext(std::string_view context,
                                                      std::string_view key,
                                                      const TranslationArgs& args = {});

    /// Translate a pluralized key based on count and active locale CLDR / Gettext rules.
    [[nodiscard]] static std::string translatePlural(std::string_view key,
                                                     int64_t count,
                                                     const TranslationArgs& args = {});

    /// Clear all loaded translation stores and reset back to System mode.
    static void reset();
};

// ════════════════════════════════════════════════════════════════
// Ergonomic Free Functions
// ════════════════════════════════════════════════════════════════

/// @brief Translate a key into the current active locale.
inline std::string tr(std::string_view key, const TranslationArgs& args = {}) {
    return I18n::translate(key, args);
}

/// @brief Translate a key within a specific `msgctxt` context.
inline std::string trContext(std::string_view context,
                             std::string_view key,
                             const TranslationArgs& args = {}) {
    return I18n::translateContext(context, key, args);
}

/// @brief Translate a plural key based on count into the active locale.
inline std::string trPlural(std::string_view key, int64_t count, const TranslationArgs& args = {}) {
    return I18n::translatePlural(key, count, args);
}

// ════════════════════════════════════════════════════════════════
// Declarative LocalizedText Widget
// ════════════════════════════════════════════════════════════════

/// @brief A declarative Text widget that automatically subscribes to locale changes.
class LocalizedTextWidget : public StatefulWidget {
public:
    std::string key;
    TextStyle style;
    TranslationArgs args;

    LocalizedTextWidget(std::string_view translation_key,
                        TextStyle text_style = {},
                        TranslationArgs translation_args = {})
        : key(translation_key), style(std::move(text_style)), args(std::move(translation_args)) {}

    std::unique_ptr<State> createState() override;
    [[nodiscard]] std::string_view typeName() const override { return "LocalizedTextWidget"; }
};

/// @brief Declarative factory for a self-updating localized text widget.
inline WidgetPtr localizedText(std::string_view key,
                               const TextStyle& style = {},
                               const TranslationArgs& args = {}) {
    return std::make_shared<LocalizedTextWidget>(key, style, args);
}

// ════════════════════════════════════════════════════════════════
// I18nBuilder — Declarative Reactive Locale Widget
// ════════════════════════════════════════════════════════════════

/// @brief Rebuilds its entire subtree automatically whenever OS or app locale changes.
class I18nBuilder : public StatefulWidget {
public:
    using BuilderFn = std::function<WidgetPtr(BuildContext&, const Locale&)>;

    BuilderFn builder;

    explicit I18nBuilder(BuilderFn fn, Key key = Key::none())
        : StatefulWidget(std::move(key)), builder(std::move(fn)) {}

    [[nodiscard]] std::unique_ptr<State> createState() override;
    [[nodiscard]] std::string_view typeName() const override { return "I18nBuilder"; }
};

/// @brief Declarative helper: rebuilds its subtree automatically on live locale changes.
inline WidgetPtr i18nBuilder(I18nBuilder::BuilderFn builder, Key key = Key::none()) {
    return std::make_shared<I18nBuilder>(std::move(builder), std::move(key));
}

} // namespace enki
