#include <algorithm>
#include <cstring>
#include <windows.h>
#include "audio.hpp"
#include "common_utils.hpp"
#include "dealership.hpp"
#include "delivery.hpp"
#include "garage.hpp"
#include "garage_config.hpp"
#include "integrations/sacoop.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"
#include "tuning_physics.hpp"
#include "ui_kit.hpp"
#include "workshop.hpp"

namespace garage_mod {

namespace {

using FnVoid      = void(__cdecl*)();
using FnIntArg    = void(__cdecl*)(int32_t);
using FnGenericOp = bool(__cdecl*)(int32_t);
using FnLoadOp    = bool(__cdecl*)(char*);

FnVoid      g_origScriptsProcess = nullptr;
FnVoid      g_origDrawAfterFade  = nullptr;
FnVoid      g_origIdleAfterFade  = nullptr;
FnVoid      g_origReInitGame     = nullptr;
FnIntArg    g_origMakeSaveName   = nullptr;
FnGenericOp g_origGenericSave    = nullptr;
FnLoadOp    g_origGenericLoad    = nullptr;

common::SaveSlotTracker g_saveTracker{};

void __cdecl BusOpenMechanic(bool fromPhone)   { delivery::OpenMechanicMenu(fromPhone); }
void __cdecl BusOpenDealership(bool fromPhone) { dealership::OpenRemote(fromPhone); }
void __cdecl BusOpenInsurance(bool fromPhone)  { delivery::OpenInsuranceMenu(fromPhone); }
void __cdecl BusOpenWorkshop()                 { workshop::OpenDirectWorkshop(); }
bool __cdecl BusIsAnyGarageMenuOpen()          { return workshop::IsWorkshopActive() || delivery::IsMenuOpen() || dealership::IsActive(); }
bool __cdecl BusIsWorkshopClaimed()            { return gtasav_cfg::Modules().garage && workshop::ShouldClaimWorkshopPanel(); }
int  __cdecl BusGetOwnedCount()                { return garage::CountOccupied(); }
int  __cdecl BusGetWreckedCount() {
    int n = 0;
    const auto& slots = garage::Slots();
    int lim = std::min(mod::Config().maxVehicles, mod::MAX_OWNED_VEHICLES);
    for (int i = 0; i < lim; ++i) {
        if (slots[i].occupied && slots[i].destroyed) ++n;
    }
    return n;
}

void __cdecl BusRenderVehicleStatsCard(bool bottomRight) {
    if (!gtasav_cfg::Modules().garage) return;
    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped) || !ped->IsInVehicle()) return;
    auto* veh = reinterpret_cast<sa::CVehicle*>(ped->GetVehiclePtr());
    if (!sa::IsVehicleValid(veh)) return;

    const mod::PerformanceTuning* liveCfg = tuning::GetLiveTuning(veh);
    mod::PerformanceTuning curCfg = liveCfg ? *liveCfg : mod::PerformanceTuning{};
    mod::VehicleWear curWear      = tuning::GetLiveWear(veh);
    auto curStats      = tuning::ComputeStats(veh, curCfg, curWear);
    auto pristineStats = tuning::ComputeStats(veh, curCfg, mod::VehicleWear{});
    std::string vName  = sa::GetVehicleDisplayNameGameEncoded(veh->GetModelIndex());

    const bool useMph = modbus::GetBus() ? modbus::GetBus()->useMph : true;
    const int curSpd  = useMph ? curStats.topSpeedMph      : curStats.topSpeedKmh;
    const int prisSpd = useMph ? pristineStats.topSpeedMph : pristineStats.topSpeedKmh;
    const int maxSpd  = useMph ? 210 : 340;
    const std::string spdUnit = useMph ? ui::Loc(" миль/ч", " mph") : ui::Loc(" км/ч", " km/h");

    // Build concise component wear breakdown note
    std::string wearNote;
    if (mod::Config().enableWearSystem && curWear.HasAnyWear()) {
        auto appendPart = [&](const char* rus, const char* eng, float w) {
            int pct = static_cast<int>(std::round(w));
            if (pct < 2) return;
            if (!wearNote.empty()) wearNote += ", ";
            char tmp[32];
            std::snprintf(tmp, sizeof(tmp), "%s %d%%", ui::Loc(rus, eng).c_str(), pct);
            wearNote += tmp;
        };
        appendPart("Дв.", "Eng", curWear.engine);
        appendPart("КПП", "Trn", curWear.transmission);
        appendPart("Торм.", "Brk", curWear.brakes);
        appendPart("Шин.", "Tir", curWear.tires);
        appendPart("Подв.", "Sus", curWear.suspension);
        appendPart("Куз.", "Chs", curWear.chassis);
        if (!wearNote.empty()) {
            wearNote = ui::Loc("~r~Износ: ", "~r~Wear: ") + wearNote;
        }
    }
    if (wearNote.empty()) {
        wearNote = ui::Loc("~g~Состояние: Отличное", "~g~Condition: Pristine");
    }

