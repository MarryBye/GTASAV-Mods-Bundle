#include "hud_overhaul.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>

#include "imgui_host.hpp"
#include "integrations/mskl_rus.hpp"
#include "integrations/proper_shaders.hpp"
#include "integrations/sacoop.hpp"
#include "integrations/widescreen_fix.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "mod_bus.hpp"
#include "radar_enhancements.hpp"
#include "sa_sdk.hpp"
#include "ui_kit.hpp"

namespace uikit_hud {

namespace {

using FnVoid             = void(__cdecl*)();
using FnLimitRadar       = float(__cdecl*)(float*);
using FnPrintString      = void(__cdecl*)(float, float, const char*);
using FnDrawSprite       = void(__thiscall*)(void*, const sa::CRect&, const sa::CRGBA&);
using FnProcessAimWeapon = void(__thiscall*)(void*, sa::CVector*, float, float, float);
using FnProcessRocket    = void(__thiscall*)(void*, sa::CVector*, float, float, float, int);
using FnFind3rdCamTarget = void(__thiscall*)(void*, float, sa::CVector, sa::CVector*, sa::CVector*);
using FnPadBool          = bool(__thiscall*)(void*);
using FnTryDrawRect      = bool(__cdecl*)(const sa::CRect&, const sa::CRGBA&);
using FnDrawRect4        = void(__cdecl*)(const sa::CRect&, const sa::CRGBA&, const sa::CRGBA&, const sa::CRGBA&, const sa::CRGBA&);

// Hooked originals
FnVoid             g_origDrawPlayerInfo   = nullptr;
FnVoid             g_origDrawRadar        = nullptr;
FnVoid             g_origDrawWanted       = nullptr;
FnVoid             g_origDrawCrossHairs   = nullptr;
FnProcessAimWeapon g_origProcessAimWeapon = nullptr;
FnProcessRocket    g_origProcessRocket    = nullptr;
FnProcessRocket    g_origProcessRocketHs  = nullptr;
FnFind3rdCamTarget g_origFireAimRay       = nullptr;
FnVoid             g_origScriptsProcess   = nullptr;
FnPrintString      g_origPrintRadioName   = nullptr;
FnPadBool          g_origRadioCycleUp     = nullptr;
FnPadBool          g_origRadioCycleDown   = nullptr;
FnPrintString      g_trampPrintString     = nullptr;
uint8_t*           g_trampPrintMem        = nullptr;
FnTryDrawRect      g_drawRectHandler      = nullptr;
uintptr_t          g_drawRectOrigTarget   = 0x00727B65u;
FnDrawRect4        g_trampDrawRect4       = nullptr;
uint8_t*           g_trampDrawRect4Mem    = nullptr;
FnDrawRect4        g_trampDrawRectXLU     = nullptr;
uint8_t*           g_trampDrawRectXLUMem  = nullptr;
FnVoid        g_origDrawMissionTimer = nullptr;
FnVoid        g_origDrawRadarMask    = nullptr;
FnLimitRadar  g_origLimitRadarPoint  = nullptr;
FnDrawSprite  g_origRadarDisc1       = nullptr;
FnDrawSprite  g_origRadarDisc2       = nullptr;
FnDrawSprite  g_origRadarDisc3       = nullptr;
FnDrawSprite  g_origRadarDisc4       = nullptr;

FnPrintString g_origPrintAreaName    = nullptr;
FnPrintString g_origPrintVehName     = nullptr;
FnPrintString g_origPrintScriptText  = nullptr;
FnPrintString g_origPrintSubtitles   = nullptr;
FnPrintString g_origPrintSuccess1    = nullptr;
FnPrintString g_origPrintSuccess2    = nullptr;
FnPrintString g_origPrintOddJob1     = nullptr;
FnPrintString g_origPrintOddJob2     = nullptr;
FnPrintString g_origPrintOddJob3     = nullptr;
FnPrintString g_origPrintOddJob4     = nullptr;
FnPrintString g_origPrintMissionTit  = nullptr;

FnVoid        g_origSplash1          = nullptr;
FnVoid        g_origSplash2          = nullptr;
FnVoid        g_origSplash3          = nullptr;
FnVoid        g_origLoadBar1         = nullptr;
FnVoid        g_origLoadBar2         = nullptr;
FnVoid        g_origLoadBar3         = nullptr;

// Cash delta animation tracker
int32_t  g_lastMoney       = 0;
bool     g_moneyInited     = false;
int32_t  g_moneyDelta      = 0;
uint32_t g_moneyDeltaEndMs = 0;

// Loading screen state
uint32_t g_loadStartMs     = 0;
int      g_tipIdx          = 0;
uint32_t g_lastTipSwitchMs = 0;

inline uint32_t PackRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (static_cast<uint32_t>(r) << 24) |
           (static_cast<uint32_t>(g) << 16) |
           (static_cast<uint32_t>(b) << 8)  |
           static_cast<uint32_t>(a);
}

inline uint32_t PackCFontColor(uint8_t minAlpha = 0) {
    const auto* c = reinterpret_cast<const uint8_t*>(0x00C71A60); // CFont::Details.color (r,g,b,a)
    uint8_t a = std::max(minAlpha, c[3]);
    return PackRgba(c[0], c[1], c[2], a);
}

inline uint8_t GetCFontAlpha() {
    return *reinterpret_cast<const uint8_t*>(0x00C71A63);
}

inline std::string LocUtf8(const char* rus, const char* eng) {
    if (auto* api = modbus::GetImGui(); api && api->translateText) {
        const char* tr = api->translateText(eng ? eng : "", rus, eng);
        if (tr) return std::string(tr);
    }
    const bool useRus = modbus::GetBus() ? modbus::GetBus()->useRussian : false;
    return useRus ? std::string(rus ? rus : "") : std::string(eng ? eng : "");
}

inline std::string DecodeGxt(const char* raw) {
    if (!raw || !raw[0]) return "";
    return ui::DecodeText(raw);
}

std::string FormatCash(int32_t money) {
    bool neg = (money < 0);
    uint64_t val = neg ? static_cast<uint64_t>(-static_cast<int64_t>(money))
                       : static_cast<uint64_t>(money);
    std::string digits = std::to_string(val);
    std::string grouped;
    grouped.reserve(digits.size() + 6);
    int cnt = 0;
    for (int i = static_cast<int>(digits.size()) - 1; i >= 0; --i) {
        if (cnt > 0 && (cnt % 3) == 0) grouped.push_back(' ');
        grouped.push_back(digits[i]);
        ++cnt;
    }
    std::reverse(grouped.begin(), grouped.end());
    return (neg ? "-$" : "$") + grouped;
}

bool ShouldUseImGuiHud() {
    auto* bus = modbus::GetBus();
    return bus && bus->restyleHud && bus->imguiApi && bus->imguiApi->isReady;
}

bool ShouldUseImGuiSubtitles() {
    auto* bus = modbus::GetBus();
    return bus && bus->restyleSubtitles && bus->imguiApi && bus->imguiApi->isReady;
}

bool ShouldUseImGuiLoading() {
    auto* bus = modbus::GetBus();
    return bus && bus->restyleLoadingScreen && bus->imguiApi && bus->imguiApi->isReady;
}

bool ShouldUseImGuiCrosshair() {
    auto* bus = modbus::GetBus();
    return bus && bus->restyleCrosshair && bus->imguiApi && bus->imguiApi->isReady;
}

bool ShouldUseOtsAimCam() {
    auto* bus = modbus::GetBus();
    return bus && bus->overTheShoulderCam;
}

// True while viewing a genuine 1st-person scope/camera viewfinder (Sniper, Photo Camera, M16/Heli 1st-person).
// Temporarily suppresses custom ImGui HUD overlays & DrawRect interception so black scope pillarboxes render cleanly!
inline bool IsFirstPersonScopeOrCameraActive() {
    const uint16_t mode = sa::camera::GetActiveCamMode();
    if (mode == 7 || mode == 34 || mode == 45 || mode == 46 || mode == 50) return true;
    if ((mode == 8 || mode == 51) && !ShouldUseOtsAimCam()) return true;
    return false;
}

// ============================================================================
// 0. GTA 5/6 Over-The-Shoulder Aiming Camera + GTA 6 Dynamic ImGui Crosshair
// ============================================================================
bool     g_aimGlobalsCaptured = false;
float    g_origCHairMultX     = 0.530f;
float    g_origCHairMultY     = 0.400f;
bool     g_otsAppliedCrosshair= false;

uint32_t g_lastCrossWeapId    = 0;
uint32_t g_lastCrossClip      = 0;
uint32_t g_lastCrossTotal     = 0;
uint32_t g_lastCrossState     = 0;
uint32_t g_lastBloomMs        = 0;
float    g_crossBloom01       = 0.0f;
float    g_smoothSpreadPx     = 0.0f;
uint32_t g_spreadRngState     = 0x6D2B79F5u;

inline float SpreadRand01() {
    uint32_t x = g_spreadRngState ^ (GetTickCount() * 0x9E3779B9u);
    if (x == 0) x = 0x12345678u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_spreadRngState = x;
    return static_cast<float>(x & 0x00FFFFFFu) / 16777216.0f;
}

inline bool IsThirdPersonFirearm(uint32_t wid) {
    return (wid >= 22 && wid <= 33) || wid == 37 || wid == 38;
}

inline bool IsShotgunWeapon(uint32_t wid) {
    return wid == 25 || wid == 26 || wid == 27;
}

// Single source of truth for BOTH real random bullet scatter AND ImGui crosshair circle radius!
// Stock weapons have a realistic spray cone under sustained fire; Weapon Mods & Weapon Skill raise m_fAccuracy
// to substantially tighten the real bullet cone AND bloom speed (clearly felt difference between stock & modded M4!).
float ComputeTightSpreadRad(const sa::CPed* ped, uint32_t wid, float bloom01) {
    float minTap = 0.0022f; // ~0.13 deg steady first tap
    float maxSpr = 0.0290f; // ~1.66 deg stock sustained spray cone
    if (wid == 22 || wid == 23 || wid == 24) {
        minTap = 0.0020f;
        maxSpr = 0.0250f;
    } else if (wid == 28 || wid == 29 || wid == 32) {
        minTap = 0.0032f;
        maxSpr = 0.0360f;
    } else if (wid == 30) {
        minTap = 0.0024f;
        maxSpr = 0.0330f;
    } else if (wid == 31) {
        minTap = 0.0020f;
        maxSpr = 0.0280f;
    } else if (wid == 33) {
        minTap = 0.0010f;
        maxSpr = 0.0110f;
    } else if (wid == 38) {
        minTap = 0.0070f;
        maxSpr = 0.0280f;
    }

    const float b = std::clamp(bloom01, 0.0f, 1.0f);
    float rad = minTap + (maxSpr - minTap) * b;

    if (sa::IsPedValid(ped)) {
        const int8_t tier = (wid >= 22 && wid <= 32) ? std::clamp<int8_t>(ped->GetWeaponSkill(wid), 0, 2) : 1;
        if (const sa::CWeaponInfo* wi = sa::GetWeaponInfo(wid, tier); wi && wi->m_fAccuracy > 0.05f) {
            // Higher weapon mods & skill raise m_fAccuracy -> strongly tightens real bullet cone & reticle circle!
            const float accScale = std::clamp(1.0f / std::pow(std::max(0.25f, wi->m_fAccuracy), 0.78f), 0.24f, 1.35f);
            rad *= accScale;
        }
        const bool crouched = ((*reinterpret_cast<const uint32_t*>(ped->Raw() + 0x46C)) & 0x04000000u) != 0;
        if (crouched) rad *= 0.65f;
    }
    return std::clamp(rad, 0.0006f, 0.046f);
}

// Verified at 0x007403BE inside CWeapon::FireInstantHit -> CCamera::Find3rdPersonCamTargetVector (ret 0x18):
// Replaces GTA SA's deterministic spinning-circle bullet pattern with true center-weighted random disk scatter
// matching our exact tight GTA 6 crosshair circle 1:1!
void __fastcall HookedFireInstantHitAimRay(void* theCam, void*, float dist, sa::CVector muzzle,
                                           sa::CVector* outSrc, sa::CVector* outTarget)
{
    if (!g_origFireAimRay) return;
    g_origFireAimRay(theCam, dist, muzzle, outSrc, outTarget);

    if (!ShouldUseImGuiCrosshair() || !outSrc || !outTarget) return;
    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped)) return;
    const sa::CWeapon* aw = ped->GetActiveWeapon();
    if (!aw || !IsThirdPersonFirearm(aw->m_nType) || IsShotgunWeapon(aw->m_nType)) return;

    // Neutralize vanilla GTA SA's deterministic sin/cos spinning-circle spread (0x00740460: fmul [playerData+0x2C])
    if (auto* playerData = *reinterpret_cast<uint8_t* const*>(ped->Raw() + 0x480)) {
        *reinterpret_cast<float*>(playerData + 0x2C) = 0.0f;
    }

    const uint32_t wid = aw->m_nType;
    const float spreadRad = ComputeTightSpreadRad(ped, wid, g_crossBloom01);

    sa::CVector diff = *outTarget - *outSrc;
    const float rayLen = diff.Length();
    if (rayLen > 0.25f) {
        sa::CVector dir{diff.x / rayLen, diff.y / rayLen, diff.z / rayLen};
        // Orthonormal basis perpendicular to aim ray
        sa::CVector worldUp = (std::fabs(dir.z) > 0.92f) ? sa::CVector{1.0f, 0.0f, 0.0f} : sa::CVector{0.0f, 0.0f, 1.0f};
        sa::CVector right{
            dir.y * worldUp.z - dir.z * worldUp.y,
            dir.z * worldUp.x - dir.x * worldUp.z,
            dir.x * worldUp.y - dir.y * worldUp.x
        };
        const float rLen = right.Length();
        if (rLen > 0.001f) {
            right = {right.x / rLen, right.y / rLen, right.z / rLen};
            sa::CVector up{
                right.y * dir.z - right.z * dir.y,
                right.z * dir.x - right.x * dir.z,
                right.x * dir.y - right.y * dir.x
            };
            // True random disk scatter (slightly center-weighted so shots cluster naturally near the dot!)
            const float maxOff = rayLen * std::tan(spreadRad);
            const float u      = SpreadRand01();
            const float theta  = SpreadRand01() * 6.28318530718f;
            const float r      = std::pow(u, 0.62f) * maxOff;
            const float ox     = std::cos(theta) * r;
            const float oy     = std::sin(theta) * r;
            outTarget->x += right.x * ox + up.x * oy;
            outTarget->y += right.y * ox + up.y * oy;
            outTarget->z += right.z * ox + up.z * oy;
        }
    }
}

inline void EnsureCHairDefaultsCaptured() {
    if (g_aimGlobalsCaptured) return;
    g_origCHairMultX = *reinterpret_cast<const float*>(0x00B6EC14);
    g_origCHairMultY = *reinterpret_cast<const float*>(0x00B6EC10);
    if (!std::isfinite(g_origCHairMultX) || g_origCHairMultX < 0.2f || g_origCHairMultX > 0.8f) g_origCHairMultX = 0.530f;
    if (!std::isfinite(g_origCHairMultY) || g_origCHairMultY < 0.2f || g_origCHairMultY > 0.8f) g_origCHairMultY = 0.400f;
    g_aimGlobalsCaptured = true;
}

inline void RestoreVanillaCHairOffsets() {
    if (!g_otsAppliedCrosshair || !g_aimGlobalsCaptured) return;
    *reinterpret_cast<float*>(0x00B6EC14) = g_origCHairMultX;
    *reinterpret_cast<float*>(0x00B6EC10) = g_origCHairMultY;
    g_otsAppliedCrosshair = false;
}

// Verified at 0x00527A95 -> CCam::Process_AimWeapon (0x00521500, ret 0x10):
// Positions the camera closer over CJ's right shoulder (GTA 5/6 framing) and centers the aim
// reticle while letting GTA SA's native DuckPedAdjustment & CameraColDetAndReact handle crouch & walls!
void __fastcall HookedProcessAimWeapon(void* cam, void*, sa::CVector* target, float targetOrient, float f1, float f2) {
    if (!g_origProcessAimWeapon) return;
    EnsureCHairDefaultsCaptured();

    auto* camRaw = reinterpret_cast<uint8_t*>(cam);
    const uint16_t mode = *reinterpret_cast<const uint16_t*>(camRaw + 0x0C);
    void* targetEnt     = *reinterpret_cast<void* const*>(camRaw + 0x21C);
    sa::CPed* playerPed = sa::FindPlayerPed(0);

    bool applyOts = false;
    uint32_t wid  = 0;
    if (ShouldUseOtsAimCam() && mode == 53 && target != nullptr &&
        sa::IsPedValid(playerPed) && targetEnt == playerPed &&
        !playerPed->IsInVehicle() && !sa::IsCutsceneRunning() &&
        !sa::IsPauseMenuActive() && !modbus::IsAnyModalMenuOpen())
    {
        if (const sa::CWeapon* aw = playerPed->GetActiveWeapon(); aw && IsThirdPersonFirearm(aw->m_nType)) {
            wid      = aw->m_nType;
            applyOts = true;
        }
    }

    if (!applyOts) {
        RestoreVanillaCHairOffsets();
        g_origProcessAimWeapon(cam, target, targetOrient, f1, f2);
        return;
    }

    // Center crosshair horizontally & bring slightly closer to screen center (GTA 5/6 aiming ergonomics)
    *reinterpret_cast<float*>(0x00B6EC14) = 0.500f;
    *reinterpret_cast<float*>(0x00B6EC10) = 0.455f;
    g_otsAppliedCrosshair = true;

    // Select weapon-class-aware over-the-shoulder framing so pistols, shotguns, SMGs & rifles all match GTA 5/6:
    // Vanilla on-foot entry @ 0x008CC4C0: baseDist=1.00, cosDist=1.60 (total 2.60m), zOff=0.00
    float baseDist   = 0.62f;
    float cosDist    = 0.88f; // ~1.50m level dist for 70-deg FOV pistols/SMGs/shotguns
    float zOff       = 0.07f;
    float extraRight = 0.24f; // + vanilla 0.20m = 0.44m total right-shoulder offset
    if (wid == 30 || wid == 31) {
        // AK-47 / M4 (50-deg aim FOV)
        baseDist   = 0.72f;
        cosDist    = 1.02f;
        zOff       = 0.06f;
        extraRight = 0.21f;
    } else if (wid == 33) {
        // Country Rifle (35-deg aim FOV)
        baseDist   = 0.85f;
        cosDist    = 1.20f;
        zOff       = 0.05f;
        extraRight = 0.18f;
    }

    // Horizontal right vector from CCam::m_fAlpha (+0xBC): front=(-cos a, -sin a), right=(-sin a, cos a)
    const float alpha  = *reinterpret_cast<const float*>(camRaw + 0xBC);
    const float rightX = -std::sin(alpha);
    const float rightY =  std::cos(alpha);

    sa::CVector modTarget = *target;
    sa::CVector probeStart{modTarget.x, modTarget.y, modTarget.z + 0.50f};
    sa::CVector probeEnd{modTarget.x + rightX * (extraRight + 0.10f),
                         modTarget.y + rightY * (extraRight + 0.10f),
                         modTarget.z + 0.50f};
    sa::CColPoint cp{};
    sa::CEntity* hitEnt = nullptr;
    float safeRight = extraRight;
    if (sa::ProcessLineOfSight(probeStart, probeEnd, cp, hitEnt, true, true, false, true, false, false, false, false)) {
        float dx = cp.m_vecPoint.x - probeStart.x;
        float dy = cp.m_vecPoint.y - probeStart.y;
        float d  = std::sqrt(dx * dx + dy * dy);
        safeRight = std::clamp(d - 0.08f, 0.0f, extraRight);
    }
    modTarget.x += rightX * safeRight;
    modTarget.y += rightY * safeRight;

    // Temporarily override on-foot aim distance & height constants during this single call
    auto* pBaseDist = reinterpret_cast<float*>(0x008CC4C0);
    auto* pCosDist  = reinterpret_cast<float*>(0x008CC4C4);
    auto* pZOff     = reinterpret_cast<float*>(0x008CC4D0);
    const float saveBase = *pBaseDist;
    const float saveCos  = *pCosDist;
    const float saveZ    = *pZOff;

    *pBaseDist = baseDist;
    *pCosDist  = cosDist;
    *pZOff     = zOff;

    g_origProcessAimWeapon(cam, &modTarget, targetOrient, f1, f2);

    *pBaseDist = saveBase;
    *pCosDist  = saveCos;
    *pZOff     = saveZ;
}

