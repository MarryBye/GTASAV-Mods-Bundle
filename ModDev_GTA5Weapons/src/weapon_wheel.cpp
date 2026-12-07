#include "weapon_wheel.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include <windows.h>
#include "ammu_shop.hpp"
#include "integrations/limit_adjusters.hpp"
#include "integrations/sacoop.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"
#include "ui_kit.hpp"
#include "weapon_config.hpp"
#include "weapon_data.hpp"
#include "weapon_mods.hpp"
#include "weapon_storage.hpp"
#include "weapon_ui.hpp"

namespace wheel {

namespace {

constexpr float kPi  = 3.14159265358979323846f;
constexpr float kPi2 = 6.28318530718530717959f;
constexpr int   kSectorCount = wdata::kWheelCategoryCount; // 9 sectors!

constexpr wdata::WeaponCategory kSectorCats[kSectorCount] = {
    wdata::WeaponCategory::Pistols,  // 0: 12:00 (Key 1)
    wdata::WeaponCategory::SMGs,     // 1:  1:20 (Key 2)
    wdata::WeaponCategory::Rifles,   // 2:  2:40 (Key 3)
    wdata::WeaponCategory::Snipers,  // 3:  4:00 (Key 4)
    wdata::WeaponCategory::Heavy,    // 4:  5:20 (Key 5)
    wdata::WeaponCategory::Shotguns, // 5:  6:40 (Key 6)
    wdata::WeaponCategory::Thrown,   // 6:  8:00 (Key 7)
    wdata::WeaponCategory::Special,  // 7:  9:20 (Key 8) — Spraycan, Extinguisher, Camera, Goggles, Parachute, Detonator!
    wdata::WeaponCategory::Melee,    // 8: 10:40 (Key 9) — Unarmed, Knuckles, Melee & Gifts!
};

struct SectorRuntime {
    std::vector<const wdata::WeaponDef*> owned;
    int selectedIdx = 0;
};

enum class WheelMode : uint8_t {
    Closed = 0,
    HoldTab,
    QuickScroll
};

WheelMode     g_mode              = WheelMode::Closed;
int           g_hoveredSector     = kSectorCount - 1;
float         g_cursorVecX        = 0.0f;
float         g_cursorVecY        = -1.0f;
SectorRuntime g_sectors[kSectorCount];
uint32_t      g_lastSyncMs        = 0;
uint32_t      g_quickCloseAtMs    = 0;
uint32_t      g_quickEquipAtMs    = 0;
bool          g_quickPendingEquip = false;
uint32_t      g_tabDownSinceMs    = 0;
bool          g_wasWastedOrBusted = false;

using FnGetDisplayVitalStats = int16_t(__thiscall*)(void*, void*);
FnGetDisplayVitalStats g_origGetDisplayVitalStats = nullptr;

// Hook on CGame::Process -> CPickups::Update (0x00458DE0) — intercepts ALL ground weapon pickups BEFORE vanilla!
using FnPickupsUpdate = void(__cdecl*)();
FnPickupsUpdate g_origPickupsUpdate = nullptr;

// Suppresses vanilla GTA SA's TAB Character Vital Stats box on foot only when TAB Wheel is enabled.
int16_t __fastcall HookedGetDisplayVitalStats(void* pad, void*, void* ped) {
    if (gtasav_cfg::Modules().weapons) {
        const uint8_t mode = wcfg::Get().wheelTriggerMode;
        if (wcfg::Get().enableWeaponWheel && (mode == 0 || mode == 1)) {
            const auto* p = reinterpret_cast<const sa::CPed*>(ped);
            if (!sa::IsPedValid(p) || !p->IsInVehicle()) {
                return 0;
            }
        }
    }
    return g_origGetDisplayVitalStats ? g_origGetDisplayVitalStats(pad, ped) : 0;
}

// Instantly collects ALL touched ground weapon pickups into ArsenalStore (ZERO keypresses, ZERO cooldown!)
// and temporarily masks already-owned/full-ammo weapon pickups while vanilla CPickups::Update runs
// so GTA SA NEVER flashes "Press TAB to replace" and NEVER swaps CJ's equipped weapon!
void ProcessWeaponPickupsPreVanilla(int* maskedIndices, int& maskedCount, int maxMasked) {
    maskedCount = 0;
    if (sa::GetGameState() != 9) return;

    sa::CPed* playerPed = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(playerPed) || playerPed->GetHealth() <= 0.0f || playerPed->IsInVehicle()) return;

