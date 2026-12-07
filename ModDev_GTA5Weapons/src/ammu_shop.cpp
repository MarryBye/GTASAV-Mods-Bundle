#include "ammu_shop.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>
#include "common_utils.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "mod_bus.hpp"
#include "progression_rules.hpp"
#include "sa_sdk.hpp"
#include "ui_kit.hpp"
#include "weapon_audio.hpp"
#include "weapon_config.hpp"
#include "weapon_data.hpp"
#include "weapon_mods.hpp"
#include "weapon_storage.hpp"
#include "weapon_ui.hpp"
#include "weapon_visuals.hpp"

namespace ammu {

namespace {

enum class Screen : uint8_t {
    Categories = 0,
    WeaponList,
    WeaponMods,
    ModSlotOptions,
    ArmorShop
};

enum class ModSlot : uint8_t {
    AmmoPack = 0,
    AmmoFull,
    Muzzle,
    Magazine,
    Scope,
    Grip,
    Barrel,
    Laser
};

struct SlotOption {
    std::string labelGame;
    std::string noteGame;
    uint8_t     value    = 0;
    int         price    = 0;
    int         reqRank  = 1;
    bool        owned    = false;
    bool        equipped = false;
};

using FnMenuProcess = void(__cdecl*)(int8_t);
FnMenuProcess g_origMenuProcess = nullptr;

bool     g_shopActive         = false;
bool     g_directMode         = false;
bool     g_forwardExit        = false;
uint32_t g_exitCooldownUntilMs= 0;
uint32_t g_restoreEnexUntilMs = 0;
int      g_exitPulseCounter   = 0;

Screen   g_screen             = Screen::Categories;
int      g_catCursor          = 0;
int      g_weapCursor         = 0;
int      g_modCursor          = 0;
int      g_optCursor          = 0;
int      g_armorCursor        = 0;

wdata::WeaponCategory g_activeCat      = wdata::WeaponCategory::Pistols;
uint32_t              g_activeWeaponId = 0;
ModSlot               g_activeModSlot  = ModSlot::Muzzle;

bool     g_inspectCamActive   = false;
bool     g_userRotatedWeapon  = false;
float    g_inspectDist        = 0.62f;
float    g_targetDist         = 0.62f;
float    g_inspectDefaultDist = 0.62f;
float    g_inspectMinDist     = 0.28f;
float    g_inspectMaxDist     = 1.10f;
float    g_objYawDeg          = 0.0f;
float    g_targetYawDeg       = 0.0f;
float    g_objPitchDeg        = 0.0f;
float    g_targetPitchDeg     = 0.0f;
float    g_baseYawDeg         = 0.0f;
sa::CVector g_localCenter{};
ui::OrbitCameraRig g_shopOrbit{};
int32_t  g_previewObjHandle   = -1;
int32_t  g_previewObjModelId  = 0;
uint32_t g_previewObjWeaponId = 0;
sa::CVector g_showcaseAnchor{};
sa::CVector g_showcaseFwd{0.0f, 1.0f, 0.0f};
sa::CVector g_showcaseRight{1.0f, 0.0f, 0.0f};

std::vector<const wdata::WeaponDef*> g_catWeapons;
std::vector<ModSlot>                 g_modSlots;
std::vector<SlotOption>              g_slotOptions;

struct CategoryInfo {
    wdata::WeaponCategory cat;
    const char*           rus;
    const char*           eng;
};

constexpr CategoryInfo kCategories[] = {
    {wdata::WeaponCategory::Pistols,  "Пистолеты",          "Pistols"},
    {wdata::WeaponCategory::Shotguns, "Дробовики",          "Shotguns"},
    {wdata::WeaponCategory::SMGs,     "ПП",                 "SMGs"},
    {wdata::WeaponCategory::Rifles,   "Автоматы",           "Assault Rifles"},
    {wdata::WeaponCategory::Snipers,  "Винтовки",           "Sniper Rifles"},
    {wdata::WeaponCategory::Heavy,    "Тяжёлое",            "Heavy"},
    {wdata::WeaponCategory::Thrown,   "Метательное",        "Thrown"},
    {wdata::WeaponCategory::Special,  "Снаряжение",         "Special & Gear"},
    {wdata::WeaponCategory::Melee,    "Ближний бой",        "Melee"},
    {wdata::WeaponCategory::Armor,    "Бронежилет",         "Body Armor"},
};
constexpr int kCategoryCount = sizeof(kCategories) / sizeof(kCategories[0]);

sa::tMenuPanel* GetAmmuPanel() {
    sa::tMenuPanel* p = sa::GetMenuPanel(0);
    if (!p) return nullptr;
    if (std::strncmp(p->m_acTitle, "AMMU", 4) != 0) return nullptr;
    return p;
}

void RebuildCategoryWeapons() {
    g_catWeapons.clear();
    for (const auto& w : wdata::AllWeapons()) {
        if (w.soldInShop && w.category == g_activeCat) {
            g_catWeapons.push_back(&w);
        }
    }
    if (g_weapCursor >= static_cast<int>(g_catWeapons.size())) g_weapCursor = 0;
}

void RebuildModSlots(const wdata::WeaponDef* def) {
    g_modSlots.clear();
    if (!def) return;
    if (def->usesAmmo && def->ammoPackCount > 0) {
        g_modSlots.push_back(ModSlot::AmmoPack);
        g_modSlots.push_back(ModSlot::AmmoFull);
    }
    if (def->supportMask & (wdata::SUP_SUPPRESSOR | wdata::SUP_COMPENSATOR)) g_modSlots.push_back(ModSlot::Muzzle);
    if (def->supportMask & (wdata::SUP_EXT_MAG    | wdata::SUP_DRUM_MAG))    g_modSlots.push_back(ModSlot::Magazine);
    if (def->supportMask & (wdata::SUP_REFLEX     | wdata::SUP_SCOPE))       g_modSlots.push_back(ModSlot::Scope);
    if (def->supportMask & wdata::SUP_GRIP)                                  g_modSlots.push_back(ModSlot::Grip);
    if (def->supportMask & wdata::SUP_HEAVY_BRL)                             g_modSlots.push_back(ModSlot::Barrel);
    if (def->supportMask & wdata::SUP_LASER)                                 g_modSlots.push_back(ModSlot::Laser);
    if (g_modCursor >= static_cast<int>(g_modSlots.size())) g_modCursor = 0;
}

int ModSlotToRuleType(ModSlot slot) {
    switch (slot) {
        case ModSlot::Muzzle:   return 0;
        case ModSlot::Magazine: return 1;
        case ModSlot::Scope:    return 2;
        case ModSlot::Grip:     return 3;
        case ModSlot::Barrel:   return 4;
        case ModSlot::Laser:    return 5;
        default:                return -1;
    }
}

void RebuildSlotOptions(const wdata::WeaponDef* def, ModSlot slot) {
    g_slotOptions.clear();
    if (!def) return;
    const auto& cfg = wcfg::Get();
    const auto& L   = wstore::Store().Get(def->id);
    float m = def->modPriceMult;
    const int ruleSlot = ModSlotToRuleType(slot);

    auto addOpt = [&](const char* rus, const char* eng, const char* noteRus, const char* noteEng,
                      uint8_t val, int price, uint8_t ownedMask, uint8_t curVal) {
        SlotOption o;
        o.labelGame = ui::Loc(rus, eng);
        o.noteGame  = (noteRus && noteRus[0]) ? ui::Loc(noteRus, noteEng) : "";
        o.value     = val;
        o.price     = (val == 0) ? 0 : wdata::ScalePrice(price, m);
        o.reqRank   = prog_rules::WeaponAttachmentUnlockRank(ruleSlot, val);
        o.owned     = ((ownedMask & (1u << val)) != 0) || (val == 0);
        o.equipped  = (curVal == val);
        g_slotOptions.push_back(std::move(o));
    };

    switch (slot) {
        case ModSlot::Muzzle:
            addOpt("Стандарт", "Standard", "", "", 0, 0, L.ownedMuzzleMask, L.muzzle);
            if (def->supportMask & wdata::SUP_SUPPRESSOR) {
                addOpt("Глушитель", "Suppressor", "Тихий выстрел", "Silenced shot",
                       1, cfg.priceSuppressor, L.ownedMuzzleMask, L.muzzle);
            }
            if (def->supportMask & wdata::SUP_COMPENSATOR) {
                addOpt("Компенсатор", "Compensator", "Точность и звук", "Stability and report",
                       2, cfg.priceCompensator, L.ownedMuzzleMask, L.muzzle);
            }
            break;

        case ModSlot::Magazine:
            addOpt("Стандарт", "Standard", "", "", 0, 0, L.ownedMagMask, L.mag);
            if (def->supportMask & wdata::SUP_EXT_MAG) {
                addOpt("Увеличенный", "Extended Mag", "+60% обойма", "+60% clip",
                       1, cfg.priceExtendedMag, L.ownedMagMask, L.mag);
            }
            if (def->supportMask & wdata::SUP_DRUM_MAG) {
                addOpt("Барабанный", "Drum Mag", "+100% обойма", "2x clip",
                       2, cfg.priceDrumMag, L.ownedMagMask, L.mag);
            }
            break;

        case ModSlot::Scope:
            addOpt("Мушка", "Iron Sights", "", "", 0, 0, L.ownedScopeMask, L.scope);
            if (def->supportMask & wdata::SUP_REFLEX) {
                addOpt("Коллиматор", "Reflex", "Приближение ПКМ и точность", "ADS zoom and accuracy",
                       1, cfg.priceReflexSight, L.ownedScopeMask, L.scope);
            }
            if (def->supportMask & wdata::SUP_SCOPE) {
                addOpt("Оптика", "Tactical Scope", "Приближение 1.8x при ПКМ", "1.8x ADS zoom",
                       2, cfg.priceTacticalScope, L.ownedScopeMask, L.scope);
            }
            break;

        case ModSlot::Grip:
            addOpt("Нет", "None", "", "", 0, 0, L.ownedGripMask, L.grip);
            if (def->supportMask & wdata::SUP_GRIP) {
                addOpt("Тактич. рукоять", "Foregrip", "Стрельба в движении", "Move while firing",
                       1, cfg.priceVerticalGrip, L.ownedGripMask, L.grip);
            }
            break;

        case ModSlot::Barrel:
            addOpt("Стандарт", "Standard", "", "", 0, 0, L.ownedBarrelMask, L.barrel);
            if (def->supportMask & wdata::SUP_HEAVY_BRL) {
                addOpt("Усиленный ствол", "Heavy Barrel", "+Урон, дальность, темп", "+Damage, range, fire rate",
                       1, cfg.priceHeavyBarrel, L.ownedBarrelMask, L.barrel);
            }
            break;

        case ModSlot::Laser:
            addOpt("Нет", "None", "", "", 0, 0, L.ownedLaserMask, L.laser);
            if (def->supportMask & wdata::SUP_LASER) {
                addOpt("Красный ЛЦУ", "Red Laser", "Луч и точка при ПКМ", "Red laser on ADS",
                       1, cfg.priceLaserRed, L.ownedLaserMask, L.laser);
                addOpt("Зелёный ЛЦУ", "Green Laser", "Яркий луч при ПКМ", "Green laser on ADS",
                       2, cfg.priceLaserGreen, L.ownedLaserMask, L.laser);
            }
            break;

        default:
            break;
    }

    g_optCursor = 0;
    for (size_t i = 0; i < g_slotOptions.size(); ++i) {
        if (g_slotOptions[i].equipped) {
            g_optCursor = static_cast<int>(i);
            break;
        }
    }
}

wdata::WeaponLoadout BuildPreviewLoadout(uint32_t weaponId) {
    wdata::WeaponLoadout L = wstore::Store().Get(weaponId);
    if (g_screen == Screen::ModSlotOptions && g_optCursor >= 0 && g_optCursor < static_cast<int>(g_slotOptions.size())) {
        uint8_t v = g_slotOptions[g_optCursor].value;
        switch (g_activeModSlot) {
            case ModSlot::Muzzle:   L.muzzle = v; break;
            case ModSlot::Magazine: L.mag    = v; break;
            case ModSlot::Scope:    L.scope  = v; break;
            case ModSlot::Grip:     L.grip   = v; break;
            case ModSlot::Barrel:   L.barrel = v; break;
            case ModSlot::Laser:    L.laser  = v; break;
            default: break;
        }
    }
    return L;
}

void ComputeWeaponShowcaseMetrics(const wdata::WeaponDef* def) {
    g_localCenter        = {0.0f, 0.0f, 0.0f};
    g_inspectDefaultDist = 0.62f;
    g_inspectMinDist     = 0.28f;
    g_inspectMaxDist     = 1.08f;
    if (!def) return;

    const auto& m = def->mount;
    const float dx = m.mx - m.rx;
    const float dy = m.my - m.ry;
    const float dz = m.mz - m.rz;
    const float barrelLen = std::sqrt(dx * dx + dy * dy + dz * dz);

    if (barrelLen > 0.08f) {
        g_localCenter        = {(m.rx + m.mx) * 0.5f, (m.ry + m.my) * 0.5f, (m.rz + m.mz) * 0.45f};
        g_inspectDefaultDist = std::clamp(0.30f + barrelLen * 0.74f, 0.44f, 0.94f);
        g_inspectMinDist     = std::clamp(g_inspectDefaultDist * 0.50f, 0.24f, 0.44f);
        g_inspectMaxDist     = std::clamp(g_inspectDefaultDist * 1.55f, 0.78f, 1.28f);
    } else if (def->id == 5 || def->id == 8 || def->id == 9 ||
               def->id == 35 || def->id == 36 || def->id == 37 || def->id == 38) {
        g_localCenter        = {0.16f, 0.0f, 0.04f};
        g_inspectDefaultDist = 0.88f;
        g_inspectMinDist     = 0.40f;
        g_inspectMaxDist     = 1.30f;
    } else {
        g_localCenter        = {0.0f, 0.0f, 0.02f};
        g_inspectDefaultDist = 0.46f;
        g_inspectMinDist     = 0.24f;
        g_inspectMaxDist     = 0.84f;
    }
}

struct RwSphereAccum {
    sa::CVector sumCenter{};
    float       maxRadius = 0.0f;
    int         count     = 0;
};

void* __cdecl CollectAtomicLocalSphereCb(void* atomic, void* data) {
    if (!atomic || !data) return atomic;
    auto* raw = reinterpret_cast<uint8_t*>(atomic);
    if ((raw[0x4C] & 0x02u) != 0) {
        // Refresh RpAtomic local bounding sphere if dirty (verified at 0x00749342 -> 0x007491F0)
        reinterpret_cast<void(__cdecl*)(void*)>(0x007491F0)(atomic);
    }
    const auto* sp = reinterpret_cast<const float*>(raw + 0x1C); // RwSphere: cx, cy, cz, radius
    if (std::isfinite(sp[0]) && std::isfinite(sp[1]) && std::isfinite(sp[2]) &&
        std::isfinite(sp[3]) && sp[3] > 0.02f && sp[3] < 4.0f)
    {
        auto* acc = reinterpret_cast<RwSphereAccum*>(data);
        acc->sumCenter.x += sp[0];
        acc->sumCenter.y += sp[1];
        acc->sumCenter.z += sp[2];
        acc->maxRadius    = std::max(acc->maxRadius, sp[3]);
        ++acc->count;
    }
    return atomic;
}

void RefineShowcaseCenterFromRwObject(sa::CEntity* obj) {
    if (!obj) return;
    void* rwObj = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(obj) + 0x18);
    if (!rwObj) return;

