#include "workshop.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>
#include "audio.hpp"
#include "common_utils.hpp"
#include "garage.hpp"
#include "garage_config.hpp"
#include "garage_ui.hpp"
#include "integrations/sacoop.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "mod_bus.hpp"
#include "progression_rules.hpp"
#include "tuning_physics.hpp"
#include "ui_kit.hpp"
#include "veh_mods.hpp"

namespace workshop {

namespace {

// Verified 5 Mod Shop IPL bounds + exact built-in Rockstar Mod Shop Interior & Exterior Exit coordinates!
struct ModShopGarage {
    const char* name;
    const char* labelRus;
    const char* labelEng;
    float minX, maxX;
    float minY, maxY;
    float minZ, maxZ;
    float cx, cy, cz;
    int32_t interiorId; // 1 = TransFender, 2 = Loco Low Co., 3 = Wheel Arch Angels
    float   intX, intY, intZ, intHeading;
    float   exitX, exitY, exitZ, exitHeading;
};

constexpr ModShopGarage kModShops[5] = {
    {"BODLAWN", "TransFender", "TransFender",
     1037.0f, 1069.5f, -1027.0f, -994.0f, 30.0f, 40.0f, 1041.8f, -1018.0f, 32.1f,
     1, 617.536f, -1.990f, 999.980f, 90.0f,
     1041.8f, -1034.8f, 32.1f, 180.0f},
    {"MODLAST", "Loco Low Co.", "Loco Low Co.",
     2638.8f, 2651.2f, -2052.0f, -2037.2f, 11.2f, 17.8f, 2644.9f, -2044.8f, 13.5f,
     2, 616.783f, -74.815f, 997.014f, 90.0f,
     2644.9f, -2031.0f, 13.55f, 0.0f},
    {"MDSSFSE", "TransFender", "TransFender",
     -1942.5f, -1929.5f, 238.5f, 253.0f, 32.5f, 39.5f, -1935.8f, 245.6f, 34.4f,
     1, 617.536f, -1.990f, 999.980f, 90.0f,
     -1935.8f, 230.8f, 34.4f, 180.0f},
    {"MDS1SFS", "Wheel Arch Angels", "Wheel Arch Angels",
     -2730.0f, -2715.0f, 211.0f, 224.0f, 2.5f, 9.5f, -2722.4f, 217.5f, 4.5f,
     3, 615.286f, -124.239f, 996.995f, 90.0f,
     -2707.5f, 217.5f, 4.4f, 270.0f},
    {"VECMOD", "TransFender", "TransFender",
     2381.0f, 2392.5f, 1042.5f, 1061.0f, 8.8f, 15.0f, 2386.7f, 1051.9f, 10.8f,
     1, 617.536f, -1.990f, 999.980f, 90.0f,
     2386.7f, 1034.8f, 10.8f, 180.0f},
};

enum class CategoryId {
    VanillaItem = 0,
    // Standalone / Universal Visual Tuning
    MaintenanceHub, // 2-option hub: (1) Repair Vehicle (Body & Parts), (2) Mechanical Overhaul (Wear)
    Maintenance,    // ETS 2-style Per-Part Mechanical Wear & Overhaul!
    Paintjob,
    PaintPrimary,
    PaintSecondary,
    Wheels,
    Spoilers,
    FrontBumper,
    RearBumper,
    SideSkirt,
    Exhaust,
    Roof,
    Hood,
    AuxLights,
    Hydraulics,
    Nitro,
    Stereo,
    // GTA 5 Performance & Utility Tuning
    Engine,
    Transmission,
    Suspension,
    Brakes,
    Tires,
    Turbo,
    Armor,
    Plate,
    Horn,
    Registration
};

struct MainEntry {
    CategoryId  cat;
    int         vanillaRow = -1;
    std::string labelGame;
    std::string rightGame;
};

struct SubOption {
    std::string labelGame;
    int         price     = 0;
    bool        installed = false;
    int         value     = 0; // Level, Color ID, Upgrade Model ID, or special action code
    int         reqRank   = 1; // Required GTA5Progression rank to purchase/install
};

constexpr const char* kPlatePresets[7] = {
    "GROVE ST",
    "SAN ANDR",
    "LS CUSTM",
    "TURBO V8",
    "OUTLAW",
    "SPEED 01",
    "MY RIDE"
};

using FnMenuProcess  = void(__cdecl*)(int8_t);
using FnCanGarageMod = bool(__thiscall*)(uint8_t*, sa::CVehicle*);
FnMenuProcess  g_origMenuProcess = nullptr;
FnCanGarageMod g_origCanModOpen  = nullptr;
FnCanGarageMod g_origCanModClose = nullptr;

// Session state
bool          g_vanillaHookMode   = false;
bool          g_vanillaEverOpened = false;
bool          g_standaloneMode    = false;
int           g_standaloneShopIdx = -1;
sa::CVehicle* g_workshopVeh       = nullptr;
bool          g_hasCustomReturn   = false;
sa::CVector   g_customReturnPos{};
float         g_customReturnHdg   = 0.0f;

int           g_insideShopIdx     = -1;
uint32_t      g_insideStartMs     = 0;
uint32_t      g_standaloneEnteredMs = 0;
uint32_t      g_standaloneCooldownUntilMs = 0;
bool          g_waitLeaveBox      = false;
int           g_doorBlockedShopIdx = -1;

// Unified Smooth 3D Orbit Camera Rig (shared across all shops via ui::OrbitCameraRig!)
ui::OrbitCameraRig g_camRig{};

// Menu navigation state
bool          g_inSubmenu         = false;
bool          g_typingPlate       = false;
std::string   g_plateInputBuf;
CategoryId    g_activeSubCat      = CategoryId::Engine;
int           g_mainCursor        = 0;
int           g_subCursor         = 0;
int           g_vanillaRowCount   = 0;
bool          g_forwardVanillaAccept = false;
bool          g_forwardVanillaExit   = false;
int           g_forwardVanillaRow    = 0;

// Preview snapshots (so scrolling previews live and Backspace reverts cleanly!)
mod::PerformanceTuning g_savedTuningBeforeSub{};
uint8_t       g_savedCol1         = 0;
uint8_t       g_savedCol2         = 0;
int8_t        g_savedPaintjob     = -1;
int16_t       g_savedVisualModId  = -1; // Previously installed mod in the active visual ModCat
int16_t       g_previewVisualModId = -1;
bool          g_previewModified   = false;

std::vector<MainEntry> g_mainEntries;
std::vector<SubOption> g_subOptions;

sa::tMenuPanel* GetVanillaCarmodMainPanel() {
    if (sa::IsOnMission()) return nullptr; // Story Mission Safety (e.g. Cesar Vialpando): let GTA5UIKit restyle natively!
    sa::tMenuPanel* p = sa::GetMenuPanel(0);
    if (!p) return nullptr;
    if (p->m_nType != 0) return nullptr;
    if (p->m_nNumColumns != 1) return nullptr;
    if (std::strncmp(p->m_acTitle, "UPGRADE", 7) != 0) return nullptr;
    if (p->m_nNumRows == 0 || p->m_nNumRows > 12) return nullptr;
    return p;
}

bool IsAnyVanillaCarmodPanelOpen() {
    if (sa::IsOnMission()) return false;
    sa::tMenuPanel* p = sa::GetMenuPanel(0);
    if (!p) return false;
    return std::strncmp(p->m_acTitle, "UPGRADE", 7) == 0;
}

std::string FormatWorkshopPrice(int price) {
    return common::FormatPrice(price, ui::UseRussianFlag());
}

mod::PerformanceTuning GetCurrentVehTuning(sa::CVehicle* v) {
    if (const auto* t = tuning::GetLiveTuning(v)) return *t;
    return mod::PerformanceTuning{};
}

bool IsVisualModCategory(CategoryId cat, vehmods::ModCat& outMc) {
    switch (cat) {
        case CategoryId::Wheels:      outMc = vehmods::ModCat::Wheels;      return true;
        case CategoryId::Spoilers:    outMc = vehmods::ModCat::Spoiler;     return true;
        case CategoryId::FrontBumper: outMc = vehmods::ModCat::FrontBumper; return true;
        case CategoryId::RearBumper:  outMc = vehmods::ModCat::RearBumper;  return true;
        case CategoryId::SideSkirt:   outMc = vehmods::ModCat::SideSkirt;   return true;
        case CategoryId::Exhaust:     outMc = vehmods::ModCat::Exhaust;     return true;
        case CategoryId::Roof:        outMc = vehmods::ModCat::Roof;        return true;
        case CategoryId::Hood:        outMc = vehmods::ModCat::Hood;        return true;
        case CategoryId::AuxLights:   outMc = vehmods::ModCat::Lights;      return true;
        case CategoryId::Nitro:       outMc = vehmods::ModCat::Nitro;       return true;
        case CategoryId::Hydraulics:  outMc = vehmods::ModCat::Hydraulics;  return true;
        case CategoryId::Stereo:      outMc = vehmods::ModCat::Stereo;      return true;
        default: return false;
    }
}

// ============================================================================
// Build Main Workshop Menu Entries
// ============================================================================
void RebuildMainEntries(sa::tMenuPanel* vanillaPanel, sa::CVehicle* veh) {
    g_mainEntries.clear();
    g_vanillaRowCount = 0;

    if (vanillaPanel) {
        g_vanillaRowCount = std::min<int>(vanillaPanel->m_nNumRows, 12);
        for (int i = 0; i < g_vanillaRowCount; ++i) {
            char key[12] = {};
            std::memcpy(key, vanillaPanel->m_aaacRowItems[0][i], 10);
            key[10] = '\0';
            const char* txt = (key[0] != '\0') ? sa::TextGet(key) : "";
            std::string label = (txt && txt[0]) ? std::string(txt) : std::string(key);
            g_mainEntries.push_back({CategoryId::VanillaItem, i, label, ""});
        }
    }

    if (!veh) return;
    const bool isFourWheel = veh->IsFourWheelLike();
    const auto cur = GetCurrentVehTuning(veh);

    // Always-available Repair & Maintenance Hub (BOTH Vanilla & Standalone modes, even at 1000 HP with visual dents!)
    {
        std::string badge;
        if (mod::Config().enableWearSystem) {
            auto wear = tuning::GetLiveWear(veh);
            int avgW  = static_cast<int>(std::round(wear.Average()));
            if (avgW > 0) {
                char wbuf[32];
                std::snprintf(wbuf, sizeof(wbuf), "%s %d%%", ui::Loc("Износ", "Wear").c_str(), avgW);
                badge = wbuf;
            } else {
                badge = ui::Loc("Ремонт / ТО", "Repair / Service");
            }
        } else {
            badge = FormatWorkshopPrice(mod::Config().priceRepair);
        }
        g_mainEntries.push_back({CategoryId::MaintenanceHub, -1,
            ui::Loc("ТО и Обслуживание", "Repair & Service"), badge});
    }

    // In Standalone Mode B: expose visual tuning
    if (!vanillaPanel) {
        int32_t h = sa::GetVehicleHandle(veh);
        int32_t numPj = 0;
        if (h > 0) sa::ScriptCmd(0x06EC).Int(h).Out(numPj).Run();
        if (numPj > 0) {
            g_mainEntries.push_back({CategoryId::Paintjob, -1,
                ui::Loc("Винилы", "Paintjobs"),
                std::to_string(numPj) + " " + ui::Loc("шт.", "avail")});
        }

        g_mainEntries.push_back({CategoryId::PaintPrimary, -1,
            ui::Loc("Основной цвет", "Primary Color"),
            std::to_string(veh->PrimaryColor())});
        g_mainEntries.push_back({CategoryId::PaintSecondary, -1,
            ui::Loc("Доп. цвет", "Secondary Color"),
            std::to_string(veh->SecondaryColor())});

        if (isFourWheel) {
            int16_t curW = vehmods::FindInstalledUpgradeInCat(veh, vehmods::ModCat::Wheels);
            g_mainEntries.push_back({CategoryId::Wheels, -1,
                ui::Loc("Диски", "Wheels"),
                curW >= 1000 ? ui::Loc("Уст.", "Custom") : ui::Loc("Стандарт", "Standard")});

            auto addBodyCat = [&](CategoryId cid, vehmods::ModCat mc, const char* rLbl, const char* eLbl) {
                auto parts = vehmods::GetPartsForVehicle(veh, mc);
                if (!parts.empty()) {
                    int16_t curM = vehmods::FindInstalledUpgradeInCat(veh, mc);
                    g_mainEntries.push_back({cid, -1, ui::Loc(rLbl, eLbl),
                        curM >= 1000 ? ui::Loc("Уст.", "On") : std::to_string(parts.size())});
                }
            };
            addBodyCat(CategoryId::Spoilers,    vehmods::ModCat::Spoiler,     "Спойлеры",        "Spoilers");
            addBodyCat(CategoryId::FrontBumper, vehmods::ModCat::FrontBumper, "Передний бампер", "Front Bumper");
            addBodyCat(CategoryId::RearBumper,  vehmods::ModCat::RearBumper,  "Задний бампер",   "Rear Bumper");
            addBodyCat(CategoryId::SideSkirt,   vehmods::ModCat::SideSkirt,   "Пороги",          "Side Skirts");
            addBodyCat(CategoryId::Exhaust,     vehmods::ModCat::Exhaust,     "Выхлопная труба", "Exhaust");
            addBodyCat(CategoryId::Roof,        vehmods::ModCat::Roof,        "Крыша",           "Roof");
            addBodyCat(CategoryId::Hood,        vehmods::ModCat::Hood,        "Капот",           "Hood");
            addBodyCat(CategoryId::AuxLights,   vehmods::ModCat::Lights,      "Доп. фары",       "Fog Lights");

            bool hasHyd = vehmods::VehicleHasUpgradeId(veh, 1087);
            g_mainEntries.push_back({CategoryId::Hydraulics, -1,
                ui::Loc("Гидравлика", "Hydraulics"),
                hasHyd ? ui::Loc("Уст.", "Owned") : FormatWorkshopPrice(1500)});

            int16_t curN = vehmods::FindInstalledUpgradeInCat(veh, vehmods::ModCat::Nitro);
            g_mainEntries.push_back({CategoryId::Nitro, -1,
                ui::Loc("Нитро", "Nitro"),
                curN >= 1000 ? ui::Loc("Уст.", "Owned") : ui::Loc("Нет", "None")});

            bool hasStereo = vehmods::VehicleHasUpgradeId(veh, 1086);
            g_mainEntries.push_back({CategoryId::Stereo, -1,
                ui::Loc("Аудиосистема", "Car Stereo"),
                hasStereo ? ui::Loc("Уст.", "Owned") : FormatWorkshopPrice(500)});
        }
    }

    auto lvlBadge = [](int lv, int maxLv) -> std::string {
        if (lv <= 0) return ui::Loc("Стандарт", "Standard");
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%d/%d", lv, maxLv);
        return std::string(buf);
    };

    g_mainEntries.push_back({CategoryId::Engine, -1,
        ui::Loc("Двигатель", "Engine"), lvlBadge(cur.engineLevel, 4)});

    g_mainEntries.push_back({CategoryId::Transmission, -1,
        ui::Loc("Трансмиссия", "Transmission"), lvlBadge(cur.transmissionLevel, 3)});

    if (isFourWheel) {
        g_mainEntries.push_back({CategoryId::Suspension, -1,
            ui::Loc("Подвеска", "Suspension"), lvlBadge(cur.suspensionLevel, 4)});
    }

    g_mainEntries.push_back({CategoryId::Brakes, -1,
        ui::Loc("Тормоза", "Brakes"), lvlBadge(cur.brakesLevel, 3)});

    {
        std::string st = cur.bulletproofTires
            ? ui::Loc("Пулестойк.", "Bulletproof")
            : lvlBadge(cur.tiresGripLevel, 3);
        g_mainEntries.push_back({CategoryId::Tires, -1,
            ui::Loc("Шины", "Tires"), st});
    }

    g_mainEntries.push_back({CategoryId::Turbo, -1,
        ui::Loc("Турбонаддув", "Turbo"),
        cur.turbo ? ui::Loc("Уст.", "On") : ui::Loc("Нет", "None")});

    g_mainEntries.push_back({CategoryId::Armor, -1,
        ui::Loc("Броня", "Armor"),
        cur.armorLevel > 0 ? (std::to_string(cur.armorLevel * 20) + "%") : "0%"});

    g_mainEntries.push_back({CategoryId::Plate, -1,
        ui::Loc("Номерной знак", "License Plate"),
        cur.plateText[0] ? std::string(cur.plateText) : ui::Loc("Стандарт", "Standard")});

    g_mainEntries.push_back({CategoryId::Horn, -1,
        ui::Loc("Клаксон", "Horn"),
        cur.hornType > 0 ? (ui::Loc("Тип ", "Type ") + std::to_string(cur.hornType)) : ui::Loc("Стандарт", "Standard")});

    const int maxVeh = std::min(mod::Config().maxVehicles, mod::MAX_OWNED_VEHICLES);
    int ownedSlot = garage::FindSlotForLiveVehicle(veh);
    if (ownedSlot >= 0) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "#%d/%d", ownedSlot + 1, maxVeh);
        g_mainEntries.push_back({CategoryId::Registration, -1,
            ui::Loc("Личный транспорт", "Personal Vehicle"), std::string(buf)});
    } else {
        g_mainEntries.push_back({CategoryId::Registration, -1,
            ui::Loc("Зарегистрировать авто", "Register Vehicle"),
            FormatWorkshopPrice(mod::Config().priceRegister)});
    }

