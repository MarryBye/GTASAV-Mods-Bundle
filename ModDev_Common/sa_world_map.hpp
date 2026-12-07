#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <queue>
#include <string>
#include <vector>
#include <windows.h>

#include "integrations/modloader.hpp"
#include "log.hpp"
#include "mod_bus.hpp"
#include "sa_sdk.hpp"

namespace sa_map {

struct RoadNode {
    float    x          = 0.0f;
    float    y          = 0.0f;
    float    z          = 0.0f;
    uint8_t  width      = 4;
    uint8_t  speedClass = 1; // 0=slow, 1=normal, 2=fast/highway
    uint32_t adjStart   = 0;
    uint8_t  adjCount   = 0;
};

struct RoadSegment {
    float   x0, y0;
    float   x1, y1;
    float   avgZ;
    uint8_t width;
    uint8_t isHighway;
};

struct BuildingFootprint {
    float x[4];
    float y[4];
    float cx, cy;
    float radius;
};

struct WorldRoadGraph {
    static constexpr int kAreasX = 8;
    static constexpr int kAreasY = 8;
    static constexpr int kAreas  = 64;

    bool loaded    = false;
    bool attempted = false;

    std::vector<RoadNode>                 nodes;
    std::vector<uint32_t>                 adjList;
    std::array<std::vector<uint32_t>, 64> areaNodes;
    std::array<std::vector<RoadSegment>, 64> areaSegments;

    static inline int WorldToArea(float wx, float wy) {
        int ax = std::clamp(static_cast<int>(std::floor((wx + 3000.0f) / 750.0f)), 0, 7);
        int ay = std::clamp(static_cast<int>(std::floor((wy + 3000.0f) / 750.0f)), 0, 7);
        return ay * 8 + ax;
    }

