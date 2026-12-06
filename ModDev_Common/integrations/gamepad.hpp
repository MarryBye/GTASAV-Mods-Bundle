#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <windows.h>

// ============================================================================
// Standalone Zero-Dependency Gamepad & Input-Mode Integration Module
// Supports:
//   - Xbox 360 / Xbox One / Xbox Series (dynamic XInput 1.4 / 1.3 / 9.1.0)
//   - PlayStation 4 (DualShock 4) & PlayStation 5 (DualSense / Edge)
//     via native Windows Multimedia Joystick API + RawInput Sony VID/PID detection
//   - Steam Big Picture startup detection (SteamTenfoot / SteamGamepadUI)
//   - Dynamic real-time switching between PC (KB+M) and Gamepad (Xbox / PS4-5)
// ============================================================================
namespace integrations::gamepad {

enum ButtonBit : uint32_t {
    BTN_NONE   = 0u,
    BTN_UP     = 1u << 0,
    BTN_DOWN   = 1u << 1,
    BTN_LEFT   = 1u << 2,
    BTN_RIGHT  = 1u << 3,
    BTN_A      = 1u << 4,  // Xbox A / PS Cross
    BTN_B      = 1u << 5,  // Xbox B / PS Circle
    BTN_X      = 1u << 6,  // Xbox X / PS Square
    BTN_Y      = 1u << 7,  // Xbox Y / PS Triangle
    BTN_LB     = 1u << 8,  // Xbox LB / PS L1
    BTN_RB     = 1u << 9,  // Xbox RB / PS R1
    BTN_LT     = 1u << 10, // Xbox LT / PS L2 (digital threshold)
    BTN_RT     = 1u << 11, // Xbox RT / PS R2 (digital threshold)
    BTN_LS     = 1u << 12, // L3 click
    BTN_RS     = 1u << 13, // R3 click
    BTN_START  = 1u << 14, // Menu / Options
    BTN_BACK   = 1u << 15  // View / Share / Create
};

struct RawPadState {
    bool     connected     = false;
    bool     isPlayStation = false;
    uint32_t buttons       = 0u;
    float    leftX         = 0.0f;
    float    leftY         = 0.0f; // +1 = up, -1 = down
    float    rightX        = 0.0f;
    float    rightY        = 0.0f; // +1 = up, -1 = down
    float    leftTrigger   = 0.0f; // 0..1
    float    rightTrigger  = 0.0f; // 0..1
};

namespace detail {

// Minimal XInput structs (zero xinput.lib link dependency)
struct XInputGamepad {
    uint16_t wButtons;
    uint8_t  bLeftTrigger;
    uint8_t  bRightTrigger;
    int16_t  sThumbLX;
    int16_t  sThumbLY;
    int16_t  sThumbRX;
    int16_t  sThumbRY;
};

struct XInputState {
    uint32_t      dwPacketNumber;
    XInputGamepad Gamepad;
};

using FnXInputGetState = uint32_t(WINAPI*)(uint32_t, XInputState*);

inline FnXInputGetState ResolveXInput() {
    static bool s_tried = false;
    static FnXInputGetState s_fn = nullptr;
    if (!s_tried) {
        s_tried = true;
        static constexpr const char* kDlls[] = {
            "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"
        };
        for (const char* name : kDlls) {
            HMODULE mod = LoadLibraryA(name);
            if (mod) {
                s_fn = reinterpret_cast<FnXInputGetState>(reinterpret_cast<void*>(GetProcAddress(mod, "XInputGetState")));
                if (s_fn) break;
            }
        }
    }
    return s_fn;
}

// Minimal winmm joystick structs (zero winmm.lib link dependency)
struct JoyInfoEx {
    uint32_t dwSize;
    uint32_t dwFlags;
    uint32_t dwXpos;
    uint32_t dwYpos;
    uint32_t dwZpos;
    uint32_t dwRpos;
    uint32_t dwUpos;
    uint32_t dwVpos;
    uint32_t dwButtons;
    uint32_t dwButtonNumber;
    uint32_t dwPOV;
    uint32_t dwReserved1;
    uint32_t dwReserved2;
};

#pragma pack(push, 1)
struct JoyCapsA {
    uint16_t wMid;
    uint16_t wPid;
    char     szPname[32];
    uint32_t wXmin, wXmax;
    uint32_t wYmin, wYmax;
    uint32_t wZmin, wZmax;
    uint32_t wNumButtons;
    uint32_t wPeriodMin, wPeriodMax;
    uint32_t wRmin, wRmax;
    uint32_t wUmin, wUmax;
    uint32_t wVmin, wVmax;
    uint32_t wCaps;
    uint32_t wMaxAxes;
    uint32_t wNumAxes;
    uint32_t wMaxButtons;
    char     szRegKey[32];
    char     szOEMVxD[260];
};
#pragma pack(pop)

using FnJoyGetPosEx   = uint32_t(WINAPI*)(uint32_t, JoyInfoEx*);
using FnJoyGetDevCaps = uint32_t(WINAPI*)(uintptr_t, JoyCapsA*, uint32_t);

inline void ResolveWinMM(FnJoyGetPosEx& outPos, FnJoyGetDevCaps& outCaps) {
    static bool s_tried = false;
    static FnJoyGetPosEx   s_pos  = nullptr;
    static FnJoyGetDevCaps s_caps = nullptr;
    if (!s_tried) {
        s_tried = true;
        if (HMODULE mod = LoadLibraryA("winmm.dll")) {
            s_pos  = reinterpret_cast<FnJoyGetPosEx>(reinterpret_cast<void*>(GetProcAddress(mod, "joyGetPosEx")));
            s_caps = reinterpret_cast<FnJoyGetDevCaps>(reinterpret_cast<void*>(GetProcAddress(mod, "joyGetDevCapsA")));
        }
    }
    outPos  = s_pos;
    outCaps = s_caps;
}

inline bool IsSonyPlayStationVidPid(uint32_t vid, uint32_t pid) {
    if (vid != 0x054Cu) return false; // Sony Interactive Entertainment
    switch (pid) {
        case 0x0268u: // DualShock 3
        case 0x05C4u: // DualShock 4 v1
        case 0x09CCu: // DualShock 4 v2
        case 0x0BA0u: // DualShock 4 USB Wireless Adaptor
        case 0x0CE6u: // DualSense (PS5)
        case 0x0DF2u: // DualSense Edge (PS5)
            return true;
        default:
            return true; // Any Sony HID gamepad
    }
}

// Fast periodic RawInput check to detect if a Sony PS4/PS5 HID gamepad is attached
// (even when Steam Input / DS4Windows maps it to a virtual XInput device!)
inline bool HasSonyControllerAttached() {
    static uint32_t s_lastCheckMs = 0;
    static bool     s_cached      = false;
    uint32_t now = GetTickCount();
    if (s_lastCheckMs != 0 && (now - s_lastCheckMs) < 1500u) {
        return s_cached;
    }
    s_lastCheckMs = now;
    s_cached = false;

    UINT numDevices = 0;
    if (GetRawInputDeviceList(nullptr, &numDevices, sizeof(RAWINPUTDEVICELIST)) != 0 || numDevices == 0) {
        return false;
    }
    if (numDevices > 128) numDevices = 128;
    RAWINPUTDEVICELIST list[128]{};
    if (GetRawInputDeviceList(list, &numDevices, sizeof(RAWINPUTDEVICELIST)) == static_cast<UINT>(-1)) {
        return false;
    }
    for (UINT i = 0; i < numDevices; ++i) {
        if (list[i].dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT sz = sizeof(info);
        if (GetRawInputDeviceInfoA(list[i].hDevice, RIDI_DEVICEINFO, &info, &sz) != static_cast<UINT>(-1)) {
            if (info.hid.usUsagePage == 0x01 && (info.hid.usUsage == 0x04 || info.hid.usUsage == 0x05)) {
                if (IsSonyPlayStationVidPid(info.hid.dwVendorId, info.hid.dwProductId)) {
                    s_cached = true;
                    return true;
                }
            }
        }
    }
    return false;
}

inline float ApplyRadialDeadzone(float v, float dz) {
    float av = std::fabs(v);
    if (av <= dz) return 0.0f;
    float scaled = (av - dz) / (1.0f - dz);
    return (v < 0.0f) ? -std::clamp(scaled, 0.0f, 1.0f) : std::clamp(scaled, 0.0f, 1.0f);
}

inline float NormalizeU16Axis(uint32_t raw) {
    return std::clamp((static_cast<float>(raw) - 32767.5f) / 32767.5f, -1.0f, 1.0f);
}

} // namespace detail

// Detects whether the game was launched from Steam Big Picture / Steam Deck Gamepad UI
inline bool IsSteamBigPicture() {
    static int s_cached = -1;
    if (s_cached < 0) {
        char buf[32] = {};
        auto isEnvOne = [&](const char* name) {
            DWORD n = GetEnvironmentVariableA(name, buf, sizeof(buf));
            return n > 0 && buf[0] == '1';
        };
        s_cached = (isEnvOne("SteamTenfoot") || isEnvOne("SteamGamepadUI")) ? 1 : 0;
    }
    return s_cached == 1;
}

// Polls active Xbox (XInput) or native PlayStation 4/5 (HID/WinMM) controller
inline RawPadState PollRawPad() {
    RawPadState out{};
    const bool sonyPresent = detail::HasSonyControllerAttached();

    // 1. Try XInput (Xbox 360/One/Series, or PS4/PS5 routed via Steam Input / DS4Windows)
    if (auto fnXInput = detail::ResolveXInput()) {
        for (uint32_t i = 0; i < 4; ++i) {
            detail::XInputState st{};
            if (fnXInput(i, &st) == 0u) { // ERROR_SUCCESS
                out.connected     = true;
                out.isPlayStation = sonyPresent;

                const uint16_t b = st.Gamepad.wButtons;
                if (b & 0x0001u) out.buttons |= BTN_UP;
                if (b & 0x0002u) out.buttons |= BTN_DOWN;
                if (b & 0x0004u) out.buttons |= BTN_LEFT;
                if (b & 0x0008u) out.buttons |= BTN_RIGHT;
                if (b & 0x0010u) out.buttons |= BTN_START;
                if (b & 0x0020u) out.buttons |= BTN_BACK;
                if (b & 0x0040u) out.buttons |= BTN_LS;
                if (b & 0x0080u) out.buttons |= BTN_RS;
                if (b & 0x0100u) out.buttons |= BTN_LB;
                if (b & 0x0200u) out.buttons |= BTN_RB;
                if (b & 0x1000u) out.buttons |= BTN_A;
                if (b & 0x2000u) out.buttons |= BTN_B;
                if (b & 0x4000u) out.buttons |= BTN_X;
                if (b & 0x8000u) out.buttons |= BTN_Y;

                out.leftX  = detail::ApplyRadialDeadzone(static_cast<float>(st.Gamepad.sThumbLX) / 32767.0f, 0.24f);
                out.leftY  = detail::ApplyRadialDeadzone(static_cast<float>(st.Gamepad.sThumbLY) / 32767.0f, 0.24f);
                out.rightX = detail::ApplyRadialDeadzone(static_cast<float>(st.Gamepad.sThumbRX) / 32767.0f, 0.22f);
                out.rightY = detail::ApplyRadialDeadzone(static_cast<float>(st.Gamepad.sThumbRY) / 32767.0f, 0.22f);
                out.leftTrigger  = (st.Gamepad.bLeftTrigger  > 30u) ? (static_cast<float>(st.Gamepad.bLeftTrigger)  / 255.0f) : 0.0f;
                out.rightTrigger = (st.Gamepad.bRightTrigger > 30u) ? (static_cast<float>(st.Gamepad.bRightTrigger) / 255.0f) : 0.0f;
                if (out.leftTrigger  > 0.35f) out.buttons |= BTN_LT;
                if (out.rightTrigger > 0.35f) out.buttons |= BTN_RT;
                return out;
            }
        }
    }

    // 2. Native DualShock 4 / DualSense fallback via WinMM joystick API (zero Steam Input needed!)
    detail::FnJoyGetPosEx   fnPos  = nullptr;
    detail::FnJoyGetDevCaps fnCaps = nullptr;
    detail::ResolveWinMM(fnPos, fnCaps);
    if (fnPos && fnCaps) {
        for (uint32_t id = 0; id < 4; ++id) {
            detail::JoyInfoEx ji{};
            ji.dwSize  = sizeof(ji);
            ji.dwFlags = 0x000000FFu; // JOY_RETURNALL
            if (fnPos(id, &ji) == 0u) {
                detail::JoyCapsA caps{};
                bool isSony = sonyPresent;
                if (fnCaps(id, &caps, sizeof(caps)) == 0u) {
                    if (detail::IsSonyPlayStationVidPid(caps.wMid, caps.wPid)) {
                        isSony = true;
                    }
                }
                out.connected     = true;
                out.isPlayStation = isSony;

                // Standard Sony DS4 / DualSense HID button mapping on Windows:
                // 0=Square, 1=Cross, 2=Circle, 3=Triangle, 4=L1, 5=R1, 6=L2, 7=R2,
                // 8=Share/Create, 9=Options, 10=L3, 11=R3
                const uint32_t jb = ji.dwButtons;
                if (isSony) {
                    if (jb & (1u << 0))  out.buttons |= BTN_X;
                    if (jb & (1u << 1))  out.buttons |= BTN_A;
                    if (jb & (1u << 2))  out.buttons |= BTN_B;
                    if (jb & (1u << 3))  out.buttons |= BTN_Y;
                    if (jb & (1u << 4))  out.buttons |= BTN_LB;
                    if (jb & (1u << 5))  out.buttons |= BTN_RB;
                    if (jb & (1u << 6))  out.buttons |= BTN_LT;
                    if (jb & (1u << 7))  out.buttons |= BTN_RT;
                    if (jb & (1u << 8))  out.buttons |= BTN_BACK;
                    if (jb & (1u << 9))  out.buttons |= BTN_START;
                    if (jb & (1u << 10)) out.buttons |= BTN_LS;
                    if (jb & (1u << 11)) out.buttons |= BTN_RS;

                    out.leftX  = detail::ApplyRadialDeadzone(detail::NormalizeU16Axis(ji.dwXpos), 0.24f);
                    out.leftY  = detail::ApplyRadialDeadzone(-detail::NormalizeU16Axis(ji.dwYpos), 0.24f);
                    out.rightX = detail::ApplyRadialDeadzone(detail::NormalizeU16Axis(ji.dwZpos), 0.22f);
                    out.rightY = detail::ApplyRadialDeadzone(-detail::NormalizeU16Axis(ji.dwRpos), 0.22f);
                    out.leftTrigger  = (jb & (1u << 6)) ? 1.0f : std::clamp(static_cast<float>(ji.dwUpos) / 65535.0f, 0.0f, 1.0f);
                    out.rightTrigger = (jb & (1u << 7)) ? 1.0f : std::clamp(static_cast<float>(ji.dwVpos) / 65535.0f, 0.0f, 1.0f);
                    if (out.leftTrigger  < 0.15f) out.leftTrigger  = 0.0f;
                    if (out.rightTrigger < 0.15f) out.rightTrigger = 0.0f;
                } else {
                    // Generic DirectInput gamepad mapping
                    if (jb & (1u << 0)) out.buttons |= BTN_A;
                    if (jb & (1u << 1)) out.buttons |= BTN_B;
                    if (jb & (1u << 2)) out.buttons |= BTN_X;
                    if (jb & (1u << 3)) out.buttons |= BTN_Y;
                    if (jb & (1u << 4)) out.buttons |= BTN_LB;
                    if (jb & (1u << 5)) out.buttons |= BTN_RB;
                    if (jb & (1u << 6)) out.buttons |= BTN_BACK;
                    if (jb & (1u << 7)) out.buttons |= BTN_START;
                    if (jb & (1u << 8)) out.buttons |= BTN_LS;
                    if (jb & (1u << 9)) out.buttons |= BTN_RS;
                    out.leftX  = detail::ApplyRadialDeadzone(detail::NormalizeU16Axis(ji.dwXpos), 0.24f);
                    out.leftY  = detail::ApplyRadialDeadzone(-detail::NormalizeU16Axis(ji.dwYpos), 0.24f);
                    out.rightX = detail::ApplyRadialDeadzone(detail::NormalizeU16Axis(ji.dwRpos), 0.22f);
                    out.rightY = detail::ApplyRadialDeadzone(-detail::NormalizeU16Axis(ji.dwUpos), 0.22f);
                }

                // POV Hat -> D-Pad
                if (ji.dwPOV != 0xFFFFu && ji.dwPOV < 36000u) {
                    const uint32_t pov = ji.dwPOV;
                    if (pov >= 31500u || pov <= 4500u)  out.buttons |= BTN_UP;
                    if (pov >= 4500u  && pov <= 13500u) out.buttons |= BTN_RIGHT;
                    if (pov >= 13500u && pov <= 22500u) out.buttons |= BTN_DOWN;
                    if (pov >= 22500u && pov <= 31500u) out.buttons |= BTN_LEFT;
                }
                return out;
            }
        }
    }

    return out;
}

// Stateful per-frame tracker (run once per frame inside GTA5UIKit.asi!)
class Tracker {
public:
    struct FrameResult {
        bool     connected        = false;
        bool     isPlayStation    = false;
        bool     anyActivity      = false;
        uint32_t down             = 0u;
        uint32_t justPressed      = 0u;
        uint32_t repeated         = 0u;
        float    leftX            = 0.0f;
        float    leftY            = 0.0f;
        float    rightX           = 0.0f;
        float    rightY           = 0.0f;
        float    leftTrigger      = 0.0f;
        float    rightTrigger     = 0.0f;
    };