    if (g_mainCursor >= static_cast<int>(g_mainEntries.size())) {
        g_mainCursor = std::max(0, static_cast<int>(g_mainEntries.size()) - 1);
    }
}

std::string GetSubmenuTitle(CategoryId cat) {
    switch (cat) {
        case CategoryId::MaintenanceHub: return ui::Loc("ТО И ОБСЛУЖИВАНИЕ", "REPAIR & SERVICE");
        case CategoryId::Maintenance:    return ui::Loc("ОБСЛУЖИВАНИЕ УЗЛОВ", "MECHANICAL SERVICE");
        case CategoryId::Paintjob:       return ui::Loc("ВИНИЛЫ", "PAINTJOBS");
        case CategoryId::PaintPrimary:   return ui::Loc("ОСНОВНОЙ ЦВЕТ", "PRIMARY COLOR");
        case CategoryId::PaintSecondary: return ui::Loc("ДОП. ЦВЕТ", "SECONDARY COLOR");
        case CategoryId::Wheels:         return ui::Loc("ДИСКИ", "WHEELS");
        case CategoryId::Spoilers:       return ui::Loc("СПОЙЛЕРЫ", "SPOILERS");
        case CategoryId::FrontBumper:    return ui::Loc("ПЕРЕДНИЙ БАМПЕР", "FRONT BUMPER");
        case CategoryId::RearBumper:     return ui::Loc("ЗАДНИЙ БАМПЕР", "REAR BUMPER");
        case CategoryId::SideSkirt:      return ui::Loc("ПОРОГИ", "SIDE SKIRTS");
        case CategoryId::Exhaust:        return ui::Loc("ВЫХЛОПНАЯ ТРУБА", "EXHAUST");
        case CategoryId::Roof:           return ui::Loc("КРЫША", "ROOF");
        case CategoryId::Hood:           return ui::Loc("КАПОТ", "HOOD");
        case CategoryId::AuxLights:      return ui::Loc("ДОП. ФАРЫ", "LIGHTS");
        case CategoryId::Hydraulics:     return ui::Loc("ГИДРАВЛИКА", "HYDRAULICS");
        case CategoryId::Nitro:          return ui::Loc("НИТРО", "NITRO");
        case CategoryId::Stereo:         return ui::Loc("АУДИОСИСТЕМА", "CAR STEREO");
        case CategoryId::Engine:         return ui::Loc("ДВИГАТЕЛЬ", "ENGINE");
        case CategoryId::Transmission:   return ui::Loc("ТРАНСМИССИЯ", "TRANSMISSION");
        case CategoryId::Suspension:     return ui::Loc("ПОДВЕСКА", "SUSPENSION");
        case CategoryId::Brakes:         return ui::Loc("ТОРМОЗА", "BRAKES");
        case CategoryId::Tires:          return ui::Loc("ШИНЫ", "TIRES");
        case CategoryId::Turbo:          return ui::Loc("ТУРБОНАДДУВ", "TURBO");
        case CategoryId::Armor:          return ui::Loc("БРОНЯ", "ARMOR");
        case CategoryId::Plate:          return ui::Loc("НОМЕРНОЙ ЗНАК", "LICENSE PLATE");
        case CategoryId::Horn:           return ui::Loc("КЛАКСОН", "HORN");
        case CategoryId::Registration:   return ui::Loc("РЕГИСТРАЦИЯ", "REGISTRATION");
        default:                         return ui::Loc("МАСТЕРСКАЯ", "UPGRADES");
    }
}

