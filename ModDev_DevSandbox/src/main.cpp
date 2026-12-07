#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>
#include "gtasav_config.hpp"
#include "integrations/limit_adjusters.hpp"
#include "integrations/sacoop.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"
#include "ui_kit.hpp"

// ============================================================================
// GTA5DevSandbox.asi — Standalone Developer Testing Sandbox (Grove Street)
// NOT included in dist\GTASAV\ release bundle! Lives directly in dist\.
//
// Features (ZERO map blips):
//  1. Spawns ALL 43 GTA SA vanilla weapon pickups (+ any discovered addon weapons)
//     in organized rows along Grove Street, with fast 5-second respawn for ammo testing.
//  2. Places 5 visually distinct, 3D-labeled street-side test triggers in the
//     Grove Street cul-de-sac: Workshop, Ammu-Nation, Restaurant, Barber, Tattoo.
// ============================================================================
namespace dev_sandbox {

namespace {

using FnVoid   = void(__cdecl*)();
using FnLoadOp = bool(__cdecl*)(char*);

FnVoid   g_origScriptsProcess = nullptr;
FnVoid   g_origDrawAfterFade  = nullptr;
FnVoid   g_origReInitGame     = nullptr;
FnLoadOp g_origGenericLoad    = nullptr;

struct WeaponSpawnDef {
    uint32_t    wid;
    int32_t     modelId;
    int32_t     ammo;
    const char* nameRus;
    const char* nameEng;
};

// Row 1: All 15 Melee & Gift weapons (Slots 0, 1, 10)
constexpr WeaponSpawnDef kRow1Melee[] = {
    { 1, 331,   1, "Кастет",            "Brass Knuckles"},
    { 2, 333,   1, "Клюшка",            "Golf Club"},
    { 3, 334,   1, "Дубинка",           "Nightstick"},
    { 4, 335,   1, "Нож",               "Knife"},
    { 5, 336,   1, "Бита",              "Baseball Bat"},
    { 6, 337,   1, "Лопата",            "Shovel"},
    { 7, 338,   1, "Кий",               "Pool Cue"},
    { 8, 339,   1, "Катана",            "Katana"},
    { 9, 341,   1, "Бензопила",         "Chainsaw"},
    {10, 321,   1, "Фиол. дилдо",       "Purple Dildo"},
    {11, 322,   1, "Дилдо",             "Dildo"},
    {12, 323,   1, "Вибратор",          "Vibrator"},
    {13, 324,   1, "Серебр. вибратор",  "Silver Vibrator"},
    {14, 325,   1, "Цветы",             "Flowers"},
    {15, 326,   1, "Трость",            "Cane"},
};

// Row 2: All 13 Firearms (Slots 2..6)
constexpr WeaponSpawnDef kRow2Guns[] = {
    {22, 346,  51, "9 мм",              "9mm Pistol"},
    {23, 347,  51, "9 мм с глуш.",      "Silenced 9mm"},
    {24, 348,  28, "Desert Eagle",      "Desert Eagle"},
    {25, 349,  24, "Дробовик",          "Pump Shotgun"},
    {26, 350,  20, "Обрез",             "Sawnoff"},
    {27, 351,  28, "Боевой дробовик",   "Combat Shotgun"},
    {28, 352, 150, "Micro-SMG",         "Micro-SMG"},
    {32, 372, 150, "Tec-9",             "Tec-9"},
    {29, 353, 120, "MP5",               "MP5"},
    {30, 355, 120, "AK-47",             "AK-47"},
    {31, 356, 150, "M4",                "M4"},
    {33, 357,  30, "Охот. винтовка",    "Country Rifle"},
    {34, 358,  20, "Снайперка",         "Sniper Rifle"},
};

// Row 3: All 15 Heavy, Thrown & Special/Gear weapons (Slots 7, 8, 9, 11, 12)
constexpr WeaponSpawnDef kRow3Special[] = {
    {35, 359,   4, "РПГ",               "RPG"},
    {36, 360,   4, "РПГ с наведением",  "HS Rocket"},
    {37, 361, 150, "Огнемёт",           "Flamethrower"},
    {38, 362, 500, "Миниган",           "Minigun"},
    {16, 342,   5, "Граната",           "Grenade"},
    {17, 343,   5, "Слезоточивый газ",  "Tear Gas"},
    {18, 344,   5, "Молотов",           "Molotov"},
    {39, 363,   5, "Взрывпакет",        "Satchel"},
    {40, 364,   1, "Детонатор",         "Detonator"},
    {41, 365, 500, "Баллончик",         "Spraycan"},
    {42, 366, 500, "Огнетушитель",      "Fire Extinguisher"},
    {43, 367,  36, "Камера",            "Camera"},
    {44, 368,   1, "ПНВ",               "Night Vision"},
    {45, 369,   1, "Тепловизор",        "Thermal Goggles"},
    {46, 371,   1, "Парашют",           "Parachute"},
};

struct LiveWeaponPickup {
    int32_t     handle  = 0;
    int32_t     modelId = 0;
    sa::CVector pos{};
    std::string nameRus;
    std::string nameEng;
};

enum class TestShopType : uint8_t {
    Workshop = 0,
    AmmuNation,
    Restaurant,
    Barber,
    Tattoo
};

struct TestShopSpot {
    TestShopType type;
    const char*  titleRus;
    const char*  titleEng;
    int32_t      propModelId;
    sa::CVector  basePos;
    sa::CVector  placedPos;
    float        triggerRadius;
    bool         requireVehicle;
    uint8_t      r, g, b;
    int32_t      objHandle;
    bool         playerInside;
};

TestShopSpot g_shops[5] = {
    {TestShopType::Workshop,   "АВТОМАСТЕРСКАЯ", "WORKSHOP",      1025, {2492.0f, -1668.0f, 13.34f}, {}, 2.65f, true,   50, 225, 255, -1, false},
    {TestShopType::AmmuNation, "АММУ-НАЦИЯ",     "AMMU-NATION",   1242, {2486.5f, -1678.0f, 13.34f}, {}, 1.45f, false, 255,  72,  72, -1, false},
    {TestShopType::Restaurant, "РЕСТОРАН",       "RESTAURANT",    2703, {2491.5f, -1680.0f, 13.34f}, {}, 1.45f, false,  72, 235, 118, -1, false},
    {TestShopType::Barber,     "ПАРИКМАХЕРСКАЯ", "BARBER SHOP",   1275, {2496.5f, -1680.0f, 13.34f}, {}, 1.45f, false, 255, 214,  64, -1, false},
    {TestShopType::Tattoo,     "ТАТУ-САЛОН",     "TATTOO PARLOR", 1239, {2501.5f, -1678.0f, 13.34f}, {}, 1.45f, false, 212, 102, 255, -1, false},
};

constexpr sa::CVector kGroveCenter{2485.0f, -1672.0f, 13.34f};
constexpr uint32_t    kFastRespawnMs = 5000u;

std::vector<LiveWeaponPickup> g_weaponPickups;
bool     g_spawned           = false;
int      g_lastGameState     = -1;
uint32_t g_shopCooldownUntil = 0;
float    g_spinAngleDeg      = 0.0f;

// Seamless return-to-Grove-Street state machine after visiting Barber or Tattoo via real CEntryExit!
enum class InteriorReturnState : uint8_t {
    Idle = 0,
    WaitingEnterInterior,
    InsideShop,
    WaitingExitSettle
};

InteriorReturnState g_returnState     = InteriorReturnState::Idle;
uint32_t            g_returnTimerMs   = 0;
sa::CVector         g_returnGrovePos{2492.0f, -1673.0f, 13.34f};
float               g_returnGroveHdg  = 0.0f;
struct SandboxConfig {
    bool grantTestingFunds = true;
    bool grantMaxRank      = true;
    bool spawnWeapons      = true;
    bool spawnTestShops    = true;
};

SandboxConfig       g_sbCfg{};
bool                g_devGrantsApplied = false;
uint32_t            g_worldEnterMs     = 0;

void LoadSandboxConfig() {
    const std::string ini = gtasav_cfg::ResolveIniPath("GTA5DevSandbox.ini");
    const char* p = ini.c_str();
    g_sbCfg.grantTestingFunds = common::IniReadBool(p, "DevSandbox", "GrantTestingFunds", true);
    g_sbCfg.grantMaxRank      = common::IniReadBool(p, "DevSandbox", "GrantMaxRank",      true);
    g_sbCfg.spawnWeapons      = common::IniReadBool(p, "DevSandbox", "SpawnWeapons",      true);
    g_sbCfg.spawnTestShops    = common::IniReadBool(p, "DevSandbox", "SpawnTestShops",    true);
}

bool IsSandboxEnabled() {
#ifdef GTASAV_UNIFIED_BUILD
    return gtasav_cfg::Modules().devSandbox;
#else
    return !gtasav_cfg::IsUnifiedIniActive() || gtasav_cfg::Modules().devSandbox;
#endif
}

float QueryGroundZ(float x, float y, float fallbackZ) {
    float gz = fallbackZ;
    sa::ScriptCmd(0x02CE).Float(x).Float(y).Float(fallbackZ + 4.0f).Out(gz).Run();
    if (std::isfinite(gz) && gz > fallbackZ - 6.0f && gz < fallbackZ + 6.0f) {
        return gz;
    }
    return fallbackZ;
}

void CleanupSpawned() {
    for (const auto& wp : g_weaponPickups) {
        if (wp.handle > 0) {
            sa::ScriptCmd(0x0215).Int(wp.handle).Run(); // REMOVE_PICKUP
        }
    }
    g_weaponPickups.clear();

    for (auto& s : g_shops) {
        if (s.objHandle > 0) {
            sa::ScriptCmd(0x0108).Int(s.objHandle).Run(); // DELETE_OBJECT
            s.objHandle = -1;
        }
        s.playerInside = false;
    }
    g_spawned = false;
}

void ResetAll() {
    CleanupSpawned();
    g_shopCooldownUntil = 0;
    g_returnState       = InteriorReturnState::Idle;
    g_returnTimerMs     = 0;
    g_devGrantsApplied  = false;
    g_worldEnterMs      = 0;
}

void SpawnWeaponRow(const WeaponSpawnDef* defs, size_t count, float startX, float y, float stepX) {
    for (size_t i = 0; i < count; ++i) {
        const auto& d = defs[i];
        if (d.modelId <= 0 || integrations::limits::GetModelInfo(d.modelId) == nullptr) continue;

        float x  = startX + static_cast<float>(i) * stepX;
        float gz = QueryGroundZ(x, y, 13.34f);
        float pz = gz + 0.52f;

        sa::ScriptCmd(0x0247).Int(d.modelId).Run(); // REQUEST_MODEL
        sa::LoadAllRequestedModels(false);

        int32_t handle = 0;
        // 0x032B = CREATE_PICKUP_WITH_AMMO(model, type=3 ON_STREET respawning, ammo, x, y, z, outHandle)
        sa::ScriptCmd(0x032B)
            .Int(d.modelId)
            .Int(3)
            .Int(d.ammo)
            .Float(x).Float(y).Float(pz)
            .Out(handle).Run();

        sa::ScriptCmd(0x0249).Int(d.modelId).Run(); // MARK_MODEL_AS_NO_LONGER_NEEDED

        if (handle > 0) {
            g_weaponPickups.push_back({handle, d.modelId, {x, y, pz}, d.nameRus, d.nameEng});
        }
    }
}

void SpawnAddonWeaponsRow(float startX, float y, float stepX) {
    if (!integrations::limits::IsWeaponInfoTableExtended()) return;
    const int32_t maxModelId = integrations::limits::GetModelInfoMaxId();
    const uint32_t maxWid    = integrations::limits::GetMaxWeaponTypeId();
    int col = 0;

    for (uint32_t wid = 47; wid <= maxWid && col < 24; ++wid) {
        const sa::CWeaponInfo* wi = sa::GetWeaponInfo(wid, 1);
        if (!wi || IsBadReadPtr(wi, sizeof(sa::CWeaponInfo))) continue;
        if (wi->m_nModelId1 < 320 || wi->m_nModelId1 >= maxModelId) continue;
        if (wi->m_nSlot >= 13 || wi->m_nWeaponFire > 4) continue;
        if (integrations::limits::GetModelInfo(wi->m_nModelId1) == nullptr) continue;

        float x  = startX + static_cast<float>(col) * stepX;
        float gz = QueryGroundZ(x, y, 13.34f);
        float pz = gz + 0.52f;

        sa::ScriptCmd(0x0247).Int(wi->m_nModelId1).Run();
        sa::LoadAllRequestedModels(false);

        int32_t ammo = (wi->m_nAmmoClip > 1) ? std::max<int32_t>(30, wi->m_nAmmoClip * 3) : 10;
        int32_t handle = 0;
        sa::ScriptCmd(0x032B)
            .Int(wi->m_nModelId1)
            .Int(3)
            .Int(ammo)
            .Float(x).Float(y).Float(pz)
            .Out(handle).Run();
        sa::ScriptCmd(0x0249).Int(wi->m_nModelId1).Run();

        if (handle > 0) {
            char rbuf[32], ebuf[32];
            std::snprintf(rbuf, sizeof(rbuf), "Аддон #%u", wid);
            std::snprintf(ebuf, sizeof(ebuf), "Addon #%u", wid);
            g_weaponPickups.push_back({handle, wi->m_nModelId1, {x, y, pz}, rbuf, ebuf});
            ++col;
        }
    }
}

void SpawnAllOnGroveStreet() {
    if (g_spawned) return;
    g_spawned = true;

    // 1. Spawn ALL 43 vanilla GTA SA weapon pickups in 3 neat rows down Grove Street (NO map blips!)
    if (g_sbCfg.spawnWeapons) {
        SpawnWeaponRow(kRow1Melee,   sizeof(kRow1Melee)   / sizeof(kRow1Melee[0]),   2476.0f, -1664.0f, -2.55f);
        SpawnWeaponRow(kRow2Guns,    sizeof(kRow2Guns)    / sizeof(kRow2Guns[0]),    2476.0f, -1669.0f, -2.55f);
        SpawnWeaponRow(kRow3Special, sizeof(kRow3Special) / sizeof(kRow3Special[0]), 2476.0f, -1674.0f, -2.55f);
        SpawnAddonWeaponsRow(2476.0f, -1679.0f, -2.55f);
    }

    // 2. Spawn 5 visually distinct spinning 3D shop props in the Grove Street cul-de-sac (NO map blips!)
    if (!g_sbCfg.spawnTestShops) return;
    for (auto& s : g_shops) {
        float gz = QueryGroundZ(s.basePos.x, s.basePos.y, s.basePos.z);
        s.placedPos = {s.basePos.x, s.basePos.y, gz + 0.92f};

        if (integrations::limits::GetModelInfo(s.propModelId) != nullptr) {
            sa::ScriptCmd(0x0247).Int(s.propModelId).Run();
            sa::LoadAllRequestedModels(false);

            int32_t objH = 0;
            sa::ScriptCmd(0x029B) // CREATE_OBJECT_NO_OFFSET
                .Int(s.propModelId)
                .Float(s.placedPos.x).Float(s.placedPos.y).Float(s.placedPos.z)
                .Out(objH).Run();

            if (objH > 0) {
                sa::ScriptCmd(0x0382).Int(objH).Int(0).Run(); // SET_OBJECT_COLLISION false
                s.objHandle = objH;
            }
            sa::ScriptCmd(0x0249).Int(s.propModelId).Run();
        }
    }

    modlog::Info("[DevSandbox] Spawned %zu weapon pickups + 5 test shop spots on Grove Street (no blips).",
                 g_weaponPickups.size());
}

void AccelerateWeaponPickupRespawns() {
    sa::CPickup* arr = sa::GetPickupsArray();
    if (!arr) return;
    const uint32_t nowMs = sa::GetTimeMs();

    for (const auto& wp : g_weaponPickups) {
        if (wp.handle <= 0) continue;
        int idx = wp.handle & 0xFFFF;
        if (idx < 0 || idx >= sa::MAX_PICKUPS) continue;
        auto& pk = arr[idx];
        if (pk.m_nPickupType == 3 && pk.m_nModelIndex == wp.modelId && (pk.m_nFlags & 1) != 0) {
            if (pk.m_nRegenerationTime > nowMs + kFastRespawnMs) {
                pk.m_nRegenerationTime = nowMs + kFastRespawnMs;
            }
        }
    }
}

void WarpToShopExteriorEntrance(float x, float y, float z, float heading, const char* enexName) {
    sa::CPed* ped = sa::FindPlayerPed(0);
    int32_t pedH  = sa::GetPedHandle(ped);
    if (!sa::IsPedValid(ped) || pedH <= 0) return;

    // Unlock Barber & Tattoo enexes so they ALWAYS open even on a fresh New Game
    static constexpr const char* kEnexes[] = {"BARBERS", "BARBER2", "BARBER3", "TATTOO", "TATTO2", "TATTO3"};
    for (const char* nm : kEnexes) {
        sa::ScriptCmd(0x07FB).Str8(nm).Int(1).Run();
    }
    if (enexName && enexName[0]) {
        sa::ScriptCmd(0x07FB).Str8(enexName).Int(1).Run();
    }

    g_returnState    = InteriorReturnState::WaitingEnterInterior;
    g_returnTimerMs  = sa::GetTimeMs() + 12000u; // Wait up to 12s for player to enter the shop door
    g_returnGrovePos = {2492.0f, -1673.0f, 13.34f};
    g_returnGroveHdg = 0.0f;

    // Stream exterior scene & pavement collision BEFORE placing CJ right at the real CEntryExit door cone!
    sa::ScriptCmd(0x04E4).Float(x).Float(y).Run();          // REQUEST_COLLISION
    sa::ScriptCmd(0x03CB).Float(x).Float(y).Float(z).Run(); // LOAD_SCENE
    float gz = QueryGroundZ(x, y, z);
    sa::ScriptCmd(0x00A1).Int(pedH).Float(x).Float(y).Float(gz + 0.10f).Run(); // SET_CHAR_COORDINATES
    sa::ScriptCmd(0x0173).Int(pedH).Float(heading).Run();                      // SET_CHAR_HEADING
    sa::ScriptCmd(0x02EB).Run();                                               // RESTORE_CAMERA_JUMPCUT
    sa::PlayFrontendSound(sa::SFX_SELECT);
    ui::ShowHelp("Войдите в маркер. После выхода вернёт на Гроув-стрит.",
                 "Step into the entrance. Exiting returns you to Grove Street.");
}

void UpdateInteriorReturnMachine() {
    if (g_returnState == InteriorReturnState::Idle) return;
    const int32_t interior = sa::GetActiveInterior();
    const uint32_t nowMs   = sa::GetTimeMs();

    if (g_returnState == InteriorReturnState::WaitingEnterInterior) {
        if (interior != 0) {
            g_returnState = InteriorReturnState::InsideShop;
        } else if (nowMs >= g_returnTimerMs) {
            g_returnState = InteriorReturnState::Idle;
        }
        return;
    }

    if (g_returnState == InteriorReturnState::InsideShop) {
        if (interior == 0) {
            // Wait 650ms after exiting so GTA SA's CEntryExit finishes its fade & exterior placement cleanly!
            g_returnState   = InteriorReturnState::WaitingExitSettle;
            g_returnTimerMs = nowMs + 650u;
        }
        return;
    }

    if (g_returnState == InteriorReturnState::WaitingExitSettle) {
        if (interior != 0) {
            g_returnState = InteriorReturnState::InsideShop;
            return;
        }
        if (nowMs < g_returnTimerMs) return;

        g_returnState       = InteriorReturnState::Idle;
        g_shopCooldownUntil = nowMs + 2500u;

        sa::CPed* ped = sa::FindPlayerPed(0);
        int32_t pedH  = sa::GetPedHandle(ped);
        if (!sa::IsPedValid(ped) || pedH <= 0) return;

        const float x = g_returnGrovePos.x;
        const float y = g_returnGrovePos.y;
        const float z = g_returnGrovePos.z;
        // Synchronously stream Grove Street collision & scene BEFORE placing CJ so he NEVER falls under the map!
        sa::ScriptCmd(0x04E4).Float(x).Float(y).Run();
        sa::ScriptCmd(0x03CB).Float(x).Float(y).Float(z).Run();
        float gz = QueryGroundZ(x, y, z);
        sa::ScriptCmd(0x00A1).Int(pedH).Float(x).Float(y).Float(gz + 0.25f).Run();
        sa::ScriptCmd(0x0173).Int(pedH).Float(g_returnGroveHdg).Run();
        sa::ScriptCmd(0x02EB).Run();
        ui::ShowHelp("~g~Возврат на Гроув-стрит.", "~g~Returned to Grove Street.");
    }
}

void ApplyDevSandboxGrants() {
    if (g_devGrantsApplied) return;
    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped) || ped->GetHealth() <= 0.0f) return;

