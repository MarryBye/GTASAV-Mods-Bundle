#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <windows.h>

#include "mod_bus.hpp"
#include "sa_sdk.hpp"
#include "sa_world_map.hpp"
#include "ui_kit.hpp"

namespace uikit_radar {

namespace detail {

constexpr int   kGridSize    = 72;     // 72x72 cells @ 1.0m = 72m x 72m live coverage around CJ
constexpr int   kHalfGrid    = kGridSize / 2;
constexpr float kCellMeters  = 1.0f;
constexpr float kIndoorRange = 16.0f;  // 2x enlarged indoor blueprint zoom (16m radius = 32m across!)

enum CellKind : uint8_t {
    CELL_UNKNOWN  = 0,
    CELL_VOID     = 1,
    CELL_WALKABLE = 2,
    CELL_STAIRS   = 3,
    CELL_WALL     = 4
};

struct GridCell {
    uint8_t kind      = CELL_UNKNOWN;
    uint8_t wallMask  = 0; // bit 0 = thin wall on East (+X) edge, bit 1 = thin wall on North (+Y) edge
    uint8_t connected = 0; // 1 = reachable via BFS from CJ's current interior room
    int8_t  relZ10    = 0; // quantized (hitZ - activeFloorZ) * 10
};

struct SpiralCell {
    int8_t dx;
    int8_t dy;
};

inline const std::vector<SpiralCell>& GetSpiralOrder() {
    static std::vector<SpiralCell> order;
    if (!order.empty()) return order;
    order.reserve(kGridSize * kGridSize);
    for (int dy = -kHalfGrid; dy < kHalfGrid; ++dy) {
        for (int dx = -kHalfGrid; dx < kHalfGrid; ++dx) {
            order.push_back({static_cast<int8_t>(dx), static_cast<int8_t>(dy)});
        }
    }
    std::sort(order.begin(), order.end(), [](const SpiralCell& a, const SpiralCell& b) {
        int da = int(a.dx) * int(a.dx) + int(a.dy) * int(a.dy);
        int db = int(b.dx) * int(b.dx) + int(b.dy) * int(b.dy);
        return da < db;
    });
    return order;
}

inline uint32_t PackRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (static_cast<uint32_t>(r) << 24) |
           (static_cast<uint32_t>(g) << 16) |
           (static_cast<uint32_t>(b) << 8)  |
           static_cast<uint32_t>(a);
}

// Verified CRadar globals (0x00583530):
//   0x00BAA248 = vec2DRadarOrigin.x, 0x00BAA24C = vec2DRadarOrigin.y
//   0x00BA8314 = m_radarRange, 0x00BA8308 = cachedCos, 0x00BA830C = cachedSin
inline void WorldToRadarNormalized(float worldX, float worldY,
                                   float originX, float originY,
                                   float range, float cCos, float cSin,
                                   float& outRx, float& outRy)
{
    const float invR = 1.0f / std::max(8.0f, range);
    const float dx   = (worldX - originX) * invR;
    const float dy   = (worldY - originY) * invR;
    outRx =  dx * cCos + dy * cSin;
    outRy = -dx * cSin + dy * cCos;
}

inline void RadarNormToScreen(float rx, float ry,
                              float rl, float rt, float rr, float rb,
                              float& outSx, float& outSy)
{
    const float cx = (rl + rr) * 0.5f;
    const float cy = (rt + rb) * 0.5f;
    const float hw = (rr - rl) * 0.5f;
    const float hh = (rb - rt) * 0.5f;
    outSx = cx + rx * hw;
    outSy = cy - ry * hh;
}

// Clamps normalized radar coords (rx, ry) cleanly onto the radar rim (circle or square)
inline bool ClampRadarNormToEdge(float& rx, float& ry, bool isCircle, float marginFrac = 0.94f) {
    if (isCircle) {
        const float len = std::hypot(rx, ry);
        if (len > marginFrac && len > 0.0001f) {
            rx = (rx / len) * marginFrac;
            ry = (ry / len) * marginFrac;
            return true;
        }
        return false;
    }
    const float m = std::max(std::fabs(rx), std::fabs(ry));
    if (m > marginFrac && m > 0.0001f) {
        rx = (rx / m) * marginFrac;
        ry = (ry / m) * marginFrac;
        return true;
    }
    return false;
}

// ============================================================================
// Procedural Interior Floorplan Scanner (Multi-Floor Aware, 2x Enlarged Zoom)
// ============================================================================
struct InteriorScanner {
    int32_t  cachedArea      = 0;
    int      originGx        = 0;
    int      originGy        = 0;
    float    entryFloorZ     = 0.0f;
    float    activeFloorZ    = 0.0f;
    int      floorIndex      = 0;
    bool     sawMultiFloor   = false;
    uint32_t floorChangeMs   = 0;
    size_t   scanCursor      = 0;
    int      lastPlayerCellX = -9999;
    int      lastPlayerCellY = -9999;
    int      bfsTickCounter  = 0;
    int      connectedCount  = 0;
    uint32_t lastRetryMs     = 0;
    bool     hasValidMap     = false;

    std::array<GridCell, kGridSize * kGridSize> cells{};

    void ResetAll() {
        cachedArea      = 0;
        hasValidMap     = false;
        sawMultiFloor   = false;
        floorIndex      = 0;
        floorChangeMs   = 0;
        scanCursor      = 0;
        lastPlayerCellX = -9999;
        lastPlayerCellY = -9999;
        bfsTickCounter  = 0;
        connectedCount  = 0;
        lastRetryMs     = 0;
        cells.fill(GridCell{});
    }

    void ClearGridAt(float wx, float wy, float floorZ) {
        originGx        = static_cast<int>(std::floor(wx / kCellMeters));
        originGy        = static_cast<int>(std::floor(wy / kCellMeters));
        activeFloorZ    = floorZ;
        scanCursor      = 0;
        lastPlayerCellX = -9999;
        lastPlayerCellY = -9999;
        bfsTickCounter  = 0;
        connectedCount  = 0;
        cells.fill(GridCell{});
        hasValidMap     = true;
    }

    inline int IndexOf(int gx, int gy) const { return gy * kGridSize + gx; }
    inline bool InBounds(int gx, int gy) const { return gx >= 0 && gx < kGridSize && gy >= 0 && gy < kGridSize; }

    inline void CellCenterWorld(int gx, int gy, float& wx, float& wy) const {
        wx = (static_cast<float>(originGx + (gx - kHalfGrid)) + 0.5f) * kCellMeters;
        wy = (static_cast<float>(originGy + (gy - kHalfGrid)) + 0.5f) * kCellMeters;
    }

