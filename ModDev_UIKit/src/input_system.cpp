#include "input_system.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>

#include "common_utils.hpp"
#include "input_actions.hpp"
#include "integrations/gamepad.hpp"
#include "integrations/sacoop.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"

namespace uikit_input {

namespace {

using FnVoid = void(__cdecl*)();

constexpr int kActionCount = static_cast<int>(input::GameAction::Count);

struct ActionRuntime {
    bool     down        = false;
    bool     prevDown    = false;
    bool     justPressed = false;
    bool     repeated    = false;
    float    analog      = 0.0f;
    uint32_t nextRepMs   = 0u;
    std::vector<uint32_t> holdStartMs; // Per-binding hold timer
};

std::string g_iniPath;
std::vector<input::InputCode> g_modifiers;
std::array<std::vector<input::ControlBinding>, kActionCount> g_bindings;
std::array<ActionRuntime, kActionCount> g_rt;

int      g_deadzonePct     = 22;
int      g_holdThresholdMs = 320;
bool     g_captureActive   = false;
uint32_t g_lastTickFrame   = 0xFFFFFFFFu;
uint32_t g_lastTickMs      = 0u;

// Edge detection for raw capture (Keyboard VKs 0..255, Mouse 1..7, Gamepad 1..24)
bool g_prevRawKb[256]    = {};
bool g_prevRawMouse[8]   = {};
bool g_prevRawPad[26]    = {};
float g_frameWheel       = 0.0f;

// Verified hook slots for CPad::UpdatePads (0x00541DD0)
constexpr int kMaxPadHooks = 4;
FnVoid g_origUpdatePads[kMaxPadHooks] = {};
int    g_padHookCount = 0;

// ============================================================================
// Raw Multi-Device Hardware Sampling (Keyboard + Mouse + Xbox/PS4-5 Gamepad)
// ============================================================================
float ReadRawAnalog(input::InputCode ic) {
    if (!ic.IsValid()) return 0.0f;
    const auto dev = static_cast<input::DeviceKind>(ic.device);
    if (dev == input::DeviceKind::Keyboard) {
        if (ic.code >= 256) return 0.0f;
        // Support left/right modifier distinction as well as generic VK_CONTROL/SHIFT/MENU
        return ((GetAsyncKeyState(ic.code) & 0x8000) != 0) ? 1.0f : 0.0f;
    }
    if (dev == input::DeviceKind::Mouse) {
        switch (ic.code) {
            case input::MOUSE_LMB:        return ((GetAsyncKeyState(VK_LBUTTON)  & 0x8000) != 0) ? 1.0f : 0.0f;
            case input::MOUSE_RMB:        return ((GetAsyncKeyState(VK_RBUTTON)  & 0x8000) != 0) ? 1.0f : 0.0f;
            case input::MOUSE_MMB:        return ((GetAsyncKeyState(VK_MBUTTON)  & 0x8000) != 0) ? 1.0f : 0.0f;
            case input::MOUSE_X1:         return ((GetAsyncKeyState(VK_XBUTTON1) & 0x8000) != 0) ? 1.0f : 0.0f;
            case input::MOUSE_X2:         return ((GetAsyncKeyState(VK_XBUTTON2) & 0x8000) != 0) ? 1.0f : 0.0f;
            case input::MOUSE_WHEEL_UP:   return (g_frameWheel >  0.05f) ? 1.0f : 0.0f;
            case input::MOUSE_WHEEL_DOWN: return (g_frameWheel < -0.05f) ? 1.0f : 0.0f;
            default:                      return 0.0f;
        }
    }
    if (dev == input::DeviceKind::Gamepad) {
        const auto* gp = modbus::GetGamepad();
        if (!gp || !gp->connected) return 0.0f;
        const float dz = std::clamp(static_cast<float>(g_deadzonePct) * 0.01f, 0.08f, 0.45f);
        auto axisPos = [&](float v) -> float {
            if (v <= dz) return 0.0f;
            return std::clamp((v - dz) / (1.0f - dz), 0.0f, 1.0f);
        };
        using namespace integrations::gamepad;
        const uint32_t b = gp->buttonsDown;
        switch (ic.code) {
            case input::GP_A:            return (b & BTN_A)     ? 1.0f : 0.0f;
            case input::GP_B:            return (b & BTN_B)     ? 1.0f : 0.0f;
            case input::GP_X:            return (b & BTN_X)     ? 1.0f : 0.0f;
            case input::GP_Y:            return (b & BTN_Y)     ? 1.0f : 0.0f;
            case input::GP_LB:           return (b & BTN_LB)    ? 1.0f : 0.0f;
            case input::GP_RB:           return (b & BTN_RB)    ? 1.0f : 0.0f;
            case input::GP_LT:           return (gp->leftTrigger  > 0.12f) ? gp->leftTrigger  : ((b & BTN_LT) ? 1.0f : 0.0f);
            case input::GP_RT:           return (gp->rightTrigger > 0.12f) ? gp->rightTrigger : ((b & BTN_RT) ? 1.0f : 0.0f);
            case input::GP_LS:           return (b & BTN_LS)    ? 1.0f : 0.0f;
            case input::GP_RS:           return (b & BTN_RS)    ? 1.0f : 0.0f;
            case input::GP_START:        return (b & BTN_START) ? 1.0f : 0.0f;
            case input::GP_BACK:         return (b & BTN_BACK)  ? 1.0f : 0.0f;
            case input::GP_DPAD_UP:      return (b & BTN_UP)    && (gp->leftY <=  0.50f) ? 1.0f : 0.0f;
            case input::GP_DPAD_DOWN:    return (b & BTN_DOWN)  && (gp->leftY >= -0.50f) ? 1.0f : 0.0f;
            case input::GP_DPAD_LEFT:    return (b & BTN_LEFT)  && (gp->leftX >= -0.50f) ? 1.0f : 0.0f;
            case input::GP_DPAD_RIGHT:   return (b & BTN_RIGHT) && (gp->leftX <=  0.50f) ? 1.0f : 0.0f;
            case input::GP_LSTICK_UP:    return axisPos( gp->leftY);
            case input::GP_LSTICK_DOWN:  return axisPos(-gp->leftY);
            case input::GP_LSTICK_LEFT:  return axisPos(-gp->leftX);
            case input::GP_LSTICK_RIGHT: return axisPos( gp->leftX);
            case input::GP_RSTICK_UP:    return axisPos( gp->rightY);
            case input::GP_RSTICK_DOWN:  return axisPos(-gp->rightY);
            case input::GP_RSTICK_LEFT:  return axisPos(-gp->rightX);
            case input::GP_RSTICK_RIGHT: return axisPos( gp->rightX);
            default:                     return 0.0f;
        }
    }
    return 0.0f;
}

bool IsRawDown(input::InputCode ic) {
    return ReadRawAnalog(ic) > 0.30f;
}

bool IsRegisteredModifierImpl(input::InputCode ic) {
    for (const auto& m : g_modifiers) {
        if (m == ic) return true;
    }
    return false;
}

// ============================================================================
// Complete Default Bindings (Standard GTA SA PC + Modern GTA V Gamepad + Mods)
// ============================================================================
void LoadDefaults() {
    using namespace input;
    using A = GameAction;

    g_modifiers = {
        MakeKey(VK_LCONTROL),
        MakeKey(VK_LSHIFT),
        MakeKey(VK_LMENU),
        MakePad(GP_LB)
    };

    for (auto& v : g_bindings) v.clear();
    auto set = [&](A act, std::initializer_list<ControlBinding> list) {
        g_bindings[static_cast<int>(act)].assign(list.begin(), list.end());
    };

    // --- On Foot (Clean Modern PC + GTA V Gamepad — no obsolete LCtrl/Arrow/Enter clutter!) ---
    set(A::Foot_MoveForward,  {MakeBind(MakeKey('W')), MakeBind(MakePad(GP_LSTICK_UP))});
    set(A::Foot_MoveBack,     {MakeBind(MakeKey('S')), MakeBind(MakePad(GP_LSTICK_DOWN))});
    set(A::Foot_MoveLeft,     {MakeBind(MakeKey('A')), MakeBind(MakePad(GP_LSTICK_LEFT))});
    set(A::Foot_MoveRight,    {MakeBind(MakeKey('D')), MakeBind(MakePad(GP_LSTICK_RIGHT))});
    set(A::Foot_Sprint,       {MakeBind(MakeKey(VK_SPACE)),  MakeBind(MakePad(GP_A))});
    set(A::Foot_Jump,         {MakeBind(MakeKey(VK_LSHIFT)), MakeBind(MakePad(GP_X))});
    set(A::Foot_Crouch,       {MakeBind(MakeKey('C')),       MakeBind(MakePad(GP_LS))});
    set(A::Foot_Walk,         {MakeBind(MakeKey(VK_LMENU))});
    set(A::Foot_Fire,         {MakeBind(MakeMouse(MOUSE_LMB)), MakeBind(MakePad(GP_RT))});
    set(A::Foot_Aim,          {MakeBind(MakeMouse(MOUSE_RMB)), MakeBind(MakePad(GP_LT))});
    set(A::Foot_NextWeapon,   {MakeBind(MakeMouse(MOUSE_WHEEL_DOWN)), MakeBind(MakeKey('E')), MakeBind(MakePad(GP_DPAD_RIGHT))});
    set(A::Foot_PrevWeapon,   {MakeBind(MakeMouse(MOUSE_WHEEL_UP)),   MakeBind(MakeKey('Q')), MakeBind(MakePad(GP_DPAD_LEFT))});
    set(A::Foot_ZoomIn,       {MakeBind(MakeMouse(MOUSE_WHEEL_UP)),   MakeBind(MakeKey('X')), MakeBind(MakePad(GP_RB))});
    set(A::Foot_ZoomOut,      {MakeBind(MakeMouse(MOUSE_WHEEL_DOWN)), MakeBind(MakeKey('Z')), MakeBind(MakePad(GP_LB))});
    set(A::Foot_EnterExit,    {MakeBind(MakeKey('F')), MakeBind(MakePad(GP_Y))});
    set(A::Foot_ActionAnswer, {MakeBind(MakeKey(VK_TAB)), MakeBind(MakePad(GP_LB))});
    set(A::Foot_ChangeCamera, {MakeBind(MakeKey('V')), MakeBind(MakePad(GP_BACK))});
    set(A::Foot_LookBehind,   {MakeBind(MakeMouse(MOUSE_MMB)), MakeBind(MakePad(GP_RS))});
    set(A::Foot_GroupFwd,     {MakeBind(MakeKey('G')), MakeBind(MakePad(GP_DPAD_UP))});
    set(A::Foot_GroupBack,    {MakeBind(MakeKey('H')), MakeBind(MakePad(GP_DPAD_DOWN))});
    set(A::Foot_ConvYes,      {MakeBind(MakeKey('Y')), MakeBind(MakePad(GP_DPAD_RIGHT))});
    set(A::Foot_ConvNo,       {MakeBind(MakeKey('N')), MakeBind(MakePad(GP_DPAD_LEFT))});
    set(A::Mod_WeaponWheel,   {MakeBind(MakeKey(VK_TAB), false), MakeBind(MakePad(GP_LB), false)});
    set(A::Mod_Phone,         {MakeBind(MakeKey(VK_F6)), MakeBind(MakePad(GP_DPAD_UP), true)});
    set(A::Mod_Inventory,     {MakeBind(MakeKey(VK_F7))});

    // --- Vehicles (Cars / Boats) ---
    set(A::Veh_Accelerate,    {MakeBind(MakeKey('W')), MakeBind(MakePad(GP_RT))});
    set(A::Veh_BrakeReverse,  {MakeBind(MakeKey('S')), MakeBind(MakePad(GP_LT))});
    set(A::Veh_SteerLeft,     {MakeBind(MakeKey('A')), MakeBind(MakePad(GP_LSTICK_LEFT))});
    set(A::Veh_SteerRight,    {MakeBind(MakeKey('D')), MakeBind(MakePad(GP_LSTICK_RIGHT))});
    set(A::Veh_Handbrake,     {MakeBind(MakeKey(VK_SPACE)), MakeBind(MakePad(GP_RB)), MakeBind(MakePad(GP_A))});
    set(A::Veh_EnterExit,     {MakeBind(MakeKey('F')), MakeBind(MakePad(GP_Y))});
    set(A::Veh_Horn,          {MakeBind(MakeKey('H')), MakeBind(MakePad(GP_LS))});
    set(A::Veh_Fire,          {MakeBind(MakeMouse(MOUSE_LMB)), MakeBind(MakePad(GP_LB))});
    set(A::Veh_AltFire,       {MakeBind(MakeMouse(MOUSE_RMB)), MakeBind(MakePad(GP_B))});
    set(A::Veh_LookLeft,      {MakeBind(MakeKey('Q'))});
    set(A::Veh_LookRight,     {MakeBind(MakeKey('E'))});
    set(A::Veh_LookBehind,    {MakeBind(MakeMouse(MOUSE_MMB)), MakeBind(MakePad(GP_RS))});
    set(A::Veh_ChangeCamera,  {MakeBind(MakeKey('V')), MakeBind(MakePad(GP_BACK))});
    set(A::Veh_SubMission,    {MakeBind(MakeKey('2')), MakeBind(MakePad(GP_RS), true)});
    set(A::Veh_RadioNext,     {MakeBind(MakeMouse(MOUSE_WHEEL_UP)),   MakeBind(MakePad(GP_DPAD_RIGHT))});
    set(A::Veh_RadioPrev,     {MakeBind(MakeMouse(MOUSE_WHEEL_DOWN)), MakeBind(MakePad(GP_DPAD_LEFT))});
    set(A::Veh_RadioWheel,    {MakeBind(MakeKey('R')), MakeBind(MakePad(GP_DPAD_LEFT), true)});
    set(A::Veh_UserTrackSkip, {MakeBind(MakeKey(VK_F5))});
    set(A::Veh_SpecialLeft,   {MakeBind(MakeKey(VK_NUMPAD4))});
    set(A::Veh_SpecialRight,  {MakeBind(MakeKey(VK_NUMPAD6))});
    set(A::Veh_SpecialUp,     {MakeBind(MakeKey(VK_NUMPAD8))});
    set(A::Veh_SpecialDown,   {MakeBind(MakeKey(VK_NUMPAD2))});

    // --- Bikes & Bicycles ---
    set(A::Bike_Accelerate,   {MakeBind(MakeKey('W')), MakeBind(MakePad(GP_RT)), MakeBind(MakePad(GP_A))});
    set(A::Bike_BrakeReverse, {MakeBind(MakeKey('S')), MakeBind(MakePad(GP_LT)), MakeBind(MakePad(GP_X))});
    set(A::Bike_SteerLeft,    {MakeBind(MakeKey('A')), MakeBind(MakePad(GP_LSTICK_LEFT))});
    set(A::Bike_SteerRight,   {MakeBind(MakeKey('D')), MakeBind(MakePad(GP_LSTICK_RIGHT))});
    set(A::Bike_LeanForward,  {MakeBind(MakeKey(VK_UP)),   MakeBind(MakePad(GP_LSTICK_UP))});
    set(A::Bike_LeanBack,     {MakeBind(MakeKey(VK_DOWN)), MakeBind(MakePad(GP_LSTICK_DOWN))});
    set(A::Bike_HandbrakeHop, {MakeBind(MakeKey(VK_SPACE)), MakeBind(MakePad(GP_RB))});
    set(A::Bike_Fire,         {MakeBind(MakeMouse(MOUSE_LMB)), MakeBind(MakePad(GP_LB))});
    set(A::Bike_EnterExit,    {MakeBind(MakeKey('F')), MakeBind(MakePad(GP_Y))});
    set(A::Bike_ChangeCamera, {MakeBind(MakeKey('V')), MakeBind(MakePad(GP_BACK))});
    set(A::Bike_LookBehind,   {MakeBind(MakeMouse(MOUSE_MMB)), MakeBind(MakePad(GP_RS))});

    // --- Aircraft ---
    set(A::Air_ThrottleUp,    {MakeBind(MakeKey('W')), MakeBind(MakePad(GP_RT))});
    set(A::Air_ThrottleDown,  {MakeBind(MakeKey('S')), MakeBind(MakePad(GP_LT))});
    set(A::Air_RudderLeft,    {MakeBind(MakeKey('Q')), MakeBind(MakePad(GP_LB))});
    set(A::Air_RudderRight,   {MakeBind(MakeKey('E')), MakeBind(MakePad(GP_RB))});
    set(A::Air_PitchForward,  {MakeBind(MakeKey(VK_UP)),   MakeBind(MakePad(GP_LSTICK_UP))});
    set(A::Air_PitchBack,     {MakeBind(MakeKey(VK_DOWN)), MakeBind(MakePad(GP_LSTICK_DOWN))});
    set(A::Air_RollLeft,      {MakeBind(MakeKey('A')), MakeBind(MakePad(GP_LSTICK_LEFT))});
    set(A::Air_RollRight,     {MakeBind(MakeKey('D')), MakeBind(MakePad(GP_LSTICK_RIGHT))});
    set(A::Air_LandingGear,   {MakeBind(MakeKey('2')), MakeBind(MakePad(GP_RS))});
    set(A::Air_FirePrimary,   {MakeBind(MakeMouse(MOUSE_LMB)), MakeBind(MakePad(GP_A))});
    set(A::Air_FireSecondary, {MakeBind(MakeKey(VK_SPACE)), MakeBind(MakePad(GP_B))});
    set(A::Air_EnterExit,     {MakeBind(MakeKey('F')), MakeBind(MakePad(GP_Y))});
    set(A::Air_ChangeCamera,  {MakeBind(MakeKey('V')), MakeBind(MakePad(GP_BACK))});
    set(A::Air_LookBehind,    {MakeBind(MakeMouse(MOUSE_MMB)), MakeBind(MakePad(GP_LS))});

    // --- UI & Menus ---
    set(A::Ui_Up,             {MakeBind(MakeKey(VK_UP)),    MakeBind(MakeKey('W')), MakeBind(MakePad(GP_DPAD_UP)),    MakeBind(MakePad(GP_LSTICK_UP))});
    set(A::Ui_Down,           {MakeBind(MakeKey(VK_DOWN)),  MakeBind(MakeKey('S')), MakeBind(MakePad(GP_DPAD_DOWN)),  MakeBind(MakePad(GP_LSTICK_DOWN))});
    set(A::Ui_Left,           {MakeBind(MakeKey(VK_LEFT)),  MakeBind(MakeKey('A')), MakeBind(MakePad(GP_DPAD_LEFT)),  MakeBind(MakePad(GP_LSTICK_LEFT))});
    set(A::Ui_Right,          {MakeBind(MakeKey(VK_RIGHT)), MakeBind(MakeKey('D')), MakeBind(MakePad(GP_DPAD_RIGHT)), MakeBind(MakePad(GP_LSTICK_RIGHT))});
    set(A::Ui_Accept,         {MakeBind(MakeKey(VK_RETURN)), MakeBind(MakeKey('F')), MakeBind(MakePad(GP_A))});
    set(A::Ui_Back,           {MakeBind(MakeKey(VK_BACK)),   MakeBind(MakeMouse(MOUSE_RMB)), MakeBind(MakePad(GP_B))});
    set(A::Ui_PrevTab,        {MakeBind(MakeKey('Q')), MakeBind(MakePad(GP_LB))});
    set(A::Ui_NextTab,        {MakeBind(MakeKey('E')), MakeBind(MakePad(GP_RB))});
    set(A::Ui_Delete,         {MakeBind(MakeKey(VK_DELETE)), MakeBind(MakePad(GP_X))});
    set(A::Ui_CamZoomIn,      {MakeBind(MakeKey('Z')), MakeBind(MakePad(GP_RT))});
    set(A::Ui_CamZoomOut,     {MakeBind(MakeKey('X')), MakeBind(MakePad(GP_LT))});
    set(A::Ui_CamReset,       {MakeBind(MakeKey('C')), MakeBind(MakePad(GP_RS))});

    g_deadzonePct     = 22;
    g_holdThresholdMs = 320;
}

// ============================================================================
// INI Serialization / Deserialization (GTA5Controls.ini — Unlimited Bindings!)
// ============================================================================
std::string SerializeCode(input::InputCode ic) {
    if (!ic.IsValid()) return "";
    const char* pfx = (ic.device == static_cast<uint8_t>(input::DeviceKind::Keyboard)) ? "K"
                    : (ic.device == static_cast<uint8_t>(input::DeviceKind::Mouse))    ? "M" : "G";
    return std::string(pfx) + ":" + std::to_string(ic.code);
}

input::InputCode ParseCode(const std::string& s) {
    if (s.size() < 3 || s[1] != ':') return input::MakeNone();
    uint16_t val = static_cast<uint16_t>(std::atoi(s.c_str() + 2));
    if (val == 0) return input::MakeNone();
    if (s[0] == 'K') return input::MakeKey(val);
    if (s[0] == 'M') return input::MakeMouse(val);
    if (s[0] == 'G') return input::MakePad(val);
    return input::MakeNone();
}

std::string SerializeBinding(const input::ControlBinding& b) {
    if (!b.IsValid()) return "";
    std::string out;
    if (b.HasModifier()) {
        out += SerializeCode(b.modifier);
        out += "+";
    }
    out += SerializeCode(b.trigger);
    if (b.isHold) out += ":H";
    return out;
}

input::ControlBinding ParseBinding(std::string s) {
    input::ControlBinding b{};
    if (s.empty()) return b;
    if (s.size() >= 2 && s.substr(s.size() - 2) == ":H") {
        b.isHold = 1;
        s.resize(s.size() - 2);
    }
    size_t plus = s.find('+');
    if (plus != std::string::npos) {
        b.modifier = ParseCode(s.substr(0, plus));
        b.trigger  = ParseCode(s.substr(plus + 1));
    } else {
        b.trigger = ParseCode(s);
    }
    return b;
}

void SaveConfigImpl() {
    if (g_iniPath.empty()) return;
    const char* p = g_iniPath.c_str();

    WritePrivateProfileStringA("Settings", "ControlsSchema",  "2", p);
    WritePrivateProfileStringA("Settings", "GamepadDeadzone", std::to_string(g_deadzonePct).c_str(), p);
    WritePrivateProfileStringA("Settings", "HoldThresholdMs", std::to_string(g_holdThresholdMs).c_str(), p);

    std::string modLine;
    for (size_t i = 0; i < g_modifiers.size(); ++i) {
        if (i > 0) modLine += ",";
        modLine += SerializeCode(g_modifiers[i]);
    }
    WritePrivateProfileStringA("Modifiers", "List", modLine.c_str(), p);

    int count = 0;
    const auto* tbl = input::GetActionTable(count);
    for (int i = 0; i < count; ++i) {
        const auto& vec = g_bindings[static_cast<int>(tbl[i].id)];
        std::string line;
        if (vec.empty()) {
            line = "NONE";
        } else {
            for (size_t j = 0; j < vec.size(); ++j) {
                if (j > 0) line += ",";
                line += SerializeBinding(vec[j]);
            }
        }
        WritePrivateProfileStringA("Bindings", tbl[i].iniKey, line.c_str(), p);
    }
}

void LoadConfigImpl() {
    LoadDefaults();
    if (g_iniPath.empty() || GetFileAttributesA(g_iniPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        SaveConfigImpl();
        return;
    }
    const char* p = g_iniPath.c_str();
    const int schemaVer = common::IniReadInt(p, "Settings", "ControlsSchema", 1);
    g_deadzonePct       = std::clamp(common::IniReadInt(p, "Settings", "GamepadDeadzone", 22), 8, 45);
    g_holdThresholdMs   = std::clamp(common::IniReadInt(p, "Settings", "HoldThresholdMs", 320), 150, 1000);

    // Parse custom ETS 2 modifier list (only if present in file)
    char buf[1024] = {};
    if (GetPrivateProfileStringA("Modifiers", "List", "__MISSING__", buf, sizeof(buf), p) > 0 &&
        std::strcmp(buf, "__MISSING__") != 0)
    {
        g_modifiers.clear();
        std::string line(buf);
        size_t pos = 0;
        while (pos < line.size()) {
            size_t comma = line.find(',', pos);
            std::string tok = (comma == std::string::npos) ? line.substr(pos) : line.substr(pos, comma - pos);
            auto ic = ParseCode(tok);
            if (ic.IsValid()) g_modifiers.push_back(ic);
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
    }

    int count = 0;
    const auto* tbl = input::GetActionTable(count);
    for (int i = 0; i < count; ++i) {
        if (GetPrivateProfileStringA("Bindings", tbl[i].iniKey, "__MISSING__", buf, sizeof(buf), p) > 0 &&
            std::strcmp(buf, "__MISSING__") != 0)
        {
            auto& dst = g_bindings[static_cast<int>(tbl[i].id)];
            dst.clear();
            if (std::strcmp(buf, "NONE") != 0) {
                std::string line(buf);
                size_t pos = 0;
                while (pos < line.size()) {
                    size_t comma = line.find(',', pos);
                    std::string tok = (comma == std::string::npos) ? line.substr(pos) : line.substr(pos, comma - pos);
                    auto b = ParseBinding(tok);
                    if (b.IsValid()) dst.push_back(b);
                    if (comma == std::string::npos) break;
                    pos = comma + 1;
                }
            }
        }
    }

    // One-time v1 -> v2 migration: strip obsolete vanilla modifier-conflicting defaults (LCtrl, CapsLock, LAlt)
    // while preserving all user-added bindings and custom combos!
    if (schemaVer < 2) {
        using namespace input;
        using A = GameAction;
        auto removeUnmodKey = [&](A act, uint16_t vk) {
            auto& vec = g_bindings[static_cast<int>(act)];
            vec.erase(std::remove_if(vec.begin(), vec.end(), [&](const ControlBinding& b) {
                return !b.HasModifier() && b.trigger == MakeKey(vk);
            }), vec.end());
        };
        removeUnmodKey(A::Foot_Fire,        VK_LCONTROL);
        removeUnmodKey(A::Veh_Fire,         VK_LCONTROL);
        removeUnmodKey(A::Bike_HandbrakeHop,VK_LCONTROL);
        removeUnmodKey(A::Air_FirePrimary,  VK_LCONTROL);
        removeUnmodKey(A::Veh_Horn,         VK_CAPITAL);
        removeUnmodKey(A::Air_FireSecondary,VK_LMENU);
        removeUnmodKey(A::Foot_EnterExit,   VK_RETURN);
        removeUnmodKey(A::Veh_EnterExit,    VK_RETURN);
        removeUnmodKey(A::Bike_EnterExit,   VK_RETURN);
        removeUnmodKey(A::Air_EnterExit,    VK_RETURN);
        removeUnmodKey(A::Foot_MoveForward, VK_UP);
        removeUnmodKey(A::Foot_MoveBack,    VK_DOWN);
        removeUnmodKey(A::Foot_MoveLeft,    VK_LEFT);
        removeUnmodKey(A::Foot_MoveRight,   VK_RIGHT);
        removeUnmodKey(A::Veh_Accelerate,   VK_UP);
        removeUnmodKey(A::Veh_BrakeReverse, VK_DOWN);
        removeUnmodKey(A::Veh_SteerLeft,    VK_LEFT);
        removeUnmodKey(A::Veh_SteerRight,   VK_RIGHT);
        removeUnmodKey(A::Bike_SteerLeft,   VK_LEFT);
        removeUnmodKey(A::Bike_SteerRight,  VK_RIGHT);
        removeUnmodKey(A::Air_RollLeft,     VK_LEFT);
        removeUnmodKey(A::Air_RollRight,    VK_RIGHT);

        // Migrate Veh_AltFire from modifier LAlt -> RMB if not already bound to RMB
        removeUnmodKey(A::Veh_AltFire, VK_LMENU);
        auto& altVec = g_bindings[static_cast<int>(A::Veh_AltFire)];
        bool hasRmb = false;
        for (const auto& b : altVec) if (!b.HasModifier() && b.trigger == MakeMouse(MOUSE_RMB)) hasRmb = true;
        if (!hasRmb) altVec.insert(altVec.begin(), MakeBind(MakeMouse(MOUSE_RMB)));

        SaveConfigImpl();
        modlog::Info("[InputSystem] Migrated GTA5Controls.ini schema v1 -> v2 (removed obsolete vanilla defaults).");
    }
}

// ============================================================================
// Per-Frame Action Evaluation (Modifiers + Hold + Repeat + Analog)
// ============================================================================
void EvaluateAllActions() {
    const uint32_t nowMs = GetTickCount();
    const bool focused   = integrations::sacoop::IsGameWindowFocused() && !integrations::sacoop::IsOverlayActive();

    // Grab wheel snapshot cleanly from ImGuiApi or DirectInput
    g_frameWheel = 0.0f;
    if (auto* api = modbus::GetImGui(); api && api->getMouseState) {
        float mx, my, wh, dx, dy;
        bool ld, lj, rd, rj, om, dw;
        api->getMouseState(&mx, &my, &wh, &ld, &lj, &rd, &rj, &om, &dx, &dy, &dw);
        g_frameWheel = wh;
    } else if (auto* ms = sa::GetNewMouseState()) {
        if (ms->wheelUp) g_frameWheel = 1.0f;
        else if (ms->wheelDown) g_frameWheel = -1.0f;
    }

    // Collect currently held ETS 2 modifiers so combos preempt unmodified triggers cleanly
    std::vector<input::InputCode> heldMods;
    if (focused) {
        for (const auto& m : g_modifiers) {
            if (IsRawDown(m)) heldMods.push_back(m);
        }
    }

    auto hasComboUsing = [&](input::InputCode trig) -> bool {
        if (heldMods.empty()) return false;
        for (int a = 0; a < kActionCount; ++a) {
            for (const auto& b : g_bindings[a]) {
                if (b.HasModifier() && b.trigger == trig) {
                    for (const auto& hm : heldMods) {
                        if (b.modifier == hm) return true;
                    }
                }
            }
        }
        return false;
    };

    // If a registered modifier (e.g. LCtrl) is actually used as the modifier of ANY combo binding (e.g. LCtrl + F),
    // suppress unmodified actions bound to that modifier key (e.g. default LCtrl = Foot_Fire) so holding LCtrl never punches!
    auto isUsedAsComboModifier = [&](input::InputCode ic) -> bool {
        if (!IsRegisteredModifierImpl(ic)) return false;
        for (int a = 0; a < kActionCount; ++a) {
            for (const auto& b : g_bindings[a]) {
                if (b.HasModifier() && b.modifier == ic) return true;
            }
        }
        return false;
    };

    for (int a = 0; a < kActionCount; ++a) {
        auto& rt   = g_rt[a];
        const auto& bvec = g_bindings[a];
        if (rt.holdStartMs.size() != bvec.size()) {
            rt.holdStartMs.assign(bvec.size(), 0u);
        }

        float bestAnalog = 0.0f;
        bool  isNowDown  = false;

        if (focused && !g_captureActive) {
            for (size_t j = 0; j < bvec.size(); ++j) {
                const auto& b = bvec[j];
                if (!b.IsValid()) continue;

                float raw = ReadRawAnalog(b.trigger);
                bool  physDown = (raw > 0.30f);

                if (b.HasModifier()) {
                    if (!IsRawDown(b.modifier)) {
                        physDown = false;
                        raw      = 0.0f;
                    }
                } else if (physDown && (hasComboUsing(b.trigger) || isUsedAsComboModifier(b.trigger))) {
                    // A registered ETS 2 modifier combo claims this trigger or modifier key right now!
                    physDown = false;
                    raw      = 0.0f;
                }

                if (b.isHold) {
                    if (physDown) {
                        if (rt.holdStartMs[j] == 0u) rt.holdStartMs[j] = nowMs;
                        if (static_cast<int32_t>(nowMs - rt.holdStartMs[j]) >= g_holdThresholdMs) {
                            isNowDown  = true;
                            bestAnalog = std::max(bestAnalog, raw);
                        }
                    } else {
                        rt.holdStartMs[j] = 0u;
                    }
                } else {
                    rt.holdStartMs[j] = 0u;
                    if (physDown) {
                        isNowDown  = true;
                        bestAnalog = std::max(bestAnalog, raw);
                    }
                }
            }
        } else {
            for (auto& t : rt.holdStartMs) t = 0u;
        }

        rt.prevDown    = rt.down;
        rt.down        = isNowDown;
        rt.justPressed = isNowDown && !rt.prevDown;
        rt.analog      = bestAnalog;
        rt.repeated    = rt.justPressed;
        if (!isNowDown) {
            rt.nextRepMs = 0u;
        } else if (rt.justPressed) {
            rt.nextRepMs = nowMs + 340u;
        } else if (rt.nextRepMs != 0u && static_cast<int32_t>(nowMs - rt.nextRepMs) >= 0) {
            rt.repeated  = true;
            rt.nextRepMs = nowMs + 85u;
        }
    }
}

// ============================================================================
// Live GTA SA CPad::Pads[0].NewState Injection (KB+M + Xbox/PS4-5 + Combos + Hold)
// ============================================================================
void ApplyActionsToGtaPad() {
    if (sa::GetGameState() != 9 || sa::IsPauseMenuActive() || sa::IsCutsceneRunning() ||
        sa::GetNumMenusInUse() > 0 || modbus::IsAnyModalMenuOpen() || g_captureActive ||
        !integrations::sacoop::IsGameWindowFocused() || integrations::sacoop::IsOverlayActive())
    {
        return;
    }

    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped)) return;

    uint8_t* pad = sa::GetPad0();
    auto set16 = [&](uintptr_t off, int16_t val) {
        *reinterpret_cast<int16_t*>(pad + off) = val;
    };
    auto btn255 = [&](input::GameAction act) -> int16_t {
        float v = g_rt[static_cast<int>(act)].analog;
        return static_cast<int16_t>(std::clamp(static_cast<int>(std::round(v * 255.0f)), 0, 255));
    };
    auto axis128 = [&](input::GameAction negAct, input::GameAction posAct) -> int16_t {
        float net = g_rt[static_cast<int>(posAct)].analog - g_rt[static_cast<int>(negAct)].analog;
        return static_cast<int16_t>(std::clamp(static_cast<int>(std::round(net * 128.0f)), -128, 128));
    };

    // Determine exact gameplay vehicle context
    using C = input::ControlCategory;
    C ctx = C::OnFoot;
    if (ped->IsInVehicle()) {
        auto* veh = reinterpret_cast<sa::CVehicle*>(ped->GetVehiclePtr());
        uint32_t sc = veh ? veh->GetSubClass() : sa::VEHICLE_AUTOMOBILE;
        if (sc == sa::VEHICLE_PLANE || sc == sa::VEHICLE_HELI) {
            ctx = C::Aircraft;
        } else if (sc == sa::VEHICLE_BIKE || sc == sa::VEHICLE_BMX || sc == sa::VEHICLE_QUAD) {
            ctx = C::Bikes;
        } else {
            ctx = C::Vehicles;
        }
    }

    // Clear NewState cleanly before writing resolved unified bindings (prevents vanilla 3-slot conflicts!)
    std::memset(pad, 0, 0x30);

    using A = input::GameAction;
    if (ctx == C::OnFoot) {
        set16(0x00, axis128(A::Foot_MoveLeft, A::Foot_MoveRight));      // LeftStickX
        set16(0x02, axis128(A::Foot_MoveForward, A::Foot_MoveBack));    // LeftStickY (-128=fwd, +128=back)
        set16(0x08, btn255(A::Foot_ActionAnswer));                      // LeftShoulder1
        set16(0x0A, std::max(btn255(A::Foot_PrevWeapon), btn255(A::Foot_ZoomOut))); // LeftShoulder2
        set16(0x0C, btn255(A::Foot_Aim));                               // RightShoulder1
        set16(0x0E, std::max(btn255(A::Foot_NextWeapon), btn255(A::Foot_ZoomIn)));  // RightShoulder2
        set16(0x10, btn255(A::Foot_GroupFwd));                          // DPadUp
        set16(0x12, btn255(A::Foot_GroupBack));                         // DPadDown
        set16(0x14, btn255(A::Foot_ConvNo));                            // DPadLeft
        set16(0x16, btn255(A::Foot_ConvYes));                           // DPadRight
        set16(0x1A, btn255(A::Foot_ChangeCamera));                      // Select
        set16(0x1C, btn255(A::Foot_Jump));                              // ButtonSquare
        set16(0x1E, btn255(A::Foot_EnterExit));                         // ButtonTriangle
        set16(0x20, btn255(A::Foot_Sprint));                            // ButtonCross
        set16(0x22, btn255(A::Foot_Fire));                              // ButtonCircle
        set16(0x24, btn255(A::Foot_Crouch));                            // ShockButtonL
        set16(0x26, btn255(A::Foot_LookBehind));                        // ShockButtonR
        set16(0x2A, btn255(A::Foot_Walk));                              // m_bPedWalk
    } else if (ctx == C::Bikes) {
        set16(0x00, axis128(A::Bike_SteerLeft, A::Bike_SteerRight));    // LeftStickX
        set16(0x02, axis128(A::Bike_LeanForward, A::Bike_LeanBack));    // LeftStickY
        set16(0x0A, btn255(A::Veh_LookLeft));                           // LeftShoulder2
        set16(0x0C, btn255(A::Bike_HandbrakeHop));                      // RightShoulder1 (Handbrake / BMX Hop)
        set16(0x0E, btn255(A::Veh_LookRight));                          // RightShoulder2
        set16(0x10, btn255(A::Veh_RadioNext));                          // DPadUp (Motorcycles)
        set16(0x12, btn255(A::Veh_RadioPrev));                          // DPadDown (Motorcycles)
        set16(0x1A, btn255(A::Bike_ChangeCamera));                      // Select
        set16(0x1C, btn255(A::Bike_BrakeReverse));                      // ButtonSquare
        set16(0x1E, btn255(A::Bike_EnterExit));                         // ButtonTriangle
        set16(0x20, btn255(A::Bike_Accelerate));                        // ButtonCross
        set16(0x22, btn255(A::Bike_Fire));                              // ButtonCircle
        set16(0x24, btn255(A::Veh_Horn));                               // ShockButtonL (Horn)
        set16(0x26, btn255(A::Veh_SubMission));                         // ShockButtonR (Sub-mission)
        if (btn255(A::Bike_LookBehind) > 0) {
            set16(0x0A, 255); // Look Left + Look Right = Look Behind in GTA SA!
            set16(0x0E, 255);
        }
    } else if (ctx == C::Aircraft) {
        set16(0x00, axis128(A::Air_RollLeft, A::Air_RollRight));        // LeftStickX
        set16(0x02, axis128(A::Air_PitchForward, A::Air_PitchBack));    // LeftStickY
        set16(0x04, axis128(A::Veh_SpecialLeft, A::Veh_SpecialRight));  // RightStickX (Turret / Thrusters)
        set16(0x06, axis128(A::Veh_SpecialUp, A::Veh_SpecialDown));     // RightStickY (Hydra VTOL Thrusters)
        set16(0x08, btn255(A::Air_FireSecondary));                      // LeftShoulder1
        set16(0x0A, btn255(A::Air_RudderLeft));                         // LeftShoulder2
        set16(0x0E, btn255(A::Air_RudderRight));                        // RightShoulder2
        set16(0x10, btn255(A::Veh_RadioNext));                          // DPadUp
        set16(0x12, btn255(A::Veh_RadioPrev));                          // DPadDown
        set16(0x1A, btn255(A::Air_ChangeCamera));                       // Select
        set16(0x1C, btn255(A::Air_ThrottleDown));                       // ButtonSquare
        set16(0x1E, btn255(A::Air_EnterExit));                          // ButtonTriangle
        set16(0x20, btn255(A::Air_ThrottleUp));                         // ButtonCross
        set16(0x22, btn255(A::Air_FirePrimary));                        // ButtonCircle
        set16(0x26, btn255(A::Air_LandingGear));                        // ShockButtonR
        if (btn255(A::Air_LookBehind) > 0) {
            set16(0x0A, 255); // Rudder Left + Rudder Right = Look Behind in Aircraft!
            set16(0x0E, 255);
        }
    } else {
        // Cars / Trucks / Boats
        set16(0x00, axis128(A::Veh_SteerLeft, A::Veh_SteerRight));      // LeftStickX
        set16(0x04, axis128(A::Veh_SpecialLeft, A::Veh_SpecialRight));  // RightStickX (Hydraulics / Turret)
        set16(0x06, axis128(A::Veh_SpecialUp, A::Veh_SpecialDown));     // RightStickY
        set16(0x08, btn255(A::Veh_AltFire));                            // LeftShoulder1
        set16(0x0A, btn255(A::Veh_LookLeft));                           // LeftShoulder2
        set16(0x0C, btn255(A::Veh_Handbrake));                          // RightShoulder1
        set16(0x0E, btn255(A::Veh_LookRight));                          // RightShoulder2
        set16(0x10, btn255(A::Veh_RadioNext));                          // DPadUp
        set16(0x12, btn255(A::Veh_RadioPrev));                          // DPadDown
        set16(0x1A, btn255(A::Veh_ChangeCamera));                       // Select
        set16(0x1C, btn255(A::Veh_BrakeReverse));                       // ButtonSquare
        set16(0x1E, btn255(A::Veh_EnterExit));                          // ButtonTriangle
        set16(0x20, btn255(A::Veh_Accelerate));                         // ButtonCross
        set16(0x22, btn255(A::Veh_Fire));                               // ButtonCircle
        set16(0x24, btn255(A::Veh_Horn));                               // ShockButtonL
        set16(0x26, btn255(A::Veh_SubMission));                         // ShockButtonR
        set16(0x2E, btn255(A::Veh_UserTrackSkip));                      // m_bRadioTrackSkip
        if (btn255(A::Veh_LookBehind) > 0) {
            set16(0x0A, 255); // Look Left + Look Right = Look Behind in GTA SA!
            set16(0x0E, 255);
        }
    }

    // Smooth Gamepad Right Stick camera look (inject into NewMouseControllerState so mouse & stick share 1 camera!)
    if (const auto* gp = modbus::GetGamepad(); gp && gp->connected) {
        if (std::fabs(gp->rightX) > 0.02f || std::fabs(gp->rightY) > 0.02f) {
            if (auto* ms = sa::GetNewMouseState()) {
                ms->X += gp->rightX * 16.0f;
                ms->Y += gp->rightY * 12.0f;
            }
            if (ctx != C::Vehicles || (btn255(A::Veh_SpecialLeft) == 0 && btn255(A::Veh_SpecialRight) == 0)) {
                set16(0x04, static_cast<int16_t>(std::clamp(static_cast<int>(gp->rightX * 128.0f), -128, 128)));
                set16(0x06, static_cast<int16_t>(std::clamp(static_cast<int>(-gp->rightY * 128.0f), -128, 128)));
            }
        }
        // Gamepad Start (Menu / Options) opens GTA SA Pause Menu natively!
        if (gp->buttonsJustPressed & integrations::gamepad::BTN_START) {
            set16(0x18, 255);
        }
    }
}

void RunInputTick(bool injectPad) {
    const uint32_t frame = sa::GetFrameCounter();
    const uint32_t nowMs = GetTickCount();
    if (g_lastTickFrame == frame && (nowMs - g_lastTickMs) < 4u) {
        if (injectPad) ApplyActionsToGtaPad();
        return;
    }
    g_lastTickFrame = frame;
    g_lastTickMs    = nowMs;

    EvaluateAllActions();
    if (injectPad) {
        ApplyActionsToGtaPad();
    }
}

void __cdecl HookedUpdatePads0() { if (g_origUpdatePads[0]) g_origUpdatePads[0](); RunInputTick(true); }
void __cdecl HookedUpdatePads1() { if (g_origUpdatePads[1]) g_origUpdatePads[1](); RunInputTick(true); }
void __cdecl HookedUpdatePads2() { if (g_origUpdatePads[2]) g_origUpdatePads[2](); RunInputTick(true); }
void __cdecl HookedUpdatePads3() { if (g_origUpdatePads[3]) g_origUpdatePads[3](); RunInputTick(true); }

// ============================================================================
// Pure C-ABI InputApi Exports
// ============================================================================
bool __cdecl ApiIsDown(uint16_t a)        { return (a < kActionCount) ? g_rt[a].down        : false; }
bool __cdecl ApiIsJustPressed(uint16_t a) { return (a < kActionCount) ? g_rt[a].justPressed : false; }
bool __cdecl ApiIsRepeated(uint16_t a)    { return (a < kActionCount) ? g_rt[a].repeated    : false; }
float __cdecl ApiGetAnalog(uint16_t a)    { return (a < kActionCount) ? g_rt[a].analog      : 0.0f;  }

int __cdecl ApiGetBindingCount(uint16_t a) {
    return (a < kActionCount) ? static_cast<int>(g_bindings[a].size()) : 0;
}

bool __cdecl ApiGetBinding(uint16_t a, int idx, input::ControlBinding* outBind) {
    if (a >= kActionCount || !outBind) return false;
    const auto& v = g_bindings[a];
    if (idx < 0 || idx >= static_cast<int>(v.size())) return false;
    *outBind = v[idx];
    return true;
}

bool __cdecl ApiAddBinding(uint16_t a, const input::ControlBinding* bind) {
    if (a >= kActionCount || !bind || !bind->IsValid()) return false;
    auto& v = g_bindings[a];
    for (const auto& ex : v) {
        if (ex == *bind) return false; // Prevent exact duplicate
    }
    v.push_back(*bind);
    SaveConfigImpl();
    return true;
}

bool __cdecl ApiRemoveBinding(uint16_t a, int idx) {
    if (a >= kActionCount) return false;
    auto& v = g_bindings[a];
    if (idx < 0 || idx >= static_cast<int>(v.size())) return false;
    v.erase(v.begin() + idx);
    SaveConfigImpl();
    return true;
}

void __cdecl ApiClearActionBindings(uint16_t a) {
    if (a >= kActionCount) return;
    g_bindings[a].clear();
    SaveConfigImpl();
}

int __cdecl ApiGetModifierCount() {
    return static_cast<int>(g_modifiers.size());
}

bool __cdecl ApiGetModifier(int idx, input::InputCode* outCode) {
    if (!outCode || idx < 0 || idx >= static_cast<int>(g_modifiers.size())) return false;
    *outCode = g_modifiers[idx];
    return true;
}

bool __cdecl ApiAddModifier(const input::InputCode* code) {
    if (!code || !code->IsValid()) return false;
    if (IsRegisteredModifierImpl(*code)) return false;
    g_modifiers.push_back(*code);
    SaveConfigImpl();
    return true;
}

bool __cdecl ApiRemoveModifier(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g_modifiers.size())) return false;
    g_modifiers.erase(g_modifiers.begin() + idx);
    SaveConfigImpl();
    return true;
}

