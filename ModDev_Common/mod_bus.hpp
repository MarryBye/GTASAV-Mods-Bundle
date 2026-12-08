#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <windows.h>
#include "input_actions.hpp"

// ============================================================================
// Cross-ASI Shared Service Bus, ImGui Host Bridge, Input Priority & Registry
// (Pure C-ABI over process-local shared memory — Zero Static DLL Deps!)
// ============================================================================
namespace modbus {

constexpr uint32_t BUS_MAGIC        = 0x47544135u; // 'GTA5'
constexpr uint32_t BUS_VERSION      = 17;
constexpr int      MAX_PANEL_CLAIMS = 16;
constexpr int      MAX_PHONE_ADDONS = 24;

// Active input prompt device (auto-switches live on KB+M vs Gamepad input, respects Steam Big Picture)
enum class InputDeviceMode : uint8_t {
    KeyboardMouse = 0,
    Xbox          = 1,
    PlayStation   = 2
};

// User-configurable prompt icon override in Options -> Controls
enum class GlyphOverrideMode : uint8_t {
    Auto             = 0,
    ForceKB          = 1,
    ForceXbox        = 2,
    ForcePlayStation = 3,
    Count            = 4
};

// Pure C-ABI per-frame unified Gamepad state (polled once per frame by GTA5UIKit.asi)
struct GamepadBusState {
    bool     connected;
    bool     isPlayStation;
    bool     isBigPicture;
    uint8_t  _pad0;
    uint32_t buttonsDown;
    uint32_t buttonsJustPressed;
    uint32_t buttonsRepeated;
    float    leftX;
    float    leftY;
    float    rightX;
    float    rightY;
    float    leftTrigger;
    float    rightTrigger;
};

// Built-in UI Theme Presets (live-switchable in Options -> Theme & UI)
enum class ThemePreset : uint8_t {
    ModernSA         = 0, // Classic modernized dark GTA SA with subtle silver border
    GtaVBlue         = 1, // Iconic GTA V deep blue header, borderless dark body
    MidnightGlass    = 2, // Deep indigo gradient + frosted glass sheen & cyan accents
    ViceNeon         = 3, // Authentic 80s GTA Vice City: hot pink, electric cyan & sunset gold!
    WarmNoir         = 4, // Obsidian charcoal + crimson headers & warm ivory typography
    MinimalFrameless = 5, // Ultra-clean frameless dark matte high-contrast style
    GroveStreet      = 6, // Iconic Los Santos Grove Street emerald green & street stripes
    CyberGold        = 7, // High-voltage cyberpunk yellow & electric cyan tech aesthetic
    Custom           = 8, // Activated automatically when user tweaks individual colors/styles
    PresetCount      = 8  // Number of selectable built-in presets (0..7; 8 = Custom)
};

// Granular customizable UI Theme Fields (used by ImGuiApi::setThemeField / getThemeSwatchName)
enum class ThemeField : uint8_t {
    ShowBorders     = 0, // 0=Off, 1=On
    HeaderGradient  = 1, // 0=Off, 1=Subtle, 2=Vivid
    GlassStyle      = 2, // 0=Solid, 1=Gradient, 2=Frosted Glass
    Rounding        = 3, // 0=Sharp(0px), 1=Subtle(4px), 2=Modern(8px), 3=Soft(12px)
    OpacityPct      = 4, // 60..100
    HeaderColor     = 5, // Swatch index
    BgColor         = 6, // Swatch index
    AccentColor     = 7, // Swatch index
    TextColor       = 8, // Swatch index
    GreenColor      = 9, // ~g~ / Success swatch index
    YellowColor     = 10,// ~y~ / Warning swatch index
    RedColor        = 11,// ~r~ / Danger swatch index
    BlueColor       = 12,// ~b~ / Info swatch index
    HudStyle        = 13,// 0=Minimalist, 1=Extended (ornamental themed HUD frames & patterns!)
    Decoration      = 14,// 0=None, 1=Tactical, 2=Vice 80s Neon, 3=Street Stripes, 4=Cyber Tech, 5=Noir Classic
    BorderWidth     = 15,// 0=Thin(1px), 1=Medium(1.5px), 2=Bold(2.2px), 3=Heavy(3.0px)
    RadarShape      = 16,// 0=Square (GTA V), 1=Circle (GTA IV / Vice City)
    VitalsLayout    = 17 // 0=On Radar (bars / GTA IV ring), 1=Top-Right (Classic SA / VC)
};

// Independent UI Decoration presets (bind automatically to Theme presets, yet freely mixable!)
enum class UiDecoration : uint8_t {
    None          = 0,
    Tactical      = 1,
    ViceNeon80s   = 2,
    GroveStripes  = 3,
    CyberTech     = 4,
    NoirClassic   = 5,
    Count         = 6
};

// Pure C-ABI live theme state synchronized across ALL suite modules + vanilla UI interceptor
struct UiThemeState {
    uint8_t  presetId;
    uint8_t  showBorders;
    uint8_t  headerGradient;
    uint8_t  glassStyle;
    uint8_t  roundingIdx;
    uint8_t  opacityPct;
    uint8_t  headerColorIdx;
    uint8_t  bgColorIdx;
    uint8_t  accentColorIdx;
    uint8_t  textColorIdx;
    uint8_t  greenColorIdx;
    uint8_t  yellowColorIdx;
    uint8_t  redColorIdx;
    uint8_t  blueColorIdx;
    uint8_t  hudStyle;        // 0 = Minimalist, 1 = Extended
    uint8_t  decorationId;    // UiDecoration (0..5)
    uint8_t  borderWidthIdx;  // 0..3 -> 1.0, 1.5, 2.2, 3.0 px
    uint8_t  radarShape;      // 0 = Square, 1 = Circle
    uint8_t  vitalsLayout;    // 0 = On Radar, 1 = Top-Right
    uint8_t  _pad0;

