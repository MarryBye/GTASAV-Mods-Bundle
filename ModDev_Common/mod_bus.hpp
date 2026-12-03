#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <windows.h>

// ============================================================================
// Cross-ASI Shared Service Bus, ImGui Host Bridge, Input Priority & Registry
// (Pure C-ABI over process-local shared memory — Zero Static DLL Deps!)
// ============================================================================
namespace modbus {

constexpr uint32_t BUS_MAGIC        = 0x47544135u; // 'GTA5'
constexpr uint32_t BUS_VERSION      = 10;
constexpr int      MAX_PANEL_CLAIMS = 16;
constexpr int      MAX_PHONE_ADDONS = 24;

// Centralized Input Priority Levels (Rule 1d):
//   1 = StoryPhone   (native GTA SA incoming call prompt — owns TAB, never blocked!)
//   2 = ModalMenu    (Phone, Shops, Workshops, Inventory, Vanilla CMenuSystem — locks CJ controls)
//   3 = QuickOverlay (Weapon Wheel — yields to StoryPhone & ModalMenu)
//   4 = PassiveHud   (HelpToast, HUD overlays — never blocks CJ movement)
enum class InputPriority : uint8_t {
    StoryPhone   = 1,
    ModalMenu    = 2,
    QuickOverlay = 3,
    PassiveHud   = 4
};

// Z-ordered render layers inside GTA5UIKit's unified Dear ImGui host
enum class UiLayer : int32_t {
    LoadingScreen = 0,
    HudBase       = 10,
    Subtitles     = 20,
    VanillaMenu   = 30,
    CustomMenu    = 40,
    HelpToast     = 50,
    RadialWheel   = 60,
    FrontendMenu  = 70,
    HintBar       = 80,
    Cursor        = 95
};

// Typography roles rendered from ImGui's Unicode TTF font atlas
enum class FontRole : uint8_t {
    Regular  = 0,
    Bold     = 1,
    Title    = 2,
    Subtitle = 3,
    Mono     = 4
};

// Crisp vector icons drawn natively via ImDrawList (DPI-independent, zero external icon fonts!)
enum class VectorIcon : uint8_t {
    None = 0,
    MouseLmb,
    MouseRmb,
    MouseWheel,
    MouseDrag,
    ArrowUpDown,
    ArrowLeftRight,
    KeyEnter,
    KeyBack,
    KeyTab,
    KeyPill,       // Generic rounded keycap around keyTextUtf8
    StarFilled,
    StarOutline,
    Heart,
    Shield,
    Lungs,
    Clock,
    Dollar,
    Phone,
    Wrench,
    Car,
    Weapon,
    Lock,
    Check,
    Warning,
    Camera,
    Reset,
    Globe,
    Folder,
    Sliders,
    Power
};

// Standard clickable HintBar action IDs (GTA V-style bottom interactive pills!)
enum HintAction : int32_t {
    HINT_NONE     = 0,
    HINT_ACCEPT   = 1,
    HINT_BACK     = 2,
    HINT_PREV_TAB = 3,
    HINT_NEXT_TAB = 4,
    HINT_LEFT     = 5,
    HINT_RIGHT    = 6,
    HINT_UP       = 7,
    HINT_DOWN     = 8,
    HINT_DELETE   = 9,
    HINT_RESET_CAM= 10,
    HINT_ZOOM_IN  = 11,
    HINT_ZOOM_OUT = 12,
    HINT_CUSTOM_1 = 100,
    HINT_CUSTOM_2 = 101,
    HINT_CUSTOM_3 = 102
};

// Pure C-ABI Dear ImGui rendering & input bridge hosted by GTA5UIKit.asi
struct ImGuiApi {
    bool isReady;
    uint8_t _pad[3];

