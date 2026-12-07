#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>

#include "integrations/cleo_hotreload.hpp"
#include "integrations/ini_document.hpp"
#include "integrations/mod_scanner.hpp"
#include "integrations/modloader.hpp"
#include "log.hpp"
#include "menu_sdk.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"
#include "ui_kit.hpp"

// ============================================================================
// In-Game Mod Manager & Universal .INI Configurator (Smart Container)
//
// 3-Level Clean Flow (composed strictly from dumb UI Kit components):
//   Level 1 (Browser):
//     - Opt-in lambda-driven Filter & Sort toolbar (ui::ListQuery<DiscoveredMod>)
//     - Clean white (enabled) / gray (disabled) mod list, zero bulky right badges
//     - Minimal contextual summary card on the right
//   Level 2 (ModControls):
//     - Standard ModLoader/mod controls (Status, Priority)
//     - Configure button (gray/disabled when mod has no .ini files)
//     - Refresh Live button (GTASAV / CLEO 5 / CheatReload / AutoRefresh)
//   Level 3 (IniEditor):
//     - File switcher (multi-INI mods) + [Section] list on the left
//     - ConfigListPanel + DescriptionPanel (INI comments) on the right
// ============================================================================
namespace modern_menu::mod_cfg {

enum class ViewMode : uint8_t {
    Browser           = 0,
    ModControls       = 1,
    IniEditor         = 2,
    ModLoaderSettings = 3
};

enum class PendingNav : uint8_t {
    None = 0,
    BackToBrowser,
    BackToModControls,
    SwitchIniFile
};

struct ControlItemRef {
    int action = 0; // 0=Enable, 1=Priority, 2=Configure, 3=RefreshLive
};

struct IniRowRef {
    bool        isGroupHeader = false;
    int         entryIdx      = -1;
    std::string groupTitle;
};

struct RuntimeState {
    ViewMode mode   = ViewMode::Browser;
    bool     loaded = false;
    bool     queryReady = false;

    integrations::modloader::ConfigSnapshot                mlCfg{};
    std::vector<integrations::mod_scanner::DiscoveredMod>  allMods;
    std::vector<int>                                       visibleModIndices;
    ui::ListQuery<integrations::mod_scanner::DiscoveredMod> query{};

    // Level 1: Browser state
    int browserSelected = 0;
    int browserScroll   = 0;
    int browserHovered  = -1;
    int toolbarHovered  = -1;

    // ModLoader global settings state + snapshot for Save/Discard
    int  mlSelected           = 0;
    int  mlHovered            = -1;
    bool mlOrigAutoRefresh    = true;
    bool mlOrigEnableLog      = true;
    bool mlOrigImmediateFlush = false;

    // Level 2: ModControls state + snapshot for Save/Discard
    int  activeModIdx        = -1;
    int  ctrlSelected        = 0;
    int  ctrlHovered         = -1;
    bool ctrlDraggingSlider  = false;
    bool ctrlOrigEnabled     = true;
    int  ctrlOrigPriority    = 50;

    // Level 3: IniEditor state
    int                                activeFileIdx = 0;
    integrations::ini_doc::IniDocument activeDoc{};
    std::vector<int>                   nonEmptySectionIndices;

    int  leftSelected      = 0;
    int  leftCommitted     = 0;
    int  leftScroll        = 0;
    int  leftHovered       = -1;

    bool focusRight        = false;
    int  rightSelected     = 0;
    int  rightScroll       = 0;
    int  rightHovered      = -1;
    bool draggingSlider    = false;
    int  draggingRow       = -1;
    bool sliderPendingSave = false;

    // Text input modal (using ImGuiApi::popTypedChar!)
    bool        textEditActive   = false;
    bool        textEditIsPrio   = false;
    int         textEditEntryIdx = -1;
    std::string textEditTitle;
    std::string textEditBuf;
    bool        prevTextEnter    = false;
    bool        prevTextEsc      = false;
    bool        prevTextBack     = false;
    uint32_t    backRepeatAtMs   = 0;

    // Unsaved-changes confirmation modal (identical UX to Save/Load/Quit dialogs)
    bool       confirmActive     = false;
    int        confirmSel        = 0; // 0 = Yes (Save), 1 = No (Discard)
    int        confirmHov        = -1;
    PendingNav confirmNav        = PendingNav::None;
    int        confirmNextFile   = 0;

    // Live feedback banner
    std::string statusMsg;
    sa::CRGBA   statusCol     = {115, 232, 130, 255};
    uint32_t    statusUntilMs = 0;
};

inline RuntimeState& State() {
    static RuntimeState s;
    return s;
}

inline bool CiLess(const std::string& a, const std::string& b) {
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        int ca = std::tolower(static_cast<unsigned char>(a[i]));
        int cb = std::tolower(static_cast<unsigned char>(b[i]));
        if (ca != cb) return ca < cb;
    }
    return a.size() < b.size();
}

inline void SetStatus(const std::string& msg, sa::CRGBA col) {
    auto& s = State();
    s.statusMsg     = msg;
    s.statusCol     = col;
    s.statusUntilMs = GetTickCount() + 4500u;
}

inline bool IsTextInputActive() {
    return State().textEditActive;
}

inline bool IsConfirmModalActive() {
    return State().confirmActive;
}

inline bool IsInSubView() {
    return State().mode != ViewMode::Browser;
}

inline bool IsModLoaderSettingsDirty() {
    const auto& s = State();
    if (s.mode != ViewMode::ModLoaderSettings) return false;
    return s.mlCfg.autoRefresh != s.mlOrigAutoRefresh ||
           s.mlCfg.enableLog != s.mlOrigEnableLog ||
           s.mlCfg.immediateFlush != s.mlOrigImmediateFlush;
}

inline bool IsModControlsDirty() {
    const auto& s = State();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return false;
    if (s.mode != ViewMode::ModControls && s.mode != ViewMode::IniEditor) return false;
    const auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];
    return (mod.enabled != s.ctrlOrigEnabled) ||
           (mod.hasPriority && mod.priority != s.ctrlOrigPriority);
}

inline bool IsIniEditorDirty() {
    const auto& s = State();
    return (s.mode == ViewMode::IniEditor) && s.activeDoc.loaded && s.activeDoc.IsDirty();
}

inline bool HasPendingChanges() {
    const auto& s = State();
    if (s.mode == ViewMode::IniEditor)         return IsIniEditorDirty() || IsModControlsDirty();
    if (s.mode == ViewMode::ModControls)       return IsModControlsDirty();
    if (s.mode == ViewMode::ModLoaderSettings) return IsModLoaderSettingsDirty();
    return false;
}

inline std::string GetBreadcrumb(bool inGame) {
    const auto& s = State();
    std::string root = (inGame ? ui::Loc("ПАУЗА", "PAUSE") : ui::Loc("ГЛАВНОЕ МЕНЮ", "MAIN MENU"))
                     + "  >  " + ui::Loc("МОДЫ", "MODS");
    if (s.mode == ViewMode::ModLoaderSettings) {
        return root + "  >  MODLOADER";
    }
    if ((s.mode == ViewMode::ModControls || s.mode == ViewMode::IniEditor) &&
        s.activeModIdx >= 0 && s.activeModIdx < static_cast<int>(s.allMods.size())) {
        std::string modCrumb = root + "  >  " + s.allMods[static_cast<size_t>(s.activeModIdx)].name;
        if (s.mode == ViewMode::IniEditor) {
            return modCrumb + "  >  " + ui::Loc("НАСТРОЙКИ", "CONFIG");
        }
        return modCrumb;
    }
    return root;
}

inline void EnsureQueryInitialized() {
    auto& s = State();
    if (s.queryReady) return;
    s.queryReady = true;

    using Mod = integrations::mod_scanner::DiscoveredMod;
    using Src = integrations::mod_scanner::ModSource;

    s.query.Clear()
        .AddFilter("Все", "All", [](const Mod&) { return true; })
        .AddFilter("ModLoader", "ModLoader", [](const Mod& m) { return m.source == Src::ModLoader; })
        .AddFilter("С конфигом", "With Config", [](const Mod& m) { return !m.configFiles.empty(); })
        .AddFilter("Без конфига", "No Config", [](const Mod& m) { return m.configFiles.empty(); })
        .AddFilter("Только вкл", "Enabled", [](const Mod& m) { return m.enabled; })
        .AddFilter("Только выкл", "Disabled", [](const Mod& m) { return !m.enabled; })
        .AddFilter("Внешние", "External", [](const Mod& m) { return m.source != Src::ModLoader; })
        .AddSort("Сначала вкл", "Enabled First", [](const Mod& a, const Mod& b) {
            if (a.enabled != b.enabled) return a.enabled > b.enabled;
            return CiLess(a.name, b.name);
        })
        .AddSort("Сначала выкл", "Disabled First", [](const Mod& a, const Mod& b) {
            if (a.enabled != b.enabled) return a.enabled < b.enabled;
            return CiLess(a.name, b.name);
        })
        .AddSort("А - Я", "A - Z", [](const Mod& a, const Mod& b) {
            return CiLess(a.name, b.name);
        })
        .AddSort("Приоритет", "Priority", [](const Mod& a, const Mod& b) {
            if (a.priority != b.priority) return a.priority > b.priority;
            return CiLess(a.name, b.name);
        });
}

inline void ApplyBrowserQuery() {
    auto& s = State();
    EnsureQueryInitialized();
    s.query.Apply(s.allMods, s.visibleModIndices);
}

inline void EnsureScanned(bool forceReload = false) {
    auto& s = State();
    EnsureQueryInitialized();
    if (!s.loaded || forceReload) {
        s.allMods = integrations::mod_scanner::ScanAllMods(&s.mlCfg);
        s.loaded  = true;
        ApplyBrowserQuery();
    }
}

inline void ResetToBrowser(bool forceRescan = false) {
    auto& s = State();
    s.mode               = ViewMode::Browser;
    s.focusRight         = false;
    s.draggingSlider     = false;
    s.draggingRow        = -1;
    s.ctrlDraggingSlider = false;
    s.sliderPendingSave  = false;
    s.textEditActive     = false;
    s.confirmActive      = false;
    s.confirmNav         = PendingNav::None;
    if (forceRescan) {
        s.loaded = false;
        EnsureScanned(true);
    } else if (s.loaded) {
        ApplyBrowserQuery();
    }
}

inline void LoadActiveConfigFile(int fileIdx) {
    auto& s = State();
    s.activeDoc = integrations::ini_doc::IniDocument{};
    s.nonEmptySectionIndices.clear();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return;
    const auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];
    if (mod.configFiles.empty()) {
        s.activeFileIdx = 0;
        return;
    }
    s.activeFileIdx = std::clamp(fileIdx, 0, static_cast<int>(mod.configFiles.size()) - 1);
    const auto& ref = mod.configFiles[static_cast<size_t>(s.activeFileIdx)];
    if (s.activeDoc.Load(ref.fullPath)) {
        for (int i = 0; i < static_cast<int>(s.activeDoc.sections.size()); ++i) {
            if (!s.activeDoc.sections[static_cast<size_t>(i)].entryIndices.empty()) {
                s.nonEmptySectionIndices.push_back(i);
            }
        }
    }
}

inline void OpenModControls(int modIdx) {
    auto& s = State();
    if (modIdx < 0 || modIdx >= static_cast<int>(s.allMods.size())) return;
    const auto& mod      = s.allMods[static_cast<size_t>(modIdx)];
    s.mode               = ViewMode::ModControls;
    s.activeModIdx       = modIdx;
    s.ctrlSelected       = 0;
    s.ctrlHovered        = -1;
    s.ctrlDraggingSlider = false;
    s.ctrlOrigEnabled    = mod.enabled;
    s.ctrlOrigPriority   = mod.priority;
    s.textEditActive     = false;
    s.confirmActive      = false;
    s.statusMsg.clear();
}

inline void OpenModLoaderSettings() {
    auto& s = State();
    s.mode                 = ViewMode::ModLoaderSettings;
    s.mlSelected           = 0;
    s.mlHovered            = -1;
    s.mlOrigAutoRefresh    = s.mlCfg.autoRefresh;
    s.mlOrigEnableLog      = s.mlCfg.enableLog;
    s.mlOrigImmediateFlush = s.mlCfg.immediateFlush;
    s.confirmActive        = false;
    s.statusMsg.clear();
}

