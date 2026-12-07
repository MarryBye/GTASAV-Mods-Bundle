#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <windows.h>
#include "cleo_hotreload.hpp"
#include "ini_document.hpp"
#include "modloader.hpp"

// ============================================================================
// Standalone Integration Module: Unified GTA SA Mod & Config Discovery Engine
//
// Discovers ALL installed mods across:
//   1. ModLoader folders    (<GameDir>\modloader\<ModName>\)
//   2. External scripts     (<GameDir>\scripts\<ModFolder>\ & loose .asi/.ini)
//   3. External CLEO mods   (<GameDir>\cleo\<ModFolder>\ & loose .ini)
//   4. External plugins     (<GameDir>\plugins\ if present)
//   5. Game Root            (<GameDir>\*.asi & stream.ini)
//
// For each mod, discovers all editable `.ini` config files (skipping lang/,
// texture atlases, and non-settings data files), identifies live-reload
// capability (in-process GTASAV reload, cheat-code reload, auto-watch,
// ModLoader AutoRefresh, or restart-required), and provides safe enable/disable
// & priority controls.
// ============================================================================
namespace integrations::mod_scanner {

enum class ModSource : uint8_t {
    ModLoader = 0,
    Scripts   = 1,
    Cleo      = 2,
    Plugins   = 3,
    GameRoot  = 4
};

enum class ReloadMode : uint8_t {
    None            = 0, // No editable INI files
    SuiteLive       = 1, // Our own unified GTASAV.asi -> instant in-process reload
    CheatReload     = 2, // Third-party mod with reload cheat code (PSRLD, RAGDOLLRELOAD, SETS, MDRRELOAD...)
    AutoWatch       = 3, // Mod watches its INI on disk automatically (e.g. SA.LeedsMoveset, coop.ini)
    CleoLive        = 4, // CLEO 5 .cs scripts -> live terminate + relaunch without restarting game!
    RestartRequired = 5  // Standard startup-only ASI (INI saved cleanly; restart applies)
};

struct ConfigFileRef {
    std::string fullPath;
    std::string relLabel;       // clean relative display label (e.g. "ProperShaders - Base.ini")
    bool        isSuiteConfig   = false;
    bool        autoWatchesDisk = false;
    std::string reloadCheat;
};

struct DiscoveredMod {
    std::string                id;             // unique stable key
    std::string                name;           // display name (folder name or plugin stem)
    std::string                rootPath;       // folder path (or game root for loose files)
    ModSource                  source          = ModSource::ModLoader;
    bool                       isSelfMod       = false; // true for our unified GTASAV mod
    bool                       isProtectedCore = false; // true for modloader.asi, CLEO.asi, GTASAV.asi
    bool                       enabled         = true;
    bool                       canToggle       = true;
    bool                       hasPriority     = false; // true for ModLoader mods
    int                        priority        = 50;
    int                        itemCount       = 0;
    bool                       hasAsi          = false;
    bool                       hasCleo         = false;
    bool                       hasAssets       = false;
    bool                       isAsiLoaded     = false; // true if any of its .asi modules is loaded in process
    std::vector<std::string>   asiFiles;                // full paths to .asi / .asi.disabled binaries
    std::vector<std::string>   csFiles;                 // full paths to .cs CLEO scripts (for CLEO 5 live reload!)
    std::vector<ConfigFileRef> configFiles;
    ReloadMode                 bestReloadMode  = ReloadMode::None;
    std::string                reloadCheat;             // primary reload cheat code if CheatReload
};

namespace detail {

inline std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline std::string NormalizePath(std::string p) {
    for (char& c : p) if (c == '/') c = '\\';
    while (p.size() > 3 && p.back() == '\\') p.pop_back();
    return p;
}

inline std::string GetSelfModulePath() {
    static std::string s_path;
    if (!s_path.empty()) return s_path;
    HMODULE hm = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&GetSelfModulePath), &hm) && hm) {
        char buf[MAX_PATH] = {};
        GetModuleFileNameA(hm, buf, MAX_PATH);
        s_path = NormalizePath(buf);
    }
    return s_path;
}

