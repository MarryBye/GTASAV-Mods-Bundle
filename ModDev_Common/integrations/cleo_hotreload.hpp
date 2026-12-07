#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>
#include <windows.h>
#include "log.hpp"

// ============================================================================
// Standalone Optional Integration Module: CLEO 5 Live Script Reloader
//
// Zero external dependencies (Golden Rule #8): dynamically binds CLEO.asi
// exports via GetModuleHandleA + GetProcAddress only when CLEO 5 is loaded.
// Allows live stopping and hot-reloading of .cs scripts (so edited .ini
// configs take effect immediately without restarting GTA San Andreas!).
// ============================================================================
namespace integrations::cleo {

namespace detail {

using FnGetNumScripts   = DWORD(__stdcall*)();
using FnGetScriptByIdx  = void*(__stdcall*)(DWORD);
using FnGetScriptPath   = bool(__stdcall*)(const void*, char*, DWORD);
using FnTerminateScript = void(__stdcall*)(void*);
using FnCreateScript    = void*(__stdcall*)(void*, const char*, int);

struct CleoApi {
    bool              probed           = false;
    bool              available        = false;
    FnGetNumScripts   getNumScripts    = nullptr;
    FnGetScriptByIdx  getScriptByIdx   = nullptr;
    FnGetScriptPath   getScriptPath    = nullptr;
    FnTerminateScript terminateScript  = nullptr;
    FnCreateScript    createScript     = nullptr;
};

inline CleoApi& Api() {
    static CleoApi a{};
    if (!a.probed) {
        a.probed = true;
        HMODULE hCleo = GetModuleHandleA("CLEO.asi");
        if (!hCleo) hCleo = GetModuleHandleA("cleo.asi");
        if (hCleo) {
            auto loadFn = [hCleo](auto& dst, const char* mangled, const char* plain) {
                FARPROC p = GetProcAddress(hCleo, mangled);
                if (!p && plain) p = GetProcAddress(hCleo, plain);
                void* raw = reinterpret_cast<void*>(p);
                dst = reinterpret_cast<std::decay_t<decltype(dst)>>(raw);
            };
            loadFn(a.getNumScripts,   "_CLEO_GetNumberOfCustomScripts@0",  "CLEO_GetNumberOfCustomScripts");
            loadFn(a.getScriptByIdx,  "_CLEO_GetCustomScriptByIndex@4",    "CLEO_GetCustomScriptByIndex");
            loadFn(a.getScriptPath,   "_CLEO_GetScriptFileFullPath@12",    "CLEO_GetScriptFileFullPath");
            loadFn(a.terminateScript, "_CLEO_TerminateScript@4",           "CLEO_TerminateScript");
            loadFn(a.createScript,    "_CLEO_CreateCustomScript@12",       "CLEO_CreateCustomScript");

            a.available = (a.getNumScripts && a.getScriptByIdx && a.getScriptPath &&
                           a.terminateScript && a.createScript);
        }
    }
    return a;
}

inline std::string NormalizeLower(std::string p) {
    for (char& c : p) {
        if (c == '/') c = '\\';
        else c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    while (p.size() > 3 && p.back() == '\\') p.pop_back();
    return p;
}

inline bool PathStartsWithFolder(const std::string& fullPathLow, const std::string& folderLow) {
    if (folderLow.empty() || fullPathLow.size() < folderLow.size()) return false;
    if (fullPathLow.compare(0, folderLow.size(), folderLow) != 0) return false;
    return fullPathLow.size() == folderLow.size() || fullPathLow[folderLow.size()] == '\\';
}

inline bool FileNameMatchesAny(const std::string& fullPathLow, const std::vector<std::string>& targetFilesLow) {
    size_t sl = fullPathLow.find_last_of('\\');
    std::string fn = (sl != std::string::npos) ? fullPathLow.substr(sl + 1) : fullPathLow;
    for (const auto& t : targetFilesLow) {
        if (t == fullPathLow) return true;
        size_t tsl = t.find_last_of('\\');
        std::string tfn = (tsl != std::string::npos) ? t.substr(tsl + 1) : t;
        if (tfn == fn) return true;
    }
    return false;
}

} // namespace detail

inline bool IsLiveReloadAvailable() {
    return detail::Api().available;
}

// Terminates all running CLEO scripts belonging to `folderPath` (or matching `csFiles`),
// and optionally restarts them from disk so they re-read their updated .ini config live!
// MUST be called on the main game thread during CTheScripts::Process while in-world.
inline int ReloadScriptsForMod(const std::string& folderPath,
                               const std::vector<std::string>& csFiles,
                               bool restartAfterStop = true) {
    const auto& api = detail::Api();
    if (!api.available) return 0;

    std::string folderLow = detail::NormalizeLower(folderPath);
    std::vector<std::string> targetsLow;
    targetsLow.reserve(csFiles.size());
    for (const auto& f : csFiles) targetsLow.push_back(detail::NormalizeLower(f));

    // 1. Collect matching running CLEO scripts first (never mutate list mid-iteration)
    std::vector<void*>       toStop;
    std::vector<std::string> restartPaths;
    const DWORD count = api.getNumScripts();
    char pathBuf[MAX_PATH * 2]{};

    for (DWORD i = 0; i < count; ++i) {
        void* thr = api.getScriptByIdx(i);
        if (!thr) continue;
        pathBuf[0] = '\0';
        if (!api.getScriptPath(thr, pathBuf, sizeof(pathBuf))) continue;
        std::string curLow = detail::NormalizeLower(pathBuf);
        if (detail::PathStartsWithFolder(curLow, folderLow) ||
            detail::FileNameMatchesAny(curLow, targetsLow)) {
            toStop.push_back(thr);
            if (restartAfterStop) {
                restartPaths.emplace_back(pathBuf);
            }
        }
    }

    // 2. Terminate matched running threads
    for (void* thr : toStop) {
        api.terminateScript(thr);
    }

    // 3. Relaunch scripts so they re-parse their .ini files live!
    int reloaded = static_cast<int>(toStop.size());
    if (restartAfterStop) {
        // If none were running yet (e.g., mod was just re-enabled), launch csFiles directly
        const auto& toLaunch = restartPaths.empty() ? csFiles : restartPaths;
        int launched = 0;
        for (const auto& fp : toLaunch) {
            if (!fp.empty() && api.createScript(nullptr, fp.c_str(), 0) != nullptr) {
                ++launched;
            }
        }
        reloaded = std::max(reloaded, launched);
    }

    modlog::Info("[CLEO] Live %s for '%s' (stopped=%zu, launched=%d).",
                 restartAfterStop ? "reload" : "stop",
                 folderPath.c_str(), toStop.size(), reloaded);
    return reloaded;
}

} // namespace integrations::cleo
