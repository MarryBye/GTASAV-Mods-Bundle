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
#include "integrations/widescreen_fix.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"

namespace uikit_hud {

namespace {

using FnVoid        = void(__cdecl*)();
using FnLimitRadar  = float(__cdecl*)(float*);
using FnPrintString = void(__cdecl*)(float, float, const char*);
using FnDrawSprite  = void(__thiscall*)(void*, const sa::CRect&, const sa::CRGBA&);

// Hooked originals
FnVoid        g_origDrawPlayerInfo   = nullptr;
FnVoid        g_origDrawWanted       = nullptr;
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
}

void __cdecl HookedDrawPlayerInfo() {
    uikit_imgui::EnsureAttached();
    if (ShouldUseImGuiHud()) {
        RenderModernPlayerHud();
        return;
    }
    if (g_origDrawPlayerInfo) g_origDrawPlayerInfo();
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

    modlog::Info("[HudOverhaul] Installed ImGui HUD, Rectangular Radar, Subtitles, Mission Timers & Loading Screen hooks.");
}

} // namespace uikit_hud
