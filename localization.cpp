#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlwapi.h>
#include <xmllite.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>
#include "game_build.h"
#include "eid_descriptions.h"

namespace {

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using GameLog = void (__cdecl *)(int, const char*, ...);
using TextMap = std::map<std::string, std::string, std::less<>>;

struct Locale {
    std::string code;
    int languageId;
    fs::path directory;
};

constexpr size_t MainTable = 0x4ABF0;
constexpr size_t PcTable = 0x4AC08;
constexpr size_t MaximumPackageFile = 4 * 1024 * 1024;

std::vector<Locale> locales;
size_t activeLocale = 0;
TextMap mainStrings;
TextMap pcStrings;
TextMap fileOverrides;
BetterCoop::EidDescriptions eidDescriptions;

uintptr_t gameImage;
uintptr_t nativeLookup;
uintptr_t nativeOpen;
uintptr_t richTextResume;

// F8 switches item descriptions between the translation and the native text.
// The switch only changes local rendering, never game or network state.
bool translationEnabled = true;
bool toggleKeyDown = false;
uint32_t translationGeneration = 0;
uint32_t tooltipGeneration = 0;
uint32_t myStuffGeneration = 0;

template <typename T>
T GameAt(uintptr_t va) {
    return reinterpret_cast<T>(gameImage + va - 0x400000);
}

void Log(const char* message, const char* value) {
    GameAt<GameLog>(0xA2AC20)(1, "[BetterCoop] [Localization] %s: %s\n", message, value);
}

std::string Encode(std::wstring_view value, UINT codePage = CP_UTF8) {
    if (value.empty()) return {};
    BOOL replaced = FALSE;
    const DWORD flags = codePage == CP_UTF8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
    BOOL* usedDefault = codePage == CP_UTF8 ? nullptr : &replaced;
    const int size = WideCharToMultiByte(codePage, flags, value.data(), static_cast<int>(value.size()),
                                        nullptr, 0, nullptr, usedDefault);
    if (size <= 0 || replaced) return {};
    std::string output(size, '\0');
    if (WideCharToMultiByte(codePage, flags, value.data(), static_cast<int>(value.size()),
                            output.data(), size, nullptr, usedDefault) != size || replaced) return {};
    return output;
}

std::string LowerAscii(std::string_view value) {
    std::string result(value);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c == '\\') c = '/';
    }
    return result;
}

bool IsLocaleCode(std::string_view code) {
    return code.size() >= 2 && code.size() <= 24 && code.front() >= 'a' && code.front() <= 'z' &&
           code.back() != '-' && code.find("--") == std::string_view::npos &&
           code.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string_view::npos;
}

size_t FindLocale(std::string_view code) {
    const auto match = std::find_if(locales.begin(), locales.end(),
                                    [code](const Locale& locale) { return locale.code == code; });
    return static_cast<size_t>(match - locales.begin());
}

std::string Attribute(IXmlReader* reader, const wchar_t* name) {
    if (reader->MoveToAttributeByName(name, nullptr) != S_OK) return {};
    const wchar_t* value = nullptr;
    UINT length = 0;
    const auto result = SUCCEEDED(reader->GetValue(&value, &length)) ? Encode({value, length}) : "";
    reader->MoveToElement();
    return result;
}

template <typename Visitor>
bool ReadXml(const fs::path& path, const wchar_t* root, Visitor visit) {
    std::error_code error;
    if (fs::file_size(path, error) > MaximumPackageFile || error) return false;
    ComPtr<IStream> stream;
    ComPtr<IXmlReader> reader;
    if (FAILED(SHCreateStreamOnFileEx(path.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE, 0, FALSE,
                                     nullptr, stream.GetAddressOf())) ||
        FAILED(CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(reader.GetAddressOf()), nullptr)) ||
        FAILED(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit)) ||
        FAILED(reader->SetInput(stream.Get()))) return false;
    bool foundRoot = false;
    XmlNodeType type;
    HRESULT status;
    while ((status = reader->Read(&type)) == S_OK) {
        if (type != XmlNodeType_Element) continue;
        UINT depth = 0;
        const wchar_t* name = nullptr;
        if (FAILED(reader->GetDepth(&depth)) || FAILED(reader->GetLocalName(&name, nullptr))) return false;
        if (depth == 0) {
            if (foundRoot || std::wcscmp(name, root) != 0 ||
                !visit(reader.Get(), name, depth)) return false;
            foundRoot = true;
        } else if (depth != 1 || !reader->IsEmptyElement() || !visit(reader.Get(), name, depth)) {
            return false;
        }
    }
    return status == S_FALSE && foundRoot;
}

