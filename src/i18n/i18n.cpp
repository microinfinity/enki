/// @file i18n.cpp
/// @brief Master Internationalization (i18n) Engine, .po/.mo Catalog Store,
///        Live OS Locale Watcher, and Reactive Widgets implementation.

#include "enki/i18n/i18n.hpp"
#include "enki/state/state.hpp"

#include <atomic>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace enki {

namespace {

namespace fs = std::filesystem;

std::string normalizeLangKey(std::string_view raw) {
    if (raw.empty()) return {};
    return Locale::fromTag(raw).tag();
}

PluralForms mapGettextPluralsToForms(std::string_view lang, const std::vector<std::string>& forms) {
    PluralForms pf;
    if (forms.empty()) return pf;

    const std::string base_lang = Locale::fromTag(lang).language;

    if (base_lang == "ar" && forms.size() >= 6) {
        // GNU gettext standard Arabic 6-form order: zero, one, two, few, many, other
        pf.zero  = forms[0];
        pf.one   = forms[1];
        pf.two   = forms[2];
        pf.few   = forms[3];
        pf.many  = forms[4];
        pf.other = forms[5];
        return pf;
    }

    if ((base_lang == "ru" || base_lang == "uk" || base_lang == "be" || base_lang == "pl") && forms.size() >= 3) {
        pf.one   = forms[0];
        pf.few   = forms[1];
        pf.many  = forms[2];
        pf.other = forms[2];
        return pf;
    }

    if (forms.size() == 1) {
        pf.other = forms[0];
        return pf;
    }

    // Standard 2-form languages (en, fr, de, es, it, tr, etc.)
    pf.one   = forms[0];
    pf.other = forms[1];
    return pf;
}

std::string interpolate(std::string_view text, const TranslationArgs& args) {
    if (args.empty() || text.empty()) {
        return std::string(text);
    }
    std::string result;
    result.reserve(text.size() + 32);
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '{') {
            auto close_pos = text.find('}', i + 1);
            if (close_pos != std::string_view::npos) {
                std::string placeholder(text.substr(i + 1, close_pos - i - 1));
                auto it = args.find(placeholder);
                if (it != args.end()) {
                    result.append(it->second);
                } else {
                    result.append(text.substr(i, close_pos - i + 1));
                }
                i = close_pos + 1;
                continue;
            }
        }
        result.push_back(text[i]);
        ++i;
    }
    return result;
}

struct I18nStore {
    std::mutex mutex;
    bool initialized = false;

    LocaleMode   configured_mode = LocaleMode::System;
    Locale       current_locale{"en", "US"};
    LocaleSource current_source  = LocaleSource::Default;
    Locale       fallback_locale{"en", "US"};

    SystemLocaleInfo system_info{};
    Locale           pending_locale{"en", "US"};
    LocaleSource     pending_source = LocaleSource::Default;
    bool             pending_emit   = false;

    // [language/tag -> [key -> translation]]
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> translations;

    // [language/tag -> [key -> PluralForms]]
    std::unordered_map<std::string, std::unordered_map<std::string, PluralForms>> plurals;

    Signal<const Locale&> on_locale_changed;

    // Background watcher
    std::atomic<bool> watching{false};
    std::thread worker;
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    int stop_pipe[2]{-1, -1};
#elif defined(_WIN32)
    HANDLE stop_event = nullptr;
#endif

    void ensureInitializedLocked() {
        if (initialized) return;
        initialized = true;
        system_info = detectSystemLocale();
        if (configured_mode == LocaleMode::System) {
            current_locale = system_info.locale;
            current_source = system_info.source;
        }
    }

    void mergeCatalogLocked(std::string_view lang_hint, const PoCatalog& catalog) {
        std::string lang = !lang_hint.empty()
            ? normalizeLangKey(lang_hint)
            : normalizeLangKey(catalog.language);
        if (lang.empty()) lang = "en";

        auto& str_map = translations[lang];
        for (const auto& [k, v] : catalog.strings) {
            str_map[k] = v;
        }

        auto& pl_map = plurals[lang];
        for (const auto& [k, forms] : catalog.plurals) {
            pl_map[k] = mapGettextPluralsToForms(lang, forms);
        }
    }

