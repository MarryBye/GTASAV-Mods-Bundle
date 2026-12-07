#pragma once
#include <cstdint>
#include <windows.h>

// ============================================================================
// Standalone Integration Module: SilentPatch / ModelExtras / Limit Adjusters /
// Proper Vehicle Damage / Proper Shaders Runtime Compatibility
//
// Reads potentially relocated game tables (CModelInfo::ms_modelInfoPtrs,
// mod_HandlingManager, CWeaponInfo) dynamically from gta_sa.exe code references
// so Open Limit Adjuster, Fastman92 Limit Adjuster (FLA), ModelExtras, and
// custom carpacks/weaponpacks work seamlessly without hardcoded vanilla bounds.
// ============================================================================
namespace integrations::limits {

constexpr uint8_t MODEL_INFO_ATOMIC  = 1;
constexpr uint8_t MODEL_INFO_TIME    = 3;
constexpr uint8_t MODEL_INFO_WEAPON  = 4;
constexpr uint8_t MODEL_INFO_CLUMP   = 5;
constexpr uint8_t MODEL_INFO_VEHICLE = 6;
constexpr uint8_t MODEL_INFO_PED     = 7;
constexpr uint8_t MODEL_INFO_LOD     = 8;

inline bool IsSilentPatchLoaded() {
    static int s_state = -1;
    if (s_state < 0) {
        s_state = (GetModuleHandleA("SilentPatchSA.asi") != nullptr ||
                   GetModuleHandleA("SilentPatch.asi") != nullptr) ? 1 : 0;
    }
    return s_state == 1;
}

inline bool IsProperVehicleDamageLoaded() {
    static int s_state = -1;
    if (s_state < 0) {
        s_state = (GetModuleHandleA("Proper Vehicle Damage.asi") != nullptr ||
                   GetModuleHandleA("ProperVehicleDamage.asi") != nullptr) ? 1 : 0;
    }
    return s_state == 1;
}

inline bool IsProperShadersLoaded() {
    static int s_state = -1;
    if (s_state < 0) {
        s_state = (GetModuleHandleA("Proper Shaders.asi") != nullptr ||
                   GetModuleHandleA("ProperShaders.asi") != nullptr) ? 1 : 0;
    }
    return s_state == 1;
}

inline bool IsModelExtrasLoaded() {
    static int s_state = -1;
    if (s_state < 0) {
        s_state = (GetModuleHandleA("ModelExtras.asi") != nullptr ||
                   GetModuleHandleA("VehFuncs.asi") != nullptr) ? 1 : 0;
    }
    return s_state == 1;
}

inline bool IsFastman92Loaded() {
    static int s_state = -1;
    if (s_state < 0) {
        s_state = (GetModuleHandleA("$fastman92limitAdjuster.asi") != nullptr ||
                   GetModuleHandleA("fastman92limitAdjuster.asi") != nullptr) ? 1 : 0;
    }
    return s_state == 1;
}

// Reads CModelInfo::ms_modelInfoPtrs dynamically (supports OLA / FLA / ModelExtras relocation).
// Verified at 0x006B0B22: mov eax, ds:ms_modelInfoPtrs[eax*4] (pointer stored at 0x006B0B25).
inline void** GetModelInfoPtrs() {
    static void** s_table = nullptr;
    if (!s_table) {
        uintptr_t p = *reinterpret_cast<const uintptr_t*>(0x006B0B22 + 3);
        s_table = (p >= 0x00400000) ? reinterpret_cast<void**>(p)
                                    : reinterpret_cast<void**>(0x00A9B0C8);
    }
    return s_table;
}

inline int32_t GetModelInfoMaxId() {
    static int32_t s_maxId = 0;
    if (s_maxId == 0) {
        uintptr_t cur = reinterpret_cast<uintptr_t>(GetModelInfoPtrs());
        // If a Limit Adjuster relocated ms_modelInfoPtrs above vanilla 0x00A9B0C8, allow expanded IDs.
        s_maxId = (cur != 0x00A9B0C8) ? 65535 : 20000;
    }
    return s_maxId;
}

inline void* GetModelInfo(int32_t modelId) {
    if (modelId < 0 || modelId >= GetModelInfoMaxId()) return nullptr;
    void** tbl = GetModelInfoPtrs();
    if (!tbl) return nullptr;
    void* mi = tbl[modelId];
    if (reinterpret_cast<uintptr_t>(mi) < 0x10000u) return nullptr;
    return mi;
}

// Reads CBaseModelInfo::GetModelType() via vtable[4] (verified SA 1.0 US: 4=WEAPON, 6=VEHICLE).
inline uint8_t GetModelInfoType(void* mi) {
    if (reinterpret_cast<uintptr_t>(mi) < 0x10000u) return 0;
    void** vtbl = *reinterpret_cast<void***>(mi);
    if (reinterpret_cast<uintptr_t>(vtbl) < 0x10000u) return 0;
    void* fn = vtbl[4];
    if (reinterpret_cast<uintptr_t>(fn) < 0x10000u) return 0;
    using FnGetType = uint8_t(__thiscall*)(void*);
    return reinterpret_cast<FnGetType>(fn)(mi);
}

// Returns true for BOTH vanilla (400..611) AND any FLA/OLA/ModLoader addon vehicle model ID!
inline bool IsValidVehicleModel(int32_t modelId) {
    if (modelId < 400 || modelId >= GetModelInfoMaxId()) return false;
    void* mi = GetModelInfo(modelId);
    if (!mi) return false;
    return GetModelInfoType(mi) == MODEL_INFO_VEHICLE;
}

// Returns true for BOTH vanilla AND any FLA/OLA/ModLoader addon weapon model ID!
inline bool IsValidWeaponModel(int32_t modelId) {
    if (modelId <= 0 || modelId >= GetModelInfoMaxId()) return false;
    void* mi = GetModelInfo(modelId);
    if (!mi) return false;
    return GetModelInfoType(mi) == MODEL_INFO_WEAPON;
}

// Returns CWeaponModelInfo::m_weaponInfo (eWeaponType @ +0x24) for a verified weapon model, or 0.
inline uint32_t GetWeaponTypeFromModelInfo(int32_t modelId) {
    if (!IsValidWeaponModel(modelId)) return 0;
    void* mi = GetModelInfo(modelId);
    if (!mi) return 0;
    return *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(mi) + 0x24);
}