// Verified at 0x00527A2D (MODE_ROCKETLAUNCHER=8) & 0x00527A51 (MODE_ROCKETLAUNCHER_HS=51) -> CCam::Process_Rocket (0x00511B50, ret 0x14):
// Converts BOTH RPG (35) and Heat-Seeking RPG (36) into true Over-The-Shoulder aiming while preserving 100% native
// mouse/gamepad turning, CJ heading sync, CWeapon::FireProjectile rocket launch along Cam.Front, AND native HS lock-on!
void ProcessRocketOtsImpl(FnProcessRocket origFn, void* cam, sa::CVector* target,
                          float targetOrient, float f1, float f2, int bHeatSeeking)
{
    if (!origFn) return;
    origFn(cam, target, targetOrient, f1, f2, bHeatSeeking);

    if (!ShouldUseOtsAimCam() || !cam || !target) return;
    auto* camRaw        = reinterpret_cast<uint8_t*>(cam);
    void* targetEnt     = *reinterpret_cast<void* const*>(camRaw + 0x21C);
    sa::CPed* playerPed = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(playerPed) || targetEnt != playerPed ||
        playerPed->IsInVehicle() || sa::IsCutsceneRunning() ||
        sa::IsPauseMenuActive() || modbus::IsAnyModalMenuOpen())
    {
        return;
    }

    const sa::CWeapon* aw = playerPed->GetActiveWeapon();
    if (!aw || (aw->m_nType != 35u && aw->m_nType != 36u)) return;

    // Read normalized Cam.Front (+0x190) computed by vanilla Process_Rocket
    sa::CVector front = *reinterpret_cast<const sa::CVector*>(camRaw + 0x190);
    const float fLen = front.Length();
    if (fLen < 0.001f) return;
    front.x /= fLen; front.y /= fLen; front.z /= fLen;

    // Horizontal right vector perpendicular to Front (world Z-up): Right = normalize(Front x (0,0,1)) = (fy, -fx, 0)
    const float horizLen = std::hypot(front.x, front.y);
    float rx = 0.0f, ry = 1.0f;
    if (horizLen > 0.01f) {
        rx =  front.y / horizLen;
        ry = -front.x / horizLen;
    } else {
        const float alpha = *reinterpret_cast<const float*>(camRaw + 0xBC);
        rx = -std::sin(alpha);
        ry =  std::cos(alpha);
    }

    const bool crouched = ((*reinterpret_cast<const uint32_t*>(playerPed->Raw() + 0x46C)) & 0x04000000u) != 0;
    const sa::CVector anchor{target->x, target->y, target->z + (crouched ? 0.24f : 0.62f)};

    // Tight over-the-right-shoulder framing aligned closely with the RPG tube so parallax is minimal
    constexpr float kBackDist = 1.62f;
    constexpr float kRightOff = 0.38f;
    constexpr float kUpOff    = 0.24f;

    sa::CVector desired{
        anchor.x - front.x * kBackDist + rx * kRightOff,
        anchor.y - front.y * kBackDist + ry * kRightOff,
        anchor.z - front.z * kBackDist + kUpOff
    };

    // Wall/vehicle collision raycast so camera smoothly pulls forward instead of clipping geometry
    sa::CColPoint cp{};
    sa::CEntity* hitEnt = nullptr;
    if (sa::ProcessLineOfSight(anchor, desired, cp, hitEnt, true, true, false, true, false, false, false, false)) {
        sa::CVector d = desired - anchor;
        const float fullD = d.Length();
        if (fullD > 0.05f) {
            sa::CVector hitD = cp.m_vecPoint - anchor;
            const float safeD = std::clamp(hitD.Length() - 0.22f, 0.35f, fullD);
            const float ratio = safeD / fullD;
            desired = {anchor.x + d.x * ratio, anchor.y + d.y * ratio, anchor.z + d.z * ratio};
        }
    }

    // Smoothly align CJ's heading with Cam.Front (already set by Process_Rocket — zero raycast edge-snapping stutter!)
    // Suppress vanilla CWeaponEffects gCrossHair[0] (0x00C8A838) stretched 3D HS-RPG crosshair
    // so ONLY our crisp ImGui OTS rocket sight & lock-on target brackets render!
    *reinterpret_cast<uint8_t*>(0x00C8A838) = 0u;

    // Apply OTS camera position & tactical 54-deg FOV, then rebuild RW Up/Right vectors cleanly
    *reinterpret_cast<sa::CVector*>(camRaw + 0x19C) = desired;
    *reinterpret_cast<float*>(camRaw + 0xB4)        = 54.0f;
    using FnReadyRW = void(__thiscall*)(void*);
    reinterpret_cast<FnReadyRW>(0x00509CE0)(cam);

    // Guarantee CJ & his rocket launcher stay fully visible in 3rd-person OTS view
    playerPed->Raw()[0x1C]  |= 0x80u;                  // bIsVisible
    playerPed->Raw()[0x474] &= static_cast<uint8_t>(~0x02u); // !bDontRender
    if (uint8_t* playerData = *reinterpret_cast<uint8_t**>(playerPed->Raw() + 0x480)) {
        *reinterpret_cast<uint32_t*>(playerData + 0x34) |= 0x1000u; // m_bRenderWeapon
    }
}

void __fastcall HookedProcessRocket(void* cam, void*, sa::CVector* target, float targetOrient, float f1, float f2, int bHeatSeeking) {
    ProcessRocketOtsImpl(g_origProcessRocket, cam, target, targetOrient, f1, f2, bHeatSeeking);
}

void __fastcall HookedProcessRocketHs(void* cam, void*, sa::CVector* target, float targetOrient, float f1, float f2, int bHeatSeeking) {
    ProcessRocketOtsImpl(g_origProcessRocketHs, cam, target, targetOrient, f1, f2, bHeatSeeking);
}

// Verified at 0x0058FBBF -> CHud::DrawCrossHairs (0x0058E020):
// Replaces 3rd-person firearm & OTS RPG/HS-RPG crosshairs with our dumb Dear ImGui Crosshair component while
// passing Sniper/Camera/Vehicle-turret/Gamepad-lockon cleanly through to vanilla!
void __cdecl HookedDrawCrossHairs() {
    uikit_imgui::EnsureAttached();
    const uint16_t camMode = sa::camera::GetActiveCamMode();
    if (camMode != 53) {
        RestoreVanillaCHairOffsets();
    }

    // Over-The-Shoulder RPG (mode 8) & Heat-Seeking RPG (mode 51): suppress vanilla fullscreen rocket overlay
    // and draw crisp tactical ImGui rocket sight at exact screen center (+ projected HS target lock-on brackets)!
    if ((camMode == 8 || camMode == 51) && ShouldUseOtsAimCam() && modbus::GetImGui() != nullptr) {
        if (!sa::hud_raw::IsHudVisible() || sa::IsPauseMenuActive() || sa::IsCutsceneRunning() ||
            sa::camera::GetFadeAlpha() >= 140.0f || modbus::IsAnyModalMenuOpen())
        {
            return;
        }
        const float sw       = static_cast<float>(std::max(640, sa::GetScreenWidth()));
        const float sh       = static_cast<float>(std::max(448, sa::GetScreenHeight()));
        const float uiScale  = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
        const float dpiScale = std::clamp((sh / 1080.0f) * uiScale, 0.80f, 1.85f);

        ui::CrosshairProps props{};
        props.cx    = sw * 0.5f;
        props.cy    = sh * 0.5f;
        props.style = ui::CrosshairStyle::Rocket;
        props.tone  = ui::CrosshairTone::Neutral;
        props.scale = dpiScale;
        props.alpha = 1.0f;

        // Heat-Seeking RPG lock-on telemetry (verified in CCam::Process_Rocket @ 0x00511EC8..0x005120E1):
        // playerData+0x94 = lockStartMs, playerData+0x98 = targetEntity, locked after > 1500ms (0x5DC)
        if (camMode == 51) {
            sa::CPed* ped = sa::FindPlayerPed(0);
            if (sa::IsPedValid(ped)) {
                const uint8_t* playerData = *reinterpret_cast<const uint8_t* const*>(ped->Raw() + 0x480);
                if (playerData) {
                    const sa::CEntity* tgt = *reinterpret_cast<const sa::CEntity* const*>(playerData + 0x98);
                    if (tgt != nullptr && !IsBadReadPtr(tgt, sizeof(sa::CEntity))) {
                        const uint32_t lockStartMs = *reinterpret_cast<const uint32_t*>(playerData + 0x94);
                        const uint32_t nowGameMs   = *reinterpret_cast<const uint32_t*>(0x00B7CB84);
                        const uint32_t elapsed     = (nowGameMs >= lockStartMs) ? (nowGameMs - lockStartMs) : 0u;
                        const bool     locked      = (elapsed > 1500u);
                        const float    prog01      = std::clamp(static_cast<float>(elapsed) / 1500.0f, 0.0f, 1.0f);

                        props.tone           = locked ? ui::CrosshairTone::Locked : ui::CrosshairTone::Locking;
                        props.lockProgress01 = prog01;
                        props.lockedOn       = locked;

                        float lx = 0.0f, ly = 0.0f;
                        if (sa::WorldToScreen(tgt->GetPosition(), lx, ly)) {
                            props.hasLockTarget = true;
                            props.lockX         = lx;
                            props.lockY         = ly;
                        }
                    }
                }
            }
        }
        ui::RenderCrosshair(props);
        return;
    }

    if (!ShouldUseImGuiCrosshair()) {
        if (g_origDrawCrossHairs) g_origDrawCrossHairs();
        return;
    }

    // Pass first-person sniper/camera/turret modes straight through to vanilla scope/viewfinder!
    if (camMode != 53 && camMode != 55 && camMode != 65) {
        if (g_origDrawCrossHairs) g_origDrawCrossHairs();
        return;
    }

    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped)) {
        g_crossBloom01 = 0.0f;
        return;
    }

    // If gamepad auto-lock target is active ([ped+0x71C] != nullptr), let vanilla draw its target lock ring
    void* targetedObj = *reinterpret_cast<void* const*>(ped->Raw() + 0x71C);
    if (targetedObj != nullptr) {
        if (g_origDrawCrossHairs) g_origDrawCrossHairs();
        return;
    }

    // Match vanilla CHud::DrawCrossHairs visibility rules (verified at 0x0058E136..0x0058E1E1):
    // CPlayerPedData::m_bFreeAiming bit 0x08 @ [playerData + 0x34]
    const uint8_t* playerData = *reinterpret_cast<const uint8_t* const*>(ped->Raw() + 0x480);
    if (!playerData || (playerData[0x34] & 0x08u) == 0) {
        g_crossBloom01 = 0.0f;
        return;
    }
    const uint32_t pedState = ped->GetPedState();
    if (pedState == 0x3B || pedState == 0x39) {
        g_crossBloom01 = 0.0f;
        return;
    }
    if (camMode == 53 && *reinterpret_cast<const uint8_t*>(0x00B6F080) != 0) {
        return;
    }

    const sa::CWeapon* aw = ped->GetActiveWeapon();
    if (!aw || !IsThirdPersonFirearm(aw->m_nType)) {
        if (g_origDrawCrossHairs) g_origDrawCrossHairs();
        return;
    }

    if (!sa::hud_raw::IsHudVisible() || sa::IsPauseMenuActive() || sa::IsCutsceneRunning() ||
        sa::camera::GetFadeAlpha() >= 140.0f || modbus::IsAnyModalMenuOpen())
    {
        return;
    }

    const uint32_t wid       = aw->m_nType;
    const uint32_t clip      = aw->m_nAmmoInClip;
    const uint32_t totalAmmo = aw->m_nTotalAmmo;
    const uint32_t wstate    = aw->m_nState;
    const uint32_t nowMs     = GetTickCount();
    const bool     isShotgun = IsShotgunWeapon(wid);

    float dt = (g_lastBloomMs != 0) ? (static_cast<float>(nowMs - g_lastBloomMs) * 0.001f) : 0.016f;
    dt = std::clamp(dt, 0.001f, 0.08f);
    g_lastBloomMs = nowMs;

    // Detect fired shots cleanly across semi-auto, shotguns & rapid full-auto weapons
    bool firedShot = false;
    if (wid == g_lastCrossWeapId) {
        if (clip < g_lastCrossClip || totalAmmo < g_lastCrossTotal) {
            firedShot = true;
        } else if (wstate == 1 && g_lastCrossState != 1) {
            firedShot = true;
        }
    } else {
        g_crossBloom01 = 0.0f;
    }
    g_lastCrossWeapId = wid;
    g_lastCrossClip   = clip;
    g_lastCrossTotal  = totalAmmo;
    g_lastCrossState  = wstate;

    const int8_t bloomSkillTier = (wid >= 22 && wid <= 32) ? std::clamp<int8_t>(ped->GetWeaponSkill(wid), 0, 2) : 1;
    const sa::CWeaponInfo* bloomWi = sa::GetWeaponInfo(wid, bloomSkillTier);
    const float liveAcc = (bloomWi && bloomWi->m_fAccuracy > 0.05f) ? bloomWi->m_fAccuracy : 1.0f;

    if (firedShot) {
        if (isShotgun) {
            g_crossBloom01 = 1.0f;
        } else {
            // Accuracy upgrades (compensator, grip, scope, laser) noticeably reduce per-shot recoil bloom!
            const float bloomAccMult = std::clamp(1.0f / std::pow(std::max(0.25f, liveAcc), 0.45f), 0.48f, 1.25f);
            const float baseStep = (wid == 22 || wid == 23 || wid == 24 || wid == 33) ? 0.30f : 0.24f;
            g_crossBloom01 = std::min(1.0f, g_crossBloom01 + baseStep * bloomAccMult);
        }
    } else {
        const float recMult   = std::clamp(std::pow(std::max(0.25f, liveAcc), 0.35f), 0.85f, 1.65f);
        const float decayRate = (isShotgun ? 6.0f : 8.0f) * recMult;
        g_crossBloom01 *= std::exp(-dt * decayRate);
        if (g_crossBloom01 < 0.008f) g_crossBloom01 = 0.0f;
    }

    // Exact screen projection matching CCamera::Find3rdPersonCamTargetVector & CHud::DrawCrossHairs
    const float sw = static_cast<float>(std::max(640, sa::GetScreenWidth()));
    const float sh = static_cast<float>(std::max(448, sa::GetScreenHeight()));
    const float cx = sw * (*reinterpret_cast<const float*>(0x00B6EC14));
    const float cy = sh * (*reinterpret_cast<const float*>(0x00B6EC10));

    // Subtle hostile red tint when aiming directly at any living ped
    ui::CrosshairTone tone = ui::CrosshairTone::Neutral;
    sa::CVector aimSrc{}, aimDst{};
    sa::camera::Find3rdPersonCamTargetVector(85.0f, sa::camera::GetPosition(), &aimSrc, &aimDst);
    sa::CColPoint cp{};
    sa::CEntity* hitEnt = nullptr;
    if (sa::ProcessLineOfSight(aimSrc, aimDst, cp, hitEnt, true, true, true, false, false, false, false, false) &&
        hitEnt != nullptr && hitEnt != ped && ((reinterpret_cast<const uint8_t*>(hitEnt)[0x36] & 0x07u) == 3u))
    {
        auto* targetPed = reinterpret_cast<const sa::CPed*>(hitEnt);
        if (targetPed->GetHealth() > 0.0f) {
            tone = ui::CrosshairTone::Hostile;
        }
    }

    const float uiScale  = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
    const float dpiScale = std::clamp((sh / 1080.0f) * uiScale, 0.80f, 1.85f);

    // 1:1 Synchronized Tight Spread Radius (EXACT match with HookedFireInstantHitAimRay above!)
    float targetSpreadPx = 0.0f;
    {
        const float aspect   = std::clamp(*reinterpret_cast<const float*>(0x00C3EFA4), 1.0f, 3.5f);
        const float hFovRad  = std::clamp(sa::camera::GetActiveCamFov(), 15.0f, 120.0f) * (3.14159265f / 180.0f);
        const float halfTanY = std::max(0.05f, std::tan(hFovRad * 0.5f) / aspect);

        if (isShotgun) {
            const int8_t skillTier = std::clamp<int8_t>(ped->GetWeaponSkill(wid), 0, 2);
            const sa::CWeaponInfo* wi = sa::GetWeaponInfo(wid, skillTier);
            const float invAcc = (wi && wi->m_fAccuracy > 0.05f) ? (1.0f / std::pow(std::max(0.25f, wi->m_fAccuracy), 0.65f)) : 1.0f;
            targetSpreadPx = std::clamp(14.0f * dpiScale * invAcc, 8.5f * dpiScale, 30.0f * dpiScale);
        } else if (g_crossBloom01 > 0.015f) {
            const float spreadRad = ComputeTightSpreadRad(ped, wid, g_crossBloom01);
            const float rawPx     = (std::tan(spreadRad) / halfTanY) * (sh * 0.5f);
            targetSpreadPx        = std::clamp(rawPx + 2.5f * dpiScale, 5.5f * dpiScale, 48.0f * dpiScale);
        }
    }
    if (g_smoothSpreadPx <= 0.1f || targetSpreadPx > g_smoothSpreadPx) {
        const float kUp = 1.0f - std::exp(-dt * 28.0f);
        g_smoothSpreadPx += (targetSpreadPx - g_smoothSpreadPx) * kUp;
    } else {
        const float kDn = 1.0f - std::exp(-dt * 14.0f);
        g_smoothSpreadPx += (targetSpreadPx - g_smoothSpreadPx) * kDn;
    }

    ui::CrosshairProps props{};
    props.cx             = cx;
    props.cy             = cy;
    props.style          = isShotgun ? ui::CrosshairStyle::Shotgun : ui::CrosshairStyle::Dot;
    props.tone           = tone;
    props.bloom01        = g_crossBloom01;
    props.spreadRadiusPx = g_smoothSpreadPx;
    props.scale          = dpiScale;
    props.alpha          = 1.0f;
    ui::RenderCrosshair(props);
}

// ============================================================================
// 0B. GTA 5-Style ImGui Radio Wheel + Native MODELS\FRONTEN1.TXD Station Logos
// ============================================================================
struct RadioStationDef {
    int8_t      stationId;   // CAERadioTrackManager ID (1..12 = stations, 13 = Off)
    const char* texName;     // Sprite in MODELS\FRONTEN1.TXD (nullptr for Off)
    const char* shortCode;   // Clean fallback label
    const char* nameRus;
    const char* nameEng;
    const char* genreRus;
    const char* genreEng;
};

