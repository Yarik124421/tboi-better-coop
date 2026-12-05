#include "eid_descriptions.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <optional>

namespace BetterCoop {
namespace {

namespace fs = std::filesystem;
constexpr uintmax_t MaxFileSize = 2 * 1024 * 1024;
constexpr size_t MaxLineLength = 8192;

std::string_view Trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

bool Consume(std::string_view& text, char expected) {
    text = Trim(text);
    if (text.empty() || text.front() != expected) return false;
    text.remove_prefix(1);
    return true;
}

bool Literal(std::string_view& text, std::string& value) {
    text = Trim(text);
    if (text.empty() || (text.front() != '"' && text.front() != '\'')) return false;
    const char delimiter = text.front();
    for (size_t cursor = 1; cursor < text.size(); ++cursor) {
        char ch = text[cursor];
        if (ch == delimiter) {
            text.remove_prefix(cursor + 1);
            return true;
        }
        if (ch == '\\') {
            if (++cursor == text.size()) return false;
            switch (text[cursor]) {
            case 'n': ch = '\n'; break;
            case 'r': ch = '\r'; break;
            case 't': ch = '\t'; break;
            case '\\':
            case '"':
            case '\'': ch = text[cursor]; break;
            default: return false;
            }
        }
        value += ch;
    }
    return false;
}

bool ParseId(std::string_view text, int& id) {
    text = Trim(text);
    if (text.empty()) return false;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), id);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && id >= 0 && id < 10000;
}

std::optional<EidKind> TableKind(std::string_view line) {
    constexpr std::string_view global = "EID.descriptions[languageCode].";
    if (line.substr(0, global.size()) == global) line.remove_prefix(global.size());
    else if (line.substr(0, 6) == "local ") line.remove_prefix(6);
    else return {};
    const auto equals = line.find('=');
    if (equals == std::string_view::npos || Trim(line.substr(equals + 1)).substr(0, 1) != "{") return {};
    const auto name = Trim(line.substr(0, equals));
    if (name == "collectibles" || name == "repCollectibles") return EidKind::Collectible;
    if (name == "trinkets" || name == "repTrinkets") return EidKind::Trinket;
    if (name == "pills" || name == "repPills") return EidKind::Pill;
    if (name == "cards" || name == "repCards") return EidKind::Card;
    if (name == "horsepills") return EidKind::HorsePill;
    return {};
}

struct Row {
    int id;
    std::string description;
};

std::optional<Row> ParseRow(std::string_view row) {
    int indexedId = -1;
    if (Consume(row, '[')) {
        const auto close = row.find(']');
        if (close == std::string_view::npos || !ParseId(row.substr(0, close), indexedId)) return {};
        row.remove_prefix(close + 1);
        if (!Consume(row, '=')) return {};
    }
    if (row.substr(0, 2) == "\"\"" && indexedId >= 0) {
        row.remove_prefix(2);
        row = Trim(row);
        if (row.empty() || row.front() == ',' || row.substr(0, 2) == "--") return Row{indexedId, {}};
    }
    std::string id, unusedName, description;
    if (!Consume(row, '{') || !Literal(row, id) || !Consume(row, ',') ||
        !Literal(row, unusedName) || !Consume(row, ',') || !Literal(row, description)) return {};
    row = Trim(row);
    // EID data can contain Lua expressions. Only accept a literal third field.
    if (row.empty() || (row.front() != '}' && row.front() != ',')) return {};
    int number = -1;
    if (!ParseId(id, number)) {
        if (!id.empty() || indexedId < 0) return {};
        number = indexedId;
    }
    return Row{number, std::move(description)};
}

struct StatLabel {
    std::string_view icon;
    std::string_view word;
    std::string_view stem;
    EidStat flag;
};

constexpr StatLabel Stats[]{
    {"Damage", u8"урон", u8"урон", EidDamage}, {"Tears", u8"скорострельность", u8"скорострел", EidTears},
    {"Range", u8"дальность", u8"дальност", EidRange}, {"Speed", u8"скорость", u8"скорост", EidSpeed},
    {"Luck", u8"удача", u8"удач", EidLuck}, {"Shotspeed", u8"скорость слёз", u8"скорост", EidShotSpeed},
};