    void EnsureLoaded() {
        if (attempted) return;
        attempted = true;

        const std::string imgPath = integrations::modloader::GetGameExeDir() + "\\models\\gta3.img";
        std::ifstream f(imgPath, std::ios::binary);
        if (!f.is_open()) {
            modlog::Info("[WorldMap] Could not open '%s' for road graph.", imgPath.c_str());
            return;
        }

        char magic[4] = {};
        uint32_t numEntries = 0;
        f.read(magic, 4);
        f.read(reinterpret_cast<char*>(&numEntries), 4);
        if (std::memcmp(magic, "VER2", 4) != 0 || numEntries == 0 || numEntries > 100000u) {
            modlog::Info("[WorldMap] Invalid gta3.img header.");
            return;
        }

        struct ImgDirEntry {
            uint32_t offsetSectors;
            uint16_t streamingSize;
            uint16_t sizeInArchive;
            char     name[24];
        };
        static_assert(sizeof(ImgDirEntry) == 32, "ImgDirEntry size mismatch");

        struct NodeFileLoc {
            uint32_t offset = 0;
            uint32_t size   = 0;
            bool     found  = false;
        };
        std::array<NodeFileLoc, 64> nodeLocs{};

        std::vector<ImgDirEntry> dir(numEntries);
        f.read(reinterpret_cast<char*>(dir.data()), static_cast<std::streamsize>(numEntries * sizeof(ImgDirEntry)));
        for (const auto& e : dir) {
            if (_strnicmp(e.name, "nodes", 5) != 0) continue;
            const char* p = e.name + 5;
            if (*p < '0' || *p > '9') continue;
            int id = 0;
            while (*p >= '0' && *p <= '9') {
                id = id * 10 + (*p - '0');
                ++p;
            }
            if (_stricmp(p, ".dat") == 0 && id >= 0 && id < 64) {
                uint32_t sz = (e.streamingSize != 0 ? e.streamingSize : e.sizeInArchive) * 2048u;
                nodeLocs[static_cast<size_t>(id)] = {e.offsetSectors * 2048u, sz, sz >= 20u};
            }
        }

        // Pass 1: Read all vehicle road nodes across all 64 areas & build (area, localId) -> globalIdx lookup
        struct RawNode {
            uint32_t memAddr;
            uint32_t zero;
            int16_t  x8, y8, z8;
            int16_t  heuristic;
            uint16_t baseLinkId;
            uint16_t areaId;
            uint16_t nodeId;
            uint8_t  pathWidth;
            uint8_t  floodFill;
            uint32_t flags;
        };
        static_assert(sizeof(RawNode) == 28, "RawNode size mismatch");

        struct RawLink {
            uint16_t areaId;
            uint16_t nodeId;
        };
        static_assert(sizeof(RawLink) == 4, "RawLink size mismatch");

        struct AreaRawData {
            std::vector<RawNode> vehNodes;
            std::vector<RawLink> links;
            std::vector<int32_t> localToGlobal;
        };
        std::array<AreaRawData, 64> rawAreas{};

        nodes.clear();
        nodes.reserve(32000);

        for (int a = 0; a < 64; ++a) {
            if (!nodeLocs[static_cast<size_t>(a)].found) continue;
            f.seekg(static_cast<std::streamoff>(nodeLocs[static_cast<size_t>(a)].offset), std::ios::beg);
            uint32_t hdr[5] = {};
            f.read(reinterpret_cast<char*>(hdr), 20);
            if (!f.good()) continue;

            const uint32_t numNodes     = hdr[0];
            const uint32_t numVehNodes  = hdr[1];
            const uint32_t numNaviNodes = hdr[3];
            const uint32_t numLinks     = hdr[4];
            if (numVehNodes == 0 || numVehNodes > numNodes || numNodes > 16000u || numLinks > 64000u) continue;

            auto& ar = rawAreas[static_cast<size_t>(a)];
            ar.vehNodes.resize(numVehNodes);
            f.read(reinterpret_cast<char*>(ar.vehNodes.data()),
                   static_cast<std::streamsize>(numVehNodes * sizeof(RawNode)));

            // Skip ped nodes + navi nodes directly to links table
            const uint32_t skipBytes = (numNodes - numVehNodes) * 28u + numNaviNodes * 14u;
            f.seekg(static_cast<std::streamoff>(skipBytes), std::ios::cur);
            ar.links.resize(numLinks);
            f.read(reinterpret_cast<char*>(ar.links.data()),
                   static_cast<std::streamsize>(numLinks * sizeof(RawLink)));
            if (!f.good()) {
                ar.vehNodes.clear();
                ar.links.clear();
                continue;
            }

            ar.localToGlobal.assign(numVehNodes, -1);
            for (uint32_t i = 0; i < numVehNodes; ++i) {
                const auto& rn = ar.vehNodes[i];
                // Skip boat/water routes (bit 7 = isWater in flags) so GPS & road map stay on land roads!
                if ((rn.flags & 0x80u) != 0u) continue;
                RoadNode n{};
                n.x          = static_cast<float>(rn.x8) * 0.125f;
                n.y          = static_cast<float>(rn.y8) * 0.125f;
                n.z          = static_cast<float>(rn.z8) * 0.125f;
                n.width      = std::max<uint8_t>(2u, rn.pathWidth);
                n.speedClass = static_cast<uint8_t>((rn.flags >> 12) & 0x03u);

                const uint32_t gIdx = static_cast<uint32_t>(nodes.size());
                nodes.push_back(n);
                ar.localToGlobal[i] = static_cast<int32_t>(gIdx);
                areaNodes[static_cast<size_t>(a)].push_back(gIdx);
            }
        }

        // Pass 2: Build adjacency list + deduplicated renderable road segments per area
        adjList.clear();
        adjList.reserve(nodes.size() * 3u);
        for (int a = 0; a < 64; ++a) {
            const auto& ar = rawAreas[static_cast<size_t>(a)];
            if (ar.vehNodes.empty()) continue;

            for (uint32_t i = 0; i < ar.vehNodes.size(); ++i) {
                const int32_t gA = ar.localToGlobal[i];
                if (gA < 0) continue;
                const auto& rn = ar.vehNodes[i];
                const uint32_t linkCnt = rn.flags & 0x0Fu;
                const uint32_t start   = rn.baseLinkId;

                nodes[static_cast<size_t>(gA)].adjStart = static_cast<uint32_t>(adjList.size());
                uint8_t added = 0;

                for (uint32_t k = 0; k < linkCnt; ++k) {
                    if (start + k >= ar.links.size()) break;
                    const auto& lk = ar.links[start + k];
                    if (lk.areaId >= 64u) continue;
                    const auto& tgtArea = rawAreas[lk.areaId];
                    if (lk.nodeId >= tgtArea.localToGlobal.size()) continue;
                    const int32_t gB = tgtArea.localToGlobal[lk.nodeId];
                    if (gB < 0 || gB == gA) continue;

                    adjList.push_back(static_cast<uint32_t>(gB));
                    ++added;

                    // Deduplicate undirected segments (gA < gB) for ultra-fast rendering
                    if (gA < gB) {
                        const auto& nA = nodes[static_cast<size_t>(gA)];
                        const auto& nB = nodes[static_cast<size_t>(gB)];
                        if (std::hypot(nB.x - nA.x, nB.y - nA.y) < 280.0f) {
                            RoadSegment seg{};
                            seg.x0        = nA.x;
                            seg.y0        = nA.y;
                            seg.x1        = nB.x;
                            seg.y1        = nB.y;
                            seg.avgZ      = (nA.z + nB.z) * 0.5f;
                            seg.width     = std::max(nA.width, nB.width);
                            seg.isHighway = (nA.speedClass >= 2u || nB.speedClass >= 2u || seg.width >= 10u) ? 1u : 0u;
                            areaSegments[static_cast<size_t>(a)].push_back(seg);
                        }
                    }
                }
                nodes[static_cast<size_t>(gA)].adjCount = added;
            }
        }

        // Sort each area's road segments by Z height ascending (tunnels/lower roads first, overpasses/bridges ON TOP!)
        for (auto& segs : areaSegments) {
            std::sort(segs.begin(), segs.end(), [](const RoadSegment& a, const RoadSegment& b) {
                return a.avgZ < b.avgZ;
            });
        }

        loaded = !nodes.empty();
        size_t totalSegs = 0;
        for (const auto& v : areaSegments) totalSegs += v.size();
        modlog::Info("[WorldMap] Loaded San Andreas road graph: %zu nodes, %zu segments across 64 areas.",
                     nodes.size(), totalSegs);
    }