constexpr RadioStationDef kRadioStations[13] = {
    {13, nullptr,              "OFF",  "Радио выкл.",        "Radio Off",          "Тишина",        "Muted"},
    { 1, "radio_playback",     "PBFM", "Playback FM",        "Playback FM",        "Классич. рэп",  "Classic Hip-Hop"},
    { 2, "radio_krose",        "KROS", "K-Rose",             "K-Rose",             "Кантри",        "Country"},
    { 3, "radio_KDST",         "KDST", "K-DST",              "K-DST",              "Классич. рок",  "Classic Rock"},
    { 4, "radio_bounce",       "BNCE", "Bounce FM",          "Bounce FM",          "Фанк",          "Funk"},
    { 5, "radio_SFUR",         "SFUR", "SF-UR",              "SF-UR",              "Хаус",          "House"},
    { 6, "radio_RLS",          "RLS",  "Radio Los Santos",   "Radio Los Santos",   "Западный рэп",  "West Coast Rap"},
    { 7, "radio_RADIOX",       "RADX", "Radio X",            "Radio X",            "Альтернатива",  "Alternative Rock"},
    { 8, "radio_csr",          "CSR",  "CSR 103.9",          "CSR 103.9",          "Нью-джек-свинг","New Jack Swing"},
    { 9, "radio_kjah",         "KJAH", "K-JAH West",         "K-JAH West",         "Регги и даб",   "Reggae & Dub"},
    {10, "radio_mastersounds", "MSTR", "Master Sounds 98.3", "Master Sounds 98.3", "Соул и грув",   "Rare Groove"},
    {11, "radio_WCTR",         "WCTR", "WCTR",               "WCTR",               "Разговорное",   "Talk Radio"},
    {12, "radio_TPLAYER",      "USER", "Своя музыка",        "User Track Player",  "Свой плейлист", "Custom Tracks"},
};

void*    g_radioTextures[13]  = {};
int32_t  g_radioTxdSlot       = -1;
bool     g_radioTxdAttempted  = false;

enum class RadioWheelMode : uint8_t {
    Closed = 0,
    HoldKey,
    QuickScroll
};

RadioWheelMode g_radioMode          = RadioWheelMode::Closed;
bool           g_radioKeyWasDown    = false;
bool           g_radioF5WasDown     = false;
uint32_t       g_radioKeyDownMs     = 0;
uint32_t       g_radioQuickUntilMs  = 0;
int            g_radioHoveredSec    = 0;
float          g_radioVecX          = 0.0f;
float          g_radioVecY          = -44.0f;
int8_t         g_radioBannerStation = -1;
uint32_t       g_radioBannerUntilMs = 0;

bool ShouldUseRadioWheel() {
    auto* bus = modbus::GetBus();
    return bus && bus->enableRadioWheel && (bus->radioWheelTriggerMode < 3u) &&
           bus->imguiApi && bus->imguiApi->isReady;
}

int8_t GetCurrentRadioStationId() {
    using Fn = int8_t(__thiscall*)(void*);
    int8_t id = reinterpret_cast<Fn>(0x004E83F0)(reinterpret_cast<void*>(0x008CB6F8));
    if (id < 1 || id > 13) return 13;
    return id;
}

void TuneRadioStation(int8_t stationId) {
    if (stationId < 1 || stationId > 13) stationId = 13;
    using FnStart = void(__thiscall*)(void*, int8_t, int8_t, float, uint8_t);
    reinterpret_cast<FnStart>(0x004EB3C0)(reinterpret_cast<void*>(0x008CB6F8), stationId, 0, 0.0f, 0);
}

int FindRadioSectorById(int8_t stationId) {
    for (int i = 0; i < 13; ++i) {
        if (kRadioStations[i].stationId == stationId) return i;
    }
    return 0;
}

void EnsureRadioIconsLoaded() {
    if (g_radioTxdAttempted) return;
    g_radioTxdAttempted = true;

    using FnFindSlot = int32_t(__cdecl*)(const char*);
    using FnAddSlot  = int32_t(__cdecl*)(const char*);
    using FnLoadTxd  = bool(__cdecl*)(int32_t, const char*);
    using FnVoidSlot = void(__cdecl*)(int32_t);
    using FnVoidNo   = void(__cdecl*)();
    using FnTexRead  = void*(__cdecl*)(const char*, const char*);

    const auto findSlot = reinterpret_cast<FnFindSlot>(0x00731850);
    const auto addSlot  = reinterpret_cast<FnAddSlot>(0x00731C80);
    const auto loadTxd  = reinterpret_cast<FnLoadTxd>(0x007320B0);
    const auto addRef   = reinterpret_cast<FnVoidSlot>(0x00731A00);
    const auto setCur   = reinterpret_cast<FnVoidSlot>(0x007319C0);
    const auto pushCur  = reinterpret_cast<FnVoidNo>(0x007316A0);
    const auto popCur   = reinterpret_cast<FnVoidNo>(0x007316B0);
    const auto texRead  = reinterpret_cast<FnTexRead>(0x007F3AC0);

    int32_t slot = findSlot("gta5_radio");
    if (slot < 0) slot = addSlot("gta5_radio");
    if (slot < 0) return;

    if (!loadTxd(slot, "MODELS\\FRONTEN1.TXD")) {
        modlog::Info("[RadioWheel] Could not load MODELS\\FRONTEN1.TXD into slot %d (using text fallback).", slot);
        return;
    }
    addRef(slot);
    g_radioTxdSlot = slot;

    pushCur();
    setCur(slot);
    int loaded = 0;
    for (int i = 0; i < 13; ++i) {
        if (kRadioStations[i].texName) {
            g_radioTextures[i] = texRead(kRadioStations[i].texName, "");
            if (g_radioTextures[i]) ++loaded;
        }
    }
    popCur();
    modlog::Info("[RadioWheel] Loaded %d/12 native radio station icons from MODELS\\FRONTEN1.TXD (slot=%d).", loaded, slot);
}

// Intercepts CAERadioTrackManager::DisplayRadioStationName -> CFont::PrintString @ 0x004E9FF1
// Suppresses the ugly vanilla yellow top-center radio label!
void __cdecl HookedPrintRadioName(float x, float y, const char* text) {
    if (ShouldUseRadioWheel()) {
        // When entering a vehicle or switching via script, show compact modern station chip if wheel isn't open
        if (g_radioMode == RadioWheelMode::Closed) {
            g_radioBannerStation = GetCurrentRadioStationId();
            g_radioBannerUntilMs = GetTickCount() + 2000u;
        }
        return;
    }
    if (g_origPrintRadioName) g_origPrintRadioName(x, y, text);
}

bool VehicleHasRadio(sa::CPed* ped) {
    if (!sa::IsPedValid(ped) || !ped->IsInVehicle()) return false;
    auto* veh = reinterpret_cast<sa::CVehicle*>(ped->GetVehiclePtr());
    if (!veh) return false;
    // Bicycles (BMX, Mountain Bike, Bike) have NO car radio!
    if (veh->GetSubClass() == sa::VEHICLE_BMX) return false;
    return true;
}

// Pre-Scripts input tick (0x0053BFC7): runs BEFORE GTA SA's vehicle radio & camera consume Mouse Wheel / R / F5!
void TickRadioWheelInput() {
    auto* bus = modbus::GetBus();
    if (!ShouldUseRadioWheel() || !bus || sa::GetGameState() != 9) {
        g_radioMode       = RadioWheelMode::Closed;
        g_radioKeyWasDown = false;
        g_radioF5WasDown  = false;
        return;
    }

    sa::CPed* ped = sa::FindPlayerPed(0);
    const bool canUse = VehicleHasRadio(ped) &&
                        !sa::IsPauseMenuActive() && !sa::IsCutsceneRunning() &&
                        !modbus::IsAnyModalMenuOpen() &&
                        integrations::sacoop::IsGameWindowFocused() &&
                        !integrations::sacoop::IsOverlayActive();
    if (!canUse) {
        g_radioMode       = RadioWheelMode::Closed;
        g_radioKeyWasDown = false;
        g_radioF5WasDown  = false;
        return;
    }

    const uint32_t nowMs = GetTickCount();
    auto* inApi = modbus::GetInput();
    const uint8_t rMode   = (bus->radioWheelTriggerMode < 4u) ? bus->radioWheelTriggerMode : 0u;
    const bool allowHold  = (rMode == 0u || rMode == 1u);
    const bool allowScroll= (rMode == 0u || rMode == 2u);

    const int vk = (bus->radioWheelKey > 0 && bus->radioWheelKey < 255) ? bus->radioWheelKey : 'R';
    const bool rKeyDown = (inApi && inApi->isReady)
        ? inApi->isDown(static_cast<uint16_t>(input::GameAction::Veh_RadioWheel))
        : ((GetAsyncKeyState(vk) & 0x8000) != 0);
    const bool tabDown = !bus->storyPhonePriority &&
        ((inApi && inApi->isReady)
            ? (inApi->isDown(static_cast<uint16_t>(input::GameAction::Mod_WeaponWheel)) || ((GetAsyncKeyState(VK_TAB) & 0x8000) != 0))
            : ((GetAsyncKeyState(VK_TAB) & 0x8000) != 0));
    const bool keyDown  = allowHold && (rKeyDown || tabDown);
    const bool keyJust  = keyDown && !g_radioKeyWasDown;
    const bool keyRel   = !keyDown && g_radioKeyWasDown;
    const bool f5Down   = (inApi && inApi->isReady)
        ? inApi->isDown(static_cast<uint16_t>(input::GameAction::Veh_UserTrackSkip))
        : ((GetAsyncKeyState(VK_F5) & 0x8000) != 0);
    const bool f5Just   = f5Down && !g_radioF5WasDown;
    g_radioKeyWasDown   = keyDown;
    g_radioF5WasDown    = f5Down;

    // Suppress vanilla GTA SA TAB stats overlay while holding TAB in vehicle for our Radio Wheel + Stats Cards!
    if (tabDown && allowHold) {
        uint8_t* pad = sa::GetPad0();
        *reinterpret_cast<int16_t*>(pad + 0x16) = 0; // NewState.Select / ShowStats
        *reinterpret_cast<int16_t*>(pad + 0x24) = 0; // NewState.ButtonL2 / Secondary stats trigger
    }

    auto* ms = sa::GetNewMouseState();
    const bool wheelUp   = ms && (ms->wheelUp != 0);
    const bool wheelDown = ms && (ms->wheelDown != 0);

    auto syncCursorVecToHovered = [&]() {
        constexpr float kPi2 = 6.28318530718530717959f;
        const float mid = -1.57079632f + static_cast<float>(g_radioHoveredSec) * (kPi2 / 13.0f);
        g_radioVecX = std::cos(mid) * 44.0f;
        g_radioVecY = std::sin(mid) * 44.0f;
    };

    auto openQuickStep = [&](int delta) {
        EnsureRadioIconsLoaded();
        if (g_radioMode == RadioWheelMode::Closed) {
            g_radioHoveredSec = FindRadioSectorById(GetCurrentRadioStationId());
        }
        g_radioHoveredSec   = (g_radioHoveredSec + delta + 13) % 13;
        g_radioMode         = RadioWheelMode::QuickScroll;
        g_radioQuickUntilMs = nowMs + 1450u;
        syncCursorVecToHovered();
        TuneRadioStation(kRadioStations[g_radioHoveredSec].stationId);
        sa::PlayFrontendSound(sa::SFX_SCROLL);
    };

    if (keyJust) {
        g_radioKeyDownMs = nowMs;
        if (g_radioMode == RadioWheelMode::Closed) {
            g_radioHoveredSec = FindRadioSectorById(GetCurrentRadioStationId());
            syncCursorVecToHovered();
        }
    }

    // Hold RadioWheelKey (>= 90ms) -> Full interactive 13-sector GTA 5 Radio Wheel!
    if (keyDown && g_radioMode != RadioWheelMode::HoldKey && (nowMs - g_radioKeyDownMs) >= 90u) {
        EnsureRadioIconsLoaded();
        if (g_radioMode == RadioWheelMode::Closed) {
            g_radioHoveredSec = FindRadioSectorById(GetCurrentRadioStationId());
            syncCursorVecToHovered();
        }
        g_radioMode = RadioWheelMode::HoldKey;
        sa::PlayFrontendSound(sa::SFX_SCROLL);
    }

    if (g_radioMode == RadioWheelMode::HoldKey) {
        if (!keyDown) {
            const int8_t targetId = kRadioStations[std::clamp(g_radioHoveredSec, 0, 12)].stationId;
            if (targetId != GetCurrentRadioStationId()) {
                TuneRadioStation(targetId);
                sa::PlayFrontendSound(sa::SFX_SELECT);
            }
            g_radioMode = RadioWheelMode::Closed;
            return;
        }
        if (ms) {
            const float dx = ms->X;
            const float dy = -ms->Y;
            if (std::fabs(dx) > 0.25f || std::fabs(dy) > 0.25f) {
                g_radioVecX += dx * 0.85f;
                g_radioVecY += dy * 0.85f;
                const float len = std::sqrt(g_radioVecX * g_radioVecX + g_radioVecY * g_radioVecY);
                if (len > 62.0f) {
                    g_radioVecX = (g_radioVecX / len) * 62.0f;
                    g_radioVecY = (g_radioVecY / len) * 62.0f;
                }
                if (len >= 12.0f) {
                    constexpr float kPi2 = 6.28318530718530717959f;
                    float ang = std::atan2(g_radioVecY, g_radioVecX) + 1.57079632f;
                    while (ang < 0.0f) ang += kPi2;
                    while (ang >= kPi2) ang -= kPi2;
                    int nextSec = static_cast<int>(std::floor((ang + (kPi2 / 26.0f)) / (kPi2 / 13.0f))) % 13;
                    if (nextSec != g_radioHoveredSec) {
                        g_radioHoveredSec = nextSec;
                        sa::PlayFrontendSound(sa::SFX_SCROLL);
                    }
                }
            }
            if (wheelUp) {
                g_radioHoveredSec = (g_radioHoveredSec - 1 + 13) % 13;
                syncCursorVecToHovered();
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            } else if (wheelDown) {
                g_radioHoveredSec = (g_radioHoveredSec + 1) % 13;
                syncCursorVecToHovered();
                sa::PlayFrontendSound(sa::SFX_SCROLL);
            }
            // Absorb mouse look & wheel while holding Radio Wheel so vehicle camera doesn't spin!
            ms->X = 0.0f;
            ms->Y = 0.0f;
            ms->wheelUp   = 0;
            ms->wheelDown = 0;
        }
        return;
    }

    // Quick Tap R / F5 / Mouse Wheel in vehicle -> pop up GTA 5 Radio Wheel in QuickScroll mode!
    if (allowHold && keyRel && (nowMs - g_radioKeyDownMs) < 220u) {
        openQuickStep(+1);
    } else if (allowHold && f5Just) {
        openQuickStep(-1);
    } else if (allowScroll && (wheelUp || wheelDown)) {
        openQuickStep(wheelUp ? -1 : +1);
        if (ms) {
            // Prevent GTA SA's native mouse-wheel radio handler from double-skipping 2 stations!
            ms->wheelUp   = 0;
            ms->wheelDown = 0;
        }
    }

    if (g_radioMode == RadioWheelMode::QuickScroll && static_cast<int32_t>(nowMs - g_radioQuickUntilMs) >= 0) {
        g_radioMode = RadioWheelMode::Closed;
    }
}

void __cdecl HookedScriptsProcessRadio() {
    TickRadioWheelInput();
    if (g_origScriptsProcess) g_origScriptsProcess();
}

// Suppresses GTA SA's native CPad::CycleRadioStationUp/Down inside CAERadioTrackManager::CheckForRetune
// (0x004EB72A & 0x004EB753) while our Radio Wheel is enabled -> zero double-step on R/F5/Wheel and
// zero accidental skip when holding R to open the wheel!
bool __fastcall HookedRadioCycleUp(void* pad, void*) {
    if (ShouldUseRadioWheel()) return false;
    return g_origRadioCycleUp ? g_origRadioCycleUp(pad) : false;
}

bool __fastcall HookedRadioCycleDown(void* pad, void*) {
    if (ShouldUseRadioWheel()) return false;
    return g_origRadioCycleDown ? g_origRadioCycleDown(pad) : false;
}

void RenderRadioWheelHud(sa::CPed* ped, float sw, float sh, float xScale, float sy) {
    if (!ShouldUseRadioWheel()) return;
    auto* api = modbus::GetImGui();
    if (!api) return;
    const uint32_t nowMs = GetTickCount();

    if (g_radioMode != RadioWheelMode::Closed && VehicleHasRadio(ped)) {
        EnsureRadioIconsLoaded();
        const int8_t activeId = GetCurrentRadioStationId();
        ui::RadialWheel rw;
        rw.SetSectorCount(13);
        for (int i = 0; i < 13; ++i) {
            ui::WheelSectorProps sp{};
            sp.hasItems      = true;
            sp.isActive      = (kRadioStations[i].stationId == activeId);
            sp.iconTex       = g_radioTextures[i];
            sp.fallbackLabel = (i == 0) ? ui::Loc("ВЫКЛ", "OFF") : kRadioStations[i].shortCode;
            rw.SetSector(i, sp);
        }
        const auto& hov = kRadioStations[std::clamp(g_radioHoveredSec, 0, 12)];
        rw.SetHovered(g_radioHoveredSec);
        rw.SetCenter(ui::Loc(hov.nameRus, hov.nameEng), ui::Loc(hov.genreRus, hov.genreEng),
                     (hov.stationId == activeId) ? ui::ColorSuccess() : ui::ColorNormal());
        rw.Render();

        // While holding TAB/R in a vehicle, display full GTA V tactical overview cards:
        //   - Top-Right:    Character Stats (CJ)
        //   - Bottom-Right: Current Vehicle Stats (with ETS 2 red wear bars & wear breakdown note)
        //   - Top-Left:     Equipped Weapon Stats
        if (g_radioMode == RadioWheelMode::HoldKey && sa::IsPedValid(ped)) {
            auto statPct = [](uint16_t sid) -> int {
                return std::clamp(static_cast<int>(std::round(sa::stats::Get(sid) * 0.1f)), 0, 100);
            };
            const int maxHp   = std::max(100, static_cast<int>(std::round(ped->GetMaxHealth())));
            const int hp      = std::clamp(static_cast<int>(std::round(ped->GetHealth())), 0, maxHp);
            const int armor   = std::clamp(static_cast<int>(std::round(ped->GetArmor())), 0, 100);
            const int respect = statPct(sa::stats::STAT_RESPECT);
            const int stamina = statPct(sa::stats::STAT_STAMINA);
            const int muscle  = statPct(sa::stats::STAT_MUSCLE);
            const int fat     = statPct(sa::stats::STAT_FAT);

            ui::StatsCard cjCard;
            cjCard.SetTitle(ui::Loc("КАРЛ ДЖОНСОН", "CARL JOHNSON"), ui::Loc("СТАТУС", "STATS"))
                  .SetAnchor(false, 152.0f, 18.0f, 18.0f)
                  .AddBar(ui::Loc("Здоровье",     "Health"),  hp,      hp,      maxHp, "")
                  .AddBar(ui::Loc("Броня",        "Armor"),   armor,   armor,   100,   "%")
                  .AddBar(ui::Loc("Уважение",     "Respect"), respect, respect, 100,   "%")
                  .AddBar(ui::Loc("Выносливость", "Stamina"), stamina, stamina, 100,   "%")
                  .AddBar(ui::Loc("Мускулатура",  "Muscle"),  muscle,  muscle,  100,   "%")
                  .AddBar(ui::Loc("Жир",          "Fat"),     fat,     fat,     100,   "%");
            cjCard.Render();

            if (auto* bus = modbus::GetBus()) {
                if (bus->garageRenderVehicleStatsCard) {
                    bus->garageRenderVehicleStatsCard(true);
                }
                if (bus->weaponsRenderActiveWeaponStatsCard) {
                    bus->weaponsRenderActiveWeaponStatsCard(true);
                }
            }
        }
    } else if (g_radioBannerStation >= 1 && static_cast<int32_t>(g_radioBannerUntilMs - nowMs) > 0) {
        EnsureRadioIconsLoaded();
        const int idx = FindRadioSectorById(g_radioBannerStation);
        const auto& st = kRadioStations[idx];
        const float rem = static_cast<float>(g_radioBannerUntilMs - nowMs) / 2000.0f;
        const float alpha01 = std::clamp(rem * 3.5f, 0.0f, 1.0f);
        const uint8_t aText = static_cast<uint8_t>(252.0f * alpha01);

        const std::string title = ui::Loc(st.nameRus, st.nameEng);
        const std::string genre = ui::Loc(st.genreRus, st.genreEng);
        const float titlePx = std::clamp(16.0f * sy * 0.56f, 14.5f, 21.0f);
        const float subPx   = std::clamp(12.5f * sy * 0.56f, 11.5f, 16.0f);
        const float iconSz  = g_radioTextures[idx] ? std::clamp(32.0f * sy * 0.58f, 28.0f, 42.0f) : 0.0f;
        const float tw = std::max(
            api->measureTextWidth(title.c_str(), static_cast<uint8_t>(modbus::FontRole::Bold), titlePx),
            api->measureTextWidth(genre.c_str(), static_cast<uint8_t>(modbus::FontRole::Regular), subPx));
        const float padX = 12.0f;
        const float padY = 7.0f;
        const float cardW = padX + (iconSz > 0.0f ? (iconSz + 10.0f) : 0.0f) + tw + padX + 4.0f;
        const float cardH = std::max(iconSz + padY * 2.0f, titlePx + subPx + padY * 2.0f + 4.0f);
        const float bx    = (sw - cardW) * 0.5f;
        const float by    = 16.0f * sy;

        ui::SyncFromSharedBus();
        const auto& th = ui::Theme();
        const float fadeF = static_cast<float>(aText) / 255.0f;
        api->setLayer(static_cast<int32_t>(modbus::UiLayer::HudBase));
        ui::widget::HudSurface(bx, by, cardW, cardH, fadeF, true);
        float tx = bx + padX;
        if (g_radioTextures[idx]) {
            api->drawRwTexture(g_radioTextures[idx], tx, by + (cardH - iconSz) * 0.5f, iconSz, iconSz,
                               PackRgba(255, 255, 255, aText), 4.0f);
            tx += iconSz + 10.0f;
        }
        const bool isViceRadio = (th.presetId == static_cast<uint8_t>(modbus::ThemePreset::ViceNeon) && th.hudStyle != 0);
        api->drawText(tx, by + padY - 1.0f, tw + 8.0f, title.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Bold), titlePx, 1,
                      ui::prim::PackRgba(ui::WithAlpha(isViceRadio ? th.accentStrip : th.textSelected, fadeF)), true);
        api->drawText(tx, by + padY + titlePx + 1.5f, tw + 8.0f, genre.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Regular), subPx, 1,
                      ui::prim::PackRgba(ui::WithAlpha(isViceRadio ? th.accentSecondary : th.textCol, fadeF)), true);
    }
}

