/// @file test_i18n.cpp
/// @brief Comprehensive unit tests for ENKI i18n 2.0:
///        Locale detection, .po/.mo parser, directory loading, Arabic CLDR plurals,
///        msgctxt contexts, live watcher lifecycle, and reactive i18nBuilder widget.

#include "enki/i18n/i18n.hpp"
#include "enki/tree/element.hpp"
#include "enki/widgets/container.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace enki;
namespace fs = std::filesystem;

namespace {

// Helper to build a valid Little-Endian GNU Gettext .mo binary in memory
std::vector<uint8_t> buildTestMo(const std::vector<std::pair<std::string, std::string>>& entries) {
    const uint32_t n = static_cast<uint32_t>(entries.size());
    const uint32_t orig_table_off = 28;
    const uint32_t tran_table_off = orig_table_off + n * 8;
    uint32_t data_off = tran_table_off + n * 8;

    std::vector<uint8_t> buf;
    auto pushU32 = [&](uint32_t v) {
        buf.push_back(static_cast<uint8_t>(v & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    };

    pushU32(0x950412deu); // magic LE
    pushU32(0);           // revision
    pushU32(n);           // string count
    pushU32(orig_table_off);
    pushU32(tran_table_off);
    pushU32(0);           // hash size
    pushU32(0);           // hash offset

    std::vector<std::pair<uint32_t, uint32_t>> o_meta, t_meta;
    for (const auto& [k, v] : entries) {
        o_meta.push_back({static_cast<uint32_t>(k.size()), data_off});
        data_off += static_cast<uint32_t>(k.size()) + 1;
    }
    for (const auto& [k, v] : entries) {
        t_meta.push_back({static_cast<uint32_t>(v.size()), data_off});
        data_off += static_cast<uint32_t>(v.size()) + 1;
    }

    for (auto [len, off] : o_meta) { pushU32(len); pushU32(off); }
    for (auto [len, off] : t_meta) { pushU32(len); pushU32(off); }

    for (const auto& [k, v] : entries) {
        buf.insert(buf.end(), k.begin(), k.end());
        buf.push_back(0);
    }
    for (const auto& [k, v] : entries) {
        buf.insert(buf.end(), v.begin(), v.end());
        buf.push_back(0);
    }
    return buf;
}

} // namespace

void test_locale_parsing_and_os_detection() {
    auto a = Locale::fromTag("ar_IQ.UTF-8");
    assert(a.language == "ar" && a.country == "IQ");
    assert(a.tag() == "ar-IQ");
    assert(a.isRTL());

    auto b = Locale::fromTag("zh-Hans-CN");
    assert(b.language == "zh" && b.script == "Hans" && b.country == "CN");
    assert(!b.isRTL());

    auto c = Locale::fromTag("C.UTF-8");
    assert(c.language == "en" && c.country == "US");

    SystemLocaleInfo sys = detectSystemLocale();
    assert(!sys.locale.language.empty());
    assert(!Locale::sourceName(sys.source).empty());
    printf("  [INFO] Detected OS locale: tag=%s, rtl=%d, source=%.*s\n",
           sys.locale.tag().c_str(),
           sys.locale.isRTL() ? 1 : 0,
           static_cast<int>(Locale::sourceName(sys.source).size()),
           Locale::sourceName(sys.source).data());

    printf("  [PASS] locale parsing & OS detection\n");
}

void test_po_parser_and_arabic_plurals() {
    I18n::reset();

    const char* ar_po = R"(
msgid ""
msgstr ""
"Language: ar\n"
"Plural-Forms: nplurals=6; plural=(n==0 ? 0 : n==1 ? 1 : n==2 ? 2 : n%100>=3 && n%100<=10 ? 3 : n%100>=11 ? 4 : 5);\n"

# Simple entry with escape and multiline
msgid "welcome_msg"
msgstr ""
"مرحباً بك يا {name}\n"
"في نظام \"إنكي\""

# Context disambiguation
msgctxt "menu"
msgid "File"
msgstr "ملف"

msgctxt "verb"
msgid "File"
msgstr "أرشفة"

# Fuzzy entry should be skipped
#, fuzzy
msgid "draft_key"
msgstr "مسودة خاطئة"

# Arabic 6-form plural
msgid "items_count"
msgid_plural "items_count"
msgstr[0] "لا توجد عناصر"
msgstr[1] "عنصر واحد"
msgstr[2] "عنصران"
msgstr[3] "{count} عناصر"
msgstr[4] "{count} عنصراً"
msgstr[5] "{count} عنصر"
)";

    assert(I18n::loadPoString("", ar_po)); // auto-detects "ar" from PO Language header
    I18n::setLocale("ar");
    assert(I18n::isRTL());
    assert(I18n::textDirection() == TextDirection::RTL);

    assert(tr("welcome_msg", {{"name", "علي"}}) == "مرحباً بك يا علي\nفي نظام \"إنكي\"");
    assert(trContext("menu", "File") == "ملف");
    assert(trContext("verb", "File") == "أرشفة");
    assert(tr("draft_key") == "draft_key"); // fuzzy skipped -> falls back to key

    assert(trPlural("items_count", 0) == "لا توجد عناصر");
    assert(trPlural("items_count", 1) == "عنصر واحد");
    assert(trPlural("items_count", 2) == "عنصران");
    assert(trPlural("items_count", 5) == "5 عناصر");
    assert(trPlural("items_count", 15) == "15 عنصراً");
    assert(trPlural("items_count", 100) == "100 عنصر");

    printf("  [PASS] .po parser, msgctxt, fuzzy skip & Arabic 6-form plurals\n");
}

void test_mo_binary_parser() {
    I18n::reset();

    std::string ctx_key = std::string("toolbar") + '\x04' + "Open";
    std::string pl_orig = std::string("files") + '\0' + "files_plural";
    std::string pl_tran = std::string("1 file") + '\0' + "{count} files";

    auto mo_bytes = buildTestMo({
        {"", "Language: en\n"},
        {"hello", "Hello Binary MO"},
        {ctx_key, "Open Project"},
        {pl_orig, pl_tran},
    });

    assert(I18n::loadMoMemory("en", mo_bytes.data(), mo_bytes.size()));
    I18n::setLocale("en");
    assert(!I18n::isRTL());
    assert(I18n::textDirection() == TextDirection::LTR);
    assert(tr("hello") == "Hello Binary MO");
    assert(trContext("toolbar", "Open") == "Open Project");
    assert(trPlural("files", 1) == "1 file");
    assert(trPlural("files", 7) == "7 files");

    printf("  [PASS] binary .mo parser (singular, msgctxt & plurals)\n");
}

void test_directory_loading() {
    I18n::reset();

    fs::path tmp = fs::temp_directory_path() / "enki_test_locales_dir";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp / "fr" / "LC_MESSAGES", ec);