    void queueSystemLocaleFromWorker(const SystemLocaleInfo& next_info) {
        std::lock_guard<std::mutex> lock(mutex);
        system_info = next_info;
        if (configured_mode != LocaleMode::System) return;

        const Locale& baseline = pending_emit ? pending_locale : current_locale;
        if (baseline != next_info.locale) {
            pending_locale = next_info.locale;
            pending_source = next_info.source;
            pending_emit = true;
        }
    }

    void workerLoop() {
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
        while (watching.load(std::memory_order_acquire)) {
            struct pollfd pfd{stop_pipe[0], POLLIN, 0};
            if (stop_pipe[0] >= 0) {
                if (::poll(&pfd, 1, 2000) > 0) break;
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(2000));
            }
            if (!watching.load(std::memory_order_acquire)) break;

            SystemLocaleInfo polled = detectSystemLocale();
            queueSystemLocaleFromWorker(polled);
        }
#elif defined(_WIN32)
        while (watching.load(std::memory_order_acquire)) {
            if (stop_event && WaitForSingleObject(stop_event, 2000) == WAIT_OBJECT_0) break;
            if (!watching.load(std::memory_order_acquire)) break;
            queueSystemLocaleFromWorker(detectSystemLocale());
        }
#endif
    }

    std::string lookupStringLocked(const std::string& key, const TranslationArgs& args,
                                   std::string_view fallback_literal) const {
        const std::string cur_tag  = current_locale.tag();
        const std::string cur_lang = current_locale.language;
        const std::string fb_tag   = fallback_locale.tag();
        const std::string fb_lang  = fallback_locale.language;

        const std::string* candidates[4] = {&cur_tag, &cur_lang, &fb_tag, &fb_lang};
        for (const std::string* cand : candidates) {
            if (cand->empty()) continue;
            auto it_lang = translations.find(*cand);
            if (it_lang != translations.end()) {
                auto it_str = it_lang->second.find(key);
                if (it_str != it_lang->second.end()) {
                    return interpolate(it_str->second, args);
                }
            }
        }
        return interpolate(fallback_literal, args);
    }
};

I18nStore& store() {
    static I18nStore s_store;
    return s_store;
}

} // anonymous namespace

// ════════════════════════════════════════════════════════════════
// Lifecycle & Live OS Locale Watching
// ════════════════════════════════════════════════════════════════

void I18n::startWatching() {
    auto& s = store();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.ensureInitializedLocked();
    }
    if (s.watching.exchange(true)) return;

#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    if (::pipe(s.stop_pipe) != 0) {
        s.stop_pipe[0] = s.stop_pipe[1] = -1;
    }
    s.worker = std::thread([&s]() { s.workerLoop(); });
#elif defined(_WIN32)
    s.stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    s.worker = std::thread([&s]() { s.workerLoop(); });
#endif
}

void I18n::stopWatching() {
    auto& s = store();
    if (!s.watching.exchange(false)) return;

#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    if (s.stop_pipe[1] >= 0) {
        char b = 1;
        ssize_t n = ::write(s.stop_pipe[1], &b, 1);
        (void)n;
    }
    if (s.worker.joinable()) s.worker.join();
    if (s.stop_pipe[0] >= 0) ::close(s.stop_pipe[0]);
    if (s.stop_pipe[1] >= 0) ::close(s.stop_pipe[1]);
    s.stop_pipe[0] = s.stop_pipe[1] = -1;
#elif defined(_WIN32)
    if (s.stop_event) SetEvent(s.stop_event);
    if (s.worker.joinable()) s.worker.join();
    if (s.stop_event) {
        CloseHandle(s.stop_event);
        s.stop_event = nullptr;
    }
#endif
}