void RebuildSubOptions(CategoryId cat, sa::CVehicle* veh) {
    g_subOptions.clear();
    if (!veh) return;
    const auto cur = GetCurrentVehTuning(veh);
    const auto& cfg = mod::Config();

    vehmods::ModCat vmc{};
    if (IsVisualModCategory(cat, vmc)) {
        int16_t installedId = vehmods::FindInstalledUpgradeInCat(veh, vmc);
        g_subOptions.push_back({ui::Loc("Убрать", "Remove"), 0, (installedId < 1000), -1, 1});
        auto parts = vehmods::GetPartsForVehicle(veh, vmc);
        for (int16_t mid : parts) {
            int reqR = 1;
            if (vmc == vehmods::ModCat::Nitro)            reqR = prog_rules::NitroUpgradeRank(mid);
            else if (vmc == vehmods::ModCat::Hydraulics)  reqR = prog_rules::HydraulicsRank();
            else if (vmc != vehmods::ModCat::Wheels && vmc != vehmods::ModCat::Stereo) reqR = prog_rules::BodyKitRank();
            g_subOptions.push_back({
                vehmods::GetPartDisplayName(mid),
                vehmods::GetPartPrice(mid),
                (installedId == mid),
                mid,
                reqR
            });
        }
        g_subCursor = 0;
        for (int i = 0; i < static_cast<int>(g_subOptions.size()); ++i) {
            if (g_subOptions[i].installed) { g_subCursor = i; break; }
        }
        return;
    }

    switch (cat) {
        case CategoryId::MaintenanceHub: {
            bool needsRepair = sa::IsVehicleVisuallyDamaged(veh);
            g_subOptions.push_back({
                ui::Loc("Починить кузов", "Repair Body"),
                needsRepair ? cfg.priceRepair : 0, !needsRepair, 1
            });
            if (cfg.enableWearSystem) {
                auto w = tuning::GetLiveWear(veh);
                int avgW = static_cast<int>(std::round(w.Average()));
                char wlbl[96];
                std::snprintf(wlbl, sizeof(wlbl), "%s %d%%",
                              ui::Loc("Обслуживание узлов", "Mechanical Service").c_str(), avgW);
                g_subOptions.push_back({wlbl, 0, false, 2});
            }
            g_subCursor = 0;
            return;
        }
        case CategoryId::Maintenance: {
            auto w = tuning::GetLiveWear(veh);
            int cEng = mod::ComputePartServiceCost(w.engine,       cfg.maintBaseEngine,  cur, cfg.maintCostMult);
            int cTr  = mod::ComputePartServiceCost(w.transmission, cfg.maintBaseTrans,   cur, cfg.maintCostMult);
            int cBrk = mod::ComputePartServiceCost(w.brakes,       cfg.maintBaseBrakes,  cur, cfg.maintCostMult);
            int cTir = mod::ComputePartServiceCost(w.tires,        cfg.maintBaseTires,   cur, cfg.maintCostMult);
            int cSus = mod::ComputePartServiceCost(w.suspension,   cfg.maintBaseSusp,    cur, cfg.maintCostMult);
            int cCha = mod::ComputePartServiceCost(w.chassis,      cfg.maintBaseChassis, cur, cfg.maintCostMult);
            int cAllRaw = cEng + cTr + cBrk + cTir + cSus + cCha;
            int cAll = (cAllRaw > 0) ? std::max(200, static_cast<int>(std::round((cAllRaw * 0.90f) / 50.0f)) * 50) : 0;

            auto makePartLabel = [](const char* rus, const char* eng, float wp) {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "%s %d%%", ui::Loc(rus, eng).c_str(), static_cast<int>(std::round(wp)));
                return std::string(buf);
            };

            g_subOptions.push_back({makePartLabel("Полное обслуживание", "Full Overhaul", w.Average()), cAll, cAll == 0, 100});
            g_subOptions.push_back({makePartLabel("Двигатель",           "Engine",        w.engine),       cEng, cEng == 0, 0});
            g_subOptions.push_back({makePartLabel("Трансмиссия",         "Transmission",  w.transmission), cTr,  cTr  == 0, 1});
            g_subOptions.push_back({makePartLabel("Тормоза",             "Brakes",        w.brakes),       cBrk, cBrk == 0, 2});
            g_subOptions.push_back({makePartLabel("Шины",                "Tires",         w.tires),        cTir, cTir == 0, 3});
            g_subOptions.push_back({makePartLabel("Подвеска",            "Suspension",    w.suspension),   cSus, cSus == 0, 4});
            g_subOptions.push_back({makePartLabel("Кузов и шасси",       "Chassis",       w.chassis),      cCha, cCha == 0, 5});
            g_subCursor = 0;
            return;
        }
        case CategoryId::Paintjob: {
            int32_t h = sa::GetVehicleHandle(veh);
            int32_t numPj = 0, curPj = -1;
            if (h > 0) {
                sa::ScriptCmd(0x06EC).Int(h).Out(numPj).Run();
                sa::ScriptCmd(0x0988).Int(h).Out(curPj).Run();
            }
            if (curPj > 2) curPj = -1;
            g_subOptions.push_back({ui::Loc("Без винила", "No Paintjob"), 0, curPj < 0, 3, 1});
            for (int i = 0; i < numPj && i < 3; ++i) {
                char nm[48];
                std::snprintf(nm, sizeof(nm), "%s #%d", ui::Loc("Винил", "Paintjob").c_str(), i + 1);
                g_subOptions.push_back({nm, 500, curPj == i, i, prog_rules::PaintjobRank()});
            }
            break;
        }
        case CategoryId::PaintPrimary:
        case CategoryId::PaintSecondary: {
            uint8_t curCol = (cat == CategoryId::PaintPrimary) ? veh->PrimaryColor() : veh->SecondaryColor();
            for (int c = 0; c <= 126; ++c) {
                char nm[32];
                std::snprintf(nm, sizeof(nm), "%s #%d", ui::Loc("Цвет", "Color").c_str(), c);
                g_subOptions.push_back({nm, cfg.pricePaint, (curCol == c), c, 1});
            }
            g_subCursor = std::clamp<int>(curCol, 0, 126);
            return;
        }
        case CategoryId::Engine:
            g_subOptions.push_back({ui::Loc("Стандартный двигатель", "Standard Engine"), 0, cur.engineLevel == 0, 0, prog_rules::EngineUpgradeRank(0)});
            g_subOptions.push_back({ui::Loc("Двигатель Ур. 1", "Engine Lv. 1"), cfg.priceEngine[0], cur.engineLevel == 1, 1, prog_rules::EngineUpgradeRank(1)});
            g_subOptions.push_back({ui::Loc("Двигатель Ур. 2", "Engine Lv. 2"), cfg.priceEngine[1], cur.engineLevel == 2, 2, prog_rules::EngineUpgradeRank(2)});
            g_subOptions.push_back({ui::Loc("Двигатель Ур. 3", "Engine Lv. 3"), cfg.priceEngine[2], cur.engineLevel == 3, 3, prog_rules::EngineUpgradeRank(3)});
            g_subOptions.push_back({ui::Loc("Двигатель Ур. 4", "Engine Lv. 4"), cfg.priceEngine[3], cur.engineLevel == 4, 4, prog_rules::EngineUpgradeRank(4)});
            break;

        case CategoryId::Transmission: {
            auto gearLabel = [&](const char* rus, const char* eng, uint8_t tLv) {
                auto tmp = cur;
                tmp.transmissionLevel = tLv;
                int g = tuning::ComputeStats(veh, tmp, mod::VehicleWear{}).numGears;
                char buf[96];
                std::snprintf(buf, sizeof(buf), "%s %d %s",
                              ui::Loc(rus, eng).c_str(), g, ui::Loc("пер.", "sp").c_str());
                return std::string(buf);
            };
            g_subOptions.push_back({gearLabel("Стандартная трансмиссия", "Standard Transmission", 0), 0,                cur.transmissionLevel == 0, 0, prog_rules::TransmissionUpgradeRank(0)});
            g_subOptions.push_back({gearLabel("Уличная трансмиссия",     "Street Transmission",   1), cfg.priceTrans[0], cur.transmissionLevel == 1, 1, prog_rules::TransmissionUpgradeRank(1)});
            g_subOptions.push_back({gearLabel("Спортивная трансмиссия",  "Sport Transmission",    2), cfg.priceTrans[1], cur.transmissionLevel == 2, 2, prog_rules::TransmissionUpgradeRank(2)});
            g_subOptions.push_back({gearLabel("Гоночная трансмиссия",    "Race Transmission",     3), cfg.priceTrans[2], cur.transmissionLevel == 3, 3, prog_rules::TransmissionUpgradeRank(3)});
            break;
        }

        case CategoryId::Suspension:
            g_subOptions.push_back({ui::Loc("Стандартная подвеска", "Standard Suspension"), 0, cur.suspensionLevel == 0, 0, prog_rules::SuspensionUpgradeRank(0)});
            g_subOptions.push_back({ui::Loc("Заниженная подвеска", "Lowered Suspension"), cfg.priceSusp[0], cur.suspensionLevel == 1, 1, prog_rules::SuspensionUpgradeRank(1)});
            g_subOptions.push_back({ui::Loc("Уличная подвеска", "Street Suspension"), cfg.priceSusp[1], cur.suspensionLevel == 2, 2, prog_rules::SuspensionUpgradeRank(2)});
            g_subOptions.push_back({ui::Loc("Спортивная подвеска", "Sport Suspension"), cfg.priceSusp[2], cur.suspensionLevel == 3, 3, prog_rules::SuspensionUpgradeRank(3)});
            g_subOptions.push_back({ui::Loc("Гоночная подвеска", "Competition Suspension"), cfg.priceSusp[3], cur.suspensionLevel == 4, 4, prog_rules::SuspensionUpgradeRank(4)});
            break;

        case CategoryId::Brakes:
            g_subOptions.push_back({ui::Loc("Стандартные тормоза", "Standard Brakes"), 0, cur.brakesLevel == 0, 0, prog_rules::BrakesUpgradeRank(0)});
            g_subOptions.push_back({ui::Loc("Уличные тормоза", "Street Brakes"), cfg.priceBrakes[0], cur.brakesLevel == 1, 1, prog_rules::BrakesUpgradeRank(1)});
            g_subOptions.push_back({ui::Loc("Спортивные тормоза", "Sport Brakes"), cfg.priceBrakes[1], cur.brakesLevel == 2, 2, prog_rules::BrakesUpgradeRank(2)});
            g_subOptions.push_back({ui::Loc("Гоночные тормоза", "Race Brakes"), cfg.priceBrakes[2], cur.brakesLevel == 3, 3, prog_rules::BrakesUpgradeRank(3)});
            break;

        case CategoryId::Tires:
            g_subOptions.push_back({ui::Loc("Стандартные шины", "Standard Tires"), 0, cur.tiresGripLevel == 0, 0, prog_rules::TiresGripUpgradeRank(0)});
            g_subOptions.push_back({ui::Loc("Уличные шины", "Street Tires"), cfg.priceTiresGrip[0], cur.tiresGripLevel == 1, 1, prog_rules::TiresGripUpgradeRank(1)});
            g_subOptions.push_back({ui::Loc("Спортивные шины", "Sport Tires"), cfg.priceTiresGrip[1], cur.tiresGripLevel == 2, 2, prog_rules::TiresGripUpgradeRank(2)});
            g_subOptions.push_back({ui::Loc("Гоночные шины", "Race Slicks"), cfg.priceTiresGrip[2], cur.tiresGripLevel == 3, 3, prog_rules::TiresGripUpgradeRank(3)});
            g_subOptions.push_back({ui::Loc("Пуленепробиваемые шины", "Bulletproof Tires"),
                cur.bulletproofTires ? 0 : cfg.priceBulletproof, cur.bulletproofTires, 100, prog_rules::BulletproofTiresRank()});
            break;

        case CategoryId::Turbo:
            g_subOptions.push_back({ui::Loc("Без турбонаддува", "None"), 0, !cur.turbo, 0, 1});
            g_subOptions.push_back({ui::Loc("Турбонаддув", "Turbocharger"), cfg.priceTurbo, cur.turbo, 1, prog_rules::TurboUpgradeRank()});
            break;

        case CategoryId::Armor:
            g_subOptions.push_back({ui::Loc("Без брони", "No Armor"), 0, cur.armorLevel == 0, 0, prog_rules::VehicleArmorUpgradeRank(0)});
            g_subOptions.push_back({ui::Loc("Броня 20%", "Armor 20%"), cfg.priceArmor[0], cur.armorLevel == 1, 1, prog_rules::VehicleArmorUpgradeRank(1)});
            g_subOptions.push_back({ui::Loc("Броня 40%", "Armor 40%"), cfg.priceArmor[1], cur.armorLevel == 2, 2, prog_rules::VehicleArmorUpgradeRank(2)});
            g_subOptions.push_back({ui::Loc("Броня 60%", "Armor 60%"), cfg.priceArmor[2], cur.armorLevel == 3, 3, prog_rules::VehicleArmorUpgradeRank(3)});
            g_subOptions.push_back({ui::Loc("Броня 80%", "Armor 80%"), cfg.priceArmor[3], cur.armorLevel == 4, 4, prog_rules::VehicleArmorUpgradeRank(4)});
            g_subOptions.push_back({ui::Loc("Броня 100%", "Armor 100%"), cfg.priceArmor[4], cur.armorLevel == 5, 5, prog_rules::VehicleArmorUpgradeRank(5)});
            break;

        case CategoryId::Plate:
            g_subOptions.push_back({ui::Loc("Ввести свой номер", "Enter Custom Plate"), cfg.pricePlate, false, -100, prog_rules::CustomPlateRank()});
            for (int i = 0; i < 7; ++i) {
                bool eq = (std::strcmp(cur.plateText, kPlatePresets[i]) == 0);
                g_subOptions.push_back({std::string(kPlatePresets[i]), cfg.pricePlate, eq, i, prog_rules::CustomPlateRank()});
            }
            break;

        case CategoryId::Horn:
            g_subOptions.push_back({ui::Loc("Стандартный клаксон", "Standard Horn"), 0, cur.hornType == 0, 0, 1});
            g_subOptions.push_back({ui::Loc("Грузовой сигнал", "Truck Airhorn"), cfg.priceHorn, cur.hornType == 1, 1, prog_rules::CustomHornRank()});
            g_subOptions.push_back({ui::Loc("Спортивный сигнал", "Sport Dual-Tone"), cfg.priceHorn, cur.hornType == 2, 2, prog_rules::CustomHornRank()});
            g_subOptions.push_back({ui::Loc("Классический сигнал", "Classic Horn"), cfg.priceHorn, cur.hornType == 3, 3, prog_rules::CustomHornRank()});
            g_subOptions.push_back({ui::Loc("Музыкальный сигнал", "Musical Horn"), cfg.priceHorn, cur.hornType == 4, 4, prog_rules::CustomHornRank()});
            break;

        case CategoryId::Registration: {
            const int maxVeh = std::min(cfg.maxVehicles, mod::MAX_OWNED_VEHICLES);
            int ownedSlot = garage::FindSlotForLiveVehicle(veh);
            if (ownedSlot < 0) {
                int freeSlot = garage::FindFreeSlot();
                if (freeSlot >= 0) {
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s #%d/%d",
                        ui::Loc("Зарегистрировать, место", "Register in Slot").c_str(), freeSlot + 1, maxVeh);
                    g_subOptions.push_back({buf, cfg.priceRegister, false, 1});
                } else {
                    g_subOptions.push_back({ui::Loc("Гараж полон", "Garage Full"), 0, false, 0});
                }
            } else {
                g_subOptions.push_back({ui::Loc("Сохранить изменения", "Save Latest Changes"), 0, true, 2});
                g_subOptions.push_back({ui::Loc("Снять с учёта", "Unregister Vehicle"), 0, false, 3});
            }
            break;
        }
        default:
            break;
    }

    g_subCursor = 0;
    for (int i = 0; i < static_cast<int>(g_subOptions.size()); ++i) {
        if (g_subOptions[i].installed) { g_subCursor = i; break; }
    }
}

