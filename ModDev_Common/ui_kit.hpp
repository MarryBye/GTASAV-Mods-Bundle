#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include <windows.h>
#include "sa_sdk.hpp"
#include "mod_bus.hpp"
#include "integrations/gamepad.hpp"
#include "integrations/mskl_rus.hpp"
#include "integrations/sacoop.hpp"
#include "integrations/widescreen_fix.hpp"
#include "integrations/proper_shaders.hpp"

// ============================================================================
// Shared GTA SA React-Style Dumb-Component UI Kit (Golden Rule #1)
//
// Strict Bottom-Up Layer Architecture (Zero Business Logic!):
//   Tier 0   — ui::ThemeTokens (`ui::Theme()`)
//              Modernized Classic GTA SA palette, typography scales, borders &
//              WidescreenFix-matched scaling (synced live from GTA5UIKit.ini).
//   Layout   — ui::PositionMode (Relative / Absolute), ui::RectBox, ui::VStack
//   Tier 1   — ui::prim::* (True Atomic Primitives — ONLY layer touching
//              sa::font::DrawRect / CFont::PrintString / DrawSprite / Im2D!)
//              Rect, Border (4-edge, zero alpha-bleed!), Panel, Divider,
//              AccentStrip, Label (auto-fit), MeasureWrappedLines, WrappedText,
//              Icon, Arc, Disc.
//   Tier 1.5 — ui::widget::* (Reusable Micro-Components composed strictly from
//              Tier 1 atoms): Header, Row, Footer, ProgressBar, TextField,
//              Banner, Swatch, Badge, Button.
//   Tier 2   — Composite Dumb Containers & Windows (composed strictly from
//              Tier 1 + Tier 1.5): ListMenu, Grid, ColorGrid, StatsCard,
//              PhoneFrame, HelpToast (titled!), RadialWheel, TextInputModal.
// ============================================================================
namespace ui {

// ----------------------------------------------------------------------------
// Localization (Pure UTF-8 for ImGui!) & Native/ImGui Help Dispatch
// ----------------------------------------------------------------------------
inline bool& UseRussianFlag() {
    static bool useRus = true;
    return useRus;
}

inline void SetUseRussian(bool rus) { UseRussianFlag() = rus; }

// Pure Unicode UTF-8 localization (auto .gxt + pluggable lang\*.ini via ImGuiApi!)
inline std::string Loc(const char* rusUtf8, const char* engAscii) {
    if (auto* api = modbus::GetImGui(); api && api->translateText) {
        const char* tr = api->translateText(engAscii ? engAscii : "", rusUtf8, engAscii);
        if (tr) return std::string(tr);
    }
    return UseRussianFlag()
        ? std::string(rusUtf8 ? rusUtf8 : "")
        : std::string(engAscii ? engAscii : "");
}

// Universal Mixed-Language Text Wrapper (Rule 1f):
// Wraps ANY raw text field (save slot names, GXT strings, third-party mod strings, UTF-8) and
// cleanly decodes Russian MSKL / SanLtd / CP1251 / Western GXT / UTF-8 regardless of active game language!
inline std::string DecodeText(const char* rawGameText) {
    if (!rawGameText || !rawGameText[0]) return "";
    if (auto* api = modbus::GetImGui(); api && api->decodeText) {
        char buf[512];
        buf[0] = '\0';
        api->decodeText(rawGameText, buf, static_cast<int>(sizeof(buf)));
        return std::string(buf);
    }
    const auto* bus = modbus::GetBus();
    const bool gxtRus = bus ? bus->gxtIsRussian : UseRussianFlag();
    bool allowWestern = false;
    if (bus && bus->activeLangCode[0]) {
        const char* lc = bus->activeLangCode;
        allowWestern = (_stricmp(lc, "fr") == 0 || _stricmp(lc, "de") == 0 ||
                        _stricmp(lc, "es") == 0 || _stricmp(lc, "it") == 0);
    }
    return integrations::mskl::DecodeGameTextToUtf8(rawGameText, gxtRus, allowWestern);
}

inline std::string DecodeText(const std::string& rawGameText) {
    return DecodeText(rawGameText.c_str());
}

// Decodes any GTA SA .gxt / MSKL / CP1251 / Western GXT string into pure Unicode UTF-8
inline std::string FromGxt(const char* rawGameText) {
    return DecodeText(rawGameText);
}

inline void ShowHelp(const char* rusUtf8, const char* engAscii, bool quick = true) {
    std::string utf8 = Loc(rusUtf8, engAscii);
    if (auto* api = modbus::GetImGui()) {
        uint8_t tone = 0;
        std::string title = Loc("УВЕДОМЛЕНИЕ", "NOTICE");
        if (utf8.find("~r~") != std::string::npos) {
            tone  = 3;
            title = Loc("ВНИМАНИЕ", "WARNING");
        } else if (utf8.find("~g~") != std::string::npos) {
            tone  = 1;
            title = Loc("УВЕДОМЛЕНИЕ", "NOTICE");
        } else if (utf8.find("~y~") != std::string::npos) {
            tone  = 2;
            title = Loc("ПОДСКАЗКА", "HINT");
        }
        api->pushCustomHelpToast(title.c_str(), utf8.c_str(), tone, quick ? 3800u : 5200u);
        return;
    }
    std::string legacy = UseRussianFlag()
        ? integrations::mskl::ToGameRussian(rusUtf8 ? rusUtf8 : "")
        : integrations::mskl::ToGameAscii(engAscii ? engAscii : "");
    sa::SetHelpMessage(legacy.c_str(), quick, false, false);
}

// ----------------------------------------------------------------------------
// Frame-Deduplicated Keyboard Input Tracker (Safe for future Single-ASI merge!)
// ----------------------------------------------------------------------------
class KeyTracker {
public:
    void Update() {
        const uint32_t frame = sa::GetFrameCounter();
        if (m_lastFrame == frame && m_hasUpdatedOnce) return;
        m_lastFrame      = frame;
        m_hasUpdatedOnce = true;

        const uint32_t now = GetTickCount();
        for (int vk = 0; vk < 256; ++vk) {
            bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
            m_justPressed[vk] = down && !m_wasDown[vk];
            m_repeated[vk]    = false;

            if (m_justPressed[vk]) {
                m_repeated[vk]   = true;
                m_nextRepeat[vk] = now + 340;
            } else if (down && static_cast<int32_t>(now - m_nextRepeat[vk]) >= 0) {
                m_repeated[vk]   = true;
                m_nextRepeat[vk] = now + 95;
            }
            m_wasDown[vk] = down;
        }
    }

    bool JustPressed(int vk) const { return (vk >= 0 && vk < 256) ? m_justPressed[vk] : false; }
    bool Repeated(int vk) const    { return (vk >= 0 && vk < 256) ? m_repeated[vk]    : false; }
    bool IsDown(int vk) const      { return (vk >= 0 && vk < 256) ? m_wasDown[vk]     : false; }

private:
    uint32_t m_lastFrame        = 0;
    bool     m_hasUpdatedOnce   = false;
    bool     m_wasDown[256]     = {};
    bool     m_justPressed[256] = {};
    bool     m_repeated[256]    = {};
    uint32_t m_nextRepeat[256]  = {};
};

inline KeyTracker& Keys() {
    static KeyTracker kt;
    return kt;
}

// ----------------------------------------------------------------------------
// Unified List, Page, HintBar & 3D Camera Input Controller (Rule 1d)
// ----------------------------------------------------------------------------
struct MenuInput {
    bool up              = false;
    bool down            = false;
    bool left            = false;
    bool right           = false;
    bool prevTab         = false;
    bool nextTab         = false;
    bool accept          = false;
    bool acceptFromMouse = false;
    bool back            = false;
    bool del             = false;
};

// Composable Input Capabilities — declare what instructions a UI element supports
// (Zero per-widget input hardcoding: Buttons opt into CAP_BUTTON, Sliders into CAP_SLIDER, Lists into CAP_LIST_FULL)
enum InputCaps : uint32_t {
    CAP_NONE         = 0u,
    CAP_FOCUS        = 1u << 0, // Hover / focus selection
    CAP_ACTIVATE     = 1u << 1, // Enter / F / LMB / Xbox A / PS Cross
    CAP_CANCEL       = 1u << 2, // Backspace / RMB / Xbox B / PS Circle
    CAP_NAV_VERTICAL = 1u << 3, // W/S / Arrows UD / Wheel / D-Pad UD / Left Stick UD
    CAP_NAV_HORIZ    = 1u << 4, // A/D / Arrows LR / D-Pad LR / Left Stick LR
    CAP_TABS         = 1u << 5, // Q/E / LB/RB / L1/R1
    CAP_DELETE       = 1u << 6, // Del / Xbox X / PS Square
    CAP_CAMERA_3D    = 1u << 7, // Mouse Drag + Wheel + Z/X/C / Right Stick + LT/RT + R3

    CAP_BUTTON       = CAP_FOCUS | CAP_ACTIVATE,
    CAP_SLIDER       = CAP_FOCUS | CAP_NAV_HORIZ,
    CAP_LIST         = CAP_FOCUS | CAP_NAV_VERTICAL | CAP_ACTIVATE | CAP_CANCEL,
    CAP_LIST_FULL    = CAP_LIST  | CAP_NAV_HORIZ | CAP_TABS | CAP_DELETE,
    CAP_GRID         = CAP_FOCUS | CAP_NAV_VERTICAL | CAP_NAV_HORIZ | CAP_ACTIVATE | CAP_CANCEL
};

struct CameraInput {
    float orbitDelta = 0.0f; // Horizontal yaw delta (LMB drag X outside menu)
    float pitchDelta = 0.0f; // Vertical pitch delta (LMB drag Y outside menu)
    float zoomDelta  = 0.0f; // Zoom delta (Mouse wheel outside menu, negative = closer)
    bool  resetCam   = false; // C or clickable Reset hint pill
    bool  isDragging = false;
};

// Clickable GTA V-style Bottom Control Hint Bar helpers
inline void PushHint(int32_t actionId, modbus::VectorIcon icon, const char* keyText,
                     const char* labelRus, const char* labelEng)
{
    if (auto* api = modbus::GetImGui()) {
        std::string lbl = Loc(labelRus, labelEng);
        api->pushHintPill(actionId, static_cast<uint8_t>(icon), keyText ? keyText : "", lbl.c_str());
    }
}

inline void PushStandardHints(const char* acceptRus = "Выбрать", const char* acceptEng = "Select",
                              const char* backRus   = "Назад",   const char* backEng   = "Back",
                              bool withCamera = false, bool withTabs = false, bool withLeftRight = false)
{
    if (withCamera) {
        PushHint(modbus::HINT_NONE,      modbus::VectorIcon::MouseDrag,  "", "Камера",    "Rotate");
        PushHint(modbus::HINT_NONE,      modbus::VectorIcon::MouseWheel, "", "Прибл.",    "Zoom");
        PushHint(modbus::HINT_RESET_CAM, modbus::VectorIcon::KeyPill,   "C", "Сброс",     "Reset");
    }
    if (withTabs) {
        PushHint(modbus::HINT_PREV_TAB,  modbus::VectorIcon::KeyPill,   "Q", "Пред.",     "Prev");
        PushHint(modbus::HINT_NEXT_TAB,  modbus::VectorIcon::KeyPill,   "E", "След.",     "Next");
    }
    if (withLeftRight) {
        PushHint(modbus::HINT_NONE,      modbus::VectorIcon::ArrowLeftRight, "A/D", "Изменить", "Change");
    }
    if (acceptRus && acceptRus[0]) {
        PushHint(modbus::HINT_ACCEPT, modbus::VectorIcon::KeyEnter, "Enter / F", acceptRus, acceptEng);
    }
    if (backRus && backRus[0]) {
        PushHint(modbus::HINT_BACK,   modbus::VectorIcon::KeyBack,  Loc("Back / ПКМ", "Back / RMB").c_str(), backRus, backEng);
    }
}

inline void LockMenuInputBriefly(uint32_t ms = 200) {
    if (auto* b = modbus::GetBus()) {
        uint32_t now = GetTickCount();
        uint32_t tgt = now + ms;
        if (b->menuInputUnlockMs == 0 || static_cast<int32_t>(tgt - b->menuInputUnlockMs) > 0) {
            b->menuInputUnlockMs = tgt;
        }
    }
}

inline void TriggerPostCloseShield(uint32_t ms = 180) {
    if (auto* b = modbus::GetBus()) {
        uint32_t now = GetTickCount();
        uint32_t tgt = now + ms;
        if (b->postCloseShieldMs == 0 || static_cast<int32_t>(tgt - b->postCloseShieldMs) > 0) {
            b->postCloseShieldMs = tgt;
        }
    }
}

inline void UpdatePostCloseShield() {
    if (modbus::IsAnyModalMenuOpen()) return;

    if (auto* b = modbus::GetBus(); b && b->postCloseShieldMs != 0) {
        const auto& k = Keys();
        const auto* gp = modbus::GetGamepad();
        const bool gpHolding = gp && gp->connected &&
                               ((gp->buttonsDown & (integrations::gamepad::BTN_A | integrations::gamepad::BTN_B)) != 0u);
        bool stillHolding = gpHolding || k.IsDown(VK_RETURN) || k.IsDown('F') ||
                            k.IsDown(VK_BACK) || k.IsDown(VK_LBUTTON) || k.IsDown(VK_RBUTTON);
        bool timerActive = (static_cast<int32_t>(GetTickCount() - b->postCloseShieldMs) < 0);
        if (timerActive || stillHolding) {
            uint8_t* pad = sa::GetPad0();
            *reinterpret_cast<int16_t*>(pad + 0x0C) = 0; // RightShoulder1 (Aim)
            *reinterpret_cast<int16_t*>(pad + 0x22) = 0; // ButtonCircle (Fire/Punch)
            if (timerActive || k.IsDown(VK_RETURN) || k.IsDown('F')) {
                *reinterpret_cast<int16_t*>(pad + 0x1E) = 0; // ButtonTriangle
                *reinterpret_cast<int16_t*>(pad + 0x4E) = 0;
            }
            if (auto* ms = sa::GetNewMouseState()) {
                ms->lmb = 0;
                ms->rmb = 0;
            }
        } else {
            b->postCloseShieldMs = 0;
        }
    }
}

// Low-Level Unified Input Engine (KB+M + Xbox + PlayStation 4/5 + Clickable HintBar)
// Filtered automatically by `caps` so every UI control inherits identical behavior without hardcoding!
inline MenuInput PollUnifiedInput(uint32_t caps, bool blockPad = true, bool respectStoryPhone = true) {
    MenuInput out{};
    auto* api = modbus::GetImGui();
    const bool has3DCamera = (caps & CAP_CAMERA_3D) != 0u;

    float mx = 0, my = 0, wheel = 0, dragDx = 0, dragDy = 0;
    bool lmbDown = false, lmbJust = false, rmbDown = false, rmbJust = false;
    bool overMenu = true, draggingWorld = false;

    if (api) {
        api->getMouseState(&mx, &my, &wheel, &lmbDown, &lmbJust, &rmbDown, &rmbJust,
                           &overMenu, &dragDx, &dragDy, &draggingWorld);
    } else {
        auto* ms = sa::GetNewMouseState();
        if (ms && ms->wheelUp) wheel = 1.0f;
        else if (ms && ms->wheelDown) wheel = -1.0f;
        lmbJust = Keys().JustPressed(VK_LBUTTON);
        rmbJust = Keys().JustPressed(VK_RBUTTON);
    }

    const bool allowMouseWheelForMenu = (!has3DCamera || overMenu) && !draggingWorld;
    const bool allowLmbForMenu        = (!has3DCamera || overMenu) && !draggingWorld;
    const bool whUp = allowMouseWheelForMenu && (wheel > 0.1f);
    const bool whDn = allowMouseWheelForMenu && (wheel < -0.1f);

    bool debounced = false;
    if (auto* b = modbus::GetBus(); b && b->menuInputUnlockMs != 0) {
        if (static_cast<int32_t>(GetTickCount() - b->menuInputUnlockMs) < 0) {
            debounced = true;
        } else {
            b->menuInputUnlockMs = 0;
        }
    }

    const bool canAcceptInput = integrations::sacoop::IsGameWindowFocused() &&
                                !integrations::sacoop::IsOverlayActive();
    if (!debounced && canAcceptInput) {
        const auto& k   = Keys();
        auto* inApi     = modbus::GetInput();
        const auto* gp  = modbus::GetGamepad();
        const uint32_t gpJust = (gp && gp->connected) ? gp->buttonsJustPressed : 0u;
        const uint32_t gpRep  = (gp && gp->connected) ? gp->buttonsRepeated    : 0u;
        using namespace integrations::gamepad;
        using A = input::GameAction;

        // Clickable bottom GTA V HintBar pills work alongside unified InputApi (KB+M + Xbox/PS4-5 + Combos + Hold)!
        const bool hintAccept  = api && api->consumeHintClick(modbus::HINT_ACCEPT);
        const bool hintBack    = api && api->consumeHintClick(modbus::HINT_BACK);
        const bool hintPrevTab = api && api->consumeHintClick(modbus::HINT_PREV_TAB);
        const bool hintNextTab = api && api->consumeHintClick(modbus::HINT_NEXT_TAB);
        const bool hintLeft    = api && api->consumeHintClick(modbus::HINT_LEFT);
        const bool hintRight   = api && api->consumeHintClick(modbus::HINT_RIGHT);
        const bool hintDel     = api && api->consumeHintClick(modbus::HINT_DELETE);

        if (inApi && inApi->isReady) {
            if (caps & CAP_NAV_VERTICAL) {
                out.up   = whUp || inApi->isRepeated(static_cast<uint16_t>(A::Ui_Up));
                out.down = whDn || inApi->isRepeated(static_cast<uint16_t>(A::Ui_Down));
            }
            if (caps & CAP_NAV_HORIZ) {
                out.left  = hintLeft  || inApi->isRepeated(static_cast<uint16_t>(A::Ui_Left));
                out.right = hintRight || inApi->isRepeated(static_cast<uint16_t>(A::Ui_Right));
            }
            if (caps & CAP_TABS) {
                out.prevTab = hintPrevTab || inApi->isJustPressed(static_cast<uint16_t>(A::Ui_PrevTab));
                out.nextTab = hintNextTab || inApi->isJustPressed(static_cast<uint16_t>(A::Ui_NextTab));
            }
            if (caps & CAP_ACTIVATE) {
                const bool lmbAct   = (allowLmbForMenu && lmbJust);
                const bool otherAct = hintAccept || inApi->isJustPressed(static_cast<uint16_t>(A::Ui_Accept));
                out.accept          = lmbAct || otherAct;
                out.acceptFromMouse = lmbAct && !otherAct;
            }
            if (caps & CAP_CANCEL) {
                out.back = hintBack || inApi->isJustPressed(static_cast<uint16_t>(A::Ui_Back));
            }
            if (caps & CAP_DELETE) {
                out.del = hintDel || inApi->isJustPressed(static_cast<uint16_t>(A::Ui_Delete));
            }
        } else {
            if (caps & CAP_NAV_VERTICAL) {
                out.up   = whUp || k.Repeated(VK_UP)   || k.Repeated('W') || ((gpRep & BTN_UP)   != 0u);
                out.down = whDn || k.Repeated(VK_DOWN) || k.Repeated('S') || ((gpRep & BTN_DOWN) != 0u);
            }
            if (caps & CAP_NAV_HORIZ) {
                out.left  = hintLeft  || k.JustPressed(VK_LEFT)  || k.JustPressed('A') || ((gpRep & BTN_LEFT)  != 0u);
                out.right = hintRight || k.JustPressed(VK_RIGHT) || k.JustPressed('D') || ((gpRep & BTN_RIGHT) != 0u);
            }
            if (caps & CAP_TABS) {
                out.prevTab = hintPrevTab || k.JustPressed('Q') || ((gpJust & BTN_LB) != 0u);
                out.nextTab = hintNextTab || k.JustPressed('E') || ((gpJust & BTN_RB) != 0u);
            }
            if (caps & CAP_ACTIVATE) {
                const bool lmbAct   = (allowLmbForMenu && lmbJust);
                const bool otherAct = hintAccept || k.JustPressed(VK_RETURN) || k.JustPressed('F') || ((gpJust & BTN_A) != 0u);
                out.accept          = lmbAct || otherAct;
                out.acceptFromMouse = lmbAct && !otherAct;
            }
            if (caps & CAP_CANCEL) {
                out.back = hintBack || rmbJust || k.JustPressed(VK_BACK) || ((gpJust & BTN_B) != 0u);
            }
            if (caps & CAP_DELETE) {
                out.del = hintDel || k.JustPressed(VK_DELETE) || ((gpJust & BTN_X) != 0u);
            }
        }

        if (out.accept || out.back) {
            LockMenuInputBriefly(135);
        }
    }

    if (blockPad) {
        bool preserveTab = respectStoryPhone && (modbus::IsStoryPhoneBlocking() || sa::IsStoryPhoneRinging());
        sa::ClearPadModalInputs(preserveTab);
    }
    return out;
}

inline CameraInput PollUnifiedCamera(float dt, float orbitSpeed = 1.75f, float zoomSpeed = 2.2f) {
    CameraInput cam{};
    if (!integrations::sacoop::IsGameWindowFocused() || integrations::sacoop::IsOverlayActive()) {
        return cam;
    }
    const auto& k = Keys();
    if (auto* api = modbus::GetImGui()) {
        float mx = 0, my = 0, wheel = 0, dragDx = 0, dragDy = 0;
        bool lmbDown = false, lmbJust = false, rmbDown = false, rmbJust = false;
        bool overMenu = false, draggingWorld = false;
        api->getMouseState(&mx, &my, &wheel, &lmbDown, &lmbJust, &rmbDown, &rmbJust,
                           &overMenu, &dragDx, &dragDy, &draggingWorld);
        if (draggingWorld && lmbDown) {
            cam.isDragging = true;
            cam.orbitDelta -= dragDx * 0.0085f;
            cam.pitchDelta += dragDy * 0.0055f;
        }
        if (!overMenu && std::fabs(wheel) > 0.05f) {
            cam.zoomDelta -= wheel * 0.28f;
        }
        if (api->consumeHintClick(modbus::HINT_RESET_CAM)) {
            cam.resetCam = true;
        }
        if (api->consumeHintClick(modbus::HINT_ZOOM_IN))  cam.zoomDelta -= 0.30f;
        if (api->consumeHintClick(modbus::HINT_ZOOM_OUT)) cam.zoomDelta += 0.30f;
    }

    // Gamepad Right Stick orbit + unified InputApi Zoom/Reset bindings
    if (const auto* gp = modbus::GetGamepad(); gp && gp->connected) {
        if (std::fabs(gp->rightX) > 0.01f || std::fabs(gp->rightY) > 0.01f) {
            cam.isDragging = true;
            cam.orbitDelta -= gp->rightX * dt * orbitSpeed * 1.45f;
            cam.pitchDelta += gp->rightY * dt * orbitSpeed * 0.95f;
        }
    }
    if (auto* inApi = modbus::GetInput(); inApi && inApi->isReady) {
        using A = input::GameAction;
        float zin  = inApi->getAnalog(static_cast<uint16_t>(A::Ui_CamZoomIn));
        float zout = inApi->getAnalog(static_cast<uint16_t>(A::Ui_CamZoomOut));
        if (zin  > 0.05f) cam.zoomDelta -= zin  * dt * zoomSpeed;
        if (zout > 0.05f) cam.zoomDelta += zout * dt * zoomSpeed;
        if (inApi->isJustPressed(static_cast<uint16_t>(A::Ui_CamReset))) cam.resetCam = true;
    } else {
        if (k.IsDown('Z') || k.IsDown(VK_OEM_PLUS) || k.IsDown(VK_ADD))             cam.zoomDelta -= dt * zoomSpeed;
        else if (k.IsDown('X') || k.IsDown(VK_OEM_MINUS) || k.IsDown(VK_SUBTRACT)) cam.zoomDelta += dt * zoomSpeed;
        if (k.JustPressed('C')) cam.resetCam = true;
    }
    return cam;
}

// ============================================================================
// Base Mixin Class for ALL Interactive UI Components (Buttons, Sliders, Lists, Grids)
// Inherit or compose this class to gain identical KB+M & Gamepad (Xbox/PS4-5) behavior
// and automatic capability-filtered bottom HintBar prompts with zero per-widget hardcoding!
// ============================================================================
class InteractiveControl {
public:
    explicit InteractiveControl(uint32_t caps = CAP_BUTTON) : m_inputCaps(caps) {}
    virtual ~InteractiveControl() = default;

    uint32_t GetInputCaps() const            { return m_inputCaps; }
    void     SetInputCaps(uint32_t caps)     { m_inputCaps = caps; }
    void     AddInputCaps(uint32_t caps)     { m_inputCaps |= caps; }
    void     RemoveInputCaps(uint32_t caps)  { m_inputCaps &= ~caps; }
    bool     HasInputCap(uint32_t cap) const { return (m_inputCaps & cap) == cap; }

    MenuInput PollControlInput(bool blockPad = true, bool respectStoryPhone = true) const {
        return PollUnifiedInput(m_inputCaps, blockPad, respectStoryPhone);
    }

    CameraInput PollControlCamera(float dt, float orbitSpeed = 1.75f, float zoomSpeed = 2.2f) const {
        if (!HasInputCap(CAP_CAMERA_3D)) return {};
        return PollUnifiedCamera(dt, orbitSpeed, zoomSpeed);
    }

    void EmitControlHints(const char* acceptRus = "Выбрать", const char* acceptEng = "Select",
                          const char* backRus   = "Назад",   const char* backEng   = "Back") const
    {
        PushStandardHints(
            HasInputCap(CAP_ACTIVATE) ? acceptRus : "",
            HasInputCap(CAP_ACTIVATE) ? acceptEng : "",
            HasInputCap(CAP_CANCEL)   ? backRus   : "",
            HasInputCap(CAP_CANCEL)   ? backEng   : "",
            HasInputCap(CAP_CAMERA_3D),
            HasInputCap(CAP_TABS),
            HasInputCap(CAP_NAV_HORIZ));
    }

protected:
    uint32_t m_inputCaps;
};

// Commit-flash hook kept as clean no-op (zero jarring white blinking on menu open or click!)
inline void MarkUiCommitFlash(uint32_t = 0u) {}
inline bool IsUiCommitFlashActive() { return false; }

class ListInputController {
public:
    // Unified controls everywhere (Rule 1d — KB+M + Xbox + PlayStation 4/5):
    //   Up/Down:   W/S, Arrows Up/Down, Mouse Wheel, D-Pad UD, Left Stick UD
    //   Value:     A/D, Arrows Left/Right, D-Pad LR, Left Stick LR
    //   Pages:     Q/E, LB/RB (L1/R1), or clickable HintBar
    //   Select:    F, Enter, LMB, Xbox A / PS Cross, or clickable HintBar Accept
    //   Back/Exit: Backspace, RMB, Xbox B / PS Circle, or clickable HintBar Back
    MenuInput Poll(bool blockPad = true, bool respectStoryPhone = true, bool has3DCamera = false) const {
        uint32_t caps = CAP_LIST_FULL | (has3DCamera ? CAP_CAMERA_3D : CAP_NONE);
        return PollUnifiedInput(caps, blockPad, respectStoryPhone);
    }

    // Unified PC + Gamepad Selection Law:
    //   - Moving the mouse over a row smoothly moves `cursor` to that row (updates 3D preview & highlight in sync!).
    //   - Stationary mouse NEVER fights keyboard/wheel/gamepad scrolling (last-input-wins!).
    //   - Clicking LMB on a row activates immediately once hovered (1 click!); clicking empty padding safely ignores `in.accept`.
    bool ApplyToCursor(int& cursor, int itemCount, MenuInput& in, bool twoStepMouseClick = false) const {
        if (itemCount <= 0) return false;
        int prev = std::clamp(cursor, 0, itemCount - 1);
        int next = prev;
        static float    s_lastMx     = -10000.0f;
        static float    s_lastMy     = -10000.0f;
        static uint32_t s_lastPollMs = 0u;
        if (in.up)        next = (prev - 1 + itemCount) % itemCount;
        else if (in.down) next = (prev + 1) % itemCount;
        else if (!modbus::IsGamepadPromptMode()) {
            if (auto* api = modbus::GetImGui(); api && api->getHoveredRow) {
                float mx = -10000.0f, my = -10000.0f;
                api->getMouseState(&mx, &my, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
                int32_t hovRow = -1;
                const bool hasHov = api->getHoveredRow(&hovRow, nullptr) && hovRow >= 0 && hovRow < itemCount;

                const uint32_t  nowMs        = GetTickCount();
                const bool      freshOpen    = (s_lastPollMs == 0u) || ((nowMs - s_lastPollMs) > 250u);
                const bool      mouseMoved   = !freshOpen && (std::fabs(mx - s_lastMx) > 2.0f || std::fabs(my - s_lastMy) > 2.0f);
                if (freshOpen || mouseMoved) {
                    s_lastMx = mx;
                    s_lastMy = my;
                }
                s_lastPollMs = nowMs;

                if (in.accept && in.acceptFromMouse) {
                    if (hasHov) {
                        MarkUiCommitFlash();
                        if (hovRow != prev) {
                            cursor = hovRow;
                            s_lastMx = mx;
                            s_lastMy = my;
                            if (twoStepMouseClick && !mouseMoved) {
                                in.accept = false;
                                return true;
                            }
                            return false;
                        }
                        return false;
                    } else {
                        // Clicked outside any selectable row (e.g. header/border/padding) -> do not accidentally accept!
                        in.accept = false;
                        return false;
                    }
                } else if (mouseMoved && hasHov && hovRow != prev) {
                    cursor = hovRow;
                    return true;
                }
            }
        } else if (in.accept) {
            MarkUiCommitFlash();
        }
        if (next != prev) {
            cursor = next;
            if (auto* api = modbus::GetImGui(); api && api->getMouseState) {
                api->getMouseState(&s_lastMx, &s_lastMy, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
            }
            s_lastPollMs = GetTickCount();
            return true;
        }
        return false;
    }

    bool ApplyToCursor(int& cursor, int itemCount, const MenuInput& in) const {
        MenuInput copy = in;
        return ApplyToCursor(cursor, itemCount, copy, false);
    }

    static CameraInput PollCamera(float dt, float orbitSpeed = 1.75f, float zoomSpeed = 2.2f) {
        return PollUnifiedCamera(dt, orbitSpeed, zoomSpeed);
    }
};

inline const ListInputController& ListInput() {
    static const ListInputController s_ctrl;
    return s_ctrl;
}

// Reusable 3D Preview Orbit Camera Rig (LMB drag yaw+pitch, Mouse Wheel zoom, C reset + wall raycast)
// Uses smooth GTA 5-style exponential inertia/damping for silky camera rotation, framing, height & zoom!
// Shared across Barber, Tattoo, Clothes, Ammu-Nation, Workshop & Dealership previews!
struct OrbitCameraRig {
    bool  active              = false;
    bool  collideObjects      = true;
    bool  smoothShortestArc   = false;
    float angle               = 0.0f;
    float targetAngle         = 0.0f;
    float baseAngle           = 0.0f;
    float pitch               = 0.0f;
    float targetPitch         = 0.0f;
    float basePitch           = 0.0f;
    float minPitch            = -0.42f;
    float maxPitch            = 0.62f;
    float dist                = 1.2f;
    float targetDist          = 1.2f;
    float baseDist            = 1.2f;
    float zoomOffset          = 0.0f;
    float heightOffset        = 0.08f;
    float targetHeightOffset  = 0.08f;
    float baseHeightOffset    = 0.08f;
    float lookZOffset         = 0.0f;
    float targetLookZOffset   = 0.0f;
    float lookFwdOffset       = 0.0f;
    float targetLookFwdOffset = 0.0f;
    float autoOrbitSpeed      = 0.0f;
    float minDist             = 0.55f;
    float maxDist             = 2.25f;
    float minClearDist        = 0.48f;
    float wallMargin          = 0.20f;
    float sideShiftRatio      = 0.0f;

    void Reset() { active = false; }

    void Begin(float initAngle, float initDist, float initHeightOff,
               float minD = 0.55f, float maxD = 2.25f, float sideShift = 0.0f,
               bool checkObjects = true)
    {
        angle               = initAngle;
        targetAngle         = initAngle;
        baseAngle           = initAngle;
        pitch               = 0.0f;
        targetPitch         = 0.0f;
        basePitch           = 0.0f;
        minDist             = minD;
        maxDist             = maxD;
        baseDist            = std::clamp(initDist, minD, maxD);
        dist                = baseDist;
        targetDist          = baseDist;
        zoomOffset          = 0.0f;
        heightOffset        = initHeightOff;
        targetHeightOffset  = initHeightOff;
        baseHeightOffset    = initHeightOff;
        lookZOffset         = 0.0f;
        targetLookZOffset   = 0.0f;
        lookFwdOffset       = 0.0f;
        targetLookFwdOffset = 0.0f;
        sideShiftRatio      = sideShift;
        collideObjects      = checkObjects;
        active              = true;
    }

    // Smoothly transition orbit pose to focus a specific category/part (Workshop, Dealership, Clothes!)
    void SetTargetPose(float ang, float d, float hOff, float lookZ = 0.0f, float lookFwd = 0.0f,
                       bool snapImmediate = false)
    {
        baseAngle           = ang;
        baseDist            = std::clamp(d, minDist, maxDist);
        baseHeightOffset    = hOff;
        targetAngle         = ang;
        targetPitch         = 0.0f;
        zoomOffset          = 0.0f;
        targetDist          = baseDist;
        targetHeightOffset  = hOff;
        targetLookZOffset   = lookZ;
        targetLookFwdOffset = lookFwd;
        smoothShortestArc   = true;
        if (snapImmediate) {
            angle         = ang;
            pitch         = 0.0f;
            dist          = baseDist;
            heightOffset  = hOff;
            lookZOffset   = lookZ;
            lookFwdOffset = lookFwd;
        }
    }

    // Smoothly update framing distance / height / look offsets while preserving player's manual orbit & zoom!
    void SetTargetFraming(float newBaseDist, float newHeightOff, float newLookZ = 0.0f, float newLookFwd = 0.0f) {
        baseDist            = std::clamp(newBaseDist, minDist, maxDist);
        targetHeightOffset  = newHeightOff;
        targetLookZOffset   = newLookZ;
        targetLookFwdOffset = newLookFwd;
    }

    void BeginFromCurrentCamera(const sa::CVector& pivot, float minD = 0.55f, float maxD = 2.25f,
                                float sideShift = 0.0f, bool checkObjects = false)
    {
        const sa::CVector cur = sa::camera::GetPosition();
        const float dx = cur.x - pivot.x;
        const float dy = cur.y - pivot.y;
        const float dz = cur.z - pivot.z;
        const float horiz = std::sqrt(dx * dx + dy * dy);
        const float initAng = (horiz > 0.05f) ? std::atan2(dy, dx) : 0.0f;
        const float initD   = (horiz > 0.15f && horiz < 6.0f) ? horiz : 1.05f;
        const float initH   = std::clamp(dz, -0.45f, 0.70f);
        Begin(initAng, initD, initH, minD, maxD, sideShift, checkObjects);
    }

    void Update(const CameraInput& cam, float dt = -1.0f) {
        if (!active) return;
        if (dt <= 0.0f) {
            dt = std::clamp(sa::GetTimeStep() / 50.0f, 0.001f, 0.05f);
        }
        if (cam.orbitDelta != 0.0f) {
            targetAngle += cam.orbitDelta;
            smoothShortestArc = false;
        } else if (!cam.isDragging && autoOrbitSpeed != 0.0f) {
            targetAngle += dt * autoOrbitSpeed;
        }
        targetPitch = std::clamp(targetPitch + cam.pitchDelta, minPitch, maxPitch);
        zoomOffset  = std::clamp(zoomOffset + cam.zoomDelta, minDist - baseDist, maxDist - baseDist);
        if (cam.resetCam) {
            targetAngle        = baseAngle;
            targetPitch        = basePitch;
            targetHeightOffset = baseHeightOffset;
            zoomOffset         = 0.0f;
            smoothShortestArc  = true;
        }
        targetDist = std::clamp(baseDist + zoomOffset, minDist, maxDist);

        // Critically-damped smooth GTA 5 camera inertia (frame-rate independent!)
        const float kRot  = 1.0f - std::exp(-dt * 11.0f);
        const float kZoom = 1.0f - std::exp(-dt * 9.0f);
        float angDiff = targetAngle - angle;
        if (smoothShortestArc) {
            constexpr float kPi  = 3.14159265f;
            constexpr float kPi2 = 6.28318530f;
            angDiff = std::fmod(angDiff + kPi, kPi2);
            if (angDiff < 0.0f) angDiff += kPi2;
            angDiff -= kPi;
        }
        angle         += angDiff * kRot;
        pitch         += (targetPitch         - pitch)         * kRot;
        dist          += (targetDist          - dist)          * kZoom;
        heightOffset  += (targetHeightOffset  - heightOffset)  * kZoom;
        lookZOffset   += (targetLookZOffset   - lookZOffset)   * kZoom;
        lookFwdOffset += (targetLookFwdOffset - lookFwdOffset) * kZoom;
    }

    void ApplyWithForward(const sa::CVector& pivot, const sa::CVector& fwd, float rayZOffset = 0.0f,
                          bool useWallRaycast = true) const
    {
        if (!active) return;
        const float desiredDist = std::clamp(dist, minDist, maxDist);
        const float effHeight   = heightOffset + std::sin(pitch) * desiredDist * 0.72f;
        const float horizDist   = std::max(minClearDist, desiredDist * std::cos(pitch));

        const sa::CVector anchor{
            pivot.x + fwd.x * lookFwdOffset,
            pivot.y + fwd.y * lookFwdOffset,
            pivot.z
        };

        float safeD = horizDist;
        if (useWallRaycast) {
            const sa::CVector rayOrigin{
                anchor.x,
                anchor.y,
                collideObjects ? (anchor.z + rayZOffset)
                               : std::max(anchor.z + rayZOffset, anchor.z + effHeight)
            };
            const float probeDz = collideObjects ? (effHeight - rayZOffset) : 0.0f;
            const float clearD  = sa::ProbeLineOfSightClearDist(rayOrigin, angle, horizDist + wallMargin,
                                                                probeDz, collideObjects);
            safeD = std::clamp(clearD - wallMargin, minClearDist, horizDist);
        }

        const float cosA = std::cos(angle);
        const float sinA = std::sin(angle);
        const float camX = anchor.x + cosA * safeD;
        const float camY = anchor.y + sinA * safeD;
        const float camZ = anchor.z + effHeight;

        const float sideShift = safeD * sideShiftRatio;
        const float lookX     = anchor.x + sinA * sideShift;
        const float lookY     = anchor.y - cosA * sideShift;
        const float lookZ     = anchor.z + lookZOffset;

        sa::ScriptCmd(0x015F).Float(camX).Float(camY).Float(camZ).Float(0.0f).Float(0.0f).Float(0.0f).Run();
        sa::ScriptCmd(0x0160).Float(lookX).Float(lookY).Float(lookZ).Int(2).Run();
    }

    void Apply(const sa::CVector& pivot, float explicitLookZ = 0.0f, float rayZOffset = 0.0f) const {
        if (!active) return;
        const float desiredDist = std::clamp(dist, minDist, maxDist);
        const float effHeight   = heightOffset + std::sin(pitch) * desiredDist * 0.75f;
        const float horizDist   = std::max(minClearDist, desiredDist * std::cos(pitch));

        const sa::CVector rayOrigin{
            pivot.x,
            pivot.y,
            collideObjects ? (pivot.z + rayZOffset)
                           : std::max(pivot.z + rayZOffset, pivot.z + effHeight)
        };
        const float probeDz = collideObjects ? (effHeight - rayZOffset) : 0.0f;
        const float clearD  = sa::ProbeLineOfSightClearDist(rayOrigin, angle, horizDist + wallMargin,
                                                            probeDz, collideObjects);
        const float safeD   = std::clamp(clearD - wallMargin, minClearDist, horizDist);

        const float cosA = std::cos(angle);
        const float sinA = std::sin(angle);
        const float camX = pivot.x + cosA * safeD;
        const float camY = pivot.y + sinA * safeD;
        const float camZ = pivot.z + effHeight;

        const float sideShift = safeD * sideShiftRatio;
        const float lookX     = pivot.x + sinA * sideShift;
        const float lookY     = pivot.y - cosA * sideShift;
        const float lookZ     = pivot.z + ((explicitLookZ != 0.0f) ? explicitLookZ : lookZOffset);

        sa::ScriptCmd(0x015F).Float(camX).Float(camY).Float(camZ).Float(0.0f).Float(0.0f).Float(0.0f).Run();
        sa::ScriptCmd(0x0160).Float(lookX).Float(lookY).Float(lookZ).Int(2).Run();
    }
};

// Legacy inline footer helper (returns empty when ImGui HintBar renders structured clickable pills!)
inline std::string StandardFooter(const char* acceptRus = "Выбрать", const char* acceptEng = "Select",
                                  const char* backRus   = "Назад",   const char* backEng   = "Back",
                                  const char* extraRus  = nullptr,   const char* extraEng  = nullptr)
{
    if (modbus::GetImGui()) {
        // Also emit structured clickable GTA V HintBar pills automatically!
        bool hasCam = (extraRus && (std::strstr(extraRus, "Кам") != nullptr || std::strstr(extraRus, "Прибл") != nullptr)) ||
                      (extraEng && (std::strstr(extraEng, "Cam") != nullptr || std::strstr(extraEng, "Zoom") != nullptr));
        PushStandardHints(acceptRus, acceptEng, backRus, backEng, hasCam, false, false);
        return "";
    }
    std::string s = Loc("ЛКМ/F/Enter - ", "LMB/F/Enter - ") + Loc(acceptRus, acceptEng);
    if (extraRus && extraRus[0] && extraEng && extraEng[0]) {
        s += "   " + Loc(extraRus, extraEng);
    }
    s += "   " + Loc("ПКМ/Backsp - ", "RMB/Backsp - ") + Loc(backRus, backEng);
    return s;
}

// Shared concise rank-lock badge & notice formatting (zero pipes, zero anglicisms)
inline std::string FormatRankLock(int requiredRank) {
    return Loc("Ур. ", "Rank ") + std::to_string(std::max(1, requiredRank));
}

inline void ShowRankLockedHelp(int requiredRank) {
    char rb[96], eb[96];
    std::snprintf(rb, sizeof(rb), "~r~Требуется %d уровень.", requiredRank);
    std::snprintf(eb, sizeof(eb), "~r~Requires Rank %d.", requiredRank);
    ShowHelp(rb, eb);
}

// ============================================================================
// TIER 0: Root Theme Tokens & WidescreenFix-Matched Scaling
// Modernized Classic GTA SA Aesthetic: translucent dark surfaces, subtle light
// perimeter border, crisp white typography, strict green/red/gray/yellow accents
// ============================================================================
struct ThemeTokens {
    float uiScale        = 1.0f;
    float screenMarginX  = 14.0f;
    float screenMarginY  = 14.0f;

    // Shared geometry (640x448 virtual units)
    float menuDefaultW   = 186.0f;
    float menuHeaderH    = 18.0f;
    float menuColBarH    = 12.0f;
    float menuRowH       = 13.0f;
    float menuFooterH    = 14.0f;
    float menuPadX       = 6.0f;
    float menuPadBot     = 4.5f;

    float cardDefaultW   = 152.0f;
    float cardHeaderH    = 16.5f;
    float cardRowH       = 17.5f;
    float cardBarH       = 3.6f;
    float cardNoteH      = 12.5f;

    float toastHeaderH   = 14.5f;
    float borderThickness = 0.75f;

    // Typography base scales (before auto-fit)
    float fontTitleX     = 0.33f, fontTitleY  = 0.64f;
    float fontSubX       = 0.25f, fontSubY    = 0.50f;
    float fontColX       = 0.25f, fontColY    = 0.50f;
    float fontRowX       = 0.27f, fontRowY    = 0.54f;
    float fontFooterX    = 0.23f, fontFooterY = 0.46f;
    float fontStatX      = 0.25f, fontStatY   = 0.50f;
    float fontToastX     = 0.26f, fontToastY  = 0.52f;
    float fontBadgeX     = 0.21f, fontBadgeY  = 0.42f;
    float fontInputX     = 0.34f, fontInputY  = 0.66f;
    float fontMinRatio   = 0.38f;

    // Unified Modern Classic GTA SA Palette (live-synced from GTA5UIKit [Theme] via mod_bus!)
    sa::CRGBA bgBody            = {8,   8,   10,  204};
    sa::CRGBA bgBodyBottom      = {14,  16,  22,  204};
    sa::CRGBA bgHeader          = {4,   4,   6,   238};
    sa::CRGBA bgHeaderRight     = {16,  19,  27,  238};
    sa::CRGBA bgFooter          = {6,   6,   8,   198};
    sa::CRGBA bgInput           = {16,  16,  19,  242};
    sa::CRGBA bgBanner          = {18,  24,  20,  218};
    sa::CRGBA borderSubtle      = {185, 185, 192, 118};
    sa::CRGBA divider           = {175, 175, 182, 95};
    sa::CRGBA selectFill        = {225, 225, 230, 58};
    sa::CRGBA selectMuted       = {140, 140, 145, 34};
    sa::CRGBA accentStrip       = {242, 242, 245, 255};
    sa::CRGBA accentSecondary   = {105, 178, 250, 255};

    // Live customizable window & HUD finish tokens
    uint8_t   presetId          = 0;    // Active ThemePreset
    uint8_t   hudStyle          = 1;    // 0 = Minimalist, 1 = Extended
    uint8_t   decorationId      = 1;    // Independent UiDecoration (0..5)
    uint8_t   radarShape        = 0;    // 0 = Square (GTA V), 1 = Circle (GTA IV / Vice City)
    uint8_t   vitalsLayout      = 0;    // 0 = On Radar, 1 = Top-Right (Classic SA / VC)
    bool      showBorders       = true;
    uint8_t   headerGradient    = 1;    // 0=Solid, 1=Subtle, 2=Vivid
    uint8_t   glassStyle        = 0;    // 0=Solid, 1=Gradient, 2=Frosted Glass Sheen
    float     rounding          = 4.5f;
    float     borderWidthPx     = 1.0f; // 1.0 / 1.5 / 2.2 / 3.0 px

    // Strict semantic text palette (customizable live in Options -> Theme & UI!)
    sa::CRGBA textTitle         = {242, 242, 245, 255};
    sa::CRGBA textCol           = {175, 175, 180, 255};
    sa::CRGBA textNormal        = {204, 204, 208, 255};
    sa::CRGBA textSelected      = {255, 255, 255, 255};
    sa::CRGBA textDisabled      = {112, 112, 118, 255};
    sa::CRGBA textSuccess       = {115, 232, 130, 255};
    sa::CRGBA textDanger        = {238, 86,  86,  255};
    sa::CRGBA textWarning       = {240, 208, 92,  255};
    sa::CRGBA textInfo          = {105, 178, 250, 255};
    sa::CRGBA textPurple        = {198, 134, 248, 255};
    sa::CRGBA textFooter        = {198, 198, 204, 255};

    // Progress bars
    sa::CRGBA barTrack          = {62,  62,  66,  195};
    sa::CRGBA barFill           = {225, 225, 230, 242};
    sa::CRGBA barGain           = {92,  228, 114, 255};
    sa::CRGBA barLoss           = {232, 82,  82,  255};
    sa::CRGBA barBonus          = {242, 208, 76,  255};

    // Swatches & RadialWheel monochrome tokens
    sa::CRGBA swatchBorder      = {100, 100, 106, 185};
    sa::CRGBA swatchSelected    = {255, 255, 255, 255};
    sa::CRGBA wheelFill         = {6,   6,   8,   192};
    sa::CRGBA wheelFillEmpty    = {6,   6,   8,   118};
    sa::CRGBA wheelFillEquipped = {30,  30,  34,  204};
    sa::CRGBA wheelFillHover    = {82,  82,  88,  220};
    sa::CRGBA wheelRim          = {155, 155, 162, 125};
    sa::CRGBA wheelRimEmpty     = {75,  75,  80,  58};
    sa::CRGBA wheelRimHover     = {245, 245, 248, 245};
    sa::CRGBA wheelHubBg        = {6,   6,   8,   218};
    sa::CRGBA wheelHubRim       = {185, 185, 192, 145};
};

inline ThemeTokens& Theme() {
    static ThemeTokens t;
    return t;
}

// Semantic color accessors (feature mods MUST use these instead of hardcoded CRGBAs!)
inline sa::CRGBA ColorNormal()   { return Theme().textNormal; }
inline sa::CRGBA ColorSelected() { return Theme().textSelected; }
inline sa::CRGBA ColorDisabled() { return Theme().textDisabled; }
inline sa::CRGBA ColorSuccess()  { return Theme().textSuccess; }
inline sa::CRGBA ColorDanger()   { return Theme().textDanger; }
inline sa::CRGBA ColorWarning()  { return Theme().textWarning; }
inline sa::CRGBA ColorMuted()    { return Theme().textCol; }

inline sa::CRGBA UnpackBusRgba(uint32_t rgba) {
    return {
        static_cast<uint8_t>((rgba >> 24) & 0xFFu),
        static_cast<uint8_t>((rgba >> 16) & 0xFFu),
        static_cast<uint8_t>((rgba >> 8)  & 0xFFu),
        static_cast<uint8_t>(rgba & 0xFFu)
    };
}

inline sa::CRGBA BlendColor(sa::CRGBA a, sa::CRGBA b, float t, uint8_t outAlpha) {
    float k = std::clamp(t, 0.0f, 1.0f);
    auto ch = [k](uint8_t x, uint8_t y) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(std::round(x + (static_cast<float>(y) - x) * k), 0.0f, 255.0f));
    };
    return {ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), outAlpha};
}

inline void SyncFromSharedBus() {
    if (auto* b = modbus::GetBus(); b && b->uiKitInstalled) {
        UseRussianFlag() = b->useRussian;
        auto& t = Theme();
        t.uiScale = std::clamp(b->uiScale, 0.70f, 1.40f);
        const auto& bt = b->theme;
        if (bt.bgBody != 0u) {
            t.presetId       = bt.presetId;
            t.hudStyle       = bt.hudStyle;
            t.decorationId   = bt.decorationId;
            t.radarShape     = bt.radarShape;
            t.vitalsLayout   = bt.vitalsLayout;
            t.showBorders    = (bt.showBorders != 0);
            t.headerGradient = bt.headerGradient;
            t.glassStyle     = bt.glassStyle;
            t.rounding       = bt.roundingPx;
            t.borderWidthPx  = std::clamp(bt.borderWidthPx, 1.0f, 3.5f);
            t.bgBody         = UnpackBusRgba(bt.bgBody);
            t.bgBodyBottom   = UnpackBusRgba(bt.bgBodyBottom);
            t.bgHeader       = UnpackBusRgba(bt.bgHeader);
            t.bgHeaderRight  = UnpackBusRgba(bt.bgHeaderRight);
            t.bgFooter       = UnpackBusRgba(bt.bgFooter);
            t.borderSubtle   = t.showBorders ? UnpackBusRgba(bt.borderSubtle) : sa::CRGBA{0, 0, 0, 0};
            t.divider        = UnpackBusRgba(bt.divider);
            t.selectFill     = UnpackBusRgba(bt.selectFill);
            t.accentStrip    = UnpackBusRgba(bt.accentStrip);
            t.textTitle      = UnpackBusRgba(bt.textTitle);
            t.textNormal     = UnpackBusRgba(bt.textNormal);
            t.textSelected   = UnpackBusRgba(bt.textSelected);
            t.textCol        = UnpackBusRgba(bt.textCol);
            t.textSuccess    = UnpackBusRgba(bt.textSuccess);
            t.textWarning    = UnpackBusRgba(bt.textWarning);
            t.textDanger     = UnpackBusRgba(bt.textDanger);
            t.textInfo       = UnpackBusRgba(bt.textInfo);
            t.textPurple     = UnpackBusRgba(bt.textPurple);

            // Derive signature secondary HUD accent for expressive dual-tone frames (Vice Pink->Cyan, Cyber Yellow->Cyan, Grove Green->Gold, etc.)
            switch (t.presetId) {
                case static_cast<uint8_t>(modbus::ThemePreset::ViceNeon):
                    t.accentSecondary = {28, 240, 255, 255}; // Iconic Vice City Electric Cyan!
                    break;
                case static_cast<uint8_t>(modbus::ThemePreset::GroveStreet):
                    t.accentSecondary = t.textWarning;       // Grove Emerald + Street Gold
                    break;
                case static_cast<uint8_t>(modbus::ThemePreset::CyberGold):
                    t.accentSecondary = {28, 236, 255, 255}; // Cyber Yellow + Electric Cyan
                    break;
                case static_cast<uint8_t>(modbus::ThemePreset::WarmNoir):
                    t.accentSecondary = t.textDanger;        // Antique Gold + Crimson
                    break;
                case static_cast<uint8_t>(modbus::ThemePreset::MidnightGlass):
                    t.accentSecondary = t.textPurple;        // Sky Cyan + Deep Violet
                    break;
                case static_cast<uint8_t>(modbus::ThemePreset::GtaVBlue):
                    t.accentSecondary = {148, 218, 255, 255};// GTA V Blue + Ice Highlight
                    break;
                default: {
                    // Custom / Classic: derive clean complementary accent from headerRight + textInfo
                    int diff = std::abs(int(t.bgHeaderRight.r) - int(t.bgHeaderRight.b)) +
                               std::abs(int(t.bgHeaderRight.g) - int(t.bgHeaderRight.b));
                    t.accentSecondary = (diff > 36)
                        ? BlendColor(t.bgHeaderRight, t.textSelected, 0.42f, 255)
                        : BlendColor(t.accentStrip, t.textInfo, 0.35f, 255);
                    break;
                }
            }

            // Derive ALL secondary, bar, input, banner, swatch & radial wheel tokens from live theme!
            t.bgInput        = BlendColor(t.bgBody, t.divider, 0.14f, static_cast<uint8_t>(std::min<int>(246, t.bgBody.a + 32)));
            t.bgBanner       = BlendColor(t.bgHeader, t.accentStrip, 0.14f, static_cast<uint8_t>(std::min<int>(232, t.bgBody.a + 14)));
            t.selectMuted    = {t.selectFill.r, t.selectFill.g, t.selectFill.b,
                                static_cast<uint8_t>(std::max<int>(18, static_cast<int>(t.selectFill.a) * 52 / 100))};
            t.textFooter     = t.textNormal;
            t.textDisabled   = {static_cast<uint8_t>(t.textCol.r * 65 / 100),
                                static_cast<uint8_t>(t.textCol.g * 65 / 100),
                                static_cast<uint8_t>(t.textCol.b * 65 / 100), 255};

            t.barTrack       = BlendColor(t.bgHeader, t.divider, 0.28f, 198);
            t.barFill        = t.accentStrip;
            t.barGain        = t.textSuccess;
            t.barLoss        = t.textDanger;
            t.barBonus       = t.textWarning;

            t.swatchBorder   = t.showBorders ? t.borderSubtle : t.divider;
            t.swatchSelected = t.accentStrip;

            const uint8_t wAlpha     = static_cast<uint8_t>(std::clamp<int>(t.bgBody.a, 155, 228));
            const uint8_t wEmptyA    = static_cast<uint8_t>(std::clamp<int>(t.bgBody.a * 58 / 100, 88, 155));
            const uint8_t wEqA       = static_cast<uint8_t>(std::clamp<int>(t.bgBody.a + 12, 175, 236));
            const uint8_t wHovA      = static_cast<uint8_t>(std::clamp<int>(t.bgBody.a + 24, 198, 244));
            t.wheelFill              = {t.bgBody.r, t.bgBody.g, t.bgBody.b, wAlpha};
            t.wheelFillEmpty         = {t.bgBody.r, t.bgBody.g, t.bgBody.b, wEmptyA};
            t.wheelFillEquipped      = BlendColor(t.bgBody, t.accentStrip, 0.22f, wEqA);
            t.wheelFillHover         = BlendColor(t.bgHeader, t.accentStrip, 0.34f, wHovA);
            t.wheelRim               = t.showBorders ? t.borderSubtle : sa::CRGBA{t.divider.r, t.divider.g, t.divider.b, 85};
            t.wheelRimEmpty          = {t.divider.r, t.divider.g, t.divider.b, 56};
            t.wheelRimHover          = t.accentStrip;
            t.wheelHubBg             = {t.bgHeader.r, t.bgHeader.g, t.bgHeader.b, static_cast<uint8_t>(std::clamp<int>(t.bgHeader.a, 190, 242))};
            t.wheelHubRim            = t.showBorders ? t.borderSubtle : sa::CRGBA{t.accentStrip.r, t.accentStrip.g, t.accentStrip.b, 145};
        }
    }
}

inline void GetScreenScales(float& sw, float& sh, float& xScale, float& sy) {
    SyncFromSharedBus();
    integrations::widescreen::GetScreenScales(sw, sh, xScale, sy, Theme().uiScale);
}

inline sa::CRGBA WithAlpha(sa::CRGBA c, float alphaFrac) {
    float a = std::clamp(static_cast<float>(c.a) * std::clamp(alphaFrac, 0.0f, 1.0f), 0.0f, 255.0f);
    return {c.r, c.g, c.b, static_cast<uint8_t>(a)};
}

// ============================================================================
// Tier 0 — GTA V Selection Hierarchy Helpers (Single Source of Truth for ALL Menus!)
//   - Browse / Hover: subtle darker highlight (prevents accidental bright selection!)
//   - Committed / Active: bright crisp highlight + full accent bar + bright text!
//   - Inactive Column: grayed-out / dimmed visual preview until user selects Left!
// ============================================================================
inline sa::CRGBA SelectBrowseFill(const ThemeTokens& th) {
    const uint8_t a = static_cast<uint8_t>(std::clamp(static_cast<int>(th.selectFill.a) * 64 / 100, 34, 118));
    return BlendColor(th.bgBody, th.selectFill, 0.56f, a);
}

inline sa::CRGBA SelectHoverFill(const ThemeTokens& th) {
    const uint8_t a = static_cast<uint8_t>(std::clamp(static_cast<int>(th.selectFill.a) * 32 / 100, 16, 62));
    return BlendColor(th.bgBody, th.selectFill, 0.25f, a);
}

inline sa::CRGBA SelectActiveFill(const ThemeTokens& th) {
    const uint8_t a = static_cast<uint8_t>(std::clamp(static_cast<int>(th.selectFill.a) + 56, 98, 240));
    return BlendColor(th.selectFill, th.accentStrip, 0.30f, a);
}

inline sa::CRGBA DimInactiveColor(sa::CRGBA c, const ThemeTokens& th) {
    const uint8_t a = static_cast<uint8_t>(std::clamp(static_cast<int>(c.a) * 54 / 100, 48, 255));
    return BlendColor(c, th.textDisabled, 0.62f, a);
}

// Reusable 1-Row Pixel-Interpolated Smooth Scroll State (shared by ALL scrollable UI lists!)
struct SmoothScrollState {
    uint32_t lastMs    = 0u;
    float    visScroll = 0.0f;
    int      intScroll = 0;
    float    lastX     = -9999.0f;
    float    lastY     = -9999.0f;
    int      lastCount = -1;

    float UpdateEdgeScroll(int selIdx, int totalRows, int visible, float panelX, float panelY) {
        const int maxScroll  = std::max(0, totalRows - visible);
        const uint32_t nowMs = GetTickCount();
        const bool reset = (lastMs == 0u) || ((nowMs - lastMs) > 260u) ||
                           (std::fabs(panelX - lastX) > 6.0f) || (std::fabs(panelY - lastY) > 6.0f) ||
                           (totalRows != lastCount);
        if (reset) {
            intScroll = std::clamp(selIdx - visible + 1, 0, maxScroll);
            if (selIdx < intScroll) intScroll = selIdx;
            visScroll = static_cast<float>(intScroll);
        } else {
            if (selIdx < intScroll) intScroll = selIdx;
            else if (selIdx >= intScroll + visible) intScroll = selIdx - visible + 1;
            intScroll = std::clamp(intScroll, 0, maxScroll);

            const float target = static_cast<float>(intScroll);
            if (std::fabs(target - visScroll) > 3.5f) {
                visScroll = target;
            } else {
                const float dt = std::clamp(static_cast<float>(nowMs - lastMs) * 0.001f, 0.001f, 0.05f);
                const float k  = 1.0f - std::exp(-dt * 18.0f);
                visScroll += (target - visScroll) * k;
                if (std::fabs(target - visScroll) < 0.004f) visScroll = target;
            }
        }
        lastMs    = nowMs;
        lastX     = panelX;
        lastY     = panelY;
        lastCount = totalRows;
        return visScroll;
    }

    float UpdateTargetScroll(int targetIdx, int totalRows, int visible, float panelX, float panelY) {
        const int maxScroll  = std::max(0, totalRows - visible);
        intScroll            = std::clamp(targetIdx, 0, maxScroll);
        const float target   = static_cast<float>(intScroll);
        const uint32_t nowMs = GetTickCount();
        const bool reset = (lastMs == 0u) || ((nowMs - lastMs) > 260u) ||
                           (std::fabs(panelX - lastX) > 6.0f) || (std::fabs(panelY - lastY) > 6.0f) ||
                           (totalRows != lastCount);
        if (reset || std::fabs(target - visScroll) > 3.5f) {
            visScroll = target;
        } else {
            const float dt = std::clamp(static_cast<float>(nowMs - lastMs) * 0.001f, 0.001f, 0.05f);
            const float k  = 1.0f - std::exp(-dt * 18.0f);
            visScroll += (target - visScroll) * k;
            if (std::fabs(target - visScroll) < 0.004f) visScroll = target;
        }
        lastMs    = nowMs;
        lastX     = panelX;
        lastY     = panelY;
        lastCount = totalRows;
        return visScroll;
    }
};

// Last-Input-Wins Hover vs Keyboard/Wheel Focus Arbiter (shared across ALL UI lists!):
//   - The instant `selIdx` changes (keyboard, wheel, gamepad), priority immediately locks to `selIdx`!
//   - Only when the mouse cursor ACTUALLY MOVES over a valid row (`hovIdx >= 0`) does hover take visual priority!
struct HoverPriorityTracker {
    int   lastSel        = -1;
    int   lastTotal      = -1;
    float lastMx         = -9999.0f;
    float lastMy         = -9999.0f;
    bool  mouseOwnsHover = false;

    bool Update(int selIdx, int hovIdx, int totalRows, float mx, float my) {
        const bool selChanged = (selIdx != lastSel) || (totalRows != lastTotal);
        const bool mouseMoved = (lastMx > -9000.0f) &&
                                (std::fabs(mx - lastMx) > 1.2f || std::fabs(my - lastMy) > 1.2f);
        lastSel   = selIdx;
        lastTotal = totalRows;
        lastMx    = mx;
        lastMy    = my;

        if (modbus::IsGamepadPromptMode() || selChanged || hovIdx < 0) {
            mouseOwnsHover = false;
        } else if (mouseMoved && hovIdx >= 0) {
            mouseOwnsHover = true;
        }
        return mouseOwnsHover;
    }
};

// ============================================================================
// CSS-Like Layout Engine: Relative (Flow + Auto-Fit) & Absolute Child Placement
// ============================================================================
enum class PositionMode : uint8_t {
    Relative = 0, // Default flow inside parent bounds (auto-fits width to parent)
    Absolute = 1  // Explicit offset pinned relative to parent origin (e.g. corner badge)
};

struct RectBox {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

struct LayoutStyle {
    PositionMode position = PositionMode::Relative;
    float        offsetX  = 0.0f;
    float        offsetY  = 0.0f;
    float        width    = 0.0f; // 0 = auto-fit to parent content width
    float        height   = 0.0f; // 0 = intrinsic height
};

inline RectBox ResolveChildRect(const RectBox& parent, float flowY, float defaultH,
                                const LayoutStyle& style, float padX = 0.0f)
{
    const float h = (style.height > 0.0f) ? style.height : defaultH;
    if (style.position == PositionMode::Absolute) {
        const float w = (style.width > 0.0f) ? style.width : std::max(0.0f, parent.w - style.offsetX);
        return {parent.x + style.offsetX, parent.y + style.offsetY, w, h};
    }
    const float innerW = std::max(0.0f, parent.w - padX * 2.0f);
    const float w      = (style.width > 0.0f) ? std::min(style.width, innerW) : innerW;
    return {parent.x + padX + style.offsetX, flowY + style.offsetY, w, h};
}

class VStack {
public:
    VStack(const RectBox& parent, float padX = 0.0f)
        : m_parent(parent), m_cursorY(parent.y), m_padX(padX) {}

    RectBox Next(float height, const LayoutStyle& style = {}) {
        RectBox r = ResolveChildRect(m_parent, m_cursorY, height, style, m_padX);
        if (style.position == PositionMode::Relative) {
            m_cursorY = r.y + r.h;
        }
        return r;
    }

    void Advance(float deltaY) { m_cursorY += deltaY; }
    float CursorY() const      { return m_cursorY; }
    const RectBox& Bounds() const { return m_parent; }

private:
    RectBox m_parent;
    float   m_cursorY = 0.0f;
    float   m_padX    = 0.0f;
};

// ============================================================================
// TIER 1: True Atomic Primitives (`ui::prim`)
// Routes 100% through GTA5UIKit's unified Dear ImGui DX9 Host (modbus::ImGuiApi)!
// ============================================================================
namespace prim {

inline uint32_t PackRgba(sa::CRGBA c) {
    return (static_cast<uint32_t>(c.r) << 24) |
           (static_cast<uint32_t>(c.g) << 16) |
           (static_cast<uint32_t>(c.b) << 8)  |
           static_cast<uint32_t>(c.a);
}

inline float ScaleYToFontPx(float scaleY) {
    // Calibrated so existing virtual font scales (0.42..0.70 * sy) map to crisp 13..24px on 1080p!
    return std::clamp(scaleY * 14.2f, 10.5f, 44.0f);
}

inline uint8_t FontStyleToRole(uint8_t fontStyle) {
    return (fontStyle == 2 || fontStyle == 0)
        ? static_cast<uint8_t>(modbus::FontRole::Bold)
        : static_cast<uint8_t>(modbus::FontRole::Regular);
}

inline void SetLayer(modbus::UiLayer layer) {
    if (auto* api = modbus::GetImGui()) {
        api->setLayer(static_cast<int32_t>(layer));
    }
}

inline void RegisterInteractiveRect(float x, float y, float w, float h) {
    if (auto* api = modbus::GetImGui()) {
        api->registerInteractiveRect(x, y, w, h);
    }
}

inline void PushClipRect(float x, float y, float w, float h) {
    if (auto* api = modbus::GetImGui(); api && api->pushClipRect) {
        api->pushClipRect(x, y, w, h);
    }
}

inline void PopClipRect() {
    if (auto* api = modbus::GetImGui(); api && api->popClipRect) {
        api->popClipRect();
    }
}

inline void RequestCursor(bool show = true) {
    if (auto* api = modbus::GetImGui()) {
        api->requestCursor(show);
    }
}

inline void PrepareFontBase() {
    if (modbus::GetImGui()) return;
    const float sw = static_cast<float>(std::max(640, sa::GetScreenWidth()));
    sa::font::SetBackground(false, false);
    sa::font::SetProportional(true);
    sa::font::SetJustify(false);
    sa::font::SetDropShadowPosition(1);
    sa::font::SetEdge(0);
    sa::font::SetDropColor({0, 0, 0, 255});
    sa::font::SetWrapx(sw);
    sa::font::SetCentreSize(sw);
    sa::font::SetRightJustifyWrap(-10000.0f);
}

// 1. Rect: Filled top-left (x, y, w, h) rectangle atom (supports optional rounded corners!)
inline void Rect(float x, float y, float w, float h, sa::CRGBA col, float rounding = 0.0f) {
    if (col.a == 0 || w <= 0.0f || h <= 0.0f) return;
    if (auto* api = modbus::GetImGui()) {
        api->drawRect(x, y, w, h, PackRgba(col), rounding);
        return;
    }
    sa::font::DrawRect({x, y + h, x + w, y}, col);
}

// 2. Border: Crisp vector perimeter border
inline void Border(float x, float y, float w, float h, float thickX, float thickY, sa::CRGBA col, float rounding = 0.0f) {
    if (col.a == 0 || w <= 0.0f || h <= 0.0f) return;
    if (auto* api = modbus::GetImGui()) {
        api->drawBorder(x, y, w, h, std::max(0.9f, (thickX + thickY) * 0.5f), PackRgba(col), rounding);
        return;
    }
    const float tx = std::max(0.5f, thickX);
    const float ty = std::max(0.5f, thickY);
    Rect(x - tx, y - ty, w + tx * 2.0f, ty, col);
    Rect(x - tx, y + h,  w + tx * 2.0f, ty, col);
    Rect(x - tx, y,      tx,            h,  col);
    Rect(x + w,  y,      tx,            h,  col);
}

// 3. Panel: Sleek translucent surface (solid / vertical gradient / frosted glass sheen) + optional themed border
inline void Panel(float x, float y, float w, float h, sa::CRGBA bg,
                  sa::CRGBA border = {0, 0, 0, 0},
                  float borderPxX = 0.75f, float borderPxY = 0.75f, float rounding = -1.0f)
{
    const auto& th = Theme();
    const float useRound = (rounding >= 0.0f) ? rounding : th.rounding;
    if (auto* api = modbus::GetImGui()) {
        if (bg.a > 0) {
            if (th.glassStyle >= 1 && api->drawRectGradient && h >= 18.0f) {
                sa::CRGBA bot = th.bgBodyBottom;
                bot.a = bg.a;
                api->drawRectGradient(x, y, w, h, PackRgba(bg), PackRgba(bg), PackRgba(bot), PackRgba(bot));
                if (th.glassStyle >= 2 && h >= 32.0f) {
                    const float sheenH = std::min(h * 0.42f, 68.0f);
                    api->drawRectGradient(x, y, w, sheenH,
                                          0xFFFFFF18u, 0xFFFFFF14u, 0xFFFFFF00u, 0xFFFFFF00u);
                }
            } else {
                api->drawRect(x, y, w, h, PackRgba(bg), useRound);
            }
        }
        if (border.a > 0 && th.showBorders) {
            const float reqThk = (borderPxX + borderPxY) * 0.5f;
            const float useThk = std::max(th.borderWidthPx, reqThk);
            api->drawBorder(x, y, w, h, useThk, PackRgba(border), useRound);
        }
        return;
    }
    Rect(x, y, w, h, bg);
    if (border.a > 0 && th.showBorders) {
        Border(x, y, w, h, borderPxX, borderPxY, border);
    }
}

// 3b. FramedPanel: RAII Low-Level Window Container — draws surface fill on construction and strokes
// the single crisp outer border LAST (on destruction) so headers, tabs, & accents NEVER clip rounded corners!
class FramedPanel {
public:
    FramedPanel(float x, float y, float w, float h, sa::CRGBA bg,
                sa::CRGBA border = {0, 0, 0, 0},
                float borderPxX = 0.75f, float borderPxY = 0.75f, float rounding = -1.0f)
        : m_x(x), m_y(y), m_w(w), m_h(h), m_border(border),
          m_bx(borderPxX), m_by(borderPxY), m_round(rounding)
    {
        Panel(x, y, w, h, bg, {0, 0, 0, 0}, borderPxX, borderPxY, rounding);
    }
    ~FramedPanel() { EndBorder(); }
    void EndBorder() {
        if (m_done) return;
        m_done = true;
        const auto& th = Theme();
        if (m_border.a > 0 && th.showBorders) {
            const float useRound = (m_round >= 0.0f) ? m_round : th.rounding;
            if (auto* api = modbus::GetImGui()) {
                const float reqThk = (m_bx + m_by) * 0.5f;
                const float useThk = std::max(th.borderWidthPx, reqThk);
                api->drawBorder(m_x, m_y, m_w, m_h, useThk, PackRgba(m_border), useRound);
            } else {
                Border(m_x, m_y, m_w, m_h, m_bx, m_by, m_border);
            }
        }
    }
private:
    float     m_x, m_y, m_w, m_h;
    sa::CRGBA m_border;
    float     m_bx, m_by, m_round;
    bool      m_done = false;
};

// 4. Divider: Thin horizontal separator rule
inline void Divider(float x, float y, float w, float h, sa::CRGBA col) {
    Rect(x, y, w, std::max(1.0f, h), col);
}

// 5. AccentStrip: Left/top semantic highlight strip
inline void AccentStrip(float x, float y, float w, float h, sa::CRGBA col) {
    Rect(x, y, w, h, col, 1.5f);
}

// 5b. BarSegment: Clamped normalized [startFrac..endFrac] horizontal bar segment atom
inline void BarSegment(float x, float y, float w, float h, float startFrac, float endFrac, sa::CRGBA col) {
    float s = std::clamp(startFrac, 0.0f, 1.0f);
    float e = std::clamp(endFrac,   0.0f, 1.0f);
    if (e <= s || w <= 0.0f || h <= 0.0f || col.a == 0) return;
    Rect(x + w * s, y, w * (e - s), h, col, 1.5f);
}

// 6. Label: Single-line Unicode auto-fitting text atom
// align: 0 = Center, 1 = Left, 2 = Right
inline void Label(float x, float y, float maxWidthPx, const char* gameText,
                  uint8_t fontStyle, float scaleX, float scaleY,
                  uint8_t align, sa::CRGBA color)
{
    if (!gameText || !gameText[0] || color.a == 0) return;
    if (auto* api = modbus::GetImGui()) {
        api->drawText(x, y, maxWidthPx, gameText,
                      FontStyleToRole(fontStyle), ScaleYToFontPx(scaleY), align, PackRgba(color), true);
        return;
    }
    PrepareFontBase();
    sa::font::SetFontStyle(fontStyle);
    sa::font::SetScale(scaleX, scaleY);
    if (maxWidthPx > 4.0f) {
        float measured = sa::font::GetStringWidth(gameText, true, false);
        if (measured > maxWidthPx && measured > 1.0f) {
            float ratio = std::max(Theme().fontMinRatio, (maxWidthPx / measured) * 0.96f);
            sa::font::SetScale(scaleX * ratio, scaleY * (0.65f + 0.35f * ratio));
        }
    }
    sa::font::SetColor(color);
    sa::font::SetDropColor({0, 0, 0, color.a});
    sa::font::SetOrientation(align);
    const float sw = static_cast<float>(std::max(640, sa::GetScreenWidth()));
    if (align == 0)      sa::font::SetCentreSize(sw);
    else if (align == 1) sa::font::SetWrapx(sw);
    else                 sa::font::SetRightJustifyWrap(-10000.0f);
    sa::font::PrintString(x, y, gameText);
}

// 6b. LabelInBox: Parent-fitted text atom — automatically scales font size proportionally to parent
//     container height (and auto-fits maxWidthPx), and centers text vertically inside [boxY .. boxY + boxH]!
//     align: 0 = Center (anchorX = box center X), 1 = Left (anchorX = left X), 2 = Right (anchorX = right X)
inline void LabelInBox(float anchorX, float boxY, float boxH, float maxWidthPx,
                       const char* gameText, uint8_t fontStyle,
                       float heightRatio, float minPx, float maxPx,
                       uint8_t align, sa::CRGBA color)
{
    if (!gameText || !gameText[0] || color.a == 0 || boxH <= 1.0f) return;
    const float targetPx = std::clamp(boxH * heightRatio, minPx, maxPx);
    if (auto* api = modbus::GetImGui()) {
        const float textY = boxY + (boxH - targetPx) * 0.50f;
        api->drawText(anchorX, textY, maxWidthPx, gameText,
                      FontStyleToRole(fontStyle), targetPx, align, PackRgba(color), true);
        return;
    }
    const float syApprox = targetPx / 14.2f;
    const float sxApprox = syApprox * 0.55f;
    const float textY    = boxY + std::max(0.0f, (boxH - targetPx) * 0.42f);
    Label(anchorX, textY, maxWidthPx, gameText, fontStyle, sxApprox, syApprox, align, color);
}

// 7. MeasureWrappedLines & WrappedText: Multi-line Unicode auto-wrapping paragraph atom
inline int MeasureWrappedLines(float x, float y, float maxWidthPx, const char* gameText,
                               uint8_t fontStyle, float scaleX, float scaleY)
{
    if (!gameText || !gameText[0]) return 0;
    if (auto* api = modbus::GetImGui()) {
        return std::max(1, api->measureWrappedLines(std::max(32.0f, maxWidthPx), gameText,
                                                    FontStyleToRole(fontStyle), ScaleYToFontPx(scaleY), nullptr));
    }
    PrepareFontBase();
    sa::font::SetFontStyle(fontStyle);
    sa::font::SetScale(scaleX, scaleY);
    sa::font::SetOrientation(1);
    sa::font::SetWrapx(x + std::max(32.0f, maxWidthPx));
    int lines = static_cast<int>(sa::font::GetNumberLines(x, y, gameText));
    return std::max(1, lines);
}

inline void WrappedText(float x, float y, float maxWidthPx, const char* gameText,
                        uint8_t fontStyle, float scaleX, float scaleY, sa::CRGBA color)
{
    if (!gameText || !gameText[0] || color.a == 0) return;
    if (auto* api = modbus::GetImGui()) {
        api->drawWrappedText(x, y, std::max(32.0f, maxWidthPx), gameText,
                             FontStyleToRole(fontStyle), ScaleYToFontPx(scaleY), PackRgba(color), 0.0f);
        return;
    }
    PrepareFontBase();
    sa::font::SetFontStyle(fontStyle);
    sa::font::SetScale(scaleX, scaleY);
    sa::font::SetColor(color);
    sa::font::SetDropColor({0, 0, 0, color.a});
    sa::font::SetOrientation(1);
    sa::font::SetWrapx(x + std::max(32.0f, maxWidthPx));
    sa::font::PrintString(x, y, gameText);
    sa::font::SetWrapx(static_cast<float>(std::max(640, sa::GetScreenWidth())));
}

// 7b. FlushText: No-op when Dear ImGui is active (all draw commands flush cleanly in Z-order on Present!)
inline void FlushText() {
    if (modbus::GetImGui()) return;
    sa::font::RenderFontBuffer();
}

// 8. Icon: RenderWare texture rendered via D3D9 ImTextureID inside ImGui!
inline void Icon(void* rwTex, float cx, float cy, float halfW, float halfH, sa::CRGBA tint) {
    if (!rwTex || tint.a == 0) return;
    if (auto* api = modbus::GetImGui()) {
        api->drawRwTexture(rwTex, cx - halfW, cy - halfH, halfW * 2.0f, halfH * 2.0f, PackRgba(tint), 0.0f);
        return;
    }
    sa::DrawSpriteTexture(rwTex, {cx - halfW, cy + halfH, cx + halfW, cy - halfH}, tint);
}

// 8b. VectorIcon: Crisp scalable vector icon primitive
inline void VectorIcon(modbus::VectorIcon icon, float cx, float cy, float sizePx, sa::CRGBA col) {
    if (col.a == 0 || sizePx <= 1.0f) return;
    if (auto* api = modbus::GetImGui()) {
        api->drawVectorIcon(static_cast<uint8_t>(icon), cx, cy, sizePx, PackRgba(col));
    }
}

// 9. Arc & Disc: Smooth anti-aliased ImGui vector geometry
inline void Arc(float cx, float cy, float rIn, float rOut, float a0, float a1, int steps, sa::CRGBA col) {
    if (col.a == 0 || steps < 1) return;
    if (auto* api = modbus::GetImGui()) {
        api->drawArc(cx, cy, rIn, rOut, a0, a1, steps, PackRgba(col));
        return;
    }
    const float z   = sa::rw::GetNearScreenZ();
    const float rhw = sa::rw::GetRecipNearClip();
    const uint32_t packed = sa::rw::PackColor(col.r, col.g, col.b, col.a);
    std::vector<sa::rw::RwIm2DVertex> v;
    v.reserve(static_cast<size_t>((steps + 1) * 2));
    for (int i = 0; i <= steps; ++i) {
        float a  = a0 + (a1 - a0) * (static_cast<float>(i) / static_cast<float>(steps));
        float ca = std::cos(a), sv = std::sin(a);
        v.push_back({cx + ca * rOut, cy + sv * rOut, z, rhw, packed, 0.0f, 0.0f});
        v.push_back({cx + ca * rIn,  cy + sv * rIn,  z, rhw, packed, 0.0f, 0.0f});
    }
    sa::rw::Im2DRenderPrimitive(sa::rw::PRIM_TRISTRIP, v.data(), static_cast<int32_t>(v.size()));
}

inline void Disc(float cx, float cy, float r, int steps, sa::CRGBA col) {
    if (col.a == 0 || steps < 3) return;
    if (auto* api = modbus::GetImGui()) {
        api->drawDisc(cx, cy, r, steps, PackRgba(col));
        return;
    }
    constexpr float kPi2 = 6.28318530718530717959f;
    const float z   = sa::rw::GetNearScreenZ();
    const float rhw = sa::rw::GetRecipNearClip();
    const uint32_t packed = sa::rw::PackColor(col.r, col.g, col.b, col.a);
    std::vector<sa::rw::RwIm2DVertex> v;
    v.reserve(static_cast<size_t>(steps + 2));
    v.push_back({cx, cy, z, rhw, packed, 0.0f, 0.0f});
    for (int i = 0; i <= steps; ++i) {
        float a = kPi2 * static_cast<float>(i) / static_cast<float>(steps);
        v.push_back({cx + std::cos(a) * r, cy + std::sin(a) * r, z, rhw, packed, 0.0f, 0.0f});
    }
    sa::rw::Im2DRenderPrimitive(sa::rw::PRIM_TRIFAN, v.data(), static_cast<int32_t>(v.size()));
}

} // namespace prim

// ============================================================================
// TIER 1.5: Reusable Micro-Components (`ui::widget`)
// Built STRICTLY from Tier 1 `ui::prim::*` atoms — ZERO raw engine draw calls!
// ============================================================================
namespace widget {

// Header: Dark title bar with optional right badge/counter + bottom divider (vertically centered & parent-fitted!)
inline void Header(float x, float y, float w, float h, float padX,
                   const std::string& title, const std::string& rightBadge,
                   float titleSx, float titleSy, float badgeSx, float badgeSy,
                   float xScale, float sy,
                   sa::CRGBA bgCol, sa::CRGBA divCol, sa::CRGBA titleCol, sa::CRGBA badgeCol,
                   bool drawDivider = true, float badgeReserveRatio = 0.36f)
{
    (void)titleSx; (void)titleSy; (void)badgeSx; (void)badgeSy;
    const auto& th = Theme();
    const float inset = 0.5f;
    const float hx = x + inset;
    const float hy = y + inset;
    const float hw = std::max(1.0f, w - inset * 2.0f);
    const float hh = std::max(1.0f, h - inset);
    if (auto* api = modbus::GetImGui(); api && th.headerGradient >= 1 && api->drawRectGradient) {
        sa::CRGBA rCol = th.bgHeaderRight;
        rCol.a = bgCol.a;
        api->drawRectGradient(hx, hy, hw, hh, prim::PackRgba(bgCol), prim::PackRgba(rCol),
                              prim::PackRgba(rCol), prim::PackRgba(bgCol));
        if (th.glassStyle >= 2) {
            api->drawRectGradient(hx, hy, hw, hh * 0.52f, 0xFFFFFF1Cu, 0xFFFFFF0Eu, 0xFFFFFF00u, 0xFFFFFF00u);
        }
    } else {
        const float r = std::min(th.rounding, std::min(hw, hh) * 0.45f);
        prim::Rect(hx, hy, hw, hh, bgCol, r);
        if (r > 0.5f && hh > r * 2.0f) {
            // Square off only bottom edge of header so it sits flush with divider while top corners stay rounded!
            prim::Rect(hx, hy + hh - r, hw, r, bgCol, 0.0f);
        }
    }
    const float gapX     = rightBadge.empty() ? 0.0f : (5.0f * xScale);
    const float badgeRes = rightBadge.empty() ? 0.0f : (w * badgeReserveRatio);
    const float titleW   = std::max(16.0f * xScale, w - padX * 2.0f - badgeRes - gapX);
    prim::LabelInBox(x + padX, y, h, titleW, title.c_str(), 2, 0.52f, 13.5f, 26.0f, 1, titleCol);
    if (!rightBadge.empty()) {
        prim::LabelInBox(x + w - padX, y, h, std::max(16.0f * xScale, badgeRes - gapX * 0.5f),
                         rightBadge.c_str(), 2, 0.42f, 11.5f, 20.0f, 2, badgeCol);
    }
    if (drawDivider && divCol.a > 0) {
        prim::Divider(x + 2.5f * xScale, y + h - 0.7f * sy, w - 5.0f * xScale, 0.7f * sy, divCol);
    }
}

// Row: Interactive list row with selection highlight + vertically centered, parent-fitted left & right labels
inline void Row(float x, float y, float w, float h, float padX,
                const std::string& leftText, const std::string& rightText,
                bool selected, bool enabled,
                float fontSx, float fontSy, float xScale, float sy,
                sa::CRGBA selFill, sa::CRGBA leftCol, sa::CRGBA rightCol,
                sa::CRGBA selTextCol, sa::CRGBA disTextCol,
                modbus::VectorIcon leftIcon = modbus::VectorIcon::None)
{
    (void)fontSx; (void)fontSy;
    if (selected && selFill.a > 0) {
        prim::Rect(x + 1.8f * xScale, y + 0.4f * sy, w - 3.6f * xScale, h - 0.8f * sy, selFill);
    }
    const float rightRes = rightText.empty() ? 0.0f : (w * 0.38f);
    float iconShift = 0.0f;
    sa::CRGBA lCol = selected ? selTextCol : (enabled ? leftCol : disTextCol);
    if (leftIcon != modbus::VectorIcon::None) {
        const float iSz = std::clamp(h * 0.54f, 11.5f, 17.5f);
        prim::VectorIcon(leftIcon, x + padX + iSz * 0.48f, y + h * 0.50f, iSz, WithAlpha(lCol, 0.88f));
        iconShift = iSz + 4.5f * xScale;
    }
    const float leftMaxW = std::max(16.0f, w - padX * 2.0f - iconShift - rightRes - (rightText.empty() ? 0.0f : 3.8f * xScale));

    prim::LabelInBox(x + padX + iconShift, y, h, leftMaxW, leftText.c_str(), selected ? 2 : 1,
                     0.56f, 13.0f, 22.0f, 1, lCol);

    if (!rightText.empty()) {
        sa::CRGBA rCol = selected ? selTextCol : (enabled ? rightCol : disTextCol);
        prim::LabelInBox(x + w - padX, y, h, rightRes, rightText.c_str(), selected ? 2 : 1,
                         0.52f, 12.0f, 20.5f, 2, rCol);
    }
}

// Footer: Minimalist framed bottom control hint bar (vertically centered & parent-fitted!)
inline void Footer(float x, float y, float w, float h, float padX,
                   const std::string& text, float fontSx, float fontSy,
                   float xScale, float sy,
                   sa::CRGBA bgCol, sa::CRGBA textCol, sa::CRGBA borderCol = {0, 0, 0, 0},
                   sa::CRGBA topDivCol = {0, 0, 0, 0})
{
    (void)fontSx; (void)fontSy;
    const float bth = Theme().borderThickness;
    prim::Panel(x, y, w, h, bgCol, borderCol, bth * xScale, bth * sy);
    if (topDivCol.a > 0) {
        prim::Divider(x + 2.0f * xScale, y, w - 4.0f * xScale, 0.6f * sy, topDivCol);
    }
    if (!text.empty()) {
        prim::LabelInBox(x + padX, y, h, w - padX * 2.0f, text.c_str(), 1, 0.48f, 11.5f, 18.0f, 1, textCol);
    }
}

// ProgressBar: Dumb metric bar built strictly from Tier 1 prim::Rect + prim::BarSegment
// Supports base fill, green preview gain, red downgrade/wear loss, and yellow bonus segment.
// When base + bonus exceeds 100% (full bar), the yellow bonus anchors at the right end (1.0)
// and grows smoothly inward from end toward start while keeping any green/red preview visible!
struct ProgressBarProps {
    float     curFrac   = 0.0f;
    float     prevFrac  = 0.0f;
    float     prisFrac  = 0.0f;
    float     bonusFrac = 0.0f;
    int       delta     = 0;
    int       wearLoss  = 0;
    sa::CRGBA trackCol  = {62,  62,  66,  195};
    sa::CRGBA fillCol   = {225, 225, 230, 242};
    sa::CRGBA gainCol   = {92,  228, 114, 255};
    sa::CRGBA lossCol   = {232, 82,  82,  255};
    sa::CRGBA bonusCol  = {242, 208, 76,  255};
};

inline void ProgressBar(float x, float y, float w, float h, const ProgressBarProps& p) {
    prim::Rect(x, y, w, h, p.trackCol);

    const float curF   = std::clamp(p.curFrac,   0.0f, 1.0f);
    const float prevF  = std::clamp(p.prevFrac,  0.0f, 1.0f);
    const float prisF  = std::clamp(p.prisFrac,  0.0f, 1.0f);
    const float bonusF = std::clamp(p.bonusFrac, 0.0f, 1.0f);

    const float baseEnd = (p.delta > 0) ? prevF : ((p.delta < 0) ? prevF : curF);
    const bool  hasBonus = (bonusF > 0.0001f);

    if (!hasBonus) {
        if (p.delta > 0) {
            prim::BarSegment(x, y, w, h, 0.0f,  curF,  p.fillCol);
            prim::BarSegment(x, y, w, h, curF,  prevF, p.gainCol);
            if (prisF > prevF) {
                prim::BarSegment(x, y, w, h, prevF, prisF, p.lossCol);
            }
        } else if (p.delta < 0) {
            prim::BarSegment(x, y, w, h, 0.0f,  prevF, p.fillCol);
            prim::BarSegment(x, y, w, h, prevF, curF,  p.lossCol);
        } else {
            prim::BarSegment(x, y, w, h, 0.0f, curF, p.fillCol);
            if (p.wearLoss > 0 && prisF > curF) {
                prim::BarSegment(x, y, w, h, curF, prisF, p.lossCol);
            }
        }
        return;
    }

    // Continuous yellow bonus layout:
    //  - If baseEnd + bonusF <= 1.0: yellow extends rightward [baseEnd .. baseEnd + bonusF]
    //  - If baseEnd + bonusF >  1.0: yellow anchors at right end [1.0 - bonusF .. 1.0] (grows end -> start!)
    const float yEnd   = std::min(1.0f, baseEnd + bonusF);
    const float yStart = std::max(0.0f, yEnd - bonusF);
    const float avail  = yStart; // Space available to the left of the yellow bonus bar

    if (p.delta > 0) {
        const float gainW  = std::max(0.0f, prevF - curF);
        const float gEnd   = std::min(prevF, avail);
        const float gStart = std::max(0.0f, gEnd - gainW);
        prim::BarSegment(x, y, w, h, 0.0f,   gStart, p.fillCol);
        prim::BarSegment(x, y, w, h, gStart, gEnd,   p.gainCol);
    } else if (p.delta < 0) {
        const float lossW = std::max(0.0f, curF - prevF);
        if (yEnd < 0.9999f) {
            prim::BarSegment(x, y, w, h, 0.0f, std::min(prevF, avail), p.fillCol);
        } else {
            const float lStart = std::max(0.0f, avail - lossW);
            prim::BarSegment(x, y, w, h, 0.0f,   lStart, p.fillCol);
            prim::BarSegment(x, y, w, h, lStart, avail,  p.lossCol);
        }
    } else {
        prim::BarSegment(x, y, w, h, 0.0f, std::min(curF, avail), p.fillCol);
    }

    // Yellow bonus segment
    prim::BarSegment(x, y, w, h, yStart, yEnd, p.bonusCol);

    // Red downgrade loss beyond yellow when room remains on the right
    if (p.delta < 0 && yEnd < 0.9999f) {
        const float lossW = std::max(0.0f, curF - prevF);
        if (lossW > 0.0001f) {
            prim::BarSegment(x, y, w, h, yEnd, std::min(1.0f, yEnd + lossW), p.lossCol);
        }
    }

    // Red wear-loss segment beyond the effective (base + bonus) end, if room remains
    if (p.wearLoss > 0 && p.delta >= 0) {
        const float effPrisEnd = std::min(1.0f, prisF + bonusF);
        if (effPrisEnd > yEnd) {
            prim::BarSegment(x, y, w, h, yEnd, effPrisEnd, p.lossCol);
        }
    }
}

// TextField: Framed monochrome input field built strictly from prim::Panel + prim::Label
inline void TextField(float x, float y, float w, float h,
                      const std::string& text, const std::string& placeholder, int maxLen,
                      float xScale, float sy,
                      sa::CRGBA borderCol, sa::CRGBA bgCol, sa::CRGBA textCol, sa::CRGBA phCol, sa::CRGBA cntCol)
{
    const auto& th = Theme();
    prim::Panel(x, y, w, h, bgCol, borderCol, th.borderThickness * xScale, th.borderThickness * sy);
    const bool  blink    = ((GetTickCount() / 420) % 2) == 0;
    const float cntW     = 24.0f * xScale;
    const float textMaxW = w - 10.0f * xScale - cntW;

    if (text.empty()) {
        std::string ph = placeholder.empty() ? std::string("_") : (placeholder + (blink ? "_" : ""));
        prim::LabelInBox(x + 4.5f * xScale, y, h, textMaxW, ph.c_str(),
                         1, 0.50f, 13.0f, 22.0f, 1, phCol);
    } else {
        std::string shown = text;
        if (static_cast<int>(shown.size()) < maxLen && blink) shown.push_back('_');
        prim::LabelInBox(x + 4.5f * xScale, y, h, textMaxW, shown.c_str(),
                         2, 0.56f, 14.0f, 24.0f, 1, textCol);
    }

    char cntBuf[16];
    std::snprintf(cntBuf, sizeof(cntBuf), "%d/%d", static_cast<int>(text.size()), maxLen);
    prim::LabelInBox(x + w - 4.0f * xScale, y, h, cntW, cntBuf,
                     1, 0.42f, 11.0f, 17.0f, 2, cntCol);
}

// Banner: Centered status strip built from prim::Rect + prim::LabelInBox
inline void Banner(float x, float y, float w, float h, float padX,
                   const std::string& text, float fontSx, float fontSy,
                   float xScale, float sy, sa::CRGBA bgCol, sa::CRGBA textCol)
{
    (void)fontSx; (void)fontSy;
    prim::Rect(x + 2.0f * xScale, y + 0.8f * sy, w - 4.0f * xScale, h - 1.6f * sy, bgCol);
    prim::LabelInBox(x + w * 0.5f, y, h, w - padX * 2.0f, text.c_str(), 2, 0.52f, 12.5f, 20.0f, 0, textCol);
}

// Swatch: Color tile built strictly from prim::Panel
inline void Swatch(float x, float y, float w, float h, sa::CRGBA fillCol,
                   bool selected, float xScale, float sy)
{
    const auto& th = Theme();
    if (selected) {
        prim::Panel(x, y, w, h, fillCol, th.swatchSelected, 1.3f * xScale, 1.3f * sy);
    } else {
        prim::Panel(x + 0.8f * xScale, y + 0.8f * sy, w - 1.6f * xScale, h - 1.6f * sy,
                    fillCol, th.swatchBorder, 0.55f * xScale, 0.55f * sy);
    }
}

// Badge: Compact status pill (works in Relative or Absolute parent placement)
inline void Badge(const RectBox& box, const std::string& text,
                  float xScale, float sy, sa::CRGBA bgCol, sa::CRGBA borderCol, sa::CRGBA textCol)
{
    prim::Panel(box.x, box.y, box.w, box.h, bgCol, borderCol, 0.6f * xScale, 0.6f * sy);
    prim::LabelInBox(box.x + box.w * 0.5f, box.y, box.h, box.w - 4.0f * xScale, text.c_str(),
                     2, 0.52f, 11.0f, 18.0f, 0, textCol);
}

// Button: Interactive button tile built strictly from prim::Panel + bold vertically centered LabelInBox
inline void Button(const RectBox& box, const std::string& label, bool focused, bool enabled,
                   float xScale, float sy)
{
    const auto& th = Theme();
    sa::CRGBA bg  = focused ? th.selectFill : th.bgInput;
    sa::CRGBA bdr = focused ? th.textSelected : th.borderSubtle;
    sa::CRGBA txt = !enabled ? th.textDisabled : (focused ? th.textSelected : th.textNormal);
    prim::Panel(box.x, box.y, box.w, box.h, bg, bdr, th.borderThickness * xScale, th.borderThickness * sy);
    prim::LabelInBox(box.x + box.w * 0.5f, box.y, box.h, box.w - 8.0f * xScale, label.c_str(),
                     2, 0.50f, 13.5f, 24.0f, 0, txt);
}

// ============================================================================
// Dumb Reusable Ornamental HUD Primitives (Minimalist vs Extended Themed HUD!)
// Strictly Tier 1.5 presentational widgets — zero gameplay logic!
// ============================================================================
inline void DrawCornerBracket(float cx, float cy, float dx, float dy, float len, float thick, sa::CRGBA col) {
    if (col.a == 0 || len <= 1.0f) return;
    if (auto* api = modbus::GetImGui()) {
        const uint32_t c = prim::PackRgba(col);
        api->drawLine(cx, cy, cx + dx * len, cy, thick, c);
        api->drawLine(cx, cy, cx, cy + dy * len, thick, c);
    }
}

// HudSurface: Unified themed card/pill for HUD cards (Timers, Radio, Subtitles, Banners)
//   decorationId == None: sleek clean translucent panel with subtle theme border
//   decorationId != None: expressive theme-tinted gradient body & decoupled UI Decoration motif
inline void HudSurface(float x, float y, float w, float h, float alpha01 = 1.0f,
                       bool topAccentBar = true, float roundingOverride = -1.0f)
{
    const auto& th = Theme();
    const float a  = std::clamp(alpha01, 0.0f, 1.0f);
    if (a <= 0.01f || w <= 2.0f || h <= 2.0f) return;

    x = std::floor(x);
    y = std::floor(y);
    w = std::ceil(w);
    h = std::ceil(h);

    const float rnd   = (roundingOverride >= 0.0f) ? roundingOverride : std::clamp(th.rounding, 0.0f, 8.0f);
    const float bThk  = std::clamp(th.borderWidthPx, 1.0f, 2.6f);
    auto* api = modbus::GetImGui();

    const auto deco = static_cast<modbus::UiDecoration>(th.decorationId);
    if (deco == modbus::UiDecoration::None || !api) {
        prim::Panel(x, y, w, h,
                    WithAlpha(th.bgBody, a),
                    th.showBorders ? WithAlpha(th.borderSubtle, a) : sa::CRGBA{0, 0, 0, 0},
                    bThk, bThk, rnd);
        return;
    }

    const bool isViceDeco  = (deco == modbus::UiDecoration::ViceNeon80s);
    const bool isGroveDeco = (deco == modbus::UiDecoration::GroveStripes);
    const bool isCyberDeco = (deco == modbus::UiDecoration::CyberTech);
    const bool isNoirDeco  = (deco == modbus::UiDecoration::NoirClassic);
    const bool isTactDeco  = (deco == modbus::UiDecoration::Tactical);

    const sa::CRGBA acc1 = WithAlpha(th.accentStrip, a);
    const sa::CRGBA acc2 = WithAlpha(th.accentSecondary, a);
    const sa::CRGBA bgTL = WithAlpha(BlendColor(th.bgBody, th.bgHeader, isViceDeco ? 0.35f : 0.22f, th.bgBody.a), a);
    const sa::CRGBA bgBR = WithAlpha(BlendColor(th.bgBodyBottom, th.bgHeaderRight, isViceDeco ? 0.28f : 0.16f, th.bgBody.a), a);

    // 1. Soft outer neon halo ONLY for Vice Neon / Cyber Tech
    if (isViceDeco || isCyberDeco) {
        api->drawBorder(x - 1.5f, y - 1.5f, w + 3.0f, h + 3.0f, bThk + 1.4f,
                        prim::PackRgba(WithAlpha(acc1, isViceDeco ? 0.34f : 0.22f)), rnd + 1.5f);
    }

    // 2. Smooth rounded themed surface fill
    if (api->drawRectGradient && h >= 12.0f) {
        api->drawRectGradient(x, y, w, h, prim::PackRgba(bgTL), prim::PackRgba(bgTL),
                              prim::PackRgba(bgBR), prim::PackRgba(bgBR));
    } else {
        api->drawRect(x, y, w, h, prim::PackRgba(bgTL), rnd);
    }

    // 3. Distinct per-decoration accent motifs (strictly inset inside the card, zero ugly overlap!)
    const float inset = std::max(1.5f, bThk);
    if (isViceDeco) {
        if (topAccentBar && api->drawRectGradient && w >= 24.0f) {
            api->drawRectGradient(x + inset, y + inset * 0.5f, std::max(0.0f, w - inset * 2.0f), 2.0f,
                                  prim::PackRgba(acc1), prim::PackRgba(acc2),
                                  prim::PackRgba(acc2), prim::PackRgba(acc1));
        }
        api->drawLine(x + 8.0f, y + h - inset, x + w - 8.0f, y + h - inset, 1.4f, prim::PackRgba(WithAlpha(acc2, 0.78f)));
    } else if (isGroveDeco) {
        api->drawRect(x + 3.0f, y + 4.0f, 2.5f, std::max(0.0f, h - 8.0f), prim::PackRgba(acc1), 1.0f);
        api->drawRect(x + 6.5f, y + 6.0f, 1.2f, std::max(0.0f, h - 12.0f), prim::PackRgba(WithAlpha(acc2, 0.75f)), 0.5f);
    } else if (isCyberDeco) {
        const float tri = std::clamp(std::min(w, h) * 0.22f, 5.0f, 9.0f);
        api->drawTriangle(x + inset, y + inset, x + inset + tri, y + inset, x + inset, y + inset + tri, prim::PackRgba(acc1));
        api->drawTriangle(x + w - inset, y + h - inset, x + w - inset - tri, y + h - inset, x + w - inset, y + h - inset - tri, prim::PackRgba(acc2));
    } else if (isNoirDeco) {
        api->drawBorder(x + 3.0f, y + 3.0f, std::max(0.0f, w - 6.0f), std::max(0.0f, h - 6.0f),
                        0.85f, prim::PackRgba(WithAlpha(acc1, 0.36f)), std::max(0.0f, rnd - 2.0f));
    } else if (isTactDeco) {
        if (topAccentBar && w >= 24.0f) {
            api->drawLine(x + 6.0f, y + 1.0f, x + w - 6.0f, y + 1.0f, 1.4f, prim::PackRgba(WithAlpha(acc1, 0.72f)));
        }
    }

    // 4. Single crisp perimeter border drawn LAST so corners always close cleanly!
    if (th.showBorders) {
        sa::CRGBA bdrCol = isViceDeco ? WithAlpha(th.accentStrip, a * 0.80f)
                                      : WithAlpha(th.borderSubtle, a * 0.90f);
        api->drawBorder(x, y, w, h, bThk, prim::PackRgba(bdrCol), rnd);
    }
}

// ============================================================================
// RadarOverlayImGui: Full Dear ImGui Radar Frame, Distinct Theme Decorations & Detached Vitals Strip
// Blips are clamped strictly inside the map box (0.84x) so zero blips ever touch the border or HP bar!
// ============================================================================
inline void RadarOverlayImGui(float rl, float rt, float rw, float rh,
                              bool isCircle,
                              float hpF, float armF, float brF, bool showBreath,
                              bool showVitalsBar, bool lowHp, uint8_t lowHpPulse,
                              float sy)
{
    auto* api = modbus::GetImGui();
    if (!api) return;
    const auto& th   = Theme();
    const float bThk = std::clamp(th.borderWidthPx, 1.2f, 3.0f);
    const auto  deco = static_cast<modbus::UiDecoration>(th.decorationId);
    const sa::CRGBA acc1 = th.accentStrip;
    const sa::CRGBA acc2 = th.accentSecondary;

    rl = std::floor(rl);
    rt = std::floor(rt);
    rw = std::ceil(rw);
    rh = std::ceil(rh);

    if (isCircle) {
        const float cx  = rl + rw * 0.5f;
        const float cy  = rt + rh * 0.5f;
        const float rad = std::min(rw, rh) * 0.5f;
        constexpr float kPi = 3.14159265f;

        if (deco == modbus::UiDecoration::ViceNeon80s || deco == modbus::UiDecoration::CyberTech) {
            api->drawArc(cx, cy, rad + 1.5f, rad + 5.0f, 0.0f, kPi * 2.0f, 48, prim::PackRgba(WithAlpha(acc1, 0.32f)));
        }
        api->drawArc(cx, cy, rad - 0.5f, rad + bThk + 1.0f, 0.0f, kPi * 2.0f, 48,
                     prim::PackRgba(deco == modbus::UiDecoration::None ? th.borderSubtle : acc1));

        if (showVitalsBar) {
            const float ringIn  = rad + bThk + 2.5f;
            const float ringOut = ringIn + std::clamp(4.5f * sy * 0.55f, 3.5f, 6.0f);
            const float gap     = 0.14f;
            const float hpStart = kPi * 0.5f + gap;
            const float hpSpan  = kPi - gap * 2.0f;
            const sa::CRGBA hpCol = lowHp ? sa::CRGBA{th.textDanger.r, th.textDanger.g, th.textDanger.b, lowHpPulse} : th.textSuccess;
            api->drawArc(cx, cy, ringIn, ringOut, hpStart, hpStart + hpSpan, 24, prim::PackRgba(WithAlpha(th.barTrack, 0.78f)));
            if (hpF > 0.005f) {
                api->drawArc(cx, cy, ringIn, ringOut, hpStart, hpStart + hpSpan * std::clamp(hpF, 0.0f, 1.0f), 24, prim::PackRgba(hpCol));
            }
            const float armEnd  = kPi * 0.5f - gap;
            const float armSpan = kPi - gap * 2.0f;
            api->drawArc(cx, cy, ringIn, ringOut, armEnd - armSpan, armEnd, 24, prim::PackRgba(WithAlpha(th.barTrack, 0.78f)));
            if (armF > 0.005f) {
                api->drawArc(cx, cy, ringIn, ringOut, armEnd - armSpan * std::clamp(armF, 0.0f, 1.0f), armEnd, 24, prim::PackRgba(th.textInfo));
            }
        }
        return;
    }

    // --- Square / Rectangular ImGui Radar Frame (distinct per UiDecoration!) ---
    const float rnd = std::clamp(th.rounding * 0.65f, 0.0f, 5.0f);
    const float fx  = rl - 2.0f;
    const float fy  = rt - 2.0f;
    const float fw  = rw + 4.0f;
    const float fh  = rh + 4.0f;

    api->drawBorder(fx - 1.5f, fy - 1.5f, fw + 3.0f, fh + 3.0f, 2.5f, prim::PackRgba(WithAlpha(th.bgHeader, 0.90f)), rnd);

    switch (deco) {
        case modbus::UiDecoration::ViceNeon80s: {
            api->drawBorder(fx - 3.0f, fy - 3.0f, fw + 6.0f, fh + 6.0f, 3.0f, prim::PackRgba(WithAlpha(acc1, 0.34f)), rnd + 2.0f);
            api->drawBorder(fx, fy, fw, fh, bThk + 0.5f, prim::PackRgba(acc1), rnd);
            api->drawLine(fx + 6.0f, fy + fh, fx + fw - 6.0f, fy + fh, bThk + 0.8f, prim::PackRgba(acc2));
            api->drawLine(fx + fw, fy + 6.0f, fx + fw, fy + fh - 6.0f, bThk + 0.8f, prim::PackRgba(acc2));
            break;
        }
        case modbus::UiDecoration::GroveStripes: {
            api->drawBorder(fx, fy, fw, fh, bThk + 0.4f, prim::PackRgba(acc1), rnd);
            api->drawRect(fx - 5.0f, fy + 8.0f, 3.0f, fh - 16.0f, prim::PackRgba(acc1), 1.0f);
            api->drawRect(fx + fw + 2.0f, fy + 8.0f, 3.0f, fh - 16.0f, prim::PackRgba(acc2), 1.0f);
            break;
        }
        case modbus::UiDecoration::CyberTech: {
            api->drawBorder(fx, fy, fw, fh, bThk, prim::PackRgba(WithAlpha(acc1, 0.85f)), 0.0f);
            const float tri = 11.0f;
            api->drawTriangle(fx - 1.0f, fy - 1.0f, fx + tri, fy - 1.0f, fx - 1.0f, fy + tri, prim::PackRgba(acc1));
            api->drawTriangle(fx + fw + 1.0f, fy - 1.0f, fx + fw - tri, fy - 1.0f, fx + fw + 1.0f, fy + tri, prim::PackRgba(acc2));
            api->drawTriangle(fx - 1.0f, fy + fh + 1.0f, fx + tri, fy + fh + 1.0f, fx - 1.0f, fy + fh - tri, prim::PackRgba(acc2));
            api->drawTriangle(fx + fw + 1.0f, fy + fh + 1.0f, fx + fw - tri, fy + fh + 1.0f, fx + fw + 1.0f, fy + fh - tri, prim::PackRgba(acc1));
            break;
        }
        case modbus::UiDecoration::NoirClassic: {
            api->drawBorder(fx, fy, fw, fh, bThk, prim::PackRgba(th.borderSubtle), rnd);
            api->drawBorder(fx - 3.5f, fy - 3.5f, fw + 7.0f, fh + 7.0f, 1.0f, prim::PackRgba(WithAlpha(acc1, 0.72f)), rnd + 1.5f);
            break;
        }
        case modbus::UiDecoration::Tactical: {
            api->drawBorder(fx, fy, fw, fh, 1.0f, prim::PackRgba(WithAlpha(th.borderSubtle, 0.72f)), 0.0f);
            const float cLen = 12.0f;
            const float cThk = std::max(1.8f, bThk);
            DrawCornerBracket(fx - 2.0f,      fy - 2.0f,      +1.0f, +1.0f, cLen, cThk, acc1);
            DrawCornerBracket(fx + fw + 2.0f, fy - 2.0f,      -1.0f, +1.0f, cLen, cThk, acc1);
            DrawCornerBracket(fx - 2.0f,      fy + fh + 2.0f, +1.0f, -1.0f, cLen, cThk, acc1);
            DrawCornerBracket(fx + fw + 2.0f, fy + fh + 2.0f, -1.0f, -1.0f, cLen, cThk, acc1);
            api->drawLine(fx - 4.0f, fy + fh * 0.5f, fx, fy + fh * 0.5f, 1.5f, prim::PackRgba(acc1));
            api->drawLine(fx + fw, fy + fh * 0.5f, fx + fw + 4.0f, fy + fh * 0.5f, 1.5f, prim::PackRgba(acc1));
            break;
        }
        case modbus::UiDecoration::None:
        default: {
            if (th.showBorders) {
                api->drawBorder(fx, fy, fw, fh, bThk, prim::PackRgba(th.borderSubtle), rnd);
            }
            break;
        }
    }

    // Detached sleek ImGui Vitals Bar Card cleanly BELOW radar map (5px gap -> ZERO blip overlap!)
    if (showVitalsBar) {
        const float barH  = std::floor(std::clamp(6.8f * sy * 0.55f, 5.5f, 9.0f));
        const float trayH = barH + 8.0f;
        const float trayY = fy + fh + 5.0f;
        const float trayR = std::clamp(th.rounding * 0.65f, 0.0f, 4.0f);

        prim::Panel(fx, trayY, fw, trayH,
                    WithAlpha(th.bgBody, 0.92f),
                    th.showBorders ? WithAlpha(deco == modbus::UiDecoration::ViceNeon80s ? acc1 : th.borderSubtle, 0.85f) : sa::CRGBA{0, 0, 0, 0},
                    1.0f, 1.0f, trayR);

        const float padX   = 4.0f;
        const float bx     = fx + padX;
        const float innerW = std::max(24.0f, fw - padX * 2.0f);
        const float by     = std::floor(trayY + (trayH - barH) * 0.5f);
        const float gap    = 4.0f;
        const float hpW    = std::floor((innerW - gap) * 0.50f);
        const float rightW = innerW - hpW - gap;
        const float barRnd = std::min(2.0f, barH * 0.35f);

        const sa::CRGBA hpBase = (deco == modbus::UiDecoration::ViceNeon80s) ? acc1 : th.textSuccess;
        const sa::CRGBA hpBg   = BlendColor(th.barTrack, hpBase, 0.22f, 190);
        const sa::CRGBA hpFill = lowHp ? sa::CRGBA{th.textDanger.r, th.textDanger.g, th.textDanger.b, lowHpPulse} : hpBase;
        api->drawRect(bx, by, hpW, barH, prim::PackRgba(hpBg), barRnd);
        if (hpF > 0.005f) {
            api->drawRect(bx, by, hpW * std::clamp(hpF, 0.0f, 1.0f), barH, prim::PackRgba(hpFill), barRnd);
        }

        const sa::CRGBA armBase = (deco == modbus::UiDecoration::ViceNeon80s) ? acc2 : th.textInfo;
        const sa::CRGBA armBg   = BlendColor(th.barTrack, armBase, 0.22f, 190);
        const sa::CRGBA brCol   = BlendColor(armBase, th.textSuccess, 0.40f, 248);
        const sa::CRGBA brBg    = BlendColor(th.barTrack, brCol, 0.22f, 190);

        const float rx0 = bx + hpW + gap;
        if (showBreath) {
            const float halfR = std::floor((rightW - gap) * 0.5f);
            api->drawRect(rx0, by, halfR, barH, prim::PackRgba(armBg), barRnd);
            if (armF > 0.005f) {
                api->drawRect(rx0, by, halfR * std::clamp(armF, 0.0f, 1.0f), barH, prim::PackRgba(armBase), barRnd);
            }
            const float brX = rx0 + halfR + gap;
            const float brW = std::max(8.0f, (bx + innerW) - brX);
            api->drawRect(brX, by, brW, barH, prim::PackRgba(brBg), barRnd);
            if (brF > 0.005f) {
                api->drawRect(brX, by, brW * std::clamp(brF, 0.0f, 1.0f), barH, prim::PackRgba(brCol), barRnd);
            }
        } else {
            api->drawRect(rx0, by, rightW, barH, prim::PackRgba(armBg), barRnd);
            if (armF > 0.005f) {
                api->drawRect(rx0, by, rightW * std::clamp(armF, 0.0f, 1.0f), barH, prim::PackRgba(armBase), barRnd);
            }
        }
    }
}

// RadarDecorFrame: Pixel-perfect Square Radar Frame (supports footH == 0 when vitals are Top-Right!)
// ZERO width overhang between map and bottom tray in BOTH Minimalist and Extended modes!
// ============================================================================
// TIER 1B — RenderWare Im2D Crisp 2D Primitives (Pre-Blips Engine-Native Z-Order)
// Used strictly by Tier 1.5/2 HUD components that must render UNDER vanilla
// RenderWare overlays such as CRadar::DrawBlips() (N icon & radar markers).
// ============================================================================
namespace rw2d {

inline void FillRect(float x, float y, float w, float h, sa::CRGBA col) {
    if (w <= 0.1f || h <= 0.1f || col.a == 0) return;
    const float z   = sa::rw::GetNearScreenZ();
    const float rhw = sa::rw::GetRecipNearClip();
    const uint32_t c = sa::rw::PackColor(col.r, col.g, col.b, col.a);
    sa::rw::RwIm2DVertex v[4] = {
        {x,     y,     z, rhw, c, 0.0f, 0.0f},
        {x + w, y,     z, rhw, c, 0.0f, 0.0f},
        {x,     y + h, z, rhw, c, 0.0f, 0.0f},
        {x + w, y + h, z, rhw, c, 0.0f, 0.0f}
    };
    sa::rw::Im2DRenderPrimitive(sa::rw::PRIM_TRISTRIP, v, 4);
}

inline void FillRectGrad(float x, float y, float w, float h,
                         sa::CRGBA cTL, sa::CRGBA cTR, sa::CRGBA cBR, sa::CRGBA cBL)
{
    if (w <= 0.1f || h <= 0.1f) return;
    const float z   = sa::rw::GetNearScreenZ();
    const float rhw = sa::rw::GetRecipNearClip();
    sa::rw::RwIm2DVertex v[4] = {
        {x,     y,     z, rhw, sa::rw::PackColor(cTL.r, cTL.g, cTL.b, cTL.a), 0.0f, 0.0f},
        {x + w, y,     z, rhw, sa::rw::PackColor(cTR.r, cTR.g, cTR.b, cTR.a), 0.0f, 0.0f},
        {x,     y + h, z, rhw, sa::rw::PackColor(cBL.r, cBL.g, cBL.b, cBL.a), 0.0f, 0.0f},
        {x + w, y + h, z, rhw, sa::rw::PackColor(cBR.r, cBR.g, cBR.b, cBR.a), 0.0f, 0.0f}
    };
    sa::rw::Im2DRenderPrimitive(sa::rw::PRIM_TRISTRIP, v, 4);
}

inline void StrokeRect(float x, float y, float w, float h, float thk, sa::CRGBA col) {
    if (w <= 0.1f || h <= 0.1f || thk <= 0.05f || col.a == 0) return;
    const float t = std::min(thk, std::min(w, h) * 0.5f);
    FillRect(x,         y,         w, t, col); // Top
    FillRect(x,         y + h - t, w, t, col); // Bottom
    FillRect(x,         y + t,     t, h - t * 2.0f, col); // Left
    FillRect(x + w - t, y + t,     t, h - t * 2.0f, col); // Right
}

inline void Line(float x0, float y0, float x1, float y1, float thk, sa::CRGBA col) {
    if (thk <= 0.05f || col.a == 0) return;
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.1f) return;
    const float nx = (-dy / len) * (thk * 0.5f);
    const float ny = ( dx / len) * (thk * 0.5f);
    const float z   = sa::rw::GetNearScreenZ();
    const float rhw = sa::rw::GetRecipNearClip();
    const uint32_t c = sa::rw::PackColor(col.r, col.g, col.b, col.a);
    sa::rw::RwIm2DVertex v[4] = {
        {x0 + nx, y0 + ny, z, rhw, c, 0.0f, 0.0f},
        {x1 + nx, y1 + ny, z, rhw, c, 0.0f, 0.0f},
        {x0 - nx, y0 - ny, z, rhw, c, 0.0f, 0.0f},
        {x1 - nx, y1 - ny, z, rhw, c, 0.0f, 0.0f}
    };
    sa::rw::Im2DRenderPrimitive(sa::rw::PRIM_TRISTRIP, v, 4);
}

inline void FillArc(float cx, float cy, float rIn, float rOut,
                    float a0, float a1, int segs, sa::CRGBA col)
{
    if (rOut <= rIn + 0.05f || col.a == 0 || segs < 2) return;
    segs = std::clamp(segs, 6, 112);
    const float z   = sa::rw::GetNearScreenZ();
    const float rhw = sa::rw::GetRecipNearClip();
    const uint32_t cSolid = sa::rw::PackColor(col.r, col.g, col.b, col.a);
    const uint32_t cZero  = sa::rw::PackColor(col.r, col.g, col.b, 0);

    // 1.15px sub-pixel alpha-feathered AA fringes (exact same technique as Dear ImGui AA!)
    const float aa = std::min(1.15f, (rOut - rIn) * 0.45f);
    const float rCoreIn  = rIn  + aa * 0.35f;
    const float rCoreOut = rOut - aa * 0.35f;
    const float rAaIn    = std::max(0.5f, rCoreIn  - aa);
    const float rAaOut   = rCoreOut + aa;

    sa::rw::RwIm2DVertex verts[(112 + 1) * 2];
    const float step = (a1 - a0) / static_cast<float>(segs);

    auto emitStrip = [&](float rA, uint32_t cA, float rB, uint32_t cB) {
        for (int i = 0; i <= segs; ++i) {
            const float a    = a0 + step * static_cast<float>(i);
            const float ca   = std::cos(a);
            const float sa_v = std::sin(a);
            verts[i * 2 + 0] = {cx + ca * rB, cy + sa_v * rB, z, rhw, cB, 0.0f, 0.0f};
            verts[i * 2 + 1] = {cx + ca * rA, cy + sa_v * rA, z, rhw, cA, 0.0f, 0.0f};
        }
        sa::rw::Im2DRenderPrimitive(sa::rw::PRIM_TRISTRIP, verts, (segs + 1) * 2);
    };

    // Core solid band
    if (rCoreOut > rCoreIn + 0.05f) {
        emitStrip(rCoreIn, cSolid, rCoreOut, cSolid);
    }
    // Outer smooth alpha-feathered AA fringe
    emitStrip(rCoreOut, cSolid, rAaOut, cZero);
    // Inner smooth alpha-feathered AA fringe
    emitStrip(rAaIn, cZero, rCoreIn, cSolid);
}

inline void CornerBracket(float x, float y, float dirX, float dirY, float len, float thk, sa::CRGBA col) {
    FillRect(dirX > 0.0f ? x : (x - len), dirY > 0.0f ? y : (y - thk), len, thk, col);
    FillRect(dirX > 0.0f ? x : (x - thk), dirY > 0.0f ? y : (y - len), thk, len, col);
}

} // namespace rw2d

// ============================================================================
// RadarDecorFrameRW: Engine-native RenderWare Im2D Square Radar Frame + Vital Bars
// Drawn inside HookedRadarDisc4 BEFORE CRadar::DrawBlips() so N & all edge blips
// ALWAYS render cleanly ON TOP of the radar frame (zero blip overlap!).
// ============================================================================
inline void RadarDecorFrameRW(float rl, float rt, float rw, float rh,
                              float pad, float footH,
                              float hpF, float armF, float brF, bool showBreath,
                              bool showVitalsBar, bool lowHp, uint8_t lowHpPulse,
                              float sy)
{
    const auto& th = Theme();
    rl = std::floor(rl);
    rt = std::floor(rt);
    rw = std::ceil(rw);
    rh = std::ceil(rh);
    const float bThk = std::clamp(th.borderWidthPx, 1.0f, 3.0f);
    const auto  deco = static_cast<modbus::UiDecoration>(th.decorationId);
    const bool  hasDeco     = (deco != modbus::UiDecoration::None);
    const bool  isViceDeco  = (deco == modbus::UiDecoration::ViceNeon80s);
    const bool  isCyberDeco = (deco == modbus::UiDecoration::CyberTech);
    const bool  isNoirDeco  = (deco == modbus::UiDecoration::NoirClassic);

    const sa::CRGBA acc1 = th.accentStrip;
    const sa::CRGBA acc2 = th.accentSecondary;

    if (!hasDeco) {
        // PIXEL-PERFECT Clean Square Radar: bottom tray matches EXACT [rl .. rl+rw] width!
        if (footH > 0.5f) {
            const sa::CRGBA trayCol{th.bgBody.r, th.bgBody.g, th.bgBody.b, static_cast<uint8_t>(std::max<int>(th.bgBody.a, 212))};
            rw2d::FillRect(rl, rt + rh, rw, footH, trayCol);
            rw2d::FillRect(rl, rt + rh, rw, 1.0f, th.divider);
        }
        if (th.showBorders && th.borderSubtle.a > 0) {
            rw2d::StrokeRect(rl - bThk, rt - bThk, rw + bThk * 2.0f, rh + footH + bThk * 2.0f, bThk, th.borderSubtle);
        }
    } else {
        // PIXEL-PERFECT Flush Decorated Square Radar (ZERO top compass cap bar!)
        const float p  = std::floor(std::max(3.0f, pad));
        const float fx = rl - p;
        const float fw = rw + p * 2.0f;
        const float fy = rt - p;
        const float fh = p + rh + (footH > 0.5f ? footH : p);
        const sa::CRGBA bezelCol{th.bgHeader.r, th.bgHeader.g, th.bgHeader.b, static_cast<uint8_t>(std::max<int>(th.bgHeader.a, 224))};

        // 1. Soft outer neon glow halo
        if (isViceDeco || isCyberDeco || th.glassStyle >= 2) {
            rw2d::StrokeRect(fx - 2.0f, fy - 2.0f, fw + 4.0f, fh + 4.0f, bThk + 1.5f,
                             WithAlpha(acc1, isViceDeco ? 0.34f : 0.20f));
        }

        // 2. Slim top, side & bottom bezel strips flush with map
        rw2d::FillRect(fx, fy, fw, p, bezelCol);
        rw2d::FillRect(fx, rt, p, rh, bezelCol);
        rw2d::FillRect(rl + rw, rt, p, rh, bezelCol);
        if (footH <= 0.5f) {
            rw2d::FillRect(fx, rt + rh, fw, p, bezelCol);
        }

        // 3. Top dual-tone accent hairline
        rw2d::FillRectGrad(fx, fy, fw, std::max(1.8f, bThk), acc1, acc2, acc2, acc1);

        // 4. Docked bottom vital tray (exact flush width fw!)
        if (footH > 0.5f) {
            const sa::CRGBA trayT{th.bgBody.r, th.bgBody.g, th.bgBody.b, static_cast<uint8_t>(std::max<int>(th.bgBody.a, 220))};
            const sa::CRGBA trayB{th.bgBodyBottom.r, th.bgBodyBottom.g, th.bgBodyBottom.b, trayT.a};
            rw2d::FillRectGrad(fx, rt + rh, fw, footH, trayT, trayT, trayB, trayB);
            rw2d::FillRectGrad(fx + 1.0f, rt + rh, fw - 2.0f, 1.5f, acc1, acc2, acc2, acc1);
        }

        // 5. Inner hairline rim & outer perimeter
        rw2d::StrokeRect(rl, rt, rw, rh, 1.0f, bezelCol);
        if (th.showBorders) {
            rw2d::FillRect(fx, fy, bThk, fh, acc1);
            rw2d::FillRect(fx + fw - bThk, fy, bThk, fh, acc2);
            rw2d::FillRect(fx, fy + fh - bThk, fw, bThk, isViceDeco ? acc2 : acc1);
        }

        // 6. Signature 4-Corner Brackets
        const float bLen = (isViceDeco || isCyberDeco) ? 14.0f : 11.0f;
        const float cThk = std::max(1.8f, bThk * 1.10f);
        rw2d::CornerBracket(fx - 1.0f,      fy - 1.0f,      +1.0f, +1.0f, bLen, cThk, acc1);
        rw2d::CornerBracket(fx + fw + 1.0f, fy - 1.0f,      -1.0f, +1.0f, bLen, cThk, acc2);
        rw2d::CornerBracket(fx - 1.0f,      fy + fh + 1.0f, +1.0f, -1.0f, bLen, cThk, isNoirDeco ? acc1 : acc2);
        rw2d::CornerBracket(fx + fw + 1.0f, fy + fh + 1.0f, -1.0f, -1.0f, bLen, cThk, acc1);
    }

    // 7. Crisp Square-Radar Vital Bars drawn inside RW pass (zero overhang, under blips!)
    if (showVitalsBar && footH > 0.5f) {
        const float barH    = std::floor(std::clamp(6.0f * sy * 0.52f, 4.5f, 8.0f));
        const float inset   = hasDeco ? 3.0f : 4.0f;
        const float bx      = rl + inset;
        const float innerW  = std::max(24.0f, rw - inset * 2.0f);
        const float by      = std::floor(rt + rh + (footH - barH) * 0.5f);
        const float gap     = 4.0f;
        const float hpSlotW = std::floor((innerW - gap) * 0.50f);
        const float rightW  = innerW - hpSlotW - gap;

        const sa::CRGBA hpBase  = (hasDeco && isViceDeco) ? th.accentStrip : th.textSuccess;
        const sa::CRGBA hpBg    = BlendColor(th.barTrack, hpBase, 0.24f, 185);
        const sa::CRGBA hpFill  = lowHp ? sa::CRGBA{th.textDanger.r, th.textDanger.g, th.textDanger.b, lowHpPulse}
                                        : sa::CRGBA{hpBase.r, hpBase.g, hpBase.b, 248};
        rw2d::FillRect(bx, by, hpSlotW, barH, hpBg);
        if (hpF > 0.005f) {
            rw2d::FillRect(bx, by, hpSlotW * std::clamp(hpF, 0.0f, 1.0f), barH, hpFill);
        }

        const sa::CRGBA armBase = (hasDeco && isViceDeco) ? th.accentSecondary : th.textInfo;
        const sa::CRGBA armBg   = BlendColor(th.barTrack, armBase, 0.24f, 185);
        const sa::CRGBA armFill = {armBase.r, armBase.g, armBase.b, 248};
        const sa::CRGBA brCol   = BlendColor(armBase, th.textSuccess, 0.40f, 248);
        const sa::CRGBA brBg    = BlendColor(th.barTrack, brCol, 0.24f, 185);

        const float rx0 = bx + hpSlotW + gap;
        if (showBreath) {
            const float halfR = std::floor((rightW - gap) * 0.5f);
            rw2d::FillRect(rx0, by, halfR, barH, armBg);
            if (armF > 0.005f) {
                rw2d::FillRect(rx0, by, halfR * std::clamp(armF, 0.0f, 1.0f), barH, armFill);
            }
            const float brX = rx0 + halfR + gap;
            const float brW = std::max(8.0f, (bx + innerW) - brX);
            rw2d::FillRect(brX, by, brW, barH, brBg);
            if (brF > 0.005f) {
                rw2d::FillRect(brX, by, brW * std::clamp(brF, 0.0f, 1.0f), barH, brCol);
            }
        } else {
            rw2d::FillRect(rx0, by, rightW, barH, armBg);
            if (armF > 0.005f) {
                rw2d::FillRect(rx0, by, rightW * std::clamp(armF, 0.0f, 1.0f), barH, armFill);
            }
        }
    }
}

// ============================================================================
// RadarCircleFrameRW: Ultra-Sleek Razor-Thin GTA IV Circular Ring Radar!
// Drawn via RenderWare Im2D inside HookedRadarDisc4 BEFORE CRadar::DrawBlips()
// so the North 'N' icon and ALL edge radar blips sit cleanly ON TOP of the ring!
// ============================================================================
inline void RadarCircleFrameRW(float cx, float cy, float radius,
                               float hpF, float armF, float brF, bool showBreath,
                               bool showVitalsRing, bool lowHp, uint8_t lowHpPulse,
                               float sy)
{
    if (radius < 16.0f) return;
    const auto& th = Theme();

    constexpr float kPi  = 3.14159265358979323846f;
    constexpr float kPi2 = 6.28318530718530717959f;
    const float bThk = std::clamp(th.borderWidthPx, 1.0f, 2.2f);
    const auto  deco = static_cast<modbus::UiDecoration>(th.decorationId);
    const bool  hasDeco     = (deco != modbus::UiDecoration::None);
    const bool  isViceDeco  = (deco == modbus::UiDecoration::ViceNeon80s);
    const bool  isGroveDeco = (deco == modbus::UiDecoration::GroveStripes);
    const bool  isCyberDeco = (deco == modbus::UiDecoration::CyberTech);
    const bool  isNoirDeco  = (deco == modbus::UiDecoration::NoirClassic);

    // Ultra-sleek razor-thin GTA IV ring (3.0..4.2 px — zero chunky tire bloat!)
    const float ringThk  = showVitalsRing ? std::clamp(3.6f * sy * 0.56f, 3.0f, 4.2f) : 0.0f;
    const float innerR   = radius - 0.5f;
    const float trackIn  = innerR + 1.0f;
    const float trackOut = trackIn + ringThk;
    const float rimIn    = showVitalsRing ? (trackOut + 1.0f) : (innerR + 0.5f);
    const float rimOut   = rimIn + (th.showBorders ? std::min(bThk, 1.8f) : 0.9f);

    const sa::CRGBA bezelBg{th.bgHeader.r, th.bgHeader.g, th.bgHeader.b, static_cast<uint8_t>(std::max<int>(th.bgHeader.a, 215))};
    const sa::CRGBA acc1 = th.accentStrip;
    const sa::CRGBA acc2 = th.accentSecondary;

    // 1. Subtle thin outer glow only on Vice / Cyber decoration
    if (hasDeco && (isViceDeco || isCyberDeco)) {
        rw2d::FillArc(cx, cy, rimOut, rimOut + 2.0f, 0.0f, kPi2, 96,
                      WithAlpha(acc1, isViceDeco ? 0.28f : 0.18f));
    }

    // 2. Slim anti-aliased dark bezel ring (also feathers the circular radar mask edge smoothly!)
    rw2d::FillArc(cx, cy, innerR - 1.4f, rimOut + 0.4f, 0.0f, kPi2, 96, bezelBg);

    // 3. Razor-Thin GTA IV Circular Vitals Arcs (Left = Health, Right = Armor / Breath)
    if (showVitalsRing) {
        constexpr float kSep = 0.036f; // Clean hairline divider gap at 12 & 6 o'clock
        const sa::CRGBA hpBase  = (hasDeco && isViceDeco) ? th.accentStrip : th.textSuccess;
        const sa::CRGBA armBase = (hasDeco && isViceDeco) ? th.accentSecondary : th.textInfo;
        const sa::CRGBA brBase  = BlendColor(armBase, th.textSuccess, 0.42f, 245);

        const sa::CRGBA hpTrack  = BlendColor(th.barTrack, hpBase,  0.18f, 155);
        const sa::CRGBA armTrack = BlendColor(th.barTrack, armBase, 0.18f, 155);
        const sa::CRGBA brTrack  = BlendColor(th.barTrack, brBase,  0.18f, 155);

        const sa::CRGBA hpFill = lowHp
            ? sa::CRGBA{th.textDanger.r, th.textDanger.g, th.textDanger.b, lowHpPulse}
            : sa::CRGBA{hpBase.r, hpBase.g, hpBase.b, 248};
        const sa::CRGBA armFill = {armBase.r, armBase.g, armBase.b, 248};

        // Left 180 deg (6 -> 9 -> 12 o'clock) = Health
        const float hpA0 = kPi * 0.5f + kSep;
        const float hpA1 = kPi * 1.5f - kSep;
        rw2d::FillArc(cx, cy, trackIn, trackOut, hpA0, hpA1, 56, hpTrack);
        if (hpF > 0.005f) {
            const float fillEnd = hpA0 + (hpA1 - hpA0) * std::clamp(hpF, 0.0f, 1.0f);
            rw2d::FillArc(cx, cy, trackIn, trackOut, hpA0, fillEnd, 56, hpFill);
        }

        // Right 180 deg (12 -> 3 -> 6 o'clock) = Armor (+ Breath when underwater)
        const float armA0 = -kPi * 0.5f + kSep;
        const float armA1 =  kPi * 0.5f - kSep;
        if (showBreath) {
            const float midA = 0.0f;
            rw2d::FillArc(cx, cy, trackIn, trackOut, armA0, midA - kSep, 28, armTrack);
            if (armF > 0.005f) {
                rw2d::FillArc(cx, cy, trackIn, trackOut, armA0, armA0 + (midA - kSep - armA0) * std::clamp(armF, 0.0f, 1.0f), 28, armFill);
            }
            rw2d::FillArc(cx, cy, trackIn, trackOut, midA + kSep, armA1, 28, brTrack);
            if (brF > 0.005f) {
                rw2d::FillArc(cx, cy, trackIn, trackOut, midA + kSep, (midA + kSep) + (armA1 - (midA + kSep)) * std::clamp(brF, 0.0f, 1.0f), 28, brBase);
            }
        } else {
            rw2d::FillArc(cx, cy, trackIn, trackOut, armA0, armA1, 56, armTrack);
            if (armF > 0.005f) {
                const float fillEnd = armA0 + (armA1 - armA0) * std::clamp(armF, 0.0f, 1.0f);
                rw2d::FillArc(cx, cy, trackIn, trackOut, armA0, fillEnd, 56, armFill);
            }
        }
    }

    // 4. Crisp Anti-Aliased Hairline Outer Perimeter Rim
    if (th.showBorders) {
        if (hasDeco) {
            rw2d::FillArc(cx, cy, rimIn, rimOut,  kPi * 0.5f, kPi * 1.5f, 56, acc1);
            rw2d::FillArc(cx, cy, rimIn, rimOut, -kPi * 0.5f, kPi * 0.5f, 56, acc2);
        } else {
            rw2d::FillArc(cx, cy, rimIn, rimOut, 0.0f, kPi2, 96, th.borderSubtle);
        }
    }

    // 5. Minimal Clean Outer Theme Ornaments (never overlapping the vitals arcs!)
    if (hasDeco) {
        if (isViceDeco || isNoirDeco || isGroveDeco) {
            rw2d::FillArc(cx, cy, rimOut + 1.8f, rimOut + 2.9f,  kPi * 0.78f,  kPi * 1.22f, 28, WithAlpha(acc1, 0.80f));
            rw2d::FillArc(cx, cy, rimOut + 1.8f, rimOut + 2.9f, -kPi * 0.22f,  kPi * 0.22f, 28, WithAlpha(acc2, 0.80f));
        } else if (isCyberDeco) {
            for (int k = 0; k < 8; ++k) {
                const float a0 = static_cast<float>(k) * (kPi * 0.25f) - 0.11f;
                rw2d::FillArc(cx, cy, rimOut + 1.2f, rimOut + 2.6f, a0, a0 + 0.22f, 10, (k & 1) ? acc2 : acc1);
            }
        }
    }
}

// ============================================================================
// ListFilterSortBar: Universal Opt-In Dumb Filter & Sort Toolbar (Rule 1b/1c)
// Symmetric pill controls directly beneath any list header (ListMenu & MenuOptionList).
// ============================================================================
constexpr float kListToolbarH448 = 16.5f;

struct ListToolbarProps {
    bool        showFilter   = false;
    bool        showSort     = false;
    std::string filterLabel;
    std::string filterValue;
    std::string sortLabel;
    std::string sortValue;
    int         hoveredSlot  = -1; // -1 none, 0 filter, 1 sort
    int         focusedSlot  = -1; // -1 none, 0 filter, 1 sort
    bool        filterActive = false;
    bool        sortActive   = false;
};

inline bool HasListToolbar(const ListToolbarProps& p) {
    return p.showFilter || p.showSort;
}

inline int HitTestListFilterSortBar(float x, float y, float w, float h, float padX,
                                    float xScale, float mouseX, float mouseY,
                                    const ListToolbarProps& props, int* outDir = nullptr)
{
    if (outDir) *outDir = 1;
    if (!HasListToolbar(props)) return -1;
    if (mouseY < y || mouseY > y + h) return -1;
    const float innerX = x + padX * 0.70f;
    const float innerW = std::max(20.0f, w - padX * 1.40f);
    if (mouseX < innerX || mouseX > innerX + innerW) return -1;

    auto checkPill = [&](float px, float pw, int slot) -> int {
        if (mouseX < px || mouseX > px + pw) return -1;
        if (outDir) {
            // Clicking near the left arrow region cycles backward (-1), rest cycles forward (+1)
            const float valLeftZone = px + pw * 0.42f;
            const float valMidZone  = px + pw * 0.68f;
            *outDir = (mouseX >= valLeftZone && mouseX < valMidZone) ? -1 : 1;
        }
        return slot;
    };

    if (props.showFilter && props.showSort) {
        const float gap   = 4.0f * xScale;
        const float halfW = (innerW - gap) * 0.5f;
        int hit = checkPill(innerX, halfW, 0);
        if (hit >= 0) return hit;
        return checkPill(innerX + halfW + gap, halfW, 1);
    }
    if (props.showFilter) return checkPill(innerX, innerW, 0);
    return checkPill(innerX, innerW, 1);
}

inline void ListFilterSortBar(float x, float y, float w, float h, float padX,
                              float xScale, float sy, bool focused,
                              const ListToolbarProps& props)
{
    if (!HasListToolbar(props)) return;
    const auto& th = Theme();

    // Subtle bar background + bottom hairline divider
    prim::Rect(x + 0.5f * xScale, y, w - 1.0f * xScale, h,
               WithAlpha(th.bgHeader, focused ? 0.34f : 0.18f));
    prim::Divider(x + 3.0f * xScale, y + h - 0.7f * sy, w - 6.0f * xScale, 0.7f * sy,
                  focused ? WithAlpha(th.divider, 0.75f) : WithAlpha(th.divider, 0.35f));

    const float innerX = x + padX * 0.70f;
    const float innerW = std::max(20.0f, w - padX * 1.40f);
    const float pillY  = y + 2.0f * sy;
    const float pillH  = std::max(8.0f * sy, h - 4.5f * sy);
    const float rnd    = std::min(th.rounding, 3.0f);

    auto drawPill = [&](float px, float pw, const std::string& lbl, const std::string& val,
                        bool isHov, bool isFoc, bool isActive)
    {
        sa::CRGBA bg = isFoc  ? SelectBrowseFill(th)
                     : isHov  ? SelectHoverFill(th)
                     : isActive ? WithAlpha(th.selectFill, 0.42f)
                                : WithAlpha(th.bgInput, 0.78f);
        sa::CRGBA bd = isFoc  ? th.accentStrip
                     : isHov  ? WithAlpha(th.accentStrip, 0.72f)
                     : isActive ? WithAlpha(th.accentStrip, 0.55f)
                                : WithAlpha(th.borderSubtle, 0.48f);
        if (!focused) {
            bg = WithAlpha(bg, 0.50f);
            bd = WithAlpha(bd, 0.38f);
        }
        prim::Panel(px, pillY, pw, pillH, bg, bd, 0.65f * xScale, 0.65f * sy, rnd);

        const float inPad = 4.5f * xScale;
        sa::CRGBA lblCol  = focused ? th.textCol : DimInactiveColor(th.textCol, th);
        sa::CRGBA valCol  = !focused ? DimInactiveColor(th.textNormal, th)
                          : (isFoc || isHov || isActive) ? th.textSelected : th.textNormal;
        sa::CRGBA arrCol  = !focused ? DimInactiveColor(th.textCol, th)
                          : (isFoc || isHov) ? th.accentStrip : WithAlpha(th.textCol, 0.72f);

        const float lblMaxW = pw * 0.34f;
        const float arrW    = 7.0f * xScale;
        const float rightX  = px + pw - inPad;
        const float valMaxW = std::max(18.0f * xScale, pw - lblMaxW - inPad * 2.0f - arrW * 2.0f);

        if (!lbl.empty()) {
            prim::LabelInBox(px + inPad, pillY, pillH, lblMaxW, lbl.c_str(),
                             1, 0.48f, 10.5f, 15.5f, 1, lblCol);
        }
        const float valPx = std::clamp(pillH * 0.50f, 10.5f, 16.0f);
        auto* imApi = modbus::GetImGui();
        const float rawVW = (imApi && imApi->measureTextWidth)
            ? imApi->measureTextWidth(val.c_str(), static_cast<uint8_t>((isFoc || isActive) ? 1 : 0), valPx)
            : (static_cast<float>(val.size()) * valPx * 0.52f);
        const float vw = std::min(valMaxW, rawVW);

        prim::LabelInBox(rightX, pillY, pillH, arrW, "\xE2\x80\xBA", 2, 0.58f, 11.5f, 17.5f, 2, arrCol);
        prim::LabelInBox(rightX - arrW, pillY, pillH, valMaxW, val.c_str(),
                         (isFoc || isActive) ? 2 : 1, 0.50f, 10.5f, 16.0f, 2, valCol);
        prim::LabelInBox(rightX - arrW - vw - 2.5f * xScale, pillY, pillH, arrW,
                         "\xE2\x80\xB9", 2, 0.58f, 11.5f, 17.5f, 2, arrCol);
    };

    if (props.showFilter && props.showSort) {
        const float gap   = 4.0f * xScale;
        const float halfW = (innerW - gap) * 0.5f;
        drawPill(innerX, halfW, props.filterLabel, props.filterValue,
                 props.hoveredSlot == 0, props.focusedSlot == 0, props.filterActive);
        drawPill(innerX + halfW + gap, halfW, props.sortLabel, props.sortValue,
                 props.hoveredSlot == 1, props.focusedSlot == 1, props.sortActive);
    } else if (props.showFilter) {
        drawPill(innerX, innerW, props.filterLabel, props.filterValue,
                 props.hoveredSlot == 0, props.focusedSlot == 0, props.filterActive);
    } else if (props.showSort) {
        drawPill(innerX, innerW, props.sortLabel, props.sortValue,
                 props.hoveredSlot == 1, props.focusedSlot == 1, props.sortActive);
    }
}

} // namespace widget

// ============================================================================
// UNIVERSAL OPT-IN LIST FILTER & SORT ENGINE (100% Domain-Agnostic, Lambda-Driven)
// Any list in any mod plugs in filter predicates & sort comparators via lambdas
// and feeds BuildToolbarProps() directly to ListMenu or MenuOptionList!
// ============================================================================
template <typename T>
class ListQuery {
public:
    struct FilterPreset {
        std::string                   rusLabel;
        std::string                   engLabel;
        std::function<bool(const T&)> predicate;
    };
    struct SortPreset {
        std::string                             rusLabel;
        std::string                             engLabel;
        std::function<bool(const T&, const T&)> comparator;
    };

    ListQuery& Clear() {
        m_filters.clear();
        m_sorts.clear();
        m_filterIdx = 0;
        m_sortIdx   = 0;
        return *this;
    }

    ListQuery& AddFilter(const std::string& rusLabel, const std::string& engLabel,
                         std::function<bool(const T&)> predicate) {
        m_filters.push_back({rusLabel, engLabel, std::move(predicate)});
        return *this;
    }

    ListQuery& AddSort(const std::string& rusLabel, const std::string& engLabel,
                       std::function<bool(const T&, const T&)> comparator) {
        m_sorts.push_back({rusLabel, engLabel, std::move(comparator)});
        return *this;
    }

    ListQuery& SetFilterIndex(int idx) {
        const int n = static_cast<int>(m_filters.size());
        if (n > 0) m_filterIdx = ((idx % n) + n) % n;
        else m_filterIdx = 0;
        return *this;
    }

    ListQuery& SetSortIndex(int idx) {
        const int n = static_cast<int>(m_sorts.size());
        if (n > 0) m_sortIdx = ((idx % n) + n) % n;
        else m_sortIdx = 0;
        return *this;
    }

    bool CycleFilter(int dir = 1) {
        if (m_filters.size() <= 1) return false;
        SetFilterIndex(m_filterIdx + dir);
        return true;
    }

    bool CycleSort(int dir = 1) {
        if (m_sorts.size() <= 1) return false;
        SetSortIndex(m_sortIdx + dir);
        return true;
    }

    int  GetFilterIndex() const { return m_filterIdx; }
    int  GetSortIndex()   const { return m_sortIdx; }
    int  GetFilterCount() const { return static_cast<int>(m_filters.size()); }
    int  GetSortCount()   const { return static_cast<int>(m_sorts.size()); }
    bool HasFilters()     const { return !m_filters.empty(); }
    bool HasSorts()       const { return !m_sorts.empty(); }

    std::string GetFilterLabel() const {
        if (m_filters.empty()) return "";
        const auto& f = m_filters[static_cast<size_t>(m_filterIdx)];
        return Loc(f.rusLabel.c_str(), f.engLabel.c_str());
    }

    std::string GetSortLabel() const {
        if (m_sorts.empty()) return "";
        const auto& s = m_sorts[static_cast<size_t>(m_sortIdx)];
        return Loc(s.rusLabel.c_str(), s.engLabel.c_str());
    }

    widget::ListToolbarProps BuildToolbarProps(int hoveredSlot = -1, int focusedSlot = -1) const {
        widget::ListToolbarProps p{};
        p.showFilter   = !m_filters.empty();
        p.showSort     = !m_sorts.empty();
        p.filterLabel  = Loc("Фильтр", "Filter");
        p.filterValue  = GetFilterLabel();
        p.sortLabel    = Loc("Сорт.", "Sort");
        p.sortValue    = GetSortLabel();
        p.hoveredSlot  = hoveredSlot;
        p.focusedSlot  = focusedSlot;
        p.filterActive = (m_filterIdx > 0);
        p.sortActive   = (m_sortIdx > 0);
        return p;
    }

    void Apply(const std::vector<T>& source, std::vector<int>& outIndices) const {
        outIndices.clear();
        outIndices.reserve(source.size());
        const bool hasPred = (!m_filters.empty() && static_cast<bool>(m_filters[static_cast<size_t>(m_filterIdx)].predicate));
        for (int i = 0; i < static_cast<int>(source.size()); ++i) {
            if (!hasPred || m_filters[static_cast<size_t>(m_filterIdx)].predicate(source[static_cast<size_t>(i)])) {
                outIndices.push_back(i);
            }
        }
        if (!m_sorts.empty() && static_cast<bool>(m_sorts[static_cast<size_t>(m_sortIdx)].comparator)) {
            const auto& cmp = m_sorts[static_cast<size_t>(m_sortIdx)].comparator;
            std::stable_sort(outIndices.begin(), outIndices.end(), [&](int a, int b) {
                return cmp(source[static_cast<size_t>(a)], source[static_cast<size_t>(b)]);
            });
        }
    }

private:
    std::vector<FilterPreset> m_filters;
    std::vector<SortPreset>   m_sorts;
    int                       m_filterIdx = 0;
    int                       m_sortIdx   = 0;
};

// ============================================================================
// TIER 2 — COMPOSITE CONTAINER 1: ListMenu (Built 100% from Tier 1 + Tier 1.5)
// ============================================================================
struct MenuRow {
    std::string        leftGame;
    std::string        rightGame;
    bool               enabled    = true;
    sa::CRGBA          rightColor = {204, 204, 208, 255};
    int                userId     = 0;
    bool               muted      = false; // Renders row in muted gray while staying selectable/clickable
    modbus::VectorIcon leftIcon   = modbus::VectorIcon::None;
};

enum class MenuSignalType : uint8_t {
    None = 0,
    HoverChanged,
    Activated,
    Back
};

struct MenuEvent {
    MenuSignalType type   = MenuSignalType::None;
    int            index  = -1;
    int            userId = 0;
};

class ListMenu : public InteractiveControl {
public:
    ListMenu() : InteractiveControl(CAP_LIST) {}
    ListMenu& Clear() { m_rows.clear(); return *this; }
    ListMenu& SetTitle(const std::string& gameText) { m_title = gameText; return *this; }
    ListMenu& SetColumns(const std::string& leftGame, const std::string& rightGame) {
        m_colLeft = leftGame; m_colRight = rightGame; return *this;
    }
    ListMenu& SetFooter(const std::string& gameText) { m_footer = gameText; return *this; }
    ListMenu& SetPosition(float x640, float y448, float w640 = 0.0f) {
        m_x640 = x640; m_y448 = y448; m_w640 = w640; return *this;
    }
    ListMenu& SetMaxVisible(int n) { m_maxVisible = std::max(1, n); return *this; }
    ListMenu& SetSelected(int idx) { m_selected = std::max(0, idx); return *this; }
    ListMenu& SetFocused(bool focused) { m_focused = focused; return *this; }
    ListMenu& SetCommitted(int idx) { m_committed = idx; return *this; }
    ListMenu& SetAccent(sa::CRGBA col) { m_accent = col; m_useCustomAccent = true; return *this; }
    ListMenu& SetFilterSortToolbar(const widget::ListToolbarProps& props) { m_toolbar = props; return *this; }

    ListMenu& AddItem(const std::string& leftGame, const std::string& rightGame = "",
                      sa::CRGBA rightCol = Theme().textNormal, bool enabled = true, int userId = 0,
                      bool muted = false, modbus::VectorIcon leftIcon = modbus::VectorIcon::None)
    {
        m_rows.push_back({leftGame, rightGame, enabled, rightCol, userId, muted, leftIcon});
        return *this;
    }

    int HitTestToolbar(float mouseX, float mouseY, int* outDir = nullptr) const {
        if (!widget::HasListToolbar(m_toolbar)) return -1;
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return -1;
        const auto& th = Theme();
        const float w640 = (m_w640 > 1.0f) ? std::clamp(m_w640, 130.0f, 236.0f) : th.menuDefaultW;
        const float pw   = w640 * xScale;
        const int visible = std::min(static_cast<int>(m_rows.size()), m_maxVisible);
        const float headerH = th.menuHeaderH * sy;
        const float tbH     = widget::kListToolbarH448 * sy;
        const float colBarH = (m_colLeft.empty() && m_colRight.empty()) ? 0.0f : (th.menuColBarH * sy);
        const float bodyH   = headerH + tbH + colBarH + (visible * th.menuRowH * sy) + th.menuPadBot * sy;
        const float footH   = m_footer.empty() ? 0.0f : (th.menuFooterH * sy + 3.0f * sy);
        const float marginX = th.screenMarginX * xScale;
        const float marginY = th.screenMarginY * sy;
        const float px = std::clamp(m_x640 * xScale, marginX, std::max(marginX, sw - pw - marginX));
        const float py = std::clamp(m_y448 * sy,     marginY, std::max(marginY, sh - (bodyH + footH) - marginY));
        return widget::HitTestListFilterSortBar(px, py + headerH, pw, tbH, th.menuPadX * xScale,
                                                xScale, mouseX, mouseY, m_toolbar, outDir);
    }

    int GetSelected() const {
        const int n = static_cast<int>(m_rows.size());
        return (n > 0) ? std::clamp(m_selected, 0, n - 1) : 0;
    }
    int GetCount() const    { return static_cast<int>(m_rows.size()); }

    MenuEvent Update(bool allowBack = true) {
        ClampSelection();
        const int n = static_cast<int>(m_rows.size());
        auto in = PollControlInput(true);
        if (n > 0) {
            if (ListInput().ApplyToCursor(m_selected, n, in)) {
                return {MenuSignalType::HoverChanged, m_selected, m_rows[m_selected].userId};
            }
            if (in.accept) {
                return {MenuSignalType::Activated, m_selected, m_rows[m_selected].userId};
            }
        }
        if (allowBack && in.back) {
            return {MenuSignalType::Back, m_selected, (n > 0) ? m_rows[m_selected].userId : 0};
        }
        return {};
    }

    void Render() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        const auto& th = Theme();
        const float w640 = (m_w640 > 1.0f) ? std::clamp(m_w640, 130.0f, 236.0f) : th.menuDefaultW;
        const float pw   = w640 * xScale;

        const int totalRows = static_cast<int>(m_rows.size());
        const int selIdx    = (totalRows > 0) ? std::clamp(m_selected, 0, totalRows - 1) : 0;
        const int visible   = std::min(totalRows, m_maxVisible);

        const float headerH = th.menuHeaderH * sy;
        const float tbH     = widget::HasListToolbar(m_toolbar) ? (widget::kListToolbarH448 * sy) : 0.0f;
        const float colBarH = (m_colLeft.empty() && m_colRight.empty()) ? 0.0f : (th.menuColBarH * sy);
        const float rowH    = th.menuRowH    * sy;
        const float padX    = th.menuPadX    * xScale;
        const float padBot  = th.menuPadBot  * sy;
        const float bodyH   = headerH + tbH + colBarH + (visible * rowH) + padBot;
        const float footH   = m_footer.empty() ? 0.0f : (th.menuFooterH * sy + 3.0f * sy);

        const float marginX = th.screenMarginX * xScale;
        const float marginY = th.screenMarginY * sy;
        const float px = std::clamp(m_x640 * xScale, marginX, std::max(marginX, sw - pw - marginX));
        const float py = std::clamp(m_y448 * sy,     marginY, std::max(marginY, sh - (bodyH + footH) - marginY));

        static SmoothScrollState s_listScroll{};
        const float visScroll = (totalRows > visible)
            ? s_listScroll.UpdateEdgeScroll(selIdx, totalRows, visible, px, py)
            : 0.0f;

        prim::SetLayer(modbus::UiLayer::CustomMenu);
        prim::RegisterInteractiveRect(px, py, pw, bodyH + footH);
        prim::RequestCursor(true);

        // 1. Framed Body Panel (Modern GTA SA subtle light border, rounded ImGui surface!)
        const sa::CRGBA effBorder  = m_focused ? th.borderSubtle : WithAlpha(th.borderSubtle, 0.38f);
        const sa::CRGBA effHdrBg   = m_focused ? th.bgHeader     : BlendColor(th.bgBody, th.bgHeader, 0.45f, th.bgHeader.a);
        const sa::CRGBA effHdrTxt  = m_focused ? th.textTitle    : DimInactiveColor(th.textTitle, th);
        const sa::CRGBA effColTxt  = m_focused ? th.textCol      : DimInactiveColor(th.textCol, th);
        prim::FramedPanel bodyFrame(px, py, pw, bodyH, th.bgBody, effBorder,
                                    th.borderThickness * xScale, th.borderThickness * sy);

        VStack stack({px, py, pw, bodyH}, 0.0f);

        // 2. Header
        std::string countBadge;
        if (totalRows > visible) {
            char buf[24];
            std::snprintf(buf, sizeof(buf), "%d/%d", selIdx + 1, totalRows);
            countBadge = buf;
        }
        RectBox hdrBox = stack.Next(headerH);
        widget::Header(hdrBox.x, hdrBox.y, hdrBox.w, hdrBox.h, padX, m_title, countBadge,
                       th.fontTitleX * xScale, th.fontTitleY * sy,
                       th.fontColX * xScale, th.fontColY * sy,
                       xScale, sy, effHdrBg, th.divider, effHdrTxt, effColTxt,
                       colBarH <= 0.0f && tbH <= 0.0f, 0.22f);

        // 2b. Optional Filter & Sort toolbar
        if (tbH > 0.0f) {
            RectBox tbBox = stack.Next(tbH);
            widget::ListFilterSortBar(tbBox.x, tbBox.y, tbBox.w, tbBox.h, padX, xScale, sy, m_focused, m_toolbar);
        }

        // 3. Column labels + Divider
        if (colBarH > 0.0f) {
            RectBox colBox = stack.Next(colBarH);
            const float colY      = colBox.y + 1.5f * sy;
            const float colRightW = m_colRight.empty() ? 0.0f : (pw * 0.36f);
            prim::Label(colBox.x + padX, colY, pw - padX * 2.0f - colRightW, m_colLeft.c_str(),
                        1, th.fontColX * xScale, th.fontColY * sy, 1, effColTxt);
            if (!m_colRight.empty()) {
                prim::Label(colBox.x + pw - padX, colY, colRightW, m_colRight.c_str(),
                            1, th.fontColX * xScale, th.fontColY * sy, 2, effColTxt);
            }
            prim::Divider(colBox.x + 3.0f * xScale, colBox.y + colBox.h - 0.8f * sy,
                          pw - 6.0f * xScale, 0.8f * sy, th.divider);
        }

        // 4. Rows (Silky 1-row smooth scrolling + clean single-column hover tracking, zero stale row-0 highlight!)
        float mx = -10000.0f, my = -10000.0f;
        auto* api = modbus::GetImGui();
        if (api) {
            api->getMouseState(&mx, &my, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        }
        const float rowsStartY = py + headerH + tbH + colBarH;
        const float viewportH  = static_cast<float>(visible) * rowH;
        const bool  needsSb    = (totalRows > visible);
        const float rowContentW = pw - (needsSb ? 4.5f * xScale : 0.0f);

        const bool allowMouseHover = m_focused && !modbus::IsGamepadPromptMode();
        int hovIdx = -1;
        if (allowMouseHover && mx >= px && mx <= px + rowContentW &&
            my >= rowsStartY && my < rowsStartY + viewportH)
        {
            int cand = static_cast<int>(std::floor((my - rowsStartY) / std::max(1.0f, rowH) + visScroll));
            if (cand >= 0 && cand < totalRows && m_rows[cand].enabled) {
                hovIdx = cand;
            }
        }

        // Active selection highlight ALWAYS tracks the true cursor (`selIdx`)!
        // Mouse hover draws a distinct subtle hover tint on non-selected rows so 1-click & 2-step 3D preview shops
        // never suffer from "ghost selection" where a hovered row looks selected before clicking!
        const int  activeFocusIdx = selIdx;
        const bool focusIsBright  = (m_committed < 0) || (activeFocusIdx == m_committed);
        const sa::CRGBA browseFill = m_useCustomAccent ? WithAlpha(m_accent, 0.55f) : SelectBrowseFill(th);
        const sa::CRGBA brightFill = m_useCustomAccent ? m_accent : SelectActiveFill(th);
        const sa::CRGBA selFill    = focusIsBright ? brightFill : browseFill;
        const sa::CRGBA stripCol   = focusIsBright ? th.accentStrip : WithAlpha(th.accentStrip, 0.72f);

        prim::PushClipRect(px, rowsStartY, pw, viewportH);

        // Snappy vertical selection highlight locked to `visScroll` (never lags behind highlighted text on rapid key taps!)
        if (m_focused && totalRows > 0 && (!m_useCustomAccent || m_accent.a > 0)) {
            static uint32_t s_lastGlideMs  = 0;
            static float    s_glideY       = -1000.0f;
            static float    s_lastListX    = -1000.0f;
            static int      s_lastRowCount = -1;
            const uint32_t nowMs   = GetTickCount();
            const float targetY    = rowsStartY + (static_cast<float>(activeFocusIdx) - visScroll) * rowH;
            if (s_lastGlideMs == 0 || (nowMs - s_lastGlideMs) > 220u ||
                std::fabs(px - s_lastListX) > 4.0f || totalRows != s_lastRowCount ||
                std::fabs(targetY - s_glideY) > rowH * 2.1f)
            {
                s_glideY = targetY;
            } else {
                const float dt = std::clamp(static_cast<float>(nowMs - s_lastGlideMs) * 0.001f, 0.001f, 0.05f);
                const float k  = 1.0f - std::exp(-dt * 52.0f);
                s_glideY += (targetY - s_glideY) * k;
                if (std::fabs(targetY - s_glideY) < 0.35f) s_glideY = targetY;
            }
            s_lastGlideMs  = nowMs;
            s_lastListX    = px;
            s_lastRowCount = totalRows;

            const float padInner = 1.6f * xScale;
            prim::Rect(px + padInner, s_glideY + 0.35f * sy, rowContentW - padInner * 2.0f, rowH - 0.70f * sy, selFill, std::min(th.rounding, 3.0f));
            prim::AccentStrip(px + padInner, s_glideY + 1.0f * sy, (focusIsBright ? 2.4f : 1.8f) * xScale, rowH - 2.0f * sy, stripCol);
        }

        const sa::CRGBA browseTxt = BlendColor(th.textNormal, th.textSelected, 0.58f, 255);
        const sa::CRGBA hoverTxt  = BlendColor(th.textNormal, th.textSelected, 0.30f, 255);
        const int firstDraw = std::max(0, static_cast<int>(std::floor(visScroll)));
        const int lastDraw  = std::min(totalRows - 1, static_cast<int>(std::ceil(visScroll)) + visible);

        for (int idx = firstDraw; idx <= lastDraw; ++idx) {
            const auto& r = m_rows[idx];
            const float ry = rowsStartY + (static_cast<float>(idx) - visScroll) * rowH;
            if (ry + rowH <= rowsStartY || ry >= rowsStartY + viewportH) continue;

            if (m_focused && api && api->registerRowRect) {
                const float clipTop = std::max(ry, rowsStartY);
                const float clipBot = std::min(ry + rowH, rowsStartY + viewportH);
                if (clipBot > clipTop + 1.0f) {
                    api->registerRowRect(idx, px, clipTop, rowContentW, clipBot - clipTop);
                }
            }
            const bool isCommitted = (idx == m_committed);
            const bool isActive    = m_focused && (idx == activeFocusIdx);
            const bool isBright    = isCommitted || (isActive && m_committed < 0);
            const bool isHovered   = allowMouseHover && (idx == hovIdx) && !isActive && !isCommitted;

            if (isCommitted && !m_focused) {
                const float padInner = 1.6f * xScale;
                prim::Rect(px + padInner, ry + 0.35f * sy, rowContentW - padInner * 2.0f, rowH - 0.70f * sy,
                           brightFill, std::min(th.rounding, 3.0f));
                prim::AccentStrip(px + padInner, ry + 1.0f * sy, 2.4f * xScale, rowH - 2.0f * sy, th.accentStrip);
            } else if (isHovered) {
                const float padInner = 1.6f * xScale;
                prim::Rect(px + padInner, ry + 0.35f * sy, rowContentW - padInner * 2.0f, rowH - 0.70f * sy,
                           SelectHoverFill(th), std::min(th.rounding, 3.0f));
            }

            const bool isDefaultRight = (r.rightColor.r == 204 && r.rightColor.g == 204 && r.rightColor.b == 208);
            const sa::CRGBA mutedBase = th.textDisabled;
            const sa::CRGBA mutedSel  = BlendColor(th.textDisabled, th.textNormal, 0.45f, 255);
            sa::CRGBA leftCol  = r.muted ? (isBright || isActive ? mutedSel : (m_focused ? mutedBase : DimInactiveColor(mutedBase, th)))
                               : (isBright ? th.textSelected
                               : (isActive ? browseTxt
                               : (isHovered ? hoverTxt
                               : (m_focused ? th.textNormal : DimInactiveColor(th.textNormal, th)))));
            sa::CRGBA rightBase = isDefaultRight
                                ? (isBright ? th.textSelected : (isActive ? browseTxt : (isHovered ? hoverTxt : th.textNormal)))
                                : r.rightColor;
            sa::CRGBA effRight  = (m_focused || isCommitted) ? rightBase : DimInactiveColor(rightBase, th);
            widget::Row(px, ry, rowContentW, rowH, padX,
                        r.leftGame, r.rightGame, false, r.enabled,
                        th.fontRowX * xScale, th.fontRowY * sy, xScale, sy,
                        SelectHoverFill(th),
                        leftCol,
                        effRight,
                        browseTxt, th.textDisabled,
                        r.leftIcon);
        }

        prim::PopClipRect();

        // Subtle vertical scrollbar when rows exceed visible capacity
        if (needsSb) {
            const float sbW     = 2.0f * xScale;
            const float sbX     = px + pw - sbW - 2.0f * xScale;
            const float sbY     = rowsStartY + 1.5f * sy;
            const float sbH     = std::max(14.0f * sy, viewportH - 3.0f * sy);
            const float visFrac = static_cast<float>(visible) / static_cast<float>(totalRows);
            const float thumbH  = std::max(10.0f * sy, sbH * visFrac);
            const float maxScr  = static_cast<float>(std::max(1, totalRows - visible));
            const float posFrac = std::clamp(visScroll / maxScr, 0.0f, 1.0f);
            const float thumbY  = sbY + (sbH - thumbH) * posFrac;
            prim::Rect(sbX, sbY, sbW, sbH, th.barTrack);
            prim::Rect(sbX, thumbY, sbW, thumbH, th.borderSubtle);
        }

        // 5. Framed Concise Footer
        if (!m_footer.empty()) {
            widget::Footer(px, py + bodyH + 3.0f * sy, pw, th.menuFooterH * sy, padX,
                           m_footer, th.fontFooterX * xScale, th.fontFooterY * sy,
                           xScale, sy, th.bgFooter, th.textFooter, th.borderSubtle);
        }
    }

private:
    void ClampSelection() {
        int n = static_cast<int>(m_rows.size());
        if (n <= 0) m_selected = 0;
        else m_selected = std::clamp(m_selected, 0, n - 1);
    }

    std::string          m_title;
    std::string          m_colLeft;
    std::string          m_colRight;
    std::string          m_footer;
    std::vector<MenuRow> m_rows;
    int                  m_selected        = 0;
    int                  m_committed       = -1;
    bool                 m_focused         = true;
    int                  m_maxVisible      = 11;
    float                m_x640            = 20.0f;
    float                m_y448            = 68.0f;
    float                m_w640            = 0.0f;
    sa::CRGBA                m_accent          = {225, 225, 230, 58};
    bool                     m_useCustomAccent = false;
    widget::ListToolbarProps m_toolbar{};
};

// ============================================================================
// TIER 2 — COMPOSITE CONTAINER 2: Generic Reusable Grid + ColorGrid (Rule 1b)
// ============================================================================
struct GridCell {
    std::string labelGame;
    std::string badgeGame;
    bool        useSwatch = false;
    sa::CRGBA   swatchCol = {0, 0, 0, 0};
    void*       iconTex   = nullptr;
    bool        enabled   = true;
    int         userId    = 0;
};

class Grid : public InteractiveControl {
public:
    Grid() : InteractiveControl(CAP_GRID) {}
    Grid& Clear() { m_cells.clear(); return *this; }
    Grid& SetTitle(const std::string& titleGame, const std::string& badgeGame = "") {
        m_title = titleGame; m_badge = badgeGame; return *this;
    }
    Grid& SetFooter(const std::string& footerGame) { m_footer = footerGame; return *this; }
    Grid& SetLayout(int cols, int rows, float cellW640 = 42.0f, float cellH448 = 24.0f) {
        m_cols   = std::clamp(cols, 1, 8);
        m_rows   = std::clamp(rows, 1, 8);
        m_cellW  = std::max(12.0f, cellW640);
        m_cellH  = std::max(12.0f, cellH448);
        return *this;
    }
    Grid& SetPosition(float x640, float y448) { m_x640 = x640; m_y448 = y448; return *this; }
    Grid& SetSelected(int idx) { m_selected = std::max(0, idx); return *this; }
    Grid& AddCell(const GridCell& cell) { m_cells.push_back(cell); return *this; }

    int GetSelected() const {
        const int n = static_cast<int>(m_cells.size());
        return (n > 0) ? std::clamp(m_selected, 0, n - 1) : 0;
    }
    int GetCount() const    { return static_cast<int>(m_cells.size()); }

    MenuEvent Update(bool allowBack = true) {
        ClampSelection();
        const int total = static_cast<int>(m_cells.size());
        auto in = PollControlInput(true);
        if (total > 0) {
            int next = m_selected;
            if (in.left)       next = (m_selected - 1 + total) % total;
            else if (in.right) next = (m_selected + 1) % total;
            else if (in.up)    next = (m_selected - m_cols + total) % total;
            else if (in.down)  next = (m_selected + m_cols) % total;
            if (next != m_selected) {
                m_selected = next;
                return {MenuSignalType::HoverChanged, m_selected, m_cells[m_selected].userId};
            }
            if (in.accept) {
                return {MenuSignalType::Activated, m_selected, m_cells[m_selected].userId};
            }
        }
        if (allowBack && in.back) {
            return {MenuSignalType::Back, m_selected, (total > 0) ? m_cells[m_selected].userId : 0};
        }
        return {};
    }

    void Render() const {
        if (m_cells.empty()) return;
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        const auto& th   = Theme();
        const float padX = th.menuPadX * xScale;
        const float cw   = m_cellW * xScale;
        const float ch   = m_cellH * sy;
        const float gapX = 3.0f * xScale;
        const float gapY = 3.0f * sy;
        const float hdrH = th.menuHeaderH * sy;
        const float gridW = m_cols * cw + (m_cols - 1) * gapX;
        const float gridH = m_rows * ch + (m_rows - 1) * gapY;
        const float pw    = std::max(148.0f * xScale, gridW + padX * 2.0f);
        const float bodyH = hdrH + gridH + 10.0f * sy;
        const float footH = m_footer.empty() ? 0.0f : (th.menuFooterH * sy + 3.0f * sy);

        const float marginX = th.screenMarginX * xScale;
        const float marginY = th.screenMarginY * sy;
        const float px = std::clamp(m_x640 * xScale, marginX, std::max(marginX, sw - pw - marginX));
        const float py = std::clamp(m_y448 * sy,     marginY, std::max(marginY, sh - (bodyH + footH) - marginY));

        prim::SetLayer(modbus::UiLayer::CustomMenu);
        prim::RegisterInteractiveRect(px, py, pw, bodyH + footH);
        prim::RequestCursor(true);

        prim::FramedPanel bodyFrame(px, py, pw, bodyH, th.bgBody, th.borderSubtle,
                                    th.borderThickness * xScale, th.borderThickness * sy);

        const int total  = static_cast<int>(m_cells.size());
        const int selIdx = std::clamp(m_selected, 0, total - 1);

        std::string badge = m_badge;
        if (badge.empty()) {
            char idxBuf[24];
            std::snprintf(idxBuf, sizeof(idxBuf), "#%d", selIdx + 1);
            badge = idxBuf;
        }
        widget::Header(px, py, pw, hdrH, padX, m_title, badge,
                       th.fontTitleX * xScale, th.fontTitleY * sy,
                       th.fontColX * xScale, th.fontColY * sy,
                       xScale, sy, th.bgHeader, th.divider, th.textTitle, th.textCol, true, 0.25f);

        const float gx0 = px + (pw - gridW) * 0.5f;
        const float gy0 = py + hdrH + 5.0f * sy;
        for (int r = 0; r < m_rows; ++r) {
            for (int c = 0; c < m_cols; ++c) {
                int idx = r * m_cols + c;
                if (idx >= total) break;
                const auto& cell = m_cells[idx];
                const float cx = gx0 + c * (cw + gapX);
                const float cy = gy0 + r * (ch + gapY);
                const bool sel = (idx == selIdx);

                if (cell.useSwatch) {
                    widget::Swatch(cx, cy, cw, ch, cell.swatchCol, sel, xScale, sy);
                } else {
                    widget::Button({cx, cy, cw, ch}, cell.labelGame, sel, cell.enabled, xScale, sy);
                    if (cell.iconTex) {
                        const float h = std::min(cw, ch) * 0.34f;
                        prim::Icon(cell.iconTex, cx + cw * 0.5f, cy + ch * 0.5f, h, h,
                                   sel ? th.textSelected : th.textNormal);
                    }
                    if (!cell.badgeGame.empty()) {
                        // Absolute corner badge pinned inside the cell container!
                        RectBox bBox = ResolveChildRect({cx, cy, cw, ch}, cy, 8.5f * sy,
                                                        {PositionMode::Absolute, cw - 18.0f * xScale, 1.0f * sy, 17.0f * xScale, 8.5f * sy});
                        widget::Badge(bBox, cell.badgeGame, xScale, sy, th.bgHeader, th.borderSubtle, th.textCol);
                    }
                }
            }
        }

        if (!m_footer.empty()) {
            widget::Footer(px, py + bodyH + 3.0f * sy, pw, th.menuFooterH * sy, padX,
                           m_footer, th.fontFooterX * xScale, th.fontFooterY * sy,
                           xScale, sy, th.bgFooter, th.textFooter, th.borderSubtle);
        }
    }

private:
    void ClampSelection() {
        int n = static_cast<int>(m_cells.size());
        if (n <= 0) m_selected = 0;
        else m_selected = std::clamp(m_selected, 0, n - 1);
    }

    std::string           m_title;
    std::string           m_badge;
    std::string           m_footer;
    std::vector<GridCell> m_cells;
    int                   m_cols     = 4;
    int                   m_rows     = 4;
    float                 m_cellW    = 42.0f;
    float                 m_cellH    = 24.0f;
    int                   m_selected = 0;
    float                 m_x640     = 24.0f;
    float                 m_y448     = 72.0f;
};

// ColorGrid: Swatch specialization built strictly on top of Tier 2 ui::Grid!
class ColorGrid : public InteractiveControl {
public:
    ColorGrid() : InteractiveControl(CAP_GRID) {}
    ColorGrid& SetTitle(const std::string& titleGame) { m_grid.SetTitle(titleGame); return *this; }
    ColorGrid& SetFooter(const std::string& footerGame) { m_grid.SetFooter(footerGame); return *this; }
    ColorGrid& SetGrid(int cols, int rows, int selectedIdx) {
        m_grid.SetLayout(cols, rows, 17.0f, 15.0f).SetSelected(selectedIdx);
        return *this;
    }
    ColorGrid& SetColors(const sa::CRGBA* colors, int count) {
        m_grid.Clear();
        for (int i = 0; i < std::max(0, count); ++i) {
            GridCell c{};
            c.useSwatch = true;
            c.swatchCol = colors[i];
            c.userId    = i;
            m_grid.AddCell(c);
        }
        return *this;
    }
    ColorGrid& SetPosition(float x640, float y448) { m_grid.SetPosition(x640, y448); return *this; }
    void Render() const { m_grid.Render(); }

private:
    Grid m_grid;
};

// ============================================================================
// TIER 2 — COMPOSITE CONTAINER 3: StatsCard (Built 100% from Tier 1 + Tier 1.5)
// ============================================================================
struct StatBarRow {
    std::string labelGame;
    int         curVal      = 0;
    int         prevVal     = 0;
    int         maxScale    = 100;
    std::string unitGame;
    int         pristineVal = -1;
    int         bonusVal    = 0;
    int         bonusPct    = 0;
};

class StatsCard {
public:
    StatsCard& Clear() { m_rows.clear(); m_note.clear(); return *this; }
    StatsCard& SetTitle(const std::string& titleGame, const std::string& subtitleGame = "") {
        m_title = titleGame; m_subtitle = subtitleGame; return *this;
    }
    StatsCard& SetNote(const std::string& noteGame) { m_note = noteGame; return *this; }
    StatsCard& SetAnchor(bool bottomRight, float w640 = 0.0f, float rightMargin640 = 16.0f, float yOffset448 = 18.0f) {
        m_bottomRight = bottomRight; m_bottomLeft = false; m_w640 = w640; m_rightMargin = rightMargin640; m_yOffset = yOffset448; return *this;
    }
    StatsCard& SetAnchorBottomLeft(float w640 = 0.0f, float leftMargin640 = 16.0f, float yOffset448 = 18.0f) {
        m_bottomRight = true; m_bottomLeft = true; m_w640 = w640; m_rightMargin = leftMargin640; m_yOffset = yOffset448; return *this;
    }
    StatsCard& SetAnchorTopLeft(float w640 = 0.0f, float leftMargin640 = 16.0f, float yOffset448 = 18.0f) {
        m_bottomRight = false; m_bottomLeft = true; m_w640 = w640; m_rightMargin = leftMargin640; m_yOffset = yOffset448; return *this;
    }
    StatsCard& AddBar(const std::string& labelGame, int curVal, int prevVal, int maxScale,
                      const std::string& unitGame = "", int pristineVal = -1,
                      int bonusVal = 0, int bonusPct = 0) {
        m_rows.push_back({labelGame, curVal, prevVal, std::max(1, maxScale), unitGame,
                          pristineVal, std::max(0, bonusVal), std::max(0, bonusPct)});
        return *this;
    }

    void Render() const {
        if (m_rows.empty()) return;

        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        const auto& th = Theme();
        const float w640    = (m_w640 > 1.0f) ? std::clamp(m_w640, 128.0f, 196.0f) : th.cardDefaultW;
        const float pw      = w640 * xScale;
        const float padX    = 5.5f * xScale;
        const float headerH = th.cardHeaderH * sy;
        const float rowH    = th.cardRowH * sy;
        const float noteH   = m_note.empty() ? 0.0f : (th.cardNoteH * sy);
        const float padBot  = 4.5f * sy;
        const float bodyH   = headerH + static_cast<float>(m_rows.size()) * rowH + noteH + padBot;

        const float marginX = th.screenMarginX * xScale;
        const float marginY = th.screenMarginY * sy;
        // Keep bottom-anchored StatsCard cleanly above the bottom GTA V HintBar pills (zero overlap!)
        const float effBottomOff = m_bottomRight ? std::max(m_yOffset, 35.0f) : m_yOffset;
        const float pxRaw   = m_bottomLeft ? (m_rightMargin * xScale) : (sw - pw - m_rightMargin * xScale);
        const float px      = std::clamp(pxRaw, marginX, std::max(marginX, sw - pw - marginX));
        const float pyRaw   = m_bottomRight ? (sh - bodyH - effBottomOff * sy) : (effBottomOff * sy);
        const float py      = std::clamp(pyRaw, marginY, std::max(marginY, sh - bodyH - marginY));

        prim::SetLayer(modbus::UiLayer::CustomMenu);
        prim::RegisterInteractiveRect(px, py, pw, bodyH);

        // 1. Framed Panel + Header
        prim::FramedPanel bodyFrame(px, py, pw, bodyH, th.bgBody, th.borderSubtle,
                                    th.borderThickness * xScale, th.borderThickness * sy);
        widget::Header(px, py, pw, headerH, padX, m_title, m_subtitle,
                       th.fontTitleX * 0.88f * xScale, th.fontTitleY * 0.88f * sy,
                       th.fontStatX * xScale, th.fontStatY * sy,
                       xScale, sy, th.bgHeader, th.divider, th.textTitle, th.textNormal, true, 0.50f);

        // 2. Stat Rows (Label + ProgressBar)
        const float barX = px + padX;
        const float barW = pw - padX * 2.0f;
        const float barH = th.cardBarH * sy;

        for (size_t i = 0; i < m_rows.size(); ++i) {
            const auto& it     = m_rows[i];
            const float ry     = py + headerH + 2.0f * sy + static_cast<float>(i) * rowH;
            const int delta    = it.prevVal - it.curVal;
            const int wearLoss = (it.pristineVal > it.curVal) ? (it.pristineVal - it.curVal) : 0;
            const int shownVal = ((delta != 0) ? it.prevVal : it.curVal) + it.bonusVal;

            char valBuf[96];
            int pos = std::snprintf(valBuf, sizeof(valBuf), "%d%s", shownVal, it.unitGame.c_str());
            if (pos > 0 && static_cast<size_t>(pos) < sizeof(valBuf)) {
                if (delta > 0) {
                    pos += std::snprintf(valBuf + pos, sizeof(valBuf) - static_cast<size_t>(pos), " ~g~+%d", delta);
                } else if (delta < 0) {
                    pos += std::snprintf(valBuf + pos, sizeof(valBuf) - static_cast<size_t>(pos), " ~r~%d", delta);
                } else if (wearLoss > 0) {
                    pos += std::snprintf(valBuf + pos, sizeof(valBuf) - static_cast<size_t>(pos), " ~r~-%d", wearLoss);
                }
            }
            if (it.bonusPct > 0 && pos > 0 && static_cast<size_t>(pos) < sizeof(valBuf)) {
                std::snprintf(valBuf + pos, sizeof(valBuf) - static_cast<size_t>(pos), " ~y~+%d%%", it.bonusPct);
            }

            const float lblH = 9.0f * sy;
            prim::LabelInBox(barX, ry, lblH, barW * 0.46f, it.labelGame.c_str(),
                             1, 0.78f, 13.0f, 19.0f, 1, th.textNormal);
            prim::LabelInBox(px + pw - padX, ry, lblH, barW * 0.52f, valBuf,
                             2, 0.78f, 13.0f, 19.0f, 2, th.textSelected);

            const float invMax   = 1.0f / static_cast<float>(it.maxScale);
            const float curFrac  = static_cast<float>(it.curVal)  * invMax;
            const float prevFrac = static_cast<float>(it.prevVal) * invMax;
            const float prisFrac = (wearLoss > 0) ? (static_cast<float>(it.pristineVal) * invMax) : curFrac;
            float bonusFrac      = 0.0f;
            if (it.bonusVal > 0) {
                bonusFrac = std::clamp(static_cast<float>(it.bonusVal) * invMax, 0.018f, 1.0f);
            } else if (it.bonusPct > 0) {
                bonusFrac = std::clamp(static_cast<float>(it.bonusPct) * 0.01f, 0.018f, 1.0f);
            }

            widget::ProgressBarProps bp;
            bp.curFrac   = curFrac;
            bp.prevFrac  = prevFrac;
            bp.prisFrac  = prisFrac;
            bp.bonusFrac = bonusFrac;
            bp.delta     = delta;
            bp.wearLoss  = wearLoss;
            bp.trackCol  = th.barTrack;
            bp.fillCol   = th.barFill;
            bp.gainCol   = th.barGain;
            bp.lossCol   = th.barLoss;
            bp.bonusCol  = th.barBonus;
            widget::ProgressBar(barX, ry + 10.0f * sy, barW, barH, bp);
        }

        if (!m_note.empty()) {
            const float ny = py + headerH + static_cast<float>(m_rows.size()) * rowH + 1.5f * sy;
            prim::LabelInBox(barX, ny, noteH, barW, m_note.c_str(),
                             2, 0.62f, 12.5f, 18.0f, 1, th.textSuccess);
        }
    }

private:
    std::string             m_title;
    std::string             m_subtitle;
    std::string             m_note;
    std::vector<StatBarRow> m_rows;
    bool                    m_bottomRight = false;
    bool                    m_bottomLeft  = false;
    float                   m_w640        = 0.0f;
    float                   m_rightMargin = 16.0f;
    float                   m_yOffset     = 18.0f;
};

// ============================================================================
// TIER 2 — COMPOSITE CONTAINER 4: PhoneFrame (1992 Alphanumeric Pocket Pager)
// Period-authentic 1990-1992 Motorola Advisor / Bravo Express aesthetic:
// molded dark casing, top belt-clip ridge, piezo speaker grille, status LED,
// recessed backlit monochrome LCD window, and tactile 3-control rubber deck.
// ============================================================================
enum class PhoneTheme : uint8_t {
    ClassicSA = 0,
    Nokia92   = 1,
    Amber90s  = 2,
    NightBlue = 3,
    Count
};

struct PhonePalette {
    sa::CRGBA lcdBg, lcdTop, lcdSel, lcdBorder, lcdTitle, lcdText, lcdAccent;
    sa::CRGBA chassisBg, chassisHighlight, chassisRecess, keyBg, keyRim, keyOk, keyBack;
};

inline PhonePalette GetPhonePalette(PhoneTheme theme) {
    const sa::CRGBA chassisBg        = {24, 25, 29, 246};
    const sa::CRGBA chassisHighlight = {76, 80, 90, 215};
    const sa::CRGBA chassisRecess    = {10, 11, 14, 245};
    const sa::CRGBA keyBg            = {42, 44, 50, 242};
    const sa::CRGBA keyRim           = {96, 100, 112, 180};
    const sa::CRGBA keyBack          = {190, 70, 70, 224};

    if (theme == PhoneTheme::Nokia92) {
        return {{16, 30, 15, 235}, {11, 22, 10, 246}, {132, 202, 108, 86},
                {116, 156, 104, 195}, {210, 250, 188, 255}, {172, 220, 150, 255}, {144, 242, 118, 255},
                {22, 25, 23, 246}, {74, 86, 76, 210}, {9, 13, 10, 248},
                {38, 44, 40, 242}, {92, 110, 94, 185}, {76, 190, 92, 238}, keyBack};
    }
    if (theme == PhoneTheme::Amber90s) {
        return {{26, 17, 6, 235}, {18, 11, 4, 246}, {238, 174, 68, 82},
                {180, 136, 74, 195}, {255, 222, 148, 255}, {232, 190, 116, 255}, {255, 202, 92, 255},
                {26, 23, 20, 246}, {92, 80, 68, 210}, {12, 10, 8, 248},
                {46, 41, 36, 242}, {118, 100, 80, 185}, {220, 156, 56, 238}, keyBack};
    }
    if (theme == PhoneTheme::NightBlue) {
        return {{10, 18, 34, 235}, {6, 12, 24, 246}, {108, 168, 244, 82},
                {112, 146, 198, 195}, {218, 238, 255, 255}, {180, 208, 242, 255}, {122, 204, 255, 255},
                {20, 24, 31, 246}, {76, 88, 108, 210}, {8, 10, 16, 248},
                {36, 42, 54, 242}, {92, 108, 134, 185}, {72, 158, 228, 238}, keyBack};
    }
    const auto& th = Theme();
    const sa::CRGBA themedChassisHi = th.showBorders ? th.borderSubtle : th.divider;
    return {th.bgBody, th.bgHeader, th.selectFill, th.showBorders ? th.borderSubtle : th.divider,
            th.textTitle, th.textNormal, th.accentStrip,
            BlendColor(chassisBg, th.bgHeader, 0.35f, 246),
            BlendColor(chassisHighlight, themedChassisHi, 0.45f, 215),
            chassisRecess, keyBg, keyRim, th.accentStrip, th.textDanger};
}

class PhoneFrame : public InteractiveControl {
public:
    PhoneFrame() : InteractiveControl(CAP_LIST) {}
    PhoneFrame& Clear() { m_rows.clear(); m_banner.clear(); return *this; }
    PhoneFrame& SetTheme(PhoneTheme t) { m_theme = t; return *this; }
    PhoneFrame& SetHeader(const std::string& appTitleGame, const std::string& subTitleGame = "") {
        m_title = appTitleGame; m_subtitle = subTitleGame; return *this;
    }
    PhoneFrame& SetStatusLine(const std::string& leftStatusGame, const std::string& clockStr) {
        m_statusLeft = leftStatusGame; m_clockStr = clockStr; return *this;
    }
    PhoneFrame& SetBanner(const std::string& bannerGame, sa::CRGBA col = Theme().textSuccess) {
        m_banner = bannerGame; m_bannerCol = col; return *this;
    }
    PhoneFrame& SetFooter(const std::string& footerGame) { m_footer = footerGame; return *this; }
    PhoneFrame& SetMaxVisible(int n) { m_maxVisible = std::max(1, n); return *this; }
    PhoneFrame& SetSelected(int idx) { m_selected = idx; return *this; }
    PhoneFrame& AddItem(const std::string& leftGame, const std::string& rightGame = "",
                        sa::CRGBA rightCol = Theme().textNormal, bool enabled = true, int userId = 0) {
        m_rows.push_back({leftGame, rightGame, enabled, rightCol, userId});
        return *this;
    }

    void Render() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        const auto pal = GetPhonePalette(m_theme);
        const auto& th = Theme();
        auto* api      = modbus::GetImGui();

        // Authentic 1992 pocket alphanumeric pager proportions (wide chunky shell, deep LCD window, ergonomic deck)
        const float pw         = 162.0f * xScale;
        const float bezelX     = 7.0f * xScale;
        const float glassPadX  = 2.6f * xScale;
        const float glassPadY  = 2.4f * sy;
        const float bezelTop   = 15.5f * sy;
        const float deckH      = 31.0f * sy;
        const float statusH    = 11.5f * sy;
        const float headerH    = 15.0f * sy;
        const float subH       = m_subtitle.empty() ? 0.0f : (9.8f * sy);
        const float bannerH    = m_banner.empty()   ? 0.0f : (12.5f * sy);
        const float rowH       = 12.6f * sy;
        const bool  hasFooter  = !m_footer.empty();
        const float footerH    = hasFooter ? (12.0f * sy) : 0.0f;
        const float padX       = 5.2f * xScale;

        const int totalRows = static_cast<int>(m_rows.size());
        const int visible   = std::min(std::max(1, totalRows), m_maxVisible);
        int sel             = (totalRows > 0) ? std::clamp(m_selected, 0, totalRows - 1) : 0;

        const float screenH = statusH + headerH + subH + bannerH + (visible * rowH) + 3.0f * sy + footerH;
        const float glassW  = pw + glassPadX * 2.0f;
        const float glassH  = screenH + glassPadY * 2.0f;
        const float totalW  = glassW + bezelX * 2.0f;
        const float totalH  = bezelTop + glassH + deckH;

        const float marginX = 16.0f * xScale;
        const float marginY = 34.0f * sy; // Keep pager cleanly above bottom HintBar pills
        const float ox = std::clamp(sw - totalW - marginX, marginX, std::max(marginX, sw - totalW - marginX));
        const float oy = std::clamp(sh - totalH - marginY, 14.0f * sy, std::max(14.0f * sy, sh - totalH - marginY));

        static SmoothScrollState s_phoneScroll{};
        const float phoneVisScroll = (totalRows > visible)
            ? s_phoneScroll.UpdateEdgeScroll(sel, totalRows, visible, ox, oy)
            : 0.0f;

        prim::SetLayer(modbus::UiLayer::CustomMenu);
        prim::RegisterInteractiveRect(ox, oy - 4.0f * sy, totalW, totalH + 4.0f * sy);
        prim::RequestCursor(true);

        // 1. Molded 1992 Pager Belt-Clip Ridge & Outer Textured Plastic Shell
        const float clipW = totalW * 0.42f;
        const float clipH = 3.6f * sy;
        const float clipX = ox + (totalW - clipW) * 0.5f;
        if (api) {
            // Subtle molded belt-clip lip along top edge
            api->drawRect(clipX, oy - clipH + 1.0f, clipW, clipH + 2.0f, prim::PackRgba({18, 19, 23, 245}), 4.0f);
            api->drawBorder(clipX, oy - clipH + 1.0f, clipW, clipH + 2.0f, 1.0f, prim::PackRgba(pal.chassisHighlight), 4.0f);
            // Outer molded pager body with crisp double-bevel depth
            api->drawRect(ox, oy, totalW, totalH, prim::PackRgba(pal.chassisBg), 10.0f);
            api->drawBorder(ox, oy, totalW, totalH, 1.5f, prim::PackRgba(pal.chassisHighlight), 10.0f);
            api->drawBorder(ox + 2.0f, oy + 2.0f, totalW - 4.0f, totalH - 4.0f, 1.0f, prim::PackRgba({8, 9, 12, 185}), 8.5f);
        } else {
            prim::Panel(clipX, oy - clipH, clipW, clipH, pal.chassisBg, pal.chassisHighlight, 0.7f * xScale, 0.7f * sy);
            prim::Panel(ox, oy, totalW, totalH, pal.chassisBg, pal.chassisHighlight, 1.0f * xScale, 1.0f * sy);
        }

        // 2. Top Bezel Hardware Details: Piezo Buzzer Grille (left), "ADVISOR 92" Embossed Badge (center), Status LED (right)
        const float topMidY = oy + bezelTop * 0.52f;
        for (int s = 0; s < 4; ++s) {
            float slX = ox + bezelX + static_cast<float>(s) * (3.6f * xScale);
            float slH = (s == 1 || s == 2) ? (4.4f * sy) : (3.2f * sy);
            if (api) {
                api->drawRect(slX, topMidY - slH * 0.5f, 1.8f * xScale, slH, prim::PackRgba({8, 9, 12, 235}), 1.0f);
            } else {
                prim::Rect(slX, topMidY - slH * 0.5f, 1.8f * xScale, slH, pal.chassisRecess);
            }
        }
        prim::LabelInBox(ox + totalW * 0.5f, oy + 1.5f * sy, bezelTop - 2.5f * sy, totalW * 0.54f,
                         "ADVISOR '92", 2, 0.54f, 10.5f, 14.0f, 0, pal.chassisHighlight);

        // Glowing 1992 Status LED dot in top-right bezel
        const float ledCx = ox + totalW - bezelX - 4.0f * xScale;
        const float ledR  = std::clamp(2.4f * sy * 0.65f, 2.6f, 4.2f);
        if (api) {
            api->drawDisc(ledCx, topMidY, ledR + 1.6f, 14, prim::PackRgba({8, 9, 12, 235}));
            api->drawDisc(ledCx, topMidY, ledR,        14, prim::PackRgba(pal.lcdAccent));
        } else {
            prim::Disc(ledCx, topMidY, ledR + 1.0f, 12, pal.chassisRecess);
            prim::Disc(ledCx, topMidY, ledR,        12, pal.lcdAccent);
        }

        // 3. Recessed Dark Glass LCD Frame + Backlit LCD Screen Panel
        const float gx = ox + bezelX;
        const float gy = oy + bezelTop;
        if (api) {
            api->drawRect(gx, gy, glassW, glassH, prim::PackRgba(pal.chassisRecess), 5.0f);
            api->drawBorder(gx, gy, glassW, glassH, 1.1f, prim::PackRgba(pal.lcdBorder), 5.0f);
        } else {
            prim::Panel(gx, gy, glassW, glassH, pal.chassisRecess, pal.lcdBorder, 0.8f * xScale, 0.8f * sy);
        }

        const float sx    = gx + glassPadX;
        const float syTop = gy + glassPadY;
        prim::Panel(sx, syTop, pw, screenH, pal.lcdBg, pal.lcdBorder, 0.6f * xScale, 0.6f * sy);

        VStack lcd({sx, syTop, pw, screenH}, 0.0f);

        // 4. LCD Status Bar (Signal bars, 1992 Paging Network, Clock & Battery Icon)
        RectBox stBox = lcd.Next(statusH);
        prim::Rect(stBox.x, stBox.y, stBox.w, stBox.h, pal.lcdTop);
        for (int b = 0; b < 4; ++b) {
            float bh = (2.2f + b * 1.3f) * sy;
            prim::Rect(stBox.x + padX + b * 2.3f * xScale, stBox.y + statusH - 2.0f * sy - bh,
                       1.4f * xScale, bh, pal.lcdText);
        }
        if (!m_statusLeft.empty()) {
            prim::LabelInBox(stBox.x + padX + 11.5f * xScale, stBox.y, stBox.h, pw * 0.48f, m_statusLeft.c_str(),
                             2, 0.56f, 11.0f, 15.5f, 1, pal.lcdText);
        }
        const float batW = 8.4f * xScale, batH = 4.6f * sy;
        const float batX = stBox.x + pw - padX - batW - 1.2f * xScale;
        const float batY = stBox.y + (stBox.h - batH) * 0.5f;
        prim::Panel(batX, batY, batW, batH, pal.lcdTop, pal.lcdBorder, 0.7f * xScale, 0.7f * sy);
        prim::Rect(batX + 1.2f * xScale, batY + 1.0f * sy, batW - 2.4f * xScale, batH - 2.0f * sy, pal.lcdAccent);
        prim::Rect(batX + batW + 0.3f * xScale, batY + batH * 0.28f, 1.2f * xScale, batH * 0.44f, pal.lcdBorder);
        if (!m_clockStr.empty()) {
            prim::LabelInBox(batX - 3.6f * xScale, stBox.y, stBox.h, 36.0f * xScale, m_clockStr.c_str(),
                             2, 0.56f, 11.0f, 15.5f, 2, pal.lcdTitle);
        }

        // 5. LCD App Header & Optional Subtitle / Banner
        std::string cntBadge;
        if (totalRows > visible) {
            char cbuf[20];
            std::snprintf(cbuf, sizeof(cbuf), "%d/%d", sel + 1, totalRows);
            cntBadge = cbuf;
        }
        RectBox hdrBox = lcd.Next(headerH);
        widget::Header(hdrBox.x, hdrBox.y, hdrBox.w, hdrBox.h, padX, m_title, cntBadge,
                       th.fontTitleX * 0.86f * xScale, th.fontTitleY * 0.86f * sy,
                       th.fontBadgeX * xScale, th.fontBadgeY * sy,
                       xScale, sy, pal.lcdTop, pal.lcdBorder, pal.lcdTitle, pal.lcdText,
                       m_subtitle.empty(), 0.20f);

        if (!m_subtitle.empty()) {
            RectBox subBox = lcd.Next(subH);
            prim::LabelInBox(subBox.x + padX, subBox.y, subBox.h, pw - padX * 2.0f, m_subtitle.c_str(),
                             1, 0.58f, 11.5f, 16.0f, 1, pal.lcdText);
            prim::Divider(subBox.x + 2.0f * xScale, subBox.y + subBox.h - 0.6f * sy,
                          pw - 4.0f * xScale, 0.6f * sy, pal.lcdBorder);
        }

        if (!m_banner.empty()) {
            RectBox banBox = lcd.Next(bannerH);
            widget::Banner(banBox.x, banBox.y, banBox.w, banBox.h, padX, m_banner,
                           th.fontBadgeX * xScale, th.fontBadgeY * sy,
                           xScale, sy, th.bgBanner, m_bannerCol);
        }

        // 6. LCD Menu Rows (Silky 1-row smooth pixel scrolling + clean hover tracking!)
        float pmx = -10000.0f, pmy = -10000.0f;
        if (api) {
            api->getMouseState(&pmx, &pmy, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        }
        const float lcdRowsY    = lcd.CursorY();
        const float lcdViewH    = static_cast<float>(visible) * rowH;
        const bool  allowPhoneH = !modbus::IsGamepadPromptMode();
        int phoneHovIdx = -1;
        if (allowPhoneH && pmx >= sx && pmx <= sx + pw && pmy >= lcdRowsY && pmy < lcdRowsY + lcdViewH) {
            int cand = static_cast<int>(std::floor((pmy - lcdRowsY) / std::max(1.0f, rowH) + phoneVisScroll));
            if (cand >= 0 && cand < totalRows && m_rows[cand].enabled) {
                phoneHovIdx = cand;
            }
        }
        static HoverPriorityTracker s_phoneHovPrio{};
        const bool phoneMouseOwns = s_phoneHovPrio.Update(sel, phoneHovIdx, totalRows, pmx, pmy);
        const int phoneFocusIdx   = (phoneMouseOwns && phoneHovIdx >= 0) ? phoneHovIdx : sel;
        const sa::CRGBA phoneSelFill = WithAlpha(pal.lcdSel, 0.72f);
        const sa::CRGBA phoneSelTx   = BlendColor(pal.lcdText, th.textSelected, 0.65f, 255);

        prim::PushClipRect(sx, lcdRowsY, pw, lcdViewH);
        const int pFirst = std::max(0, static_cast<int>(std::floor(phoneVisScroll)));
        const int pLast  = std::min(totalRows - 1, static_cast<int>(std::ceil(phoneVisScroll)) + visible);
        for (int idx = pFirst; idx <= pLast; ++idx) {
            const auto& r = m_rows[idx];
            const float ry = lcdRowsY + (static_cast<float>(idx) - phoneVisScroll) * rowH;
            if (ry + rowH <= lcdRowsY || ry >= lcdRowsY + lcdViewH) continue;
            if (api && api->registerRowRect) {
                const float cTop = std::max(ry, lcdRowsY);
                const float cBot = std::min(ry + rowH, lcdRowsY + lcdViewH);
                if (cBot > cTop + 1.0f) {
                    api->registerRowRect(idx, sx, cTop, pw, cBot - cTop);
                }
            }
            const bool isFocus = (idx == phoneFocusIdx);
            const bool isDefR  = (r.rightColor.r == 204 && r.rightColor.g == 204 && r.rightColor.b == 208);
            widget::Row(sx, ry, pw, rowH, padX,
                        r.leftGame, r.rightGame, isFocus, r.enabled,
                        th.fontSubX * xScale, th.fontSubY * sy, xScale, sy,
                        phoneSelFill, pal.lcdText, isDefR ? pal.lcdText : r.rightColor, phoneSelTx, th.textDisabled);
            if (isFocus) {
                prim::AccentStrip(sx + 1.0f * xScale, ry + 1.0f * sy,
                                  1.8f * xScale, rowH - 2.0f * sy, pal.lcdAccent);
            }
        }
        prim::PopClipRect();

        // 7. Optional Legacy Softkey Footer (hidden in ImGui mode when HintBar handles hints -> zero empty void!)
        if (hasFooter) {
            widget::Footer(sx, syTop + screenH - footerH, pw, footerH, padX,
                           m_footer, th.fontBadgeX * 0.95f * xScale, th.fontBadgeY * 0.95f * sy,
                           xScale, sy, pal.lcdTop, pal.lcdText, {0, 0, 0, 0}, pal.lcdBorder);
        }

        // 8. Authentic 1992 Pager Tactile 3-Control Rubber Deck (chunky, well-proportioned, zero squished slivers!)
        const float deckTop = gy + glassH + 4.8f * sy;
        const float btnH    = 16.5f * sy;
        const float gap     = 6.5f * xScale;
        const float sideW   = (glassW - gap * 2.0f) * 0.28f;
        const float midW    = glassW - sideW * 2.0f - gap * 2.0f;
        const float leftX   = gx;
        const float midX    = leftX + sideW + gap;
        const float rightX  = midX + midW + gap;

        auto drawRubberKey = [&](float kx, float ky, float kw, float kh, sa::CRGBA fillCol, sa::CRGBA pipCol,
                                 const char* label, sa::CRGBA lblCol) {
            if (api) {
                // Recessed plastic well + beveled rubber keycap
                api->drawRect(kx - 1.0f, ky - 1.0f, kw + 2.0f, kh + 2.5f, prim::PackRgba(pal.chassisRecess), 6.0f);
                api->drawRect(kx, ky, kw, kh, prim::PackRgba(fillCol), 5.0f);
                api->drawBorder(kx, ky, kw, kh, 1.0f, prim::PackRgba(pal.keyRim), 5.0f);
                // Crisp subtle colored tactile pip bar along top of rubber button
                if (pipCol.a > 0) {
                    const float pipW = std::min(kw * 0.42f, 18.0f * xScale);
                    api->drawRect(kx + (kw - pipW) * 0.5f, ky + 2.4f, pipW, 2.2f, prim::PackRgba(pipCol), 1.0f);
                }
            } else {
                prim::Panel(kx, ky, kw, kh, fillCol, pal.keyRim, 0.8f * xScale, 0.8f * sy);
            }
            if (label && label[0]) {
                prim::LabelInBox(kx + kw * 0.5f, ky + 1.5f * sy, kh - 1.5f * sy, kw - 4.0f * xScale,
                                 label, 2, 0.56f, 10.5f, 14.5f, 0, lblCol);
            }
        };

        // Left button: ESC / Back (matte charcoal rubber with subtle red tactile pip)
        drawRubberKey(leftX, deckTop, sideW, btnH, pal.keyBg, pal.keyBack, "ESC", pal.lcdText);

        // Center button: Wide 1992 Motorola Up/Down Rocker with crisp arrows & center tactile rib
        if (api) {
            api->drawRect(midX - 1.0f, deckTop - 1.0f, midW + 2.0f, btnH + 2.5f, prim::PackRgba(pal.chassisRecess), 7.5f);
            api->drawRect(midX, deckTop, midW, btnH, prim::PackRgba(pal.keyBg), 6.5f);
            api->drawBorder(midX, deckTop, midW, btnH, 1.0f, prim::PackRgba(pal.keyRim), 6.5f);
            // Center vertical tactile divider rib
            const float ribX = midX + midW * 0.5f;
            api->drawLine(ribX, deckTop + 3.5f, ribX, deckTop + btnH - 3.5f, 1.2f, prim::PackRgba(pal.chassisRecess));
            // Left half: Up triangle; Right half: Down triangle
            const float triSz = std::clamp(btnH * 0.24f, 4.0f, 6.5f);
            const float midY  = deckTop + btnH * 0.50f;
            const float ux    = midX + midW * 0.25f;
            const float dx    = midX + midW * 0.75f;
            const uint32_t arCol = prim::PackRgba(pal.lcdText);
            api->drawTriangle(ux, midY - triSz * 0.75f, ux - triSz, midY + triSz * 0.65f, ux + triSz, midY + triSz * 0.65f, arCol);
            api->drawTriangle(dx, midY + triSz * 0.75f, dx - triSz, midY - triSz * 0.65f, dx + triSz, midY - triSz * 0.65f, arCol);
        } else {
            drawRubberKey(midX, deckTop, midW, btnH, pal.keyBg, {0, 0, 0, 0}, "^  v", pal.lcdText);
        }

        // Right button: OK / Read (matte charcoal rubber with theme-accented tactile pip)
        drawRubberKey(rightX, deckTop, sideW, btnH, pal.keyBg, pal.keyOk, "OK", pal.lcdTitle);

        // Subtle bottom molded grip groove
        const float grooveY = oy + totalH - 4.4f * sy;
        const float grooveW = totalW * 0.28f;
        if (api) {
            api->drawRect(ox + (totalW - grooveW) * 0.5f, grooveY, grooveW, 2.0f, prim::PackRgba(pal.chassisRecess), 1.0f);
        }
    }

private:
    PhoneTheme           m_theme = PhoneTheme::ClassicSA;
    std::string          m_title;
    std::string          m_subtitle;
    std::string          m_statusLeft;
    std::string          m_clockStr;
    std::string          m_banner;
    sa::CRGBA            m_bannerCol = {115, 232, 130, 255};
    std::string          m_footer;
    std::vector<MenuRow> m_rows;
    int                  m_selected   = 0;
    int                  m_maxVisible = 9;
};

// ============================================================================
// TIER 2 — COMPOSITE CONTAINER 5: HelpToast (Modern GTA SA Titled Notification!)
// 100% dumb: receives title + body + semantic tone as props (NO tag-parsing logic!)
// ============================================================================
enum class ToastTone : uint8_t {
    Neutral = 0,
    Success,
    Warning,
    Danger
};

class HelpToast {
public:
    HelpToast& SetTitle(const std::string& gameTitle) { m_title = gameTitle; return *this; }
    HelpToast& SetText(const std::string& gameEncodedText) { m_text = gameEncodedText; return *this; }
    HelpToast& SetTone(ToastTone tone) { m_tone = tone; return *this; }
    HelpToast& SetAlpha(float alpha01) { m_alpha = std::clamp(alpha01, 0.0f, 1.0f); return *this; }
    HelpToast& SetWidth640(float w640) { m_w640 = std::clamp(w640, 150.0f, 250.0f); return *this; }

    void Render() const {
        if (m_text.empty() || m_alpha <= 0.01f) return;

        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        const auto& th = Theme();
        const float accentW = 2.6f * xScale;
        const float padX    = 6.5f * xScale;
        const float padY    = 4.5f * sy;
        const float hdrH    = m_title.empty() ? 0.0f : (th.toastHeaderH * sy);
        const float pw      = m_w640 * xScale;
        const float textW   = pw - accentW - padX * 2.0f;

        const float px    = 20.0f * xScale;
        const float py    = 22.0f * sy;
        const float fontX = th.fontToastX * xScale;
        const float fontY = th.fontToastY * sy;

        const float textX = px + accentW + padX;
        const float textY = py + hdrH + padY;
        float boxH = 0.0f;
        if (auto* api = modbus::GetImGui(); api && api->measureWrappedBounds) {
            float totalH = 0.0f;
            const float fontPx = prim::ScaleYToFontPx(fontY);
            api->measureWrappedBounds(textW, m_text.c_str(),
                                      static_cast<uint8_t>(modbus::FontRole::Regular), fontPx, 0.0f,
                                      nullptr, &totalH);
            boxH = hdrH + padY * 2.0f + std::max(fontPx * 1.15f, totalH) + 3.0f * sy;
        } else {
            const int   lines = prim::MeasureWrappedLines(textX, textY, textW, m_text.c_str(), 1, fontX, fontY);
            const float lineH = 11.4f * sy;
            boxH = hdrH + padY * 2.0f + static_cast<float>(lines) * lineH + 1.5f * sy;
        }

        sa::CRGBA accent = th.accentStrip;
        if (m_tone == ToastTone::Danger)       accent = th.textDanger;
        else if (m_tone == ToastTone::Success) accent = th.textSuccess;
        else if (m_tone == ToastTone::Warning) accent = th.textWarning;

        prim::SetLayer(modbus::UiLayer::HelpToast);

        // 1. Framed Modern GTA SA translucent box (border drawn LAST over header & accent strip!)
        prim::FramedPanel toastFrame(px, py, pw, boxH, WithAlpha(th.bgBody, m_alpha), WithAlpha(th.borderSubtle, m_alpha),
                                     th.borderThickness * xScale, th.borderThickness * sy);

        // 2. Clean Header bar ("Звонок" / "Обучение" / "Уведомление")
        if (hdrH > 0.0f) {
            widget::Header(px + accentW, py, pw - accentW, hdrH, padX, m_title, "",
                           th.fontSubX * 1.06f * xScale, th.fontSubY * 1.06f * sy,
                           th.fontBadgeX * xScale, th.fontBadgeY * sy,
                           xScale, sy, WithAlpha(th.bgHeader, m_alpha), WithAlpha(th.divider, m_alpha),
                           WithAlpha(accent, m_alpha), WithAlpha(th.textCol, m_alpha), true, 0.0f);
        }

        // 3. Semantic left accent strip + auto-wrapped body text
        prim::AccentStrip(px + 1.0f, py + 1.0f, accentW, std::max(1.0f, boxH - 2.0f), WithAlpha(accent, m_alpha));
        prim::WrappedText(textX, textY, textW, m_text.c_str(), 1, fontX, fontY, WithAlpha(th.textSelected, m_alpha));
    }

private:
    std::string m_title;
    std::string m_text;
    ToastTone   m_tone  = ToastTone::Neutral;
    float       m_alpha = 1.0f;
    float       m_w640  = 196.0f;
};

// ============================================================================
// TIER 2 — COMPOSITE CONTAINER 6: RadialWheel (100% Dumb & Tier-1 Composed!)
// Uses prim::Arc, prim::Disc, prim::Icon, prim::Label & Proper Shaders RW Guard
// ============================================================================
struct WheelSectorProps {
    bool        hasItems      = false;
    bool        isActive      = false;
    void*       iconTex       = nullptr;
    std::string fallbackLabel;
    std::string subLabel;
    sa::CRGBA   subLabelColor = {204, 204, 208, 255};
    int         subIndex      = 0;
    int         subCount      = 0;
};

class RadialWheel {
public:
    static constexpr int kMaxSectors = 16;

    RadialWheel& SetSectorCount(int n) {
        m_sectorCount = std::clamp(n, 4, kMaxSectors);
        m_hovered     = std::clamp(m_hovered, 0, m_sectorCount - 1);
        return *this;
    }
    void SetSector(int idx, const WheelSectorProps& props) {
        if (idx >= 0 && idx < kMaxSectors) m_sectors[idx] = props;
    }
    void SetHovered(int idx) { m_hovered = std::clamp(idx, 0, m_sectorCount - 1); }
    void SetCenter(const std::string& titleGame, const std::string& subGame,
                   sa::CRGBA subCol = Theme().textNormal) {
        m_centerTitle    = titleGame;
        m_centerSub      = subGame;
        m_centerSubColor = subCol;
    }

    void Render() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        constexpr float kPi  = 3.14159265358979323846f;
        constexpr float kPi2 = 6.28318530718530717959f;

        const auto& th      = Theme();
        const int   nSec    = std::clamp(m_sectorCount, 4, kMaxSectors);
        const bool  dense   = (nSec > 9);
        const float cx      = sw * 0.5f;
        const float cy      = sh * 0.48f;
        const float innerR  = (dense ? 52.0f : (nSec == 9 ? 44.0f : 40.0f)) * sy;
        const float outerR  = (dense ? 116.0f : (nSec == 9 ? 105.0f : 98.0f)) * sy;
        const float rimR    = outerR + 3.5f * sy;
        const float gapRad  = dense ? 0.018f : (nSec == 9 ? 0.026f : 0.032f);
        const float stepRad = kPi2 / static_cast<float>(nSec);
        const int   arcSteps= dense ? 12 : 18;

        prim::SetLayer(modbus::UiLayer::RadialWheel);

        // 1. Sector arcs & center hub rendered cleanly via Dear ImGui (or RW Im2D fallback)
        {
            const bool useImGui = (modbus::GetImGui() != nullptr);
            if (!useImGui) {
                integrations::proper_shaders::RwRenderStateGuard rwGuard;
                rwGuard.Configure2DFlat();
                for (int i = 0; i < nSec; ++i) {
                    const float mid = -kPi * 0.5f + static_cast<float>(i) * stepRad;
                    const float a0  = mid - stepRad * 0.5f + gapRad;
                    const float a1  = mid + stepRad * 0.5f - gapRad;
                    const auto& s   = m_sectors[i];
                    const bool hov  = (i == m_hovered);
                    sa::CRGBA fill = hov ? th.wheelFillHover
                                         : (s.isActive ? th.wheelFillEquipped
                                                       : (s.hasItems ? th.wheelFill : th.wheelFillEmpty));
                    prim::Arc(cx, cy, innerR, outerR, a0, a1, arcSteps, fill);
                    sa::CRGBA rim = hov ? th.wheelRimHover
                                        : (s.hasItems ? th.wheelRim : th.wheelRimEmpty);
                    prim::Arc(cx, cy, outerR, hov ? rimR : (outerR + 1.6f * sy), a0, a1, arcSteps, rim);
                }
                prim::Disc(cx, cy, innerR - 2.0f * sy, 36, th.wheelHubBg);
                prim::Arc(cx, cy, innerR - 3.2f * sy, innerR - 2.0f * sy, 0.0f, kPi2, 40, th.wheelHubRim);
            } else {
                for (int i = 0; i < nSec; ++i) {
                    const float mid = -kPi * 0.5f + static_cast<float>(i) * stepRad;
                    const float a0  = mid - stepRad * 0.5f + gapRad;
                    const float a1  = mid + stepRad * 0.5f - gapRad;
                    const auto& s   = m_sectors[i];
                    const bool hov  = (i == m_hovered);
                    sa::CRGBA fill = hov ? th.wheelFillHover
                                         : (s.isActive ? th.wheelFillEquipped
                                                       : (s.hasItems ? th.wheelFill : th.wheelFillEmpty));
                    prim::Arc(cx, cy, innerR, outerR, a0, a1, arcSteps, fill);
                    sa::CRGBA rim = hov ? th.wheelRimHover
                                        : (s.hasItems ? th.wheelRim : th.wheelRimEmpty);
                    prim::Arc(cx, cy, outerR, hov ? rimR : (outerR + 1.6f * sy), a0, a1, arcSteps, rim);
                }
                prim::Disc(cx, cy, innerR - 2.0f * sy, 44, th.wheelHubBg);
                prim::Arc(cx, cy, innerR - 3.2f * sy, innerR - 2.0f * sy, 0.0f, kPi2, 48, th.wheelHubRim);
            }
        }

        // 2. Icons & sector labels via Tier 1 prim::Icon + prim::Label (auto-inscribed inside sector wedge!)
        const float ringThick = outerR - innerR;
        const float iconR     = innerR + ringThick * (dense ? 0.54f : 0.50f);
        const float chordW    = 2.0f * iconR * std::sin(std::max(0.06f, stepRad * 0.5f - gapRad));
        const float maxHalf   = std::min(chordW * 0.34f, ringThick * 0.33f);
        for (int i = 0; i < nSec; ++i) {
            const auto& s = m_sectors[i];
            if (!s.hasItems) continue;
            const float mid   = -kPi * 0.5f + static_cast<float>(i) * stepRad;
            const float ix    = cx + std::cos(mid) * iconR;
            const float iy    = cy + std::sin(mid) * iconR - (dense ? 0.0f : 3.5f * sy);
            const bool hov    = (i == m_hovered);
            const float half  = hov ? (maxHalf * 1.10f) : (maxHalf * 0.94f);

            if (s.iconTex) {
                prim::Icon(s.iconTex, ix, iy, half, half,
                           hov ? th.textSelected : WithAlpha(th.textNormal, 0.88f));
            } else if (!s.fallbackLabel.empty()) {
                prim::LabelInBox(ix, iy - 7.0f * sy, 14.0f * sy, (dense ? 42.0f : 52.0f) * xScale, s.fallbackLabel.c_str(),
                                 2, 0.56f, 12.0f, 18.0f, 0,
                                 hov ? th.textSelected : th.textNormal);
            }
            if (!s.subLabel.empty()) {
                prim::LabelInBox(ix, iy + half - 2.0f * sy, 11.0f * sy, 52.0f * xScale, s.subLabel.c_str(),
                                 2, 0.62f, 13.5f, 18.5f, 0, s.subLabelColor);
            }
            if (s.subCount > 1) {
                char cbuf[16];
                std::snprintf(cbuf, sizeof(cbuf), "<%d/%d>", s.subIndex + 1, s.subCount);
                prim::LabelInBox(ix, iy + half + 7.5f * sy, 10.0f * sy, 52.0f * xScale, cbuf,
                                 2, 0.56f, 12.0f, 16.5f, 0,
                                 hov ? th.textSuccess : th.textCol);
            }
        }

        // 3. Center hub labels (crisp bold, geometrically centered inside inner hub!)
        const float hubMaxW = (innerR - 7.0f * sy) * 1.85f;
        if (!m_centerTitle.empty()) {
            const float titleBoxY = m_centerSub.empty() ? (cy - 10.0f * sy) : (cy - 16.0f * sy);
            prim::LabelInBox(cx, titleBoxY, 16.0f * sy, hubMaxW, m_centerTitle.c_str(),
                             2, 0.58f, 15.0f, 23.0f, 0, th.textSelected);
        }
        if (!m_centerSub.empty()) {
            prim::LabelInBox(cx, cy + 2.0f * sy, 14.0f * sy, hubMaxW, m_centerSub.c_str(),
                             2, 0.58f, 14.0f, 21.0f, 0, m_centerSubColor);
        }
    }

private:
    WheelSectorProps m_sectors[kMaxSectors];
    int              m_sectorCount    = 8;
    int              m_hovered        = 0;
    std::string      m_centerTitle;
    std::string      m_centerSub;
    sa::CRGBA        m_centerSubColor = {204, 204, 208, 255};
};

// ============================================================================
// TIER 2 — COMPOSITE CONTAINER 7: TextInputModal (100% Dumb Tier 2 Class)
// ============================================================================
class TextInputModal {
public:
    TextInputModal& SetTitle(const std::string& titleGame, const std::string& badgeGame = "") {
        m_title = titleGame; m_badge = badgeGame; return *this;
    }
    TextInputModal& SetText(const std::string& text) { m_text = text; return *this; }
    TextInputModal& SetPlaceholder(const std::string& phGame) { m_placeholder = phGame; return *this; }
    TextInputModal& SetMaxLength(int maxLen) { m_maxLen = std::max(1, maxLen); return *this; }
    TextInputModal& SetHint(const std::string& hintGame) { m_hint = hintGame; return *this; }
    TextInputModal& SetFooter(const std::string& footerGame) { m_footer = footerGame; return *this; }
    TextInputModal& SetLayer(modbus::UiLayer layer) { m_layer = layer; return *this; }
    TextInputModal& SetWidthScale(float scale) { m_widthScale = std::clamp(scale, 0.8f, 2.2f); return *this; }
    TextInputModal& SetCentered(bool centered) { m_centered = centered; return *this; }

    void Render() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        const auto& th    = Theme();
        const float padX  = th.menuPadX * xScale;
        const float pw    = std::min(182.0f * m_widthScale * xScale, sw - 40.0f * xScale);
        const float hdrH  = th.menuHeaderH * sy;
        const float inpH  = 26.0f * sy;
        const float subH  = m_hint.empty() ? 0.0f : (11.0f * sy);
        const float bodyH = hdrH + inpH + subH + 8.0f * sy;
        const float footH = m_footer.empty() ? 0.0f : (th.menuFooterH * sy);

        const float px = (sw - pw) * 0.5f;
        const float targetY = m_centered ? ((sh - (bodyH + footH)) * 0.46f) : (sh * 0.68f);
        const float py = std::clamp(targetY, th.screenMarginY * sy,
                                    sh - (bodyH + footH + 5.0f * sy) - th.screenMarginY * sy);

        prim::SetLayer(m_layer);
        if (m_centered) {
            prim::Rect(0.0f, 0.0f, sw, sh, {0, 0, 0, 128});
        }
        prim::RegisterInteractiveRect(px, py, pw, bodyH + footH);
        prim::RequestCursor(true);

        prim::FramedPanel bodyFrame(px, py, pw, bodyH, th.bgBody, th.borderSubtle,
                                    th.borderThickness * xScale, th.borderThickness * sy);
        widget::Header(px, py, pw, hdrH, padX, m_title, m_badge,
                       th.fontTitleX * 0.92f * xScale, th.fontTitleY * 0.92f * sy,
                       th.fontColX * xScale, th.fontColY * sy,
                       xScale, sy, th.bgHeader, th.divider, th.textTitle, th.textSuccess, true, 0.25f);

        const float bx = px + padX, bw = pw - padX * 2.0f, bh = 19.5f * sy, by = py + hdrH + 5.0f * sy;
        widget::TextField(bx, by, bw, bh, m_text, m_placeholder, m_maxLen,
                          xScale, sy, th.borderSubtle, th.bgInput, th.textSelected, th.textDisabled, th.textCol);

        if (!m_hint.empty()) {
            prim::Label(bx, by + bh + 2.5f * sy, bw, m_hint.c_str(),
                        1, th.fontBadgeX * xScale, th.fontBadgeY * sy, 1, th.textCol);
        }

        if (!m_footer.empty()) {
            widget::Footer(px, py + bodyH + 3.0f * sy, pw, footH, padX,
                           m_footer, th.fontFooterX * xScale, th.fontFooterY * sy,
                           xScale, sy, th.bgFooter, th.textFooter, th.borderSubtle);
        }
    }

private:
    std::string m_title;
    std::string m_badge;
    std::string m_text;
    std::string m_placeholder;
    std::string m_hint;
    std::string       m_footer;
    int               m_maxLen     = 8;
    modbus::UiLayer   m_layer      = modbus::UiLayer::CustomMenu;
    float             m_widthScale = 1.0f;
    bool              m_centered   = false;
};

// ============================================================================
// TIER 2 — COMPOSITE CONTAINER 8: RankBarHUD (100% Dumb GTA Online Top XP Bar)
// Composed strictly from Tier 1 prim::Panel, prim::Rect, prim::Disc, prim::Arc,
// prim::Label + Proper Shaders RW State Guard!
// ============================================================================
struct RankPopupProps {
    std::string textGame;          // e.g. "+35 ОП" / "+35 XP"
    float       progress01 = 0.0f; // 0.0 = spawn below bar -> 1.0 = risen & faded out
    float       offsetX640 = 0.0f; // slight horizontal stagger for rapid kill chains
    sa::CRGBA   color      = {120, 224, 145, 255};
};

struct RankBarProps {
    int         currentRank   = 1;
    int         nextRank      = 2;
    bool        isMaxRank     = false;
    float       baseFrac      = 0.0f; // settled XP fraction [0..1]
    float       fillFrac      = 0.0f; // animated/target XP fraction [0..1]
    float       alpha         = 1.0f; // overall bar visibility alpha [0..1]
    float       slideOffsetY  = 0.0f; // virtual-448 upward slide offset when entering/leaving
    bool        levelUpFlash  = false;
    float       levelUpAlpha  = 0.0f; // 0..1 glow & caption intensity on rank-up
    std::string centerTextGame;       // e.g. "420 / 560 ОП" / "420 / 560 XP"
    std::string captionGame;          // optional caption below bar (e.g. "НОВЫЙ УРОВЕНЬ 6")
};

class RankBarHUD {
public:
    RankBarHUD& SetProps(const RankBarProps& props) {
        m_props = props;
        return *this;
    }
    RankBarHUD& ClearPopups() {
        m_popups.clear();
        return *this;
    }
    RankBarHUD& AddPopup(const RankPopupProps& p) {
        m_popups.push_back(p);
        return *this;
    }

    void Render() const {
        if (m_props.alpha <= 0.01f && m_popups.empty()) return;

        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        constexpr float kPi2 = 6.28318530718530717959f;
        const auto& th       = Theme();
        const float a        = std::clamp(m_props.alpha, 0.0f, 1.0f);

        // Minimalist, ultra-thin GTA Online top RP bar (compact & unobtrusive)
        const float cx      = sw * 0.5f;
        const float barW    = 132.0f * xScale;
        const float barH    = 3.8f * sy;
        const float barX    = cx - barW * 0.5f;
        const float barY    = (14.5f - m_props.slideOffsetY) * sy;
        const float badgeR  = 6.4f * sy;
        const float badgeY  = barY + barH * 0.5f;
        const float leftCX  = barX;
        const float rightCX = barX + barW;

        prim::SetLayer(modbus::UiLayer::HudBase);

        if (a > 0.01f) {
            // 1. Razor-thin progress bar track + settled fill + green newly earned surge
            const float trackX = leftCX + badgeR - 0.5f * xScale;
            const float trackW = std::max(20.0f * xScale, barW - (badgeR * 2.0f) + 1.0f * xScale);
            const float bThX   = 0.50f * xScale;
            const float bThY   = 0.50f * sy;

            prim::Panel(trackX, barY, trackW, barH,
                        WithAlpha(th.barTrack, a * 0.92f), WithAlpha(th.borderSubtle, a * 0.72f),
                        bThX, bThY);

            const float inX   = trackX + bThX;
            const float inY   = barY + bThY;
            const float inW   = std::max(1.0f, trackW - bThX * 2.0f);
            const float inH   = std::max(1.0f, barH - bThY * 2.0f);
            const float baseF = std::clamp(m_props.baseFrac, 0.0f, 1.0f);
            const float fillF = std::clamp(m_props.fillFrac, 0.0f, 1.0f);

            if (baseF > 0.002f) {
                sa::CRGBA fillCol = m_props.levelUpFlash ? th.barGain : th.barFill;
                prim::Rect(inX, inY, inW * baseF, inH, WithAlpha(fillCol, a));
            }
            if (fillF > baseF + 0.002f) {
                prim::Rect(inX + inW * baseF, inY, inW * (fillF - baseF), inH,
                           WithAlpha(th.barGain, a));
            }

            // 2. Compact circular current / next rank badges via Dear ImGui (or RW Guard fallback)
            {
                const sa::CRGBA leftRing  = m_props.levelUpFlash ? th.textSuccess : th.accentStrip;
                const sa::CRGBA rightRing = th.showBorders ? th.borderSubtle : WithAlpha(th.divider, 0.65f);
                if (modbus::GetImGui()) {
                    prim::Disc(leftCX, badgeY, badgeR, 28, WithAlpha(th.bgHeader, a * 0.94f));
                    prim::Arc(leftCX, badgeY, badgeR - 0.85f * sy, badgeR, 0.0f, kPi2, 28, WithAlpha(leftRing, a));
                    prim::Disc(rightCX, badgeY, badgeR, 28, WithAlpha(th.bgBody, a * 0.86f));
                    prim::Arc(rightCX, badgeY, badgeR - 0.70f * sy, badgeR, 0.0f, kPi2, 28, WithAlpha(rightRing, a * 0.82f));
                } else {
                    integrations::proper_shaders::RwRenderStateGuard rwGuard;
                    rwGuard.Configure2DFlat();
                    prim::Disc(leftCX, badgeY, badgeR, 24, WithAlpha(th.bgHeader, a * 0.94f));
                    prim::Arc(leftCX, badgeY, badgeR - 0.85f * sy, badgeR, 0.0f, kPi2, 26, WithAlpha(leftRing, a));
                    prim::Disc(rightCX, badgeY, badgeR, 24, WithAlpha(th.bgBody, a * 0.86f));
                    prim::Arc(rightCX, badgeY, badgeR - 0.70f * sy, badgeR, 0.0f, kPi2, 26, WithAlpha(rightRing, a * 0.82f));
                }
            }

            // 3. Crisp small rank digits centered inside both circles & minimalist XP label beneath bar
            char leftBuf[16], rightBuf[16];
            std::snprintf(leftBuf, sizeof(leftBuf), "%d", m_props.currentRank);
            if (m_props.isMaxRank) std::snprintf(rightBuf, sizeof(rightBuf), "*");
            else                   std::snprintf(rightBuf, sizeof(rightBuf), "%d", m_props.nextRank);

            // Bold rank digits geometrically dead-centered inside both rank circles!
            const float circleBoxY = badgeY - badgeR;
            const float circleBoxH = badgeR * 2.0f;
            prim::LabelInBox(leftCX, circleBoxY, circleBoxH, badgeR * 1.75f, leftBuf,
                             2, 0.58f, 13.0f, 22.0f, 0,
                             WithAlpha(m_props.levelUpFlash ? th.textSuccess : th.textSelected, a));

            prim::LabelInBox(rightCX, circleBoxY, circleBoxH, badgeR * 1.75f, rightBuf,
                             2, 0.55f, 12.5f, 20.5f, 0,
                             WithAlpha(th.textCol, a));

            const float subY = barY + barH + 3.2f * sy;
            if (!m_props.captionGame.empty() && m_props.levelUpAlpha > 0.05f) {
                prim::LabelInBox(cx, subY, 12.0f * sy, trackW, m_props.captionGame.c_str(),
                                 2, 0.58f, 13.0f, 19.0f, 0,
                                 WithAlpha(th.textSuccess, a * std::clamp(m_props.levelUpAlpha, 0.0f, 1.0f)));
            } else if (!m_props.centerTextGame.empty()) {
                prim::LabelInBox(cx, subY, 11.0f * sy, trackW, m_props.centerTextGame.c_str(),
                                 2, 0.54f, 12.5f, 18.0f, 0,
                                 WithAlpha(th.textNormal, a * 0.94f));
            }
        }

        // 4. Compact rising green "+X ОП" / "+X XP" popups feeding smoothly upward
        for (const auto& pop : m_popups) {
            if (pop.textGame.empty()) continue;
            const float t = std::clamp(pop.progress01, 0.0f, 1.0f);
            float popA = 1.0f;
            if (t < 0.14f)      popA = t / 0.14f;
            else if (t > 0.62f) popA = (1.0f - t) / 0.38f;
            popA = std::clamp(popA, 0.0f, 1.0f);
            if (popA <= 0.02f) continue;

            const float px = cx + pop.offsetX640 * xScale;
            const float py = (barY + barH + 24.5f * sy) - t * 8.5f * sy;

            prim::LabelInBox(px, py, 12.0f * sy, 76.0f * xScale, pop.textGame.c_str(),
                             2, 0.60f, 13.5f, 20.0f, 0,
                             WithAlpha(pop.color, popA));
        }
    }

private:
    RankBarProps                m_props{};
    std::vector<RankPopupProps> m_popups;
};

// ============================================================================
// TIER 2 — FRONTEND MENU COMPONENTS (Dedicated Dumb Components for Game Menus)
// Modernized Classic GTA SA + Definitive Edition + GTA V Top-Tab Layout
// Strictly composed from Tier 1 prim::* + widget::* + ThemeTokens (ZERO logic!)
// ============================================================================
struct MenuShellMetrics {
    float sw        = 0.0f;
    float sh        = 0.0f;
    float xScale    = 1.0f;
    float sy        = 1.0f;
    float frameX    = 0.0f; // Left edge of centered content frame
    float frameW    = 0.0f; // Responsive centered width (clean across 4:3, 16:9, 21:9!)
    float mastY     = 0.0f;
    float mastH     = 0.0f;
    float tabsY     = 0.0f;
    float tabsH     = 0.0f;
    float crumbY    = 0.0f;
    float contentY  = 0.0f;
    float contentH  = 0.0f;
    float footerY   = 0.0f;
    float footerH   = 0.0f;
    float colGap    = 0.0f;
    float leftColW  = 0.0f;
    float rightColX = 0.0f;
    float rightColW = 0.0f;
};

inline MenuShellMetrics ComputeMenuShellMetrics(bool hasTabs = true, bool hasBreadcrumb = false) {
    MenuShellMetrics m{};
    GetScreenScales(m.sw, m.sh, m.xScale, m.sy);
    if (m.sw < 100.0f || m.sh < 100.0f) return m;

    // Responsive centered frame: fills ~86% on 16:9, capped nicely on ultrawide so tabs never sprawl
    const float marginX = std::max(28.0f * m.xScale, (m.sw - 580.0f * m.xScale) * 0.5f);
    m.frameX   = marginX;
    m.frameW   = std::max(300.0f * m.xScale, m.sw - marginX * 2.0f);
    m.mastY    = 13.0f * m.sy;
    m.mastH    = 14.5f * m.sy;
    m.tabsY    = m.mastY + m.mastH + 4.0f * m.sy;
    m.tabsH    = hasTabs ? (19.5f * m.sy) : 0.0f;
    m.crumbY   = m.tabsY + m.tabsH + (hasTabs ? 5.5f * m.sy : 2.0f * m.sy);
    m.contentY = m.crumbY + (hasBreadcrumb ? 14.5f * m.sy : 4.5f * m.sy);
    m.footerH  = 18.0f * m.sy;
    m.footerY  = m.sh - m.footerH - 10.0f * m.sy;
    m.contentH = std::max(120.0f * m.sy, m.footerY - m.contentY - 10.0f * m.sy);
    m.colGap   = 10.0f * m.xScale;
    m.leftColW = m.frameW * 0.45f;
    m.rightColX = m.frameX + m.leftColW + m.colGap;
    m.rightColW = m.frameW - m.leftColW - m.colGap;
    return m;
}

// 1. MenuBackdrop: Sleek dark scrim + top/bottom subtle vignette bands over live 3D world, title art, or Map
inline void RenderMenuBackdrop(uint8_t baseAlpha = 178, bool drawVignetteBands = true) {
    prim::SetLayer(modbus::UiLayer::FrontendMenu);
    prim::FlushText();
    const auto m = ComputeMenuShellMetrics(true, false);
    if (m.sw < 100.0f || m.sh < 100.0f) return;
    if (baseAlpha > 0) {
        prim::Rect(0.0f, 0.0f, m.sw, m.sh, {5, 6, 9, baseAlpha});
    }
    if (drawVignetteBands) {
        const uint8_t bandAlpha = (baseAlpha > 0)
                                      ? static_cast<uint8_t>(std::min(238, static_cast<int>(baseAlpha) + 42))
                                      : static_cast<uint8_t>(224);
        prim::Rect(0.0f, 0.0f, m.sw, m.tabsY + m.tabsH + 6.0f * m.sy, {4, 5, 8, bandAlpha});
        const float botTop = m.footerY - 5.5f * m.sy;
        prim::Rect(0.0f, botTop, m.sw, m.sh - botTop, {4, 5, 8, bandAlpha});
    }
}

// 2. MenuTopBar: GTA V / Definitive Edition horizontal top tab bar + masthead + breadcrumb
struct MenuTabItem {
    std::string labelGame;
    bool        active  = false;
    bool        hovered = false;
    bool        enabled = true;
};

class MenuTopBar {
public:
    MenuTopBar& SetMasthead(const std::string& leftGame, const std::string& rightGame = "",
                            sa::CRGBA rightColor = {175, 175, 180, 255}) {
        m_mastLeft  = leftGame;
        m_mastRight = rightGame;
        m_mastRightCol = rightColor;
        return *this;
    }
    MenuTopBar& SetBreadcrumb(const std::string& crumbGame) {
        m_breadcrumb = crumbGame;
        return *this;
    }
    MenuTopBar& SetShowSwitchHints(bool show) {
        m_showHints = show;
        return *this;
    }
    MenuTopBar& ClearTabs() {
        m_tabs.clear();
        return *this;
    }
    MenuTopBar& AddTab(const std::string& labelGame, bool active = false, bool hovered = false, bool enabled = true) {
        m_tabs.push_back({labelGame, active, hovered, enabled});
        return *this;
    }

    int HitTestTab(float mouseX, float mouseY) const {
        if (m_tabs.empty()) return -1;
        const auto m = ComputeMenuShellMetrics(true, !m_breadcrumb.empty());
        if (m.sw < 100.0f) return -1;
        if (mouseY < m.tabsY || mouseY > m.tabsY + m.tabsH) return -1;

        const float hintW = (m_showHints && m_tabs.size() > 1) ? (18.0f * m.xScale) : 0.0f;
        const float stripX = m.frameX + hintW;
        const float stripW = std::max(40.0f, m.frameW - hintW * 2.0f);
        if (mouseX < stripX || mouseX > stripX + stripW) return -1;

        const float tabW = stripW / static_cast<float>(m_tabs.size());
        int idx = static_cast<int>((mouseX - stripX) / tabW);
        if (idx < 0 || idx >= static_cast<int>(m_tabs.size())) return -1;
        return m_tabs[idx].enabled ? idx : -1;
    }

    void Render() const {
        const bool hasTabs = !m_tabs.empty();
        const auto m = ComputeMenuShellMetrics(hasTabs, !m_breadcrumb.empty());
        if (m.sw < 100.0f || m.sh < 100.0f) return;

        const auto& th = Theme();

        // 1. Sleek Masthead row (Title on left, status/money/rank/clock on right)
        if (!m_mastLeft.empty()) {
            prim::Label(m.frameX, m.mastY, m.frameW * 0.56f, m_mastLeft.c_str(),
                        2, th.fontTitleX * 0.90f * m.xScale, th.fontTitleY * 0.90f * m.sy, 1, th.textTitle);
        }
        if (!m_mastRight.empty()) {
            prim::Label(m.frameX + m.frameW, m.mastY + 2.2f * m.sy, m.frameW * 0.44f, m_mastRight.c_str(),
                        1, th.fontRowX * 0.92f * m.xScale, th.fontRowY * 0.92f * m.sy, 2, m_mastRightCol);
        }

        // 2. Horizontal Top Tab Bar (inherits live headerGradient, glassStyle, showBorders, accentStrip, rounding!)
        if (hasTabs) {
            prim::FramedPanel tabFrame(m.frameX, m.tabsY, m.frameW, m.tabsH,
                                       th.bgHeader, th.borderSubtle,
                                       th.borderThickness * m.xScale, th.borderThickness * m.sy);
            if (auto* api = modbus::GetImGui(); api && th.headerGradient >= 1 && api->drawRectGradient) {
                sa::CRGBA rCol = th.bgHeaderRight;
                rCol.a = th.bgHeader.a;
                api->drawRectGradient(m.frameX + 0.5f, m.tabsY + 0.5f, m.frameW - 1.0f, m.tabsH - 1.0f,
                                      prim::PackRgba(th.bgHeader), prim::PackRgba(rCol),
                                      prim::PackRgba(rCol), prim::PackRgba(th.bgHeader));
                if (th.glassStyle >= 2) {
                    api->drawRectGradient(m.frameX + 0.5f, m.tabsY + 0.5f, m.frameW - 1.0f, m.tabsH * 0.50f,
                                          0xFFFFFF1Cu, 0xFFFFFF0Eu, 0xFFFFFF00u, 0xFFFFFF00u);
                }
            }

            const bool drawHints = m_showHints && m_tabs.size() > 1;
            const float hintW    = drawHints ? (18.0f * m.xScale) : 0.0f;
            const float stripX   = m.frameX + hintW;
            const float stripW   = std::max(40.0f, m.frameW - hintW * 2.0f);
            const float tabW     = stripW / static_cast<float>(m_tabs.size());

            if (drawHints) {
                const float rCap = std::min(th.rounding, m.tabsH * 0.45f);
                prim::Rect(m.frameX + 0.5f, m.tabsY + 0.5f, hintW - 0.5f, m.tabsH - 1.0f, th.bgFooter, rCap);
                prim::Rect(m.frameX + m.frameW - hintW, m.tabsY + 0.5f, hintW - 0.5f, m.tabsH - 1.0f, th.bgFooter, rCap);
                if (rCap > 0.5f && hintW > rCap * 2.0f) {
                    prim::Rect(m.frameX + hintW - rCap, m.tabsY + 0.5f, rCap, m.tabsH - 1.0f, th.bgFooter, 0.0f);
                    prim::Rect(m.frameX + m.frameW - hintW, m.tabsY + 0.5f, rCap, m.tabsH - 1.0f, th.bgFooter, 0.0f);
                }
                const bool gpActive = modbus::IsGamepadPromptMode();
                if (gpActive) {
                    const bool isPs = (modbus::GetActiveInputDevice() == modbus::InputDeviceMode::PlayStation);
                    const float iSz = std::clamp(m.tabsH * 0.58f, 13.0f, 22.0f);
                    prim::VectorIcon(isPs ? modbus::VectorIcon::PsL1 : modbus::VectorIcon::XboxLB,
                                     m.frameX + hintW * 0.5f, m.tabsY + m.tabsH * 0.5f, iSz, th.textSelected);
                    prim::VectorIcon(isPs ? modbus::VectorIcon::PsR1 : modbus::VectorIcon::XboxRB,
                                     m.frameX + m.frameW - hintW * 0.5f, m.tabsY + m.tabsH * 0.5f, iSz, th.textSelected);
                } else {
                    prim::LabelInBox(m.frameX + hintW * 0.5f, m.tabsY, m.tabsH, hintW - 4.0f * m.xScale, "Q",
                                     2, 0.48f, 13.0f, 22.0f, 0, th.textCol);
                    prim::LabelInBox(m.frameX + m.frameW - hintW * 0.5f, m.tabsY, m.tabsH, hintW - 4.0f * m.xScale, "E",
                                     2, 0.48f, 13.0f, 22.0f, 0, th.textCol);
                }
                prim::Rect(stripX, m.tabsY + 2.0f * m.sy, 0.65f * m.xScale, m.tabsH - 4.0f * m.sy, th.divider);
                prim::Rect(stripX + stripW, m.tabsY + 2.0f * m.sy, 0.65f * m.xScale, m.tabsH - 4.0f * m.sy, th.divider);
            }

            for (size_t i = 0; i < m_tabs.size(); ++i) {
                const auto& t = m_tabs[i];
                const float tx = stripX + static_cast<float>(i) * tabW;
                if (t.active) {
                    prim::Rect(tx, m.tabsY + 0.5f, tabW, m.tabsH - 1.0f, SelectActiveFill(th));
                    prim::AccentStrip(tx, m.tabsY + 0.5f, tabW, 2.2f * m.sy, th.accentStrip);
                } else if (t.hovered && t.enabled) {
                    prim::Rect(tx, m.tabsY + 0.5f, tabW, m.tabsH - 1.0f, SelectHoverFill(th));
                }
                if (i > 0) {
                    prim::Rect(tx, m.tabsY + 3.0f * m.sy, 0.55f * m.xScale, m.tabsH - 6.0f * m.sy,
                               WithAlpha(th.divider, 0.65f));
                }
                sa::CRGBA col = !t.enabled ? th.textDisabled
                              : (t.active ? th.textSelected : (t.hovered ? BlendColor(th.textNormal, th.textSelected, 0.40f, 255) : th.textNormal));
                prim::LabelInBox(tx + tabW * 0.5f, m.tabsY, m.tabsH, tabW - 10.0f * m.xScale,
                                 t.labelGame.c_str(), 2, 0.48f, 13.5f, 23.0f, 0, col);
            }
        }

        // 3. Optional Breadcrumb Subheader ("SETTINGS / DISPLAY / ADVANCED")
        if (!m_breadcrumb.empty()) {
            prim::Label(m.frameX + 2.0f * m.xScale, m.crumbY, m.frameW - 4.0f * m.xScale,
                        m_breadcrumb.c_str(), 1,
                        th.fontFooterX * 0.96f * m.xScale, th.fontFooterY * 0.96f * m.sy, 1, th.textCol);
        }
        prim::FlushText();
    }

private:
    std::string              m_mastLeft;
    std::string              m_mastRight;
    sa::CRGBA                m_mastRightCol = {175, 175, 180, 255};
    std::string              m_breadcrumb;
    bool                     m_showHints = true;
    std::vector<MenuTabItem> m_tabs;
};

// 3. MenuOptionList: Sleek Definitive Edition action & settings list with inline sliders & scrolling
struct MenuOptionItem {
    std::string labelGame;
    std::string valueGame;
    sa::CRGBA   valueColor   = {204, 204, 208, 255};
    bool        hasSlider    = false;
    float       sliderFrac01 = 0.0f;
    bool        enabled      = true;
    bool        isBack       = false;
    bool        isCapturing  = false;
    bool        isCyclable   = false;
    bool               muted        = false; // Renders muted gray (e.g. disabled mod) while remaining clickable
    modbus::VectorIcon leftIcon     = modbus::VectorIcon::None;
};

class MenuOptionList {
public:
    MenuOptionList& SetBounds(float xPx, float yPx, float wPx, float maxHPx = 0.0f) {
        m_x = xPx; m_y = yPx; m_w = wPx; m_maxH = maxHPx;
        return *this;
    }
    MenuOptionList& SetHeader(const std::string& titleGame, const std::string& rightBadgeGame = "") {
        m_title = titleGame;
        m_badge = rightBadgeGame;
        return *this;
    }
    MenuOptionList& SetSelection(int selectedIdx, int hoveredIdx = -1) {
        m_selected = selectedIdx;
        m_hovered  = hoveredIdx;
        return *this;
    }
    MenuOptionList& SetFocused(bool focused) {
        m_focused = focused;
        return *this;
    }
    MenuOptionList& SetCommitted(int committedIdx) {
        m_committed = committedIdx;
        return *this;
    }
    MenuOptionList& SetTwoColumnMode(bool enabled) {
        m_twoColumnMode = enabled;
        return *this;
    }
    MenuOptionList& SetScrollOffset(int firstVisibleIdx) {
        m_scrollOffset = std::max(0, firstVisibleIdx);
        return *this;
    }
    MenuOptionList& SetFilterSortToolbar(const widget::ListToolbarProps& props) {
        m_toolbar = props;
        return *this;
    }
    MenuOptionList& ClearItems() {
        m_items.clear();
        return *this;
    }
    MenuOptionList& AddItem(const MenuOptionItem& item) {
        m_items.push_back(item);
        return *this;
    }

    int GetMaxVisibleRows() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f || m_maxH <= 0.0f) return 32;
        const float hdrH = m_title.empty() ? 0.0f : (17.0f * sy);
        const float tbH  = widget::HasListToolbar(m_toolbar) ? (widget::kListToolbarH448 * sy) : 0.0f;
        const float rowH = 17.5f * sy;
        const float avail = m_maxH - hdrH - tbH - 8.0f * sy;
        return std::max(1, static_cast<int>(avail / std::max(1.0f, rowH)));
    }

    int HitTestToolbar(float mouseX, float mouseY, int* outDir = nullptr) const {
        if (!widget::HasListToolbar(m_toolbar)) return -1;
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f) return -1;
        const float hdrH = m_title.empty() ? 0.0f : (17.0f * sy);
        const float tbH  = widget::kListToolbarH448 * sy;
        const float padX = 8.5f * xScale;
        return widget::HitTestListFilterSortBar(m_x, m_y + hdrH, m_w, tbH, padX,
                                                xScale, mouseX, mouseY, m_toolbar, outDir);
    }

    int HitTestRow(float mouseX, float mouseY) const {
        if (m_items.empty()) return -1;
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f) return -1;

        const float hdrH   = m_title.empty() ? 0.0f : (17.0f * sy);
        const float tbH    = widget::HasListToolbar(m_toolbar) ? (widget::kListToolbarH448 * sy) : 0.0f;
        const float rowH   = 17.5f * sy;
        const float topY   = m_y + hdrH + tbH + 3.0f * sy;
        const int   maxVis = GetMaxVisibleRows();
        if (mouseX < m_x || mouseX > m_x + m_w) return -1;
        if (mouseY < topY) return -1;

        int visRow = static_cast<int>((mouseY - topY) / rowH);
        if (visRow < 0 || visRow >= maxVis) return -1;
        int idx = m_scrollOffset + visRow;
        if (idx < 0 || idx >= static_cast<int>(m_items.size())) return -1;
        return m_items[idx].enabled ? idx : -1;
    }

    bool HitTestSlider(int rowIdx, float mouseX, float mouseY, float& outFrac01) const {
        if (rowIdx < 0 || rowIdx >= static_cast<int>(m_items.size())) return false;
        if (!m_items[rowIdx].hasSlider || !m_items[rowIdx].enabled) return false;
        const int visRow = rowIdx - m_scrollOffset;
        if (visRow < 0 || visRow >= GetMaxVisibleRows()) return false;
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f) return false;

        const float hdrH = m_title.empty() ? 0.0f : (17.0f * sy);
        const float tbH  = widget::HasListToolbar(m_toolbar) ? (widget::kListToolbarH448 * sy) : 0.0f;
        const float rowH = 17.5f * sy;
        const float ry   = m_y + hdrH + tbH + 3.0f * sy + static_cast<float>(visRow) * rowH;
        if (mouseY < ry || mouseY > ry + rowH) return false;

        const float padX   = 8.5f * xScale;
        const float barW   = std::min(84.0f * xScale, m_w * 0.36f);
        const float barX   = m_x + m_w - padX - barW;
        if (mouseX < barX - 4.0f * xScale || mouseX > barX + barW + 4.0f * xScale) return false;

        outFrac01 = std::clamp((mouseX - barX) / std::max(1.0f, barW), 0.0f, 1.0f);
        return true;
    }

    void Render() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        const auto& th   = Theme();
        const float padX = 8.5f * xScale;
        const float hdrH = m_title.empty() ? 0.0f : (17.0f * sy);
        const float tbH  = widget::HasListToolbar(m_toolbar) ? (widget::kListToolbarH448 * sy) : 0.0f;
        const float rowH = 17.5f * sy;
        const float padB = 5.0f * sy;
        const int   totalItems = static_cast<int>(m_items.size());
        const int   maxVis     = GetMaxVisibleRows();
        const bool  needsScroll = (totalItems > maxVis);
        const int   shownCount = std::min(totalItems, maxVis);
        const float naturalH   = hdrH + tbH + 3.0f * sy + static_cast<float>(shownCount) * rowH + padB;
        const float panelH     = (m_maxH > 0.0f) ? std::min(m_maxH, std::max(naturalH, 48.0f * sy)) : naturalH;

        const sa::CRGBA effBorder = m_focused ? th.borderSubtle : WithAlpha(th.borderSubtle, 0.38f);
        const sa::CRGBA effHdrBg  = m_focused ? th.bgHeader     : BlendColor(th.bgBody, th.bgHeader, 0.42f, th.bgHeader.a);
        const sa::CRGBA effHdrTxt = m_focused ? th.textTitle    : DimInactiveColor(th.textTitle, th);
        const sa::CRGBA effBadge  = m_focused ? th.textCol      : DimInactiveColor(th.textCol, th);

        prim::FramedPanel optFrame(m_x, m_y, m_w, panelH,
                                   th.bgBody, effBorder,
                                   th.borderThickness * xScale, th.borderThickness * sy);

        if (hdrH > 0.0f) {
            widget::Header(m_x, m_y, m_w, hdrH, padX, m_title, m_badge,
                           th.fontSubX * 1.02f * xScale, th.fontSubY * 1.02f * sy,
                           th.fontBadgeX * 1.08f * xScale, th.fontBadgeY * 1.08f * sy,
                           xScale, sy, effHdrBg, th.divider, effHdrTxt, effBadge, tbH <= 0.0f, 0.34f);
            prim::FlushText();
        }

        if (tbH > 0.0f) {
            widget::ListFilterSortBar(m_x, m_y + hdrH, m_w, tbH, padX, xScale, sy, m_focused, m_toolbar);
            prim::FlushText();
        }

        const float topY     = m_y + hdrH + tbH + 3.0f * sy;
        const float rightPad = needsScroll ? (padX + 4.5f * xScale) : padX;

        const float viewportH = static_cast<float>(shownCount) * rowH;
        static SmoothScrollState s_optScroll{};
        const float visScroll = needsScroll
            ? s_optScroll.UpdateTargetScroll(m_scrollOffset, totalItems, maxVis, m_x, m_y)
            : 0.0f;
        const int targetIntScroll = needsScroll ? s_optScroll.intScroll : 0;

        float omx = -10000.0f, omy = -10000.0f;
        if (auto* imApi = modbus::GetImGui()) {
            imApi->getMouseState(&omx, &omy, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        }
        static HoverPriorityTracker s_optHovPrio{};
        const int  validHov  = (m_focused && !modbus::IsGamepadPromptMode() &&
                                m_hovered >= 0 && m_hovered < totalItems && m_items[m_hovered].enabled)
                               ? m_hovered : -1;
        const bool mouseOwns = m_focused && s_optHovPrio.Update(m_selected, validHov, totalItems, omx, omy);

        const float rowFillW = m_w - (needsScroll ? 5.5f : 2.0f) * xScale;
        // Single-column menus follow mouse hover (last-input-wins over stationary pointer);
        // Two-column menus (Controls / Settings / Mod Manager) keep click-to-select on `m_committed` & `m_selected`!
        const bool mouseSteersSingleCol = !m_twoColumnMode && mouseOwns && (validHov >= 0);
        const int  visualSelIdx = mouseSteersSingleCol ? validHov : m_selected;

        prim::PushClipRect(m_x, topY, m_w, viewportH);

        // 1. Stage 3 — Committed active category highlight (ALWAYS bright, even while browsing another Left item or when focus is on Right!)
        if (m_committed >= 0 && m_committed < totalItems) {
            const float cy = topY + (static_cast<float>(m_committed) - visScroll) * rowH;
            if (cy + rowH > topY && cy < topY + viewportH) {
                prim::Rect(m_x + 1.0f * xScale, cy, rowFillW, rowH, SelectActiveFill(th), std::min(th.rounding, 3.0f));
                prim::AccentStrip(m_x + 1.0f * xScale, cy + 1.0f * sy, 2.8f * xScale, rowH - 2.0f * sy, th.accentStrip);
            }
        }

        // 2. Stage 2 / Active Focus gliding highlight bar (pinned to target viewport slot -> zero pixels peeking below!)
        if (m_focused && visualSelIdx >= 0 && visualSelIdx < totalItems && visualSelIdx != m_committed) {
            static uint32_t s_optGlideMs   = 0;
            static float    s_optGlideY    = -1000.0f;
            static int      s_optLastCount = -1;
            const uint32_t nowMs   = GetTickCount();
            const float targetSlot = std::clamp(static_cast<float>(visualSelIdx - targetIntScroll),
                                                0.0f, static_cast<float>(std::max(0, shownCount - 1)));
            const float targetY    = topY + targetSlot * rowH;
            if (s_optGlideMs == 0 || (nowMs - s_optGlideMs) > 220u ||
                totalItems != s_optLastCount || std::fabs(targetY - s_optGlideY) > rowH * 4.5f)
            {
                s_optGlideY = targetY;
            } else {
                const float dt = std::clamp(static_cast<float>(nowMs - s_optGlideMs) * 0.001f, 0.001f, 0.05f);
                const float k  = 1.0f - std::exp(-dt * 24.0f);
                s_optGlideY += (targetY - s_optGlideY) * k;
            }
            s_optGlideMs   = nowMs;
            s_optLastCount = totalItems;

            const auto& selIt = m_items[visualSelIdx];
            const bool isPrimaryActive = (m_committed < 0);
            sa::CRGBA rowFill = selIt.isCapturing ? sa::CRGBA{108, 84, 24, 185}
                              : (!selIt.enabled   ? SelectHoverFill(th)
                              : (isPrimaryActive  ? SelectActiveFill(th)
                                                  : SelectBrowseFill(th)));
            sa::CRGBA barCol  = selIt.isCapturing ? th.textWarning
                              : (!selIt.enabled   ? th.textDisabled
                              : (isPrimaryActive  ? th.accentStrip
                                                  : WithAlpha(th.accentStrip, m_twoColumnMode ? 0.62f : 0.78f)));
            prim::Rect(m_x + 1.0f * xScale, s_optGlideY, rowFillW, rowH, rowFill, std::min(th.rounding, 3.0f));
            prim::AccentStrip(m_x + 1.0f * xScale, s_optGlideY + 1.0f * sy, ((selIt.isCapturing || isPrimaryActive) ? 2.5f : 1.9f) * xScale, rowH - 2.0f * sy, barCol);
        }

        const sa::CRGBA browseTxt = BlendColor(th.textNormal, th.textSelected, 0.58f, 255);
        const int firstDraw = std::max(0, static_cast<int>(std::floor(visScroll)));
        const int lastDraw  = std::min(totalItems - 1, static_cast<int>(std::ceil(visScroll)) + maxVis);
        int drawn = 0;
        for (int i = firstDraw; i <= lastDraw; ++i, ++drawn) {
            const float ry = topY + (static_cast<float>(i) - visScroll) * rowH;
            if (ry + rowH <= topY || ry >= topY + viewportH) continue;

            const auto& it         = m_items[i];
            const bool isCommitted = (i == m_committed);
            const bool isSel       = m_focused && (i == visualSelIdx);
            const bool isBright    = isCommitted || (isSel && (m_committed < 0 || it.isCapturing));
            const bool isHov       = (i == validHov) && !isSel && !isCommitted;

            if (isHov) {
                prim::Rect(m_x + 1.0f * xScale, ry, rowFillW, rowH, SelectHoverFill(th), std::min(th.rounding, 3.0f));
            }

            const bool hasRight = it.hasSlider || !it.valueGame.empty();
            const float leftMaxW = hasRight ? (m_w * 0.56f - padX) : (m_w - padX - rightPad);
            const sa::CRGBA mutedHov = BlendColor(th.textDisabled, th.textNormal, 0.42f, 255);
            sa::CRGBA leftCol = !it.enabled     ? th.textDisabled
                              : it.isCapturing  ? th.textWarning
                              : it.muted        ? ((isBright || isSel) ? mutedHov : th.textDisabled)
                              : isBright        ? th.textSelected
                              : isSel           ? browseTxt
                              : (isHov          ? BlendColor(th.textNormal, th.textSelected, 0.35f, 255)
                              : (it.isBack      ? th.textCol : th.textNormal));
            if (!m_focused && !isCommitted) {
                leftCol = DimInactiveColor(leftCol, th);
            }

            const bool boldLeft = isBright || (isSel && (!m_twoColumnMode || it.isCapturing));
            float lx = m_x + padX + ((isSel || isCommitted) ? 2.5f * xScale : 0.0f);
            float iconShift = 0.0f;
            if (it.leftIcon != modbus::VectorIcon::None) {
                const float iSz = std::clamp(rowH * 0.48f, 11.5f, 17.0f);
                prim::VectorIcon(it.leftIcon, lx + iSz * 0.48f, ry + rowH * 0.50f, iSz, WithAlpha(leftCol, 0.88f));
                iconShift = iSz + 4.5f * xScale;
            }
            prim::LabelInBox(lx + iconShift, ry, rowH, std::max(16.0f, leftMaxW - iconShift),
                             it.labelGame.c_str(), boldLeft ? 2 : 1, 0.48f, 13.5f, 22.0f, 1, leftCol);

            if (it.hasSlider) {
                const float barW = std::min(84.0f * xScale, m_w * 0.36f);
                const float barH = 3.6f * sy;
                const float barX = m_x + m_w - rightPad - barW;
                const float barY = ry + (rowH - barH) * 0.5f;
                const float f01  = std::clamp(it.sliderFrac01, 0.0f, 1.0f);
                widget::ProgressBarProps bp{};
                bp.curFrac  = f01;
                bp.prevFrac = f01;
                bp.trackCol = m_focused ? th.barTrack : WithAlpha(th.barTrack, 0.45f);
                bp.fillCol  = !m_focused ? DimInactiveColor(th.barFill, th)
                                         : (isBright ? th.accentStrip : (isSel ? BlendColor(th.barFill, th.accentStrip, 0.5f, 255) : th.barFill));
                bp.gainCol  = th.barGain;
                bp.lossCol  = th.barLoss;
                bp.bonusCol = th.barBonus;
                widget::ProgressBar(barX, barY, barW, barH, bp);
            } else if (!it.valueGame.empty()) {
                const bool isDefValCol = (it.valueColor.r == 204 && it.valueColor.g == 204 && it.valueColor.b == 208);
                sa::CRGBA rCol = !it.enabled    ? th.textDisabled
                               : it.isCapturing ? th.textWarning
                               : isBright       ? th.textSelected
                               : isSel          ? (isDefValCol ? browseTxt : it.valueColor)
                               : (isDefValCol   ? th.textNormal : it.valueColor);
                if (!m_focused && !isCommitted) {
                    rCol = DimInactiveColor(rCol, th);
                }
                if (it.isCyclable && it.enabled) {
                    sa::CRGBA arrCol = isBright ? th.accentStrip : (isSel ? WithAlpha(th.accentStrip, 0.72f) : WithAlpha(th.textCol, 0.62f));
                    if (!m_focused && !isCommitted) arrCol = DimInactiveColor(arrCol, th);
                    const float arrW = 10.0f * xScale;
                    const float rightEdge = m_x + m_w - rightPad;
                    const float valMaxW   = std::max(24.0f * xScale, m_w * 0.42f - rightPad - arrW * 2.2f);
                    const float valPx     = std::clamp(rowH * 0.45f, 12.5f, 20.5f);
                    auto*       imApi     = modbus::GetImGui();
                    const float rawValW   = (imApi && imApi->measureTextWidth)
                        ? imApi->measureTextWidth(it.valueGame.c_str(),
                            static_cast<uint8_t>(boldLeft ? modbus::FontRole::Bold : modbus::FontRole::Regular), valPx)
                        : (static_cast<float>(it.valueGame.size()) * valPx * 0.55f);
                    const float valW      = std::min(valMaxW, rawValW);
                    // Draw sleek < Value > arrows around cycleable enum values
                    prim::LabelInBox(rightEdge, ry, rowH, arrW, "\xE2\x80\xBA", 2, 0.56f, 14.0f, 23.0f, 2, arrCol); // ›
                    prim::LabelInBox(rightEdge - arrW, ry, rowH, valMaxW,
                                     it.valueGame.c_str(), boldLeft ? 2 : 1, 0.45f, 12.5f, 20.5f, 2, rCol);
                    prim::LabelInBox(rightEdge - arrW - valW - 4.0f * xScale, ry, rowH, arrW,
                                     "\xE2\x80\xB9", 2, 0.56f, 14.0f, 23.0f, 2, arrCol); // ‹
                } else {
                    prim::LabelInBox(m_x + m_w - rightPad, ry, rowH, m_w * 0.42f - rightPad,
                                     it.valueGame.c_str(), boldLeft ? 2 : 1, 0.45f, 12.5f, 20.5f, 2, rCol);
                }
            }
            if ((drawn & 3) == 3) prim::FlushText();
        }
        prim::FlushText();
        prim::PopClipRect();

        // Subtle vertical scrollbar track & thumb smoothly following visScroll!
        if (needsScroll && totalItems > maxVis) {
            const float sbW     = 2.2f * xScale;
            const float sbX     = m_x + m_w - sbW - 2.0f * xScale;
            const float sbY     = topY + 1.0f * sy;
            const float sbH     = std::max(16.0f * sy, static_cast<float>(maxVis) * rowH - 2.0f * sy);
            const float visFrac = static_cast<float>(maxVis) / static_cast<float>(totalItems);
            const float thumbH  = std::max(10.0f * sy, sbH * visFrac);
            const float maxScr  = static_cast<float>(std::max(1, totalItems - maxVis));
            const float posFrac = std::clamp(visScroll / maxScr, 0.0f, 1.0f);
            const float thumbY  = sbY + (sbH - thumbH) * posFrac;
            prim::Rect(sbX, sbY, sbW, sbH, th.barTrack);
            prim::Rect(sbX, thumbY, sbW, thumbH, th.borderSubtle);
        }
    }

private:
    float                       m_x            = 0.0f;
    float                       m_y            = 0.0f;
    float                       m_w            = 200.0f;
    float                       m_maxH         = 0.0f;
    std::string                 m_title;
    std::string                 m_badge;
    int                         m_selected     = 0;
    int                         m_hovered      = -1;
    int                         m_committed     = -1;
    bool                        m_focused       = true;
    bool                        m_twoColumnMode = false;
    int                         m_scrollOffset  = 0;
    widget::ListToolbarProps    m_toolbar{};
    std::vector<MenuOptionItem> m_items;
};

// 4. MenuInfoCard: Clean right-hand contextual detail / stats / brief / clickable rows card
struct MenuInfoRow {
    std::string leftGame;
    std::string rightGame;
    sa::CRGBA   rightColor = {204, 204, 208, 255};
    bool        clickable  = false;
};

struct MenuInfoBar {
    std::string labelGame;
    std::string valueGame;
    float       frac01   = 0.0f;
    sa::CRGBA   barColor = {225, 225, 230, 242};
};

class MenuInfoCard {
public:
    MenuInfoCard& SetBounds(float xPx, float yPx, float wPx, float hPx) {
        m_x = xPx; m_y = yPx; m_w = wPx; m_h = hPx;
        return *this;
    }
    MenuInfoCard& SetHeader(const std::string& titleGame, const std::string& badgeGame = "") {
        m_title = titleGame;
        m_badge = badgeGame;
        return *this;
    }
    MenuInfoCard& SetDescription(const std::string& descGame) {
        m_desc = descGame;
        return *this;
    }
    MenuInfoCard& SetFooterNote(const std::string& noteGame) {
        m_note = noteGame;
        return *this;
    }
    MenuInfoCard& SetHoveredRow(int rowIdx) {
        m_hoveredRow = rowIdx;
        return *this;
    }
    MenuInfoCard& SetFocused(bool focused) {
        m_focused = focused;
        return *this;
    }
    MenuInfoCard& AddRow(const std::string& leftGame, const std::string& rightGame,
                         sa::CRGBA rightColor = {204, 204, 208, 255}, bool clickable = false) {
        m_rows.push_back({leftGame, rightGame, rightColor, clickable});
        return *this;
    }
    MenuInfoCard& AddBar(const std::string& labelGame, const std::string& valueGame,
                         float frac01, sa::CRGBA barColor = {225, 225, 230, 242}) {
        m_bars.push_back({labelGame, valueGame, std::clamp(frac01, 0.0f, 1.0f), barColor});
        return *this;
    }
    MenuInfoCard& AddParagraph(const std::string& paraGame) {
        if (!paraGame.empty()) m_paragraphs.push_back(paraGame);
        return *this;
    }

    int HitTestRow(float mouseX, float mouseY) const {
        if (m_rows.empty()) return -1;
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return -1;
        if (mouseX < m_x + 2.0f * xScale || mouseX > m_x + m_w - 2.0f * xScale) return -1;

        const auto& th    = Theme();
        const float padX  = 9.0f * xScale;
        const float hdrH  = m_title.empty() ? 0.0f : (17.0f * sy);
        const float noteH = m_note.empty() ? 0.0f : (14.0f * sy);
        float curY        = m_y + hdrH + 7.0f * sy;
        const float maxY  = m_y + m_h - noteH - 5.0f * sy;
        const float innerW = std::max(20.0f, m_w - padX * 2.0f);

        if (!m_desc.empty() && curY < maxY) {
            const float fx = th.fontSubX * 0.96f * xScale;
            const float fy = th.fontSubY * 0.96f * sy;
            int lines = prim::MeasureWrappedLines(m_x + padX, curY, innerW, m_desc.c_str(), 1, fx, fy);
            curY += static_cast<float>(lines) * (10.5f * sy) + 6.0f * sy;
            if (!m_rows.empty() || !m_bars.empty() || !m_paragraphs.empty()) {
                curY += 3.0f * sy;
            }
        }
        for (size_t i = 0; i < m_bars.size(); ++i) {
            if (curY + 17.0f * sy > maxY) break;
            curY += 17.5f * sy;
        }
        for (size_t i = 0; i < m_rows.size(); ++i) {
            const float rowH = m_rows[i].clickable ? (16.5f * sy) : (13.5f * sy);
            if (curY + rowH > maxY) break;
            if (m_rows[i].clickable && mouseY >= curY - 1.5f * sy && mouseY <= curY + rowH - 1.5f * sy) {
                return static_cast<int>(i);
            }
            curY += rowH;
        }
        return -1;
    }

    void Render() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        const auto& th   = Theme();
        const float padX = 9.0f * xScale;
        const float hdrH = m_title.empty() ? 0.0f : (17.0f * sy);
        const float noteH = m_note.empty() ? 0.0f : (14.0f * sy);

        const sa::CRGBA effBorder = m_focused ? th.borderSubtle : WithAlpha(th.borderSubtle, 0.36f);
        const sa::CRGBA effHdrBg  = m_focused ? th.bgHeader     : BlendColor(th.bgBody, th.bgHeader, 0.40f, th.bgHeader.a);
        const sa::CRGBA effHdrTxt = m_focused ? th.textTitle    : DimInactiveColor(th.textTitle, th);
        const sa::CRGBA effBadge  = m_focused ? th.textCol      : DimInactiveColor(th.textCol, th);

        prim::FramedPanel infoFrame(m_x, m_y, m_w, m_h,
                                    th.bgBody, effBorder,
                                    th.borderThickness * xScale, th.borderThickness * sy);

        if (hdrH > 0.0f) {
            widget::Header(m_x, m_y, m_w, hdrH, padX, m_title, m_badge,
                           th.fontSubX * 1.02f * xScale, th.fontSubY * 1.02f * sy,
                           th.fontBadgeX * 1.08f * xScale, th.fontBadgeY * 1.08f * sy,
                           xScale, sy, effHdrBg, th.divider, effHdrTxt, effBadge, true, 0.34f);
            prim::FlushText();
        }

        float curY   = m_y + hdrH + 7.0f * sy;
        const float maxY = m_y + m_h - noteH - 5.0f * sy;
        const float innerW = std::max(20.0f, m_w - padX * 2.0f);

        // Optional summary description
        if (!m_desc.empty() && curY < maxY) {
            const float fx = th.fontSubX * 0.96f * xScale;
            const float fy = th.fontSubY * 0.96f * sy;
            int lines = prim::MeasureWrappedLines(m_x + padX, curY, innerW, m_desc.c_str(), 1, fx, fy);
            prim::WrappedText(m_x + padX, curY, innerW, m_desc.c_str(), 1, fx, fy,
                              m_focused ? th.textNormal : DimInactiveColor(th.textNormal, th));
            prim::FlushText();
            curY += static_cast<float>(lines) * (10.5f * sy) + 6.0f * sy;
            if (!m_rows.empty() || !m_bars.empty() || !m_paragraphs.empty()) {
                prim::Divider(m_x + padX, curY - 2.5f * sy, innerW, 0.6f * sy,
                              m_focused ? th.divider : WithAlpha(th.divider, 0.45f));
                curY += 3.0f * sy;
            }
        }

        // Progress bars (e.g. Player Stats / Progression XP / Skills)
        for (size_t i = 0; i < m_bars.size(); ++i) {
            const auto& b = m_bars[i];
            if (curY + 17.0f * sy > maxY) break;
            prim::Label(m_x + padX, curY, innerW * 0.68f, b.labelGame.c_str(),
                        1, th.fontSubX * 0.92f * xScale, th.fontSubY * 0.92f * sy, 1,
                        m_focused ? th.textNormal : DimInactiveColor(th.textNormal, th));
            if (!b.valueGame.empty()) {
                prim::Label(m_x + m_w - padX, curY, innerW * 0.30f, b.valueGame.c_str(),
                            1, th.fontSubX * 0.92f * xScale, th.fontSubY * 0.92f * sy, 2,
                            m_focused ? th.textSelected : DimInactiveColor(th.textSelected, th));
            }
            widget::ProgressBarProps bp{};
            bp.curFrac  = b.frac01;
            bp.prevFrac = b.frac01;
            bp.trackCol = m_focused ? th.barTrack : WithAlpha(th.barTrack, 0.45f);
            const bool isDefBar = (b.barColor.r == 225 && b.barColor.g == 225 && b.barColor.b == 230);
            const sa::CRGBA rawBar = isDefBar ? th.barFill : b.barColor;
            bp.fillCol  = m_focused ? rawBar : DimInactiveColor(rawBar, th);
            bp.gainCol  = th.barGain;
            bp.lossCol  = th.barLoss;
            bp.bonusCol = th.barBonus;
            widget::ProgressBar(m_x + padX, curY + 10.0f * sy, innerW, 3.6f * sy, bp);
            if ((i % 3u) == 2u) prim::FlushText();
            curY += 17.5f * sy;
        }
        if (!m_bars.empty()) prim::FlushText();

        // Key-value detail rows (optional clickable button-row presentation!)
        const sa::CRGBA browseTxt = BlendColor(th.textNormal, th.textSelected, 0.40f, 255);
        for (size_t i = 0; i < m_rows.size(); ++i) {
            const auto& r    = m_rows[i];
            const float rowH = r.clickable ? (16.5f * sy) : (13.5f * sy);
            if (curY + rowH > maxY) break;
            const bool isHov = m_focused && r.clickable && (static_cast<int>(i) == m_hoveredRow);

            const float boxY = curY - 1.2f * sy;
            const float boxH = r.clickable ? (rowH - 2.0f * sy) : rowH;
            if (r.clickable) {
                sa::CRGBA bg  = !m_focused ? BlendColor(th.bgBody, th.bgHeader, 0.35f, th.bgHeader.a)
                              : (isHov     ? SelectBrowseFill(th) : th.bgHeader);
                sa::CRGBA brd = !m_focused ? WithAlpha(th.borderSubtle, 0.35f)
                              : (isHov     ? WithAlpha(th.accentStrip, 0.65f) : WithAlpha(th.borderSubtle, 0.65f));
                prim::Panel(m_x + padX - 2.0f * xScale, boxY,
                            innerW + 4.0f * xScale, boxH, bg, brd,
                            0.55f * xScale, 0.55f * sy);
            } else if ((i & 1u) == 1u) {
                prim::Rect(m_x + 2.0f * xScale, boxY, m_w - 4.0f * xScale, boxH,
                           {255, 255, 255, static_cast<uint8_t>(m_focused ? 8 : 4)});
            }
            const bool isDefRight = (r.rightColor.r == 204 && r.rightColor.g == 204 && r.rightColor.b == 208);
            sa::CRGBA lCol = isHov ? browseTxt : th.textNormal;
            sa::CRGBA rCol = isHov ? browseTxt : (isDefRight ? th.textNormal : r.rightColor);
            if (!m_focused) {
                lCol = DimInactiveColor(lCol, th);
                rCol = DimInactiveColor(rCol, th);
            }
            const uint8_t rowStyle = (m_focused && (r.clickable || isHov)) ? 2 : 1;
            prim::LabelInBox(m_x + padX + (r.clickable ? 3.0f * xScale : 0.0f), boxY, boxH, innerW * 0.60f,
                             r.leftGame.c_str(), rowStyle, 0.50f, 12.5f, 20.5f, 1, lCol);
            prim::LabelInBox(m_x + m_w - padX - (r.clickable ? 3.0f * xScale : 0.0f), boxY, boxH, innerW * 0.36f,
                             r.rightGame.c_str(), rowStyle, 0.48f, 12.0f, 19.5f, 2, rCol);
            if ((i & 3u) == 3u) prim::FlushText();
            curY += rowH;
        }
        if (!m_rows.empty()) prim::FlushText();

        // Wrapped paragraphs (e.g. Brief log entries)
        for (size_t i = 0; i < m_paragraphs.size(); ++i) {
            if (curY + 12.0f * sy > maxY) break;
            const float fx = th.fontSubX * 0.92f * xScale;
            const float fy = th.fontSubY * 0.92f * sy;
            int lines = prim::MeasureWrappedLines(m_x + padX, curY, innerW, m_paragraphs[i].c_str(), 1, fx, fy);
            float blockH = static_cast<float>(lines) * (10.2f * sy);
            if (curY + blockH > maxY) break;
            const sa::CRGBA pCol = (i == 0) ? th.textSelected : th.textNormal;
            prim::WrappedText(m_x + padX, curY, innerW, m_paragraphs[i].c_str(), 1, fx, fy,
                              m_focused ? pCol : DimInactiveColor(pCol, th));
            prim::FlushText();
            curY += blockH + 5.5f * sy;
            if (i + 1 < m_paragraphs.size() && curY < maxY) {
                prim::Divider(m_x + padX, curY - 2.8f * sy, innerW, 0.55f * sy, WithAlpha(th.divider, 0.6f));
            }
        }

        // Optional bottom status note
        if (!m_note.empty()) {
            prim::Divider(m_x + padX, m_y + m_h - noteH, innerW, 0.6f * sy,
                          m_focused ? th.divider : WithAlpha(th.divider, 0.45f));
            prim::Label(m_x + padX, m_y + m_h - noteH + 3.0f * sy, innerW, m_note.c_str(),
                        1, th.fontBadgeX * 1.02f * xScale, th.fontBadgeY * 1.02f * sy, 1,
                        m_focused ? th.textCol : DimInactiveColor(th.textCol, th));
            prim::FlushText();
        }
    }

private:
    float                    m_x = 0.0f, m_y = 0.0f, m_w = 240.0f, m_h = 200.0f;
    std::string              m_title;
    std::string              m_badge;
    std::string              m_desc;
    std::string              m_note;
    int                      m_hoveredRow = -1;
    bool                     m_focused    = true;
    std::vector<MenuInfoRow> m_rows;
    std::vector<MenuInfoBar> m_bars;
    std::vector<std::string> m_paragraphs;
};

// 4b. BindingListPanel: Dumb Interactive Controls / Keybind Editor Panel (ETS 2 + GTA V Style)
// Supports unlimited rows, hoverable Trash delete buttons, "+ Add" row, sliders, < Value > cycles,
// AND live 3-second Hold Progress Bar along the bottom of capturing rows!
struct BindingListRow {
    std::string        labelUtf8;
    std::string        valueUtf8;
    modbus::VectorIcon leftIcon       = modbus::VectorIcon::None;
    sa::CRGBA          valueCol       = {204, 204, 208, 255};
    bool               canDelete      = false;
    bool               isAddBtn       = false;
    bool               isCyclable     = false;
    bool               hasSlider      = false;
    float              sliderFrac01   = 0.0f;
    bool               isCapturing    = false;
    float              holdProgress01 = 0.0f; // 0..1 smooth progress bar along bottom edge during 3s hold capture
};

class BindingListPanel : public InteractiveControl {
public:
    BindingListPanel() : InteractiveControl(CAP_LIST_FULL) {}

    BindingListPanel& SetBounds(float xPx, float yPx, float wPx, float hPx) {
        m_x = xPx; m_y = yPx; m_w = wPx; m_h = hPx;
        return *this;
    }
    BindingListPanel& SetHeader(const std::string& titleUtf8, const std::string& badgeUtf8 = "") {
        m_title = titleUtf8; m_badge = badgeUtf8;
        return *this;
    }
    BindingListPanel& SetSubheader(const std::string& noteUtf8) {
        m_sub = noteUtf8;
        return *this;
    }
    BindingListPanel& SetSelection(int selIdx, int hovIdx, bool hovDelete = false, bool focused = true) {
        m_selected  = selIdx;
        m_hovered   = hovIdx;
        m_hovDelete = hovDelete;
        m_focused   = focused;
        return *this;
    }
    BindingListPanel& SetScrollOffset(int firstVis) {
        m_scroll = std::max(0, firstVis);
        return *this;
    }
    BindingListPanel& ClearRows() { m_rows.clear(); return *this; }
    BindingListPanel& AddRow(const BindingListRow& r) { m_rows.push_back(r); return *this; }

    int GetMaxVisibleRows() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || m_h <= 0.0f) return 16;
        const float hdrH = m_title.empty() ? 0.0f : (17.0f * sy);
        const float subH = m_sub.empty()   ? 0.0f : (13.0f * sy);
        const float rowH = 18.5f * sy;
        return std::max(1, static_cast<int>((m_h - hdrH - subH - 8.0f * sy) / std::max(1.0f, rowH)));
    }

    int HitTestRow(float mouseX, float mouseY, bool* outHitDelete = nullptr, float* outSliderFrac = nullptr) const {
        if (outHitDelete)  *outHitDelete  = false;
        if (outSliderFrac) *outSliderFrac = -1.0f;
        if (m_rows.empty()) return -1;
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f) return -1;
        if (mouseX < m_x || mouseX > m_x + m_w) return -1;

        const float hdrH   = m_title.empty() ? 0.0f : (17.0f * sy);
        const float subH   = m_sub.empty()   ? 0.0f : (13.0f * sy);
        const float rowH   = 18.5f * sy;
        const float topY   = m_y + hdrH + subH + 3.0f * sy;
        const int   maxVis = GetMaxVisibleRows();
        if (mouseY < topY) return -1;

        int vis = static_cast<int>((mouseY - topY) / rowH);
        if (vis < 0 || vis >= maxVis) return -1;
        int idx = m_scroll + vis;
        if (idx < 0 || idx >= static_cast<int>(m_rows.size())) return -1;

        const bool needsScroll = (static_cast<int>(m_rows.size()) > maxVis);
        const float rightPad = needsScroll ? (13.0f * xScale) : (8.5f * xScale);
        if (m_rows[idx].canDelete) {
            const float delW = 16.0f * xScale;
            const float delX = m_x + m_w - rightPad - delW;
            if (mouseX >= delX - 2.0f * xScale && mouseX <= delX + delW + 4.0f * xScale) {
                if (outHitDelete) *outHitDelete = true;
            }
        }
        if (m_rows[idx].hasSlider && outSliderFrac) {
            const float barW = std::min(88.0f * xScale, m_w * 0.36f);
            const float barX = m_x + m_w - rightPad - barW;
            if (mouseX >= barX - 4.0f * xScale && mouseX <= barX + barW + 4.0f * xScale) {
                *outSliderFrac = std::clamp((mouseX - barX) / std::max(1.0f, barW), 0.0f, 1.0f);
            }
        }
        return idx;
    }

    void Render() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        const auto& th   = Theme();
        const float padX = 9.0f * xScale;
        const float hdrH = m_title.empty() ? 0.0f : (17.0f * sy);
        const float subH = m_sub.empty()   ? 0.0f : (13.0f * sy);
        const float rowH = 18.5f * sy;
        const int   totalItems  = static_cast<int>(m_rows.size());
        const int   maxVis      = GetMaxVisibleRows();
        const bool  needsScroll = (totalItems > maxVis);
        const float rightPad    = needsScroll ? (padX + 4.5f * xScale) : padX;

        // 1. Unified FramedPanel (strokes crisp outer border LAST; clearly dimmed when inactive!)
        const sa::CRGBA effBorder = m_focused ? th.borderSubtle : WithAlpha(th.borderSubtle, 0.34f);
        const sa::CRGBA effHdrBg  = m_focused ? th.bgHeader     : BlendColor(th.bgBody, th.bgHeader, 0.36f, th.bgHeader.a);
        const sa::CRGBA effHdrTxt = m_focused ? th.textTitle    : DimInactiveColor(th.textTitle, th);
        const sa::CRGBA effBadge  = m_focused ? th.textCol      : DimInactiveColor(th.textCol, th);
        const sa::CRGBA effSubTxt = m_focused ? th.textCol      : DimInactiveColor(th.textCol, th);

        prim::FramedPanel panelFrame(m_x, m_y, m_w, m_h,
                                     th.bgBody, effBorder,
                                     th.borderThickness * xScale, th.borderThickness * sy);

        if (hdrH > 0.0f) {
            widget::Header(m_x, m_y, m_w, hdrH, padX, m_title, m_badge,
                           th.fontSubX * 1.02f * xScale, th.fontSubY * 1.02f * sy,
                           th.fontBadgeX * 1.08f * xScale, th.fontBadgeY * 1.08f * sy,
                           xScale, sy, effHdrBg, th.divider, effHdrTxt, effBadge, true, 0.34f);
        }

        if (subH > 0.0f) {
            prim::LabelInBox(m_x + padX, m_y + hdrH + 1.0f * sy, subH, m_w - padX * 2.0f,
                             m_sub.c_str(), 1, 0.54f, 11.5f, 17.5f, 1, effSubTxt);
            prim::Divider(m_x + padX, m_y + hdrH + subH, m_w - padX * 2.0f, 0.6f * sy,
                          m_focused ? WithAlpha(th.divider, 0.6f) : WithAlpha(th.divider, 0.28f));
        }

        const float topY         = m_y + hdrH + subH + 3.0f * sy;
        const int   shownRows    = std::min(totalItems, maxVis);
        const float viewportH    = static_cast<float>(std::max(1, shownRows)) * rowH;
        static SmoothScrollState s_bindScroll{};
        const float visScroll    = needsScroll
            ? s_bindScroll.UpdateTargetScroll(m_scroll, totalItems, maxVis, m_x, m_y)
            : 0.0f;
        const int targetIntScroll = needsScroll ? s_bindScroll.intScroll : 0;

        float bmx = -10000.0f, bmy = -10000.0f;
        if (auto* imApi = modbus::GetImGui()) {
            imApi->getMouseState(&bmx, &bmy, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        }
        static HoverPriorityTracker s_bindHovPrio{};
        const int  validBindHov   = (m_focused && m_hovered >= 0 && m_hovered < totalItems) ? m_hovered : -1;
        const bool bindMouseOwns  = m_focused && s_bindHovPrio.Update(m_selected, validBindHov, totalItems, bmx, bmy);
        const int  visualSelIdx   = (bindMouseOwns && validBindHov >= 0) ? validBindHov : m_selected;
        const float fillW         = m_w - (needsScroll ? 6.0f : 2.0f) * xScale;
        const sa::CRGBA browseTx  = BlendColor(th.textNormal, th.textSelected, 0.58f, 255);

        prim::PushClipRect(m_x, topY, m_w, viewportH);

        // Smooth gliding selection bar inside active Right panel (last-input-wins + clamped to viewport slot!)
        if (m_focused && visualSelIdx >= 0 && visualSelIdx < totalItems && !m_rows[visualSelIdx].isCapturing) {
            static uint32_t s_bindGlideMs   = 0;
            static float    s_bindGlideY    = -1000.0f;
            static int      s_bindLastCount = -1;
            const uint32_t nowMs   = GetTickCount();
            const float targetSlot = std::clamp(static_cast<float>(visualSelIdx - targetIntScroll),
                                                0.0f, static_cast<float>(std::max(0, shownRows - 1)));
            const float targetY    = topY + targetSlot * rowH;
            if (s_bindGlideMs == 0 || (nowMs - s_bindGlideMs) > 220u ||
                totalItems != s_bindLastCount || std::fabs(targetY - s_bindGlideY) > rowH * 4.5f)
            {
                s_bindGlideY = targetY;
            } else {
                const float dt = std::clamp(static_cast<float>(nowMs - s_bindGlideMs) * 0.001f, 0.001f, 0.05f);
                const float k  = 1.0f - std::exp(-dt * 24.0f);
                s_bindGlideY += (targetY - s_bindGlideY) * k;
            }
            s_bindGlideMs   = nowMs;
            s_bindLastCount = totalItems;

            const auto& vr = m_rows[visualSelIdx];
            prim::Rect(m_x + 1.0f * xScale, s_bindGlideY, fillW, rowH, SelectBrowseFill(th), std::min(th.rounding, 3.0f));
            prim::AccentStrip(m_x + 1.0f * xScale, s_bindGlideY + 1.0f * sy, 1.9f * xScale, rowH - 2.0f * sy,
                              WithAlpha(vr.isAddBtn ? th.textSuccess : th.accentStrip, 0.78f));
        }

        const int firstDraw = std::max(0, static_cast<int>(std::floor(visScroll)));
        const int lastDraw  = std::min(totalItems - 1, static_cast<int>(std::ceil(visScroll)) + maxVis);

        for (int i = firstDraw; i <= lastDraw; ++i) {
            const float ry = topY + (static_cast<float>(i) - visScroll) * rowH;
            if (ry + rowH <= topY || ry >= topY + viewportH) continue;

            const auto& r       = m_rows[i];
            const bool isSel    = m_focused && (i == visualSelIdx);
            const bool isBright = r.isCapturing;

            if (r.isCapturing) {
                prim::Rect(m_x + 1.0f * xScale, ry, fillW, rowH, sa::CRGBA{108, 84, 24, 185}, std::min(th.rounding, 3.0f));
                prim::AccentStrip(m_x + 1.0f * xScale, ry + 1.0f * sy, 2.5f * xScale, rowH - 2.0f * sy, th.textWarning);
            } else if (!isSel && (i & 1) == 1) {
                prim::Rect(m_x + 1.0f * xScale, ry, fillW, rowH, {255, 255, 255, static_cast<uint8_t>(m_focused ? 7 : 3)});
            }

            // Left icon + label
            float lx = m_x + padX + (isSel ? 2.5f * xScale : 0.0f);
            if (r.leftIcon != modbus::VectorIcon::None) {
                const float iSz = std::clamp(rowH * 0.50f, 12.0f, 18.0f);
                sa::CRGBA iCol = r.isCapturing ? th.textWarning
                               : (r.isAddBtn   ? th.textSuccess
                               : (isSel        ? th.accentStrip : th.textCol));
                if (!m_focused) iCol = DimInactiveColor(iCol, th);
                prim::VectorIcon(r.leftIcon, lx + iSz * 0.45f, ry + rowH * 0.5f, iSz, iCol);
                lx += iSz + 5.0f * xScale;
            }

            const float delReserve = r.canDelete ? (20.0f * xScale) : 0.0f;
            const bool  hasRight   = r.hasSlider || !r.valueUtf8.empty();
            const float leftMaxW   = hasRight ? (m_w * 0.52f - (lx - m_x)) : (m_w - (lx - m_x) - rightPad - delReserve);
            sa::CRGBA   leftCol    = r.isCapturing ? th.textWarning
                                   : (r.isAddBtn   ? (isSel ? th.textSelected : th.textSuccess)
                                   : (isSel        ? browseTx : th.textNormal));
            if (!m_focused) leftCol = DimInactiveColor(leftCol, th);

            prim::LabelInBox(lx, ry, rowH, std::max(24.0f, leftMaxW),
                             r.labelUtf8.c_str(), (m_focused && (isSel || r.isCapturing || r.isAddBtn)) ? 2 : 1,
                             0.46f, 13.0f, 21.0f, 1, leftCol);

            // Right value / slider / cycle arrows
            const float valRightX = m_x + m_w - rightPad - delReserve;
            if (r.hasSlider) {
                const float barW = std::min(88.0f * xScale, m_w * 0.36f);
                const float barH = 3.8f * sy;
                const float barX = valRightX - barW;
                const float barY = ry + (rowH - barH) * 0.5f;
                widget::ProgressBarProps bp{};
                bp.curFrac  = std::clamp(r.sliderFrac01, 0.0f, 1.0f);
                bp.prevFrac = bp.curFrac;
                bp.trackCol = m_focused ? th.barTrack : WithAlpha(th.barTrack, 0.40f);
                bp.fillCol  = !m_focused ? DimInactiveColor(th.barFill, th)
                                         : (isSel ? th.accentStrip : th.barFill);
                bp.gainCol  = th.barGain;
                bp.lossCol  = th.barLoss;
                bp.bonusCol = th.barBonus;
                widget::ProgressBar(barX, barY, barW, barH, bp);
            } else if (!r.valueUtf8.empty()) {
                const bool isDefCol = (r.valueCol.r == 204 && r.valueCol.g == 204 && r.valueCol.b == 208);
                sa::CRGBA rCol = r.isCapturing ? th.textWarning
                               : (isSel        ? (isDefCol ? browseTx : r.valueCol)
                               : (isDefCol     ? th.textNormal : r.valueCol));
                if (!m_focused) rCol = DimInactiveColor(rCol, th);
                if (r.isCyclable) {
                    sa::CRGBA arrCol = isSel ? th.accentStrip : WithAlpha(th.textCol, 0.62f);
                    if (!m_focused) arrCol = DimInactiveColor(arrCol, th);
                    const float arrW   = 10.0f * xScale;
                    const float maxVW  = std::max(24.0f, m_w * 0.42f - rightPad - arrW * 2.2f);
                    const float valPx  = std::clamp(rowH * 0.43f, 12.0f, 19.5f);
                    auto* imApi        = modbus::GetImGui();
                    const float rawVW  = (imApi && imApi->measureTextWidth)
                        ? imApi->measureTextWidth(r.valueUtf8.c_str(), static_cast<uint8_t>(isSel ? 1 : 0), valPx)
                        : (static_cast<float>(r.valueUtf8.size()) * valPx * 0.55f);
                    const float vw     = std::min(maxVW, rawVW);
                    prim::LabelInBox(valRightX, ry, rowH, arrW, "\xE2\x80\xBA", 2, 0.54f, 13.5f, 22.0f, 2, arrCol);
                    prim::LabelInBox(valRightX - arrW, ry, rowH, maxVW, r.valueUtf8.c_str(), isSel ? 2 : 1, 0.43f, 12.0f, 19.5f, 2, rCol);
                    prim::LabelInBox(valRightX - arrW - vw - 4.0f * xScale, ry, rowH, arrW, "\xE2\x80\xB9", 2, 0.54f, 13.5f, 22.0f, 2, arrCol);
                } else {
                    prim::LabelInBox(valRightX, ry, rowH, m_w * 0.46f - rightPad - delReserve,
                                     r.valueUtf8.c_str(), (m_focused && (isSel || isBright)) ? 2 : 1, 0.43f, 12.0f, 19.5f, 2, rCol);
                }
            }

            // Hoverable / clickable red Trash delete icon on removable bindings/modifiers!
            if (r.canDelete && !r.isCapturing) {
                const float delW  = 15.0f * xScale;
                const float delX  = m_x + m_w - rightPad - delW;
                const bool  hot   = m_focused && (i == m_hovered && m_hovDelete);
                const float btnH  = rowH - 4.0f * sy;
                const float btnY  = ry + 2.0f * sy;
                if (hot || isSel) {
                    prim::Rect(delX, btnY, delW, btnH,
                               hot ? WithAlpha(th.textDanger, 0.35f) : WithAlpha(th.textDanger, 0.14f), 3.0f);
                }
                sa::CRGBA tCol = hot ? th.textDanger : (isSel ? WithAlpha(th.textDanger, 0.85f) : WithAlpha(th.textCol, 0.50f));
                if (!m_focused) tCol = DimInactiveColor(tCol, th);
                prim::VectorIcon(modbus::VectorIcon::Trash, delX + delW * 0.5f, ry + rowH * 0.5f,
                                 std::clamp(rowH * 0.44f, 11.0f, 16.0f), tCol);
            }

            // Smooth 3-Second Hold Progress Bar along bottom edge of capturing row (ETS 2 style!)
            if (r.isCapturing && r.holdProgress01 > 0.005f) {
                const float p01  = std::clamp(r.holdProgress01, 0.0f, 1.0f);
                const float barH = std::max(3.0f, 2.6f * sy);
                const float barY = ry + rowH - barH - 0.5f;
                const float bx   = m_x + 3.5f * xScale;
                const float bw   = std::max(10.0f, fillW - 4.5f * xScale);
                prim::Rect(bx, barY, bw, barH, th.barTrack, 1.5f);
                const sa::CRGBA pCol = (p01 > 0.80f) ? th.textSuccess : th.textWarning;
                prim::Rect(bx, barY, bw * p01, barH, pCol, 1.5f);
            }
        }

        prim::PopClipRect();

        // Scrollbar when rows exceed visible capacity (smoothly follows visScroll!)
        if (needsScroll && totalItems > maxVis) {
            const float sbW     = 2.2f * xScale;
            const float sbX     = m_x + m_w - sbW - 2.0f * xScale;
            const float sbY     = topY + 1.0f * sy;
            const float sbH     = std::max(16.0f * sy, static_cast<float>(maxVis) * rowH - 2.0f * sy);
            const float visFrac = static_cast<float>(maxVis) / static_cast<float>(totalItems);
            const float thumbH  = std::max(10.0f * sy, sbH * visFrac);
            const float maxScr  = static_cast<float>(std::max(1, totalItems - maxVis));
            const float posFrac = std::clamp(visScroll / maxScr, 0.0f, 1.0f);
            const float thumbY  = sbY + (sbH - thumbH) * posFrac;
            prim::Rect(sbX, sbY, sbW, sbH, th.barTrack);
            prim::Rect(sbX, thumbY, sbW, thumbH, th.borderSubtle);
        }
    }

private:
    float                       m_x = 0.0f, m_y = 0.0f, m_w = 0.0f, m_h = 0.0f;
    std::string                 m_title;
    std::string                 m_badge;
    std::string                 m_sub;
    int                         m_selected  = 0;
    int                         m_hovered   = -1;
    bool                        m_hovDelete = false;
    bool                        m_focused   = true;
    int                         m_scroll    = 0;
    std::vector<BindingListRow> m_rows;
};

// 4c. ConfigListPanel: Dumb scrollable settings list supporting group headers,
//     toggles, sliders + numeric readout, clickable ‹ Value › cyclers, color swatches,
//     dirty indicators, and action buttons (for Mod Configurator & future settings pages).
struct ConfigRow {
    std::string        labelUtf8;
    std::string        valueUtf8;
    sa::CRGBA          valueCol       = {204, 204, 208, 255};
    modbus::VectorIcon leftIcon       = modbus::VectorIcon::None;
    bool               isGroupHeader  = false;
    bool               isToggle       = false;
    bool               toggleOn       = false;
    bool               isCyclable     = false;
    bool               hasSlider      = false;
    float              sliderFrac01   = 0.0f;
    bool               hasSwatch      = false;
    sa::CRGBA          swatchCol      = {255, 255, 255, 255};
    bool               isDirty        = false;
    bool               isRestartTag   = false;
    bool               isActionBtn    = false;
    bool               isDangerBtn    = false;
    bool               isDisabled     = false;
};

class ConfigListPanel : public InteractiveControl {
public:
    ConfigListPanel() : InteractiveControl(CAP_LIST_FULL) {}

    ConfigListPanel& SetBounds(float xPx, float yPx, float wPx, float hPx) {
        m_x = xPx; m_y = yPx; m_w = wPx; m_h = hPx;
        return *this;
    }
    ConfigListPanel& SetHeader(const std::string& titleUtf8, const std::string& badgeUtf8 = "") {
        m_title = titleUtf8; m_badge = badgeUtf8;
        return *this;
    }
    ConfigListPanel& SetSubheader(const std::string& noteUtf8) {
        m_sub = noteUtf8;
        return *this;
    }
    ConfigListPanel& SetSelection(int selIdx, int hovIdx, bool focused = true) {
        m_selected = selIdx;
        m_hovered  = hovIdx;
        m_focused  = focused;
        return *this;
    }
    ConfigListPanel& SetScrollOffset(int firstVis) {
        m_scroll = std::max(0, firstVis);
        return *this;
    }
    ConfigListPanel& ClearRows() { m_rows.clear(); return *this; }
    ConfigListPanel& AddRow(const ConfigRow& r) { m_rows.push_back(r); return *this; }
    int RowCount() const { return static_cast<int>(m_rows.size()); }

    int GetMaxVisibleRows() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || m_h <= 0.0f) return 12;
        const float hdrH = m_title.empty() ? 0.0f : (16.5f * sy);
        const float subH = m_sub.empty()   ? 0.0f : (12.5f * sy);
        const float rowH = 18.0f * sy;
        return std::max(1, static_cast<int>((m_h - hdrH - subH - 7.0f * sy) / std::max(1.0f, rowH)));
    }

    // Returns row index or -1. Optional outputs:
    //   outSliderFrac: [0..1] if click/hover is inside slider bar
    //   outArrowDir:   -1 (left chevron), +1 (right chevron), 0 (elsewhere)
    int HitTestRow(float mouseX, float mouseY, float* outSliderFrac = nullptr, int* outArrowDir = nullptr) const {
        if (outSliderFrac) *outSliderFrac = -1.0f;
        if (outArrowDir)   *outArrowDir   = 0;
        if (m_rows.empty()) return -1;
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f) return -1;
        if (mouseX < m_x || mouseX > m_x + m_w) return -1;

        const float hdrH   = m_title.empty() ? 0.0f : (16.5f * sy);
        const float subH   = m_sub.empty()   ? 0.0f : (12.5f * sy);
        const float rowH   = 18.0f * sy;
        const float topY   = m_y + hdrH + subH + 3.0f * sy;
        const int   maxVis = GetMaxVisibleRows();
        if (mouseY < topY) return -1;

        int vis = static_cast<int>((mouseY - topY) / rowH);
        if (vis < 0 || vis >= maxVis) return -1;
        int idx = m_scroll + vis;
        if (idx < 0 || idx >= static_cast<int>(m_rows.size())) return -1;
        if (m_rows[idx].isGroupHeader) return -1;

        const bool  needsScroll = (static_cast<int>(m_rows.size()) > maxVis);
        const float rightPad    = needsScroll ? (13.0f * xScale) : (8.5f * xScale);
        const float valRightX   = m_x + m_w - rightPad;

        if (m_rows[idx].hasSlider && outSliderFrac) {
            const float numW = 34.0f * xScale;
            const float barW = std::min(78.0f * xScale, m_w * 0.28f);
            const float barX = valRightX - numW - barW;
            if (mouseX >= barX - 4.0f * xScale && mouseX <= barX + barW + 4.0f * xScale) {
                *outSliderFrac = std::clamp((mouseX - barX) / std::max(1.0f, barW), 0.0f, 1.0f);
            }
        } else if (m_rows[idx].isCyclable && outArrowDir) {
            const float arrW = 14.0f * xScale;
            if (mouseX >= valRightX - arrW && mouseX <= valRightX + 4.0f * xScale) {
                *outArrowDir = 1;
            } else if (mouseX >= m_x + m_w * 0.52f && mouseX < valRightX - arrW) {
                // Left half of the value box triggers previous option
                const float midX = valRightX - std::min(54.0f * xScale, m_w * 0.20f);
                if (mouseX <= midX) *outArrowDir = -1;
            }
        }
        return idx;
    }

    void Render() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        const auto& th   = Theme();
        const float padX = 9.0f * xScale;
        const float hdrH = m_title.empty() ? 0.0f : (16.5f * sy);
        const float subH = m_sub.empty()   ? 0.0f : (12.5f * sy);
        const float rowH = 18.0f * sy;
        const int   totalItems  = static_cast<int>(m_rows.size());
        const int   maxVis      = GetMaxVisibleRows();
        const bool  needsScroll = (totalItems > maxVis);
        const float rightPad    = needsScroll ? (padX + 4.5f * xScale) : padX;

        const sa::CRGBA effBorder = m_focused ? th.borderSubtle : WithAlpha(th.borderSubtle, 0.34f);
        const sa::CRGBA effHdrBg  = m_focused ? th.bgHeader     : BlendColor(th.bgBody, th.bgHeader, 0.36f, th.bgHeader.a);
        const sa::CRGBA effHdrTxt = m_focused ? th.textTitle    : DimInactiveColor(th.textTitle, th);
        const sa::CRGBA effBadge  = m_focused ? th.textCol      : DimInactiveColor(th.textCol, th);
        const sa::CRGBA effSubTxt = m_focused ? th.textCol      : DimInactiveColor(th.textCol, th);

        prim::FramedPanel panelFrame(m_x, m_y, m_w, m_h,
                                     th.bgBody, effBorder,
                                     th.borderThickness * xScale, th.borderThickness * sy);

        if (hdrH > 0.0f) {
            widget::Header(m_x, m_y, m_w, hdrH, padX, m_title, m_badge,
                           th.fontSubX * 1.00f * xScale, th.fontSubY * 1.00f * sy,
                           th.fontBadgeX * 1.04f * xScale, th.fontBadgeY * 1.04f * sy,
                           xScale, sy, effHdrBg, th.divider, effHdrTxt, effBadge, true, 0.34f);
        }

        if (subH > 0.0f) {
            prim::LabelInBox(m_x + padX, m_y + hdrH + 0.8f * sy, subH, m_w - padX * 2.0f,
                             m_sub.c_str(), 1, 0.54f, 11.0f, 16.5f, 1, effSubTxt);
            prim::Divider(m_x + padX, m_y + hdrH + subH, m_w - padX * 2.0f, 0.6f * sy,
                          m_focused ? WithAlpha(th.divider, 0.55f) : WithAlpha(th.divider, 0.26f));
        }

        const float topY         = m_y + hdrH + subH + 3.0f * sy;
        const int   shownRows    = std::min(totalItems, maxVis);
        const float viewportH    = static_cast<float>(std::max(1, shownRows)) * rowH;
        static SmoothScrollState s_cfgScroll{};
        const float visScroll    = needsScroll
            ? s_cfgScroll.UpdateTargetScroll(m_scroll, totalItems, maxVis, m_x, m_y)
            : 0.0f;
        const int targetIntScroll = needsScroll ? s_cfgScroll.intScroll : 0;

        float cmx = -10000.0f, cmy = -10000.0f;
        if (auto* imApi = modbus::GetImGui()) {
            imApi->getMouseState(&cmx, &cmy, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        }
        static HoverPriorityTracker s_cfgHovPrio{};
        const int  validHov     = (m_focused && m_hovered >= 0 && m_hovered < totalItems && !m_rows[m_hovered].isGroupHeader) ? m_hovered : -1;
        const bool mouseOwns    = m_focused && s_cfgHovPrio.Update(m_selected, validHov, totalItems, cmx, cmy);
        const int  visualSelIdx = (mouseOwns && validHov >= 0) ? validHov : m_selected;
        const float fillW       = m_w - (needsScroll ? 6.0f : 2.0f) * xScale;
        const sa::CRGBA browseTx = BlendColor(th.textNormal, th.textSelected, 0.58f, 255);

        prim::PushClipRect(m_x, topY, m_w, viewportH);

        // Smooth gliding selection bar
        if (m_focused && visualSelIdx >= 0 && visualSelIdx < totalItems && !m_rows[visualSelIdx].isGroupHeader) {
            static uint32_t s_cfgGlideMs   = 0;
            static float    s_cfgGlideY    = -1000.0f;
            static int      s_cfgLastCount = -1;
            const uint32_t nowMs   = GetTickCount();
            const float targetSlot = std::clamp(static_cast<float>(visualSelIdx - targetIntScroll),
                                                0.0f, static_cast<float>(std::max(0, shownRows - 1)));
            const float targetY    = topY + targetSlot * rowH;
            if (s_cfgGlideMs == 0 || (nowMs - s_cfgGlideMs) > 220u ||
                totalItems != s_cfgLastCount || std::fabs(targetY - s_cfgGlideY) > rowH * 4.5f) {
                s_cfgGlideY = targetY;
            } else {
                const float dt = std::clamp(static_cast<float>(nowMs - s_cfgGlideMs) * 0.001f, 0.001f, 0.05f);
                const float k  = 1.0f - std::exp(-dt * 24.0f);
                s_cfgGlideY += (targetY - s_cfgGlideY) * k;
            }
            s_cfgGlideMs   = nowMs;
            s_cfgLastCount = totalItems;

            const auto& vr = m_rows[visualSelIdx];
            sa::CRGBA stripCol = vr.isDisabled  ? th.textDisabled
                               : (vr.isDangerBtn ? th.textDanger
                               : (vr.isActionBtn ? th.textSuccess : th.accentStrip));
            prim::Rect(m_x + 1.0f * xScale, s_cfgGlideY, fillW, rowH,
                       vr.isDisabled ? SelectHoverFill(th) : SelectBrowseFill(th), std::min(th.rounding, 3.0f));
            prim::AccentStrip(m_x + 1.0f * xScale, s_cfgGlideY + 1.0f * sy, 1.9f * xScale, rowH - 2.0f * sy,
                              WithAlpha(stripCol, vr.isDisabled ? 0.45f : 0.84f));
        }

        const int firstDraw = std::max(0, static_cast<int>(std::floor(visScroll)));
        const int lastDraw  = std::min(totalItems - 1, static_cast<int>(std::ceil(visScroll)) + maxVis);

        for (int i = firstDraw; i <= lastDraw; ++i) {
            const float ry = topY + (static_cast<float>(i) - visScroll) * rowH;
            if (ry + rowH <= topY || ry >= topY + viewportH) continue;

            const auto& r = m_rows[i];

            // Non-selectable Group Header row
            if (r.isGroupHeader) {
                prim::Rect(m_x + 1.0f * xScale, ry + 1.5f * sy, fillW, rowH - 3.0f * sy,
                           WithAlpha(th.bgHeader, m_focused ? 0.55f : 0.30f), 2.0f);
                sa::CRGBA gCol = m_focused ? th.accentStrip : DimInactiveColor(th.accentStrip, th);
                prim::LabelInBox(m_x + padX, ry + 1.0f * sy, rowH - 2.0f * sy, m_w - padX * 2.0f,
                                 r.labelUtf8.c_str(), 2, 0.44f, 11.5f, 17.5f, 1, WithAlpha(gCol, 0.90f));
                prim::Divider(m_x + padX, ry + rowH - 1.2f * sy, m_w - padX * 2.0f, 0.6f * sy,
                              WithAlpha(th.divider, m_focused ? 0.45f : 0.22f));
                continue;
            }

            const bool isSel = m_focused && (i == visualSelIdx);
            if (!isSel && (i & 1) == 1) {
                prim::Rect(m_x + 1.0f * xScale, ry, fillW, rowH, {255, 255, 255, static_cast<uint8_t>(m_focused ? 7 : 3)});
            }

            // Left icon + dirty dot + label
            float lx = m_x + padX + (isSel ? 2.5f * xScale : 0.0f);
            if (r.leftIcon != modbus::VectorIcon::None) {
                const float iSz = std::clamp(rowH * 0.48f, 11.5f, 17.0f);
                sa::CRGBA iCol = r.isDisabled  ? th.textDisabled
                               : (r.isDangerBtn ? th.textDanger
                               : (r.isActionBtn ? th.textSuccess
                               : (isSel ? th.accentStrip : th.textCol)));
                if (!m_focused) iCol = DimInactiveColor(iCol, th);
                prim::VectorIcon(r.leftIcon, lx + iSz * 0.45f, ry + rowH * 0.5f, iSz, iCol);
                lx += iSz + 4.5f * xScale;
            }
            if (r.isDirty) {
                prim::Disc(lx + 2.2f * xScale, ry + rowH * 0.5f, 2.1f * xScale, 10, th.textWarning);
                lx += 6.5f * xScale;
            }

            const bool  hasRight = r.isToggle || r.hasSlider || r.hasSwatch || !r.valueUtf8.empty();
            const float leftMaxW = hasRight ? (m_w * 0.54f - (lx - m_x)) : (m_w - (lx - m_x) - rightPad);
            sa::CRGBA   leftCol  = r.isDisabled  ? th.textDisabled
                                 : (r.isDangerBtn ? (isSel ? th.textSelected : th.textDanger)
                                 : (r.isActionBtn ? (isSel ? th.textSelected : th.textSuccess)
                                 : (isSel ? browseTx : th.textNormal)));
            if (!m_focused) leftCol = DimInactiveColor(leftCol, th);

            prim::LabelInBox(lx, ry, rowH, std::max(24.0f, leftMaxW),
                             r.labelUtf8.c_str(), (m_focused && (isSel || r.isActionBtn)) ? 2 : 1,
                             0.45f, 12.5f, 20.0f, 1, leftCol);

            // Right control area
            const float valRightX = m_x + m_w - rightPad;

            if (r.isToggle) {
                const float pillW = 30.0f * xScale;
                const float pillH = rowH - 5.5f * sy;
                const float pillX = valRightX - pillW;
                const float pillY = ry + (rowH - pillH) * 0.5f;
                sa::CRGBA bg = r.toggleOn ? WithAlpha(th.textSuccess, m_focused ? 0.28f : 0.14f)
                                          : WithAlpha(th.barTrack,    m_focused ? 0.72f : 0.40f);
                sa::CRGBA bd = r.toggleOn ? WithAlpha(th.textSuccess, m_focused ? 0.78f : 0.36f)
                                          : WithAlpha(th.borderSubtle, m_focused ? 0.48f : 0.24f);
                sa::CRGBA tx = r.toggleOn ? th.textSuccess : th.textCol;
                if (!m_focused || r.isDisabled) tx = DimInactiveColor(tx, th);
                prim::Panel(pillX, pillY, pillW, pillH, bg, bd, 0.75f * xScale, 0.75f * sy);
                prim::LabelInBox(pillX + pillW * 0.5f, pillY, pillH, pillW - 4.0f * xScale,
                                 r.valueUtf8.c_str(), 2, 0.56f, 11.0f, 16.5f, 0, tx);
            } else if (r.hasSlider) {
                const float numW = 34.0f * xScale;
                const float barW = std::min(78.0f * xScale, m_w * 0.28f);
                const float barH = 3.8f * sy;
                const float barX = valRightX - numW - barW;
                const float barY = ry + (rowH - barH) * 0.5f;
                widget::ProgressBarProps bp{};
                bp.curFrac  = std::clamp(r.sliderFrac01, 0.0f, 1.0f);
                bp.prevFrac = bp.curFrac;
                bp.trackCol = m_focused ? th.barTrack : WithAlpha(th.barTrack, 0.40f);
                bp.fillCol  = !m_focused ? DimInactiveColor(th.barFill, th)
                                         : (isSel ? th.accentStrip : th.barFill);
                bp.gainCol  = th.barGain;
                bp.lossCol  = th.barLoss;
                bp.bonusCol = th.barBonus;
                widget::ProgressBar(barX, barY, barW, barH, bp);

                sa::CRGBA nCol = isSel ? browseTx : th.textNormal;
                if (!m_focused || r.isDisabled) nCol = DimInactiveColor(nCol, th);
                prim::LabelInBox(valRightX, ry, rowH, numW - 2.0f * xScale,
                                 r.valueUtf8.c_str(), isSel ? 2 : 1, 0.42f, 11.5f, 18.0f, 2, nCol);
            } else if (r.hasSwatch) {
                const float swSz = rowH - 6.0f * sy;
                const float swX  = valRightX - swSz;
                const float swY  = ry + (rowH - swSz) * 0.5f;
                prim::Panel(swX, swY, swSz, swSz, r.swatchCol, th.borderSubtle, 0.7f * xScale, 0.7f * sy);
                sa::CRGBA rCol = isSel ? browseTx : th.textNormal;
                if (!m_focused || r.isDisabled) rCol = DimInactiveColor(rCol, th);
                prim::LabelInBox(swX - 4.0f * xScale, ry, rowH, m_w * 0.36f,
                                 r.valueUtf8.c_str(), isSel ? 2 : 1, 0.41f, 11.0f, 17.5f, 2, rCol);
            } else if (!r.valueUtf8.empty()) {
                const bool isDefCol = (r.valueCol.r == 204 && r.valueCol.g == 204 && r.valueCol.b == 208);
                sa::CRGBA rCol = r.isDisabled ? th.textDisabled
                               : (isSel ? (isDefCol ? browseTx : r.valueCol)
                                        : (isDefCol ? th.textNormal : r.valueCol));
                if (!m_focused) rCol = DimInactiveColor(rCol, th);
                if (r.isCyclable) {
                    sa::CRGBA arrCol = isSel ? th.accentStrip : WithAlpha(th.textCol, 0.62f);
                    if (!m_focused) arrCol = DimInactiveColor(arrCol, th);
                    const float arrW  = 10.0f * xScale;
                    const float maxVW = std::max(24.0f, m_w * 0.40f - rightPad - arrW * 2.2f);
                    const float valPx = std::clamp(rowH * 0.42f, 11.5f, 19.0f);
                    auto* imApi       = modbus::GetImGui();
                    const float rawVW = (imApi && imApi->measureTextWidth)
                        ? imApi->measureTextWidth(r.valueUtf8.c_str(), static_cast<uint8_t>(isSel ? 1 : 0), valPx)
                        : (static_cast<float>(r.valueUtf8.size()) * valPx * 0.55f);
                    const float vw = std::min(maxVW, rawVW);
                    prim::LabelInBox(valRightX, ry, rowH, arrW, "\xE2\x80\xBA", 2, 0.54f, 13.0f, 21.0f, 2, arrCol);
                    prim::LabelInBox(valRightX - arrW, ry, rowH, maxVW, r.valueUtf8.c_str(), isSel ? 2 : 1, 0.42f, 11.5f, 19.0f, 2, rCol);
                    prim::LabelInBox(valRightX - arrW - vw - 4.0f * xScale, ry, rowH, arrW, "\xE2\x80\xB9", 2, 0.54f, 13.0f, 21.0f, 2, arrCol);
                } else {
                    prim::LabelInBox(valRightX, ry, rowH, m_w * 0.42f - rightPad,
                                     r.valueUtf8.c_str(), (m_focused && isSel) ? 2 : 1, 0.42f, 11.5f, 19.0f, 2, rCol);
                }
            }
        }

        prim::PopClipRect();

        // Scrollbar
        if (needsScroll && totalItems > maxVis) {
            const float sbW     = 2.2f * xScale;
            const float sbX     = m_x + m_w - sbW - 2.0f * xScale;
            const float sbY     = topY + 1.0f * sy;
            const float sbH     = std::max(16.0f * sy, static_cast<float>(maxVis) * rowH - 2.0f * sy);
            const float visFrac = static_cast<float>(maxVis) / static_cast<float>(totalItems);
            const float thumbH  = std::max(10.0f * sy, sbH * visFrac);
            const float maxScr  = static_cast<float>(std::max(1, totalItems - maxVis));
            const float posFrac = std::clamp(visScroll / maxScr, 0.0f, 1.0f);
            const float thumbY  = sbY + (sbH - thumbH) * posFrac;
            prim::Rect(sbX, sbY, sbW, sbH, th.barTrack);
            prim::Rect(sbX, thumbY, sbW, thumbH, th.borderSubtle);
        }
    }

private:
    float                  m_x = 0.0f, m_y = 0.0f, m_w = 0.0f, m_h = 0.0f;
    std::string            m_title;
    std::string            m_badge;
    std::string            m_sub;
    int                    m_selected = 0;
    int                    m_hovered  = -1;
    bool                   m_focused  = true;
    int                    m_scroll   = 0;
    std::vector<ConfigRow> m_rows;
};

// 4d. DescriptionPanel: Dumb presentational context box (for INI comments, metadata,
//     and live-reload status banner below ConfigListPanel).
class DescriptionPanel {
public:
    DescriptionPanel& SetBounds(float xPx, float yPx, float wPx, float hPx) {
        m_x = xPx; m_y = yPx; m_w = wPx; m_h = hPx;
        return *this;
    }
    DescriptionPanel& SetHeader(const std::string& titleUtf8,
                                const std::string& badgeUtf8 = "",
                                sa::CRGBA badgeCol = {175, 175, 180, 255}) {
        m_title    = titleUtf8;
        m_badge    = badgeUtf8;
        m_badgeCol = badgeCol;
        return *this;
    }
    DescriptionPanel& SetMeta(const std::string& metaUtf8) {
        m_meta = metaUtf8;
        return *this;
    }
    DescriptionPanel& SetBody(const std::string& bodyUtf8) {
        m_body = bodyUtf8;
        return *this;
    }
    DescriptionPanel& SetFooter(const std::string& footerUtf8,
                                sa::CRGBA footerCol = {175, 175, 180, 255}) {
        m_footer    = footerUtf8;
        m_footerCol = footerCol;
        return *this;
    }

    void Render() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f || m_h < 24.0f) return;

        const auto& th   = Theme();
        const float padX = 9.0f * xScale;
        const float hdrH = 15.0f * sy;
        const float ftrH = m_footer.empty() ? 0.0f : (13.0f * sy);

        prim::FramedPanel frame(m_x, m_y, m_w, m_h,
                                th.bgBody, WithAlpha(th.borderSubtle, 0.72f),
                                th.borderThickness * xScale, th.borderThickness * sy);

        widget::Header(m_x, m_y, m_w, hdrH, padX, m_title, m_badge,
                       th.fontSubX * 0.90f * xScale, th.fontSubY * 0.90f * sy,
                       th.fontBadgeX * 0.98f * xScale, th.fontBadgeY * 0.98f * sy,
                       xScale, sy, th.bgHeader, th.divider, th.textTitle, m_badgeCol, true, 0.36f);

        float curY = m_y + hdrH + 3.5f * sy;
        const float maxBodyY = m_y + m_h - ftrH - 3.5f * sy;

        prim::PushClipRect(m_x + padX * 0.5f, curY, m_w - padX, std::max(4.0f, maxBodyY - curY));
        if (!m_meta.empty()) {
            const float metaH = 11.0f * sy;
            prim::LabelInBox(m_x + padX, curY, metaH, m_w - padX * 2.0f,
                             m_meta.c_str(), 1, 0.58f, 10.5f, 15.5f, 1, th.textCol);
            curY += metaH + 1.5f * sy;
        }
        if (!m_body.empty() && curY < maxBodyY) {
            prim::WrappedText(m_x + padX, curY, m_w - padX * 2.0f,
                              m_body.c_str(), 1,
                              th.fontRowX * 0.86f * xScale, th.fontRowY * 0.86f * sy,
                              th.textNormal);
        }
        prim::PopClipRect();

        if (!m_footer.empty()) {
            const float fy = m_y + m_h - ftrH - 1.0f * sy;
            prim::Divider(m_x + padX, fy - 1.0f * sy, m_w - padX * 2.0f, 0.6f * sy, WithAlpha(th.divider, 0.5f));
            prim::LabelInBox(m_x + padX, fy, ftrH, m_w - padX * 2.0f,
                             m_footer.c_str(), 1, 0.56f, 10.5f, 16.0f, 1, m_footerCol);
        }
    }

private:
    float       m_x = 0.0f, m_y = 0.0f, m_w = 0.0f, m_h = 0.0f;
    std::string m_title;
    std::string m_badge;
    sa::CRGBA   m_badgeCol  = {175, 175, 180, 255};
    std::string m_meta;
    std::string m_body;
    std::string m_footer;
    sa::CRGBA   m_footerCol = {175, 175, 180, 255};
};

// 5. MenuConfirmModal: Centered Definitive Edition Yes/No or OK dialog
class MenuConfirmModal {
public:
    MenuConfirmModal& SetTitle(const std::string& titleGame) { m_title = titleGame; return *this; }
    MenuConfirmModal& SetPrompt(const std::string& promptGame) { m_prompt = promptGame; return *this; }
    MenuConfirmModal& ClearButtons() { m_buttons.clear(); return *this; }
    MenuConfirmModal& AddButton(const std::string& labelGame, bool isDanger = false) {
        m_buttons.push_back({labelGame, isDanger});
        return *this;
    }
    MenuConfirmModal& SetSelection(int selectedIdx, int hoveredIdx = -1) {
        m_selected = selectedIdx;
        m_hovered  = hoveredIdx;
        return *this;
    }
    MenuConfirmModal& SetDimBackdrop(bool dim) {
        m_dimBackdrop = dim;
        return *this;
    }
    MenuConfirmModal& SetLayer(modbus::UiLayer layer) {
        m_layer = layer;
        return *this;
    }

    int HitTestButton(float mouseX, float mouseY) const {
        if (m_buttons.empty()) return -1;
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f) return -1;

        float bx, by, bw, bh;
        ComputeLayout(sw, sh, xScale, sy, bx, by, bw, bh);
        const float padX   = 10.0f * xScale;
        const float btnH   = 19.0f * sy;
        const float btnY   = by + bh - btnH - 8.5f * sy;
        if (mouseY < btnY || mouseY > btnY + btnH) return -1;

        const int   n     = static_cast<int>(m_buttons.size());
        const float gap   = 7.0f * xScale;
        const float totW  = bw - padX * 2.0f;
        const float eachW = (totW - gap * static_cast<float>(n - 1)) / static_cast<float>(n);
        for (int i = 0; i < n; ++i) {
            float x0 = bx + padX + static_cast<float>(i) * (eachW + gap);
            if (mouseX >= x0 && mouseX <= x0 + eachW) return i;
        }
        return -1;
    }

    void Render() const {
        float sw, sh, xScale, sy;
        GetScreenScales(sw, sh, xScale, sy);
        if (sw < 100.0f || sh < 100.0f) return;

        const auto& th = Theme();
        float bx, by, bw, bh;
        ComputeLayout(sw, sh, xScale, sy, bx, by, bw, bh);
        const float padX = 10.0f * xScale;
        const float hdrH = 18.0f * sy;

        prim::SetLayer(m_layer);
        if (m_dimBackdrop) {
            prim::Rect(0.0f, 0.0f, sw, sh, {4, 5, 8, 168});
        }
        prim::RegisterInteractiveRect(bx, by, bw, bh);

        prim::FramedPanel modalFrame(bx, by, bw, bh, th.bgBody, th.borderSubtle,
                                     th.borderThickness * xScale, th.borderThickness * sy);
        widget::Header(bx, by, bw, hdrH, padX, m_title, "",
                       th.fontTitleX * 0.82f * xScale, th.fontTitleY * 0.82f * sy,
                       th.fontBadgeX * xScale, th.fontBadgeY * sy,
                       xScale, sy, th.bgHeader, th.divider, th.textTitle, th.textCol, true, 0.0f);
        prim::FlushText();

        if (!m_prompt.empty()) {
            prim::WrappedText(bx + padX, by + hdrH + 9.0f * sy, bw - padX * 2.0f,
                              m_prompt.c_str(), 1,
                              th.fontRowX * 0.94f * xScale, th.fontRowY * 0.94f * sy, th.textNormal);
            prim::FlushText();
        }

        if (!m_buttons.empty()) {
            const int   n     = static_cast<int>(m_buttons.size());
            const float btnH  = 19.0f * sy;
            const float btnY  = by + bh - btnH - 8.5f * sy;
            const float gap   = 7.0f * xScale;
            const float totW  = bw - padX * 2.0f;
            const float eachW = (totW - gap * static_cast<float>(n - 1)) / static_cast<float>(n);

            // Last-input-wins focus arbitration: hovering a button with mouse cleanly moves
            // the active highlight to that button instead of leaving "No" permanently lit!
            float mmx = -10000.0f, mmy = -10000.0f;
            if (auto* imApi = modbus::GetImGui()) {
                imApi->getMouseState(&mmx, &mmy, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
            }
            static HoverPriorityTracker s_modalHovPrio{};
            const int  validHov     = (!modbus::IsGamepadPromptMode() && m_hovered >= 0 && m_hovered < n) ? m_hovered : -1;
            const bool mouseOwns    = s_modalHovPrio.Update(m_selected, validHov, n, mmx, mmy);
            const int  activeBtnIdx = (mouseOwns && validHov >= 0) ? validHov : m_selected;

            const bool modalFlash = IsUiCommitFlashActive();
            for (int i = 0; i < n; ++i) {
                const float x0      = bx + padX + static_cast<float>(i) * (eachW + gap);
                const bool isActive = (i == activeBtnIdx);
                const bool isBright = isActive && modalFlash;
                const sa::CRGBA accentCol = m_buttons[i].isDanger ? th.textDanger : th.accentStrip;
                sa::CRGBA bg        = isBright ? SelectActiveFill(th)
                                    : (isActive ? SelectBrowseFill(th) : th.bgHeader);
                sa::CRGBA border    = isBright ? accentCol
                                    : (isActive ? WithAlpha(accentCol, 0.82f) : WithAlpha(th.borderSubtle, 0.55f));
                prim::Panel(x0, btnY, eachW, btnH, bg, border,
                            (isActive ? 1.0f : 0.7f) * xScale, (isActive ? 1.0f : 0.7f) * sy);
                sa::CRGBA txtCol    = isBright ? th.textSelected
                                    : (isActive ? (m_buttons[i].isDanger ? th.textDanger : th.textSelected)
                                                : (m_buttons[i].isDanger ? WithAlpha(th.textDanger, 0.78f) : th.textNormal));
                prim::LabelInBox(x0 + eachW * 0.5f, btnY, btnH, eachW - 8.0f * xScale,
                                 m_buttons[i].labelGame.c_str(), isActive ? 2 : 1, 0.48f, 13.5f, 23.0f, 0, txtCol);
            }
            prim::FlushText();
        }
    }

private:
    struct Btn { std::string labelGame; bool isDanger = false; };

    void ComputeLayout(float sw, float sh, float xScale, float sy,
                       float& outX, float& outY, float& outW, float& outH) const {
        const auto& th = Theme();
        outW = std::min(256.0f * xScale, sw - 48.0f * xScale);
        int lines = 1;
        if (!m_prompt.empty()) {
            lines = prim::MeasureWrappedLines(0.0f, 0.0f, outW - 20.0f * xScale,
                                              m_prompt.c_str(), 1,
                                              th.fontRowX * 0.94f * xScale, th.fontRowY * 0.94f * sy);
        }
        outH = (18.0f + 16.0f + static_cast<float>(lines) * 11.2f + 29.0f) * sy;
        outX = (sw - outW) * 0.5f;
        outY = (sh - outH) * 0.48f;
    }

    std::string      m_title;
    std::string      m_prompt;
    std::vector<Btn> m_buttons;
    int              m_selected    = 0;
    int              m_hovered     = -1;
    bool             m_dimBackdrop = false;
    modbus::UiLayer  m_layer       = modbus::UiLayer::FrontendMenu;
};

inline void PushPendingChangesHints() {
    PushHint(modbus::HINT_SAVE_SETTINGS,    modbus::VectorIcon::KeyPill, "F5", "Сохранить", "Save");
    PushHint(modbus::HINT_DISCARD_SETTINGS, modbus::VectorIcon::KeyPill, "R",  "Сбросить",  "Discard");
}

// 6. MenuFooterBar: Clickable GTA V-style HintBar (ImGui) or minimalist footer bar fallback
class MenuFooterBar {
public:
    MenuFooterBar& SetHints(const std::string& leftGame, const std::string& rightGame = "") {
        m_left  = leftGame;
        m_right = rightGame;
        return *this;
    }
    MenuFooterBar& SetPendingChanges(bool hasPending) {
        m_hasPending = hasPending;
        return *this;
    }

    void Render() const {
        if (modbus::GetImGui()) {
            const std::string combined = m_left + " " + m_right;
            const bool hasTabs   = (combined.find("Q/E") != std::string::npos);
            const bool hasAdjust = (combined.find("A/D") != std::string::npos);
            const bool hasDel    = (combined.find("DEL") != std::string::npos || combined.find("УДАЛ") != std::string::npos);
            const bool hasSelect = (combined.find("ENTER") != std::string::npos || combined.find("ВЫБР") != std::string::npos ||
                                    combined.find("ПОДТВ") != std::string::npos || combined.find("SELECT") != std::string::npos ||
                                    combined.find("CONFIRM") != std::string::npos);
            if (m_hasPending) {
                PushPendingChangesHints();
            }
            if (hasTabs) {
                PushHint(modbus::HINT_PREV_TAB, modbus::VectorIcon::KeyPill, "Q", "Пред.", "Prev");
                PushHint(modbus::HINT_NEXT_TAB, modbus::VectorIcon::KeyPill, "E", "След.", "Next");
            }
            if (hasAdjust) {
                PushHint(modbus::HINT_NONE, modbus::VectorIcon::ArrowLeftRight, "A/D", "Изменить", "Adjust");
            }
            if (hasDel) {
                PushHint(modbus::HINT_DELETE, modbus::VectorIcon::KeyPill, "Del", "Сброс", "Clear");
            }
            if (hasSelect) {
                PushHint(modbus::HINT_ACCEPT, modbus::VectorIcon::KeyEnter, "Enter / F", "Выбрать", "Select");
            }
            PushHint(modbus::HINT_BACK, modbus::VectorIcon::KeyBack, Loc("Back / ПКМ", "Back / RMB").c_str(), "Назад", "Back");
            return;
        }
        const auto m = ComputeMenuShellMetrics(false, false);
        if (m.sw < 100.0f || m.sh < 100.0f) return;

        const auto& th   = Theme();
        const float padX = 8.0f * m.xScale;
        prim::Panel(m.frameX, m.footerY, m.frameW, m.footerH,
                    th.bgFooter, th.borderSubtle,
                    th.borderThickness * m.xScale, th.borderThickness * m.sy);
        std::string leftTxt = m_hasPending
            ? (Loc("F5 - СОХРАНИТЬ   R - СБРОСИТЬ", "F5 - SAVE   R - DISCARD") +
               (m_left.empty() ? "" : ("   " + m_left)))
            : m_left;
        if (!leftTxt.empty()) {
            prim::Label(m.frameX + padX, m.footerY + 4.2f * m.sy, m.frameW * 0.62f, leftTxt.c_str(),
                        1, th.fontFooterX * 0.98f * m.xScale, th.fontFooterY * 0.98f * m.sy, 1,
                        m_hasPending ? th.textWarning : th.textFooter);
        }
        if (!m_right.empty()) {
            prim::Label(m.frameX + m.frameW - padX, m.footerY + 4.2f * m.sy, m.frameW * 0.34f, m_right.c_str(),
                        1, th.fontFooterX * 0.96f * m.xScale, th.fontFooterY * 0.96f * m.sy, 2, th.textCol);
        }
        prim::FlushText();
    }

private:
    std::string m_left;
    std::string m_right;
    bool        m_hasPending = false;
};

// ============================================================================
// TIER 2 — COMPOSITE HUD WIDGET 8: Crosshair (GTA 6 Style Dynamic ImGui Reticle)
// 100% dumb presentational component: receives screen center, style, tone, bloom.
//   - Dot (Default): crisp outlined center dot; subtle circle expands when firing.
//   - Shotgun: crisp outlined center dot + dual left/right bars that spread on fire.
// ============================================================================
enum class CrosshairStyle : uint8_t {
    Dot     = 0,
    Shotgun = 1,
    Rocket  = 2
};

enum class CrosshairTone : uint8_t {
    Neutral = 0,
    Hostile = 1,
    Locking = 2,
    Locked  = 3
};

struct CrosshairProps {
    float          cx             = 0.0f;
    float          cy             = 0.0f;
    CrosshairStyle style          = CrosshairStyle::Dot;
    CrosshairTone  tone           = CrosshairTone::Neutral;
    float          bloom01        = 0.0f; // 0.0 (steady) .. 1.0 (shot kick intensity / ring visibility)
    float          spreadRadiusPx = 0.0f; // Exact synchronized bullet spread radius in screen pixels!
    float          scale          = 1.0f; // DPI / resolution scale multiplier
    float          alpha          = 1.0f;
    bool           hasLockTarget  = false;
    float          lockX          = 0.0f;
    float          lockY          = 0.0f;
    float          lockProgress01 = 0.0f;
    bool           lockedOn       = false;
};

inline void RenderCrosshair(const CrosshairProps& p) {
    auto* api = modbus::GetImGui();
    if (!api || p.alpha <= 0.01f) return;

    constexpr float kPi  = 3.14159265358979323846f;
    constexpr float kPi2 = 6.28318530718530717959f;

    const float s     = std::clamp(p.scale, 0.70f, 2.20f);
    const float bloom = std::clamp(p.bloom01, 0.0f, 1.0f);
    const float a     = std::clamp(p.alpha, 0.0f, 1.0f);

    const sa::CRGBA fgBase = (p.tone == CrosshairTone::Hostile || p.tone == CrosshairTone::Locked)
        ? sa::CRGBA{248, 74, 74, static_cast<uint8_t>(250.0f * a)}
        : (p.tone == CrosshairTone::Locking)
            ? sa::CRGBA{248, 206, 68, static_cast<uint8_t>(250.0f * a)}
            : sa::CRGBA{252, 252, 255, static_cast<uint8_t>(248.0f * a)};
    const sa::CRGBA bgBase = {6, 7, 10, static_cast<uint8_t>(210.0f * a)};

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::HudBase));

    // 1. Center Dot (shared crisp GTA 6 core dot with dark halo for bright-sky contrast)
    const float dotR = 1.95f * s;
    const float outR = dotR + 1.15f * s;
    api->drawDisc(p.cx, p.cy, outR, 20, prim::PackRgba(bgBase));
    api->drawDisc(p.cx, p.cy, dotR, 20, prim::PackRgba(fgBase));

    if (p.style == CrosshairStyle::Rocket) {
        // 2c. Over-The-Shoulder Rocket / HS-Rocket Tactical Reticle: crisp 4-tick launcher sight + optional target lock box
        const float gap   = 7.5f * s;
        const float len   = 7.5f * s;
        const float thk   = 1.65f * s;
        const float pad   = 1.05f * s;
        const uint32_t fg = prim::PackRgba(fgBase);
        const uint32_t bg = prim::PackRgba({6, 7, 10, static_cast<uint8_t>(195.0f * a)});

        auto drawTick = [&](float x, float y, float w, float h) {
            api->drawRect(x - pad, y - pad, w + pad * 2.0f, h + pad * 2.0f, bg, 0.5f);
            api->drawRect(x, y, w, h, fg, 0.5f);
        };
        // Left, Right, Top, Bottom launcher sight ticks
        drawTick(p.cx - gap - len, p.cy - thk * 0.5f, len, thk);
        drawTick(p.cx + gap,       p.cy - thk * 0.5f, len, thk);
        drawTick(p.cx - thk * 0.5f, p.cy - gap - len, thk, len);
        drawTick(p.cx - thk * 0.5f, p.cy + gap,       thk, len);

        // Optional Heat-Seeking Target Lock-On Brackets projected over the locked target entity
        if (p.hasLockTarget) {
            const float prog = std::clamp(p.lockProgress01, 0.0f, 1.0f);
            const float boxR = (p.lockedOn ? 16.0f : (26.0f - prog * 10.0f)) * s;
            const float arm  = 7.0f * s;
            const float bThk = 1.85f * s;
            const sa::CRGBA lockCol = p.lockedOn
                ? sa::CRGBA{250, 62, 62, static_cast<uint8_t>(250.0f * a)}
                : sa::CRGBA{248, 206, 68, static_cast<uint8_t>(240.0f * a)};
            const uint32_t lFg = prim::PackRgba(lockCol);
            const uint32_t lBg = prim::PackRgba({6, 7, 10, static_cast<uint8_t>(200.0f * a)});

            auto drawBar = [&](float x, float y, float w, float h) {
                api->drawRect(x - 1.0f, y - 1.0f, w + 2.0f, h + 2.0f, lBg, 0.0f);
                api->drawRect(x, y, w, h, lFg, 0.0f);
            };
            // Top-left corner
            drawBar(p.lockX - boxR, p.lockY - boxR, arm, bThk);
            drawBar(p.lockX - boxR, p.lockY - boxR, bThk, arm);
            // Top-right corner
            drawBar(p.lockX + boxR - arm, p.lockY - boxR, arm, bThk);
            drawBar(p.lockX + boxR - bThk, p.lockY - boxR, bThk, arm);
            // Bottom-left corner
            drawBar(p.lockX - boxR, p.lockY + boxR - bThk, arm, bThk);
            drawBar(p.lockX - boxR, p.lockY + boxR - arm, bThk, arm);
            // Bottom-right corner
            drawBar(p.lockX + boxR - arm, p.lockY + boxR - bThk, arm, bThk);
            drawBar(p.lockX + boxR - bThk, p.lockY + boxR - arm, bThk, arm);

            // Smooth lock-on progress ring around target center
            if (prog > 0.02f) {
                const float rIn  = std::max(3.0f * s, boxR * 0.42f);
                const float rOut = rIn + 1.5f * s;
                api->drawArc(p.lockX, p.lockY, rIn, rOut, -kPi * 0.5f, -kPi * 0.5f + kPi2 * prog, 28, lFg);
            }
        }
    } else if (p.style == CrosshairStyle::Shotgun) {
        // 2a. GTA 6 Shotgun Reticle: two crisp left/right curved side bars synced to real pellet choke + fire kick!
        const float baseR    = (p.spreadRadiusPx > 1.0f) ? p.spreadRadiusPx : (11.5f * s);
        const float spreadR  = std::clamp(baseR + bloom * 8.5f * s, 8.5f * s, 96.0f * s);
        const float halfThk  = 0.95f * s;
        const float outPad   = 0.90f * s;
        const float halfArc  = 0.44f;
        const uint32_t fgCol = prim::PackRgba(fgBase);
        const uint32_t bgCol = prim::PackRgba({6, 7, 10, static_cast<uint8_t>(185.0f * a)});

        // Right bar (centered at angle 0)
        api->drawArc(p.cx, p.cy, spreadR - halfThk - outPad, spreadR + halfThk + outPad,
                     -halfArc - 0.04f, +halfArc + 0.04f, 14, bgCol);
        api->drawArc(p.cx, p.cy, spreadR - halfThk, spreadR + halfThk,
                     -halfArc, +halfArc, 14, fgCol);

        // Left bar (centered at angle PI)
        api->drawArc(p.cx, p.cy, spreadR - halfThk - outPad, spreadR + halfThk + outPad,
                     kPi - halfArc - 0.04f, kPi + halfArc + 0.04f, 14, bgCol);
        api->drawArc(p.cx, p.cy, spreadR - halfThk, spreadR + halfThk,
                     kPi - halfArc, kPi + halfArc, 14, fgCol);
    } else if (bloom > 0.015f || p.spreadRadiusPx > 3.2f * s) {
        // 2b. GTA 6 Dynamic Dot Reticle: expanding recoil ring synced 1:1 with real FireInstantHit bullet cone!
        const float visFromSpread = (p.spreadRadiusPx > 3.2f * s)
            ? std::clamp((p.spreadRadiusPx - 2.5f * s) / (8.0f * s), 0.0f, 0.92f)
            : 0.0f;
        const float ringA   = std::max(std::clamp(bloom * 2.25f, 0.0f, 0.92f), visFromSpread) * a;
        const float ringR   = (p.spreadRadiusPx > 1.0f)
            ? std::clamp(p.spreadRadiusPx, 5.2f * s, 140.0f * s)
            : (4.8f + bloom * 13.5f) * s;
        const float halfThk = 0.78f * s;
        const float outPad  = 0.85f * s;

        const sa::CRGBA rFg = (p.tone == CrosshairTone::Hostile)
            ? sa::CRGBA{248, 78, 78, static_cast<uint8_t>(240.0f * ringA)}
            : sa::CRGBA{252, 252, 255, static_cast<uint8_t>(232.0f * ringA)};
        const sa::CRGBA rBg = {6, 7, 10, static_cast<uint8_t>(165.0f * ringA)};

        api->drawArc(p.cx, p.cy, std::max(0.5f, ringR - halfThk - outPad), ringR + halfThk + outPad,
                     0.0f, kPi2, 44, prim::PackRgba(rBg));
        api->drawArc(p.cx, p.cy, std::max(0.5f, ringR - halfThk), ringR + halfThk,
                     0.0f, kPi2, 44, prim::PackRgba(rFg));
    }
}

// 7. MenuCursor: Crisp vector arrow pointer via Dear ImGui (inherits live Theme!)
inline void RenderMenuCursor(float mouseX, float mouseY) {
    SyncFromSharedBus();
    const auto& th = Theme();
    if (auto* api = modbus::GetImGui()) {
        api->setLayer(static_cast<int32_t>(modbus::UiLayer::Cursor));
        const float s = 17.0f;
        api->drawTriangle(mouseX + 1.2f, mouseY + 1.2f,
                          mouseX + s * 0.76f + 1.2f, mouseY + s * 0.56f + 1.2f,
                          mouseX + s * 0.22f + 1.2f, mouseY + s * 0.96f + 1.2f,
                          prim::PackRgba({th.bgHeader.r, th.bgHeader.g, th.bgHeader.b, 230}));
        api->drawTriangle(mouseX, mouseY,
                          mouseX + s * 0.72f, mouseY + s * 0.52f,
                          mouseX + s * 0.20f, mouseY + s * 0.90f,
                          prim::PackRgba({th.textSelected.r, th.textSelected.g, th.textSelected.b, 252}));
        return;
    }
    float sw, sh, xScale, sy;
    GetScreenScales(sw, sh, xScale, sy);
    if (sw < 100.0f || sh < 100.0f) return;

    const float s   = 9.5f * sy;
    const float z   = sa::rw::GetNearScreenZ();
    const float rhw = sa::rw::GetRecipNearClip();
    const uint32_t colFill = sa::rw::PackColor(250, 250, 252, 245);
    const uint32_t colEdge = sa::rw::PackColor(8, 8, 12, 235);

    auto makeTri = [&](float x0, float y0, float x1, float y1, float x2, float y2, uint32_t col) {
        sa::rw::RwIm2DVertex v[3]{};
        v[0] = {x0, y0, z, rhw, col, 0.0f, 0.0f};
        v[1] = {x1, y1, z, rhw, col, 0.0f, 0.0f};
        v[2] = {x2, y2, z, rhw, col, 0.0f, 0.0f};
        sa::rw::Im2DRenderPrimitive(3 /*rwPRIMTYPETRILIST*/, v, 3);
    };

    integrations::proper_shaders::RwRenderStateGuard rwGuard;
    rwGuard.Configure2DFlat();
    makeTri(mouseX - 0.8f, mouseY - 0.8f, mouseX + s * 0.82f + 1.2f, mouseY + s * 0.56f + 0.8f,
            mouseX + s * 0.24f + 0.6f, mouseY + s * 0.96f + 1.2f, colEdge);
    makeTri(mouseX, mouseY, mouseX + s * 0.78f, mouseY + s * 0.52f,
            mouseX + s * 0.22f, mouseY + s * 0.90f, colFill);
}

} // namespace ui
