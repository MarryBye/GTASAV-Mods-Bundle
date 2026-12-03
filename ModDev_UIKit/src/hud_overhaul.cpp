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
#include "sa_sdk.hpp"
#include "ui_kit.hpp"

namespace uikit_hud {

namespace {

using FnVoid             = void(__cdecl*)();
using FnLimitRadar       = float(__cdecl*)(float*);
using FnPrintString      = void(__cdecl*)(float, float, const char*);
using FnDrawSprite       = void(__thiscall*)(void*, const sa::CRect&, const sa::CRGBA&);
using FnProcessAimWeapon = void(__thiscall*)(void*, sa::CVector*, float, float, float);
using FnFind3rdCamTarget = void(__thiscall*)(void*, float, sa::CVector, sa::CVector*, sa::CVector*);
using FnPadBool          = bool(__thiscall*)(void*);

// Hooked originals
FnVoid             g_origDrawPlayerInfo   = nullptr;
FnVoid             g_origDrawWanted       = nullptr;
FnVoid             g_origDrawCrossHairs   = nullptr;
FnProcessAimWeapon g_origProcessAimWeapon = nullptr;
FnFind3rdCamTarget g_origFireAimRay       = nullptr;
FnVoid             g_origScriptsProcess   = nullptr;
FnPrintString      g_origPrintRadioName   = nullptr;
FnPadBool          g_origRadioCycleUp     = nullptr;
FnPadBool          g_origRadioCycleDown   = nullptr;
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
    const bool gxtRus = modbus::GetBus() ? modbus::GetBus()->gxtIsRussian : false;
    return integrations::mskl::DecodeGameTextToUtf8(raw, gxtRus);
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
// Tight GTA 5/6 gunplay: steady first shot is practically laser-accurate on the center dot,
// sustained firing blooms modestly inside a compact circle tightened by Weapon Skill, Mods & Crouch.
float ComputeTightSpreadRad(const sa::CPed* ped, uint32_t wid, float bloom01) {
    float minTap = 0.0018f; // ~0.10 deg (practically pinpoint on single slow shots)
    float maxSpr = 0.0155f; // ~0.89 deg (compact GTA 5/6 spray cone)
    if (wid == 22 || wid == 23 || wid == 24) {
        minTap = 0.0016f;
        maxSpr = 0.0145f;
    } else if (wid == 28 || wid == 29 || wid == 32) {
        minTap = 0.0024f;
        maxSpr = 0.0195f;
    } else if (wid == 30 || wid == 31) {
        minTap = 0.0015f;
        maxSpr = 0.0145f;
    } else if (wid == 33) {
        minTap = 0.0008f;
        maxSpr = 0.0075f;
    } else if (wid == 38) {
        minTap = 0.0065f;
        maxSpr = 0.0190f;
    }

    const float b = std::clamp(bloom01, 0.0f, 1.0f);
    float rad = minTap + (maxSpr - minTap) * b;

    if (sa::IsPedValid(ped)) {
        const int8_t tier = (wid >= 22 && wid <= 32) ? std::clamp<int8_t>(ped->GetWeaponSkill(wid), 0, 2) : 1;
        if (const sa::CWeaponInfo* wi = sa::GetWeaponInfo(wid, tier); wi && wi->m_fAccuracy > 0.05f) {
            // Higher skill & weapon mods raise m_fAccuracy -> smoothly tightens real cone & reticle circle!
            const float accScale = std::clamp(1.0f / std::sqrt(std::max(0.25f, wi->m_fAccuracy)), 0.42f, 1.25f);
            rad *= accScale;
        }
        const bool crouched = ((*reinterpret_cast<const uint32_t*>(ped->Raw() + 0x46C)) & 0x04000000u) != 0;
        if (crouched) rad *= 0.65f;
    }
    return std::clamp(rad, 0.0006f, 0.028f);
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

// Verified at 0x0058FBBF -> CHud::DrawCrossHairs (0x0058E020):
// Replaces 3rd-person firearm crosshairs with our dumb Dear ImGui GTA 6 Crosshair component while
// passing Sniper/RPG/Camera/Vehicle-turret/Gamepad-lockon cleanly through to vanilla!
void __cdecl HookedDrawCrossHairs() {
    uikit_imgui::EnsureAttached();
    const uint16_t camMode = sa::camera::GetActiveCamMode();
    if (camMode != 53) {
        RestoreVanillaCHairOffsets();
    }

    if (!ShouldUseImGuiCrosshair()) {
        if (g_origDrawCrossHairs) g_origDrawCrossHairs();
        return;
    }

    // Pass first-person sniper/rocket/camera/turret modes straight through to vanilla scope/viewfinder!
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

    if (firedShot) {
        if (isShotgun) {
            g_crossBloom01 = 1.0f;
        } else if (wid == 22 || wid == 23 || wid == 24 || wid == 33) {
            // Single slow pistol taps produce only a light, crisp bloom pulse; rapid tapping builds smoothly
            g_crossBloom01 = std::min(1.0f, g_crossBloom01 + 0.28f);
        } else {
            g_crossBloom01 = std::min(1.0f, g_crossBloom01 + 0.20f);
        }
    } else {
        const float decayRate = isShotgun ? 6.0f : 8.5f;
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
            const float invAcc = (wi && wi->m_fAccuracy > 0.05f) ? (1.0f / std::sqrt(wi->m_fAccuracy)) : 1.0f;
            targetSpreadPx = std::clamp(13.0f * dpiScale * invAcc, 9.0f * dpiScale, 26.0f * dpiScale);
        } else if (g_crossBloom01 > 0.015f) {
            const float spreadRad = ComputeTightSpreadRad(ped, wid, g_crossBloom01);
            const float rawPx     = (std::tan(spreadRad) / halfTanY) * (sh * 0.5f);
            targetSpreadPx        = std::clamp(rawPx + 2.5f * dpiScale, 5.5f * dpiScale, 32.0f * dpiScale);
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
    return bus && bus->enableRadioWheel && bus->imguiApi && bus->imguiApi->isReady;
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
    const bool canUse = sa::IsPedValid(ped) && ped->IsInVehicle() &&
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
    const int vk = (bus->radioWheelKey > 0 && bus->radioWheelKey < 255) ? bus->radioWheelKey : 'R';
    const bool keyDown  = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool keyJust  = keyDown && !g_radioKeyWasDown;
    const bool keyRel   = !keyDown && g_radioKeyWasDown;
    const bool f5Down   = (GetAsyncKeyState(VK_F5) & 0x8000) != 0;
    const bool f5Just   = f5Down && !g_radioF5WasDown;
    g_radioKeyWasDown   = keyDown;
    g_radioF5WasDown    = f5Down;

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
    if (keyRel && (nowMs - g_radioKeyDownMs) < 220u) {
        openQuickStep(+1);
    } else if (f5Just) {
        openQuickStep(-1);
    } else if (wheelUp || wheelDown) {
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

    if (g_radioMode != RadioWheelMode::Closed && sa::IsPedValid(ped) && ped->IsInVehicle()) {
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
    } else if (g_radioBannerStation >= 1 && static_cast<int32_t>(g_radioBannerUntilMs - nowMs) > 0) {
        EnsureRadioIconsLoaded();
        const int idx = FindRadioSectorById(g_radioBannerStation);
        const auto& st = kRadioStations[idx];
        const float rem = static_cast<float>(g_radioBannerUntilMs - nowMs) / 2000.0f;
        const float alpha01 = std::clamp(rem * 3.5f, 0.0f, 1.0f);
        const uint8_t aFill = static_cast<uint8_t>(210.0f * alpha01);
        const uint8_t aText = static_cast<uint8_t>(252.0f * alpha01);
        const uint8_t aBdr  = static_cast<uint8_t>(145.0f * alpha01);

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

        api->setLayer(static_cast<int32_t>(modbus::UiLayer::HudBase));
        api->drawRect(bx, by, cardW, cardH, PackRgba(9, 10, 14, aFill), 6.0f);
        api->drawBorder(bx, by, cardW, cardH, 1.0f, PackRgba(195, 200, 212, aBdr), 6.0f);
        float tx = bx + padX;
        if (g_radioTextures[idx]) {
            api->drawRwTexture(g_radioTextures[idx], tx, by + (cardH - iconSz) * 0.5f, iconSz, iconSz,
                               PackRgba(255, 255, 255, aText), 4.0f);
            tx += iconSz + 10.0f;
        }
        api->drawText(tx, by + padY - 1.0f, tw + 8.0f, title.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Bold), titlePx, 1, PackRgba(250, 250, 255, aText), true);
        api->drawText(tx, by + padY + titlePx + 1.5f, tw + 8.0f, genre.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Regular), subPx, 1, PackRgba(175, 182, 196, aText), true);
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
    if (!ShouldUseImGuiHud()) {
        if (g_origDrawRadarMask) g_origDrawRadarMask();
        return;
    }

    float l = 0, t = 0, r = 0, b = 0;
    GetRadarScreenRect(l, t, r, b);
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

void HandleRadarDiscSprite(FnDrawSprite orig, void* self, const sa::CRect& r, const sa::CRGBA& c) {
    if (ShouldUseImGuiHud()) {
        return; // Suppress vanilla circular grey disc frame!
    }
    if (orig) orig(self, r, c);
}

void __fastcall HookedRadarDisc1(void* s, void*, const sa::CRect& r, const sa::CRGBA& c) { HandleRadarDiscSprite(g_origRadarDisc1, s, r, c); }
void __fastcall HookedRadarDisc2(void* s, void*, const sa::CRect& r, const sa::CRGBA& c) { HandleRadarDiscSprite(g_origRadarDisc2, s, r, c); }
void __fastcall HookedRadarDisc3(void* s, void*, const sa::CRect& r, const sa::CRGBA& c) { HandleRadarDiscSprite(g_origRadarDisc3, s, r, c); }
void __fastcall HookedRadarDisc4(void* s, void*, const sa::CRect& r, const sa::CRGBA& c) { HandleRadarDiscSprite(g_origRadarDisc4, s, r, c); }

// Clamps distant minimap blips to the 4 rectangular borders of our modern radar container instead of a circle!
float __cdecl HookedLimitRadarPoint(float* pt) {
    if (!pt) return 0.0f;
    const bool isFullMap = (*reinterpret_cast<const uint8_t*>(0x00BA67A1) != 0);
    if (!isFullMap && ShouldUseImGuiHud()) {
        float x = pt[0];
        float y = pt[1];
        float dist = std::sqrt(x * x + y * y);
        float m = std::max(std::fabs(x), std::fabs(y));
        if (m > 1.0f) {
            pt[0] = x / m;
            pt[1] = y / m;
        }
        return dist;
    }
    return g_origLimitRadarPoint ? g_origLimitRadarPoint(pt) : 0.0f;
}

// ============================================================================
// 2. Modern ImGui Player HUD (Radar Container + Vital Bars + Weapon + Cash + Clock + Stars)
// ============================================================================
void RenderModernPlayerHud() {
    auto* api = modbus::GetImGui();
    if (!api) return;
    if (!sa::hud_raw::IsHudVisible() || sa::IsPauseMenuActive() || sa::IsCutsceneRunning()) return;
    // Never draw ImGui HUD over black screen fades (loading save, interior/mission transitions)!
    if (sa::camera::GetFadeAlpha() >= 140.0f) return;

    float sw = 0, sh = 0, xScale = 1.0f, sy = 1.0f;
    float uiScale = modbus::GetBus() ? modbus::GetBus()->uiScale : 1.0f;
    integrations::widescreen::GetScreenScales(sw, sh, xScale, sy, uiScale);
    if (sw < 100.0f || sh < 100.0f) return;

    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped)) return;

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

    // --- A. Modern Rectangular Radar Container + Docked GTA V Vital Bars ---
    if (!sa::hud_raw::IsRadarDisabled()) {
        float rl = 0, rt = 0, rr = 0, rb = 0;
        GetRadarScreenRect(rl, rt, rr, rb);
        const float rw = rr - rl;
        const float rh = rb - rt;
        if (rw >= 32.0f && rh >= 32.0f) {
            const float pad   = 3.0f;
            const float barH  = std::clamp(6.5f * sy * 0.52f, 5.5f, 9.0f);
            const float footH = barH + pad * 2.0f + 2.0f;

            // Sleek dark frame around live radar + docked bottom bar tray
            api->drawBorder(rl - pad, rt - pad, rw + pad * 2.0f, rh + pad + footH, 1.4f,
                            PackRgba(185, 190, 200, 148), 3.0f);
            api->drawBorder(rl - 1.0f, rt - 1.0f, rw + 2.0f, rh + 2.0f, 1.0f,
                            PackRgba(8, 9, 13, 225), 1.0f);
            api->drawRect(rl - pad, rb, rw + pad * 2.0f, footH, PackRgba(8, 9, 13, 218), 0.0f);

            const float bx = rl;
            const float by = rb + pad + 1.0f;
            const float gap = 4.0f;
            const float hpW = (rw - gap) * 0.50f;
            const float rightTotalW = rw - hpW - gap;

            // Health bar (vibrant GTA V green; pulses red below 25%)
            bool lowHp = (hpF < 0.25f);
            uint8_t pulse = lowHp ? static_cast<uint8_t>(185 + 65 * std::sin(static_cast<float>(GetTickCount()) * 0.014f)) : 255;
            uint32_t hpBg   = PackRgba(38, 62, 42, 185);
            uint32_t hpFill = lowHp ? PackRgba(236, 76, 76, pulse) : PackRgba(96, 216, 114, 245);
            api->drawRect(bx, by, hpW, barH, hpBg, 1.5f);
            if (hpF > 0.005f) {
                api->drawRect(bx, by, hpW * hpF, barH, hpFill, 1.5f);
            }

            // Armor + Breath bars on right half
            if (showBreath) {
                float halfR = (rightTotalW - gap) * 0.5f;
                api->drawRect(bx + hpW + gap, by, halfR, barH, PackRgba(34, 54, 72, 185), 1.5f);
                if (armF > 0.005f) {
                    api->drawRect(bx + hpW + gap, by, halfR * armF, barH, PackRgba(92, 182, 238, 245), 1.5f);
                }
                float brX = bx + hpW + gap + halfR + gap;
                api->drawRect(brX, by, halfR, barH, PackRgba(28, 66, 74, 185), 1.5f);
                if (brF > 0.005f) {
                    api->drawRect(brX, by, halfR * brF, barH, PackRgba(82, 224, 236, 245), 1.5f);
                }
            } else {
                api->drawRect(bx + hpW + gap, by, rightTotalW, barH, PackRgba(34, 54, 72, 185), 1.5f);
                if (armF > 0.005f) {
                    api->drawRect(bx + hpW + gap, by, rightTotalW * armF, barH, PackRgba(92, 182, 238, 245), 1.5f);
                }
            }
        }
    }

    // --- B. Sleek Compact Top-Right Status Cluster (Zero Dead Space!) ---
    const float marginX = 18.0f * xScale;
    const float marginY = 14.0f * sy;
    const float rx      = sw - marginX;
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

    // Row 1: Compact Cash + Clock Pill (tightly auto-sized to exact text widths!)
    std::string cashStr = FormatCash(money);
    char clockBuf[16];
    std::snprintf(clockBuf, sizeof(clockBuf), "%02u:%02u",
                  static_cast<unsigned>(sa::GetClockHours()),
                  static_cast<unsigned>(sa::GetClockMinutes()));

    const float cashPx    = std::clamp(18.5f * sy * 0.56f, 16.0f, 25.0f);
    const float clockPx   = std::clamp(16.0f * sy * 0.56f, 14.5f, 21.0f);
    const float clkIconSz = std::clamp(clockPx * 0.88f, 12.5f, 18.0f);
    const float pillPadX  = 11.0f;
    const float pillPadY  = 6.5f;
    const float divGap    = 9.5f;

    const float cashW  = api->measureTextWidth(cashStr.c_str(), static_cast<uint8_t>(modbus::FontRole::Bold), cashPx);
    const float clockW = api->measureTextWidth(clockBuf,        static_cast<uint8_t>(modbus::FontRole::Bold), clockPx);
    const float topPillH = std::max(cashPx, clockPx) + pillPadY * 2.0f;
    const float topPillW = pillPadX + cashW + divGap * 2.0f + 1.0f + clkIconSz + 5.0f + clockW + pillPadX;
    const float topPillX = rx - topPillW;

    api->drawRect(topPillX, curY, topPillW, topPillH, PackRgba(9, 10, 14, 206), 5.0f);
    api->drawBorder(topPillX, curY, topPillW, topPillH, 1.0f, PackRgba(185, 188, 198, 125), 5.0f);

    // Cash on left of pill (bold, vertically centered)
    api->drawText(topPillX + pillPadX, curY + (topPillH - cashPx) * 0.50f, cashW + 8.0f, cashStr.c_str(),
                  static_cast<uint8_t>(modbus::FontRole::Bold), cashPx, 1,
                  (money >= 0) ? PackRgba(106, 226, 124, 255) : PackRgba(238, 86, 86, 255), true);

    // Subtle vertical divider
    const float divX = topPillX + pillPadX + cashW + divGap;
    api->drawLine(divX, curY + 5.0f, divX, curY + topPillH - 5.0f, 1.0f, PackRgba(185, 190, 202, 72));

    // Clock icon + time on right of pill (bold, vertically centered)
    const float clkIconCx = divX + divGap + clkIconSz * 0.5f;
    api->drawVectorIcon(static_cast<uint8_t>(modbus::VectorIcon::Clock), clkIconCx, curY + topPillH * 0.5f,
                        clkIconSz, PackRgba(205, 210, 222, 235));
    api->drawText(rx - pillPadX, curY + (topPillH - clockPx) * 0.50f, clockW + 6.0f, clockBuf,
                  static_cast<uint8_t>(modbus::FontRole::Bold), clockPx, 2, PackRgba(238, 240, 246, 252), true);

    curY += topPillH + 6.0f;

    // Row 2: Compact Snug Weapon + Ammo Chip (auto-sized strictly to icon + ammo, zero empty void!)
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
            std::snprintf(ammoBuf, sizeof(ammoBuf), "%u ~l~/ %u", clip, total - clip);
        } else {
            std::snprintf(ammoBuf, sizeof(ammoBuf), "%u", total);
        }
    }

