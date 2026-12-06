#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <windows.h>

// ============================================================================
// Unified Multi-Device Input Action, Modifier, Hold & Unlimited Binding Schema
// Shared Pure C-ABI between GTA5UIKit (host), GTA5ModernMenu (Controls UI),
// ui_kit.hpp (UI navigation), and all GTA5 suite plugins.
// ============================================================================
namespace input {

enum class DeviceKind : uint8_t {
    None     = 0,
    Keyboard = 1,
    Mouse    = 2,
    Gamepad  = 3
};

enum MouseCode : uint16_t {
    MOUSE_NONE       = 0,
    MOUSE_LMB        = 1,
    MOUSE_RMB        = 2,
    MOUSE_MMB        = 3,
    MOUSE_X1         = 4,
    MOUSE_X2         = 5,
    MOUSE_WHEEL_UP   = 6,
    MOUSE_WHEEL_DOWN = 7
};

enum GamepadCode : uint16_t {
    GP_NONE         = 0,
    GP_A            = 1,  // Xbox A / PS Cross
    GP_B            = 2,  // Xbox B / PS Circle
    GP_X            = 3,  // Xbox X / PS Square
    GP_Y            = 4,  // Xbox Y / PS Triangle
    GP_LB           = 5,  // Xbox LB / PS L1
    GP_RB           = 6,  // Xbox RB / PS R1
    GP_LT           = 7,  // Xbox LT / PS L2
    GP_RT           = 8,  // Xbox RT / PS R2
    GP_LS           = 9,  // L3
    GP_RS           = 10, // R3
    GP_START        = 11, // Menu / Options
    GP_BACK         = 12, // View / Share
    GP_DPAD_UP      = 13,
    GP_DPAD_DOWN    = 14,
    GP_DPAD_LEFT    = 15,
    GP_DPAD_RIGHT   = 16,
    GP_LSTICK_UP    = 17,
    GP_LSTICK_DOWN  = 18,
    GP_LSTICK_LEFT  = 19,
    GP_LSTICK_RIGHT = 20,
    GP_RSTICK_UP    = 21,
    GP_RSTICK_DOWN  = 22,
    GP_RSTICK_LEFT  = 23,
    GP_RSTICK_RIGHT = 24
};

struct InputCode {
    uint8_t  device; // DeviceKind
    uint8_t  _pad;
    uint16_t code;   // VK code (Keyboard), MouseCode (Mouse), or GamepadCode (Gamepad)

    constexpr bool IsValid() const { return device != static_cast<uint8_t>(DeviceKind::None) && code != 0; }
    constexpr bool operator==(const InputCode& o) const { return device == o.device && code == o.code; }
    constexpr bool operator!=(const InputCode& o) const { return !(*this == o); }
};

constexpr InputCode MakeNone() { return {0, 0, 0}; }
constexpr InputCode MakeKey(uint16_t vk) { return {static_cast<uint8_t>(DeviceKind::Keyboard), 0, vk}; }
constexpr InputCode MakeMouse(uint16_t mc) { return {static_cast<uint8_t>(DeviceKind::Mouse), 0, mc}; }
constexpr InputCode MakePad(uint16_t gc) { return {static_cast<uint8_t>(DeviceKind::Gamepad), 0, gc}; }

struct ControlBinding {
    InputCode modifier; // Optional ETS 2 modifier key/button (device=None when unused)
    InputCode trigger;  // Primary key / mouse / gamepad input
    uint8_t   isHold;   // 1 = Hold action (captured via 3-second hold progress bar), 0 = Tap/Press
    uint8_t   _pad[3];

