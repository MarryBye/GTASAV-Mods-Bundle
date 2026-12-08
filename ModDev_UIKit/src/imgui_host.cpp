#include "imgui_host.hpp"
#include "input_system.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>
#include <windows.h>
#include <windowsx.h>
#include <d3d9.h>

#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"

#include "common_utils.hpp"
#include "gtasav_config.hpp"
#include "integrations/gamepad.hpp"
#include "integrations/mskl_rus.hpp"
#include "integrations/sacoop.hpp"
#include "integrations/widescreen_fix.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"
#include "third_party/icons/icon_glyphs.hpp"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace uikit_imgui {

namespace {

using FnReset   = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using FnPresent = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);

IDirect3DDevice9* g_device        = nullptr;
void**            g_vtable        = nullptr;
FnReset           g_origReset     = nullptr;
FnPresent         g_origPresent   = nullptr;
HWND              g_hwnd          = nullptr;
WNDPROC           g_origWndProc   = nullptr;
bool              g_imguiReady    = false;
bool              g_hooksInstalled= false;
bool              g_shuttingDown  = false;

// Unicode TTF fonts (loaded once on ImGui init)
ImFont* g_fontRegular  = nullptr;
ImFont* g_fontBold     = nullptr;
ImFont* g_fontTitle    = nullptr;
ImFont* g_fontSubtitle = nullptr;
ImFont* g_fontMono     = nullptr;
ImFont* g_fontLucide   = nullptr;
ImFont* g_fontPrompts  = nullptr;

// Centralized per-frame Gamepad tracker & dynamic input-device switch state
integrations::gamepad::Tracker g_padTracker;
bool  g_inputModeInitialized = false;
bool  g_kbActivityFrame      = false;
float g_mouseActivityAccum   = 0.0f;

// ============================================================================
// Pluggable Localization (Auto .gxt Detection + Dynamic lang\*.ini Packs)
// ============================================================================
struct LangPack {
    std::string code;         // e.g. "auto", "en", "ru", "uk", "de", ...
    std::string displayName;  // e.g. "Auto (Game)", "English", "Русский", "Українська"
    int         gameLangId = -1; // Optional GTA SA m_nPrefsLanguage mapping (0..4, -1 = none)
    std::unordered_map<std::string, std::string> strings;
};

std::string           g_moduleDir;
std::string           g_iniPath;
std::vector<LangPack> g_langPacks;
std::string           g_configuredLang = "auto";
std::string           g_resolvedLang   = "en";
int                   g_activePackIdx  = -1;
uint32_t              g_lastLangSyncMs = 0;

std::string ToLowerAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return s;
}

std::string TrimStr(std::string s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::string NormalizeLangCode(const char* raw) {
    if (!raw || !raw[0]) return "auto";
    std::string c = ToLowerAscii(TrimStr(raw));
    if (c == "rus" || c == "russian") return "ru";
    if (c == "eng" || c == "english") return "en";
    if (c == "auto" || c == "game" || c == "default") return "auto";
    return c;
}

void LoadLangIniFile(const std::string& path, LangPack& pack) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return;
    std::string section;
    std::string line;
    bool firstLine = true;
    while (std::getline(f, line)) {
        if (firstLine) {
            firstLine = false;
            if (line.size() >= 3 &&
                static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF)
            {
                line.erase(0, 3);
            }
        }
        std::string t = TrimStr(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        if (t.front() == '[' && t.back() == ']') {
            section = ToLowerAscii(TrimStr(t.substr(1, t.size() - 2)));
            continue;
        }
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string key = TrimStr(t.substr(0, eq));
        std::string val = TrimStr(t.substr(eq + 1));
        if (key.empty()) continue;

        if (section == "meta") {
            std::string lk = ToLowerAscii(key);
            if (lk == "name" && !val.empty()) {
                pack.displayName = val;
            } else if (lk == "gamelangid") {
                pack.gameLangId = std::atoi(val.c_str());
            }
        } else if (section == "strings" || section.empty()) {
            // Convert escaped \n to ~n~ so custom translations wrap cleanly
            std::string unesc;
            unesc.reserve(val.size());
            for (size_t i = 0; i < val.size(); ++i) {
                if (val[i] == '\\' && i + 1 < val.size() && val[i + 1] == 'n') {
                    unesc += "~n~";
                    ++i;
                } else {
                    unesc.push_back(val[i]);
                }
            }
            // Auto-upgrade legacy non-UTF-8 (e.g. CP1251) lang\*.ini values cleanly into UTF-8!
            bool hasHighByte = false;
            for (unsigned char ch : unesc) {
                if (ch >= 0x80u) { hasHighByte = true; break; }
            }
            if (hasHighByte && !integrations::mskl::HasValidMultiByteUtf8(unesc)) {
                unesc = integrations::mskl::DecodeGameTextToUtf8(unesc, pack.code == "ru", false);
            }
            pack.strings[key] = std::move(unesc);
        }
    }
}

int FindLangPackIdx(const std::string& code) {
    for (size_t i = 0; i < g_langPacks.size(); ++i) {
        if (g_langPacks[i].code == code) return static_cast<int>(i);
    }
    return -1;
}

void ScanLanguageFiles() {
    g_langPacks.clear();

    // Index 0: Automatic game language detection from loaded .gxt + menu language
    LangPack autoPack{};
    autoPack.code        = "auto";
    autoPack.displayName = "Auto (Game)";
    g_langPacks.push_back(std::move(autoPack));

    // Built-in baseline packs (may be enriched by lang\en.ini and lang\ru.ini)
    LangPack enPack{};
    enPack.code        = "en";
    enPack.displayName = "English";
    enPack.gameLangId  = 0;
    g_langPacks.push_back(std::move(enPack));

    LangPack ruPack{};
    ruPack.code        = "ru";
    ruPack.displayName = "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9"; // Русский
    ruPack.gameLangId  = -1;
    g_langPacks.push_back(std::move(ruPack));

    if (!g_moduleDir.empty()) {
        std::string langDir = g_moduleDir + "\\lang";
        std::string pattern = langDir + "\\*.ini";
        WIN32_FIND_DATAA fd{};
        HANDLE hFind = FindFirstFileA(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::string fname = fd.cFileName;
                size_t dot = fname.rfind('.');
                if (dot == std::string::npos) continue;
                std::string code = NormalizeLangCode(fname.substr(0, dot).c_str());
                if (code.empty() || code == "auto") continue;

                std::string fullPath = langDir + "\\" + fname;
                int idx = FindLangPackIdx(code);
                if (idx >= 0) {
                    LoadLangIniFile(fullPath, g_langPacks[idx]);
                } else {
                    LangPack np{};
                    np.code = code;
                    np.displayName = code;
                    for (char& ch : np.displayName) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                    LoadLangIniFile(fullPath, np);
                    g_langPacks.push_back(std::move(np));
                }
            } while (FindNextFileA(hFind, &fd));
            FindClose(hFind);
        }
    }
    modlog::Info("[ImGuiHost] Discovered %d language entries (lang\\*.ini scanned).", static_cast<int>(g_langPacks.size()));
}

// ============================================================================
// Custom Font Picker (fonts\*.ttf/*.otf + Built-in Presets) & Game text\*.gxt
// ============================================================================
struct FontChoice {
    std::string id;          // "preset:segoe" or "file:GTA Russian.ttf"
    std::string displayName; // "Segoe UI Bold" or "GTA Russian"
    std::string filePath;    // Full path if file:*, else empty
    const char* winReg[6];
    const char* winBold[6];
    float       densityBoost = 1.15f;
};

struct GameGxtEntry {
    std::string fileName;    // e.g. "american.gxt", "russian.gxt", "spanish.gxt"
    std::string displayName; // e.g. "English", "Русский", "Español"
    std::string langCode;    // e.g. "en", "ru", "es", "fr", "de", "it"
    int8_t      nativeId;    // 0=EN, 1=FR, 2=DE, 3=IT, 4=ES, -1=custom (e.g. russian.gxt)
};

using FnOpenFile = int(__cdecl*)(const char*, const char*);
FnOpenFile                g_origTextOpenFile        = nullptr;
FnOpenFile                g_origMissionTextOpenFile = nullptr;
std::vector<FontChoice>   g_fonts;
std::string               g_selectedFontId     = "preset:segoe";
bool                      g_fontRebuildPending = false;
std::vector<GameGxtEntry> g_gameGxts;
std::string               g_overrideGxtFile;   // Non-empty when using russian.gxt or any custom text\*.gxt
std::string               g_activeGxtFile      = "american.gxt";
bool                      g_loadedGxtIsRussian = false;
bool                      g_startupGxtPending  = false;
std::string               g_startupGxtTarget;

std::string GetGameRootDir() {
    char exePath[MAX_PATH] = {};
    DWORD len = GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return "";
    std::string s(exePath, len);
    size_t sl = s.find_last_of("\\/");
    return (sl != std::string::npos) ? s.substr(0, sl) : "";
}

int __cdecl HookedTextLoadOpenFile(const char* fileName, const char* mode) {
    if (!g_overrideGxtFile.empty()) {
        int h = g_origTextOpenFile ? g_origTextOpenFile(g_overrideGxtFile.c_str(), mode) : 0;
        if (h != 0) {
            modlog::Info("[ImGuiHost] CText::Load redirecting '%s' -> '%s'.",
                         fileName ? fileName : "", g_overrideGxtFile.c_str());
            return h;
        }
    }
    return g_origTextOpenFile ? g_origTextOpenFile(fileName, mode) : 0;
}

int __cdecl HookedMissionTextOpenFile(const char* fileName, const char* mode) {
    if (!g_overrideGxtFile.empty()) {
        int h = g_origMissionTextOpenFile ? g_origMissionTextOpenFile(g_overrideGxtFile.c_str(), mode) : 0;
        if (h != 0) return h;
    }
    return g_origMissionTextOpenFile ? g_origMissionTextOpenFile(fileName, mode) : 0;
}

std::string NormalizeFontId(const char* raw) {
    if (!raw || !raw[0]) return "preset:segoe";
    std::string s = TrimStr(raw);
    if (s.empty()) return "preset:segoe";
    if (s.rfind("preset:", 0) == 0 || s.rfind("file:", 0) == 0) return s;
    std::string low = ToLowerAscii(s);
    if (low == "segoe" || low == "trebuchet" || low == "bahn" || low == "arial" || low == "tahoma") {
        return "preset:" + low;
    }
    return "file:" + s;
}

void ScanAvailableFonts() {
    g_fonts.clear();

    // 1. Built-in modern bold system presets
    g_fonts.push_back({"preset:segoe",     "Segoe UI Bold",  "",
                       {"seguisb.ttf", "segoeuib.ttf", "trebucbd.ttf", "arialbd.ttf", nullptr},
                       {"segoeuib.ttf", "trebucbd.ttf", "arialbd.ttf", nullptr}, 1.15f});
    g_fonts.push_back({"preset:trebuchet", "Trebuchet Bold", "",
                       {"trebucbd.ttf", "trebuc.ttf", "segoeuib.ttf", nullptr},
                       {"trebucbd.ttf", "segoeuib.ttf", nullptr}, 1.14f});
    g_fonts.push_back({"preset:bahn",      "Bahnschrift",    "",
                       {"bahnschrift.ttf", "segoeuib.ttf", "arialbd.ttf", nullptr},
                       {"bahnschrift.ttf", "segoeuib.ttf", nullptr}, 1.18f});
    g_fonts.push_back({"preset:arial",     "Arial Bold",     "",
                       {"arialbd.ttf", "arial.ttf", "segoeuib.ttf", nullptr},
                       {"arialbd.ttf", "segoeuib.ttf", nullptr}, 1.12f});
    g_fonts.push_back({"preset:tahoma",    "Tahoma Bold",    "",
                       {"tahomabd.ttf", "tahoma.ttf", "segoeuib.ttf", nullptr},
                       {"tahomabd.ttf", "segoeuib.ttf", nullptr}, 1.12f});

    // 2. Scan <moduleDir>/fonts/*.ttf and *.otf dynamically!
    if (!g_moduleDir.empty()) {
        const std::string fontsDir = g_moduleDir + "\\fonts";
        const char* patterns[2] = {"\\*.ttf", "\\*.otf"};
        for (const char* pat : patterns) {
            WIN32_FIND_DATAA fd{};
            HANDLE hFind = FindFirstFileA((fontsDir + pat).c_str(), &fd);
            if (hFind == INVALID_HANDLE_VALUE) continue;
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::string fname = fd.cFileName;
                size_t dot = fname.rfind('.');
                std::string stem = (dot != std::string::npos) ? fname.substr(0, dot) : fname;
                FontChoice fc{};
                fc.id           = "file:" + fname;
                fc.displayName  = stem;
                fc.filePath     = fontsDir + "\\" + fname;
                fc.densityBoost = 1.12f;
                g_fonts.push_back(std::move(fc));
            } while (FindNextFileA(hFind, &fd));
            FindClose(hFind);
        }
    }

    // Validate selected font ID still exists (fallback to preset:segoe if deleted)
    bool found = false;
    for (const auto& f : g_fonts) {
        if (_stricmp(f.id.c_str(), g_selectedFontId.c_str()) == 0) {
            g_selectedFontId = f.id;
            found = true;
            break;
        }
    }
    if (!found && !g_fonts.empty()) {
        g_selectedFontId = g_fonts[0].id;
    }
    modlog::Info("[ImGuiHost] Discovered %d font option(s) (active='%s').",
                 static_cast<int>(g_fonts.size()), g_selectedFontId.c_str());
}

void ScanGameGxtFiles() {
    g_gameGxts.clear();
    const std::string gameDir = GetGameRootDir();
    if (gameDir.empty()) return;

    struct KnownGxt {
        const char* stem;
        const char* nameUtf8;
        const char* code;
        int8_t      nativeId;
        int         order;
    };
    static constexpr KnownGxt kKnown[] = {
        {"american",  "English",    "en", 0, 0},
        {"english",   "English",    "en", 0, 0},
        {"russian",   "Русский",    "ru", -1, 1},
        {"spanish",   "Español",    "es", 4, 2},
        {"french",    "Français",   "fr", 1, 3},
        {"german",    "Deutsch",    "de", 2, 4},
        {"italian",   "Italiano",   "it", 3, 5},
        {"ukrainian", "Українська", "uk", -1, 6},
        {"polish",    "Polski",     "pl", -1, 7},
        {"portuguese","Português",  "pt", -1, 8},
        {"turkish",   "Türkçe",     "tr", -1, 9}
    };

    const std::string textDir = gameDir + "\\text";
    WIN32_FIND_DATAA fd{};
    HANDLE hFind = FindFirstFileA((textDir + "\\*.gxt").c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        std::vector<std::pair<int, GameGxtEntry>> found;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::string fname = fd.cFileName;
            std::string low   = ToLowerAscii(fname);
            size_t dot        = low.rfind('.');
            std::string stem  = (dot != std::string::npos) ? low.substr(0, dot) : low;

            int order = 50;
            GameGxtEntry ge{};
            ge.fileName    = low;
            ge.displayName = stem;
            if (!ge.displayName.empty()) {
                ge.displayName[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(ge.displayName[0])));
            }
            ge.langCode = stem.substr(0, 2);
            ge.nativeId = -1;

            for (const auto& k : kKnown) {
                if (stem == k.stem) {
                    ge.displayName = k.nameUtf8;
                    ge.langCode    = k.code;
                    ge.nativeId    = k.nativeId;
                    order          = k.order;
                    break;
                }
            }
            found.push_back({order, std::move(ge)});
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);

        std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
            if (a.first != b.first) return a.first < b.first;
            return a.second.fileName < b.second.fileName;
        });
        for (auto& p : found) g_gameGxts.push_back(std::move(p.second));
    }
    modlog::Info("[ImGuiHost] Discovered %d game text\\*.gxt file(s).", static_cast<int>(g_gameGxts.size()));
}

void ApplyResolvedLanguage(const std::string& resolved) {
    g_resolvedLang  = resolved.empty() ? "en" : resolved;
    g_activePackIdx = FindLangPackIdx(g_resolvedLang);
    const bool isRus = (g_resolvedLang == "ru");

    if (auto* bus = modbus::GetBus()) {
        bus->useRussian   = isRus;
        bus->gxtIsRussian = g_loadedGxtIsRussian;
        bus->autoLanguage = (g_configuredLang == "auto");
        std::strncpy(bus->activeLangCode, g_resolvedLang.c_str(), sizeof(bus->activeLangCode) - 1);
        bus->activeLangCode[sizeof(bus->activeLangCode) - 1] = '\0';
    }
}

void SyncLanguageWithGame(bool forceNow = false) {
    const uint32_t now = GetTickCount();
    if (!forceNow && (now - g_lastLangSyncMs) < 350u) return;
    g_lastLangSyncMs = now;

    // Detect active game .gxt filename & whether the loaded .gxt uses Russian encoding
    g_loadedGxtIsRussian = sa::hud_raw::IsLoadedGxtRussian();
    if (!g_overrideGxtFile.empty()) {
        g_activeGxtFile = g_overrideGxtFile;
    } else {
        switch (sa::hud_raw::GetPrefsLanguage()) {
            case 1:  g_activeGxtFile = "french.gxt";   break;
            case 2:  g_activeGxtFile = "german.gxt";   break;
            case 3:  g_activeGxtFile = "italian.gxt";  break;
            case 4:  g_activeGxtFile = "spanish.gxt";  break;
            default: g_activeGxtFile = "american.gxt"; break;
        }
    }

    if (g_configuredLang == "auto") {
        std::string detected;
        if (!g_overrideGxtFile.empty()) {
            for (const auto& ge : g_gameGxts) {
                if (ge.fileName == g_overrideGxtFile) { detected = ge.langCode; break; }
            }
        }
        if (detected.empty()) {
            detected = sa::hud_raw::DetectGameGxtLanguageCode();
        }
        if (detected != g_resolvedLang || forceNow) {
            ApplyResolvedLanguage(detected);
        } else if (auto* bus = modbus::GetBus()) {
            bus->gxtIsRussian = g_loadedGxtIsRussian;
        }
    } else if (g_resolvedLang != g_configuredLang || forceNow) {
        ApplyResolvedLanguage(g_configuredLang);
    } else if (auto* bus = modbus::GetBus()) {
        bus->gxtIsRussian = g_loadedGxtIsRussian;
    }
}

// Helper: unpack our standard 0xRRGGBBAA or ABGR?
// Convention across ImGuiApi: uint32_t rgba = (r << 24) | (g << 16) | (b << 8) | a
inline ImU32 PackImCol(uint32_t rgba) {
    uint8_t r = static_cast<uint8_t>((rgba >> 24) & 0xFFu);
    uint8_t g = static_cast<uint8_t>((rgba >> 16) & 0xFFu);
    uint8_t b = static_cast<uint8_t>((rgba >> 8)  & 0xFFu);
    uint8_t a = static_cast<uint8_t>(rgba & 0xFFu);
    return IM_COL32(r, g, b, a);
}

inline uint8_t AlphaOf(uint32_t rgba) {
    return static_cast<uint8_t>(rgba & 0xFFu);
}

inline ImU32 WithAlphaIm(ImU32 col, uint8_t a) {
    return (col & 0x00FFFFFFu) | (static_cast<ImU32>(a) << 24);
}

inline ImFont* GetFontForRole(uint8_t role) {
    switch (static_cast<modbus::FontRole>(role)) {
        case modbus::FontRole::Bold:     return g_fontBold     ? g_fontBold     : g_fontRegular;
        case modbus::FontRole::Title:    return g_fontTitle    ? g_fontTitle    : (g_fontBold ? g_fontBold : g_fontRegular);
        case modbus::FontRole::Subtitle: return g_fontSubtitle ? g_fontSubtitle : g_fontRegular;
        case modbus::FontRole::Mono:     return g_fontMono     ? g_fontMono     : g_fontRegular;
        default:                         return g_fontRegular;
    }
}

// ============================================================================
// Command Buffer (Z-Ordered Draw Queue flushed inside IDirect3DDevice9::Present)
// ============================================================================
enum class CmdKind : uint8_t {
    Rect,
    RectGrad,
    Border,
    Line,
    Text,
    WrappedText,
    RwTexture,
    Arc,
    Disc,
    Triangle,
    VectorIcon,
    KeyCap,
    PushClip,
    PopClip
};

struct DrawCmd {
    int32_t  zLayer   = 0;
    uint32_t seq      = 0;
    CmdKind  kind     = CmdKind::Rect;
    float    x = 0, y = 0, w = 0, h = 0;
    float    a0 = 0, a1 = 0, rounding = 0, thickness = 1.0f;
    uint32_t c0 = 0, c1 = 0, c2 = 0, c3 = 0;
    uint8_t  role = 0, align = 1, iconId = 0;
    bool     shadow = true;
    int      steps = 16;
    void*    rwTex = nullptr;
    std::string text;
};