    void ProbeSingleCell(int gx, int gy) {
        if (!InBounds(gx, gy)) return;
        GridCell& c = cells[static_cast<size_t>(IndexOf(gx, gy))];
        if (c.kind != CELL_UNKNOWN) return;

        float wx = 0.0f, wy = 0.0f;
        CellCenterWorld(gx, gy, wx, wy);

        sa::CColPoint cp{};
        sa::CEntity*  hitEnt = nullptr;

        sa::CVector topPos{wx, wy, activeFloorZ + 1.35f};
        sa::CVector botPos{wx, wy, activeFloorZ - 1.75f};
        if (!sa::ProcessLineOfSight(topPos, botPos, cp, hitEnt,
                                    true, false, false, true, false, false, false, false))
        {
            c.kind = CELL_VOID;
            return;
        }

        const float hitZ = cp.m_vecPoint.z;
        const float dz   = hitZ - activeFloorZ;
        c.relZ10 = static_cast<int8_t>(std::clamp(static_cast<int>(std::round(dz * 10.0f)), -120, 120));

        sa::CColPoint headCp{};
        sa::CEntity*  headEnt = nullptr;
        sa::CVector headTop{wx, wy, hitZ + 1.65f};
        sa::CVector headBot{wx, wy, hitZ + 0.32f};
        if (sa::ProcessLineOfSight(headTop, headBot, headCp, headEnt,
                                   true, false, false, true, false, false, false, false) &&
            headCp.m_vecPoint.z > hitZ + 0.42f && headCp.m_vecPoint.z < hitZ + 1.55f)
        {
            c.kind = CELL_WALL;
            return;
        }

        if (std::fabs(dz) > 0.36f && std::fabs(dz) <= 1.65f) {
            c.kind = CELL_STAIRS;
        } else if (std::fabs(dz) <= 0.42f) {
            c.kind = CELL_WALKABLE;
        } else {
            c.kind = CELL_VOID;
            return;
        }

        const float probeZ = hitZ + 1.08f;
        sa::CVector pSelf{wx, wy, probeZ};
        sa::CVector pEast{wx + kCellMeters, wy, probeZ};
        sa::CVector pNorth{wx, wy + kCellMeters, probeZ};
        sa::CColPoint wcp{};
        sa::CEntity*  went = nullptr;
        if (sa::ProcessLineOfSight(pSelf, pEast, wcp, went,
                                   true, false, false, true, false, false, false, false))
        {
            c.wallMask |= 0x01u;
        }
        if (sa::ProcessLineOfSight(pSelf, pNorth, wcp, went,
                                   true, false, false, true, false, false, false, false))
        {
            c.wallMask |= 0x02u;
        }
    }

    void RunConnectivityBfs(int startGx, int startGy) {
        for (auto& c : cells) c.connected = 0;
        connectedCount = 0;
        if (!InBounds(startGx, startGy)) return;

        static std::vector<int> queue;
        queue.clear();
        queue.reserve(2048);

        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                int sx = startGx + dx;
                int sy = startGy + dy;
                if (!InBounds(sx, sy)) continue;
                auto& sc = cells[static_cast<size_t>(IndexOf(sx, sy))];
                if (sc.kind == CELL_WALKABLE || sc.kind == CELL_STAIRS) {
                    sc.connected = 1;
                    queue.push_back(IndexOf(sx, sy));
                }
            }
        }

