#include <cstdio>
#include <cstring>
#include <windows.h>
#include "ammu_shop.hpp"
#include "common_utils.hpp"
#include "integrations/sacoop.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"
#include "ui_kit.hpp"
#include "weapon_audio.hpp"
#include "weapon_config.hpp"
#include "weapon_data.hpp"
#include "weapon_mods.hpp"
#include "weapon_storage.hpp"
#include "weapon_visuals.hpp"
#include "weapon_wheel.hpp"

namespace weapons {

namespace {

bool __cdecl BusIsWeaponsUiOpen() { return ammu::IsShopActive() || wheel::IsHoldWheelOpen(); }
bool __cdecl BusIsAmmuClaimed()   { return gtasav_cfg::Modules().weapons && ammu::ShouldClaimAmmuPanel(); }
void __cdecl BusOpenAmmu()        { ammu::OpenDirectShop(); }
void __cdecl BusSetWheelMode(uint8_t mode) {
    wcfg::SetWheelTriggerMode(mode, true);
    if (auto* b = modbus::GetBus()) {
        b->weaponWheelTriggerMode = wcfg::Get().wheelTriggerMode;
    }
}

int __cdecl BusGetOwnedWeaponCount() {
    sa::CPed* ped = sa::FindPlayerPed(0);
    int own = 0;
    for (const auto& w : wdata::AllWeapons()) {
        if (w.soldInShop && wstore::Store().PlayerHasWeaponOrOwned(ped, w.id)) {
            ++own;
        }
    }
    return own;
}

void __cdecl BusGetArsenalSummary(char* outBuf, int bufSize) {
    if (!outBuf || bufSize <= 0) return;
    int own = BusGetOwnedWeaponCount();
    sa::CPed* ped = sa::FindPlayerPed(0);
    int arm = sa::IsPedValid(ped) ? static_cast<int>(ped->GetArmor() + 0.5f) : 0;
    std::snprintf(outBuf, static_cast<size_t>(bufSize), "%d / %d%%", own, arm);
}

void __cdecl BusRenderActiveWeaponStatsCard(bool topLeft) {
    if (!gtasav_cfg::Modules().weapons) return;
    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped)) return;
    const sa::CWeapon* aw = ped->GetActiveWeapon();
    if (!aw || aw->m_nType == 0) return;
    const wdata::WeaponDef* def = wdata::ResolveDef(aw->m_nType);
    if (!def || !def->usesAmmo) return;

    const auto* L = wstore::Store().Find(def->id);
    wdata::WeaponLoadout curL = L ? wdata::SanitizeLoadout(def->id, *L) : wdata::WeaponLoadout{};
    auto st = wmods::ComputeStats(def->id, curL);

    char ammoNote[48] = {};
    int ammo = wstore::Store().GetWeaponAmmo(ped, def);
    std::snprintf(ammoNote, sizeof(ammoNote), "%s: %d / %d",
                  ui::Loc("Патроны", "Ammo").c_str(), ammo, def->maxAmmo);

    ui::StatsCard card;
    card.SetTitle(ui::Loc("ОРУЖИЕ В РУКАХ", "EQUIPPED WEAPON"), ui::Loc(def->nameRus.c_str(), def->nameEng.c_str()));
    if (topLeft) card.SetAnchorTopLeft(152.0f, 18.0f, 18.0f);
    else         card.SetAnchor(true, 152.0f, 18.0f, 18.0f);
    card.AddBar(ui::Loc("Урон",        "Damage"),    st.damage,   st.damage,   100, "",  -1, st.damageSkillBonus,   st.damageSkillPct)
        .AddBar(ui::Loc("Скорострел.", "Fire Rate"), st.fireRate, st.fireRate, 100, "",  -1, st.fireRateSkillBonus, st.fireRateSkillPct)
        .AddBar(ui::Loc("Точность",    "Accuracy"),  st.accuracy, st.accuracy, 100, "",  -1, st.accuracySkillBonus, st.accuracySkillPct)
        .AddBar(ui::Loc("Дальность",   "Range"),     st.range,    st.range,    140, "m", -1, st.rangeSkillBonus,    st.rangeSkillPct)
        .AddBar(ui::Loc("Обойма",      "Clip"),      st.clipSize, st.clipSize, 60,  "",  -1, st.clipSkillBonus,     st.clipSkillPct)
        .SetNote(ammoNote);
    card.Render();
}

