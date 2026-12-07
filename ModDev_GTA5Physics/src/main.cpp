#include <windows.h>
#include "gtasav_config.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "ped_physics.hpp"
#include "phys_config.hpp"
#include "sa_sdk.hpp"

namespace gta5phys {

namespace {

using FnVoid = void(__cdecl*)();

HMODULE g_selfModule         = nullptr;
FnVoid  g_origScriptsProcess = nullptr;
FnVoid  g_origReInitGame     = nullptr;
int     g_lastGameState      = -1;

void __cdecl HookedReInitGame() {
    ped::OnWorldReset();
    if (g_origReInitGame) g_origReInitGame();
}

void __cdecl HookedScriptsProcess() {
    if (gtasav_cfg::Modules().physics) {
        const int gs = sa::GetGameState();
        if (gs == 9) {
            ped::TickPreScripts();
        } else if (g_lastGameState == 9 && gs != 9) {
            ped::OnWorldReset();
        }
        g_lastGameState = gs;
    }

    if (g_origScriptsProcess) g_origScriptsProcess();
}

} // namespace

void ReloadConfig() {
    LoadConfig(g_selfModule);
    if (!gtasav_cfg::Modules().physics) {
        ped::Shutdown();
    }
    modlog::Info("[GTA5Physics] Config reloaded (Enabled=%d, Momentum=%d, FootIK=%d, WallStop=%d, DoorPush=%d).",
                 gtasav_cfg::Modules().physics ? 1 : 0,
                 Cfg().enableHumanMomentum ? 1 : 0,
                 Cfg().enableFootIK ? 1 : 0,
                 Cfg().enableWallStop ? 1 : 0,
                 Cfg().enableDoorPush ? 1 : 0);
}

void Init(HMODULE hModule) {
    g_selfModule = hModule;
    LoadConfig(hModule);
#ifndef GTASAV_UNIFIED_BUILD
    modlog::Enabled() = Cfg().enableLog;
#endif
    modlog::Init(hModule, "GTA5Physics");

    if (!sa::IsSA10US()) {
        modlog::Info("[GTA5Physics] ERROR: Unsupported GTA SA exe! Requires 1.0 US (Hoodlum).");
        return;
    }

    g_origScriptsProcess = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053BFC7, reinterpret_cast<uintptr_t>(&HookedScriptsProcess)));
    g_origReInitGame = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053C6DB, reinterpret_cast<uintptr_t>(&HookedReInitGame)));

    ped::InstallHooks();
    gtasav_cfg::RegisterReloadCallback(&ReloadConfig);

    modlog::Info("[GTA5Physics] Initialized Ped Kinematics (Enabled=%d, Momentum=%d, Procedural=%d, FootIK=%d, NpcIK=%d, WallStop=%d, DoorPush=%d, StepOver=%d).",
                 gtasav_cfg::Modules().physics ? 1 : 0,
                 Cfg().enableHumanMomentum ? 1 : 0,
                 Cfg().enableProceduralMotion ? 1 : 0,
                 Cfg().enableFootIK ? 1 : 0,
                 Cfg().enableNpcFootIK ? 1 : 0,
                 Cfg().enableWallStop ? 1 : 0,
                 Cfg().enableDoorPush ? 1 : 0,
                 Cfg().enableLowStepOver ? 1 : 0);
}

void Shutdown() {
    ped::Shutdown();
}

} // namespace gta5phys

#ifndef GTASAV_UNIFIED_BUILD
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        gta5phys::Init(hModule);
    } else if (reason == DLL_PROCESS_DETACH) {
        gta5phys::Shutdown();
    }
    return TRUE;
}
#endif