        size_t head = 0;
        while (head < queue.size()) {
            const int idx = queue[head++];
            const int gx  = idx % kGridSize;
            const int gy  = idx / kGridSize;
            const GridCell& cur = cells[static_cast<size_t>(idx)];

            auto tryNeighbor = [&](int nx, int ny, bool blockedByWall) {
                if (blockedByWall || !InBounds(nx, ny)) return;
                const int nIdx = IndexOf(nx, ny);
                GridCell& nc = cells[static_cast<size_t>(nIdx)];
                if (nc.connected) return;
                if (nc.kind != CELL_WALKABLE && nc.kind != CELL_STAIRS) return;
                nc.connected = 1;
                queue.push_back(nIdx);
            };

            tryNeighbor(gx + 1, gy, (cur.wallMask & 0x01u) != 0);
            tryNeighbor(gx, gy + 1, (cur.wallMask & 0x02u) != 0);
            if (InBounds(gx - 1, gy)) {
                const GridCell& w = cells[static_cast<size_t>(IndexOf(gx - 1, gy))];
                tryNeighbor(gx - 1, gy, (w.wallMask & 0x01u) != 0);
            }
            if (InBounds(gx, gy - 1)) {
                const GridCell& s = cells[static_cast<size_t>(IndexOf(gx, gy - 1))];
                tryNeighbor(gx, gy - 1, (s.wallMask & 0x02u) != 0);
            }
        }
        connectedCount = static_cast<int>(queue.size());
    }

    void Update(const sa::CPed* ped) {
        const int32_t area = sa::GetActiveInterior();
        if (area == 0 || !sa::IsPedValid(ped)) {
            if (cachedArea != 0) ResetAll();
            return;
        }

        const sa::CVector pos = ped->GetPosition();
        const float footZ     = pos.z - 0.95f;
        const uint32_t nowMs  = GetTickCount();

        const float curOriginX   = static_cast<float>(originGx) * kCellMeters;
        const float curOriginY   = static_cast<float>(originGy) * kCellMeters;
        const float distFromGrid = std::hypot(pos.x - curOriginX, pos.y - curOriginY);

        if (area != cachedArea || !hasValidMap || distFromGrid > 24.0f) {
            cachedArea = area;
            ClearGridAt(pos.x, pos.y, footZ);
            lastRetryMs   = nowMs;
            floorChangeMs = 0;
        } else if (connectedCount < 4 && (nowMs - lastRetryMs) >= 260u) {
            // Interior collision may still be streaming on the first frame after entering a doorway -> auto-retry!
            ClearGridAt(pos.x, pos.y, footZ);
            lastRetryMs   = nowMs;
            floorChangeMs = 0;
        } else {
            if (std::fabs(footZ - activeFloorZ) > 2.25f) {
                if (floorChangeMs == 0) {
                    floorChangeMs = nowMs;
                } else if ((nowMs - floorChangeMs) >= 160u) {
                    ClearGridAt(pos.x, pos.y, footZ);
                    floorChangeMs = 0;
                }
            } else {
                floorChangeMs = 0;
            }
        }

        const int pGx = static_cast<int>(std::floor(pos.x / kCellMeters)) - originGx + kHalfGrid;
        const int pGy = static_cast<int>(std::floor(pos.y / kCellMeters)) - originGy + kHalfGrid;
        const auto& spiral = GetSpiralOrder();

        int probed = 0;
        constexpr int kBudgetPerFrame = 120;
        while (scanCursor < spiral.size() && probed < kBudgetPerFrame) {
            const auto& off = spiral[scanCursor++];
            const int gx = kHalfGrid + off.dx;
            const int gy = kHalfGrid + off.dy;
            if (InBounds(gx, gy) && cells[static_cast<size_t>(IndexOf(gx, gy))].kind == CELL_UNKNOWN) {
                ProbeSingleCell(gx, gy);
                ++probed;
            }
        }

        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                if (InBounds(pGx + dx, pGy + dy)) {
                    ProbeSingleCell(pGx + dx, pGy + dy);
                }
            }
        }

        const bool cellChanged = (pGx != lastPlayerCellX || pGy != lastPlayerCellY);
        if (cellChanged || (probed > 0 && (++bfsTickCounter % 4) == 0)) {
            lastPlayerCellX = pGx;
            lastPlayerCellY = pGy;
            RunConnectivityBfs(pGx, pGy);
        }
    }

    // Draws ONLY the clipped interior floorplan geometry (backdrop + floor + stairs + walls + floor badge)
    void RenderFloorplan(modbus::ImGuiApi* api, const sa::CPed* ped,
                         float rl, float rt, float rr, float rb,
                         bool isCircle, float cCos, float cSin) const
    {
        if (!hasValidMap || cachedArea == 0 || !sa::IsPedValid(ped)) return;
        const sa::CVector pos = ped->GetPosition();
        const float cx    = (rl + rr) * 0.5f;
        const float cy    = (rt + rb) * 0.5f;
        const float rad   = std::min(rr - rl, rb - rt) * 0.5f - 1.5f;
        const float radSq = rad * rad;
        const auto& th    = ui::Theme();

        auto projectWorld = [&](float wx, float wy, float& sx, float& sy) {
            float rx = 0.0f, ry = 0.0f;
            WorldToRadarNormalized(wx, wy, pos.x, pos.y, kIndoorRange, cCos, cSin, rx, ry);
            RadarNormToScreen(rx, ry, rl, rt, rr, rb, sx, sy);
        };

        auto insideRadar = [&](float sx, float sy) -> bool {
            if (isCircle) {
                float dx = sx - cx, dy = sy - cy;
                return (dx * dx + dy * dy) <= radSq;
            }
            return sx >= rl - 10.0f && sx <= rr + 10.0f && sy >= rt - 10.0f && sy <= rb + 10.0f;
        };

        const uint32_t colFloor  = PackRgba(48, 57, 70, 232);
        const uint32_t colStairs = PackRgba(82, 100, 124, 245);
        const uint32_t colWall   = ui::prim::PackRgba(ui::BlendColor(th.textSelected, {212, 226, 244, 255}, 0.5f, 242));

        // 1. Walkable floor & stair cells (2x larger at kIndoorRange = 16m!)
        for (int gy = 0; gy < kGridSize; ++gy) {
            for (int gx = 0; gx < kGridSize; ++gx) {
                const GridCell& c = cells[static_cast<size_t>(IndexOf(gx, gy))];
                if (!c.connected) continue;

                const float wx0 = static_cast<float>(originGx + (gx - kHalfGrid)) * kCellMeters;
                const float wy0 = static_cast<float>(originGy + (gy - kHalfGrid)) * kCellMeters;
                const float wx1 = wx0 + kCellMeters;
                const float wy1 = wy0 + kCellMeters;

                float x0, y0, x1, y1, x2, y2, x3, y3;
                projectWorld(wx0, wy0, x0, y0);
                if (!insideRadar(x0, y0)) continue;
                projectWorld(wx1, wy0, x1, y1);
                projectWorld(wx1, wy1, x2, y2);
                projectWorld(wx0, wy1, x3, y3);

                const uint32_t fill = (c.kind == CELL_STAIRS) ? colStairs : colFloor;
                api->drawTriangle(x0, y0, x1, y1, x2, y2, fill);
                api->drawTriangle(x0, y0, x2, y2, x3, y3, fill);
            }
        }

        // 2. Crisp architectural wall edges
        for (int gy = 0; gy < kGridSize; ++gy) {
            for (int gx = 0; gx < kGridSize; ++gx) {
                const GridCell& c = cells[static_cast<size_t>(IndexOf(gx, gy))];
                if (!c.connected) continue;

                const float wx0 = static_cast<float>(originGx + (gx - kHalfGrid)) * kCellMeters;
                const float wy0 = static_cast<float>(originGy + (gy - kHalfGrid)) * kCellMeters;
                const float wx1 = wx0 + kCellMeters;
                const float wy1 = wy0 + kCellMeters;

                auto drawEdge = [&](float ax, float ay, float bx, float by) {
                    float sx0, sy0, sx1, sy1;
                    projectWorld(ax, ay, sx0, sy0);
                    projectWorld(bx, by, sx1, sy1);
                    if (!insideRadar(sx0, sy0) && !insideRadar(sx1, sy1)) return;
                    api->drawLine(sx0, sy0, sx1, sy1, 1.85f, colWall);
                };

                const bool eastConn  = InBounds(gx + 1, gy) && cells[static_cast<size_t>(IndexOf(gx + 1, gy))].connected;
                const bool northConn = InBounds(gx, gy + 1) && cells[static_cast<size_t>(IndexOf(gx, gy + 1))].connected;
                const bool westConn  = InBounds(gx - 1, gy) && cells[static_cast<size_t>(IndexOf(gx - 1, gy))].connected;
                const bool southConn = InBounds(gx, gy - 1) && cells[static_cast<size_t>(IndexOf(gx, gy - 1))].connected;

                if (!eastConn || (c.wallMask & 0x01u))  drawEdge(wx1, wy0, wx1, wy1);
                if (!northConn || (c.wallMask & 0x02u)) drawEdge(wx0, wy1, wx1, wy1);
                if (!westConn)                          drawEdge(wx0, wy0, wx0, wy1);
                if (!southConn)                         drawEdge(wx0, wy0, wx1, wy0);
            }
        }
    }
};

inline InteriorScanner& Scanner() {
    static InteriorScanner s;
    return s;
}

// ============================================================================
// Dynamic Hostile (Red) & Police (Blue) Ped Detection (Includes Aggro'd Civilians!)
// ============================================================================
inline void* FindPedActiveTask(const sa::CPed* p, int taskType) {
    if (!p) return nullptr;
    uint8_t* intel = *reinterpret_cast<uint8_t* const*>(p->Raw() + 0x47C); // CPed::m_pIntelligence
    if (!intel) return nullptr;
    void* taskMgr = intel + 0x04; // CPedIntelligence::m_TaskMgr
    using FnFindActive = void*(__thiscall*)(void*, int);
    return reinterpret_cast<FnFindActive>(0x00681740)(taskMgr, taskType);
}