    sa::CPickup* pickups = sa::GetPickupsArray();
    if (!pickups) return;

    const sa::CVector ppos = playerPed->GetPosition();
    const uint32_t nowMs   = sa::GetTimeMs();
    const bool uiBusy      = sa::IsPauseMenuActive() || sa::IsCutsceneRunning() ||
                             ammu::IsShopActive() || modbus::IsAnyModalMenuOpen("weapons") ||
                             (sa::GetNumMenusInUse() > 0);
    bool collectedAny      = false;

    for (int i = 0; i < sa::MAX_PICKUPS; ++i) {
        auto& pk = pickups[i];
        const uint8_t ptype = pk.m_nPickupType;
        if (ptype != 3 && ptype != 4 && ptype != 5 && ptype != 6 && ptype != 8 && ptype != 15) continue;
        if (!pk.m_pObject || (pk.m_nFlags & 1) != 0) continue;
        if (pk.m_nModelIndex <= 0) continue;

        // Strictly enclose vanilla CPickup::Update touch box (|dx|<1.3, |dy|<1.3, |dz|<2.0)
        const sa::CVector pos = pk.GetPos();
        const float dx = std::fabs(pos.x - ppos.x);
        const float dy = std::fabs(pos.y - ppos.y);
        const float dz = std::fabs(pos.z - ppos.z);
        if (dx > 1.65f || dy > 1.65f || dz > 2.15f) continue;

        const wdata::WeaponDef* def = wdata::FindByModelId(pk.m_nModelIndex);
        if (!def || def->id == 0) continue;

        if (!uiBusy) {
            const auto res = wstore::Store().AddWeaponFromPickup(playerPed, def, static_cast<int>(pk.m_nAmmo));
            if (res.collected) {
                if (ptype == 3 || ptype == 15) {
                    pk.GetRidOfObjects();
                    pk.m_nFlags |= 0x01;
                    pk.m_nRegenerationTime = nowMs + ((ptype == 3) ? 30000u : 360000u);
                } else if (ptype == 8) {
                    pk.GetRidOfObjects();
                    pk.m_nFlags |= 0x03;
                    pk.m_nPickupType = 0;
                } else {
                    pk.Remove();
                }

                collectedAny = true;
                sa::PlayFrontendSound(sa::SFX_SELECT);

                char rbuf[128], ebuf[128];
                if (res.addedAmmo > 0) {
                    std::snprintf(rbuf, sizeof(rbuf), "~g~Подобрано:~w~ %s +%d патр.", def->nameRus.c_str(), res.addedAmmo);
                    std::snprintf(ebuf, sizeof(ebuf), "~g~Picked up:~w~ %s +%d ammo", def->nameEng.c_str(), res.addedAmmo);
                } else {
                    std::snprintf(rbuf, sizeof(rbuf), "~g~Подобрано:~w~ %s", def->nameRus.c_str());
                    std::snprintf(ebuf, sizeof(ebuf), "~g~Picked up:~w~ %s", def->nameEng.c_str());
                }
                ui::ShowHelp(rbuf, ebuf);
                modlog::Info("[Pickup] Auto-collected '%s' (id=%u, model=%d, type=%u, +%d ammo, new=%d).",
                             def->nameEng.c_str(), def->id, def->modelId, ptype, res.addedAmmo, res.newlyAcquired ? 1 : 0);
                continue;
            }
        }

        // Already owned & full ammo (or UI busy): temporarily hide from vanilla CPickups::Update for this frame
        // so GTA SA NEVER shows "Press TAB to replace" and NEVER overwrites CJ's active weapon!
        if (maskedCount < maxMasked) {
            pk.m_nFlags |= 0x01;
            maskedIndices[maskedCount++] = i;
        }
    }