// ============================================================================
// 1. Modern Rectangular Radar Mask + GTA V Docked Radar Frame & Vital Bars
// ============================================================================
void GetRadarScreenRect(float& outL, float& outT, float& outR, float& outB) {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    sa::radar::TransformRadarPointToScreenSpace(-1.0f,  1.0f, x0, y0);
    sa::radar::TransformRadarPointToScreenSpace( 1.0f, -1.0f, x1, y1);
    outL = std::min(x0, x1);
    outR = std::max(x0, x1);
    outT = std::min(y0, y1);
    outB = std::max(y0, y1);
}

// Replaces GTA SA's circular Z-buffer radar mask with a crisp rectangular Z-buffer mask!
// Everything OUTSIDE [l, t, r, b] writes Z = nearScreenZ so CRadar::DrawMap tiles clip cleanly to our box!
void __cdecl HookedDrawRadarMask() {
    const auto* bus = modbus::GetBus();
    const bool isCircle = (bus && bus->theme.radarShape != 0);
    if (!ShouldUseImGuiHud() || isCircle) {
        if (g_origDrawRadarMask) g_origDrawRadarMask();
        return;
    }

    float l = 0, t = 0, r = 0, b = 0;
    GetRadarScreenRect(l, t, r, b);
    l = std::floor(l); t = std::floor(t);
    r = std::ceil(r);  b = std::ceil(b);
    if (r - l < 20.0f || b - t < 20.0f) {
        if (g_origDrawRadarMask) g_origDrawRadarMask();
        return;
    }

    // Write Z=near ONLY (alpha=0, color writes masked by SRCBLEND=ZERO, DESTBLEND=ONE) on 4 exterior bands
    integrations::proper_shaders::RwRenderStateGuard rwGuard;
    sa::rw::RenderStateSet(sa::rw::STATE_TEXTURERASTER,     0);
    sa::rw::RenderStateSet(sa::rw::STATE_ZTESTENABLE,       0);
    sa::rw::RenderStateSet(sa::rw::STATE_ZWRITEENABLE,      1);
    sa::rw::RenderStateSet(sa::rw::STATE_SHADEMODE,         1);
    sa::rw::RenderStateSet(sa::rw::STATE_VERTEXALPHAENABLE, 1);
    sa::rw::RenderStateSet(sa::rw::STATE_SRCBLEND,          1); // ZERO
    sa::rw::RenderStateSet(sa::rw::STATE_DESTBLEND,         2); // ONE
    sa::rw::RenderStateSet(sa::rw::STATE_FOGENABLE,         0);
    sa::rw::RenderStateSet(sa::rw::STATE_CULLMODE,          1); // NONE

    const float z   = sa::rw::GetNearScreenZ();
    const float rhw = sa::rw::GetRecipNearClip();
    const uint32_t c = sa::rw::PackColor(0, 0, 0, 0);

    auto drawZRect = [&](float x0, float y0, float x1, float y1) {
        if (x1 <= x0 || y1 <= y0) return;
        sa::rw::RwIm2DVertex v[4] = {
            {x0, y0, z, rhw, c, 0, 0},
            {x1, y0, z, rhw, c, 0, 0},
            {x0, y1, z, rhw, c, 0, 0},
            {x1, y1, z, rhw, c, 0, 0}
        };
        sa::rw::Im2DRenderPrimitive(sa::rw::PRIM_TRISTRIP, v, 4);
    };

    // Mask outside rectangle [l, t, r, b] across screen bounds
    const float pad = 420.0f;
    drawZRect(l - pad, t - pad, r + pad, t);       // Top band
    drawZRect(l - pad, b,       r + pad, b + pad); // Bottom band
    drawZRect(l - pad, t,       l,       b);       // Left band
    drawZRect(r,       t,       r + pad, b);       // Right band

    // Restore ZTEST=1, ZWRITE=0 for subsequent CRadar::DrawMap tiles
    sa::rw::RenderStateSet(sa::rw::STATE_ZTESTENABLE,  1);
    sa::rw::RenderStateSet(sa::rw::STATE_ZWRITEENABLE, 0);
}

void RenderRadarFramePreBlips() {
    if (!ShouldUseImGuiHud()) return;
    // When Dear ImGui host is ready, RadarOverlayImGui renders crisp anti-aliased radar frame & detached vitals!
    if (modbus::GetImGui() != nullptr) return;
    if (!sa::hud_raw::IsHudVisible() || sa::hud_raw::IsRadarDisabled() ||
        sa::IsPauseMenuActive() || sa::IsCutsceneRunning() ||
        IsFirstPersonScopeOrCameraActive() ||
        sa::camera::GetFadeAlpha() >= 140.0f)
    {
        return;
    }

    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped)) return;

    float rl = 0, rt = 0, rr = 0, rb = 0;
    GetRadarScreenRect(rl, rt, rr, rb);
    rl = std::floor(rl); rt = std::floor(rt);
    rr = std::ceil(rr);  rb = std::ceil(rb);
    const float rw = rr - rl;
    const float rh = rb - rt;
    if (rw < 32.0f || rh < 32.0f) return;

    float sw = 0, sh = 0, xScale = 1.0f, sy = 1.0f;
    float uiScale = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
    integrations::widescreen::GetScreenScales(sw, sh, xScale, sy, uiScale);

    ui::SyncFromSharedBus();
    const auto& th        = ui::Theme();
    const bool  isClassic = (th.hudStyle != 0);
    const bool  hasDeco   = (th.decorationId != static_cast<uint8_t>(modbus::UiDecoration::None));
    const bool  isCircle  = (th.radarShape != 0);
    // In GTA SA Classic HUD mode, Health/Armor/Breath live in the classic top-right cluster -> never duplicate under radar!
    const bool  hideRadarVitals = (th.vitalsLayout != 0) || isClassic;

    const float hp    = std::max(0.0f, ped->GetHealth());
    const float maxHp = std::max(100.0f, ped->GetMaxHealth());
    const float hpF   = std::clamp(hp / maxHp, 0.0f, 1.0f);
    const float armF  = std::clamp(ped->GetArmor() / 100.0f, 0.0f, 1.0f);
    const bool  inWtr = ped->IsInWater();
    const float brMax = sa::GetPlayerMaxBreath();
    const float brCur = sa::GetPlayerBreath(ped);
    const float brF   = std::clamp(brCur / std::max(1.0f, brMax), 0.0f, 1.0f);
    const bool  showBreath = inWtr || (brF < 0.98f);
    const bool  lowHp = (hpF < 0.25f);
    const uint8_t pulse = lowHp ? static_cast<uint8_t>(185 + 65 * std::sin(static_cast<float>(GetTickCount()) * 0.014f)) : 255;

    integrations::proper_shaders::RwRenderStateGuard rwGuard;
    rwGuard.Configure2DFlat();

    if (isCircle) {
        const float cx  = (rl + rr) * 0.5f;
        const float cy  = (rt + rb) * 0.5f;
        const float rad = std::min(rw, rh) * 0.5f;
        ui::widget::RadarCircleFrameRW(cx, cy, rad, hpF, armF, brF, showBreath,
                                       !hideRadarVitals, lowHp, pulse, sy);
    } else {
        const float pad   = hasDeco ? 4.0f : 3.0f;
        const float barH  = std::floor(std::clamp(6.0f * sy * 0.52f, 4.5f, 8.0f));
        const float footH = hideRadarVitals ? 0.0f : std::ceil(barH + 8.0f);
        ui::widget::RadarDecorFrameRW(rl, rt, rw, rh, pad, footH,
                                      hpF, armF, brF, showBreath,
                                      !hideRadarVitals, lowHp, pulse, sy);
    }
}

void HandleRadarDiscSprite(FnDrawSprite orig, void* self, const sa::CRect& r, const sa::CRGBA& c, bool isFinalQuadrant) {
    if (ShouldUseImGuiHud()) {
        if (isFinalQuadrant) {
            // Runs IMMEDIATELY BEFORE CRadar::DrawBlips() -> N icon & ALL radar markers render ON TOP!
            RenderRadarFramePreBlips();
        }
        return; // Suppress vanilla circular grey disc frame!
    }
    if (orig) orig(self, r, c);
}

void __fastcall HookedRadarDisc1(void* s, void*, const sa::CRect& r, const sa::CRGBA& c) { HandleRadarDiscSprite(g_origRadarDisc1, s, r, c, false); }
void __fastcall HookedRadarDisc2(void* s, void*, const sa::CRect& r, const sa::CRGBA& c) { HandleRadarDiscSprite(g_origRadarDisc2, s, r, c, false); }
void __fastcall HookedRadarDisc3(void* s, void*, const sa::CRect& r, const sa::CRGBA& c) { HandleRadarDiscSprite(g_origRadarDisc3, s, r, c, false); }
void __fastcall HookedRadarDisc4(void* s, void*, const sa::CRect& r, const sa::CRGBA& c) { HandleRadarDiscSprite(g_origRadarDisc4, s, r, c, true); }

// Clamps distant minimap blips strictly INSIDE our modern radar container (0.84x margin -> zero border/HP overlap!)
float __cdecl HookedLimitRadarPoint(float* pt) {
    if (!pt) return 0.0f;
    const bool isFullMap = (*reinterpret_cast<const uint8_t*>(0x00BA67A1) != 0);
    const auto* bus = modbus::GetBus();
    const bool isCircle = (bus && bus->theme.radarShape != 0);
    if (!isFullMap && ShouldUseImGuiHud()) {
        float x = pt[0];
        float y = pt[1];
        float dist = std::sqrt(x * x + y * y);
        if (!isCircle) {
            constexpr float kSquareLimit = 0.84f;
            float m = std::max(std::fabs(x), std::fabs(y));
            if (m > kSquareLimit) {
                pt[0] = (x / m) * kSquareLimit;
                pt[1] = (y / m) * kSquareLimit;
            }
            return dist;
        } else {
            constexpr float kCircleLimit = 0.88f;
            if (dist > kCircleLimit) {
                pt[0] = (x / dist) * kCircleLimit;
                pt[1] = (y / dist) * kCircleLimit;
            }
            return dist;
        }
    }
    return g_origLimitRadarPoint ? g_origLimitRadarPoint(pt) : 0.0f;
}

struct ActiveStatToast {
    uint16_t    statId     = 0;
    std::string labelUtf8;
    bool        isIncrease = true;
    float       alpha      = 1.0f;
    uint32_t    lastSeenMs = 0;
};
ActiveStatToast g_statToast{};

inline bool IsVanillaStatBoxActive() {
    const uint16_t statId = *reinterpret_cast<const uint16_t*>(0x00BAA470); // CHud::m_nHelpMessageStatId
    const int32_t  state  = *reinterpret_cast<const int32_t*>(0x00BAA474);  // CHud::m_nHelpMessageState
    return (statId != 0u && state != 0);
}

void RenderStatUpdateToast(float sw, float sh, float xScale, float sy) {
    if (!IsVanillaStatBoxActive() || IsFirstPersonScopeOrCameraActive()) return;
    const uint32_t nowMs = GetTickCount();
    if (g_statToast.labelUtf8.empty() || (nowMs - g_statToast.lastSeenMs) > 300u) return;

    auto* api = modbus::GetImGui();
    if (!api) return;

    const auto& th = ui::Theme();
    const float a  = std::clamp(g_statToast.alpha, 0.05f, 1.0f);

    const uint16_t rawMax = *reinterpret_cast<const uint16_t*>(0x00BAA46C); // CHud::m_nHelpMessageMaxStatValue
    const float    maxVal = (rawMax >= 10u) ? static_cast<float>(rawMax) : 1000.0f;
    const float    delta  = std::fabs(*reinterpret_cast<const float*>(0x00BAA468)); // CHud::m_fHelpMessageStatUpdateValue
    using FnGetStatValue  = float(__cdecl*)(uint16_t);
    const float    curVal = reinterpret_cast<FnGetStatValue>(0x00558E40)(g_statToast.statId);

    const float curFrac  = std::clamp(curVal / maxVal, 0.0f, 1.0f);
    const float prevVal  = g_statToast.isIncrease ? (curVal - delta) : (curVal + delta);
    const float prevFrac = std::clamp(prevVal / maxVal, 0.0f, 1.0f);

    const sa::CRGBA accent = g_statToast.isIncrease ? th.textSuccess : th.textDanger;
    const float px      = std::floor(18.0f * xScale);
    const float py      = std::floor(16.0f * sy);
    const float pw      = std::ceil(std::clamp(182.0f * xScale, 220.0f, 320.0f));
    const float accentW = std::max(3.0f, 2.2f * xScale);
    const float padX    = 10.0f;
    const float hdrH    = std::ceil(std::clamp(14.5f * sy, 22.0f, 32.0f));
    const float fontPx  = std::clamp(14.0f * sy * 0.56f, 13.0f, 18.0f);
    const float barH    = std::ceil(std::clamp(6.0f * sy * 0.55f, 5.0f, 8.0f));
    const float bodyH   = fontPx + barH + 22.0f;
    const float boxH    = hdrH + bodyH;

    ui::prim::SetLayer(modbus::UiLayer::HelpToast);

    // 1. Unified FramedPanel (draws body now, strokes single crisp rounded border LAST!)
    ui::prim::FramedPanel card(px, py, pw, boxH,
                               ui::WithAlpha(th.bgBody, a),
                               ui::WithAlpha(th.borderSubtle, a),
                               th.borderThickness * xScale, th.borderThickness * sy);

    // 2. Clean Header ("ХАРАКТЕРИСТИКА" / "STAT UPDATED" + green '+' or red '-' badge)
    const std::string hdrTitle  = ui::Loc("ХАРАКТЕРИСТИКА", "STAT UPDATED");
    const std::string signBadge = g_statToast.isIncrease ? "+" : "-";
    ui::widget::Header(px + accentW, py, pw - accentW, hdrH, padX,
                       hdrTitle, signBadge,
                       th.fontSubX * 1.02f * xScale, th.fontSubY * 1.02f * sy,
                       th.fontSubX * 1.10f * xScale, th.fontSubY * 1.10f * sy,
                       xScale, sy,
                       ui::WithAlpha(th.bgHeader, a),
                       ui::WithAlpha(th.divider, a),
                       ui::WithAlpha(accent, a),
                       ui::WithAlpha(accent, a),
                       true, 0.16f);

    // 3. Semantic left accent bar
    ui::prim::AccentStrip(px + 1.0f, py + 1.0f, accentW, std::max(1.0f, boxH - 2.0f), ui::WithAlpha(accent, a));

    // 4. Stat Name + Percentage + Sleek Animated ProgressBar with gain/loss highlight
    const float innerX = px + accentW + padX;
    const float innerW = std::max(40.0f, pw - accentW - padX * 2.0f);
    const float rowY   = py + hdrH + 7.0f;

    char pctBuf[16];
    std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::round(curFrac * 100.0f)));

    api->drawText(innerX, rowY, innerW * 0.74f, g_statToast.labelUtf8.c_str(),
                  static_cast<uint8_t>(modbus::FontRole::Bold), fontPx, 1,
                  ui::prim::PackRgba(ui::WithAlpha(th.textSelected, a)), true);
    api->drawText(innerX + innerW, rowY, innerW * 0.24f, pctBuf,
                  static_cast<uint8_t>(modbus::FontRole::Mono), fontPx * 0.96f, 2,
                  ui::prim::PackRgba(ui::WithAlpha(accent, a)), true);

    const float barY = rowY + fontPx + 7.0f;
    ui::widget::ProgressBarProps bp{};
    bp.curFrac  = curFrac;
    bp.prevFrac = prevFrac;
    bp.trackCol = ui::WithAlpha(th.barTrack, a);
    bp.fillCol  = ui::WithAlpha(th.barFill, a);
    bp.gainCol  = ui::WithAlpha(th.barGain, a);
    bp.lossCol  = ui::WithAlpha(th.barLoss, a);
    bp.bonusCol = ui::WithAlpha(th.barBonus, a);
    ui::widget::ProgressBar(innerX, barY, innerW, barH, bp);
}