void LoadLocales(const fs::path& root) {
    // Game languages with their string table column.
    locales = {
        {"en", 0, {}}, {"de", 5, {}}, {"es", 4, {}}, {"fr", 3, {}},
        {"ja", 2, {}}, {"ko", 11, {}}, {"ru", 10, {}}, {"zh-cn", 13, {}},
    };
    const size_t nativeLocales = locales.size();
    // Languages that EID translates but the game does not. Menus use the
    // closest game language; item text comes from EID. The item tooltip font
    // (TeamMeatEx) has the glyphs for all of them.
    locales.insert(locales.end(), {
        {"uk", 10, {}}, {"bg", 10, {}}, {"cs", 0, {}}, {"el", 0, {}}, {"it", 0, {}}, {"nl", 0, {}},
        {"pl", 0, {}}, {"pt", 0, {}}, {"pt-br", 0, {}}, {"ro", 0, {}}, {"tr", 0, {}}, {"vi", 0, {}},
    });
    std::vector<fs::path> packs;
    std::error_code error;
    for (fs::directory_iterator i(root, error), end; !error && i != end; i.increment(error)) {
        if (i->is_directory(error) && !i->is_symlink(error)) packs.push_back(i->path());
    }
    std::sort(packs.begin(), packs.end());
    for (const auto& directory : packs) {
        const auto code = Encode(directory.filename().native());
        if (!IsLocaleCode(code)) continue;
        size_t locale = FindLocale(code);
        // A folder named after a game language extends that language. Other
        // languages can name a game language for menus in pack.xml, for
        // example base="ru"; unknown codes require it.
        if (locale >= nativeLocales) {
            const auto packPath = directory / L"pack.xml";
            size_t base = locales.size();
            const bool hasPack = fs::is_regular_file(packPath, error);
            if (hasPack && !ReadXml(packPath, L"locale", [&](IXmlReader* reader, const wchar_t*, UINT depth) {
                    if (depth != 0 || Attribute(reader, L"version") != "1") return false;
                    base = FindLocale(Attribute(reader, L"base"));
                    return base < nativeLocales;
                })) {
                Log("invalid pack.xml", code.c_str());
                continue;
            }
            if (locale == locales.size()) {
                if (!hasPack) {
                    Log("unknown language without pack.xml", code.c_str());
                    continue;
                }
                locales.push_back({code, 0, {}});
            }
            if (hasPack) locales[locale].languageId = locales[base].languageId;
        }
        locales[locale].directory = directory;
    }
}

std::string StringKey(std::string_view category, std::string_view key) {
    return LowerAscii(category) + "/" + LowerAscii(key);
}

void LoadTextOverlays(const fs::path& directory) {
    if (directory.empty()) return;
    const auto stringsPath = directory / L"strings.xml";
    std::error_code error;
    if (fs::is_regular_file(stringsPath, error)) {
        TextMap main;
        TextMap pc;
        if (ReadXml(stringsPath, L"strings", [&](IXmlReader* reader, const wchar_t* tag, UINT depth) {
                if (depth == 0) return true;
                if (std::wcscmp(tag, L"string") != 0) return false;
                const auto table = Attribute(reader, L"table");
                const auto category = Attribute(reader, L"category");
                const auto key = Attribute(reader, L"key");
                auto text = Attribute(reader, L"text");
                if ((table != "main" && table != "pc") || category.empty() || key.empty() || text.empty() ||
                    category.find('/') != std::string::npos || key.find('/') != std::string::npos) return false;
                auto& output = table == "main" ? main : pc;
                return output.emplace(StringKey(category, key), std::move(text)).second;
            })) {
            mainStrings = std::move(main);
            pcStrings = std::move(pc);
        } else {
            Log("invalid strings.xml", locales[activeLocale].code.c_str());
        }
    }
}

