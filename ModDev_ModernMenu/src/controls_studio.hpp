#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include <windows.h>

#include "input_actions.hpp"
#include "menu_sdk.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"
#include "ui_kit.hpp"

namespace modern_menu::controls_studio {

struct ControlsSnapshot {
    bool                                               valid           = false;
    std::vector<input::InputCode>                      modifiers;
    std::vector<std::vector<input::ControlBinding>>    bindings;
    int                                                deadzonePct     = 15;
    int                                                holdThresholdMs = 380;
    uint8_t                                            glyphOverride   = 0;
    uint8_t                                            weaponWheelMode = 0;
    uint8_t                                            radioWheelMode  = 0;
    float                                              mouseSens       = 0.0025f;
    bool                                               invertMouseY    = false;
    bool                                               steerWithMouse  = false;
    bool                                               flyWithMouse    = false;
};

struct StudioState {
    int  catIndex           = 1;     // Stage 2: Selected/previewed Left category (0..7) — Right displays dimmed preview of this!
    int  committedCat       = -1;    // Stage 3: Committed/entered Left category (0..6, or -1 if none yet — stays highlighted while previewing others!)
    bool focusRight         = false; // false = Left active (Right dimmed preview), true = Right active (Left dimmed w/ Stage 3 committed)
    int  rightSel           = 0;
    int  rightScroll        = 0;
    int  leftHov            = -1;
    int  rightHov           = -1;
    bool rightHovDel        = false;

    // Action Binding Editor state (replaces right panel when editing an action!)
    bool              editingAction = false;
    input::GameAction editingId     = input::GameAction::Foot_Fire;
    int               savedActionSel    = 0;
    int               savedActionScroll = 0;

    // Live ETS 2 Key/Gamepad Capture + 3.0-second Hold Progress Bar state
    bool             capturing         = false;
    bool             captureIsModifier = false;
    bool             captureHasTrigger = false;
    input::InputCode captureModifier   = input::MakeNone();
    input::InputCode captureTrigger    = input::MakeNone();
    uint32_t         captureStartMs    = 0u;
    uint32_t         captureHoldMs     = 0u;

    // Pending-changes snapshot & exit confirmation modal
    ControlsSnapshot snapshot{};
    bool             confirmActive     = false;
    int              confirmSel        = 0;
    int              confirmHov        = -1;