// ============================================================================
// 2. Modern ImGui Player HUD (Radar Container + Vital Bars + Weapon + Cash + Clock + Stars)
// ============================================================================
void RenderModernPlayerHud() {
    auto* api = modbus::GetImGui();
    if (!api) return;
    if (!sa::hud_raw::IsHudVisible() || sa::IsPauseMenuActive() || sa::IsCutsceneRunning() ||
        IsFirstPersonScopeOrCameraActive())
    {
        return;
    }
    // Never draw ImGui HUD over black screen fades (loading save, interior/mission transitions)!
    if (sa::camera::GetFadeAlpha() >= 140.0f) return;

    float sw = 0, sh = 0, xScale = 1.0f, sy = 1.0f;
    float uiScale = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
    integrations::widescreen::GetScreenScales(sw, sh, xScale, sy, uiScale);
    if (sw < 100.0f || sh < 100.0f) return;

    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped)) return;

    ui::SyncFromSharedBus();
    const auto& th        = ui::Theme();
    const bool  isClassic = (th.hudStyle != 0); // 0 = GTA V / VI Minimalist Frameless, 1 = GTA SA Classic (ImGui)
    const bool  vitalsTop = (th.vitalsLayout != 0);

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::HudBase));

    const float hp    = std::max(0.0f, ped->GetHealth());
    const float maxHp = std::max(100.0f, ped->GetMaxHealth());
    const float hpF   = std::clamp(hp / maxHp, 0.0f, 1.0f);
    const float armF  = std::clamp(ped->GetArmor() / 100.0f, 0.0f, 1.0f);
    const bool  inWtr = ped->IsInWater();
    const float brMax = sa::GetPlayerMaxBreath();
    const float brCur = sa::GetPlayerBreath(ped);
    const float brF   = std::clamp(brCur / std::max(1.0f, brMax), 0.0f, 1.0f);
    const bool  showBreath = inWtr || (brF < 0.98f);
    const bool  lowHp = (hpF < 0.25f);
    const uint8_t pulse = lowHp ? static_cast<uint8_t>(185 + 65 * std::sin(static_cast<float>(GetTickCount()) * 0.014f)) : 255;

    // 0. Dear ImGui Radar Frame, Distinct Theme Decorations & Detached Vitals Strip
    // Vanilla CHud skips CRadar::Draw during modes 8/51 (RPG/HS-RPG) -> never draw an empty radar border box!
    const uint16_t activeCamMode = sa::camera::GetActiveCamMode();
    const bool vanillaSkipsRadar = (activeCamMode == 8 || activeCamMode == 51);
    if (!sa::hud_raw::IsRadarDisabled() && !vanillaSkipsRadar) {
        float rl = 0, rt = 0, rr = 0, rb = 0;
        GetRadarScreenRect(rl, rt, rr, rb);
        const float rw = rr - rl;
        const float rh = rb - rt;
        if (rw >= 32.0f && rh >= 32.0f) {
            const bool isCircle        = (th.radarShape != 0);
            const bool hideRadarVitals = vitalsTop || isClassic;
            // Procedural Interior Blueprint Radar + Dynamic Hostile (Red) & Police (Blue) Blips
            uikit_radar::RenderRadarOverlays(ped, rl, rt, rr, rb, isCircle);
            ui::widget::RadarOverlayImGui(rl, rt, rw, rh, isCircle,
                                          hpF, armF, brF, showBreath,
                                          !hideRadarVitals, lowHp, pulse, sy);
        }
    }

    // --- Top-Right Status Cluster (100% Dear ImGui, Frameless Minimalist GTA V/VI OR Classic GTA SA Layout) ---
    const float marginX = std::floor(20.0f * xScale);
    const float marginY = std::floor(14.0f * sy);
    const float rx      = std::floor(sw - marginX);
    float curY          = marginY;

    // 1. Track Cash & Animated Delta
    const int32_t money  = sa::GetPlayerMoney();
    const uint32_t nowMs = GetTickCount();
    if (!g_moneyInited) {
        g_lastMoney   = money;
        g_moneyInited = true;
    } else if (money != g_lastMoney) {
        int32_t diff = money - g_lastMoney;
        g_lastMoney  = money;
        if (static_cast<int32_t>(g_moneyDeltaEndMs - nowMs) > 0) {
            g_moneyDelta += diff;
        } else {
            g_moneyDelta = diff;
        }
        g_moneyDeltaEndMs = nowMs + 2800u;
    }

    const std::string cashStr = FormatCash(money);
    char clockBuf[16];
    std::snprintf(clockBuf, sizeof(clockBuf), "%02u:%02u",
                  static_cast<unsigned>(sa::GetClockHours()),
                  static_cast<unsigned>(sa::GetClockMinutes()));

    // Active Weapon texture + ammo string
    const sa::CWeapon* aw = ped->GetActiveWeapon();
    const uint32_t weapId = aw ? aw->m_nType : 0;
    int32_t modelId = 0;
    if (weapId > 0) {
        if (auto* wi = sa::GetWeaponInfo(weapId, ped->GetWeaponSkill(weapId))) {
            modelId = wi->m_nModelId1;
        }
    }
    void* weapTex = sa::rw::GetWeaponIconTexture(modelId);

    const bool hasAmmo = (aw && weapId >= 16 && weapId <= 43 && weapId != 40);
    char ammoBuf[32] = {};
    if (hasAmmo) {
        const uint32_t total = aw->m_nTotalAmmo;
        const uint32_t clip  = aw->m_nAmmoInClip;
        if (total > clip && clip > 0) {
            if (isClassic) {
                std::snprintf(ammoBuf, sizeof(ammoBuf), "%u-%u", total - clip, clip);
            } else {
                std::snprintf(ammoBuf, sizeof(ammoBuf), "%u ~l~/ %u", clip, total - clip);
            }
        } else {
            std::snprintf(ammoBuf, sizeof(ammoBuf), "%u", total);
        }
    }

    const bool hasDelta = (g_moneyDelta != 0 && static_cast<int32_t>(g_moneyDeltaEndMs - nowMs) > 0);
    std::string deltaStr;
    float deltaAlpha = 0.0f;
    if (hasDelta) {
        float rem  = static_cast<float>(g_moneyDeltaEndMs - nowMs) / 2800.0f;
        deltaAlpha = std::clamp(rem * 2.5f, 0.0f, 1.0f);
        deltaStr   = (g_moneyDelta > 0) ? ("+" + FormatCash(g_moneyDelta)) : FormatCash(g_moneyDelta);
    }

    // Helper: crisp frameless wanted stars with subtle 1px drop shadow (readable over any sky!)
    auto drawWantedStars = [&](float startY, float starSz) {
        const int wanted = std::clamp<int>(sa::wanted::GetLevel(0), 0, 6);
        if (wanted <= 0) return;
        const float starGap = starSz * 0.28f;
        const bool  flash   = ((nowMs / 320u) & 1u) != 0;
        for (int i = 0; i < 6; ++i) {
            int starNum = 6 - i;
            float cx = rx - starSz * 0.5f - static_cast<float>(i) * (starSz + starGap);
            float cy = startY + starSz * 0.52f;
            if (starNum <= wanted) {
                api->drawVectorIcon(static_cast<uint8_t>(modbus::VectorIcon::StarFilled),
                                    cx + 1.2f, cy + 1.2f, starSz, PackRgba(0, 0, 0, 175));
                uint32_t col = flash ? ui::prim::PackRgba(th.textSelected) : ui::prim::PackRgba(th.textWarning);
                api->drawVectorIcon(static_cast<uint8_t>(modbus::VectorIcon::StarFilled), cx, cy, starSz, col);
            } else {
                api->drawVectorIcon(static_cast<uint8_t>(modbus::VectorIcon::StarOutline), cx, cy, starSz * 0.90f,
                                    PackRgba(0, 0, 0, 130));
                api->drawVectorIcon(static_cast<uint8_t>(modbus::VectorIcon::StarOutline), cx, cy, starSz * 0.88f,
                                    ui::prim::PackRgba(ui::WithAlpha(th.textNormal, 0.42f)));
            }
        }
    };

    // Helper: crisp frameless horizontal bar with dark outline (zero outer card!)
    auto drawSlimBar = [&](float bx, float by, float bw, float bh, float frac,
                           uint32_t trackCol, uint32_t fillCol, float rounding, float outlineThk)
    {
        api->drawRect(bx - outlineThk, by - outlineThk, bw + outlineThk * 2.0f, bh + outlineThk * 2.0f,
                      PackRgba(0, 0, 0, 215), rounding);
        api->drawRect(bx, by, bw, bh, trackCol, rounding);
        if (frac > 0.005f) {
            api->drawRect(bx, by, bw * std::clamp(frac, 0.0f, 1.0f), bh, fillCol, rounding);
        }
    };

    if (!isClassic) {
        // ====================================================================
        // STYLE 0: GTA V / VI — Ultra-Clean Minimalist Frameless Top-Right HUD
        // ====================================================================
        const float cashPx  = std::clamp(23.5f * sy * 0.58f, 19.5f, 31.0f);
        const float cashW   = api->measureTextWidth(cashStr.c_str(), static_cast<uint8_t>(modbus::FontRole::Bold), cashPx);
        const sa::CRGBA cashCol = (money >= 0) ? th.textSuccess : th.textDanger;

        // Row 1: Bold frameless Cash + animated delta to its left
        api->drawText(rx, curY, cashW + 12.0f, cashStr.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Bold), cashPx, 2,
                      ui::prim::PackRgba(cashCol), true);
        if (hasDelta) {
            const float dPx = cashPx * 0.78f;
            api->drawText(rx - cashW - 14.0f, curY + (cashPx - dPx) * 0.58f, 160.0f, deltaStr.c_str(),
                          static_cast<uint8_t>(modbus::FontRole::Bold), dPx, 2,
                          ui::prim::PackRgba(ui::WithAlpha((g_moneyDelta > 0) ? th.textSuccess : th.textDanger, deltaAlpha)), true);
        }
        curY += cashPx + 6.0f;

        // Row 2: Floating Weapon Icon + Minimal Ammo + Subtle Clock (strictly frameless!)
        const float iconSz  = std::clamp(34.0f * sy * 0.60f, 30.0f, 46.0f);
        const float ammoPx  = std::clamp(16.5f * sy * 0.56f, 14.5f, 22.0f);
        const float clockPx = std::clamp(15.5f * sy * 0.56f, 13.5f, 20.0f);
        const float rowH    = std::max(iconSz, ammoPx + 4.0f);

        float curRight = rx;
        if (weapTex) {
            api->drawRwTexture(weapTex, curRight - iconSz, curY + (rowH - iconSz) * 0.5f, iconSz, iconSz,
                               PackRgba(255, 255, 255, 252), 0.0f);
            curRight -= (iconSz + 10.0f);
        }
        if (hasAmmo) {
            const float ammoW = api->measureTextWidth(ammoBuf, static_cast<uint8_t>(modbus::FontRole::Bold), ammoPx);
            api->drawText(curRight, curY + (rowH - ammoPx) * 0.50f, ammoW + 8.0f, ammoBuf,
                          static_cast<uint8_t>(modbus::FontRole::Bold), ammoPx, 2,
                          ui::prim::PackRgba(th.textSelected), true);
            curRight -= (ammoW + 10.0f);
        }

        // Subtle vertical hairline separator + crisp clock
        const float sepH = std::max(12.0f, clockPx * 0.92f);
        api->drawLine(curRight, curY + (rowH - sepH) * 0.5f,
                      curRight, curY + (rowH + sepH) * 0.5f,
                      1.1f, PackRgba(255, 255, 255, 90));
        curRight -= 10.0f;

        const float clockW = api->measureTextWidth(clockBuf, static_cast<uint8_t>(modbus::FontRole::Bold), clockPx);
        api->drawText(curRight, curY + (rowH - clockPx) * 0.50f, clockW + 6.0f, clockBuf,
                      static_cast<uint8_t>(modbus::FontRole::Bold), clockPx, 2,
                      ui::prim::PackRgba(ui::WithAlpha(th.textSelected, 0.90f)), true);

        curY += rowH + 8.0f;

        // Row 3 (Optional): Ultra-minimal frameless slim bars if user sets VitalsLayout = Top-Right
        if (vitalsTop) {
            const float vBarH   = std::floor(std::clamp(6.5f * sy * 0.54f, 5.5f, 8.5f));
            const float vRowGap = 5.5f;
            const float vBarW   = std::ceil(std::clamp(124.0f * xScale * 0.78f, 118.0f, 176.0f));
            const float bX      = std::floor(rx - vBarW);

            const uint32_t hpBg   = ui::prim::PackRgba(ui::BlendColor(th.barTrack, th.textSuccess, 0.22f, 195));
            const uint32_t hpFill = lowHp ? ui::prim::PackRgba({th.textDanger.r, th.textDanger.g, th.textDanger.b, pulse})
                                          : ui::prim::PackRgba({th.textSuccess.r, th.textSuccess.g, th.textSuccess.b, 250});
            drawSlimBar(bX, curY, vBarW, vBarH, hpF, hpBg, hpFill, 1.5f, 1.0f);
            curY += vBarH + vRowGap;

            if (armF > 0.005f) {
                const uint32_t armBg   = ui::prim::PackRgba(ui::BlendColor(th.barTrack, th.textInfo, 0.22f, 195));
                const uint32_t armFill = ui::prim::PackRgba({th.textInfo.r, th.textInfo.g, th.textInfo.b, 250});
                drawSlimBar(bX, curY, vBarW, vBarH, armF, armBg, armFill, 1.5f, 1.0f);
                curY += vBarH + vRowGap;
            }
            if (showBreath) {
                const sa::CRGBA brCol = ui::BlendColor(th.textInfo, th.textSuccess, 0.42f, 250);
                const uint32_t  brBg  = ui::prim::PackRgba(ui::BlendColor(th.barTrack, brCol, 0.22f, 195));
                drawSlimBar(bX, curY, vBarW, vBarH, brF, brBg, ui::prim::PackRgba(brCol), 1.5f, 1.0f);
                curY += vBarH + vRowGap;
            }
            curY += 3.0f;
        }

        // Row 4: Frameless Wanted Stars with crisp shadow
        const float starSz = std::clamp(16.5f * sy * 0.56f, 14.5f, 22.0f);
        drawWantedStars(curY, starSz);
    } else {
        // ====================================================================
        // STYLE 1: GTA SA CLASSIC (Dear ImGui Edition) — Authentic Classic Layout
        // Right: Weapon Icon + centered ammo | Left of Weapon: Clock + HP/Armor/Breath
        // Below: Large Classic Green Cash + Animated Delta | Bottom: Wanted Stars
        // ====================================================================
        const float weapSz    = std::clamp(56.0f * sy * 0.60f, 46.0f, 74.0f);
        const float ammoPx    = std::clamp(14.0f * sy * 0.56f, 12.5f, 18.0f);
        const float clockPx   = std::clamp(20.5f * sy * 0.58f, 17.5f, 27.0f);
        const float barH      = std::floor(std::clamp(9.5f * sy * 0.56f, 8.0f, 12.5f));
        const float subBarH   = std::floor(barH * 0.88f);
        const float barGap    = 5.5f;
        const float barW      = std::ceil(std::clamp(118.0f * xScale * 0.72f, 108.0f, 168.0f));

        const float weapX     = rx - weapSz;
        const float barRightX = weapX - 13.0f;
        const float barX      = barRightX - barW;

        // Right column: Floating Weapon Icon + centered ammo directly underneath
        if (weapTex) {
            api->drawRwTexture(weapTex, weapX, curY, weapSz, weapSz, PackRgba(255, 255, 255, 252), 0.0f);
        }
        float rightColBottom = curY + weapSz;
        if (hasAmmo) {
            const float ammoY = curY + weapSz - ammoPx * 0.15f;
            api->drawText(weapX + weapSz * 0.5f, ammoY, weapSz + 26.0f, ammoBuf,
                          static_cast<uint8_t>(modbus::FontRole::Bold), ammoPx, 0,
                          ui::prim::PackRgba(th.textSelected), true);
            rightColBottom = ammoY + ammoPx + 2.0f;
        }

        // Left column: Classic GTA SA Clock -> Health -> Armor -> Breath
        float leftY = curY;
        const float clockW = api->measureTextWidth(clockBuf, static_cast<uint8_t>(modbus::FontRole::Bold), clockPx);
        api->drawText(barRightX, leftY, clockW + 8.0f, clockBuf,
                      static_cast<uint8_t>(modbus::FontRole::Bold), clockPx, 2,
                      ui::prim::PackRgba(th.textSelected), true);
        leftY += clockPx + 6.0f;

        // Classic SA Health Bar (iconic red fill, dark red track, crisp black border, zero overflow at 176+ HP)
        const uint32_t hpTrack = PackRgba(78, 18, 18, 220);
        const uint32_t hpFill  = lowHp ? PackRgba(220, 42, 42, pulse) : PackRgba(188, 36, 36, 250);
        drawSlimBar(barX, leftY, barW, barH, hpF, hpTrack, hpFill, 0.0f, 1.5f);
        leftY += barH + barGap;

        // Classic SA Armor Bar (crisp silver-white when armor > 0)
        if (armF > 0.005f) {
            drawSlimBar(barX, leftY, barW, subBarH, armF, PackRgba(58, 62, 70, 215), PackRgba(228, 232, 238, 250), 0.0f, 1.5f);
            leftY += subBarH + barGap;
        }

        // Classic SA Breath Bar (crisp sky-blue when underwater)
        if (showBreath) {
            drawSlimBar(barX, leftY, barW, subBarH, brF, PackRgba(26, 54, 72, 215), PackRgba(112, 198, 240, 250), 0.0f, 1.5f);
            leftY += subBarH + barGap;
        }

        curY = std::max(rightColBottom, leftY) + 4.0f;

        // Classic SA Large Green Cash + Animated Delta
        const float cashPx = std::clamp(25.5f * sy * 0.58f, 21.0f, 33.0f);
        const float cashW  = api->measureTextWidth(cashStr.c_str(), static_cast<uint8_t>(modbus::FontRole::Bold), cashPx);
        const uint32_t cashCol = (money >= 0) ? PackRgba(58, 172, 74, 255) : ui::prim::PackRgba(th.textDanger);
        api->drawText(rx, curY, cashW + 12.0f, cashStr.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Bold), cashPx, 2, cashCol, true);
        if (hasDelta) {
            const float dPx = cashPx * 0.74f;
            api->drawText(rx - cashW - 14.0f, curY + (cashPx - dPx) * 0.58f, 160.0f, deltaStr.c_str(),
                          static_cast<uint8_t>(modbus::FontRole::Bold), dPx, 2,
                          ui::prim::PackRgba(ui::WithAlpha((g_moneyDelta > 0) ? th.textSuccess : th.textDanger, deltaAlpha)), true);
        }
        curY += cashPx + 6.0f;

        // Classic SA Wanted Stars underneath cash
        const float starSz = std::clamp(17.5f * sy * 0.56f, 15.0f, 23.0f);
        drawWantedStars(curY, starSz);
    }

    // GTA 5 Radio Wheel (Hold/Tap R, F5, or Mouse Wheel in vehicle) + Modern Radio Quick-Switch Pill
    RenderRadioWheelHud(ped, sw, sh, xScale, sy);
    // Unified top-left Stat Update notification card (Fat / Muscle / Stamina / Respect / Skills)
    RenderStatUpdateToast(sw, sh, xScale, sy);
}

void __cdecl HookedDrawPlayerInfo() {
    uikit_imgui::EnsureAttached();
    if (ShouldUseImGuiHud()) {
        RenderModernPlayerHud();
        return;
    }
    if (g_origDrawPlayerInfo) g_origDrawPlayerInfo();
    if (ShouldUseRadioWheel() && sa::GetGameState() == 9 && !sa::IsPauseMenuActive() &&
        !sa::IsCutsceneRunning() && sa::camera::GetFadeAlpha() < 140.0f)
    {
        float sw = 0, sh = 0, xScale = 1.0f, sy = 1.0f;
        float uiScale = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
        integrations::widescreen::GetScreenScales(sw, sh, xScale, sy, uiScale);
        RenderRadioWheelHud(sa::FindPlayerPed(0), sw, sh, xScale, sy);
    }
}

void __cdecl HookedDrawWanted() {
    if (ShouldUseImGuiHud()) {
        return; // Drawn inside RenderModernPlayerHud
    }
    if (g_origDrawWanted) g_origDrawWanted();
}