    const uint32_t nowMs = sa::GetTimeMs();
    if (g_worldEnterMs == 0) g_worldEnterMs = nowMs;
    if (nowMs - g_worldEnterMs < 900u) return;

    // 1. Grant $5,000,000 testing funds (optional)
    if (g_sbCfg.grantTestingFunds) {
        const int32_t targetCash = 5000000;
        const int32_t curCash    = sa::GetPlayerMoney();
        if (curCash < targetCash) {
            sa::AddPlayerMoney(targetCash - curCash);
        }
    }

    // 2. Grant Max Rank in Progression so all rank-locked shops, mods & weapons can be tested immediately!
    auto* bus = modbus::GetBus();
    if (g_sbCfg.grantMaxRank && bus && bus->progressionInstalled && bus->progressionSetMaxRank) {
        bus->progressionSetMaxRank();
    }

    g_devGrantsApplied = true;
    modlog::Info("[DevSandbox] Applied sandbox grants (funds=%d, maxRank=%d, rank=%d).",
                 g_sbCfg.grantTestingFunds ? 1 : 0, g_sbCfg.grantMaxRank ? 1 : 0,
                 bus ? bus->playerRank : 0);
}

void TriggerTestShop(const TestShopSpot& s) {
    auto* bus = modbus::GetBus();
    g_shopCooldownUntil = sa::GetTimeMs() + 1800;

    switch (s.type) {
        case TestShopType::Workshop:
            if (bus && bus->garageInstalled && bus->garageOpenWorkshop) {
                bus->garageOpenWorkshop();
            } else {
                ui::ShowHelp("~r~Модуль гаража отключён.", "~r~Garage module is disabled.");
            }
            break;

        case TestShopType::AmmuNation:
            if (bus && bus->weaponsInstalled && bus->weaponsOpenAmmu) {
                bus->weaponsOpenAmmu();
            } else {
                ui::ShowHelp("~r~Модуль оружия отключён.", "~r~Weapons module is disabled.");
            }
            break;

        case TestShopType::Restaurant:
            if (bus && bus->inventoryInstalled && bus->inventoryOpenFoodShop) {
                bus->inventoryOpenFoodShop();
            } else {
                ui::ShowHelp("~r~Модуль инвентаря отключён.", "~r~Inventory module is disabled.");
            }
            break;

        case TestShopType::Barber:
            // Warp directly to Old Reece's Barber Shop exterior yellow entrance so real barber.sc + ped + chair load!
            WarpToShopExteriorEntrance(2070.9f, -1793.8f, 13.55f, 90.0f, "BARBERS");
            break;

        case TestShopType::Tattoo:
            // Warp directly to Idlewood Tattoo Parlor exterior yellow entrance so real tattoo.sc + ped + chair load!
            WarpToShopExteriorEntrance(2068.7f, -1779.8f, 13.55f, 90.0f, "TATTOO");
            break;
    }
}