bool IsVisualOverride(std::string_view path) {
    const auto delimiter = path.find_last_of('.');
    if (delimiter == std::string_view::npos) return false;
    const auto extension = path.substr(delimiter);
    if (path.substr(0, 5) == "font/") return extension == ".fnt" || extension == ".png";
    if (path.substr(0, 17) == "gfx/ui/main menu/") return extension == ".anm2" || extension == ".png";
    return false;
}

void LoadFileOverrides(const fs::path& directory) {
    if (directory.empty()) return;
    const auto root = directory / L"overrides";
    std::error_code error;
    for (fs::recursive_directory_iterator i(root, error), end; !error && i != end; i.increment(error)) {
        const auto attributes = GetFileAttributesW(i->path().c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            i.disable_recursion_pending();
            continue;
        }
        if (attributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const auto name = LowerAscii(Encode(i->path().lexically_relative(root).native()));
        if (!IsVisualOverride(name)) continue;
        const auto path = Encode(i->path().native(), GetACP());
        if (!path.empty()) fileOverrides.emplace(name, path);
    }
}

// Both original entries start with the same five-byte SEH prologue.
__declspec(naked) void OriginalLookupEntry() {
    __asm {
        push ebp
        mov ebp, esp
        push -1
        jmp dword ptr [nativeLookup]
    }
}

__declspec(naked) void OriginalOpenEntry() {
    __asm {
        push ebp
        mov ebp, esp
        push -1
        jmp dword ptr [nativeOpen]
    }
}

const char* __fastcall LookupText(void* table, void*, const char* category, int language,
                                 const char* key, uint8_t* failed) {
    using Lookup = const char* (__thiscall *)(void*, const char*, int, const char*, uint8_t*);
    const auto original = reinterpret_cast<Lookup>(OriginalLookupEntry);
    const auto* app = *GameAt<uint8_t**>(0xC9B194);
    const bool isMain = app && table == app + MainTable;
    const bool isPc = app && table == app + PcTable;
    if ((!isMain && !isPc) || language != locales[activeLocale].languageId) {
        return original(table, category, language, key, failed);
    }
    const auto& overlay = isMain ? mainStrings : pcStrings;
    if (!overlay.empty() && category && key) {
        try {
            const auto entry = overlay.find(StringKey(category, key));
            if (entry != overlay.end()) {
                *failed = 0;
                return entry->second.c_str();
            }
        } catch (const std::exception&) {
        }
    }
    const char* result = original(table, category, language, key, failed);
    if (!*failed && result && *result) return result;
    return language == 0 ? result : original(table, category, 0, key, failed);
}

void* __stdcall OpenLocalizedPath(const char* path) {
    using Open = void* (__stdcall *)(const char*);
    const auto original = reinterpret_cast<Open>(OriginalOpenEntry);
    if (!fileOverrides.empty() && path) {
        try {
            const auto normalized = LowerAscii(path);
            std::string_view relative = normalized;
            if (relative.substr(0, 9) == "resources") {
                const auto slash = relative.find('/');
                if (slash != std::string_view::npos) relative.remove_prefix(slash + 1);
            }
            const auto entry = fileOverrides.find(relative);
            if (entry != fileOverrides.end()) {
                if (void* replacement = original(entry->second.c_str())) return replacement;
            }
        } catch (const std::exception&) {
        }
    }
    return original(path);
}

struct GameDescriptionLine {
    const char* text;
    std::array<char, 12> inlineStorage;
    uint32_t size;
    uint32_t capacity;
    std::array<char, 80> conditions;

    const char* Text() const {
        return capacity < 16 ? reinterpret_cast<const char*>(this) : text;
    }
};

struct GameDescriptionLines {
    const GameDescriptionLine* begin;
    const GameDescriptionLine* end;
    const GameDescriptionLine* capacity;
};

struct GameDescription {
    int kind;
    int id;
    std::array<char, 24> name;
    GameDescriptionLines primary;
    GameDescriptionLines conditional;
    GameDescriptionLines preview;
    uint8_t unidentified;
};

struct GameTooltip {
    const uint8_t* pickup;
    const GameDescription* description;
};

static_assert(sizeof(GameDescriptionLine) == 104 && offsetof(GameDescriptionLine, capacity) == 20);
static_assert(offsetof(GameDescription, primary) == 32 && offsetof(GameDescription, conditional) == 44);
static_assert(offsetof(GameDescription, preview) == 56 && offsetof(GameDescription, unidentified) == 68);

const BetterCoop::EidDescriptions::Lines* FindEidDescription(const GameDescription* description, uint32_t subtype) {
    using BetterCoop::EidKind;
    if (!translationEnabled || !description || description->unidentified || description->kind < 0 ||
        description->kind > static_cast<int>(EidKind::Card)) return nullptr;
    auto kind = static_cast<EidKind>(description->kind);
    if (kind == EidKind::Trinket && (subtype & 0x8000)) return nullptr;
    if (kind == EidKind::Pill && (subtype & 0x800)) kind = EidKind::HorsePill;
    return eidDescriptions.Find(kind, description->id);
}

// Labels of the stat lines that the game computes for the current player,
// formatted as "<color=...>+1.75<color=0xffffffff> Damage".
struct StatLabel {
    std::string_view english;
    std::string_view russian;
    uint8_t flag;
};

constexpr StatLabel ComputedStats[]{
    {" Speed", u8" к скорости", BetterCoop::EidSpeed},
    {" Tears", u8" к скорострельности", BetterCoop::EidTears},
    {" Damage", u8" к урону", BetterCoop::EidDamage},
    {" Range", u8" к дальности", BetterCoop::EidRange},
    {" Shot Speed", u8" к скорости слёз", BetterCoop::EidShotSpeed},
    {" Luck", u8" к удаче", BetterCoop::EidLuck},
};

struct LocalizedDescription {
    explicit LocalizedDescription(const GameDescription& source)
        : descriptor(source) {}

    void SetLines(const BetterCoop::EidDescriptions::Lines& eid, bool world) {
        // Keep the computed values, which include character multipliers and
        // items already held, and drop the EID bullets with base values for
        // the same stats. Mechanics bullets and stats without a line stay.
        const uint8_t computed = AddComputedStats();
        for (const auto& bullet : eid) {
            if (bullet.changedStats && (bullet.changedStats & ~computed) == 0) continue;
            AddLine(bullet.text.c_str(), bullet.text.size());
        }
        if (world && descriptor.kind == 0 && (descriptor.id == 711 || descriptor.id == 723)) {
            // Flip and Spindown put the exact current result in the preview group.
            for (auto* line = descriptor.preview.begin; line != descriptor.preview.end; ++line) {
                if (std::string_view(line->Text(), line->size).find("<collectible = ") != std::string_view::npos) {
                    AddLine(line->Text(), line->size);
                }
            }
        }
        descriptor.primary = {lines.data(), lines.data() + count, lines.data() + lines.size()};
        descriptor.conditional = {};
        descriptor.preview = {};
    }

    GameDescription descriptor;

private:
    void AddLine(const char* text, size_t size) {
        if (count == lines.size()) return;
        auto& bullet = lines[count++];
        bullet.text = text;
        bullet.size = static_cast<uint32_t>(size);
        bullet.capacity = (std::max)(16u, bullet.size);
    }

    // The game rebuilds the primary group from the stat preview
    // (Isaac_ItemInfo_AddStatLine); other primary lines are native text.
    uint8_t AddComputedStats() {
        // Ukrainian and Bulgarian also use the Russian menus; only Russian
        // has stat label translations.
        const bool russian = locales[activeLocale].code == "ru";
        uint8_t found = 0;
        for (auto* line = descriptor.primary.begin;
             line != descriptor.primary.end && statCount < stats.size(); ++line) {
            const std::string_view source(line->Text(), line->size);
            if (source.substr(0, 7) != "<color=") continue;
            const auto first = source.find('>');
            if (first == std::string_view::npos) continue;
            const auto last = source.find("<color=", first + 1);
            if (last == std::string_view::npos || last == first + 1) continue;
            const auto reset = source.find('>', last);
            if (reset == std::string_view::npos) continue;
            const auto label = source.substr(reset + 1);
            const auto stat = std::find_if(std::begin(ComputedStats), std::end(ComputedStats),
                                           [label](const StatLabel& candidate) { return candidate.english == label; });
            if (stat == std::end(ComputedStats)) continue;
            found |= stat->flag;
            if (!russian) {
                AddLine(source.data(), source.size());
                continue;
            }
            auto& formatted = stats[statCount++];
            formatted.assign(source.substr(0, reset + 1));
            formatted += stat->russian;
            AddLine(formatted.c_str(), formatted.size());
        }
        return found;
    }

    std::array<GameDescriptionLine, 48> lines{};
    std::array<std::string, 6> stats;
    size_t count = 0;
    size_t statCount = 0;
};

struct TooltipDescriptionScope {
    GameTooltip& tooltip;
    const GameDescription* previous;
    ~TooltipDescriptionScope() { tooltip.description = previous; }
};

using WorldLayout = uint8_t (__thiscall *)(GameTooltip*, int, float*, void*, void*);

uint8_t __fastcall LayoutEidTooltip(GameTooltip* tooltip, void*, int mode, float* origin,
                                    void* callback, void* callbackData) {
    const auto original = GameAt<WorldLayout>(0x8478E0);
    const auto subtype = tooltip->pickup ? *reinterpret_cast<const uint32_t*>(tooltip->pickup + 48) : 0;
    const auto* eid = FindEidDescription(tooltip->description, subtype);
    if (!eid) return original(tooltip, mode, origin, callback, callbackData);

    LocalizedDescription localized(*tooltip->description);
    localized.SetLines(*eid, true);
    TooltipDescriptionScope restore{*tooltip, tooltip->description};
    tooltip->description = &localized.descriptor;
    return original(tooltip, mode, origin, callback, callbackData);
}

const BetterCoop::EidDescriptions::Lines* FindMenuEidDescription(void* menu, const GameDescription* description) {
    if (!description || description->unidentified) return nullptr;
    uint32_t subtype = 0;
    if (description->kind == 1 || description->kind == 2) {
        using GetSubtype = uint32_t (__thiscall *)(void*, const GameDescription*, uint32_t);
        subtype = GameAt<GetSubtype>(0x8E2370)(menu, description, 0);
    }
    return FindEidDescription(description, subtype);
}

// Width for primary My Stuff lines while an EID description is drawn; 0 keeps
// the native unwrapped primary lines.
int myStuffWrapWidth = 0;

struct MyStuffWrapScope {
    explicit MyStuffWrapScope(int width) { myStuffWrapWidth = width; }
    ~MyStuffWrapScope() { myStuffWrapWidth = 0; }
};

uintptr_t __fastcall DrawEidInventory(void* menu, void*, const GameDescription* description,
                                      float* position, int width, unsigned firstLine, unsigned endLine) {
    using Draw = uintptr_t (__thiscall *)(void*, const GameDescription*, float*, int, unsigned, unsigned);
    const auto original = GameAt<Draw>(0x8DFE80);
    const auto* eid = FindMenuEidDescription(menu, description);
    if (!eid) return original(menu, description, position, width, firstLine, endLine);
    LocalizedDescription localized(*description);
    localized.SetLines(*eid, false);
    MyStuffWrapScope wrap(width);
    return original(menu, &localized.descriptor, position, width, firstLine, endLine);
}

// My Stuff draws primary lines with wrap width -1, while its measurement wraps
// every line at 120. Native primary lines are short, translated lines are not.
// Wrap them at the panel width like the native conditional lines.
float* __fastcall DrawMyStuffPrimaryLine(void* font, void*, float* size, const char* text, float* position,
                                         void* color, float scale, int width) {
    if (myStuffWrapWidth > 0 && width == -1) width = myStuffWrapWidth;
    using Draw = float* (__thiscall *)(void*, float*, const char*, float*, void*, float, int);
    return GameAt<Draw>(0xA089D0)(font, size, text, position, color, scale, width);
}

int __fastcall MeasureEidInventory(void* menu, void*, const GameDescription* description,
                                  unsigned firstLine, int reserved, float height) {
    using Measure = int (__thiscall *)(void*, const GameDescription*, unsigned, int, float);
    const auto original = GameAt<Measure>(0x8E1BC0);
    const auto* eid = FindMenuEidDescription(menu, description);
    if (!eid) return original(menu, description, firstLine, reserved, height);
    LocalizedDescription localized(*description);
    localized.SetLines(*eid, false);
    return original(menu, &localized.descriptor, firstLine, reserved, height);
}

int __fastcall CountEidInventory(const GameDescription* description, void*, void* player, uint32_t subtype) {
    using Count = int (__thiscall *)(const GameDescription*, void*, uint32_t);
    const auto original = GameAt<Count>(0x857B70);
    const auto* eid = FindEidDescription(description, subtype);
    if (!eid) return original(description, player, subtype);
    LocalizedDescription localized(*description);
    localized.SetLines(*eid, false);
    return original(&localized.descriptor, player, subtype);
}

bool GameHasFocus() {
    DWORD process = 0;
    const HWND window = GetForegroundWindow();
    return window && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId();
}

void PollTranslationToggle() {
    const bool down = GameHasFocus() && (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
    if (down && !toggleKeyDown) {
        translationEnabled = !translationEnabled;
        ++translationGeneration;
        Log("item descriptions", translationEnabled ? "translated" : "native");
    }
    toggleKeyDown = down;
}

void __fastcall UpdatePickupTooltip(GameTooltip* tooltip) {
    PollTranslationToggle();
    if (tooltipGeneration != translationGeneration) {
        tooltipGeneration = translationGeneration;
        // A missing pickup makes the native update rebuild the tooltip and
        // measure its background again with the current description source.
        tooltip->pickup = nullptr;
    }
    using Update = void (__thiscall *)(GameTooltip*);
    GameAt<Update>(0x8451C0)(tooltip);
}

void __fastcall UpdateMyStuff(uint8_t* menu) {
    PollTranslationToggle();
    if (myStuffGeneration != translationGeneration) {
        myStuffGeneration = translationGeneration;
        // First visible line of the collectible, trinket and pocket item
        // descriptions. The native update recalculates each last line.
        for (const size_t offset : {0x44u, 0x5Cu, 0x184u}) {
            *reinterpret_cast<uint32_t*>(menu + offset) = 0;
        }
    }
    using Update = void (__thiscall *)(uint8_t*);
    GameAt<Update>(0x8DD1F0)(menu);
}

// Returns the length of a valid UTF-8 sequence that starts at text[index].
size_t Utf8SequenceAt(const uint8_t* text, uint32_t index, uint32_t& codePoint) {
    const uint8_t lead = text[index];
    size_t size;
    uint32_t minimum;
    if (lead >= 0xC2 && lead <= 0xDF) size = 2, codePoint = lead & 0x1F, minimum = 0x80;
    else if (lead >= 0xE0 && lead <= 0xEF) size = 3, codePoint = lead & 0x0F, minimum = 0x800;
    else if (lead >= 0xF0 && lead <= 0xF4) size = 4, codePoint = lead & 0x07, minimum = 0x10000;
    else return 0;
    for (size_t i = 1; i < size; ++i) {
        const uint8_t next = text[index + i];
        if ((next & 0xC0) != 0x80) return 0;
        codePoint = (codePoint << 6) | (next & 0x3F);
    }
    if (codePoint < minimum || codePoint > 0x10FFFF || (codePoint >= 0xD800 && codePoint <= 0xDFFF)) return 0;
    return size;
}

// Rich-text layout measures one byte at a time and looks up the signed byte
// as a glyph key, while drawing decodes UTF-8. Give the whole advance of a
// decoded character to its lead byte and none to its continuation bytes, so
// wrapping and the tooltip background use the drawn width. Other bytes keep
// the native key, which leaves ASCII and invalid UTF-8 unchanged.
int __cdecl RichTextGlyphAdvance(const uint8_t* font, const uint8_t* text, uint32_t index) {
    const uint8_t* glyphs = font + 0x18;
    if (!*glyphs) return 0;
    const uint8_t value = text[index];
    uint32_t codePoint = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(value)));
    if (value >= 0x80) {
        uint32_t decoded = 0;
        if ((value & 0xC0) == 0x80) {
            for (uint32_t back = 1; back <= 3 && back <= index; ++back) {
                if ((text[index - back] & 0xC0) == 0x80) continue;
                if (Utf8SequenceAt(text, index - back, decoded) > back) return 0;
                break;
            }
        } else if (Utf8SequenceAt(text, index, decoded)) {
            codePoint = decoded;
        }
    }
    using GlyphAdvance = int (__thiscall *)(const uint8_t*, uint32_t);
    return GameAt<GlyphAdvance>(0xA35130)(glyphs, codePoint);
}