// Verified at 0x0058FC53 inside CHud::Draw -> call CHud::DrawRadar (0x0058A330):
// When ImGui Vector Radar (or Procedural Interior Radar) owns the radar surface, keep CRadar's
// cached sin/cos, origin, and speed-adaptive range updated and skip vanilla RW radar rendering!
void __cdecl HookedDrawRadar() {
    const auto* bus = modbus::GetBus();
    const bool ownsVector   = ShouldUseImGuiHud() && (!bus || bus->enableVectorRadar);
    const bool ownsInterior = ShouldUseImGuiHud() && (!bus || bus->enableInteriorRadar) && (sa::GetActiveInterior() != 0);
    if (ownsVector || ownsInterior) {
        reinterpret_cast<void(__cdecl*)()>(0x00583420)(); // CRadar::CalculateCachedSinCos
        if (const sa::CPed* ped = sa::FindPlayerPed(0); sa::IsPedValid(ped)) {
            const sa::CVector pos = ped->GetPosition();
            *reinterpret_cast<float*>(0x00BAA248) = pos.x;
            *reinterpret_cast<float*>(0x00BAA24C) = pos.y;
            float targetRange = 108.0f;
            if (ped->IsInVehicle()) {
                if (const void* vehPtr = ped->GetVehiclePtr()) {
                    const auto* vRaw = reinterpret_cast<const uint8_t*>(vehPtr);
                    const float vx = *reinterpret_cast<const float*>(vRaw + 0x44);
                    const float vy = *reinterpret_cast<const float*>(vRaw + 0x48);
                    const float spd = std::hypot(vx, vy); // GTA units/frame (~0..1.5)
                    targetRange = std::clamp(118.0f + spd * 78.0f, 118.0f, 205.0f);
                }
            }
            float& curRange = *reinterpret_cast<float*>(0x00BA8314);
            if (!std::isfinite(curRange) || curRange < 45.0f || curRange > 320.0f) {
                curRange = targetRange;
            } else {
                curRange += (targetRange - curRange) * 0.08f;
            }
        }
        return;
    }
    if (g_origDrawRadar) g_origDrawRadar();
}

// ============================================================================
// 3. Mission Timers & Mission Progress/Status Bars (CUserDisplay::OnscnTimer)
// ============================================================================
void __cdecl HookedDrawMissionTimers() {
    if (!ShouldUseImGuiSubtitles()) {
        if (g_origDrawMissionTimer) g_origDrawMissionTimer();
        return;
    }

    const auto* ot = sa::hud_raw::GetOnscreenTimer();
    if (!ot || !ot->m_bDisplay || sa::IsPauseMenuActive() || sa::camera::GetFadeAlpha() >= 140.0f) return;
    auto* api = modbus::GetImGui();
    if (!api) return;

    float sw = 0, sh = 0, xScale = 1.0f, sy = 1.0f;
    float uiScale = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
    integrations::widescreen::GetScreenScales(sw, sh, xScale, sy, uiScale);

    ui::SyncFromSharedBus();
    const auto& th = ui::Theme();

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::HudBase));

    // Capitalize first letter (ASCII + UTF-8 Cyrillic а..я / ё) so gym/mission labels look crisp
    auto capitalizeFirst = [](std::string s) -> std::string {
        if (s.empty()) return s;
        unsigned char c0 = static_cast<unsigned char>(s[0]);
        if (c0 >= 'a' && c0 <= 'z') {
            s[0] = static_cast<char>(c0 - 'a' + 'A');
        } else if (s.size() >= 2) {
            unsigned char c1 = static_cast<unsigned char>(s[1]);
            if (c0 == 0xD0u && c1 >= 0xB0u && c1 <= 0xBFu) {
                s[1] = static_cast<char>(c1 - 0x20u); // а..п -> А..П
            } else if (c0 == 0xD1u && c1 >= 0x80u && c1 <= 0x8Fu) {
                s[0] = static_cast<char>(0xD0u);
                s[1] = static_cast<char>(c1 + 0x20u); // р..я -> Р..Я
            } else if (c0 == 0xD1u && c1 == 0x91u) {
                s[0] = static_cast<char>(0xD0u);
                s[1] = static_cast<char>(0x81u);      // ё -> Ё
            }
        }
        return s;
    };

    // Frameless Modern HUD Layout (matches top-right $Cash / Clock aesthetic — crisp typography + icons, zero heavy boxes!)
    const float colW     = std::ceil(std::clamp(136.0f * xScale * 0.78f, 160.0f, 240.0f));
    const float marginX  = std::floor(20.0f * xScale);
    const float rx       = std::floor(sw - marginX);
    const float x0       = rx - colW;
    const bool  hasStars = (sa::wanted::GetLevel(0) > 0);
    float       y0       = (th.hudStyle != 0)
        ? ((hasStars ? 168.0f : 140.0f) * sy)
        : (((th.vitalsLayout != 0 ? 156.0f : 112.0f) + (hasStars ? 28.0f : 0.0f)) * sy);
    const float fontPx   = std::clamp(15.0f * sy * 0.56f, 14.0f, 20.0f);

    // 1. Main Countdown Clock (frameless icon + label + bold mono timer)
    if (ot->m_Clock.m_bEnabled) {
        std::string label;
        if (ot->m_Clock.m_szDescriptionTextKey[0]) {
            char k[12] = {};
            std::memcpy(k, ot->m_Clock.m_szDescriptionTextKey, 10);
            label = capitalizeFirst(DecodeGxt(sa::TextGet(k)));
        }
        if (label.empty()) label = LocUtf8("Время", "Time");
        std::string val = DecodeGxt(ot->m_Clock.m_szDisplayedText);

        const float iconSz = fontPx * 0.92f;
        api->drawVectorIcon(static_cast<uint8_t>(modbus::VectorIcon::Clock),
                            x0 + iconSz * 0.5f, y0 + fontPx * 0.52f, iconSz, ui::prim::PackRgba(th.textWarning));
        api->drawText(x0 + iconSz + 6.0f, y0 + 1.0f, colW * 0.52f, label.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Bold), fontPx * 0.92f, 1, ui::prim::PackRgba(th.textCol), true);
        api->drawText(rx, y0, colW * 0.44f, val.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Mono), fontPx * 1.08f, 2, ui::prim::PackRgba(th.textWarning), true);
        y0 += fontPx + 16.0f;
    }

    // 2. Up to 4 Mission / Gym Counters & Progress Bars (frameless text + sleek floating bar, airy vertical rhythm!)
    for (int i = 0; i < 4; ++i) {
        const auto& c = ot->m_aCounters[i];
        if (!c.m_bEnabled) continue;

        std::string label;
        if (c.m_szDescriptionTextKey[0]) {
            char k[12] = {};
            std::memcpy(k, c.m_szDescriptionTextKey, 10);
            label = capitalizeFirst(DecodeGxt(sa::TextGet(k)));
        }

        if (c.m_nType == 1) {
            int32_t rawVal = 0;
            if (c.m_nVarId < 0x30D40u) {
                rawVal = *reinterpret_cast<const int32_t*>(0x00A49960 + c.m_nVarId);
            }
            float frac = std::clamp(static_cast<float>(rawVal) / 100.0f, 0.0f, 1.0f);

            char pctBuf[16];
            std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::round(frac * 100.0f)));
            api->drawText(x0, y0, colW * 0.70f, label.c_str(),
                          static_cast<uint8_t>(modbus::FontRole::Bold), fontPx * 0.92f, 1, ui::prim::PackRgba(th.textCol), true);
            api->drawText(rx, y0, colW * 0.28f, pctBuf,
                          static_cast<uint8_t>(modbus::FontRole::Mono), fontPx * 0.96f, 2, ui::prim::PackRgba(th.textSelected), true);

            const float barH = 5.0f;
            const float by   = y0 + fontPx + 7.0f;
            api->drawRect(x0, by, colW, barH, 0x06070B96u, 2.5f);
            uint32_t barCol = (c.m_nColourId == 1) ? ui::prim::PackRgba(th.textDanger)
                            : (c.m_nColourId == 0) ? ui::prim::PackRgba(th.textSuccess)
                                                   : ui::prim::PackRgba(th.accentStrip);
            if (frac > 0.005f) {
                api->drawRect(x0, by, colW * frac, barH, barCol, 2.5f);
            }
            y0 += fontPx + barH + 22.0f;
        } else {
            std::string val = DecodeGxt(c.m_szDisplayedText);
            api->drawText(x0, y0 + 1.0f, colW * 0.62f, label.c_str(),
                          static_cast<uint8_t>(modbus::FontRole::Bold), fontPx * 0.92f, 1, ui::prim::PackRgba(th.textCol), true);
            api->drawText(rx, y0, colW * 0.36f, val.c_str(),
                          static_cast<uint8_t>(modbus::FontRole::Mono), fontPx * 1.04f, 2, ui::prim::PackRgba(th.textSelected), true);
            y0 += fontPx + 15.0f;
        }
    }
}

// ============================================================================
// 4. Subtitles, Area/Vehicle Names, Mission Titles, Banners & Script Text
// ============================================================================
void __cdecl HookedPrintSubtitles(float x, float y, const char* text) {
    if (!ShouldUseImGuiSubtitles() || !text || !text[0]) {
        if (g_origPrintSubtitles) g_origPrintSubtitles(x, y, text);
        return;
    }
    auto* api = modbus::GetImGui();
    float sw = 0, sh = 0, xScale = 1.0f, sy = 1.0f;
    float uiScale = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
    integrations::widescreen::GetScreenScales(sw, sh, xScale, sy, uiScale);

    std::string utf8 = DecodeGxt(text);
    const float fontPx = std::clamp(17.5f * sy * 0.56f, 16.0f, 26.0f);
    const float maxW   = std::min(sw * 0.72f, 880.0f);
    const float padX   = 16.0f;
    const float padY   = 8.0f;
    float widestW = 0.0f, textH = 0.0f;
    int lines = 1;
    if (api->measureWrappedBounds) {
        lines = api->measureWrappedBounds(maxW, utf8.c_str(),
                                          static_cast<uint8_t>(modbus::FontRole::Subtitle), fontPx, 0.0f,
                                          &widestW, &textH);
    } else {
        lines   = api->measureWrappedLines(maxW, utf8.c_str(),
                                           static_cast<uint8_t>(modbus::FontRole::Subtitle), fontPx, &textH);
        widestW = std::min(maxW, api->measureTextWidth(utf8.c_str(),
                                                       static_cast<uint8_t>(modbus::FontRole::Subtitle), fontPx));
    }
    const float pillW = std::clamp(widestW + padX * 2.0f + 16.0f, 120.0f, maxW + padX * 2.0f + 16.0f);
    const float pillH = std::max(fontPx * 1.24f + padY * 2.0f, textH + padY * 2.0f);
    const float px    = (sw - pillW) * 0.5f;
    const float py    = sh - pillH - 36.0f * sy;

    ui::SyncFromSharedBus();
    const auto& th   = ui::Theme();
    const uint32_t txtCol = ui::prim::PackRgba(th.textSelected);

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::Subtitles));
    ui::widget::HudSurface(px, py, pillW, pillH, 0.92f, false);
    const float innerW = pillW - padX * 2.0f;
    const float textY  = py + (pillH - textH) * 0.5f;
    if (api->drawWrappedTextAligned) {
        api->drawWrappedTextAligned(px + padX, textY, innerW, utf8.c_str(),
                                    static_cast<uint8_t>(modbus::FontRole::Subtitle), fontPx, 0,
                                    txtCol, 0.0f);
    } else if (lines <= 1) {
        api->drawText(sw * 0.5f, py + (pillH - fontPx) * 0.48f, innerW, utf8.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Subtitle), fontPx, 0, txtCol, true);
    } else {
        api->drawWrappedText(px + padX, textY, innerW, utf8.c_str(),
                             static_cast<uint8_t>(modbus::FontRole::Subtitle), fontPx, txtCol, 0.0f);
    }
}

void RenderBottomRightContextBanner(const char* rawText, bool isVehicle) {
    auto* api = modbus::GetImGui();
    if (!api || !rawText || !rawText[0]) return;

    const uint8_t a = GetCFontAlpha();
    if (a < 4) return;
    float sw = 0, sh = 0, xScale = 1.0f, sy = 1.0f;
    float uiScale = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
    integrations::widescreen::GetScreenScales(sw, sh, xScale, sy, uiScale);

    std::string utf8 = DecodeGxt(rawText);
    const float fontPx = std::clamp((isVehicle ? 20.0f : 23.0f) * sy * 0.58f, 17.0f, 32.0f);
    const float rx     = sw - 22.0f * xScale;
    const float baseY  = sh - (isVehicle ? 68.0f : 40.0f) * sy;

    ui::SyncFromSharedBus();
    const auto& th = ui::Theme();
    const float aF = static_cast<float>(a) / 255.0f;
    const bool  extHud = (th.hudStyle != 0);
    const bool  isVice = (th.presetId == static_cast<uint8_t>(modbus::ThemePreset::ViceNeon));
    api->setLayer(static_cast<int32_t>(modbus::UiLayer::HudBase));
    sa::CRGBA cText = isVehicle
        ? ((extHud && isVice) ? th.accentStrip : th.textSuccess)
        : ((extHud && isVice) ? th.accentSecondary : th.textSelected);
    api->drawText(rx, baseY, sw * 0.45f, utf8.c_str(),
                  static_cast<uint8_t>(modbus::FontRole::Title), fontPx, 2,
                  ui::prim::PackRgba(ui::WithAlpha(cText, aF)), true);
    if (extHud && api->drawRectGradient) {
        const float tw = std::min(sw * 0.42f, api->measureTextWidth(utf8.c_str(), static_cast<uint8_t>(modbus::FontRole::Title), fontPx));
        if (tw > 12.0f) {
            const uint32_t uL = ui::prim::PackRgba(ui::WithAlpha(th.accentStrip, aF * 0.92f));
            const uint32_t uR = ui::prim::PackRgba(ui::WithAlpha(th.accentSecondary, aF * 0.92f));
            api->drawRectGradient(rx - tw, baseY + fontPx + 2.5f, tw, 2.4f, uL, uR, uR, uL);
        }
    }
}

void __cdecl HookedPrintAreaName(float x, float y, const char* text) {
    if (ShouldUseImGuiHud()) {
        RenderBottomRightContextBanner(text, false);
        return;
    }
    if (g_origPrintAreaName) g_origPrintAreaName(x, y, text);
}

void __cdecl HookedPrintVehName(float x, float y, const char* text) {
    if (ShouldUseImGuiHud()) {
        RenderBottomRightContextBanner(text, true);
        return;
    }
    if (g_origPrintVehName) g_origPrintVehName(x, y, text);
}

void RenderCenterBanner(const char* rawText, float yNorm, float scaleBoost, bool drawBacking) {
    auto* api = modbus::GetImGui();
    if (!api || !rawText || !rawText[0]) return;
    const uint8_t a = GetCFontAlpha();
    if (a < 4) return;

    float sw = 0, sh = 0, xScale = 1.0f, sy = 1.0f;
    float uiScale = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
    integrations::widescreen::GetScreenScales(sw, sh, xScale, sy, uiScale);

    std::string utf8 = DecodeGxt(rawText);
    float fontPx          = std::clamp(24.0f * scaleBoost * sy * 0.56f, 18.0f, 40.0f);
    const float lineGap   = 4.0f;
    const float padX      = 32.0f;
    const float padY      = 16.0f;
    const float maxInnerW = std::min(sw * 0.80f, 920.0f);
    const float maxBoxH   = sh * 0.36f;
    const uint32_t col    = PackCFontColor(0);

    float widestW = 0.0f, totalH = 0.0f;
    auto measure = [&]() {
        if (api->measureWrappedBounds) {
            api->measureWrappedBounds(maxInnerW, utf8.c_str(),
                                      static_cast<uint8_t>(modbus::FontRole::Title), fontPx, lineGap,
                                      &widestW, &totalH);
        } else {
            widestW = std::min(maxInnerW, api->measureTextWidth(utf8.c_str(),
                                                                static_cast<uint8_t>(modbus::FontRole::Title), fontPx));
            totalH  = fontPx * 1.20f;
        }
    };
    measure();
    // Auto-adapt child text scale if a huge multi-line banner would exceed max container height!
    while ((totalH + padY * 2.0f) > maxBoxH && fontPx > 14.0f) {
        fontPx *= 0.88f;
        measure();
    }

    // Parent container strictly sizes around all child lines with guaranteed slack (+22px)
    // so WrapRichLines on render NEVER re-wraps words onto extra lines due to kerning rounding!
    const float innerSlack = 22.0f;
    const float bw         = std::clamp(widestW + innerSlack + padX * 2.0f, 220.0f, sw * 0.88f);
    const float bh         = std::max(fontPx * 1.24f + padY * 2.0f, totalH + padY * 2.0f);
    const float bx         = (sw - bw) * 0.5f;
    const float by         = std::clamp(sh * yNorm - bh * 0.5f, 18.0f, sh - bh - 18.0f);
    const float innerW     = bw - padX * 2.0f;
    const float textY      = by + (bh - totalH) * 0.5f;

    ui::SyncFromSharedBus();
    const float aF = static_cast<float>(a) / 255.0f;
    api->setLayer(static_cast<int32_t>(modbus::UiLayer::Subtitles));
    if (drawBacking) {
        ui::widget::HudSurface(bx, by, bw, bh, aF * 0.94f, true);
    }
    if (api->drawWrappedTextAligned) {
        api->drawWrappedTextAligned(bx + padX, textY, innerW, utf8.c_str(),
                                    static_cast<uint8_t>(modbus::FontRole::Title), fontPx, 0, col, lineGap);
    } else {
        api->drawText(sw * 0.5f, textY, innerW, utf8.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Title), fontPx, 0, col, true);
    }
}

void __cdecl HookedPrintSuccess1(float x, float y, const char* text) {
    if (ShouldUseImGuiSubtitles()) { RenderCenterBanner(text, 0.34f, 1.22f, true); return; }
    if (g_origPrintSuccess1) g_origPrintSuccess1(x, y, text);
}
void __cdecl HookedPrintSuccess2(float x, float y, const char* text) {
    if (ShouldUseImGuiSubtitles()) { RenderCenterBanner(text, 0.34f, 1.22f, true); return; }
    if (g_origPrintSuccess2) g_origPrintSuccess2(x, y, text);
}
void __cdecl HookedPrintMissionTitle(float x, float y, const char* text) {
    if (ShouldUseImGuiSubtitles()) { RenderCenterBanner(text, 0.76f, 1.15f, true); return; }
    if (g_origPrintMissionTit) g_origPrintMissionTit(x, y, text);
}

void RenderOddJobCommon(FnPrintString orig, float x, float y, const char* text) {
    if (!ShouldUseImGuiSubtitles()) {
        if (orig) orig(x, y, text);
        return;
    }
    const float sh = static_cast<float>(std::max(448, sa::GetScreenHeight()));
    float yNorm = std::clamp(y / sh, 0.16f, 0.78f);
    RenderCenterBanner(text, yNorm, 1.05f, false);
}
void __cdecl HookedPrintOddJob1(float x, float y, const char* t) { RenderOddJobCommon(g_origPrintOddJob1, x, y, t); }
void __cdecl HookedPrintOddJob2(float x, float y, const char* t) { RenderOddJobCommon(g_origPrintOddJob2, x, y, t); }
void __cdecl HookedPrintOddJob3(float x, float y, const char* t) { RenderOddJobCommon(g_origPrintOddJob3, x, y, t); }
void __cdecl HookedPrintOddJob4(float x, float y, const char* t) { RenderOddJobCommon(g_origPrintOddJob4, x, y, t); }