    ui::StatsCard card;
    card.SetTitle(ui::Loc("ХАРАКТЕРИСТИКИ АВТО", "VEHICLE STATS"), vName)
        .SetAnchor(bottomRight, 156.0f, 18.0f, 18.0f)
        .AddBar(ui::Loc("Макс. скорость", "Top Speed"),     curSpd,                  curSpd,                  maxSpd, spdUnit, prisSpd)
        .AddBar(ui::Loc("Ускорение",      "Acceleration"),  curStats.accelRating,    curStats.accelRating,    240,    "",      pristineStats.accelRating,    curStats.accelSkillBonus,    curStats.accelSkillPct)
        .AddBar(ui::Loc("Передачи",       "Gears"),         curStats.numGears,       curStats.numGears,       5,      "")
        .AddBar(ui::Loc("Тормоза",        "Braking"),       curStats.brakeRating,    curStats.brakeRating,    120,    "",      pristineStats.brakeRating,    curStats.brakeSkillBonus,    curStats.brakeSkillPct)
        .AddBar(ui::Loc("Управляемость",  "Handling"),      curStats.handlingRating, curStats.handlingRating, 130,    "",      pristineStats.handlingRating, curStats.handlingSkillBonus, curStats.handlingSkillPct)
        .AddBar(ui::Loc("Броня",          "Armor"),         curStats.armorPercent,   curStats.armorPercent,   200,    "%",     pristineStats.armorPercent)
        .SetNote(wearNote);
    card.Render();
}

void RegisterWithBus() {
    if (auto* b = modbus::GetBus()) {
        b->garageInstalled              = gtasav_cfg::Modules().garage;
        b->garageOpenMechanic           = &BusOpenMechanic;
        b->garageOpenDealership         = &BusOpenDealership;
        b->garageOpenInsurance          = &BusOpenInsurance;
        b->garageOpenWorkshop           = &BusOpenWorkshop;
        b->garageIsAnyMenuOpen          = &BusIsAnyGarageMenuOpen;
        b->garageGetOwnedCount          = &BusGetOwnedCount;
        b->garageGetWreckedCount        = &BusGetWreckedCount;
        b->garageRenderVehicleStatsCard = &BusRenderVehicleStatsCard;
    }
    modbus::RegisterPanelClaim("UPGRADE", &BusIsWorkshopClaimed);
}

void __cdecl HookedReInitGame() {
    workshop::Reset();
    delivery::Reset();
    dealership::Reset();
    tuning::ResetAll();
    garage::OnNewGame();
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
        modlog::Info("[SaveHook] GenericSave succeeded -> saving garage for slot %d", slot);
        garage::OnGameSave(slot);
    }
    return ok;
}

bool __cdecl HookedGenericLoad(char* outFlag) {
    bool ok = g_origGenericLoad ? g_origGenericLoad(outFlag) : false;
    if (ok) {
        int slot = g_saveTracker.OnGenericLoadSuccess(integrations::sacoop::IsCoopClient(true));
        workshop::Reset();
        delivery::Reset();
        dealership::Reset();
        modlog::Info("[SaveHook] GenericLoad succeeded -> loading garage for slot %d (file='%s')",
                     slot, common::GetLoadFileNameBuffer());
        garage::OnGameLoad(slot);
    }
    return ok;
}