inline void OpenIniEditor() {
    auto& s = State();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return;
    const auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];
    if (mod.configFiles.empty()) return;

    s.mode              = ViewMode::IniEditor;
    s.activeFileIdx     = 0;
    s.leftScroll        = 0;
    s.leftHovered       = -1;
    s.focusRight        = false;
    s.rightSelected     = 0;
    s.rightScroll       = 0;
    s.rightHovered      = -1;
    s.draggingSlider    = false;
    s.draggingRow       = -1;
    s.sliderPendingSave = false;
    s.textEditActive    = false;
    s.statusMsg.clear();
    LoadActiveConfigFile(0);

    // Default to first section so settings are visible right away
    int firstSec = (mod.configFiles.size() > 1) ? 1 : 0;
    if (!s.nonEmptySectionIndices.empty()) {
        s.leftSelected  = firstSec;
        s.leftCommitted = firstSec;
    } else {
        s.leftSelected  = 0;
        s.leftCommitted = 0;
    }
}

inline int GetBrowserFixedRowCount() {
    // [0 = ModLoader Settings if loaded], last fixed = Rescan Mods
    return integrations::modloader::IsLoaded() ? 2 : 1;
}

inline bool ModHasMultiFiles() {
    const auto& s = State();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return false;
    return s.allMods[static_cast<size_t>(s.activeModIdx)].configFiles.size() > 1;
}

inline int FirstSectionLeftRow() {
    return ModHasMultiFiles() ? 1 : 0;
}

inline bool CanLiveRefreshMod(const integrations::mod_scanner::DiscoveredMod& mod,
                              const integrations::modloader::ConfigSnapshot& mlCfg) {
    using RM  = integrations::mod_scanner::ReloadMode;
    using Src = integrations::mod_scanner::ModSource;
    if (mod.isSelfMod) return true;
    if (mod.bestReloadMode == RM::SuiteLive || mod.bestReloadMode == RM::CheatReload ||
        mod.bestReloadMode == RM::AutoWatch || mod.bestReloadMode == RM::CleoLive) {
        return true;
    }
    if (mod.hasCleo && !mod.hasAsi && integrations::cleo::IsLiveReloadAvailable()) return true;
    if (mod.source == Src::ModLoader && !mod.hasAsi && mlCfg.autoRefresh) return true;
    return false;
}

inline std::string FormatReloadShort(const integrations::mod_scanner::DiscoveredMod& mod,
                                     const integrations::modloader::ConfigSnapshot& mlCfg,
                                     sa::CRGBA& outCol) {
    const auto& th = ui::Theme();
    using RM  = integrations::mod_scanner::ReloadMode;
    using Src = integrations::mod_scanner::ModSource;
    switch (mod.bestReloadMode) {
        case RM::SuiteLive:
            outCol = th.textSuccess;
            return ui::Loc("Мгновенно", "Instant Live");
        case RM::CheatReload:
            outCol = th.textInfo;
            return ui::Loc("На лету: ", "Live: ") + mod.reloadCheat;
        case RM::AutoWatch:
            outCol = th.textSuccess;
            return ui::Loc("Авто", "Auto Live");
        case RM::CleoLive:
            outCol = th.textSuccess;
            return ui::Loc("CLEO 5 на лету", "CLEO 5 Live");
        case RM::RestartRequired:
            outCol = th.textWarning;
            return ui::Loc("Перезапуск", "Restart");
        default:
            if (mod.hasCleo && !mod.hasAsi && integrations::cleo::IsLiveReloadAvailable()) {
                outCol = th.textSuccess;
                return ui::Loc("CLEO 5 на лету", "CLEO 5 Live");
            }
            if (mod.source == Src::ModLoader && !mod.hasAsi && mlCfg.autoRefresh) {
                outCol = th.textSuccess;
                return "ModLoader";
            }
            if (mod.hasAsi) {
                outCol = th.textWarning;
                return ui::Loc("Перезапуск", "Restart");
            }
            outCol = th.textCol;
            return ui::Loc("Нет", "None");
    }
}

// Triggers the best available live hot-reload for a mod without restarting the game!
inline void TriggerLiveReloadForMod(const integrations::mod_scanner::DiscoveredMod& mod,
                                    const integrations::ini_doc::IniDocument* doc = nullptr) {
    const auto& s  = State();
    const auto& th = ui::Theme();
    using Src = integrations::mod_scanner::ModSource;

    // Tier 1: Unified GTASAV.ini -> instant in-process reload of all 10 suite modules
    if (mod.isSelfMod || (doc && doc->isSuiteConfig)) {
        if (modbus::TriggerSuiteConfigReload()) {
            SetStatus(ui::Loc("Применено без перезапуска", "Applied live"), th.textSuccess);
        } else {
            SetStatus(ui::Loc("Сохранено в GTASAV.ini", "Saved to GTASAV.ini"), th.textSuccess);
        }
        return;
    }

    // Tier 2: Cheat-code live reload (PSRLD, RAGDOLLRELOAD, SETS, MDRRELOAD, ...)
    const std::string& cheat = (doc && !doc->reloadCheat.empty()) ? doc->reloadCheat : mod.reloadCheat;
    if (!cheat.empty()) {
        modbus::QueueReloadCheat(cheat.c_str());
        SetStatus(ui::Loc("Обновление ", "Reload ") + cheat + ui::Loc(" при выходе из паузы", " queued on resume"),
                  th.textInfo);
        return;
    }

    // Tier 3: Auto-watching INI on disk (e.g. SA.LeedsMoveset.ini, coop.ini)
    if ((doc && doc->autoWatchesDisk) || mod.bestReloadMode == integrations::mod_scanner::ReloadMode::AutoWatch) {
        SetStatus(ui::Loc("Мод применит автоматически", "Mod reloads automatically"), th.textSuccess);
        return;
    }

    // Tier 4: CLEO 5 live script hot-reloader (.cs scripts terminate & relaunch on resume!)
    if (mod.hasCleo && !mod.hasAsi && integrations::cleo::IsLiveReloadAvailable()) {
        if (mod.source == Src::ModLoader && s.mlCfg.autoRefresh) {
            integrations::modloader::TriggerAutoRefreshPulse();
        }
        if (modbus::QueueCleoReload(mod.rootPath.c_str(), mod.enabled)) {
            SetStatus(ui::Loc("Скрипты CLEO обновятся при выходе из паузы",
                              "CLEO scripts queued to reload on resume"), th.textSuccess);
            return;
        }
    }

    // Tier 5: ModLoader AutoRefresh pulse for asset/data/texture mods
    if (mod.source == Src::ModLoader && !mod.hasAsi && s.mlCfg.autoRefresh) {
        integrations::modloader::TriggerAutoRefreshPulse();
        SetStatus(ui::Loc("Отправлен сигнал обновления ModLoader", "ModLoader refresh signaled"), th.textSuccess);
        return;
    }

    // Tier 6: Startup-only compiled ASI binary
    SetStatus(ui::Loc("Сохранено - применено будет после перезапуска",
                      "Saved - restart game to apply"), th.textWarning);
}

// Saves active INI document losslessly and fires the best available live-reload path!
inline void SaveAndReloadActiveDoc(bool forceTriggerEvenIfClean = false) {
    auto& s = State();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return;
    const auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];
    const auto& th  = ui::Theme();

    bool saved = true;
    if (s.activeDoc.loaded && (s.activeDoc.IsDirty() || forceTriggerEvenIfClean)) {
        saved = s.activeDoc.Save();
    }
    if (!saved) {
        SetStatus(ui::Loc("Ошибка записи файла настроек", "Failed to save config file"), th.textDanger);
        return;
    }
    TriggerLiveReloadForMod(mod, s.activeDoc.loaded ? &s.activeDoc : nullptr);
}

inline void SaveModControlsChanges() {
    auto& s = State();
    const auto& th = ui::Theme();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return;
    auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];

    const bool enabledChanged  = (mod.enabled != s.ctrlOrigEnabled);
    const bool priorityChanged = (mod.hasPriority && mod.priority != s.ctrlOrigPriority);
    if (!enabledChanged && !priorityChanged) return;

    bool ok = true;
    if (enabledChanged && mod.canToggle) {
        if (mod.source == integrations::mod_scanner::ModSource::ModLoader) {
            if (!integrations::modloader::SetModEnabled(mod.name, mod.enabled)) {
                mod.enabled = s.ctrlOrigEnabled;
                ok = false;
            }
        } else {
            bool target = mod.enabled;
            mod.enabled = s.ctrlOrigEnabled;
            if (!integrations::mod_scanner::SetExternalModEnabled(mod, target)) {
                ok = false;
            }
        }
    }
    if (priorityChanged && mod.hasPriority) {
        if (!integrations::modloader::SetModPriority(mod.name, mod.priority)) {
            mod.priority = s.ctrlOrigPriority;
            ok = false;
        }
    }

    s.ctrlOrigEnabled  = mod.enabled;
    s.ctrlOrigPriority = mod.priority;
    ApplyBrowserQuery();

    if (!ok) {
        SetStatus(ui::Loc("Ошибка сохранения настроек мода", "Failed to save mod settings"), th.textDanger);
        return;
    }

    if (mod.source == integrations::mod_scanner::ModSource::ModLoader && s.mlCfg.autoRefresh) {
        integrations::modloader::TriggerAutoRefreshPulse();
    }
    if (enabledChanged && mod.hasCleo && !mod.hasAsi && integrations::cleo::IsLiveReloadAvailable()) {
        modbus::QueueCleoReload(mod.rootPath.c_str(), mod.enabled);
        SetStatus(mod.enabled ? ui::Loc("Сохранено - CLEO запустится при выходе из паузы",
                                        "Saved - CLEO starts on resume")
                              : ui::Loc("Сохранено - CLEO остановится при выходе из паузы",
                                        "Saved - CLEO stops on resume"), th.textSuccess);
    } else if (enabledChanged && mod.hasAsi) {
        SetStatus(ui::Loc("Сохранено - применено будет после перезапуска",
                          "Saved - restart game to apply"), th.textWarning);
    } else {
        SetStatus(ui::Loc("Изменения сохранены", "Changes saved"), th.textSuccess);
    }
}

inline void DiscardModControlsChanges() {
    auto& s = State();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return;
    auto& mod    = s.allMods[static_cast<size_t>(s.activeModIdx)];
    mod.enabled  = s.ctrlOrigEnabled;
    mod.priority = s.ctrlOrigPriority;
    SetStatus(ui::Loc("Изменения сброшены", "Changes discarded"), ui::Theme().textWarning);
}

inline void SaveModLoaderSettingsChanges() {
    auto& s = State();
    const auto& th = ui::Theme();
    if (s.mlCfg.autoRefresh != s.mlOrigAutoRefresh) {
        integrations::modloader::SetConfigBool("AutoRefresh", s.mlCfg.autoRefresh);
    }
    if (s.mlCfg.enableLog != s.mlOrigEnableLog) {
        integrations::modloader::SetConfigBool("EnableLog", s.mlCfg.enableLog);
    }
    if (s.mlCfg.immediateFlush != s.mlOrigImmediateFlush) {
        integrations::modloader::SetConfigBool("ImmediateFlushLog", s.mlCfg.immediateFlush);
    }
    s.mlOrigAutoRefresh    = s.mlCfg.autoRefresh;
    s.mlOrigEnableLog      = s.mlCfg.enableLog;
    s.mlOrigImmediateFlush = s.mlCfg.immediateFlush;
    if (s.mlCfg.autoRefresh) integrations::modloader::TriggerAutoRefreshPulse();
    SetStatus(ui::Loc("Сохранено в config.ini", "Saved to config.ini"), th.textSuccess);
}

inline void DiscardModLoaderSettingsChanges() {
    auto& s = State();
    s.mlCfg.autoRefresh    = s.mlOrigAutoRefresh;
    s.mlCfg.enableLog      = s.mlOrigEnableLog;
    s.mlCfg.immediateFlush = s.mlOrigImmediateFlush;
    SetStatus(ui::Loc("Изменения сброшены", "Changes discarded"), ui::Theme().textWarning);
}