using FnVoid      = void(__cdecl*)();
using FnIntArg    = void(__cdecl*)(int32_t);
using FnGenericOp = bool(__cdecl*)(int32_t);
using FnLoadOp    = bool(__cdecl*)(char*);

FnVoid      g_origScriptsProcess = nullptr;
FnVoid      g_origDrawAfterFade  = nullptr;
FnVoid      g_origReInitGame     = nullptr;
FnIntArg    g_origMakeSaveName   = nullptr;
FnGenericOp g_origGenericSave    = nullptr;
FnLoadOp    g_origGenericLoad    = nullptr;

common::SaveSlotTracker g_saveTracker{};

void __cdecl HookedReInitGame() {
    ammu::Reset();
    wheel::Reset();
    wmods::RestoreAllStock();
    wstore::Store().StartFreshNewGame();
    g_saveTracker.OnWorldRestart();
    if (g_origReInitGame) g_origReInitGame();
}

void __cdecl HookedMakeValidSaveName(int32_t slot0to7) {
    g_saveTracker.OnMakeValidSaveName(slot0to7);
    if (g_origMakeSaveName) g_origMakeSaveName(slot0to7);
}

bool __cdecl HookedGenericSave(int32_t arg) {
    bool ok = g_origGenericSave ? g_origGenericSave(arg) : false;
    if (ok) {
        int slot = g_saveTracker.ResolveCurrentSaveSlot();
        wstore::Store().SyncFromPlayerInventory(sa::FindPlayerPed(0));
        modlog::Info("[SaveHook] GenericSave -> saving weapon arsenal for slot %d", slot);
        wstore::Store().SaveToSlot(slot);
    }
    return ok;
}

bool __cdecl HookedGenericLoad(char* outFlag) {
    bool ok = g_origGenericLoad ? g_origGenericLoad(outFlag) : false;
    if (ok) {
        const bool isClient = integrations::sacoop::IsCoopClient(true);
        int slot = g_saveTracker.OnGenericLoadSuccess(isClient);
        ammu::Reset();
        wheel::Reset();
        wmods::RestoreAllStock();
        wstore::Store().SetSlotAndLoad(slot);
        modlog::Info("[SaveHook] GenericLoad -> loaded weapon arsenal for slot %d (file='%s')",
                     slot, common::GetLoadFileNameBuffer());
    }
    return ok;
}

void __cdecl HookedScriptsProcess() {
    const bool enabled = gtasav_cfg::Modules().weapons;
    const int gs = sa::GetGameState();
    if (enabled) {
        if (gs == 9) {
            ui::SyncFromSharedBus();

            if (!g_saveTracker.initializedInWorld) {
                g_saveTracker.initializedInWorld = true;
                if (!g_saveTracker.loadedSaveThisBoot) {
                    if (integrations::sacoop::IsCoopClient(true)) {
                        wstore::Store().SetSlotAndLoad(0);
                    } else {
                        wstore::Store().StartFreshNewGame();
                    }
                }
            }
            if (g_saveTracker.lastGameState != 9 && g_saveTracker.lastGameState != -1) {
                ammu::Reset();
                wheel::Reset();
                wmods::RestoreAllStock();
            }
            ui::Keys().Update();
            ammu::PreScriptsTick();
            wheel::PreScriptsTick();
        } else if (g_saveTracker.lastGameState == 9 && gs != 9) {
            ammu::Reset();
            wheel::Reset();
            wmods::RestoreAllStock();
            g_saveTracker.OnLeftWorld();
        }
        g_saveTracker.lastGameState = gs;
    }

    if (g_origScriptsProcess) {
        g_origScriptsProcess();
    }

    if (enabled && gs == 9) {
        ammu::PostScriptsTick();
        wheel::PostScriptsTick();
        wmods::Tick();
    }
}

