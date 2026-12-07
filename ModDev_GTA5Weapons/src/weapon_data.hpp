#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>
#include "integrations/limit_adjusters.hpp"
#include "integrations/modloader.hpp"
#include "log.hpp"
#include "sa_sdk.hpp"

namespace wdata {

enum class WeaponCategory : uint8_t {
    Melee = 0,
    Pistols,
    SMGs,
    Rifles,
    Snipers,
    Heavy,
    Shotguns,
    Thrown,
    Special, // Spraycan, Fire Extinguisher, Camera, NV/Thermal Goggles, Parachute, Detonator + addon gear
    Armor
};

constexpr int kWheelCategoryCount = 9;

enum class AudioClass : uint8_t {
    None = 0,
    Pistol,
    SMG,
    Rifle,
    Shotgun,
    Sniper
};

constexpr uint32_t SUP_SUPPRESSOR = 1u << 0;
constexpr uint32_t SUP_COMPENSATOR= 1u << 1;
constexpr uint32_t SUP_EXT_MAG    = 1u << 2;
constexpr uint32_t SUP_DRUM_MAG   = 1u << 3;
constexpr uint32_t SUP_REFLEX     = 1u << 4;
constexpr uint32_t SUP_SCOPE      = 1u << 5;
constexpr uint32_t SUP_GRIP       = 1u << 6;
constexpr uint32_t SUP_HEAVY_BRL  = 1u << 7;
constexpr uint32_t SUP_LASER      = 1u << 8;

// Exact DFF-calibrated local mount profile (measured directly from models\gta3.img geometry!)
// Local weapon clump axes: +X = barrel forward, +Y = lateral, +Z = up
struct MountProfile {
    float rx, ry, rz;
    float mx, my, mz;
    float barrelRadius;
    float suppressorLen;
    float scopeX;
    float scopeRailDz;
    float gripX;
    float gripUnderDz;
    float magX;
    float magHalfX;
    float magTopZ;
    float magBotZ;
    float laserX;
    float laserSideDy;
};

struct WeaponDef {
    uint32_t       id             = 0;
    int32_t        modelId        = 0;
    int32_t        modelId2       = 0;
    uint8_t        gtaSlot        = 0;
    bool           usesAmmo       = false;
    bool           sharesSlotAmmo = false;
    bool           soldInShop     = false;
    bool           hasVisualMount = false;
    bool           isAddon        = false;
    WeaponCategory category       = WeaponCategory::Melee;
    AudioClass     audioClass     = AudioClass::None;
    std::string    nameRus;
    std::string    nameEng;
    int            buyPrice       = 0;
    int            initAmmo       = 0;
    int            ammoPackCount  = 0;
    int            ammoPackPrice  = 0;
    int            maxAmmo        = 0;
    float          modPriceMult   = 1.0f;
    uint32_t       supportMask    = 0;
    MountProfile   mount{};
};

constexpr MountProfile kNoMount = {};

struct StaticWeaponDef {
    uint32_t       id;
    int32_t        modelId;
    int32_t        modelId2;
    uint8_t        gtaSlot;
    bool           usesAmmo;
    bool           sharesSlotAmmo;
    bool           soldInShop;
    bool           hasVisualMount;
    WeaponCategory category;
    AudioClass     audioClass;
    const char*    nameRus;
    const char*    nameEng;
    int            buyPrice;
    int            initAmmo;
    int            ammoPackCount;
    int            ammoPackPrice;
    int            maxAmmo;
    float          modPriceMult;
    uint32_t       supportMask;
    MountProfile   mount;
};

constexpr StaticWeaponDef kVanillaWeapons[] = {
    // --- MELEE / UNARMED / GIFTS (Slots 0, 1, 10 — NO ammo) ---
    {0, 0, 0, 0, false, false, false, false, WeaponCategory::Melee, AudioClass::None,
     "Кулаки", "Unarmed", 0, 0, 0, 0, 0, 1.0f, 0, kNoMount},
    {1, 331, 0, 0, false, false, true, false, WeaponCategory::Melee, AudioClass::None,
     "Кастет", "Brass Knuckles", 120, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {2, 333, 0, 1, false, false, false, false, WeaponCategory::Melee, AudioClass::None,
     "Клюшка", "Golf Club", 0, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {3, 334, 0, 1, false, false, false, false, WeaponCategory::Melee, AudioClass::None,
     "Дубинка", "Nightstick", 0, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {4, 335, 0, 1, false, false, true, false, WeaponCategory::Melee, AudioClass::None,
     "Нож", "Knife", 180, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {5, 336, 0, 1, false, false, true, false, WeaponCategory::Melee, AudioClass::None,
     "Бита", "Baseball Bat", 150, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {6, 337, 0, 1, false, false, false, false, WeaponCategory::Melee, AudioClass::None,
     "Лопата", "Shovel", 0, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {7, 338, 0, 1, false, false, false, false, WeaponCategory::Melee, AudioClass::None,
     "Кий", "Pool Cue", 0, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {8, 339, 0, 1, false, false, true, false, WeaponCategory::Melee, AudioClass::None,
     "Катана", "Katana", 650, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {9, 341, 0, 1, false, false, true, false, WeaponCategory::Melee, AudioClass::None,
     "Бензопила", "Chainsaw", 900, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {10, 321, 0, 10, false, false, false, false, WeaponCategory::Melee, AudioClass::None,
     "Фиол. дилдо", "Purple Dildo", 0, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {11, 322, 0, 10, false, false, false, false, WeaponCategory::Melee, AudioClass::None,
     "Дилдо", "Dildo", 0, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {12, 323, 0, 10, false, false, false, false, WeaponCategory::Melee, AudioClass::None,
     "Вибратор", "Vibrator", 0, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {13, 324, 0, 10, false, false, false, false, WeaponCategory::Melee, AudioClass::None,
     "Серебр. вибратор", "Silver Vibrator", 0, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {14, 325, 0, 10, false, false, false, false, WeaponCategory::Melee, AudioClass::None,
     "Цветы", "Flowers", 0, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {15, 326, 0, 10, false, false, false, false, WeaponCategory::Melee, AudioClass::None,
     "Трость", "Cane", 0, 1, 0, 0, 1, 1.0f, 0, kNoMount},

    // --- PISTOLS (Slot 2, Shared Ammo) ---
    {22, 346, 0, 2, true, true, true, true, WeaponCategory::Pistols, AudioClass::Pistol,
     "9 мм", "9mm Pistol", 350, 51, 34, 60, 600, 1.0f,
     SUP_SUPPRESSOR | SUP_COMPENSATOR | SUP_EXT_MAG | SUP_REFLEX | SUP_HEAVY_BRL | SUP_LASER,
     {0.023f, 0.025f, 0.073f,  0.240f, 0.039f, 0.108f,  0.013f, 0.15f,
      0.10f, 0.017f,  0.15f, -0.020f,  0.026f, 0.016f, -0.025f, -0.060f,  0.17f, 0.016f}},

    {23, 347, 0, 2, true, true, true, true, WeaponCategory::Pistols, AudioClass::Pistol,
     "9 мм с глуш.", "Silenced 9mm", 650, 51, 34, 70, 600, 1.0f,
     SUP_EXT_MAG | SUP_REFLEX | SUP_HEAVY_BRL | SUP_LASER,
     {0.025f, 0.024f, 0.079f,  0.360f, 0.046f, 0.133f,  0.014f, 0.13f,
      0.11f, 0.013f,  0.17f, -0.020f,  0.026f, 0.016f, -0.025f, -0.060f,  0.18f, 0.017f}},

    {24, 348, 0, 2, true, true, true, true, WeaponCategory::Pistols, AudioClass::Pistol,
     "Desert Eagle", "Desert Eagle", 1400, 28, 14, 120, 600, 1.15f,
     SUP_SUPPRESSOR | SUP_COMPENSATOR | SUP_EXT_MAG | SUP_REFLEX | SUP_HEAVY_BRL | SUP_LASER,
     {0.030f, 0.025f, 0.091f,  0.353f, 0.013f, 0.090f,  0.016f, 0.17f,
      0.14f, 0.030f,  0.20f, -0.025f,  0.052f, 0.018f, -0.045f, -0.072f,  0.24f, 0.019f}},

    // --- SHOTGUNS (Slot 3, Shared Ammo) ---
    {25, 349, 0, 3, true, true, true, true, WeaponCategory::Shotguns, AudioClass::Shotgun,
     "Дробовик", "Pump Shotgun", 950, 24, 16, 120, 320, 1.15f,
     SUP_SUPPRESSOR | SUP_COMPENSATOR | SUP_REFLEX | SUP_GRIP | SUP_HEAVY_BRL | SUP_LASER,
     {0.10f, 0.036f, 0.112f,  0.80f, -0.048f, 0.219f,  0.017f, 0.19f,
      0.24f, 0.028f,  0.46f, -0.035f, 0.48f, 0.14f, -0.025f, -0.055f,  0.58f, 0.022f}},

    {26, 350, 0, 3, true, true, true, true, WeaponCategory::Shotguns, AudioClass::Shotgun,
     "Обрез", "Sawnoff", 1250, 20, 12, 130, 320, 1.15f,
     SUP_HEAVY_BRL | SUP_LASER,
     {0.08f, 0.00f, 0.12f,  0.56f, 0.00f, 0.15f,  0.020f, 0.16f,
      0.18f, 0.025f,  0.30f, -0.03f,  0.32f, 0.10f, -0.025f, -0.055f,  0.38f, 0.025f}},

    {27, 351, 0, 3, true, true, true, true, WeaponCategory::Shotguns, AudioClass::Shotgun,
     "Боевой дробовик", "Combat Shotgun", 2900, 28, 21, 200, 320, 1.25f,
     SUP_SUPPRESSOR | SUP_COMPENSATOR | SUP_EXT_MAG | SUP_DRUM_MAG | SUP_REFLEX | SUP_GRIP | SUP_HEAVY_BRL | SUP_LASER,
     {0.12f, 0.015f, 0.145f,  0.73f, -0.035f, 0.19f,  0.019f, 0.20f,
      0.24f, 0.038f,  0.44f, -0.045f, 0.28f, 0.035f, 0.04f, -0.07f,  0.56f, 0.024f}},

    // --- SMGs (Slot 4, Shared Ammo) ---
    {28, 352, 0, 4, true, true, true, true, WeaponCategory::SMGs, AudioClass::SMG,
     "Micro-SMG", "Micro-SMG", 800, 150, 100, 150, 1500, 1.10f,
     SUP_SUPPRESSOR | SUP_COMPENSATOR | SUP_EXT_MAG | SUP_DRUM_MAG | SUP_REFLEX | SUP_HEAVY_BRL | SUP_LASER,
     {-0.004f, 0.027f, 0.073f,  0.244f, 0.005f, 0.095f,  0.015f, 0.16f,
      0.08f, 0.044f,  0.15f, -0.035f,  0.062f, 0.024f, -0.055f, -0.272f,  0.17f, 0.020f}},

    {32, 372, 0, 4, true, true, true, true, WeaponCategory::SMGs, AudioClass::SMG,
     "Tec-9", "Tec-9", 750, 150, 100, 140, 1500, 1.10f,
     SUP_SUPPRESSOR | SUP_COMPENSATOR | SUP_EXT_MAG | SUP_DRUM_MAG | SUP_REFLEX | SUP_HEAVY_BRL | SUP_LASER,
     {0.040f, 0.031f, 0.088f,  0.409f, 0.015f, 0.115f,  0.016f, 0.16f,
      0.12f, 0.032f,  0.28f, -0.035f,  0.195f, 0.025f, 0.040f, -0.238f,  0.30f, 0.022f}},

    {29, 353, 0, 4, true, true, true, true, WeaponCategory::SMGs, AudioClass::SMG,
     "MP5", "MP5", 2400, 120, 90, 220, 1500, 1.25f,
     SUP_SUPPRESSOR | SUP_COMPENSATOR | SUP_EXT_MAG | SUP_DRUM_MAG | SUP_REFLEX | SUP_SCOPE | SUP_GRIP | SUP_HEAVY_BRL | SUP_LASER,
     {0.060f, 0.021f, 0.146f,  0.457f, -0.028f, 0.195f,  0.017f, 0.18f,
      0.16f, 0.044f,  0.33f, -0.040f,  0.22f, 0.028f, 0.05f, -0.095f,  0.36f, 0.022f}},

    // --- ASSAULT RIFLES (Slot 5, Shared Ammo) ---
    {30, 355, 0, 5, true, true, true, true, WeaponCategory::Rifles, AudioClass::Rifle,
     "AK-47", "AK-47", 4200, 120, 90, 280, 1500, 1.35f,
     SUP_SUPPRESSOR | SUP_COMPENSATOR | SUP_EXT_MAG | SUP_DRUM_MAG | SUP_REFLEX | SUP_SCOPE | SUP_GRIP | SUP_HEAVY_BRL | SUP_LASER,
     {0.10f, 0.025f, 0.087f,  0.775f, -0.041f, 0.121f,  0.015f, 0.20f,
      0.20f, 0.052f,  0.46f, -0.036f, 0.335f, 0.062f, 0.040f, -0.172f,  0.54f, 0.023f}},

    {31, 356, 0, 5, true, true, true, true, WeaponCategory::Rifles, AudioClass::Rifle,
     "M4", "M4", 5200, 150, 100, 320, 1500, 1.40f,
     SUP_SUPPRESSOR | SUP_COMPENSATOR | SUP_EXT_MAG | SUP_DRUM_MAG | SUP_REFLEX | SUP_SCOPE | SUP_GRIP | SUP_HEAVY_BRL | SUP_LASER,
     {0.10f, 0.005f, 0.100f,  0.73f, -0.040f, 0.112f,  0.016f, 0.20f,
      0.20f, 0.052f,  0.44f, -0.038f, 0.25f, 0.038f, 0.03f, -0.115f,  0.52f, 0.024f}},

    // --- SNIPERS (Slot 6, Shared Ammo) ---
    {33, 357, 0, 6, true, true, true, true, WeaponCategory::Snipers, AudioClass::Sniper,
     "Охот. винтовка", "Country Rifle", 2200, 30, 20, 180, 300, 1.30f,
     SUP_SUPPRESSOR | SUP_COMPENSATOR | SUP_REFLEX | SUP_SCOPE | SUP_HEAVY_BRL | SUP_LASER,
     {0.10f, 0.035f, 0.098f,  0.74f, -0.043f, 0.195f,  0.015f, 0.20f,
      0.24f, 0.028f,  0.44f, -0.032f, 0.26f, 0.030f, 0.06f, -0.025f,  0.52f, 0.020f}},

    {34, 358, 0, 6, true, true, true, true, WeaponCategory::Snipers, AudioClass::Sniper,
     "Снайперка", "Sniper Rifle", 6500, 20, 15, 350, 300, 1.45f,
     SUP_SUPPRESSOR | SUP_COMPENSATOR | SUP_HEAVY_BRL | SUP_LASER,
     {0.10f, 0.010f, 0.100f,  0.745f, -0.042f, 0.164f,  0.015f, 0.22f,
      0.24f, 0.044f,  0.46f, -0.032f, 0.27f, 0.030f, 0.075f, -0.015f,  0.54f, 0.020f}},

    // --- HEAVY (Slot 7, Individual Ammo per weapon!) ---
    {35, 359, 345, 7, true, false, true, false, WeaponCategory::Heavy, AudioClass::None,
     "РПГ", "RPG", 12000, 4, 3, 1500, 30, 1.0f, 0, kNoMount},
    {36, 360, 345, 7, true, false, true, false, WeaponCategory::Heavy, AudioClass::None,
     "РПГ с наведением", "HS Rocket", 18000, 4, 3, 2200, 30, 1.0f, 0, kNoMount},
    {37, 361, 0,   7, true, false, true, false, WeaponCategory::Heavy, AudioClass::None,
     "Огнемёт", "Flamethrower", 8500, 150, 100, 450, 800, 1.0f, 0, kNoMount},
    {38, 362, 0,   7, true, false, true, false, WeaponCategory::Heavy, AudioClass::None,
     "Миниган", "Minigun", 25000, 500, 500, 1200, 3000, 1.0f, 0, kNoMount},

    // --- THROWN (Slot 8, Individual Ammo per weapon!) ---
    {16, 342, 0,   8, true, false, true, false, WeaponCategory::Thrown, AudioClass::None,
     "Граната", "Grenade", 300, 3, 3, 300, 50, 1.0f, 0, kNoMount},
    {17, 343, 0,   8, true, false, true, false, WeaponCategory::Thrown, AudioClass::None,
     "Слезоточивый газ", "Tear Gas", 250, 3, 3, 250, 50, 1.0f, 0, kNoMount},
    {18, 344, 0,   8, true, false, true, false, WeaponCategory::Thrown, AudioClass::None,
     "Молотов", "Molotov", 200, 3, 3, 200, 50, 1.0f, 0, kNoMount},
    {39, 363, 364, 8, true, false, true, false, WeaponCategory::Thrown, AudioClass::None,
     "Взрывпакет", "Satchel", 1800, 3, 3, 600, 30, 1.0f, 0, kNoMount},

    // --- SPECIAL & GEAR (Slots 9, 11, 12 — STRICTLY Individual Ammo for Spraycan / Extinguisher / Camera!) ---
    {41, 365, 0, 9,  true,  false, true,  false, WeaponCategory::Special, AudioClass::None,
     "Баллончик", "Spraycan", 150, 500, 500, 100, 2000, 1.0f, 0, kNoMount},
    {42, 366, 0, 9,  true,  false, true,  false, WeaponCategory::Special, AudioClass::None,
     "Огнетушитель", "Fire Extinguisher", 250, 500, 500, 120, 2000, 1.0f, 0, kNoMount},
    {43, 367, 0, 9,  true,  false, true,  false, WeaponCategory::Special, AudioClass::None,
     "Камера", "Camera", 350, 36, 24, 80, 200, 1.0f, 0, kNoMount},
    {44, 368, 0, 11, false, false, true,  false, WeaponCategory::Special, AudioClass::None,
     "ПНВ", "Night Vision", 1200, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {45, 369, 0, 11, false, false, true,  false, WeaponCategory::Special, AudioClass::None,
     "Тепловизор", "Thermal Goggles", 1500, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {46, 371, 0, 11, false, false, true,  false, WeaponCategory::Special, AudioClass::None,
     "Парашют", "Parachute", 600, 1, 0, 0, 1, 1.0f, 0, kNoMount},
    {40, 364, 0, 12, false, false, false, false, WeaponCategory::Special, AudioClass::None,
     "Детонатор", "Detonator", 0, 1, 0, 0, 1, 1.0f, 0, kNoMount},
};

constexpr size_t kVanillaWeaponCount = sizeof(kVanillaWeapons) / sizeof(kVanillaWeapons[0]);

namespace detail {

inline std::string TrimLower(std::string s) {
    auto notSp = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSp));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSp).base(), s.end());
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline std::string FormatPrettyWeaponName(const std::string& raw) {
    std::string out;
    bool capNext = true;
    for (char ch : raw) {
        if (ch == '_' || ch == '-') {
            if (!out.empty() && out.back() != ' ') out.push_back(' ');
            capNext = true;
        } else if (std::isalnum(static_cast<unsigned char>(ch)) || ch == ' ') {
            out.push_back(capNext ? static_cast<char>(std::toupper(static_cast<unsigned char>(ch))) : ch);
            capNext = (ch == ' ');
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

inline void ParseWeapIdeFile(const std::string& path, std::unordered_map<int32_t, std::string>& modelNames) {
    std::ifstream f(path);
    if (!f.is_open()) return;
    std::string line;
    bool inWeap = false;
    while (std::getline(f, line)) {
        std::string t = TrimLower(line);
        if (t.empty() || t[0] == '#' || t[0] == ';') continue;
        if (t == "weap") { inWeap = true; continue; }
        if (t == "end")  { inWeap = false; continue; }
        if (!inWeap) continue;
        std::stringstream ss(t);
        std::string sId, sName;
        if (std::getline(ss, sId, ',') && std::getline(ss, sName, ',')) {
            int id = std::atoi(sId.c_str());
            sName = TrimLower(sName);
            if (id > 0 && !sName.empty()) {
                modelNames[id] = sName;
            }
        }
    }
}

inline void ParseFlaWeaponConfigFile(const std::string& path, std::unordered_map<uint32_t, std::string>& widNames) {
    std::ifstream f(path);
    if (!f.is_open()) return;
    std::string line;
    while (std::getline(f, line)) {
        size_t cmt = line.find_first_of("#;");
        if (cmt != std::string::npos) line = line.substr(0, cmt);
        std::string t = TrimLower(line);
        if (t.empty()) continue;
        // Replace commas with spaces so both CSV and whitespace-separated FLA configs parse cleanly
        for (char& ch : t) if (ch == ',') ch = ' ';
        std::istringstream iss(t);
        std::string tok0, tok1;
        if (!(iss >> tok0 >> tok1)) continue;
        // Format: <weaponId> <weaponName> ...  OR  <weaponName> <weaponId> ...
        if (std::isdigit(static_cast<unsigned char>(tok0[0]))) {
            int wid = std::atoi(tok0.c_str());
            if (wid > 46 && wid < 512 && !tok1.empty() && std::isalpha(static_cast<unsigned char>(tok1[0]))) {
                widNames[static_cast<uint32_t>(wid)] = tok1;
            }
        } else if (std::isalpha(static_cast<unsigned char>(tok0[0])) && std::isdigit(static_cast<unsigned char>(tok1[0]))) {
            int wid = std::atoi(tok1.c_str());
            if (wid > 46 && wid < 512) {
                widNames[static_cast<uint32_t>(wid)] = tok0;
            }
        }
    }
}

inline void ScanModLoaderWeaponFiles(const std::string& dirPath, int depth,
                                     std::unordered_map<int32_t, std::string>& modelNames,
                                     std::unordered_map<uint32_t, std::string>& widNames)
{
    if (depth > 4) return;
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA((dirPath + "\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == '.' &&
            (fd.cFileName[1] == '\0' || (fd.cFileName[1] == '.' && fd.cFileName[2] == '\0'))) {
            continue;
        }
        std::string full = dirPath + "\\" + fd.cFileName;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            ScanModLoaderWeaponFiles(full, depth + 1, modelNames, widNames);
        } else {
            std::string low = TrimLower(fd.cFileName);
            if (low.size() > 4 && low.compare(low.size() - 4, 4, ".ide") == 0) {
                ParseWeapIdeFile(full, modelNames);
            } else if (low.find("weapon_config") != std::string::npos || low == "gtasa_weapon_config.dat") {
                ParseFlaWeaponConfigFile(full, widNames);
            }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

inline WeaponDef BuildAddonWeaponDef(uint32_t wid, const sa::CWeaponInfo* wi, int32_t fallbackModelId,
                                     const std::unordered_map<int32_t, std::string>& modelNames,
                                     const std::unordered_map<uint32_t, std::string>& widNames)
{
    WeaponDef d{};
    d.id             = wid;
    d.modelId        = (wi && wi->m_nModelId1 > 0) ? wi->m_nModelId1 : fallbackModelId;
    d.modelId2       = (wi && wi->m_nModelId2 > 0) ? wi->m_nModelId2 : 0;
    d.gtaSlot        = (wi && wi->m_nSlot < 13) ? static_cast<uint8_t>(wi->m_nSlot) : 5;
    d.isAddon        = true;
    d.hasVisualMount = false; // Never render misaligned vanilla boxes on arbitrary custom DFF meshes!
    d.soldInShop     = (d.modelId > 0);

    // Resolve best human-readable name from FLA config -> IDE model name -> fallback
    std::string prettyName;
    if (auto it = widNames.find(wid); it != widNames.end()) {
        prettyName = FormatPrettyWeaponName(it->second);
    }
    if (prettyName.empty() && d.modelId > 0) {
        if (auto it = modelNames.find(d.modelId); it != modelNames.end()) {
            prettyName = FormatPrettyWeaponName(it->second);
        }
    }
    if (prettyName.empty()) {
        char bufR[40], bufE[40];
        std::snprintf(bufR, sizeof(bufR), "Оружие #%u", wid);
        std::snprintf(bufE, sizeof(bufE), "Weapon #%u", wid);
        d.nameRus = bufR;
        d.nameEng = bufE;
    } else {
        d.nameRus = prettyName;
        d.nameEng = prettyName;
    }

    const uint32_t fireType = wi ? wi->m_nWeaponFire : 1;
    const int      clip     = wi ? std::max<int>(1, wi->m_nAmmoClip) : 12;
    const int      dmg      = wi ? std::max<int>(5, wi->m_nDamage)   : 25;

    // Synthesize a clean laser/muzzle mount from CWeaponInfo::m_vecFireOffset so 3D Laser & ADS work!
    if (wi && std::isfinite(wi->m_vecFireOffset.x) && std::isfinite(wi->m_vecFireOffset.y) &&
        std::isfinite(wi->m_vecFireOffset.z) && wi->m_vecFireOffset.x > 0.05f && wi->m_vecFireOffset.x < 2.5f) {
        d.mount.rx = 0.05f; d.mount.ry = 0.0f; d.mount.rz = wi->m_vecFireOffset.z * 0.85f;
        d.mount.mx = wi->m_vecFireOffset.x;
        d.mount.my = wi->m_vecFireOffset.y;
        d.mount.mz = wi->m_vecFireOffset.z;
        d.mount.barrelRadius = 0.015f;
        d.mount.laserX       = wi->m_vecFireOffset.x * 0.72f;
        d.mount.laserSideDy  = 0.020f;
    }

    auto round50 = [](int v, int lo, int hi) {
        v = std::clamp(v, lo, hi);
        return std::max(50, (v / 50) * 50);
    };

    switch (d.gtaSlot) {
        case 0: case 1: case 10:
            d.category       = WeaponCategory::Melee;
            d.audioClass     = AudioClass::None;
            d.usesAmmo       = false;
            d.sharesSlotAmmo = false;
            d.buyPrice       = 450;
            d.initAmmo       = 1;
            d.maxAmmo        = 1;
            d.supportMask    = 0;
            break;
        case 2:
            d.category       = WeaponCategory::Pistols;
            d.audioClass     = AudioClass::Pistol;
            d.usesAmmo       = true;
            d.sharesSlotAmmo = true;
            d.buyPrice       = round50(dmg * 25, 500, 3500);
            d.initAmmo       = std::clamp(clip * 3, 21, 90);
            d.ammoPackCount  = std::clamp(clip * 2, 14, 60);
            d.ammoPackPrice  = 90;
            d.maxAmmo        = 600;
            d.modPriceMult   = 1.10f;
            d.supportMask    = SUP_SUPPRESSOR | SUP_COMPENSATOR | (clip > 2 ? SUP_EXT_MAG : 0u) |
                               SUP_REFLEX | SUP_HEAVY_BRL | SUP_LASER;
            break;
        case 3:
            d.category       = WeaponCategory::Shotguns;
            d.audioClass     = AudioClass::Shotgun;
            d.usesAmmo       = true;
            d.sharesSlotAmmo = true;
            d.buyPrice       = round50(dmg * 120, 1200, 5500);
            d.initAmmo       = std::clamp(clip * 3, 18, 48);
            d.ammoPackCount  = std::clamp(clip * 2, 12, 32);
            d.ammoPackPrice  = 160;
            d.maxAmmo        = 320;
            d.modPriceMult   = 1.20f;
            d.supportMask    = SUP_SUPPRESSOR | SUP_COMPENSATOR | (clip > 2 ? (SUP_EXT_MAG | SUP_DRUM_MAG) : 0u) |
                               SUP_REFLEX | SUP_GRIP | SUP_HEAVY_BRL | SUP_LASER;
            break;
        case 4:
            d.category       = WeaponCategory::SMGs;
            d.audioClass     = AudioClass::SMG;
            d.usesAmmo       = true;
            d.sharesSlotAmmo = true;
            d.buyPrice       = round50(dmg * 95, 1100, 4800);
            d.initAmmo       = std::clamp(clip * 3, 90, 200);
            d.ammoPackCount  = std::clamp(clip * 2, 60, 120);
            d.ammoPackPrice  = 180;
            d.maxAmmo        = 1500;
            d.modPriceMult   = 1.20f;
            d.supportMask    = SUP_SUPPRESSOR | SUP_COMPENSATOR | (clip > 2 ? (SUP_EXT_MAG | SUP_DRUM_MAG) : 0u) |
                               SUP_REFLEX | SUP_SCOPE | SUP_GRIP | SUP_HEAVY_BRL | SUP_LASER;
            break;
        case 5:
            d.category       = WeaponCategory::Rifles;
            d.audioClass     = AudioClass::Rifle;
            d.usesAmmo       = true;
            d.sharesSlotAmmo = true;
            d.buyPrice       = round50(dmg * 150, 3500, 9000);
            d.initAmmo       = std::clamp(clip * 3, 90, 180);
            d.ammoPackCount  = std::clamp(clip * 2, 60, 120);
            d.ammoPackPrice  = 300;
            d.maxAmmo        = 1500;
            d.modPriceMult   = 1.35f;
            d.supportMask    = SUP_SUPPRESSOR | SUP_COMPENSATOR | (clip > 2 ? (SUP_EXT_MAG | SUP_DRUM_MAG) : 0u) |
                               SUP_REFLEX | SUP_SCOPE | SUP_GRIP | SUP_HEAVY_BRL | SUP_LASER;
            break;
        case 6:
            d.category       = WeaponCategory::Snipers;
            d.audioClass     = AudioClass::Sniper;
            d.usesAmmo       = true;
            d.sharesSlotAmmo = true;
            d.buyPrice       = round50(dmg * 70, 2500, 9500);
            d.initAmmo       = std::clamp(clip * 5, 20, 60);
            d.ammoPackCount  = std::clamp(clip * 3, 15, 40);
            d.ammoPackPrice  = 280;
            d.maxAmmo        = 300;
            d.modPriceMult   = 1.40f;
            d.supportMask    = SUP_SUPPRESSOR | SUP_COMPENSATOR | (clip > 2 ? SUP_EXT_MAG : 0u) |
                               SUP_REFLEX | SUP_SCOPE | SUP_HEAVY_BRL | SUP_LASER;
            break;
        case 7:
            d.category       = WeaponCategory::Heavy;
            d.audioClass     = AudioClass::None;
            d.usesAmmo       = true;
            d.sharesSlotAmmo = false;
            d.buyPrice       = 15000;
            d.initAmmo       = (clip >= 20) ? 250 : 4;
            d.ammoPackCount  = (clip >= 20) ? 200 : 3;
            d.ammoPackPrice  = (clip >= 20) ? 800 : 1600;
            d.maxAmmo        = (clip >= 20) ? 2000 : 30;
            d.supportMask    = 0;
            break;
        case 8:
            d.category       = WeaponCategory::Thrown;
            d.audioClass     = AudioClass::None;
            d.usesAmmo       = true;
            d.sharesSlotAmmo = false;
            d.buyPrice       = 450;
            d.initAmmo       = 3;
            d.ammoPackCount  = 3;
            d.ammoPackPrice  = 350;
            d.maxAmmo        = 50;
            d.supportMask    = 0;
            break;
        case 9:
            d.category       = WeaponCategory::Special;
            d.audioClass     = AudioClass::None;
            d.usesAmmo       = (fireType != 0);
            d.sharesSlotAmmo = false;
            d.buyPrice       = 350;
            d.initAmmo       = (fireType == 4) ? 36 : 500;
            d.ammoPackCount  = (fireType == 4) ? 24 : 500;
            d.ammoPackPrice  = 120;
            d.maxAmmo        = (fireType == 4) ? 200 : 2000;
            d.supportMask    = 0;
            break;
        default: // slots 11, 12
            d.category       = WeaponCategory::Special;
            d.audioClass     = AudioClass::None;
            d.usesAmmo       = false;
            d.sharesSlotAmmo = false;
            d.buyPrice       = 800;
            d.initAmmo       = 1;
            d.maxAmmo        = 1;
            d.supportMask    = 0;
            break;
    }
    return d;
}

} // namespace detail

class WeaponRegistry {
public:
    WeaponRegistry() {
        for (size_t i = 0; i < kVanillaWeaponCount; ++i) {
            const auto& s = kVanillaWeapons[i];
            WeaponDef d{};
            d.id             = s.id;
            d.modelId        = s.modelId;
            d.modelId2       = s.modelId2;
            d.gtaSlot        = s.gtaSlot;
            d.usesAmmo       = s.usesAmmo;
            d.sharesSlotAmmo = s.sharesSlotAmmo;
            d.soldInShop     = s.soldInShop;
            d.hasVisualMount = s.hasVisualMount;
            d.isAddon        = false;
            d.category       = s.category;
            d.audioClass     = s.audioClass;
            d.nameRus        = s.nameRus;
            d.nameEng        = s.nameEng;
            d.buyPrice       = s.buyPrice;
            d.initAmmo       = s.initAmmo;
            d.ammoPackCount  = s.ammoPackCount;
            d.ammoPackPrice  = s.ammoPackPrice;
            d.maxAmmo        = s.maxAmmo;
            d.modPriceMult   = s.modPriceMult;
            d.supportMask    = s.supportMask;
            d.mount          = s.mount;
            RegisterInternal(std::move(d));
        }
    }

    void EnsureAddonWeaponsDiscovered() {
        if (m_addonsScanned || sa::GetGameState() != 9) return;
        m_addonsScanned = true;

        // 1. Collect human-readable weapon names from default.ide, gta.dat IDEs, FLA config & ModLoader
        std::unordered_map<int32_t, std::string>  modelNames;
        std::unordered_map<uint32_t, std::string> widNames;
        const std::string gDir = integrations::modloader::GetGameExeDir();
        detail::ParseWeapIdeFile(gDir + "\\data\\default.ide", modelNames);
        detail::ParseFlaWeaponConfigFile(gDir + "\\data\\gtasa_weapon_config.dat", widNames);
        detail::ParseFlaWeaponConfigFile(gDir + "\\gtasa_weapon_config.dat", widNames);
        {
            std::ifstream gtaDat(gDir + "\\data\\gta.dat");
            std::string line;
            while (std::getline(gtaDat, line)) {
                std::string t = detail::TrimLower(line);
                if (t.rfind("ide ", 0) == 0 || t.rfind("ide\t", 0) == 0) {
                    std::string rel = detail::TrimLower(line.substr(3));
                    if (!rel.empty()) detail::ParseWeapIdeFile(gDir + "\\" + rel, modelNames);
                }
            }
        }
        if (integrations::modloader::IsLoaded()) {
            const std::string mlDir = integrations::modloader::GetModLoaderDir();
            auto mods = integrations::modloader::ListInstalledMods();
            for (const auto& m : mods) {
                if (!m.enabled) continue;
                detail::ScanModLoaderWeaponFiles(mlDir + "\\" + m.name, 0, modelNames, widNames);
            }
        }

        int addedCount = 0;

        // 2. Scan live CModelInfo::ms_modelInfoPtrs for ALL non-vanilla MODEL_INFO_WEAPON (type == 4) entries!
        const int32_t maxModelId = integrations::limits::GetModelInfoMaxId();
        for (int32_t mid = 320; mid < maxModelId; ++mid) {
            // Skip any model ID already owned by a vanilla weapon (prevents duplicates!)
            if (m_byModel.find(mid) != m_byModel.end()) continue;
            if (!integrations::limits::IsValidWeaponModel(mid)) continue;
            uint32_t wid = integrations::limits::GetWeaponTypeFromModelInfo(mid);
            if (wid <= 46 || wid > integrations::limits::GetMaxWeaponTypeId()) continue;
            if (m_byId.find(wid) != m_byId.end()) continue;

            const sa::CWeaponInfo* wi = sa::GetWeaponInfo(wid, 1);
            if (!wi || IsBadReadPtr(wi, sizeof(sa::CWeaponInfo))) continue;
            // Only accept primary Gangster/Std weapon entries (m_nSkillLevel == 1), NEVER Poor/Hitman/Cop skill variants!
            if (wi->m_nSlot >= 13 || wi->m_nWeaponFire > 4 || wi->m_nSkillLevel != 1) continue;
            if (wi->m_nModelId1 > 0 && m_byModel.find(wi->m_nModelId1) != m_byModel.end()) continue;

            WeaponDef d = detail::BuildAddonWeaponDef(wid, wi, mid, modelNames, widNames);
            RegisterInternal(std::move(d));
            ++addedCount;
        }

        // 3. ONLY when FLA / Weapon Limit Adjuster genuinely relocated CWeaponInfo, also probe IDs >= 70!
        //    (Vanilla indices 47..79 are Poor/Hitman/Cop skill variants of vanilla weapons 22..32 — NEVER addon weapons!)
        if (integrations::limits::IsWeaponInfoTableExtended()) {
            const uint32_t maxWid = integrations::limits::GetMaxWeaponTypeId();
            for (uint32_t wid = 70; wid <= maxWid; ++wid) {
                if (m_byId.find(wid) != m_byId.end()) continue;
                const sa::CWeaponInfo* wi = sa::GetWeaponInfo(wid, 1);
                if (!wi || IsBadReadPtr(wi, sizeof(sa::CWeaponInfo))) continue;
                if (wi->m_nSkillLevel != 1) continue;
                if (wi->m_nModelId1 < 320 || wi->m_nModelId1 >= maxModelId) continue;
                // Skip if model already belongs to a vanilla or previously registered weapon (never duplicate!)
                if (m_byModel.find(wi->m_nModelId1) != m_byModel.end()) continue;
                if (wi->m_nSlot >= 13 || wi->m_nWeaponFire > 4) continue;
                if (!integrations::limits::IsValidWeaponModel(wi->m_nModelId1)) continue;

                WeaponDef d = detail::BuildAddonWeaponDef(wid, wi, wi->m_nModelId1, modelNames, widNames);
                RegisterInternal(std::move(d));
                ++addedCount;
            }
        }

        if (addedCount > 0) {
            modlog::Info("[WData] Discovered %d addon weapon(s) beyond vanilla catalog (total=%zu).",
                         addedCount, m_weapons.size());
        }
    }

    const WeaponDef* FindById(uint32_t weaponId) const {
        auto it = m_byId.find(weaponId);
        return (it != m_byId.end()) ? it->second : nullptr;
    }

    const WeaponDef* FindByModelId(int32_t modelId) {
        if (modelId <= 0) return nullptr;
        EnsureAddonWeaponsDiscovered();
        auto it = m_byModel.find(modelId);
        if (it != m_byModel.end()) return it->second;

        // Dynamic fallback for late-loaded addon weapon models
        if (integrations::limits::IsValidWeaponModel(modelId)) {
            uint32_t wid = integrations::limits::GetWeaponTypeFromModelInfo(modelId);
            if (wid > 0 && wid <= integrations::limits::GetMaxWeaponTypeId()) {
                return ResolveOrRegister(wid, modelId);
            }
        }
        return nullptr;
    }

    const WeaponDef* ResolveOrRegister(uint32_t weaponId, int32_t hintModelId = 0) {
        if (weaponId == 0) return FindById(0);
        EnsureAddonWeaponsDiscovered();
        if (const auto* existing = FindById(weaponId)) return existing;
        if (weaponId > integrations::limits::GetMaxWeaponTypeId()) return nullptr;

        const sa::CWeaponInfo* wi = sa::GetWeaponInfo(weaponId, 1);
        if (!wi || IsBadReadPtr(wi, sizeof(sa::CWeaponInfo))) return nullptr;
        if (wi->m_nSlot >= 13 || wi->m_nWeaponFire > 4) return nullptr;
        int32_t mid = (wi->m_nModelId1 > 0) ? wi->m_nModelId1 : hintModelId;
        if (mid <= 0) return nullptr;

        static const std::unordered_map<int32_t, std::string>  kEmptyM;
        static const std::unordered_map<uint32_t, std::string> kEmptyW;
        WeaponDef d = detail::BuildAddonWeaponDef(weaponId, wi, mid, kEmptyM, kEmptyW);
        const WeaponDef* ptr = RegisterInternal(std::move(d));
        modlog::Info("[WData] Dynamically registered addon weapon id=%u model=%d slot=%u ('%s').",
                     ptr->id, ptr->modelId, ptr->gtaSlot, ptr->nameEng.c_str());
        return ptr;
    }

    const std::deque<WeaponDef>& All() {
        EnsureAddonWeaponsDiscovered();
        return m_weapons;
    }

private:
    const WeaponDef* RegisterInternal(WeaponDef&& def) {
        m_weapons.push_back(std::move(def));
        const WeaponDef* ptr = &m_weapons.back();
        m_byId[ptr->id] = ptr;
        if (ptr->modelId > 0 && m_byModel.find(ptr->modelId) == m_byModel.end()) {
            m_byModel[ptr->modelId] = ptr;
        }
        return ptr;
    }

    bool                                        m_addonsScanned = false;
    std::deque<WeaponDef>                       m_weapons; // Pointer-stable on push_back!
    std::unordered_map<uint32_t, const WeaponDef*> m_byId;
    std::unordered_map<int32_t,  const WeaponDef*> m_byModel;
};

inline WeaponRegistry& Registry() {
    static WeaponRegistry reg;
    return reg;
}

inline void EnsureAddonWeaponsDiscovered() {
    Registry().EnsureAddonWeaponsDiscovered();
}

inline const std::deque<WeaponDef>& AllWeapons() {
    return Registry().All();
}

inline const WeaponDef* FindDef(uint32_t weaponId) {
    Registry().EnsureAddonWeaponsDiscovered();
    return Registry().FindById(weaponId);
}

inline const WeaponDef* ResolveDef(uint32_t weaponId) {
    return Registry().ResolveOrRegister(weaponId);
}

inline const WeaponDef* FindByModelId(int32_t modelId) {
    return Registry().FindByModelId(modelId);
}

struct WeaponLoadout {
    bool    owned           = false;
    uint8_t muzzle          = 0;
    uint8_t mag             = 0;
    uint8_t scope           = 0;
    uint8_t grip            = 0;
    uint8_t barrel          = 0;
    uint8_t laser           = 0;

    uint8_t ownedMuzzleMask = 1;
    uint8_t ownedMagMask    = 1;
    uint8_t ownedScopeMask  = 1;
    uint8_t ownedGripMask   = 1;
    uint8_t ownedBarrelMask = 1;
    uint8_t ownedLaserMask  = 1;

    int     storedAmmo      = 0;

    bool HasAnyMod() const {
        return muzzle != 0 || mag != 0 || scope != 0 || grip != 0 || barrel != 0 || laser != 0;
    }
};

inline WeaponLoadout SanitizeLoadout(uint32_t weaponId, const WeaponLoadout& raw) {
    WeaponLoadout L = raw;
    const WeaponDef* def = FindDef(weaponId);
    const uint32_t mask  = def ? def->supportMask : 0u;

    uint8_t validMuzzle = 1u | ((mask & SUP_SUPPRESSOR) ? 2u : 0u) | ((mask & SUP_COMPENSATOR) ? 4u : 0u);
    uint8_t validMag    = 1u | ((mask & SUP_EXT_MAG)    ? 2u : 0u) | ((mask & SUP_DRUM_MAG)    ? 4u : 0u);
    if (const sa::CWeaponInfo* wi = sa::GetWeaponInfo(weaponId, 1);
        wi && !IsBadReadPtr(wi, sizeof(sa::CWeaponInfo)) && wi->m_nAmmoClip <= 2)
    {
        // Single-shot and double-barrel weapons strictly keep their native capacity
        validMag = 1u;
    }
    uint8_t validScope  = 1u | ((mask & SUP_REFLEX)     ? 2u : 0u) | ((mask & SUP_SCOPE)       ? 4u : 0u);
    uint8_t validGrip   = 1u | ((mask & SUP_GRIP)       ? 2u : 0u);
    uint8_t validBarrel = 1u | ((mask & SUP_HEAVY_BRL)  ? 2u : 0u);
    uint8_t validLaser  = 1u | ((mask & SUP_LASER)      ? 6u : 0u);

    if (L.muzzle > 2 || ((1u << L.muzzle) & validMuzzle) == 0) L.muzzle = 0;
    if (L.mag    > 2 || ((1u << L.mag)    & validMag)    == 0) L.mag    = 0;
    if (L.scope  > 2 || ((1u << L.scope)  & validScope)  == 0) L.scope  = 0;
    if (L.grip   > 1 || ((1u << L.grip)   & validGrip)   == 0) L.grip   = 0;
    if (L.barrel > 1 || ((1u << L.barrel) & validBarrel) == 0) L.barrel = 0;
    if (L.laser  > 2 || ((1u << L.laser)  & validLaser)  == 0) L.laser  = 0;

    L.ownedMuzzleMask = static_cast<uint8_t>((L.ownedMuzzleMask & validMuzzle) | 1u | (1u << L.muzzle));
    L.ownedMagMask    = static_cast<uint8_t>((L.ownedMagMask    & validMag)    | 1u | (1u << L.mag));
    L.ownedScopeMask  = static_cast<uint8_t>((L.ownedScopeMask  & validScope)  | 1u | (1u << L.scope));
    L.ownedGripMask   = static_cast<uint8_t>((L.ownedGripMask   & validGrip)   | 1u | (1u << L.grip));
    L.ownedBarrelMask = static_cast<uint8_t>((L.ownedBarrelMask & validBarrel) | 1u | (1u << L.barrel));
    L.ownedLaserMask  = static_cast<uint8_t>((L.ownedLaserMask  & validLaser)  | 1u | (1u << L.laser));
    return L;
}

struct WeaponStats {
    int damage   = 0;
    int fireRate = 0;
    int accuracy = 0;
    int range    = 0;
    int clipSize = 0;

    int damageSkillBonus   = 0;
    int damageSkillPct     = 0;
    int fireRateSkillBonus = 0;
    int fireRateSkillPct   = 0;
    int accuracySkillBonus = 0;
    int accuracySkillPct   = 0;
    int rangeSkillBonus    = 0;
    int rangeSkillPct      = 0;
    int clipSkillBonus     = 0;
    int clipSkillPct       = 0;
};

inline int ScalePrice(int basePrice, float mult) {
    int p = static_cast<int>(std::round(static_cast<float>(basePrice) * mult));
    return (p / 50) * 50;
}

} // namespace wdata