// Replaces the inline lookup at 0xA0931A. On entry EDX is the font, ECX the
// text and EAX the byte index. The native path continues at 0xA09384 with the
// advance in EAX; ESI matches the native lookup path.
__declspec(naked) void RichTextAdvanceEntry() {
    __asm {
        cmp byte ptr [edx + 18h], 0
        je measure
        lea esi, [edx + 58h]
    measure:
        push eax
        push ecx
        push edx
        call RichTextGlyphAdvance
        add esp, 12
        jmp dword ptr [richTextResume]
    }
}

struct Patch {
    uintptr_t address;
    size_t size;
    std::array<uint8_t, 10> expected;
    std::array<uint8_t, 10> bytes;
};

Patch ReplaceDword(uintptr_t va, uint32_t before, uint32_t after) {
    Patch patch{va, 4, {}, {}};
    std::memcpy(patch.expected.data(), &before, 4);
    std::memcpy(patch.bytes.data(), &after, 4);
    return patch;
}

Patch ReplaceByte(uintptr_t va, uint8_t before, uint8_t after) {
    return {va, 1, {before}, {after}};
}

Patch Branch(uintptr_t va, uintptr_t target, uint8_t opcode, std::array<uint8_t, 10> expected, size_t size = 5) {
    Patch patch{va, size, expected, {}};
    patch.bytes.fill(0x90);
    patch.bytes[0] = opcode;
    const uint32_t displacement = target - GameAt<uintptr_t>(va + 5);
    std::memcpy(patch.bytes.data() + 1, &displacement, sizeof(displacement));
    return patch;
}