    RwSphereAccum acc{};
    const uint8_t rwType = *reinterpret_cast<const uint8_t*>(rwObj);
    if (rwType == 1) { // rpATOMIC
        CollectAtomicLocalSphereCb(rwObj, &acc);
    } else if (rwType == 2) { // rpCLUMP
        using FnForAll = void*(__cdecl*)(void*, void*(__cdecl*)(void*, void*), void*);
        reinterpret_cast<FnForAll>(0x00749B70)(rwObj, &CollectAtomicLocalSphereCb, &acc);
    }

    if (acc.count > 0 && acc.maxRadius > 0.04f) {
        g_localCenter = {
            acc.sumCenter.x / static_cast<float>(acc.count),
            acc.sumCenter.y / static_cast<float>(acc.count),
            acc.sumCenter.z / static_cast<float>(acc.count)
        };
        g_inspectDefaultDist = std::clamp(acc.maxRadius * 2.15f, 0.42f, 1.05f);
        g_inspectMinDist     = std::clamp(g_inspectDefaultDist * 0.48f, 0.24f, 0.46f);
        g_inspectMaxDist     = std::clamp(g_inspectDefaultDist * 1.65f, 0.78f, 1.38f);
        g_inspectDist        = g_inspectDefaultDist;
        g_targetDist         = g_inspectDefaultDist;
    }
}

void EnsureInteriorExitsEnabled() {
    if (sa::IsOnMission() || sa::IsCutsceneRunning()) return;
    // Verified at 0x00440D5B in CEntryExitManager::Update: 0x0096A7C8 = CEntryExitManager::ms_bDisabled
    auto* enexDisabled = reinterpret_cast<uint8_t*>(0x0096A7C8);
    if (*enexDisabled != 0) {
        *enexDisabled = 0;
        modlog::Info("[Ammu] Cleared stuck CEntryExitManager::ms_bDisabled flag so Ammu-Nation exit marker stays visible.");
    }
    if (sa::GetActiveInterior() > 0) {
        static constexpr const char* kAmmu[] = {"AMMUN1", "AMMUN2", "AMMUN3", "AMMUN4", "AMMUN5"};
        for (const char* name : kAmmu) {
            sa::ScriptCmd(0x07FB).Str8(name).Int(1).Run();
        }
    }
}

void DestroyPreviewWeaponObject() {
    if (g_previewObjHandle > 0) {
        sa::ScriptCmd(0x0108).Int(g_previewObjHandle).Run(); // DELETE_OBJECT
        g_previewObjHandle = -1;
    }
    if (g_previewObjModelId > 0) {
        sa::ScriptCmd(0x0249).Int(g_previewObjModelId).Run(); // MARK_MODEL_AS_NO_LONGER_NEEDED
        g_previewObjModelId = 0;
    }
    g_previewObjWeaponId = 0;
}

void EnsurePreviewWeaponObject(const sa::CPed* ped, uint32_t weaponId) {
    const wdata::WeaponDef* def = wdata::FindDef(weaponId);
    if (!def || def->modelId <= 0 || !sa::IsPedValid(ped)) {
        DestroyPreviewWeaponObject();
        return;
    }
    if (g_previewObjHandle > 0 && g_previewObjWeaponId == weaponId &&
        sa::GetObjectFromHandle(g_previewObjHandle) != nullptr)
    {
        return;
    }

    DestroyPreviewWeaponObject();
    ComputeWeaponShowcaseMetrics(def);
    g_inspectDist       = g_inspectDefaultDist;
    g_targetDist        = g_inspectDefaultDist;
    g_objYawDeg         = g_baseYawDeg;
    g_targetYawDeg      = g_baseYawDeg;
    g_objPitchDeg       = 0.0f;
    g_targetPitchDeg    = 0.0f;
    g_userRotatedWeapon = false;

    sa::ScriptCmd(0x0247).Int(def->modelId).Run(); // REQUEST_MODEL
    sa::LoadAllRequestedModels(false);

    sa::CVector objPos = g_showcaseAnchor;
    int32_t handle = 0;
    // Verified at 0x0047F51D in gta_sa.exe: 0x029B = CREATE_OBJECT_NO_OFFSET(model, x, y, z, outHandle)
    sa::ScriptCmd(0x029B)
        .Int(def->modelId)
        .Float(objPos.x).Float(objPos.y).Float(objPos.z)
        .Out(handle).Run();

    if (handle > 0) {
        sa::ScriptCmd(0x0382).Int(handle).Int(0).Run(); // SET_OBJECT_COLLISION false
        sa::ScriptCmd(0x0453).Int(handle).Float(g_objPitchDeg).Float(0.0f).Float(g_objYawDeg).Run(); // SET_OBJECT_ROTATION
        // CRITICAL: Match active interior area code so Ammu-Nation interiors never cull the 3D weapon model!
        if (auto* obj = sa::GetObjectFromHandle(handle)) {
            reinterpret_cast<uint8_t*>(obj)[0x2F] = static_cast<uint8_t>(sa::GetActiveInterior());
            RefineShowcaseCenterFromRwObject(obj);
        }
        g_previewObjHandle   = handle;
        g_previewObjModelId  = def->modelId;
        g_previewObjWeaponId = weaponId;
        modlog::Info("[Ammu] Spawned 3D preview weapon model=%d (wid=%u, handle=%d, dist=%.2f, center=(%.2f,%.2f,%.2f)).",
                     def->modelId, weaponId, handle, g_inspectDist,
                     g_localCenter.x, g_localCenter.y, g_localCenter.z);
    } else {
        modlog::Info("[Ammu] WARNING: Failed to spawn 3D preview weapon model=%d (wid=%u).",
                     def->modelId, weaponId);
    }
}

void InitShowcaseAnchor(const sa::CPed* ped) {
    // Anchor the standalone floating 3D weapon AHEAD of CJ above the counter facing the Ammu-Nation gun wall,
    // so CJ stays completely BEHIND the camera frustum at all zoom distances (Gunsmith-style inspection)!
    sa::CVector pedPos{};
    sa::CVector pedFwd{0.0f, 1.0f, 0.0f};
    if (sa::IsPedValid(ped)) {
        pedPos = ped->GetPosition();
        pedFwd = ped->GetForward();
    } else {
        pedPos = sa::camera::GetPosition();
    }
    float fl = std::sqrt(pedFwd.x * pedFwd.x + pedFwd.y * pedFwd.y);
    if (fl < 0.01f) { pedFwd = {0.0f, 1.0f, 0.0f}; fl = 1.0f; }
    pedFwd = {pedFwd.x / fl, pedFwd.y / fl, 0.0f};
    sa::CVector pedRight{pedFwd.y, -pedFwd.x, 0.0f};

    // Angle +20 deg toward the iconic Ammu-Nation weapon pegboard wall behind the counter
    constexpr float kCos20 = 0.93969262f;
    constexpr float kSin20 = 0.34202014f;
    g_showcaseFwd = {
        pedFwd.x * kCos20 + pedRight.x * kSin20,
        pedFwd.y * kCos20 + pedRight.y * kSin20,
        0.0f
    };
    g_showcaseRight = {g_showcaseFwd.y, -g_showcaseFwd.x, 0.0f};

    // Probe forward clearance so smaller Ammu-Nation branches never place the weapon inside a wall/counter
    const sa::CVector probeStart{pedPos.x, pedPos.y, pedPos.z + 0.56f};
    const sa::CVector probeEnd{
        probeStart.x + g_showcaseFwd.x * 1.95f,
        probeStart.y + g_showcaseFwd.y * 1.95f,
        probeStart.z
    };
    float anchorDist = 1.48f;
    sa::CColPoint cp{};
    sa::CEntity* hitEnt = nullptr;
    if (sa::ProcessLineOfSight(probeStart, probeEnd, cp, hitEnt, true, false, false, true, false, false, false, false)) {
        float dx = cp.m_vecPoint.x - probeStart.x;
        float dy = cp.m_vecPoint.y - probeStart.y;
        float hitDist = std::sqrt(dx * dx + dy * dy);
        anchorDist = std::clamp(hitDist - 0.36f, 0.96f, 1.48f);
    }

    g_showcaseAnchor = {
        probeStart.x + g_showcaseFwd.x * anchorDist,
        probeStart.y + g_showcaseFwd.y * anchorDist,
        probeStart.z + 0.04f
    };

    // Weapon DFF local +X is barrel forward: align +X with g_showcaseRight (-14 deg hero 3/4 profile)
    g_baseYawDeg        = std::atan2(g_showcaseRight.y, g_showcaseRight.x) * (180.0f / 3.14159265f) - 14.0f;
    g_objYawDeg         = g_baseYawDeg;
    g_targetYawDeg      = g_baseYawDeg;
    g_objPitchDeg       = 0.0f;
    g_targetPitchDeg    = 0.0f;
    g_inspectDist       = g_inspectDefaultDist;
    g_targetDist        = g_inspectDefaultDist;
    g_userRotatedWeapon = false;
    g_inspectCamActive  = true;
}

void UpdateVisualPreview() {
    uint32_t previewWid = 0;
    if (g_shopActive) {
        if ((g_screen == Screen::WeaponMods || g_screen == Screen::ModSlotOptions) && g_activeWeaponId != 0) {
            previewWid = g_activeWeaponId;
        } else if (g_screen == Screen::WeaponList && g_weapCursor >= 0 &&
                   g_weapCursor < static_cast<int>(g_catWeapons.size())) {
            previewWid = g_catWeapons[g_weapCursor]->id;
        }
    }

    if (previewWid != 0) {
        sa::CPed* ped = sa::FindPlayerPed(0);
        if (!g_inspectCamActive && sa::IsPedValid(ped)) {
            InitShowcaseAnchor(ped);
        }
        EnsurePreviewWeaponObject(ped, previewWid);
        wvis::SetPreviewOverride(true, previewWid, BuildPreviewLoadout(previewWid), g_previewObjHandle);
    } else {
        DestroyPreviewWeaponObject();
        wdata::WeaponLoadout empty{};
        wvis::SetPreviewOverride(false, 0, empty, -1);
    }
}

void BeginInspectCam(const sa::CPed* ped) {
    if (!sa::IsPedValid(ped)) return;
    if (!g_inspectCamActive) {
        InitShowcaseAnchor(ped);
    }
    UpdateVisualPreview();
}

void EndInspectCam() {
    DestroyPreviewWeaponObject();
    g_shopOrbit.Reset();
    if (g_inspectCamActive) {
        g_inspectCamActive  = false;
        g_userRotatedWeapon = false;
        g_inspectDist       = 0.62f;
        sa::ScriptCmd(0x02EB).Run();
    }
}

void CloseShopCleanly() {
    const bool wasDirect = g_directMode;
    g_shopActive       = false;
    g_directMode       = false;
    g_forwardExit      = !wasDirect;
    g_exitPulseCounter = 0;
    EndInspectCam();
    if (wasDirect) {
        sa::ScriptCmd(0x01B4).Int(0).Int(1).Run(); // SET_PLAYER_CONTROL true
        g_exitCooldownUntilMs = sa::GetTimeMs() + 900;
    }
    wdata::WeaponLoadout empty{};
    wvis::SetPreviewOverride(false, 0, empty);
    ui::TriggerPostCloseShield(160);
    sa::PlayFrontendSound(sa::SFX_BACK);
}

int GetBusArmorUsedCap(modbus::SharedBus* bus) {
    if (bus && bus->inventoryGetArmorUsedCap) return bus->inventoryGetArmorUsedCap();
    return 0;
}
int GetBusArmorMaxCap(modbus::SharedBus* bus) {
    if (bus && bus->inventoryGetArmorMaxCap) return bus->inventoryGetArmorMaxCap();
    return 10;
}
int GetBusArmorWeight(modbus::SharedBus* bus, int tier) {
    static constexpr int kFallbackW[4] = {2, 4, 7, 10};
    if (bus && bus->inventoryGetArmorWeight) return bus->inventoryGetArmorWeight(tier);
    return (tier >= 0 && tier < 4) ? kFallbackW[tier] : 2;
}
int GetBusArmorPrice(modbus::SharedBus* bus, int tier) {
    static constexpr int kFallbackP[4] = {350, 700, 1200, 1800};
    if (bus && bus->inventoryGetArmorPrice) return bus->inventoryGetArmorPrice(tier);
    return (tier >= 0 && tier < 4) ? kFallbackP[tier] : 350;
}

void HandleSelect() {
    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped)) return;

    if (g_screen == Screen::Categories) {
        if (g_catCursor < 0 || g_catCursor >= kCategoryCount) return;
        g_activeCat = kCategories[g_catCursor].cat;
        sa::PlayFrontendSound(sa::SFX_SELECT);
        if (g_activeCat == wdata::WeaponCategory::Armor) {
            g_armorCursor = 0;
            g_screen = Screen::ArmorShop;
        } else {
            g_weapCursor = 0;
            RebuildCategoryWeapons();
            g_screen = Screen::WeaponList;
            UpdateVisualPreview();
        }
        return;
    }

    if (g_screen == Screen::ArmorShop) {
        if (g_armorCursor < 2) {
            int reqRank = prog_rules::AmmuEquipArmorRank(g_armorCursor);
            if (!modbus::IsRankUnlocked(reqRank)) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowRankLockedHelp(reqRank);
                return;
            }
            int price = (g_armorCursor == 0) ? 400 : 800;
            float tgt = (g_armorCursor == 0) ? 50.0f : 100.0f;
            if (ped->GetArmor() >= tgt - 0.5f) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("Броня уже максимальная.", "Armor already sufficient.");
                return;
            }
            if (sa::GetPlayerMoney() < price) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("Недостаточно денег!", "Not enough money!");
                return;
            }
            sa::AddPlayerMoney(-price);
            ped->SetArmor(tgt);
            sa::PlayFrontendSound(sa::SFX_BUY);
            return;
        }
        // Spare Body Armor purchase straight into GTA5Inventory pocket (capacity-budget system)!
        auto* bus = modbus::GetBus();
        int tier = g_armorCursor - 2; // 0..3
        if (bus && bus->inventoryInstalled && bus->inventoryAddArmor && tier >= 0 && tier < 4) {
            int reqRank = prog_rules::SpareArmorRank(tier);
            if (!modbus::IsRankUnlocked(reqRank)) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowRankLockedHelp(reqRank);
                return;
            }
            int usedCap = GetBusArmorUsedCap(bus);
            int maxCap  = GetBusArmorMaxCap(bus);
            int weight  = GetBusArmorWeight(bus, tier);
            int price   = GetBusArmorPrice(bus, tier);
            int freeCap = std::max(0, maxCap - usedCap);

            if (weight > freeCap) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("~r~Недостаточно места для запасной брони!",
                             "~r~Not enough space for spare armor!");
                return;
            }
            if (sa::GetPlayerMoney() < price) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("~r~Недостаточно денег!", "~r~Not enough money!");
                return;
            }
            if (bus->inventoryAddArmor(tier, +1)) {
                sa::AddPlayerMoney(-price);
                sa::PlayFrontendSound(sa::SFX_BUY);
                ui::ShowHelp("~g~Запасной бронежилет добавлен в инвентарь!", "~g~Spare body armor added to inventory!");
            }
        }
        return;
    }

    if (g_screen == Screen::WeaponList) {
        if (g_weapCursor < 0 || g_weapCursor >= static_cast<int>(g_catWeapons.size())) return;
        const wdata::WeaponDef* def = g_catWeapons[g_weapCursor];
        bool owned = wstore::Store().PlayerHasWeaponOrOwned(ped, def->id);

        if (!owned) {
            int reqRank = prog_rules::WeaponUnlockRank(def->id);
            if (!modbus::IsRankUnlocked(reqRank)) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowRankLockedHelp(reqRank);
                return;
            }
            if (sa::GetPlayerMoney() < def->buyPrice) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("Недостаточно денег!", "Not enough money!");
                return;
            }
            sa::AddPlayerMoney(-def->buyPrice);
            wstore::Store().Get(def->id).owned = true;
            wstore::Store().EquipWeaponPreservingAmmo(ped, def, def->initAmmo, true);
            wstore::Store().SaveToDisk();
            wmods::ForceRefresh(true);
            sa::PlayFrontendSound(sa::SFX_BUY);
            ui::ShowHelp("Куплено. Нажмите ~g~ЛКМ/F/Enter~w~ снова для модификации.",
                         "Purchased. Press ~g~LMB/F/Enter~w~ again to customize.");
            return;
        }

        if (!def->usesAmmo && def->supportMask == 0) {
            wstore::Store().EquipWeaponPreservingAmmo(ped, def, 0, true);
            sa::PlayFrontendSound(sa::SFX_SELECT);
            return;
        }

        g_activeWeaponId = def->id;
        g_modCursor = 0;
        RebuildModSlots(def);
        wstore::Store().EquipWeaponPreservingAmmo(ped, def, 0, true);
        wmods::ForceRefresh(false);
        BeginInspectCam(ped);
        g_screen = Screen::WeaponMods;
        UpdateVisualPreview();
        sa::PlayFrontendSound(sa::SFX_SELECT);
        return;
    }

    if (g_screen == Screen::WeaponMods) {
        const wdata::WeaponDef* def = wdata::FindDef(g_activeWeaponId);
        if (!def || g_modCursor < 0 || g_modCursor >= static_cast<int>(g_modSlots.size())) return;
        ModSlot slot = g_modSlots[g_modCursor];

        if (slot == ModSlot::AmmoPack || slot == ModSlot::AmmoFull) {
            int curAmmo = wstore::Store().GetWeaponAmmo(ped, def);
            if (curAmmo >= def->maxAmmo) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("Боезапас полон!", "Ammo is full!");
                return;
            }
            int addAmmo = 0;
            int price   = 0;
            if (slot == ModSlot::AmmoPack) {
                addAmmo = std::min(def->ammoPackCount, def->maxAmmo - curAmmo);
                price   = def->ammoPackPrice;
            } else {
                addAmmo = def->maxAmmo - curAmmo;
                int packs = std::max(1, (addAmmo + def->ammoPackCount - 1) / def->ammoPackCount);
                price   = packs * def->ammoPackPrice;
            }
            if (sa::GetPlayerMoney() < price) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("Недостаточно денег!", "Not enough money!");
                return;
            }
            sa::AddPlayerMoney(-price);
            wstore::Store().EquipWeaponPreservingAmmo(ped, def, addAmmo, true);
            wstore::Store().SaveToDisk();
            wmods::ForceRefresh(true);
            sa::PlayFrontendSound(sa::SFX_BUY);
            return;
        }

        g_activeModSlot = slot;
        RebuildSlotOptions(def, slot);
        g_screen = Screen::ModSlotOptions;
        UpdateVisualPreview();
        sa::PlayFrontendSound(sa::SFX_SELECT);
        return;
    }

    if (g_screen == Screen::ModSlotOptions) {
        const wdata::WeaponDef* def = wdata::FindDef(g_activeWeaponId);
        if (!def || g_optCursor < 0 || g_optCursor >= static_cast<int>(g_slotOptions.size())) return;
        const auto& opt = g_slotOptions[g_optCursor];

        if (opt.equipped) {
            sa::PlayFrontendSound(sa::SFX_SCROLL);
            return;
        }

        if (!opt.owned && !modbus::IsRankUnlocked(opt.reqRank)) {
            sa::PlayFrontendSound(sa::SFX_ERROR);
            ui::ShowRankLockedHelp(opt.reqRank);
            return;
        }

        if (!opt.owned && opt.price > 0) {
            if (sa::GetPlayerMoney() < opt.price) {
                sa::PlayFrontendSound(sa::SFX_ERROR);
                ui::ShowHelp("Недостаточно денег!", "Not enough money!");
                return;
            }
            sa::AddPlayerMoney(-opt.price);
        }

        auto& L = wstore::Store().Get(def->id);
        L.owned = true;
        uint8_t bit = static_cast<uint8_t>(1u << opt.value);
        switch (g_activeModSlot) {
            case ModSlot::Muzzle:   L.muzzle = opt.value; L.ownedMuzzleMask |= bit; break;
            case ModSlot::Magazine: L.mag    = opt.value; L.ownedMagMask    |= bit; break;
            case ModSlot::Scope:    L.scope  = opt.value; L.ownedScopeMask  |= bit; break;
            case ModSlot::Grip:     L.grip   = opt.value; L.ownedGripMask   |= bit; break;
            case ModSlot::Barrel:   L.barrel = opt.value; L.ownedBarrelMask |= bit; break;
            case ModSlot::Laser:    L.laser  = opt.value; L.ownedLaserMask  |= bit; break;
            default: break;
        }

        wstore::Store().SaveToDisk();
        wmods::ForceRefresh(g_activeModSlot == ModSlot::Magazine);
        RebuildSlotOptions(def, g_activeModSlot);
        UpdateVisualPreview();

        waudio::PlayAttachClick();
        if (!opt.owned && opt.price > 0) sa::PlayFrontendSound(sa::SFX_BUY);
        else sa::PlayFrontendSound(sa::SFX_SELECT);
    }
}