inline void SavePendingChanges() {
    auto& s = State();
    if (s.mode == ViewMode::IniEditor) {
        if (IsIniEditorDirty()) SaveAndReloadActiveDoc(true);
        if (IsModControlsDirty()) SaveModControlsChanges();
    } else if (s.mode == ViewMode::ModControls) {
        SaveModControlsChanges();
    } else if (s.mode == ViewMode::ModLoaderSettings) {
        SaveModLoaderSettingsChanges();
    }
}

inline void DiscardPendingChanges() {
    auto& s = State();
    if (s.mode == ViewMode::IniEditor) {
        if (s.activeDoc.loaded && s.activeDoc.IsDirty()) {
            s.activeDoc.RevertAll();
            SetStatus(ui::Loc("Изменения сброшены", "Changes discarded"), ui::Theme().textWarning);
        }
        if (IsModControlsDirty()) DiscardModControlsChanges();
    } else if (s.mode == ViewMode::ModControls) {
        DiscardModControlsChanges();
    } else if (s.mode == ViewMode::ModLoaderSettings) {
        DiscardModLoaderSettingsChanges();
    }
}

inline void OpenConfirmModal(PendingNav nav, int nextFile = 0) {
    auto& s = State();
    s.confirmActive   = true;
    s.confirmSel      = 0; // Default to "Yes" (Save)
    s.confirmHov      = -1;
    s.confirmNav      = nav;
    s.confirmNextFile = nextFile;
}

inline void ExecutePendingNav(PendingNav nav, int nextFile) {
    auto& s = State();
    if (nav == PendingNav::BackToBrowser) {
        ResetToBrowser(false);
    } else if (nav == PendingNav::BackToModControls) {
        s.mode           = ViewMode::ModControls;
        s.focusRight     = false;
        s.draggingSlider = false;
        s.textEditActive = false;
    } else if (nav == PendingNav::SwitchIniFile) {
        LoadActiveConfigFile(nextFile);
        s.leftCommitted = (!s.nonEmptySectionIndices.empty()) ? 1 : 0;
        s.rightSelected = 0;
        s.rightScroll   = 0;
        s.focusRight    = false;
    }
}

// ============================================================================
// Level 1: Browser List & Right Info Card Builders
// ============================================================================
inline std::vector<ui::MenuOptionItem> BuildBrowserItems() {
    EnsureScanned();
    const auto& s = State();
    std::vector<ui::MenuOptionItem> out;

    auto addRow = [&](const std::string& lbl, bool enabled, bool muted, modbus::VectorIcon icon = modbus::VectorIcon::None) {
        ui::MenuOptionItem it{};
        it.labelGame = lbl;
        it.enabled   = enabled;
        it.muted     = muted;
        it.leftIcon  = icon;
        out.push_back(std::move(it));
    };

    if (integrations::modloader::IsLoaded()) {
        addRow(ui::Loc("Настройки ModLoader", "ModLoader Settings"), true, false, modbus::VectorIcon::Settings);
    }
    addRow(ui::Loc("Пересканировать моды", "Rescan Mods"), true, false, modbus::VectorIcon::Reset);

    if (s.visibleModIndices.empty()) {
        addRow(ui::Loc("Нет подходящих модов", "No matching mods"), false, true);
        return out;
    }

    for (int idx : s.visibleModIndices) {
        const auto& m = s.allMods[static_cast<size_t>(idx)];
        const auto mIcon = !m.configFiles.empty() ? modbus::VectorIcon::Sliders : modbus::VectorIcon::Package;
        addRow(m.name, true, !m.enabled, mIcon);
    }
    return out;
}

inline void PopulateBrowserRightCard(int selIdx, ui::MenuInfoCard& card) {
    EnsureScanned();
    const auto& s   = State();
    const auto& th  = ui::Theme();
    const bool  rus = ui::UseRussianFlag();
    const int fixed = GetBrowserFixedRowCount();

    int activeCnt = 0, disabledCnt = 0, cfgCnt = 0, mlCnt = 0;
    for (const auto& m : s.allMods) {
        if (m.enabled) ++activeCnt; else ++disabledCnt;
        if (!m.configFiles.empty()) ++cfgCnt;
        if (m.source == integrations::mod_scanner::ModSource::ModLoader) ++mlCnt;
    }

    if (selIdx < fixed || s.visibleModIndices.empty()) {
        card.SetHeader(ui::Loc("МЕНЕДЖЕР МОДОВ", "MOD MANAGER"),
                       std::to_string(activeCnt) + " / " + std::to_string(s.allMods.size()));
        card.AddRow(ui::Loc("Включено", "Enabled"), std::to_string(activeCnt), th.textSuccess);
        card.AddRow(ui::Loc("Отключено", "Disabled"), std::to_string(disabledCnt), th.textCol);
        card.AddRow("ModLoader", std::to_string(mlCnt), th.textInfo);
        card.AddRow(ui::Loc("С конфигом", "With Config"), std::to_string(cfgCnt), th.textSelected);
        if (integrations::modloader::IsLoaded()) {
            card.AddRow(ui::Loc("Профиль", "Profile"), s.mlCfg.activeProfile, th.textCol);
        }
        if (!s.statusMsg.empty() && GetTickCount() < s.statusUntilMs) {
            card.AddRow(ui::Loc("Итог", "Status"), s.statusMsg, s.statusCol);
        }
        card.SetFooterNote(ui::Loc("ЛКМ/Enter - открыть", "LMB/Enter - open"));
        return;
    }

    int listPos = selIdx - fixed;
    if (listPos < 0 || listPos >= static_cast<int>(s.visibleModIndices.size())) return;
    const auto& mod = s.allMods[static_cast<size_t>(s.visibleModIndices[static_cast<size_t>(listPos)])];

    card.SetHeader(mod.name, mod.enabled ? ui::Loc("ВКЛ", "ON") : ui::Loc("ВЫКЛ", "OFF"));
    card.AddRow(ui::Loc("Статус", "Status"),
                mod.enabled ? ui::Loc("ВКЛ", "ON") : ui::Loc("ВЫКЛ", "OFF"),
                mod.enabled ? th.textSuccess : th.textDisabled);
    card.AddRow(ui::Loc("Источник", "Source"),
                integrations::mod_scanner::SourceDisplayName(mod.source, rus),
                mod.source == integrations::mod_scanner::ModSource::ModLoader ? th.textInfo : th.textNormal);
    if (mod.hasPriority) {
        card.AddRow(ui::Loc("Приоритет", "Priority"), std::to_string(mod.priority),
                    mod.priority != 50 ? th.textSelected : th.textNormal);
    }

    std::string cfgVal;
    if (mod.configFiles.empty()) {
        cfgVal = ui::Loc("Нет", "None");
    } else if (mod.configFiles.size() == 1) {
        cfgVal = mod.configFiles[0].relLabel;
    } else {
        cfgVal = std::to_string(mod.configFiles.size()) + ui::Loc(" файл.", " files");
    }
    card.AddRow(ui::Loc("Конфиг", "Config"), cfgVal,
                mod.configFiles.empty() ? th.textDisabled : th.textSelected);

    sa::CRGBA rlCol{};
    std::string rlTxt = FormatReloadShort(mod, s.mlCfg, rlCol);
    card.AddRow(ui::Loc("Обновление", "Reload"), rlTxt, rlCol);

    if (!s.statusMsg.empty() && GetTickCount() < s.statusUntilMs) {
        card.AddRow(ui::Loc("Итог", "Notice"), s.statusMsg, s.statusCol);
    }
    card.SetFooterNote(ui::Loc("ЛКМ/Enter - управление модом", "LMB/Enter - mod controls"));
}

// ============================================================================
// Level 2: ModControls Builders & Actions
// ============================================================================
inline void BuildModControlRows(std::vector<ControlItemRef>& outRefs, std::vector<ui::ConfigRow>& outUi) {
    outRefs.clear();
    outUi.clear();
    const auto& s  = State();
    const auto& th = ui::Theme();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return;
    const auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];

    // 1. Enabled toggle
    {
        outRefs.push_back({0});
        ui::ConfigRow r{};
        r.labelUtf8  = ui::Loc("Статус", "Enabled");
        r.leftIcon   = modbus::VectorIcon::Power;
        r.isToggle   = true;
        r.toggleOn   = mod.enabled;
        r.isDirty    = (mod.enabled != s.ctrlOrigEnabled);
        r.isDisabled = !mod.canToggle;
        r.valueUtf8  = mod.enabled ? ui::Loc("ВКЛ", "ON") : ui::Loc("ВЫКЛ", "OFF");
        outUi.push_back(std::move(r));
    }

    // 2. Priority slider (ModLoader mods only)
    if (mod.hasPriority) {
        outRefs.push_back({1});
        int maxP = std::max(100, s.mlCfg.priorityLimit);
        ui::ConfigRow r{};
        r.labelUtf8    = ui::Loc("Приоритет", "Priority");
        r.leftIcon     = modbus::VectorIcon::Sliders;
        r.hasSlider    = true;
        r.isDirty      = (mod.priority != s.ctrlOrigPriority);
        r.sliderFrac01 = std::clamp(static_cast<float>(mod.priority) / static_cast<float>(maxP), 0.0f, 1.0f);
        r.valueUtf8    = std::to_string(mod.priority);
        outUi.push_back(std::move(r));
    }

    // 3. Configure button (gray/disabled when mod has no .ini files!)
    {
        const bool hasIni = !mod.configFiles.empty();
        outRefs.push_back({2});
        ui::ConfigRow r{};
        r.labelUtf8   = ui::Loc("Настроить", "Configure");
        r.leftIcon    = modbus::VectorIcon::Settings;
        r.isActionBtn = hasIni;
        r.isDisabled  = !hasIni;
        r.valueUtf8   = hasIni ? ui::Loc("ОТКРЫТЬ", "OPEN") : ui::Loc("НЕТ", "NONE");
        r.valueCol    = hasIni ? th.textSuccess : th.textDisabled;
        outUi.push_back(std::move(r));
    }

    // 4. Refresh Live button
    {
        const bool canLive = CanLiveRefreshMod(mod, s.mlCfg);
        outRefs.push_back({3});
        ui::ConfigRow r{};
        r.labelUtf8   = ui::Loc("Обновить на лету", "Refresh Live");
        r.leftIcon    = modbus::VectorIcon::Reset;
        r.isActionBtn = canLive;
        r.isDisabled  = !canLive;
        r.valueUtf8   = canLive ? ui::Loc("ОБНОВИТЬ", "REFRESH") : ui::Loc("ПЕРЕЗАПУСК", "RESTART");
        r.valueCol    = canLive ? th.textInfo : th.textDisabled;
        outUi.push_back(std::move(r));
    }
}