    const float iconSize = std::clamp(30.0f * sy * 0.60f, 28.0f, 44.0f);
    const float ammoPx   = std::clamp(16.5f * sy * 0.56f, 15.0f, 22.0f);
    const float chipPadX = 9.0f;
    const float chipPadY = 4.5f;
    const float chipH    = iconSize + chipPadY * 2.0f;
    const float ammoW    = hasAmmo ? api->measureTextWidth(ammoBuf, static_cast<uint8_t>(modbus::FontRole::Bold), ammoPx) : 0.0f;
    const float chipW    = hasAmmo
        ? (chipPadX + iconSize + 8.0f + ammoW + chipPadX + 2.0f)
        : (iconSize + chipPadX * 2.0f);
    const float chipX    = rx - chipW;

    api->drawRect(chipX, curY, chipW, chipH, PackRgba(9, 10, 14, 206), 5.0f);
    api->drawBorder(chipX, curY, chipW, chipH, 1.0f, PackRgba(185, 188, 198, 125), 5.0f);

    if (weapTex) {
        api->drawRwTexture(weapTex, chipX + chipPadX, curY + chipPadY, iconSize, iconSize,
                           PackRgba(255, 255, 255, 250), 2.0f);
    }
    if (hasAmmo) {
        api->drawText(rx - chipPadX, curY + (chipH - ammoPx) * 0.50f, ammoW + 8.0f, ammoBuf,
                      static_cast<uint8_t>(modbus::FontRole::Bold), ammoPx, 2, PackRgba(248, 248, 252, 255), true);
    }