void HandleBack() {
    if (g_screen == Screen::ModSlotOptions) {
        g_screen = Screen::WeaponMods;
        UpdateVisualPreview();
        sa::PlayFrontendSound(sa::SFX_BACK);
        return;
    }
    if (g_screen == Screen::WeaponMods) {
        g_screen = Screen::WeaponList;
        UpdateVisualPreview();
        sa::PlayFrontendSound(sa::SFX_BACK);
        return;
    }
    if (g_screen == Screen::WeaponList || g_screen == Screen::ArmorShop) {
        EndInspectCam();
        g_screen = Screen::Categories;
        UpdateVisualPreview();
        sa::PlayFrontendSound(sa::SFX_BACK);
        return;
    }
    CloseShopCleanly();
}

void ProcessMenuInput() {
    // Allow 3D mouse drag / wheel camera control on ALL Ammu-Nation screens (weapon showcase & CJ orbit!)
    auto in = ui::ListInput().Poll(true, true, true);

    int* curPtr = nullptr;
    int  count  = 0;
    switch (g_screen) {
        case Screen::Categories:     curPtr = &g_catCursor;   count = kCategoryCount; break;
        case Screen::WeaponList:     curPtr = &g_weapCursor;  count = static_cast<int>(g_catWeapons.size()); break;
        case Screen::WeaponMods:     curPtr = &g_modCursor;   count = static_cast<int>(g_modSlots.size()); break;
        case Screen::ModSlotOptions: curPtr = &g_optCursor;   count = static_cast<int>(g_slotOptions.size()); break;
        case Screen::ArmorShop: {
            auto* bus = modbus::GetBus();
            bool hasInv = (bus && bus->inventoryInstalled && bus->inventoryAddArmor);
            curPtr = &g_armorCursor;
            count  = hasInv ? 6 : 2;
            break;
        }
    }

    if (curPtr && count > 0) {
        const bool twoStep = (g_screen == Screen::WeaponList || g_screen == Screen::ModSlotOptions);
        if (ui::ListInput().ApplyToCursor(*curPtr, count, in, twoStep)) {
            sa::PlayFrontendSound(sa::SFX_SCROLL);
            if (g_screen == Screen::WeaponList || g_screen == Screen::ModSlotOptions) {
                UpdateVisualPreview();
            }
        }
    }

    if (in.accept) {
        HandleSelect();
    } else if (in.back) {
        HandleBack();
    }
}