    void  (__cdecl* setLayer)(int32_t zLayer);
    void  (__cdecl* drawRect)(float x, float y, float w, float h, uint32_t rgba, float rounding);
    void  (__cdecl* drawRectGradient)(float x, float y, float w, float h,
                                      uint32_t colTL, uint32_t colTR, uint32_t colBR, uint32_t colBL);
    void  (__cdecl* drawBorder)(float x, float y, float w, float h, float thickness, uint32_t rgba, float rounding);
    void  (__cdecl* drawLine)(float x1, float y1, float x2, float y2, float thickness, uint32_t rgba);
    void  (__cdecl* drawText)(float x, float y, float maxW, const char* utf8,
                              uint8_t role, float fontPx, uint8_t align, uint32_t rgba, bool shadow);
    void  (__cdecl* drawWrappedText)(float x, float y, float maxW, const char* utf8,
                                     uint8_t role, float fontPx, uint32_t rgba, float lineGapPx);
    float (__cdecl* measureTextWidth)(const char* utf8, uint8_t role, float fontPx);
    int   (__cdecl* measureWrappedLines)(float maxW, const char* utf8, uint8_t role, float fontPx, float* outHeightPx);
    void  (__cdecl* drawRwTexture)(void* rwTex, float x, float y, float w, float h, uint32_t tintRgba, float rounding);
    void  (__cdecl* drawArc)(float cx, float cy, float rIn, float rOut, float a0, float a1, int steps, uint32_t rgba);
    void  (__cdecl* drawDisc)(float cx, float cy, float r, int steps, uint32_t rgba);
    void  (__cdecl* drawTriangle)(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t rgba);
    void  (__cdecl* drawVectorIcon)(uint8_t iconId, float cx, float cy, float sizePx, uint32_t rgba);
    void  (__cdecl* drawKeyCap)(const char* keyLabelUtf8, uint8_t iconId, float x, float y, float hPx,
                                uint32_t bgRgba, uint32_t borderRgba, uint32_t textRgba, float* outWidthPx);
    void  (__cdecl* pushClipRect)(float x, float y, float w, float h);
    void  (__cdecl* popClipRect)();

    // Interactive layout, cursor, clickable GTA V HintBar & 3D shop camera drag/zoom state
    void  (__cdecl* registerInteractiveRect)(float x, float y, float w, float h);
    void  (__cdecl* registerRowRect)(int32_t rowIdx, float x, float y, float w, float h);
    bool  (__cdecl* getHoveredRow)(int32_t* outRowIdx, bool* outMouseMoved);
    void  (__cdecl* requestCursor)(bool show);
    void  (__cdecl* pushHintPill)(int32_t actionId, uint8_t iconId, const char* keyTextUtf8, const char* labelUtf8);
    bool  (__cdecl* consumeHintClick)(int32_t actionId);
    void  (__cdecl* getMouseState)(float* outX, float* outY, float* outWheel,
                                   bool* outLmbDown, bool* outLmbJustPressed,
                                   bool* outRmbDown, bool* outRmbJustPressed,
                                   bool* outOverMenu,
                                   float* outDragDx, float* outDragDy, bool* outDraggingWorld);
    void  (__cdecl* pushCustomHelpToast)(const char* titleUtf8, const char* bodyUtf8,
                                         uint8_t tone, uint32_t durationMs);
    bool  (__cdecl* popTypedChar)(uint32_t* outCodepoint);

    // Aligned multi-line layout & pluggable .gxt / lang\*.ini localization (v7)
    void  (__cdecl* drawWrappedTextAligned)(float x, float y, float maxW, const char* utf8,
                                            uint8_t role, float fontPx, uint8_t align,
                                            uint32_t rgba, float lineGapPx);
    int   (__cdecl* measureWrappedBounds)(float maxW, const char* utf8, uint8_t role,
                                          float fontPx, float lineGapPx,
                                          float* outMaxLineW, float* outTotalH);
    const char* (__cdecl* translateText)(const char* engKey, const char* rusFallback, const char* engFallback);
    int   (__cdecl* getLanguageCount)();
    bool  (__cdecl* getLanguageInfo)(int idx, char* outCode, int codeCap, char* outNameUtf8, int nameCap);
    const char* (__cdecl* getActiveLanguageCode)();
    const char* (__cdecl* getConfiguredLanguageCode)();
    void  (__cdecl* setLanguageCode)(const char* code, bool persistIni);