void TickSandbox() {
    if (sa::IsPauseMenuActive() || sa::IsCutsceneRunning()) return;
    ApplyDevSandboxGrants();
    UpdateInteriorReturnMachine();

    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped) || ped->GetHealth() <= 0.0f) return;

    const int32_t interior = sa::GetActiveInterior();
    if (interior != 0) return;

    const sa::CVector ppos = ped->GetPosition();
    const float distGrove  = ppos.Dist2D(kGroveCenter);

    if (!g_spawned && distGrove < 150.0f) {
        SpawnAllOnGroveStreet();
    }
    if (!g_spawned || distGrove > 160.0f) return;

    AccelerateWeaponPickupRespawns();
    if (!g_sbCfg.spawnTestShops) return;

    // Animate spinning 3D shop props & glowing distinct color coronas!
    const float dt = std::clamp(sa::GetTimeStep() / 50.0f, 0.001f, 0.05f);
    g_spinAngleDeg = std::fmod(g_spinAngleDeg + dt * 95.0f, 360.0f);
    const float bobZ = std::sin(g_spinAngleDeg * (3.14159265f / 180.0f)) * 0.09f;

    sa::CVehicle* playerVeh = sa::FindPlayerVehicle(0, false);
    const bool inVeh = (playerVeh != nullptr && playerVeh->GetDriver() == ped);
    const sa::CVector checkPos = inVeh ? playerVeh->GetPosition() : ppos;
    const uint32_t nowMs = sa::GetTimeMs();
    const bool uiBusy = modbus::IsAnyModalMenuOpen() || sa::GetNumMenusInUse() > 0 ||
                        integrations::sacoop::IsOverlayActive();

    for (int i = 0; i < 5; ++i) {
        auto& s = g_shops[i];
        if (s.objHandle > 0 && sa::GetObjectFromHandle(s.objHandle) != nullptr) {
            sa::ScriptCmd(0x01BC)
                .Int(s.objHandle)
                .Float(s.placedPos.x).Float(s.placedPos.y).Float(s.placedPos.z + bobZ).Run();
            sa::ScriptCmd(0x0453)
                .Int(s.objHandle)
                .Float(0.0f).Float(0.0f).Float(g_spinAngleDeg).Run();
        }

        // Distinct colored ground corona for each shop type
        sa::CVector corPos{s.placedPos.x, s.placedPos.y, s.placedPos.z - 0.58f};
        sa::RegisterCorona(
            0x5A0D0001u + static_cast<uint32_t>(i), nullptr,
            s.r, s.g, s.b, 210,
            corPos, s.requireVehicle ? 1.45f : 0.95f, 95.0f,
            0, 0,
            false, false, 0, 0.0f, false,
            0.2f, 0, 255.0f, false, false);

        const float d2 = checkPos.Dist2D(s.placedPos);
        const float dz = std::fabs(checkPos.z - s.placedPos.z);
        const bool inside = (d2 <= s.triggerRadius && dz <= 2.4f);

        if (inside && !s.playerInside && !uiBusy && nowMs >= g_shopCooldownUntil) {
            s.playerInside = true;
            if (s.requireVehicle && !inVeh) {
                ui::ShowHelp("~y~Заедьте в этот пикап на транспорте (вкл. модовый).",
                             "~y~Drive a vehicle (including addon cars) into this pickup.");
            } else if (!s.requireVehicle && inVeh) {
                ui::ShowHelp("~y~Выйдите из машины, чтобы открыть этот магазин.",
                             "~y~Exit your vehicle to open this shop.");
            } else {
                TriggerTestShop(s);
            }
        } else if (!inside && d2 > s.triggerRadius + 0.8f) {
            s.playerInside = false;
        }
    }
}

