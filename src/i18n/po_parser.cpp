/// @file po_parser.cpp
/// @brief Zero-dependency native GNU Gettext (.po & .mo) catalog parser implementation.

#include "enki/i18n/po_parser.hpp"

#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>

namespace enki {

namespace {

std::string trimLine(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return std::string(sv);
}

bool extractQuoted(std::string_view line, std::string& out) {
    auto first = line.find('"');
    if (first == std::string_view::npos) return false;
    auto last = line.rfind('"');
    if (last == std::string_view::npos || last <= first) return false;

    std::string_view inner = line.substr(first + 1, last - first - 1);
    out.reserve(out.size() + inner.size());
    for (size_t i = 0; i < inner.size(); ++i) {
        if (inner[i] == '\\' && i + 1 < inner.size()) {
            char next = inner[++i];
            switch (next) {
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case '"':  out.push_back('"');  break;
                case '\\': out.push_back('\\'); break;
                default:
                    out.push_back('\\');
                    out.push_back(next);
                    break;
            }
        } else {
            out.push_back(inner[i]);
        }
    }
    return true;
}

void parseHeaderMetadata(std::string_view header, PoCatalog& out) {
    size_t pos = 0;
    while (pos < header.size()) {
        auto nl = header.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos)
            ? header.substr(pos)
            : header.substr(pos, nl - pos);
        if (line.rfind("Language:", 0) == 0) {
            out.language = trimLine(line.substr(9));
        } else if (line.rfind("Plural-Forms:", 0) == 0) {
            out.plural_forms_header = trimLine(line.substr(13));
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
}

uint32_t readU32(const uint8_t* p, bool swap) noexcept {
    uint32_t v = static_cast<uint32_t>(p[0]) |
                 (static_cast<uint32_t>(p[1]) << 8) |
                 (static_cast<uint32_t>(p[2]) << 16) |
                 (static_cast<uint32_t>(p[3]) << 24);
    if (!swap) return v;
    return ((v & 0x000000FFu) << 24) |
           ((v & 0x0000FF00u) << 8)  |
           ((v & 0x00FF0000u) >> 8)  |
           ((v & 0xFF000000u) >> 24);
}

} // namespace

std::string PoParser::makeContextKey(std::string_view context, std::string_view msgid) {
    if (context.empty()) return std::string(msgid);
    std::string key;
    key.reserve(context.size() + 1 + msgid.size());
    key.append(context);
    key.push_back('\x04');
    key.append(msgid);
    return key;
}

bool PoParser::parsePoString(std::string_view content, PoCatalog& out, bool skip_fuzzy) {
    // Strip UTF-8 BOM if present
    if (content.size() >= 3 &&
        static_cast<uint8_t>(content[0]) == 0xEF &&
        static_cast<uint8_t>(content[1]) == 0xBB &&
        static_cast<uint8_t>(content[2]) == 0xBF) {
        content.remove_prefix(3);
    }

    enum class Field { None, MsgCtxt, MsgId, MsgIdPlural, MsgStr, MsgStrPlural };

    bool fuzzy = false;
    bool has_msgid = false;
    bool has_plural = false;
    std::string msgctxt;
    std::string msgid;
    std::string msgid_plural;
    std::string msgstr;
    std::vector<std::string> msgstr_plurals;

    Field cur_field = Field::None;
    size_t cur_plural_idx = 0;

    auto commitEntry = [&]() {
        if (!has_msgid) return;

        if (msgid.empty() && msgctxt.empty()) {
            // PO header entry
            if (!msgstr.empty()) {
                parseHeaderMetadata(msgstr, out);
            }
        } else if (!(skip_fuzzy && fuzzy)) {
            const std::string key = makeContextKey(msgctxt, msgid);
            if (has_plural) {
                bool any_non_empty = false;
                for (const auto& s : msgstr_plurals) {
                    if (!s.empty()) { any_non_empty = true; break; }
                }
                if (any_non_empty) {
                    out.plurals[key] = msgstr_plurals;
                    // Also populate singular fallback from msgstr[0] if non-empty
                    if (!msgstr_plurals[0].empty()) {
                        out.strings[key] = msgstr_plurals[0];
                    }
                }
            } else if (!msgstr.empty()) {
                out.strings[key] = msgstr;
            }
        }

        fuzzy = false;
        has_msgid = false;
        has_plural = false;
        msgctxt.clear();
        msgid.clear();
        msgid_plural.clear();
        msgstr.clear();
        msgstr_plurals.clear();
        cur_field = Field::None;
        cur_plural_idx = 0;
    };

    size_t pos = 0;
    while (pos <= content.size()) {
        auto nl = content.find('\n', pos);
        std::string_view raw_line = (nl == std::string_view::npos)
            ? content.substr(pos)
            : content.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? (content.size() + 1) : (nl + 1);

        std::string line = trimLine(raw_line);
        if (line.empty()) {
            commitEntry();
            continue;
        }

        // Comments
        if (line[0] == '#') {
            if (line.size() >= 2 && line[1] == ',') {
                if (line.find("fuzzy") != std::string::npos) {
                    fuzzy = true;
                }
            }
            continue;
        }

        // Continuation quoted line
        if (line[0] == '"') {
            std::string chunk;
            if (!extractQuoted(line, chunk)) continue;
            switch (cur_field) {
                case Field::MsgCtxt:      msgctxt += chunk; break;
                case Field::MsgId:        msgid += chunk; break;
                case Field::MsgIdPlural:  msgid_plural += chunk; break;
                case Field::MsgStr:       msgstr += chunk; break;
                case Field::MsgStrPlural:
                    if (cur_plural_idx < msgstr_plurals.size()) {
                        msgstr_plurals[cur_plural_idx] += chunk;
                    }
                    break;
                case Field::None: break;
            }
            continue;
        }

        if (line.rfind("msgctxt", 0) == 0 && line.size() > 7 && std::isspace(static_cast<unsigned char>(line[7]))) {
            if (has_msgid) commitEntry();
            cur_field = Field::MsgCtxt;
            msgctxt.clear();
            extractQuoted(line, msgctxt);
        } else if (line.rfind("msgid_plural", 0) == 0 && line.size() > 12 && std::isspace(static_cast<unsigned char>(line[12]))) {
            has_plural = true;
            cur_field = Field::MsgIdPlural;
            msgid_plural.clear();
            extractQuoted(line, msgid_plural);
        } else if (line.rfind("msgid", 0) == 0 && line.size() > 5 && std::isspace(static_cast<unsigned char>(line[5]))) {
            if (has_msgid) commitEntry();
            has_msgid = true;
            cur_field = Field::MsgId;
            msgid.clear();
            extractQuoted(line, msgid);
        } else if (line.rfind("msgstr[", 0) == 0) {
            auto rb = line.find(']', 7);
            if (rb != std::string::npos) {
                try {
                    size_t idx = static_cast<size_t>(std::stoul(line.substr(7, rb - 7)));
                    if (idx < 16) {
                        if (msgstr_plurals.size() <= idx) msgstr_plurals.resize(idx + 1);
                        has_plural = true;
                        cur_field = Field::MsgStrPlural;
                        cur_plural_idx = idx;
                        msgstr_plurals[idx].clear();
                        extractQuoted(std::string_view(line).substr(rb + 1), msgstr_plurals[idx]);
                    }
                } catch (...) {}
            }
        } else if (line.rfind("msgstr", 0) == 0 && line.size() > 6 && std::isspace(static_cast<unsigned char>(line[6]))) {
            cur_field = Field::MsgStr;
            msgstr.clear();
            extractQuoted(line, msgstr);
        }
    }

    commitEntry();
    return true;
}

bool PoParser::parsePoFile(const std::string& path, PoCatalog& out, bool skip_fuzzy) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return parsePoString(oss.str(), out, skip_fuzzy);
}

bool PoParser::parseMoMemory(const uint8_t* data, size_t size, PoCatalog& out) {
    if (!data || size < 28) return false;

    const uint32_t magic_le = readU32(data, false);
    bool swap = false;
    if (magic_le == 0x950412deu) {
        swap = false;
    } else if (magic_le == 0xde120495u) {
        swap = true;
    } else {
        return false;
    }

    const uint32_t count    = readU32(data + 8,  swap);
    const uint32_t orig_off = readU32(data + 12, swap);
    const uint32_t tran_off = readU32(data + 16, swap);

    if (static_cast<uint64_t>(orig_off) + static_cast<uint64_t>(count) * 8ULL > size ||
        static_cast<uint64_t>(tran_off) + static_cast<uint64_t>(count) * 8ULL > size) {
        return false;
    }

    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t o_len = readU32(data + orig_off + i * 8,     swap);
        const uint32_t o_pos = readU32(data + orig_off + i * 8 + 4, swap);
        const uint32_t t_len = readU32(data + tran_off + i * 8,     swap);
        const uint32_t t_pos = readU32(data + tran_off + i * 8 + 4, swap);

        if (static_cast<uint64_t>(o_pos) + o_len > size ||
            static_cast<uint64_t>(t_pos) + t_len > size) {
            continue;
        }

        std::string_view orig(reinterpret_cast<const char*>(data + o_pos), o_len);
        std::string_view tran(reinterpret_cast<const char*>(data + t_pos), t_len);

        if (orig.empty()) {
            parseHeaderMetadata(tran, out);
            continue;
        }

        // Check for NUL-separated plural pair in orig (msgid\0msgid_plural)
        auto orig_nul = orig.find('\0');
        if (orig_nul != std::string_view::npos) {
            std::string key(orig.substr(0, orig_nul));
            std::vector<std::string> forms;
            size_t start = 0;
            while (start <= tran.size()) {
                auto nul = tran.find('\0', start);
                if (nul == std::string_view::npos) {
                    forms.emplace_back(tran.substr(start));
                    break;
                }
                forms.emplace_back(tran.substr(start, nul - start));
                start = nul + 1;
            }
            if (!forms.empty()) {
                out.plurals[key] = forms;
                if (!forms[0].empty()) out.strings[key] = forms[0];
            }
        } else if (!tran.empty()) {
            // Note: MO format already encodes msgctxt as "msgctxt\x04msgid", matching our canonical key!
            out.strings[std::string(orig)] = std::string(tran);
        }
    }

    return true;
}

bool PoParser::parseMoFile(const std::string& path, PoCatalog& out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    const std::streamsize sz = ifs.tellg();
    if (sz < 28) return false;
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) return false;
    return parseMoMemory(buf.data(), buf.size(), out);
}

} // namespace enki

