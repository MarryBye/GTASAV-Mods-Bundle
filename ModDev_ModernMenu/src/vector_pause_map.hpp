#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>

#include "mod_bus.hpp"
#include "sa_sdk.hpp"
#include "sa_world_map.hpp"
#include "ui_kit.hpp"

namespace modern_menu::vector_map {

struct MapState {
    bool     initialized = false;
    float    camX        = 0.0f;
    float    camY        = 0.0f;
    float    zoom        = 2.6f;   // 0.85 (whole state) .. 16.0 (street block)
    bool     dragging    = false;
    float    dragLastMx  = 0.0f;
    float    dragLastMy  = 0.0f;
    bool     showLegend  = true;
    bool     prevT       = false;
    bool     prevC       = false;
    bool     prevL       = false;
    uint32_t lastTickMs  = 0;
};

inline MapState& State() {
    static MapState s;
    return s;
}

inline uint32_t PackRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (static_cast<uint32_t>(r) << 24) |
           (static_cast<uint32_t>(g) << 16) |
           (static_cast<uint32_t>(b) << 8)  |
           static_cast<uint32_t>(a);
}

inline void ResetSession() {
    State().initialized = false;
    State().dragging    = false;
}

inline void GetMapViewport(const ui::MenuShellMetrics& m, float& vx, float& vy, float& vw, float& vh) {
    vx = m.frameX;
    vy = m.contentY;
    vw = m.frameW;
    vh = m.contentH;
}

inline float PixelsPerMeter(float vw, float vh, float zoom) {
    // At zoom = 1.0, entire 6000m San Andreas fits nicely inside the viewport height/width
    const float basePx = std::min(vw, vh) / 6000.0f;
    return basePx * zoom;
}

inline void WorldToMapScreen(float wx, float wy, float vx, float vy, float vw, float vh,
                             float camX, float camY, float ppm, float& sx, float& sy)
{
    sx = vx + vw * 0.5f + (wx - camX) * ppm;
    sy = vy + vh * 0.5f - (wy - camY) * ppm;
}

inline void MapScreenToWorld(float sx, float sy, float vx, float vy, float vw, float vh,
                             float camX, float camY, float ppm, float& wx, float& wy)
{
    const float inv = 1.0f / std::max(0.0001f, ppm);
    wx = camX + (sx - (vx + vw * 0.5f)) * inv;
    wy = camY - (sy - (vy + vh * 0.5f)) * inv;
}

inline void EnsureCenteredOnPlayer() {
    auto& st = State();
    if (st.initialized) return;
    if (const sa::CPed* ped = sa::FindPlayerPed(0); sa::IsPedValid(ped)) {
        const sa::CVector p = ped->GetPosition();
        st.camX = std::clamp(p.x, -3000.0f, 3000.0f);
        st.camY = std::clamp(p.y, -3000.0f, 3000.0f);
    } else {
        st.camX = 0.0f;
        st.camY = 0.0f;
    }
    st.zoom        = 2.8f;
    st.dragging    = false;
    st.initialized = true;
    sa_map::GetRoadGraph().EnsureLoaded();
}