    constexpr bool IsValid() const { return trigger.IsValid(); }
    constexpr bool HasModifier() const { return modifier.IsValid(); }
    constexpr bool operator==(const ControlBinding& o) const {
        return modifier == o.modifier && trigger == o.trigger && isHold == o.isHold;
    }
};

constexpr ControlBinding MakeBind(InputCode trig, bool hold = false, InputCode mod = MakeNone()) {
    return {mod, trig, static_cast<uint8_t>(hold ? 1 : 0), {0, 0, 0}};
}

// GTA V + ETS 2 Style Controls Categories
enum class ControlCategory : uint8_t {
    Modifiers = 0, // ETS 2 combo modifier keys/buttons
    OnFoot    = 1, // Character controls + foot mod hotkeys
    Vehicles  = 2, // Cars, trucks, boats
    Bikes     = 3, // Motorcycles & bicycles
    Aircraft  = 4, // Planes & helicopters
    UI        = 5, // Menus, lists, grids, 3D preview camera
    General   = 6, // Prompts, sensitivity, invert, deadzone, reset
    Count     = 7
};

// Complete unified action registry (ALL standard GTA SA actions + Mod Suite + UI)
enum class GameAction : uint16_t {
    // --- On Foot ---
    Foot_MoveForward = 0,
    Foot_MoveBack,
    Foot_MoveLeft,
    Foot_MoveRight,
    Foot_Sprint,
    Foot_Jump,
    Foot_Crouch,
    Foot_Walk,
    Foot_Fire,
    Foot_Aim,
    Foot_NextWeapon,
    Foot_PrevWeapon,
    Foot_ZoomIn,
    Foot_ZoomOut,
    Foot_EnterExit,
    Foot_ActionAnswer,
    Foot_ChangeCamera,
    Foot_LookBehind,
    Foot_GroupFwd,
    Foot_GroupBack,
    Foot_ConvYes,
    Foot_ConvNo,
    Mod_WeaponWheel,
    Mod_Phone,
    Mod_Inventory,

    // --- Vehicles (Cars / Boats) ---
    Veh_Accelerate,
    Veh_BrakeReverse,
    Veh_SteerLeft,
    Veh_SteerRight,
    Veh_Handbrake,
    Veh_EnterExit,
    Veh_Horn,
    Veh_Fire,
    Veh_AltFire,
    Veh_LookLeft,
    Veh_LookRight,
    Veh_LookBehind,
    Veh_ChangeCamera,
    Veh_SubMission,
    Veh_RadioNext,
    Veh_RadioPrev,
    Veh_RadioWheel,
    Veh_UserTrackSkip,
    Veh_SpecialLeft,
    Veh_SpecialRight,
    Veh_SpecialUp,
    Veh_SpecialDown,

    // --- Bikes & Bicycles ---
    Bike_Accelerate,
    Bike_BrakeReverse,
    Bike_SteerLeft,
    Bike_SteerRight,
    Bike_LeanForward,
    Bike_LeanBack,
    Bike_HandbrakeHop,
    Bike_Fire,
    Bike_EnterExit,
    Bike_ChangeCamera,
    Bike_LookBehind,

    // --- Aircraft (Planes & Helicopters) ---
    Air_ThrottleUp,
    Air_ThrottleDown,
    Air_RudderLeft,
    Air_RudderRight,
    Air_PitchForward,
    Air_PitchBack,
    Air_RollLeft,
    Air_RollRight,
    Air_LandingGear,
    Air_FirePrimary,
    Air_FireSecondary,
    Air_EnterExit,
    Air_ChangeCamera,
    Air_LookBehind,

    // --- UI & Menus ---
    Ui_Up,
    Ui_Down,
    Ui_Left,
    Ui_Right,
    Ui_Accept,
    Ui_Back,
    Ui_PrevTab,
    Ui_NextTab,
    Ui_Delete,
    Ui_CamZoomIn,
    Ui_CamZoomOut,
    Ui_CamReset,