inline std::string GetSelfModuleDir() {
    std::string p = GetSelfModulePath();
    size_t sl = p.find_last_of('\\');
    return (sl != std::string::npos) ? p.substr(0, sl) : ".";
}

inline bool EndsWithIgnoreCase(const std::string& s, const std::string& suffix) {
    if (s.size() < suffix.size()) return false;
    return _stricmp(s.c_str() + (s.size() - suffix.size()), suffix.c_str()) == 0;
}

inline std::string FileNameOf(const std::string& p) {
    size_t sl = p.find_last_of("\\/");
    return (sl != std::string::npos) ? p.substr(sl + 1) : p;
}

inline std::string StemOf(const std::string& fileName) {
    std::string fn = fileName;
    if (EndsWithIgnoreCase(fn, ".asi.disabled")) {
        return fn.substr(0, fn.size() - 13);
    }
    size_t dot = fn.find_last_of('.');
    return (dot != std::string::npos) ? fn.substr(0, dot) : fn;
}

inline bool IsIgnoredAssetSubdir(const std::string& dirNameLow) {
    static const char* const kSkip[] = {
        ".data", ".profiles", ".config", ".git",
        "lang", "locale", "locales", "translations", "languages",
        "resources", "textures", "models", "audio", "sounds",
        "fonts", "icons", "anim", "movies", "cleo_text", "cleo_saves",
        "extra_anims", "api", "docs", "tools", "shaders", "cache"
    };
    if (dirNameLow.empty() || dirNameLow[0] == '.') return true;
    for (const char* s : kSkip) {
        if (dirNameLow == s) return true;
    }
    return false;
}

inline bool IsProtectedCoreBinary(const std::string& fileNameLow) {
    return fileNameLow == "modloader.asi" ||
           fileNameLow == "cleo.asi" ||
           fileNameLow == "gtasav.asi" ||
           fileNameLow == "gta5uikit.asi" ||
           fileNameLow == "gta5modernmenu.asi";
}

// Fast header peek to filter out non-settings data INIs (like Teleports.ini / texture atlases)
// and detect reload hints without full parsing during initial mod-list scan.
inline bool QuickInspectIni(const std::string& fullPath,
                            bool& outIsSuite,
                            bool& outAutoWatch,
                            std::string& outReloadCheat) {
    outIsSuite   = false;
    outAutoWatch = false;
    outReloadCheat.clear();

    std::string fnLow = ToLower(FileNameOf(fullPath));
    if (fnLow == "modloader.ini" || fnLow == "plugins.ini") return false;
    if (fnLow == "gtasav.ini") outIsSuite = true;

    std::ifstream f(fullPath, std::ios::in);
    if (!f.is_open()) return false;

    bool hasKeyVal  = false;
    bool hasAtlas   = false;
    bool hasSlices  = false;
    int  lineCount  = 0;
    std::string line;
    while (std::getline(f, line) && lineCount < 140) {
        ++lineCount;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = ini_doc::detail::Trim(line);
        if (t.empty()) continue;

        std::string tLow = ToLower(t);
        if (lineCount <= 16 && tLow.find("not a settings file") != std::string::npos) {
            return false;
        }
        if (tLow == "[atlas]")  hasAtlas  = true;
        if (tLow == "[slices]") hasSlices = true;
        if (tLow == "[strings]" && lineCount <= 20) return false; // language pack file

        if (outReloadCheat.empty()) {
            std::string ch = ini_doc::detail::ExtractReloadCheatFromComment(t);
            if (!ch.empty()) outReloadCheat = ch;
        }
        if (tLow.find("reloaded automatically") != std::string::npos ||
            tLow.find("reloads automatically") != std::string::npos ||
            tLow.find("toggles live") != std::string::npos) {
            outAutoWatch = true;
        }

        // Check active Key=Value line (not comment)
        if (!ini_doc::detail::IsPureCommentLine(line) && t.front() != '[') {
            size_t eq = t.find('=');
            if (eq != std::string::npos && eq > 0) {
                hasKeyVal = true;
                std::string kLow = ToLower(ini_doc::detail::Trim(t.substr(0, eq)));
                if (kLow == "reloadcommand") {
                    std::string rest = t.substr(eq + 1);
                    size_t cm = ini_doc::detail::FindInlineCommentStart(rest, 0);
                    if (cm != std::string::npos) rest = rest.substr(0, cm);
                    rest = ini_doc::detail::Trim(rest);
                    if (rest.size() >= 3 && rest.size() <= 20) {
                        outReloadCheat = ini_doc::detail::ToUpperAscii(rest);
                    }
                }
            }
        }
    }

    if (hasAtlas && hasSlices) return false;
    if (!hasKeyVal) return false;

    // Built-in fallbacks for well-known mods
    if (outReloadCheat.empty() && !outIsSuite) {
        if (fnLow.rfind("propershaders", 0) == 0)  outReloadCheat = "PSRLD";
        else if (fnLow == "properragdoll.ini")     outReloadCheat = "RAGDOLLRELOAD";
        else if (fnLow == "mixsets.ini")           outReloadCheat = "SETS";
        else if (fnLow == "drivebysettings.ini")   outReloadCheat = "MDRRELOAD";
    }
    if (fnLow == "sa.leedsmoveset.ini" || fnLow == "coop.ini") {
        outAutoWatch = true;
    }
    return true;
}