EidBullet AdaptBullet(std::string_view source, bool russian) {
    std::string output;
    const StatLabel* stat = nullptr;
    uint8_t referencedStats = 0;
    for (size_t offset = 0; offset < source.size();) {
        const auto tag = source.find("{{", offset);
        output.append(source.substr(offset, tag == std::string_view::npos ? tag : tag - offset));
        if (tag == std::string_view::npos) break;
        const auto closing = source.find("}}", tag + 2);
        if (closing == std::string_view::npos) return {};
        const auto icon = source.substr(tag + 2, closing - tag - 2);
        int item = 0;
        if (icon == "Warning") {
            output += "! ";
        } else if (icon.substr(0, 11) == "Collectible" && ParseId(icon.substr(11), item) && item > 0) {
            output += "<collectible = " + std::to_string(item) + ">";
        } else if (icon.substr(0, 7) == "Quality" && ParseId(icon.substr(7), item) && item <= 4) {
            // The game's rich text has no quality icon, and bullets such as
            // "{{Quality0}} - ×0.5" mean nothing without it.
            output += russian ? u8"Качество " : "Quality ";
            output += std::to_string(item);
        } else {
            const auto found = std::find_if(std::begin(Stats), std::end(Stats),
                                           [icon](const StatLabel& candidate) { return candidate.icon == icon; });
            if (found != std::end(Stats)) {
                referencedStats |= found->flag;
                if (russian) stat = found;
            }
        }
        offset = closing + 2;
    }
    EidBullet bullet;
    std::string& result = bullet.text;
    const auto text = Trim(output);
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        // The game font's U+00D7 glyph is wider than its advance and overlaps
        // the next digit, so multipliers use a Latin x.
        if (text.compare(i, 2, "\xC3\x97") == 0) {
            c = 'x';
            ++i;
        }
        if (c == '\t') c = ' ';
        if (c != ' ' || result.empty() || result.back() != ' ') result += c;
    }
    const bool hasNumber = result.find_first_of("0123456789") != std::string::npos;
    if (stat && !result.empty() && result.find(stat->stem) == std::string::npos && hasNumber) {
        result += " ";
        result += stat->word;
    }
    // EID marks stat changes with an arrow. Other bullets that mention a stat
    // describe mechanics, such as tear damage or luck-based chances.
    const auto trimmed = Trim(source);
    const bool arrow = trimmed.substr(0, 3) == u8"↑" || trimmed.substr(0, 3) == u8"↓";
    if (arrow && hasNumber) bullet.changedStats = referencedStats;
    return bullet;
}

EidDescriptions::Lines AdaptDescription(std::string_view text, bool russian) {
    EidDescriptions::Lines lines;
    while (!text.empty()) {
        const auto separator = text.find_first_of("#\n");
        const auto source = Trim(text.substr(0, separator));
        if (!source.empty()) {
            auto bullet = AdaptBullet(source, russian);
            if (!bullet.text.empty()) lines.push_back(std::move(bullet));
        }
        if (separator == std::string_view::npos) break;
        text.remove_prefix(separator + 1);
    }
    return lines;
}

std::string EidLocale(std::string_view locale) {
    if (locale == "es") return "spa";
    if (locale == "ja") return "ja_jp";
    if (locale == "ko") return "ko_kr";
    if (locale == "uk") return "uk_ua";
    if (locale == "bg") return "bul";
    if (locale == "cs") return "cs_cz";
    if (locale == "nl") return "nl_nl";
    if (locale == "tr") return "tr_tr";
    if (locale == "el") return "el_gr";
    if (locale == "ro") return "ro_ro";
    std::string result(locale);
    std::replace(result.begin(), result.end(), '-', '_');
    return result;
}

}

void EidDescriptions::ReadFile(const fs::path& path, bool russian) {
    std::error_code error;
    if (fs::file_size(path, error) > MaxFileSize || error) return;
    std::ifstream input(path, std::ios::binary);
    std::optional<EidKind> table;
    bool blockComment = false;
    for (std::string line; std::getline(input, line);) {
        if (line.size() > MaxLineLength) continue;
        std::string_view value = Trim(line);
        if (value.substr(0, 3) == "\xEF\xBB\xBF") value = Trim(value.substr(3));
        if (blockComment) {
            const auto end = value.find("]]");
            if (end == std::string_view::npos) continue;
            blockComment = false;
            value = Trim(value.substr(end + 2));
        }
        if (value.substr(0, 4) == "--[[") blockComment = value.find("]]", 4) == std::string_view::npos;
        if (value.empty() || value.substr(0, 2) == "--") continue;
        if (value.front() == '}') {
            table.reset();
            continue;
        }
        if (!table) {
            table = TableKind(value);
            continue;
        }
        const auto row = ParseRow(value);
        if (!row) continue;
        auto& category = entries_[static_cast<size_t>(*table)];
        auto lines = AdaptDescription(row->description, russian);
        if (lines.empty()) category.erase(row->id);
        else category.insert_or_assign(row->id, std::move(lines));
    }
}

void EidDescriptions::Load(const fs::path& gameDirectory, std::string_view locale) {
    for (auto& category : entries_) category.clear();
    if (locale.empty() || locale == "en" ||
        locale.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != std::string_view::npos) return;
    const auto mods = gameDirectory / L"mods";
    const auto code = EidLocale(locale);
    const auto name = fs::path(code + ".lua");
    constexpr const wchar_t* folders[]{L"external item descriptions_836319872", L"external item descriptions"};
    for (const auto* folder : folders) {
        const auto root = mods / folder / L"descriptions";
        std::error_code error;
        if (!fs::is_directory(root, error)) continue;
        for (const auto* version : {L"ab+", L"rep", L"rep+"}) {
            ReadFile(root / version / name, code == "ru");
        }
        return;
    }
}

const EidDescriptions::Lines* EidDescriptions::Find(EidKind kind, int id) const {
    const auto& category = entries_[static_cast<size_t>(kind)];
    const auto entry = category.find(id);
    return entry == category.end() ? nullptr : &entry->second;
}

size_t EidDescriptions::Count(EidKind kind) const {
    return entries_[static_cast<size_t>(kind)].size();
}

}  // namespace BetterCoop