std::string SlotActiveSummary(const wdata::WeaponLoadout& L, ModSlot slot) {
    switch (slot) {
        case ModSlot::Muzzle:
            if (L.muzzle == 1) return ui::Loc("Глуш.", "Supp.");
            if (L.muzzle == 2) return ui::Loc("Комп.", "Comp.");
            return ui::Loc("Стандарт", "Standard");
        case ModSlot::Magazine:
            if (L.mag == 1) return ui::Loc("Увел.", "Ext.");
            if (L.mag == 2) return ui::Loc("Бараб.", "Drum");
            return ui::Loc("Стандарт", "Standard");
        case ModSlot::Scope:
            if (L.scope == 1) return ui::Loc("Коллим.", "Reflex");
            if (L.scope == 2) return ui::Loc("Оптика", "Scope");
            return ui::Loc("Мушка", "Iron");
        case ModSlot::Grip:
            return (L.grip == 1) ? ui::Loc("Да", "Yes") : ui::Loc("Нет", "No");
        case ModSlot::Barrel:
            return (L.barrel == 1) ? ui::Loc("Усил.", "Heavy") : ui::Loc("Стандарт", "Standard");
        case ModSlot::Laser:
            if (L.laser == 1) return ui::Loc("Красн.", "Red");
            if (L.laser == 2) return ui::Loc("Зел.", "Green");
            return ui::Loc("Нет", "No");
        default:
            return "";
    }
}

