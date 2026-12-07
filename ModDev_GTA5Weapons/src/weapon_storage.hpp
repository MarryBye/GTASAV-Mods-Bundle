#pragma once
#include <algorithm>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>
#include "common_utils.hpp"
#include "integrations/limit_adjusters.hpp"
#include "integrations/sacoop.hpp"
#include "log.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"
#include "weapon_config.hpp"
#include "weapon_data.hpp"

namespace wstore {

struct PickupCollectResult {
    bool collected     = false;
    bool newlyAcquired = false;
    int  addedAmmo     = 0;
};

class ArsenalStore {
public:
    void SetSlotAndLoad(int slot) {
        m_slot = slot;
        LoadFromDisk();
    }

    // Starts a completely fresh empty arsenal (used on Singleplayer New Game so old slot-0 gear NEVER leaks!)
    void StartFreshNewGame() {
        m_slot = 0;
        m_loadouts.clear();
        for (int c = 0; c < wdata::kWheelCategoryCount; ++c) m_preferredWeapon[c] = 0;
        for (int s = 0; s < 13; ++s) {
            m_lastLiveSlotType[s] = 0;
            m_lastLiveSlotAmmo[s] = 0;
            m_sharedSlotAmmo[s]   = 0;
        }
        modlog::Info("[WStore] Started fresh New Game -> cleared weapon arsenal.");
    }

    // Zeroes stored ammo for ALL weapons when CJ dies/gets busted and GTA SA strips his inventory,
    // while keeping L.owned = true so purchased weapons stay in the wheel!
    void ClearAllStoredAmmo() {
        for (auto& kv : m_loadouts) {
            kv.second.storedAmmo = 0;
        }
        for (int s = 0; s < 13; ++s) {
            m_lastLiveSlotType[s] = 0;
            m_lastLiveSlotAmmo[s] = 0;
            m_sharedSlotAmmo[s]   = 0;
        }
    }

    void SaveToSlot(int slot) {
        if (slot >= 0 && slot <= 8) m_slot = slot;
        SaveToDisk(true);
    }

    int GetSlot() const { return m_slot; }

    wdata::WeaponLoadout& Get(uint32_t weaponId) {
        return m_loadouts[weaponId];
    }

    const wdata::WeaponLoadout* Find(uint32_t weaponId) const {
        auto it = m_loadouts.find(weaponId);
        return (it != m_loadouts.end()) ? &it->second : nullptr;
    }

    uint32_t GetPreferredWeapon(wdata::WeaponCategory cat) const {
        int idx = static_cast<int>(cat);
        if (idx >= 0 && idx < wdata::kWheelCategoryCount) return m_preferredWeapon[idx];
        return 0;
    }

    void SetPreferredWeapon(wdata::WeaponCategory cat, uint32_t weaponId) {
        int idx = static_cast<int>(cat);
        if (idx >= 0 && idx < wdata::kWheelCategoryCount) m_preferredWeapon[idx] = weaponId;
    }

    void SaveToDisk(bool explicitGameSave = false) const {
        if (!explicitGameSave && !integrations::sacoop::IsCoopClient()) return;
        std::string path = BuildFilePath(m_slot);
        if (path.empty()) return;
        FILE* f = std::fopen(path.c_str(), "w");
        if (!f) {
            modlog::Info("[WStore] Failed to write %s", path.c_str());
            return;
        }
        std::fprintf(f, "; GTA5AmmuNation Weapon Loadouts & Multi-Weapon Arsenal (Slot %d)\n", m_slot);
        std::fprintf(f, "[WheelPreferred]\n");
        for (int c = 0; c < wdata::kWheelCategoryCount; ++c) {
            std::fprintf(f, "Cat_%d=%u\n", c, m_preferredWeapon[c]);
        }
        std::fprintf(f, "\n");

        // Persist EVERY owned/modded weapon (vanilla 1..46 AND any addon weapon IDs!)
        for (const auto& kv : m_loadouts) {
            uint32_t id = kv.first;
            if (id == 0) continue;
            const auto& L = kv.second;
            if (!L.owned && !L.HasAnyMod() && L.storedAmmo <= 0) continue;
            std::fprintf(f, "[Weapon_%u]\n", id);
            std::fprintf(f, "Owned=%d\n", L.owned ? 1 : 0);
            std::fprintf(f, "Muzzle=%u\n", L.muzzle);
            std::fprintf(f, "Mag=%u\n", L.mag);
            std::fprintf(f, "Scope=%u\n", L.scope);
            std::fprintf(f, "Grip=%u\n", L.grip);
            std::fprintf(f, "Barrel=%u\n", L.barrel);
            std::fprintf(f, "Laser=%u\n", L.laser);
            std::fprintf(f, "OwnedMuzzle=%u\n", L.ownedMuzzleMask);
            std::fprintf(f, "OwnedMag=%u\n", L.ownedMagMask);
            std::fprintf(f, "OwnedScope=%u\n", L.ownedScopeMask);
            std::fprintf(f, "OwnedGrip=%u\n", L.ownedGripMask);
            std::fprintf(f, "OwnedBarrel=%u\n", L.ownedBarrelMask);
            std::fprintf(f, "OwnedLaser=%u\n", L.ownedLaserMask);
            std::fprintf(f, "StoredAmmo=%d\n\n", L.storedAmmo);
        }
        std::fclose(f);
        modlog::Info("[WStore] Saved weapon arsenal to %s", path.c_str());
    }