    if (collectedAny) {
        wstore::Store().SaveToDisk();
    }
}

void __cdecl HookedPickupsUpdate() {
    int masked[64];
    int maskedCount = 0;
    if (gtasav_cfg::Modules().weapons) {
        ProcessWeaponPickupsPreVanilla(masked, maskedCount, 64);
    }

    if (g_origPickupsUpdate) {
        g_origPickupsUpdate();
    }

    if (maskedCount > 0) {
        if (sa::CPickup* pickups = sa::GetPickupsArray()) {
            for (int k = 0; k < maskedCount; ++k) {
                pickups[masked[k]].m_nFlags &= ~0x01;
            }
        }
    }
}

int FindSectorForCategory(wdata::WeaponCategory cat) {
    for (int i = 0; i < kSectorCount; ++i) {
        if (kSectorCats[i] == cat) return i;
    }
    return kSectorCount - 1;
}

void EnsureOwnedIconsLoaded() {
    bool requestedAny = false;
    for (int i = 0; i < kSectorCount; ++i) {
        for (const auto* def : g_sectors[i].owned) {
            if (def->modelId > 0 &&
                integrations::limits::GetModelInfo(def->modelId) != nullptr &&
                !sa::rw::GetWeaponIconTexture(def->modelId))
            {
                sa::ScriptCmd(0x0247).Int(def->modelId).Run(); // REQUEST_MODEL
                requestedAny = true;
            }
        }
    }
    if (requestedAny) {
        sa::LoadAllRequestedModels(false);
    }
}

void PopulateWheelFromArsenal(const sa::CPed* ped) {
    wstore::Store().SyncFromPlayerInventory(ped);

    uint32_t activeId = 0;
    if (sa::IsPedValid(ped)) {
        if (const auto* aw = ped->GetActiveWeapon()) activeId = aw->m_nType;
    }
    const auto* activeDef = wdata::ResolveDef(activeId);
    g_hoveredSector = activeDef ? FindSectorForCategory(activeDef->category) : (kSectorCount - 1);

    const float stepRad = kPi2 / static_cast<float>(kSectorCount);
    const float midAngle = -kPi * 0.5f + static_cast<float>(g_hoveredSector) * stepRad;
    g_cursorVecX = std::cos(midAngle) * 40.0f;
    g_cursorVecY = std::sin(midAngle) * 40.0f;

    for (int i = 0; i < kSectorCount; ++i) {
        auto& sr = g_sectors[i];
        sr.owned = wstore::Store().GetOwnedInCategory(ped, kSectorCats[i]);
        sr.selectedIdx = 0;

        uint32_t pref = wstore::Store().GetPreferredWeapon(kSectorCats[i]);
        if (activeDef && activeDef->category == kSectorCats[i]) {
            pref = activeId;
        }
        // For Melee, pref == 0 legitimately means Unarmed (Fists), so never overwrite it with live slot!
        if (kSectorCats[i] != wdata::WeaponCategory::Melee && pref == 0 && !sr.owned.empty() && sa::IsPedValid(ped)) {
            for (const auto* cand : sr.owned) {
                if (cand->gtaSlot < 13 && ped->Weapons()[cand->gtaSlot].m_nType == cand->id) {
                    pref = cand->id;
                    break;
                }
            }
        }
        for (size_t k = 0; k < sr.owned.size(); ++k) {
            if (sr.owned[k]->id == pref) {
                sr.selectedIdx = static_cast<int>(k);
                break;
            }
        }
    }

    EnsureOwnedIconsLoaded();
}

void CycleSectorWeapon(int sectorIdx, int delta) {
    if (sectorIdx < 0 || sectorIdx >= kSectorCount) return;
    auto& sr = g_sectors[sectorIdx];
    int n = static_cast<int>(sr.owned.size());
    if (n <= 1) return;
    sr.selectedIdx = (sr.selectedIdx + delta + n) % n;
    wstore::Store().SetPreferredWeapon(kSectorCats[sectorIdx], sr.owned[sr.selectedIdx]->id);
    sa::PlayFrontendSound(sa::SFX_SCROLL);
}

void StepAllOwnedWeapons(int delta) {
    struct FlatEntry { int sec; int idx; };
    std::vector<FlatEntry> flat;
    int curFlat = -1;
    for (int s = 0; s < kSectorCount; ++s) {
        for (int k = 0; k < static_cast<int>(g_sectors[s].owned.size()); ++k) {
            if (s == g_hoveredSector && k == g_sectors[s].selectedIdx) {
                curFlat = static_cast<int>(flat.size());
            }
            flat.push_back({s, k});
        }
    }
    if (flat.empty()) return;
    if (curFlat < 0) curFlat = 0;
    int next = (curFlat + delta + static_cast<int>(flat.size())) % static_cast<int>(flat.size());
    g_hoveredSector = flat[next].sec;
    g_sectors[g_hoveredSector].selectedIdx = flat[next].idx;
    wstore::Store().SetPreferredWeapon(kSectorCats[g_hoveredSector],
                                       g_sectors[g_hoveredSector].owned[flat[next].idx]->id);
    sa::PlayFrontendSound(sa::SFX_SCROLL);
}

void CommitWheelSelection(bool playSound = true) {
    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped)) return;
    if (g_hoveredSector < 0 || g_hoveredSector >= kSectorCount) return;

    const auto& sr = g_sectors[g_hoveredSector];
    if (sr.owned.empty()) return;

    int idx = std::clamp(sr.selectedIdx, 0, static_cast<int>(sr.owned.size()) - 1);
    const wdata::WeaponDef* chosen = sr.owned[idx];
    if (!chosen) return;

    if (chosen->usesAmmo) {
        int ammo = wstore::Store().GetWeaponAmmo(ped, chosen);
        if (ammo <= 0) {
            if (playSound) sa::PlayFrontendSound(sa::SFX_ERROR);
            ui::ShowHelp("Нет патронов!", "Out of ammo!");
            return;
        }
    }

    wstore::Store().EquipWeaponPreservingAmmo(ped, chosen, 0, true);
    wmods::ForceRefresh(false);
    if (playSound) sa::PlayFrontendSound(sa::SFX_SELECT);
}