    // Resolved live packed 0xRRGGBBAA colors (computed centrally by GTA5UIKit!)
    float    roundingPx;
    float    borderWidthPx;
    uint32_t bgBody;
    uint32_t bgBodyBottom;
    uint32_t bgHeader;
    uint32_t bgHeaderRight;
    uint32_t bgFooter;
    uint32_t borderSubtle;
    uint32_t divider;
    uint32_t selectFill;
    uint32_t accentStrip;
    uint32_t textTitle;
    uint32_t textNormal;
    uint32_t textSelected;
    uint32_t textCol;
    uint32_t textSuccess;
    uint32_t textWarning;
    uint32_t textDanger;
    uint32_t textInfo;
    uint32_t textPurple;
};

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

// Vector icons rendered from Lucide TTF (UI icons) and PromptFont TTF (PC / Xbox / PS4-5 prompts)
enum class VectorIcon : uint8_t {
    None = 0,
    // PC Mouse & Keyboard (PromptFont)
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
    // UI Icons (Lucide)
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
    Power,
    Gamepad,
    Keyboard,
    Plus,
    Trash,
    CloseX,
    Plane,
    Bike,
    User,
    LayoutGrid,
    Settings,
    Command,
    Cog,
    Gauge,
    Disc,
    Zap,
    Flame,
    Palette,
    Audio,
    Utensils,
    Shirt,
    Trophy,
    Eye,
    Users,
    Package,
    Tag,
    Sparkles,
    Store,
    // Xbox Controller Prompts (PromptFont)
    XboxA,
    XboxB,
    XboxX,
    XboxY,
    XboxLB,
    XboxRB,
    XboxLT,
    XboxRT,
    XboxView,
    XboxMenu,
    // PlayStation 4/5 Controller Prompts (PromptFont)
    PsCross,
    PsCircle,
    PsSquare,
    PsTriangle,
    PsL1,
    PsR1,
    PsL2,
    PsR2,
    PsShare,
    PsOptions,
    // Shared Controller Sticks & D-Pad (PromptFont)
    PadDPad,
    PadDPadUD,
    PadDPadLR,
    PadLS,
    PadRS,
    PadL3,
    PadR3,
    // Extended Map, Venue & Mission Icons (Lucide)
    Scissors,
    Ship,
    Hamburger,
    Tractor,
    Drumstick,
    House,
    Siren,
    Swords,
    Banknote,
    Hospital,
    Dices,
    Pizza,
    Flag,
    Save,
    PenTool,
    MapPin,
    Music,
    Martini,
    Truck,
    Dumbbell,
    SprayCan,
    Skull,
    HelpCircle,
    DoorOpen,
    Building,
    Hotel,
    Landmark,
    Ticket,
    Motorbike,
    Glasses,
    CarFront,
    Mic,
    Headphones,
    Bomb,
    Crown,
    Leaf,
    Briefcase,
    Spade,
    Bot,
    Target,
    Fuel,
    Shell,
    Magnet,
    ChevronsUp,
    Brush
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
    HINT_SAVE_SETTINGS    = 13,
    HINT_DISCARD_SETTINGS = 14,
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