Patch RedirectCall(uintptr_t va, uintptr_t native, uintptr_t replacement) {
    std::array<uint8_t, 10> expected{0xE8};
    const uint32_t displacement = native - va - 5;
    std::memcpy(expected.data() + 1, &displacement, sizeof(displacement));
    return Branch(va, replacement, 0xE8, expected);
}

bool InstallPatches(const std::vector<Patch>& patches) {
    std::vector<DWORD> protections(patches.size());
    for (const auto& patch : patches) {
        if (std::memcmp(GameAt<const void*>(patch.address), patch.expected.data(), patch.size) != 0) return false;
    }
    size_t writable = 0;
    for (; writable < patches.size(); ++writable) {
        const auto& patch = patches[writable];
        if (!VirtualProtect(GameAt<void*>(patch.address), patch.size, PAGE_EXECUTE_READWRITE,
                            &protections[writable])) break;
    }
    const bool ready = writable == patches.size();
    if (ready) {
        for (const auto& patch : patches) {
            auto* destination = GameAt<void*>(patch.address);
            std::memcpy(destination, patch.bytes.data(), patch.size);
            FlushInstructionCache(GetCurrentProcess(), destination, patch.size);
        }
    }
    while (writable) {
        --writable;
        const auto& patch = patches[writable];
        DWORD previous;
        VirtualProtect(GameAt<void*>(patch.address), patch.size, protections[writable], &previous);
    }
    return ready;
}

}  // namespace