std::string BuildAttachmentSummary(uint32_t weaponId) {
    const auto* L = wstore::Store().Find(weaponId);
    if (!L || !L->HasAnyMod()) return "";
    std::string out;
    auto add = [&](const char* rus, const char* eng) {
        if (!out.empty()) out += " ";
        out += ui::Loc(rus, eng);
    };
    if (L->muzzle == 1)      add("Глуш.",   "Supp.");
    else if (L->muzzle == 2) add("Комп.",   "Comp.");
    if (L->mag == 1)         add("Магазин", "Ext.");
    else if (L->mag == 2)    add("Барабан", "Drum");
    if (L->scope == 1)       add("Прицел",  "Reflex");
    else if (L->scope == 2)  add("Оптика",  "Scope");
    if (L->grip == 1)        add("Рукоять", "Grip");
    if (L->barrel == 1)      add("Ствол",   "Barrel");
    if (L->laser != 0)       add("ЛЦУ",     "Laser");
    return out;
}

} // namespace

void InstallHooks() {
    g_origGetDisplayVitalStats = reinterpret_cast<FnGetDisplayVitalStats>(
        mem::HookCall(0x0058FC24, reinterpret_cast<uintptr_t>(&HookedGetDisplayVitalStats)));
    modlog::Info("[Wheel] Hooked CHud::Draw -> CPad::GetDisplayVitalStats (0x0058FC24) to replace vanilla TAB stats box.");

    // Hook CGame::Process -> CPickups::Update (0x00458DE0) directly!
    // Runs right before vanilla pickup evaluation every frame -> 100% instant pickup with ZERO TAB prompt!
    uintptr_t callSite = mem::FindCallTo(0x0053BEE0, 0x0053C380, 0x00458DE0);
    if (callSite != 0) {
        g_origPickupsUpdate = reinterpret_cast<FnPickupsUpdate>(
            mem::HookCall(callSite, reinterpret_cast<uintptr_t>(&HookedPickupsUpdate)));
        modlog::Info("[Wheel] Hooked CGame::Process -> CPickups::Update at 0x%08X (orig=0x%08X).",
                     static_cast<unsigned>(callSite),
                     static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_origPickupsUpdate)));
    } else {
        modlog::Info("[Wheel] WARNING: CPickups::Update call not found in CGame::Process -> using PostScripts fallback.");
    }
}

