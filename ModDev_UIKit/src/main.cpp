#include <algorithm>
#include <cstring>
#include <string>
#include <windows.h>
#include "common_utils.hpp"
#include "gtasav_config.hpp"
#include "hud_overhaul.hpp"
#include "imgui_host.hpp"
#include "input_system.hpp"
#include "log.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"
#include "ui_kit.hpp"
#include "vanilla_restyle.hpp"

namespace uikit {

namespace {

HMODULE g_selfModule = nullptr;

struct UiKitBootCfg {
    std::string lang;
    std::string font;
    std::string gameGxt;
};

UiKitBootCfg ReadConfigToBus(HMODULE hModule, bool isInitialBoot) {
    const std::string ini = gtasav_cfg::ResolveIniPath("GTA5UIKit.ini");
    const char* p = ini.c_str();
    const char* featSec = gtasav_cfg::ResolveSection("UI", "Features");

    std::string lang    = common::IniReadString(p, "General", "Language", "auto");
    std::string font    = common::IniReadString(p, "General", "Font",     "preset:segoe");
    std::string gameGxt = common::IniReadString(p, "General", "GameGxt",  "");
    bool isAuto = (_stricmp(lang.c_str(), "auto") == 0 || lang.empty());
    bool useRus = (_stricmp(lang.c_str(), "rus") == 0 || _stricmp(lang.c_str(), "ru") == 0);

    std::string unit = common::IniReadString(p, "General", "SpeedUnit", "mph");
    bool useMph = (_stricmp(unit.c_str(), "kmh") != 0);

    float rawScale = common::IniReadFloat(p, "General", "UIScale", 1.0f);
    if (rawScale <= 0.0f) rawScale = 1.0f;
    float uiScale = std::clamp(rawScale, 0.70f, 1.40f);

    bool restyleVanilla   = common::IniReadBool(p, featSec, "RestyleVanillaMenus",     true);
    bool restyleHelp      = common::IniReadBool(p, featSec, "RestyleHelpBoxes",        true);
    bool restyleHud       = common::IniReadBool(p, featSec, "RestyleHud",              true);
    bool restyleSubs      = common::IniReadBool(p, featSec, "RestyleSubtitles",        true);
    bool restyleLoad      = common::IniReadBool(p, featSec, "RestyleLoadingScreen",    true);
    bool restyleCrosshair = common::IniReadBool(p, featSec, "RestyleCrosshair",        true);
    bool otsAimCam        = common::IniReadBool(p, featSec, "OverTheShoulderCam",      true);
    bool enableRadioWheel    = common::IniReadBool(p, featSec, "EnableRadioWheel",        true);
    bool enableInteriorRadar = common::IniReadBool(p, featSec, "InteriorRadar",           true);
    bool enableDynamicBlips  = common::IniReadBool(p, featSec, "DynamicRadarBlips",       true);
    bool enableVectorRadar   = common::IniReadBool(p, featSec, "VectorRadar",             true);
    int  radioWheelMode      = common::IniReadInt (p, featSec, "RadioWheelMode",          0);
    int  radioWheelKey    = common::IniReadInt (p, featSec, "RadioWheelKey",           'R');
    bool interceptText    = common::IniReadBool(p, featSec, "InterceptAllVanillaText", true);
    bool interceptRects   = common::IniReadBool(p, featSec, "InterceptVanillaRects",   true);
    bool enableLog        = common::IniReadBool(p, "General", "EnableLog",             true);
    std::string promptIcons = common::IniReadString(p, "Controls", "PromptIcons",      "auto");
    uint8_t glyphOverride = static_cast<uint8_t>(modbus::GlyphOverrideMode::Auto);
    if (_stricmp(promptIcons.c_str(), "kb") == 0 || _stricmp(promptIcons.c_str(), "pc") == 0) {
        glyphOverride = static_cast<uint8_t>(modbus::GlyphOverrideMode::ForceKB);
    } else if (_stricmp(promptIcons.c_str(), "xbox") == 0) {
        glyphOverride = static_cast<uint8_t>(modbus::GlyphOverrideMode::ForceXbox);
    } else if (_stricmp(promptIcons.c_str(), "ps") == 0 || _stricmp(promptIcons.c_str(), "playstation") == 0) {
        glyphOverride = static_cast<uint8_t>(modbus::GlyphOverrideMode::ForcePlayStation);
    }
    std::string coopProf = common::IniReadString(p, "Coop", "ProfileName", "");

    modlog::Enabled() = enableLog;
    if (isInitialBoot) {
        modlog::Init(hModule, gtasav_cfg::IsUnifiedIniActive() ? "GTASAV" : "GTA5UIKit");
    }

    if (isInitialBoot) {
        ui::SetUseRussian(useRus);
    }
    ui::Theme().uiScale = uiScale;

    if (auto* bus = modbus::GetBus()) {
        bus->uiKitInstalled          = true;
        if (isInitialBoot) {
            bus->useRussian          = useRus;
            bus->gxtIsRussian        = false;
        }
        bus->autoLanguage            = isAuto;
        bus->useMph                  = useMph;
        bus->uiScale                 = uiScale;
        bus->restyleVanillaMenus     = restyleVanilla;
        bus->restyleHelpBoxes        = restyleHelp;
        bus->restyleHud              = restyleHud;
        bus->restyleSubtitles        = restyleSubs;
        bus->restyleLoadingScreen    = restyleLoad;
        bus->restyleCrosshair        = restyleCrosshair;
        bus->overTheShoulderCam      = otsAimCam;
        bus->enableRadioWheel        = enableRadioWheel;
        bus->enableInteriorRadar     = enableInteriorRadar;
        bus->enableDynamicRadarBlips = enableDynamicBlips;
        bus->enableVectorRadar       = enableVectorRadar;
        bus->radioWheelTriggerMode   = static_cast<uint8_t>(std::clamp(radioWheelMode, 0, 3));
        bus->radioWheelKey           = (radioWheelKey > 0 && radioWheelKey < 255) ? radioWheelKey : 'R';
        bus->uikitSetRadioWheelMode  = [](uint8_t mode) {
            uint8_t clamped = std::min<uint8_t>(mode, 3u);
            if (auto* b = modbus::GetBus()) {
                b->radioWheelTriggerMode = clamped;
                b->enableRadioWheel      = (clamped != 3u);
            }
            const std::string iniPath = gtasav_cfg::ResolveIniPath("GTA5UIKit.ini");
            const char* sec = gtasav_cfg::ResolveSection("UI", "Features");
            char buf[12];
            std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(clamped));
            WritePrivateProfileStringA(sec, "RadioWheelMode", buf, iniPath.c_str());
        };
        bus->interceptAllVanillaText = interceptText;
        bus->interceptVanillaRects   = interceptRects;
        bus->glyphOverride           = glyphOverride;
        std::strncpy(bus->coopProfileName, coopProf.c_str(), sizeof(bus->coopProfileName) - 1);
        bus->coopProfileName[sizeof(bus->coopProfileName) - 1] = '\0';
    }