    int32_t FindNearestNode(float wx, float wy, float maxDist = 260.0f) const {
        if (!loaded) return -1;
        const int cx = std::clamp(static_cast<int>(std::floor((wx + 3000.0f) / 750.0f)), 0, 7);
        const int cy = std::clamp(static_cast<int>(std::floor((wy + 3000.0f) / 750.0f)), 0, 7);

        float bestSq  = maxDist * maxDist;
        int32_t best  = -1;
        for (int dy = -1; dy <= 1; ++dy) {
            int ay = cy + dy;
            if (ay < 0 || ay >= 8) continue;
            for (int dx = -1; dx <= 1; ++dx) {
                int ax = cx + dx;
                if (ax < 0 || ax >= 8) continue;
                const auto& bucket = areaNodes[static_cast<size_t>(ay * 8 + ax)];
                for (uint32_t idx : bucket) {
                    const auto& n = nodes[idx];
                    if (n.adjCount == 0) continue;
                    float ddx = n.x - wx;
                    float ddy = n.y - wy;
                    float dSq = ddx * ddx + ddy * ddy;
                    if (dSq < bestSq) {
                        bestSq = dSq;
                        best   = static_cast<int32_t>(idx);
                    }
                }
            }
        }
        return best;
    }

    // Fast A* shortest-path road router (prefers highways & main streets -> < 2ms across entire state!)
    bool ComputeRoute(float startX, float startY, float targetX, float targetY,
                      std::vector<sa::CVector>& outPath, float& outDistMeters) const
    {
        outPath.clear();
        outDistMeters = 0.0f;
        if (!loaded) return false;

        const int32_t sIdx = FindNearestNode(startX, startY, 320.0f);
        const int32_t gIdx = FindNearestNode(targetX, targetY, 320.0f);
        if (sIdx < 0 || gIdx < 0) return false;

        if (sIdx == gIdx) {
            outPath.push_back({startX, startY, 0.0f});
            outPath.push_back({targetX, targetY, 0.0f});
            outDistMeters = std::hypot(targetX - startX, targetY - startY);
            return true;
        }

        const size_t N = nodes.size();
        static std::vector<float>    gScore;
        static std::vector<int32_t>  parent;
        static std::vector<uint32_t> visitedStamp;
        static uint32_t              curStamp = 0;

        if (gScore.size() < N) {
            gScore.resize(N, 0.0f);
            parent.resize(N, -1);
            visitedStamp.resize(N, 0u);
        }
        ++curStamp;
        if (curStamp == 0u) {
            std::fill(visitedStamp.begin(), visitedStamp.end(), 0u);
            curStamp = 1u;
        }

        const float gx = nodes[static_cast<size_t>(gIdx)].x;
        const float gy = nodes[static_cast<size_t>(gIdx)].y;

        struct HeapItem {
            float    f;
            uint32_t idx;
            bool operator>(const HeapItem& o) const { return f > o.f; }
        };
        std::priority_queue<HeapItem, std::vector<HeapItem>, std::greater<HeapItem>> open;

        gScore[static_cast<size_t>(sIdx)]       = 0.0f;
        parent[static_cast<size_t>(sIdx)]       = -1;
        visitedStamp[static_cast<size_t>(sIdx)] = curStamp;
        open.push({std::hypot(gx - nodes[static_cast<size_t>(sIdx)].x, gy - nodes[static_cast<size_t>(sIdx)].y),
                   static_cast<uint32_t>(sIdx)});

        bool found = false;
        int  iters = 0;
        constexpr int kMaxIters = 24000;

        while (!open.empty() && ++iters < kMaxIters) {
            const auto cur = open.top();
            open.pop();
            if (static_cast<int32_t>(cur.idx) == gIdx) {
                found = true;
                break;
            }
            const float curG = gScore[cur.idx];
            const auto& u    = nodes[cur.idx];
            if (cur.f > curG + std::hypot(gx - u.x, gy - u.y) + 250.0f) continue;

            for (uint8_t k = 0; k < u.adjCount; ++k) {
                const uint32_t vIdx = adjList[u.adjStart + k];
                const auto& v       = nodes[vIdx];
                const float segLen  = std::hypot(v.x - u.x, v.y - u.y);
                // Slight preference for faster/wider roads like real GTA V GPS
                const float costW   = (v.speedClass >= 2u) ? 0.86f : ((v.width >= 8u) ? 0.94f : 1.04f);
                const float candG   = curG + segLen * costW;

                if (visitedStamp[vIdx] != curStamp || candG < gScore[vIdx]) {
                    visitedStamp[vIdx] = curStamp;
                    gScore[vIdx]       = candG;
                    parent[vIdx]       = static_cast<int32_t>(cur.idx);
                    const float h      = std::hypot(gx - v.x, gy - v.y) * 0.86f;
                    open.push({candG + h, vIdx});
                }
            }
        }

        if (!found) return false;

        std::vector<uint32_t> rev;
        rev.reserve(256);
        int32_t cur = gIdx;
        while (cur >= 0 && rev.size() < 4096) {
            rev.push_back(static_cast<uint32_t>(cur));
            if (cur == sIdx) break;
            cur = parent[static_cast<size_t>(cur)];
        }
        std::reverse(rev.begin(), rev.end());

        outPath.reserve(rev.size() + 2);
        outPath.push_back({startX, startY, 0.0f});
        for (uint32_t id : rev) {
            const auto& n = nodes[id];
            outPath.push_back({n.x, n.y, n.z});
        }
        outPath.push_back({targetX, targetY, 0.0f});

        float dist = 0.0f;
        for (size_t i = 1; i < outPath.size(); ++i) {
            dist += std::hypot(outPath[i].x - outPath[i - 1].x, outPath[i].y - outPath[i - 1].y);
        }
        outDistMeters = dist;
        return outPath.size() >= 2;
    }
};

inline WorldRoadGraph& GetRoadGraph() {
    static WorldRoadGraph g;
    return g;
}

// ============================================================================
// Live Entity Coordinate Resolution for CRadar::ms_RadarTrace (Cars & Peds!)
// ============================================================================
inline bool ResolveTraceWorldPos(const uint8_t* t, float& outX, float& outY, float& outZ) {
    if (!t) return false;
    const uint8_t btype  = t[0x26];
    const int32_t handle = *reinterpret_cast<const int32_t*>(t + 0x04);

    if (btype == 1u && handle > 0) { // BLIP_CAR
        if (auto* pool = sa::GetVehiclePool(); pool && pool->objects && pool->byteMap) {
            const int idx = handle >> 8;
            if (idx >= 0 && idx < pool->size && pool->byteMap[idx] == static_cast<uint8_t>(handle & 0xFF)) {
                const auto* veh = reinterpret_cast<const sa::CVehicle*>(
                    pool->objects + static_cast<size_t>(idx) * sa::VEHICLE_POOL_STRIDE);
                if (sa::IsVehicleValid(veh)) {
                    const sa::CVector p = veh->GetPosition();
                    outX = p.x; outY = p.y; outZ = p.z;
                    return true;
                }
            }
        }
    } else if (btype == 2u && handle > 0) { // BLIP_CHAR
        if (auto* pool = sa::GetPedPool(); pool && pool->objects && pool->byteMap) {
            const int idx = handle >> 8;
            if (idx >= 0 && idx < pool->size && pool->byteMap[idx] == static_cast<uint8_t>(handle & 0xFF)) {
                const auto* ped = reinterpret_cast<const sa::CPed*>(
                    pool->objects + static_cast<size_t>(idx) * sa::PED_POOL_STRIDE);
                if (sa::IsPedValid(ped)) {
                    const sa::CVector p = ped->GetPosition();
                    outX = p.x; outY = p.y; outZ = p.z;
                    return true;
                }
            }
        }
    }

    outX = *reinterpret_cast<const float*>(t + 0x08);
    outY = *reinterpret_cast<const float*>(t + 0x0C);
    outZ = *reinterpret_cast<const float*>(t + 0x10);
    return true;
}

inline void ClearPlayerWaypointNative() {
    auto* pTargetIdx = reinterpret_cast<int32_t*>(0x00BA6774);
    if (*pTargetIdx > 0) {
        using FnClearBlip = void(__cdecl*)(int32_t);
        reinterpret_cast<FnClearBlip>(0x00587CE0)(*pTargetIdx);
        *pTargetIdx = 0;
    }
}

// ============================================================================
// Live GPS State (Tracks Waypoint or Active Mission Objective with Auto-Reroute)
// ============================================================================
struct LiveGpsState {
    bool                     active        = false;
    bool                     isWaypoint    = false;
    float                    targetX       = 0.0f;
    float                    targetY       = 0.0f;
    uint32_t                 routeColor    = 0xC678FFFFu; // GTA V iconic purple for waypoint, yellow for mission!
    float                    remainingDist = 0.0f;
    uint32_t                 lastCalcMs    = 0;
    std::vector<sa::CVector> path;