inline bool IsPedHostileToPlayer(const sa::CPed* p, const sa::CPed* playerPed) {
    if (!sa::IsPedValid(p) || p == playerPed || p->IsPlayerPedType()) return false;
    if (p->GetHealth() <= 0.0f) return false;

    const uint32_t ptype = p->GetPedType();
    if (ptype == sa::PEDTYPE_COP) return false; // Handled separately as Blue Police blip

    const void* targetedObj  = *reinterpret_cast<void* const*>(p->Raw() + 0x71C);
    const void* lastDamager  = *reinterpret_cast<void* const*>(p->Raw() + 0x764);
    const uint32_t pedState  = p->GetPedState(); // 16 = Attack/Shoot, 17 = Fight
    const bool inCombatState = (pedState == 16u || pedState == 17u);
    const bool hatesPlayer   = (p->GetHateMask() & 1u) != 0u;
    const bool respPlayer    = (p->GetRespectMask() & 1u) != 0u;
    const uint8_t createdBy  = p->GetCreatedBy(); // 2 = PED_MISSION

    // 1. Directly targeting CJ
    if (targetedObj == playerPed) return true;

    // 2. Active GTA SA combat / kill / melee fight tasks targeting CJ (catches punched civilians & angry drivers!)
    constexpr int kCombatTasks[] = {
        1000, // TASK_COMPLEX_KILL_PED_ON_FOOT
        1001, // TASK_KILL_PED_ON_FOOT_MELEE
        1002, // TASK_KILL_PED_ON_FOOT_ARMED
        1003, // TASK_COMPLEX_KILL_PED_ON_FOOT_KINDA_STAND_STILL
        1012, // TASK_COMPLEX_KILL_PED_GROUP_ON_FOOT
        1016  // TASK_SIMPLE_FIGHT
    };
    for (int tid : kCombatTasks) {
        void* task = FindPedActiveTask(p, tid);
        if (!task) continue;
        // CTaskComplexKillPedOnFoot / CTaskSimpleFight store m_pTargetPed at +0x0C
        const void* taskTarget = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(task) + 0x0C);
        if (taskTarget == playerPed) return true;
        if (lastDamager == playerPed || hatesPlayer) return true;
    }

    // 3. Actively fighting/shooting while hating CJ or retaliating against CJ
    if (inCombatState && (hatesPlayer || lastDamager == playerPed)) return true;

    // 4. Mission-spawned hostile NPC (hates player, not a friendly ally)
    if (createdBy == 2u && hatesPlayer && !respPlayer) return true;

    return false;
}

inline void DrawRadarBlipDot(modbus::ImGuiApi* api, float sx, float sy,
                             float dz, uint32_t fillRgba, bool pulseRing, uint32_t ringRgba,
                             float scale = 1.0f)
{
    const uint32_t outline = PackRgba(6, 8, 12, 238);
    if (pulseRing) {
        api->drawDisc(sx, sy, 6.2f * scale, 16, ringRgba);
    }
    if (dz > 2.8f) {
        const float r = 4.3f * scale;
        api->drawTriangle(sx, sy - r - 1.2f, sx - r - 1.1f, sy + r * 0.85f + 1.0f, sx + r + 1.1f, sy + r * 0.85f + 1.0f, outline);
        api->drawTriangle(sx, sy - r, sx - r, sy + r * 0.85f, sx + r, sy + r * 0.85f, fillRgba);
    } else if (dz < -2.8f) {
        const float r = 4.3f * scale;
        api->drawTriangle(sx, sy + r + 1.2f, sx - r - 1.1f, sy - r * 0.85f - 1.0f, sx + r + 1.1f, sy - r * 0.85f - 1.0f, outline);
        api->drawTriangle(sx, sy + r, sx - r, sy - r * 0.85f, sx + r, sy - r * 0.85f, fillRgba);
    } else {
        api->drawDisc(sx, sy, 4.4f * scale, 16, outline);
        api->drawDisc(sx, sy, 3.2f * scale, 16, fillRgba);
    }
}

inline void DrawRadarSpriteBadge(modbus::ImGuiApi* api, float sx, float sy,
                                 const sa_map::BlipVisual& vis, float radius = 7.4f)
{
    api->drawDisc(sx, sy, radius + 1.4f, 18, PackRgba(6, 8, 12, 242));
    api->drawDisc(sx, sy, radius, 18, vis.bgRgba);
    if (vis.icon != modbus::VectorIcon::None && api->drawVectorIcon) {
        api->drawVectorIcon(static_cast<uint8_t>(vis.icon), sx, sy, radius * 1.42f, vis.fgRgba);
    } else if (vis.glyph && vis.glyph[0]) {
        const float fontPx = (std::strlen(vis.glyph) >= 2) ? (radius * 1.08f) : (radius * 1.32f);
        api->drawText(sx, sy - fontPx * 0.54f, radius * 2.5f, vis.glyph,
                      static_cast<uint8_t>(modbus::FontRole::Bold), fontPx, 0, vis.fgRgba, false);
    }
}

