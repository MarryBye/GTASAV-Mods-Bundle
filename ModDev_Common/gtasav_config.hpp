#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>
#include <windows.h>
#include "common_utils.hpp"
#include "integrations/cleo_hotreload.hpp"
#include "log.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"

// ============================================================================
// Unified GTASAV Configuration Hub, Live Module Switches & Reload Dispatcher
//
// Single source of truth for:
//  - Unified `GTASAV.ini` path (with graceful legacy `GTA5*.ini` fallback
//    when running standalone builds without `GTASAV.ini`)
//  - Master `[Modules]` live toggle flags (including `DevSandbox = 0`)
//  - Centralized `ReloadAllConfigs()` fan-out across all 10 suite modules
//  - Safe in-world reload-cheat injector (`PSRLD`, `RAGDOLLRELOAD`, `SETS`,
//    `MDRRELOAD`, etc.) for third-party mods edited from the Pause Menu
// ============================================================================
namespace gtasav_cfg {

struct ModuleFlags {
    bool modernMenu  = true;
    bool progression = true;
    bool weapons     = true;
    bool garage      = true;
    bool inventory   = true;
    bool phone       = true;
    bool earlyUnlock = true;
    bool physics     = true;
    bool devSandbox  = false; // Debug Sandbox OFF by default!
};

namespace detail {

struct PendingCleoTask {
    std::string folderPath;
    bool        restartAfterStop = true;
};

struct State {
    HMODULE                        selfModule = nullptr;
    std::string                    modDir;
    std::string                    unifiedIniPath;
    ModuleFlags                    modules{};
    std::vector<modbus::FnVoidNoArgs> reloadCallbacks;
    std::deque<std::string>        pendingCheats;
    std::deque<PendingCleoTask>    pendingCleo;
    uint32_t                       nextCheatAllowedMs = 0;
    bool                           wasPaused          = false;
    bool                           initialized        = false;
};

inline State& S() {
    static State s;
    return s;
}

inline bool FileExists(const std::string& p) {
    DWORD a = GetFileAttributesA(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

inline void EnsureInitializedFromAddress() {
    auto& st = S();
    if (st.initialized) return;
    HMODULE hm = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&EnsureInitializedFromAddress), &hm);
    st.selfModule     = hm;
    st.modDir         = common::GetModuleDir(hm);
    st.unifiedIniPath = st.modDir + "\\GTASAV.ini";
    st.initialized    = true;
}

} // namespace detail

inline void Init(HMODULE selfModule) {
    auto& st = detail::S();
    st.selfModule     = selfModule;
    st.modDir         = common::GetModuleDir(selfModule);
    st.unifiedIniPath = st.modDir + "\\GTASAV.ini";
    st.initialized    = true;
}

inline const std::string& GetModuleDir() {
    detail::EnsureInitializedFromAddress();
    return detail::S().modDir;
}

inline const std::string& GetUnifiedIniPath() {
    detail::EnsureInitializedFromAddress();
    return detail::S().unifiedIniPath;
}

inline bool IsUnifiedIniActive() {
    detail::EnsureInitializedFromAddress();
#ifdef GTASAV_UNIFIED_BUILD
    return true;
#else
    return detail::FileExists(detail::S().unifiedIniPath);
#endif
}

// Returns `GTASAV.ini` when running unified (or when `GTASAV.ini` is present),
// otherwise falls back to `<ModDir>\<legacyFileName>` for standalone builds.
inline std::string ResolveIniPath(const char* legacyFileName) {
    detail::EnsureInitializedFromAddress();
    if (IsUnifiedIniActive()) {
        return detail::S().unifiedIniPath;
    }
    return detail::S().modDir + "\\" + (legacyFileName ? legacyFileName : "GTASAV.ini");
}

// Selects unified section name when reading GTASAV.ini, or legacy section when standalone.
inline const char* ResolveSection(const char* unifiedSection, const char* legacySection) {
    return IsUnifiedIniActive() ? unifiedSection : legacySection;
}

inline const ModuleFlags& Modules() {
    return detail::S().modules;
}

inline void ReloadModuleFlags() {
    detail::EnsureInitializedFromAddress();
    auto& st = detail::S();
    if (!IsUnifiedIniActive()) {
        st.modules = ModuleFlags{};
        return;
    }
    const char* p = st.unifiedIniPath.c_str();
    st.modules.modernMenu  = common::IniReadBool(p, "Modules", "ModernMenu",  true);
    st.modules.progression = common::IniReadBool(p, "Modules", "Progression", true);
    st.modules.weapons     = common::IniReadBool(p, "Modules", "Weapons",     true);
    st.modules.garage      = common::IniReadBool(p, "Modules", "Garage",      true);
    st.modules.inventory   = common::IniReadBool(p, "Modules", "Inventory",   true);
    st.modules.phone       = common::IniReadBool(p, "Modules", "Phone",       true);
    st.modules.earlyUnlock = common::IniReadBool(p, "Modules", "EarlyUnlock", true);
    st.modules.physics     = common::IniReadBool(p, "Modules", "Physics",     true);
    st.modules.devSandbox  = common::IniReadBool(p, "Modules", "DevSandbox",  false);

    // Master diagnostic log switch owned centrally (no per-module overwrite races!)
    modlog::Enabled() = common::IniReadBool(p, "General", "EnableLog", true);
}

inline void RegisterReloadCallback(modbus::FnVoidNoArgs fn) {
    if (!fn) return;
    auto& list = detail::S().reloadCallbacks;
    if (std::find(list.begin(), list.end(), fn) == list.end()) {
        list.push_back(fn);
    }
}

inline void __cdecl ReloadAllConfigs() {
    ReloadModuleFlags();
    auto& list = detail::S().reloadCallbacks;
    modlog::Info("[GTASAV] Live config reload triggered (%zu module callback(s)).", list.size());
    for (auto fn : list) {
        if (fn) fn();
    }
}

inline void __cdecl QueueCheatCode(const char* code) {
    if (!code || !code[0]) return;
    std::string clean;
    for (const char* p = code; *p; ++p) {
        if (std::isalpha(static_cast<unsigned char>(*p))) {
            clean.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(*p))));
        }
    }
    if (clean.size() < 3 || clean.size() > 24) return;

    auto& q = detail::S().pendingCheats;
    if (std::find(q.begin(), q.end(), clean) == q.end()) {
        q.push_back(std::move(clean));
        modlog::Info("[GTASAV] Queued live-reload cheat code: %s", q.back().c_str());
    }
}