    modlog::Info("UIKit config %s (Lang=%s, Font=%s, Gxt='%s', Unit=%s, Scale=%.2f, Menus=%d, Help=%d, Hud=%d, Subs=%d, Load=%d, CoopProfile='%s').",
                 isInitialBoot ? "loaded" : "reloaded",
                 lang.c_str(), font.c_str(), gameGxt.c_str(), useMph ? "mph" : "kmh", uiScale,
                 restyleVanilla ? 1 : 0, restyleHelp ? 1 : 0, restyleHud ? 1 : 0,
                 restyleSubs ? 1 : 0, restyleLoad ? 1 : 0,
                 integrations::sacoop::GetPlayerProfileName(coopProf.c_str()).c_str());
    return {lang, font, gameGxt};
}

} // namespace

void ReloadConfig() {
    if (!g_selfModule) return;
    UiKitBootCfg cfg = ReadConfigToBus(g_selfModule, false);
    uikit_imgui::ReloadFromIni(cfg.lang.c_str(), cfg.font.c_str(), cfg.gameGxt.c_str());
}

void InitCore(HMODULE hModule) {
    g_selfModule = hModule;
    gtasav_cfg::Init(hModule);
    gtasav_cfg::ReloadModuleFlags();
    UiKitBootCfg cfg = ReadConfigToBus(hModule, true);
    if (!sa::IsSA10US()) {
        modlog::Info("[UIKit] ERROR: Unsupported GTA SA exe! Requires 1.0 US (Hoodlum).");
        return;
    }
    uikit_imgui::Init(hModule, cfg.lang.c_str(), cfg.font.c_str(), cfg.gameGxt.c_str());
    uikit_input::Init(hModule);
    gtasav_cfg::BindToSharedBus();
    gtasav_cfg::RegisterReloadCallback(&ReloadConfig);
}

void InstallHooks() {
    if (!sa::IsSA10US()) return;
    uikit_hud::InstallHooks();
    uikit_restyle::InstallHooks();
}

void Init(HMODULE hModule) {
    InitCore(hModule);
    InstallHooks();
}

void Shutdown() {
    uikit_hud::Shutdown();
    uikit_input::Shutdown();
    uikit_imgui::Shutdown();
    if (auto* bus = modbus::GetBus()) {
        bus->vanillaMenuOpen    = false;
        bus->storyPhonePriority = false;
    }
}

} // namespace uikit

#ifndef GTASAV_UNIFIED_BUILD
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        uikit::Init(hModule);
    } else if (reason == DLL_PROCESS_DETACH) {
        uikit::Shutdown();
    }
    return TRUE;
}
#endif