// ============================================================================
// Procedural Outdoor Vector Map Layer (Streamed Buildings + Roads + A* GPS)
// ============================================================================
inline void RenderOutdoorVectorMap(modbus::ImGuiApi* api, const sa::CPed* playerPed,
                                   float rl, float rt, float rr, float rb, bool isCircle,
                                   float originX, float originY, float radarRange, float cCos, float cSin)
{
    const float cx    = (rl + rr) * 0.5f;
    const float cy    = (rt + rb) * 0.5f;
    const float rad   = std::min(rr - rl, rb - rt) * 0.5f - 1.0f;
    const float radSq = (rad + 14.0f) * (rad + 14.0f);

    auto projectWorld = [&](float wx, float wy, float& sx, float& sy) {
        float rx = 0.0f, ry = 0.0f;
        WorldToRadarNormalized(wx, wy, originX, originY, radarRange, cCos, cSin, rx, ry);
        RadarNormToScreen(rx, ry, rl, rt, rr, rb, sx, sy);
    };

    auto nearRadar = [&](float sx, float sy) -> bool {
        if (isCircle) {
            float dx = sx - cx, dy = sy - cy;
            return (dx * dx + dy * dy) <= radSq;
        }
        return sx >= rl - 18.0f && sx <= rr + 18.0f && sy >= rt - 18.0f && sy <= rb + 18.0f;
    };

    // 1. Streamed CBuilding footprints around player (wider 2.05x radius eliminates border pop-in!)
    auto& bldgCache = sa_map::GetBuildings();
    bldgCache.Update(originX, originY, radarRange * 2.05f);

    const uint32_t colBldgFill   = PackRgba(40, 48, 60, 218);
    const uint32_t colBldgStroke = PackRgba(68, 80, 98, 175);
    for (const auto& b : bldgCache.buildings) {
        float bcx = 0.0f, bcy = 0.0f;
        projectWorld(b.cx, b.cy, bcx, bcy);
        if (!nearRadar(bcx, bcy)) continue;

        float sx[4], sy[4];
        for (int c = 0; c < 4; ++c) {
            projectWorld(b.x[c], b.y[c], sx[c], sy[c]);
        }
        api->drawTriangle(sx[0], sy[0], sx[1], sy[1], sx[2], sy[2], colBldgFill);
        api->drawTriangle(sx[0], sy[0], sx[2], sy[2], sx[3], sy[3], colBldgFill);
        api->drawLine(sx[0], sy[0], sx[1], sy[1], 1.0f, colBldgStroke);
        api->drawLine(sx[1], sy[1], sx[2], sy[2], 1.0f, colBldgStroke);
        api->drawLine(sx[2], sy[2], sx[3], sy[3], 1.0f, colBldgStroke);
        api->drawLine(sx[3], sy[3], sx[0], sy[0], 1.0f, colBldgStroke);
    }

    // 2. Z-Height Sorted Vector Road Network (wider 2.15x cull + overpasses/bridges drawn ON TOP!)
    auto& roadGraph = sa_map::GetRoadGraph();
    roadGraph.EnsureLoaded();
    if (roadGraph.loaded) {
        const float cullR = radarRange * 2.15f;
        const int minAx = std::clamp(static_cast<int>(std::floor((originX - cullR + 3000.0f) / 750.0f)), 0, 7);
        const int maxAx = std::clamp(static_cast<int>(std::floor((originX + cullR + 3000.0f) / 750.0f)), 0, 7);
        const int minAy = std::clamp(static_cast<int>(std::floor((originY - cullR + 3000.0f) / 750.0f)), 0, 7);
        const int maxAy = std::clamp(static_cast<int>(std::floor((originY + cullR + 3000.0f) / 750.0f)), 0, 7);

        static std::vector<const sa_map::RoadSegment*> visSegs;
        visSegs.clear();
        visSegs.reserve(512);
        for (int ay = minAy; ay <= maxAy; ++ay) {
            for (int ax = minAx; ax <= maxAx; ++ax) {
                const auto& segs = roadGraph.areaSegments[static_cast<size_t>(ay * 8 + ax)];
                for (const auto& s : segs) {
                    const float midX = (s.x0 + s.x1) * 0.5f;
                    const float midY = (s.y0 + s.y1) * 0.5f;
                    if (std::fabs(midX - originX) > cullR || std::fabs(midY - originY) > cullR) continue;
                    visSegs.push_back(&s);
                }
            }
        }
        std::sort(visSegs.begin(), visSegs.end(), [](const sa_map::RoadSegment* a, const sa_map::RoadSegment* b) {
            return a->avgZ < b->avgZ;
        });

        const float pxPerMeter = ((rr - rl) * 0.5f) / std::max(45.0f, radarRange);
        const uint32_t colCase    = PackRgba(12, 16, 22, 225);
        const uint32_t colHighway = PackRgba(148, 160, 182, 245);
        const uint32_t colMain    = PackRgba(108, 120, 138, 235);
        const uint32_t colStreet  = PackRgba(78, 88, 104, 218);

        for (const auto* s : visSegs) {
            float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
            projectWorld(s->x0, s->y0, x0, y0);
            projectWorld(s->x1, s->y1, x1, y1);
            if (!nearRadar(x0, y0) && !nearRadar(x1, y1)) continue;

            const bool isHwy  = (s->isHighway != 0u || s->width >= 10u);
            const bool isMain = (!isHwy && s->width >= 6u);
            const float baseW = isHwy ? 5.2f : (isMain ? 3.6f : 2.3f);
            const float wPx   = std::clamp(baseW * std::clamp(pxPerMeter * 1.15f, 0.55f, 1.45f), 1.6f, 6.2f);
            const uint32_t col = isHwy ? colHighway : (isMain ? colMain : colStreet);

            api->drawLine(x0, y0, x1, y1, wPx + 1.8f, colCase);
            api->drawLine(x0, y0, x1, y1, wPx, col);
        }
    }

    // 3. Glowing A* Road GPS Route Line
    auto& gps = sa_map::GetGps();
    gps.Update(playerPed);
    if (gps.active && gps.path.size() >= 2) {
        const uint32_t glowCol = (gps.routeColor & 0xFFFFFF00u) | 0x58u;
        const uint32_t coreCol = gps.routeColor;
        for (size_t i = 1; i < gps.path.size(); ++i) {
            float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
            projectWorld(gps.path[i - 1].x, gps.path[i - 1].y, x0, y0);
            projectWorld(gps.path[i].x, gps.path[i].y, x1, y1);
            if (!nearRadar(x0, y0) && !nearRadar(x1, y1)) continue;
            api->drawLine(x0, y0, x1, y1, 6.4f, glowCol);
            api->drawLine(x0, y0, x1, y1, 3.0f, coreCol);
        }
    }
}