void __cdecl HookedPrintScriptText(float x, float y, const char* text) {
    if (!ShouldUseImGuiSubtitles() || !text || !text[0]) {
        if (g_origPrintScriptText) g_origPrintScriptText(x, y, text);
        return;
    }
    auto* api = modbus::GetImGui();
    float sw = 0, sh = 0, xScale = 1.0f, sy = 1.0f;
    float uiScale = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
    integrations::widescreen::GetScreenScales(sw, sh, xScale, sy, uiScale);

    std::string utf8 = DecodeGxt(text);
    const float fontPx = std::clamp(16.0f * sy * 0.56f, 14.0f, 24.0f);
    // Read CFont alignment: 0x00C71A68 bit flags or default center if near mid-screen
    uint8_t align = (std::fabs(x - sw * 0.5f) < sw * 0.12f) ? 0 : (x > sw * 0.65f ? 2 : 1);
    api->setLayer(static_cast<int32_t>(modbus::UiLayer::Subtitles));
    api->drawText(x, y, sw * 0.85f, utf8.c_str(),
                  static_cast<uint8_t>(modbus::FontRole::Bold), fontPx, align, PackCFontColor(220), true);
}

// ============================================================================
// 5. Modern ImGui Loading Screen (Original Artwork + Modern Progress Bar + Tips)
// ============================================================================
struct LoadingTip { const char* rus; const char* eng; };
constexpr LoadingTip kLoadingTips[] = {
    {"Удерживайте ЛКМ вне меню в магазинах и мастерских, чтобы вращать камеру, а колёсико мыши — для приближения.",
     "Hold LMB outside menus in shops and workshops to orbit the camera, and use the mouse wheel to zoom."},
    {"Нажмите F6, чтобы открыть телефон: механик, страховка, гардероб, инвентарь и автосалон всегда под рукой.",
     "Press F6 to open your phone: mechanic delivery, insurance, wardrobe, pocket snacks and dealership."},
    {"Удерживайте TAB, чтобы открыть колесо оружия — в каждом слоте можно носить сразу несколько стволов.",
     "Hold TAB to open the Weapon Wheel — you can store and swap multiple weapons per category."},
    {"В Амму-Нации вы можете вращать 3D-модель оружия мышью и устанавливать глушитель, прицел, рукоять и ЛЦУ.",
     "In Ammu-Nation you can rotate the 3D weapon model with your mouse and preview attachments live."},
    {"Заезжайте в автомастерские для обслуживания узлов: износ двигателя, шин и тормозов влияет на характеристики.",
     "Visit workshops for mechanical servicing: engine, tire and brake wear directly affects vehicle stats."},
    {"Повышайте уровень за миссии, захват районов и бои, чтобы открывать новый транспорт, тюнинг и оружие.",
     "Rank up through missions, gang wars and combat to unlock new vehicles, performance parts and weapons."}
};
constexpr int kTipCount = sizeof(kLoadingTips) / sizeof(kLoadingTips[0]);

void RenderModernLoadingScreen() {
    uikit_imgui::EnsureAttached();
    auto* api = modbus::GetImGui();
    if (!api) return;

    const float sw = static_cast<float>(std::max(640, sa::GetScreenWidth()));
    const float sh = static_cast<float>(std::max(448, sa::GetScreenHeight()));
    const uint32_t now = GetTickCount();
    if (g_loadStartMs == 0) {
        g_loadStartMs     = now;
        g_lastTipSwitchMs = now;
        g_tipIdx          = static_cast<int>((now / 97u) % kTipCount);
    } else if (now - g_lastTipSwitchMs >= 5500u) {
        g_lastTipSwitchMs = now;
        g_tipIdx          = (g_tipIdx + 1) % kTipCount;
    }

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::LoadingScreen));

    // 1. Dark base + original GTA SA loading splash texture (aspect-preserved cover)
    api->drawRect(0.0f, 0.0f, sw, sh, PackRgba(6, 7, 10, 255), 0.0f);
    int idx = std::clamp<int>(sa::hud_raw::GetCurrSplashIdx(), 0, 6);
    void* splashTex = sa::hud_raw::GetSplashRwTexture(idx);
    if (!splashTex) splashTex = sa::hud_raw::GetSplashRwTexture(0);
    if (splashTex) {
        api->drawRwTexture(splashTex, 0.0f, 0.0f, sw, sh, PackRgba(235, 238, 245, 220), 0.0f);
    }

    // 2. Cinematic top & bottom gradient scrims
    api->drawRectGradient(0.0f, 0.0f, sw, sh * 0.24f,
                          PackRgba(4, 5, 8, 215), PackRgba(4, 5, 8, 215),
                          PackRgba(4, 5, 8, 0),   PackRgba(4, 5, 8, 0));
    api->drawRectGradient(0.0f, sh * 0.62f, sw, sh * 0.38f,
                          PackRgba(4, 5, 8, 0),   PackRgba(4, 5, 8, 0),
                          PackRgba(4, 5, 8, 242), PackRgba(4, 5, 8, 242));

    ui::SyncFromSharedBus();
    const auto& th = ui::Theme();

    // 3. Brand title top-left
    const float marginX = std::max(36.0f, sw * 0.045f);
    const float marginY = std::max(28.0f, sh * 0.045f);
    api->drawText(marginX, marginY, sw * 0.60f, "GRAND THEFT AUTO: SAN ANDREAS",
                  static_cast<uint8_t>(modbus::FontRole::Title), std::clamp(sh * 0.036f, 20.0f, 36.0f),
                  1, ui::prim::PackRgba(th.textTitle), true);

    // 4. Bottom Modern Loading Bar + Percentage + Rotating Tip
    const float pct  = std::clamp(sa::hud_raw::GetLoadingPercent(), 0.0f, 100.0f);
    const float frac = pct * 0.01f;
    const float barW = sw - marginX * 2.0f;
    const float barH = std::clamp(sh * 0.008f, 5.0f, 9.0f);
    const float barY = sh - marginY - barH;

    // Rotating bilingual tip above progress bar
    const auto& tip = kLoadingTips[g_tipIdx % kTipCount];
    std::string tipUtf8 = LocUtf8(tip.rus, tip.eng);
    const float tipPx = std::clamp(sh * 0.020f, 14.0f, 21.0f);
    api->drawText(marginX, barY - tipPx - 14.0f, barW * 0.78f, tipUtf8.c_str(),
                  static_cast<uint8_t>(modbus::FontRole::Regular), tipPx, 1, ui::prim::PackRgba(th.textNormal), true);

    char loadBuf[64];
    std::snprintf(loadBuf, sizeof(loadBuf), "%s  %d%%",
                  LocUtf8("ЗАГРУЗКА", "LOADING").c_str(), static_cast<int>(std::round(pct)));
    api->drawText(marginX + barW, barY - tipPx - 14.0f, barW * 0.22f, loadBuf,
                  static_cast<uint8_t>(modbus::FontRole::Bold), tipPx, 2, ui::prim::PackRgba(th.textSelected), true);

    // Progress track + crisp themed fill
    api->drawRect(marginX, barY, barW, barH, ui::prim::PackRgba(th.barTrack), barH * 0.5f);
    if (frac > 0.005f) {
        api->drawRect(marginX, barY, barW * frac, barH, ui::prim::PackRgba(th.accentStrip), barH * 0.5f);
    }
}

void HandleSplash(FnVoid orig) {
    uikit_imgui::EnsureAttached();
    if (ShouldUseImGuiLoading()) {
        RenderModernLoadingScreen();
        return;
    }
    if (orig) orig();
}

void HandleLoadBar(FnVoid orig) {
    if (ShouldUseImGuiLoading()) {
        return; // Drawn cleanly inside RenderModernLoadingScreen
    }
    if (orig) orig();
}

void __cdecl HookedSplash1()  { HandleSplash(g_origSplash1); }
void __cdecl HookedSplash2()  { HandleSplash(g_origSplash2); }
void __cdecl HookedSplash3()  { HandleSplash(g_origSplash3); }
void __cdecl HookedLoadBar1() { HandleLoadBar(g_origLoadBar1); }
void __cdecl HookedLoadBar2() { HandleLoadBar(g_origLoadBar2); }
void __cdecl HookedLoadBar3() { HandleLoadBar(g_origLoadBar3); }

// ============================================================================
// 4. Global Vanilla RenderWare UI Interceptor (CFont::PrintString + CSprite2d::DrawRect)
//    Catches ALL remaining vanilla GTA SA & third-party ASI/CLEO RenderWare UI calls
//    and modernizes them live through our Dear ImGui UI Kit + Active Theme!
// ============================================================================
bool IsRectInsideRadarArea(float x, float y, float w, float h) {
    float rl = 0, rt = 0, rr = 0, rb = 0;
    GetRadarScreenRect(rl, rt, rr, rb);
    if (rr - rl < 20.0f || rb - rt < 20.0f) return false;
    const float pad = 16.0f;
    return (x >= rl - pad && y >= rt - pad && (x + w) <= rr + pad && (y + h) <= rb + pad + 24.0f);
}

void __cdecl HookedGlobalPrintString(float x, float y, const char* text) {
    auto* bus = modbus::GetBus();
    auto* api = modbus::GetImGui();
    if (!bus || !bus->interceptAllVanillaText || !api || !api->isReady ||
        !text || !text[0] || sa::GetGameState() < 7 || IsFirstPersonScopeOrCameraActive())
    {
        if (g_trampPrintString) g_trampPrintString(x, y, text);
        return;
    }

    // Verified CFont::Details layout (0x00C71A60..0x00C71A9C)
    const sa::CRGBA rawCol  = *reinterpret_cast<const sa::CRGBA*>(0x00C71A60);
    const float     scaleY  = *reinterpret_cast<const float*>(0x00C71A68);
    const bool      bCentre = *reinterpret_cast<const uint8_t*>(0x00C71A79) != 0;
    const bool      bRight  = *reinterpret_cast<const uint8_t*>(0x00C71A7A) != 0;
    const bool      bBg     = *reinterpret_cast<const uint8_t*>(0x00C71A7B) != 0;
    const sa::CRGBA rawBg   = *reinterpret_cast<const sa::CRGBA*>(0x00C71A84);
    const float     wrapX   = *reinterpret_cast<const float*>(0x00C71A88);
    const float     cenSize = *reinterpret_cast<const float*>(0x00C71A8C);
    const float     rightW  = *reinterpret_cast<const float*>(0x00C71A90);
    const uint8_t   style   = *reinterpret_cast<const uint8_t*>(0x00C71A95);

    if (rawCol.a == 0) return;

    const float sw = static_cast<float>(std::max(640, sa::GetScreenWidth()));
    const float sh = static_cast<float>(std::max(448, sa::GetScreenHeight()));
    if (!std::isfinite(x) || !std::isfinite(y) || x < -sw || x > sw * 2.0f || y < -sh || y > sh * 2.0f) {
        return;
    }

    ui::SyncFromSharedBus();
    const auto& th = ui::Theme();

    std::string utf8 = ui::DecodeText(text);
    if (utf8.empty()) return;

    // Intercept vanilla GTA SA top-left Stat Change box ("Fat", "+", "-") -> rendered as ONE unified UI Kit Toast Card!
    if (IsVanillaStatBoxActive() && x < sw * 0.48f && y < sh * 0.25f) {
        g_statToast.statId     = *reinterpret_cast<const uint16_t*>(0x00BAA470);
        g_statToast.lastSeenMs = GetTickCount();
        g_statToast.alpha      = std::clamp(static_cast<float>(rawCol.a) / 200.0f, 0.05f, 1.0f);
        if (utf8 == "+") {
            g_statToast.isIncrease = true;
        } else if (utf8 == "-") {
            g_statToast.isIncrease = false;
        } else {
            g_statToast.labelUtf8 = utf8;
        }
        return;
    }

    const uint8_t align = bCentre ? 0 : (bRight ? 2 : 1);
    const float fontPx  = std::clamp(scaleY * 14.2f, 11.5f, 42.0f);
    const uint8_t role  = (style == 0 || style == 3)
        ? static_cast<uint8_t>(modbus::FontRole::Title)
        : ((style == 2) ? static_cast<uint8_t>(modbus::FontRole::Bold)
                        : static_cast<uint8_t>(modbus::FontRole::Regular));

    // Gently harmonize generic vanilla white/gray text with the active Theme text color (preserving alpha!)
    sa::CRGBA drawCol = rawCol;
    if (rawCol.r >= 195 && rawCol.g >= 195 && rawCol.b >= 195 &&
        std::abs(int(rawCol.r) - int(rawCol.g)) <= 18 && std::abs(int(rawCol.g) - int(rawCol.b)) <= 18)
    {
        drawCol = {th.textSelected.r, th.textSelected.g, th.textSelected.b, rawCol.a};
    }

    float maxW = sw * 0.85f;
    float boxX = x;
    if (align == 0) {
        maxW = (cenSize > 24.0f && cenSize < sw) ? cenSize : (sw * 0.85f);
        boxX = x - maxW * 0.5f;
    } else if (align == 2) {
        maxW = (rightW > 0.0f && x > rightW + 24.0f) ? (x - rightW) : std::max(64.0f, x - 14.0f);
        boxX = x - maxW;
    } else {
        maxW = (wrapX > x + 24.0f && wrapX <= sw + 8.0f) ? (wrapX - x) : std::max(64.0f, sw - x - 14.0f);
        boxX = x;
    }
    maxW = std::clamp(maxW, 48.0f, sw - 16.0f);

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::Subtitles));

    // If caller enabled CFont background box, upgrade it cleanly (skip bloated boxes on stat-bar '+' / '-' tokens!)
    const bool isStatSign = (utf8 == "+" || utf8 == "-");
    if (isStatSign) {
        drawCol = (utf8 == "+")
            ? sa::CRGBA{th.textSuccess.r, th.textSuccess.g, th.textSuccess.b, rawCol.a}
            : sa::CRGBA{th.textDanger.r,  th.textDanger.g,  th.textDanger.b,  rawCol.a};
    } else if (bBg && rawBg.a > 0 && api->measureWrappedBounds) {
        float measW = 0.0f, measH = 0.0f;
        api->measureWrappedBounds(maxW, utf8.c_str(), role, fontPx, 0.0f, &measW, &measH);
        const bool isCompactLabel = (utf8.find("~n~") == std::string::npos && utf8.find('\n') == std::string::npos && measW < 120.0f);
        const float padX  = isCompactLabel ? 7.0f : 10.0f;
        const float padY  = isCompactLabel ? 4.0f : 7.0f;
        const float cardW = std::min(maxW, std::max(16.0f, measW)) + padX * 2.0f;
        const float cardH = std::max(fontPx + 2.0f, measH) + padY * 2.0f;
        float cardX = boxX - padX;
        if (align == 0)      cardX = x - cardW * 0.5f;
        else if (align == 2) cardX = x - cardW + padX;
        const float alphaFrac = static_cast<float>(rawBg.a) / 255.0f;
        sa::CRGBA bgCol = ui::WithAlpha(th.bgBody, std::clamp(alphaFrac * 1.15f, 0.25f, 1.0f));
        sa::CRGBA bdCol = th.showBorders ? ui::WithAlpha(th.borderSubtle, std::clamp(alphaFrac * 1.15f, 0.25f, 1.0f))
                                         : sa::CRGBA{0, 0, 0, 0};
        ui::prim::Panel(cardX, y - padY, cardW, cardH, bgCol, bdCol);
    }

    const uint32_t packed = ui::prim::PackRgba(drawCol);
    const bool multiLine = (utf8.find("~n~") != std::string::npos || utf8.find('\n') != std::string::npos);
    if (multiLine || (api->measureTextWidth && api->measureTextWidth(utf8.c_str(), role, fontPx) > maxW)) {
        api->drawWrappedTextAligned(boxX, y, maxW, utf8.c_str(), role, fontPx, align, packed, 0.0f);
    } else {
        api->drawText(x, y, maxW, utf8.c_str(), role, fontPx, align, packed, true);
    }
}

bool __cdecl TryInterceptDrawRect(const sa::CRect& rect, const sa::CRGBA& color) {
    auto* bus = modbus::GetBus();
    auto* api = modbus::GetImGui();
    if (!bus || !bus->interceptVanillaRects || !api || !api->isReady ||
        sa::GetGameState() != 9 || sa::IsPauseMenuActive() || sa::IsCutsceneRunning() ||
        IsFirstPersonScopeOrCameraActive())
    {
        return false;
    }

    if (color.a == 0) return true;

    const float sw = static_cast<float>(std::max(640, sa::GetScreenWidth()));
    const float sh = static_cast<float>(std::max(448, sa::GetScreenHeight()));
    const float x  = std::min(rect.left, rect.right);
    const float y  = std::min(rect.top,  rect.bottom);
    const float w  = std::fabs(rect.right - rect.left);
    const float h  = std::fabs(rect.bottom - rect.top);

    if (!std::isfinite(x) || !std::isfinite(y) || w < 1.0f || h < 1.0f) return true;

    // Never intercept fullscreen fades, cutscene/widescreen letterbox bars, scope pillarbox bars, or radar drawing!
    const bool isFullScreenFade = (w >= sw * 0.90f && h >= sh * 0.88f);
    const bool isLetterboxBar   = (w >= sw * 0.90f && (y <= 6.0f || (y + h) >= sh - 6.0f));
    const bool isPillarboxBar   = (h >= sh * 0.85f && (x <= 8.0f || (x + w) >= sw - 8.0f));
    const bool isRadarBox       = IsRectInsideRadarArea(x, y, w, h);
    if (isFullScreenFade || isLetterboxBar || isPillarboxBar || isRadarBox) {
        return false;
    }

    // Suppress raw vanilla stat-box progress bar rectangles (replaced by unified RenderStatUpdateToast card!)
    if (IsVanillaStatBoxActive() && x < sw * 0.48f && y < sh * 0.25f) {
        return true;
    }

    ui::SyncFromSharedBus();
    const auto& th = ui::Theme();
    api->setLayer(static_cast<int32_t>(modbus::UiLayer::HudBase));

    // Upgrade panel-sized dark UI rectangles from vanilla/third-party mods into themed UI Kit Panels!
    const bool isDarkUiSurface = (color.r <= 58 && color.g <= 58 && color.b <= 64);
    if (w >= 68.0f && h >= 28.0f && isDarkUiSurface) {
        const float alphaFrac = static_cast<float>(color.a) / 255.0f;
        sa::CRGBA bgCol = ui::WithAlpha(th.bgBody, std::clamp(alphaFrac * 1.08f, 0.20f, 1.0f));
        sa::CRGBA bdCol = th.showBorders ? ui::WithAlpha(th.borderSubtle, std::clamp(alphaFrac, 0.20f, 1.0f))
                                         : sa::CRGBA{0, 0, 0, 0};
        ui::prim::Panel(x, y, w, h, bgCol, bdCol);
        return true;
    }

    // Smaller bars, highlights & colored boxes -> crisp anti-aliased ImGui rect with subtle theme rounding
    const float rnd = std::min(th.rounding, std::min(w, h) * 0.35f);
    api->drawRect(x, y, w, h, ui::prim::PackRgba(color), rnd);
    return true;
}