    void Clear() {
        active        = false;
        isWaypoint    = false;
        remainingDist = 0.0f;
        path.clear();
    }

    // Resolve active waypoint (FrontEndMenuManager.m_nTargetBlipIndex @ 0x00BA6774) or closest mission blip
    static bool ResolveTarget(const sa::CVector& playerPos, float& outX, float& outY, bool& outIsWaypoint, uint32_t& outColor) {
        const uint8_t* traceBase = sa::radar::GetTraceTable();
        const int32_t  targetIdx = *reinterpret_cast<const int32_t*>(0x00BA6774);
        if (targetIdx > 0) {
            const int slot = targetIdx & 0xFFFF;
            if (slot >= 0 && slot < sa::radar::MAX_RADAR_TRACES) {
                const uint8_t* t = traceBase + static_cast<size_t>(slot) * sa::radar::RADAR_TRACE_STRIDE;
                if ((t[0x25] & 0x02u) != 0u) {
                    float tz = 0.0f;
                    ResolveTraceWorldPos(t, outX, outY, tz);
                    outIsWaypoint = true;
                    outColor      = 0xC87AFFFFu; // Signature GTA V waypoint purple
                    return true;
                }
            }
        }
        // Fallback: closest active mission destination blip (sprite == 0, coord/car/char blip)
        float bestDistSq = 1e18f;
        bool  found      = false;
        for (int i = 0; i < sa::radar::MAX_RADAR_TRACES; ++i) {
            const uint8_t* t = traceBase + static_cast<size_t>(i) * sa::radar::RADAR_TRACE_STRIDE;
            if ((t[0x25] & 0x02u) == 0u) continue;
            if (t[0x24] != 0u) continue; // Only mission markers (yellow/red/green checkpoints/targets!)
            const uint8_t btype = t[0x26];
            if (btype != 1u && btype != 2u && btype != 4u) continue;
            float bx = 0.0f, by = 0.0f, bz = 0.0f;
            ResolveTraceWorldPos(t, bx, by, bz);
            const float dx = bx - playerPos.x;
            const float dy = by - playerPos.y;
            const float d2 = dx * dx + dy * dy;
            if (d2 < bestDistSq) {
                bestDistSq    = d2;
                outX          = bx;
                outY          = by;
                outIsWaypoint = false;
                outColor      = 0xF2CE4EFFu; // Crisp GTA V mission yellow
                found         = true;
            }
        }
        return found;
    }