// Compute hypothetical tuning for live Stats Panel preview when hovering a submenu item!
mod::PerformanceTuning BuildPreviewTuningForStats() {
    auto t = g_savedTuningBeforeSub;
    if (!g_inSubmenu || g_subOptions.empty()) {
        return g_workshopVeh ? GetCurrentVehTuning(g_workshopVeh) : t;
    }
    int val = g_subOptions[g_subCursor].value;
    switch (g_activeSubCat) {
        case CategoryId::Engine:       t.engineLevel       = static_cast<uint8_t>(val); break;
        case CategoryId::Transmission: t.transmissionLevel = static_cast<uint8_t>(val); break;
        case CategoryId::Suspension:   t.suspensionLevel   = static_cast<uint8_t>(val); break;
        case CategoryId::Brakes:       t.brakesLevel       = static_cast<uint8_t>(val); break;
        case CategoryId::Tires:
            if (val != 100) t.tiresGripLevel = static_cast<uint8_t>(val);
            break;
        case CategoryId::Turbo:        t.turbo             = (val != 0); break;
        case CategoryId::Armor:        t.armorLevel        = static_cast<uint8_t>(val); break;
        default: break;
    }
    return t;
}

mod::VehicleWear BuildPreviewWearForStats(sa::CVehicle* veh) {
    auto w = tuning::GetLiveWear(veh);
    if (!g_inSubmenu || g_activeSubCat != CategoryId::Maintenance || g_subOptions.empty()) return w;
    int val = g_subOptions[g_subCursor].value;
    switch (val) {
        case 100: w = mod::VehicleWear{}; break;
        case 0:   w.engine       = 0.0f; break;
        case 1:   w.transmission = 0.0f; break;
        case 2:   w.brakes       = 0.0f; break;
        case 3:   w.tires        = 0.0f; break;
        case 4:   w.suspension   = 0.0f; break;
        case 5:   w.chassis      = 0.0f; break;
        default: break;
    }
    return w;
}

void ApplySubPreview(sa::CVehicle* veh) {
    if (!veh || g_subOptions.empty()) return;
    int val = g_subOptions[g_subCursor].value;

    // Live visual mod preview (Wheels, Spoilers, Bumpers, Skirts, Exhaust, Roof, Hood — skip Nitro on hover so slots never stack!)
    vehmods::ModCat vmc{};
    if (IsVisualModCategory(g_activeSubCat, vmc)) {
        if (vmc == vehmods::ModCat::Nitro) return;
        if (g_previewVisualModId >= 1000 && g_previewVisualModId != g_savedVisualModId) {
            vehmods::RemoveUpgradeLive(veh, g_previewVisualModId);
            g_previewVisualModId = -1;
        }
        if (val >= 1000) {
            vehmods::InstallUpgradeLive(veh, static_cast<int16_t>(val));
            g_previewVisualModId = static_cast<int16_t>(val);
        } else {
            vehmods::RemoveAllUpgradesInCat(veh, vmc);
            g_previewVisualModId = -1;
        }
        g_previewModified = true;
        return;
    }

    if (g_activeSubCat == CategoryId::Paintjob) {
        int32_t h = sa::GetVehicleHandle(veh);
        if (h > 0) sa::ScriptCmd(0x06ED).Int(h).Int(val).Run();
        g_previewModified = true;
        return;
    }
    if (g_activeSubCat == CategoryId::PaintPrimary) {
        int32_t h = sa::GetVehicleHandle(veh);
        if (h > 0) sa::ScriptCmd(0x0229).Int(h).Int(val).Int(g_savedCol2).Run();
        g_previewModified = true;
        return;
    }
    if (g_activeSubCat == CategoryId::PaintSecondary) {
        int32_t h = sa::GetVehicleHandle(veh);
        if (h > 0) sa::ScriptCmd(0x0229).Int(h).Int(g_savedCol1).Int(val).Run();
        g_previewModified = true;
        return;
    }
    if (g_activeSubCat == CategoryId::Suspension) {
        auto preview = g_savedTuningBeforeSub;
        preview.suspensionLevel = static_cast<uint8_t>(val);
        tuning::ApplyTuning(veh, preview);
        g_previewModified = true;
        return;
    }
    if (g_activeSubCat == CategoryId::Horn) {
        audio::UpdateCustomHorn(val, val > 0);
    }
}

void RevertSubPreview(sa::CVehicle* veh) {
    audio::UpdateCustomHorn(0, false);
    if (!g_previewModified || !sa::IsVehicleValid(veh)) {
        g_previewModified = false;
        g_previewVisualModId = -1;
        return;
    }

    vehmods::ModCat vmc{};
    if (IsVisualModCategory(g_activeSubCat, vmc)) {
        int16_t curM = vehmods::FindInstalledUpgradeInCat(veh, vmc);
        if (curM >= 1000 && curM != g_savedVisualModId) {
            vehmods::RemoveUpgradeLive(veh, curM);
        }
        if (g_savedVisualModId >= 1000 && !vehmods::VehicleHasUpgradeId(veh, g_savedVisualModId)) {
            vehmods::InstallUpgradeLive(veh, g_savedVisualModId);
        }
        g_previewVisualModId = -1;
    } else if (g_activeSubCat == CategoryId::Paintjob) {
        int32_t h = sa::GetVehicleHandle(veh);
        if (h > 0) sa::ScriptCmd(0x06ED).Int(h).Int(g_savedPaintjob < 0 ? 3 : g_savedPaintjob).Run();
    } else if (g_activeSubCat == CategoryId::PaintPrimary || g_activeSubCat == CategoryId::PaintSecondary) {
        int32_t h = sa::GetVehicleHandle(veh);
        if (h > 0) sa::ScriptCmd(0x0229).Int(h).Int(g_savedCol1).Int(g_savedCol2).Run();
    } else {
        tuning::ApplyTuning(veh, g_savedTuningBeforeSub);
    }
    g_previewModified = false;
}

void CommitCustomPlate(sa::CVehicle* veh, const std::string& plateStr) {
    if (!veh || plateStr.empty()) return;
    int cost = mod::Config().pricePlate;
    if (sa::GetPlayerMoney() < cost) {
        sa::PlayFrontendSound(sa::SFX_ERROR);
        ui::ShowHelp("~r~Недостаточно денег!", "~r~Not enough money!");
        return;
    }

    sa::AddPlayerMoney(-cost);
    auto next = g_savedTuningBeforeSub;
    size_t len = std::min<size_t>(plateStr.size(), 8);
    std::memcpy(next.plateText, plateStr.c_str(), len);
    next.plateText[len] = '\0';

    // Update live plate texture IMMEDIATELY on the vehicle in the workshop!
    sa::ApplyLiveCustomPlate(veh, next.plateText);
    sa::ScriptCmd(0x0674).Int(veh->GetModelIndex()).Str8(next.plateText).Run();

    g_savedTuningBeforeSub = next;
    tuning::ApplyTuning(veh, next);
    sa::PlayFrontendSound(sa::SFX_BUY);

    int slot = garage::FindSlotForLiveVehicle(veh);
    if (slot >= 0) {
        garage::SnapshotVehicleToSlot(veh, slot);
        garage::SaveNow();
    }

    ui::ShowHelp("~g~Новый номерной знак установлен!", "~g~Custom license plate installed!");
    RebuildSubOptions(CategoryId::Plate, veh);
}

void FocusCameraForCategory(CategoryId cat, sa::CVehicle* veh, bool snapImmediate) {
    if (!sa::IsVehicleValid(veh)) return;
    const bool bike = veh->IsBikeLike();
    sa::CVector fwd = veh->GetForward();
    float fwdAng = std::atan2(fwd.y, fwd.x);

    float relAng  = -0.68f;
    float dist    = bike ? 2.95f : 3.85f;
    float height  = 1.20f;
    float lookZ   = 0.28f;
    float lookFwd = 0.0f;

    switch (cat) {
        case CategoryId::FrontBumper:
        case CategoryId::Hood:
        case CategoryId::AuxLights:
        case CategoryId::Engine:
        case CategoryId::Turbo:
        case CategoryId::Transmission:
            relAng  = -0.36f;
            dist    = bike ? 2.55f : 3.25f;
            height  = 0.96f;
            lookZ   = 0.22f;
            lookFwd = bike ? 0.35f : 0.72f;
            break;

        case CategoryId::RearBumper:
        case CategoryId::Exhaust:
        case CategoryId::Plate:
        case CategoryId::Nitro:
            relAng  = 3.14159265f + 0.34f;
            dist    = bike ? 2.45f : 3.10f;
            height  = 0.86f;
            lookZ   = 0.24f;
            lookFwd = bike ? -0.35f : -0.82f;
            break;

        case CategoryId::Spoilers:
            relAng  = 3.14159265f + 0.54f;
            dist    = bike ? 2.65f : 3.45f;
            height  = 1.24f;
            lookZ   = 0.44f;
            lookFwd = -0.72f;
            break;

        case CategoryId::Wheels:
        case CategoryId::SideSkirt:
        case CategoryId::Suspension:
        case CategoryId::Brakes:
        case CategoryId::Tires:
        case CategoryId::Hydraulics:
            relAng  = -1.52f;
            dist    = bike ? 2.55f : 3.30f;
            height  = 0.72f;
            lookZ   = 0.10f;
            lookFwd = 0.0f;
            break;

        case CategoryId::Roof:
            relAng  = -0.78f;
            dist    = bike ? 2.80f : 3.55f;
            height  = 1.72f;
            lookZ   = 0.52f;
            lookFwd = 0.0f;
            break;

        default:
            break;
    }

    if (!g_camRig.active || snapImmediate) {
        g_camRig.Begin(fwdAng + relAng, dist, height, 2.05f, 5.45f, 0.0f, false);
        g_camRig.minPitch = -0.25f;
        g_camRig.maxPitch =  0.48f;
    }
    g_camRig.SetTargetPose(fwdAng + relAng, dist, height, lookZ, lookFwd, snapImmediate);
}

void EnterSubmenu(CategoryId cat, sa::CVehicle* veh) {
    if (!veh) return;

    g_activeSubCat         = cat;
    g_savedTuningBeforeSub = GetCurrentVehTuning(veh);
    g_savedCol1            = veh->PrimaryColor();
    g_savedCol2            = veh->SecondaryColor();
    {
        int32_t h = sa::GetVehicleHandle(veh), pj = -1;
        if (h > 0) sa::ScriptCmd(0x0988).Int(h).Out(pj).Run();
        g_savedPaintjob = (pj >= 0 && pj <= 2) ? static_cast<int8_t>(pj) : -1;
    }
    vehmods::ModCat vmc{};
    g_savedVisualModId   = IsVisualModCategory(cat, vmc) ? vehmods::FindInstalledUpgradeInCat(veh, vmc) : -1;
    g_previewVisualModId = -1;
    g_previewModified    = false;

    RebuildSubOptions(cat, veh);
    g_inSubmenu = true;
    if (g_standaloneMode) {
        FocusCameraForCategory(cat, veh, false);
    }
    sa::PlayFrontendSound(sa::SFX_SELECT);
    ApplySubPreview(veh);
}