    // Universal Mixed-Language Text Decoder & Live Theme Customization API (v11)
    void  (__cdecl* decodeText)(const char* raw, char* outUtf8, int outCap);
    void  (__cdecl* applyThemePreset)(uint8_t presetId, bool persistIni);
    void  (__cdecl* setThemeField)(uint8_t fieldId, int32_t value, bool persistIni);
    void  (__cdecl* resetThemeDefaults)(bool persistIni);
    const char* (__cdecl* getThemePresetName)(uint8_t presetId);
    const char* (__cdecl* getThemeSwatchName)(uint8_t fieldId, int32_t idx);
    int   (__cdecl* getThemeSwatchCount)(uint8_t fieldId);

    // Unified Input Device & Controller Glyph Mode API (v13)
    void  (__cdecl* setGlyphOverride)(uint8_t overrideMode, bool persistIni);
};

using FnBoolNoArgs  = bool(__cdecl*)();
using FnVoidNoArgs  = void(__cdecl*)();
using FnVoidBool    = void(__cdecl*)(bool);
using FnVoidBoolInt = void(__cdecl*)(bool, int);
using FnIntNoArgs   = int(__cdecl*)();
using FnIntInt      = int(__cdecl*)(int);
using FnBoolIntInt  = bool(__cdecl*)(int, int);
using FnVoidCharInt = void(__cdecl*)(char*, int);
using FnVoidCStr    = void(__cdecl*)(const char*);
using FnVoidCStrBool = void(__cdecl*)(const char*, bool);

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

    // --- 0. Unified Dear ImGui Host Bridge & Input Engine (owned by GTA5UIKit.asi) ---
    ImGuiApi*        imguiApi;
    input::InputApi* inputApi;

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
    bool     enableInteriorRadar;
    bool     enableDynamicRadarBlips;
    bool     enableVectorRadar;
    int      radioWheelKey;
    bool     interceptAllVanillaText;
    bool     interceptVanillaRects;
    float    uiScale;
    UiThemeState theme;
    char     coopProfileName[48];
    uint32_t menuInputUnlockMs;
    uint32_t postCloseShieldMs;
    bool     storyPhonePriority;
    bool     vanillaMenuOpen;

    // --- 1b. Unified Input Device Mode & Gamepad State (v13) ---
    uint8_t         activeInputDevice; // InputDeviceMode (0=KB+M, 1=Xbox, 2=PlayStation)
    uint8_t         glyphOverride;     // GlyphOverrideMode (0=Auto, 1=KB, 2=Xbox, 3=PS)
    uint8_t         _padInput[2];
    GamepadBusState gamepad;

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
    FnVoidNoArgs garageOpenWorkshop;
    FnBoolNoArgs garageIsAnyMenuOpen;
    FnIntNoArgs  garageGetOwnedCount;
    FnIntNoArgs  garageGetWreckedCount;
    bool         hasPersonalVehicle;
    int32_t      personalVehHandle;
    float        personalVehX;
    float        personalVehY;
    float        personalVehZ;

    // --- 5. Food & Spare Armor Inventory Registration ---
    bool          inventoryInstalled;
    FnVoidBoolInt inventoryOpenMenu;
    FnVoidNoArgs  inventoryOpenFoodShop;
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
    uint8_t       weaponWheelTriggerMode; // 0 = TAB + Scroll, 1 = TAB Only, 2 = Scroll Only, 3 = Off
    uint8_t       radioWheelTriggerMode;  // 0 = TAB/R + Scroll, 1 = TAB/R Only, 2 = Scroll Only, 3 = Off
    uint8_t       _padWeapons[1];
    void          (__cdecl* weaponsSetWheelMode)(uint8_t mode);
    void          (__cdecl* uikitSetRadioWheelMode)(uint8_t mode);
    FnVoidNoArgs  weaponsOpenAmmu;
    FnBoolNoArgs  weaponsIsAnyMenuOpen;
    FnIntNoArgs   weaponsGetOwnedCount;
    FnVoidCharInt weaponsGetSummary;
    FnVoidBool    weaponsRenderActiveWeaponStatsCard;
    FnVoidBool    garageRenderVehicleStatsCard;

    // --- 7. Progression / Rank System Registration ---
    bool          progressionInstalled;
    int           playerRank;
    int           playerTotalXp;
    int           playerLevelXp;
    int           playerNextLevelXp;
    FnBoolNoArgs  progressionIsMenuOpen;
    FnVoidBool    progressionOpenMenu;
    FnVoidNoArgs  progressionPulseHud;
    FnVoidNoArgs  progressionSetMaxRank;

    // --- 8. Generic Third-Party Phone Addons ---
    int             phoneAddonCount;
    PhoneAddonEntry phoneAddons[MAX_PHONE_ADDONS];