    // Live Custom Font Picker (fonts\*.ttf/*.otf + built-in presets) & Game text\*.gxt Loader (v8)
    int   (__cdecl* getFontCount)();
    bool  (__cdecl* getFontInfo)(int idx, char* outId, int idCap, char* outNameUtf8, int nameCap);
    const char* (__cdecl* getActiveFontId)();
    void  (__cdecl* setFontId)(const char* fontId, bool persistIni);
    int   (__cdecl* getGameGxtCount)();
    bool  (__cdecl* getGameGxtInfo)(int idx, char* outFile, int fileCap, char* outNameUtf8, int nameCap);
    const char* (__cdecl* getActiveGameGxt)();
    void  (__cdecl* setGameGxt)(const char* gxtFile, bool persistIni);
};

using FnBoolNoArgs  = bool(__cdecl*)();
using FnVoidNoArgs  = void(__cdecl*)();
using FnVoidBool    = void(__cdecl*)(bool);
using FnVoidBoolInt = void(__cdecl*)(bool, int);
using FnIntNoArgs   = int(__cdecl*)();
using FnIntInt      = int(__cdecl*)(int);
using FnBoolIntInt  = bool(__cdecl*)(int, int);
using FnVoidCharInt = void(__cdecl*)(char*, int);

struct PanelClaim {
    char         titlePrefix[16];
    FnBoolNoArgs isActiveFn;
};

struct PhoneAddonEntry {
    char         id[32];
    char         labelRus[64];
    char         labelEng[64];
    char         badgeRus[32];
    char         badgeEng[32];
    uint8_t      section; // 0 = Main Menu, 1 = Contacts, 2 = Quick Actions
    uint8_t      _pad[3];
    FnVoidBool   onActivate; // arg: bool fromPhone
    FnBoolNoArgs isOpen;
};

struct SharedBus {
    uint32_t magic;
    uint32_t version;

    // --- 0. Unified Dear ImGui Host Bridge (owned by GTA5UIKit.asi) ---
    ImGuiApi* imguiApi;

    // --- 1. Global UI Kit Theme, Config & Input Priority ---
    bool     uiKitInstalled;
    bool     useRussian;
    bool     gxtIsRussian;
    bool     autoLanguage;
    char     activeLangCode[16];
    bool     useMph;
    bool     restyleVanillaMenus;
    bool     restyleHelpBoxes;
    bool     restyleHud;
    bool     restyleSubtitles;
    bool     restyleLoadingScreen;
    bool     restyleCrosshair;
    bool     overTheShoulderCam;
    bool     enableRadioWheel;
    int      radioWheelKey;
    float    uiScale;
    char     coopProfileName[48];
    uint32_t menuInputUnlockMs;
    uint32_t postCloseShieldMs;
    bool     storyPhonePriority;
    bool     vanillaMenuOpen;

    // --- 2. Panel Claim Table ---
    int        panelClaimCount;
    PanelClaim panelClaims[MAX_PANEL_CLAIMS];

    // --- 3. Phone Module Registration ---
    bool         phoneInstalled;
    int          phoneKey;
    FnBoolNoArgs phoneIsOpen;
    FnVoidNoArgs phoneClose;
    FnVoidNoArgs phoneReturnToMain;

    // --- 4. Garage / Mechanic / Dealership Registration ---
    bool         garageInstalled;
    FnVoidBool   garageOpenMechanic;
    FnVoidBool   garageOpenDealership;
    FnVoidBool   garageOpenInsurance;
    FnBoolNoArgs garageIsAnyMenuOpen;
    FnIntNoArgs  garageGetOwnedCount;
    FnIntNoArgs  garageGetWreckedCount;