void PurchaseSubOption(sa::CVehicle* veh) {
    if (!veh || g_subOptions.empty()) return;
    g_standaloneEnteredMs = 0;
    const auto& opt = g_subOptions[g_subCursor];

    if (!opt.installed && !modbus::IsRankUnlocked(opt.reqRank)) {
        sa::PlayFrontendSound(sa::SFX_ERROR);
        ui::ShowRankLockedHelp(opt.reqRank);
        return;
    }

    // Special interactive plate typing entry
    if (g_activeSubCat == CategoryId::Plate && opt.value == -100) {
        g_plateInputBuf = g_savedTuningBeforeSub.plateText;
        g_typingPlate   = true;
        sa::PlayFrontendSound(sa::SFX_SELECT);
        return;
    }

    // Maintenance Hub: (1) Visual/Body/Parts Repair (only when damaged!), (2) Open Wear Service submenu
    if (g_activeSubCat == CategoryId::MaintenanceHub) {
        if (opt.value == 1) {
            if (opt.installed || !sa::IsVehicleVisuallyDamaged(veh)) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("Транспорт не повреждён, ремонт не требуется.",
                             "Vehicle is intact, no repair needed.");
                return;
            }
            int cost = opt.price;
            if (cost > 0 && sa::GetPlayerMoney() < cost) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("~r~Недостаточно денег для ремонта!", "~r~Not enough money for repair!");
                return;
            }
            if (cost > 0) sa::AddPlayerMoney(-cost);
            int32_t h = sa::GetVehicleHandle(veh);
            if (h > 0) {
                sa::ScriptCmd(0x0A30).Int(h).Run();              // FIX_CAR (restores bumpers, doors, panels, lights, tires, HP!)
                sa::ScriptCmd(0x0224).Int(h).Int(1000).Run();    // SET_CAR_HEALTH 1000
                sa::ScriptCmd(0x0878).Int(h).Float(0.0f).Run();  // SET_VEHICLE_DIRT_LEVEL 0.0 (fresh shine!)
            }
            int ownedSlot = garage::FindSlotForLiveVehicle(veh);
            if (ownedSlot >= 0) {
                garage::SnapshotVehicleToSlot(veh, ownedSlot);
                garage::SaveNow();
            }
            sa::PlayFrontendSound(sa::SFX_BUY);
            ui::ShowHelp("~g~Автомобиль полностью отремонтирован!", "~g~Vehicle fully repaired & cleaned!");
            RebuildSubOptions(CategoryId::MaintenanceHub, veh);
            return;
        }
        if (opt.value == 2) {
            g_activeSubCat = CategoryId::Maintenance;
            RebuildSubOptions(CategoryId::Maintenance, veh);
            sa::PlayFrontendSound(sa::SFX_SELECT);
            return;
        }
        return;
    }

    // Special ETS 2 Maintenance & Part Overhaul purchase
    if (g_activeSubCat == CategoryId::Maintenance) {
        if (opt.installed || opt.price <= 0) {
            sa::PlayFrontendSound(sa::SFX_ERROR);
            ui::ShowHelp("Узел в отличном состоянии.", "Part is already in mint condition.");
            return;
        }
        if (sa::GetPlayerMoney() < opt.price) {
            sa::PlayFrontendSound(sa::SFX_ERROR);
            ui::ShowHelp("~r~Недостаточно денег для обслуживания!", "~r~Not enough money for maintenance!");
            return;
        }
        sa::AddPlayerMoney(-opt.price);
        auto w = tuning::GetLiveWear(veh);
        switch (opt.value) {
            case 100: w = mod::VehicleWear{}; break;
            case 0:   w.engine       = 0.0f; break;
            case 1:   w.transmission = 0.0f; break;
            case 2:   w.brakes       = 0.0f; break;
            case 3:   w.tires        = 0.0f; break;
            case 4:   w.suspension   = 0.0f; break;
            case 5:   w.chassis      = 0.0f; break;
            default: break;
        }
        tuning::SetLiveWear(veh, w);
        if (opt.value == 100 || opt.value == 5) {
            int32_t h = sa::GetVehicleHandle(veh);
            if (h > 0) {
                sa::ScriptCmd(0x0A30).Int(h).Run(); // FIX_CAR
                sa::ScriptCmd(0x0878).Int(h).Float(0.0f).Run();
            }
        }
        int ownedSlot = garage::FindSlotForLiveVehicle(veh);
        if (ownedSlot >= 0) {
            garage::SnapshotVehicleToSlot(veh, ownedSlot);
            garage::SaveNow();
        }
        sa::PlayFrontendSound(sa::SFX_BUY);
        ui::ShowHelp("~g~Обслуживание выполнено!~w~ Характеристики восстановлены.",
                     "~g~Maintenance complete!~w~ Performance restored.");
        RebuildSubOptions(CategoryId::Maintenance, veh);
        return;
    }

    // Special Registration actions
    if (g_activeSubCat == CategoryId::Registration) {
        if (opt.value == 0) { sa::PlayFrontendSound(sa::SFX_ERROR); return; }
        if (opt.value == 1) {
            if (sa::GetPlayerMoney() < opt.price) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("~r~Недостаточно денег для регистрации!", "~r~Not enough money to register!");
                return;
            }
            int slot = garage::RegisterVehicle(veh);
            if (slot >= 0) {
                sa::AddPlayerMoney(-opt.price);
                sa::PlayFrontendSound(sa::SFX_BUY);
                auto* bus = modbus::GetBus();
                int keyVk = (bus && bus->phoneInstalled) ? modbus::GetPhoneKey() : mod::Config().callMenuKey;
                std::string keyLbl = common::GetVirtualKeyLabel(keyVk);
                char msgRus[160], msgEng[160];
                std::snprintf(msgRus, sizeof(msgRus), "~g~Транспорт зарегистрирован.~w~ Место #%d. Вызов по ~y~%s~w~.",
                              slot + 1, keyLbl.c_str());
                std::snprintf(msgEng, sizeof(msgEng), "~g~Vehicle registered.~w~ Slot #%d. Call via ~y~%s~w~.",
                              slot + 1, keyLbl.c_str());
                ui::ShowHelp(msgRus, msgEng);
                g_inSubmenu = false;
            } else {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("~r~Личный гараж заполнен.", "~r~Personal garage is full.");
            }
            return;
        }
        if (opt.value == 2) {
            int slot = garage::FindSlotForLiveVehicle(veh);
            if (slot >= 0) {
                garage::SnapshotVehicleToSlot(veh, slot);
                garage::SaveNow();
                sa::PlayFrontendSound(sa::SFX_BUY);
                ui::ShowHelp("~g~Изменения сохранены в гараже.", "~g~Vehicle changes saved to garage.");
            }
            g_inSubmenu = false;
            return;
        }
        if (opt.value == 3) {
            int slot = garage::FindSlotForLiveVehicle(veh);
            if (slot >= 0) {
                garage::UnregisterSlot(slot);
                sa::PlayFrontendSound(sa::SFX_BACK);
                ui::ShowHelp("Транспорт снят с учёта.", "Vehicle unregistered.");
            }
            g_inSubmenu = false;
            return;
        }
        return;
    }

    if (opt.installed && g_activeSubCat != CategoryId::Tires) {
        sa::PlayFrontendSound(sa::SFX_ERROR);
        ui::ShowHelp("Уже установлено.", "Already installed.");
        return;
    }

    int cost = opt.installed ? 0 : opt.price;
    if (cost > 0 && sa::GetPlayerMoney() < cost) {
        sa::PlayFrontendSound(sa::SFX_ERROR);
        ui::ShowHelp("~r~Недостаточно денег!", "~r~Not enough money!");
        return;
    }

    // Visual Mod Purchase (Wheels, Spoilers, Bumpers, Skirts, Exhaust, Roof, Hood, Lights, Nitro)
    vehmods::ModCat vmc{};
    if (IsVisualModCategory(g_activeSubCat, vmc)) {
        if (cost > 0) sa::AddPlayerMoney(-cost);
        if (vmc == vehmods::ModCat::Nitro) {
            vehmods::InstallNitroClean(veh, static_cast<int16_t>(opt.value));
        } else if (opt.value < 1000) {
            vehmods::RemoveAllUpgradesInCat(veh, vmc);
        } else if (!vehmods::VehicleHasUpgradeId(veh, static_cast<int16_t>(opt.value))) {
            vehmods::RemoveAllUpgradesInCat(veh, vmc);
            vehmods::InstallUpgradeLive(veh, static_cast<int16_t>(opt.value));
        }
        g_savedVisualModId   = static_cast<int16_t>(opt.value);
        g_previewVisualModId = -1;
        g_previewModified    = false;
        sa::PlayFrontendSound(sa::SFX_BUY);
        int slot = garage::FindSlotForLiveVehicle(veh);
        if (slot >= 0) { garage::SnapshotVehicleToSlot(veh, slot); garage::SaveNow(); }
        RebuildSubOptions(g_activeSubCat, veh);
        return;
    }

    // Paintjob purchase
    if (g_activeSubCat == CategoryId::Paintjob) {
        if (cost > 0) sa::AddPlayerMoney(-cost);
        g_savedPaintjob   = (opt.value >= 0 && opt.value <= 2) ? static_cast<int8_t>(opt.value) : -1;
        g_previewModified = false;
        sa::PlayFrontendSound(sa::SFX_BUY);
        int slot = garage::FindSlotForLiveVehicle(veh);
        if (slot >= 0) { garage::SnapshotVehicleToSlot(veh, slot); garage::SaveNow(); }
        RebuildSubOptions(g_activeSubCat, veh);
        return;
    }

    // Color purchase
    if (g_activeSubCat == CategoryId::PaintPrimary || g_activeSubCat == CategoryId::PaintSecondary) {
        if (cost > 0) sa::AddPlayerMoney(-cost);
        if (g_activeSubCat == CategoryId::PaintPrimary) g_savedCol1 = static_cast<uint8_t>(opt.value);
        else g_savedCol2 = static_cast<uint8_t>(opt.value);
        int32_t h = sa::GetVehicleHandle(veh);
        if (h > 0) sa::ScriptCmd(0x0229).Int(h).Int(g_savedCol1).Int(g_savedCol2).Run();
        g_previewModified = false;
        sa::PlayFrontendSound(sa::SFX_BUY);
        int slot = garage::FindSlotForLiveVehicle(veh);
        if (slot >= 0) { garage::SnapshotVehicleToSlot(veh, slot); garage::SaveNow(); }
        RebuildSubOptions(g_activeSubCat, veh);
        return;
    }

    // Preset License Plate purchase (updates live IMMEDIATELY!)
    if (g_activeSubCat == CategoryId::Plate) {
        CommitCustomPlate(veh, kPlatePresets[opt.value]);
        return;
    }

    // Performance GTA 5 Upgrade purchase
    auto next = g_savedTuningBeforeSub;
    switch (g_activeSubCat) {
        case CategoryId::Engine:       next.engineLevel       = static_cast<uint8_t>(opt.value); break;
        case CategoryId::Transmission: next.transmissionLevel = static_cast<uint8_t>(opt.value); break;
        case CategoryId::Suspension:   next.suspensionLevel   = static_cast<uint8_t>(opt.value); break;
        case CategoryId::Brakes:       next.brakesLevel       = static_cast<uint8_t>(opt.value); break;
        case CategoryId::Tires:
            if (opt.value == 100) next.bulletproofTires = !next.bulletproofTires;
            else                  next.tiresGripLevel   = static_cast<uint8_t>(opt.value);
            break;
        case CategoryId::Turbo:
            next.turbo = (opt.value != 0);
            break;
        case CategoryId::Armor:        next.armorLevel        = static_cast<uint8_t>(opt.value); break;
        case CategoryId::Horn:
            next.hornType = static_cast<uint8_t>(opt.value);
            audio::UpdateCustomHorn(0, false);
            break;
        default: break;
    }

    if (cost > 0) sa::AddPlayerMoney(-cost);
    g_savedTuningBeforeSub = next;
    g_previewModified      = false;
    tuning::ApplyTuning(veh, next);
    sa::PlayFrontendSound(sa::SFX_BUY);

    int ownedSlot = garage::FindSlotForLiveVehicle(veh);
    if (ownedSlot >= 0) {
        garage::SnapshotVehicleToSlot(veh, ownedSlot);
        garage::SaveNow();
    }

    RebuildSubOptions(g_activeSubCat, veh);
}