void DrawFloatingBadge(const sa::CVector& worldPos, const std::string& label,
                       sa::CRGBA accent, float maxDist, float fontScale, bool showCard)
{
    const sa::CVector camPos = sa::camera::GetPosition();
    const float dist = camPos.Dist3D(worldPos);
    if (dist > maxDist || dist < 0.8f) return;

    float sx = 0.0f, sy = 0.0f;
    if (!sa::WorldToScreen(worldPos, sx, sy)) return;

    float sw, sh, xScale, yScale;
    ui::GetScreenScales(sw, sh, xScale, yScale);
    if (sx < 10.0f || sx > sw - 10.0f || sy < 10.0f || sy > sh - 10.0f) return;

    const float fade = std::clamp(1.0f - (dist / maxDist) * 0.65f, 0.35f, 1.0f);
    ui::prim::SetLayer(modbus::UiLayer::HudBase);

    if (showCard) {
        const float w = std::clamp(92.0f * xScale * fontScale, 92.0f, 196.0f);
        const float h = std::clamp(16.0f * yScale * fontScale, 18.0f, 30.0f);
        const float x = sx - w * 0.5f;
        const float y = sy - h * 0.5f;
        ui::prim::Panel(x, y, w, h,
                        ui::WithAlpha(ui::Theme().bgHeader, 0.86f * fade),
                        ui::WithAlpha(accent, 0.85f * fade));
        ui::prim::AccentStrip(x, y, w, std::max(2.0f, 2.0f * yScale), ui::WithAlpha(accent, fade));
        ui::prim::LabelInBox(sx, y + 2.0f * yScale, h - 3.0f * yScale, w - 6.0f * xScale,
                             label.c_str(), 2, 0.55f * fontScale, 12.0f, 18.0f, 0,
                             ui::WithAlpha(ui::Theme().textSelected, fade));
    } else {
        const float w = 86.0f * xScale;
        const float h = 13.0f * yScale;
        ui::prim::LabelInBox(sx, sy - h * 0.5f, h, w,
                             label.c_str(), 2, 0.44f * fontScale, 10.0f, 14.0f, 0,
                             ui::WithAlpha(ui::Theme().textNormal, fade));
    }
}