    // --- 9. Unified Suite Live Config Reload & Cheat/CLEO Reload Bridge (v17) ---
    FnVoidNoArgs    suiteReloadConfig;
    FnVoidCStr      queueReloadCheat;
    FnVoidCStrBool  queueCleoReload;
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
    bus->enableRadioWheel        = true;
    bus->enableInteriorRadar     = true;
    bus->enableDynamicRadarBlips = true;
    bus->enableVectorRadar       = true;
    bus->radioWheelTriggerMode= 0;
    bus->radioWheelKey        = 'R';
    bus->interceptAllVanillaText = true;
    bus->interceptVanillaRects   = true;
    bus->theme.presetId       = 0;
    bus->theme.hudStyle       = 0; // 0 = GTA V / VI minimalist frameless, 1 = GTA SA Classic (ImGui)
    bus->theme.decorationId   = 1; // Tactical brackets default
    bus->theme.borderWidthIdx = 0; // Thin (1.0px) default
    bus->theme.radarShape     = 0; // Square (GTA V) default
    bus->theme.vitalsLayout   = 0; // On Radar default
    bus->theme.showBorders    = 1;
    bus->theme.headerGradient = 1;
    bus->theme.glassStyle     = 0;
    bus->theme.roundingIdx    = 1;
    bus->theme.opacityPct     = 84;
    bus->theme.roundingPx     = 4.5f;
    bus->theme.borderWidthPx  = 1.15f;
    bus->theme.bgBody         = 0x08080ACCu;
    bus->theme.bgBodyBottom   = 0x0E1016CCu;
    bus->theme.bgHeader       = 0x040406EEu;
    bus->theme.bgHeaderRight  = 0x10131BEEu;
    bus->theme.bgFooter       = 0x060608C6u;
    bus->theme.borderSubtle   = 0xB9B9C076u;
    bus->theme.divider        = 0xAFAFB65Fu;
    bus->theme.selectFill     = 0xE1E1E63Au;
    bus->theme.accentStrip    = 0xF2F2F5FFu;
    bus->theme.textTitle      = 0xF2F2F5FFu;
    bus->theme.textNormal     = 0xCCCCD0FFu;
    bus->theme.textSelected   = 0xFFFFFFFFu;
    bus->theme.textCol        = 0xAFAFB4FFu;
    bus->theme.textSuccess    = 0x73E882FFu;
    bus->theme.textWarning    = 0xF0D05CFFu;
    bus->theme.textDanger     = 0xEE5656FFu;
    bus->theme.textInfo       = 0x69B2FAFFu;
    bus->theme.textPurple     = 0xC686F8FFu;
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

inline input::InputApi* GetInput() {
    if (SharedBus* b = GetBus(); b && b->inputApi && b->inputApi->isReady) {
        return b->inputApi;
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
    SharedBus* b = GetBus();
    if (!b || !b->progressionInstalled) return true;
    return requiredRank <= 1 || GetPlayerRank() >= requiredRank;
}

inline bool TriggerSuiteConfigReload() {
    if (SharedBus* b = GetBus(); b && b->suiteReloadConfig) {
        b->suiteReloadConfig();
        return true;
    }
    return false;
}

inline bool QueueReloadCheat(const char* cheatCode) {
    if (!cheatCode || !cheatCode[0]) return false;
    if (SharedBus* b = GetBus(); b && b->queueReloadCheat) {
        b->queueReloadCheat(cheatCode);
        return true;
    }
    return false;
}

inline bool QueueCleoReload(const char* folderPath, bool restartAfterStop) {
    if (!folderPath || !folderPath[0]) return false;
    if (SharedBus* b = GetBus(); b && b->queueCleoReload) {
        b->queueCleoReload(folderPath, restartAfterStop);
        return true;
    }
    return false;
}

inline void PulseProgressionHud() {
    if (SharedBus* b = GetBus(); b && b->progressionInstalled && b->progressionPulseHud) {
        b->progressionPulseHud();
    }
}

inline InputDeviceMode GetActiveInputDevice() {
    SharedBus* b = GetBus();
    if (!b) return InputDeviceMode::KeyboardMouse;
    switch (static_cast<GlyphOverrideMode>(b->glyphOverride)) {
        case GlyphOverrideMode::ForceKB:          return InputDeviceMode::KeyboardMouse;
        case GlyphOverrideMode::ForceXbox:        return InputDeviceMode::Xbox;
        case GlyphOverrideMode::ForcePlayStation: return InputDeviceMode::PlayStation;
        default:
            return static_cast<InputDeviceMode>(b->activeInputDevice);
    }
}

inline bool IsGamepadPromptMode() {
    return GetActiveInputDevice() != InputDeviceMode::KeyboardMouse;
}

inline const GamepadBusState* GetGamepad() {
    SharedBus* b = GetBus();
    return b ? &b->gamepad : nullptr;
}

} // namespace modbus