inline void ProcessInput(const ui::MenuShellMetrics& m, float mx, float my,
                         bool lmbDown, bool justRmb, bool wheelUp, bool wheelDown)
{
    EnsureCenteredOnPlayer();
    auto& st = State();

    float vx = 0, vy = 0, vw = 0, vh = 0;
    GetMapViewport(m, vx, vy, vw, vh);
    if (vw < 64.0f || vh < 64.0f) return;

    const bool insideMap = (mx >= vx && mx <= vx + vw && my >= vy && my <= vy + vh);
    const uint32_t nowMs = GetTickCount();
    const float dt = (st.lastTickMs > 0)
        ? std::clamp(static_cast<float>(nowMs - st.lastTickMs) * 0.001f, 0.001f, 0.06f)
        : 0.016f;
    st.lastTickMs = nowMs;

    float ppm = PixelsPerMeter(vw, vh, st.zoom);

    // 1. Mouse-wheel zoom anchored cleanly under cursor
    if (insideMap && (wheelUp || wheelDown)) {
        float curWx = 0.0f, curWy = 0.0f;
        MapScreenToWorld(mx, my, vx, vy, vw, vh, st.camX, st.camY, ppm, curWx, curWy);
        const float factor = wheelUp ? 1.24f : (1.0f / 1.24f);
        st.zoom = std::clamp(st.zoom * factor, 0.85f, 16.0f);
        ppm = PixelsPerMeter(vw, vh, st.zoom);
        // Keep cursor anchored to the exact same world coordinate
        st.camX = std::clamp(curWx - (mx - (vx + vw * 0.5f)) / ppm, -3000.0f, 3000.0f);
        st.camY = std::clamp(curWy + (my - (vy + vh * 0.5f)) / ppm, -3000.0f, 3000.0f);
    }

    // 2. Keyboard zoom (+/-/PgUp/PgDn)
    const bool kZoomIn  = ((GetAsyncKeyState(VK_PRIOR) & 0x8000) != 0) || ((GetAsyncKeyState(VK_OEM_PLUS) & 0x8000) != 0) || ((GetAsyncKeyState(VK_ADD) & 0x8000) != 0);
    const bool kZoomOut = ((GetAsyncKeyState(VK_NEXT)  & 0x8000) != 0) || ((GetAsyncKeyState(VK_OEM_MINUS) & 0x8000) != 0) || ((GetAsyncKeyState(VK_SUBTRACT) & 0x8000) != 0);
    if (kZoomIn)  st.zoom = std::clamp(st.zoom * std::pow(2.4f, dt), 0.85f, 16.0f);
    if (kZoomOut) st.zoom = std::clamp(st.zoom / std::pow(2.4f, dt), 0.85f, 16.0f);
    ppm = PixelsPerMeter(vw, vh, st.zoom);

    // 3. LMB Drag panning
    if (lmbDown && insideMap) {
        if (!st.dragging) {
            st.dragging   = true;
            st.dragLastMx = mx;
            st.dragLastMy = my;
        } else {
            const float dx = mx - st.dragLastMx;
            const float dy = my - st.dragLastMy;
            st.camX = std::clamp(st.camX - dx / ppm, -3000.0f, 3000.0f);
            st.camY = std::clamp(st.camY + dy / ppm, -3000.0f, 3000.0f);
            st.dragLastMx = mx;
            st.dragLastMy = my;
        }
    } else {
        st.dragging = false;
    }

    // 4. WASD / Arrow keyboard panning
    const float panSpeed = (900.0f / std::max(0.85f, st.zoom)) * dt;
    if ((GetAsyncKeyState('W') & 0x8000) || (GetAsyncKeyState(VK_UP) & 0x8000))    st.camY = std::clamp(st.camY + panSpeed, -3000.0f, 3000.0f);
    if ((GetAsyncKeyState('S') & 0x8000) || (GetAsyncKeyState(VK_DOWN) & 0x8000))  st.camY = std::clamp(st.camY - panSpeed, -3000.0f, 3000.0f);
    if ((GetAsyncKeyState('A') & 0x8000) || (GetAsyncKeyState(VK_LEFT) & 0x8000))  st.camX = std::clamp(st.camX - panSpeed, -3000.0f, 3000.0f);
    if ((GetAsyncKeyState('D') & 0x8000) || (GetAsyncKeyState(VK_RIGHT) & 0x8000)) st.camX = std::clamp(st.camX + panSpeed, -3000.0f, 3000.0f);

    // 5. Edge-triggered shortcuts: C = Center on CJ, L = Legend, RMB / T = Place/Clear Waypoint
    const bool downT = (GetAsyncKeyState('T') & 0x8000) != 0;
    const bool downC = (GetAsyncKeyState('C') & 0x8000) != 0;
    const bool downL = (GetAsyncKeyState('L') & 0x8000) != 0;
    const bool justT = downT && !st.prevT;
    const bool justC = downC && !st.prevC;
    const bool justL = downL && !st.prevL;
    st.prevT = downT;
    st.prevC = downC;
    st.prevL = downL;

    if (justC) {
        if (const sa::CPed* ped = sa::FindPlayerPed(0); sa::IsPedValid(ped)) {
            const sa::CVector p = ped->GetPosition();
            st.camX = std::clamp(p.x, -3000.0f, 3000.0f);
            st.camY = std::clamp(p.y, -3000.0f, 3000.0f);
            sa::PlayFrontendSound(sa::SFX_SCROLL);
        }
    }
    if (justL) {
        st.showLegend = !st.showLegend;
        sa::PlayFrontendSound(sa::SFX_SCROLL);
    }

    if ((justRmb || justT) && insideMap) {
        float wx = 0.0f, wy = 0.0f;
        MapScreenToWorld(mx, my, vx, vy, vw, vh, st.camX, st.camY, ppm, wx, wy);
        wx = std::clamp(wx, -2980.0f, 2980.0f);
        wy = std::clamp(wy, -2980.0f, 2980.0f);

        // If clicking near existing waypoint, toggle it OFF!
        bool clearedExisting = false;
        if (sa_map::HasPlayerWaypoint()) {
            const int32_t idx  = *reinterpret_cast<const int32_t*>(0x00BA6774);
            const int     slot = idx & 0xFFFF;
            const uint8_t* t   = sa::radar::GetTraceTable() + static_cast<size_t>(slot) * sa::radar::RADAR_TRACE_STRIDE;
            const float wpX    = *reinterpret_cast<const float*>(t + 0x08);
            const float wpY    = *reinterpret_cast<const float*>(t + 0x0C);
            float wpSx = 0.0f, wpSy = 0.0f;
            WorldToMapScreen(wpX, wpY, vx, vy, vw, vh, st.camX, st.camY, ppm, wpSx, wpSy);
            if (std::hypot(mx - wpSx, my - wpSy) <= 20.0f) {
                sa_map::ClearPlayerWaypoint();
                sa::PlayFrontendSound(sa::SFX_BACK);
                clearedExisting = true;
            }
        }
        if (!clearedExisting) {
            sa_map::SetPlayerWaypoint(wx, wy);
            if (const sa::CPed* ped = sa::FindPlayerPed(0); sa::IsPedValid(ped)) {
                sa_map::GetGps().Update(ped);
            }
            sa::PlayFrontendSound(sa::SFX_SELECT);
        }
    }
}