void Render2D() {
    if (!g_spawned || sa::IsPauseMenuActive() || sa::IsCutsceneRunning() || sa::GetActiveInterior() != 0) return;
    if (modbus::IsAnyModalMenuOpen() || sa::GetNumMenusInUse() > 0) return;

    const sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped)) return;
    if (ped->GetPosition().Dist2D(kGroveCenter) > 80.0f) return;

    // 1. Crisp distinct floating badges over the 5 test shop spots (visible up to 48m!)
    if (g_sbCfg.spawnTestShops) {
        for (const auto& s : g_shops) {
            sa::CVector lp{s.placedPos.x, s.placedPos.y, s.placedPos.z + 1.05f};
            DrawFloatingBadge(lp, ui::Loc(s.titleRus, s.titleEng), {s.r, s.g, s.b, 255}, 48.0f, 1.0f, true);
        }
    }

    // 2. Subtle weapon names above nearby weapon pickups (only within 11m so screen stays tidy!)
    sa::CPickup* arr = sa::GetPickupsArray();
    for (const auto& wp : g_weaponPickups) {
        if (wp.pos.Dist2D(ped->GetPosition()) > 11.0f) continue;
        // Hide label while pickup is waiting to respawn
        if (arr && wp.handle > 0) {
            int idx = wp.handle & 0xFFFF;
            if (idx >= 0 && idx < sa::MAX_PICKUPS && (arr[idx].m_nFlags & 1) != 0) continue;
        }
        sa::CVector lp{wp.pos.x, wp.pos.y, wp.pos.z + 0.55f};
        DrawFloatingBadge(lp, ui::Loc(wp.nameRus.c_str(), wp.nameEng.c_str()),
                          ui::ColorNormal(), 12.0f, 0.90f, false);
    }
}