    void LoadFromDisk() {
        m_loadouts.clear();
        for (int c = 0; c < wdata::kWheelCategoryCount; ++c) m_preferredWeapon[c] = 0;
        for (int s = 0; s < 13; ++s) {
            m_lastLiveSlotType[s] = 0;
            m_lastLiveSlotAmmo[s] = 0;
            m_sharedSlotAmmo[s]   = 0;
        }

        std::string path = BuildFilePath(m_slot, true);
        if (path.empty() || GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
            modlog::Info("[WStore] No saved weapons yet (slot %d) -> starting clean.", m_slot);
            return;
        }
        const char* p = path.c_str();
        for (int c = 0; c < wdata::kWheelCategoryCount; ++c) {
            char key[24];
            std::snprintf(key, sizeof(key), "Cat_%d", c);
            m_preferredWeapon[c] = static_cast<uint32_t>(common::IniReadInt(p, "WheelPreferred", key, 0));
        }

        int loaded = 0;
        for (const auto& def : wdata::AllWeapons()) {
            uint32_t id = def.id;
            if (id == 0) continue;
            char sec[32];
            std::snprintf(sec, sizeof(sec), "Weapon_%u", id);
            int owned = common::IniReadInt(p, sec, "Owned", -1);
            if (owned < 0) continue;

            wdata::WeaponLoadout L;
            L.owned           = (owned != 0);
            L.muzzle          = static_cast<uint8_t>(common::IniReadInt(p, sec, "Muzzle", 0));
            L.mag             = static_cast<uint8_t>(common::IniReadInt(p, sec, "Mag",    0));
            L.scope           = static_cast<uint8_t>(common::IniReadInt(p, sec, "Scope",  0));
            L.grip            = static_cast<uint8_t>(common::IniReadInt(p, sec, "Grip",   0));
            L.barrel          = static_cast<uint8_t>(common::IniReadInt(p, sec, "Barrel", 0));
            L.laser           = static_cast<uint8_t>(common::IniReadInt(p, sec, "Laser",  0));
            L.ownedMuzzleMask = static_cast<uint8_t>(common::IniReadInt(p, sec, "OwnedMuzzle", 1) | 1 | (1u << L.muzzle));
            L.ownedMagMask    = static_cast<uint8_t>(common::IniReadInt(p, sec, "OwnedMag",    1) | 1 | (1u << L.mag));
            L.ownedScopeMask  = static_cast<uint8_t>(common::IniReadInt(p, sec, "OwnedScope",  1) | 1 | (1u << L.scope));
            L.ownedGripMask   = static_cast<uint8_t>(common::IniReadInt(p, sec, "OwnedGrip",   1) | 1 | (1u << L.grip));
            L.ownedBarrelMask = static_cast<uint8_t>(common::IniReadInt(p, sec, "OwnedBarrel", 1) | 1 | (1u << L.barrel));
            L.ownedLaserMask  = static_cast<uint8_t>(common::IniReadInt(p, sec, "OwnedLaser",  1) | 1 | (1u << L.laser));
            L.storedAmmo      = common::IniReadInt(p, sec, "StoredAmmo", 0);
            m_loadouts[id] = wdata::SanitizeLoadout(id, L);
            ++loaded;
        }
        modlog::Info("[WStore] Loaded %d weapons from %s", loaded, path.c_str());
    }