// Detects whether CWeaponInfo::aWeaponInfo was genuinely relocated/extended by FLA or a Weapon Limit Adjuster.
// Vanilla 1.0 US stores aWeaponInfo[0] at exact fixed address 0x00C8AAB8 (80 entries: 0..46 Std + 47..79 Poor/Hitman/Cop!).
inline bool IsWeaponInfoTableExtended() {
    static int s_ext = -1;
    if (s_ext < 0) {
        using FnGetWI = void* (__cdecl*)(uint32_t, int8_t);
        void* w0 = reinterpret_cast<FnGetWI>(0x00743C60)(0, 1);
        s_ext = (w0 != nullptr && reinterpret_cast<uintptr_t>(w0) != 0x00C8AAB8u) ? 1 : 0;
    }
    return s_ext == 1;
}

// Maximum safe weapon ID to probe in CWeaponInfo::GetWeaponInfo (46 in vanilla, up to 255 ONLY when FLA relocated the table).
inline uint32_t GetMaxWeaponTypeId() {
    return IsWeaponInfoTableExtended() ? 255u : 46u;
}

// Reads mod_HandlingManager base pointer dynamically (supports Limit Adjuster handling relocation).
// Verified at 0x006B0BA2: lea ecx, gHandlingDataMgr (pointer stored at 0x006B0BA4).
inline uint8_t* GetHandlingDataMgrBase() {
    static uint8_t* s_mgr = nullptr;
    if (!s_mgr) {
        uintptr_t p = *reinterpret_cast<const uintptr_t*>(0x006B0BA2 + 2);
        s_mgr = (p >= 0x00400000) ? reinterpret_cast<uint8_t*>(p)
                                  : reinterpret_cast<uint8_t*>(0x00C2B9DC);
    }
    return s_mgr;
}

} // namespace integrations::limits