void __cdecl HookedReInitGame() {
    ResetAll();
    if (g_origReInitGame) g_origReInitGame();
}

bool __cdecl HookedGenericLoad(char* outFlag) {
    bool ok = g_origGenericLoad ? g_origGenericLoad(outFlag) : false;
    if (ok) {
        ResetAll();
    }
    return ok;
}

void __cdecl HookedScriptsProcess() {
    const bool enabled = IsSandboxEnabled();
    const int gs = sa::GetGameState();
    if (enabled) {
        if (gs == 9) {
            ui::SyncFromSharedBus();
            if (g_lastGameState != 9 && g_lastGameState != -1) {
                ResetAll();
            }
        } else if (g_lastGameState == 9 && gs != 9) {
            ResetAll();
        }
        g_lastGameState = gs;
    } else if (g_spawned) {
        ResetAll();
    }

    if (g_origScriptsProcess) g_origScriptsProcess();

    if (enabled && gs == 9) {
        TickSandbox();
    }
}

void __cdecl HookedDrawAfterFade() {
    if (g_origDrawAfterFade) g_origDrawAfterFade();
    if (IsSandboxEnabled() && sa::GetGameState() == 9) {
        Render2D();
    }
}

} // namespace

void ReloadConfig() {
    const bool wasEnabled = g_spawned;
    LoadSandboxConfig();
    if (!IsSandboxEnabled()) {
        ResetAll();
    } else if (wasEnabled) {
        // Re-apply spawn flags cleanly if user toggled SpawnWeapons / SpawnTestShops
        CleanupSpawned();
    }
    modlog::Info("[DevSandbox] Config reloaded (Enabled=%d, Funds=%d, MaxRank=%d, Weapons=%d, Shops=%d).",
                 IsSandboxEnabled() ? 1 : 0,
                 g_sbCfg.grantTestingFunds ? 1 : 0, g_sbCfg.grantMaxRank ? 1 : 0,
                 g_sbCfg.spawnWeapons ? 1 : 0, g_sbCfg.spawnTestShops ? 1 : 0);
}