void PreScriptsTick() {
    sa::CPed* ped = sa::FindPlayerPed(0);
    const uint8_t trigMode = wcfg::Get().wheelTriggerMode;
    if (!wcfg::Get().enableWeaponWheel || trigMode == 3) {
        g_mode              = WheelMode::Closed;
        g_quickPendingEquip = false;
        g_tabDownSinceMs    = 0;
        return;
    }

    const bool allowTab    = (trigMode == 0 || trigMode == 1);
    const bool allowScroll = (trigMode == 0 || trigMode == 2);

    // Priority 1: Native GTA SA story phone calls ALWAYS win over Weapon Wheel TAB!
    bool storyPhone = sa::IsStoryPhoneRinging() || modbus::IsStoryPhoneBlocking();
    if (storyPhone) {
        g_mode              = WheelMode::Closed;
        g_quickPendingEquip = false;
        g_tabDownSinceMs    = 0;
        return;
    }

    bool canOpen = (sa::GetGameState() == 9) &&
                   !sa::IsPauseMenuActive() &&
                   !sa::IsCutsceneRunning() &&
                   !integrations::sacoop::IsOverlayActive() &&
                   !ammu::IsShopActive() &&
                   !modbus::IsAnyModalMenuOpen("weapons") &&
                   (sa::GetNumMenusInUse() == 0) &&
                   sa::IsPedValid(ped) &&
                   ped->GetHealth() > 0.0f &&
                   !ped->IsInVehicle();

    if (!canOpen) {
        g_mode              = WheelMode::Closed;
        g_quickPendingEquip = false;
        g_tabDownSinceMs    = 0;
        return;
    }

    auto* ms = sa::GetNewMouseState();
    auto* inApi = modbus::GetInput();
    const bool wheelUp   = ms && (ms->wheelUp != 0);
    const bool wheelDown = ms && (ms->wheelDown != 0);
    const bool tabHeld   = allowTab && ((inApi && inApi->isReady)
        ? inApi->isDown(static_cast<uint16_t>(input::GameAction::Mod_WeaponWheel))
        : ui::Keys().IsDown(wcfg::Get().wheelKey));
    const uint32_t now   = sa::GetTimeMs();
    const float stepRad  = kPi2 / static_cast<float>(kSectorCount);

    // 1. Hold TAB (>= 140ms) -> 9-sector radial wheel + bottom-left CJ StatsCard + bottom-right Weapon StatsCard!
    if (tabHeld) {
        uint32_t tickNow = GetTickCount();
        if (g_tabDownSinceMs == 0) {
            g_tabDownSinceMs = tickNow;
        }
        if (g_mode != WheelMode::HoldTab && (tickNow - g_tabDownSinceMs) < 140) {
            return;
        }

        if (g_mode != WheelMode::HoldTab) {
            if (g_mode == WheelMode::Closed) {
                PopulateWheelFromArsenal(ped);
            }
            g_mode = WheelMode::HoldTab;
            g_quickPendingEquip = false;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        }

        float dx = ms ? ms->X : 0.0f;
        float dy = ms ? -ms->Y : 0.0f;
        bool movedPointer = false;
        if (const auto* gp = modbus::GetGamepad(); gp && gp->connected &&
            (std::fabs(gp->rightX) > 0.25f || std::fabs(gp->rightY) > 0.25f))
        {
            g_cursorVecX = gp->rightX * 48.0f;
            g_cursorVecY = -gp->rightY * 48.0f;
            movedPointer = true;
        } else if (std::fabs(dx) > 0.25f || std::fabs(dy) > 0.25f) {
            g_cursorVecX += dx * 1.35f;
            g_cursorVecY += dy * 1.35f;
            movedPointer = true;
        }

        if (movedPointer) {
            float len = std::sqrt(g_cursorVecX * g_cursorVecX + g_cursorVecY * g_cursorVecY);
            if (len > 60.0f) {
                g_cursorVecX = (g_cursorVecX / len) * 60.0f;
                g_cursorVecY = (g_cursorVecY / len) * 60.0f;
            }
            if (len >= 12.0f) {
                float ang = std::atan2(g_cursorVecY, g_cursorVecX) + kPi * 0.5f + (stepRad * 0.5f);
                while (ang < 0.0f)  ang += kPi2;
                while (ang >= kPi2) ang -= kPi2;
                int sec = static_cast<int>(ang / stepRad) % kSectorCount;
                if (sec != g_hoveredSector) {
                    g_hoveredSector = sec;
                    sa::PlayFrontendSound(sa::SFX_SCROLL);
                }
            }
        }

        const auto& k = ui::Keys();
        if (wheelUp || k.JustPressed('E') || k.JustPressed(VK_RIGHT)) {
            CycleSectorWeapon(g_hoveredSector, +1);
        } else if (wheelDown || k.JustPressed('Q') || k.JustPressed(VK_LEFT)) {
            CycleSectorWeapon(g_hoveredSector, -1);
        }

        for (int d = 0; d < kSectorCount && d < 9; ++d) {
            if (k.JustPressed('1' + d)) {
                if (g_hoveredSector == d) CycleSectorWeapon(d, +1);
                else {
                    g_hoveredSector = d;
                    float mid = -kPi * 0.5f + static_cast<float>(d) * stepRad;
                    g_cursorVecX = std::cos(mid) * 40.0f;
                    g_cursorVecY = std::sin(mid) * 40.0f;
                    sa::PlayFrontendSound(sa::SFX_SCROLL);
                }
            }
        }
        if (k.Repeated(VK_UP) || k.Repeated('W')) {
            g_hoveredSector = (g_hoveredSector + kSectorCount - 1) % kSectorCount;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (k.Repeated(VK_DOWN) || k.Repeated('S')) {
            g_hoveredSector = (g_hoveredSector + 1) % kSectorCount;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        }

        sa::ClearPadWheelInputs();
        return;
    }

    g_tabDownSinceMs = 0;

    if (g_mode == WheelMode::HoldTab) {
        CommitWheelSelection(true);
        g_mode = WheelMode::Closed;
        return;
    }

    // 2. Quick Mouse Wheel Scroll -> opens compact wheel & steps through ALL owned weapons (if Scroll mode enabled!)
    if (allowScroll && (wheelUp || wheelDown) && !sa::camera::IsSniperOrRocketCam()) {
        if (g_mode == WheelMode::Closed) {
            PopulateWheelFromArsenal(ped);
        }
        g_mode = WheelMode::QuickScroll;
        StepAllOwnedWeapons(wheelUp ? +1 : -1);
        g_quickEquipAtMs    = now + 240;
        g_quickCloseAtMs    = now + 1200;
        g_quickPendingEquip = true;

        if (ms) {
            ms->wheelUp   = 0;
            ms->wheelDown = 0;
        }
        uint8_t* pad  = sa::GetPad0();
        *reinterpret_cast<int16_t*>(pad + 0x0A) = 0;
        *reinterpret_cast<int16_t*>(pad + 0x0E) = 0;
        return;
    }

    if (g_mode == WheelMode::QuickScroll) {
        const bool mouseClick = ms && (ms->lmb || ms->rmb);
        if (g_quickPendingEquip && (now >= g_quickEquipAtMs || mouseClick)) {
            CommitWheelSelection(false);
            g_quickPendingEquip = false;
            if (mouseClick) {
                g_mode = WheelMode::Closed;
                return;
            }
        }
        if (now >= g_quickCloseAtMs) {
            g_mode = WheelMode::Closed;
        }
    }
}

void PostScriptsTick() {
    if (sa::GetGameState() != 9 || sa::IsPauseMenuActive()) return;
    wdata::EnsureAddonWeaponsDiscovered();

    // Fallback if CPickups::Update call site wasn't hooked (e.g. exotic third-party hook)
    if (!g_origPickupsUpdate) {
        int dummyMask[1];
        int dummyCnt = 0;
        ProcessWeaponPickupsPreVanilla(dummyMask, dummyCnt, 0);
    }

    sa::CPed* ped = sa::FindPlayerPed(0);
    if (sa::IsPedValid(ped)) {
        uint8_t pstate = sa::GetPlayerState(0);
        if (pstate == 1 || pstate == 2 || ped->GetHealth() <= 0.0f) {
            g_wasWastedOrBusted = true;
        } else if (g_wasWastedOrBusted && pstate == 0 && ped->GetHealth() > 0.0f) {
            uint32_t liveAmmo = 0;
            const sa::CWeapon* w = ped->Weapons();
            for (int s = 2; s <= 9; ++s) {
                liveAmmo += w[s].m_nTotalAmmo;
            }
            if (liveAmmo == 0) {
                wstore::Store().ClearAllStoredAmmo();
                wstore::Store().SaveToDisk();
                modlog::Info("[Wheel] Respawned after Wasted/Busted (weapons stripped) -> cleared stored ammo.");
            }
            g_wasWastedOrBusted = false;
        }
    }

    uint32_t now = sa::GetTimeMs();
    if (g_lastSyncMs == 0 || (now - g_lastSyncMs >= 50)) {
        g_lastSyncMs = (now != 0) ? now : 1;
        if (wstore::Store().SyncFromPlayerInventory(ped)) {
            wstore::Store().SaveToDisk();
        }
    }
    if (g_mode != WheelMode::Closed) {
        EnsureOwnedIconsLoaded();
    }
}

void Render2D() {
    if (g_mode == WheelMode::Closed || sa::IsPauseMenuActive()) return;

    const sa::CPed* ped = sa::FindPlayerPed(0);
    uint32_t liveWeaponId = 0;
    if (sa::IsPedValid(ped)) {
        if (const auto* aw = ped->GetActiveWeapon()) liveWeaponId = aw->m_nType;
    }

    // Populate dumb ui::RadialWheel component with 9 sectors (including Special & Gear!)
    ui::RadialWheel wheelUi;
    wheelUi.SetSectorCount(kSectorCount).SetHovered(g_hoveredSector);

    for (int i = 0; i < kSectorCount; ++i) {
        const auto& sr = g_sectors[i];
        ui::WheelSectorProps props{};
        props.hasItems = !sr.owned.empty();
        if (props.hasItems) {
            for (const auto* d : sr.owned) {
                if (d->id == liveWeaponId) { props.isActive = true; break; }
            }
            int idx = std::clamp(sr.selectedIdx, 0, static_cast<int>(sr.owned.size()) - 1);
            const wdata::WeaponDef* def = sr.owned[idx];
            props.iconTex       = sa::rw::GetWeaponIconTexture(def->modelId);
            props.fallbackLabel = ui::Loc(def->nameRus.c_str(), def->nameEng.c_str());
            props.subIndex      = idx;
            props.subCount      = static_cast<int>(sr.owned.size());
            if (def->usesAmmo) {
                int ammo = wstore::Store().GetWeaponAmmo(ped, def);
                char abuf[20];
                std::snprintf(abuf, sizeof(abuf), "%d", ammo);
                props.subLabel      = abuf;
                props.subLabelColor = (ammo > 0) ? ui::ColorNormal() : ui::ColorDanger();
            }
        }
        wheelUi.SetSector(i, props);
    }

    const auto& hov = g_sectors[g_hoveredSector];
    const wdata::WeaponDef* hovDef = hov.owned.empty()
        ? nullptr
        : hov.owned[std::clamp(hov.selectedIdx, 0, static_cast<int>(hov.owned.size()) - 1)];

    if (hovDef) {
        std::string ammoStr;
        sa::CRGBA subCol = ui::ColorNormal();
        if (hovDef->usesAmmo) {
            int ammo = wstore::Store().GetWeaponAmmo(ped, hovDef);
            char abuf[20];
            std::snprintf(abuf, sizeof(abuf), "%d", ammo);
            ammoStr = abuf;
            if (ammo <= 0) subCol = ui::ColorDanger();
        }
        wheelUi.SetCenter(ui::Loc(hovDef->nameRus.c_str(), hovDef->nameEng.c_str()), ammoStr, subCol);
    } else {
        wheelUi.SetCenter("", "");
    }

    wheelUi.Render();

    // Bottom-Left Character StatsCard (replaces vanilla TAB stats box cleanly while holding TAB)
    if (g_mode == WheelMode::HoldTab && sa::IsPedValid(ped)) {
        auto statPct = [](uint16_t sid) -> int {
            return std::clamp(static_cast<int>(std::round(sa::stats::Get(sid) * 0.1f)), 0, 100);
        };
        int maxHp   = std::max(100, static_cast<int>(std::round(ped->GetMaxHealth())));
        int hp      = std::clamp(static_cast<int>(std::round(ped->GetHealth())), 0, maxHp);
        int armor   = std::clamp(static_cast<int>(std::round(ped->GetArmor())), 0, 100);
        int respect = statPct(sa::stats::STAT_RESPECT);
        int stamina = statPct(sa::stats::STAT_STAMINA);
        int muscle  = statPct(sa::stats::STAT_MUSCLE);
        int fat     = statPct(sa::stats::STAT_FAT);

        ui::StatsCard cjCard;
        cjCard.SetTitle(ui::Loc("КАРЛ ДЖОНСОН", "CARL JOHNSON"), ui::Loc("СТАТУС", "STATS"))
              .SetAnchor(false, 152.0f, 18.0f, 18.0f)
              .AddBar(ui::Loc("Здоровье",     "Health"),  hp,      hp,      maxHp, "")
              .AddBar(ui::Loc("Броня",        "Armor"),   armor,   armor,   100,   "%")
              .AddBar(ui::Loc("Авторитет",    "Respect"), respect, respect, 100,   "%")
              .AddBar(ui::Loc("Выносливость", "Stamina"), stamina, stamina, 100,   "%")
              .AddBar(ui::Loc("Мускулатура",  "Muscle"),  muscle,  muscle,  100,   "%")
              .AddBar(ui::Loc("Жир",          "Fat"),     fat,     fat,     100,   "%");
        cjCard.Render();
    }

    // Bottom-Right Weapon StatsCard while holding TAB on any weapon that uses ammo
    if (g_mode == WheelMode::HoldTab && hovDef && hovDef->usesAmmo) {
        const auto* L = wstore::Store().Find(hovDef->id);
        wdata::WeaponLoadout curL = L ? *L : wdata::WeaponLoadout{};
        auto st = wmods::ComputeStats(hovDef->id, curL);
        wui::RenderWeaponStatsCard(hovDef, st, st, BuildAttachmentSummary(hovDef->id), 156.0f, 18.0f, 18.0f);
    }
}

bool IsWheelOpen()     { return g_mode != WheelMode::Closed; }
bool IsHoldWheelOpen() { return g_mode == WheelMode::HoldTab; }

void Reset() {
    g_mode              = WheelMode::Closed;
    g_quickPendingEquip = false;
    g_tabDownSinceMs    = 0;
    g_lastSyncMs        = 0;
    g_wasWastedOrBusted = false;
}

} // namespace wheel
