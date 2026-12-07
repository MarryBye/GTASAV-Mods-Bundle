#pragma once
#include <algorithm>
#include <string>
#include <windows.h>
#include "common_utils.hpp"
#include "gtasav_config.hpp"
#include "ui_kit.hpp"

namespace wcfg {

struct ConfigData {
    bool  useRussian          = true;
    bool  enableLog           = true;
    bool  enable3DAttachments = false; // Optional visual 3D attachments on weapons (OFF by default)
    bool  enableLaserSight    = true;
    bool  enableScopeZoom     = true;
    bool  enableWeaponAudio   = true;
    float audioVolume         = 0.65f;

    bool    enableWeaponWheel   = true;
    uint8_t wheelTriggerMode    = 0;      // 0 = TAB + Scroll, 1 = TAB Only, 2 = Scroll Only, 3 = Off
    int     wheelKey            = VK_TAB; // 9 = TAB (hold for wheel; Mouse Wheel also opens)

    int priceSuppressor    = 2200;
    int priceCompensator   = 1800;
    int priceExtendedMag   = 1600;
    int priceDrumMag       = 3200;
    int priceReflexSight   = 1900;
    int priceTacticalScope = 3400;
    int priceVerticalGrip  = 1500;
    int priceHeavyBarrel   = 2800;
    int priceLaserRed      = 1400;
    int priceLaserGreen    = 1800;

    std::string gameDir;
    std::string modDir;
    std::string iniPath;
};

inline ConfigData& Get() {
    static ConfigData cfg;
    return cfg;
}

inline void Load(HMODULE selfModule) {
    auto& c   = Get();
    c.gameDir = common::GetExeDir();
    if (selfModule) c.modDir = common::GetModuleDir(selfModule);
    c.iniPath = gtasav_cfg::ResolveIniPath("GTA5AmmuNation.ini");

    const char* p       = c.iniPath.c_str();
    const char* featSec = gtasav_cfg::ResolveSection("Weapons",      "Features");
    const char* prcSec  = gtasav_cfg::ResolveSection("WeaponPrices", "Prices");

    std::string lang = common::IniReadString(p, "General", "Language", "rus");
    c.useRussian = (_stricmp(lang.c_str(), "eng") != 0);
    c.enableLog  = common::IniReadBool(p, "General", "EnableLog", true);

    c.enable3DAttachments = common::IniReadBool(p, featSec, "Enable3DAttachments", false);
    c.enableLaserSight    = common::IniReadBool(p, featSec, "EnableLaserSight", true);
    c.enableScopeZoom     = common::IniReadBool(p, featSec, "EnableScopeZoom", true);
    c.enableWeaponAudio   = common::IniReadBool(p, featSec, "EnableWeaponAudio", true);
    c.audioVolume         = std::clamp(common::IniReadFloat(p, featSec, "AudioVolume", 0.65f), 0.1f, 1.0f);

    c.enableWeaponWheel = common::IniReadBool(p, "WeaponWheel", "EnableWeaponWheel", true);
    c.wheelKey          = common::IniReadInt(p, "WeaponWheel", "WheelKey", VK_TAB);
    {
        std::string modeStr = common::IniReadString(p, "WeaponWheel", "WheelTriggerMode", "both");
        if (!c.enableWeaponWheel || _stricmp(modeStr.c_str(), "off") == 0 || modeStr == "3") {
            c.wheelTriggerMode = 3;
        } else if (_stricmp(modeStr.c_str(), "tab") == 0 || modeStr == "1") {
            c.wheelTriggerMode = 1;
        } else if (_stricmp(modeStr.c_str(), "scroll") == 0 || _stricmp(modeStr.c_str(), "wheel") == 0 || modeStr == "2") {
            c.wheelTriggerMode = 2;
        } else {
            c.wheelTriggerMode = 0; // both
        }
        c.enableWeaponWheel = (c.wheelTriggerMode != 3);
    }

    c.priceSuppressor    = common::IniReadInt(p, prcSec, "Suppressor",    2200);
    c.priceCompensator   = common::IniReadInt(p, prcSec, "Compensator",   1800);
    c.priceExtendedMag   = common::IniReadInt(p, prcSec, "ExtendedMag",   1600);
    c.priceDrumMag       = common::IniReadInt(p, prcSec, "DrumMag",       3200);
    c.priceReflexSight   = common::IniReadInt(p, prcSec, "ReflexSight",   1900);
    c.priceTacticalScope = common::IniReadInt(p, prcSec, "TacticalScope", 3400);
    c.priceVerticalGrip  = common::IniReadInt(p, prcSec, "VerticalGrip",  1500);
    c.priceHeavyBarrel   = common::IniReadInt(p, prcSec, "HeavyBarrel",   2800);
    c.priceLaserRed      = common::IniReadInt(p, prcSec, "LaserRed",      1400);
    c.priceLaserGreen    = common::IniReadInt(p, prcSec, "LaserGreen",    1800);

#ifndef GTASAV_UNIFIED_BUILD
    ui::SetUseRussian(c.useRussian);
#endif
}

inline void SetWheelTriggerMode(uint8_t mode, bool persistIni = true) {
    auto& c = Get();
    c.wheelTriggerMode  = (mode <= 3u) ? mode : 0u;
    c.enableWeaponWheel = (c.wheelTriggerMode != 3u);
    if (persistIni && !c.iniPath.empty()) {
        static constexpr const char* kNames[4] = {"both", "tab", "scroll", "off"};
        WritePrivateProfileStringA("WeaponWheel", "EnableWeaponWheel", c.enableWeaponWheel ? "1" : "0", c.iniPath.c_str());
        WritePrivateProfileStringA("WeaponWheel", "WheelTriggerMode", kNames[c.wheelTriggerMode], c.iniPath.c_str());
    }
}

} // namespace wcfg