bool __cdecl ApiIsRegisteredModifier(const input::InputCode* code) {
    return code && IsRegisteredModifierImpl(*code);
}

int  __cdecl ApiGetDeadzonePct()        { return g_deadzonePct; }
void __cdecl ApiSetDeadzonePct(int pct) { g_deadzonePct = std::clamp(pct, 8, 45); SaveConfigImpl(); }
int  __cdecl ApiGetHoldThresholdMs()    { return g_holdThresholdMs; }
void __cdecl ApiSetHoldThresholdMs(int ms) { g_holdThresholdMs = std::clamp(ms, 150, 1000); SaveConfigImpl(); }
void __cdecl ApiResetDefaults()         { LoadDefaults(); SaveConfigImpl(); }
void __cdecl ApiSaveConfig()            { SaveConfigImpl(); }

void SyncRawCaptureBaseline() {
    for (int vk = 0; vk < 256; ++vk) {
        g_prevRawKb[vk] = ((GetAsyncKeyState(vk) & 0x8000) != 0);
    }
    for (int m = 1; m <= 7; ++m) {
        g_prevRawMouse[m] = IsRawDown(input::MakeMouse(static_cast<uint16_t>(m)));
    }
    for (int g = 1; g <= 24; ++g) {
        g_prevRawPad[g] = IsRawDown(input::MakePad(static_cast<uint16_t>(g)));
    }
}