// ============================================================================
// Vanilla CRadar::ms_RadarTrace Blips + Dynamic Hostile/Police Blips
// ============================================================================
inline void RenderAllRadarBlips(modbus::ImGuiApi* api, const sa::CPed* playerPed,
                                float rl, float rt, float rr, float rb, bool isCircle,
                                bool drawVanillaBlips, bool drawDynamicBlips,
                                float originX, float originY, float radarRange, float cCos, float cSin)
{
    const int32_t activeInterior = sa::GetActiveInterior();
    const bool    indoors        = (activeInterior != 0);
    const sa::CVector playerPos  = playerPed->GetPosition();
    const float   cx             = (rl + rr) * 0.5f;
    const float   cy             = (rt + rb) * 0.5f;
    const float   rad            = std::min(rr - rl, rb - rt) * 0.5f - 4.0f;
    const float   radSq          = rad * rad;

    struct TraceSnap {
        int32_t  handle;
        float    x, y, z;
        uint32_t color;
        uint8_t  sprite;
        uint8_t  type;
        bool     shortRange;
        bool     friendly;
    };
    TraceSnap traces[sa::radar::MAX_RADAR_TRACES];
    int traceCount = 0;

    const uint8_t* traceBase = sa::radar::GetTraceTable();
    for (int i = 0; i < sa::radar::MAX_RADAR_TRACES; ++i) {
        const uint8_t* t = traceBase + static_cast<size_t>(i) * sa::radar::RADAR_TRACE_STRIDE;
        if (!sa_map::TraceIsInUse(t)) continue;
        const uint8_t disp = sa_map::TraceDisplay(t); // 0=neither, 1=marker-only, 2=blip-only, 3=both
        if (disp < 2u) continue;

        float tx = 0.0f, ty = 0.0f, tz = 0.0f;
        if (!sa_map::ResolveTraceWorldPos(t, tx, ty, tz)) continue;

        TraceSnap& ts = traces[traceCount++];
        ts.color      = *reinterpret_cast<const uint32_t*>(t + 0x00);
        ts.handle     = *reinterpret_cast<const int32_t*>(t + 0x04);
        ts.x          = tx;
        ts.y          = ty;
        ts.z          = tz;
        ts.sprite     = t[0x24];
        ts.shortRange = sa_map::TraceIsShortRange(t);
        ts.friendly   = sa_map::TraceIsFriendly(t);
        ts.type       = sa_map::TraceType(t);
    }

    auto insideRadar = [&](float sx, float sy) -> bool {
        if (isCircle) {
            float dx = sx - cx, dy = sy - cy;
            return (dx * dx + dy * dy) <= radSq;
        }
        return sx >= rl + 4.0f && sx <= rr - 4.0f && sy >= rt + 4.0f && sy <= rb - 4.0f;
    };

    // 0. Nearby World Weapon / Health / Armor Pickups (CPickups::aPickUps @ 0x009788C0, 620 x 0x20)
    if (drawVanillaBlips) {
        const uint8_t* pickupBase = reinterpret_cast<const uint8_t*>(0x009788C0);
        const float maxPickDist   = indoors ? (kIndoorRange * 1.1f) : std::min(115.0f, radarRange * 1.05f);
        const float maxPickDistSq = maxPickDist * maxPickDist;
        for (int i = 0; i < 620; ++i) {
            const uint8_t* pk = pickupBase + static_cast<size_t>(i) * 0x20u;
            const uint8_t ptype = pk[0x1C];
            const uint8_t pflag = pk[0x1D];
            const void*   pobj  = *reinterpret_cast<void* const*>(pk + 0x04);
            if (ptype == 0u || (pflag & 0x01u) != 0u || !pobj) continue;

            const int16_t model = *reinterpret_cast<const int16_t*>(pk + 0x18);
            const bool isWeapon = (model >= 321 && model <= 372);
            const bool isHealth = (model == 1240);
            const bool isArmor  = (model == 1242);
            if (!isWeapon && !isHealth && !isArmor) continue;

            const float px = static_cast<float>(*reinterpret_cast<const int16_t*>(pk + 0x10)) * 0.125f;
            const float py = static_cast<float>(*reinterpret_cast<const int16_t*>(pk + 0x12)) * 0.125f;
            const float pz = static_cast<float>(*reinterpret_cast<const int16_t*>(pk + 0x14)) * 0.125f;
            if (std::fabs(pz - playerPos.z) > 16.0f) continue;
            const float dxW = px - playerPos.x;
            const float dyW = py - playerPos.y;
            if (dxW * dxW + dyW * dyW > maxPickDistSq) continue;

            float rx = 0.0f, ry = 0.0f, sx = 0.0f, sy = 0.0f;
            WorldToRadarNormalized(px, py, originX, originY, radarRange, cCos, cSin, rx, ry);
            RadarNormToScreen(rx, ry, rl, rt, rr, rb, sx, sy);
            if (!insideRadar(sx, sy)) continue;

            if (isWeapon) {
                api->drawDisc(sx, sy, 4.4f, 14, PackRgba(8, 10, 14, 225));
                api->drawDisc(sx, sy, 3.2f, 14, PackRgba(236, 178, 56, 240));
            } else if (isHealth) {
                api->drawDisc(sx, sy, 4.6f, 14, PackRgba(8, 10, 14, 225));
                api->drawDisc(sx, sy, 3.4f, 14, PackRgba(72, 212, 102, 245));
            } else {
                api->drawDisc(sx, sy, 4.6f, 14, PackRgba(8, 10, 14, 225));
                api->drawDisc(sx, sy, 3.4f, 14, PackRgba(76, 172, 246, 245));
            }
        }
    }

    // 0b. Nearby CEntryExit Interior Entrances & Yellow Warp Markers (auto-deduplicated with More Radar Blips / vanilla)
    if (drawVanillaBlips && !indoors) {
        auto& enex = sa_map::GetEntryExits();
        enex.Refresh();
        const float maxDist   = radarRange * 1.05f;
        const float maxDistSq = maxDist * maxDist;

        for (const auto& mk : enex.markers) {
            const float dxW = mk.x - originX;
            const float dyW = mk.y - originY;
            if (dxW * dxW + dyW * dyW > maxDistSq) continue;

            // Skip if any active CRadar::ms_RadarTrace blip (vanilla or More Radar Blips) is already within 18m
            bool covered = false;
            for (int i = 0; i < traceCount; ++i) {
                if (traces[i].sprite == 0u) continue;
                const float dtx = traces[i].x - mk.x;
                const float dty = traces[i].y - mk.y;
                if (dtx * dtx + dty * dty <= 324.0f) {
                    covered = true;
                    break;
                }
            }
            if (covered) continue;

            float rx = 0.0f, ry = 0.0f, sx = 0.0f, sy = 0.0f;
            WorldToRadarNormalized(mk.x, mk.y, originX, originY, radarRange, cCos, cSin, rx, ry);
            RadarNormToScreen(rx, ry, rl, rt, rr, rb, sx, sy);
            if (!insideRadar(sx, sy)) continue;

            DrawRadarSpriteBadge(api, sx, sy, mk.visual, (mk.area == 0u) ? 7.2f : 8.0f);
        }
    }

    // 1. Render vanilla CRadar::ms_RadarTrace blips (when ImGui Vector Radar owns rendering)
    const auto* bus = modbus::GetBus();
    if (drawVanillaBlips) {
        for (int i = 0; i < traceCount; ++i) {
            const auto& ts = traces[i];
            if (bus && bus->hasPersonalVehicle && ts.type == 1u && ts.handle == bus->personalVehHandle) {
                continue;
            }
            if (indoors) {
                if (std::hypot(ts.x - playerPos.x, ts.y - playerPos.y) > kIndoorRange * 1.25f ||
                    std::fabs(ts.z - playerPos.z) > 18.0f)
                {
                    continue;
                }
            }

            float rx = 0.0f, ry = 0.0f;
            WorldToRadarNormalized(ts.x, ts.y, originX, originY, radarRange, cCos, cSin, rx, ry);

            const auto vis = sa_map::GetBlipVisual(ts.sprite, ts.color, ts.friendly);
            const bool allowClamp = !indoors && !ts.shortRange && vis.clampEdge;
            const bool outOfBounds = isCircle ? (std::hypot(rx, ry) > 0.94f)
                                              : (std::max(std::fabs(rx), std::fabs(ry)) > 0.94f);
            if (outOfBounds && !allowClamp) continue;
            if (outOfBounds && allowClamp) {
                ClampRadarNormToEdge(rx, ry, isCircle, 0.90f);
            }

            float sx = 0.0f, sy = 0.0f;
            RadarNormToScreen(rx, ry, rl, rt, rr, rb, sx, sy);
            if (ts.sprite == 0u) {
                DrawRadarBlipDot(api, sx, sy, ts.z - playerPos.z, vis.bgRgba, false, 0u, 1.15f);
            } else {
                DrawRadarSpriteBadge(api, sx, sy, vis, (ts.sprite == 41u) ? 9.8f : 9.0f);
            }
        }

        // 1b. Personal Vehicle Marker (GTA V Online-style crisp white Car icon on sky-blue badge!)
        if (!indoors && bus && bus->hasPersonalVehicle) {
            float rx = 0.0f, ry = 0.0f;
            WorldToRadarNormalized(bus->personalVehX, bus->personalVehY, originX, originY, radarRange, cCos, cSin, rx, ry);
            ClampRadarNormToEdge(rx, ry, isCircle, 0.90f);
            float sx = 0.0f, sy = 0.0f;
            RadarNormToScreen(rx, ry, rl, rt, rr, rb, sx, sy);
            sa_map::BlipVisual pvVis{modbus::VectorIcon::Car, "", "Личный транспорт", "Personal Vehicle",
                                     PackRgba(52, 168, 245, 252), PackRgba(252, 252, 255, 255), true};
            DrawRadarSpriteBadge(api, sx, sy, pvVis, 9.5f);
        }
    }

    // 2. Render Dynamic Hostile (Red) & Police (Blue) Peds (zero duplicate mission blips!)
    if (drawDynamicBlips) {
        sa::CPoolRaw* pool = sa::GetPedPool();
        if (pool && pool->objects && pool->byteMap && pool->size > 0) {
            const float maxPedDist   = indoors ? (kIndoorRange * 1.05f) : std::min(130.0f, radarRange * 1.05f);
            const float maxPedDistSq = maxPedDist * maxPedDist;
            const bool  wanted       = (sa::wanted::GetLevel(0) > 0);
            const bool  copFlashRed  = wanted && (((GetTickCount() / 280u) & 1u) != 0u);

            const uint32_t colHostile = PackRgba(242, 66, 66, 252);
            const uint32_t colPolice  = PackRgba(62, 158, 255, 252);
            const uint32_t colCopRing = copFlashRed ? PackRgba(242, 66, 66, 138) : PackRgba(62, 158, 255, 138);

            auto hasExistingBlip = [&](int32_t pedHandle, const sa::CVector& pos) -> bool {
                for (int i = 0; i < traceCount; ++i) {
                    if (traces[i].type == 2u && traces[i].handle == pedHandle) return true;
                    float dx = traces[i].x - pos.x;
                    float dy = traces[i].y - pos.y;
                    if (dx * dx + dy * dy <= 5.5f) return true;
                }
                return false;
            };

            const int maxPeds = std::min(pool->size, 220);
            for (int i = 0; i < maxPeds; ++i) {
                if ((pool->byteMap[i] & 0x80u) != 0u) continue;
                const auto* p = reinterpret_cast<const sa::CPed*>(pool->objects + static_cast<size_t>(i) * sa::PED_POOL_STRIDE);
                if (p == playerPed || !sa::IsPedValid(p) || p->GetHealth() <= 0.0f) continue;

                const uint8_t pedArea = p->Raw()[0x2F];
                if (static_cast<int32_t>(pedArea) != activeInterior) continue;

                const bool isCop     = (p->GetPedType() == sa::PEDTYPE_COP);
                const bool isHostile = !isCop && IsPedHostileToPlayer(p, playerPed);
                if (!isCop && !isHostile) continue;

                const sa::CVector pPos = p->GetPosition();
                const float dxW = pPos.x - playerPos.x;
                const float dyW = pPos.y - playerPos.y;
                const float dSq = dxW * dxW + dyW * dyW;
                if (dSq > maxPedDistSq) continue;
                if (isCop && !wanted && dSq > (72.0f * 72.0f)) continue;

                const int32_t handle = (i << 8) | pool->byteMap[i];
                if (hasExistingBlip(handle, pPos)) continue;

                float rx = 0.0f, ry = 0.0f, sx = 0.0f, sy = 0.0f;
                WorldToRadarNormalized(pPos.x, pPos.y, originX, originY, radarRange, cCos, cSin, rx, ry);
                RadarNormToScreen(rx, ry, rl, rt, rr, rb, sx, sy);
                if (!insideRadar(sx, sy)) continue;

                const float dz = pPos.z - playerPos.z;
                if (isCop) DrawRadarBlipDot(api, sx, sy, dz, colPolice, wanted, colCopRing);
                else       DrawRadarBlipDot(api, sx, sy, dz, colHostile, false, 0u);
            }
        }
    }
}