    Count
};

struct ActionMeta {
    GameAction      id;
    const char*     iniKey;
    ControlCategory category;
    const char*     rusLabel;
    const char*     engLabel;
};

inline const ActionMeta* GetActionTable(int& outCount) {
    using C = ControlCategory;
    using A = GameAction;
    static const ActionMeta kTable[] = {
        // On Foot
        {A::Foot_MoveForward,  "Foot_MoveForward",  C::OnFoot,   "Вперед",                  "Move Forward"},
        {A::Foot_MoveBack,     "Foot_MoveBack",     C::OnFoot,   "Назад",                   "Move Backward"},
        {A::Foot_MoveLeft,     "Foot_MoveLeft",     C::OnFoot,   "Влево",                   "Move Left"},
        {A::Foot_MoveRight,    "Foot_MoveRight",    C::OnFoot,   "Вправо",                  "Move Right"},
        {A::Foot_Sprint,       "Foot_Sprint",       C::OnFoot,   "Бег",                     "Sprint"},
        {A::Foot_Jump,         "Foot_Jump",         C::OnFoot,   "Прыжок",                  "Jump"},
        {A::Foot_Crouch,       "Foot_Crouch",       C::OnFoot,   "Присесть",                "Crouch"},
        {A::Foot_Walk,         "Foot_Walk",         C::OnFoot,   "Идти шагом",              "Walk"},
        {A::Foot_Fire,         "Foot_Fire",         C::OnFoot,   "Огонь / Удар",            "Fire / Attack"},
        {A::Foot_Aim,          "Foot_Aim",          C::OnFoot,   "Прицелиться",             "Aim Weapon"},
        {A::Foot_NextWeapon,   "Foot_NextWeapon",   C::OnFoot,   "Следующее оружие",        "Next Weapon"},
        {A::Foot_PrevWeapon,   "Foot_PrevWeapon",   C::OnFoot,   "Предыдущее оружие",       "Previous Weapon"},
        {A::Foot_ZoomIn,       "Foot_ZoomIn",       C::OnFoot,   "Приблизить прицел",       "Zoom In"},
        {A::Foot_ZoomOut,      "Foot_ZoomOut",      C::OnFoot,   "Отдалить прицел",         "Zoom Out"},
        {A::Foot_EnterExit,    "Foot_EnterExit",    C::OnFoot,   "Сесть в транспорт",       "Enter Vehicle"},
        {A::Foot_ActionAnswer, "Foot_ActionAnswer", C::OnFoot,   "Действие / Звонок",       "Action / Answer Call"},
        {A::Foot_ChangeCamera, "Foot_ChangeCamera", C::OnFoot,   "Смена камеры",            "Change Camera"},
        {A::Foot_LookBehind,   "Foot_LookBehind",   C::OnFoot,   "Взгляд назад",            "Look Behind"},
        {A::Foot_GroupFwd,     "Foot_GroupFwd",     C::OnFoot,   "Отряд: вперед",           "Group Forward"},
        {A::Foot_GroupBack,    "Foot_GroupBack",    C::OnFoot,   "Отряд: назад",            "Group Back"},
        {A::Foot_ConvYes,      "Foot_ConvYes",      C::OnFoot,   "Ответ: Да",               "Conversation Yes"},
        {A::Foot_ConvNo,       "Foot_ConvNo",       C::OnFoot,   "Ответ: Нет",              "Conversation No"},
        {A::Mod_WeaponWheel,   "Mod_WeaponWheel",   C::OnFoot,   "Колесо оружия",           "Weapon Wheel"},
        {A::Mod_Phone,         "Mod_Phone",         C::OnFoot,   "Телефон",                 "Phone"},
        {A::Mod_Inventory,     "Mod_Inventory",     C::OnFoot,   "Инвентарь",               "Inventory"},

        // Vehicles
        {A::Veh_Accelerate,    "Veh_Accelerate",    C::Vehicles, "Газ",                     "Accelerate"},
        {A::Veh_BrakeReverse,  "Veh_BrakeReverse",  C::Vehicles, "Тормоз / Задний ход",     "Brake / Reverse"},
        {A::Veh_SteerLeft,     "Veh_SteerLeft",     C::Vehicles, "Поворот влево",           "Steer Left"},
        {A::Veh_SteerRight,    "Veh_SteerRight",    C::Vehicles, "Поворот вправо",          "Steer Right"},
        {A::Veh_Handbrake,     "Veh_Handbrake",     C::Vehicles, "Ручной тормоз",           "Handbrake"},
        {A::Veh_EnterExit,     "Veh_EnterExit",     C::Vehicles, "Выйти из транспорта",     "Exit Vehicle"},
        {A::Veh_Horn,          "Veh_Horn",          C::Vehicles, "Сигнал",                  "Horn"},
        {A::Veh_Fire,          "Veh_Fire",          C::Vehicles, "Огонь / Нитро",           "Fire / Nitro"},
        {A::Veh_AltFire,       "Veh_AltFire",       C::Vehicles, "Альт. огонь / Гидравлика","Secondary Fire"},
        {A::Veh_LookLeft,      "Veh_LookLeft",      C::Vehicles, "Взгляд влево",            "Look Left"},
        {A::Veh_LookRight,     "Veh_LookRight",     C::Vehicles, "Взгляд вправо",           "Look Right"},
        {A::Veh_LookBehind,    "Veh_LookBehind",    C::Vehicles, "Взгляд назад",            "Look Behind"},
        {A::Veh_ChangeCamera,  "Veh_ChangeCamera",  C::Vehicles, "Смена камеры",            "Change Camera"},
        {A::Veh_SubMission,    "Veh_SubMission",    C::Vehicles, "Доп. миссия",             "Sub-Mission"},
        {A::Veh_RadioNext,     "Veh_RadioNext",     C::Vehicles, "След. радиостанция",      "Next Radio"},
        {A::Veh_RadioPrev,     "Veh_RadioPrev",     C::Vehicles, "Пред. радиостанция",      "Previous Radio"},
        {A::Veh_RadioWheel,    "Veh_RadioWheel",    C::Vehicles, "Колесо радио",            "Radio Wheel"},
        {A::Veh_UserTrackSkip, "Veh_UserTrackSkip", C::Vehicles, "След. свой трек",         "User Track Skip"},
        {A::Veh_SpecialLeft,   "Veh_SpecialLeft",   C::Vehicles, "Спец. влево",             "Special Left"},
        {A::Veh_SpecialRight,  "Veh_SpecialRight",  C::Vehicles, "Спец. вправо",            "Special Right"},
        {A::Veh_SpecialUp,     "Veh_SpecialUp",     C::Vehicles, "Спец. вверх",             "Special Up"},
        {A::Veh_SpecialDown,   "Veh_SpecialDown",   C::Vehicles, "Спец. вниз",              "Special Down"},

        // Bikes & Bicycles
        {A::Bike_Accelerate,   "Bike_Accelerate",   C::Bikes,    "Газ / Крутить педали",    "Accelerate / Pedal"},
        {A::Bike_BrakeReverse, "Bike_BrakeReverse", C::Bikes,    "Тормоз / Назад",          "Brake / Reverse"},
        {A::Bike_SteerLeft,    "Bike_SteerLeft",    C::Bikes,    "Поворот влево",           "Steer Left"},
        {A::Bike_SteerRight,   "Bike_SteerRight",   C::Bikes,    "Поворот вправо",          "Steer Right"},
        {A::Bike_LeanForward,  "Bike_LeanForward",  C::Bikes,    "Наклон вперед",           "Lean Forward"},
        {A::Bike_LeanBack,     "Bike_LeanBack",     C::Bikes,    "Наклон назад",            "Lean Back"},
        {A::Bike_HandbrakeHop, "Bike_HandbrakeHop", C::Bikes,    "Ручник / Прыжок BMX",     "Handbrake / Bunny Hop"},
        {A::Bike_Fire,         "Bike_Fire",         C::Bikes,    "Стрельба с байка",        "Fire / Drive-By"},
        {A::Bike_EnterExit,    "Bike_EnterExit",    C::Bikes,    "Слезать с байка",         "Dismount Bike"},
        {A::Bike_ChangeCamera, "Bike_ChangeCamera", C::Bikes,    "Смена камеры",            "Change Camera"},
        {A::Bike_LookBehind,   "Bike_LookBehind",   C::Bikes,    "Взгляд назад",            "Look Behind"},

        // Aircraft
        {A::Air_ThrottleUp,    "Air_ThrottleUp",    C::Aircraft, "Тяга вверх",              "Throttle Up"},
        {A::Air_ThrottleDown,  "Air_ThrottleDown",  C::Aircraft, "Тяга вниз",               "Throttle Down"},
        {A::Air_RudderLeft,    "Air_RudderLeft",    C::Aircraft, "Рыскание влево",          "Rudder Left"},
        {A::Air_RudderRight,   "Air_RudderRight",   C::Aircraft, "Рыскание вправо",         "Rudder Right"},
        {A::Air_PitchForward,  "Air_PitchForward",  C::Aircraft, "Тангаж вниз",             "Pitch Forward"},
        {A::Air_PitchBack,     "Air_PitchBack",     C::Aircraft, "Тангаж вверх",            "Pitch Back"},
        {A::Air_RollLeft,      "Air_RollLeft",      C::Aircraft, "Крен влево",              "Roll Left"},
        {A::Air_RollRight,     "Air_RollRight",     C::Aircraft, "Крен вправо",             "Roll Right"},
        {A::Air_LandingGear,   "Air_LandingGear",   C::Aircraft, "Шасси / Доп. миссия",     "Landing Gear"},
        {A::Air_FirePrimary,   "Air_FirePrimary",   C::Aircraft, "Основное оружие",         "Primary Weapon"},
        {A::Air_FireSecondary, "Air_FireSecondary", C::Aircraft, "Ракеты / Альт. огонь",    "Secondary Weapon"},
        {A::Air_EnterExit,     "Air_EnterExit",     C::Aircraft, "Выйти / Прыгнуть",        "Exit Aircraft"},
        {A::Air_ChangeCamera,  "Air_ChangeCamera",  C::Aircraft, "Смена камеры",            "Change Camera"},
        {A::Air_LookBehind,    "Air_LookBehind",    C::Aircraft, "Взгляд назад",            "Look Behind"},

        // UI & Menus
        {A::Ui_Up,             "Ui_Up",             C::UI,       "Вверх по списку",         "Navigate Up"},
        {A::Ui_Down,           "Ui_Down",           C::UI,       "Вниз по списку",          "Navigate Down"},
        {A::Ui_Left,           "Ui_Left",           C::UI,       "Влево / Уменьшить",       "Left / Decrease"},
        {A::Ui_Right,          "Ui_Right",          C::UI,       "Вправо / Увеличить",      "Right / Increase"},
        {A::Ui_Accept,         "Ui_Accept",         C::UI,       "Выбрать / Принять",       "Accept / Select"},
        {A::Ui_Back,           "Ui_Back",           C::UI,       "Назад / Закрыть",         "Back / Cancel"},
        {A::Ui_PrevTab,        "Ui_PrevTab",        C::UI,       "Предыдущая вкладка",      "Previous Tab"},
        {A::Ui_NextTab,        "Ui_NextTab",        C::UI,       "Следующая вкладка",       "Next Tab"},
        {A::Ui_Delete,         "Ui_Delete",         C::UI,       "Удалить / Сбросить",      "Delete / Clear"},
        {A::Ui_CamZoomIn,      "Ui_CamZoomIn",      C::UI,       "Приблизить камеру",       "3D Camera Zoom In"},
        {A::Ui_CamZoomOut,     "Ui_CamZoomOut",     C::UI,       "Отдалить камеру",         "3D Camera Zoom Out"},
        {A::Ui_CamReset,       "Ui_CamReset",       C::UI,       "Сбросить камеру",         "Reset 3D Camera"}
    };
    outCount = static_cast<int>(sizeof(kTable) / sizeof(kTable[0]));
    return kTable;
}

inline const ActionMeta* FindActionMeta(GameAction act) {
    int n = 0;
    const ActionMeta* tbl = GetActionTable(n);
    const int idx = static_cast<int>(act);
    if (idx >= 0 && idx < n && tbl[idx].id == act) return &tbl[idx];
    for (int i = 0; i < n; ++i) {
        if (tbl[i].id == act) return &tbl[i];
    }
    return nullptr;
}

// Human-readable label for any InputCode (adapts Gamepad names to Xbox vs PlayStation 4/5!)
inline std::string FormatInputCode(InputCode ic, bool isPlayStation, bool useRussian) {
    if (!ic.IsValid()) return "";
    const auto dev = static_cast<DeviceKind>(ic.device);
    if (dev == DeviceKind::Mouse) {
        switch (ic.code) {
            case MOUSE_LMB:        return useRussian ? "ЛКМ"     : "LMB";
            case MOUSE_RMB:        return useRussian ? "ПКМ"     : "RMB";
            case MOUSE_MMB:        return useRussian ? "СКМ"     : "MMB";
            case MOUSE_X1:         return "M4";
            case MOUSE_X2:         return "M5";
            case MOUSE_WHEEL_UP:   return useRussian ? "Колесо ↑" : "Wheel Up";
            case MOUSE_WHEEL_DOWN: return useRussian ? "Колесо ↓" : "Wheel Down";
            default:               return "Mouse";
        }
    }
    if (dev == DeviceKind::Gamepad) {
        switch (ic.code) {
            case GP_A:            return isPlayStation ? "Cross"    : "A";
            case GP_B:            return isPlayStation ? "Circle"   : "B";
            case GP_X:            return isPlayStation ? "Square"   : "X";
            case GP_Y:            return isPlayStation ? "Triangle" : "Y";
            case GP_LB:           return isPlayStation ? "L1"       : "LB";
            case GP_RB:           return isPlayStation ? "R1"       : "RB";
            case GP_LT:           return isPlayStation ? "L2"       : "LT";
            case GP_RT:           return isPlayStation ? "R2"       : "RT";
            case GP_LS:           return "L3";
            case GP_RS:           return "R3";
            case GP_START:        return isPlayStation ? "Options"  : "Menu";
            case GP_BACK:         return isPlayStation ? "Share"    : "View";
            case GP_DPAD_UP:      return "D-Pad Up";
            case GP_DPAD_DOWN:    return "D-Pad Down";
            case GP_DPAD_LEFT:    return "D-Pad Left";
            case GP_DPAD_RIGHT:   return "D-Pad Right";
            case GP_LSTICK_UP:    return "LS Up";
            case GP_LSTICK_DOWN:  return "LS Down";
            case GP_LSTICK_LEFT:  return "LS Left";
            case GP_LSTICK_RIGHT: return "LS Right";
            case GP_RSTICK_UP:    return "RS Up";
            case GP_RSTICK_DOWN:  return "RS Down";
            case GP_RSTICK_LEFT:  return "RS Left";
            case GP_RSTICK_RIGHT: return "RS Right";
            default:              return "Pad";
        }
    }
    // Keyboard VK
    const uint16_t vk = ic.code;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        return std::string(1, static_cast<char>(vk));
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        return "F" + std::to_string(vk - VK_F1 + 1);
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        return "Num" + std::to_string(vk - VK_NUMPAD0);
    }
    switch (vk) {
        case VK_LCONTROL: case VK_CONTROL: return "LCtrl";
        case VK_RCONTROL:                  return "RCtrl";
        case VK_LSHIFT:   case VK_SHIFT:   return "LShift";
        case VK_RSHIFT:                    return "RShift";
        case VK_LMENU:    case VK_MENU:    return "LAlt";
        case VK_RMENU:                     return "RAlt";
        case VK_SPACE:                     return useRussian ? "Пробел" : "Space";
        case VK_RETURN:                    return "Enter";
        case VK_BACK:                      return "Back";
        case VK_TAB:                       return "Tab";
        case VK_CAPITAL:                   return "Caps";
        case VK_ESCAPE:                    return "Esc";
        case VK_DELETE:                    return "Del";
        case VK_INSERT:                    return "Ins";
        case VK_HOME:                      return "Home";
        case VK_END:                       return "End";
        case VK_PRIOR:                     return "PgUp";
        case VK_NEXT:                      return "PgDn";
        case VK_UP:                        return "Up";
        case VK_DOWN:                      return "Down";
        case VK_LEFT:                      return "Left";
        case VK_RIGHT:                     return "Right";
        case VK_OEM_MINUS: case VK_SUBTRACT: return "-";
        case VK_OEM_PLUS:  case VK_ADD:      return "+";
        case VK_OEM_4:                     return "[";
        case VK_OEM_6:                     return "]";
        case VK_OEM_1:                     return ";";
        case VK_OEM_7:                     return "'";
        case VK_OEM_COMMA:                 return ",";
        case VK_OEM_PERIOD:                return ".";
        case VK_OEM_2:                     return "/";
        case VK_OEM_5:                     return "\\";
        case VK_OEM_3:                     return "`";
        default: {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "K%u", static_cast<unsigned>(vk));
            return buf;
        }
    }
}