    FrameResult Update() {
        FrameResult res{};
        RawPadState raw = PollRawPad();
        res.connected     = raw.connected;
        res.isPlayStation = raw.isPlayStation;
        res.leftX         = raw.leftX;
        res.leftY         = raw.leftY;
        res.rightX        = raw.rightX;
        res.rightY        = raw.rightY;
        res.leftTrigger   = raw.leftTrigger;
        res.rightTrigger  = raw.rightTrigger;

        // Combine D-Pad + Left Stick into unified directional bits for seamless menu navigation
        uint32_t cur = raw.buttons;
        if (raw.leftY >  0.55f) cur |= BTN_UP;
        if (raw.leftY < -0.55f) cur |= BTN_DOWN;
        if (raw.leftX < -0.55f) cur |= BTN_LEFT;
        if (raw.leftX >  0.55f) cur |= BTN_RIGHT;

        res.down        = cur;
        res.justPressed = cur & ~m_prevDown;
        res.anyActivity = (cur != 0u) ||
                          (std::fabs(raw.leftX)  > 0.30f) || (std::fabs(raw.leftY)  > 0.30f) ||
                          (std::fabs(raw.rightX) > 0.30f) || (std::fabs(raw.rightY) > 0.30f) ||
                          (raw.leftTrigger > 0.25f)       || (raw.rightTrigger > 0.25f);

        const uint32_t now = GetTickCount();
        uint32_t rep = res.justPressed;
        for (int bit = 0; bit < 16; ++bit) {
            const uint32_t mask = (1u << bit);
            if (!(cur & mask)) {
                m_nextRepeatMs[bit] = 0u;
                continue;
            }
            if (res.justPressed & mask) {
                m_nextRepeatMs[bit] = now + 340u;
            } else if (m_nextRepeatMs[bit] != 0u && static_cast<int32_t>(now - m_nextRepeatMs[bit]) >= 0) {
                rep |= mask;
                m_nextRepeatMs[bit] = now + 85u;
            }
        }
        res.repeated = rep;
        m_prevDown   = cur;
        return res;
    }

private:
    uint32_t m_prevDown         = 0u;
    uint32_t m_nextRepeatMs[16] = {};
};

} // namespace integrations::gamepad
