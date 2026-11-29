#pragma once
/// @file po_parser.hpp
/// @brief Zero-dependency native GNU Gettext (.po & .mo) catalog parser for ENKI Framework.
///
/// Supports:
///   - Standard .po text files (comments, fuzzy flag filtering, multiline strings,
///     escape sequences, msgctxt contexts, msgid_plural + msgstr[0..N], header metadata)
///   - Standard .mo binary files (Little-Endian & Big-Endian magic 0x950412de,
///     msgctxt\x04msgid contexts, NUL-separated plural arrays)
///
/// @copyright ENKI Framework — Apache 2.0 License

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace enki {

/// @brief Parsed GNU Gettext catalog (.po or .mo).
struct PoCatalog {
    std::string language;             ///< Language header if present (e.g. "ar", "en_US")
    std::string plural_forms_header;  ///< Plural-Forms header if present

    /// Singular translations: key = msgid (or msgctxt + '\x04' + msgid)
    std::unordered_map<std::string, std::string> strings;

    /// Plural translations: key = msgid (or msgctxt + '\x04' + msgid), value = msgstr[0..N]
    std::unordered_map<std::string, std::vector<std::string>> plurals;
};

/// @brief Native GNU Gettext (.po / .mo) parser.
class PoParser {
public:
    /// Build canonical lookup key for a message with optional msgctxt (GNU '\x04' separator).
    [[nodiscard]] static std::string makeContextKey(std::string_view context, std::string_view msgid);

    /// Parse a .po catalog from an in-memory UTF-8 string.
    /// @param content    Raw .po text contents.
    /// @param out        Catalog to merge parsed entries into.
    /// @param skip_fuzzy If true, entries tagged with `#, fuzzy` are skipped.
    /// @return true on success.
    static bool parsePoString(std::string_view content, PoCatalog& out, bool skip_fuzzy = true);

    /// Parse a .po catalog from a file on disk.
    static bool parsePoFile(const std::string& path, PoCatalog& out, bool skip_fuzzy = true);

    /// Parse a binary GNU .mo catalog from memory.
    static bool parseMoMemory(const uint8_t* data, size_t size, PoCatalog& out);

    /// Parse a binary GNU .mo catalog from a file on disk.
    static bool parseMoFile(const std::string& path, PoCatalog& out);
};

} // namespace enki