    // Continuously tracks any weapons CJ holds or receives via scripts/cheats across all 13 GTA slots!
    // Preserves previous weapon + individual ammo if an external script ever overwrites a slot!
    bool SyncFromPlayerInventory(const sa::CPed* ped) {
        if (!sa::IsPedValid(ped)) return false;
        wdata::EnsureAddonWeaponsDiscovered();

        bool discoveredNew = false;
        const sa::CWeapon* w = ped->Weapons();
        for (int s = 0; s < 13; ++s) {
            const uint32_t wid     = w[s].m_nType;
            const int      curAmmo = static_cast<int>(w[s].m_nTotalAmmo);
            const uint32_t prevWid = m_lastLiveSlotType[s];
            const int      prevA   = m_lastLiveSlotAmmo[s];

            if (wid == 0 && prevWid != 0) {
                const auto* prevDef = wdata::FindDef(prevWid);
                if (prevDef && prevDef->usesAmmo) {
                    if (prevDef->sharesSlotAmmo) {
                        m_sharedSlotAmmo[s] = 0;
                    } else {
                        auto it = m_loadouts.find(prevWid);
                        if (it != m_loadouts.end()) it->second.storedAmmo = 0;
                    }
                }
            } else if (wid != 0 && prevWid != 0 && wid != prevWid) {
                // External script or cheat replaced the occupant of slot s -> preserve prevWid cleanly!
                const auto* prevDef = wdata::ResolveDef(prevWid);
                if (prevDef) {
                    auto& prevL = m_loadouts[prevWid];
                    prevL.owned = true;
                    if (prevDef->usesAmmo && !prevDef->sharesSlotAmmo) {
                        prevL.storedAmmo = std::max(0, prevA);
                    }
                }
            }

            m_lastLiveSlotType[s] = wid;
            m_lastLiveSlotAmmo[s] = curAmmo;

            if (wid == 0) continue;
            const auto* def = wdata::ResolveDef(wid);
            if (!def) continue;

            auto& L = m_loadouts[wid];
            if (!L.owned) {
                L.owned = true;
                discoveredNew = true;
            }
            if (def->usesAmmo) {
                if (def->sharesSlotAmmo) {
                    m_sharedSlotAmmo[s] = std::max(0, curAmmo);
                } else {
                    L.storedAmmo = std::max(0, curAmmo);
                }
            }
        }
        return discoveredNew;
    }

    bool PlayerHasWeaponOrOwned(const sa::CPed* ped, uint32_t weaponId) const {
        if (weaponId == 0) return true; // Fists always owned!
        if (sa::IsPedValid(ped)) {
            const sa::CWeapon* w = ped->Weapons();
            for (int s = 0; s < 13; ++s) {
                if (w[s].m_nType == weaponId) {
                    const auto* def = wdata::FindDef(weaponId);
                    if ((def && !def->usesAmmo) || w[s].m_nTotalAmmo > 0) return true;
                }
            }
        }
        auto it = m_loadouts.find(weaponId);
        return (it != m_loadouts.end()) && it->second.owned;
    }

    // Returns effective ammo for a weapon:
    //  - Shared slot ammo for firearms (slots 2..6)
    //  - Strictly INDIVIDUAL stored/live ammo for Heavy (slot 7), Thrown (slot 8), Spraycan/Extinguisher/Camera (slot 9)!
    int GetWeaponAmmo(const sa::CPed* ped, const wdata::WeaponDef* def) const {
        if (!def || !def->usesAmmo) return 0;
        if (!sa::IsPedValid(ped)) return 0;
        if (def->gtaSlot >= 13) return 0;

        const sa::CWeapon& slotW = ped->Weapons()[def->gtaSlot];
        if (def->sharesSlotAmmo) {
            if (slotW.m_nType != 0) {
                return static_cast<int>(slotW.m_nTotalAmmo);
            }
            return std::max(0, m_sharedSlotAmmo[def->gtaSlot]);
        }
        // Individual weapon ammo (Heavy / Thrown / Spraycan / Fire Extinguisher / Camera)
        if (slotW.m_nType == def->id) {
            return static_cast<int>(slotW.m_nTotalAmmo);
        }
        auto it = m_loadouts.find(def->id);
        return (it != m_loadouts.end()) ? std::max(0, it->second.storedAmmo) : 0;
    }