bool TryInterceptDrawRect4(const sa::CRect& rect,
                           const sa::CRGBA& cBL, const sa::CRGBA& cBR,
                           const sa::CRGBA& cTL, const sa::CRGBA& cTR)
{
    auto* bus = modbus::GetBus();
    auto* api = modbus::GetImGui();
    if (!bus || !bus->interceptVanillaRects || !api || !api->isReady ||
        sa::GetGameState() != 9 || sa::IsPauseMenuActive() || sa::IsCutsceneRunning() ||
        IsFirstPersonScopeOrCameraActive())
    {
        return false;
    }

    if (cBL.a == 0 && cBR.a == 0 && cTL.a == 0 && cTR.a == 0) return true;

    const float sw = static_cast<float>(std::max(640, sa::GetScreenWidth()));
    const float sh = static_cast<float>(std::max(448, sa::GetScreenHeight()));
    const float x  = std::min(rect.left, rect.right);
    const float y  = std::min(rect.top,  rect.bottom);
    const float w  = std::fabs(rect.right - rect.left);
    const float h  = std::fabs(rect.bottom - rect.top);

    if (!std::isfinite(x) || !std::isfinite(y) || w < 1.0f || h < 1.0f) return true;

    const bool isFullScreenFade = (w >= sw * 0.90f && h >= sh * 0.88f);
    const bool isLetterboxBar   = (w >= sw * 0.90f && (y <= 6.0f || (y + h) >= sh - 6.0f));
    const bool isPillarboxBar   = (h >= sh * 0.85f && (x <= 8.0f || (x + w) >= sw - 8.0f));
    const bool isRadarBox       = IsRectInsideRadarArea(x, y, w, h);
    if (isFullScreenFade || isLetterboxBar || isPillarboxBar || isRadarBox) {
        return false;
    }

    // Suppress raw vanilla stat-box progress bar rectangles (replaced by unified RenderStatUpdateToast card!)
    if (IsVanillaStatBoxActive() && x < sw * 0.48f && y < sh * 0.25f) {
        return true;
    }

    ui::SyncFromSharedBus();
    const auto& th = ui::Theme();
    api->setLayer(static_cast<int32_t>(modbus::UiLayer::HudBase));

    const bool allDark = (cBL.r <= 58 && cBL.g <= 58 && cBL.b <= 64 &&
                          cBR.r <= 58 && cBR.g <= 58 && cBR.b <= 64 &&
                          cTL.r <= 58 && cTL.g <= 58 && cTL.b <= 64 &&
                          cTR.r <= 58 && cTR.g <= 58 && cTR.b <= 64);
    if (w >= 68.0f && h >= 28.0f && allDark) {
        const float maxA = static_cast<float>(std::max({cBL.a, cBR.a, cTL.a, cTR.a})) / 255.0f;
        sa::CRGBA bgCol = ui::WithAlpha(th.bgBody, std::clamp(maxA * 1.08f, 0.20f, 1.0f));
        sa::CRGBA bdCol = th.showBorders ? ui::WithAlpha(th.borderSubtle, std::clamp(maxA, 0.20f, 1.0f))
                                         : sa::CRGBA{0, 0, 0, 0};
        ui::prim::Panel(x, y, w, h, bgCol, bdCol);
        return true;
    }

    if (api->drawRectGradient) {
        api->drawRectGradient(x, y, w, h,
                              ui::prim::PackRgba(cTL), ui::prim::PackRgba(cTR),
                              ui::prim::PackRgba(cBR), ui::prim::PackRgba(cBL));
    } else {
        api->drawRect(x, y, w, h, ui::prim::PackRgba(cTL), 0.0f);
    }
    return true;
}

void __cdecl HookedDrawRect4(const sa::CRect& rect,
                             const sa::CRGBA& cBL, const sa::CRGBA& cBR,
                             const sa::CRGBA& cTL, const sa::CRGBA& cTR)
{
    if (TryInterceptDrawRect4(rect, cBL, cBR, cTL, cTR)) return;
    if (g_trampDrawRect4) g_trampDrawRect4(rect, cBL, cBR, cTL, cTR);
}

void __cdecl HookedDrawRectXLU(const sa::CRect& rect,
                               const sa::CRGBA& cBL, const sa::CRGBA& cBR,
                               const sa::CRGBA& cTL, const sa::CRGBA& cTR)
{
    if (TryInterceptDrawRect4(rect, cBL, cBR, cTL, cTR)) return;
    if (g_trampDrawRectXLU) g_trampDrawRectXLU(rect, cBL, cBR, cTL, cTR);
}

// SecuROM-safe CSprite2d::DrawRect thunk hooked at 0x0040974A (post-Hoodlum entry stub)!
// Leaves 0x00727B60..0x00727B64 100% untouched because Hoodlum SecuROM @ 0x00401462 reads [0x00727B61]!
// Entry: [esp+0]=retAddr, [esp+4]=&rect, [esp+8]=&color, EAX=RwEngineInstance.
__attribute__((naked)) void HookedDrawRectThunk() {
    __asm__ volatile(
        "push %%eax\n\t"
        "push 12(%%esp)\n\t"
        "push 12(%%esp)\n\t"
        "call *%0\n\t"
        "add $8, %%esp\n\t"
        "test %%al, %%al\n\t"
        "pop %%eax\n\t"
        "jnz 1f\n\t"
        "jmp *%1\n\t"
        "1:\n\t"
        "ret\n\t"
        :
        : "m"(g_drawRectHandler), "m"(g_drawRectOrigTarget)
    );
}

void InstallGlobalVanillaUiHooks() {
    // 1. Clean 8-byte trampoline detour on CFont::PrintString (0x0071A700):
    //    Verified prologue: 83 EC 10 (3) + 53 (1) + 8B 5C 24 20 (4) = 8 bytes!
    const uint8_t* fn = reinterpret_cast<const uint8_t*>(0x0071A700);
    if (fn[0] == 0x83 && fn[1] == 0xEC && fn[2] == 0x10 && fn[3] == 0x53 &&
        fn[4] == 0x8B && fn[5] == 0x5C && fn[6] == 0x24 && fn[7] == 0x20)
    {
        g_trampPrintMem = reinterpret_cast<uint8_t*>(
            VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (g_trampPrintMem) {
            std::memcpy(g_trampPrintMem, fn, 8);
            g_trampPrintMem[8] = 0xE9; // JMP rel32 -> 0x0071A708
            int32_t backRel = static_cast<int32_t>(0x0071A708u - (reinterpret_cast<uintptr_t>(g_trampPrintMem + 8) + 5u));
            std::memcpy(g_trampPrintMem + 9, &backRel, 4);
            g_trampPrintString = reinterpret_cast<FnPrintString>(g_trampPrintMem);

            DWORD oldProt = 0;
            if (VirtualProtect(reinterpret_cast<void*>(0x0071A700), 8, PAGE_EXECUTE_READWRITE, &oldProt)) {
                uint8_t* dst = reinterpret_cast<uint8_t*>(0x0071A700);
                dst[0] = 0xE9;
                int32_t hookRel = static_cast<int32_t>(
                    reinterpret_cast<uintptr_t>(&HookedGlobalPrintString) - (0x0071A700u + 5u));
                std::memcpy(dst + 1, &hookRel, 4);
                dst[5] = 0x90;
                dst[6] = 0x90;
                dst[7] = 0x90;
                VirtualProtect(reinterpret_cast<void*>(0x0071A700), 8, oldProt, &oldProt);
                FlushInstructionCache(GetCurrentProcess(), dst, 8);
                modlog::Info("[HudOverhaul] Installed global CFont::PrintString -> Dear ImGui interceptor (0x0071A700).");
            }
        }
    }

    // 2. Global CSprite2d::DrawRect via Hoodlum post-SecuROM JMP (0x0040974A -> 0x00727B65)!
    //    CRITICAL: NEVER patch 0x00727B60..64 directly (Hoodlum SecuROM @ 0x00401462 reads [0x00727B61])!
    if (*reinterpret_cast<const uint8_t*>(0x00727B60) == 0xE9 &&
        *reinterpret_cast<const uint8_t*>(0x0040974A) == 0xE9)
    {
        g_drawRectHandler = &TryInterceptDrawRect;
        uintptr_t origTarget = mem::HookJump(0x0040974A, reinterpret_cast<uintptr_t>(&HookedDrawRectThunk));
        if (origTarget != 0) {
            g_drawRectOrigTarget = origTarget;
            modlog::Info("[HudOverhaul] Installed SecuROM-safe CSprite2d::DrawRect interceptor (0x0040974A -> 0x%08X).",
                         static_cast<unsigned>(origTarget));
        }
    }

    // 3. Global 4-color CSprite2d::DrawRect (0x00727C10) — verified 7-byte prologue: A1 24 7B C9 00 6A 00
    {
        const uint8_t* fn4 = reinterpret_cast<const uint8_t*>(0x00727C10);
        if (fn4[0] == 0xA1 && fn4[1] == 0x24 && fn4[2] == 0x7B && fn4[3] == 0xC9 && fn4[4] == 0x00 &&
            fn4[5] == 0x6A && fn4[6] == 0x00)
        {
            g_trampDrawRect4Mem = reinterpret_cast<uint8_t*>(
                VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
            if (g_trampDrawRect4Mem) {
                std::memcpy(g_trampDrawRect4Mem, fn4, 7);
                g_trampDrawRect4Mem[7] = 0xE9;
                int32_t backRel = static_cast<int32_t>(0x00727C17u - (reinterpret_cast<uintptr_t>(g_trampDrawRect4Mem + 7) + 5u));
                std::memcpy(g_trampDrawRect4Mem + 8, &backRel, 4);
                g_trampDrawRect4 = reinterpret_cast<FnDrawRect4>(g_trampDrawRect4Mem);

                DWORD oldProt = 0;
                if (VirtualProtect(reinterpret_cast<void*>(0x00727C10), 7, PAGE_EXECUTE_READWRITE, &oldProt)) {
                    uint8_t* dst = reinterpret_cast<uint8_t*>(0x00727C10);
                    dst[0] = 0xE9;
                    int32_t hookRel = static_cast<int32_t>(
                        reinterpret_cast<uintptr_t>(&HookedDrawRect4) - (0x00727C10u + 5u));
                    std::memcpy(dst + 1, &hookRel, 4);
                    dst[5] = 0x90;
                    dst[6] = 0x90;
                    VirtualProtect(reinterpret_cast<void*>(0x00727C10), 7, oldProt, &oldProt);
                    FlushInstructionCache(GetCurrentProcess(), dst, 7);
                    modlog::Info("[HudOverhaul] Installed 4-color CSprite2d::DrawRect -> Dear ImGui interceptor (0x00727C10).");
                }
            }
        }
    }

    // 4. Global 4-color CSprite2d::DrawRectXLU (0x00727C50) — verified 8-byte prologue: 8B 44 24 14 8B 4C 24 10
    {
        const uint8_t* fnX = reinterpret_cast<const uint8_t*>(0x00727C50);
        if (fnX[0] == 0x8B && fnX[1] == 0x44 && fnX[2] == 0x24 && fnX[3] == 0x14 &&
            fnX[4] == 0x8B && fnX[5] == 0x4C && fnX[6] == 0x24 && fnX[7] == 0x10)
        {
            g_trampDrawRectXLUMem = reinterpret_cast<uint8_t*>(
                VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
            if (g_trampDrawRectXLUMem) {
                std::memcpy(g_trampDrawRectXLUMem, fnX, 8);
                g_trampDrawRectXLUMem[8] = 0xE9;
                int32_t backRel = static_cast<int32_t>(0x00727C58u - (reinterpret_cast<uintptr_t>(g_trampDrawRectXLUMem + 8) + 5u));
                std::memcpy(g_trampDrawRectXLUMem + 9, &backRel, 4);
                g_trampDrawRectXLU = reinterpret_cast<FnDrawRect4>(g_trampDrawRectXLUMem);

                DWORD oldProt = 0;
                if (VirtualProtect(reinterpret_cast<void*>(0x00727C50), 8, PAGE_EXECUTE_READWRITE, &oldProt)) {
                    uint8_t* dst = reinterpret_cast<uint8_t*>(0x00727C50);
                    dst[0] = 0xE9;
                    int32_t hookRel = static_cast<int32_t>(
                        reinterpret_cast<uintptr_t>(&HookedDrawRectXLU) - (0x00727C50u + 5u));
                    std::memcpy(dst + 1, &hookRel, 4);
                    dst[5] = 0x90;
                    dst[6] = 0x90;
                    dst[7] = 0x90;
                    VirtualProtect(reinterpret_cast<void*>(0x00727C50), 8, oldProt, &oldProt);
                    FlushInstructionCache(GetCurrentProcess(), dst, 8);
                    modlog::Info("[HudOverhaul] Installed 4-color CSprite2d::DrawRectXLU -> Dear ImGui interceptor (0x00727C50).");
                }
            }
        }
    }
}

} // namespace

void InstallHooks() {
    // 0. GTA 6 ImGui Crosshair + GTA 5/6 Over-The-Shoulder Aiming Camera
    DWORD oldProt = 0;
    VirtualProtect(reinterpret_cast<void*>(0x008CC4C0), 0x18, PAGE_EXECUTE_READWRITE, &oldProt);
    g_origProcessAimWeapon = reinterpret_cast<FnProcessAimWeapon>(
        mem::HookCall(0x00527A95, reinterpret_cast<uintptr_t>(&HookedProcessAimWeapon)));
    g_origProcessRocket = reinterpret_cast<FnProcessRocket>(
        mem::HookCall(0x00527A2D, reinterpret_cast<uintptr_t>(&HookedProcessRocket)));
    g_origProcessRocketHs = reinterpret_cast<FnProcessRocket>(
        mem::HookCall(0x00527A51, reinterpret_cast<uintptr_t>(&HookedProcessRocketHs)));
    g_origFireAimRay = reinterpret_cast<FnFind3rdCamTarget>(
        mem::HookCall(0x007403BE, reinterpret_cast<uintptr_t>(&HookedFireInstantHitAimRay)));
    g_origDrawCrossHairs = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0058FBBF, reinterpret_cast<uintptr_t>(&HookedDrawCrossHairs)));
    g_origScriptsProcess = reinterpret_cast<FnVoid>(
        mem::HookCall(0x0053BFC7, reinterpret_cast<uintptr_t>(&HookedScriptsProcessRadio)));
    g_origPrintRadioName = reinterpret_cast<FnPrintString>(
        mem::HookCall(0x004E9FF1, reinterpret_cast<uintptr_t>(&HookedPrintRadioName)));
    g_origRadioCycleUp = reinterpret_cast<FnPadBool>(
        mem::HookCall(0x004EB72A, reinterpret_cast<uintptr_t>(&HookedRadioCycleUp)));
    g_origRadioCycleDown = reinterpret_cast<FnPadBool>(
        mem::HookCall(0x004EB753, reinterpret_cast<uintptr_t>(&HookedRadioCycleDown)));

    // 1. Player HUD & Wanted & Rectangular Radar Mask + Circular Disc Suppression
    g_origDrawPlayerInfo   = reinterpret_cast<FnVoid>(mem::HookCall(0x0058FBD6, reinterpret_cast<uintptr_t>(&HookedDrawPlayerInfo)));
    g_origDrawRadar        = reinterpret_cast<FnVoid>(mem::HookCall(0x0058FC53, reinterpret_cast<uintptr_t>(&HookedDrawRadar)));
    g_origDrawWanted       = reinterpret_cast<FnVoid>(mem::HookCall(0x0058FBDB, reinterpret_cast<uintptr_t>(&HookedDrawWanted)));
    g_origDrawMissionTimer = reinterpret_cast<FnVoid>(mem::HookCall(0x0058FBEE, reinterpret_cast<uintptr_t>(&HookedDrawMissionTimers)));
    g_origDrawRadarMask    = reinterpret_cast<FnVoid>(mem::HookCall(0x00586887, reinterpret_cast<uintptr_t>(&HookedDrawRadarMask)));
    g_origLimitRadarPoint  = reinterpret_cast<FnLimitRadar>(mem::HookJump(0x005832F0, reinterpret_cast<uintptr_t>(&HookedLimitRadarPoint)));

    g_origRadarDisc1 = reinterpret_cast<FnDrawSprite>(mem::HookCall(0x0058A823, reinterpret_cast<uintptr_t>(&HookedRadarDisc1)));
    g_origRadarDisc2 = reinterpret_cast<FnDrawSprite>(mem::HookCall(0x0058A8CD, reinterpret_cast<uintptr_t>(&HookedRadarDisc2)));
    g_origRadarDisc3 = reinterpret_cast<FnDrawSprite>(mem::HookCall(0x0058A977, reinterpret_cast<uintptr_t>(&HookedRadarDisc3)));
    g_origRadarDisc4 = reinterpret_cast<FnDrawSprite>(mem::HookCall(0x0058AA25, reinterpret_cast<uintptr_t>(&HookedRadarDisc4)));

    // 2. Subtitles, Area Name, Vehicle Name, Mission Titles, Success/Failed, OddJob & Script Texts
    g_origPrintAreaName   = reinterpret_cast<FnPrintString>(mem::HookCall(0x0058AE5D, reinterpret_cast<uintptr_t>(&HookedPrintAreaName)));
    g_origPrintVehName    = reinterpret_cast<FnPrintString>(mem::HookCall(0x0058B156, reinterpret_cast<uintptr_t>(&HookedPrintVehName)));
    g_origPrintScriptText = reinterpret_cast<FnPrintString>(mem::HookCall(0x0058C229, reinterpret_cast<uintptr_t>(&HookedPrintScriptText)));
    g_origPrintSubtitles  = reinterpret_cast<FnPrintString>(mem::HookCall(0x0058C68A, reinterpret_cast<uintptr_t>(&HookedPrintSubtitles)));
    g_origPrintSuccess1   = reinterpret_cast<FnPrintString>(mem::HookCall(0x0058CA30, reinterpret_cast<uintptr_t>(&HookedPrintSuccess1)));
    g_origPrintSuccess2   = reinterpret_cast<FnPrintString>(mem::HookCall(0x0058CC6A, reinterpret_cast<uintptr_t>(&HookedPrintSuccess2)));
    g_origPrintOddJob1    = reinterpret_cast<FnPrintString>(mem::HookCall(0x0058CD99, reinterpret_cast<uintptr_t>(&HookedPrintOddJob1)));
    g_origPrintOddJob2    = reinterpret_cast<FnPrintString>(mem::HookCall(0x0058CE9E, reinterpret_cast<uintptr_t>(&HookedPrintOddJob2)));
    g_origPrintOddJob3    = reinterpret_cast<FnPrintString>(mem::HookCall(0x0058CFA0, reinterpret_cast<uintptr_t>(&HookedPrintOddJob3)));
    g_origPrintOddJob4    = reinterpret_cast<FnPrintString>(mem::HookCall(0x0058D21A, reinterpret_cast<uintptr_t>(&HookedPrintOddJob4)));
    g_origPrintMissionTit = reinterpret_cast<FnPrintString>(mem::HookCall(0x0058D470, reinterpret_cast<uintptr_t>(&HookedPrintMissionTitle)));

    // 3. Loading Screens (Splash + Progress Bar)
    g_origSplash1  = reinterpret_cast<FnVoid>(mem::HookCall(0x00590500, reinterpret_cast<uintptr_t>(&HookedSplash1)));
    g_origSplash2  = reinterpret_cast<FnVoid>(mem::HookCall(0x00590597, reinterpret_cast<uintptr_t>(&HookedSplash2)));
    g_origSplash3  = reinterpret_cast<FnVoid>(mem::HookCall(0x005908C9, reinterpret_cast<uintptr_t>(&HookedSplash3)));
    g_origLoadBar1 = reinterpret_cast<FnVoid>(mem::HookCall(0x00590505, reinterpret_cast<uintptr_t>(&HookedLoadBar1)));
    g_origLoadBar2 = reinterpret_cast<FnVoid>(mem::HookCall(0x005905B4, reinterpret_cast<uintptr_t>(&HookedLoadBar2)));
    g_origLoadBar3 = reinterpret_cast<FnVoid>(mem::HookCall(0x005908E6, reinterpret_cast<uintptr_t>(&HookedLoadBar3)));

    // 4. Global Catch-All RenderWare UI Interceptors (CFont::PrintString + CSprite2d::DrawRect -> Dear ImGui + Theme)
    InstallGlobalVanillaUiHooks();

    modlog::Info("[HudOverhaul] Installed ImGui HUD, GTA 6 Crosshair, OTS Aim Camera, Rectangular Radar, Subtitles, Loading & Global UI Interceptors.");
}

void Shutdown() {
    RestoreVanillaCHairOffsets();
    uikit_radar::Reset();
}

} // namespace uikit_hud