std::string ModSlotTitle(ModSlot slot) {
    switch (slot) {
        case ModSlot::Muzzle:   return ui::Loc("Надульник", "Muzzle");
        case ModSlot::Magazine: return ui::Loc("Магазин",   "Magazine");
        case ModSlot::Scope:    return ui::Loc("Прицел",    "Optics");
        case ModSlot::Grip:     return ui::Loc("Рукоять",   "Foregrip");
        case ModSlot::Barrel:   return ui::Loc("Ствол",     "Barrel");
        case ModSlot::Laser:    return ui::Loc("ЛЦУ",       "Laser");
        default:                return ui::Loc("Модули",    "Mods");
    }
}

void DrawBottomRightWeaponStats(const sa::CPed* ped) {
    if (g_screen == Screen::ArmorShop) {
        int curArm  = sa::IsPedValid(ped) ? static_cast<int>(std::round(ped->GetArmor())) : 0;
        static constexpr int kPreviewVals[6] = {50, 100, 25, 50, 75, 100};
        int idx     = std::clamp(g_armorCursor, 0, 5);
        int prevArm = std::max(curArm, kPreviewVals[idx]);

        ui::StatsCard card;
        card.SetTitle(ui::Loc("БРОНЯ", "ARMOR"),
                      (idx >= 2) ? ui::Loc("В ЗАПАС", "SPARE") : ui::Loc("НА СЕБЯ", "EQUIP"))
            .SetAnchor(true, 156.0f, 18.0f, 18.0f)
            .AddBar(ui::Loc("Защита", "Armor"), curArm, prevArm, 100, "%");

        if (auto* bus = modbus::GetBus(); bus && bus->inventoryInstalled && bus->inventoryAddArmor) {
            int usedCap = GetBusArmorUsedCap(bus);
            int maxCap  = GetBusArmorMaxCap(bus);
            int prevCap = usedCap;
            if (idx >= 2) {
                int w = GetBusArmorWeight(bus, idx - 2);
                prevCap = std::min(maxCap, usedCap + w);
                char nb[64];
                std::snprintf(nb, sizeof(nb), "%s: %d, %s: %d",
                              ui::Loc("Объём", "Size").c_str(), w,
                              ui::Loc("Свободно", "Free").c_str(), std::max(0, maxCap - usedCap));
                card.SetNote(nb);
            }
            card.AddBar(ui::Loc("Запас", "Carry"), usedCap, prevCap, maxCap, "");
        }
        card.Render();
        return;
    }

    const wdata::WeaponDef* def = nullptr;
    if (g_screen == Screen::WeaponList && g_weapCursor >= 0 && g_weapCursor < static_cast<int>(g_catWeapons.size())) {
        def = g_catWeapons[g_weapCursor];
    } else if (g_screen == Screen::WeaponMods || g_screen == Screen::ModSlotOptions) {
        def = wdata::FindDef(g_activeWeaponId);
    }
    if (!def || !def->usesAmmo) return;

    wdata::WeaponLoadout curL = wstore::Store().Get(def->id);
    wdata::WeaponLoadout prvL = (g_screen == Screen::ModSlotOptions) ? BuildPreviewLoadout(def->id) : curL;

    auto curSt = wmods::ComputeStats(def->id, curL);
    auto prvSt = wmods::ComputeStats(def->id, prvL);

    std::string note;
    if (g_screen == Screen::ModSlotOptions && g_optCursor >= 0 && g_optCursor < static_cast<int>(g_slotOptions.size())) {
        note = g_slotOptions[g_optCursor].noteGame;
    } else if (g_screen == Screen::WeaponMods) {
        int curAmmo = wstore::Store().GetWeaponAmmo(ped, def);
        char abuf[48];
        std::snprintf(abuf, sizeof(abuf), "%s: %d/%d", ui::Loc("Патроны", "Ammo").c_str(), curAmmo, def->maxAmmo);
        note = abuf;
    }

    wui::RenderWeaponStatsCard(def, curSt, prvSt, note, 162.0f, 18.0f, 18.0f);
}