    {
        std::ofstream f(tmp / "ar.po");
        f << "msgid \"Calculator\"\nmsgstr \"الآلة الحاسبة\"\n";
    }
    {
        std::ofstream f(tmp / "fr" / "LC_MESSAGES" / "calc.po");
        f << "msgid \"Calculator\"\nmsgstr \"Calculatrice\"\n";
    }

    size_t loaded = I18n::loadDirectory(tmp.string(), "calc");
    assert(loaded == 2);

    I18n::setLocale("ar");
    assert(tr("Calculator") == "الآلة الحاسبة");

    I18n::setLocale("fr");
    assert(tr("Calculator") == "Calculatrice");

    fs::remove_all(tmp, ec);
    printf("  [PASS] directory loader (flat .po & GNU LC_MESSAGES layout)\n");
}

void test_live_notification_and_i18n_builder() {
    I18n::reset();
    I18n::addTranslations("en", {{"title", "Calculator"}});
    I18n::addTranslations("ar", {{"title", "الحاسبة"}});

    I18n::setMode(LocaleMode::System);
    I18n::notifySystemLocaleChanged("en-US", LocaleSource::ObsidianSocket);
    assert(I18n::source() == LocaleSource::ObsidianSocket);
    assert(tr("title") == "Calculator");

    int builds = 0;
    bool built_rtl = false;
    std::string built_title;

    auto w = i18nBuilder([&](BuildContext&, const Locale& loc) -> WidgetPtr {
        ++builds;
        built_rtl = loc.isRTL();
        built_title = tr("title");
        return container(ContainerProps{});
    });

    BuildOwner owner;
    auto root = w->createElement();
    root->setOwner(&owner);
    root->mount(nullptr, 0);

    assert(builds == 1);
    assert(!built_rtl);
    assert(built_title == "Calculator");

    // Live OS switch to Arabic
    I18n::notifySystemLocaleChanged("ar-IQ", LocaleSource::ObsidianSocket);
    owner.buildScope(root.get());

    assert(builds == 2);
    assert(built_rtl);
    assert(built_title == "الحاسبة");

    root->unmount();

    // After unmount, locale changes must not rebuild or crash
    I18n::notifySystemLocaleChanged("en-US", LocaleSource::ObsidianSocket);
    owner.buildScope(root.get());
    assert(builds == 2);

    printf("  [PASS] live OS notification & i18nBuilder reactive lifecycle\n");
}

void test_watcher_start_stop() {
    I18n::startWatching();
    I18n::startWatching(); // idempotent
    I18n::pollPendingUpdates();
    I18n::stopWatching();
    I18n::stopWatching(); // idempotent
    printf("  [PASS] locale watcher thread start/stop lifecycle\n");
}

int main() {
    printf("=== ENKI i18n 2.0 Unit Tests ===\n");
    test_locale_parsing_and_os_detection();
    test_po_parser_and_arabic_plurals();
    test_mo_binary_parser();
    test_directory_loading();
    test_live_notification_and_i18n_builder();
    test_watcher_start_stop();
    printf("=== ALL I18N TESTS PASSED ===\n");
    return 0;
}