bool I18n::pollPendingUpdates() {
    auto& s = store();
    Locale snapshot;
    bool should_emit = false;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.ensureInitializedLocked();
        if (s.pending_emit) {
            s.pending_emit = false;
            if (s.configured_mode == LocaleMode::System) {
                s.current_locale = s.pending_locale;
                s.current_source = s.pending_source;
                snapshot = s.current_locale;
                should_emit = true;
            }
        }
    }
    if (should_emit) {
        s.on_locale_changed.emit(snapshot);
    }
    return should_emit;
}

void I18n::setMode(LocaleMode m) {
    auto& s = store();
    Locale snapshot;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.ensureInitializedLocked();
        s.configured_mode = m;
        if (m == LocaleMode::System) {
            s.system_info = detectSystemLocale();
            if (s.current_locale != s.system_info.locale || s.current_source != s.system_info.source) {
                s.current_locale = s.system_info.locale;
                s.current_source = s.system_info.source;
                snapshot = s.current_locale;
                changed = true;
            }
        }
    }
    if (changed) {
        s.on_locale_changed.emit(snapshot);
    }
}

LocaleMode I18n::mode() {
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.ensureInitializedLocked();
    return s.configured_mode;
}

LocaleSource I18n::source() {
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.ensureInitializedLocked();
    return s.current_source;
}

void I18n::notifySystemLocaleChanged(std::string_view tag, LocaleSource src) {
    auto& s = store();
    Locale next = Locale::fromTag(tag);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.ensureInitializedLocked();
        s.system_info = SystemLocaleInfo{next, src};
        if (s.configured_mode == LocaleMode::System &&
            (s.current_locale != next || s.current_source != src)) {
            s.current_locale = next;
            s.current_source = src;
            changed = true;
        }
    }
    if (changed) {
        s.on_locale_changed.emit(next);
    }
}

// ════════════════════════════════════════════════════════════════
// Catalog Loading (.po / .mo / Directory / In-Memory)
// ════════════════════════════════════════════════════════════════

void I18n::define(const I18nConfig& config) {
    auto& s = store();
    Locale snapshot;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.initialized = true;
        s.configured_mode = LocaleMode::Manual;
        s.current_locale  = config.default_locale;
        s.current_source  = LocaleSource::Manual;
        s.fallback_locale = config.fallback_locale;
        snapshot = s.current_locale;

        for (const auto& [lang, map] : config.translations) {
            auto& target = s.translations[normalizeLangKey(lang)];
            for (const auto& [k, v] : map) {
                target[k] = v;
            }
        }

        for (const auto& [lang, map] : config.plurals) {
            auto& target = s.plurals[normalizeLangKey(lang)];
            for (const auto& [k, v] : map) {
                target[k] = v;
            }
        }
    }
    s.on_locale_changed.emit(snapshot);
}

void I18n::addTranslations(std::string_view lang,
                           const std::unordered_map<std::string, std::string>& strings) {
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto& target = s.translations[normalizeLangKey(lang)];
    for (const auto& [k, v] : strings) {
        target[k] = v;
    }
}

void I18n::addPlural(std::string_view lang,
                     std::string_view key,
                     const PluralForms& forms) {
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.plurals[normalizeLangKey(lang)][std::string(key)] = forms;
}

bool I18n::loadPoFile(std::string_view lang, const std::string& path, bool skip_fuzzy) {
    PoCatalog catalog;
    if (!PoParser::parsePoFile(path, catalog, skip_fuzzy)) return false;
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.mergeCatalogLocked(lang, catalog);
    return true;
}

bool I18n::loadPoString(std::string_view lang, std::string_view content, bool skip_fuzzy) {
    PoCatalog catalog;
    if (!PoParser::parsePoString(content, catalog, skip_fuzzy)) return false;
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.mergeCatalogLocked(lang, catalog);
    return true;
}

bool I18n::loadMoFile(std::string_view lang, const std::string& path) {
    PoCatalog catalog;
    if (!PoParser::parseMoFile(path, catalog)) return false;
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.mergeCatalogLocked(lang, catalog);
    return true;
}

