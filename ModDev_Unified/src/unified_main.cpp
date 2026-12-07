#include <windows.h>
#include "gtasav_config.hpp"
#include "log.hpp"
#include "sa_sdk.hpp"

// ============================================================================
// GTASAV.asi — Unified All-in-One GTA San Andreas ASI Suite Entrypoint
//
// Merges all 10 modules into a single 32-bit ASI plugin with unified GTASAV.ini,
// centralized live config reload, and runtime per-module enable/disable switches:
//   1. UIKit        (Dear ImGui DX9 Host, Input Engine, Theme Engine, HUD & Vanilla Restyle)
//   2. ModernMenu   (Main & Pause Menu, Controls Studio, Theme Editor, SA-COOP, Mod Configurator)
//   3. Progression  (GTA Online Rank 1..25 XP Bar & Unlocks)
//   4. Weapons      (Ammu-Nation 3D Preview, Attachments, Multi-Weapon Arsenal & Weapon Wheel)
//   5. Garage       (5 Workshops, Dealerships, Mechanic Delivery, Insurance & ETS 2 Wear)
//   6. Inventory    (Takeaway Snacks/Meals & Spare Body Armor)
//   7. Phone        (1990s Mobile Phone Hub, Contacts & CJ Wardrobe / Clothing Shops)
//   8. EarlyUnlock  (Early-Game Access Unlocker & Radar Blips)
//   9. Physics      (GTA 5 Ped Kinematics, Wall-Stop, Door Push & Analytical 2-Bone Foot-IK)
//  10. DevSandbox   (Grove Street Developer Testing Sandbox — OFF by default in [Modules])
// ============================================================================

namespace uikit        { void InitCore(HMODULE); void InstallHooks(); void Shutdown(); }
namespace modern_menu  { bool Init(HMODULE);     void Shutdown(); }
namespace progression  { void Init(HMODULE);     void Shutdown(); }
namespace weapons      { void Init(HMODULE);     void Shutdown(); }
namespace garage_mod   { void Init(HMODULE);     void Shutdown(); }
namespace inventory    { void Init(HMODULE);     void Shutdown(); }
namespace phone        { void Init(HMODULE);     void Shutdown(); }
namespace early_unlock { void Init(HMODULE);     void Shutdown(); }
namespace gta5phys     { void Init(HMODULE);     void Shutdown(); }
namespace dev_sandbox  { void Init(HMODULE);     void Shutdown(); }

namespace gtasav_unified {

namespace {

bool g_initialized = false;

void InitAll(HMODULE hModule) {
    if (g_initialized) return;

    // 1. Core UIKit host FIRST: initializes GTASAV.ini hub, modlog, SharedBus, ImGuiApi & InputApi
    uikit::InitCore(hModule);

    if (!sa::IsSA10US()) {
        modlog::Info("[GTASAV] ERROR: Unsupported GTA SA executable! Requires 1.0 US (Hoodlum).");
        return;
    }

    // 2. Initialize all feature modules (every module reads GTASAV.ini & registers its live-reload callback)
    modern_menu::Init(hModule);
    progression::Init(hModule);
    weapons::Init(hModule);
    garage_mod::Init(hModule);
    inventory::Init(hModule);
    phone::Init(hModule);
    early_unlock::Init(hModule);
    gta5phys::Init(hModule);
    dev_sandbox::Init(hModule);

    // 3. Install UIKit's frame/HUD/vanilla-restyle hooks LAST so its 0x0053BFC7 hook
    //    (BeginInputTick + uikit_input::OnGameFrame + TickPendingReloadCheats) runs FIRST every frame (LIFO)!
    uikit::InstallHooks();

    g_initialized = true;
    const auto& m = gtasav_cfg::Modules();
    modlog::Info("[GTASAV] Unified ASI initialized cleanly (Menu=%d, Prog=%d, Wep=%d, Gar=%d, Inv=%d, Phone=%d, Unlock=%d, Phys=%d, DevSandbox=%d).",
                 m.modernMenu ? 1 : 0, m.progression ? 1 : 0, m.weapons ? 1 : 0,
                 m.garage ? 1 : 0, m.inventory ? 1 : 0, m.phone ? 1 : 0,
                 m.earlyUnlock ? 1 : 0, m.physics ? 1 : 0, m.devSandbox ? 1 : 0);
}

void ShutdownAll() {
    if (!g_initialized) return;
    g_initialized = false;

    dev_sandbox::Shutdown();
    gta5phys::Shutdown();
    early_unlock::Shutdown();
    phone::Shutdown();
    inventory::Shutdown();
    garage_mod::Shutdown();
    weapons::Shutdown();
    progression::Shutdown();
    modern_menu::Shutdown();
    uikit::Shutdown();
}

} // namespace

} // namespace gtasav_unified

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        gtasav_unified::InitAll(hModule);
    } else if (reason == DLL_PROCESS_DETACH) {
        gtasav_unified::ShutdownAll();
    }
    return TRUE;
}