    // Animated cash delta neatly tucked to the left of the weapon chip so vertical footprint stays ultra-compact!
    if (g_moneyDelta != 0 && static_cast<int32_t>(g_moneyDeltaEndMs - nowMs) > 0) {
        float rem = static_cast<float>(g_moneyDeltaEndMs - nowMs) / 2800.0f;
        uint8_t da = static_cast<uint8_t>(std::clamp(rem * 2.5f, 0.0f, 1.0f) * 255.0f);
        std::string deltaStr = (g_moneyDelta > 0) ? ("+" + FormatCash(g_moneyDelta)) : FormatCash(g_moneyDelta);
        const float dPx = cashPx * 0.82f;
        api->drawText(chipX - 10.0f, curY + (chipH - dPx) * 0.48f, 160.0f, deltaStr.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Bold), dPx, 2,
                      (g_moneyDelta > 0) ? PackRgba(124, 238, 138, da) : PackRgba(242, 92, 92, da), true);
    }

    curY += chipH + 6.0f;

    // Row 3: Wanted Stars (6 Crisp Vector Stars)
    const int wanted = std::clamp<int>(sa::wanted::GetLevel(0), 0, 6);
    if (wanted > 0) {
        const float starSz  = std::clamp(16.0f * sy * 0.56f, 14.0f, 22.0f);
        const float starGap = starSz * 0.26f;
        const bool  flash   = ((nowMs / 320u) & 1u) != 0;
        for (int i = 0; i < 6; ++i) {
            int starNum = 6 - i;
            float cx = rx - starSz * 0.5f - static_cast<float>(i) * (starSz + starGap);
            float cy = curY + starSz * 0.55f;
            if (starNum <= wanted) {
                uint32_t col = flash ? PackRgba(255, 255, 255, 255) : PackRgba(246, 206, 78, 255);
                api->drawVectorIcon(static_cast<uint8_t>(modbus::VectorIcon::StarFilled), cx, cy, starSz, col);
            } else {
                api->drawVectorIcon(static_cast<uint8_t>(modbus::VectorIcon::StarOutline), cx, cy, starSz * 0.92f,
                                    PackRgba(165, 168, 178, 110));
            }
        }
    }
    // Row 4: GTA 5 Radio Wheel (Hold/Tap R, F5, or Mouse Wheel in vehicle) + Modern Radio Quick-Switch Pill
    RenderRadioWheelHud(ped, sw, sh, xScale, sy);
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

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::HudBase));

    const float cardW   = std::clamp(138.0f * xScale * 0.78f, 165.0f, 255.0f);
    const float marginX = 20.0f * xScale;
    const float x0      = sw - marginX - cardW;
    float       y0      = 128.0f * sy;
    const float padX    = 10.0f;
    const float fontPx  = std::clamp(14.0f * sy * 0.56f, 13.0f, 19.0f);

    // 1. Main Countdown Clock
    if (ot->m_Clock.m_bEnabled) {
        std::string label;
        if (ot->m_Clock.m_szDescriptionTextKey[0]) {
            char k[12] = {};
            std::memcpy(k, ot->m_Clock.m_szDescriptionTextKey, 10);
            label = DecodeGxt(sa::TextGet(k));
        }
        if (label.empty()) label = LocUtf8("ВРЕМЯ", "TIME");
        std::string val = DecodeGxt(ot->m_Clock.m_szDisplayedText);

        const float rowH = fontPx + 14.0f;
        api->drawRect(x0, y0, cardW, rowH, PackRgba(10, 11, 16, 206), 4.0f);
        api->drawBorder(x0, y0, cardW, rowH, 1.0f, PackRgba(185, 190, 200, 125), 4.0f);
        api->drawRect(x0, y0, 3.0f, rowH, PackRgba(245, 208, 86, 245), 2.0f);
        api->drawText(x0 + padX + 2.0f, y0 + (rowH - fontPx) * 0.48f, cardW * 0.55f, label.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Bold), fontPx * 0.92f, 1, PackRgba(210, 214, 222, 245), true);
        api->drawText(x0 + cardW - padX, y0 + (rowH - fontPx) * 0.45f, cardW * 0.42f, val.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Mono), fontPx * 1.06f, 2, PackRgba(255, 255, 255, 255), true);
        y0 += rowH + 6.0f;
    }

    // 2. Up to 4 Mission Counters / Progress Bars
    for (int i = 0; i < 4; ++i) {
        const auto& c = ot->m_aCounters[i];
        if (!c.m_bEnabled) continue;

        std::string label;
        if (c.m_szDescriptionTextKey[0]) {
            char k[12] = {};
            std::memcpy(k, c.m_szDescriptionTextKey, 10);
            label = DecodeGxt(sa::TextGet(k));
        }

        if (c.m_nType == 1) {
            // Progress Bar counter (e.g. Damage / Health / Progress 0..100)
            int32_t rawVal = 0;
            if (c.m_nVarId < 0x30D40u) {
                rawVal = *reinterpret_cast<const int32_t*>(0x00A49960 + c.m_nVarId);
            }
            float frac = std::clamp(static_cast<float>(rawVal) / 100.0f, 0.0f, 1.0f);
            const float rowH = fontPx + 22.0f;
            api->drawRect(x0, y0, cardW, rowH, PackRgba(10, 11, 16, 206), 4.0f);
            api->drawBorder(x0, y0, cardW, rowH, 1.0f, PackRgba(185, 190, 200, 125), 4.0f);

            char pctBuf[16];
            std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::round(frac * 100.0f)));
            api->drawText(x0 + padX, y0 + 5.0f, cardW * 0.68f, label.c_str(),
                          static_cast<uint8_t>(modbus::FontRole::Bold), fontPx * 0.90f, 1, PackRgba(214, 218, 226, 245), true);
            api->drawText(x0 + cardW - padX, y0 + 5.0f, cardW * 0.28f, pctBuf,
                          static_cast<uint8_t>(modbus::FontRole::Mono), fontPx * 0.90f, 2, PackRgba(255, 255, 255, 255), true);

            const float bx = x0 + padX;
            const float bw = cardW - padX * 2.0f;
            const float by = y0 + rowH - 10.0f;
            api->drawRect(bx, by, bw, 5.5f, PackRgba(52, 54, 62, 205), 2.0f);
            uint32_t barCol = (c.m_nColourId == 1) ? PackRgba(236, 84, 84, 245)
                            : (c.m_nColourId == 0) ? PackRgba(96, 218, 116, 245)
                                                   : PackRgba(104, 184, 246, 245);
            if (frac > 0.005f) {
                api->drawRect(bx, by, bw * frac, 5.5f, barCol, 2.0f);
            }
            y0 += rowH + 6.0f;
        } else {
            // Numeric Counter (Type 0 or Type 2 "X / Y")
            std::string val = DecodeGxt(c.m_szDisplayedText);
            const float rowH = fontPx + 14.0f;
            api->drawRect(x0, y0, cardW, rowH, PackRgba(10, 11, 16, 206), 4.0f);
            api->drawBorder(x0, y0, cardW, rowH, 1.0f, PackRgba(185, 190, 200, 125), 4.0f);
            api->drawText(x0 + padX, y0 + (rowH - fontPx) * 0.48f, cardW * 0.58f, label.c_str(),
                          static_cast<uint8_t>(modbus::FontRole::Bold), fontPx * 0.92f, 1, PackRgba(214, 218, 226, 245), true);
            api->drawText(x0 + cardW - padX, y0 + (rowH - fontPx) * 0.45f, cardW * 0.38f, val.c_str(),
                          static_cast<uint8_t>(modbus::FontRole::Mono), fontPx * 1.02f, 2, PackRgba(255, 255, 255, 255), true);
            y0 += rowH + 6.0f;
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

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::Subtitles));
    api->drawRect(px, py, pillW, pillH, PackRgba(6, 7, 11, 186), 6.0f);
    api->drawBorder(px, py, pillW, pillH, 1.0f, PackRgba(190, 195, 206, 72), 6.0f);
    const float innerW = pillW - padX * 2.0f;
    const float textY  = py + (pillH - textH) * 0.5f;
    if (api->drawWrappedTextAligned) {
        api->drawWrappedTextAligned(px + padX, textY, innerW, utf8.c_str(),
                                    static_cast<uint8_t>(modbus::FontRole::Subtitle), fontPx, 0,
                                    PackRgba(248, 248, 252, 255), 0.0f);
    } else if (lines <= 1) {
        api->drawText(sw * 0.5f, py + (pillH - fontPx) * 0.48f, innerW, utf8.c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Subtitle), fontPx, 0, PackRgba(248, 248, 252, 255), true);
    } else {
        api->drawWrappedText(px + padX, textY, innerW, utf8.c_str(),
                             static_cast<uint8_t>(modbus::FontRole::Subtitle), fontPx, PackRgba(248, 248, 252, 255), 0.0f);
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

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::HudBase));
    uint32_t col = isVehicle ? PackRgba(126, 214, 152, a) : PackRgba(248, 248, 252, a);
    api->drawText(rx, baseY, sw * 0.45f, utf8.c_str(),
                  static_cast<uint8_t>(modbus::FontRole::Title), fontPx, 2, col, true);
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

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::Subtitles));
    if (drawBacking) {
        api->drawRect(bx, by, bw, bh, PackRgba(8, 9, 14, static_cast<uint8_t>(a * 82 / 100)), 7.0f);
        api->drawBorder(bx, by, bw, bh, 1.2f, PackRgba(210, 214, 224, static_cast<uint8_t>(a * 52 / 100)), 7.0f);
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

    // 3. Brand title top-left
    const float marginX = std::max(36.0f, sw * 0.045f);
    const float marginY = std::max(28.0f, sh * 0.045f);
    api->drawText(marginX, marginY, sw * 0.60f, "GRAND THEFT AUTO: SAN ANDREAS",
                  static_cast<uint8_t>(modbus::FontRole::Title), std::clamp(sh * 0.036f, 20.0f, 36.0f),
                  1, PackRgba(248, 248, 252, 245), true);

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
                  static_cast<uint8_t>(modbus::FontRole::Regular), tipPx, 1, PackRgba(226, 228, 236, 240), true);

    char loadBuf[64];
    std::snprintf(loadBuf, sizeof(loadBuf), "%s  %d%%",
                  LocUtf8("ЗАГРУЗКА", "LOADING").c_str(), static_cast<int>(std::round(pct)));
    api->drawText(marginX + barW, barY - tipPx - 14.0f, barW * 0.22f, loadBuf,
                  static_cast<uint8_t>(modbus::FontRole::Bold), tipPx, 2, PackRgba(248, 248, 252, 250), true);

    // Progress track + crisp glowing fill
    api->drawRect(marginX, barY, barW, barH, PackRgba(52, 54, 64, 205), barH * 0.5f);
    if (frac > 0.005f) {
        api->drawRect(marginX, barY, barW * frac, barH, PackRgba(242, 244, 250, 250), barH * 0.5f);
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

} // namespace

void InstallHooks() {
    // 0. GTA 6 ImGui Crosshair + GTA 5/6 Over-The-Shoulder Aiming Camera
    DWORD oldProt = 0;
    VirtualProtect(reinterpret_cast<void*>(0x008CC4C0), 0x18, PAGE_EXECUTE_READWRITE, &oldProt);
    g_origProcessAimWeapon = reinterpret_cast<FnProcessAimWeapon>(
        mem::HookCall(0x00527A95, reinterpret_cast<uintptr_t>(&HookedProcessAimWeapon)));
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

    modlog::Info("[HudOverhaul] Installed ImGui HUD, GTA 6 Crosshair, OTS Aim Camera, Rectangular Radar, Subtitles & Loading Screen hooks.");
}

void Shutdown() {
    RestoreVanillaCHairOffsets();
}

} // namespace uikit_hud