// ============================================================================
// Top-Layer Radar Chrome: North 'N' Badge, GPS Distance Pill & CJ Center Arrow
// ============================================================================
inline void RenderRadarTopChrome(modbus::ImGuiApi* api, const sa::CPed* playerPed,
                                 float rl, float rt, float rr, float rb, bool isCircle,
                                 float cCos, float cSin, bool indoors)
{
    const float cx = (rl + rr) * 0.5f;
    const float cy = (rt + rb) * 0.5f;
    const auto& th = ui::Theme();

    // 1. GPS Remaining Distance Pill (outdoors, when A* route is active!)
    const auto& gps = sa_map::GetGps();
    if (!indoors && gps.active && gps.remainingDist > 12.0f) {
        const auto* bus = modbus::GetBus();
        const bool useMph = (!bus || bus->useMph);
        char distBuf[24];
        if (useMph) {
            const float miles = gps.remainingDist / 1609.34f;
            if (miles >= 0.25f) std::snprintf(distBuf, sizeof(distBuf), "%.1f mi", miles);
            else                std::snprintf(distBuf, sizeof(distBuf), "%d yd", static_cast<int>(gps.remainingDist * 1.0936f));
        } else {
            if (gps.remainingDist >= 1000.0f) std::snprintf(distBuf, sizeof(distBuf), "%.1f km", gps.remainingDist / 1000.0f);
            else                              std::snprintf(distBuf, sizeof(distBuf), "%d m", static_cast<int>(gps.remainingDist));
        }
        const float px = rl + 6.0f;
        const float py = rt + 6.0f;
        const float w  = std::max(46.0f, api->measureTextWidth(distBuf, static_cast<uint8_t>(modbus::FontRole::Bold), 13.0f) + 14.0f);
        api->drawRect(px, py, w, 20.0f, PackRgba(8, 10, 14, 218), 4.0f);
        api->drawText(px + w * 0.5f, py + 2.5f, w, distBuf,
                      static_cast<uint8_t>(modbus::FontRole::Bold), 13.0f, 0, gps.routeColor, false);
    }

    // 2. Crisp North 'N' badge pinned cleanly to the radar rim (NEVER covered by backdrop!)
    {
        float nRx = cSin;
        float nRy = cCos;
        ClampRadarNormToEdge(nRx, nRy, isCircle, 0.98f);
        float nx = 0.0f, ny = 0.0f;
        RadarNormToScreen(nRx, nRy, rl, rt, rr, rb, nx, ny);
        api->drawDisc(nx, ny, 9.6f, 20, PackRgba(8, 10, 14, 245));
        api->drawDisc(nx, ny, 8.0f, 20, PackRgba(24, 28, 36, 245));
        api->drawText(nx, ny - 6.8f, 18.0f, "N",
                      static_cast<uint8_t>(modbus::FontRole::Bold), 13.0f, 0,
                      ui::prim::PackRgba(th.textSelected), false);
    }

    // 3. Crisp white directional player arrow at radar center (always on top!)
    {
        const sa::CVector fwd = playerPed->GetForward();
        float fx =  fwd.x * cCos + fwd.y * cSin;
        float fy = -fwd.x * cSin + fwd.y * cCos;
        const float fLen = std::hypot(fx, fy);
        if (fLen > 0.001f) { fx /= fLen; fy /= fLen; } else { fx = 0.0f; fy = 1.0f; }

        const float dx = fx;
        const float dy = -fy;
        const float px = -dy;
        const float py =  dx;
        const float sz = 6.6f;

        const float tipX  = cx + dx * sz;
        const float tipY  = cy + dy * sz;
        const float leftX = cx - dx * (sz * 0.65f) + px * (sz * 0.64f);
        const float leftY = cy - dy * (sz * 0.65f) + py * (sz * 0.64f);
        const float rgtX  = cx - dx * (sz * 0.65f) - px * (sz * 0.64f);
        const float rgtY  = cy - dy * (sz * 0.65f) - py * (sz * 0.64f);

        api->drawTriangle(tipX + dx * 1.5f, tipY + dy * 1.5f,
                          leftX - dx * 1.1f + px * 1.3f, leftY - dy * 1.1f + py * 1.3f,
                          rgtX  - dx * 1.1f - px * 1.3f, rgtY  - dy * 1.1f - py * 1.3f,
                          PackRgba(6, 8, 12, 245));
        api->drawTriangle(tipX, tipY, leftX, leftY, rgtX, rgtY, PackRgba(252, 252, 255, 255));
    }
}

} // namespace detail