struct RectF {
    float x, y, w, h;
    bool Contains(float px, float py) const {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

struct RowRectF {
    int32_t rowIdx;
    float   x, y, w, h;
    bool Contains(float px, float py) const {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

struct HintPillItem {
    int32_t     actionId = 0;
    uint8_t     iconId   = 0;
    std::string keyText;
    std::string label;
};

struct CustomToast {
    std::string title;
    std::string body;
    uint8_t     tone       = 0;
    uint32_t    startMs    = 0;
    uint32_t    durationMs = 4000;
};

int32_t                   g_curLayer = static_cast<int32_t>(modbus::UiLayer::CustomMenu);
uint32_t                  g_curSeq   = 0;
std::vector<DrawCmd>      g_cmds;
std::vector<RectF>        g_curMenuRects;
std::vector<RectF>        g_prevMenuRects;
std::vector<RowRectF>     g_curRowRects;
std::vector<RowRectF>     g_prevRowRects;
std::vector<HintPillItem> g_curHints;
std::vector<int32_t>      g_clickedHints;
CustomToast               g_customToast{};
bool                      g_cursorRequested  = false;
bool                      g_prevCursorActive = false;
bool                      g_mouseMovedFrame = false;
int32_t                   g_hoveredRowFrame = -1;

// WndProc + Mouse Input State
float    g_mouseX            = 0.0f;
float    g_mouseY            = 0.0f;
float    g_prevMouseX        = 0.0f;
float    g_prevMouseY        = 0.0f;
float    g_wheelAccum        = 0.0f;
float    g_wheelFrame        = 0.0f;
bool     g_lmbDown           = false;
bool     g_lmbPrev           = false;
bool     g_lmbJustPressed    = false;
bool     g_rmbDown           = false;
bool     g_rmbPrev           = false;
bool     g_rmbJustPressed    = false;
bool     g_draggingWorld     = false;
float    g_dragDx            = 0.0f;
float    g_dragDy            = 0.0f;
float    g_dragAccumDx       = 0.0f;
float    g_dragAccumDy       = 0.0f;
bool     g_overMenu          = false;
uint32_t g_lastInputTickFrame= 0xFFFFFFFFu;
std::vector<uint32_t> g_typedChars;

// Check if cursor is inside any registered menu rect OR the bottom hint bar band
bool IsPointOverAnyMenu(float x, float y) {
    for (const auto& r : g_prevMenuRects) {
        if (r.Contains(x, y)) return true;
    }
    return false;
}

// ============================================================================
// Rich Text Parser & Renderer (Full Unicode UTF-8 + GTA ~r~/~g~/~y~/~w~/~n~ + Inline ~key:...~ Icons!)
// ============================================================================
struct TextSpan {
    std::string text;
    ImU32       col      = 0xFFFFFFFFu;
    bool        isKeyCap = false;
    uint8_t     keyIcon  = 0;
};

float MeasureKeyCapWidth(const char* keyLabelUtf8, uint8_t iconId, float hPx);
void  DrawKeyCapImpl(ImDrawList* dl, const char* keyLabelUtf8, uint8_t iconId,
                     float x, float y, float hPx, ImU32 bgCol, ImU32 bdrCol, ImU32 txtCol);

void ResolveInlineKeyToken(std::string_view token, std::string& outLabel, uint8_t& outIcon) {
    outLabel.clear();
    outIcon = static_cast<uint8_t>(modbus::VectorIcon::KeyPill);
    if (token == "LMB")            { outIcon = static_cast<uint8_t>(modbus::VectorIcon::MouseLmb);       return; }
    if (token == "RMB")            { outIcon = static_cast<uint8_t>(modbus::VectorIcon::MouseRmb);       return; }
    if (token == "WHEEL")          { outIcon = static_cast<uint8_t>(modbus::VectorIcon::MouseWheel);     return; }
    if (token == "ENTER")          { outIcon = static_cast<uint8_t>(modbus::VectorIcon::KeyEnter);       return; }
    if (token == "BKSP")           { outIcon = static_cast<uint8_t>(modbus::VectorIcon::KeyBack);        return; }
    if (token == "GP_A")           { outIcon = static_cast<uint8_t>(modbus::VectorIcon::XboxA);          return; }
    if (token == "GP_B")           { outIcon = static_cast<uint8_t>(modbus::VectorIcon::XboxB);          return; }
    if (token == "GP_X")           { outIcon = static_cast<uint8_t>(modbus::VectorIcon::XboxX);          return; }
    if (token == "GP_Y")           { outIcon = static_cast<uint8_t>(modbus::VectorIcon::XboxY);          return; }
    if (token == "GP_LB" || token == "LB") { outIcon = static_cast<uint8_t>(modbus::VectorIcon::XboxLB); return; }
    if (token == "GP_RB" || token == "RB") { outIcon = static_cast<uint8_t>(modbus::VectorIcon::XboxRB); return; }
    if (token == "GP_LT" || token == "LT") { outIcon = static_cast<uint8_t>(modbus::VectorIcon::XboxLT); return; }
    if (token == "GP_RT" || token == "RT") { outIcon = static_cast<uint8_t>(modbus::VectorIcon::XboxRT); return; }
    if (token == "Cross")          { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PsCross);        return; }
    if (token == "Circle")         { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PsCircle);       return; }
    if (token == "Square")         { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PsSquare);       return; }
    if (token == "Triangle")       { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PsTriangle);     return; }
    if (token == "L1")             { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PsL1);           return; }
    if (token == "R1")             { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PsR1);           return; }
    if (token == "L2")             { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PsL2);           return; }
    if (token == "R2")             { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PsR2);           return; }
    if (token == "L3")             { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PadL3);          return; }
    if (token == "R3")             { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PadR3);          return; }
    if (token == "Options")        { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PsOptions);      return; }
    if (token == "Share")          { outIcon = static_cast<uint8_t>(modbus::VectorIcon::PsShare);        return; }
    if (token == "Menu")           { outIcon = static_cast<uint8_t>(modbus::VectorIcon::XboxMenu);       return; }
    if (token == "View")           { outIcon = static_cast<uint8_t>(modbus::VectorIcon::XboxView);       return; }
    if (token == "UPDOWN")         { outIcon = static_cast<uint8_t>(modbus::VectorIcon::ArrowUpDown);    return; }
    if (token == "LEFTRIGHT")      { outIcon = static_cast<uint8_t>(modbus::VectorIcon::ArrowLeftRight); return; }
    outLabel.assign(token.data(), token.size());
}

inline bool IsWesternAccentGxtActive() {
    if (g_loadedGxtIsRussian) return false;
    return (g_activeGxtFile == "french.gxt"  || g_activeGxtFile == "german.gxt" ||
            g_activeGxtFile == "spanish.gxt" || g_activeGxtFile == "italian.gxt");
}

inline std::string SmartDecodeToUtf8(std::string_view raw) {
    return integrations::mskl::DecodeGameTextToUtf8(raw, g_loadedGxtIsRussian, IsWesternAccentGxtActive());
}

inline ImU32 PackImColWithAlpha(uint32_t rgba, uint8_t aOverride) {
    uint8_t r = static_cast<uint8_t>((rgba >> 24) & 0xFFu);
    uint8_t g = static_cast<uint8_t>((rgba >> 16) & 0xFFu);
    uint8_t b = static_cast<uint8_t>((rgba >> 8)  & 0xFFu);
    return IM_COL32(r, g, b, aOverride);
}

void ParseRichLine(std::string_view line, ImU32 baseCol, std::vector<TextSpan>& outSpans) {
    outSpans.clear();
    const uint8_t a = static_cast<uint8_t>((baseCol >> 24) & 0xFFu);
    ImU32 curCol = baseCol;
    std::string cur;

    const auto* bus = modbus::GetBus();
    const ImU32 colRed    = (bus && bus->theme.textDanger  != 0u) ? PackImColWithAlpha(bus->theme.textDanger,  a) : IM_COL32(238, 86,  86,  a);
    const ImU32 colGreen  = (bus && bus->theme.textSuccess != 0u) ? PackImColWithAlpha(bus->theme.textSuccess, a) : IM_COL32(110, 232, 128, a);
    const ImU32 colBlue   = (bus && bus->theme.textInfo    != 0u) ? PackImColWithAlpha(bus->theme.textInfo,    a) : IM_COL32(105, 178, 250, a);
    const ImU32 colYellow = (bus && bus->theme.textWarning != 0u) ? PackImColWithAlpha(bus->theme.textWarning, a) : IM_COL32(246, 212, 92,  a);
    const ImU32 colPurple = (bus && bus->theme.textPurple  != 0u) ? PackImColWithAlpha(bus->theme.textPurple,  a) : IM_COL32(198, 134, 248, a);

    auto flush = [&]() {
        if (!cur.empty()) {
            outSpans.push_back({cur, curCol, false, 0});
            cur.clear();
        }
    };

    size_t i = 0;
    while (i < line.size()) {
        if (line[i] == '~') {
            size_t end = line.find('~', i + 1);
            if (end != std::string_view::npos && (end - i) <= 32) {
                std::string_view tok = line.substr(i + 1, end - i - 1);
                // Inline vector keycap / mouse icon pill: ~key:LMB~, ~key:RMB~, ~key:SPACE~, ~key:F~, ~key:TAB~, etc.
                if (tok.size() > 4 && tok.substr(0, 4) == "key:") {
                    flush();
                    std::string label;
                    uint8_t iconId = 0;
                    ResolveInlineKeyToken(tok.substr(4), label, iconId);
                    outSpans.push_back({std::move(label), baseCol, true, iconId});
                    i = end + 1;
                    continue;
                }
                if (tok.size() == 1) {
                    char c = tok[0];
                    if (c == 'r' || c == 'R')      { flush(); curCol = colRed;    i = end + 1; continue; }
                    else if (c == 'g' || c == 'G') { flush(); curCol = colGreen;  i = end + 1; continue; }
                    else if (c == 'b' || c == 'B') { flush(); curCol = colBlue;   i = end + 1; continue; }
                    else if (c == 'y' || c == 'Y') { flush(); curCol = colYellow; i = end + 1; continue; }
                    else if (c == 'w' || c == 'W' || c == 's' || c == 'S') { flush(); curCol = baseCol; i = end + 1; continue; }
                    else if (c == 'p' || c == 'P') { flush(); curCol = colPurple; i = end + 1; continue; }
                    else if (c == 'l' || c == 'L') {
                        flush();
                        curCol = (bus && bus->theme.textCol != 0u) ? PackImColWithAlpha(bus->theme.textCol, a) : IM_COL32(150, 150, 158, a);
                        i = end + 1;
                        continue;
                    }
                    else if (c == 'h' || c == 'H') {
                        flush();
                        curCol = (bus && bus->theme.textSelected != 0u) ? PackImColWithAlpha(bus->theme.textSelected, a) : IM_COL32(255, 255, 255, a);
                        i = end + 1;
                        continue;
                    }
                    else if (c == 'u') { cur += "\xE2\x96\xB2"; i = end + 1; continue; } // ▲
                    else if (c == 'd') { cur += "\xE2\x96\xBC"; i = end + 1; continue; } // ▼
                    else if (c == '<') { cur += "\xE2\x97\x80"; i = end + 1; continue; } // ◀
                    else if (c == '>') { cur += "\xE2\x96\xB6"; i = end + 1; continue; } // ▶
                    else if (c == 'k') {
                        // ~k~~ACTION_NAME~ fallback cleanup if raw token wasn't expanded
                        i = end + 1;
                        if (i < line.size() && line[i] == '~') {
                            size_t end2 = line.find('~', i + 1);
                            if (end2 != std::string_view::npos) {
                                flush();
                                std::string_view act = line.substr(i + 1, end2 - i - 1);
                                outSpans.push_back({std::string(act), baseCol, true, static_cast<uint8_t>(modbus::VectorIcon::KeyPill)});
                                i = end2 + 1;
                                continue;
                            }
                        }
                        continue;
                    }
                }
                // Skip unknown short tags like ~z~ or ~x~
                if (tok.size() <= 2) {
                    i = end + 1;
                    continue;
                }
            }
        }
        cur.push_back(line[i]);
        ++i;
    }
    flush();
}

[[maybe_unused]] std::string StripGtaTags(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '~') {
            size_t end = text.find('~', i + 1);
            if (end != std::string_view::npos && (end - i) <= 32) {
                std::string_view tok = text.substr(i + 1, end - i - 1);
                if (tok == "n" || tok == "N") { out.push_back('\n'); i = end + 1; continue; }
                if (tok == "u") { out += "\xE2\x96\xB2"; i = end + 1; continue; }
                if (tok == "d") { out += "\xE2\x96\xBC"; i = end + 1; continue; }
                if (tok == "<") { out += "\xE2\x97\x80"; i = end + 1; continue; }
                if (tok == ">") { out += "\xE2\x96\xB6"; i = end + 1; continue; }
                if (tok.size() > 4 && tok.substr(0, 4) == "key:") {
                    out.append(tok.substr(4));
                    i = end + 1;
                    continue;
                }
                if (tok.size() <= 2) { i = end + 1; continue; }
            }
        }
        out.push_back(text[i]);
        ++i;
    }
    return out;
}

float MeasurePlainWidth(ImFont* font, float fontPx, std::string_view s) {
    if (!font || s.empty()) return 0.0f;
    ImVec2 sz = font->CalcTextSizeA(fontPx, FLT_MAX, 0.0f, s.data(), s.data() + s.size());
    return sz.x;
}

float MeasureSpanWidth(ImFont* font, float fontPx, const TextSpan& sp) {
    if (sp.isKeyCap) {
        return MeasureKeyCapWidth(sp.text.c_str(), sp.keyIcon, fontPx * 1.12f) + 4.0f;
    }
    return MeasurePlainWidth(font, fontPx, sp.text);
}

float MeasureRichWidth(ImFont* font, float fontPx, std::string_view richText) {
    if (!font || richText.empty()) return 0.0f;
    std::string clean = SmartDecodeToUtf8(richText);
    std::vector<TextSpan> spans;
    ParseRichLine(clean, 0xFFFFFFFFu, spans);
    float w = 0.0f;
    for (const auto& sp : spans) {
        w += MeasureSpanWidth(font, fontPx, sp);
    }
    return w;
}

bool IsColorLightRgba(uint32_t rgba) {
    const float r = static_cast<float>((rgba >> 24) & 0xFFu);
    const float g = static_cast<float>((rgba >> 16) & 0xFFu);
    const float b = static_cast<float>((rgba >> 8)  & 0xFFu);
    return (0.299f * r + 0.587f * g + 0.114f * b) > 145.0f;
}

void DrawRichSingleLine(ImDrawList* dl, ImFont* font, float fontPx, float x, float y,
                        float maxW, const std::string& utf8, uint8_t align, ImU32 baseCol, bool shadow)
{
    if (!dl || !font || utf8.empty()) return;
    if ((baseCol >> 24) == 0) return;

    // Universal smart mixed-language decoder (handles Russian MSKL/CP1251 save names even in English GTA SA!)
    std::string clean = SmartDecodeToUtf8(utf8);

    std::vector<TextSpan> spans;
    ParseRichLine(clean, baseCol, spans);
    if (spans.empty()) return;

    float totalW = 0.0f;
    for (const auto& sp : spans) {
        totalW += MeasureSpanWidth(font, fontPx, sp);
    }

    float usePx = fontPx;
    if (maxW > 4.0f && totalW > maxW && totalW > 1.0f) {
        float ratio = std::clamp((maxW / totalW) * 0.98f, 0.45f, 1.0f);
        usePx = std::max(9.0f, fontPx * ratio);
        totalW = 0.0f;
        for (const auto& sp : spans) {
            totalW += MeasureSpanWidth(font, usePx, sp);
        }
    }

    float curX = x;
    if (align == 0)      curX = x - totalW * 0.5f;
    else if (align == 2) curX = x - totalW;

    // Exact vertical centering preservation even when font auto-shrinks horizontally
    float curY = y + (fontPx - usePx) * 0.50f;
    const uint8_t a = static_cast<uint8_t>((baseCol >> 24) & 0xFFu);
    const ImU32 shCol = IM_COL32(0, 0, 0, static_cast<uint8_t>(std::min<int>(255, static_cast<int>(a) * 85 / 100)));

    for (const auto& sp : spans) {
        if (sp.isKeyCap) {
            const float capH = usePx * 1.12f;
            const float capW = MeasureKeyCapWidth(sp.text.c_str(), sp.keyIcon, capH);
            const float capY = curY + (usePx - capH) * 0.5f;
            const auto* bus  = modbus::GetBus();
            const bool  lightBg = (bus && bus->theme.bgBody != 0u && IsColorLightRgba(bus->theme.bgBody));
            const ImU32 kBg  = lightBg
                ? IM_COL32(28, 30, 38, static_cast<uint8_t>(std::min<int>(255, static_cast<int>(a) * 94 / 100)))
                : IM_COL32(236, 238, 244, static_cast<uint8_t>(std::min<int>(255, static_cast<int>(a) * 94 / 100)));
            const ImU32 kBdr = lightBg ? IM_COL32(48, 52, 64, a) : IM_COL32(255, 255, 255, a);
            const ImU32 kTxt = lightBg ? IM_COL32(246, 246, 250, a) : IM_COL32(16, 18, 24, a);
            DrawKeyCapImpl(dl, sp.text.c_str(), sp.keyIcon, curX + 2.0f, capY, capH, kBg, kBdr, kTxt);
            curX += capW + 4.0f;
            continue;
        }
        const char* b = sp.text.data();
        const char* e = b + sp.text.size();
        if (shadow) {
            dl->AddText(font, usePx, ImVec2(curX + 1.1f, curY + 1.1f), shCol, b, e);
        }
        dl->AddText(font, usePx, ImVec2(curX, curY), sp.col, b, e);
        curX += MeasurePlainWidth(font, usePx, sp.text);
    }
}

void WrapRichLines(ImFont* font, float fontPx, float maxW, const std::string& utf8,
                   std::vector<std::string>& outLines)
{
    outLines.clear();
    if (!font || utf8.empty()) return;
    std::string decoded = SmartDecodeToUtf8(utf8);

    // Split explicit newlines (~n~ or '\n') first, carrying active color tag across wrapped lines!
    std::string curColorTag;
    std::string curLine;
    float curLineW = 0.0f;

    auto pushLine = [&]() {
        outLines.push_back(curLine);
        curLine = curColorTag;
        curLineW = 0.0f;
    };

    size_t i = 0;
    while (i < decoded.size()) {
        if (decoded[i] == '\n') {
            pushLine();
            ++i;
            continue;
        }
        if (decoded[i] == '~' && i + 2 < decoded.size() &&
            (decoded[i + 1] == 'n' || decoded[i + 1] == 'N') && decoded[i + 2] == '~') {
            pushLine();
            i += 3;
            continue;
        }

        // Gather one word (plus any leading spaces; keep ~key:...~ intact even if key contains spaces!)
        size_t start = i;
        while (i < decoded.size() && decoded[i] == ' ') ++i;
        while (i < decoded.size() && decoded[i] != ' ' && decoded[i] != '\n') {
            if (decoded[i] == '~') {
                if (i + 2 < decoded.size() &&
                    (decoded[i + 1] == 'n' || decoded[i + 1] == 'N') && decoded[i + 2] == '~') {
                    break;
                }
                size_t endTag = decoded.find('~', i + 1);
                if (endTag != std::string::npos && (endTag - i) <= 32) {
                    i = endTag + 1;
                    continue;
                }
            }
            ++i;
        }
        std::string word = decoded.substr(start, i - start);
        float wPx = MeasureRichWidth(font, fontPx, word);

        if (maxW > 16.0f && curLineW > 0.5f && (curLineW + wPx) > maxW) {
            pushLine();
            // Trim leading spaces on new line
            size_t ns = 0;
            while (ns < word.size() && word[ns] == ' ') ++ns;
            if (ns > 0) {
                word = word.substr(ns);
                wPx = MeasureRichWidth(font, fontPx, word);
            }
        }
        curLine += word;
        curLineW += wPx;

        // Track last color tag in word for next wrapped line
        for (size_t k = 0; k + 2 < word.size(); ++k) {
            if (word[k] == '~' && word[k + 2] == '~') {
                char c = word[k + 1];
                if (c == 'r' || c == 'g' || c == 'b' || c == 'y' || c == 'w' || c == 's' || c == 'p' || c == 'h') {
                    curColorTag = (c == 'w' || c == 's') ? "" : word.substr(k, 3);
                }
            }
        }
    }
    if (!curLine.empty() || outLines.empty()) {
        outLines.push_back(curLine);
    }
}

// ============================================================================
// Vector Icon Renderer — Lucide TTF (UI Icons) & PromptFont TTF (PC/Xbox/PS)
// ============================================================================
struct ResolvedIconGlyph {
    ImFont*     font  = nullptr;
    const char* glyph = nullptr;
    float       scale = 1.0f;
    bool        isPromptBadge = false; // PromptFont button icons already carry their own badge shape
};