void __cdecl ApiSetCaptureActive(bool capturing) {
    if (capturing && !g_captureActive) {
        SyncRawCaptureBaseline();
    }
    g_captureActive = capturing;
}

bool __cdecl ApiPollAnyHeldModifier(input::InputCode* outMod) {
    if (!outMod) return false;
    for (const auto& m : g_modifiers) {
        if (IsRawDown(m)) {
            *outMod = m;
            return true;
        }
    }
    return false;
}

bool __cdecl ApiPollAnyRawTrigger(bool allowModifiers, input::InputCode* outCode) {
    if (!outCode) return false;
    bool found = false;
    input::InputCode picked = input::MakeNone();

    // 1. Gamepad buttons / triggers / sticks (1..24)
    for (int g = 1; g <= 24; ++g) {
        const auto ic  = input::MakePad(static_cast<uint16_t>(g));
        const bool now = IsRawDown(ic);
        if (!found && now && !g_prevRawPad[g]) {
            if (allowModifiers || !IsRegisteredModifierImpl(ic)) {
                picked = ic;
                found  = true;
            }
        }
        g_prevRawPad[g] = now;
    }

    // 2. Mouse buttons & wheel (1..7)
    for (int m = 1; m <= 7; ++m) {
        const auto ic  = input::MakeMouse(static_cast<uint16_t>(m));
        const bool now = IsRawDown(ic);
        if (!found && now && !g_prevRawMouse[m]) {
            if (allowModifiers || !IsRegisteredModifierImpl(ic)) {
                picked = ic;
                found  = true;
            }
        }
        g_prevRawMouse[m] = now;
    }

    // 3. Keyboard keys (prefer left/right specific Shift/Ctrl/Alt over generic VK_SHIFT/CONTROL/MENU!)
    for (int vk = 8; vk < 255; ++vk) {
        if (vk == VK_ESCAPE || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU ||
            vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON ||
            vk == VK_XBUTTON1 || vk == VK_XBUTTON2)
        {
            g_prevRawKb[vk] = ((GetAsyncKeyState(vk) & 0x8000) != 0);
            continue;
        }
        const bool now = ((GetAsyncKeyState(vk) & 0x8000) != 0);
        if (!found && now && !g_prevRawKb[vk]) {
            const auto ic = input::MakeKey(static_cast<uint16_t>(vk));
            if (allowModifiers || !IsRegisteredModifierImpl(ic)) {
                picked = ic;
                found  = true;
            }
        }
        g_prevRawKb[vk] = now;
    }

    if (found) {
        *outCode = picked;
        return true;
    }
    return false;
}