bool I18n::loadMoMemory(std::string_view lang, const uint8_t* data, size_t size) {
    PoCatalog catalog;
    if (!PoParser::parseMoMemory(data, size, catalog)) return false;
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.mergeCatalogLocked(lang, catalog);
    return true;
}

size_t I18n::loadDirectory(const std::string& dir, std::string_view domain) {
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return 0;

    size_t loaded = 0;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec)) {
            const auto ext = entry.path().extension().string();
            const auto stem = entry.path().stem().string();
            if (ext == ".po") {
                if (loadPoFile(stem, entry.path().string())) ++loaded;
            } else if (ext == ".mo") {
                if (loadMoFile(stem, entry.path().string())) ++loaded;
            }
        } else if (entry.is_directory(ec)) {
            // Standard GNU Gettext layout: <dir>/<lang>/LC_MESSAGES/<domain>.{mo,po}
            const std::string lang_dir = entry.path().filename().string();
            const fs::path lc_dir = entry.path() / "LC_MESSAGES";
            if (!fs::exists(lc_dir, ec) || !fs::is_directory(lc_dir, ec)) continue;

            if (!domain.empty()) {
                const fs::path mo_path = lc_dir / (std::string(domain) + ".mo");
                const fs::path po_path = lc_dir / (std::string(domain) + ".po");
                if (fs::exists(mo_path, ec) && loadMoFile(lang_dir, mo_path.string())) {
                    ++loaded;
                } else if (fs::exists(po_path, ec) && loadPoFile(lang_dir, po_path.string())) {
                    ++loaded;
                }
            } else {
                for (const auto& sub : fs::directory_iterator(lc_dir, ec)) {
                    if (!sub.is_regular_file(ec)) continue;
                    const auto ext = sub.path().extension().string();
                    if (ext == ".mo" && loadMoFile(lang_dir, sub.path().string())) ++loaded;
                    else if (ext == ".po" && loadPoFile(lang_dir, sub.path().string())) ++loaded;
                }
            }
        }
    }
    return loaded;
}

size_t I18n::bindTextDomain(std::string_view domain, const std::string& local_dir) {
    size_t loaded = 0;
    if (!local_dir.empty()) {
        loaded += loadDirectory(local_dir, domain);
    }
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    loaded += loadDirectory("/usr/share/locale", domain);
#endif
    return loaded;
}

// ════════════════════════════════════════════════════════════════
// Active Locale & Queries
// ════════════════════════════════════════════════════════════════

void I18n::setLocale(const Locale& locale) {
    auto& s = store();
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.ensureInitializedLocked();
        s.configured_mode = LocaleMode::Manual;
        s.current_source = LocaleSource::Manual;
        if (s.current_locale != locale) {
            s.current_locale = locale;
            changed = true;
        }
    }
    if (changed) {
        s.on_locale_changed.emit(locale);
    }
}

void I18n::setLocale(std::string_view lang) {
    setLocale(Locale::fromTag(lang));
}

const Locale& I18n::currentLocale() {
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.ensureInitializedLocked();
    return s.current_locale;
}

const Locale& I18n::fallbackLocale() {
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    return s.fallback_locale;
}

void I18n::setFallbackLocale(const Locale& locale) {
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.fallback_locale = locale;
}

bool I18n::isRTL() {
    return currentLocale().isRTL();
}

TextDirection I18n::textDirection() {
    return isRTL() ? TextDirection::RTL : TextDirection::LTR;
}

Signal<const Locale&>& I18n::onLocaleChanged() {
    return store().on_locale_changed;
}

// ════════════════════════════════════════════════════════════════
// Translation Lookup
// ════════════════════════════════════════════════════════════════

std::string I18n::translate(std::string_view key, const TranslationArgs& args) {
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.ensureInitializedLocked();
    return s.lookupStringLocked(std::string(key), args, key);
}

std::string I18n::translateContext(std::string_view context,
                                   std::string_view key,
                                   const TranslationArgs& args) {
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.ensureInitializedLocked();
    return s.lookupStringLocked(PoParser::makeContextKey(context, key), args, key);
}