void __cdecl HookedDrawAfterFade() {
    if (g_origDrawAfterFade) {
        g_origDrawAfterFade();
    }
    if (gtasav_cfg::Modules().weapons && sa::GetGameState() == 9) {
        ammu::Render2D();
        wheel::Render2D();
    }
}

} // namespace

void ReloadConfig() {
    wcfg::Load(nullptr);
    const bool en = gtasav_cfg::Modules().weapons;
    if (!en) {
        ammu::Reset();
        wheel::Reset();
        wmods::RestoreAllStock();
    }
    if (auto* b = modbus::GetBus()) {
        b->weaponsInstalled       = en;
        b->weaponWheelTriggerMode = wcfg::Get().wheelTriggerMode;
    }
    modlog::Info("[Weapons] Config reloaded (Enabled=%d, WheelMode=%u, 3D=%d, Laser=%d).",
                 en ? 1 : 0, wcfg::Get().wheelTriggerMode,
                 wcfg::Get().enable3DAttachments ? 1 : 0, wcfg::Get().enableLaserSight ? 1 : 0);
}

void Init(HMODULE hModule) {
    wcfg::Load(hModule);
#ifndef GTASAV_UNIFIED_BUILD
    modlog::Enabled() = wcfg::Get().enableLog;
#endif
    modlog::Init(hModule, "GTA5AmmuNation");
    modlog::Info("GTA5AmmuNation attached.");

    if (!sa::IsSA10US()) {
        modlog::Info("[Init] ERROR: Unsupported GTA SA exe! Requires 1.0 US (Hoodlum).");
        return;
    }

    g_origScriptsProcess = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053BFC7, reinterpret_cast<uintptr_t>(&HookedScriptsProcess)));
    g_origDrawAfterFade = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053E4FF, reinterpret_cast<uintptr_t>(&HookedDrawAfterFade)));
    g_origMakeSaveName = reinterpret_cast<FnIntArg>(
        mem::HookCall(0x00619066, reinterpret_cast<uintptr_t>(&HookedMakeValidSaveName)));
    g_origGenericSave = reinterpret_cast<FnGenericOp>(
        mem::HookCall(0x00619081, reinterpret_cast<uintptr_t>(&HookedGenericSave)));
    g_origGenericLoad = reinterpret_cast<FnLoadOp>(
        mem::HookCall(0x0053C70B, reinterpret_cast<uintptr_t>(&HookedGenericLoad)));
    g_origReInitGame = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053C6DB, reinterpret_cast<uintptr_t>(&HookedReInitGame)));

    ammu::InstallHooks();
    wheel::InstallHooks();
    wvis::InstallHooks();
    waudio::InstallHooks();

    if (auto* b = modbus::GetBus()) {
        b->weaponsInstalled       = gtasav_cfg::Modules().weapons;
        b->weaponWheelTriggerMode = wcfg::Get().wheelTriggerMode;
        b->weaponsSetWheelMode    = &BusSetWheelMode;
        b->weaponsOpenAmmu        = &BusOpenAmmu;
        b->weaponsIsAnyMenuOpen   = &BusIsWeaponsUiOpen;
        b->weaponsGetOwnedCount             = &BusGetOwnedWeaponCount;
        b->weaponsGetSummary                = &BusGetArsenalSummary;
        b->weaponsRenderActiveWeaponStatsCard = &BusRenderActiveWeaponStatsCard;
    }
    modbus::RegisterPanelClaim("AMMU", &BusIsAmmuClaimed);
    gtasav_cfg::RegisterReloadCallback(&ReloadConfig);

    modlog::Info("[Init] GTA5AmmuNation hooks and shared bus registered.");
}

void Shutdown() {
    ammu::Reset();
    wheel::Reset();
    wmods::RestoreAllStock();
    waudio::Shutdown();
    modlog::Info("GTA5AmmuNation detached.");
}

} // namespace weapons

#ifndef GTASAV_UNIFIED_BUILD
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        weapons::Init(hModule);
    } else if (reason == DLL_PROCESS_DETACH) {
        weapons::Shutdown();
    }
    return TRUE;
}
#endif