bool EnableLocalization(uintptr_t image, const wchar_t* gamePath, std::wstring_view forcedLocale) {
    gameImage = image;
    try {
        if (forcedLocale.empty()) return true;
        const auto gameDirectory = fs::path(gamePath).parent_path();
        LoadLocales(gameDirectory / L"BetterCoop" / L"locales");
        const std::string code = LowerAscii(Encode(forcedLocale));
        activeLocale = FindLocale(code);
        if (activeLocale == locales.size()) {
            Log("unknown launch language", code.c_str());
            return false;
        }
        const auto& selected = locales[activeLocale];
        LoadTextOverlays(selected.directory);
        LoadFileOverrides(selected.directory);
        eidDescriptions.Load(gameDirectory, selected.code);
        nativeLookup = GameAt<uintptr_t>(0xA40A25);
        nativeOpen = GameAt<uintptr_t>(0xA30D65);
        richTextResume = GameAt<uintptr_t>(0xA09384);
        const uint32_t id = selected.languageId;
        std::vector<Patch> patches{
            // Each table uses a lower-bound lookup, an equality check and a store.
            ReplaceDword(0x96A38D, 0, id),
            ReplaceByte(0x96A3B0, 0, static_cast<uint8_t>(id)),
            ReplaceDword(0x96A3C1, 0, id),
            ReplaceDword(0x96A3CB, 0, id),
            ReplaceByte(0x96A3EB, 0, static_cast<uint8_t>(id)),
            ReplaceDword(0x96A3FC, 0, id),
            Branch(0xA40A20, reinterpret_cast<uintptr_t>(LookupText), 0xE9, {0x55, 0x8B, 0xEC, 0x6A, 0xFF}),
            // cmp byte ptr [edx+18h], 0 / mov al, [ecx+eax] / jz: per-byte glyph lookup.
            Branch(0xA0931A, reinterpret_cast<uintptr_t>(RichTextAdvanceEntry), 0xE9,
                   {0x80, 0x7A, 0x18, 0x00, 0x8A, 0x04, 0x01, 0x74, 0x5F}, 9),
        };
        if (id != 0) {
            // Keep the current resources mount. The old language archives can
            // override Repentance+ menu sprites with pre-online versions.
            patches.push_back(Branch(0x9C318D, GameAt<uintptr_t>(0x9C3388), 0xE9,
                                     {0x0F, 0x84, 0xF5, 0x01, 0, 0}, 6));
        }
        if (!fileOverrides.empty()) {
            patches.push_back(Branch(0xA30D60, reinterpret_cast<uintptr_t>(OpenLocalizedPath), 0xE9,
                                     {0x55, 0x8B, 0xEC, 0x6A, 0xFF}));
        }
        using BetterCoop::EidKind;
        const size_t collectibles = eidDescriptions.Count(EidKind::Collectible);
        const size_t trinkets = eidDescriptions.Count(EidKind::Trinket);
        const size_t pills = eidDescriptions.Count(EidKind::Pill);
        const size_t cards = eidDescriptions.Count(EidKind::Card);
        const size_t horsePills = eidDescriptions.Count(EidKind::HorsePill);
        const bool hasEid = (collectibles + trinkets + pills + cards + horsePills) != 0;
        if (hasEid) {
            for (const auto va : {0x848FEE, 0x849042, 0x84920F}) {
                patches.push_back(RedirectCall(va, 0x8478E0, reinterpret_cast<uintptr_t>(LayoutEidTooltip)));
            }
            for (const auto va : {0x8DF42C, 0x8DF62F, 0x8DF7D9}) {
                patches.push_back(RedirectCall(va, 0x8DFE80, reinterpret_cast<uintptr_t>(DrawEidInventory)));
            }
            // Primary description line text in Isaac_MyStuff_DrawDescription (push -1 width).
            patches.push_back(RedirectCall(0x8E06AF, 0xA089D0, reinterpret_cast<uintptr_t>(DrawMyStuffPrimaryLine)));
            for (const auto va : {0x8DE6FA, 0x8DE7CC, 0x8DE821}) {
                patches.push_back(RedirectCall(va, 0x8E1BC0, reinterpret_cast<uintptr_t>(MeasureEidInventory)));
            }
            for (const auto va : {0x8DD42D, 0x8DE0DF, 0x8DE669, 0x8DE714}) {
                patches.push_back(RedirectCall(va, 0x857B70, reinterpret_cast<uintptr_t>(CountEidInventory)));
            }
            // Room HUD and pause-menu My Stuff updates poll the F8 switch.
            patches.push_back(RedirectCall(0x9BA280, 0x8451C0, reinterpret_cast<uintptr_t>(UpdatePickupTooltip)));
            patches.push_back(RedirectCall(0x9CD8B0, 0x8DD1F0, reinterpret_cast<uintptr_t>(UpdateMyStuff)));
        }
        const bool installed = InstallPatches(patches);
        Log(installed ? "active language" : "unexpected instruction bytes", selected.code.c_str());
        if (installed && hasEid) {
            char counts[160];
            std::snprintf(counts, sizeof(counts), "%s, collectibles=%zu trinkets=%zu pills=%zu cards=%zu horse-pills=%zu",
                          selected.code.c_str(), collectibles, trinkets, pills, cards, horsePills);
            Log("EID descriptions loaded", counts);
        }
        return installed;
    } catch (const std::exception&) {
        Log("initialization failed", "using game defaults");
        return false;
    }
}