inline void __cdecl QueueCleoReload(const char* folderPath, bool restartAfterStop) {
    if (!folderPath || !folderPath[0]) return;
    if (!integrations::cleo::IsLiveReloadAvailable()) return;
    auto& q = detail::S().pendingCleo;
    for (auto& item : q) {
        if (_stricmp(item.folderPath.c_str(), folderPath) == 0) {
            item.restartAfterStop = restartAfterStop;
            return;
        }
    }
    q.push_back({folderPath, restartAfterStop});
    modlog::Info("[GTASAV] Queued CLEO 5 live %s for '%s'.",
                 restartAfterStop ? "reload" : "stop", folderPath);
}

// Recursively collects .cs paths inside folderPath for CLEO live relaunch
inline void CollectCsFilesInDir(const std::string& dir, int depth, std::vector<std::string>& out) {
    if (depth > 3) return;
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const char* nm = fd.cFileName;
        if (!nm[0] || (nm[0] == '.' && (!nm[1] || (nm[1] == '.' && !nm[2])))) continue;
        std::string full = dir + "\\" + nm;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            CollectCsFilesInDir(full, depth + 1, out);
        } else {
            size_t len = std::strlen(nm);
            if (len > 3 && _stricmp(nm + len - 3, ".cs") == 0) {
                out.push_back(full);
            }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

// Called once per frame from CTheScripts::Process (0x0053BFC7).
// Feeds any queued reload cheat codes and CLEO 5 live script reloads cleanly
// once the player returns from the Pause Menu to active gameplay.
inline void TickPendingReloadCheats() {
    auto& st = detail::S();
    if (st.pendingCheats.empty() && st.pendingCleo.empty()) {
        st.wasPaused = sa::IsPauseMenuActive();
        return;
    }

    const bool paused = sa::IsPauseMenuActive();
    const uint32_t now = GetTickCount();
    if (paused || sa::GetGameState() != 9) {
        st.wasPaused = true;
        st.nextCheatAllowedMs = now + 260u;
        return;
    }
    if (st.wasPaused) {
        st.wasPaused = false;
        st.nextCheatAllowedMs = now + 260u;
        return;
    }
    if (now < st.nextCheatAllowedMs) return;

    if (!st.pendingCleo.empty()) {
        detail::PendingCleoTask task = std::move(st.pendingCleo.front());
        st.pendingCleo.pop_front();
        st.nextCheatAllowedMs = now + 200u;
        std::vector<std::string> csFiles;
        if (task.restartAfterStop) {
            CollectCsFilesInDir(task.folderPath, 0, csFiles);
        }
        integrations::cleo::ReloadScriptsForMod(task.folderPath, csFiles, task.restartAfterStop);
        return;
    }

    std::string code = std::move(st.pendingCheats.front());
    st.pendingCheats.pop_front();
    st.nextCheatAllowedMs = now + 300u;

    // Push each uppercase ASCII character into GTA SA 1.0 US CCheat::AddToCheatString (0x00438480)
    // This updates CCheat::m_CheatString (0x00969110) AND fires hooks on AddToCheatString!
    using FnAddToCheatString = void(__cdecl*)(char);
    auto addChar = reinterpret_cast<FnAddToCheatString>(0x00438480);
    for (char c : code) {
        addChar(c);
    }
    modlog::Info("[GTASAV] Injected live-reload cheat code '%s' into CCheat::AddToCheatString.", code.c_str());
}

inline void BindToSharedBus() {
    if (auto* bus = modbus::GetBus()) {
        bus->suiteReloadConfig = &ReloadAllConfigs;
        bus->queueReloadCheat  = &QueueCheatCode;
        bus->queueCleoReload   = &QueueCleoReload;
    }
}

} // namespace gtasav_cfg