inline void Reset() {
    detail::Scanner().ResetAll();
    sa_map::GetGps().Clear();
}

// Unified ImGui Vector Radar + Procedural Interior Blueprint + Dynamic Blips + A* GPS!
inline void RenderRadarOverlays(const sa::CPed* playerPed, float rl, float rt, float rr, float rb, bool isCircle) {
    auto* api = modbus::GetImGui();
    if (!api || !api->drawTriangle || !api->drawLine || !sa::IsPedValid(playerPed)) return;

    const float rw = rr - rl;
    const float rh = rb - rt;
    if (rw < 32.0f || rh < 32.0f) return;

    const auto* bus = modbus::GetBus();
    const bool enableVector   = !bus || bus->enableVectorRadar;
    const bool enableInterior = !bus || bus->enableInteriorRadar;
    const bool enableBlips    = !bus || bus->enableDynamicRadarBlips;
    const int32_t activeArea  = sa::GetActiveInterior();
    const bool indoors        = (activeArea != 0);

    const sa::CVector playerPos = playerPed->GetPosition();
    // Always refresh CRadar cached sin/cos BEFORE reading (RenderModernPlayerHud runs before CHud::DrawRadar!)
    reinterpret_cast<void(__cdecl*)()>(0x00583670)(); // CRadar::CalculateCachedSinCos
    float cCos = *reinterpret_cast<const float*>(0x00BA8308);
    float cSin = *reinterpret_cast<const float*>(0x00BA830C);
    if (!std::isfinite(cCos) || !std::isfinite(cSin) || std::hypot(cCos, cSin) < 0.1f) {
        cCos = 1.0f;
        cSin = 0.0f;
    }
    const float originX    = indoors ? playerPos.x : *reinterpret_cast<const float*>(0x00BAA248);
    const float originY    = indoors ? playerPos.y : *reinterpret_cast<const float*>(0x00BAA24C);
    const float radarRange = indoors ? detail::kIndoorRange : std::max(55.0f, *reinterpret_cast<const float*>(0x00BA8314));
    const float cx         = (rl + rr) * 0.5f;
    const float cy         = (rt + rb) * 0.5f;
    const float rad        = std::min(rw, rh) * 0.5f - 1.5f;

    if (indoors && enableInterior) {
        detail::Scanner().Update(playerPed);
    } else if (detail::Scanner().cachedArea != 0) {
        detail::Scanner().ResetAll();
    }

    api->setLayer(static_cast<int32_t>(modbus::UiLayer::HudBase));

    const bool ownsFullRadar = enableVector || (indoors && enableInterior);
    if (ownsFullRadar) {
        // Layer 1: Clipped Map Backdrop + Procedural Geometry
        api->pushClipRect(rl + 1.0f, rt + 1.0f, rw - 2.0f, rh - 2.0f);

        const uint32_t bgCol = indoors ? detail::PackRgba(12, 15, 20, 236) : detail::PackRgba(17, 23, 32, 236);
        if (isCircle) api->drawDisc(cx, cy, rad, 48, bgCol);
        else          api->drawRect(rl + 1.0f, rt + 1.0f, rw - 2.0f, rh - 2.0f, bgCol, 0.0f);

        if (indoors && enableInterior) {
            detail::Scanner().RenderFloorplan(api, playerPed, rl, rt, rr, rb, isCircle, cCos, cSin);
        } else if (!indoors && enableVector) {
            detail::RenderOutdoorVectorMap(api, playerPed, rl, rt, rr, rb, isCircle,
                                           originX, originY, radarRange, cCos, cSin);
        }

        // Layer 2: All Blips (Vanilla mission/shop/waypoint + Dynamic Hostile Red & Police Blue)
        detail::RenderAllRadarBlips(api, playerPed, rl, rt, rr, rb, isCircle,
                                    true, enableBlips, originX, originY, radarRange, cCos, cSin);

        api->popClipRect();

        // Layer 3: Rim-anchored North 'N' badge + GPS distance + CJ Center Arrow (NEVER covered!)
        detail::RenderRadarTopChrome(api, playerPed, rl, rt, rr, rb, isCircle, cCos, cSin, indoors);
    } else if (enableBlips) {
        // Vanilla RW radar mode: only overlay dynamic hostile/police blips cleanly
        api->pushClipRect(rl + 2.0f, rt + 2.0f, rw - 4.0f, rh - 4.0f);
        detail::RenderAllRadarBlips(api, playerPed, rl, rt, rr, rb, isCircle,
                                    false, true, originX, originY, radarRange, cCos, cSin);
        api->popClipRect();
    }
}

} // namespace uikit_radar