    // Returns all owned weapons in a wheel category (Unarmed always first in Melee)
    std::vector<const wdata::WeaponDef*> GetOwnedInCategory(const sa::CPed* ped, wdata::WeaponCategory cat) const {
        std::vector<const wdata::WeaponDef*> list;
        for (const auto& d : wdata::AllWeapons()) {
            if (d.category != cat) continue;
            if (PlayerHasWeaponOrOwned(ped, d.id)) {
                list.push_back(&d);
            }
        }
        return list;
    }

    // Collects a ground weapon pickup into the multi-weapon arsenal WITHOUT ever replacing CJ's held weapon!
    PickupCollectResult AddWeaponFromPickup(sa::CPed* ped, const wdata::WeaponDef* def, int rawPickupAmmo) {
        PickupCollectResult res{};
        if (!sa::IsPedValid(ped) || !def || def->id == 0 || def->gtaSlot >= 13) return res;
        int32_t pedH = sa::GetPedHandle(ped);
        if (pedH <= 0) return res;

        const bool alreadyOwned = PlayerHasWeaponOrOwned(ped, def->id);
        const sa::CWeapon& slotW = ped->Weapons()[def->gtaSlot];
        const int pickupAmmo = (rawPickupAmmo > 0) ? rawPickupAmmo : std::max(1, def->initAmmo);

        // 1. Melee & Non-Ammo Gear (Knuckles, Bat, Katana, Chainsaw, Dildos, Flowers, Cane, NV, Thermal, Parachute, Detonator)
        if (!def->usesAmmo) {
            if (alreadyOwned) return res;
            m_loadouts[def->id].owned = true;
            if (slotW.m_nType == 0) {
                EquipWeaponPreservingAmmo(ped, def, 0, false);
            }
            res.collected     = true;
            res.newlyAcquired = true;
            return res;
        }

        // 2. Shared-Ammo Firearms (Slots 2..6)
        if (def->sharesSlotAmmo) {
            const int curAmmo = (slotW.m_nType != 0) ? static_cast<int>(slotW.m_nTotalAmmo)
                                                     : std::max(0, m_sharedSlotAmmo[def->gtaSlot]);
            const int newAmmo = std::min(def->maxAmmo, curAmmo + pickupAmmo);
            const int added   = std::max(0, newAmmo - curAmmo);
            if (alreadyOwned && added <= 0) return res;

            m_loadouts[def->id].owned = true;
            if (slotW.m_nType == 0) {
                EquipWeaponPreservingAmmo(ped, def, pickupAmmo, false);
            } else {
                m_sharedSlotAmmo[def->gtaSlot] = newAmmo;
                if (added > 0) {
                    sa::ScriptCmd(0x017B).Int(pedH).Int(static_cast<int32_t>(slotW.m_nType)).Int(newAmmo).Run();
                    m_lastLiveSlotAmmo[def->gtaSlot] = newAmmo;
                }
            }
            res.collected     = true;
            res.newlyAcquired = !alreadyOwned;
            res.addedAmmo     = added;
            return res;
        }

        // 3. Individual-Ammo Weapons (Heavy 35..38, Thrown 16..18/39, Special 41 Spraycan / 42 Extinguisher / 43 Camera)
        auto& L = m_loadouts[def->id];
        if (slotW.m_nType == def->id) {
            const int curAmmo = static_cast<int>(slotW.m_nTotalAmmo);
            const int newAmmo = std::min(def->maxAmmo, curAmmo + pickupAmmo);
            const int added   = std::max(0, newAmmo - curAmmo);
            if (alreadyOwned && added <= 0) return res;

            L.owned      = true;
            L.storedAmmo = newAmmo;
            if (added > 0) {
                sa::ScriptCmd(0x017B).Int(pedH).Int(static_cast<int32_t>(def->id)).Int(newAmmo).Run();
                m_lastLiveSlotAmmo[def->gtaSlot] = newAmmo;
            }
            res.collected     = true;
            res.newlyAcquired = !alreadyOwned;
            res.addedAmmo     = added;
            return res;
        }

        if (slotW.m_nType == 0) {
            const int curAmmo = std::max(0, L.storedAmmo);
            const int newAmmo = std::min(def->maxAmmo, curAmmo + pickupAmmo);
            const int added   = std::max(0, newAmmo - curAmmo);
            if (alreadyOwned && added <= 0) return res;

            L.owned = true;
            EquipWeaponPreservingAmmo(ped, def, pickupAmmo, false);
            res.collected     = true;
            res.newlyAcquired = !alreadyOwned;
            res.addedAmmo     = added;
            return res;
        }

        // Different weapon currently occupies this slot -> store purely in arsenal's own individual ammo pool!
        const int curAmmo = std::max(0, L.storedAmmo);
        const int newAmmo = std::min(def->maxAmmo, curAmmo + pickupAmmo);
        const int added   = std::max(0, newAmmo - curAmmo);
        if (alreadyOwned && added <= 0) return res;

        L.owned      = true;
        L.storedAmmo = newAmmo;
        res.collected     = true;
        res.newlyAcquired = !alreadyOwned;
        res.addedAmmo     = added;
        return res;
    }