// Handle direct keyboard typing for Custom License Plate (A-Z, 0-9, Space, '-', Backspace, Enter, RMB cancel)
void ProcessPlateTypingInput(sa::CVehicle* veh) {
    if (!integrations::sacoop::IsGameWindowFocused() || integrations::sacoop::IsOverlayActive()) return;
    const auto& k = ui::Keys();

    if (k.JustPressed(VK_RBUTTON)) {
        g_typingPlate = false;
        ui::LockMenuInputBriefly(160);
        ui::TriggerPostCloseShield(160);
        sa::PlayFrontendSound(sa::SFX_BACK);
        return;
    }
    if (k.JustPressed(VK_RETURN)) {
        g_typingPlate = false;
        if (!g_plateInputBuf.empty()) {
            CommitCustomPlate(veh, g_plateInputBuf);
        } else {
            sa::PlayFrontendSound(sa::SFX_BACK);
        }
        return;
    }
    if (k.Repeated(VK_BACK)) {
        if (!g_plateInputBuf.empty()) {
            g_plateInputBuf.pop_back();
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        }
        return;
    }

    if (g_plateInputBuf.size() < 8) {
        for (int vk = 'A'; vk <= 'Z'; ++vk) {
            if (k.JustPressed(vk)) {
                g_plateInputBuf.push_back(static_cast<char>(vk));
                sa::PlayFrontendSound(sa::SFX_SCROLL);
                return;
            }
        }
        for (int vk = '0'; vk <= '9'; ++vk) {
            if (k.JustPressed(vk)) {
                g_plateInputBuf.push_back(static_cast<char>(vk));
                sa::PlayFrontendSound(sa::SFX_SCROLL);
                return;
            }
        }
        for (int vk = VK_NUMPAD0; vk <= VK_NUMPAD9; ++vk) {
            if (k.JustPressed(vk)) {
                g_plateInputBuf.push_back(static_cast<char>('0' + (vk - VK_NUMPAD0)));
                sa::PlayFrontendSound(sa::SFX_SCROLL);
                return;
            }
        }
        if (k.JustPressed(VK_SPACE)) {
            g_plateInputBuf.push_back(' ');
            sa::PlayFrontendSound(sa::SFX_SCROLL);
            return;
        }
        if (k.JustPressed(VK_OEM_MINUS) || k.JustPressed(VK_SUBTRACT)) {
            g_plateInputBuf.push_back('-');
            sa::PlayFrontendSound(sa::SFX_SCROLL);
            return;
        }
    }
}

// ============================================================================
// Standalone Mode B Enter / Exit (Real GTA SA Mod Shop Interiors!)
// ============================================================================
void EnterStandaloneWorkshop(int shopIdx, sa::CVehicle* veh) {
    if (!sa::IsVehicleValid(veh) || shopIdx < 0 || shopIdx >= 5) return;
    int32_t h = sa::GetVehicleHandle(veh);
    sa::CPed* ped = sa::FindPlayerPed(0);
    int32_t pedH = sa::GetPedHandle(ped);
    if (h <= 0 || pedH <= 0) return;

    vehmods::EnsureLoaded();
    const auto& shop = kModShops[shopIdx];

    g_standaloneMode      = true;
    g_standaloneShopIdx   = shopIdx;
    g_standaloneEnteredMs = sa::GetTimeMs();
    g_workshopVeh         = veh;
    g_inSubmenu           = false;
    g_typingPlate         = false;
    g_mainCursor          = 0;

    sa::ScriptCmd(0x03E6).Run();                    // CLEAR_HELP
    sa::ScriptCmd(0x0361).Str8(shop.name).Run();    // CLOSE_GARAGE
    sa::ScriptCmd(0x01B4).Int(0).Int(0).Run();      // SET_PLAYER_CONTROL false
    sa::ScriptCmd(0x04BA).Int(h).Float(0.0f).Run(); // SET_CAR_FORWARD_SPEED 0

    // Match Rockstar's exact carmod1.scm placement: REQUEST_COLLISION -> LOAD_SCENE -> SET_CAR_COORDINATES(shop.intZ) -> NEVER FREEZE!
    sa::ScriptCmd(0x04E4).Float(shop.intX).Float(shop.intY).Run(); // REQUEST_COLLISION
    sa::ScriptCmd(0x04BB).Int(shop.interiorId).Run();              // SET_AREA_VISIBLE
    sa::ScriptCmd(0x0860).Int(pedH).Int(shop.interiorId).Run();    // SET_CHAR_AREA_VISIBLE
    sa::ScriptCmd(0x0840).Int(h).Int(shop.interiorId).Run();       // SET_VEHICLE_AREA_VISIBLE
    sa::ScriptCmd(0x03CB).Float(shop.intX).Float(shop.intY).Float(shop.intZ).Run(); // LOAD_SCENE

    veh->MoveSpeed() = {0.0f, 0.0f, 0.0f};
    sa::ScriptCmd(0x0519).Int(h).Int(0).Run();
    sa::ScriptCmd(0x00AB).Int(h).Float(shop.intX).Float(shop.intY).Float(shop.intZ).Run();
    sa::ScriptCmd(0x0175).Int(h).Float(shop.intHeading).Run();
    sa::ScriptCmd(0x04BA).Int(h).Float(0.0f).Run();
    sa::ScriptCmd(0x016A).Int(260).Int(1).Run();    // Smooth fade-in

    // Assign realistic 25%-75% wear to any newly-picked street vehicle entering the workshop!
    tuning::EnsureStreetVehicleWear(veh);

    FocusCameraForCategory(CategoryId::VanillaItem, veh, true);
    RebuildMainEntries(nullptr, veh);
    sa::PlayFrontendSound(sa::SFX_SELECT);
    modlog::Info("[Workshop] Entered interior %d (%s) for model %d",
                 shop.interiorId, shop.name, veh->GetModelIndex());
}

void ExitStandaloneWorkshop() {
    if (!g_standaloneMode) return;
    audio::UpdateCustomHorn(0, false);
    g_typingPlate = false;

    if (g_inSubmenu && g_workshopVeh) {
        RevertSubPreview(g_workshopVeh);
    }

    int shopIdx = g_standaloneShopIdx;
    sa::CPed* ped = sa::FindPlayerPed(0);
    int32_t pedH = sa::GetPedHandle(ped);

    if (sa::IsVehicleValid(g_workshopVeh)) {
        int32_t h = sa::GetVehicleHandle(g_workshopVeh);
        int ownedSlot = garage::FindSlotForLiveVehicle(g_workshopVeh);
        if (ownedSlot >= 0) {
            garage::SnapshotVehicleToSlot(g_workshopVeh, ownedSlot);
            garage::SaveNow();
        }

        if (shopIdx >= 0 && shopIdx < 5 && h > 0) {
            const auto& shop = kModShops[shopIdx];
            const float exX = g_hasCustomReturn ? g_customReturnPos.x : shop.exitX;
            const float exY = g_hasCustomReturn ? g_customReturnPos.y : shop.exitY;
            const float exZ = g_hasCustomReturn ? g_customReturnPos.z : shop.exitZ;
            const float exH = g_hasCustomReturn ? g_customReturnHdg   : shop.exitHeading;
            sa::ScriptCmd(0x04E4).Float(exX).Float(exY).Run(); // REQUEST_COLLISION
            sa::ScriptCmd(0x04BB).Int(0).Run();
            if (pedH > 0) sa::ScriptCmd(0x0860).Int(pedH).Int(0).Run();
            sa::ScriptCmd(0x0840).Int(h).Int(0).Run();
            // Synchronously stream exterior pavement collision BEFORE querying ground Z so the car NEVER falls!
            sa::ScriptCmd(0x03CB).Float(exX).Float(exY).Float(exZ).Run(); // LOAD_SCENE

            float groundZ = exZ;
            sa::ScriptCmd(0x02CE).Float(exX).Float(exY).Float(exZ + 2.5f).Out(groundZ).Run();
            float placeZ = (groundZ > exZ - 3.0f && groundZ < exZ + 3.0f) ? (groundZ + 0.04f) : exZ;

            g_workshopVeh->MoveSpeed() = {0.0f, 0.0f, 0.0f};
            sa::ScriptCmd(0x00AB).Int(h).Float(exX).Float(exY).Float(placeZ + 0.14f).Run();
            sa::ScriptCmd(0x0175).Int(h).Float(exH).Run();
            sa::ScriptCmd(0x04BA).Int(h).Float(0.0f).Run();
            sa::ScriptCmd(0x0519).Int(h).Int(0).Run(); // FREEZE_CAR_POSITION false
            sa::ScriptCmd(0x020A).Int(h).Int(1).Run(); // LOCK_CAR_DOORS unlocked
            if (!g_hasCustomReturn) {
                sa::ScriptCmd(0x0361).Str8(shop.name).Run(); // Keep garage door closed until player drives away
                g_doorBlockedShopIdx = shopIdx;
            }
        } else if (h > 0) {
            sa::ScriptCmd(0x0519).Int(h).Int(0).Run();
            sa::ScriptCmd(0x020A).Int(h).Int(1).Run();
        }
    } else {
        sa::ScriptCmd(0x04BB).Int(0).Run();
        if (pedH > 0) sa::ScriptCmd(0x0860).Int(pedH).Int(0).Run();
    }

    sa::ScriptCmd(0x03E6).Run();               // CLEAR_HELP
    sa::ScriptCmd(0x02EB).Run();               // RESTORE_CAMERA_JUMPCUT
    sa::ScriptCmd(0x01B4).Int(0).Int(1).Run(); // SET_PLAYER_CONTROL true
    sa::ScriptCmd(0x07CC).Int(0).Int(1).Run(); // SET_PLAYER_ENTER_CAR_BUTTON true (fixes 'F' locked after mod shop!)
    sa::GetPad0()[0x119] = 0;                  // Directly clear CPad::bDisablePlayerEnterCar
    sa::ScriptCmd(0x016A).Int(260).Int(1).Run();

    g_standaloneMode  = false;
    g_hasCustomReturn = false;
    g_inSubmenu       = false;
    g_workshopVeh     = nullptr;
    g_waitLeaveBox   = true;
    g_standaloneCooldownUntilMs = sa::GetTimeMs() + 4000;
    ui::TriggerPostCloseShield(200);
    sa::PlayFrontendSound(sa::SFX_BACK);
}