void __cdecl HookedMenuProcess(int8_t menuId) {
    // CRITICAL: Keep suppressing ALL vanilla Ammu-Nation drawing during BOTH active shop AND exit handoff!
    // Zero flash of vanilla menu when closing!
    if (gtasav_cfg::Modules().weapons) {
        if (g_shopActive || g_forwardExit) {
            return;
        }
        if (GetAmmuPanel() != nullptr) {
            return;
        }
    }
    if (g_origMenuProcess) {
        g_origMenuProcess(menuId);
    }
}

} // namespace

void InstallHooks() {
    g_origMenuProcess = reinterpret_cast<FnMenuProcess>(
        mem::HookCall(0x0058FCDA, reinterpret_cast<uintptr_t>(&HookedMenuProcess)));
    modlog::Info("[Ammu] Hooked CMenuSystem::Process (0x0058FCDA -> 0x%08X).",
                 reinterpret_cast<uintptr_t>(g_origMenuProcess));
}

void PreScriptsTick() {
    if (sa::IsPauseMenuActive() || sa::IsCutsceneRunning()) return;

    sa::tMenuPanel* ammuPanel = GetAmmuPanel();

    if (g_forwardExit) {
        if (!ammuPanel) {
            g_forwardExit         = false;
            g_exitCooldownUntilMs = sa::GetTimeMs() + 900;
            g_restoreEnexUntilMs  = sa::GetTimeMs() + 1800;
            EnsureInteriorExitsEnabled();
            return;
        }
        // Pulse clean rising-edge ButtonTriangle (NewState=255, OldState=0) while vanilla panel stays hidden!
        // ammu.scm closes its own menu invisibly and restores CJ + camera cleanly!
        sa::ClearPadMenuInputs();
        uint8_t* pad = sa::GetPad0();
        if ((g_exitPulseCounter++ % 2) == 0) {
            *reinterpret_cast<int16_t*>(pad + 0x1E) = 255; // NewState.ButtonTriangle
            *reinterpret_cast<int16_t*>(pad + 0x4E) = 0;   // OldState.ButtonTriangle (force fresh edge!)
        } else {
            *reinterpret_cast<int16_t*>(pad + 0x1E) = 0;
            *reinterpret_cast<int16_t*>(pad + 0x4E) = 0;
        }
        return;
    }

    if (g_directMode) {
        if (!g_shopActive) {
            g_directMode = false;
            return;
        }
        ProcessMenuInput();
        sa::ClearPadModalInputs(false);
        return;
    }

    if (ammuPanel && !g_shopActive) {
        if (sa::GetTimeMs() < g_exitCooldownUntilMs) {
            // Still stepping off the marker right after exit -> keep auto-closing invisibly!
            g_forwardExit      = true;
            g_exitPulseCounter = 0;
            return;
        }
        g_shopActive = true;
        g_screen     = Screen::Categories;
        g_catCursor  = 0;
        g_weapCursor = 0;
        g_modCursor  = 0;
        g_optCursor  = 0;
        EndInspectCam();
        wstore::Store().SyncFromPlayerInventory(sa::FindPlayerPed(0));
        wmods::EnsureStockCaptured();
        ui::LockMenuInputBriefly(180);
        sa::PlayFrontendSound(sa::SFX_SELECT);
        modlog::Info("[Ammu] Opened GTA 5 Ammu-Nation UI (panel title='%s').", ammuPanel->m_acTitle);
    } else if (!ammuPanel && g_shopActive) {
        g_shopActive = false;
        EndInspectCam();
        wdata::WeaponLoadout empty{};
        wvis::SetPreviewOverride(false, 0, empty);
        return;
    }

    if (g_shopActive) {
        ProcessMenuInput();
        sa::ClearPadMenuInputs();
    } else {
        ui::UpdatePostCloseShield();
        if (g_restoreEnexUntilMs != 0) {
            if (static_cast<int32_t>(sa::GetTimeMs() - g_restoreEnexUntilMs) < 0) {
                EnsureInteriorExitsEnabled();
            } else {
                g_restoreEnexUntilMs = 0;
            }
        }
    }
}