    // --- 5. Food & Spare Armor Inventory Registration ---
    bool          inventoryInstalled;
    FnVoidBoolInt inventoryOpenMenu;
    FnBoolNoArgs  inventoryIsMenuOpen;
    FnIntInt      inventoryGetArmorCount;
    FnIntInt      inventoryGetArmorMax;
    FnBoolIntInt  inventoryAddArmor;
    FnIntNoArgs   inventoryGetTotalFood;
    FnIntNoArgs   inventoryGetArmorUsedCap;
    FnIntNoArgs   inventoryGetArmorMaxCap;
    FnIntInt      inventoryGetArmorWeight;
    FnIntInt      inventoryGetArmorPrice;

    // --- 6. Weapons / Ammu-Nation Registration ---
    bool          weaponsInstalled;
    FnBoolNoArgs  weaponsIsAnyMenuOpen;
    FnIntNoArgs   weaponsGetOwnedCount;
    FnVoidCharInt weaponsGetSummary;

    // --- 7. Progression / Rank System Registration ---
    bool          progressionInstalled;
    int           playerRank;
    int           playerTotalXp;
    int           playerLevelXp;
    int           playerNextLevelXp;
    FnBoolNoArgs  progressionIsMenuOpen;
    FnVoidBool    progressionOpenMenu;
    FnVoidNoArgs  progressionPulseHud;

    // --- 8. Generic Third-Party Phone Addons ---
    int             phoneAddonCount;
    PhoneAddonEntry phoneAddons[MAX_PHONE_ADDONS];
};

inline void InitBusDefaults(SharedBus* bus) {
    std::memset(bus, 0, sizeof(SharedBus));
    bus->magic                = BUS_MAGIC;
    bus->version              = BUS_VERSION;
    bus->useRussian           = false;
    bus->autoLanguage         = true;
    std::strcpy(bus->activeLangCode, "en");
    bus->useMph               = true;
    bus->uiScale              = 1.0f;
    bus->restyleVanillaMenus  = true;
    bus->restyleHelpBoxes     = true;
    bus->restyleHud           = true;
    bus->restyleSubtitles     = true;
    bus->restyleLoadingScreen = true;
    bus->restyleCrosshair     = true;
    bus->overTheShoulderCam   = true;
    bus->enableRadioWheel     = true;
    bus->radioWheelKey        = 'R';
    bus->phoneKey             = VK_F6;
    bus->playerRank           = 1;
    bus->playerNextLevelXp    = 200;
}

inline SharedBus* GetBus() {
    static SharedBus* s_bus = nullptr;
    if (s_bus) return s_bus;

    static SharedBus s_fallback{};
    auto useFallback = [&]() -> SharedBus* {
        if (s_fallback.magic != BUS_MAGIC || s_fallback.version != BUS_VERSION) {
            InitBusDefaults(&s_fallback);
        }
        s_bus = &s_fallback;
        return s_bus;
    };

    char mapName[96];
    std::snprintf(mapName, sizeof(mapName), "Local\\GTASA_GTA5ModSuite_Bus_v%u_%lu",
                  BUS_VERSION, static_cast<unsigned long>(GetCurrentProcessId()));

    HANDLE hMap = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                     0, sizeof(SharedBus), mapName);
    if (!hMap) return useFallback();

    bool alreadyExists = (GetLastError() == ERROR_ALREADY_EXISTS);
    void* view = MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedBus));
    if (!view) {
        CloseHandle(hMap);
        return useFallback();
    }

    auto* bus = reinterpret_cast<SharedBus*>(view);
    if (!alreadyExists || bus->magic != BUS_MAGIC || bus->version != BUS_VERSION) {
        InitBusDefaults(bus);
    }
    s_bus = bus;
    return s_bus;
}

inline ImGuiApi* GetImGui() {
    if (SharedBus* b = GetBus(); b && b->imguiApi && b->imguiApi->isReady) {
        return b->imguiApi;
    }
    return nullptr;
}