    static float PointToSegSq(float px, float py, float ax, float ay, float bx, float by, float& projX, float& projY) {
        const float abx = bx - ax;
        const float aby = by - ay;
        const float len2 = abx * abx + aby * aby;
        float t = 0.0f;
        if (len2 > 1e-4f) {
            t = std::clamp(((px - ax) * abx + (py - ay) * aby) / len2, 0.0f, 1.0f);
        }
        projX = ax + abx * t;
        projY = ay + aby * t;
        const float dx = px - projX;
        const float dy = py - projY;
        return dx * dx + dy * dy;
    }

    void Update(const sa::CPed* ped) {
        if (!sa::IsPedValid(ped) || sa::GetActiveInterior() != 0) {
            if (sa::GetActiveInterior() != 0) return; // Pause GPS while indoors
            Clear();
            return;
        }

        const sa::CVector pos = ped->GetPosition();
        float tx = 0.0f, ty = 0.0f;
        bool  wp = false;
        uint32_t col = 0xC87AFFFFu;
        if (!ResolveTarget(pos, tx, ty, wp, col)) {
            Clear();
            return;
        }

        const float directDist = std::hypot(tx - pos.x, ty - pos.y);
        if (directDist < 18.0f) {
            if (wp) ClearPlayerWaypointNative(); // Auto-remove waypoint blip on arrival!
            Clear();
            return;
        }

        auto& graph = GetRoadGraph();
        graph.EnsureLoaded();
        if (!graph.loaded) return;

        const uint32_t nowMs   = GetTickCount();
        const bool targetMoved = !active || (std::hypot(tx - targetX, ty - targetY) > 12.0f) || (wp != isWaypoint);

        // Trim passed road segments smoothly behind CJ using orthogonal segment projection!
        bool offRoute = false;
        if (active && path.size() >= 2) {
            size_t bestSeg  = 0;
            float  bestSq   = 1e18f;
            float  bestPx   = pos.x;
            float  bestPy   = pos.y;
            const size_t endSeg = std::min<size_t>(path.size() - 1u, 24u);

            for (size_t i = 0; i < endSeg; ++i) {
                float px = 0.0f, py = 0.0f;
                const float d2 = PointToSegSq(pos.x, pos.y, path[i].x, path[i].y, path[i + 1].x, path[i + 1].y, px, py);
                if (d2 <= bestSq + 1.0f) {
                    bestSq  = d2;
                    bestSeg = i;
                    bestPx  = px;
                    bestPy  = py;
                }
            }

            if (bestSeg > 0 && bestSeg + 1 < path.size()) {
                path.erase(path.begin(), path.begin() + static_cast<ptrdiff_t>(bestSeg));
            }
            if (path.size() >= 2) {
                // Anchor start cleanly on the road under CJ so route shrinks smoothly as CJ moves!
                path[0].x = bestPx;
                path[0].y = bestPy;
                // If CJ already passed almost to path[1], pop path[0] so there's never a zero-length stub
                if (path.size() >= 3 && std::hypot(path[1].x - path[0].x, path[1].y - path[0].y) < 3.5f) {
                    path.erase(path.begin());
                }
            }
            offRoute = (bestSq > (42.0f * 42.0f));
        }

        if (targetMoved || (offRoute && (nowMs - lastCalcMs) > 600u) || (!active && (nowMs - lastCalcMs) > 850u)) {
            targetX    = tx;
            targetY    = ty;
            isWaypoint = wp;
            routeColor = col;
            lastCalcMs = nowMs;
            active     = graph.ComputeRoute(pos.x, pos.y, tx, ty, path, remainingDist);
        } else if (active && path.size() >= 2) {
            float d = std::hypot(path[0].x - pos.x, path[0].y - pos.y);
            for (size_t i = 1; i < path.size(); ++i) {
                d += std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
            }
            remainingDist = d;
        }
    }
};

inline LiveGpsState& GetGps() {
    static LiveGpsState gps;
    return gps;
}

// ============================================================================
// Streamed Nearby Building Footprints (Auto-Culls Distant Buildings!)
// ============================================================================
struct StreamedBuildingCache {
    static constexpr size_t kBuildingStride = 0x38; // Verified sizeof(CBuilding) in GTA SA 1.0 US