void PostScriptsTick() {
    if (!g_shopActive || sa::IsPauseMenuActive() || sa::IsCutsceneRunning()) return;

    float dt = std::clamp(sa::GetTimeStep() / 50.0f, 0.001f, 0.05f);

    if (g_inspectCamActive) {
        g_shopOrbit.Reset();
        auto cam = ui::ListInputController::PollCamera(dt, 1.75f, 0.85f);

        // Rotate the standalone 3D weapon model with silky GTA 5 inertia/damping!
        if (cam.isDragging || cam.orbitDelta != 0.0f || cam.pitchDelta != 0.0f) {
            g_userRotatedWeapon = true;
        }
        if (cam.orbitDelta != 0.0f) {
            g_targetYawDeg -= cam.orbitDelta * (180.0f / 3.14159265f);
        } else if (!g_userRotatedWeapon) {
            // Gentle showcase drift only until the player manually grabs and rotates the weapon
            g_targetYawDeg += dt * 10.0f;
        }
        if (cam.pitchDelta != 0.0f) {
            g_targetPitchDeg = std::clamp(g_targetPitchDeg + cam.pitchDelta * (180.0f / 3.14159265f), -68.0f, 68.0f);
        }
        if (cam.zoomDelta != 0.0f) {
            g_targetDist = std::clamp(g_targetDist + cam.zoomDelta * 0.45f, g_inspectMinDist, g_inspectMaxDist);
        }
        if (cam.resetCam) {
            g_targetDist        = g_inspectDefaultDist;
            g_targetYawDeg      = g_baseYawDeg;
            g_targetPitchDeg    = 0.0f;
            g_userRotatedWeapon = false;
        }

        const float kRot  = 1.0f - std::exp(-dt * 11.5f);
        const float kZoom = 1.0f - std::exp(-dt * 9.5f);
        g_objYawDeg   += (g_targetYawDeg   - g_objYawDeg)   * kRot;
        g_objPitchDeg += (g_targetPitchDeg - g_objPitchDeg) * kRot;
        g_inspectDist += (g_targetDist     - g_inspectDist) * kZoom;

        // Keep weapon centered cleanly around its true RpAtomic 3D bounding sphere midpoint while rotating!
        sa::CVector focusPos = g_showcaseAnchor;
        if (auto* obj = (g_previewObjHandle > 0) ? sa::GetObjectFromHandle(g_previewObjHandle) : nullptr) {
            reinterpret_cast<uint8_t*>(obj)[0x2F] = static_cast<uint8_t>(sa::GetActiveInterior());
            sa::ScriptCmd(0x0453) // SET_OBJECT_ROTATION first so objMat reflects latest rotation
                .Int(g_previewObjHandle)
                .Float(g_objPitchDeg).Float(0.0f).Float(g_objYawDeg).Run();

            sa::CVector worldCenterOff{};
            if (const sa::CMatrix* m = obj->GetMatrix()) {
                worldCenterOff = m->TransformDir(g_localCenter);
            }
            sa::CVector placePos = g_showcaseAnchor - worldCenterOff;
            sa::ScriptCmd(0x01BC) // SET_OBJECT_COORDINATES
                .Int(g_previewObjHandle)
                .Float(placePos.x).Float(placePos.y).Float(placePos.z).Run();
            sa::ScriptCmd(0x0453) // Re-sync rotation & RW frame after coordinate move
                .Int(g_previewObjHandle)
                .Float(g_objPitchDeg).Float(0.0f).Float(g_objYawDeg).Run();

            if (const sa::CMatrix* m = obj->GetMatrix()) {
                focusPos = m->TransformPoint(g_localCenter);
            }
        }

        // Dead-center Gunsmith-style showcase camera pointing straight at the floating 3D weapon
        // (subtle 4% left look-offset centers weapon visually right in the open area beside the left menu)
        float camX  = focusPos.x - g_showcaseFwd.x * g_inspectDist;
        float camY  = focusPos.y - g_showcaseFwd.y * g_inspectDist;
        float camZ  = focusPos.z + 0.01f;
        float lookX = focusPos.x - g_showcaseRight.x * (g_inspectDist * 0.045f);
        float lookY = focusPos.y - g_showcaseRight.y * (g_inspectDist * 0.045f);
        float lookZ = focusPos.z;

        sa::ScriptCmd(0x015F).Float(camX).Float(camY).Float(camZ).Float(0.0f).Float(0.0f).Float(0.0f).Run();
        sa::ScriptCmd(0x0160).Float(lookX).Float(lookY).Float(lookZ).Int(2).Run();
    } else {
        // On Categories / ArmorShop screens, allow smooth LMB-drag 360° orbit camera around CJ!
        if (sa::CPed* ped = sa::FindPlayerPed(0); sa::IsPedValid(ped)) {
            auto cam = ui::ListInputController::PollCamera(dt, 1.75f, 1.4f);
            sa::CVector focus = ped->GetPosition();
            focus.z += 0.35f;
            const bool anyCamInput = cam.isDragging || cam.orbitDelta != 0.0f || cam.pitchDelta != 0.0f || cam.zoomDelta != 0.0f;
            if (!g_shopOrbit.active && anyCamInput) {
                g_shopOrbit.BeginFromCurrentCamera(focus, 0.72f, 2.55f, 0.14f, true);
            }
            if (g_shopOrbit.active) {
                g_shopOrbit.Update(cam);
                g_shopOrbit.Apply(focus, 0.0f, 0.0f);
            }
        }
    }
}