ResolvedIconGlyph ResolveIconGlyph(uint8_t iconId) {
    using V = modbus::VectorIcon;
    switch (static_cast<V>(iconId)) {
        // PC Mouse & Keyboard (PromptFont)
        case V::MouseLmb:       return {g_fontPrompts, icons::prompt::kMouseLmb,    1.22f, true};
        case V::MouseRmb:       return {g_fontPrompts, icons::prompt::kMouseRmb,    1.22f, true};
        case V::MouseWheel:     return {g_fontPrompts, icons::prompt::kMouseWheel,  1.22f, true};
        case V::MouseDrag:      return {g_fontPrompts, icons::prompt::kMouseDrag,   1.22f, true};
        case V::KeyEnter:       return {g_fontPrompts, icons::prompt::kKeyEnter,    1.15f, false};
        case V::KeyBack:        return {g_fontPrompts, icons::prompt::kKeyBack,     1.15f, false};
        case V::KeyTab:         return {g_fontPrompts, icons::prompt::kKeyTab,      1.15f, false};

        // Xbox Prompts (PromptFont)
        case V::XboxA:          return {g_fontPrompts, icons::prompt::kXboxA,       1.28f, true};
        case V::XboxB:          return {g_fontPrompts, icons::prompt::kXboxB,       1.28f, true};
        case V::XboxX:          return {g_fontPrompts, icons::prompt::kXboxX,       1.28f, true};
        case V::XboxY:          return {g_fontPrompts, icons::prompt::kXboxY,       1.28f, true};
        case V::XboxLB:         return {g_fontPrompts, icons::prompt::kXboxLB,      1.28f, true};
        case V::XboxRB:         return {g_fontPrompts, icons::prompt::kXboxRB,      1.28f, true};
        case V::XboxLT:         return {g_fontPrompts, icons::prompt::kXboxLT,      1.28f, true};
        case V::XboxRT:         return {g_fontPrompts, icons::prompt::kXboxRT,      1.28f, true};
        case V::XboxView:       return {g_fontPrompts, icons::prompt::kXboxView,    1.24f, true};
        case V::XboxMenu:       return {g_fontPrompts, icons::prompt::kXboxMenu,    1.24f, true};

        // PlayStation 4/5 Prompts (PromptFont)
        case V::PsCross:        return {g_fontPrompts, icons::prompt::kPsCross,     1.28f, true};
        case V::PsCircle:       return {g_fontPrompts, icons::prompt::kPsCircle,    1.28f, true};
        case V::PsSquare:       return {g_fontPrompts, icons::prompt::kPsSquare,    1.28f, true};
        case V::PsTriangle:     return {g_fontPrompts, icons::prompt::kPsTriangle,  1.28f, true};
        case V::PsL1:           return {g_fontPrompts, icons::prompt::kPsL1,        1.28f, true};
        case V::PsR1:           return {g_fontPrompts, icons::prompt::kPsR1,        1.28f, true};
        case V::PsL2:           return {g_fontPrompts, icons::prompt::kPsL2,        1.28f, true};
        case V::PsR2:           return {g_fontPrompts, icons::prompt::kPsR2,        1.28f, true};
        case V::PsShare:        return {g_fontPrompts, icons::prompt::kPsShare,     1.24f, true};
        case V::PsOptions:      return {g_fontPrompts, icons::prompt::kPsOptions,   1.24f, true};

        // Shared Sticks & D-Pad (PromptFont)
        case V::PadDPad:        return {g_fontPrompts, icons::prompt::kDPad,        1.26f, true};
        case V::PadDPadUD:      return {g_fontPrompts, icons::prompt::kDPadUD,      1.26f, true};
        case V::PadDPadLR:      return {g_fontPrompts, icons::prompt::kDPadLR,      1.26f, true};
        case V::PadLS:          return {g_fontPrompts, icons::prompt::kStickL,      1.26f, true};
        case V::PadRS:          return {g_fontPrompts, icons::prompt::kStickR,      1.26f, true};
        case V::PadL3:          return {g_fontPrompts, icons::prompt::kClickL3,     1.26f, true};
        case V::PadR3:          return {g_fontPrompts, icons::prompt::kClickR3,     1.26f, true};

        // UI Icons (Lucide)
        case V::ArrowUpDown:    return {g_fontLucide,  icons::lucide::kArrowUD,     1.05f, false};
        case V::ArrowLeftRight: return {g_fontLucide,  icons::lucide::kArrowLR,     1.05f, false};
        case V::StarFilled:     return {g_fontPrompts, icons::prompt::kStarFilled,  1.15f, false};
        case V::StarOutline:    return {g_fontPrompts, icons::prompt::kStarEmpty,   1.15f, false};
        case V::Heart:          return {g_fontLucide,  icons::lucide::kHeart,       1.04f, false};
        case V::Shield:         return {g_fontLucide,  icons::lucide::kShield,      1.04f, false};
        case V::Lungs:          return {g_fontLucide,  icons::lucide::kWind,        1.04f, false};
        case V::Clock:          return {g_fontLucide,  icons::lucide::kClock,       1.04f, false};
        case V::Dollar:         return {g_fontLucide,  icons::lucide::kDollar,      1.04f, false};
        case V::Phone:          return {g_fontLucide,  icons::lucide::kPhone,       1.04f, false};
        case V::Wrench:         return {g_fontLucide,  icons::lucide::kWrench,      1.04f, false};
        case V::Car:            return {g_fontLucide,  icons::lucide::kCar,         1.04f, false};
        case V::Weapon:         return {g_fontLucide,  icons::lucide::kCrosshair,   1.04f, false};
        case V::Lock:           return {g_fontLucide,  icons::lucide::kLock,        1.04f, false};
        case V::Check:          return {g_fontLucide,  icons::lucide::kCheck,       1.08f, false};
        case V::Warning:        return {g_fontLucide,  icons::lucide::kWarning,     1.04f, false};
        case V::Camera:         return {g_fontLucide,  icons::lucide::kCamera,      1.04f, false};
        case V::Reset:          return {g_fontLucide,  icons::lucide::kReset,       1.04f, false};
        case V::Globe:          return {g_fontLucide,  icons::lucide::kGlobe,       1.04f, false};
        case V::Folder:         return {g_fontLucide,  icons::lucide::kFolder,      1.04f, false};
        case V::Sliders:        return {g_fontLucide,  icons::lucide::kSliders,     1.04f, false};
        case V::Power:          return {g_fontLucide,  icons::lucide::kPower,       1.04f, false};
        case V::Gamepad:        return {g_fontLucide,  icons::lucide::kGamepad,     1.08f, false};
        case V::Keyboard:       return {g_fontLucide,  icons::lucide::kKeyboard,    1.08f, false};
        case V::Plus:           return {g_fontLucide,  icons::lucide::kPlus,        1.06f, false};
        case V::Trash:          return {g_fontLucide,  icons::lucide::kTrash,       1.04f, false};
        case V::CloseX:         return {g_fontLucide,  icons::lucide::kCloseX,      1.06f, false};
        case V::Plane:          return {g_fontLucide,  icons::lucide::kPlane,       1.04f, false};
        case V::Bike:           return {g_fontLucide,  icons::lucide::kBike,        1.06f, false};
        case V::User:           return {g_fontLucide,  icons::lucide::kUser,        1.04f, false};
        case V::LayoutGrid:     return {g_fontLucide,  icons::lucide::kLayoutGrid,  1.04f, false};
        case V::Settings:       return {g_fontLucide,  icons::lucide::kSettings,    1.04f, false};
        case V::Command:        return {g_fontLucide,  icons::lucide::kCommand,     1.04f, false};
        case V::Cog:            return {g_fontLucide,  icons::lucide::kCog,         1.04f, false};
        case V::Gauge:          return {g_fontLucide,  icons::lucide::kGauge,       1.04f, false};
        case V::Disc:           return {g_fontLucide,  icons::lucide::kDisc,        1.04f, false};
        case V::Zap:            return {g_fontLucide,  icons::lucide::kZap,         1.04f, false};
        case V::Flame:          return {g_fontLucide,  icons::lucide::kFlame,       1.04f, false};
        case V::Palette:        return {g_fontLucide,  icons::lucide::kPalette,     1.04f, false};
        case V::Audio:          return {g_fontLucide,  icons::lucide::kVolume,      1.04f, false};
        case V::Utensils:       return {g_fontLucide,  icons::lucide::kUtensils,    1.04f, false};
        case V::Shirt:          return {g_fontLucide,  icons::lucide::kShirt,       1.04f, false};
        case V::Trophy:         return {g_fontLucide,  icons::lucide::kTrophy,      1.04f, false};
        case V::Eye:            return {g_fontLucide,  icons::lucide::kEye,         1.04f, false};
        case V::Users:          return {g_fontLucide,  icons::lucide::kUsers,       1.04f, false};
        case V::Package:        return {g_fontLucide,  icons::lucide::kPackage,     1.04f, false};
        case V::Tag:            return {g_fontLucide,  icons::lucide::kTag,         1.04f, false};
        case V::Sparkles:       return {g_fontLucide,  icons::lucide::kSparkles,    1.04f, false};
        case V::Store:          return {g_fontLucide,  icons::lucide::kStore,       1.04f, false};
        case V::Scissors:       return {g_fontLucide,  icons::lucide::kScissors,    1.04f, false};
        case V::Ship:           return {g_fontLucide,  icons::lucide::kShip,        1.04f, false};
        case V::Hamburger:      return {g_fontLucide,  icons::lucide::kHamburger,   1.04f, false};
        case V::Tractor:        return {g_fontLucide,  icons::lucide::kTractor,     1.04f, false};
        case V::Drumstick:      return {g_fontLucide,  icons::lucide::kDrumstick,   1.04f, false};
        case V::House:          return {g_fontLucide,  icons::lucide::kHouse,       1.04f, false};
        case V::Siren:          return {g_fontLucide,  icons::lucide::kSiren,       1.04f, false};
        case V::Swords:         return {g_fontLucide,  icons::lucide::kSwords,      1.04f, false};
        case V::Banknote:       return {g_fontLucide,  icons::lucide::kBanknote,    1.04f, false};
        case V::Hospital:       return {g_fontLucide,  icons::lucide::kHospital,    1.04f, false};
        case V::Dices:          return {g_fontLucide,  icons::lucide::kDices,       1.04f, false};
        case V::Pizza:          return {g_fontLucide,  icons::lucide::kPizza,       1.04f, false};
        case V::Flag:           return {g_fontLucide,  icons::lucide::kFlag,        1.04f, false};
        case V::Save:           return {g_fontLucide,  icons::lucide::kSave,        1.04f, false};
        case V::PenTool:        return {g_fontLucide,  icons::lucide::kPenTool,     1.04f, false};
        case V::MapPin:         return {g_fontLucide,  icons::lucide::kMapPin,      1.06f, false};
        case V::Music:          return {g_fontLucide,  icons::lucide::kMusic,       1.04f, false};
        case V::Martini:        return {g_fontLucide,  icons::lucide::kMartini,     1.04f, false};
        case V::Truck:          return {g_fontLucide,  icons::lucide::kTruck,       1.04f, false};
        case V::Dumbbell:       return {g_fontLucide,  icons::lucide::kDumbbell,    1.04f, false};
        case V::SprayCan:       return {g_fontLucide,  icons::lucide::kSprayCan,    1.04f, false};
        case V::Skull:          return {g_fontLucide,  icons::lucide::kSkull,       1.04f, false};
        case V::HelpCircle:     return {g_fontLucide,  icons::lucide::kHelpCircle,  1.06f, false};
        case V::DoorOpen:       return {g_fontLucide,  icons::lucide::kDoorOpen,    1.04f, false};
        case V::Building:       return {g_fontLucide,  icons::lucide::kBuilding,    1.04f, false};
        case V::Hotel:          return {g_fontLucide,  icons::lucide::kHotel,       1.04f, false};
        case V::Landmark:       return {g_fontLucide,  icons::lucide::kLandmark,    1.04f, false};
        case V::Ticket:         return {g_fontLucide,  icons::lucide::kTicket,      1.04f, false};
        case V::Motorbike:      return {g_fontLucide,  icons::lucide::kMotorbike,   1.06f, false};
        case V::Glasses:        return {g_fontLucide,  icons::lucide::kGlasses,     1.06f, false};
        case V::CarFront:       return {g_fontLucide,  icons::lucide::kCarFront,    1.04f, false};
        case V::Mic:            return {g_fontLucide,  icons::lucide::kMic,         1.04f, false};
        case V::Headphones:     return {g_fontLucide,  icons::lucide::kHeadphones,  1.04f, false};
        case V::Bomb:           return {g_fontLucide,  icons::lucide::kBomb,        1.04f, false};
        case V::Crown:          return {g_fontLucide,  icons::lucide::kCrown,       1.04f, false};
        case V::Leaf:           return {g_fontLucide,  icons::lucide::kLeaf,        1.04f, false};
        case V::Briefcase:      return {g_fontLucide,  icons::lucide::kBriefcase,   1.04f, false};
        case V::Spade:          return {g_fontLucide,  icons::lucide::kSpade,       1.04f, false};
        case V::Bot:            return {g_fontLucide,  icons::lucide::kBot,         1.04f, false};
        case V::Target:         return {g_fontLucide,  icons::lucide::kTarget,      1.04f, false};
        case V::Fuel:           return {g_fontLucide,  icons::lucide::kFuel,        1.04f, false};
        case V::Shell:          return {g_fontLucide,  icons::lucide::kShell,       1.04f, false};
        case V::Magnet:         return {g_fontLucide,  icons::lucide::kMagnet,      1.04f, false};
        case V::ChevronsUp:     return {g_fontLucide,  icons::lucide::kChevronsUp,  1.06f, false};
        case V::Brush:          return {g_fontLucide,  icons::lucide::kBrush,       1.04f, false};
        default:                return {};
    }
}

void DrawVectorIconImpl(ImDrawList* dl, uint8_t iconId, float cx, float cy, float sz, ImU32 col) {
    if (!dl || sz <= 1.0f || (col >> 24) == 0) return;
    ResolvedIconGlyph g = ResolveIconGlyph(iconId);
    if (!g.font || !g.glyph || !g.glyph[0]) return;
    const float px  = std::max(8.0f, sz * g.scale);
    ImVec2      tsz = g.font->CalcTextSizeA(px, FLT_MAX, 0.0f, g.glyph);
    dl->AddText(g.font, px, ImVec2(cx - tsz.x * 0.5f, cy - tsz.y * 0.5f), col, g.glyph);
}

// Translates a HintBar pill's icon & key label dynamically to match active input device (KB+M / Xbox / PS4-5)
void ResolveDynamicHintDisplay(int32_t actionId, uint8_t inIcon, const std::string& inKeyText,
                               uint8_t& outIcon, std::string& outKeyText)
{
    outIcon    = inIcon;
    outKeyText = inKeyText;
    const auto dev = modbus::GetActiveInputDevice();
    if (dev == modbus::InputDeviceMode::KeyboardMouse) return;

    const bool isPs = (dev == modbus::InputDeviceMode::PlayStation);
    using V = modbus::VectorIcon;

    switch (actionId) {
        case modbus::HINT_ACCEPT:
            outIcon    = static_cast<uint8_t>(isPs ? V::PsCross : V::XboxA);
            outKeyText.clear();
            return;
        case modbus::HINT_BACK:
            outIcon    = static_cast<uint8_t>(isPs ? V::PsCircle : V::XboxB);
            outKeyText.clear();
            return;
        case modbus::HINT_PREV_TAB:
            outIcon    = static_cast<uint8_t>(isPs ? V::PsL1 : V::XboxLB);
            outKeyText.clear();
            return;
        case modbus::HINT_NEXT_TAB:
            outIcon    = static_cast<uint8_t>(isPs ? V::PsR1 : V::XboxRB);
            outKeyText.clear();
            return;
        case modbus::HINT_LEFT:
        case modbus::HINT_RIGHT:
            outIcon    = static_cast<uint8_t>(V::PadDPadLR);
            outKeyText.clear();
            return;
        case modbus::HINT_UP:
        case modbus::HINT_DOWN:
            outIcon    = static_cast<uint8_t>(V::PadDPadUD);
            outKeyText.clear();
            return;
        case modbus::HINT_DELETE:
            outIcon    = static_cast<uint8_t>(isPs ? V::PsSquare : V::XboxX);
            outKeyText.clear();
            return;
        case modbus::HINT_RESET_CAM:
            outIcon    = static_cast<uint8_t>(V::PadR3);
            outKeyText.clear();
            return;
        case modbus::HINT_ZOOM_IN:
            outIcon    = static_cast<uint8_t>(isPs ? V::PsR2 : V::XboxRT);
            outKeyText.clear();
            return;
        case modbus::HINT_ZOOM_OUT:
            outIcon    = static_cast<uint8_t>(isPs ? V::PsL2 : V::XboxLT);
            outKeyText.clear();
            return;
        default:
            break;
    }

    // Fallback icon-based mapping for HINT_NONE pills (camera drag/zoom, up/down, left/right)
    switch (static_cast<V>(inIcon)) {
        case V::MouseDrag:
            outIcon    = static_cast<uint8_t>(V::PadRS);
            outKeyText.clear();
            break;
        case V::MouseWheel:
            outIcon    = static_cast<uint8_t>(isPs ? V::PsL2 : V::XboxLT);
            outKeyText = isPs ? "L2/R2" : "LT/RT";
            break;
        case V::ArrowLeftRight:
            outIcon    = static_cast<uint8_t>(V::PadDPadLR);
            outKeyText.clear();
            break;
        case V::ArrowUpDown:
            outIcon    = static_cast<uint8_t>(V::PadDPadUD);
            outKeyText.clear();
            break;
        default:
            break;
    }
}

float MeasureKeyCapWidth(const char* keyLabelUtf8, uint8_t iconId, float hPx) {
    ImFont* font = GetFontForRole(static_cast<uint8_t>(modbus::FontRole::Bold));
    const float fontPx = std::max(10.0f, hPx * 0.62f);
    const bool hasIcon = (iconId != static_cast<uint8_t>(modbus::VectorIcon::None) &&
                          iconId != static_cast<uint8_t>(modbus::VectorIcon::KeyPill));
    const bool hasText = (keyLabelUtf8 && keyLabelUtf8[0] != '\0');
    if (hasIcon && !hasText && ResolveIconGlyph(iconId).isPromptBadge) {
        return std::max(hPx * 1.05f, hPx * 1.12f);
    }
    float padX = std::max(5.0f, hPx * 0.30f);
    float w = padX * 2.0f;
    if (hasIcon) w += hPx * 0.76f;
    if (hasIcon && hasText) w += 4.0f;
    if (hasText && font) w += MeasurePlainWidth(font, fontPx, keyLabelUtf8);
    return std::max(hPx * 1.05f, w);
}

void DrawKeyCapImpl(ImDrawList* dl, const char* keyLabelUtf8, uint8_t iconId,
                    float x, float y, float hPx, ImU32 bgCol, ImU32 bdrCol, ImU32 txtCol)
{
    if (!dl || hPx <= 2.0f) return;
    ImFont* font = GetFontForRole(static_cast<uint8_t>(modbus::FontRole::Bold));
    const float fontPx = std::max(10.0f, hPx * 0.62f);
    const bool hasIcon = (iconId != static_cast<uint8_t>(modbus::VectorIcon::None) &&
                          iconId != static_cast<uint8_t>(modbus::VectorIcon::KeyPill));
    const bool hasText = (keyLabelUtf8 && keyLabelUtf8[0] != '\0');
    const float totalW = MeasureKeyCapWidth(keyLabelUtf8, iconId, hPx);

    // PromptFont controller/mouse icons already carry their own silhouette -> render cleanly with theme-adaptive contrast!
    if (hasIcon && !hasText && ResolveIconGlyph(iconId).isPromptBadge) {
        const uint8_t a = static_cast<uint8_t>((txtCol >> IM_COL32_A_SHIFT) & 0xFFu);
        ImU32 iconCol = txtCol;
        if (const auto* bus = modbus::GetBus(); bus && bus->theme.bgBody != 0u) {
            if (IsColorLightRgba(bus->theme.bgBody)) {
                iconCol = IM_COL32(20, 22, 28, a);
            } else {
                iconCol = PackImColWithAlpha(bus->theme.textSelected != 0u ? bus->theme.textSelected : 0xF5F5FAFFu, a);
            }
        } else {
            iconCol = IM_COL32(246, 246, 252, a);
        }
        DrawVectorIconImpl(dl, iconId, x + totalW * 0.5f, y + hPx * 0.5f, hPx * 0.98f, iconCol);
        return;
    }

    const float rnd    = std::min(5.0f, hPx * 0.26f);

    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + totalW, y + hPx), bgCol, rnd);
    if ((bdrCol >> 24) > 0) {
        dl->AddRect(ImVec2(x, y), ImVec2(x + totalW, y + hPx), bdrCol, rnd, 0, 1.0f);
    }

    float contentW = 0.0f;
    const float iconSz = hPx * 0.68f;
    if (hasIcon) contentW += iconSz;
    if (hasIcon && hasText) contentW += 4.0f;
    if (hasText && font) contentW += MeasurePlainWidth(font, fontPx, keyLabelUtf8);

    float cx = x + (totalW - contentW) * 0.5f;
    if (hasIcon) {
        DrawVectorIconImpl(dl, iconId, cx + iconSz * 0.5f, y + hPx * 0.5f, iconSz, txtCol);
        cx += iconSz + 4.0f;
    }
    if (hasText && font) {
        ImVec2 tsz = font->CalcTextSizeA(fontPx, FLT_MAX, 0.0f, keyLabelUtf8);
        dl->AddText(font, fontPx, ImVec2(cx, y + (hPx - tsz.y) * 0.5f), txtCol, keyLabelUtf8);
    }
}