    // Visual status flash (e.g. "Controls reset to defaults")
    std::string statusMsg;
    uint32_t    statusUntilMs = 0u;
};

inline StudioState& State() {
    static StudioState s;
    return s;
}

inline bool IsConfirmModalActive() {
    return State().confirmActive;
}

inline void CaptureSnapshot() {
    auto& s     = State();
    auto* inApi = modbus::GetInput();
    auto* bus   = modbus::GetBus();
    if (!inApi) return;

    auto& sn = s.snapshot;
    sn.modifiers.clear();
    const int modCnt = inApi->getModifierCount();
    sn.modifiers.reserve(static_cast<size_t>(std::max(0, modCnt)));
    for (int i = 0; i < modCnt; ++i) {
        input::InputCode ic{};
        if (inApi->getModifier(i, &ic)) sn.modifiers.push_back(ic);
    }

    const size_t actCnt = static_cast<size_t>(input::GameAction::Count);
    sn.bindings.assign(actCnt, {});
    for (size_t a = 0; a < actCnt; ++a) {
        const int bc = inApi->getBindingCount(static_cast<uint16_t>(a));
        sn.bindings[a].reserve(static_cast<size_t>(std::max(0, bc)));
        for (int i = 0; i < bc; ++i) {
            input::ControlBinding b{};
            if (inApi->getBinding(static_cast<uint16_t>(a), i, &b)) {
                sn.bindings[a].push_back(b);
            }
        }
    }

    sn.deadzonePct     = inApi->getDeadzonePct();
    sn.holdThresholdMs = inApi->getHoldThresholdMs();
    sn.glyphOverride   = bus ? bus->glyphOverride : 0u;
    sn.weaponWheelMode = bus ? bus->weaponWheelTriggerMode : 0u;
    sn.radioWheelMode  = bus ? bus->radioWheelTriggerMode  : 0u;
    sn.mouseSens       = sdk::MouseSens();
    sn.invertMouseY    = sdk::InvertMouseY();
    sn.steerWithMouse  = sdk::SteerWithMouse();
    sn.flyWithMouse    = sdk::FlyWithMouse();
    sn.valid           = true;
}

inline void EnsureSnapshot() {
    if (!State().snapshot.valid) CaptureSnapshot();
}

inline bool HasPendingChanges() {
    const auto& s = State();
    if (!s.snapshot.valid) return false;
    auto* inApi = modbus::GetInput();
    auto* bus   = modbus::GetBus();
    if (!inApi) return false;

    const auto& sn = s.snapshot;
    if (inApi->getDeadzonePct() != sn.deadzonePct) return true;
    if (inApi->getHoldThresholdMs() != sn.holdThresholdMs) return true;
    if (bus && bus->glyphOverride != sn.glyphOverride) return true;
    if (bus && bus->weaponWheelTriggerMode != sn.weaponWheelMode) return true;
    if (bus && bus->radioWheelTriggerMode  != sn.radioWheelMode)  return true;
    if (std::fabs(sdk::MouseSens() - sn.mouseSens) > 0.00001f) return true;
    if (sdk::InvertMouseY() != sn.invertMouseY) return true;
    if (sdk::SteerWithMouse() != sn.steerWithMouse) return true;
    if (sdk::FlyWithMouse() != sn.flyWithMouse) return true;

    const int modCnt = inApi->getModifierCount();
    if (modCnt != static_cast<int>(sn.modifiers.size())) return true;
    for (int i = 0; i < modCnt; ++i) {
        input::InputCode ic{};
        if (!inApi->getModifier(i, &ic) || !(ic == sn.modifiers[static_cast<size_t>(i)])) return true;
    }

    const size_t actCnt = static_cast<size_t>(input::GameAction::Count);
    if (sn.bindings.size() != actCnt) return true;
    for (size_t a = 0; a < actCnt; ++a) {
        const int bc = inApi->getBindingCount(static_cast<uint16_t>(a));
        if (bc != static_cast<int>(sn.bindings[a].size())) return true;
        for (int i = 0; i < bc; ++i) {
            input::ControlBinding b{};
            if (!inApi->getBinding(static_cast<uint16_t>(a), i, &b) || !(b == sn.bindings[a][static_cast<size_t>(i)])) {
                return true;
            }
        }
    }
    return false;
}

inline void SavePendingChanges(uint8_t* mm) {
    auto& s     = State();
    auto* inApi = modbus::GetInput();
    auto* imApi = modbus::GetImGui();
    auto* bus   = modbus::GetBus();
    if (inApi) inApi->saveConfig();
    if (bus && imApi && imApi->setGlyphOverride) {
        imApi->setGlyphOverride(bus->glyphOverride, true);
    }
    if (mm) sdk::SaveSettingsNative(mm);
    CaptureSnapshot();
    s.statusMsg     = ui::Loc("Изменения сохранены", "Changes saved");
    s.statusUntilMs = GetTickCount() + 2600u;
}

inline void DiscardPendingChanges(uint8_t* mm) {
    auto& s     = State();
    auto* inApi = modbus::GetInput();
    auto* imApi = modbus::GetImGui();
    auto* bus   = modbus::GetBus();
    if (!s.snapshot.valid || !inApi) return;

    const auto& sn = s.snapshot;
    while (inApi->getModifierCount() > 0) {
        inApi->removeModifier(0);
    }
    for (const auto& ic : sn.modifiers) {
        inApi->addModifier(&ic);
    }

    const size_t actCnt = std::min(sn.bindings.size(), static_cast<size_t>(input::GameAction::Count));
    for (size_t a = 0; a < actCnt; ++a) {
        inApi->clearActionBindings(static_cast<uint16_t>(a));
        for (const auto& b : sn.bindings[a]) {
            inApi->addBinding(static_cast<uint16_t>(a), &b);
        }
    }

    inApi->setDeadzonePct(sn.deadzonePct);
    inApi->setHoldThresholdMs(sn.holdThresholdMs);
    inApi->saveConfig();

    if (bus && imApi && imApi->setGlyphOverride && bus->glyphOverride != sn.glyphOverride) {
        imApi->setGlyphOverride(sn.glyphOverride, true);
    }
    if (bus && bus->weaponsSetWheelMode && bus->weaponWheelTriggerMode != sn.weaponWheelMode) {
        bus->weaponsSetWheelMode(sn.weaponWheelMode);
    }
    if (bus && bus->uikitSetRadioWheelMode && bus->radioWheelTriggerMode != sn.radioWheelMode) {
        bus->uikitSetRadioWheelMode(sn.radioWheelMode);
    }
    sdk::MouseSens()      = sn.mouseSens;
    sdk::InvertMouseY()   = sn.invertMouseY;
    sdk::SteerWithMouse() = sn.steerWithMouse;
    sdk::FlyWithMouse()   = sn.flyWithMouse;
    if (mm) sdk::SaveSettingsNative(mm);

    s.statusMsg     = ui::Loc("Изменения сброшены", "Changes discarded");
    s.statusUntilMs = GetTickCount() + 2600u;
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

inline void ResetOnExit() {
    auto& s = State();
    if (s.capturing) {
        if (auto* inApi = modbus::GetInput()) inApi->setCaptureActive(false);
    }
    s.capturing         = false;
    s.captureHasTrigger = false;
    s.editingAction     = false;
    s.focusRight        = false;
    s.committedCat      = -1;
    s.rightSel          = 0;
    s.rightScroll       = 0;
    s.leftHov           = -1;
    s.rightHov          = -1;
    s.rightHovDel       = false;
    s.confirmActive     = false;
    s.snapshot.valid    = false;
}

inline bool IsPsGlyphsActive() {
    const auto dev = modbus::GetActiveInputDevice();
    if (dev == modbus::InputDeviceMode::PlayStation) return true;
    if (dev == modbus::InputDeviceMode::Xbox)        return false;
    const auto* gp = modbus::GetGamepad();
    return gp && gp->connected && gp->isPlayStation;
}

inline modbus::VectorIcon IconForDevice(input::InputCode ic) {
    switch (static_cast<input::DeviceKind>(ic.device)) {
        case input::DeviceKind::Gamepad:  return modbus::VectorIcon::Gamepad;
        case input::DeviceKind::Mouse:    return modbus::VectorIcon::MouseLmb;
        case input::DeviceKind::Keyboard: return modbus::VectorIcon::Keyboard;
        default:                          return modbus::VectorIcon::None;
    }
}

inline std::string DeviceTagText(input::InputCode ic) {
    switch (static_cast<input::DeviceKind>(ic.device)) {
        case input::DeviceKind::Gamepad:  return ui::Loc("Геймпад", "Gamepad");
        case input::DeviceKind::Mouse:    return ui::Loc("Мышь", "Mouse");
        case input::DeviceKind::Keyboard: return ui::Loc("Клавиатура", "Keyboard");
        default:                          return "";
    }
}

inline std::vector<const input::ActionMeta*> CollectActionsForCategory(input::ControlCategory cat) {
    std::vector<const input::ActionMeta*> out;
    int total = 0;
    const auto* tbl = input::GetActionTable(total);
    for (int i = 0; i < total; ++i) {
        if (tbl[i].category == cat) out.push_back(&tbl[i]);
    }
    return out;
}

inline std::string SummarizeActionBindings(input::InputApi* inApi, input::GameAction act) {
    if (!inApi) return "";
    const int n = inApi->getBindingCount(static_cast<uint16_t>(act));
    if (n <= 0) return ui::Loc("Не назначено", "Unbound");
    const bool isPs = IsPsGlyphsActive();
    const bool rus  = (modbus::GetBus() && modbus::GetBus()->useRussian);
    std::string out;
    const int maxShown = std::min(n, 3);
    for (int i = 0; i < maxShown; ++i) {
        input::ControlBinding b{};
        if (!inApi->getBinding(static_cast<uint16_t>(act), i, &b)) continue;
        if (!out.empty()) out += " / ";
        out += input::FormatBindingText(b, isPs, rus);
    }
    if (n > maxShown) {
        out += " +" + std::to_string(n - maxShown);
    }
    return out;
}

inline void BuildCategoryLeftList(const ui::MenuShellMetrics& m, ui::MenuOptionList& leftList) {
    const auto& s  = State();
    const auto& th = ui::Theme();
    auto* inApi    = modbus::GetInput();

    leftList.SetBounds(m.frameX, m.contentY, m.leftColW, m.contentH)
            .SetHeader(ui::Loc("УПРАВЛЕНИЕ", "CONTROLS"))
            .SetSelection(s.catIndex, s.focusRight ? -1 : s.leftHov)
            .SetFocused(!s.focusRight)
            .SetCommitted(s.committedCat)
            .SetTwoColumnMode(true)
            .ClearItems();

    auto addCat = [&](const char* rus, const char* eng, const std::string& badge, bool isBack = false) {
        ui::MenuOptionItem it{};
        it.labelGame  = ui::Loc(rus, eng);
        it.valueGame  = badge;
        it.valueColor = th.textCol;
        it.enabled    = true;
        it.isBack     = isBack;
        leftList.AddItem(it);
    };

    const int modCnt = inApi ? inApi->getModifierCount() : 0;
    addCat("Модификаторы",           "Modifiers",         std::to_string(modCnt));
    addCat("Управление персонажем",  "On Foot",           "");
    addCat("Управление транспортом", "Vehicles",          "");
    addCat("Велосипеды и мотоциклы", "Bikes & Bicycles",  "");
    addCat("Самолёты и вертолёты",   "Aircraft",          "");
    addCat("Управление в UI",        "UI & Menus",        "");
    addCat("Общие настройки",        "General & Gamepad", "");
    addCat("Назад",                  "Back",              "", true);
}

inline void BuildRightPanel(uint8_t* mm, const ui::MenuShellMetrics& m, ui::BindingListPanel& panel) {
    auto& s        = State();
    const auto& th = ui::Theme();
    auto* inApi    = modbus::GetInput();
    const bool isPs = IsPsGlyphsActive();
    const bool rus  = (modbus::GetBus() && modbus::GetBus()->useRussian);

    panel.SetBounds(m.rightColX, m.contentY, m.rightColW, m.contentH)
         .ClearRows();

    if (!inApi) return;

    const uint32_t nowMs = GetTickCount();
    const bool hasStatus = (!s.statusMsg.empty() && static_cast<int32_t>(s.statusUntilMs - nowMs) > 0);

    // ------------------------------------------------------------------------
    // Category 0: ETS 2 Combo Modifier Keys
    // ------------------------------------------------------------------------
    const int shownCat = s.focusRight ? s.committedCat : s.catIndex;
    if (shownCat == 0) {
        const int n = inApi->getModifierCount();
        char badge[32];
        std::snprintf(badge, sizeof(badge), "%d %s", n, rus ? "шт." : "keys");
        panel.SetHeader(ui::Loc("КЛАВИШИ-МОДИФИКАТОРЫ", "MODIFIER KEYS"), badge)
             .SetSubheader(hasStatus ? s.statusMsg
                                     : ui::Loc("Удерживайте модификатор при назначении для комбинаций (напр. LCtrl + R).",
                                               "Hold a modifier while binding an action to create combos (e.g. LCtrl + R)."));

        for (int i = 0; i < n; ++i) {
            input::InputCode ic{};
            if (!inApi->getModifier(i, &ic)) continue;
            ui::BindingListRow r{};
            r.labelUtf8 = input::FormatInputCode(ic, isPs, rus);
            r.valueUtf8 = DeviceTagText(ic);
            r.valueCol  = th.textCol;
            r.leftIcon  = IconForDevice(ic);
            r.canDelete = true;
            panel.AddRow(r);
        }

        ui::BindingListRow addRow{};
        addRow.isAddBtn = true;
        addRow.leftIcon = modbus::VectorIcon::Plus;
        if (s.capturing && s.captureIsModifier) {
            addRow.isCapturing = true;
            addRow.labelUtf8   = ui::Loc("Нажмите любую клавишу или кнопку...", "Press any key, mouse, or gamepad button...");
            addRow.valueUtf8   = ui::Loc("Esc - отмена", "Esc - cancel");
        } else {
            addRow.labelUtf8 = ui::Loc("Добавить модификатор", "Add Modifier Key / Button");
            addRow.valueUtf8 = ui::Loc("Клавиатура / Геймпад", "KB / Gamepad");
            addRow.valueCol  = th.textSuccess;
        }
        panel.AddRow(addRow);
    }
    // ------------------------------------------------------------------------
    // Categories 1..5: Action List OR Action Binding Editor
    // ------------------------------------------------------------------------
    else if (shownCat >= 1 && shownCat <= 5) {
        const auto cat = static_cast<input::ControlCategory>(shownCat);
        if (s.editingAction) {
            // STATE 2: ACTION BINDING EDITOR (Header = Action Name, Unlimited Bindings + Add + Delete + 3s Hold Bar!)
            const auto* meta = input::FindActionMeta(s.editingId);
            const int n = inApi->getBindingCount(static_cast<uint16_t>(s.editingId));
            char badge[32];
            std::snprintf(badge, sizeof(badge), "%d %s", n, rus ? "прив." : "binds");

            panel.SetHeader(meta ? ui::Loc(meta->rusLabel, meta->engLabel) : ui::Loc("ДЕЙСТВИЕ", "ACTION"), badge)
                 .SetSubheader(hasStatus ? s.statusMsg
                                         : ui::Loc("Кликните «Добавить»: короткое нажатие = тап, удержание 3 сек = «зажать».",
                                                   "Select Add: tap to bind press, hold 3s to bind Hold action."));

            for (int i = 0; i < n; ++i) {
                input::ControlBinding b{};
                if (!inApi->getBinding(static_cast<uint16_t>(s.editingId), i, &b)) continue;
                ui::BindingListRow r{};
                r.labelUtf8 = input::FormatBindingText(b, isPs, rus);
                r.valueUtf8 = DeviceTagText(b.trigger);
                r.valueCol  = b.isHold ? th.textWarning : th.textCol;
                r.leftIcon  = IconForDevice(b.trigger);
                r.canDelete = true;
                panel.AddRow(r);
            }

            // "+ Add Binding" row (with live modifier preview & smooth 3-second Hold Progress Bar!)
            ui::BindingListRow addRow{};
            addRow.isAddBtn = true;
            addRow.leftIcon = modbus::VectorIcon::Plus;
            if (s.capturing && !s.captureIsModifier) {
                addRow.isCapturing = true;
                if (s.captureHasTrigger) {
                    const float p01 = std::clamp(static_cast<float>(nowMs - s.captureHoldMs) / 3000.0f, 0.0f, 1.0f);
                    addRow.holdProgress01 = p01;
                    std::string cur;
                    if (s.captureModifier.IsValid()) {
                        cur += input::FormatInputCode(s.captureModifier, isPs, rus) + " + ";
                    }
                    cur += input::FormatInputCode(s.captureTrigger, isPs, rus);
                    addRow.labelUtf8 = cur;
                    char secBuf[48];
                    const float rem = std::max(0.0f, 3.0f - static_cast<float>(nowMs - s.captureHoldMs) * 0.001f);
                    std::snprintf(secBuf, sizeof(secBuf), rus ? "Удержание: %.1fс" : "Hold for (Hold): %.1fs", rem);
                    addRow.valueUtf8 = secBuf;
                } else {
                    input::InputCode heldMod = input::MakeNone();
                    if (inApi->pollAnyHeldModifier(&heldMod)) {
                        addRow.labelUtf8 = input::FormatInputCode(heldMod, isPs, rus) + " + ...";
                    } else {
                        addRow.labelUtf8 = ui::Loc("Нажмите клавишу или кнопку...", "Press key, mouse, or gamepad button...");
                    }
                    addRow.valueUtf8 = ui::Loc("3с = зажать / Esc - отмена", "Hold 3s = Hold / Esc");
                }
            } else {
                addRow.labelUtf8 = ui::Loc("Добавить клавишу / кнопку", "Add Key / Gamepad Binding");
                addRow.valueUtf8 = ui::Loc("Любое устройство", "Any Device");
                addRow.valueCol  = th.textSuccess;
            }
            panel.AddRow(addRow);

            // Back to actions row
            ui::BindingListRow backRow{};
            backRow.labelUtf8 = ui::Loc("Назад к списку действий", "Back to Action List");
            backRow.valueUtf8 = "";
            backRow.leftIcon  = modbus::VectorIcon::KeyBack;
            panel.AddRow(backRow);
        } else {
            // STATE 1: ACTION LIST FOR SELECTED CATEGORY
            static const char* kCatTitleRus[] = {"МОДИФИКАТОРЫ", "УПРАВЛЕНИЕ ПЕРСОНАЖЕМ", "УПРАВЛЕНИЕ ТРАНСПОРТОМ",
                                                 "ВЕЛОСИПЕДЫ И МОТОЦИКЛЫ", "САМОЛЁТЫ И ВЕРТОЛЁТЫ", "УПРАВЛЕНИЕ В UI"};
            static const char* kCatTitleEng[] = {"MODIFIERS", "ON FOOT CONTROLS", "VEHICLE CONTROLS",
                                                 "BIKES & BICYCLES", "AIRCRAFT CONTROLS", "UI & MENU CONTROLS"};
            auto acts = CollectActionsForCategory(cat);
            const int cnt = static_cast<int>(acts.size());
            char badge[24];
            std::snprintf(badge, sizeof(badge), "%d / %d",
                          cnt > 0 ? (std::clamp(s.rightSel, 0, cnt - 1) + 1) : 0, cnt);

            panel.SetHeader(ui::Loc(kCatTitleRus[shownCat], kCatTitleEng[shownCat]), badge)
                 .SetSubheader(hasStatus ? s.statusMsg
                                         : ui::Loc("Выберите пункт для просмотра, добавления и удаления привязок.",
                                                   "Select any action to view, add, or remove keyboard & gamepad bindings."));

            for (const auto* act : acts) {
                ui::BindingListRow r{};
                r.labelUtf8 = ui::Loc(act->rusLabel, act->engLabel);
                r.valueUtf8 = SummarizeActionBindings(inApi, act->id);
                r.valueCol  = (inApi->getBindingCount(static_cast<uint16_t>(act->id)) > 0) ? th.textNormal : th.textDisabled;
                panel.AddRow(r);
            }
        }
    }
    // ------------------------------------------------------------------------
    // Category 6: General & Gamepad Settings (Prompts, Mouse Sens/Invert, Deadzone, Hold Delay, Reset)
    // ------------------------------------------------------------------------
    else if (shownCat == 6) {
        panel.SetHeader(ui::Loc("ОБЩИЕ НАСТРОЙКИ", "GENERAL & GAMEPAD"), "")
             .SetSubheader(hasStatus ? s.statusMsg
                                     : ui::Loc("Настройки мыши, иконок подсказок, стиков геймпада и времени удержания.",
                                               "Mouse sensitivity, button prompts, gamepad deadzone, and hold timing."));

        const auto* bus = modbus::GetBus();
        static const char* kPromptRus[] = {"Авто", "ПК", "Xbox", "PlayStation"};
        static const char* kPromptEng[] = {"Auto", "PC", "Xbox", "PlayStation"};
        uint8_t pMode = (bus && bus->glyphOverride < 4u) ? bus->glyphOverride : 0u;

        // 0. Button Prompts
        {
            ui::BindingListRow r{};
            r.labelUtf8  = ui::Loc("Иконки кнопок", "Button Prompts");
            r.valueUtf8  = ui::Loc(kPromptRus[pMode], kPromptEng[pMode]);
            r.isCyclable = true;
            r.leftIcon   = modbus::VectorIcon::Gamepad;
            panel.AddRow(r);
        }
        // 1. Mouse Sensitivity (native GTA SA)
        {
            ui::BindingListRow r{};
            r.labelUtf8    = ui::Loc("Чувствительность мыши", "Mouse Sensitivity");
            r.hasSlider    = true;
            r.sliderFrac01 = std::clamp((sdk::MouseSens() - 0.0003125f) / (0.005f - 0.0003125f), 0.0f, 1.0f);
            r.leftIcon     = modbus::VectorIcon::Sliders;
            panel.AddRow(r);
        }
        // 2. Invert Mouse Y
        {
            ui::BindingListRow r{};
            r.labelUtf8  = ui::Loc("Инверсия мыши по Y", "Invert Mouse Vertically");
            r.valueUtf8  = sdk::InvertMouseY() ? ui::Loc("Вкл", "On") : ui::Loc("Выкл", "Off");
            r.valueCol   = sdk::InvertMouseY() ? th.textSuccess : th.textCol;
            r.isCyclable = true;
            panel.AddRow(r);
        }
        // 3. Steer with Mouse
        {
            ui::BindingListRow r{};
            r.labelUtf8  = ui::Loc("Руление мышью", "Steer with Mouse");
            r.valueUtf8  = sdk::SteerWithMouse() ? ui::Loc("Вкл", "On") : ui::Loc("Выкл", "Off");
            r.valueCol   = sdk::SteerWithMouse() ? th.textSuccess : th.textCol;
            r.isCyclable = true;
            panel.AddRow(r);
        }
        // 4. Fly with Mouse
        {
            ui::BindingListRow r{};
            r.labelUtf8  = ui::Loc("Полёт мышью", "Fly with Mouse");
            r.valueUtf8  = sdk::FlyWithMouse() ? ui::Loc("Вкл", "On") : ui::Loc("Выкл", "Off");
            r.valueCol   = sdk::FlyWithMouse() ? th.textSuccess : th.textCol;
            r.isCyclable = true;
            panel.AddRow(r);
        }
        // 5. Gamepad Stick Deadzone
        {
            const int dz = inApi->getDeadzonePct();
            ui::BindingListRow r{};
            r.labelUtf8    = ui::Loc("Мёртвая зона стиков", "Gamepad Stick Deadzone") + " (" + std::to_string(dz) + "%)";
            r.hasSlider    = true;
            r.sliderFrac01 = std::clamp(static_cast<float>(dz - 8) / 37.0f, 0.0f, 1.0f);
            panel.AddRow(r);
        }
        // 6. Hold Action Delay
        {
            const int hm = inApi->getHoldThresholdMs();
            ui::BindingListRow r{};
            r.labelUtf8    = ui::Loc("Задержка «Зажать»", "Hold Trigger Delay") + " (" + std::to_string(hm) + " ms)";
            r.hasSlider    = true;
            r.sliderFrac01 = std::clamp(static_cast<float>(hm - 150) / 850.0f, 0.0f, 1.0f);
            panel.AddRow(r);
        }
        // 7. Weapon Wheel Trigger Mode (TAB + Scroll / TAB Only / Scroll Only / Off)
        {
            static const char* kWheelRus[] = {"TAB и колесо", "Только TAB", "Только колесо", "Выкл."};
            static const char* kWheelEng[] = {"TAB & Scroll", "TAB Only",   "Scroll Only",   "Off"};
            uint8_t wm = (bus && bus->weaponWheelTriggerMode < 4u) ? bus->weaponWheelTriggerMode : 0u;
            ui::BindingListRow r{};
            r.labelUtf8  = ui::Loc("Колесо оружия", "Weapon Wheel");
            r.valueUtf8  = ui::Loc(kWheelRus[wm], kWheelEng[wm]);
            r.valueCol   = (wm == 3u) ? th.textDisabled : th.textSuccess;
            r.isCyclable = true;
            r.leftIcon   = modbus::VectorIcon::Weapon;
            panel.AddRow(r);
        }
        // 8. Radio Wheel Trigger Mode (TAB/R + Scroll / TAB/R Only / Scroll Only / Off)
        {
            static const char* kRadioRus[] = {"TAB/R и колесо", "Только TAB/R", "Только колесо", "Выкл."};
            static const char* kRadioEng[] = {"TAB/R & Scroll", "TAB/R Only",   "Scroll Only",   "Off"};
            uint8_t rm = (bus && bus->radioWheelTriggerMode < 4u) ? bus->radioWheelTriggerMode : 0u;
            ui::BindingListRow r{};
            r.labelUtf8  = ui::Loc("Колесо радио", "Radio Wheel");
            r.valueUtf8  = ui::Loc(kRadioRus[rm], kRadioEng[rm]);
            r.valueCol   = (rm == 3u) ? th.textDisabled : th.textSuccess;
            r.isCyclable = true;
            r.leftIcon   = modbus::VectorIcon::Audio;
            panel.AddRow(r);
        }
        // 9. Reset All Controls to Defaults
        {
            ui::BindingListRow r{};
            r.labelUtf8 = ui::Loc("Сбросить всё управление", "Reset All Controls to Defaults");
            r.valueUtf8 = ui::Loc("Сброс", "Reset");
            r.valueCol  = th.textDanger;
            r.leftIcon  = modbus::VectorIcon::Reset;
            panel.AddRow(r);
        }
    }
    else {
        // Back row highlighted on left
        panel.SetHeader(ui::Loc("УПРАВЛЕНИЕ", "CONTROLS"), "")
             .SetSubheader(ui::Loc("Вернуться в раздел настроек.", "Return to Options menu."));
    }

    const int maxVis = panel.GetMaxVisibleRows();
    // Clamp scroll & selection cleanly
    // (rowCount inferred via BuildRightPanel caller when needed; BindingListPanel clamps safely!)
    if (s.rightSel < s.rightScroll) s.rightScroll = s.rightSel;
    if (s.rightSel >= s.rightScroll + maxVis) s.rightScroll = std::max(0, s.rightSel - maxVis + 1);
    panel.SetScrollOffset(s.rightScroll)
         .SetSelection(s.rightSel, s.focusRight ? s.rightHov : -1, s.focusRight && s.rightHovDel, s.focusRight);
}

inline int GetRightRowCount() {
    const auto& s = State();
    auto* inApi = modbus::GetInput();
    if (!inApi) return 0;
    const int shownCat = s.focusRight ? s.committedCat : s.catIndex;
    if (shownCat == 0) return inApi->getModifierCount() + 1;
    if (shownCat >= 1 && shownCat <= 5) {
        if (s.editingAction) {
            return inApi->getBindingCount(static_cast<uint16_t>(s.editingId)) + 2; // binds + Add + Back
        }
        return static_cast<int>(CollectActionsForCategory(static_cast<input::ControlCategory>(shownCat)).size());
    }
    if (shownCat == 6) return 9;
    return 0;
}

inline void Render(uint8_t* mm, const ui::MenuShellMetrics& m) {
    EnsureSnapshot();
    ui::MenuOptionList leftList;
    BuildCategoryLeftList(m, leftList);
    leftList.Render();

    ui::BindingListPanel rightPanel;
    BuildRightPanel(mm, m, rightPanel);
    rightPanel.Render();

    const auto& s = State();
    if (s.confirmActive) {
        BuildConfirmModal().Render();
    }

    if (!s.capturing && !s.confirmActive) {
        if (HasPendingChanges()) {
            ui::PushPendingChangesHints();
        }
        ui::PushHint(modbus::HINT_PREV_TAB, modbus::VectorIcon::KeyPill, "Q", "Пред.", "Prev");
        ui::PushHint(modbus::HINT_NEXT_TAB, modbus::VectorIcon::KeyPill, "E", "След.", "Next");
        if (s.focusRight && s.committedCat == 6) {
            ui::PushHint(modbus::HINT_NONE, modbus::VectorIcon::ArrowLeftRight, "A/D", "Изменить", "Adjust");
        }
        if (s.focusRight && (s.committedCat == 0 || s.editingAction)) {
            ui::PushHint(modbus::HINT_DELETE, modbus::VectorIcon::KeyPill, "Del", "Удалить", "Remove");
        }
        ui::PushHint(modbus::HINT_ACCEPT, modbus::VectorIcon::KeyEnter, "Enter / F", "Выбрать", "Select");
        ui::PushHint(modbus::HINT_BACK,   modbus::VectorIcon::KeyBack,  ui::Loc("Back / ПКМ", "Back / RMB").c_str(), "Назад", "Back");
    } else if (s.confirmActive) {
        ui::PushHint(modbus::HINT_ACCEPT, modbus::VectorIcon::KeyEnter, "Enter / F", "Выбрать", "Select");
        ui::PushHint(modbus::HINT_BACK,   modbus::VectorIcon::KeyBack,  ui::Loc("Back / ПКМ", "Back / RMB").c_str(), "Отмена", "Cancel");
    } else {
        ui::PushHint(modbus::HINT_NONE, modbus::VectorIcon::KeyPill, "Esc", "Отмена", "Cancel");
    }
}

inline void AdjustGeneralSetting(uint8_t* /*mm*/, int rowIdx, int dir, float explicitFrac = -1.0f) {
    auto* inApi = modbus::GetInput();
    auto* imApi = modbus::GetImGui();
    auto* bus   = modbus::GetBus();
    auto& s     = State();
    if (!inApi) return;

    switch (rowIdx) {
        case 0: // Button Prompts (staged in memory until Save / Confirm Modal!)
            if (bus && imApi && imApi->setGlyphOverride) {
                int next = (static_cast<int>(bus->glyphOverride) + (dir >= 0 ? 1 : 3)) % 4;
                imApi->setGlyphOverride(static_cast<uint8_t>(next), false);
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }
            break;
        case 1: { // Mouse Sensitivity
            float f = (explicitFrac >= 0.0f)
                ? explicitFrac
                : std::clamp((sdk::MouseSens() - 0.0003125f) / (0.005f - 0.0003125f) + dir * 0.06f, 0.0f, 1.0f);
            sdk::MouseSens() = 0.0003125f + f * (0.005f - 0.0003125f);
            sa::PlayFrontendSound(sa::SFX_SCROLL);
            break;
        }
        case 2: // Invert Mouse Y
            sdk::InvertMouseY() = !sdk::InvertMouseY();
            sa::PlayFrontendSound(sa::SFX_SELECT);
            break;
        case 3: // Steer with Mouse
            sdk::SteerWithMouse() = !sdk::SteerWithMouse();
            sa::PlayFrontendSound(sa::SFX_SELECT);
            break;
        case 4: // Fly with Mouse
            sdk::FlyWithMouse() = !sdk::FlyWithMouse();
            sa::PlayFrontendSound(sa::SFX_SELECT);
            break;
        case 5: { // Gamepad Deadzone
            int dz = (explicitFrac >= 0.0f)
                ? (8 + static_cast<int>(std::round(explicitFrac * 37.0f)))
                : (inApi->getDeadzonePct() + dir * 2);
            inApi->setDeadzonePct(std::clamp(dz, 8, 45));
            sa::PlayFrontendSound(sa::SFX_SCROLL);
            break;
        }
        case 6: { // Hold Delay
            int ms = (explicitFrac >= 0.0f)
                ? (150 + static_cast<int>(std::round(explicitFrac * 850.0f)))
                : (inApi->getHoldThresholdMs() + dir * 40);
            inApi->setHoldThresholdMs(std::clamp(ms, 150, 1000));
            sa::PlayFrontendSound(sa::SFX_SCROLL);
            break;
        }
        case 7: // Weapon Wheel Trigger Mode
            if (bus && bus->weaponsSetWheelMode) {
                uint8_t next = static_cast<uint8_t>((static_cast<int>(bus->weaponWheelTriggerMode) + (dir >= 0 ? 1 : 3)) % 4);
                bus->weaponsSetWheelMode(next);
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }
            break;
        case 8: // Radio Wheel Trigger Mode
            if (bus && bus->uikitSetRadioWheelMode) {
                uint8_t next = static_cast<uint8_t>((static_cast<int>(bus->radioWheelTriggerMode) + (dir >= 0 ? 1 : 3)) % 4);
                bus->uikitSetRadioWheelMode(next);
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }
            break;
        case 9: // Reset Defaults
            inApi->resetDefaults();
            s.statusMsg     = ui::Loc("Управление сброшено по умолчанию.", "Controls reset to defaults.");
            s.statusUntilMs = GetTickCount() + 2600u;
            sa::PlayFrontendSound(sa::SFX_SELECT);
            break;
        default:
            break;
    }
}

// Handles ALL mouse, keyboard, gamepad & 3-second Hold Live Capture input while page == 36!
// Returns true if user exited page == 36 back to Options (page 33).
inline bool HandleInput(uint8_t* mm, const ui::MenuShellMetrics& m,
                        float mx, float my, bool allowHover,
                        bool wheelUp, bool wheelDown,
                        bool justLmb, bool justRmb,
                        bool repUp, bool repDown, bool repLeft, bool repRight,
                        bool justAccept, bool justBack, bool justEsc, bool justDel)
{
    auto& s     = State();
    auto* inApi = modbus::GetInput();
    if (!inApi) return false;
    EnsureSnapshot();
    const uint32_t nowMs = GetTickCount();

    // ========================================================================
    // 0. UNSAVED-CHANGES CONFIRMATION MODAL INPUT
    // ========================================================================
    if (s.confirmActive) {
        auto modal = BuildConfirmModal();
        s.confirmHov = modbus::IsGamepadPromptMode() ? -1 : modal.HitTestButton(mx, my);
        if (repLeft || repRight || repUp || repDown) {
            s.confirmSel = (s.confirmSel + 1) % 2;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (justAccept || (justLmb && s.confirmHov >= 0)) {
            int chosen = (justLmb && s.confirmHov >= 0) ? s.confirmHov : s.confirmSel;
            ui::MarkUiCommitFlash();
            if (chosen == 0) {
                SavePendingChanges(mm);
                sa::PlayFrontendSound(sa::SFX_SELECT);
            } else {
                DiscardPendingChanges(mm);
                sa::PlayFrontendSound(sa::SFX_BACK);
            }
            ResetOnExit();
            sdk::NavigateToPage(mm, 33);
            return true;
        } else if (justBack || justRmb || justEsc) {
            s.confirmActive = false;
            sa::PlayFrontendSound(sa::SFX_BACK);
        }
        return false;
    }

    // Quick Save (F5) / Discard (R) shortcuts & clickable HintBar pills when not capturing!
    if (!s.capturing) {
        const bool f5Down = ((GetAsyncKeyState(VK_F5) & 0x8000) != 0);
        const bool rDown  = ((GetAsyncKeyState('R') & 0x8000) != 0);
        static bool s_prevF5 = false, s_prevR = false;
        auto* imApi = modbus::GetImGui();
        const bool hintSave    = imApi && imApi->consumeHintClick(modbus::HINT_SAVE_SETTINGS);
        const bool hintDiscard = imApi && imApi->consumeHintClick(modbus::HINT_DISCARD_SETTINGS);
        const bool f5Edge = (f5Down && !s_prevF5) || hintSave;
        const bool rEdge  = (rDown  && !s_prevR)  || hintDiscard;
        s_prevF5 = f5Down;
        s_prevR  = rDown;

        if (HasPendingChanges()) {
            if (f5Edge) {
                SavePendingChanges(mm);
                sa::PlayFrontendSound(sa::SFX_SELECT);
                return false;
            }
            if (rEdge) {
                DiscardPendingChanges(mm);
                sa::PlayFrontendSound(sa::SFX_BACK);
                return false;
            }
        }
    }

    // ========================================================================
    // 1. LIVE CAPTURE STATE MACHINE (ETS 2 Modifier Combo + 3-Second Hold Bar!)
    // ========================================================================
    if (s.capturing) {
        if (justEsc) {
            s.capturing         = false;
            s.captureHasTrigger = false;
            inApi->setCaptureActive(false);
            sa::PlayFrontendSound(sa::SFX_BACK);
            return false;
        }
        // Grace debounce (140ms) right after clicking "+ Add" so LMB/Enter isn't captured immediately
        if ((nowMs - s.captureStartMs) < 140u) {
            input::InputCode dummy{};
            inApi->pollAnyRawTrigger(true, &dummy);
            return false;
        }

        if (s.captureIsModifier) {
            input::InputCode picked{};
            if (inApi->pollAnyRawTrigger(true, &picked) && picked.IsValid()) {
                inApi->addModifier(&picked);
                s.capturing = false;
                inApi->setCaptureActive(false);
                sa::PlayFrontendSound(sa::SFX_SELECT);
            }
            return false;
        }

        // Action Binding Capture (supports Modifiers + 3.0s Hold Progress Bar!)
        if (!s.captureHasTrigger) {
            input::InputCode trig{};
            if (inApi->pollAnyRawTrigger(false, &trig) && trig.IsValid()) {
                input::InputCode mod = input::MakeNone();
                inApi->pollAnyHeldModifier(&mod);
                s.captureHasTrigger = true;
                s.captureModifier   = mod;
                s.captureTrigger    = trig;
                s.captureHoldMs     = nowMs;
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }
        } else {
            const bool stillDown = inApi->isRawCodeDown(&s.captureTrigger);
            const uint32_t held  = nowMs - s.captureHoldMs;
            if (stillDown && held >= 3000u) {
                // Held full 3.0 seconds -> Bind as HOLD action ("R (зажать)" / "R (Hold)")!
                auto b = input::MakeBind(s.captureTrigger, true, s.captureModifier);
                inApi->addBinding(static_cast<uint16_t>(s.editingId), &b);
                s.capturing         = false;
                s.captureHasTrigger = false;
                inApi->setCaptureActive(false);
                sa::PlayFrontendSound(sa::SFX_SELECT);
            } else if (!stillDown) {
                // Released before 3.0s -> Bind as normal PRESS/TAP action (with any held modifier!)
                auto b = input::MakeBind(s.captureTrigger, false, s.captureModifier);
                inApi->addBinding(static_cast<uint16_t>(s.editingId), &b);
                s.capturing         = false;
                s.captureHasTrigger = false;
                inApi->setCaptureActive(false);
                sa::PlayFrontendSound(sa::SFX_SELECT);
            }
        }
        return false;
    }

    // ========================================================================
    // 2. STRICT 2-COLUMN GTA V FOCUS & HIT-TESTING (Hover NEVER switches selection or columns!)
    //    - Left active (!focusRight): Right stays dimmed/inactive visual preview; ONLY clicking/accepting Left activates Right!
    //    - Right active (focusRight): Left stays dimmed with bright committed category; ONLY pressing Back returns to Left!
    // ========================================================================
    (void)allowHover;
    ui::MenuOptionList leftList;
    BuildCategoryLeftList(m, leftList);
    ui::BindingListPanel rightPanel;
    BuildRightPanel(mm, m, rightPanel);

    const int leftCount  = 8;
    const int rightCount = GetRightRowCount();

    float sliderFrac = -1.0f;
    if (!s.focusRight) {
        s.leftHov     = modbus::IsGamepadPromptMode() ? -1 : leftList.HitTestRow(mx, my);
        s.rightHov    = -1;
        s.rightHovDel = false;
    } else {
        s.leftHov  = -1;
        s.rightHov = modbus::IsGamepadPromptMode() ? -1 : rightPanel.HitTestRow(mx, my, &s.rightHovDel, &sliderFrac);
    }

    // ------------------------------------------------------------------------
    // STATE A: LEFT COLUMN ACTIVE (Exact 3-Stage GTA V 2-Column Flow!)
    //   Stage 1 (Hover):   Weak highlight on hovered row, Right unchanged.
    //   Stage 2 (1st LMB): Selects row & shows dimmed preview on Right (previous Stage 3 committed stays marked!).
    //   Stage 3 (2nd LMB / Enter / F / A): Commits row brightly & activates Right column at item 0!
    //   ("Back" row 7 has no 2-column right panel -> exits immediately on 1st click!)
    // ------------------------------------------------------------------------
    if (!s.focusRight) {
        auto commitAndEnterRight = [&](int chosen) -> bool {
            ui::MarkUiCommitFlash();
            if (chosen == 7) {
                if (HasPendingChanges()) {
                    s.confirmActive = true;
                    s.confirmSel    = 0;
                    s.confirmHov    = -1;
                    sa::PlayFrontendSound(sa::SFX_SELECT);
                    return false;
                }
                ResetOnExit();
                sa::PlayFrontendSound(sa::SFX_BACK);
                sdk::NavigateToPage(mm, 33);
                return true;
            }
            s.catIndex      = chosen;
            s.committedCat  = chosen;
            s.editingAction = false;
            s.focusRight    = true;
            s.rightSel      = 0;
            s.rightScroll   = 0;
            sa::PlayFrontendSound(sa::SFX_SELECT);
            return false;
        };

        if (justLmb && s.leftHov >= 0 && s.leftHov < leftCount) {
            if (s.leftHov == 7) {
                // Single-action "Back" row (no 2-column interaction -> execute immediately!)
                return commitAndEnterRight(7);
            }
            if (s.leftHov != s.catIndex) {
                // Stage 1 -> Stage 2: Select & show dimmed Right preview (keep previous committedCat visibly marked!)
                s.catIndex      = s.leftHov;
                s.editingAction = false;
                s.rightSel      = 0;
                s.rightScroll   = 0;
                sa::PlayFrontendSound(sa::SFX_SCROLL);
                return false;
            }
            // Stage 2 -> Stage 3: Second click on selected row commits it & activates Right column on item 0!
            return commitAndEnterRight(s.leftHov);
        }
        if (repUp || wheelUp) {
            s.catIndex      = (s.catIndex - 1 + leftCount) % leftCount;
            s.editingAction = false;
            s.rightSel      = 0;
            s.rightScroll   = 0;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (repDown || wheelDown) {
            s.catIndex      = (s.catIndex + 1) % leftCount;
            s.editingAction = false;
            s.rightSel      = 0;
            s.rightScroll   = 0;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (justAccept) {
            return commitAndEnterRight(s.catIndex);
        } else if (justBack || justRmb || justEsc) {
            if (HasPendingChanges()) {
                s.confirmActive = true;
                s.confirmSel    = 0;
                s.confirmHov    = -1;
                sa::PlayFrontendSound(sa::SFX_SELECT);
                return false;
            }
            ResetOnExit();
            sa::PlayFrontendSound(sa::SFX_BACK);
            sdk::NavigateToPage(mm, 33);
            return true;
        }
        return false;
    }

    // ------------------------------------------------------------------------
    // STATE B: RIGHT COLUMN ACTIVE (Only exits back to Left on Back / RMB / Esc!)
    // ------------------------------------------------------------------------
    auto executeRightRow = [&](int targetRow, bool clickedDelete, float clickedSliderFrac) {
        if (targetRow < 0 || targetRow >= rightCount) return;
        s.rightSel = targetRow;
        ui::MarkUiCommitFlash();

        if (s.committedCat == 0) {
            const int n = inApi->getModifierCount();
            if (s.rightSel < n && clickedDelete) {
                inApi->removeModifier(s.rightSel);
                s.rightSel = std::clamp(s.rightSel, 0, std::max(0, inApi->getModifierCount()));
                sa::PlayFrontendSound(sa::SFX_BACK);
            } else if (s.rightSel == n) {
                s.capturing         = true;
                s.captureIsModifier = true;
                s.captureHasTrigger = false;
                s.captureStartMs    = nowMs;
                inApi->setCaptureActive(true);
                sa::PlayFrontendSound(sa::SFX_SELECT);
            }
        } else if (s.committedCat >= 1 && s.committedCat <= 5) {
            if (!s.editingAction) {
                auto acts = CollectActionsForCategory(static_cast<input::ControlCategory>(s.committedCat));
                if (s.rightSel >= 0 && s.rightSel < static_cast<int>(acts.size())) {
                    s.editingAction     = true;
                    s.editingId         = acts[s.rightSel]->id;
                    s.savedActionSel    = s.rightSel;
                    s.savedActionScroll = s.rightScroll;
                    s.rightSel          = 0; // Land cleanly on first item for keyboard & gamepad!
                    s.rightScroll       = 0;
                    sa::PlayFrontendSound(sa::SFX_SELECT);
                }
            } else {
                const int n = inApi->getBindingCount(static_cast<uint16_t>(s.editingId));
                if (s.rightSel < n && clickedDelete) {
                    inApi->removeBinding(static_cast<uint16_t>(s.editingId), s.rightSel);
                    s.rightSel = std::clamp(s.rightSel, 0, inApi->getBindingCount(static_cast<uint16_t>(s.editingId)));
                    sa::PlayFrontendSound(sa::SFX_BACK);
                } else if (s.rightSel == n) {
                    s.capturing         = true;
                    s.captureIsModifier = false;
                    s.captureHasTrigger = false;
                    s.captureModifier   = input::MakeNone();
                    s.captureTrigger    = input::MakeNone();
                    s.captureStartMs    = nowMs;
                    inApi->setCaptureActive(true);
                    sa::PlayFrontendSound(sa::SFX_SELECT);
                } else if (s.rightSel == n + 1) {
                    s.editingAction = false;
                    s.rightSel      = s.savedActionSel;
                    s.rightScroll   = s.savedActionScroll;
                    sa::PlayFrontendSound(sa::SFX_BACK);
                }
            }
        } else if (s.committedCat == 6) {
            AdjustGeneralSetting(mm, s.rightSel, 1, clickedSliderFrac);
        }
    };

    if (justLmb && s.rightHov >= 0 && s.rightHov < rightCount) {
        executeRightRow(s.rightHov, s.rightHovDel, sliderFrac);
        return false;
    }

    if (rightCount > 0) {
        if (repUp || wheelUp) {
            s.rightSel = (s.rightSel - 1 + rightCount) % rightCount;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        } else if (repDown || wheelDown) {
            s.rightSel = (s.rightSel + 1) % rightCount;
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        }
    }

    if (s.committedCat == 6 && (repLeft || repRight)) {
        ui::MarkUiCommitFlash();
        AdjustGeneralSetting(mm, s.rightSel, repRight ? 1 : -1);
        return false;
    }

    if (justDel) {
        if (s.committedCat == 0 && s.rightSel < inApi->getModifierCount()) {
            inApi->removeModifier(s.rightSel);
            s.rightSel = std::clamp(s.rightSel, 0, inApi->getModifierCount());
            sa::PlayFrontendSound(sa::SFX_BACK);
        } else if (s.editingAction && s.rightSel < inApi->getBindingCount(static_cast<uint16_t>(s.editingId))) {
            inApi->removeBinding(static_cast<uint16_t>(s.editingId), s.rightSel);
            s.rightSel = std::clamp(s.rightSel, 0, inApi->getBindingCount(static_cast<uint16_t>(s.editingId)));
            sa::PlayFrontendSound(sa::SFX_BACK);
        }
        return false;
    }

    if (justAccept && rightCount > 0) {
        executeRightRow(s.rightSel, false, -1.0f);
        return false;
    }

    if (justBack || justRmb || justEsc) {
        if (s.editingAction) {
            s.editingAction = false;
            s.rightSel      = s.savedActionSel;
            s.rightScroll   = s.savedActionScroll;
            sa::PlayFrontendSound(sa::SFX_BACK);
        } else {
            // Return to Left column: Right dims back to inactive preview at item 0, Left keeps Stage 3 committedCat!
            s.focusRight  = false;
            s.rightSel    = 0;
            s.rightScroll = 0;
            if (s.committedCat >= 0) s.catIndex = s.committedCat;
            sa::PlayFrontendSound(sa::SFX_BACK);
        }
    }
    return false;
}

} // namespace modern_menu::controls_studio