    // Swaps or gives ANY weapon (vanilla or addon!) into CJ's hands while:
    //  - Preserving shared category ammo (slots 2..6)
    //  - Saving & restoring strictly individual ammo (Heavy / Thrown / Spraycan / Extinguisher / Camera)
    //  - Cleanly tearing down any previous occupant of the same slot so GTA SA ALWAYS equips & renders the new weapon!
    void EquipWeaponPreservingAmmo(sa::CPed* ped, const wdata::WeaponDef* def, int extraAmmo = 0, bool setCurrent = true) {
        if (!sa::IsPedValid(ped) || !def || def->gtaSlot >= 13) return;
        int32_t pedH = sa::GetPedHandle(ped);
        if (pedH <= 0) return;

        // Unarmed (Fists): Fists (0) and Brass Knuckles (1) share slot 0!
        if (def->id == 0) {
            if (ped->Weapons()[0].m_nType == 1) {
                m_loadouts[1].owned = true;
                sa::ScriptCmd(0x0555).Int(pedH).Int(1).Run(); // REMOVE_WEAPON_FROM_CHAR (knuckles stay owned in wheel!)
                m_lastLiveSlotType[0] = 0;
                m_lastLiveSlotAmmo[0] = 0;
            }
            if (setCurrent) {
                sa::ScriptCmd(0x01B9).Int(pedH).Int(0).Run(); // SET_CURRENT_CHAR_WEAPON -> Bare Fists!
            }
            SetPreferredWeapon(wdata::WeaponCategory::Melee, 0);
            return;
        }

        // Snapshot current occupant of def->gtaSlot BEFORE replacing it!
        sa::CWeapon& slotW    = ped->Weapons()[def->gtaSlot];
        const uint32_t prevId = slotW.m_nType;
        const int prevAmmo    = static_cast<int>(slotW.m_nTotalAmmo);

        if (prevId != 0 && prevId != def->id) {
            const auto* prevDef = wdata::ResolveDef(prevId);
            m_loadouts[prevId].owned = true;
            if (prevDef && prevDef->usesAmmo) {
                if (prevDef->sharesSlotAmmo) {
                    m_sharedSlotAmmo[def->gtaSlot] = std::max(0, prevAmmo);
                } else {
                    m_loadouts[prevId].storedAmmo = std::max(0, prevAmmo);
                }
            }
        }

        // Compute exact target total ammo for def->id
        int targetAmmo = 1;
        if (!def->usesAmmo) {
            targetAmmo = 1;
        } else if (def->sharesSlotAmmo) {
            int baseAmmo = (prevId != 0) ? prevAmmo : std::max(0, m_sharedSlotAmmo[def->gtaSlot]);
            targetAmmo   = std::clamp(baseAmmo + extraAmmo, 0, def->maxAmmo);
            m_sharedSlotAmmo[def->gtaSlot] = targetAmmo;
        } else {
            int baseAmmo = (prevId == def->id) ? prevAmmo : std::max(0, m_loadouts[def->id].storedAmmo);
            targetAmmo   = std::clamp(baseAmmo + extraAmmo, 0, def->maxAmmo);
            m_loadouts[def->id].storedAmmo = targetAmmo;
        }

        // Stream BOTH primary and secondary weapon models (e.g. RPG + Missile, Satchel + Detonator!)
        int32_t reqM1 = def->modelId;
        int32_t reqM2 = def->modelId2;
        if (const auto* wi = sa::GetWeaponInfo(def->id, 1)) {
            if (reqM1 <= 0 && wi->m_nModelId1 > 0) reqM1 = wi->m_nModelId1;
            if (reqM2 <= 0 && wi->m_nModelId2 > 0) reqM2 = wi->m_nModelId2;
        }
        bool loadedM1 = false, loadedM2 = false;
        if (reqM1 > 0 && integrations::limits::GetModelInfo(reqM1) != nullptr) {
            sa::ScriptCmd(0x0247).Int(reqM1).Run();
            loadedM1 = true;
        }
        if (reqM2 > 0 && reqM2 != reqM1 && integrations::limits::GetModelInfo(reqM2) != nullptr) {
            sa::ScriptCmd(0x0247).Int(reqM2).Run();
            loadedM2 = true;
        }
        if (loadedM1 || loadedM2) {
            sa::ScriptCmd(0x038B).Run(); // LOAD_ALL_MODELS_NOW
        }

        const int8_t prevActiveSlot = ped->GetActiveWeaponSlot();
        if (prevId != def->id) {
            // CRITICAL FIX: When swapping to a DIFFERENT weapon in the SAME slot that CJ is currently holding
            // (e.g. Katana->Chainsaw, 9mm->Deagle, Spraycan->Camera, RPG->Minigun), cleanly switch out & remove
            // the old occupant first so CPed::SetCurrentWeapon ALWAYS loads the new weapon's clump & anim group!
            if (prevId != 0) {
                if (prevActiveSlot == static_cast<int8_t>(def->gtaSlot)) {
                    sa::ScriptCmd(0x01B9).Int(pedH).Int(0).Run();
                }
                sa::ScriptCmd(0x0555).Int(pedH).Int(static_cast<int32_t>(prevId)).Run(); // REMOVE_WEAPON_FROM_CHAR
            }
            int giveAmt = std::max(1, targetAmmo);
            sa::ScriptCmd(0x01B2).Int(pedH).Int(static_cast<int32_t>(def->id)).Int(giveAmt).Run(); // GIVE_WEAPON_TO_CHAR
            if (def->usesAmmo) {
                sa::ScriptCmd(0x017B).Int(pedH).Int(static_cast<int32_t>(def->id)).Int(targetAmmo).Run(); // SET_CHAR_AMMO
            }
        } else if (extraAmmo > 0 && def->usesAmmo) {
            sa::ScriptCmd(0x017B).Int(pedH).Int(static_cast<int32_t>(def->id)).Int(targetAmmo).Run();
        }

        m_loadouts[def->id].owned         = true;
        m_lastLiveSlotType[def->gtaSlot]  = def->id;
        m_lastLiveSlotAmmo[def->gtaSlot]  = targetAmmo;

        if (setCurrent) {
            sa::ScriptCmd(0x01B9).Int(pedH).Int(static_cast<int32_t>(def->id)).Run(); // SET_CURRENT_CHAR_WEAPON
        } else if (prevActiveSlot >= 0 && prevActiveSlot < 13 &&
                   prevActiveSlot != static_cast<int8_t>(def->gtaSlot)) {
            // Keep CJ holding whatever weapon he was already holding before silent slot fill
            uint32_t holdId = ped->Weapons()[prevActiveSlot].m_nType;
            sa::ScriptCmd(0x01B9).Int(pedH).Int(static_cast<int32_t>(holdId)).Run();
        }

        if (loadedM1) sa::ScriptCmd(0x0249).Int(reqM1).Run();
        if (loadedM2) sa::ScriptCmd(0x0249).Int(reqM2).Run();

        if (setCurrent) {
            SetPreferredWeapon(def->category, def->id);
        }
    }

private:
    static std::string BuildFilePath(int slot, bool forLoading = false) {
        const char* ov = integrations::sacoop::GetProfileOverride();
        if (forLoading) {
            return integrations::sacoop::ResolveExistingLoadPath("GTA5WeaponSaves", wcfg::Get().modDir, "weapons", slot, ov);
        }
        return integrations::sacoop::BuildSaveProfilePath("GTA5WeaponSaves", wcfg::Get().modDir, "weapons", slot, ov);
    }

    int      m_slot = 0;
    uint32_t m_preferredWeapon[wdata::kWheelCategoryCount] = {};
    uint32_t m_lastLiveSlotType[13] = {};
    int      m_lastLiveSlotAmmo[13] = {};
    int      m_sharedSlotAmmo[13]   = {};
    std::unordered_map<uint32_t, wdata::WeaponLoadout> m_loadouts;
};

inline ArsenalStore& Store() {
    static ArsenalStore st;
    return st;
}

} // namespace wstore