std::string I18n::translatePlural(std::string_view key, int64_t count, const TranslationArgs& args) {
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.ensureInitializedLocked();

    TranslationArgs merged_args = args;
    if (merged_args.find("count") == merged_args.end()) {
        merged_args["count"] = std::to_string(count);
    }

    const std::string k(key);
    const std::string cur_tag  = s.current_locale.tag();
    const std::string cur_lang = s.current_locale.language;
    const std::string fb_tag   = s.fallback_locale.tag();
    const std::string fb_lang  = s.fallback_locale.language;

    auto resolveIn = [&](const std::string& loc_key, const std::string& rule_lang) -> std::string {
        if (loc_key.empty()) return {};
        auto it_lang = s.plurals.find(loc_key);
        if (it_lang != s.plurals.end()) {
            auto it_p = it_lang->second.find(k);
            if (it_p != it_lang->second.end()) {
                PluralCategory cat = resolvePluralCategory(rule_lang, count);
                std::string_view tmpl = it_p->second.get(cat);
                if (!tmpl.empty()) {
                    return interpolate(tmpl, merged_args);
                }
            }
        }
        return {};
    };

    if (auto r = resolveIn(cur_tag, cur_lang); !r.empty()) return r;
    if (cur_lang != cur_tag) {
        if (auto r = resolveIn(cur_lang, cur_lang); !r.empty()) return r;
    }
    if (auto r = resolveIn(fb_tag, fb_lang); !r.empty()) return r;
    if (fb_lang != fb_tag) {
        if (auto r = resolveIn(fb_lang, fb_lang); !r.empty()) return r;
    }

    return interpolate(key, merged_args);
}

void I18n::reset() {
    stopWatching();
    auto& s = store();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.initialized = false;
    s.configured_mode = LocaleMode::System;
    s.current_locale = Locale("en", "US");
    s.current_source = LocaleSource::Default;
    s.fallback_locale = Locale("en", "US");
    s.pending_emit = false;
    s.translations.clear();
    s.plurals.clear();
}

// ════════════════════════════════════════════════════════════════
// LocalizedTextWidget State Implementation
// ════════════════════════════════════════════════════════════════

class LocalizedTextState : public State {
public:
    SlotId slot_id_ = 0;

    void initState() override {
        State::initState();
        slot_id_ = I18n::onLocaleChanged().connect([this](const Locale&) {
            if (mounted()) {
                setState([]() {});
            }
        });
    }

    void dispose() override {
        if (slot_id_ != 0) {
            I18n::onLocaleChanged().disconnect(slot_id_);
            slot_id_ = 0;
        }
        State::dispose();
    }

    WidgetPtr build(BuildContext&) override {
        const auto* w = static_cast<const LocalizedTextWidget*>(widget());
        std::string translated = I18n::translate(w->key, w->args);
        return text(translated, w->style);
    }
};

std::unique_ptr<State> LocalizedTextWidget::createState() {
    return std::make_unique<LocalizedTextState>();
}

// ════════════════════════════════════════════════════════════════
// I18nBuilder State Implementation
// ════════════════════════════════════════════════════════════════

class I18nBuilderState : public State {
public:
    SlotId slot_id_ = 0;

    void initState() override {
        State::initState();
        slot_id_ = I18n::onLocaleChanged().connect([this](const Locale&) {
            if (mounted()) {
                setState([]() {});
            }
        });
    }

    void dispose() override {
        if (slot_id_ != 0) {
            I18n::onLocaleChanged().disconnect(slot_id_);
            slot_id_ = 0;
        }
        State::dispose();
    }

    WidgetPtr build(BuildContext& ctx) override {
        const auto* w = static_cast<const I18nBuilder*>(widget());
        if (!w || !w->builder) return nullptr;
        return w->builder(ctx, I18n::currentLocale());
    }
};

std::unique_ptr<State> I18nBuilder::createState() {
    return std::make_unique<I18nBuilderState>();
}

} // namespace enki