void ProcessMenuInput(sa::tMenuPanel* vanillaPanel, sa::CVehicle* veh) {
    if (g_typingPlate) {
        sa::ClearPadModalInputs(false); // Keep Esc from opening Pause Menu while canceling plate text entry
        ProcessPlateTypingInput(veh);
        return;
    }

    // Unified ListInputController: Wheel/Arrows/WASD = Scroll, F/Enter/LMB = Select, Backspace/RMB = Back/Exit
    // In standalone workshop mode, LMB drag & wheel OUTSIDE menu control the 3D orbit/zoom camera!
    auto in = ui::ListInput().Poll(true, true, g_standaloneMode);

    if (g_inSubmenu) {
        int n = static_cast<int>(g_subOptions.size());
        if (n > 0) {
            if (ui::ListInput().ApplyToCursor(g_subCursor, n, in, true)) {
                sa::PlayFrontendSound(sa::SFX_SCROLL);
                ApplySubPreview(veh);
            } else if (in.accept) {
                PurchaseSubOption(veh);
            }
        }
        if (in.back) {
            RevertSubPreview(veh);
            if (g_activeSubCat == CategoryId::Maintenance) {
                g_activeSubCat = CategoryId::MaintenanceHub;
                RebuildSubOptions(CategoryId::MaintenanceHub, veh);
                g_subCursor = (g_subOptions.size() > 1) ? 1 : 0;
            } else {
                g_inSubmenu = false;
                if (g_standaloneMode) {
                    FocusCameraForCategory(CategoryId::VanillaItem, veh, false);
                }
            }
            sa::PlayFrontendSound(sa::SFX_BACK);
        }
        return;
    }

    int n = static_cast<int>(g_mainEntries.size());
    if (n <= 0) return;

    if (ui::ListInput().ApplyToCursor(g_mainCursor, n, in)) {
        sa::PlayFrontendSound(sa::SFX_SCROLL);
    } else if (in.accept) {
        const auto& e = g_mainEntries[g_mainCursor];
        if (e.cat == CategoryId::VanillaItem && vanillaPanel) {
            g_forwardVanillaAccept = true;
            g_forwardVanillaRow    = e.vanillaRow;
            sa::PlayFrontendSound(sa::SFX_SELECT);
        } else {
            EnterSubmenu(e.cat, veh);
        }
    } else if (in.back) {
        if (g_standaloneMode) {
            ExitStandaloneWorkshop();
        } else if (vanillaPanel) {
            g_forwardVanillaExit = true;
        }
    }
}

void __cdecl HookedMenuSystemProcess(int8_t panelId) {
    if (gtasav_cfg::Modules().garage && (g_vanillaHookMode || g_forwardVanillaExit)) return;
    if (g_origMenuProcess) g_origMenuProcess(panelId);
}

int FindModShopIndexForGarage(const uint8_t* garage) {
    if (!garage) return -1;
    const char* gname = reinterpret_cast<const char*>(garage + 0x44);
    for (int i = 0; i < 5; ++i) {
        if (_strnicmp(gname, kModShops[i].name, 8) == 0) {
            return i;
        }
    }
    float gx = (*reinterpret_cast<const float*>(garage + 0x28) + *reinterpret_cast<const float*>(garage + 0x2C)) * 0.5f;
    float gy = (*reinterpret_cast<const float*>(garage + 0x30) + *reinterpret_cast<const float*>(garage + 0x34)) * 0.5f;
    for (int i = 0; i < 5; ++i) {
        float dx = gx - kModShops[i].cx;
        float dy = gy - kModShops[i].cy;
        if (dx * dx + dy * dy < 625.0f) {
            return i;
        }
    }
    return -1;
}

uint8_t ExpectedGarageTypeForShop(int shopIdx) {
    if (shopIdx == 1) return 36; // Loco Low Co. (MODLAST)
    if (shopIdx == 3) return 37; // Wheel Arch Angels (MDS1SFS)
    return 38;                   // TransFender (BODLAWN, MDSSFSE, VECMOD)
}

// Proactively guarantees that ANY mod shop door (including Loco Low Co. / Wheel Arch Angels!)
// opens for EVERY land vehicle (Greenwood, bikes, sedans, trucks) when CJ approaches in free roam!
void EnsureNearbyModShopDoorOpen(const sa::CVector& vehPos) {
    if (sa::IsOnMission() || sa::GetActiveInterior() != 0) return;
    const int32_t gCount = sa::garages::GetCount();
    for (int i = 0; i < 5; ++i) {
        if (i == g_doorBlockedShopIdx) continue;
        const auto& s = kModShops[i];
        float dx = vehPos.x - s.cx;
        float dy = vehPos.y - s.cy;
        float distSq = dx * dx + dy * dy;
        if (distSq > 26.0f * 26.0f) continue;

        for (int32_t gi = 0; gi < gCount; ++gi) {
            uint8_t* g = sa::garages::GetGarageAt(gi);
            if (!g) continue;
            if (FindModShopIndexForGarage(g) != i) continue;

            // Ensure garage isn't stuck in locked/closed type (e.g. type 1 before Cesar Vialpando!)
            const uint8_t wantType = ExpectedGarageTypeForShop(i);
            if (g[0x4C] != wantType && (g[0x4C] == 0 || g[0x4C] == 1)) {
                sa::ScriptCmd(0x02FA).Str8(s.name).Int(wantType).Run();
                sa::ScriptCmd(0x0299).Str8(s.name).Run();
                g[0x4C] = wantType;
            }
            // Directly command door to open (m_nDoorState = 3) when CJ pulls up within 15m!
            if (distSq <= 15.0f * 15.0f && (g[0x4D] == 0 || g[0x4D] == 2)) {
                g[0x4D] = 3; // GARAGE_DOOR_OPENING
            }
            break;
        }
    }
}

// Hooks BOTH CGarage::Update calls to CGarage::CanThisGarageModifyCar (0x0044C62E & 0x0044C6CB)
// chaining each site's original function pointer independently (SilentPatch safe!).
bool HandleCanGarageModifyCar(FnCanGarageMod origFn, uint8_t* garage, sa::CVehicle* veh) {
    if (!gtasav_cfg::Modules().garage) {
        return origFn ? origFn(garage, veh) : false;
    }
    if (!garage || !sa::IsVehicleValid(veh)) return false;
    int shopIdx = FindModShopIndexForGarage(garage);
    if (shopIdx >= 0) {
        if (shopIdx == g_doorBlockedShopIdx) return false;
        if (sa::IsOnMission()) {
            return origFn ? origFn(garage, veh) : false;
        }
        return veh->IsLandVehicle();
    }
    return origFn ? origFn(garage, veh) : false;
}

bool __fastcall HookedCanGarageModifyCarClose(uint8_t* garage, void*, sa::CVehicle* veh) {
    return HandleCanGarageModifyCar(g_origCanModClose, garage, veh);
}

bool __fastcall HookedCanGarageModifyCarOpen(uint8_t* garage, void*, sa::CVehicle* veh) {
    return HandleCanGarageModifyCar(g_origCanModOpen, garage, veh);
}

} // namespace

void InstallHooks() {
    uintptr_t orig = mem::HookCall(0x0058FCDA, reinterpret_cast<uintptr_t>(&HookedMenuSystemProcess));
    g_origMenuProcess = reinterpret_cast<FnMenuProcess>(orig);

    g_origCanModClose = reinterpret_cast<FnCanGarageMod>(
        mem::HookCall(0x0044C62E, reinterpret_cast<uintptr_t>(&HookedCanGarageModifyCarClose)));
    g_origCanModOpen = reinterpret_cast<FnCanGarageMod>(
        mem::HookCall(0x0044C6CB, reinterpret_cast<uintptr_t>(&HookedCanGarageModifyCarOpen)));

    modlog::Info("[Workshop] Hooked CMenuSystem::Process (0x0058FCDA) + CGarage::CanModifyCar (0x0044C62E, 0x0044C6CB).");
}

void PreScriptsTick() {
    if (sa::IsPauseMenuActive() || sa::IsCutsceneRunning()) return;

    sa::CVehicle* playerVeh = sa::FindPlayerVehicle(0, false);
    sa::tMenuPanel* topPanel = GetVanillaCarmodMainPanel();

    bool anyCarmodOpen = IsAnyVanillaCarmodPanelOpen();
    if (anyCarmodOpen) {
        g_vanillaEverOpened = true;
        if (playerVeh) g_workshopVeh = playerVeh;
    } else if (g_vanillaEverOpened) {
        g_vanillaEverOpened = false;
        g_vanillaHookMode   = false;
        g_inSubmenu         = false;
        g_typingPlate       = false;
        audio::UpdateCustomHorn(0, false);
        if (sa::IsVehicleValid(g_workshopVeh)) {
            int slot = garage::FindSlotForLiveVehicle(g_workshopVeh);
            if (slot >= 0) {
                garage::SnapshotVehicleToSlot(g_workshopVeh, slot);
                garage::SaveNow();
            }
        }
        g_workshopVeh = nullptr;
    }

    if (topPanel && playerVeh && !g_standaloneMode) {
        if (!g_vanillaHookMode) {
            g_vanillaHookMode = true;
            g_inSubmenu       = false;
            g_typingPlate     = false;
            g_mainCursor      = std::clamp<int>(topPanel->m_nSelectedRow, 0, std::max<int>(0, topPanel->m_nNumRows - 1));
            g_workshopVeh     = playerVeh;
        }
        RebuildMainEntries(topPanel, playerVeh);
        ProcessMenuInput(topPanel, playerVeh);

        if (g_forwardVanillaAccept) {
            topPanel->m_nSelectedRow = static_cast<int8_t>(g_forwardVanillaRow);
            topPanel->m_nAcceptedRow = static_cast<int8_t>(g_forwardVanillaRow);
            uint8_t* pad = sa::GetPad0();
            *reinterpret_cast<int16_t*>(pad + 0x20) = 255;
            *reinterpret_cast<int16_t*>(pad + 0x50) = 0;
            g_forwardVanillaAccept = false;
            g_vanillaHookMode = false;
        } else if (g_forwardVanillaExit) {
            uint8_t* pad = sa::GetPad0();
            sa::ClearPadMenuInputs();
            *reinterpret_cast<int16_t*>(pad + 0x1E) = 255;
            *reinterpret_cast<int16_t*>(pad + 0x4E) = 0;
        } else {
            topPanel->m_nSelectedRow = 0;
            topPanel->m_nAcceptedRow = static_cast<int8_t>(-99);
            sa::ClearPadMenuInputs();
        }
        return;
    }

    g_vanillaHookMode    = false;
    g_forwardVanillaExit = false;

    if (g_standaloneMode) {
        if (!sa::IsVehicleValid(g_workshopVeh) || sa::FindPlayerVehicle(0, false) != g_workshopVeh) {
            ExitStandaloneWorkshop();
            return;
        }
        RebuildMainEntries(nullptr, g_workshopVeh);
        ProcessMenuInput(nullptr, g_workshopVeh);
        sa::ClearPadMenuInputs();
        return;
    }
}