void Render2D() {
    if (!g_shopActive || sa::IsPauseMenuActive()) return;

    sa::CPed* ped = sa::FindPlayerPed(0);
    const int32_t money = sa::GetPlayerMoney();
    const bool useRus   = ui::UseRussianFlag();

    ui::ListMenu menu;
    menu.SetPosition(24.0f, 72.0f, 186.0f).SetMaxVisible(10);

    if (g_screen == Screen::Categories) {
        menu.SetTitle(ui::Loc("АММУ-НАЦИЯ", "AMMU-NATION"))
            .SetColumns(ui::Loc("КАТЕГОРИЯ", "CATEGORY"), ui::Loc("АРСЕНАЛ", "OWNED"))
            .SetFooter(ui::StandardFooter("Выбрать", "Select", "Выход", "Exit"))
            .SetSelected(g_catCursor);

        for (int i = 0; i < kCategoryCount; ++i) {
            std::string left = ui::Loc(kCategories[i].rus, kCategories[i].eng);
            const auto catIcon = (kCategories[i].cat == wdata::WeaponCategory::Armor)
                ? modbus::VectorIcon::Shield
                : modbus::VectorIcon::Weapon;
            if (kCategories[i].cat == wdata::WeaponCategory::Armor) {
                int arm = sa::IsPedValid(ped) ? static_cast<int>(std::round(ped->GetArmor())) : 0;
                char buf[20];
                std::snprintf(buf, sizeof(buf), "%d%%", arm);
                menu.AddItem(left, buf, (arm > 0) ? ui::ColorSuccess() : ui::ColorNormal(), true, 0, false, catIcon);
            } else {
                int tot = 0, own = 0;
                for (const auto& w : wdata::AllWeapons()) {
                    if (w.soldInShop && w.category == kCategories[i].cat) {
                        ++tot;
                        if (wstore::Store().PlayerHasWeaponOrOwned(ped, w.id)) ++own;
                    }
                }
                char buf[20];
                std::snprintf(buf, sizeof(buf), "%d/%d", own, tot);
                menu.AddItem(left, buf, (own > 0) ? ui::ColorSuccess() : ui::ColorMuted(), true, 0, false, catIcon);
            }
        }
    } else if (g_screen == Screen::ArmorShop) {
        auto* bus   = modbus::GetBus();
        bool hasInv = (bus && bus->inventoryInstalled && bus->inventoryAddArmor);
        std::string colRight = ui::Loc("ЦЕНА", "PRICE");
        if (hasInv) {
            char ch[32];
            std::snprintf(ch, sizeof(ch), "%s %d/%d",
                          ui::Loc("ЗАПАС", "SPACE").c_str(),
                          GetBusArmorUsedCap(bus), GetBusArmorMaxCap(bus));
            colRight = ch;
        }
        menu.SetTitle(ui::Loc("БРОНЕЖИЛЕТ", "ARMOR"))
            .SetColumns(ui::Loc("ТИП", "TYPE"), colRight)
            .SetFooter(ui::StandardFooter("Купить", "Buy", "Назад", "Back"))
            .SetSelected(g_armorCursor);

        float curArm = sa::IsPedValid(ped) ? ped->GetArmor() : 0.0f;
        struct ArmOpt { const char* rus; const char* eng; float val; int price; };
        const ArmOpt opts[2] = {
            {"Надеть: Лёгкий 50%",   "Equip: Light 50%",   50.0f,  400},
            {"Надеть: Тяжёлый 100%", "Equip: Heavy 100%",  100.0f, 800},
        };
        for (int i = 0; i < 2; ++i) {
            std::string left = ui::Loc(opts[i].rus, opts[i].eng);
            int reqRank = prog_rules::AmmuEquipArmorRank(i);
            if (curArm >= opts[i].val - 0.5f) {
                menu.AddItem(left, ui::Loc("Надето", "Owned"), ui::ColorSuccess(), true);
            } else if (!modbus::IsRankUnlocked(reqRank)) {
                menu.AddItem(left, ui::FormatRankLock(reqRank), ui::ColorDisabled(), false);
            } else {
                menu.AddItem(left, common::FormatPrice(opts[i].price, useRus),
                             (money >= opts[i].price) ? ui::ColorNormal() : ui::ColorDanger(), true);
            }
        }

        if (hasInv && bus->inventoryGetArmorCount) {
            struct SpareOpt { const char* rus; const char* eng; };
            static constexpr SpareOpt kSpares[4] = {
                {"Запас: Лёгкий 25%",     "Spare: Light 25%"},
                {"Запас: Средний 50%",    "Spare: Standard 50%"},
                {"Запас: Тяжёлый 75%",    "Spare: Heavy 75%"},
                {"Запас: Сверхтяж. 100%", "Spare: Super Heavy 100%"},
            };
            int usedCap = GetBusArmorUsedCap(bus);
            int maxCap  = GetBusArmorMaxCap(bus);
            int freeCap = std::max(0, maxCap - usedCap);
            for (int t = 0; t < 4; ++t) {
                int reqRank = prog_rules::SpareArmorRank(t);
                if (!modbus::IsRankUnlocked(reqRank)) {
                    menu.AddItem(ui::Loc(kSpares[t].rus, kSpares[t].eng), ui::FormatRankLock(reqRank), ui::ColorDisabled(), false);
                    continue;
                }
                int cur    = bus->inventoryGetArmorCount(t);
                int weight = GetBusArmorWeight(bus, t);
                int price  = GetBusArmorPrice(bus, t);
                bool fits  = (weight <= freeCap);
                char rb[40];
                sa::CRGBA rcol = ui::ColorNormal();
                if (!fits) {
                    if (cur > 0) std::snprintf(rb, sizeof(rb), "x%d %s", cur, ui::Loc("Полно", "Full").c_str());
                    else         std::snprintf(rb, sizeof(rb), "%s", ui::Loc("Нет места", "Full").c_str());
                    rcol = (cur > 0) ? ui::ColorSuccess() : ui::ColorDisabled();
                } else {
                    if (cur > 0) std::snprintf(rb, sizeof(rb), "x%d  $%d", cur, price);
                    else         std::snprintf(rb, sizeof(rb), "$%d", price);
                    rcol = (money >= price) ? ui::ColorNormal() : ui::ColorDanger();
                }
                menu.AddItem(ui::Loc(kSpares[t].rus, kSpares[t].eng), rb, rcol, true);
            }
        }
    } else if (g_screen == Screen::WeaponList) {
        const auto& cinfo = kCategories[std::clamp(g_catCursor, 0, kCategoryCount - 1)];
        menu.SetTitle(ui::Loc(cinfo.rus, cinfo.eng))
            .SetColumns(ui::Loc("ОРУЖИЕ", "WEAPON"), ui::Loc("ЦЕНА", "STATUS"))
            .SetFooter(ui::StandardFooter("Выбрать", "Select", "Назад", "Back", "ЛКМ Вращ., Колесо Зум", "LMB Rotate, Wheel Zoom"))
            .SetSelected(g_weapCursor);

        for (const auto* def : g_catWeapons) {
            std::string left = ui::Loc(def->nameRus.c_str(), def->nameEng.c_str());
            int reqRank = prog_rules::WeaponUnlockRank(def->id);
            if (wstore::Store().PlayerHasWeaponOrOwned(ped, def->id)) {
                menu.AddItem(left, ui::Loc("Куплено", "Owned"), ui::ColorSuccess(), true);
            } else if (!modbus::IsRankUnlocked(reqRank)) {
                menu.AddItem(left, ui::FormatRankLock(reqRank), ui::ColorDisabled(), false);
            } else {
                menu.AddItem(left, common::FormatPrice(def->buyPrice, useRus),
                             (money >= def->buyPrice) ? ui::ColorNormal() : ui::ColorDanger(), true);
            }
        }
    } else if (g_screen == Screen::WeaponMods) {
        const wdata::WeaponDef* def = wdata::FindDef(g_activeWeaponId);
        const auto& L = wstore::Store().Get(g_activeWeaponId);
        menu.SetTitle(def ? ui::Loc(def->nameRus.c_str(), def->nameEng.c_str()) : ui::Loc("ОРУЖИЕ", "WEAPON"))
            .SetColumns(ui::Loc("МОДУЛИ И ПАТРОНЫ", "MODS & AMMO"), ui::Loc("СТАТУС", "STATUS"))
            .SetFooter(ui::StandardFooter("Выбрать", "Select", "Назад", "Back", "ЛКМ Вращ., Колесо Зум", "LMB Rotate, Wheel Zoom"))
            .SetSelected(g_modCursor);

        auto iconForModSlot = [](ModSlot slot) -> modbus::VectorIcon {
            using V = modbus::VectorIcon;
            switch (slot) {
                case ModSlot::AmmoPack:
                case ModSlot::AmmoFull: return V::Plus;
                case ModSlot::Muzzle:   return V::Flame;
                case ModSlot::Magazine: return V::Package;
                case ModSlot::Scope:    return V::Eye;
                case ModSlot::Grip:     return V::Wrench;
                case ModSlot::Barrel:   return V::Zap;
                case ModSlot::Laser:    return V::Sparkles;
                default:                return V::Weapon;
            }
        };

        int curAmmo = def ? wstore::Store().GetWeaponAmmo(ped, def) : 0;
        for (ModSlot slot : g_modSlots) {
            const auto sIcon = iconForModSlot(slot);
            if (slot == ModSlot::AmmoPack && def) {
                char lbuf[48];
                std::snprintf(lbuf, sizeof(lbuf), "%s +%d", ui::Loc("Патроны", "Ammo").c_str(), def->ammoPackCount);
                if (curAmmo >= def->maxAmmo) {
                    menu.AddItem(lbuf, ui::Loc("Макс.", "Full"), ui::ColorSuccess(), true, 0, false, sIcon);
                } else {
                    menu.AddItem(lbuf, common::FormatPrice(def->ammoPackPrice, useRus),
                                 (money >= def->ammoPackPrice) ? ui::ColorNormal() : ui::ColorDanger(), true, 0, false, sIcon);
                }
            } else if (slot == ModSlot::AmmoFull && def) {
                std::string left = ui::Loc("Макс. патронов", "Fill Ammo");
                if (curAmmo >= def->maxAmmo) {
                    menu.AddItem(left, ui::Loc("Макс.", "Full"), ui::ColorSuccess(), true, 0, false, sIcon);
                } else {
                    int need  = def->maxAmmo - curAmmo;
                    int packs = std::max(1, (need + def->ammoPackCount - 1) / def->ammoPackCount);
                    int price = packs * def->ammoPackPrice;
                    menu.AddItem(left, common::FormatPrice(price, useRus),
                                 (money >= price) ? ui::ColorNormal() : ui::ColorDanger(), true, 0, false, sIcon);
                }
            } else {
                menu.AddItem(ModSlotTitle(slot), SlotActiveSummary(L, slot), ui::ColorMuted(), true, 0, false, sIcon);
            }
        }
    } else if (g_screen == Screen::ModSlotOptions) {
        menu.SetTitle(ModSlotTitle(g_activeModSlot))
            .SetColumns(ui::Loc("ВАРИАНТ", "PART"), ui::Loc("ЦЕНА", "PRICE"))
            .SetFooter(ui::StandardFooter("Установить", "Equip", "Назад", "Back", "ЛКМ Вращ., Колесо Зум", "LMB Rotate, Wheel Zoom"))
            .SetSelected(g_optCursor);

        for (const auto& opt : g_slotOptions) {
            if (opt.equipped) {
                menu.AddItem(opt.labelGame, ui::Loc("Уст.", "Equipped"), ui::ColorSuccess(), true);
            } else if (opt.owned) {
                menu.AddItem(opt.labelGame, ui::Loc("Есть", "Owned"), ui::ColorNormal(), true);
            } else if (!modbus::IsRankUnlocked(opt.reqRank)) {
                menu.AddItem(opt.labelGame, ui::FormatRankLock(opt.reqRank), ui::ColorDisabled(), false);
            } else {
                menu.AddItem(opt.labelGame, common::FormatPrice(opt.price, useRus),
                             (money >= opt.price) ? ui::ColorNormal() : ui::ColorDanger(), true);
            }
        }
    }

    menu.Render();
    DrawBottomRightWeaponStats(ped);
}

bool IsShopActive() {
    return g_shopActive || g_forwardExit;
}

bool ShouldClaimAmmuPanel() {
    return g_shopActive || g_forwardExit || (GetAmmuPanel() != nullptr);
}

void OpenDirectShop() {
    if (g_shopActive || g_forwardExit || sa::IsPauseMenuActive() || sa::IsCutsceneRunning()) return;
    if (sa::GetTimeMs() < g_exitCooldownUntilMs) return;
    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped) || ped->IsInVehicle()) return;

    wdata::EnsureAddonWeaponsDiscovered();
    g_directMode = true;
    g_shopActive = true;
    g_screen     = Screen::Categories;
    g_catCursor  = 0;
    g_weapCursor = 0;
    g_modCursor  = 0;
    g_optCursor  = 0;
    EndInspectCam();
    sa::ScriptCmd(0x01B4).Int(0).Int(0).Run(); // SET_PLAYER_CONTROL false
    wstore::Store().SyncFromPlayerInventory(ped);
    wmods::EnsureStockCaptured();
    ui::LockMenuInputBriefly(180);
    sa::PlayFrontendSound(sa::SFX_SELECT);
    modlog::Info("[Ammu] Opened Direct Ammu-Nation UI.");
}

void Reset() {
    if (g_directMode) {
        sa::ScriptCmd(0x01B4).Int(0).Int(1).Run();
    }
    g_shopActive          = false;
    g_directMode          = false;
    g_forwardExit         = false;
    g_exitCooldownUntilMs = 0;
    g_screen              = Screen::Categories;
    g_activeWeaponId      = 0;
    EndInspectCam();
    wdata::WeaponLoadout empty{};
    wvis::SetPreviewOverride(false, 0, empty);
}

} // namespace ammu