inline void PopulateModControlsRightCard(const std::vector<ControlItemRef>& refs, ui::MenuInfoCard& card) {
    const auto& s   = State();
    const auto& th  = ui::Theme();
    const bool  rus = ui::UseRussianFlag();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return;
    const auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];

    card.SetHeader(ui::Loc("УПРАВЛЕНИЕ МОДОМ", "MOD CONTROLS"),
                   mod.enabled ? ui::Loc("ВКЛ", "ON") : ui::Loc("ВЫКЛ", "OFF"));

    int activeIdx = (s.ctrlHovered >= 0 && s.ctrlHovered < static_cast<int>(refs.size()))
                        ? s.ctrlHovered : s.ctrlSelected;
    if (activeIdx >= 0 && activeIdx < static_cast<int>(refs.size())) {
        int act = refs[static_cast<size_t>(activeIdx)].action;
        if (act == 0) {
            if (!mod.canToggle) {
                card.SetDescription(ui::Loc("Базовый плагин. Отдельные модули переключаются через кнопку Настроить.",
                                            "Core plugin. Individual modules can be toggled live via Configure."));
            } else if (mod.hasCleo && !mod.hasAsi && integrations::cleo::IsLiveReloadAvailable()) {
                card.SetDescription(ui::Loc("Включает или отключает мод. Скрипты CLEO обновятся на лету без перезапуска.",
                                            "Enables or disables this mod. CLEO scripts update live without restarting."));
            } else if (mod.source == integrations::mod_scanner::ModSource::ModLoader && !mod.hasAsi) {
                card.SetDescription(ui::Loc("Включает или отключает папку мода в modloader.ini.",
                                            "Enables or disables this mod folder in modloader.ini."));
            } else {
                card.SetDescription(ui::Loc("Включает или отключает мод. Для .asi файлов требуется перезапуск игры.",
                                            "Enables or disables this mod. Changes to .asi plugins apply after restart."));
            }
        } else if (act == 1) {
            card.SetDescription(ui::Loc("Более высокий приоритет перекрывает совпадающие файлы других модов.",
                                        "Higher priority overrides matching files from lower-priority mods."));
        } else if (act == 2) {
            card.SetDescription(mod.configFiles.empty()
                ? ui::Loc("У этой модификации нет .ini файлов настроек.",
                          "This modification has no .ini config files.")
                : ui::Loc("Открывает редактор .ini файлов с разделами и описаниями параметров.",
                          "Opens the .ini editor with files, sections, and comment descriptions."));
        } else if (act == 3) {
            card.SetDescription(CanLiveRefreshMod(mod, s.mlCfg)
                ? ui::Loc("Обновляет настройки или скрипты мода без перезапуска игры.",
                          "Refreshes mod settings or scripts live without restarting the game.")
                : ui::Loc("Этот .asi плагин читает настройки только при запуске игры.",
                          "This .asi plugin reads its config only on game startup."));
        }
    }

    card.AddRow(ui::Loc("Источник", "Source"),
                integrations::mod_scanner::SourceDisplayName(mod.source, rus),
                mod.source == integrations::mod_scanner::ModSource::ModLoader ? th.textInfo : th.textNormal);
    if (mod.hasPriority) {
        card.AddRow(ui::Loc("Приоритет", "Priority"), std::to_string(mod.priority), th.textSelected);
    }
    std::string cfgVal = mod.configFiles.empty()
        ? ui::Loc("Нет", "None")
        : (mod.configFiles.size() == 1 ? mod.configFiles[0].relLabel
                                       : std::to_string(mod.configFiles.size()) + ui::Loc(" файл.", " files"));
    card.AddRow(ui::Loc("Конфиг", "Config"), cfgVal,
                mod.configFiles.empty() ? th.textDisabled : th.textSelected);

    sa::CRGBA rlCol{};
    std::string rlTxt = FormatReloadShort(mod, s.mlCfg, rlCol);
    card.AddRow(ui::Loc("Обновление", "Reload"), rlTxt, rlCol);

    if (!s.statusMsg.empty() && GetTickCount() < s.statusUntilMs) {
        card.AddRow(ui::Loc("Итог", "Status"), s.statusMsg, s.statusCol);
    }
    card.SetFooterNote(ui::Loc("ПКМ/Backspace - назад к списку", "RMB/Backspace - back to list"));
}

// ============================================================================
// Level 3: IniEditor Right Rows & Description Panel Builders
// ============================================================================
inline void BuildIniRightRows(std::vector<IniRowRef>& outRefs, std::vector<ui::ConfigRow>& outUi) {
    outRefs.clear();
    outUi.clear();

    const auto& s  = State();
    const auto& th = ui::Theme();
    const bool rus = ui::UseRussianFlag();
    if (!s.activeDoc.loaded) return;

    const int secListIdx = s.leftCommitted - FirstSectionLeftRow();
    if (secListIdx < 0 || secListIdx >= static_cast<int>(s.nonEmptySectionIndices.size())) return;

    const int secIdx = s.nonEmptySectionIndices[static_cast<size_t>(secListIdx)];
    const auto& sec  = s.activeDoc.sections[static_cast<size_t>(secIdx)];
    std::string lastGroup;

    for (int ei : sec.entryIndices) {
        const auto& e = s.activeDoc.entries[static_cast<size_t>(ei)];

        if (!e.groupName.empty() && e.groupName != lastGroup) {
            lastGroup = e.groupName;
            IniRowRef gref{};
            gref.isGroupHeader = true;
            gref.groupTitle    = e.groupName;
            ui::ConfigRow gr{};
            gr.isGroupHeader = true;
            gr.labelUtf8     = e.groupName;
            outRefs.push_back(std::move(gref));
            outUi.push_back(std::move(gr));
        }

        IniRowRef ref{};
        ref.entryIdx = ei;

        ui::ConfigRow r{};
        r.labelUtf8    = e.displayLabel;
        r.isDirty      = e.IsDirty();
        r.isRestartTag = e.requiresRestart;
        r.valueUtf8    = integrations::ini_doc::IniDocument::FormatEntryValueDisplay(e, rus);

        using VT = integrations::ini_doc::ValueType;
        switch (e.type) {
            case VT::BoolInt:
            case VT::BoolWord: {
                r.isToggle = true;
                std::string low = integrations::ini_doc::detail::ToLowerAscii(e.value);
                r.toggleOn = (low == "1" || low == "true" || low == "yes" || low == "on");
                break;
            }
            case VT::Enum:
                r.isCyclable = true;
                r.valueCol   = th.textSelected;
                break;
            case VT::Int:
            case VT::Float:
                if (e.hasRange) {
                    r.hasSlider    = true;
                    r.sliderFrac01 = integrations::ini_doc::IniDocument::GetEntrySliderFrac(e);
                } else {
                    r.isCyclable = true;
                }
                break;
            case VT::ColorRgba: {
                uint8_t rgba[4] = {255, 255, 255, 255};
                if (integrations::ini_doc::detail::TryParseColorRgba(e.value, rgba)) {
                    r.hasSwatch = true;
                    r.swatchCol = {rgba[0], rgba[1], rgba[2], 255};
                }
                break;
            }
            default:
                r.valueCol = th.textNormal;
                break;
        }

        outRefs.push_back(std::move(ref));
        outUi.push_back(std::move(r));
    }
}

inline int FindNextSelectableIniRow(const std::vector<IniRowRef>& refs, int from, int dir) {
    int n = static_cast<int>(refs.size());
    if (n == 0) return 0;
    int idx = std::clamp(from, 0, n - 1);
    for (int step = 0; step < n; ++step) {
        idx = (idx + dir + n) % n;
        if (!refs[static_cast<size_t>(idx)].isGroupHeader) return idx;
    }
    return 0;
}

inline void ClampIniRightSelection(const std::vector<IniRowRef>& refs) {
    auto& s = State();
    int n = static_cast<int>(refs.size());
    if (n == 0) { s.rightSelected = 0; s.rightScroll = 0; return; }
    s.rightSelected = std::clamp(s.rightSelected, 0, n - 1);
    if (refs[static_cast<size_t>(s.rightSelected)].isGroupHeader) {
        s.rightSelected = FindNextSelectableIniRow(refs, s.rightSelected, 1);
    }
}

inline void PopulateIniDescriptionPanel(const std::vector<IniRowRef>& rightRefs, ui::DescriptionPanel& desc) {
    const auto& s  = State();
    const auto& th = ui::Theme();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return;
    const auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];

    std::string footerTxt;
    sa::CRGBA   footerCol = th.textCol;
    if (!s.statusMsg.empty() && GetTickCount() < s.statusUntilMs) {
        footerTxt = s.statusMsg;
        footerCol = s.statusCol;
    } else {
        footerTxt = s.focusRight
            ? ui::Loc("A/D - изменить   Enter - ввод   F5 - обновить",
                      "A/D - adjust   Enter - edit   F5 - reload")
            : ui::Loc("Enter/ЛКМ - раздел   ПКМ/Backspace - назад",
                      "Enter/LMB - section   RMB/Backspace - back");
    }

    sa::CRGBA badgeCol = th.textCol;
    std::string badgeTxt = FormatReloadShort(mod, s.mlCfg, badgeCol);

    int activeRight = (s.focusRight && s.rightHovered >= 0 &&
                       s.rightHovered < static_cast<int>(rightRefs.size()) &&
                       !rightRefs[static_cast<size_t>(s.rightHovered)].isGroupHeader)
                      ? s.rightHovered : s.rightSelected;

    if (activeRight >= 0 && activeRight < static_cast<int>(rightRefs.size())) {
        const auto& ref = rightRefs[static_cast<size_t>(activeRight)];
        if (ref.entryIdx >= 0 && ref.entryIdx < static_cast<int>(s.activeDoc.entries.size())) {
            const auto& e   = s.activeDoc.entries[static_cast<size_t>(ref.entryIdx)];
            const auto& sec = s.activeDoc.sections[static_cast<size_t>(e.sectionIdx)];
            std::string hdr = "[" + sec.name + "]  " + e.key;

            sa::CRGBA eBadgeCol = badgeCol;
            std::string eBadge  = badgeTxt;
            if (e.requiresRestart) {
                eBadge    = ui::Loc("ПЕРЕЗАПУСК", "RESTART");
                eBadgeCol = th.textWarning;
            }
            desc.SetHeader(hdr, eBadge, eBadgeCol);

            std::string meta;
            if (e.hasRange) {
                char rb[64];
                if (e.type == integrations::ini_doc::ValueType::Int) {
                    std::snprintf(rb, sizeof(rb), "%s: %.0f .. %.0f",
                                  ui::Loc("Диапазон", "Range").c_str(), e.minVal, e.maxVal);
                } else {
                    std::snprintf(rb, sizeof(rb), "%s: %.2f .. %.2f",
                                  ui::Loc("Диапазон", "Range").c_str(), e.minVal, e.maxVal);
                }
                meta = rb;
            }
            if (!e.dependsOn.empty()) {
                if (!meta.empty()) meta += "   -   ";
                meta += ui::Loc("Требует: ", "Requires: ") + e.dependsOn;
            }
            if (!meta.empty()) desc.SetMeta(meta);

            if (!e.description.empty()) {
                desc.SetBody(e.description);
            } else if (!sec.description.empty()) {
                desc.SetBody(sec.description);
            } else {
                desc.SetBody(ui::Loc("Текущее значение: ", "Current value: ") + e.value);
            }
            desc.SetFooter(footerTxt, footerCol);
            return;
        }
    }

    desc.SetHeader(s.activeDoc.loaded ? s.activeDoc.fileName : mod.name, badgeTxt, badgeCol);
    if (!s.activeDoc.headerComment.empty()) {
        desc.SetBody(s.activeDoc.headerComment);
    }
    desc.SetFooter(footerTxt, footerCol);
}

// ============================================================================
// Text Input Modal Helpers
// ============================================================================
inline void OpenTextEditorForEntry(int entryIdx) {
    auto& s = State();
    if (!s.activeDoc.loaded || entryIdx < 0 || entryIdx >= static_cast<int>(s.activeDoc.entries.size())) return;
    const auto& e = s.activeDoc.entries[static_cast<size_t>(entryIdx)];
    s.textEditActive   = true;
    s.textEditIsPrio   = false;
    s.textEditEntryIdx = entryIdx;
    s.textEditTitle    = e.displayLabel;
    s.textEditBuf      = e.value;
    s.prevTextEnter    = true;
    s.prevTextEsc      = true;
    s.prevTextBack     = true;
    if (auto* im = modbus::GetImGui(); im && im->popTypedChar) {
        uint32_t cp = 0;
        while (im->popTypedChar(&cp)) {}
    }
}

inline void OpenTextEditorForPriority() {
    auto& s = State();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return;
    s.textEditActive   = true;
    s.textEditIsPrio   = true;
    s.textEditEntryIdx = -1;
    s.textEditTitle    = ui::Loc("Приоритет", "Priority");
    s.textEditBuf      = std::to_string(s.allMods[static_cast<size_t>(s.activeModIdx)].priority);
    s.prevTextEnter    = true;
    s.prevTextEsc      = true;
    s.prevTextBack     = true;
    if (auto* im = modbus::GetImGui(); im && im->popTypedChar) {
        uint32_t cp = 0;
        while (im->popTypedChar(&cp)) {}
    }
}