inline void RenderMap(const ui::MenuShellMetrics& m, float mx, float my) {
    EnsureCenteredOnPlayer();
    auto* api = modbus::GetImGui();
    if (!api || !api->drawLine || !api->drawTriangle) return;

    const auto& st = State();
    const auto& th = ui::Theme();

    float vx = 0, vy = 0, vw = 0, vh = 0;
    GetMapViewport(m, vx, vy, vw, vh);
    if (vw < 64.0f || vh < 64.0f) return;

    const float ppm = PixelsPerMeter(vw, vh, st.zoom);

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::FrontendMenu));

    // 1. Sleek Theme-Harmonized Map Container Frame
    ui::prim::Panel(vx, vy, vw, vh,
                    {14, 20, 29, 244},
                    th.showBorders ? th.borderSubtle : sa::CRGBA{0, 0, 0, 0});

    api->pushClipRect(vx + 2.0f, vy + 2.0f, vw - 4.0f, vh - 4.0f);

    // 2. Subtle 1000m Tactical Coordinate Grid
    const uint32_t colGrid = PackRgba(44, 58, 76, 68);
    for (int g = -3000; g <= 3000; g += 1000) {
        float sx0, sy0, sx1, sy1;
        WorldToMapScreen(static_cast<float>(g), -3000.0f, vx, vy, vw, vh, st.camX, st.camY, ppm, sx0, sy0);
        WorldToMapScreen(static_cast<float>(g),  3000.0f, vx, vy, vw, vh, st.camX, st.camY, ppm, sx1, sy1);
        if (sx0 >= vx - 2.0f && sx0 <= vx + vw + 2.0f) {
            api->drawLine(sx0, std::max(vy, sy1), sx1, std::min(vy + vh, sy0), 1.0f, colGrid);
        }
        WorldToMapScreen(-3000.0f, static_cast<float>(g), vx, vy, vw, vh, st.camX, st.camY, ppm, sx0, sy0);
        WorldToMapScreen( 3000.0f, static_cast<float>(g), vx, vy, vw, vh, st.camX, st.camY, ppm, sx1, sy1);
        if (sy0 >= vy - 2.0f && sy0 <= vy + vh + 2.0f) {
            api->drawLine(std::max(vx, sx0), sy0, std::min(vx + vw, sx1), sy1, 1.0f, colGrid);
        }
    }

    // Compute visible world AABB for fast culling
    float minWx = 0, maxWy = 0, maxWx = 0, minWy = 0;
    MapScreenToWorld(vx - 24.0f,      vy - 24.0f,      vx, vy, vw, vh, st.camX, st.camY, ppm, minWx, maxWy);
    MapScreenToWorld(vx + vw + 24.0f, vy + vh + 24.0f, vx, vy, vw, vh, st.camX, st.camY, ppm, maxWx, minWy);

    // 3. Streamed Nearby Buildings (shown when zoomed in >= 3.2x near CJ!)
    if (st.zoom >= 3.2f) {
        const auto& bldgs = sa_map::GetBuildings().buildings;
        const uint32_t colBldgFill   = PackRgba(40, 49, 62, 200);
        const uint32_t colBldgStroke = PackRgba(68, 82, 102, 165);
        for (const auto& b : bldgs) {
            if (b.cx + b.radius < minWx || b.cx - b.radius > maxWx ||
                b.cy + b.radius < minWy || b.cy - b.radius > maxWy) continue;
            float sx[4], sy[4];
            for (int c = 0; c < 4; ++c) {
                WorldToMapScreen(b.x[c], b.y[c], vx, vy, vw, vh, st.camX, st.camY, ppm, sx[c], sy[c]);
            }
            api->drawTriangle(sx[0], sy[0], sx[1], sy[1], sx[2], sy[2], colBldgFill);
            api->drawTriangle(sx[0], sy[0], sx[2], sy[2], sx[3], sy[3], colBldgFill);
            api->drawLine(sx[0], sy[0], sx[1], sy[1], 1.0f, colBldgStroke);
            api->drawLine(sx[1], sy[1], sx[2], sy[2], 1.0f, colBldgStroke);
            api->drawLine(sx[2], sy[2], sx[3], sy[3], 1.0f, colBldgStroke);
            api->drawLine(sx[3], sy[3], sx[0], sy[0], 1.0f, colBldgStroke);
        }
    }

    // 4. Full San Andreas Procedural Vector Road Network (ALL roads at ALL zooms, Z-height sorted!)
    auto& graph = sa_map::GetRoadGraph();
    graph.EnsureLoaded();
    if (graph.loaded) {
        const int minAx = std::clamp(static_cast<int>(std::floor((minWx + 3000.0f) / 750.0f)), 0, 7);
        const int maxAx = std::clamp(static_cast<int>(std::floor((maxWx + 3000.0f) / 750.0f)), 0, 7);
        const int minAy = std::clamp(static_cast<int>(std::floor((minWy + 3000.0f) / 750.0f)), 0, 7);
        const int maxAy = std::clamp(static_cast<int>(std::floor((maxWy + 3000.0f) / 750.0f)), 0, 7);

        static std::vector<const sa_map::RoadSegment*> visSegs;
        visSegs.clear();
        visSegs.reserve(4096);
        for (int ay = minAy; ay <= maxAy; ++ay) {
            for (int ax = minAx; ax <= maxAx; ++ax) {
                const auto& segs = graph.areaSegments[static_cast<size_t>(ay * 8 + ax)];
                for (const auto& s : segs) {
                    if (std::max(s.x0, s.x1) < minWx || std::min(s.x0, s.x1) > maxWx ||
                        std::max(s.y0, s.y1) < minWy || std::min(s.y0, s.y1) > maxWy) continue;
                    visSegs.push_back(&s);
                }
            }
        }
        // Sort by Z height ascending so bridges & overpasses ALWAYS draw cleanly ON TOP of lower roads!
        std::sort(visSegs.begin(), visSegs.end(), [](const sa_map::RoadSegment* a, const sa_map::RoadSegment* b) {
            return a->avgZ < b->avgZ;
        });

        const bool drawCasing  = (st.zoom >= 1.90f);
        const uint32_t colCase = PackRgba(10, 14, 20, 220);
        const uint32_t colHwy  = PackRgba(162, 176, 198, 242);
        const uint32_t colMain = PackRgba(114, 128, 148, 226);
        const uint32_t colStr  = PackRgba(80, 92, 112, 198);

        for (const auto* s : visSegs) {
            const bool isHwy  = (s->isHighway != 0u || s->width >= 10u);
            const bool isMain = (!isHwy && s->width >= 6u);

            float x0, y0, x1, y1;
            WorldToMapScreen(s->x0, s->y0, vx, vy, vw, vh, st.camX, st.camY, ppm, x0, y0);
            WorldToMapScreen(s->x1, s->y1, vx, vy, vw, vh, st.camX, st.camY, ppm, x1, y1);

            const float baseW = isHwy ? 2.4f : (isMain ? 1.65f : 1.05f);
            const float wPx   = std::clamp(baseW * std::sqrt(st.zoom * 0.55f), 0.9f, 6.2f);
            const uint32_t col = isHwy ? colHwy : (isMain ? colMain : colStr);
            if (drawCasing) {
                api->drawLine(x0, y0, x1, y1, wPx + 1.6f, colCase);
            }
            api->drawLine(x0, y0, x1, y1, wPx, col);
        }
    }

    // 5. Subtle San Andreas Region / City Labels (fade smoothly as you zoom deep in)
    if (st.zoom < 4.5f) {
        struct RegionLabel { float x, y; const char* name; };
        constexpr RegionLabel kRegions[] = {
            { 1520.0f, -1620.0f, "LOS SANTOS"},
            {-2080.0f,   280.0f, "SAN FIERRO"},
            { 1960.0f,  1580.0f, "LAS VENTURAS"},
            {  520.0f,  -220.0f, "RED COUNTY"},
            { -220.0f,  1620.0f, "BONE COUNTY"},
            {-1480.0f,  2120.0f, "TIERRA ROBADA"},
            { -620.0f, -1580.0f, "FLINT COUNTY"},
            {-2050.0f, -2120.0f, "WHETSTONE"}
        };
        const float alphaF = std::clamp(1.0f - (st.zoom - 1.8f) / 2.7f, 0.0f, 0.72f);
        const uint8_t a    = static_cast<uint8_t>(alphaF * 255.0f);
        if (a > 12u) {
            const float fontPx = std::clamp(18.0f + st.zoom * 1.8f, 18.0f, 25.0f);
            for (const auto& r : kRegions) {
                float sx, sy;
                WorldToMapScreen(r.x, r.y, vx, vy, vw, vh, st.camX, st.camY, ppm, sx, sy);
                if (sx < vx - 100.0f || sx > vx + vw + 100.0f || sy < vy - 28.0f || sy > vy + vh + 28.0f) continue;
                api->drawText(sx, sy, 280.0f, r.name,
                              static_cast<uint8_t>(modbus::FontRole::Bold), fontPx, 0,
                              PackRgba(188, 204, 226, a), true);
            }
        }
    }

    // 6. Glowing A* Road GPS Route Line
    const sa::CPed* playerPed = sa::FindPlayerPed(0);
    auto& gps = sa_map::GetGps();
    if (sa::IsPedValid(playerPed)) {
        gps.Update(playerPed);
    }
    if (gps.active && gps.path.size() >= 2) {
        const uint32_t glowCol = (gps.routeColor & 0xFFFFFF00u) | 0x64u;
        const uint32_t coreCol = gps.routeColor;
        for (size_t i = 1; i < gps.path.size(); ++i) {
            float x0, y0, x1, y1;
            WorldToMapScreen(gps.path[i - 1].x, gps.path[i - 1].y, vx, vy, vw, vh, st.camX, st.camY, ppm, x0, y0);
            WorldToMapScreen(gps.path[i].x, gps.path[i].y, vx, vy, vw, vh, st.camX, st.camY, ppm, x1, y1);
            api->drawLine(x0, y0, x1, y1, 6.8f, glowCol);
            api->drawLine(x0, y0, x1, y1, 3.0f, coreCol);
        }
    }

    // 7. All Active Vanilla CRadar::ms_RadarTrace Blips + Personal Vehicle + Interactive Hover Tooltip
    const auto* bus = modbus::GetBus();
    const sa::CVector playerPos = sa::IsPedValid(playerPed) ? playerPed->GetPosition() : sa::CVector{0, 0, 0};
    std::string hoveredName;
    float hoveredDist = 0.0f;
    float hoveredSx   = 0.0f;
    float hoveredSy   = 0.0f;
    float bestHoverD  = 20.0f;

    auto drawMapBadge = [&](float sx, float sy, const sa_map::BlipVisual& vis, float r) {
        api->drawDisc(sx, sy, r + 1.5f, 18, PackRgba(6, 8, 12, 242));
        api->drawDisc(sx, sy, r, 18, vis.bgRgba);
        if (vis.icon != modbus::VectorIcon::None && api->drawVectorIcon) {
            api->drawVectorIcon(static_cast<uint8_t>(vis.icon), sx, sy, r * 1.42f, vis.fgRgba);
        } else if (vis.glyph && vis.glyph[0]) {
            const float fPx = (std::strlen(vis.glyph) >= 2) ? (r * 1.04f) : (r * 1.28f);
            api->drawText(sx, sy - fPx * 0.54f, r * 2.5f, vis.glyph,
                          static_cast<uint8_t>(modbus::FontRole::Bold), fPx, 0, vis.fgRgba, false);
        }
    };

    // 7a0. Live 100% Collectibles (Tags, Oysters, Horseshoes, Snapshots, Stunt Jumps) & Police Bribes
    //      + Street Pickups (Health, Armor, Weapons) when zoomed in >= 2.2x!
    {
        auto& coll = sa_map::GetCollectibles();
        coll.Refresh();
        const float colR  = std::clamp(5.2f + st.zoom * 0.45f, 5.4f, 8.2f);
        const float utilR = std::clamp(4.8f + st.zoom * 0.40f, 5.0f, 7.4f);
        for (const auto& c : coll.items) {
            if (c.isIndoor) continue;
            if (c.isMinorUtil && st.zoom < 2.2f) continue;
            float sx, sy;
            WorldToMapScreen(c.x, c.y, vx, vy, vw, vh, st.camX, st.camY, ppm, sx, sy);
            if (sx < vx - 14.0f || sx > vx + vw + 14.0f || sy < vy - 14.0f || sy > vy + vh + 14.0f) continue;

            drawMapBadge(sx, sy, c.visual, c.isMinorUtil ? utilR : colR);

            const float hd = std::hypot(mx - sx, my - sy);
            if (hd < bestHoverD) {
                bestHoverD  = hd;
                hoveredName = ui::Loc(c.visual.nameRus, c.visual.nameEng);
                hoveredDist = std::hypot(c.x - playerPos.x, c.y - playerPos.y);
                hoveredSx   = sx;
                hoveredSy   = sy;
            }
        }
    }

    // 7a. Live CEntryExit Interior Entrances & Yellow Warp Markers (drawn underneath mission/main blips!)
    // Collect active sprite trace coords first so we never duplicate vanilla or More Radar Blips icons!
    const uint8_t* traceBase = sa::radar::GetTraceTable();
    struct TracePos { float x, y; };
    static std::vector<TracePos> activeSpriteTraces;
    activeSpriteTraces.clear();
    activeSpriteTraces.reserve(175);
    for (int i = 0; i < sa::radar::MAX_RADAR_TRACES; ++i) {
        const uint8_t* t = traceBase + static_cast<size_t>(i) * sa::radar::RADAR_TRACE_STRIDE;
        if (!sa_map::TraceIsInUse(t) || sa_map::TraceDisplay(t) < 2u || t[0x24] == 0u) continue;
        float bx = 0.0f, by = 0.0f, bz = 0.0f;
        if (sa_map::ResolveTraceWorldPos(t, bx, by, bz)) {
            activeSpriteTraces.push_back({bx, by});
        }
    }

    {
        auto& enex = sa_map::GetEntryExits();
        enex.Refresh();
        const float enexR = std::clamp(7.6f + st.zoom * 0.55f, 7.8f, 9.8f);
        const float warpR = std::clamp(6.8f + st.zoom * 0.45f, 7.0f, 8.8f);
        for (const auto& mk : enex.markers) {
            float sx, sy;
            WorldToMapScreen(mk.x, mk.y, vx, vy, vw, vh, st.camX, st.camY, ppm, sx, sy);
            if (sx < vx - 14.0f || sx > vx + vw + 14.0f || sy < vy - 14.0f || sy > vy + vh + 14.0f) continue;

            bool covered = false;
            for (const auto& tp : activeSpriteTraces) {
                const float dx = tp.x - mk.x;
                const float dy = tp.y - mk.y;
                if (dx * dx + dy * dy <= 324.0f) {
                    covered = true;
                    break;
                }
            }
            if (covered) continue;

            drawMapBadge(sx, sy, mk.visual, (mk.area == 0u) ? warpR : enexR);

            const float hd = std::hypot(mx - sx, my - sy);
            if (hd < bestHoverD) {
                bestHoverD  = hd;
                hoveredName = ui::Loc(mk.visual.nameRus, mk.visual.nameEng);
                hoveredDist = std::hypot(mk.x - playerPos.x, mk.y - playerPos.y);
                hoveredSx   = sx;
                hoveredSy   = sy;
            }
        }
    }

    // 7b. Active Vanilla & Modded CRadar::ms_RadarTrace Blips
    for (int i = 0; i < sa::radar::MAX_RADAR_TRACES; ++i) {
        const uint8_t* t = traceBase + static_cast<size_t>(i) * sa::radar::RADAR_TRACE_STRIDE;
        if (!sa_map::TraceIsInUse(t)) continue;
        if (sa_map::TraceDisplay(t) < 2u) continue; // Skip NEITHER (0) and MARKER_ONLY (1)

        const uint32_t rawCol = *reinterpret_cast<const uint32_t*>(t + 0x00);
        const int32_t  handle = *reinterpret_cast<const int32_t*>(t + 0x04);
        const uint8_t  sprite = t[0x24];
        const uint8_t  btype  = sa_map::TraceType(t);
        const bool     friendB= sa_map::TraceIsFriendly(t);
        if (bus && bus->hasPersonalVehicle && btype == 1u && handle == bus->personalVehHandle) {
            continue; // Rendered with dedicated Personal Vehicle Car icon below
        }

        float bx = 0.0f, by = 0.0f, bz = 0.0f;
        if (!sa_map::ResolveTraceWorldPos(t, bx, by, bz)) continue;

        float sx, sy;
        WorldToMapScreen(bx, by, vx, vy, vw, vh, st.camX, st.camY, ppm, sx, sy);
        if (sx < vx - 14.0f || sx > vx + vw + 14.0f || sy < vy - 14.0f || sy > vy + vh + 14.0f) continue;

        const auto vis = sa_map::GetBlipVisual(sprite, rawCol, friendB);
        const float r  = (sprite == 41u) ? 11.8f : ((sprite == 0u) ? 7.4f : 10.5f);
        drawMapBadge(sx, sy, vis, r);

        const float hd = std::hypot(mx - sx, my - sy);
        if (hd < bestHoverD) {
            bestHoverD  = hd;
            hoveredName = ui::Loc(vis.nameRus, vis.nameEng);
            hoveredDist = std::hypot(bx - playerPos.x, by - playerPos.y);
            hoveredSx   = sx;
            hoveredSy   = sy;
        }
    }

    // 7b. Personal Vehicle Marker on Global Map
    if (bus && bus->hasPersonalVehicle) {
        float sx, sy;
        WorldToMapScreen(bus->personalVehX, bus->personalVehY, vx, vy, vw, vh, st.camX, st.camY, ppm, sx, sy);
        if (sx >= vx - 14.0f && sx <= vx + vw + 14.0f && sy >= vy - 14.0f && sy <= vy + vh + 14.0f) {
            sa_map::BlipVisual pvVis{modbus::VectorIcon::Car, "", "Личный транспорт", "Personal Vehicle",
                                     PackRgba(52, 168, 245, 252), PackRgba(252, 252, 255, 255), true};
            drawMapBadge(sx, sy, pvVis, 11.5f);
            const float hd = std::hypot(mx - sx, my - sy);
            if (hd < bestHoverD) {
                bestHoverD  = hd;
                hoveredName = ui::Loc(pvVis.nameRus, pvVis.nameEng);
                hoveredDist = std::hypot(bus->personalVehX - playerPos.x, bus->personalVehY - playerPos.y);
                hoveredSx   = sx;
                hoveredSy   = sy;
            }
        }
    }

    // 8. CJ's Live Position & Directional Arrow
    if (sa::IsPedValid(playerPed)) {
        float px, py;
        WorldToMapScreen(playerPos.x, playerPos.y, vx, vy, vw, vh, st.camX, st.camY, ppm, px, py);
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(GetTickCount()) * 0.006f);
        api->drawDisc(px, py, 10.5f + pulse * 4.5f, 24, ui::prim::PackRgba(ui::WithAlpha(th.accentStrip, 0.25f)));

        const sa::CVector fwd = playerPed->GetForward();
        const float fLen = std::hypot(fwd.x, fwd.y);
        const float dx = (fLen > 0.001f) ? (fwd.x / fLen) : 0.0f;
        const float dy = (fLen > 0.001f) ? (-fwd.y / fLen) : -1.0f;
        const float rx = -dy;
        const float ry =  dx;
        const float sz = 8.4f;

        const float tipX  = px + dx * sz;
        const float tipY  = py + dy * sz;
        const float leftX = px - dx * (sz * 0.65f) + rx * (sz * 0.64f);
        const float leftY = py - dy * (sz * 0.65f) + ry * (sz * 0.64f);
        const float rgtX  = px - dx * (sz * 0.65f) - rx * (sz * 0.64f);
        const float rgtY  = py - dy * (sz * 0.65f) - ry * (sz * 0.64f);

        api->drawTriangle(tipX + dx * 1.6f, tipY + dy * 1.6f,
                          leftX - dx * 1.2f + rx * 1.4f, leftY - dy * 1.2f + ry * 1.4f,
                          rgtX  - dx * 1.2f - rx * 1.4f, rgtY  - dy * 1.2f - ry * 1.4f,
                          PackRgba(6, 8, 12, 245));
        api->drawTriangle(tipX, tipY, leftX, leftY, rgtX, rgtY, PackRgba(252, 252, 255, 255));
    }

    // 9. Top-Left Map Status Pill (Zoom + Active GPS Distance)
    {
        const auto* bus   = modbus::GetBus();
        const bool useMph = (!bus || bus->useMph);
        char statusBuf[96];
        if (gps.active && gps.remainingDist > 5.0f) {
            if (useMph) {
                const float mi = gps.remainingDist / 1609.34f;
                if (mi >= 0.25f) std::snprintf(statusBuf, sizeof(statusBuf), "GPS: %.1f mi   %.1fx", mi, st.zoom);
                else             std::snprintf(statusBuf, sizeof(statusBuf), "GPS: %d yd   %.1fx", static_cast<int>(gps.remainingDist * 1.0936f), st.zoom);
            } else {
                if (gps.remainingDist >= 1000.0f) std::snprintf(statusBuf, sizeof(statusBuf), "GPS: %.1f km   %.1fx", gps.remainingDist / 1000.0f, st.zoom);
                else                              std::snprintf(statusBuf, sizeof(statusBuf), "GPS: %d m   %.1fx", static_cast<int>(gps.remainingDist), st.zoom);
            }
        } else {
            std::snprintf(statusBuf, sizeof(statusBuf), "%s   %.1fx",
                          ui::Loc("САН-АНДРЕАС", "SAN ANDREAS").c_str(), st.zoom);
        }
        const float pw = std::max(168.0f, api->measureTextWidth(statusBuf, static_cast<uint8_t>(modbus::FontRole::Bold), 16.5f) + 28.0f);
        ui::prim::Panel(vx + 14.0f, vy + 14.0f, pw, 36.0f,
                        ui::WithAlpha(th.bgHeader, 0.94f),
                        th.showBorders ? th.borderSubtle : sa::CRGBA{0, 0, 0, 0});
        api->drawText(vx + 28.0f, vy + 22.0f, pw - 20.0f, statusBuf,
                      static_cast<uint8_t>(modbus::FontRole::Bold), 16.5f, 1,
                      gps.active ? gps.routeColor : ui::prim::PackRgba(th.textSelected), false);
    }

    // 10. Toggleable Compact Right-Side Legend Panel (Key L)
    if (st.showLegend && vw >= 520.0f) {
        const float lw = 276.0f;
        const float lh = 364.0f;
        const float lx = vx + vw - lw - 14.0f;
        const float ly = vy + 14.0f;
        ui::prim::Panel(lx, ly, lw, lh,
                        ui::WithAlpha(th.bgBody, 0.92f),
                        th.showBorders ? th.borderSubtle : sa::CRGBA{0, 0, 0, 0});
        api->drawText(lx + 14.0f, ly + 11.0f, lw - 28.0f,
                      ui::Loc("ЛЕГЕНДА", "LEGEND").c_str(),
                      static_cast<uint8_t>(modbus::FontRole::Bold), 16.5f, 1,
                      ui::prim::PackRgba(th.textTitle), false);
        ui::prim::Divider(lx + 12.0f, ly + 36.0f, lw - 24.0f, 1.0f, th.divider);

        struct LegendRow { uint8_t sprite; uint32_t rawCol; uint8_t special; }; // 0=sprite, 1=personalVeh, 2=interior, 3=warp
        constexpr LegendRow kLegend[] = {
            {41, 0, 0}, {0, 0xF2CE4EFFu, 0}, {0, 0, 1}, {15, 0, 0},
            {6, 0, 0}, {27, 0, 0}, {55, 0, 0}, {45, 0, 0}, {50, 0, 0},
            {0, 0, 2}, {0, 0, 3}
        };
        float rowY = ly + 46.0f;
        for (const auto& lr : kLegend) {
            sa_map::BlipVisual vis{};
            if (lr.special == 1u) {
                vis = {modbus::VectorIcon::Car, "", "Личный транспорт", "Personal Vehicle",
                       PackRgba(52, 168, 245, 252), PackRgba(252, 252, 255, 255), true};
            } else if (lr.special == 2u) {
                vis = {modbus::VectorIcon::DoorOpen, "", "Интерьер", "Interior",
                       PackRgba(78, 164, 178, 242), PackRgba(252, 252, 255, 255), false};
            } else if (lr.special == 3u) {
                vis = {modbus::VectorIcon::ArrowUpDown, "", "Желтый маркер", "Warp Marker",
                       PackRgba(238, 196, 48, 242), PackRgba(12, 14, 18, 255), false};
            } else {
                vis = sa_map::GetBlipVisual(lr.sprite, lr.rawCol);
            }
            api->drawDisc(lx + 26.0f, rowY + 10.0f, 9.5f, 18, vis.bgRgba);
            if (vis.icon != modbus::VectorIcon::None && api->drawVectorIcon) {
                api->drawVectorIcon(static_cast<uint8_t>(vis.icon), lx + 26.0f, rowY + 10.0f, 13.5f, vis.fgRgba);
            } else if (vis.glyph && vis.glyph[0]) {
                api->drawText(lx + 26.0f, rowY + 3.0f, 18.0f, vis.glyph,
                              static_cast<uint8_t>(modbus::FontRole::Bold), 11.0f, 0, vis.fgRgba, false);
            }
            api->drawText(lx + 44.0f, rowY + 1.5f, lw - 54.0f,
                          ui::Loc(vis.nameRus, vis.nameEng).c_str(),
                          static_cast<uint8_t>(modbus::FontRole::Regular), 15.5f, 1,
                          ui::prim::PackRgba(th.textNormal), false);
            rowY += 28.0f;
        }
    }

    // 11. Interactive Blip Hover Tooltip
    if (!hoveredName.empty()) {
        const auto* bus   = modbus::GetBus();
        const bool useMph = (!bus || bus->useMph);
        char tipBuf[128];
        if (useMph) {
            const float mi = hoveredDist / 1609.34f;
            if (mi >= 0.25f) std::snprintf(tipBuf, sizeof(tipBuf), "%s  -  %.1f mi", hoveredName.c_str(), mi);
            else             std::snprintf(tipBuf, sizeof(tipBuf), "%s  -  %d yd", hoveredName.c_str(), static_cast<int>(hoveredDist * 1.0936f));
        } else {
            if (hoveredDist >= 1000.0f) std::snprintf(tipBuf, sizeof(tipBuf), "%s  -  %.1f km", hoveredName.c_str(), hoveredDist / 1000.0f);
            else                        std::snprintf(tipBuf, sizeof(tipBuf), "%s  -  %d m", hoveredName.c_str(), static_cast<int>(hoveredDist));
        }
        const float tw = std::max(132.0f, api->measureTextWidth(tipBuf, static_cast<uint8_t>(modbus::FontRole::Bold), 16.0f) + 26.0f);
        const float tx = std::clamp(hoveredSx + 16.0f, vx + 8.0f, vx + vw - tw - 8.0f);
        const float ty = std::clamp(hoveredSy - 42.0f, vy + 8.0f, vy + vh - 42.0f);
        ui::prim::Panel(tx, ty, tw, 34.0f,
                        ui::WithAlpha(th.bgHeader, 0.96f),
                        th.showBorders ? th.accentStrip : sa::CRGBA{0, 0, 0, 0});
        api->drawText(tx + 13.0f, ty + 8.0f, tw - 20.0f, tipBuf,
                      static_cast<uint8_t>(modbus::FontRole::Bold), 16.0f, 1,
                      ui::prim::PackRgba(th.textSelected), false);
    }

    api->popClipRect();
}

} // namespace modern_menu::vector_map