// Formats a single InputCode into inline rich ~key:...~ token (auto-renders PromptFont icons!)
inline std::string FormatInputCodeRich(InputCode ic, bool isPlayStation, bool useRussian) {
    if (!ic.IsValid()) return "";
    const auto dev = static_cast<DeviceKind>(ic.device);
    if (dev == DeviceKind::Mouse) {
        switch (ic.code) {
            case MOUSE_LMB:        return "~key:LMB~";
            case MOUSE_RMB:        return "~key:RMB~";
            case MOUSE_WHEEL_UP:
            case MOUSE_WHEEL_DOWN: return "~key:WHEEL~";
            default: break;
        }
    }
    return "~key:" + FormatInputCode(ic, isPlayStation, useRussian) + "~";
}

inline std::string FormatBindingText(const ControlBinding& b, bool isPlayStation, bool useRussian) {
    if (!b.IsValid()) return "";
    std::string out;
    if (b.HasModifier()) {
        out += FormatInputCode(b.modifier, isPlayStation, useRussian);
        out += " + ";
    }
    out += FormatInputCode(b.trigger, isPlayStation, useRussian);
    if (b.isHold) {
        out += useRussian ? " (зажать)" : " (Hold)";
    }
    return out;
}

// Pure C-ABI Input Service hosted by GTA5UIKit.asi & exposed via modbus::SharedBus::inputApi
struct InputApi {
    bool    isReady;
    uint8_t _pad[3];

