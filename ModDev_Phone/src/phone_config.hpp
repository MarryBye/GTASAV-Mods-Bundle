#pragma once
#include <algorithm>
#include <cstring>
#include <string>
#include <windows.h>
#include "common_utils.hpp"
#include "gtasav_config.hpp"

namespace pcfg {

struct PhoneConfig {
    bool useRussian             = true;
    int  phoneKey               = VK_F6;
    int  coopPlayerListKey      = VK_F2;
    int  wantedClearCooldownSec = 600;
    int  wantedClearMaxStars    = 3;
    int  wantedClearCostPerStar = 500;
    int  medicHealCost          = 400;
    int  medicCooldownSec       = 180;
    bool enableClothesShopUI    = true;
    bool enableAutoOutfits      = true;
    int  phoneTheme             = 0;
    int  ringtoneId             = 0;
    bool enableKeyBeeps         = true;
    bool enablePhoneAnim        = true;
    bool silentMode             = false;
    bool enableLog              = true;
    std::string gameDir;
    std::string modDir;
};

inline PhoneConfig& Get() {
    static PhoneConfig c;
    return c;
}

inline void SaveSettings() {
    const auto& c = Get();
    if (c.modDir.empty()) return;
    const std::string ini  = gtasav_cfg::ResolveIniPath("GTA5Phone.ini");
    const char* p          = ini.c_str();
    const char* setSec     = gtasav_cfg::ResolveSection("PhoneSettings", "Settings");
    const char* wardSec    = gtasav_cfg::ResolveSection("PhoneWardrobe", "Wardrobe");
    common::IniWriteInt(p, setSec,  "Theme",             c.phoneTheme);
    common::IniWriteInt(p, setSec,  "Ringtone",          c.ringtoneId);
    common::IniWriteInt(p, setSec,  "KeyBeeps",          c.enableKeyBeeps    ? 1 : 0);
    common::IniWriteInt(p, setSec,  "PhoneAnim",         c.enablePhoneAnim   ? 1 : 0);
    common::IniWriteInt(p, setSec,  "SilentMode",        c.silentMode        ? 1 : 0);
    common::IniWriteInt(p, wardSec, "EnableAutoOutfits", c.enableAutoOutfits ? 1 : 0);
}

inline void Load(HMODULE hModule) {
    auto& c = Get();
    c.gameDir = common::GetExeDir();
    if (hModule) c.modDir = common::GetModuleDir(hModule);
    const std::string ini = gtasav_cfg::ResolveIniPath("GTA5Phone.ini");
    const char* p       = ini.c_str();
    const char* mainSec = gtasav_cfg::ResolveSection("Phone",         "General");
    const char* contSec = gtasav_cfg::ResolveSection("PhoneContacts", "Contacts");
    const char* wardSec = gtasav_cfg::ResolveSection("PhoneWardrobe", "Wardrobe");
    const char* setSec  = gtasav_cfg::ResolveSection("PhoneSettings", "Settings");

    std::string lang = common::IniReadString(p, "General", "Language", "rus");
    c.useRussian             = (_stricmp(lang.c_str(), "eng") != 0);
    c.phoneKey               = common::IniReadInt(p, mainSec, "PhoneKey", VK_F6);
    c.coopPlayerListKey      = common::IniReadInt(p, "Coop",  "PlayerListKey", VK_F2);
    c.wantedClearCooldownSec = std::max<int>(30, common::IniReadInt(p, contSec, "WantedClearCooldownSec", 600));
    c.wantedClearMaxStars    = std::clamp<int>(common::IniReadInt(p, contSec, "WantedClearMaxStars", 3), 1, 6);
    c.wantedClearCostPerStar = std::max<int>(0, common::IniReadInt(p, contSec, "WantedClearCostPerStar", 500));
    c.medicHealCost          = std::max<int>(0, common::IniReadInt(p, contSec, "MedicHealCost", 400));
    c.medicCooldownSec       = std::max<int>(10, common::IniReadInt(p, contSec, "MedicCooldownSec", 180));
    c.enableClothesShopUI    = common::IniReadBool(p, wardSec, "EnableClothesShopUI", true);
    c.enableAutoOutfits      = common::IniReadBool(p, wardSec, "EnableAutoOutfits",   true);
    c.phoneTheme             = std::clamp<int>(common::IniReadInt(p, setSec, "Theme",    0), 0, 3);
    c.ringtoneId             = std::clamp<int>(common::IniReadInt(p, setSec, "Ringtone", 0), 0, 3);
    c.enableKeyBeeps         = common::IniReadBool(p, setSec, "KeyBeeps",   true);
    c.enablePhoneAnim        = common::IniReadBool(p, setSec, "PhoneAnim",  true);
    c.silentMode             = common::IniReadBool(p, setSec, "SilentMode", false);
    c.enableLog              = common::IniReadBool(p, "General", "EnableLog", true);
}

} // namespace pcfg