inline void RegisterPanelClaim(const char* titlePrefix, FnBoolNoArgs isActiveFn = nullptr) {
    SharedBus* b = GetBus();
    if (!b || !titlePrefix || !titlePrefix[0]) return;
    for (int i = 0; i < b->panelClaimCount; ++i) {
        if (_stricmp(b->panelClaims[i].titlePrefix, titlePrefix) == 0) {
            b->panelClaims[i].isActiveFn = isActiveFn;
            return;
        }
    }
    if (b->panelClaimCount >= MAX_PANEL_CLAIMS) return;
    auto& dst = b->panelClaims[b->panelClaimCount++];
    std::strncpy(dst.titlePrefix, titlePrefix, sizeof(dst.titlePrefix) - 1);
    dst.titlePrefix[sizeof(dst.titlePrefix) - 1] = '\0';
    dst.isActiveFn = isActiveFn;
}

inline bool IsPanelClaimed(const char* panelTitle) {
    SharedBus* b = GetBus();
    if (!b || !panelTitle || !panelTitle[0]) return false;
    for (int i = 0; i < b->panelClaimCount; ++i) {
        const auto& c = b->panelClaims[i];
        size_t len = std::strlen(c.titlePrefix);
        if (len > 0 && _strnicmp(panelTitle, c.titlePrefix, len) == 0) {
            if (!c.isActiveFn || c.isActiveFn()) return true;
        }
    }
    return false;
}

inline bool RegisterPhoneAddon(const PhoneAddonEntry& entry) {
    SharedBus* b = GetBus();
    if (!b || !entry.id[0]) return false;
    for (int i = 0; i < b->phoneAddonCount; ++i) {
        if (std::strcmp(b->phoneAddons[i].id, entry.id) == 0) {
            b->phoneAddons[i] = entry;
            return true;
        }
    }
    if (b->phoneAddonCount >= MAX_PHONE_ADDONS) return false;
    b->phoneAddons[b->phoneAddonCount++] = entry;
    return true;
}

inline bool IsAnyModalMenuOpen(const char* exceptOwner = nullptr) {
    SharedBus* b = GetBus();
    if (!b) return false;
    auto check = [&](const char* name, bool installed, FnBoolNoArgs fn) {
        if (!installed || !fn) return false;
        if (exceptOwner && std::strcmp(exceptOwner, name) == 0) return false;
        return fn();
    };
    if (check("phone",       b->phoneInstalled,       b->phoneIsOpen))         return true;
    if (check("garage",      b->garageInstalled,      b->garageIsAnyMenuOpen)) return true;
    if (check("inventory",   b->inventoryInstalled,   b->inventoryIsMenuOpen)) return true;
    if (check("weapons",     b->weaponsInstalled,     b->weaponsIsAnyMenuOpen))return true;
    if (check("progression", b->progressionInstalled, b->progressionIsMenuOpen))return true;
    if (b->vanillaMenuOpen && (!exceptOwner || std::strcmp(exceptOwner, "vanilla") != 0)) {
        return true;
    }
    for (int i = 0; i < b->phoneAddonCount; ++i) {
        const auto& a = b->phoneAddons[i];
        if (a.isOpen && (!exceptOwner || std::strcmp(exceptOwner, a.id) != 0)) {
            if (a.isOpen()) return true;
        }
    }
    return false;
}

inline InputPriority GetHighestActiveInputPriority(const char* exceptModalOwner = nullptr) {
    SharedBus* b = GetBus();
    if (b && b->storyPhonePriority) return InputPriority::StoryPhone;
    if (IsAnyModalMenuOpen(exceptModalOwner)) return InputPriority::ModalMenu;
    return InputPriority::PassiveHud;
}

inline bool IsStoryPhoneBlocking() {
    SharedBus* b = GetBus();
    return b && b->storyPhonePriority;
}

inline int GetPhoneKey() {
    SharedBus* b = GetBus();
    return (b && b->phoneKey > 0) ? b->phoneKey : VK_F6;
}

inline int GetPlayerRank() {
    SharedBus* b = GetBus();
    return (b && b->playerRank >= 1) ? b->playerRank : 1;
}

inline bool IsRankUnlocked(int requiredRank) {
    return requiredRank <= 1 || GetPlayerRank() >= requiredRank;
}

inline void PulseProgressionHud() {
    if (SharedBus* b = GetBus(); b && b->progressionInstalled && b->progressionPulseHud) {
        b->progressionPulseHud();
    }
}

} // namespace modbus