// ============================================================================
// GTA V-Style Clickable Bottom Control Hint Bar & Custom Help Toasts
// ============================================================================
void RenderHintBarAndCaptureClicks(ImDrawList* dl, float sw, float sh) {
    if (!dl || g_curHints.empty()) return;

    float sxScale = 1.0f, sy = 1.0f, dsw = sw, dsh = sh;
    float uiScale = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
    integrations::widescreen::GetScreenScales(dsw, dsh, sxScale, sy, uiScale);

    ImFont* font = GetFontForRole(static_cast<uint8_t>(modbus::FontRole::Regular));
    if (!font) return;

    const float pillH   = std::clamp(22.0f * sy * 0.55f, 22.0f, 34.0f);
    const float fontPx  = std::clamp(pillH * 0.56f, 12.0f, 18.0f);
    const float keyH    = pillH * 0.72f;
    const float padX    = 8.0f;
    const float gapPill = 7.0f;
    const float marginX = 18.0f * sxScale;
    const float marginY = 12.0f * sy;

    struct PillLayout {
        int32_t     actionId;
        uint8_t     iconId;
        std::string keyText;
        std::string label;
        float       w;
        float       keyW;
    };
    std::vector<PillLayout> pills;
    pills.reserve(g_curHints.size());

    float totalW = 0.0f;
    for (const auto& h : g_curHints) {
        uint8_t     effIcon = h.iconId;
        std::string effKey  = h.keyText;
        ResolveDynamicHintDisplay(h.actionId, h.iconId, h.keyText, effIcon, effKey);
        float kw = MeasureKeyCapWidth(effKey.c_str(), effIcon, keyH);
        float lw = h.label.empty() ? 0.0f : MeasurePlainWidth(font, fontPx, h.label);
        float pw = padX + kw + (lw > 0.0f ? (6.5f + lw) : 0.0f) + padX;
        pills.push_back({h.actionId, effIcon, std::move(effKey), h.label, pw, kw});
        totalW += pw;
    }
    if (!pills.empty()) totalW += gapPill * static_cast<float>(pills.size() - 1);

    float startX = std::max(marginX, sw - marginX - totalW);
    float y0     = sh - marginY - pillH;
    // Register entire hint bar as interactive UI so clicking pills never triggers 3D camera drag!
    g_curMenuRects.push_back({startX - 4.0f, y0 - 4.0f, totalW + 8.0f, pillH + 8.0f});

    const auto* bus = modbus::GetBus();
    const bool  hasTheme = (bus && bus->theme.bgBody != 0u);
    static const decltype(bus->theme) kEmptyHintTheme{};
    const auto& bt       = hasTheme ? bus->theme : kEmptyHintTheme;
    const float pillRnd  = hasTheme ? std::clamp(bt.roundingPx, 0.0f, 8.0f) : 5.0f;
    const bool  showBdr  = !hasTheme || (bt.showBorders != 0);

    const ImU32 baseBg   = hasTheme ? PackImColWithAlpha(bt.bgFooter, static_cast<uint8_t>(std::clamp<int>(AlphaOf(bt.bgFooter) + 12, 170, 232)))
                                    : IM_COL32(10, 11, 15, 206);
    const ImU32 hovBg    = hasTheme ? PackImColWithAlpha(bt.bgHeaderRight != 0u ? bt.bgHeaderRight : bt.selectFill, 235)
                                    : IM_COL32(36, 38, 46, 232);
    const ImU32 baseBdr  = hasTheme ? PackImColWithAlpha(bt.borderSubtle, AlphaOf(bt.borderSubtle))
                                    : IM_COL32(180, 182, 192, 108);
    const ImU32 hovBdr   = hasTheme ? PackImColWithAlpha(bt.accentStrip, 225)
                                    : IM_COL32(235, 235, 242, 215);
    const ImU32 baseTxt  = hasTheme ? PackImColWithAlpha(bt.textNormal, 248)
                                    : IM_COL32(222, 224, 230, 248);
    const ImU32 hovTxt   = hasTheme ? PackImColWithAlpha(bt.textSelected, 255)
                                    : IM_COL32(255, 255, 255, 255);
    const ImU32 capBg    = hasTheme ? PackImColWithAlpha(bt.textNormal, 218)
                                    : IM_COL32(225, 228, 236, 215);
    const ImU32 capBgHov = hasTheme ? PackImColWithAlpha(bt.accentStrip, 242)
                                    : IM_COL32(245, 245, 250, 238);
    const ImU32 capBdr   = hasTheme ? PackImColWithAlpha(bt.textSelected, 195)
                                    : IM_COL32(255, 255, 255, 190);
    const ImU32 capTxt   = hasTheme ? PackImColWithAlpha(bt.bgHeader, 255)
                                    : IM_COL32(12, 13, 18, 255);

    float curX = startX;
    for (const auto& p : pills) {
        RectF r{curX, y0, p.w, pillH};
        bool hovered = r.Contains(g_mouseX, g_mouseY);

        ImU32 bgCol  = hovered ? hovBg  : baseBg;
        ImU32 bdrCol = hovered ? hovBdr : baseBdr;
        ImU32 txtCol = hovered ? hovTxt : baseTxt;

        const float hintBdrThk = hasTheme ? std::clamp(bt.borderWidthPx, 1.0f, 3.0f) : 1.0f;
        dl->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.x + r.w, r.y + r.h), bgCol, pillRnd);
        if (showBdr || hovered) {
            dl->AddRect(ImVec2(r.x, r.y), ImVec2(r.x + r.w, r.y + r.h), bdrCol, pillRnd, 0, hintBdrThk);
        }

        float ky = r.y + (r.h - keyH) * 0.5f;
        DrawKeyCapImpl(dl, p.keyText.c_str(), p.iconId, r.x + padX, ky, keyH,
                       hovered ? capBgHov : capBg, capBdr, capTxt);

        if (!p.label.empty()) {
            ImVec2 tsz = font->CalcTextSizeA(fontPx, FLT_MAX, 0.0f, p.label.c_str());
            dl->AddText(font, fontPx, ImVec2(r.x + padX + p.keyW + 6.5f, r.y + (r.h - tsz.y) * 0.5f),
                        txtCol, p.label.c_str());
        }

        if (hovered && g_lmbJustPressed && p.actionId != modbus::HINT_NONE) {
            g_clickedHints.push_back(p.actionId);
        }
        curX += p.w + gapPill;
    }
}

// Draws a smoothly rounded rectangle with bilinear 4-corner gradient (zero sharp corner bleed!)
void AddRoundedGradientRect(ImDrawList* dl, float x, float y, float w, float h,
                            ImU32 colTL, ImU32 colTR, ImU32 colBR, ImU32 colBL,
                            float rounding, ImDrawFlags flags = 0)
{
    if (!dl || w <= 0.0f || h <= 0.0f) return;
    if (rounding <= 0.25f) {
        dl->AddRectFilledMultiColor(ImVec2(x, y), ImVec2(x + w, y + h), colTL, colTR, colBR, colBL);
        return;
    }
    const int vtxStart = dl->VtxBuffer.Size;
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), IM_COL32_WHITE, rounding, flags);
    const int vtxEnd = dl->VtxBuffer.Size;
    auto unpack = [](ImU32 c, float out[4]) {
        out[0] = static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFFu);
        out[1] = static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFFu);
        out[2] = static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFFu);
        out[3] = static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFFu);
    };
    float cTL[4], cTR[4], cBR[4], cBL[4];
    unpack(colTL, cTL); unpack(colTR, cTR); unpack(colBR, cBR); unpack(colBL, cBL);
    const float invW = 1.0f / std::max(1.0f, w);
    const float invH = 1.0f / std::max(1.0f, h);
    for (int i = vtxStart; i < vtxEnd; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        float u = std::clamp((v.pos.x - x) * invW, 0.0f, 1.0f);
        float t = std::clamp((v.pos.y - y) * invH, 0.0f, 1.0f);
        float ch[4];
        for (int k = 0; k < 4; ++k) {
            float top = cTL[k] + (cTR[k] - cTL[k]) * u;
            float bot = cBL[k] + (cBR[k] - cBL[k]) * u;
            ch[k] = std::clamp(top + (bot - top) * t, 0.0f, 255.0f);
        }
        v.col = IM_COL32(static_cast<int>(ch[0]), static_cast<int>(ch[1]),
                         static_cast<int>(ch[2]), static_cast<int>(ch[3]));
    }
}

void RenderCustomHelpToast(ImDrawList* dl, float sw, float sh) {
    if (!dl || g_customToast.body.empty()) return;
    const uint32_t now = GetTickCount();
    const uint32_t elapsed = now - g_customToast.startMs;
    if (elapsed >= g_customToast.durationMs) {
        g_customToast.body.clear();
        return;
    }

    float alpha = 1.0f;
    if (elapsed < 160u) {
        alpha = static_cast<float>(elapsed) / 160.0f;
    } else if (elapsed > g_customToast.durationMs - 380u) {
        alpha = static_cast<float>(g_customToast.durationMs - elapsed) / 380.0f;
    }
    alpha = std::clamp(alpha, 0.0f, 1.0f);
    if (alpha <= 0.01f) return;

    float dsw = sw, dsh = sh, sx = 1.0f, sy = 1.0f;
    float uiScale = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
    integrations::widescreen::GetScreenScales(dsw, dsh, sx, sy, uiScale);

    ImFont* fTitle = GetFontForRole(static_cast<uint8_t>(modbus::FontRole::Bold));
    ImFont* fBody  = GetFontForRole(static_cast<uint8_t>(modbus::FontRole::Regular));
    if (!fBody) return;

    const float pw       = std::clamp(212.0f * sx, 250.0f, 430.0f);
    const float accentW  = 3.5f;
    const float padX     = 11.0f;
    const float padY     = 8.0f;
    const float hdrH     = g_customToast.title.empty() ? 0.0f : std::clamp(14.5f * sy, 22.0f, 34.0f);
    const float titlePx  = std::clamp(hdrH * 0.56f, 12.0f, 18.0f);
    const float bodyPx   = std::clamp(13.5f * sy * 0.55f, 13.0f, 19.0f);
    const float textW    = pw - accentW - padX * 2.0f;

    std::vector<std::string> lines;
    WrapRichLines(fBody, bodyPx, textW, g_customToast.body, lines);
    const float lineStep = bodyPx * 1.28f;
    const float boxH     = hdrH + padY * 2.0f + static_cast<float>(lines.size()) * lineStep;

    const float px = 20.0f * sx;
    const float py = 22.0f * sy;

    const auto* bus      = modbus::GetBus();
    const bool  hasTheme = (bus && bus->theme.bgBody != 0u);
    static const decltype(bus->theme) kEmptyToastTheme{};
    const auto& bt       = hasTheme ? bus->theme : kEmptyToastTheme;
    const float rnd      = hasTheme ? std::clamp(bt.roundingPx, 0.0f, 10.0f) : 5.0f;
    const bool  showBdr  = !hasTheme || (bt.showBorders != 0);

    auto scaleA = [alpha](uint8_t baseA) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<float>(baseA) * alpha, 0.0f, 255.0f));
    };

    uint32_t accentRaw = hasTheme ? bt.accentStrip : 0xEEF0F5FFu;
    if (g_customToast.tone == 1)      accentRaw = hasTheme ? bt.textSuccess : 0x60E676FFu;
    else if (g_customToast.tone == 2) accentRaw = hasTheme ? bt.textWarning : 0xF5D056FFu;
    else if (g_customToast.tone == 3) accentRaw = hasTheme ? bt.textDanger  : 0xEE5656FFu;

    const ImU32 accentCol = PackImColWithAlpha(accentRaw, scaleA(255));
    const ImU32 bgTop     = hasTheme ? PackImColWithAlpha(bt.bgBody, scaleA(AlphaOf(bt.bgBody)))
                                     : IM_COL32(10, 11, 15, scaleA(216));
    const ImU32 bgBot     = hasTheme ? PackImColWithAlpha(bt.bgBodyBottom != 0u ? bt.bgBodyBottom : bt.bgBody, scaleA(AlphaOf(bt.bgBody)))
                                     : bgTop;
    const ImU32 hdrL      = hasTheme ? PackImColWithAlpha(bt.bgHeader, scaleA(AlphaOf(bt.bgHeader)))
                                     : IM_COL32(6, 7, 10, scaleA(240));
    const ImU32 hdrR      = hasTheme ? PackImColWithAlpha(bt.bgHeaderRight != 0u ? bt.bgHeaderRight : bt.bgHeader, scaleA(AlphaOf(bt.bgHeader)))
                                     : hdrL;
    const ImU32 bdrCol    = hasTheme ? PackImColWithAlpha(bt.borderSubtle, scaleA(AlphaOf(bt.borderSubtle)))
                                     : IM_COL32(185, 188, 196, scaleA(128));
    const ImU32 divCol    = hasTheme ? PackImColWithAlpha(bt.divider, scaleA(AlphaOf(bt.divider)))
                                     : IM_COL32(175, 178, 186, scaleA(95));
    const ImU32 txtCol    = hasTheme ? PackImColWithAlpha(bt.textSelected, scaleA(255))
                                     : IM_COL32(246, 246, 250, scaleA(255));

    if (hasTheme && bt.glassStyle >= 1) {
        AddRoundedGradientRect(dl, px, py, pw, boxH, bgTop, bgTop, bgBot, bgBot, rnd);
        if (bt.glassStyle >= 2) {
            const float sheenH = std::min(boxH * 0.42f, 52.0f);
            AddRoundedGradientRect(dl, px, py, pw, sheenH,
                                   IM_COL32(255, 255, 255, scaleA(24)), IM_COL32(255, 255, 255, scaleA(20)),
                                   IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 0),
                                   rnd, ImDrawFlags_RoundCornersTop);
        }
    } else {
        dl->AddRectFilled(ImVec2(px, py), ImVec2(px + pw, py + boxH), bgTop, rnd);
    }

    if (hdrH > 0.0f) {
        if (hasTheme && bt.headerGradient >= 1) {
            AddRoundedGradientRect(dl, px + accentW, py, pw - accentW, hdrH,
                                   hdrL, hdrR, hdrR, hdrL, rnd, ImDrawFlags_RoundCornersTopRight);
        } else {
            dl->AddRectFilled(ImVec2(px + accentW, py), ImVec2(px + pw, py + hdrH), hdrL, rnd, ImDrawFlags_RoundCornersTopRight);
        }
        dl->AddLine(ImVec2(px + accentW, py + hdrH), ImVec2(px + pw - 1.0f, py + hdrH), divCol, 1.0f);
        DrawRichSingleLine(dl, fTitle ? fTitle : fBody, titlePx,
                           px + accentW + padX, py + (hdrH - titlePx) * 0.48f,
                           textW, g_customToast.title, 1, accentCol, true);
    }
    dl->AddRectFilled(ImVec2(px, py), ImVec2(px + accentW, py + boxH), accentCol, rnd, ImDrawFlags_RoundCornersLeft);
    if (showBdr) {
        const float toastBdrThk = hasTheme ? std::clamp(bt.borderWidthPx, 1.0f, 3.0f) : 1.0f;
        dl->AddRect(ImVec2(px, py), ImVec2(px + pw, py + boxH), bdrCol, rnd, 0, toastBdrThk);
    }

    float ty = py + hdrH + padY;
    for (const auto& ln : lines) {
        DrawRichSingleLine(dl, fBody, bodyPx, px + accentW + padX, ty, textW, ln, 1, txtCol, true);
        ty += lineStep;
    }
}

void RenderVectorCursor(ImDrawList* dl, float mx, float my) {
    if (!dl) return;
    const auto* bus = modbus::GetBus();
    const bool  hasTheme = (bus && bus->theme.textSelected != 0u);
    const ImU32 fillCol  = hasTheme ? PackImColWithAlpha(bus->theme.textSelected, 250) : IM_COL32(252, 252, 255, 250);
    const ImU32 edgeCol  = hasTheme ? PackImColWithAlpha(bus->theme.bgHeader, 240)     : IM_COL32(15, 16, 22, 240);
    const float s = 17.0f;
    ImVec2 ptsShadow[4] = {
        ImVec2(mx + 1.2f, my + 1.2f),
        ImVec2(mx + s * 0.72f + 1.2f, my + s * 0.56f + 1.2f),
        ImVec2(mx + s * 0.34f + 1.2f, my + s * 0.62f + 1.2f),
        ImVec2(mx + s * 0.16f + 1.2f, my + s * 0.96f + 1.2f)
    };
    ImVec2 ptsFill[4] = {
        ImVec2(mx, my),
        ImVec2(mx + s * 0.72f, my + s * 0.56f),
        ImVec2(mx + s * 0.34f, my + s * 0.62f),
        ImVec2(mx + s * 0.16f, my + s * 0.96f)
    };
    dl->AddConvexPolyFilled(ptsShadow, 4, IM_COL32(0, 0, 0, 195));
    dl->AddConvexPolyFilled(ptsFill, 4, fillCol);
    dl->AddPolyline(ptsFill, 4, edgeCol, ImDrawFlags_Closed, 1.3f);
}

// ============================================================================
// C-ABI ImGuiApi Implementation Functions
// ============================================================================
void __cdecl ApiSetLayer(int32_t zLayer) {
    if (!g_hooksInstalled) EnsureAttached();
    g_curLayer = zLayer;
}