inline void HandleTextEditInput() {
    auto& s = State();
    if (!s.textEditActive) return;

    auto* im = modbus::GetImGui();
    if (im && im->popTypedChar) {
        uint32_t cp = 0;
        while (im->popTypedChar(&cp)) {
            if (cp == 8) {
                if (!s.textEditBuf.empty()) {
                    while (!s.textEditBuf.empty() && (static_cast<unsigned char>(s.textEditBuf.back()) & 0xC0) == 0x80) {
                        s.textEditBuf.pop_back();
                    }
                    if (!s.textEditBuf.empty()) s.textEditBuf.pop_back();
                }
            } else if (cp >= 32 && cp < 0x10000 && s.textEditBuf.size() < 96) {
                if (s.textEditIsPrio && (cp < '0' || cp > '9')) continue;
                if (cp < 0x80) {
                    s.textEditBuf.push_back(static_cast<char>(cp));
                } else if (cp < 0x800) {
                    s.textEditBuf.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                    s.textEditBuf.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                } else {
                    s.textEditBuf.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                    s.textEditBuf.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                    s.textEditBuf.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                }
            }
        }
    }

    const bool enterNow = (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0;
    const bool escNow   = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    const bool rmbNow   = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    const bool backNow  = (GetAsyncKeyState(VK_BACK) & 0x8000) != 0;

    if (backNow && (!s.prevTextBack || GetTickCount() >= s.backRepeatAtMs)) {
        if (!im || !im->popTypedChar) {
            if (!s.textEditBuf.empty()) s.textEditBuf.pop_back();
        }
        s.backRepeatAtMs = GetTickCount() + (s.prevTextBack ? 65u : 320u);
    }

    if (enterNow && !s.prevTextEnter) {
        if (s.textEditIsPrio && s.activeModIdx >= 0 && s.activeModIdx < static_cast<int>(s.allMods.size())) {
            auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];
            int maxP  = std::max(100, s.mlCfg.priorityLimit);
            mod.priority = std::clamp(std::atoi(s.textEditBuf.c_str()), 0, maxP);
        } else if (s.textEditEntryIdx >= 0 && s.textEditEntryIdx < static_cast<int>(s.activeDoc.entries.size())) {
            auto& e = s.activeDoc.entries[static_cast<size_t>(s.textEditEntryIdx)];
            e.value = integrations::ini_doc::detail::Trim(s.textEditBuf);
        }
        s.textEditActive = false;
        sa::PlayFrontendSound(sa::SFX_SELECT);
    } else if ((escNow && !s.prevTextEsc) || rmbNow) {
        s.textEditActive = false;
        sa::PlayFrontendSound(sa::SFX_BACK);
    }

    s.prevTextEnter = enterNow;
    s.prevTextEsc   = escNow;
    s.prevTextBack  = backNow;
}

inline void ExecuteControlRowAction(const ControlItemRef& ref, int dir, bool activate, bool fastStep) {
    auto& s = State();
    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) return;
    auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];

    if (ref.action == 0) { // Enable / Disable (staged until Save or Confirm Modal!)
        if (!mod.canToggle) return;
        mod.enabled = !mod.enabled;
        sa::PlayFrontendSound(sa::SFX_SELECT);
        return;
    }

    if (ref.action == 1 && mod.hasPriority) { // Priority (staged until Save or Confirm Modal!)
        if (activate && dir == 0) {
            OpenTextEditorForPriority();
            sa::PlayFrontendSound(sa::SFX_SELECT);
            return;
        }
        if (dir != 0) {
            int maxP = std::max(100, s.mlCfg.priorityLimit);
            int np   = std::clamp(mod.priority + dir * (fastStep ? 5 : 1), 0, maxP);
            if (np != mod.priority) {
                mod.priority = np;
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }
        }
        return;
    }

    if (ref.action == 2 && activate) { // Configure (gray & inactive if no INI)
        if (mod.configFiles.empty()) return;
        OpenIniEditor();
        sa::PlayFrontendSound(sa::SFX_SELECT);
        return;
    }

    if (ref.action == 3 && activate) { // Refresh Live
        if (!CanLiveRefreshMod(mod, s.mlCfg)) return;
        if (IsModControlsDirty()) SaveModControlsChanges();
        else TriggerLiveReloadForMod(mod, nullptr);
        sa::PlayFrontendSound(sa::SFX_SELECT);
        return;
    }
}

inline void ExecuteIniRowAction(const IniRowRef& ref, int dir, bool activate, bool fastStep) {
    auto& s = State();
    if (!s.activeDoc.loaded || ref.entryIdx < 0 ||
        ref.entryIdx >= static_cast<int>(s.activeDoc.entries.size())) {
        return;
    }
    auto& e = s.activeDoc.entries[static_cast<size_t>(ref.entryIdx)];
    using VT = integrations::ini_doc::ValueType;

    if (activate && dir == 0) {
        if (e.type == VT::BoolInt || e.type == VT::BoolWord) {
            if (integrations::ini_doc::IniDocument::AdjustEntry(e, 1, false)) {
                sa::PlayFrontendSound(sa::SFX_SELECT);
            }
        } else if (e.type == VT::Enum) {
            if (integrations::ini_doc::IniDocument::AdjustEntry(e, 1, false)) {
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }
        } else {
            OpenTextEditorForEntry(ref.entryIdx);
            sa::PlayFrontendSound(sa::SFX_SELECT);
        }
        return;
    }

    if (dir != 0) {
        if (integrations::ini_doc::IniDocument::AdjustEntry(e, dir, fastStep)) {
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        }
    }
}

inline ui::MenuConfirmModal BuildConfirmModal() {
    const auto& s = State();
    ui::MenuConfirmModal modal;
    modal.SetTitle(ui::Loc("СОХРАНИТЬ ИЗМЕНЕНИЯ?", "SAVE CHANGES?"))
         .SetPrompt(ui::Loc("Сохранить измененные настройки перед выходом?",
                            "Save modified settings before leaving?"))
         .AddButton(ui::Loc("Да", "Yes"), false)
         .AddButton(ui::Loc("Нет", "No"), true)
         .SetSelection(s.confirmSel, s.confirmHov)
         .SetDimBackdrop(true)
         .SetLayer(modbus::UiLayer::HintBar);
    return modal;
}