inline void ScanFolderRecursive(const std::string& baseDir,
                                const std::string& curDir,
                                int depth,
                                DiscoveredMod& mod) {
    if (depth > 4) return;
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA((curDir + "\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        const char* nm = fd.cFileName;
        if (!nm[0] || (nm[0] == '.' && (!nm[1] || (nm[1] == '.' && !nm[2])))) continue;

        std::string full = curDir + "\\" + nm;
        std::string low  = ToLower(nm);

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!IsIgnoredAssetSubdir(low)) {
                ScanFolderRecursive(baseDir, full, depth + 1, mod);
            } else {
                mod.hasAssets = true;
            }
            continue;
        }

        if (EndsWithIgnoreCase(low, ".asi") || EndsWithIgnoreCase(low, ".asi.disabled")) {
            mod.hasAsi = true;
            mod.asiFiles.push_back(full);
            if (IsProtectedCoreBinary(low)) mod.isProtectedCore = true;
            if (EndsWithIgnoreCase(low, ".asi")) {
                if (GetModuleHandleA(nm) != nullptr) mod.isAsiLoaded = true;
            }
        } else if (EndsWithIgnoreCase(low, ".cs") || EndsWithIgnoreCase(low, ".cleo")) {
            mod.hasCleo = true;
            if (EndsWithIgnoreCase(low, ".cs")) {
                mod.csFiles.push_back(full);
            }
        } else if (EndsWithIgnoreCase(low, ".ini")) {
            bool isSuite = false;
            bool autoWatch = false;
            std::string cheat;
            if (QuickInspectIni(full, isSuite, autoWatch, cheat)) {
                ConfigFileRef ref{};
                ref.fullPath        = full;
                ref.isSuiteConfig   = isSuite;
                ref.autoWatchesDisk = autoWatch;
                ref.reloadCheat     = cheat;
                // Clean short display label
                std::string rel = (full.size() > baseDir.size() + 1) ? full.substr(baseDir.size() + 1) : nm;
                // Strip common leading prefixes like `settings\` or `cleo\` for cleaner tabs
                ref.relLabel = FileNameOf(rel);
                if (ref.relLabel.size() > 4 && EndsWithIgnoreCase(ref.relLabel, ".ini")) {
                    // Keep .ini only when multiple files share stem, else keep filename for clarity
                }
                mod.configFiles.push_back(std::move(ref));
            }
        } else if (EndsWithIgnoreCase(low, ".txd") || EndsWithIgnoreCase(low, ".dff") ||
                   EndsWithIgnoreCase(low, ".ifp") || EndsWithIgnoreCase(low, ".img") ||
                   EndsWithIgnoreCase(low, ".col") || EndsWithIgnoreCase(low, ".dat") ||
                   EndsWithIgnoreCase(low, ".ide") || EndsWithIgnoreCase(low, ".ipl") ||
                   EndsWithIgnoreCase(low, ".wav") || EndsWithIgnoreCase(low, ".fxp")) {
            mod.hasAssets = true;
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

inline void FinalizeModMetadata(DiscoveredMod& m) {
    // Sort config files cleanly (GTASAV.ini first, then Base.ini, then alphabetical)
    std::sort(m.configFiles.begin(), m.configFiles.end(), [](const ConfigFileRef& a, const ConfigFileRef& b) {
        if (a.isSuiteConfig != b.isSuiteConfig) return a.isSuiteConfig;
        std::string al = ToLower(a.relLabel);
        std::string bl = ToLower(b.relLabel);
        bool aBase = (al.find("base") != std::string::npos);
        bool bBase = (bl.find("base") != std::string::npos);
        if (aBase != bBase) return aBase;
        return al < bl;
    });

    // Detect if this folder hosts our own running DLL
    std::string selfDirLow = ToLower(NormalizePath(GetSelfModuleDir()));
    std::string modDirLow  = ToLower(NormalizePath(m.rootPath));
    if (!selfDirLow.empty() && selfDirLow == modDirLow) {
        m.isSelfMod       = true;
        m.isProtectedCore = true;
    }
    for (const auto& cf : m.configFiles) {
        if (cf.isSuiteConfig) {
            m.isSelfMod       = true;
            m.isProtectedCore = true;
        }
    }

    // Compute bestReloadMode
    m.bestReloadMode = ReloadMode::None;
    m.reloadCheat.clear();
    if (!m.configFiles.empty()) {
        m.bestReloadMode = ReloadMode::RestartRequired;
        for (const auto& cf : m.configFiles) {
            if (cf.isSuiteConfig) {
                m.bestReloadMode = ReloadMode::SuiteLive;
                m.reloadCheat.clear();
                break;
            }
            if (!cf.reloadCheat.empty()) {
                m.bestReloadMode = ReloadMode::CheatReload;
                if (m.reloadCheat.empty()) m.reloadCheat = cf.reloadCheat;
            } else if (cf.autoWatchesDisk && m.bestReloadMode != ReloadMode::CheatReload) {
                m.bestReloadMode = ReloadMode::AutoWatch;
            }
        }
        if (m.bestReloadMode == ReloadMode::RestartRequired &&
            m.hasCleo && !m.hasAsi && !m.csFiles.empty() &&
            integrations::cleo::IsLiveReloadAvailable()) {
            m.bestReloadMode = ReloadMode::CleoLive;
        }
    }

    // For external mods with .asi files, compute enabled from whether any active `.asi` exists
    if (m.source != ModSource::ModLoader) {
        if (!m.asiFiles.empty()) {
            bool anyActive = false;
            for (const auto& p : m.asiFiles) {
                if (EndsWithIgnoreCase(p, ".asi")) { anyActive = true; break; }
            }
            m.enabled   = anyActive;
            m.canToggle = !m.isProtectedCore;
        } else {
            m.enabled   = true;
            m.canToggle = false;
        }
    }
}

inline void ScanExternalDirectory(const std::string& dirPath,
                                  ModSource src,
                                  std::vector<DiscoveredMod>& out) {
    DWORD attr = GetFileAttributesA(dirPath.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) == 0) return;

    // 1. Subfolders (e.g., scripts\MixSets\, scripts\Silent Patch\, scripts\Widescreen Fix\)
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA((dirPath + "\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    std::vector<std::string> looseAsi;
    std::vector<std::string> looseIni;

    do {
        const char* nm = fd.cFileName;
        if (!nm[0] || (nm[0] == '.' && (!nm[1] || (nm[1] == '.' && !nm[2])))) continue;
        std::string full = dirPath + "\\" + nm;
        std::string low  = ToLower(nm);

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            // GameRoot MUST NEVER treat top-level GTA SA / loader directories (modloader, scripts, cleo, data, etc.) as mods!
            if (src == ModSource::GameRoot) continue;
            if (IsIgnoredAssetSubdir(low) || low == "cleo_plugins") continue;
            DiscoveredMod m{};
            m.id          = std::to_string(static_cast<int>(src)) + ":" + low;
            m.name        = nm;
            m.rootPath    = full;
            m.source      = src;
            m.hasPriority = false;
            m.priority    = 50;
            m.itemCount   = modloader::detail::CountDirectChildren(full);
            ScanFolderRecursive(full, full, 0, m);
            if (m.hasAsi || m.hasCleo || !m.configFiles.empty()) {
                FinalizeModMetadata(m);
                out.push_back(std::move(m));
            }
            continue;
        }

        if (EndsWithIgnoreCase(low, ".asi") || EndsWithIgnoreCase(low, ".asi.disabled")) {
            looseAsi.push_back(full);
        } else if (EndsWithIgnoreCase(low, ".ini")) {
            looseIni.push_back(full);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);

    // 2. Group loose `.asi` + `.ini` files by stem (e.g., `MyMod.asi` + `MyMod.ini`)
    std::unordered_set<std::string> usedInis;
    for (const auto& asiPath : looseAsi) {
        std::string fn   = FileNameOf(asiPath);
        std::string stem = StemOf(fn);
        std::string stemLow = ToLower(stem);

        // Skip modloader.asi in GameRoot since ModLoader has its own settings panel
        if (src == ModSource::GameRoot && ToLower(fn) == "modloader.asi") continue;

        DiscoveredMod m{};
        m.id          = std::to_string(static_cast<int>(src)) + ":file:" + stemLow;
        m.name        = stem;
        m.rootPath    = dirPath;
        m.source      = src;
        m.hasPriority = false;
        m.hasAsi      = true;
        m.asiFiles.push_back(asiPath);
        m.itemCount   = 1;
        if (IsProtectedCoreBinary(ToLower(fn))) m.isProtectedCore = true;
        if (EndsWithIgnoreCase(fn, ".asi") && GetModuleHandleA(fn.c_str()) != nullptr) {
            m.isAsiLoaded = true;
        }

        // Pair any matching loose .ini (exact stem or stem prefix)
        for (const auto& iniPath : looseIni) {
            std::string iniStemLow = ToLower(StemOf(FileNameOf(iniPath)));
            if (iniStemLow == stemLow) {
                bool isSuite = false, autoWatch = false;
                std::string cheat;
                if (QuickInspectIni(iniPath, isSuite, autoWatch, cheat)) {
                    ConfigFileRef ref{};
                    ref.fullPath        = iniPath;
                    ref.relLabel        = FileNameOf(iniPath);
                    ref.isSuiteConfig   = isSuite;
                    ref.autoWatchesDisk = autoWatch;
                    ref.reloadCheat     = cheat;
                    m.configFiles.push_back(std::move(ref));
                    usedInis.insert(ToLower(iniPath));
                    ++m.itemCount;
                }
            }
        }
        FinalizeModMetadata(m);
        out.push_back(std::move(m));
    }

    // 3. Remaining standalone loose `.ini` config files (e.g. `stream.ini`, standalone CLEO `.ini`)
    for (const auto& iniPath : looseIni) {
        if (usedInis.count(ToLower(iniPath)) > 0) continue;
        bool isSuite = false, autoWatch = false;
        std::string cheat;
        if (!QuickInspectIni(iniPath, isSuite, autoWatch, cheat)) continue;

        std::string fn   = FileNameOf(iniPath);
        std::string stem = StemOf(fn);
        DiscoveredMod m{};
        m.id          = std::to_string(static_cast<int>(src)) + ":ini:" + ToLower(stem);
        m.name        = stem;
        m.rootPath    = dirPath;
        m.source      = src;
        m.hasPriority = false;
        m.itemCount   = 1;
        ConfigFileRef ref{};
        ref.fullPath        = iniPath;
        ref.relLabel        = fn;
        ref.isSuiteConfig   = isSuite;
        ref.autoWatchesDisk = autoWatch;
        ref.reloadCheat     = cheat;
        m.configFiles.push_back(std::move(ref));
        FinalizeModMetadata(m);
        out.push_back(std::move(m));
    }
}

} // namespace detail

inline std::vector<DiscoveredMod> ScanAllMods(modloader::ConfigSnapshot* outMlCfg = nullptr) {
    std::vector<DiscoveredMod> result;
    const std::string gameDir = modloader::GetGameExeDir();

    // 1. ModLoader folders (when ModLoader is loaded or modloader\ exists)
    if (modloader::IsLoaded() || modloader::HasModLoaderDir()) {
        modloader::ConfigSnapshot mlCfg{};
        auto mlMods = modloader::ListInstalledMods(&mlCfg);
        if (outMlCfg) *outMlCfg = mlCfg;

        const std::string mlDir = modloader::GetModLoaderDir();
        for (const auto& item : mlMods) {
            DiscoveredMod m{};
            m.id          = "ml:" + detail::ToLower(item.name);
            m.name        = item.name;
            m.rootPath    = mlDir + "\\" + item.name;
            m.source      = ModSource::ModLoader;
            m.enabled     = item.enabled;
            m.canToggle   = true;
            m.hasPriority = true;
            m.priority    = item.priority;
            m.itemCount   = item.itemCount;
            detail::ScanFolderRecursive(m.rootPath, m.rootPath, 0, m);
            detail::FinalizeModMetadata(m);
            // Protect our own mod from accidental ModLoader ignore only? Allow user to view priority,
            // keep ModLoader toggle functional (just mark isSelfMod so it pins at top).
            result.push_back(std::move(m));
        }
    } else if (outMlCfg) {
        *outMlCfg = modloader::ConfigSnapshot{};
    }

    // 2. External mod locations outside ModLoader
    detail::ScanExternalDirectory(gameDir + "\\scripts", ModSource::Scripts,  result);
    detail::ScanExternalDirectory(gameDir + "\\cleo",    ModSource::Cleo,     result);
    detail::ScanExternalDirectory(gameDir + "\\plugins", ModSource::Plugins,  result);
    detail::ScanExternalDirectory(gameDir,               ModSource::GameRoot, result);

    // 3. Ensure our own running GTASAV mod is ALWAYS present even if loaded from an unusual path
    bool hasSelf = false;
    for (const auto& m : result) {
        if (m.isSelfMod) { hasSelf = true; break; }
    }
    if (!hasSelf) {
        std::string selfDir = detail::GetSelfModuleDir();
        if (!selfDir.empty()) {
            DiscoveredMod m{};
            m.id              = "self:gtasav";
            m.name            = "GTASAV";
            m.rootPath        = selfDir;
            m.source          = ModSource::GameRoot;
            m.isSelfMod       = true;
            m.isProtectedCore = true;
            m.enabled         = true;
            m.canToggle       = false;
            detail::ScanFolderRecursive(selfDir, selfDir, 0, m);
            detail::FinalizeModMetadata(m);
            if (!m.configFiles.empty()) {
                result.push_back(std::move(m));
            }
        }
    }

    // 4. Default base sort: alphabetical (UI Kit ListQuery handles user-selected sorting cleanly!)
    std::sort(result.begin(), result.end(), [](const DiscoveredMod& a, const DiscoveredMod& b) {
        return detail::ToLower(a.name) < detail::ToLower(b.name);
    });

    return result;
}

// Safely toggles an external `.asi` mod by renaming `.asi` <-> `.asi.disabled` (applies on next restart).
inline bool SetExternalModEnabled(DiscoveredMod& mod, bool enabled) {
    if (mod.source == ModSource::ModLoader || mod.isProtectedCore || mod.asiFiles.empty()) {
        return false;
    }
    bool anyChanged = false;
    for (auto& path : mod.asiFiles) {
        if (enabled && detail::EndsWithIgnoreCase(path, ".asi.disabled")) {
            std::string target = path.substr(0, path.size() - 9); // strip ".disabled"
            if (MoveFileExA(path.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                path = target;
                anyChanged = true;
            }
        } else if (!enabled && detail::EndsWithIgnoreCase(path, ".asi")) {
            std::string target = path + ".disabled";
            if (MoveFileExA(path.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                path = target;
                anyChanged = true;
            }
        }
    }
    if (anyChanged) mod.enabled = enabled;
    return anyChanged;
}

inline const char* SourceDisplayName(ModSource s, bool useRus) {
    switch (s) {
        case ModSource::ModLoader: return "ModLoader";
        case ModSource::Scripts:   return useRus ? "Папка scripts" : "scripts folder";
        case ModSource::Cleo:      return "CLEO";
        case ModSource::Plugins:   return useRus ? "Папка plugins" : "plugins folder";
        case ModSource::GameRoot:  return useRus ? "Корень игры"   : "Game Root";
    }
    return "Mod";
}

} // namespace integrations::mod_scanner