    // Live gameplay & UI action queries (evaluate KB+M + Xbox/PS4-5 + Modifiers + Hold!)
    bool  (__cdecl* isDown)(uint16_t actionId);
    bool  (__cdecl* isJustPressed)(uint16_t actionId);
    bool  (__cdecl* isRepeated)(uint16_t actionId);
    float (__cdecl* getAnalog)(uint16_t actionId); // 0..1 analog strength (triggers/sticks/digital)

    // Unlimited binding inspection & editing (zero hardcoded 3-slot cap!)
    int   (__cdecl* getBindingCount)(uint16_t actionId);
    bool  (__cdecl* getBinding)(uint16_t actionId, int index, ControlBinding* outBind);
    bool  (__cdecl* addBinding)(uint16_t actionId, const ControlBinding* bind);
    bool  (__cdecl* removeBinding)(uint16_t actionId, int index);
    void  (__cdecl* clearActionBindings)(uint16_t actionId);

    // ETS 2 Modifier Keys registry (unlimited!)
    int   (__cdecl* getModifierCount)();
    bool  (__cdecl* getModifier)(int index, InputCode* outCode);
    bool  (__cdecl* addModifier)(const InputCode* code);
    bool  (__cdecl* removeModifier)(int index);
    bool  (__cdecl* isRegisteredModifier)(const InputCode* code);

    // Settings & Persistence (GTA5Controls.ini)
    int   (__cdecl* getDeadzonePct)();         // 10..45
    void  (__cdecl* setDeadzonePct)(int pct);
    int   (__cdecl* getHoldThresholdMs)();     // 200..800
    void  (__cdecl* setHoldThresholdMs)(int ms);
    void  (__cdecl* resetDefaults)();
    void  (__cdecl* saveConfig)();

    // Live Capture Helper (reads currently held modifier + newly pressed trigger + hold state across KB/Mouse/Gamepad!)
    bool  (__cdecl* pollAnyHeldModifier)(InputCode* outMod);
    bool  (__cdecl* pollAnyRawTrigger)(bool allowModifiers, InputCode* outCode);
    bool  (__cdecl* isRawCodeDown)(const InputCode* code);
    void  (__cdecl* setCaptureActive)(bool capturing);
};

} // namespace input