// ============================================================================
// Main Render Entrypoint
// ============================================================================
inline void Render(uint8_t* /*mm*/, const ui::MenuShellMetrics& m) {
    EnsureScanned();
    auto& s = State();
    const auto& th = ui::Theme();

    // 1. LEVEL 1: BROWSER VIEW
    if (s.mode == ViewMode::Browser) {
        auto items = BuildBrowserItems();
        int count = static_cast<int>(items.size());
        s.browserSelected = std::clamp(s.browserSelected, 0, std::max(0, count - 1));

        const auto tbProps = s.query.BuildToolbarProps(s.toolbarHovered, -1);

        ui::MenuOptionList leftList;
        leftList.SetBounds(m.frameX, m.contentY, m.leftColW, m.contentH)
                .SetHeader(ui::Loc("МЕНЕДЖЕР МОДОВ", "MOD MANAGER"))
                .SetFilterSortToolbar(tbProps);
        int maxVis = leftList.GetMaxVisibleRows();
        if (s.browserSelected < s.browserScroll) s.browserScroll = s.browserSelected;
        if (s.browserSelected >= s.browserScroll + maxVis) s.browserScroll = s.browserSelected - maxVis + 1;
        s.browserScroll = std::clamp(s.browserScroll, 0, std::max(0, count - maxVis));

        char badge[32];
        std::snprintf(badge, sizeof(badge), "%d / %d",
                      static_cast<int>(s.visibleModIndices.size()),
                      static_cast<int>(s.allMods.size()));
        leftList.SetHeader(ui::Loc("МЕНЕДЖЕР МОДОВ", "MOD MANAGER"), badge)
                .SetFilterSortToolbar(tbProps)
                .SetSelection(s.browserSelected, s.browserHovered)
                .SetScrollOffset(s.browserScroll)
                .ClearItems();
        for (const auto& it : items) leftList.AddItem(it);
        leftList.Render();

        ui::MenuInfoCard rightCard;
        rightCard.SetBounds(m.rightColX, m.contentY, m.rightColW, m.contentH);
        PopulateBrowserRightCard(s.browserSelected, rightCard);
        rightCard.Render();

        ui::MenuFooterBar footer;
        footer.SetHints(
            ui::Loc("W/S - СПИСОК   A/D - ФИЛЬТР   Z/X - СОРТИРОВКА   ENTER - ОТКРЫТЬ",
                    "W/S - LIST   A/D - FILTER   Z/X - SORT   ENTER - OPEN"),
            ui::Loc("Q/E - ВКЛАДКИ   ПКМ/BACKSPACE - НАЗАД", "Q/E - TABS   RMB/BACKSPACE - BACK"));
        footer.Render();
        return;
    }

    // 2. MODLOADER GLOBAL SETTINGS VIEW
    if (s.mode == ViewMode::ModLoaderSettings) {
        const float gapY = 8.0f * m.sy;
        const float topH = m.contentH * 0.64f;
        const float botH = m.contentH - topH - gapY;

        ui::ConfigListPanel panel;
        panel.SetBounds(m.frameX, m.contentY, m.frameW, topH)
             .SetHeader(ui::Loc("НАСТРОЙКИ MODLOADER", "MODLOADER SETTINGS"), s.mlCfg.activeProfile)
             .SetSelection(s.mlSelected, s.mlHovered, true)
             .ClearRows();

        auto addToggle = [&](const std::string& lbl, bool val, bool dirty) {
            ui::ConfigRow r{};
            r.labelUtf8 = lbl;
            r.isToggle  = true;
            r.toggleOn  = val;
            r.isDirty   = dirty;
            r.valueUtf8 = val ? ui::Loc("ВКЛ", "ON") : ui::Loc("ВЫКЛ", "OFF");
            panel.AddRow(std::move(r));
        };
        addToggle(ui::Loc("Автообновление модов", "Auto-Refresh Mods"), s.mlCfg.autoRefresh, s.mlCfg.autoRefresh != s.mlOrigAutoRefresh);
        addToggle(ui::Loc("Ведение журнала", "Enable Logging"), s.mlCfg.enableLog, s.mlCfg.enableLog != s.mlOrigEnableLog);
        addToggle(ui::Loc("Мгновенная запись журнала", "Immediate Log Flush"), s.mlCfg.immediateFlush, s.mlCfg.immediateFlush != s.mlOrigImmediateFlush);
        {
            ui::ConfigRow r{};
            r.labelUtf8   = ui::Loc("Обновить модификации сейчас", "Refresh Modifications Now");
            r.leftIcon    = modbus::VectorIcon::Reset;
            r.isActionBtn = true;
            r.valueUtf8   = ui::Loc("ОБНОВИТЬ", "REFRESH");
            r.valueCol    = th.textSuccess;
            panel.AddRow(std::move(r));
        }
        panel.Render();

        ui::DescriptionPanel desc;
        desc.SetBounds(m.frameX, m.contentY + topH + gapY, m.frameW, botH);
        const char* descBodiesRus[4] = {
            "Отслеживает изменения в папке modloader и modloader.ini без перезапуска игры.",
            "Записывает диагностику загрузки модов в modloader.log.",
            "Сбрасывает каждую строку лога на диск сразу.",
            "Посылает сигнал ModLoader перечитать активные модификации."
        };
        const char* descBodiesEng[4] = {
            "Watches the modloader folder and modloader.ini to apply supported changes live.",
            "Writes mod loading diagnostics to modloader.log.",
            "Flushes every log line to disk immediately.",
            "Pulses modloader.ini so ModLoader refreshes active modifications."
        };
        int si = std::clamp(s.mlSelected, 0, 3);
        desc.SetHeader("MODLOADER", s.mlCfg.activeProfile, th.textInfo)
            .SetMeta(ui::Loc("Лимит приоритета: ", "Priority Limit: ") + std::to_string(s.mlCfg.priorityLimit) +
                     "  -  " + ui::Loc("Макс. лог: ", "Max Log: ") +
                     integrations::modloader::FormatBytesShort(s.mlCfg.maxLogSize))
            .SetBody(ui::Loc(descBodiesRus[si], descBodiesEng[si]));
        if (!s.statusMsg.empty() && GetTickCount() < s.statusUntilMs) {
            desc.SetFooter(s.statusMsg, s.statusCol);
        } else {
            desc.SetFooter(ui::Loc("ЛКМ/Enter - изменить   ПКМ/Backspace - назад",
                                   "LMB/Enter - toggle   RMB/Backspace - back"), th.textCol);
        }
        desc.Render();

        if (s.confirmActive) {
            BuildConfirmModal().Render();
        }

        ui::MenuFooterBar footer;
        footer.SetPendingChanges(IsModLoaderSettingsDirty() && !s.confirmActive)
              .SetHints(ui::Loc("W/S - СПИСОК   ЛКМ/F/ENTER - ИЗМЕНИТЬ", "W/S - LIST   LMB/F/ENTER - TOGGLE"),
                        ui::Loc("ПКМ/BACKSPACE - НАЗАД", "RMB/BACKSPACE - BACK"));
        footer.Render();
        return;
    }

    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) {
        ResetToBrowser();
        return;
    }
    const auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];

    // 3. LEVEL 2: MOD CONTROLS VIEW
    if (s.mode == ViewMode::ModControls) {
        std::vector<ControlItemRef> refs;
        std::vector<ui::ConfigRow>  rows;
        BuildModControlRows(refs, rows);
        int count = static_cast<int>(rows.size());
        s.ctrlSelected = std::clamp(s.ctrlSelected, 0, std::max(0, count - 1));

        ui::ConfigListPanel ctrlPanel;
        ctrlPanel.SetBounds(m.frameX, m.contentY, m.leftColW, m.contentH)
                 .SetHeader(mod.name, mod.enabled ? ui::Loc("ВКЛ", "ON") : ui::Loc("ВЫКЛ", "OFF"))
                 .SetSelection(s.ctrlSelected, s.ctrlHovered, true)
                 .ClearRows();
        for (const auto& r : rows) ctrlPanel.AddRow(r);
        ctrlPanel.Render();

        ui::MenuInfoCard rightCard;
        rightCard.SetBounds(m.rightColX, m.contentY, m.rightColW, m.contentH);
        PopulateModControlsRightCard(refs, rightCard);
        rightCard.Render();

        if (s.textEditActive) {
            ui::TextInputModal modal;
            modal.SetTitle(s.textEditTitle, mod.name)
                 .SetText(s.textEditBuf)
                 .SetPlaceholder(ui::Loc("Введите число...", "Enter value..."))
                 .SetMaxLength(16)
                 .SetLayer(modbus::UiLayer::HintBar)
                 .SetWidthScale(1.35f)
                 .SetCentered(true)
                 .SetHint(ui::Loc("Enter - сохранить   Esc / ПКМ - отмена",
                                  "Enter - save   Esc / RMB - cancel"))
                 .Render();
        }

        if (s.confirmActive) {
            BuildConfirmModal().Render();
        }

        ui::MenuFooterBar footer;
        footer.SetPendingChanges(IsModControlsDirty() && !s.confirmActive && !s.textEditActive)
              .SetHints(ui::Loc("W/S - ПУНКТ   A/D - ИЗМЕНИТЬ   ЛКМ/F/ENTER - ВЫБРАТЬ",
                                "W/S - ITEM   A/D - ADJUST   LMB/F/ENTER - SELECT"),
                        ui::Loc("ПКМ/BACKSPACE - НАЗАД", "RMB/BACKSPACE - BACK"));
        footer.Render();
        return;
    }

    // 4. LEVEL 3: INI EDITOR VIEW
    std::vector<ui::MenuOptionItem> leftItems;
    if (mod.configFiles.size() > 1) {
        ui::MenuOptionItem fp{};
        fp.labelGame  = ui::Loc("Файл", "File");
        fp.valueGame  = mod.configFiles[static_cast<size_t>(s.activeFileIdx)].relLabel;
        fp.valueColor = th.textInfo;
        fp.enabled    = true;
        fp.isCyclable = true;
        leftItems.push_back(std::move(fp));
    }
    for (int secIdx : s.nonEmptySectionIndices) {
        const auto& sec = s.activeDoc.sections[static_cast<size_t>(secIdx)];
        ui::MenuOptionItem si{};
        si.labelGame  = sec.name;
        si.valueGame  = std::to_string(sec.entryIndices.size());
        si.valueColor = th.textCol;
        si.enabled    = true;
        leftItems.push_back(std::move(si));
    }

    int leftCount = static_cast<int>(leftItems.size());
    s.leftSelected  = std::clamp(s.leftSelected,  0, std::max(0, leftCount - 1));
    s.leftCommitted = std::clamp(s.leftCommitted, 0, std::max(0, leftCount - 1));

    ui::MenuOptionList leftList;
    leftList.SetBounds(m.frameX, m.contentY, m.leftColW, m.contentH)
            .SetHeader(mod.name);
    int leftMaxVis = leftList.GetMaxVisibleRows();
    if (s.leftSelected < s.leftScroll) s.leftScroll = s.leftSelected;
    if (s.leftSelected >= s.leftScroll + leftMaxVis) s.leftScroll = s.leftSelected - leftMaxVis + 1;
    s.leftScroll = std::clamp(s.leftScroll, 0, std::max(0, leftCount - leftMaxVis));

    std::string leftBadge = std::to_string(s.nonEmptySectionIndices.size()) + ui::Loc(" разд.", " sec.");
    leftList.SetHeader(mod.name, leftBadge)
            .SetTwoColumnMode(true)
            .SetFocused(!s.focusRight)
            .SetCommitted(s.leftCommitted)
            .SetSelection(s.leftSelected, s.focusRight ? -1 : s.leftHovered)
            .SetScrollOffset(s.leftScroll)
            .ClearItems();
    for (const auto& it : leftItems) leftList.AddItem(it);
    leftList.Render();

    std::vector<IniRowRef>     rightRefs;
    std::vector<ui::ConfigRow> rightRows;
    BuildIniRightRows(rightRefs, rightRows);
    ClampIniRightSelection(rightRefs);

    const float gapY  = 7.0f * m.sy;
    const float listH = m.contentH * 0.67f;
    const float descH = m.contentH - listH - gapY;

    ui::ConfigListPanel cfgList;
    cfgList.SetBounds(m.rightColX, m.contentY, m.rightColW, listH);
    int rightMaxVis = cfgList.GetMaxVisibleRows();
    int rightCount  = static_cast<int>(rightRows.size());
    if (s.rightSelected < s.rightScroll) s.rightScroll = s.rightSelected;
    if (s.rightSelected >= s.rightScroll + rightMaxVis) s.rightScroll = s.rightSelected - rightMaxVis + 1;
    s.rightScroll = std::clamp(s.rightScroll, 0, std::max(0, rightCount - rightMaxVis));

    std::string rightHdr = s.activeDoc.loaded ? s.activeDoc.fileName : mod.name;
    std::string rightSub;
    if (s.leftCommitted >= FirstSectionLeftRow()) {
        int sl = s.leftCommitted - FirstSectionLeftRow();
        if (sl >= 0 && sl < static_cast<int>(s.nonEmptySectionIndices.size())) {
            const auto& sec = s.activeDoc.sections[static_cast<size_t>(s.nonEmptySectionIndices[static_cast<size_t>(sl)])];
            rightHdr = "[" + sec.name + "]";
            if (!sec.description.empty()) {
                size_t nl = sec.description.find('\n');
                rightSub = (nl != std::string::npos) ? sec.description.substr(0, nl) : sec.description;
            }
        }
    }
    std::string rightBadge = s.activeDoc.loaded ? s.activeDoc.fileName : "";
    cfgList.SetHeader(rightHdr, rightBadge)
           .SetSubheader(rightSub)
           .SetSelection(s.rightSelected, s.focusRight ? s.rightHovered : -1, s.focusRight)
           .SetScrollOffset(s.rightScroll)
           .ClearRows();
    for (const auto& r : rightRows) cfgList.AddRow(r);
    cfgList.Render();

    ui::DescriptionPanel desc;
    desc.SetBounds(m.rightColX, m.contentY + listH + gapY, m.rightColW, descH);
    PopulateIniDescriptionPanel(rightRefs, desc);
    desc.Render();

    if (s.textEditActive) {
        ui::TextInputModal modal;
        modal.SetTitle(s.textEditTitle, s.activeDoc.fileName)
             .SetText(s.textEditBuf)
             .SetPlaceholder(ui::Loc("Введите значение...", "Enter value..."))
             .SetMaxLength(96)
             .SetLayer(modbus::UiLayer::HintBar)
             .SetWidthScale(1.45f)
             .SetCentered(true)
             .SetHint(ui::Loc("Enter - сохранить и применить   Esc / ПКМ - отмена",
                              "Enter - save & apply   Esc / RMB - cancel"))
             .Render();
    }

    if (s.confirmActive) {
        BuildConfirmModal().Render();
    }

    ui::MenuFooterBar footer;
    footer.SetPendingChanges(IsIniEditorDirty() && !s.confirmActive && !s.textEditActive)
          .SetHints(
        s.focusRight
            ? ui::Loc("W/S - ПУНКТ   A/D - ИЗМЕНИТЬ   ENTER - ВВОД",
                      "W/S - ITEM   A/D - ADJUST   ENTER - EDIT")
            : ui::Loc("W/S - РАЗДЕЛЫ   ENTER/ЛКМ - ПАРАМЕТРЫ",
                      "W/S - SECTIONS   ENTER/LMB - SETTINGS"),
        ui::Loc("ПКМ/BACKSPACE - НАЗАД", "RMB/BACKSPACE - BACK"));
    footer.Render();
}