void PostScriptsTick() {
    if (sa::IsPauseMenuActive() || sa::IsCutsceneRunning()) return;
    vehmods::EnsureLoaded();

    // Smart Part Auto-Focus + Manual Orbit (Q/E) + Zoom (Z/X) inside Mod Shop Interior!
    if (g_standaloneMode && sa::IsVehicleValid(g_workshopVeh)) {
        // Keep car parked horizontally ONLY (NEVER call 0x04BA SET_CAR_FORWARD_SPEED per frame because 0x04BA zeroes MoveSpeed.z
        // and causes slow-motion feather-fall in mid-air!). Leaving MoveSpeed.z untouched lets gravity & suspension settle instantaneously!
        g_workshopVeh->MoveSpeed().x = 0.0f;
        g_workshopVeh->MoveSpeed().y = 0.0f;

        // Clear any leftover vanilla "cannot modify this vehicle" help popup right after entering!
        if (g_standaloneEnteredMs != 0 && (sa::GetTimeMs() - g_standaloneEnteredMs) < 1500) {
            sa::ScriptCmd(0x03E6).Run();
        }

        float dt = std::clamp(sa::GetTimeStep() / 50.0f, 0.001f, 0.05f);
        ui::CameraInput cam{};
        if (!g_typingPlate) {
            cam = ui::ListInputController::PollCamera(dt, 1.75f, 2.2f);
            if (cam.resetCam) {
                FocusCameraForCategory(g_inSubmenu ? g_activeSubCat : CategoryId::VanillaItem, g_workshopVeh, false);
                cam.resetCam = false;
            }
        }
        if (!g_camRig.active) {
            FocusCameraForCategory(g_inSubmenu ? g_activeSubCat : CategoryId::VanillaItem, g_workshopVeh, true);
        }
        g_camRig.Update(cam, dt);
        g_camRig.ApplyWithForward(g_workshopVeh->GetPosition(), g_workshopVeh->GetForward(), 0.0f, false);
        return;
    }

    if (IsAnyVanillaCarmodPanelOpen()) {
        g_insideShopIdx = -1;
        return;
    }

    sa::CVehicle* veh = sa::FindPlayerVehicle(0, false);
    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!veh || !ped || veh->GetDriver() != ped || !veh->IsLandVehicle()) {
        g_insideShopIdx = -1;
        g_waitLeaveBox  = false;
        if (ped && g_doorBlockedShopIdx >= 0 && g_doorBlockedShopIdx < 5) {
            sa::CVector pp = ped->GetPosition();
            const auto& bs = kModShops[g_doorBlockedShopIdx];
            float dBlk = std::sqrt((pp.x - bs.cx) * (pp.x - bs.cx) + (pp.y - bs.cy) * (pp.y - bs.cy));
            if (dBlk > 22.0f) g_doorBlockedShopIdx = -1;
        }
        return;
    }

    sa::CVector p = veh->GetPosition();
    int foundInside = -1;

    // After exiting a workshop, keep its garage door CLOSED (via HookedCanGarageModifyCar) until > 22m away!
    if (g_doorBlockedShopIdx >= 0 && g_doorBlockedShopIdx < 5) {
        const auto& bs = kModShops[g_doorBlockedShopIdx];
        float dBlk = std::sqrt((p.x - bs.cx) * (p.x - bs.cx) + (p.y - bs.cy) * (p.y - bs.cy));
        if (dBlk > 22.0f) {
            g_doorBlockedShopIdx = -1;
        }
    }

    // Guarantee ANY mod shop (including Loco Low Co. & Wheel Arch Angels) opens its door for ANY land vehicle!
    EnsureNearbyModShopDoorOpen(p);

    for (int i = 0; i < 5; ++i) {
        const auto& s = kModShops[i];
        if (p.x >= s.minX && p.x <= s.maxX &&
            p.y >= s.minY && p.y <= s.maxY &&
            p.z >= s.minZ && p.z <= s.maxZ) {
            foundInside = i;
        }
    }

    if (foundInside < 0) {
        g_insideShopIdx = -1;
        g_waitLeaveBox  = false;
        // Safety guard: if vanilla carmod1.sc / CGarage left bDisablePlayerEnterCar (+0x119) stuck = 1
        // after leaving a mod shop area in free roam, clear it so 'F' ALWAYS exits vehicles cleanly!
        if (!sa::IsOnMission() && sa::GetActiveInterior() == 0 && !g_vanillaHookMode &&
            !modbus::IsAnyModalMenuOpen() && sa::GetPad0()[0x119] != 0) {
            sa::GetPad0()[0x119] = 0;
        }
        return;
    }

    if (g_waitLeaveBox || sa::GetTimeMs() < g_standaloneCooldownUntilMs || sa::IsOnMission() ||
        modbus::IsAnyModalMenuOpen("garage")) {
        return;
    }

    // Suppress vanilla "You cannot modify this vehicle" popup while entering any mod shop!
    sa::ScriptCmd(0x03E6).Run();

    if (g_insideShopIdx != foundInside) {
        g_insideShopIdx = foundInside;
        g_insideStartMs = sa::GetTimeMs();
        return;
    }

    if (sa::GetTimeMs() - g_insideStartMs >= 320 && veh->Speed() < 0.22f) {
        EnterStandaloneWorkshop(foundInside, veh);
    }
}

void Render2D() {
    if (sa::IsPauseMenuActive()) return;

    // Show live vehicle stats panel with RED ETS 2 wear-loss bars whenever inside ANY mod shop!
    if ((g_vanillaHookMode || g_standaloneMode || IsAnyVanillaCarmodPanelOpen()) && sa::IsVehicleValid(g_workshopVeh)) {
        auto curCfg     = g_inSubmenu ? g_savedTuningBeforeSub : GetCurrentVehTuning(g_workshopVeh);
        auto previewCfg = g_inSubmenu ? BuildPreviewTuningForStats() : curCfg;
        auto curWear    = tuning::GetLiveWear(g_workshopVeh);
        auto prevWear   = BuildPreviewWearForStats(g_workshopVeh);

        auto curStats      = tuning::ComputeStats(g_workshopVeh, curCfg, curWear);
        auto prevStats     = tuning::ComputeStats(g_workshopVeh, previewCfg, prevWear);
        auto pristineStats = tuning::ComputeStats(g_workshopVeh, curCfg, mod::VehicleWear{});
        std::string vName  = sa::GetVehicleDisplayNameGameEncoded(g_workshopVeh->GetModelIndex());

        std::string note;
        if (mod::Config().enableWearSystem && curWear.HasAnyWear()) {
            char wb[64];
            std::snprintf(wb, sizeof(wb), "%s: %d%%",
                          ui::Loc("Общий износ", "Total Wear").c_str(),
                          static_cast<int>(std::round(curWear.Average())));
            note = wb;
        }
        const auto* prisPtr = (mod::Config().enableWearSystem && curWear.HasAnyWear()) ? &pristineStats : nullptr;
        garage_ui::RenderVehicleStatsCard(vName, curStats, prevStats, false, note, prisPtr);
    }

    if (!g_vanillaHookMode && !g_standaloneMode) return;

    ui::ListMenu menu;
    menu.SetPosition(24.0f, 72.0f, 192.0f).SetMaxVisible(11);

    if (!g_inSubmenu) {
        menu.SetTitle((g_standaloneMode && g_standaloneShopIdx >= 0)
                          ? ui::Loc(kModShops[g_standaloneShopIdx].labelRus, kModShops[g_standaloneShopIdx].labelEng)
                          : ui::Loc("АВТОМАСТЕРСКАЯ", "MOD SHOP"))
            .SetColumns(ui::Loc("КАТЕГОРИЯ", "CATEGORY"), ui::Loc("СТАТУС", "STATUS"))
            .SetFooter(g_standaloneMode
                           ? ui::StandardFooter("Выбрать", "Select", "Выход", "Exit",
                                                "ЛКМ Кам., Колесо Зум", "LMB Cam, Wheel Zoom")
                           : ui::StandardFooter("Выбрать", "Select", "Выход", "Exit"))
            .SetSelected(g_mainCursor);

        auto iconForCategory = [](CategoryId cat) -> modbus::VectorIcon {
            using V = modbus::VectorIcon;
            switch (cat) {
                case CategoryId::MaintenanceHub:
                case CategoryId::Maintenance:    return V::Wrench;
                case CategoryId::Paintjob:
                case CategoryId::PaintPrimary:
                case CategoryId::PaintSecondary: return V::Palette;
                case CategoryId::Wheels:
                case CategoryId::Brakes:
                case CategoryId::Tires:          return V::Disc;
                case CategoryId::Exhaust:
                case CategoryId::Nitro:          return V::Flame;
                case CategoryId::Stereo:         return V::Audio;
                case CategoryId::Engine:         return V::Gauge;
                case CategoryId::Transmission:   return V::Cog;
                case CategoryId::Suspension:
                case CategoryId::Hydraulics:     return V::ArrowUpDown;
                case CategoryId::Turbo:          return V::Zap;
                case CategoryId::Armor:          return V::Shield;
                case CategoryId::Plate:          return V::Tag;
                case CategoryId::Horn:           return V::Audio;
                case CategoryId::Registration:   return V::Car;
                default:                         return V::Sparkles;
            }
        };

        for (const auto& e : g_mainEntries) {
            sa::CRGBA rCol = ui::ColorMuted();
            if (e.cat == CategoryId::MaintenanceHub && sa::IsVehicleValid(g_workshopVeh)) {
                rCol = mod::Config().enableWearSystem
                    ? garage_ui::GetWearColor(tuning::GetLiveWear(g_workshopVeh).Average())
                    : ui::ColorSuccess();
            } else if (e.cat == CategoryId::Registration) {
                rCol = ui::ColorSuccess();
            }
            menu.AddItem(e.labelGame, e.rightGame, rCol, true, 0, false, iconForCategory(e.cat));
        }
    } else {
        menu.SetTitle(GetSubmenuTitle(g_activeSubCat))
            .SetColumns(ui::Loc("УЛУЧШЕНИЕ", "UPGRADE"), ui::Loc("ЦЕНА", "PRICE"))
            .SetFooter(g_standaloneMode
                           ? ui::StandardFooter("Купить", "Buy", "Назад", "Back",
                                                "ЛКМ Кам., Колесо Зум", "LMB Cam, Wheel Zoom")
                           : ui::StandardFooter("Купить", "Buy", "Назад", "Back"))
            .SetSelected(g_subCursor);

        for (const auto& opt : g_subOptions) {
            std::string rightTxt;
            sa::CRGBA   rightCol = ui::ColorNormal();
            bool        rowEnabled = true;
            if (g_activeSubCat == CategoryId::MaintenanceHub && opt.value == 2) {
                rightTxt = ui::Loc("Открыть >", "Open >");
                rightCol = sa::IsVehicleValid(g_workshopVeh)
                    ? garage_ui::GetWearColor(tuning::GetLiveWear(g_workshopVeh).Average())
                    : ui::ColorMuted();
            } else if (g_activeSubCat == CategoryId::MaintenanceHub && opt.value == 1 && opt.installed) {
                rightTxt = ui::Loc("Целая", "Intact");
                rightCol = ui::ColorSuccess();
            } else if (g_activeSubCat == CategoryId::Maintenance && opt.installed) {
                rightTxt = ui::Loc("Износ 0%", "0% Wear");
                rightCol = ui::ColorSuccess();
            } else if (opt.installed) {
                rightTxt = ui::Loc("Уст.", "Owned");
                rightCol = ui::ColorSuccess();
            } else if (!modbus::IsRankUnlocked(opt.reqRank)) {
                rightTxt   = ui::FormatRankLock(opt.reqRank);
                rightCol   = ui::ColorDisabled();
                rowEnabled = false;
            } else {
                rightTxt = FormatWorkshopPrice(opt.price);
                rightCol = (sa::GetPlayerMoney() >= opt.price) ? ui::ColorNormal() : ui::ColorDanger();
            }
            menu.AddItem(opt.labelGame, rightTxt, rightCol, rowEnabled);
        }
    }

    menu.Render();

    if (g_typingPlate) {
        garage_ui::RenderPlateInputModal(g_plateInputBuf, mod::Config().pricePlate);
    }
}

bool IsWorkshopActive() {
    return g_vanillaHookMode || g_standaloneMode || IsAnyVanillaCarmodPanelOpen();
}

bool IsCustomWorkshopMenuDrawing() {
    return g_vanillaHookMode || g_standaloneMode;
}

bool ShouldClaimWorkshopPanel() {
    return g_vanillaHookMode || g_standaloneMode || IsAnyVanillaCarmodPanelOpen();
}

sa::CVehicle* GetWorkshopVehicle() {
    return (g_vanillaHookMode || g_standaloneMode) ? g_workshopVeh : nullptr;
}

void OpenDirectWorkshop() {
    if (IsWorkshopActive() || sa::IsPauseMenuActive() || sa::IsCutsceneRunning()) return;
    sa::CVehicle* veh = sa::FindPlayerVehicle(0, false);
    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsVehicleValid(veh) || !sa::IsPedValid(ped) || veh->GetDriver() != ped || !veh->IsLandVehicle()) {
        sa::PlayFrontendSound(sa::SFX_ERROR);
        ui::ShowHelp("~y~Заедьте в мастерскую на транспорте.", "~y~Drive a land vehicle into the workshop.");
        return;
    }
    g_hasCustomReturn = true;
    g_customReturnPos = veh->GetPosition();
    sa::CVector fwd   = veh->GetForward();
    float hdg = std::atan2(-fwd.x, fwd.y) * (180.0f / 3.14159265f);
    if (hdg < 0.0f) hdg += 360.0f;
    g_customReturnHdg = hdg;
    EnterStandaloneWorkshop(0, veh);
}

void Reset() {
    g_vanillaHookMode    = false;
    g_vanillaEverOpened  = false;
    g_standaloneMode     = false;
    g_hasCustomReturn    = false;
    g_inSubmenu          = false;
    g_typingPlate        = false;
    g_workshopVeh        = nullptr;
    g_insideShopIdx      = -1;
    g_waitLeaveBox       = false;
    g_doorBlockedShopIdx = -1;
}

} // namespace workshop