void __cdecl HookedScriptsProcess() {
    const bool enabled = gtasav_cfg::Modules().garage;
    const int gs = sa::GetGameState();
    if (enabled) {
        if (gs == 9) {
            ui::SyncFromSharedBus();

            if (!g_saveTracker.initializedInWorld) {
                g_saveTracker.initializedInWorld = true;
                if (!g_saveTracker.loadedSaveThisBoot) {
                    if (integrations::sacoop::IsCoopClient(true)) {
                        garage::OnGameLoad(0);
                    } else {
                        garage::OnNewGame();
                    }
                }
            }

            if (g_saveTracker.lastGameState != 9 && g_saveTracker.lastGameState != -1) {
                workshop::Reset();
                delivery::Reset();
                dealership::Reset();
                audio::StopAll();
            }

            ui::Keys().Update();
            workshop::PreScriptsTick();
            dealership::PreScriptsTick();
            delivery::PreScriptsTick();
            if (!BusIsAnyGarageMenuOpen()) {
                ui::UpdatePostCloseShield();
            }
        } else if (g_saveTracker.lastGameState == 9 && gs != 9) {
            workshop::Reset();
            delivery::Reset();
            dealership::Reset();
            tuning::ResetAll();
            g_saveTracker.OnLeftWorld();
        }
        g_saveTracker.lastGameState = gs;
    }

    if (g_origScriptsProcess) {
        g_origScriptsProcess();
    }

    if (enabled && gs == 9) {
        workshop::PostScriptsTick();
        dealership::Tick();
        delivery::Tick();
        garage::Tick();
        tuning::TickAll();
    }
}

void __cdecl HookedDrawAfterFade() {
    if (g_origDrawAfterFade) {
        g_origDrawAfterFade();
    }
    if (gtasav_cfg::Modules().garage && sa::GetGameState() == 9) {
        workshop::Render2D();
        dealership::Render2D();
        delivery::Render2D();
    }
}

void __cdecl HookedIdleAfterFade() {
    if (g_origIdleAfterFade) {
        g_origIdleAfterFade();
    }
    if (sa::IsPauseMenuActive() || !integrations::sacoop::IsGameWindowFocused() || sa::GetGameState() != 9) {
        audio::StopAll();
    }
}

} // namespace

void ReloadConfig() {
    mod::LoadConfig(nullptr);
    const bool en = gtasav_cfg::Modules().garage;
    if (!en) {
        workshop::Reset();
        delivery::Reset();
        dealership::Reset();
        tuning::ResetAll();
        audio::StopAll();
    }
    if (auto* b = modbus::GetBus()) {
        b->garageInstalled = en;
    }
    modlog::Info("[Garage] Config reloaded (Enabled=%d, Wear=%d, Dealership=%d, MaxVeh=%d).",
                 en ? 1 : 0, mod::Config().enableWearSystem ? 1 : 0,
                 mod::Config().enableDealership ? 1 : 0, mod::Config().maxVehicles);
}

void Init(HMODULE hModule) {
    mod::LoadConfig(hModule);
#ifndef GTASAV_UNIFIED_BUILD
    modlog::Enabled() = mod::Config().enableLog;
#endif
    modlog::Init(hModule, "GTA5GarageAndTuning");
    modlog::Info("GTA5GarageAndTuning attached.");

    if (!sa::IsSA10US()) {
        modlog::Info("[Init] ERROR: Unsupported GTA SA exe! Requires 1.0 US (Hoodlum).");
        return;
    }

    g_origScriptsProcess = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053BFC7, reinterpret_cast<uintptr_t>(&HookedScriptsProcess)));
    g_origDrawAfterFade = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053E4FF, reinterpret_cast<uintptr_t>(&HookedDrawAfterFade)));
    g_origIdleAfterFade = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053EB9D, reinterpret_cast<uintptr_t>(&HookedIdleAfterFade)));
    g_origMakeSaveName = reinterpret_cast<FnIntArg>(
        mem::HookCall(0x00619066, reinterpret_cast<uintptr_t>(&HookedMakeValidSaveName)));
    g_origGenericSave = reinterpret_cast<FnGenericOp>(
        mem::HookCall(0x00619081, reinterpret_cast<uintptr_t>(&HookedGenericSave)));
    g_origGenericLoad = reinterpret_cast<FnLoadOp>(
        mem::HookCall(0x0053C70B, reinterpret_cast<uintptr_t>(&HookedGenericLoad)));
    g_origReInitGame = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053C6DB, reinterpret_cast<uintptr_t>(&HookedReInitGame)));

    workshop::InstallHooks();
    garage::InstallSafehouseHooks();
    RegisterWithBus();
    gtasav_cfg::RegisterReloadCallback(&ReloadConfig);

    modlog::Info("[Init] GTA5GarageAndTuning hooks and shared bus registered.");
}

void Shutdown() {
    workshop::Reset();
    delivery::Reset();
    dealership::Reset();
    tuning::ResetAll();
    audio::Shutdown();
    modlog::Info("GTA5GarageAndTuning detached.");
}

} // namespace garage_mod

#ifndef GTASAV_UNIFIED_BUILD
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        garage_mod::Init(hModule);
    } else if (reason == DLL_PROCESS_DETACH) {
        garage_mod::Shutdown();
    }
    return TRUE;
}
#endif