// ============================================================================
// Main Input Entrypoint (returns true if caller should exit Mods tab!)
// ============================================================================
inline bool HandleInput(uint8_t* /*mm*/, const ui::MenuShellMetrics& m,
                        float mx, float my, bool lmbDown, bool justLmb, bool justRmb,
                        bool wheelUp, bool wheelDown,
                        bool repUp, bool repDown, bool repLeft, bool repRight,
                        bool justPgUp, bool justPgDn,
                        bool justAccept, bool justBack, bool justEsc) {
    EnsureScanned();
    auto& s = State();

    if (s.textEditActive) {
        HandleTextEditInput();
        return false;
    }

    const bool fastStep = ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
    const bool f5Down   = ((GetAsyncKeyState(VK_F5) & 0x8000) != 0);
    const bool rDown    = ((GetAsyncKeyState('R') & 0x8000) != 0);
    const bool zDown    = ((GetAsyncKeyState('Z') & 0x8000) != 0);
    const bool xDown    = ((GetAsyncKeyState('X') & 0x8000) != 0);
    static bool s_prevF5 = false, s_prevR = false, s_prevZ = false, s_prevX = false;
    auto* imApi = modbus::GetImGui();
    const bool hintSave    = imApi && imApi->consumeHintClick(modbus::HINT_SAVE_SETTINGS);
    const bool hintDiscard = imApi && imApi->consumeHintClick(modbus::HINT_DISCARD_SETTINGS);
    const bool f5Edge = (f5Down && !s_prevF5) || hintSave;
    const bool rEdge  = (rDown  && !s_prevR)  || hintDiscard;
    const bool zEdge  = zDown && !s_prevZ;
    const bool xEdge  = xDown && !s_prevX;
    s_prevF5 = f5Down;
    s_prevR  = rDown;
    s_prevZ  = zDown;
    s_prevX  = xDown;

    // ------------------------------------------------------------------------
    // 0. UNSAVED-CHANGES CONFIRMATION MODAL INPUT
    // ------------------------------------------------------------------------
    if (s.confirmActive) {
        auto modal = BuildConfirmModal();
        s.confirmHov = modbus::IsGamepadPromptMode() ? -1 : modal.HitTestButton(mx, my);
        if (repLeft || repUp) {
            s.confirmSel = (s.confirmSel + 1) % 2;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (repRight || repDown) {
            s.confirmSel = (s.confirmSel + 1) % 2;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (justAccept || (justLmb && s.confirmHov >= 0)) {
            int chosen = (justLmb && s.confirmHov >= 0) ? s.confirmHov : s.confirmSel;
            ui::MarkUiCommitFlash();
            if (chosen == 0) {
                // Yes -> Save & apply live, then navigate!
                if (s.mode == ViewMode::IniEditor)              SaveAndReloadActiveDoc(true);
                else if (s.mode == ViewMode::ModControls)       SaveModControlsChanges();
                else if (s.mode == ViewMode::ModLoaderSettings) SaveModLoaderSettingsChanges();
                sa::PlayFrontendSound(sa::SFX_SELECT);
            } else {
                // No -> Discard changes, then navigate!
                if (s.mode == ViewMode::IniEditor) {
                    if (s.activeDoc.loaded) s.activeDoc.RevertAll();
                } else if (s.mode == ViewMode::ModControls) {
                    DiscardModControlsChanges();
                } else if (s.mode == ViewMode::ModLoaderSettings) {
                    DiscardModLoaderSettingsChanges();
                }
                sa::PlayFrontendSound(sa::SFX_BACK);
            }
            PendingNav nav = s.confirmNav;
            int nextFile   = s.confirmNextFile;
            s.confirmActive = false;
            s.confirmNav    = PendingNav::None;
            ExecutePendingNav(nav, nextFile);
        } else if (justBack || justRmb || justEsc) {
            s.confirmActive = false;
            s.confirmNav    = PendingNav::None;
            sa::PlayFrontendSound(sa::SFX_BACK);
        }
        return false;
    }

    // ------------------------------------------------------------------------
    // 1. LEVEL 1: BROWSER VIEW INPUT
    // ------------------------------------------------------------------------
    if (s.mode == ViewMode::Browser) {
        auto items = BuildBrowserItems();
        int count = static_cast<int>(items.size());
        const int fixed = GetBrowserFixedRowCount();
        const auto tbProps = s.query.BuildToolbarProps(-1, -1);

        ui::MenuOptionList leftList;
        leftList.SetBounds(m.frameX, m.contentY, m.leftColW, m.contentH)
                .SetHeader(ui::Loc("МЕНЕДЖЕР МОДОВ", "MOD MANAGER"))
                .SetFilterSortToolbar(tbProps)
                .SetScrollOffset(s.browserScroll)
                .ClearItems();
        for (const auto& it : items) leftList.AddItem(it);

        int tbDir = 1;
        s.toolbarHovered = modbus::IsGamepadPromptMode() ? -1 : leftList.HitTestToolbar(mx, my, &tbDir);
        s.browserHovered = (s.toolbarHovered >= 0 || modbus::IsGamepadPromptMode()) ? -1 : leftList.HitTestRow(mx, my);

        // Mouse click on Filter / Sort toolbar pills (LMB = cycle forward/arrow-dir, RMB = cycle backward)
        if (s.toolbarHovered >= 0 && (justLmb || justRmb)) {
            int dir = justRmb ? -1 : tbDir;
            if (s.toolbarHovered == 0) {
                s.query.CycleFilter(dir);
            } else {
                s.query.CycleSort(dir);
            }
            ApplyBrowserQuery();
            s.browserSelected = std::min(s.browserSelected, std::max(0, fixed + static_cast<int>(s.visibleModIndices.size()) - 1));
            s.browserScroll   = 0;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
            return false;
        }

        // Keyboard shortcuts: A/D = Filter, Z/X = Sort, F5 = Rescan
        if (repLeft || repRight) {
            s.query.CycleFilter(repRight ? 1 : -1);
            ApplyBrowserQuery();
            s.browserSelected = std::min(s.browserSelected, std::max(0, fixed + static_cast<int>(s.visibleModIndices.size()) - 1));
            s.browserScroll   = 0;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (zEdge || xEdge) {
            s.query.CycleSort(xEdge ? 1 : -1);
            ApplyBrowserQuery();
            s.browserSelected = std::min(s.browserSelected, std::max(0, fixed + static_cast<int>(s.visibleModIndices.size()) - 1));
            s.browserScroll   = 0;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (f5Edge) {
            EnsureScanned(true);
            SetStatus(ui::Loc("Список модов обновлен", "Mod list refreshed"), ui::Theme().textSuccess);
            sa::PlayFrontendSound(sa::SFX_SELECT);
        }

        if (count > 0) {
            if (repUp || wheelUp) {
                s.browserSelected = (s.browserSelected - 1 + count) % count;
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            } else if (repDown || wheelDown) {
                s.browserSelected = (s.browserSelected + 1) % count;
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            } else if (justPgUp) {
                s.browserSelected = std::max(0, s.browserSelected - 6);
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            } else if (justPgDn) {
                s.browserSelected = std::min(count - 1, s.browserSelected + 6);
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }

            if (justAccept || (justLmb && s.browserHovered >= 0)) {
                int tgt = (justLmb && s.browserHovered >= 0) ? s.browserHovered : s.browserSelected;
                s.browserSelected = tgt;
                ui::MarkUiCommitFlash();
                if (integrations::modloader::IsLoaded() && tgt == 0) {
                    OpenModLoaderSettings();
                    sa::PlayFrontendSound(sa::SFX_SELECT);
                } else if (tgt == fixed - 1) {
                    EnsureScanned(true);
                    SetStatus(ui::Loc("Список модов обновлен", "Mod list refreshed"), ui::Theme().textSuccess);
                    sa::PlayFrontendSound(sa::SFX_SELECT);
                } else if (tgt >= fixed && !s.visibleModIndices.empty()) {
                    int listPos = tgt - fixed;
                    if (listPos >= 0 && listPos < static_cast<int>(s.visibleModIndices.size())) {
                        OpenModControls(s.visibleModIndices[static_cast<size_t>(listPos)]);
                        sa::PlayFrontendSound(sa::SFX_SELECT);
                    }
                }
            }
        }

        if (justBack || justRmb || justEsc) {
            return true;
        }
        return false;
    }

    // ------------------------------------------------------------------------
    // 2. MODLOADER GLOBAL SETTINGS VIEW INPUT
    // ------------------------------------------------------------------------
    if (s.mode == ViewMode::ModLoaderSettings) {
        if (f5Edge && IsModLoaderSettingsDirty()) {
            SaveModLoaderSettingsChanges();
            sa::PlayFrontendSound(sa::SFX_SELECT);
            return false;
        }
        if (rEdge && IsModLoaderSettingsDirty()) {
            DiscardModLoaderSettingsChanges();
            sa::PlayFrontendSound(sa::SFX_BACK);
            return false;
        }

        const float topH = m.contentH * 0.64f;
        ui::ConfigListPanel panel;
        panel.SetBounds(m.frameX, m.contentY, m.frameW, topH)
             .SetHeader(ui::Loc("НАСТРОЙКИ MODLOADER", "MODLOADER SETTINGS"));
        for (int i = 0; i < 4; ++i) { ui::ConfigRow r{}; panel.AddRow(r); }
        s.mlHovered = modbus::IsGamepadPromptMode() ? -1 : panel.HitTestRow(mx, my);

        if (repUp || wheelUp) {
            s.mlSelected = (s.mlSelected + 3) % 4;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (repDown || wheelDown) {
            s.mlSelected = (s.mlSelected + 1) % 4;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        }

        if (justAccept || repLeft || repRight || (justLmb && s.mlHovered >= 0)) {
            int tgt = (justLmb && s.mlHovered >= 0) ? s.mlHovered : s.mlSelected;
            s.mlSelected = tgt;
            if (tgt == 0) {
                s.mlCfg.autoRefresh = !s.mlCfg.autoRefresh;
                sa::PlayFrontendSound(sa::SFX_SELECT);
            } else if (tgt == 1) {
                s.mlCfg.enableLog = !s.mlCfg.enableLog;
                sa::PlayFrontendSound(sa::SFX_SELECT);
            } else if (tgt == 2) {
                s.mlCfg.immediateFlush = !s.mlCfg.immediateFlush;
                sa::PlayFrontendSound(sa::SFX_SELECT);
            } else if (tgt == 3) {
                if (IsModLoaderSettingsDirty()) SaveModLoaderSettingsChanges();
                integrations::modloader::TriggerAutoRefreshPulse();
                SetStatus(ui::Loc("Отправлен сигнал обновления ModLoader", "ModLoader refresh signaled"), ui::Theme().textSuccess);
                sa::PlayFrontendSound(sa::SFX_SELECT);
            }
        }

        if (justBack || justRmb || justEsc) {
            if (IsModLoaderSettingsDirty()) {
                OpenConfirmModal(PendingNav::BackToBrowser);
                sa::PlayFrontendSound(sa::SFX_SELECT);
            } else {
                s.mode = ViewMode::Browser;
                sa::PlayFrontendSound(sa::SFX_BACK);
            }
        }
        return false;
    }

    if (s.activeModIdx < 0 || s.activeModIdx >= static_cast<int>(s.allMods.size())) {
        ResetToBrowser();
        return false;
    }
    auto& mod = s.allMods[static_cast<size_t>(s.activeModIdx)];

    // ------------------------------------------------------------------------
    // 3. LEVEL 2: MOD CONTROLS VIEW INPUT
    // ------------------------------------------------------------------------
    if (s.mode == ViewMode::ModControls) {
        if (f5Edge && IsModControlsDirty()) {
            SaveModControlsChanges();
            sa::PlayFrontendSound(sa::SFX_SELECT);
            return false;
        }
        if (rEdge && IsModControlsDirty()) {
            DiscardModControlsChanges();
            sa::PlayFrontendSound(sa::SFX_BACK);
            return false;
        }

        std::vector<ControlItemRef> refs;
        std::vector<ui::ConfigRow>  rows;
        BuildModControlRows(refs, rows);
        int count = static_cast<int>(rows.size());
        s.ctrlSelected = std::clamp(s.ctrlSelected, 0, std::max(0, count - 1));

        ui::ConfigListPanel ctrlPanel;
        ctrlPanel.SetBounds(m.frameX, m.contentY, m.leftColW, m.contentH)
                 .SetHeader(mod.name);
        for (const auto& r : rows) ctrlPanel.AddRow(r);

        // Priority slider dragging (staged until Save or Confirm Modal!)
        if (!lmbDown) {
            s.ctrlDraggingSlider = false;
        } else if (s.ctrlDraggingSlider && mod.hasPriority) {
            float frac = -1.0f;
            ctrlPanel.HitTestRow(mx, my, &frac, nullptr);
            if (frac < 0.0f) {
                float sw, sh, xScale, sy;
                ui::GetScreenScales(sw, sh, xScale, sy);
                const float rightPad  = 13.0f * xScale;
                const float valRightX = m.frameX + m.leftColW - rightPad;
                const float numW      = 34.0f * xScale;
                const float barW      = std::min(78.0f * xScale, m.leftColW * 0.28f);
                const float barX      = valRightX - numW - barW;
                frac = std::clamp((mx - barX) / std::max(1.0f, barW), 0.0f, 1.0f);
            }
            int maxP = std::max(100, s.mlCfg.priorityLimit);
            mod.priority = std::clamp(static_cast<int>(std::lround(frac * static_cast<float>(maxP))), 0, maxP);
            return false;
        }

        float hitSliderFrac = -1.0f;
        s.ctrlHovered = modbus::IsGamepadPromptMode() ? -1 : ctrlPanel.HitTestRow(mx, my, &hitSliderFrac, nullptr);

        if (count > 0) {
            if (repUp || wheelUp) {
                s.ctrlSelected = (s.ctrlSelected - 1 + count) % count;
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            } else if (repDown || wheelDown) {
                s.ctrlSelected = (s.ctrlSelected + 1) % count;
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }

            if (repLeft || repRight) {
                ui::MarkUiCommitFlash();
                ExecuteControlRowAction(refs[static_cast<size_t>(s.ctrlSelected)], repRight ? 1 : -1, false, fastStep);
            } else if (justLmb && s.ctrlHovered >= 0 && s.ctrlHovered < count) {
                s.ctrlSelected = s.ctrlHovered;
                ui::MarkUiCommitFlash();
                const auto& ref = refs[static_cast<size_t>(s.ctrlSelected)];
                if (hitSliderFrac >= 0.0f && rows[static_cast<size_t>(s.ctrlSelected)].hasSlider && mod.hasPriority) {
                    s.ctrlDraggingSlider = true;
                    int maxP = std::max(100, s.mlCfg.priorityLimit);
                    mod.priority = std::clamp(static_cast<int>(std::lround(hitSliderFrac * static_cast<float>(maxP))), 0, maxP);
                    sa::PlayFrontendSound(sa::SFX_SCROLL);
                } else {
                    ExecuteControlRowAction(ref, 0, true, fastStep);
                }
            } else if (justAccept) {
                ui::MarkUiCommitFlash();
                ExecuteControlRowAction(refs[static_cast<size_t>(s.ctrlSelected)], 0, true, fastStep);
            }
        }

        if (justBack || justRmb || justEsc) {
            if (IsModControlsDirty()) {
                OpenConfirmModal(PendingNav::BackToBrowser);
                sa::PlayFrontendSound(sa::SFX_SELECT);
            } else {
                ResetToBrowser(false);
                sa::PlayFrontendSound(sa::SFX_BACK);
            }
        }
        return false;
    }

    // ------------------------------------------------------------------------
    // 4. LEVEL 3: INI EDITOR VIEW INPUT
    // ------------------------------------------------------------------------
    if (f5Edge) {
        SaveAndReloadActiveDoc(true);
        sa::PlayFrontendSound(sa::SFX_SELECT);
        return false;
    }
    if (rEdge && IsIniEditorDirty()) {
        s.activeDoc.RevertAll();
        SetStatus(ui::Loc("Изменения сброшены", "Changes discarded"), ui::Theme().textWarning);
        sa::PlayFrontendSound(sa::SFX_BACK);
        return false;
    }

    const int leftCount = FirstSectionLeftRow() + static_cast<int>(s.nonEmptySectionIndices.size());
    ui::MenuOptionList leftList;
    leftList.SetBounds(m.frameX, m.contentY, m.leftColW, m.contentH)
            .SetHeader(mod.name)
            .SetScrollOffset(s.leftScroll);
    for (int i = 0; i < leftCount; ++i) {
        ui::MenuOptionItem it{};
        leftList.AddItem(it);
    }

    std::vector<IniRowRef>     rightRefs;
    std::vector<ui::ConfigRow> rightRows;
    BuildIniRightRows(rightRefs, rightRows);
    ClampIniRightSelection(rightRefs);

    const float listH = m.contentH * 0.67f;
    ui::ConfigListPanel cfgList;
    cfgList.SetBounds(m.rightColX, m.contentY, m.rightColW, listH)
           .SetHeader("H")
           .SetScrollOffset(s.rightScroll);
    if (s.leftCommitted >= FirstSectionLeftRow()) {
        int sl = s.leftCommitted - FirstSectionLeftRow();
        if (sl >= 0 && sl < static_cast<int>(s.nonEmptySectionIndices.size())) {
            const auto& sec = s.activeDoc.sections[static_cast<size_t>(s.nonEmptySectionIndices[static_cast<size_t>(sl)])];
            if (!sec.description.empty()) cfgList.SetSubheader("S");
        }
    }
    for (const auto& r : rightRows) cfgList.AddRow(r);

    // Handle active slider dragging (staged in activeDoc until Save or Confirm Modal!)
    if (!lmbDown) {
        s.draggingSlider    = false;
        s.draggingRow       = -1;
        s.sliderPendingSave = false;
    } else if (s.draggingSlider && s.draggingRow >= 0 && s.draggingRow < static_cast<int>(rightRefs.size())) {
        float frac = -1.0f;
        cfgList.HitTestRow(mx, my, &frac, nullptr);
        if (frac < 0.0f) {
            float sw, sh, xScale, sy;
            ui::GetScreenScales(sw, sh, xScale, sy);
            const float rightPad  = 13.0f * xScale;
            const float valRightX = m.rightColX + m.rightColW - rightPad;
            const float numW      = 34.0f * xScale;
            const float barW      = std::min(78.0f * xScale, m.rightColW * 0.28f);
            const float barX      = valRightX - numW - barW;
            frac = std::clamp((mx - barX) / std::max(1.0f, barW), 0.0f, 1.0f);
        }
        const auto& ref = rightRefs[static_cast<size_t>(s.draggingRow)];
        if (ref.entryIdx >= 0 && ref.entryIdx < static_cast<int>(s.activeDoc.entries.size())) {
            auto& e = s.activeDoc.entries[static_cast<size_t>(ref.entryIdx)];
            if (integrations::ini_doc::IniDocument::SetEntryFromSliderFrac(e, frac)) {
                s.sliderPendingSave = true;
            }
        }
        return false;
    }

    float hitSliderFrac = -1.0f;
    int   hitArrowDir   = 0;
    s.leftHovered  = modbus::IsGamepadPromptMode() ? -1 : leftList.HitTestRow(mx, my);
    s.rightHovered = modbus::IsGamepadPromptMode() ? -1 : cfgList.HitTestRow(mx, my, &hitSliderFrac, &hitArrowDir);

    if (wheelUp || wheelDown) {
        int dir = wheelDown ? 1 : -1;
        if (s.focusRight) {
            if (!rightRefs.empty()) {
                s.rightSelected = FindNextSelectableIniRow(rightRefs, s.rightSelected, dir);
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }
        } else if (leftCount > 0) {
            s.leftSelected  = (s.leftSelected + dir + leftCount) % leftCount;
            if (!ModHasMultiFiles() || s.leftSelected > 0) {
                s.leftCommitted = s.leftSelected;
                s.rightSelected = 0;
                s.rightScroll   = 0;
            }
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        }
        return false;
    }

    if (justLmb && s.leftHovered >= 0 && s.leftHovered < leftCount) {
        const bool wasSame = (!s.focusRight && s.leftHovered == s.leftSelected && s.leftHovered == s.leftCommitted);
        s.leftSelected = s.leftHovered;
        if (ModHasMultiFiles() && s.leftSelected == 0) {
            int n = static_cast<int>(mod.configFiles.size());
            int nextIdx = (s.activeFileIdx + 1) % n;
            if (IsIniEditorDirty()) {
                OpenConfirmModal(PendingNav::SwitchIniFile, nextIdx);
                sa::PlayFrontendSound(sa::SFX_SELECT);
            } else {
                LoadActiveConfigFile(nextIdx);
                s.leftCommitted = (!s.nonEmptySectionIndices.empty()) ? 1 : 0;
                s.rightSelected = 0;
                s.rightScroll   = 0;
                s.focusRight    = false;
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }
        } else if (wasSame) {
            // 2nd click on already-selected section -> commit & activate Right settings panel (matches Controls Studio!)
            s.leftCommitted = s.leftSelected;
            s.focusRight    = true;
            ClampIniRightSelection(rightRefs);
            sa::PlayFrontendSound(sa::SFX_SELECT);
        } else {
            // 1st click on section (or clicking Left while Right was active) -> select & preview on Left!
            s.leftCommitted = s.leftSelected;
            s.rightSelected = 0;
            s.rightScroll   = 0;
            s.focusRight    = false;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        }
        return false;
    }

    if (justLmb && s.rightHovered >= 0 && s.rightHovered < static_cast<int>(rightRefs.size())) {
        if (!s.focusRight) {
            // 1st click on inactive Right panel activates Right column & focuses clicked row without accidental toggle!
            s.focusRight    = true;
            s.rightSelected = s.rightHovered;
            sa::PlayFrontendSound(sa::SFX_SELECT);
            return false;
        }
        s.rightSelected = s.rightHovered;
        const auto& ref = rightRefs[static_cast<size_t>(s.rightSelected)];
        ui::MarkUiCommitFlash();

        if (hitSliderFrac >= 0.0f && rightRows[static_cast<size_t>(s.rightSelected)].hasSlider) {
            s.draggingSlider = true;
            s.draggingRow    = s.rightSelected;
            if (ref.entryIdx >= 0 && ref.entryIdx < static_cast<int>(s.activeDoc.entries.size())) {
                auto& e = s.activeDoc.entries[static_cast<size_t>(ref.entryIdx)];
                if (integrations::ini_doc::IniDocument::SetEntryFromSliderFrac(e, hitSliderFrac)) {
                    s.sliderPendingSave = true;
                }
            }
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (hitArrowDir != 0) {
            ExecuteIniRowAction(ref, hitArrowDir, false, fastStep);
        } else {
            ExecuteIniRowAction(ref, 0, true, fastStep);
        }
        return false;
    }

    if (!s.focusRight) {
        if (leftCount > 0) {
            if (repUp) {
                s.leftSelected = (s.leftSelected - 1 + leftCount) % leftCount;
                if (!ModHasMultiFiles() || s.leftSelected > 0) {
                    s.leftCommitted = s.leftSelected;
                    s.rightSelected = 0;
                    s.rightScroll   = 0;
                }
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            } else if (repDown) {
                s.leftSelected = (s.leftSelected + 1) % leftCount;
                if (!ModHasMultiFiles() || s.leftSelected > 0) {
                    s.leftCommitted = s.leftSelected;
                    s.rightSelected = 0;
                    s.rightScroll   = 0;
                }
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            } else if (justPgUp) {
                s.leftSelected = std::max(0, s.leftSelected - 5);
                if (!ModHasMultiFiles() || s.leftSelected > 0) {
                    s.leftCommitted = s.leftSelected;
                    s.rightSelected = 0;
                    s.rightScroll   = 0;
                }
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            } else if (justPgDn) {
                s.leftSelected = std::min(leftCount - 1, s.leftSelected + 5);
                if (!ModHasMultiFiles() || s.leftSelected > 0) {
                    s.leftCommitted = s.leftSelected;
                    s.rightSelected = 0;
                    s.rightScroll   = 0;
                }
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }

            if (ModHasMultiFiles() && s.leftSelected == 0 && (repLeft || repRight)) {
                int n = static_cast<int>(mod.configFiles.size());
                int nextIdx = (s.activeFileIdx + (repRight ? 1 : -1) + n) % n;
                if (IsIniEditorDirty()) {
                    OpenConfirmModal(PendingNav::SwitchIniFile, nextIdx);
                    sa::PlayFrontendSound(sa::SFX_SELECT);
                } else {
                    LoadActiveConfigFile(nextIdx);
                    s.leftCommitted = (!s.nonEmptySectionIndices.empty()) ? 1 : 0;
                    s.rightSelected = 0;
                    s.rightScroll   = 0;
                    sa::PlayFrontendSound(sa::SFX_SCROLL);
                }
            } else if (justAccept || repRight) {
                if (ModHasMultiFiles() && s.leftSelected == 0 && justAccept) {
                    int n = static_cast<int>(mod.configFiles.size());
                    int nextIdx = (s.activeFileIdx + 1) % n;
                    if (IsIniEditorDirty()) {
                        OpenConfirmModal(PendingNav::SwitchIniFile, nextIdx);
                        sa::PlayFrontendSound(sa::SFX_SELECT);
                    } else {
                        LoadActiveConfigFile(nextIdx);
                        s.leftCommitted = (!s.nonEmptySectionIndices.empty()) ? 1 : 0;
                        s.rightSelected = 0;
                        s.rightScroll   = 0;
                        sa::PlayFrontendSound(sa::SFX_SCROLL);
                    }
                } else if (!rightRefs.empty()) {
                    s.leftCommitted = s.leftSelected;
                    s.focusRight    = true;
                    s.rightSelected = 0;
                    s.rightScroll   = 0;
                    ClampIniRightSelection(rightRefs);
                    sa::PlayFrontendSound(sa::SFX_SELECT);
                }
            }
        }

        if (justBack || justRmb || justEsc) {
            if (IsIniEditorDirty()) {
                OpenConfirmModal(PendingNav::BackToModControls);
                sa::PlayFrontendSound(sa::SFX_SELECT);
            } else {
                s.mode           = ViewMode::ModControls;
                s.focusRight     = false;
                s.draggingSlider = false;
                s.textEditActive = false;
                sa::PlayFrontendSound(sa::SFX_BACK);
            }
        }
        return false;
    }

    if (!rightRefs.empty()) {
        if (repUp) {
            s.rightSelected = FindNextSelectableIniRow(rightRefs, s.rightSelected, -1);
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (repDown) {
            s.rightSelected = FindNextSelectableIniRow(rightRefs, s.rightSelected, 1);
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (justPgUp) {
            s.rightSelected = std::max(0, s.rightSelected - 6);
            ClampIniRightSelection(rightRefs);
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (justPgDn) {
            s.rightSelected = std::min(static_cast<int>(rightRefs.size()) - 1, s.rightSelected + 6);
            ClampIniRightSelection(rightRefs);
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (repLeft || repRight) {
            ui::MarkUiCommitFlash();
            ExecuteIniRowAction(rightRefs[static_cast<size_t>(s.rightSelected)], repRight ? 1 : -1, false, fastStep);
        } else if (justAccept) {
            ui::MarkUiCommitFlash();
            ExecuteIniRowAction(rightRefs[static_cast<size_t>(s.rightSelected)], 0, true, fastStep);
        }
    }

    if (justBack || justRmb || justEsc) {
        s.focusRight = false;
        sa::PlayFrontendSound(sa::SFX_BACK);
    }
    return false;
}

} // namespace modern_menu::mod_cfg