void Init(HMODULE hModule) {
    LoadSandboxConfig();
#ifndef GTASAV_UNIFIED_BUILD
    modlog::Enabled() = true;
#endif
    modlog::Init(hModule, "GTA5DevSandbox");
    modlog::Info("GTA5DevSandbox initialized (Enabled=%d).", IsSandboxEnabled() ? 1 : 0);

    if (!sa::IsSA10US()) {
        modlog::Info("[DevSandbox] Unsupported GTA SA exe! Requires 1.0 US (Hoodlum).");
        return;
    }

    g_origScriptsProcess = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053BFC7, reinterpret_cast<uintptr_t>(&HookedScriptsProcess)));
    g_origDrawAfterFade = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053E4FF, reinterpret_cast<uintptr_t>(&HookedDrawAfterFade)));
    g_origGenericLoad = reinterpret_cast<FnLoadOp>(
        mem::HookCall(0x0053C70B, reinterpret_cast<uintptr_t>(&HookedGenericLoad)));
    g_origReInitGame = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053C6DB, reinterpret_cast<uintptr_t>(&HookedReInitGame)));
    gtasav_cfg::RegisterReloadCallback(&ReloadConfig);
}

void Shutdown() {
    ResetAll();
    modlog::Info("GTA5DevSandbox detached.");
}

} // namespace dev_sandbox

#ifndef GTASAV_UNIFIED_BUILD
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        dev_sandbox::Init(hModule);
    } else if (reason == DLL_PROCESS_DETACH) {
        dev_sandbox::Shutdown();
    }
    return TRUE;
}
#endif