    float    lastCenterX = -99999.0f;
    float    lastCenterY = -99999.0f;
    float    lastRadius  = 0.0f;
    uint32_t lastScanMs  = 0;
    std::vector<BuildingFootprint> buildings;

    void Clear() {
        buildings.clear();
        lastCenterX = -99999.0f;
        lastCenterY = -99999.0f;
        lastScanMs  = 0;
    }

    void Update(float centerX, float centerY, float radius) {
        const uint32_t nowMs = GetTickCount();
        const float moved = std::hypot(centerX - lastCenterX, centerY - lastCenterY);
        if (moved < 10.0f && std::fabs(radius - lastRadius) < 15.0f && (nowMs - lastScanMs) < 350u) {
            return;
        }
        lastCenterX = centerX;
        lastCenterY = centerY;
        lastRadius  = radius;
        lastScanMs  = nowMs;
        buildings.clear();

        auto* pool = *reinterpret_cast<sa::CPoolRaw* const*>(0x00B74498); // CPools::ms_pBuildingPool
        if (!pool || !pool->objects || !pool->byteMap || pool->size <= 0) return;

        const float maxRSq = (radius + 35.0f) * (radius + 35.0f);
        const int   limit  = std::min(pool->size, 18000);
        buildings.reserve(256);

        for (int i = 0; i < limit; ++i) {
            if ((pool->byteMap[i] & 0x80u) != 0u) continue;
            const uint8_t* ent = pool->objects + static_cast<size_t>(i) * kBuildingStride;
            // Only outdoor buildings (m_nAreaCode == 0)
            if (ent[0x2F] != 0u) continue;

            const auto* mat = *reinterpret_cast<const sa::CMatrix* const*>(ent + 0x14);
            float ex = 0.0f, ey = 0.0f, ez = 0.0f;
            float rx = 1.0f, ry = 0.0f, ux = 0.0f, uy = 1.0f;
            if (mat && !IsBadReadPtr(mat, sizeof(sa::CMatrix))) {
                ex = mat->pos.x; ey = mat->pos.y; ez = mat->pos.z;
                rx = mat->right.x; ry = mat->right.y;
                ux = mat->up.x;    uy = mat->up.y;
            } else {
                ex = *reinterpret_cast<const float*>(ent + 0x04);
                ey = *reinterpret_cast<const float*>(ent + 0x08);
                ez = *reinterpret_cast<const float*>(ent + 0x0C);
                const float hdg = *reinterpret_cast<const float*>(ent + 0x10);
                const float c = std::cos(hdg), s = std::sin(hdg);
                rx = c; ry = s; ux = -s; uy = c;
            }

            const float dx = ex - centerX;
            const float dy = ey - centerY;
            if (dx * dx + dy * dy > maxRSq) continue;

            const int16_t modelId = *reinterpret_cast<const int16_t*>(ent + 0x22);
            if (modelId <= 0) continue;
            void* mi = sa::GetModelInfo(modelId);
            if (!mi) continue;
            const uint8_t* col = *reinterpret_cast<const uint8_t* const*>(reinterpret_cast<const uint8_t*>(mi) + 0x14);
            if (!col) continue;

            const float minX = *reinterpret_cast<const float*>(col + 0x00);
            const float minY = *reinterpret_cast<const float*>(col + 0x04);
            const float minZ = *reinterpret_cast<const float*>(col + 0x08);
            const float maxX = *reinterpret_cast<const float*>(col + 0x0C);
            const float maxY = *reinterpret_cast<const float*>(col + 0x10);
            const float maxZ = *reinterpret_cast<const float*>(col + 0x14);

            const float sx = maxX - minX;
            const float sy = maxY - minY;
            const float sz = maxZ - minZ;

            // Keep real building footprints; skip ground slabs, roads, tiny props, and underground shells
            if (sx < 3.5f || sy < 3.5f || sx > 125.0f || sy > 125.0f || sz < 2.6f || ez < -25.0f) continue;

            BuildingFootprint fp{};
            const float lx[4] = {minX, maxX, maxX, minX};
            const float ly[4] = {minY, minY, maxY, maxY};
            for (int c = 0; c < 4; ++c) {
                fp.x[c] = ex + rx * lx[c] + ux * ly[c];
                fp.y[c] = ey + ry * lx[c] + uy * ly[c];
            }
            fp.cx     = (fp.x[0] + fp.x[2]) * 0.5f;
            fp.cy     = (fp.y[0] + fp.y[2]) * 0.5f;
            fp.radius = std::hypot(sx, sy) * 0.5f;
            buildings.push_back(fp);
            if (buildings.size() >= 780u) break;
        }
    }
};

inline StreamedBuildingCache& GetBuildings() {
    static StreamedBuildingCache cache;
    return cache;
}

// ============================================================================
// Native Target Waypoint & Unified Radar Blip Metadata (Shared by Radar & Map)
// ============================================================================
inline bool HasPlayerWaypoint() {
    const int32_t idx = *reinterpret_cast<const int32_t*>(0x00BA6774);
    if (idx <= 0) return false;
    const int slot = idx & 0xFFFF;
    if (slot < 0 || slot >= sa::radar::MAX_RADAR_TRACES) return false;
    const uint8_t* t = sa::radar::GetTraceTable() + static_cast<size_t>(slot) * sa::radar::RADAR_TRACE_STRIDE;
    return (t[0x25] & 0x02u) != 0u;
}

inline void ClearPlayerWaypoint() {
    auto* pTargetIdx = reinterpret_cast<int32_t*>(0x00BA6774);
    if (*pTargetIdx > 0) {
        using FnClearBlip = void(__cdecl*)(int32_t);
        reinterpret_cast<FnClearBlip>(0x00587CE0)(*pTargetIdx);
        *pTargetIdx = 0;
    }
    GetGps().Clear();
}

inline void SetPlayerWaypoint(float wx, float wy) {
    ClearPlayerWaypoint();
    using FnSetCoordBlip = int32_t(__cdecl*)(int32_t type, sa::CVector posn, uint32_t color, int32_t display, char* scriptName);
    using FnSetSprite    = void(__cdecl*)(int32_t blipIndex, int32_t spriteId);
    const int32_t idx = reinterpret_cast<FnSetCoordBlip>(0x00583820)(4, sa::CVector{wx, wy, 0.0f}, 0u, 3, nullptr);
    if (idx > 0) {
        reinterpret_cast<FnSetSprite>(0x00583D70)(idx, 41); // RADAR_SPRITE_WAYPOINT
        *reinterpret_cast<int32_t*>(0x00BA6774) = idx;
    }
    GetGps().lastCalcMs = 0; // Trigger immediate A* route computation on next tick
}

struct BlipVisual {
    modbus::VectorIcon icon; // Crisp Lucide TTF vector icon (None -> draw crisp monogram glyph)
    const char* glyph;       // 1-2 char fallback / character initial (e.g. "CJ", "RY", "SW")
    const char* nameRus;
    const char* nameEng;
    uint32_t    bgRgba;      // Badge fill (0xRRGGBBAA)
    uint32_t    fgRgba;      // Icon / monogram color (0xRRGGBBAA)
    bool        clampEdge;   // Keep pinned to radar border when off-range
};

inline BlipVisual GetBlipVisual(uint8_t spriteId, uint32_t rawColor) {
    using VI = modbus::VectorIcon;
    auto pack = [](uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255u) -> uint32_t {
        return (static_cast<uint32_t>(r) << 24) | (static_cast<uint32_t>(g) << 16) |
               (static_cast<uint32_t>(b) << 8)  | static_cast<uint32_t>(a);
    };
    const uint32_t kWhite = pack(252, 252, 255);
    const uint32_t kDark  = pack(12, 14, 18);

    switch (spriteId) {
        case 0: {
            uint8_t r = static_cast<uint8_t>((rawColor >> 24) & 0xFFu);
            uint8_t g = static_cast<uint8_t>((rawColor >> 16) & 0xFFu);
            uint8_t b = static_cast<uint8_t>((rawColor >> 8)  & 0xFFu);
            if (r < 24 && g < 24 && b < 24) { r = 245; g = 205; b = 65; }
            return {VI::None, "", "Цель миссии", "Mission Objective", pack(r, g, b, 250), kDark, true};
        }
        case 5:  return {VI::Plane,      "",   "Авиашкола",       "Flight School",     pack(56, 142, 232),  kWhite, false};
        case 6:  return {VI::Weapon,     "",   "Амму-Нация",      "Ammu-Nation",       pack(214, 58, 54),   kWhite, false};
        case 7:  return {VI::Sparkles,   "",   "Парикмахерская",  "Barber Shop",       pack(198, 128, 56),  kWhite, false};
        case 8:  return {VI::None,       "BS", "Биг Смоук",       "Big Smoke",         pack(42, 168, 86),   kWhite, true};
        case 9:  return {VI::Globe,      "",   "Лодочная школа",  "Boat School",       pack(52, 148, 224),  kWhite, false};
        case 10: return {VI::Utensils,   "",   "Бургер Шот",      "Burger Shot",       pack(225, 134, 42),  kWhite, false};
        case 12: return {VI::None,       "C",  "Каталина",        "Catalina",          pack(212, 68, 132),  kWhite, true};
        case 13: return {VI::None,       "CZ", "Цезарь",          "Cesar",             pack(64, 178, 198),  kWhite, true};
        case 14: return {VI::Utensils,   "",   "Клакин Белл",     "Cluckin' Bell",     pack(230, 168, 42),  kWhite, false};
        case 15: return {VI::None,       "CJ", "Дом Си-Джея",     "CJ's House",        pack(56, 186, 98),   kWhite, true};
        case 16: return {VI::Shield,     "",   "КРАШ",            "C.R.A.S.H.",        pack(52, 118, 228),  kWhite, true};
        case 17: return {VI::Utensils,   "",   "Закусочная",      "Diner",             pack(222, 138, 52),  kWhite, false};
        case 18: return {VI::Weapon,     "",   "Эммет",           "Emmet",             pack(64, 168, 92),   kWhite, true};
        case 20: return {VI::Dollar,     "",   "Ограбление",      "Heist",             pack(62, 188, 108),  kWhite, true};
        case 21: return {VI::Heart,      "",   "Девушка",         "Girlfriend",        pack(226, 86, 138),  kWhite, false};
        case 22: return {VI::Plus,       "",   "Больница",        "Hospital",          pack(224, 62, 62),   kWhite, false};
        case 23: return {VI::None,       "L",  "Локо Синдикат",   "Loco Syndicate",    pack(162, 86, 226),  kWhite, true};
        case 24: return {VI::None,       "MD", "Мэдд Догг",       "Madd Dogg",         pack(226, 184, 58),  kWhite, true};
        case 25: return {VI::Dollar,     "",   "Казино",          "Casino",            pack(220, 172, 48),  kWhite, true};
        case 26: return {VI::Car,        "",   "Автошкола",       "Driving School",    pack(198, 86, 76),   kWhite, false};
        case 27: return {VI::Wrench,     "",   "Мастерская",      "Mod Garage",        pack(228, 152, 46),  kWhite, false};
        case 28: return {VI::None,       "OG", "Оу Джи Лок",      "OG Loc",            pack(58, 184, 96),   kWhite, true};
        case 29: return {VI::Utensils,   "",   "Пиццерия",        "Well Stacked Pizza",pack(218, 82, 52),   kWhite, false};
        case 30: return {VI::Shield,     "",   "Полиция",         "Police Station",    pack(52, 134, 240),  kWhite, false};
        case 31: return {VI::Disc,       "",   "Дом куплен",      "Safehouse",         pack(62, 198, 104),  kWhite, false};
        case 32: return {VI::Dollar,     "",   "Дом на продажу",  "Property For Sale", pack(228, 72, 72),   kWhite, false};
        case 33: return {VI::Trophy,     "",   "Гонка",           "Race",              pack(235, 235, 242), kDark,  false};
        case 34: return {VI::None,       "RY", "Райдер",          "Ryder",             pack(52, 178, 92),   kWhite, true};
        case 35: return {VI::Disc,       "",   "Сохранение",      "Save Game",         pack(72, 174, 238),  kWhite, false};
        case 36: return {VI::Trophy,     "",   "Школа",           "School",            pack(226, 176, 52),  kWhite, false};
        case 38: return {VI::None,       "SW", "Свит",            "Sweet",             pack(48, 186, 94),   kWhite, true};
        case 39: return {VI::Palette,    "",   "Тату-салон",      "Tattoo Parlor",     pack(158, 98, 212),  kWhite, false};
        case 40: return {VI::None,       "TT", "Правда",          "The Truth",         pack(148, 196, 68),  kWhite, true};
        case 41: return {VI::CloseX,     "",   "Точка маршрута",  "Waypoint",          pack(196, 114, 255), kWhite, true};
        case 42: return {VI::None,       "TO", "Торено",          "Toreno",            pack(72, 156, 224),  kWhite, true};
        case 43: return {VI::None,       "TR", "Триады",          "Triads",            pack(224, 68, 68),   kWhite, true};
        case 44: return {VI::Dollar,     "",   "Казино Триад",    "Triad Casino",      pack(224, 68, 68),   kWhite, true};
        case 45: return {VI::Shirt,      "",   "Одежда",          "Clothing Store",    pack(68, 178, 148),  kWhite, false};
        case 46: return {VI::None,       "W",  "Вузи",            "Woozie",            pack(218, 72, 72),   kWhite, true};
        case 47: return {VI::None,       "Z",  "Зиро",            "Zero",              pack(88, 174, 236),  kWhite, true};
        case 48: return {VI::Audio,      "",   "Клуб",            "Club",              pack(198, 76, 184),  kWhite, false};
        case 49: return {VI::Utensils,   "",   "Бар",             "Bar",               pack(196, 128, 68),  kWhite, false};
        case 50: return {VI::Utensils,   "",   "Ресторан",        "Restaurant",        pack(226, 142, 48),  kWhite, false};
        case 51: return {VI::Package,    "",   "Дальнобой",       "Trucking",          pack(168, 148, 112), kWhite, false};
        case 52: return {VI::Store,      "",   "Магазин",         "Shop",              pack(68, 192, 108),  kWhite, false};
        case 53: return {VI::Trophy,     "",   "Старт гонки",     "Race Flag",         pack(238, 238, 245), kDark,  false};
        case 54: return {VI::Zap,        "",   "Спортзал",        "Gym",               pack(184, 184, 198), kDark,  false};
        case 55: return {VI::Car,        "",   "Автосалон",       "Dealership",        pack(64, 168, 236),  kWhite, false};
        case 63: return {VI::Palette,    "",   "Перекраска",      "Pay 'n' Spray",     pack(236, 184, 52),  kDark,  false};
        default: return {VI::StarFilled, "",   "Объект",          "Point of Interest", pack(162, 170, 186), kDark,  false};
    }
}

} // namespace sa_map