void __cdecl ApiDrawRect(float x, float y, float w, float h, uint32_t rgba, float rounding) {
    if (!g_hooksInstalled) EnsureAttached();
    if (w <= 0.0f || h <= 0.0f || AlphaOf(rgba) == 0) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::Rect;
    c.x = x; c.y = y; c.w = w; c.h = h; c.c0 = rgba; c.rounding = rounding;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiDrawRectGradient(float x, float y, float w, float h,
                                 uint32_t cTL, uint32_t cTR, uint32_t cBR, uint32_t cBL) {
    if (w <= 0.0f || h <= 0.0f) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::RectGrad;
    c.x = x; c.y = y; c.w = w; c.h = h; c.c0 = cTL; c.c1 = cTR; c.c2 = cBR; c.c3 = cBL;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiDrawBorder(float x, float y, float w, float h, float thickness, uint32_t rgba, float rounding) {
    if (w <= 0.0f || h <= 0.0f || AlphaOf(rgba) == 0) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::Border;
    c.x = x; c.y = y; c.w = w; c.h = h; c.thickness = std::max(0.75f, thickness);
    c.c0 = rgba; c.rounding = rounding;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiDrawLine(float x1, float y1, float x2, float y2, float thickness, uint32_t rgba) {
    if (AlphaOf(rgba) == 0) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::Line;
    c.x = x1; c.y = y1; c.w = x2; c.h = y2; c.thickness = std::max(0.75f, thickness); c.c0 = rgba;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiDrawText(float x, float y, float maxW, const char* utf8,
                         uint8_t role, float fontPx, uint8_t align, uint32_t rgba, bool shadow) {
    if (!utf8 || !utf8[0] || AlphaOf(rgba) == 0) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::Text;
    c.x = x; c.y = y; c.w = maxW; c.h = std::max(8.0f, fontPx);
    c.role = role; c.align = align; c.c0 = rgba; c.shadow = shadow;
    c.text = utf8;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiDrawWrappedText(float x, float y, float maxW, const char* utf8,
                                uint8_t role, float fontPx, uint32_t rgba, float lineGapPx) {
    if (!utf8 || !utf8[0] || AlphaOf(rgba) == 0) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::WrappedText;
    c.x = x; c.y = y; c.w = std::max(24.0f, maxW); c.h = std::max(8.0f, fontPx);
    c.a0 = lineGapPx; c.role = role; c.align = 1; c.c0 = rgba;
    c.text = utf8;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiDrawWrappedTextAligned(float x, float y, float maxW, const char* utf8,
                                       uint8_t role, float fontPx, uint8_t align,
                                       uint32_t rgba, float lineGapPx) {
    if (!utf8 || !utf8[0] || AlphaOf(rgba) == 0) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::WrappedText;
    c.x = x; c.y = y; c.w = std::max(24.0f, maxW); c.h = std::max(8.0f, fontPx);
    c.a0 = lineGapPx; c.role = role; c.align = align; c.c0 = rgba;
    c.text = utf8;
    g_cmds.push_back(std::move(c));
}

int __cdecl ApiMeasureWrappedBounds(float maxW, const char* utf8, uint8_t role,
                                    float fontPx, float lineGapPx,
                                    float* outMaxLineW, float* outTotalH)
{
    if (!utf8 || !utf8[0]) {
        if (outMaxLineW) *outMaxLineW = 0.0f;
        if (outTotalH)   *outTotalH   = 0.0f;
        return 0;
    }
    const float px   = std::max(8.0f, fontPx);
    const float step = px * 1.24f + lineGapPx;
    ImFont* font = g_imguiReady ? GetFontForRole(role) : nullptr;
    if (!font) {
        int est = std::max(1, static_cast<int>(std::strlen(utf8) / std::max<size_t>(10, static_cast<size_t>(maxW / (px * 0.56f)))));
        if (outMaxLineW) *outMaxLineW = std::min(maxW, static_cast<float>(std::strlen(utf8)) * px * 0.56f);
        if (outTotalH)   *outTotalH   = static_cast<float>(est) * step;
        return est;
    }
    std::vector<std::string> lines;
    WrapRichLines(font, px, std::max(24.0f, maxW), utf8, lines);
    float widest = 0.0f;
    for (const auto& ln : lines) {
        float lw = MeasureRichWidth(font, px, ln);
        if (lw > widest) widest = lw;
    }
    int n = std::max(1, static_cast<int>(lines.size()));
    if (outMaxLineW) *outMaxLineW = std::min(maxW, widest + 4.0f);
    if (outTotalH)   *outTotalH   = (n == 1) ? (px * 1.22f) : (static_cast<float>(n - 1) * step + px * 1.22f);
    return n;
}

const char* __cdecl ApiTranslateText(const char* engKey, const char* rusFallback, const char* engFallback) {
    if (g_activePackIdx >= 0 && g_activePackIdx < static_cast<int>(g_langPacks.size())) {
        const auto& dict = g_langPacks[g_activePackIdx].strings;
        if (!dict.empty() && engKey && engKey[0]) {
            auto it = dict.find(engKey);
            if (it != dict.end() && !it->second.empty()) {
                return it->second.c_str();
            }
        }
    }
    if (g_resolvedLang == "ru") {
        return (rusFallback && rusFallback[0]) ? rusFallback : (engFallback ? engFallback : "");
    }
    return (engFallback && engFallback[0]) ? engFallback : (rusFallback ? rusFallback : "");
}

int __cdecl ApiGetLanguageCount() {
    return static_cast<int>(g_langPacks.size());
}

bool __cdecl ApiGetLanguageInfo(int idx, char* outCode, int codeCap, char* outNameUtf8, int nameCap) {
    if (idx < 0 || idx >= static_cast<int>(g_langPacks.size())) return false;
    const auto& lp = g_langPacks[idx];
    if (outCode && codeCap > 0) {
        std::strncpy(outCode, lp.code.c_str(), static_cast<size_t>(codeCap - 1));
        outCode[codeCap - 1] = '\0';
    }
    if (outNameUtf8 && nameCap > 0) {
        std::string name = lp.displayName;
        if (lp.code == "auto") {
            name = ApiTranslateText("Auto (Game Language)",
                                    "\xD0\x90\xD0\xB2\xD1\x82\xD0\xBE (\xD1\x8F\xD0\xB7\xD1\x8B\xD0\xBA \xD0\xB8\xD0\xB3\xD1\x80\xD1\x8B)",
                                    "Auto (Game Language)");
        }
        std::strncpy(outNameUtf8, name.c_str(), static_cast<size_t>(nameCap - 1));
        outNameUtf8[nameCap - 1] = '\0';
    }
    return true;
}

const char* __cdecl ApiGetActiveLanguageCode() {
    return g_resolvedLang.c_str();
}

const char* __cdecl ApiGetConfiguredLanguageCode() {
    return g_configuredLang.c_str();
}

void __cdecl ApiSetLanguageCode(const char* code, bool persistIni) {
    g_configuredLang = NormalizeLangCode(code);
    // Rescan lang/ folder so newly dropped lang/*.ini files appear immediately!
    ScanLanguageFiles();
    SyncLanguageWithGame(true);
    if (persistIni && !g_iniPath.empty()) {
        WritePrivateProfileStringA("General", "Language", g_configuredLang.c_str(), g_iniPath.c_str());
    }
    modlog::Info("[ImGuiHost] Language switched to configured='%s' (resolved='%s').",
                 g_configuredLang.c_str(), g_resolvedLang.c_str());
}

int __cdecl ApiGetFontCount() {
    return static_cast<int>(g_fonts.size());
}

bool __cdecl ApiGetFontInfo(int idx, char* outId, int idCap, char* outNameUtf8, int nameCap) {
    if (idx < 0 || idx >= static_cast<int>(g_fonts.size())) return false;
    const auto& fc = g_fonts[idx];
    if (outId && idCap > 0) {
        std::strncpy(outId, fc.id.c_str(), static_cast<size_t>(idCap - 1));
        outId[idCap - 1] = '\0';
    }
    if (outNameUtf8 && nameCap > 0) {
        std::strncpy(outNameUtf8, fc.displayName.c_str(), static_cast<size_t>(nameCap - 1));
        outNameUtf8[nameCap - 1] = '\0';
    }
    return true;
}

const char* __cdecl ApiGetActiveFontId() {
    return g_selectedFontId.c_str();
}

void __cdecl ApiSetFontId(const char* fontId, bool persistIni) {
    g_selectedFontId = NormalizeFontId(fontId);
    ScanAvailableFonts(); // Rescan fonts/ so newly added TTF/OTF files are picked up live!
    g_fontRebuildPending = true;
    if (persistIni && !g_iniPath.empty()) {
        WritePrivateProfileStringA("General", "Font", g_selectedFontId.c_str(), g_iniPath.c_str());
    }
    modlog::Info("[ImGuiHost] Font switched live to '%s'.", g_selectedFontId.c_str());
}

int __cdecl ApiGetGameGxtCount() {
    return static_cast<int>(g_gameGxts.size());
}

bool __cdecl ApiGetGameGxtInfo(int idx, char* outFile, int fileCap, char* outNameUtf8, int nameCap) {
    if (idx < 0 || idx >= static_cast<int>(g_gameGxts.size())) return false;
    const auto& ge = g_gameGxts[idx];
    if (outFile && fileCap > 0) {
        std::strncpy(outFile, ge.fileName.c_str(), static_cast<size_t>(fileCap - 1));
        outFile[fileCap - 1] = '\0';
    }
    if (outNameUtf8 && nameCap > 0) {
        std::strncpy(outNameUtf8, ge.displayName.c_str(), static_cast<size_t>(nameCap - 1));
        outNameUtf8[nameCap - 1] = '\0';
    }
    return true;
}

const char* __cdecl ApiGetActiveGameGxt() {
    return g_activeGxtFile.c_str();
}

void __cdecl ApiSetGameGxt(const char* gxtFile, bool persistIni) {
    if (!gxtFile || !gxtFile[0]) return;
    std::string target = ToLowerAscii(TrimStr(gxtFile));
    int8_t nativeId = -1;
    for (const auto& ge : g_gameGxts) {
        if (ge.fileName == target) {
            nativeId = ge.nativeId;
            break;
        }
    }
    if (nativeId >= 0) {
        g_overrideGxtFile.clear();
        sa::hud_raw::SetPrefsLanguage(nativeId);
    } else {
        g_overrideGxtFile = target;
        sa::hud_raw::SetPrefsLanguage(0);
    }
    g_activeGxtFile = target;
    sa::hud_raw::ReloadGameGxt();
    SyncLanguageWithGame(true);
    if (persistIni && !g_iniPath.empty()) {
        WritePrivateProfileStringA("General", "GameGxt", target.c_str(), g_iniPath.c_str());
    }
    modlog::Info("[ImGuiHost] Switched game GXT to '%s' (nativeId=%d, gxtIsRussian=%d, modLang='%s').",
                 target.c_str(), static_cast<int>(nativeId), g_loadedGxtIsRussian ? 1 : 0, g_resolvedLang.c_str());
}

float __cdecl ApiMeasureTextWidth(const char* utf8, uint8_t role, float fontPx) {
    if (!utf8 || !utf8[0] || !g_imguiReady) return 0.0f;
    ImFont* font = GetFontForRole(role);
    if (!font) return 0.0f;
    std::string decoded = SmartDecodeToUtf8(utf8);
    return MeasureRichWidth(font, std::max(8.0f, fontPx), decoded);
}

int __cdecl ApiMeasureWrappedLines(float maxW, const char* utf8, uint8_t role, float fontPx, float* outHeightPx) {
    if (!utf8 || !utf8[0]) {
        if (outHeightPx) *outHeightPx = 0.0f;
        return 0;
    }
    const float px = std::max(8.0f, fontPx);
    ImFont* font = g_imguiReady ? GetFontForRole(role) : nullptr;
    if (!font) {
        int est = std::max(1, static_cast<int>(std::strlen(utf8) / std::max<size_t>(12, static_cast<size_t>(maxW / (px * 0.55f)))));
        if (outHeightPx) *outHeightPx = static_cast<float>(est) * px * 1.26f;
        return est;
    }
    std::vector<std::string> lines;
    WrapRichLines(font, px, std::max(24.0f, maxW), utf8, lines);
    int n = std::max(1, static_cast<int>(lines.size()));
    if (outHeightPx) *outHeightPx = static_cast<float>(n) * px * 1.26f;
    return n;
}

void __cdecl ApiDrawRwTexture(void* rwTex, float x, float y, float w, float h, uint32_t tintRgba, float rounding) {
    if (!rwTex || w <= 0.0f || h <= 0.0f || AlphaOf(tintRgba) == 0) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::RwTexture;
    c.rwTex = rwTex; c.x = x; c.y = y; c.w = w; c.h = h; c.c0 = tintRgba; c.rounding = rounding;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiDrawArc(float cx, float cy, float rIn, float rOut, float a0, float a1, int steps, uint32_t rgba) {
    if (AlphaOf(rgba) == 0 || steps < 1 || rOut <= rIn) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::Arc;
    c.x = cx; c.y = cy; c.w = rIn; c.h = rOut; c.a0 = a0; c.a1 = a1; c.steps = steps; c.c0 = rgba;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiDrawDisc(float cx, float cy, float r, int steps, uint32_t rgba) {
    if (AlphaOf(rgba) == 0 || r <= 0.5f) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::Disc;
    c.x = cx; c.y = cy; c.w = r; c.steps = std::max(8, steps); c.c0 = rgba;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiDrawTriangle(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t rgba) {
    if (AlphaOf(rgba) == 0) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::Triangle;
    c.x = x0; c.y = y0; c.w = x1; c.h = y1; c.a0 = x2; c.a1 = y2; c.c0 = rgba;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiDrawVectorIcon(uint8_t iconId, float cx, float cy, float sizePx, uint32_t rgba) {
    if (AlphaOf(rgba) == 0 || sizePx <= 1.0f) return;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::VectorIcon;
    c.iconId = iconId; c.x = cx; c.y = cy; c.w = sizePx; c.c0 = rgba;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiDrawKeyCap(const char* keyLabelUtf8, uint8_t iconId, float x, float y, float hPx,
                           uint32_t bgRgba, uint32_t borderRgba, uint32_t textRgba, float* outWidthPx) {
    float w = g_imguiReady ? MeasureKeyCapWidth(keyLabelUtf8, iconId, hPx) : std::max(hPx, 20.0f);
    if (outWidthPx) *outWidthPx = w;
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::KeyCap;
    c.iconId = iconId; c.x = x; c.y = y; c.h = hPx;
    c.c0 = bgRgba; c.c1 = borderRgba; c.c2 = textRgba;
    if (keyLabelUtf8) c.text = keyLabelUtf8;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiPushClipRect(float x, float y, float w, float h) {
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::PushClip;
    c.x = x; c.y = y; c.w = w; c.h = h;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiPopClipRect() {
    DrawCmd c{};
    c.zLayer = g_curLayer; c.seq = g_curSeq++; c.kind = CmdKind::PopClip;
    g_cmds.push_back(std::move(c));
}

void __cdecl ApiRegisterInteractiveRect(float x, float y, float w, float h) {
    if (w > 0.0f && h > 0.0f) {
        g_curMenuRects.push_back({x, y, w, h});
    }
}

void __cdecl ApiRegisterRowRect(int32_t rowIdx, float x, float y, float w, float h) {
    if (w > 0.0f && h > 0.0f) {
        g_curRowRects.push_back({rowIdx, x, y, w, h});
    }
}

bool __cdecl ApiGetHoveredRow(int32_t* outRowIdx, bool* outMouseMoved) {
    if (outRowIdx)     *outRowIdx     = g_hoveredRowFrame;
    if (outMouseMoved) *outMouseMoved = g_mouseMovedFrame;
    return g_hoveredRowFrame >= 0;
}

void __cdecl ApiRequestCursor(bool show) {
    if (show) g_cursorRequested = true;
}

void __cdecl ApiPushHintPill(int32_t actionId, uint8_t iconId, const char* keyTextUtf8, const char* labelUtf8) {
    const std::string kStr = keyTextUtf8 ? keyTextUtf8 : "";
    const std::string lStr = labelUtf8 ? labelUtf8 : "";
    for (auto& existing : g_curHints) {
        bool same = (actionId != modbus::HINT_NONE && existing.actionId == actionId) ||
                    (actionId == modbus::HINT_NONE && existing.actionId == modbus::HINT_NONE &&
                     existing.iconId == iconId && existing.keyText == kStr);
        if (same) {
            existing.iconId  = iconId;
            existing.keyText = kStr;
            existing.label   = lStr;
            return;
        }
    }
    g_curHints.push_back({actionId, iconId, kStr, lStr});
}

bool __cdecl ApiConsumeHintClick(int32_t actionId) {
    for (auto it = g_clickedHints.begin(); it != g_clickedHints.end(); ++it) {
        if (*it == actionId) {
            g_clickedHints.erase(it);
            return true;
        }
    }
    return false;
}

void UpdateMouseSnapshot(float sw, float sh);

void __cdecl ApiGetMouseState(float* outX, float* outY, float* outWheel,
                              bool* outLmbDown, bool* outLmbJustPressed,
                              bool* outRmbDown, bool* outRmbJustPressed,
                              bool* outOverMenu,
                              float* outDragDx, float* outDragDy, bool* outDraggingWorld)
{
    // CRITICAL (ModLoader load-order safety): Capture live DirectInput mouse deltas on the VERY FIRST
    // query of each game frame BEFORE any feature mod (Ammu-Nation, Workshop, Phone) calls ClearPadModalInputs()!
    const uint32_t frame = *reinterpret_cast<const uint32_t*>(0x00B7CB4C);
    if (g_lastInputTickFrame != frame) {
        g_lastInputTickFrame = frame;
        const float sw = static_cast<float>(std::max(640, sa::GetScreenWidth()));
        const float sh = static_cast<float>(std::max(448, sa::GetScreenHeight()));
        UpdateMouseSnapshot(sw, sh);
    }

    if (outX)              *outX              = g_mouseX;
    if (outY)              *outY              = g_mouseY;
    if (outWheel)          *outWheel          = g_wheelFrame;
    if (outLmbDown)        *outLmbDown        = g_lmbDown;
    if (outLmbJustPressed) *outLmbJustPressed = g_lmbJustPressed;
    if (outRmbDown)        *outRmbDown        = g_rmbDown;
    if (outRmbJustPressed) *outRmbJustPressed = g_rmbJustPressed;
    if (outOverMenu)       *outOverMenu       = g_overMenu;
    if (outDragDx)         *outDragDx         = g_dragDx;
    if (outDragDy)         *outDragDy         = g_dragDy;
    if (outDraggingWorld)  *outDraggingWorld  = g_draggingWorld;
}

void __cdecl ApiPushCustomHelpToast(const char* titleUtf8, const char* bodyUtf8,
                                    uint8_t tone, uint32_t durationMs)
{
    if (!bodyUtf8 || !bodyUtf8[0]) return;
    g_customToast.title      = titleUtf8 ? titleUtf8 : "";
    g_customToast.body       = bodyUtf8;
    g_customToast.tone       = tone;
    g_customToast.startMs    = GetTickCount();
    g_customToast.durationMs = std::clamp<uint32_t>(durationMs, 1500u, 12000u);
}

bool __cdecl ApiPopTypedChar(uint32_t* outCodepoint) {
    if (g_typedChars.empty()) return false;
    uint32_t cp = g_typedChars.front();
    g_typedChars.erase(g_typedChars.begin());
    if (outCodepoint) *outCodepoint = cp;
    return true;
}

// ============================================================================
// Live UI Theme Engine (6 Curated Presets + Full Granular Color/Style Swatches)
// Persisted in GTA5UIKit.ini [Theme] and synced live across ALL modules via mod_bus!
// ============================================================================
struct ThemeSwatch {
    const char* nameRus;
    const char* nameEng;
    uint8_t     r, g, b;
    uint8_t     r2, g2, b2; // Secondary gradient tone (used for headers/backgrounds)
};

constexpr ThemeSwatch kHeaderSwatches[] = {
    {"Угольный",        "Dark Slate",      6,   7,  10,   20,  24,  34},
    {"Синий GTA V",     "GTA V Blue",     24,  92, 182,   14,  54, 128},
    {"Глубокий индиго", "Deep Indigo",    28,  36,  96,   18,  62, 124},
    {"Малиновый",       "Crimson",       156,  24,  42,   94,  16,  28},
    {"Изумрудный",      "Emerald",        18, 124,  74,   12,  76,  48},
    {"Золотой",         "Warm Gold",     174, 124,  24,  112,  74,  16},
    {"Неон Вайс",       "Vice Neon",     214,  36, 178,   18, 176, 214},
    {"Бирюзовый",       "Ocean Teal",     14, 126, 154,   12,  76, 108},
    {"Чистый чёрный",   "Pitch Black",     2,   2,   4,   10,  11,  15},
    {"Гроув-Стрит",     "Grove Green",    18, 134,  52,   10,  78,  34},
    {"Кибер жёлтый",    "Cyber Gold",    198, 168,  14,   22, 118, 146},
    {"Закат Майами",    "Miami Sunset",  214,  76,  42,  164,  28, 118},
    {"Королев. фиолет", "Royal Violet",   92,  34, 168,   48,  20, 108},
};

constexpr ThemeSwatch kBgSwatches[] = {
    {"Тёмный графит",   "Charcoal",        8,   8,  10,   16,  18,  25},
    {"Глубокий чёрный", "Pure Black",      4,   4,   6,   10,  10,  14},
    {"Ночной синий",    "Midnight Blue",   9,  15,  30,   18,  32,  58},
    {"Тёплый обсидиан", "Warm Obsidian",  18,  12,  13,   34,  18,  20},
    {"Ночь Вайс-Сити",  "Vice Night",     24,  10,  40,   14,  26,  52},
    {"Серый шифер",     "Slate Gray",     22,  24,  30,   34,  38,  48},
    {"Тёмный Гроув",    "Grove Dark",      9,  20,  13,   14,  34,  20},
    {"Кибер индиго",    "Cyber Ink",      10,  14,  24,   20,  22,  38},
    {"Бордовый мрак",   "Deep Burgundy",  24,  10,  18,   40,  14,  26},
};

constexpr ThemeSwatch kAccentSwatches[] = {
    {"Белый",           "Crisp White",   228, 228, 234,  255, 255, 255},
    {"Синий GTA V",     "GTA V Blue",     54, 154, 252,   88, 188, 255},
    {"Электро циан",    "Electric Cyan",  24, 226, 248,   84, 244, 255},
    {"Гроув зелёный",   "Grove Green",    46, 224,  98,   86, 248, 134},
    {"Янтарное золото", "Sunset Gold",   248, 198,  52,  255, 224,  98},
    {"Алый",            "Crimson Red",   238,  58,  72,  255,  96, 108},
    {"Неон маджента",   "Vice Pink",     255,  54, 198,  255,  98, 224},
    {"Неон фиолет",     "Neon Violet",   178,  96, 255,  208, 142, 255},
    {"Кибер жёлтый",    "Cyber Yellow",  250, 228,  18,  255, 242,  76},
    {"Закатный коралл", "Miami Coral",   255, 114,  76,  255, 148, 106},
    {"Кислотный лайм",  "Acid Lime",     162, 246,  52,  194, 255,  96},
    {"Ледяная мята",    "Ice Mint",       68, 244, 206,  118, 255, 228},
};

constexpr ThemeSwatch kTextSwatches[] = {
    {"Белый",           "Pure White",    212, 214, 220,  255, 255, 255},
    {"Тёплый слоновый", "Warm Ivory",    230, 220, 202,  255, 248, 232},
    {"Холодный лёд",    "Ice White",     202, 224, 244,  240, 250, 255},
    {"Мягкое серебро",  "Soft Silver",   192, 196, 206,  242, 244, 250},
    {"Мятный свет",     "Mint White",    198, 238, 216,  236, 255, 244},
    {"Неон пастель",    "Vice Pastel",   238, 208, 244,  255, 238, 255},
    {"Кибер золото",    "Cyber Cream",   240, 234, 196,  255, 252, 224},
};

constexpr ThemeSwatch kGreenSwatches[] = {
    {"Классич. зелёный","Classic Green", 115, 232, 130, 115, 232, 130},
    {"Гроув изумруд",   "Grove Emerald",  54, 236, 112,  54, 236, 112},
    {"Лайм",            "Lime",          172, 246,  72, 172, 246,  72},
    {"Неон мята",       "Vice Mint",      64, 248, 212,  64, 248, 212},
    {"Электро циан",    "Electric Cyan",  36, 238, 255,  36, 238, 255},
    {"Неон розовый",    "Vice Pink",     255,  96, 214, 255,  96, 214},
};

constexpr ThemeSwatch kYellowSwatches[] = {
    {"Золотой",         "Classic Gold",  246, 212,  92, 246, 212,  92},
    {"Янтарь",          "Amber",         252, 180,  52, 252, 180,  52},
    {"Кибер жёлтый",    "Cyber Yellow",  255, 238,  48, 255, 238,  48},
    {"Закатный оранж",  "Sunset Orange", 255, 138,  62, 255, 138,  62},
    {"Кремовый",        "Cream",         248, 234, 178, 248, 234, 178},
};

constexpr ThemeSwatch kRedSwatches[] = {
    {"Классич. красный","Classic Red",   238,  86,  86, 238,  86,  86},
    {"Коралловый",      "Coral",         255, 108,  92, 255, 108,  92},
    {"Алый",            "Crimson",       232,  46,  68, 232,  46,  68},
    {"Неон маджента",   "Hot Pink",      255,  64, 178, 255,  64, 178},
    {"Огненный",        "Flame Orange",  252, 112,  46, 252, 112,  46},
};

constexpr ThemeSwatch kBlueSwatches[] = {
    {"Небесный",        "Sky Blue",      105, 178, 250, 105, 178, 250},
    {"Синий GTA V",     "GTA Blue",       64, 158, 252,  64, 158, 252},
    {"Электро циан",    "Electric Cyan",  28, 236, 255,  28, 236, 255},
    {"Лавандовый",      "Lavender",      166, 138, 255, 166, 138, 255},
    {"Ледяной",         "Ice Blue",      164, 224, 255, 164, 224, 255},
};

inline uint32_t PackThemeRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (static_cast<uint32_t>(r) << 24) |
           (static_cast<uint32_t>(g) << 16) |
           (static_cast<uint32_t>(b) << 8)  |
           static_cast<uint32_t>(a);
}

inline uint8_t BlendU8(uint8_t a, uint8_t b, float t) {
    float v = static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * std::clamp(t, 0.0f, 1.0f);
    return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f));
}

void ResolveThemeState(modbus::UiThemeState& th) {
    th.showBorders    = th.showBorders ? 1 : 0;
    th.hudStyle       = th.hudStyle ? 1 : 0;
    th.decorationId   = static_cast<uint8_t>(std::clamp<int>(th.decorationId,   0, static_cast<int>(modbus::UiDecoration::Count) - 1));
    th.borderWidthIdx = static_cast<uint8_t>(std::clamp<int>(th.borderWidthIdx, 0, 3));
    th.radarShape     = th.radarShape ? 1 : 0;
    th.vitalsLayout   = th.vitalsLayout ? 1 : 0;
    th.headerGradient = static_cast<uint8_t>(std::clamp<int>(th.headerGradient, 0, 2));
    th.glassStyle     = static_cast<uint8_t>(std::clamp<int>(th.glassStyle,     0, 2));
    th.roundingIdx    = static_cast<uint8_t>(std::clamp<int>(th.roundingIdx,    0, 3));
    th.opacityPct     = static_cast<uint8_t>(std::clamp<int>(th.opacityPct,    55, 100));

    static constexpr float kRoundTable[4]  = {0.0f, 4.5f, 8.0f, 12.0f};
    static constexpr float kBorderTable[4] = {1.0f, 1.5f, 2.2f, 3.0f};
    th.roundingPx    = kRoundTable[th.roundingIdx];
    th.borderWidthPx = kBorderTable[th.borderWidthIdx];

    const auto& hdr = kHeaderSwatches[th.headerColorIdx % (sizeof(kHeaderSwatches) / sizeof(kHeaderSwatches[0]))];
    const auto& bg  = kBgSwatches    [th.bgColorIdx     % (sizeof(kBgSwatches)     / sizeof(kBgSwatches[0]))];
    const auto& acc = kAccentSwatches[th.accentColorIdx % (sizeof(kAccentSwatches) / sizeof(kAccentSwatches[0]))];
    const auto& txt = kTextSwatches  [th.textColorIdx   % (sizeof(kTextSwatches)   / sizeof(kTextSwatches[0]))];
    const auto& grn = kGreenSwatches [th.greenColorIdx  % (sizeof(kGreenSwatches)  / sizeof(kGreenSwatches[0]))];
    const auto& yel = kYellowSwatches[th.yellowColorIdx % (sizeof(kYellowSwatches) / sizeof(kYellowSwatches[0]))];
    const auto& red = kRedSwatches   [th.redColorIdx    % (sizeof(kRedSwatches)    / sizeof(kRedSwatches[0]))];
    const auto& blu = kBlueSwatches  [th.blueColorIdx   % (sizeof(kBlueSwatches)   / sizeof(kBlueSwatches[0]))];

    const float opScale = static_cast<float>(th.opacityPct) / 100.0f;
    const uint8_t aBody = static_cast<uint8_t>(std::clamp(242.0f * opScale, 120.0f, 250.0f));
    const uint8_t aHdr  = static_cast<uint8_t>(std::clamp(255.0f * std::min(1.0f, opScale + 0.12f), 175.0f, 252.0f));
    const uint8_t aFoot = static_cast<uint8_t>(std::clamp(234.0f * opScale, 115.0f, 245.0f));

    th.bgBody = PackThemeRgba(bg.r, bg.g, bg.b, aBody);
    const float bgGradT = (th.glassStyle >= 2) ? 1.0f : 0.72f;
    th.bgBodyBottom = PackThemeRgba(BlendU8(bg.r, bg.r2, bgGradT),
                                    BlendU8(bg.g, bg.g2, bgGradT),
                                    BlendU8(bg.b, bg.b2, bgGradT), aBody);

    th.bgHeader = PackThemeRgba(hdr.r, hdr.g, hdr.b, aHdr);
    const float hdrGradT = (th.headerGradient >= 2) ? 1.0f : (th.headerGradient == 1 ? 0.52f : 0.0f);
    th.bgHeaderRight = PackThemeRgba(BlendU8(hdr.r, hdr.r2, hdrGradT),
                                     BlendU8(hdr.g, hdr.g2, hdrGradT),
                                     BlendU8(hdr.b, hdr.b2, hdrGradT), aHdr);

    th.bgFooter     = PackThemeRgba(static_cast<uint8_t>(bg.r > 2 ? bg.r - 2 : 0),
                                    static_cast<uint8_t>(bg.g > 2 ? bg.g - 2 : 0),
                                    static_cast<uint8_t>(bg.b > 2 ? bg.b - 2 : 0), aFoot);
    const float borderBlend = (th.accentColorIdx == 0) ? 0.35f : 0.78f;
    const uint8_t borderA   = (th.accentColorIdx == 0) ? 132   : 196;
    th.borderSubtle = th.showBorders
        ? PackThemeRgba(BlendU8(185, acc.r, borderBlend), BlendU8(188, acc.g, borderBlend), BlendU8(196, acc.b, borderBlend), borderA)
        : 0x00000000u;
    th.divider      = PackThemeRgba(BlendU8(175, acc.r, (th.accentColorIdx == 0) ? 0.30f : 0.65f),
                                    BlendU8(178, acc.g, (th.accentColorIdx == 0) ? 0.30f : 0.65f),
                                    BlendU8(186, acc.b, (th.accentColorIdx == 0) ? 0.30f : 0.65f), 118);
    th.selectFill   = PackThemeRgba(acc.r, acc.g, acc.b, (th.accentColorIdx == 0) ? 58 : 88);
    th.accentStrip  = PackThemeRgba(acc.r2, acc.g2, acc.b2, 255);

    th.textTitle    = PackThemeRgba(txt.r2, txt.g2, txt.b2, 255);
    th.textSelected = PackThemeRgba(txt.r2, txt.g2, txt.b2, 255);
    th.textNormal   = PackThemeRgba(txt.r,  txt.g,  txt.b,  255);
    th.textCol      = PackThemeRgba(BlendU8(txt.r, 128, 0.32f), BlendU8(txt.g, 130, 0.32f), BlendU8(txt.b, 136, 0.32f), 255);
    th.textSuccess  = PackThemeRgba(grn.r, grn.g, grn.b, 255);
    th.textWarning  = PackThemeRgba(yel.r, yel.g, yel.b, 255);
    th.textDanger   = PackThemeRgba(red.r, red.g, red.b, 255);
    th.textInfo     = PackThemeRgba(blu.r, blu.g, blu.b, 255);
    th.textPurple   = PackThemeRgba(198, 134, 248, 255);
}

void PopulatePresetValues(uint8_t presetId, modbus::UiThemeState& th) {
    th.presetId       = presetId;
    th.greenColorIdx  = 0;
    th.yellowColorIdx = 0;
    th.redColorIdx    = 0;
    th.blueColorIdx   = 0;
    switch (presetId) {
        case 1: // GTA V Blue (iconic blue headers, borderless dark body!)
            th.showBorders    = 0;
            th.decorationId   = static_cast<uint8_t>(modbus::UiDecoration::Tactical);
            th.headerGradient = 2;
            th.glassStyle     = 0;
            th.roundingIdx    = 0;
            th.opacityPct     = 86;
            th.headerColorIdx = 1; // GTA V Blue
            th.bgColorIdx     = 1; // Pure Black
            th.accentColorIdx = 1; // GTA V Blue
            th.textColorIdx   = 0; // Pure White
            th.blueColorIdx   = 1;
            break;
        case 2: // Midnight Glass (indigo gradient + frosted glass sheen + sky cyan)
            th.showBorders    = 1;
            th.decorationId   = static_cast<uint8_t>(modbus::UiDecoration::Tactical);
            th.headerGradient = 2;
            th.glassStyle     = 2;
            th.roundingIdx    = 2;
            th.opacityPct     = 80;
            th.headerColorIdx = 2; // Deep Indigo
            th.bgColorIdx     = 2; // Midnight Blue
            th.accentColorIdx = 2; // Sky Cyan
            th.textColorIdx   = 2; // Ice White
            th.blueColorIdx   = 2;
            break;
        case 3: // Vice Neon (TRUE GTA Vice City 80s: hot magenta + electric cyan + sunset palm gold!)
            th.showBorders    = 1;
            th.decorationId   = static_cast<uint8_t>(modbus::UiDecoration::ViceNeon80s);
            th.headerGradient = 2;
            th.glassStyle     = 2;
            th.roundingIdx    = 2;
            th.opacityPct     = 84;
            th.headerColorIdx = 6; // Vice Neon (Hot Pink -> Cyan!)
            th.bgColorIdx     = 4; // Vice Night (Deep Violet -> Teal)
            th.accentColorIdx = 6; // Vice Hot Pink
            th.textColorIdx   = 5; // Vice Pastel
            th.greenColorIdx  = 3; // Vice Mint
            th.yellowColorIdx = 3; // Sunset Orange/Gold
            th.redColorIdx    = 3; // Hot Pink Danger
            th.blueColorIdx   = 2; // Electric Cyan
            break;
        case 4: // Warm Noir (crimson headers + obsidian body + warm ivory & amber)
            th.showBorders    = 1;
            th.decorationId   = static_cast<uint8_t>(modbus::UiDecoration::NoirClassic);
            th.headerGradient = 2;
            th.glassStyle     = 1;
            th.roundingIdx    = 1;
            th.opacityPct     = 88;
            th.headerColorIdx = 3; // Crimson
            th.bgColorIdx     = 3; // Warm Obsidian
            th.accentColorIdx = 4; // Sunset Gold
            th.textColorIdx   = 1; // Warm Ivory
            th.yellowColorIdx = 1; // Amber
            th.redColorIdx    = 2; // Crimson
            break;
        case 5: // Minimal Frameless (ultra-clean borderless dark matte)
            th.showBorders    = 0;
            th.decorationId   = static_cast<uint8_t>(modbus::UiDecoration::None);
            th.headerGradient = 0;
            th.glassStyle     = 0;
            th.roundingIdx    = 1;
            th.opacityPct     = 82;
            th.headerColorIdx = 8; // Pitch Black
            th.bgColorIdx     = 1; // Pure Black
            th.accentColorIdx = 0; // Crisp White
            th.textColorIdx   = 3; // Soft Silver
            break;
        case 6: // Grove Street (iconic emerald green + dark forest glass + lime gold!)
            th.showBorders    = 1;
            th.decorationId   = static_cast<uint8_t>(modbus::UiDecoration::GroveStripes);
            th.headerGradient = 2;
            th.glassStyle     = 1;
            th.roundingIdx    = 1;
            th.opacityPct     = 85;
            th.headerColorIdx = 9; // Grove Green
            th.bgColorIdx     = 6; // Grove Dark
            th.accentColorIdx = 3; // Grove Emerald
            th.textColorIdx   = 4; // Mint White
            th.greenColorIdx  = 1; // Grove Emerald
            th.yellowColorIdx = 0; // Classic Gold
            th.blueColorIdx   = 2; // Electric Cyan
            break;
        case 7: // Cyber Gold (high-voltage yellow + cyber ink blue + electric cyan!)
            th.showBorders    = 1;
            th.decorationId   = static_cast<uint8_t>(modbus::UiDecoration::CyberTech);
            th.headerGradient = 2;
            th.glassStyle     = 2;
            th.roundingIdx    = 0; // Sharp cyber tech edges!
            th.opacityPct     = 86;
            th.headerColorIdx = 10;// Cyber Gold -> Cyan
            th.bgColorIdx     = 7; // Cyber Ink
            th.accentColorIdx = 8; // Cyber Yellow
            th.textColorIdx   = 6; // Cyber Cream
            th.greenColorIdx  = 4; // Electric Cyan
            th.yellowColorIdx = 2; // Cyber Yellow
            th.redColorIdx    = 2; // Crimson
            th.blueColorIdx   = 2; // Electric Cyan
            break;
        default: // 0: Modern SA (classic modernized dark GTA SA)
            th.presetId       = 0;
            th.showBorders    = 1;
            th.decorationId   = static_cast<uint8_t>(modbus::UiDecoration::Tactical);
            th.headerGradient = 1;
            th.glassStyle     = 0;
            th.roundingIdx    = 1;
            th.opacityPct     = 84;
            th.headerColorIdx = 0; // Dark Slate
            th.bgColorIdx     = 0; // Charcoal
            th.accentColorIdx = 0; // Crisp White
            th.textColorIdx   = 0; // Pure White
            break;
    }
    ResolveThemeState(th);
}

void SaveThemeToIni(const modbus::UiThemeState& th) {
    if (g_iniPath.empty()) return;
    auto writeInt = [&](const char* key, int val) {
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%d", val);
        WritePrivateProfileStringA("Theme", key, buf, g_iniPath.c_str());
    };
    writeInt("Preset",         th.presetId);
    writeInt("HudStyle",       th.hudStyle);
    writeInt("Decoration",     th.decorationId);
    writeInt("BorderWidth",    th.borderWidthIdx);
    writeInt("RadarShape",     th.radarShape);
    writeInt("VitalsLayout",   th.vitalsLayout);
    writeInt("ShowBorders",    th.showBorders);
    writeInt("HeaderGradient", th.headerGradient);
    writeInt("GlassStyle",     th.glassStyle);
    writeInt("Rounding",       th.roundingIdx);
    writeInt("OpacityPct",     th.opacityPct);
    writeInt("HeaderColor",    th.headerColorIdx);
    writeInt("BgColor",        th.bgColorIdx);
    writeInt("AccentColor",    th.accentColorIdx);
    writeInt("TextColor",      th.textColorIdx);
    writeInt("GreenColor",     th.greenColorIdx);
    writeInt("YellowColor",    th.yellowColorIdx);
    writeInt("RedColor",       th.redColorIdx);
    writeInt("BlueColor",      th.blueColorIdx);
}

void LoadThemeFromIni() {
    auto* bus = modbus::GetBus();
    if (!bus) return;
    const char* p = g_iniPath.c_str();
    int preset = common::IniReadInt(p, "Theme", "Preset", 0);
    if (preset >= 0 && preset < static_cast<int>(modbus::ThemePreset::PresetCount)) {
        PopulatePresetValues(static_cast<uint8_t>(preset), bus->theme);
    } else {
        PopulatePresetValues(0, bus->theme);
        bus->theme.presetId = static_cast<uint8_t>(modbus::ThemePreset::Custom);
    }
    // Always allow individual [Theme] overrides to apply cleanly when present!
    auto readOpt = [&](const char* key, uint8_t& dst) {
        int v = common::IniReadInt(p, "Theme", key, -1);
        if (v >= 0) dst = static_cast<uint8_t>(v);
    };
    bus->theme.hudStyle       = 0; // 0 = GTA V / VI minimalist frameless, 1 = GTA SA Classic (ImGui)
    bus->theme.borderWidthIdx = 0;
    bus->theme.radarShape     = 0;
    bus->theme.vitalsLayout   = 0;
    readOpt("HudStyle",       bus->theme.hudStyle);
    readOpt("Decoration",     bus->theme.decorationId);
    readOpt("BorderWidth",    bus->theme.borderWidthIdx);
    readOpt("RadarShape",     bus->theme.radarShape);
    readOpt("VitalsLayout",   bus->theme.vitalsLayout);
    readOpt("ShowBorders",    bus->theme.showBorders);
    readOpt("HeaderGradient", bus->theme.headerGradient);
    readOpt("GlassStyle",     bus->theme.glassStyle);
    readOpt("Rounding",       bus->theme.roundingIdx);
    readOpt("OpacityPct",     bus->theme.opacityPct);
    readOpt("HeaderColor",    bus->theme.headerColorIdx);
    readOpt("BgColor",        bus->theme.bgColorIdx);
    readOpt("AccentColor",    bus->theme.accentColorIdx);
    readOpt("TextColor",      bus->theme.textColorIdx);
    readOpt("GreenColor",     bus->theme.greenColorIdx);
    readOpt("YellowColor",    bus->theme.yellowColorIdx);
    readOpt("RedColor",       bus->theme.redColorIdx);
    readOpt("BlueColor",      bus->theme.blueColorIdx);
    ResolveThemeState(bus->theme);
}

void __cdecl ApiDecodeText(const char* raw, char* outUtf8, int outCap) {
    if (!outUtf8 || outCap <= 0) return;
    outUtf8[0] = '\0';
    if (!raw || !raw[0]) return;
    std::string dec = SmartDecodeToUtf8(raw);
    std::strncpy(outUtf8, dec.c_str(), static_cast<size_t>(outCap - 1));
    outUtf8[outCap - 1] = '\0';
}

void __cdecl ApiApplyThemePreset(uint8_t presetId, bool persistIni) {
    auto* bus = modbus::GetBus();
    if (!bus) return;
    if (presetId >= static_cast<uint8_t>(modbus::ThemePreset::PresetCount)) presetId = 0;
    PopulatePresetValues(presetId, bus->theme);
    if (persistIni) SaveThemeToIni(bus->theme);
}

void __cdecl ApiSetThemeField(uint8_t fieldId, int32_t value, bool persistIni) {
    auto* bus = modbus::GetBus();
    if (!bus) return;
    auto& th = bus->theme;
    auto wrap = [](int32_t v, int count) -> uint8_t {
        if (count <= 0) return 0;
        return static_cast<uint8_t>(((v % count) + count) % count);
    };
    switch (static_cast<modbus::ThemeField>(fieldId)) {
        case modbus::ThemeField::ShowBorders:    th.showBorders    = value ? 1 : 0; break;
        case modbus::ThemeField::HeaderGradient: th.headerGradient = wrap(value, 3); break;
        case modbus::ThemeField::GlassStyle:     th.glassStyle     = wrap(value, 3); break;
        case modbus::ThemeField::Rounding:       th.roundingIdx    = wrap(value, 4); break;
        case modbus::ThemeField::OpacityPct:     th.opacityPct     = static_cast<uint8_t>(std::clamp<int>(value, 55, 100)); break;
        case modbus::ThemeField::HeaderColor:    th.headerColorIdx = wrap(value, static_cast<int>(sizeof(kHeaderSwatches) / sizeof(kHeaderSwatches[0]))); break;
        case modbus::ThemeField::BgColor:        th.bgColorIdx     = wrap(value, static_cast<int>(sizeof(kBgSwatches)     / sizeof(kBgSwatches[0])));     break;
        case modbus::ThemeField::AccentColor:    th.accentColorIdx = wrap(value, static_cast<int>(sizeof(kAccentSwatches) / sizeof(kAccentSwatches[0]))); break;
        case modbus::ThemeField::TextColor:      th.textColorIdx   = wrap(value, static_cast<int>(sizeof(kTextSwatches)   / sizeof(kTextSwatches[0])));   break;
        case modbus::ThemeField::GreenColor:     th.greenColorIdx  = wrap(value, static_cast<int>(sizeof(kGreenSwatches)  / sizeof(kGreenSwatches[0])));  break;
        case modbus::ThemeField::YellowColor:    th.yellowColorIdx = wrap(value, static_cast<int>(sizeof(kYellowSwatches) / sizeof(kYellowSwatches[0]))); break;
        case modbus::ThemeField::RedColor:       th.redColorIdx    = wrap(value, static_cast<int>(sizeof(kRedSwatches)    / sizeof(kRedSwatches[0])));    break;
        case modbus::ThemeField::BlueColor:      th.blueColorIdx   = wrap(value, static_cast<int>(sizeof(kBlueSwatches)   / sizeof(kBlueSwatches[0])));   break;
        case modbus::ThemeField::HudStyle:
            th.hudStyle = value ? 1 : 0;
            ResolveThemeState(th);
            if (persistIni) SaveThemeToIni(th);
            return;
        case modbus::ThemeField::Decoration:
            th.decorationId = wrap(value, static_cast<int>(modbus::UiDecoration::Count));
            ResolveThemeState(th);
            if (persistIni) SaveThemeToIni(th);
            return;
        case modbus::ThemeField::BorderWidth:
            th.borderWidthIdx = wrap(value, 4);
            ResolveThemeState(th);
            if (persistIni) SaveThemeToIni(th);
            return;
        case modbus::ThemeField::RadarShape:
            th.radarShape = value ? 1 : 0;
            ResolveThemeState(th);
            if (persistIni) SaveThemeToIni(th);
            return;
        case modbus::ThemeField::VitalsLayout:
            th.vitalsLayout = value ? 1 : 0;
            ResolveThemeState(th);
            if (persistIni) SaveThemeToIni(th);
            return;
    }
    th.presetId = static_cast<uint8_t>(modbus::ThemePreset::Custom);
    ResolveThemeState(th);
    if (persistIni) SaveThemeToIni(th);
}

void __cdecl ApiResetThemeDefaults(bool persistIni) {
    if (auto* bus = modbus::GetBus()) {
        bus->theme.hudStyle       = 0;
        bus->theme.borderWidthIdx = 0;
        bus->theme.radarShape     = 0;
        bus->theme.vitalsLayout   = 0;
    }
    ApiApplyThemePreset(0, persistIni);
}

const char* __cdecl ApiGetThemePresetName(uint8_t presetId) {
    auto tr = [](const char* rus, const char* eng) -> const char* {
        return ApiTranslateText(eng, rus, eng);
    };
    switch (presetId) {
        case 0: return tr("Классика SA",     "Modern SA");
        case 1: return tr("Синий GTA V",     "GTA V Blue");
        case 2: return tr("Ночное стекло",   "Midnight Glass");
        case 3: return tr("Неон Вайс",       "Vice Neon");
        case 4: return tr("Тёплый нуар",     "Warm Noir");
        case 5: return tr("Минимал без рам", "Minimal Frameless");
        case 6: return tr("Гроув-Стрит",     "Grove Street");
        case 7: return tr("Киберпанк",       "Cyber Gold");
        default:return tr("Своя тема",       "Custom");
    }
}

int __cdecl ApiGetThemeSwatchCount(uint8_t fieldId) {
    switch (static_cast<modbus::ThemeField>(fieldId)) {
        case modbus::ThemeField::ShowBorders:    return 2;
        case modbus::ThemeField::HudStyle:       return 2;
        case modbus::ThemeField::Decoration:     return static_cast<int>(modbus::UiDecoration::Count);
        case modbus::ThemeField::BorderWidth:    return 4;
        case modbus::ThemeField::RadarShape:     return 2;
        case modbus::ThemeField::VitalsLayout:   return 2;
        case modbus::ThemeField::HeaderGradient: return 3;
        case modbus::ThemeField::GlassStyle:     return 3;
        case modbus::ThemeField::Rounding:       return 4;
        case modbus::ThemeField::HeaderColor:    return static_cast<int>(sizeof(kHeaderSwatches) / sizeof(kHeaderSwatches[0]));
        case modbus::ThemeField::BgColor:        return static_cast<int>(sizeof(kBgSwatches)     / sizeof(kBgSwatches[0]));
        case modbus::ThemeField::AccentColor:    return static_cast<int>(sizeof(kAccentSwatches) / sizeof(kAccentSwatches[0]));
        case modbus::ThemeField::TextColor:      return static_cast<int>(sizeof(kTextSwatches)   / sizeof(kTextSwatches[0]));
        case modbus::ThemeField::GreenColor:     return static_cast<int>(sizeof(kGreenSwatches)  / sizeof(kGreenSwatches[0]));
        case modbus::ThemeField::YellowColor:    return static_cast<int>(sizeof(kYellowSwatches) / sizeof(kYellowSwatches[0]));
        case modbus::ThemeField::RedColor:       return static_cast<int>(sizeof(kRedSwatches)    / sizeof(kRedSwatches[0]));
        case modbus::ThemeField::BlueColor:      return static_cast<int>(sizeof(kBlueSwatches)   / sizeof(kBlueSwatches[0]));
        default:                                 return 1;
    }
}

const char* __cdecl ApiGetThemeSwatchName(uint8_t fieldId, int32_t idx) {
    auto tr = [](const char* rus, const char* eng) -> const char* {
        return ApiTranslateText(eng, rus, eng);
    };
    auto pick = [&](const ThemeSwatch* arr, size_t n) -> const char* {
        size_t i = static_cast<size_t>(((idx % static_cast<int>(n)) + static_cast<int>(n)) % static_cast<int>(n));
        return ApiTranslateText(arr[i].nameEng, arr[i].nameRus, arr[i].nameEng);
    };
    switch (static_cast<modbus::ThemeField>(fieldId)) {
        case modbus::ThemeField::ShowBorders:
            return idx ? tr("Вкл", "On") : tr("Выкл", "Off");
        case modbus::ThemeField::HudStyle:
            return idx ? tr("Классика GTA SA", "GTA SA Classic") : tr("GTA V / VI", "GTA V / VI");
        case modbus::ThemeField::Decoration:
            switch (((idx % 6) + 6) % 6) {
                case 0: return tr("Нет",            "None");
                case 1: return tr("Тактика",        "Tactical");
                case 2: return tr("Неон 80-х",      "Vice 80s Neon");
                case 3: return tr("Уличные полосы", "Street Stripes");
                case 4: return tr("Киберпанк",      "Cyber Tech");
                case 5: return tr("Нуар классика",  "Noir Classic");
                default: return "";
            }
        case modbus::ThemeField::BorderWidth:
            switch (((idx % 4) + 4) % 4) {
                case 0: return tr("Тонкая",    "Thin");
                case 1: return tr("Средняя",   "Medium");
                case 2: return tr("Жирная",    "Bold");
                case 3: return tr("Массивная", "Heavy");
                default: return "";
            }
        case modbus::ThemeField::RadarShape:
            return idx ? tr("Круг", "Circle") : tr("Квадрат", "Square");
        case modbus::ThemeField::VitalsLayout:
            return idx ? tr("Справа сверху", "Top-Right") : tr("У радара", "On Radar");
        case modbus::ThemeField::HeaderGradient:
            if (idx == 1) return tr("Мягкий", "Subtle");
            if (idx == 2) return tr("Яркий",  "Vivid");
            return tr("Выкл", "Off");
        case modbus::ThemeField::GlassStyle:
            if (idx == 1) return tr("Градиент", "Gradient");
            if (idx == 2) return tr("Стекло",   "Frosted Glass");
            return tr("Сплошной", "Solid");
        case modbus::ThemeField::Rounding:
            if (idx == 1) return tr("Лёгкое",  "Subtle");
            if (idx == 2) return tr("Среднее", "Modern");
            if (idx == 3) return tr("Мягкое",  "Soft");
            return tr("Острые", "Sharp");
        case modbus::ThemeField::HeaderColor: return pick(kHeaderSwatches, sizeof(kHeaderSwatches) / sizeof(kHeaderSwatches[0]));
        case modbus::ThemeField::BgColor:     return pick(kBgSwatches,     sizeof(kBgSwatches)     / sizeof(kBgSwatches[0]));
        case modbus::ThemeField::AccentColor: return pick(kAccentSwatches, sizeof(kAccentSwatches) / sizeof(kAccentSwatches[0]));
        case modbus::ThemeField::TextColor:   return pick(kTextSwatches,   sizeof(kTextSwatches)   / sizeof(kTextSwatches[0]));
        case modbus::ThemeField::GreenColor:  return pick(kGreenSwatches,  sizeof(kGreenSwatches)  / sizeof(kGreenSwatches[0]));
        case modbus::ThemeField::YellowColor: return pick(kYellowSwatches, sizeof(kYellowSwatches) / sizeof(kYellowSwatches[0]));
        case modbus::ThemeField::RedColor:    return pick(kRedSwatches,    sizeof(kRedSwatches)    / sizeof(kRedSwatches[0]));
        case modbus::ThemeField::BlueColor:   return pick(kBlueSwatches,   sizeof(kBlueSwatches)   / sizeof(kBlueSwatches[0]));
        default: return "";
    }
}

void __cdecl ApiSetGlyphOverride(uint8_t overrideMode, bool persistIni) {
    uint8_t clamped = (overrideMode < static_cast<uint8_t>(modbus::GlyphOverrideMode::Count)) ? overrideMode : 0u;
    if (auto* bus = modbus::GetBus()) {
        bus->glyphOverride = clamped;
    }
    if (persistIni && !g_iniPath.empty()) {
        static constexpr const char* kNames[] = {"auto", "kb", "xbox", "ps"};
        WritePrivateProfileStringA("Controls", "PromptIcons", kNames[clamped], g_iniPath.c_str());
    }
}

modbus::ImGuiApi g_api = {
    false, {0, 0, 0},
    &ApiSetLayer,
    &ApiDrawRect,
    &ApiDrawRectGradient,
    &ApiDrawBorder,
    &ApiDrawLine,
    &ApiDrawText,
    &ApiDrawWrappedText,
    &ApiMeasureTextWidth,
    &ApiMeasureWrappedLines,
    &ApiDrawRwTexture,
    &ApiDrawArc,
    &ApiDrawDisc,
    &ApiDrawTriangle,
    &ApiDrawVectorIcon,
    &ApiDrawKeyCap,
    &ApiPushClipRect,
    &ApiPopClipRect,
    &ApiRegisterInteractiveRect,
    &ApiRegisterRowRect,
    &ApiGetHoveredRow,
    &ApiRequestCursor,
    &ApiPushHintPill,
    &ApiConsumeHintClick,
    &ApiGetMouseState,
    &ApiPushCustomHelpToast,
    &ApiPopTypedChar,
    &ApiDrawWrappedTextAligned,
    &ApiMeasureWrappedBounds,
    &ApiTranslateText,
    &ApiGetLanguageCount,
    &ApiGetLanguageInfo,
    &ApiGetActiveLanguageCode,
    &ApiGetConfiguredLanguageCode,
    &ApiSetLanguageCode,
    &ApiGetFontCount,
    &ApiGetFontInfo,
    &ApiGetActiveFontId,
    &ApiSetFontId,
    &ApiGetGameGxtCount,
    &ApiGetGameGxtInfo,
    &ApiGetActiveGameGxt,
    &ApiSetGameGxt,
    &ApiDecodeText,
    &ApiApplyThemePreset,
    &ApiSetThemeField,
    &ApiResetThemeDefaults,
    &ApiGetThemePresetName,
    &ApiGetThemeSwatchName,
    &ApiGetThemeSwatchCount,
    &ApiSetGlyphOverride
};

// ============================================================================
// Execute Queued Draw Commands on ImGui Foreground DrawList
// ============================================================================
void FlushDrawCommands(ImDrawList* dl) {
    if (!dl || g_cmds.empty()) return;

    std::stable_sort(g_cmds.begin(), g_cmds.end(), [](const DrawCmd& a, const DrawCmd& b) {
        if (a.zLayer != b.zLayer) return a.zLayer < b.zLayer;
        return a.seq < b.seq;
    });

    int clipDepth = 0;
    for (const auto& c : g_cmds) {
        switch (c.kind) {
            case CmdKind::Rect:
                dl->AddRectFilled(ImVec2(c.x, c.y), ImVec2(c.x + c.w, c.y + c.h),
                                  PackImCol(c.c0), c.rounding);
                break;

            case CmdKind::RectGrad: {
                const auto* b = modbus::GetBus();
                const float r = (b && b->theme.roundingPx > 0.25f) ? std::min(b->theme.roundingPx, std::min(c.w, c.h) * 0.45f) : 0.0f;
                // Horizontal gradient (colTL == colBL && colTR == colBR && colTL != colTR) -> Header bar (round top corners)
                // Vertical gradient (colTL == colTR && colBL == colBR) -> Full panel body (round ALL 4 corners!)
                const bool isHorizHeader = (c.c0 == c.c3 && c.c1 == c.c2 && c.c0 != c.c1);
                const ImDrawFlags cornerFlags = isHorizHeader ? ImDrawFlags_RoundCornersTop : ImDrawFlags_RoundCornersAll;
                AddRoundedGradientRect(dl, c.x, c.y, c.w, c.h,
                                       PackImCol(c.c0), PackImCol(c.c1), PackImCol(c.c2), PackImCol(c.c3),
                                       r, cornerFlags);
                break;
            }

            case CmdKind::Border:
                dl->AddRect(ImVec2(c.x, c.y), ImVec2(c.x + c.w, c.y + c.h),
                            PackImCol(c.c0), c.rounding, 0, c.thickness);
                break;

            case CmdKind::Line:
                dl->AddLine(ImVec2(c.x, c.y), ImVec2(c.w, c.h), PackImCol(c.c0), c.thickness);
                break;

            case CmdKind::Text: {
                ImFont* font = GetFontForRole(c.role);
                DrawRichSingleLine(dl, font, c.h, c.x, c.y, c.w, c.text, c.align, PackImCol(c.c0), c.shadow);
                break;
            }

            case CmdKind::WrappedText: {
                ImFont* font = GetFontForRole(c.role);
                if (font) {
                    std::vector<std::string> lines;
                    WrapRichLines(font, c.h, c.w, c.text, lines);
                    float step = c.h * 1.24f + c.a0;
                    float cy = c.y;
                    ImU32 col = PackImCol(c.c0);
                    float anchorX = c.x;
                    if (c.align == 0)      anchorX = c.x + c.w * 0.5f;
                    else if (c.align == 2) anchorX = c.x + c.w;
                    for (const auto& ln : lines) {
                        DrawRichSingleLine(dl, font, c.h, anchorX, cy, c.w, ln, c.align, col, true);
                        cy += step;
                    }
                }
                break;
            }

            case CmdKind::RwTexture: {
                void* d3dTex = sa::rw::GetD3D9TextureFromRwTexture(c.rwTex);
                if (d3dTex) {
                    ImTextureID tid = reinterpret_cast<ImTextureID>(d3dTex);
                    if (c.rounding > 0.5f) {
                        dl->AddImageRounded(tid, ImVec2(c.x, c.y), ImVec2(c.x + c.w, c.y + c.h),
                                            ImVec2(0, 0), ImVec2(1, 1), PackImCol(c.c0), c.rounding);
                    } else {
                        dl->AddImage(tid, ImVec2(c.x, c.y), ImVec2(c.x + c.w, c.y + c.h),
                                     ImVec2(0, 0), ImVec2(1, 1), PackImCol(c.c0));
                    }
                }
                break;
            }

            case CmdKind::Arc: {
                const float rIn  = c.w;
                const float rOut = c.h;
                const int   st   = std::clamp(c.steps, 2, 64);
                const ImU32 col  = PackImCol(c.c0);
                for (int i = 0; i < st; ++i) {
                    float t0 = c.a0 + (c.a1 - c.a0) * (static_cast<float>(i) / static_cast<float>(st));
                    float t1 = c.a0 + (c.a1 - c.a0) * (static_cast<float>(i + 1) / static_cast<float>(st));
                    ImVec2 p0(c.x + std::cos(t0) * rIn,  c.y + std::sin(t0) * rIn);
                    ImVec2 p1(c.x + std::cos(t0) * rOut, c.y + std::sin(t0) * rOut);
                    ImVec2 p2(c.x + std::cos(t1) * rOut, c.y + std::sin(t1) * rOut);
                    ImVec2 p3(c.x + std::cos(t1) * rIn,  c.y + std::sin(t1) * rIn);
                    dl->AddQuadFilled(p0, p1, p2, p3, col);
                }
                break;
            }

            case CmdKind::Disc:
                dl->AddCircleFilled(ImVec2(c.x, c.y), c.w, PackImCol(c.c0), c.steps);
                break;

            case CmdKind::Triangle:
                dl->AddTriangleFilled(ImVec2(c.x, c.y), ImVec2(c.w, c.h), ImVec2(c.a0, c.a1), PackImCol(c.c0));
                break;

            case CmdKind::VectorIcon:
                DrawVectorIconImpl(dl, c.iconId, c.x, c.y, c.w, PackImCol(c.c0));
                break;

            case CmdKind::KeyCap:
                DrawKeyCapImpl(dl, c.text.c_str(), c.iconId, c.x, c.y, c.h,
                               PackImCol(c.c0), PackImCol(c.c1), PackImCol(c.c2));
                break;

            case CmdKind::PushClip:
                dl->PushClipRect(ImVec2(c.x, c.y), ImVec2(c.x + c.w, c.y + c.h), true);
                ++clipDepth;
                break;

            case CmdKind::PopClip:
                if (clipDepth > 0) {
                    dl->PopClipRect();
                    --clipDepth;
                }
                break;
        }
    }
    while (clipDepth > 0) {
        dl->PopClipRect();
        --clipDepth;
    }
}

// ============================================================================
// WndProc Hook & Font Loading & D3D9 Present / Reset Hooks
// ============================================================================
LRESULT CALLBACK HookedWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (!g_shuttingDown && g_imguiReady) {
        ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam);
        switch (msg) {
            case WM_MOUSEMOVE: {
                // During live 3D gameplay (shops/barber/gym/phone), GTA SA calls SetCursorPos(center) every frame,
                // so NEVER let WM_MOUSEMOVE teleport g_mouseX/g_mouseY back to center (DirectInput handles 3D cursor!)
                const bool inLive3D = (sa::GetGameState() == 9) && !sa::IsPauseMenuActive();
                if (!inLive3D) {
                    float nx = static_cast<float>(GET_X_LPARAM(lParam));
                    float ny = static_cast<float>(GET_Y_LPARAM(lParam));
                    g_mouseX = nx;
                    g_mouseY = ny;
                }
                break;
            }
            case WM_MOUSEWHEEL: {
                float delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / static_cast<float>(WHEEL_DELTA);
                g_wheelAccum += delta;
                break;
            }
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN: {
                g_kbActivityFrame = true;
                break;
            }
            case WM_CHAR: {
                g_kbActivityFrame = true;
                uint32_t cp = static_cast<uint32_t>(wParam);
                if (cp >= 0x20u && g_typedChars.size() < 32) {
                    g_typedChars.push_back(cp);
                }
                break;
            }
            default:
                break;
        }
    }
    return g_origWndProc ? CallWindowProcA(g_origWndProc, hWnd, msg, wParam, lParam)
                         : DefWindowProcA(hWnd, msg, wParam, lParam);
}

void LoadUnicodeFonts() {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();

    static const ImWchar kUnicodeRanges[] = {
        0x0020, 0x017F, // Basic Latin + Latin-1 Supplement + Latin Extended-A (FR/DE/ES/IT/PL/CZ/TR)
        0x0400, 0x052F, // Cyrillic + Cyrillic Supplement (RU/UK/BE/SR/BG incl. Ё/І/Ї/Є/Ґ)
        0x2010, 0x203A, // Dashes, quotes, ellipsis
        0x2116, 0x2116, // №
        0x25A0, 0x25FF, // Geometric shapes (▲▼◀▶)
        0x2605, 0x2606, // ★ ☆
        0
    };

    char winDir[MAX_PATH] = {};
    GetWindowsDirectoryA(winDir, MAX_PATH);
    std::string winFontsDir = std::string(winDir) + "\\Fonts\\";

    // Locate active FontChoice (either a user custom TTF/OTF from fonts/ or one of the built-in bold presets)
    const FontChoice* activeChoice = nullptr;
    for (const auto& fc : g_fonts) {
        if (_stricmp(fc.id.c_str(), g_selectedFontId.c_str()) == 0) {
            activeChoice = &fc;
            break;
        }
    }
    if (!activeChoice && !g_fonts.empty()) activeChoice = &g_fonts[0];

    auto mergeSystemFallback = [&](float px, float density) {
        // Merge a clean system Unicode font behind any custom TTF/OTF so missing accents/arrows/Cyrillic never render as '?'!
        static constexpr const char* kFallback[] = {"segoeuib.ttf", "seguisb.ttf", "arialbd.ttf", nullptr};
        ImFontConfig mcfg{};
        mcfg.OversampleH        = 2;
        mcfg.OversampleV        = 2;
        mcfg.PixelSnapH         = true;
        mcfg.MergeMode          = true;
        mcfg.RasterizerMultiply = density;
        for (int i = 0; kFallback[i] != nullptr; ++i) {
            std::string fp = winFontsDir + kFallback[i];
            if (GetFileAttributesA(fp.c_str()) != INVALID_FILE_ATTRIBUTES) {
                io.Fonts->AddFontFromFileTTF(fp.c_str(), px, &mcfg, kUnicodeRanges);
                break;
            }
        }
    };

    auto loadRole = [&](bool isBoldRole, float px, float extraBoost) -> ImFont* {
        ImFontConfig cfg{};
        cfg.OversampleH        = 2;
        cfg.OversampleV        = 2;
        cfg.PixelSnapH         = true;
        cfg.RasterizerMultiply = (activeChoice ? activeChoice->densityBoost : 1.15f) + extraBoost;

        if (activeChoice && !activeChoice->filePath.empty()) {
            if (GetFileAttributesA(activeChoice->filePath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                if (ImFont* f = io.Fonts->AddFontFromFileTTF(activeChoice->filePath.c_str(), px, &cfg, kUnicodeRanges)) {
                    mergeSystemFallback(px, 1.12f);
                    return f;
                }
            }
        }

        const char* const* cands = activeChoice
            ? (isBoldRole ? activeChoice->winBold : activeChoice->winReg)
            : nullptr;
        static constexpr const char* kDefaultCands[] = {"segoeuib.ttf", "seguisb.ttf", "arialbd.ttf", nullptr};
        if (!cands || !cands[0]) cands = kDefaultCands;

        for (int i = 0; cands[i] != nullptr; ++i) {
            std::string path = winFontsDir + cands[i];
            if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
                if (ImFont* f = io.Fonts->AddFontFromFileTTF(path.c_str(), px, &cfg, kUnicodeRanges)) {
                    return f;
                }
            }
        }
        return nullptr;
    };

    auto loadMono = [&](float px) -> ImFont* {
        // When user selected a custom font file from fonts/, apply it consistently (or keep crisp Consolas Bold for presets)
        if (activeChoice && !activeChoice->filePath.empty()) {
            return loadRole(true, px, 0.0f);
        }
        static constexpr const char* kMonoFonts[] = {"consolab.ttf", "consola.ttf", "segoeuib.ttf", nullptr};
        ImFontConfig cfg{};
        cfg.OversampleH        = 2;
        cfg.OversampleV        = 2;
        cfg.PixelSnapH         = true;
        cfg.RasterizerMultiply = 1.12f;
        for (int i = 0; kMonoFonts[i] != nullptr; ++i) {
            std::string path = winFontsDir + kMonoFonts[i];
            if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
                if (ImFont* f = io.Fonts->AddFontFromFileTTF(path.c_str(), px, &cfg, kUnicodeRanges)) {
                    return f;
                }
            }
        }
        return nullptr;
    };

    g_fontRegular  = loadRole(false, 24.0f, 0.00f);
    g_fontBold     = loadRole(true,  24.0f, 0.05f);
    g_fontTitle    = loadRole(true,  38.0f, 0.07f);
    g_fontSubtitle = loadRole(true,  28.0f, 0.03f);
    g_fontMono     = loadMono(22.0f);

    // Load vector icon fonts: Lucide (UI icons) & PromptFont (PC / Xbox / PS4-5 button prompts)
    g_fontLucide  = nullptr;
    g_fontPrompts = nullptr;
    if (!g_moduleDir.empty()) {
        const std::string lucidePath = g_moduleDir + "\\icons\\lucide.ttf";
        if (GetFileAttributesA(lucidePath.c_str()) != INVALID_FILE_ATTRIBUTES) {
            static ImVector<ImWchar> s_lucideRanges;
            s_lucideRanges.clear();
            ImFontGlyphRangesBuilder b;
            static constexpr const char* kLucideList[] = {
                icons::lucide::kHeart, icons::lucide::kShield, icons::lucide::kWind, icons::lucide::kClock,
                icons::lucide::kDollar, icons::lucide::kPhone, icons::lucide::kWrench, icons::lucide::kCar,
                icons::lucide::kCrosshair, icons::lucide::kLock, icons::lucide::kCheck, icons::lucide::kWarning,
                icons::lucide::kCamera, icons::lucide::kReset, icons::lucide::kGlobe, icons::lucide::kFolder,
                icons::lucide::kSliders, icons::lucide::kPower, icons::lucide::kStar, icons::lucide::kArrowUD,
                icons::lucide::kArrowLR, icons::lucide::kGamepad, icons::lucide::kKeyboard, icons::lucide::kMouse,
                icons::lucide::kPlus, icons::lucide::kTrash, icons::lucide::kCloseX, icons::lucide::kPlane,
                icons::lucide::kBike, icons::lucide::kUser, icons::lucide::kLayoutGrid, icons::lucide::kSettings,
                icons::lucide::kCommand, icons::lucide::kCog, icons::lucide::kGauge, icons::lucide::kDisc,
                icons::lucide::kZap, icons::lucide::kFlame, icons::lucide::kPalette, icons::lucide::kVolume,
                icons::lucide::kUtensils, icons::lucide::kShirt, icons::lucide::kTrophy, icons::lucide::kEye,
                icons::lucide::kUsers, icons::lucide::kPackage, icons::lucide::kTag, icons::lucide::kSparkles,
                icons::lucide::kStore,
                icons::lucide::kScissors, icons::lucide::kShip, icons::lucide::kHamburger, icons::lucide::kTractor,
                icons::lucide::kDrumstick, icons::lucide::kHouse, icons::lucide::kSiren, icons::lucide::kSwords,
                icons::lucide::kBanknote, icons::lucide::kHospital, icons::lucide::kDices, icons::lucide::kPizza,
                icons::lucide::kFlag, icons::lucide::kSave, icons::lucide::kPenTool, icons::lucide::kMapPin,
                icons::lucide::kMusic, icons::lucide::kMartini, icons::lucide::kTruck, icons::lucide::kDumbbell,
                icons::lucide::kSprayCan, icons::lucide::kSkull, icons::lucide::kHelpCircle, icons::lucide::kDoorOpen,
                icons::lucide::kBuilding, icons::lucide::kHotel, icons::lucide::kLandmark, icons::lucide::kTicket,
                icons::lucide::kMotorbike, icons::lucide::kGlasses, icons::lucide::kCarFront, icons::lucide::kMic,
                icons::lucide::kHeadphones, icons::lucide::kBomb, icons::lucide::kCrown, icons::lucide::kLeaf,
                icons::lucide::kBriefcase, icons::lucide::kSpade, icons::lucide::kBot, icons::lucide::kTarget,
                icons::lucide::kFuel, icons::lucide::kShell, icons::lucide::kMagnet, icons::lucide::kChevronsUp,
                icons::lucide::kBrush
            };
            for (const char* g : kLucideList) b.AddText(g);
            b.BuildRanges(&s_lucideRanges);

            ImFontConfig icfg{};
            icfg.OversampleH        = 2;
            icfg.OversampleV        = 2;
            icfg.PixelSnapH         = true;
            icfg.RasterizerMultiply = 1.15f;
            g_fontLucide = io.Fonts->AddFontFromFileTTF(lucidePath.c_str(), 28.0f, &icfg, s_lucideRanges.Data);
        }

        const std::string promptPath = g_moduleDir + "\\icons\\promptfont.ttf";
        if (GetFileAttributesA(promptPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
            static ImVector<ImWchar> s_promptRanges;
            s_promptRanges.clear();
            ImFontGlyphRangesBuilder b;
            static constexpr const char* kPromptList[] = {
                icons::prompt::kMouseLmb, icons::prompt::kMouseRmb, icons::prompt::kMouseWheel, icons::prompt::kMouseDrag,
                icons::prompt::kKeyEnter, icons::prompt::kKeyBack, icons::prompt::kKeyTab, icons::prompt::kKeyDel,
                icons::prompt::kXboxA, icons::prompt::kXboxB, icons::prompt::kXboxX, icons::prompt::kXboxY,
                icons::prompt::kXboxLB, icons::prompt::kXboxRB, icons::prompt::kXboxLT, icons::prompt::kXboxRT,
                icons::prompt::kXboxView, icons::prompt::kXboxMenu,
                icons::prompt::kPsCross, icons::prompt::kPsCircle, icons::prompt::kPsSquare, icons::prompt::kPsTriangle,
                icons::prompt::kPsL1, icons::prompt::kPsR1, icons::prompt::kPsL2, icons::prompt::kPsR2,
                icons::prompt::kPsShare, icons::prompt::kPsOptions,
                icons::prompt::kDPad, icons::prompt::kDPadUD, icons::prompt::kDPadLR,
                icons::prompt::kStickL, icons::prompt::kStickR, icons::prompt::kClickL3, icons::prompt::kClickR3,
                icons::prompt::kStarFilled, icons::prompt::kStarEmpty
            };
            for (const char* g : kPromptList) b.AddText(g);
            b.BuildRanges(&s_promptRanges);

            ImFontConfig pcfg{};
            pcfg.OversampleH        = 2;
            pcfg.OversampleV        = 2;
            pcfg.PixelSnapH         = true;
            pcfg.RasterizerMultiply = 1.12f;
            g_fontPrompts = io.Fonts->AddFontFromFileTTF(promptPath.c_str(), 28.0f, &pcfg, s_promptRanges.Data);
        }
        modlog::Info("[ImGuiHost] Vector icon fonts loaded: Lucide=%s, PromptFont=%s",
                     g_fontLucide ? "OK" : "MISSING", g_fontPrompts ? "OK" : "MISSING");
    }

    if (!g_fontRegular) {
        g_fontRegular = io.Fonts->AddFontDefault();
    }
    if (!g_fontBold)     g_fontBold     = g_fontRegular;
    if (!g_fontTitle)    g_fontTitle    = g_fontBold;
    if (!g_fontSubtitle) g_fontSubtitle = g_fontBold;
    if (!g_fontMono)     g_fontMono     = g_fontRegular;
    io.FontDefault = g_fontRegular;
    io.Fonts->Build();
}

bool InitImGuiOnce(IDirect3DDevice9* dev) {
    if (g_imguiReady) return true;
    if (!dev) return false;

    HWND hwnd = sa::rw::GetGameWindow();
    if (!hwnd || !IsWindow(hwnd)) {
        D3DDEVICE_CREATION_PARAMETERS cp{};
        if (SUCCEEDED(dev->GetCreationParameters(&cp)) && cp.hFocusWindow) {
            hwnd = cp.hFocusWindow;
        }
    }
    if (!hwnd || !IsWindow(hwnd)) return false;

    g_hwnd = hwnd;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // Never clutter GTA SA directory with imgui.ini!
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

    LoadUnicodeFonts();

    if (!ImGui_ImplWin32_Init(g_hwnd)) return false;
    if (!ImGui_ImplDX9_Init(dev)) {
        ImGui_ImplWin32_Shutdown();
        return false;
    }

    if (!g_origWndProc) {
        g_origWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&HookedWndProc)));
    }

    g_imguiReady  = true;
    g_api.isReady = true;
    if (auto* bus = modbus::GetBus()) {
        bus->imguiApi = &g_api;
    }
    modlog::Info("[ImGuiHost] Initialized Dear ImGui DX9 + Unicode TTF fonts cleanly (hwnd=0x%p, dev=0x%p).", g_hwnd, dev);
    return true;
}

void UpdateMouseSnapshot(float sw, float sh) {
    const bool focused  = integrations::sacoop::IsGameWindowFocused();
    const bool inLive3D = (sa::GetGameState() == 9) && !sa::IsPauseMenuActive();
    const float prevX   = g_mouseX;
    const float prevY   = g_mouseY;

    if (g_mouseX <= 0.0f && g_mouseY <= 0.0f) {
        g_mouseX = sw * 0.5f;
        g_mouseY = sh * 0.5f;
    }

    if (focused) {
        auto* dms = sa::GetNewMouseState();
        if (inLive3D) {
            if (!g_prevCursorActive && !g_cursorRequested) {
                // No 3D cursor menu open -> keep cursor parked cleanly at center (never drifts into corners or triggers mouse-mode!)
                g_mouseX = sw * 0.5f;
                g_mouseY = sh * 0.5f;
            } else {
                // In live 3D menus (shops/barber/gym/phone/workshops), integrate DirectInput deltas cleanly
                // matched to Windows OS pointer speed & resolution with spike clamping (zero WM_MOUSEMOVE recenter jitter!)
                static float    s_osSpeedMult = -1.0f;
                static uint32_t s_osSpeedMs   = 0u;
                const uint32_t  nowMs         = GetTickCount();
                if (s_osSpeedMult < 0.0f || (nowMs - s_osSpeedMs) > 4000u) {
                    int winSpeed = 10;
                    SystemParametersInfoA(SPI_GETMOUSESPEED, 0, &winSpeed, 0);
                    winSpeed      = std::clamp(winSpeed, 1, 20);
                    s_osSpeedMult = 0.25f + static_cast<float>(winSpeed - 1) * (1.50f / 19.0f);
                    s_osSpeedMs   = nowMs;
                }
                const float sens = std::clamp(sh / 1080.0f, 0.72f, 1.30f) * 0.62f * s_osSpeedMult;
                float dx = dms ? std::clamp(dms->X * sens, -70.0f, 70.0f) : 0.0f;
                float dy = dms ? std::clamp(-dms->Y * sens, -70.0f, 70.0f) : 0.0f; // GTA SA DirectInput Y is positive UP
                if (std::fabs(dx) > 0.001f || std::fabs(dy) > 0.001f) {
                    g_mouseX = std::clamp(g_mouseX + dx, 0.0f, sw);
                    g_mouseY = std::clamp(g_mouseY + dy, 0.0f, sh);
                    if (g_draggingWorld) {
                        g_dragAccumDx += dx;
                        g_dragAccumDy += dy;
                    }
                }
            }
        } else if (g_hwnd) {
            // In Main Menu / Pause Menu / Loading Screen, OS cursor moves freely -> use exact client coordinates!
            POINT pt{};
            if (GetCursorPos(&pt) && ScreenToClient(g_hwnd, &pt)) {
                RECT rc{};
                GetClientRect(g_hwnd, &rc);
                float cw = static_cast<float>(std::max<LONG>(1, rc.right - rc.left));
                float ch = static_cast<float>(std::max<LONG>(1, rc.bottom - rc.top));
                g_mouseX = std::clamp(static_cast<float>(pt.x) * (sw / cw), 0.0f, sw);
                g_mouseY = std::clamp(static_cast<float>(pt.y) * (sh / ch), 0.0f, sh);
            }
        }
    }

    g_mouseMovedFrame = (std::fabs(g_mouseX - prevX) > 0.35f || std::fabs(g_mouseY - prevY) > 0.35f);

    const bool lmbNow = focused && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
    const bool rmbNow = focused && ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0);

    g_lmbJustPressed = lmbNow && !g_lmbPrev;
    g_rmbJustPressed = rmbNow && !g_rmbPrev;
    g_lmbDown        = lmbNow;
    g_rmbDown        = rmbNow;
    g_lmbPrev        = lmbNow;
    g_rmbPrev        = rmbNow;

    g_overMenu = IsPointOverAnyMenu(g_mouseX, g_mouseY);

    g_hoveredRowFrame = -1;
    for (const auto& rr : g_prevRowRects) {
        if (rr.Contains(g_mouseX, g_mouseY)) {
            g_hoveredRowFrame = rr.rowIdx;
            break;
        }
    }

    if (g_lmbJustPressed && !g_overMenu) {
        g_draggingWorld = true;
        g_dragAccumDx   = 0.0f;
        g_dragAccumDy   = 0.0f;
    } else if (!g_lmbDown) {
        g_draggingWorld = false;
    }

    g_dragDx      = g_dragAccumDx;
    g_dragDy      = g_dragAccumDy;
    g_dragAccumDx = 0.0f;
    g_dragAccumDy = 0.0f;

    // Combine Win32 WM_MOUSEWHEEL + GTA SA DirectInput wheel fallback
    if (std::fabs(g_wheelAccum) < 0.001f) {
        if (auto* dms = sa::GetNewMouseState()) {
            if (dms->wheelUp)        g_wheelAccum += 1.0f;
            else if (dms->wheelDown) g_wheelAccum -= 1.0f;
        }
    }
    g_wheelFrame = g_wheelAccum;
    g_wheelAccum = 0.0f;
    g_prevMouseX = g_mouseX;
    g_prevMouseY = g_mouseY;

    // Centralized per-frame Gamepad polling & dynamic KB+M <-> Xbox / PS4-5 prompt switching
    if (auto* bus = modbus::GetBus()) {
        const auto pad = g_padTracker.Update();
        const bool isBigPic = integrations::gamepad::IsSteamBigPicture();

        bus->gamepad.connected          = pad.connected;
        bus->gamepad.isPlayStation      = pad.isPlayStation;
        bus->gamepad.isBigPicture       = isBigPic;
        bus->gamepad.buttonsDown        = pad.down;
        bus->gamepad.buttonsJustPressed = pad.justPressed;
        bus->gamepad.buttonsRepeated    = pad.repeated;
        bus->gamepad.leftX              = pad.leftX;
        bus->gamepad.leftY              = pad.leftY;
        bus->gamepad.rightX             = pad.rightX;
        bus->gamepad.rightY             = pad.rightY;
        bus->gamepad.leftTrigger        = pad.leftTrigger;
        bus->gamepad.rightTrigger       = pad.rightTrigger;

        const uint8_t padMode = static_cast<uint8_t>(
            pad.isPlayStation ? modbus::InputDeviceMode::PlayStation
                              : modbus::InputDeviceMode::Xbox);

        if (!g_inputModeInitialized) {
            g_inputModeInitialized = true;
            bus->activeInputDevice = (isBigPic && pad.connected)
                ? padMode
                : static_cast<uint8_t>(modbus::InputDeviceMode::KeyboardMouse);
        } else if (focused) {
            if (pad.anyActivity) {
                bus->activeInputDevice = padMode;
                g_mouseActivityAccum   = 0.0f;
            } else {
                const float moveDist = std::fabs(g_mouseX - prevX) + std::fabs(g_mouseY - prevY);
                if (moveDist > 0.35f) g_mouseActivityAccum += moveDist;
                const bool mouseAction = g_lmbJustPressed || g_rmbJustPressed ||
                                         (std::fabs(g_wheelFrame) > 0.05f) ||
                                         (g_mouseActivityAccum > 8.0f);
                if (g_kbActivityFrame || mouseAction) {
                    bus->activeInputDevice = static_cast<uint8_t>(modbus::InputDeviceMode::KeyboardMouse);
                    g_mouseActivityAccum   = 0.0f;
                }
            }
        }
        g_kbActivityFrame = false;
    }
}

HRESULT STDMETHODCALLTYPE HookedReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    if (g_imguiReady) {
        ImGui_ImplDX9_InvalidateDeviceObjects();
    }
    HRESULT hr = g_origReset ? g_origReset(dev, pp) : D3D_OK;
    if (SUCCEEDED(hr) && g_imguiReady) {
        ImGui_ImplDX9_CreateDeviceObjects();
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE HookedPresent(IDirect3DDevice9* dev, const RECT* src, const RECT* dst,
                                        HWND hDestWnd, const RGNDATA* dirty)
{
    if (!g_shuttingDown && dev) {
        if (!g_imguiReady) {
            InitImGuiOnce(dev);
        }
        if (g_imguiReady) {
            // Live font hot-reload requested from Options -> Display -> UI Font (zero restart!)
            if (g_fontRebuildPending) {
                g_fontRebuildPending = false;
                ImGui_ImplDX9_InvalidateDeviceObjects();
                LoadUnicodeFonts();
                ImGui_ImplDX9_CreateDeviceObjects();
            }

            // Apply saved custom GameGxt override (e.g. russian.gxt) once GTA SA reaches frontend/world
            if (g_startupGxtPending && sa::GetGameState() >= 7) {
                g_startupGxtPending = false;
                ApiSetGameGxt(g_startupGxtTarget.c_str(), false);
            }

            const float sw = static_cast<float>(std::max(640, sa::GetScreenWidth()));
            const float sh = static_cast<float>(std::max(448, sa::GetScreenHeight()));

            // Update mouse snapshot & auto .gxt language sync here too (covers loading screens & main menu!)
            SyncLanguageWithGame(false);
            const uint32_t frame = sa::GetFrameCounter();
            if (g_lastInputTickFrame != frame) {
                g_lastInputTickFrame = frame;
                UpdateMouseSnapshot(sw, sh);
                uikit_input::TickFromPresent();
            }

            const bool hasContent = !g_cmds.empty() || !g_curHints.empty() || !g_customToast.body.empty() || g_cursorRequested;
            if (hasContent) {
                ImGui_ImplDX9_NewFrame();
                ImGui_ImplWin32_NewFrame();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = ImVec2(sw, sh);
                ImGui::NewFrame();

                ImDrawList* dl = ImGui::GetForegroundDrawList();
                FlushDrawCommands(dl);
                RenderCustomHelpToast(dl, sw, sh);
                RenderHintBarAndCaptureClicks(dl, sw, sh);
                if (g_cursorRequested && !integrations::sacoop::IsAnyCoopMenuVisible() && !modbus::IsGamepadPromptMode()) {
                    RenderVectorCursor(dl, g_mouseX, g_mouseY);
                }

                ImGui::EndFrame();
                ImGui::Render();

                DWORD prevSrgb = 0;
                dev->GetRenderState(D3DRS_SRGBWRITEENABLE, &prevSrgb);
                dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);

                if (SUCCEEDED(dev->BeginScene())) {
                    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
                    dev->EndScene();
                }

                dev->SetRenderState(D3DRS_SRGBWRITEENABLE, prevSrgb);
            }

            // Commit interactive menu & row bounds for next tick and clear frame queues
            g_prevMenuRects = g_curMenuRects;
            g_curMenuRects.clear();
            g_prevRowRects  = g_curRowRects;
            g_curRowRects.clear();
            g_cmds.clear();
            g_curHints.clear();
            g_curSeq           = 0;
            g_curLayer         = static_cast<int32_t>(modbus::UiLayer::CustomMenu);
            g_prevCursorActive = g_cursorRequested;
            g_cursorRequested  = false;
        }
    }
    return g_origPresent ? g_origPresent(dev, src, dst, hDestWnd, dirty) : D3D_OK;
}

bool PatchVtableSlot(void** vt, size_t index, void* hookFn, void** outOrig) {
    if (!vt) return false;
    DWORD oldProt = 0;
    if (!VirtualProtect(&vt[index], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }
    *outOrig  = vt[index];
    vt[index] = hookFn;
    VirtualProtect(&vt[index], sizeof(void*), oldProt, &oldProt);
    return true;
}

} // namespace

void Init(HMODULE hModule, const char* configuredLangCode, const char* configuredFontId, const char* configuredGameGxt) {
    g_moduleDir      = common::GetModuleDir(hModule);
    g_iniPath        = gtasav_cfg::ResolveIniPath("GTA5UIKit.ini");
    g_configuredLang = NormalizeLangCode(configuredLangCode);
    g_selectedFontId = NormalizeFontId(configuredFontId);

    // Hook CFileMgr::OpenFile inside BOTH CText::Load (0x006A0228) AND CText::LoadMissionText (0x0069FD5A)
    // so russian.gxt & any custom text\*.gxt load cleanly for both main & mission GXT tables!
    g_origTextOpenFile = reinterpret_cast<FnOpenFile>(
        mem::HookCall(0x006A0228, reinterpret_cast<uintptr_t>(&HookedTextLoadOpenFile)));
    g_origMissionTextOpenFile = reinterpret_cast<FnOpenFile>(
        mem::HookCall(0x0069FD5A, reinterpret_cast<uintptr_t>(&HookedMissionTextOpenFile)));

    ScanLanguageFiles();
    ScanAvailableFonts();
    ScanGameGxtFiles();

    if (configuredGameGxt && configuredGameGxt[0]) {
        std::string tgt = ToLowerAscii(TrimStr(configuredGameGxt));
        for (const auto& ge : g_gameGxts) {
            if (ge.fileName == tgt) {
                if (ge.nativeId < 0) {
                    // Custom .gxt (e.g. russian.gxt): set override immediately so GTA SA's own initial CText::Load loads it once cleanly!
                    g_overrideGxtFile = tgt;
                    g_activeGxtFile   = tgt;
                } else {
                    g_startupGxtTarget  = tgt;
                    g_startupGxtPending = true;
                }
                break;
            }
        }
    }

    SyncLanguageWithGame(true);
    LoadThemeFromIni();

    g_api.isReady = true;
    if (auto* bus = modbus::GetBus()) {
        bus->imguiApi = &g_api;
    }
    EnsureAttached();
}

void ReloadFromIni(const char* configuredLangCode, const char* configuredFontId, const char* configuredGameGxt) {
    g_iniPath = gtasav_cfg::ResolveIniPath("GTA5UIKit.ini");
    std::string normLang = NormalizeLangCode(configuredLangCode);
    if (normLang != g_configuredLang) {
        ApiSetLanguageCode(normLang.c_str(), false);
    }
    std::string normFont = NormalizeFontId(configuredFontId);
    if (normFont != g_selectedFontId) {
        ApiSetFontId(normFont.c_str(), false);
    }
    if (configuredGameGxt && configuredGameGxt[0]) {
        std::string normGxt = ToLowerAscii(TrimStr(configuredGameGxt));
        if (normGxt != g_activeGxtFile && normGxt != g_overrideGxtFile) {
            ApiSetGameGxt(normGxt.c_str(), false);
        }
    }
    LoadThemeFromIni();
}

void EnsureAttached() {
    if (g_hooksInstalled || g_shuttingDown) return;
    auto* dev = reinterpret_cast<IDirect3DDevice9*>(sa::rw::GetD3D9Device());
    if (!dev) return;

    void** vt = *reinterpret_cast<void***>(dev);
    if (!vt) return;

    void* origR = nullptr;
    void* origP = nullptr;
    if (PatchVtableSlot(vt, 16, reinterpret_cast<void*>(&HookedReset), &origR) &&
        PatchVtableSlot(vt, 17, reinterpret_cast<void*>(&HookedPresent), &origP))
    {
        g_device         = dev;
        g_vtable         = vt;
        g_origReset      = reinterpret_cast<FnReset>(origR);
        g_origPresent    = reinterpret_cast<FnPresent>(origP);
        g_hooksInstalled = true;
        modlog::Info("[ImGuiHost] Hooked IDirect3DDevice9 Reset (0x%p) & Present (0x%p) cleanly.", origR, origP);
    }
}

void BeginInputTick() {
    EnsureAttached();
    SyncLanguageWithGame(false);
    const uint32_t frame = sa::GetFrameCounter();
    if (g_lastInputTickFrame == frame) return;
    g_lastInputTickFrame = frame;
    const float sw = static_cast<float>(std::max(640, sa::GetScreenWidth()));
    const float sh = static_cast<float>(std::max(448, sa::GetScreenHeight()));
    UpdateMouseSnapshot(sw, sh);
}

void Shutdown() {
    g_shuttingDown = true;
    g_api.isReady  = false;
    if (auto* bus = modbus::GetBus(); bus && bus->imguiApi == &g_api) {
        bus->imguiApi = nullptr;
    }
    if (g_hwnd && g_origWndProc) {
        SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
        g_origWndProc = nullptr;
    }
    if (g_imguiReady) {
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        g_imguiReady = false;
    }
}

} // namespace uikit_imgui