bool __cdecl ApiIsRawCodeDown(const input::InputCode* code) {
    return code && IsRawDown(*code);
}

input::InputApi g_inputApi = {
    false, {0, 0, 0},
    &ApiIsDown,
    &ApiIsJustPressed,
    &ApiIsRepeated,
    &ApiGetAnalog,
    &ApiGetBindingCount,
    &ApiGetBinding,
    &ApiAddBinding,
    &ApiRemoveBinding,
    &ApiClearActionBindings,
    &ApiGetModifierCount,
    &ApiGetModifier,
    &ApiAddModifier,
    &ApiRemoveModifier,
    &ApiIsRegisteredModifier,
    &ApiGetDeadzonePct,
    &ApiSetDeadzonePct,
    &ApiGetHoldThresholdMs,
    &ApiSetHoldThresholdMs,
    &ApiResetDefaults,
    &ApiSaveConfig,
    &ApiPollAnyHeldModifier,
    &ApiPollAnyRawTrigger,
    &ApiIsRawCodeDown,
    &ApiSetCaptureActive
};

void HookUpdatePadsCallSites() {
    // Opcode-verified scan for CALL CPad::UpdatePads (0x00541DD0) in CGame::Process & Idle
    static constexpr uintptr_t kRanges[][2] = {
        {0x0053BD80, 0x0053C150}, // CGame::Process
        {0x0053E900, 0x0053EC80}, // Idle
        {0x00748800, 0x00748E00}  // WinMain / Event loop
    };
    static const uintptr_t kHandlers[kMaxPadHooks] = {
        reinterpret_cast<uintptr_t>(&HookedUpdatePads0),
        reinterpret_cast<uintptr_t>(&HookedUpdatePads1),
        reinterpret_cast<uintptr_t>(&HookedUpdatePads2),
        reinterpret_cast<uintptr_t>(&HookedUpdatePads3)
    };
    constexpr uintptr_t kUpdatePadsTarget = 0x00541DD0;

    for (const auto& rg : kRanges) {
        for (uintptr_t addr = rg[0]; addr + 5 <= rg[1] && g_padHookCount < kMaxPadHooks; ++addr) {
            if (mem::Read<uint8_t>(addr) == 0xE8) {
                int32_t rel = mem::Read<int32_t>(addr + 1);
                if (addr + 5 + static_cast<uintptr_t>(rel) == kUpdatePadsTarget) {
                    g_origUpdatePads[g_padHookCount] = reinterpret_cast<FnVoid>(
                        mem::HookCall(addr, kHandlers[g_padHookCount]));
                    modlog::Info("[InputSystem] Hooked CPad::UpdatePads call site @ 0x%08X", static_cast<unsigned>(addr));
                    ++g_padHookCount;
                }
            }
        }
    }
}

} // namespace

void Init(HMODULE hModule) {
    g_iniPath = common::GetModuleDir(hModule) + "\\GTA5Controls.ini";
    LoadConfigImpl();
    HookUpdatePadsCallSites();

    g_inputApi.isReady = true;
    if (auto* bus = modbus::GetBus()) {
        bus->inputApi = &g_inputApi;
    }
    modlog::Info("[InputSystem] Unified Controls Engine ready (%d actions, %d modifiers, %d CPad hook(s)).",
                 kActionCount, static_cast<int>(g_modifiers.size()), g_padHookCount);
}

void OnGameFrame() {
    RunInputTick(true);
}

void TickFromPresent() {
    RunInputTick(false);
}

void Shutdown() {
    g_inputApi.isReady = false;
    if (auto* bus = modbus::GetBus()) {
        if (bus->inputApi == &g_inputApi) bus->inputApi = nullptr;
    }
}

} // namespace uikit_input
