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
// Verified tRadarTrace Bitfield Helpers & Live Entity Coordinate Resolution
// GTA SA 1.0 US tRadarTrace (0x28 bytes):
//   +0x24: m_nRadarSprite
//   +0x25: bit0=m_bBright, bit1=m_bInUse, bit2=m_bShortRange, bit3=m_bFriendly,
//          bit4=m_bBlipRemain, bit5=m_bBlipFade, bits6..7=m_nCoordBlipAppearance
//   +0x26: bits0..1=m_nBlipDisplay (0=neither,1=marker,2=blip,3=both),
//          bits2..5=m_nBlipType (1=car,2=char,3=object,4=coord,5=contact,6=spotlight,7=pickup,8=airstrip)
// ============================================================================
inline bool    TraceIsInUse(const uint8_t* t)      { return t && (t[0x25] & 0x02u) != 0u; }
inline bool    TraceIsShortRange(const uint8_t* t) { return t && (t[0x25] & 0x04u) != 0u; }
inline bool    TraceIsFriendly(const uint8_t* t)   { return t && (t[0x25] & 0x08u) != 0u; }
inline uint8_t TraceDisplay(const uint8_t* t)      { return t ? (t[0x26] & 0x03u) : 0u; }
inline uint8_t TraceType(const uint8_t* t)         { return t ? ((t[0x26] >> 2) & 0x0Fu) : 0u; }

inline bool ResolveTraceWorldPos(const uint8_t* t, float& outX, float& outY, float& outZ) {
    if (!t) return false;
    const uint8_t btype  = TraceType(t);
    const int32_t handle = *reinterpret_cast<const int32_t*>(t + 0x04);

    if (btype == 0u) return false; // BLIP_NONE

    if (btype == 1u) { // BLIP_CAR
        if (const sa::CVehicle* veh = sa::GetVehicleFromHandle(handle); sa::IsVehicleValid(veh)) {
            const sa::CVector p = veh->GetPosition();
            outX = p.x; outY = p.y; outZ = p.z;
            return true;
        }
        return false;
    }
    if (btype == 2u) { // BLIP_CHAR
        if (const sa::CPed* ped = sa::GetPedFromHandle(handle); sa::IsPedValid(ped)) {
            const sa::CVector p = ped->GetPosition();
            outX = p.x; outY = p.y; outZ = p.z;
            return true;
        }
        return false;
    }
    if (btype == 3u) { // BLIP_OBJECT
        if (const sa::CEntity* obj = sa::GetObjectFromHandle(handle)) {
            const sa::CVector p = obj->GetPosition();
            outX = p.x; outY = p.y; outZ = p.z;
            return true;
        }
        return false;
    }
    if (btype == 7u) { // BLIP_PICKUP
        const int slot = handle & 0xFFFF;
        if (slot >= 0 && slot < 620) {
            const uint8_t* pk = reinterpret_cast<const uint8_t*>(0x009788C0) + static_cast<size_t>(slot) * 0x20u;
            if (pk[0x1C] != 0u && (pk[0x1D] & 0x01u) == 0u) {
                outX = static_cast<float>(*reinterpret_cast<const int16_t*>(pk + 0x10)) * 0.125f;
                outY = static_cast<float>(*reinterpret_cast<const int16_t*>(pk + 0x12)) * 0.125f;
                outZ = static_cast<float>(*reinterpret_cast<const int16_t*>(pk + 0x14)) * 0.125f;
                return true;
            }
        }
        return false;
    }

    // If blip is linked to an interior CEntryExit and player is outdoors, project to its outdoor entrance!
    if (sa::GetActiveInterior() == 0) {
        const uint8_t* enex = *reinterpret_cast<const uint8_t* const*>(t + 0x20);
        if (enex && !IsBadReadPtr(enex, 0x3C)) {
            const float l = *reinterpret_cast<const float*>(enex + 0x08);
            const float b = *reinterpret_cast<const float*>(enex + 0x0C);
            const float r = *reinterpret_cast<const float*>(enex + 0x10);
            const float top = *reinterpret_cast<const float*>(enex + 0x14);
            const float ez = *reinterpret_cast<const float*>(enex + 0x18);
            if (std::isfinite(l) && std::isfinite(r) && std::isfinite(ez) && ez > -40.0f && ez < 750.0f) {
                outX = (l + r) * 0.5f;
                outY = (b + top) * 0.5f;
                outZ = ez;
                return true;
            }
        }
    }

    outX = *reinterpret_cast<const float*>(t + 0x08);
    outY = *reinterpret_cast<const float*>(t + 0x0C);
    outZ = *reinterpret_cast<const float*>(t + 0x10);
    return std::isfinite(outX) && std::isfinite(outY) && std::isfinite(outZ);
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
        // Fallback: closest active mission destination blip — ONLY while an actual story/side mission is active!
        if (!sa::IsOnMission()) return false;

        const auto* bus = modbus::GetBus();
        float bestDistSq = 1e18f;
        bool  found      = false;
        for (int i = 0; i < sa::radar::MAX_RADAR_TRACES; ++i) {
            const uint8_t* t = traceBase + static_cast<size_t>(i) * sa::radar::RADAR_TRACE_STRIDE;
            if (!TraceIsInUse(t)) continue;
            if (TraceDisplay(t) < 2u) continue; // Skip NEITHER (0) and MARKER_ONLY (1)
            if (t[0x24] != 0u) continue; // Only mission markers (yellow/red/green checkpoints/targets!)
            const uint8_t btype = TraceType(t);
            if (btype != 1u && btype != 2u && btype != 4u) continue;
            const int32_t handle = *reinterpret_cast<const int32_t*>(t + 0x04);
            if (bus && bus->hasPersonalVehicle && btype == 1u && handle == bus->personalVehHandle) {
                continue; // Never route yellow mission GPS to player's own personal/delivered vehicle!
            }
            float bx = 0.0f, by = 0.0f, bz = 0.0f;
            if (!ResolveTraceWorldPos(t, bx, by, bz)) continue;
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

        // GPS routing is strictly vehicle-only — never draw road GPS while on foot!
        if (!ped->IsInVehicle()) {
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

inline BlipVisual GetBlipVisual(uint8_t spriteId, uint32_t rawColor, bool friendly = false) {
    using VI = modbus::VectorIcon;
    auto pack = [](uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255u) -> uint32_t {
        return (static_cast<uint32_t>(r) << 24) | (static_cast<uint32_t>(g) << 16) |
               (static_cast<uint32_t>(b) << 8)  | static_cast<uint32_t>(a);
    };
    const uint32_t kWhite = pack(252, 252, 255);
    const uint32_t kDark  = pack(12, 14, 18);

    switch (spriteId) {
        case 0: {
            // Decode GTA SA eBlipColour enum (0..6) vs direct 0xRRGGBBAA (>= 7)
            uint8_t r = 245, g = 205, b = 65;
            if (rawColor <= 6u) {
                switch (rawColor) {
                    case 0u: r = 228; g = 56;  b = 56;  break; // BLIP_COLOUR_RED
                    case 1u: r = 58;  g = 202; b = 92;  break; // BLIP_COLOUR_GREEN
                    case 2u: r = 68;  g = 168; b = 245; break; // BLIP_COLOUR_BLUE
                    case 3u: r = 242; g = 244; b = 248; break; // BLIP_COLOUR_WHITE
                    case 4u: r = 245; g = 205; b = 65;  break; // BLIP_COLOUR_YELLOW
                    case 5u: // BLIP_COLOUR_THREAT (friendly -> light blue, hostile -> red)
                        if (friendly) { r = 68; g = 168; b = 245; }
                        else          { r = 228; g = 56;  b = 56;  }
                        break;
                    case 6u: r = 245; g = 205; b = 65;  break; // BLIP_COLOUR_DESTINATION
                }
            } else {
                r = static_cast<uint8_t>((rawColor >> 24) & 0xFFu);
                g = static_cast<uint8_t>((rawColor >> 16) & 0xFFu);
                b = static_cast<uint8_t>((rawColor >> 8)  & 0xFFu);
                if (r < 24 && g < 24 && b < 24) { r = 245; g = 205; b = 65; }
            }
            return {VI::None, "", "Цель миссии", "Mission Objective", pack(r, g, b, 250), kDark, true};
        }
        case 1:  return {VI::Target,      "", "Метка",             "Marker",             pack(240, 244, 250), kDark,  false};
        case 2:  return {VI::MapPin,      "", "Центр",             "Center",             pack(240, 244, 250), kDark,  false};
        case 3:  return {VI::MapPin,      "", "Точка на карте",    "Map Point",          pack(240, 244, 250), kDark,  false};
        case 4:  return {VI::Globe,       "", "Север",             "North",              pack(28, 34, 44),    kWhite, false};
        case 5:  return {VI::Plane,       "", "Авиашкола",         "Flight School",      pack(56, 142, 232),  kWhite, false};
        case 6:  return {VI::Weapon,      "", "Амму-Нация",        "Ammu-Nation",        pack(214, 58, 54),   kWhite, false};
        case 7:  return {VI::Scissors,    "", "Парикмахерская",    "Barber Shop",        pack(198, 128, 56),  kWhite, false};
        case 8:  return {VI::Glasses,     "", "Биг Смоук",         "Big Smoke",          pack(42, 168, 86),   kWhite, true};
        case 9:  return {VI::Ship,        "", "Лодочная школа",    "Boat School",        pack(52, 148, 224),  kWhite, false};
        case 10: return {VI::Hamburger,   "", "Бургер Шот",        "Burger Shot",        pack(225, 134, 42),  kWhite, false};
        case 11: return {VI::Tractor,     "", "Карьер",            "Quarry",             pack(224, 174, 48),  kDark,  false};
        case 12: return {VI::Flame,       "", "Каталина",          "Catalina",           pack(212, 68, 132),  kWhite, true};
        case 13: return {VI::CarFront,    "", "Цезарь",            "Cesar",              pack(56, 178, 198),  kWhite, true};
        case 14: return {VI::Drumstick,   "", "Клакин Белл",       "Cluckin' Bell",      pack(230, 168, 42),  kWhite, false};
        case 15: return {VI::House,       "", "Дом Си-Джея",       "CJ's House",         pack(52, 186, 94),   kWhite, true};
        case 16: return {VI::Siren,       "", "КРАШ",              "C.R.A.S.H.",         pack(52, 118, 228),  kWhite, true};
        case 17: return {VI::Utensils,    "", "Закусочная",        "Diner",              pack(222, 138, 52),  kWhite, false};
        case 18: return {VI::Weapon,      "", "Эммет",             "Emmet",              pack(64, 168, 92),   kWhite, true};
        case 19: return {VI::Swords,      "", "Атака банды",       "Gang Attack",        pack(228, 52, 52),   kWhite, true};
        case 20: return {VI::Banknote,    "", "Ограбление",        "Heist",              pack(54, 188, 102),  kWhite, true};
        case 21: return {VI::Heart,       "", "Девушка",           "Girlfriend",         pack(226, 86, 138),  kWhite, false};
        case 22: return {VI::Hospital,    "", "Больница",          "Hospital",           pack(224, 62, 62),   kWhite, false};
        case 23: return {VI::Skull,       "", "Локо Синдикат",     "Loco Syndicate",     pack(162, 86, 226),  kWhite, true};
        case 24: return {VI::Mic,         "", "Мэдд Догг",         "Madd Dogg",          pack(226, 184, 58),  kDark,  true};
        case 25: return {VI::Dices,       "", "Казино",            "Casino",             pack(220, 172, 48),  kDark,  true};
        case 26: return {VI::Car,         "", "Автошкола",         "Driving School",     pack(198, 86, 76),   kWhite, false};
        case 27: return {VI::Wrench,      "", "Мастерская",        "Mod Garage",         pack(228, 152, 46),  kWhite, false};
        case 28: return {VI::Headphones,  "", "Оу Джи Лок",        "OG Loc",             pack(58, 184, 96),   kWhite, true};
        case 29: return {VI::Pizza,       "", "Пиццерия",          "Well Stacked Pizza", pack(218, 82, 52),   kWhite, false};
        case 30: return {VI::Shield,      "", "Полиция",           "Police Station",     pack(52, 134, 240),  kWhite, false};
        case 31: return {VI::House,       "", "Дом куплен",        "Safehouse",          pack(62, 198, 104),  kWhite, false};
        case 32: return {VI::Banknote,    "", "Дом на продажу",    "Property For Sale",  pack(228, 72, 72),   kWhite, false};
        case 33: return {VI::Flag,        "", "Гонка",             "Race",               pack(235, 235, 242), kDark,  false};
        case 34: return {VI::Bomb,        "", "Райдер",            "Ryder",              pack(52, 178, 92),   kWhite, true};
        case 35: return {VI::Save,        "", "Сохранение",        "Save Game",          pack(72, 174, 238),  kWhite, false};
        case 36: return {VI::Trophy,      "", "Школа",             "School",             pack(226, 176, 52),  kDark,  false};
        case 37: return {VI::HelpCircle,  "", "Задание",           "Mission",            pack(226, 184, 58),  kDark,  true};
        case 38: return {VI::Crown,       "", "Свит",              "Sweet",              pack(48, 186, 94),   kWhite, true};
        case 39: return {VI::PenTool,     "", "Тату-салон",        "Tattoo Parlor",      pack(158, 98, 212),  kWhite, false};
        case 40: return {VI::Leaf,        "", "Правда",            "The Truth",          pack(148, 196, 68),  kDark,  true};
        case 41: return {VI::MapPin,      "", "Точка маршрута",    "Waypoint",           pack(196, 114, 255), kWhite, true};
        case 42: return {VI::Briefcase,   "", "Торено",            "Toreno",             pack(72, 156, 224),  kWhite, true};
        case 43: return {VI::Swords,      "", "Триады",            "Triads",             pack(224, 68, 68),   kWhite, true};
        case 44: return {VI::Spade,       "", "Казино Триад",      "Triad Casino",       pack(224, 68, 68),   kWhite, true};
        case 45: return {VI::Shirt,       "", "Одежда",            "Clothing Store",     pack(68, 178, 148),  kWhite, false};
        case 46: return {VI::Glasses,     "", "Вузи",              "Woozie",             pack(218, 72, 72),   kWhite, true};
        case 47: return {VI::Bot,         "", "Зиро",              "Zero",               pack(88, 174, 236),  kWhite, true};
        case 48: return {VI::Music,       "", "Клуб",              "Club",               pack(198, 76, 184),  kWhite, false};
        case 49: return {VI::Martini,     "", "Бар",               "Bar",                pack(196, 128, 68),  kWhite, false};
        case 50: return {VI::Utensils,    "", "Ресторан",          "Restaurant",         pack(226, 142, 48),  kWhite, false};
        case 51: return {VI::Truck,       "", "Дальнобой",         "Trucking",           pack(168, 148, 112), kWhite, false};
        case 52: return {VI::Store,       "", "Магазин",           "Shop",               pack(68, 192, 108),  kWhite, false};
        case 53: return {VI::Flag,        "", "Старт гонки",       "Race Flag",          pack(238, 238, 245), kDark,  false};
        case 54: return {VI::Dumbbell,    "", "Спортзал",          "Gym",                pack(184, 192, 206), kDark,  false};
        case 55: return {VI::Car,         "", "Автосалон",         "Dealership",         pack(64, 168, 236),  kWhite, false};
        case 56: return {VI::Target,      "", "Угроза",            "Threat",             pack(228, 66, 66),   kWhite, false};
        case 57: return {VI::HelpCircle,  "", "Тайник",            "Mystery",            pack(226, 184, 58),  kDark,  false};
        case 58: return {VI::Users,       "", "Балласы",           "Ballas",             pack(166, 78, 224),  kWhite, false};
        case 59: return {VI::Users,       "", "Вагос",             "Vagos",              pack(232, 196, 52),  kDark,  false};
        case 60: return {VI::Users,       "", "Ацтеки",            "Aztecas",            pack(56, 188, 212),  kWhite, false};
        case 61: return {VI::Users,       "", "Рифа",              "Rifa",               pack(78, 142, 218),  kWhite, false};
        case 62: return {VI::Users,       "", "Гроув Стрит",       "Grove Street",       pack(52, 188, 92),   kWhite, false};
        case 63: return {VI::SprayCan,    "", "Перекраска",        "Pay 'n' Spray",      pack(236, 184, 52),  kDark,  false};
        default: return {VI::DoorOpen,    "", "Объект",            "Point of Interest",  pack(148, 162, 184), kDark,  false};
    }
}

// ============================================================================
// Live CEntryExit World Entrance & Yellow Teleport Marker Scanner
// Compatible with vanilla GTA SA, More Radar Blips, & Extended Interiors Enterable!
// ============================================================================
struct WorldEntranceMarker {
    float      x       = 0.0f;
    float      y       = 0.0f;
    float      z       = 0.0f;
    uint8_t    area    = 0;     // 0 = exterior-to-exterior yellow warp marker, >0 = interior ID
    BlipVisual visual{};
};

struct EntryExitScanner {
    static constexpr size_t kEntryExitStride = 0x3C; // Verified sizeof(CEntryExit) in GTA SA 1.0 US

    uint32_t lastScanMs = 0;
    std::vector<WorldEntranceMarker> markers;

    static bool HasPrefix(const char* name, const char* prefix) {
        return _strnicmp(name, prefix, std::strlen(prefix)) == 0;
    }

    static bool ContainsCI(const char* hay, const char* needle) {
        if (!hay || !needle || !needle[0]) return false;
        const size_t nLen = std::strlen(needle);
        for (const char* p = hay; *p; ++p) {
            if (_strnicmp(p, needle, nLen) == 0) return true;
        }
        return false;
    }

    static BlipVisual ClassifyEntryExit(const char* name, uint8_t targetArea) {
        using VI = modbus::VectorIcon;
        auto pack = [](uint8_t r, uint8_t g, uint8_t b, uint8_t a = 242u) -> uint32_t {
            return (static_cast<uint32_t>(r) << 24) | (static_cast<uint32_t>(g) << 16) |
                   (static_cast<uint32_t>(b) << 8)  | static_cast<uint32_t>(a);
        };
        const uint32_t kWhite = pack(252, 252, 255, 255);
        const uint32_t kDark  = pack(12, 14, 18, 255);

        // Exterior-to-exterior yellow teleport marker (e.g. skyscraper ground <-> roof elevator)
        if (targetArea == 0u) {
            return {VI::ArrowUpDown, "", "Желтый маркер", "Warp Marker", pack(238, 196, 48), kDark, false};
        }

        // Known GTA SA venue / interior prefixes (also covers Extended Interiors Enterable!)
        if (HasPrefix(name, "AMMUN"))                                       return GetBlipVisual(6, 0);
        if (HasPrefix(name, "FDBURG") || ContainsCI(name, "BURG"))          return GetBlipVisual(10, 0);
        if (HasPrefix(name, "FDCHICK") || ContainsCI(name, "CHICK"))        return GetBlipVisual(14, 0);
        if (HasPrefix(name, "FDPIZA") || ContainsCI(name, "PIZA"))          return GetBlipVisual(29, 0);
        if (ContainsCI(name, "DINER") || HasPrefix(name, "FDGAL") ||
            HasPrefix(name, "FDREST") || HasPrefix(name, "REST") ||
            HasPrefix(name, "FDDONUT") || ContainsCI(name, "CAFE") ||
            ContainsCI(name, "DONUT"))                                      return GetBlipVisual(50, 0);
        if (HasPrefix(name, "BARBER"))                                      return GetBlipVisual(7, 0);
        if (HasPrefix(name, "TATTO"))                                       return GetBlipVisual(39, 0);
        if (HasPrefix(name, "GYM"))                                         return GetBlipVisual(54, 0);
        if (HasPrefix(name, "CSCHP") || HasPrefix(name, "CSDESGN") ||
            HasPrefix(name, "CSEXL") || HasPrefix(name, "CSSPRT") ||
            HasPrefix(name, "LACS") || ContainsCI(name, "CLOTH") ||
            HasPrefix(name, "BINCO") || HasPrefix(name, "SUBURB") ||
            HasPrefix(name, "PROLAP") || HasPrefix(name, "ZIP") ||
            HasPrefix(name, "VICTIM") || HasPrefix(name, "DIDIER"))         return GetBlipVisual(45, 0);
        if (HasPrefix(name, "GENOTB") || HasPrefix(name, "OTB"))
            return {VI::Ticket, "", "Букмекерская", "Betting Shop", pack(72, 182, 128), kWhite, false};
        if (HasPrefix(name, "GAS") || HasPrefix(name, "FUEL") ||
            HasPrefix(name, "XMR") || ContainsCI(name, "PETROL"))
            return {VI::Fuel, "", "Заправка", "Gas Station", pack(232, 146, 44), kWhite, false};
        if (HasPrefix(name, "247") || HasPrefix(name, "SEXSHOP") ||
            ContainsCI(name, "SHOP") || HasPrefix(name, "ZERO") ||
            HasPrefix(name, "MALL"))                                        return GetBlipVisual(52, 0);
        if (HasPrefix(name, "CASIN") || HasPrefix(name, "TRICAS") ||
            HasPrefix(name, "MAFCAS") || HasPrefix(name, "CALIG"))          return GetBlipVisual(25, 0);
        if (HasPrefix(name, "STRIP") || HasPrefix(name, "LASTRIP") ||
            ContainsCI(name, "CLUB") || HasPrefix(name, "DANCE") ||
            HasPrefix(name, "JIZZY") || HasPrefix(name, "ALHAMB"))          return GetBlipVisual(48, 0);
        if (HasPrefix(name, "BAR1") || HasPrefix(name, "BAR2") ||
            ContainsCI(name, "BAR") || HasPrefix(name, "BIKERS") ||
            HasPrefix(name, "BROTH") || HasPrefix(name, "PLEAS"))           return GetBlipVisual(49, 0);
        if (HasPrefix(name, "POLICE") || HasPrefix(name, "LSPD") ||
            HasPrefix(name, "SFPD") || HasPrefix(name, "LVPD"))             return GetBlipVisual(30, 0);
        if (HasPrefix(name, "HOSP") || HasPrefix(name, "MED"))              return GetBlipVisual(22, 0);
        if (HasPrefix(name, "CARMOD") || HasPrefix(name, "MODSHP") ||
            HasPrefix(name, "LOWRID") || HasPrefix(name, "TRANSF"))         return GetBlipVisual(27, 0);
        if (HasPrefix(name, "DRIVS"))                                       return GetBlipVisual(26, 0);
        if (HasPrefix(name, "BOATS"))                                       return GetBlipVisual(9, 0);
        if (HasPrefix(name, "FLIGHT") || HasPrefix(name, "PILOT"))          return GetBlipVisual(5, 0);
        if (HasPrefix(name, "BIKES"))
            return {VI::Motorbike, "", "Мотошкола", "Bike School", pack(198, 96, 72), kWhite, false};
        if (HasPrefix(name, "HOTEL") || HasPrefix(name, "MOTEL") || HasPrefix(name, "SVHOT"))
            return {VI::Hotel, "", "Отель", "Hotel", pack(108, 152, 224), kWhite, false};
        if (HasPrefix(name, "STAD") || HasPrefix(name, "8TRACK") ||
            HasPrefix(name, "BLOOD") || HasPrefix(name, "KICK") ||
            HasPrefix(name, "DIRT") || HasPrefix(name, "ARENA"))
            return {VI::Trophy, "", "Стадион", "Stadium", pack(224, 176, 56), kDark, false};
        if (HasPrefix(name, "BANK") || HasPrefix(name, "ATRIUM") ||
            HasPrefix(name, "PLAN") || HasPrefix(name, "COURT") ||
            HasPrefix(name, "CITYH"))
            return {VI::Landmark, "", "Здание", "Public Building", pack(132, 168, 212), kDark, false};
        if (HasPrefix(name, "AIRP") || HasPrefix(name, "TERM"))
            return {VI::Plane, "", "Аэропорт", "Airport", pack(68, 156, 232), kWhite, false};
        if (HasPrefix(name, "SV") || HasPrefix(name, "SAVE") ||
            HasPrefix(name, "CJ_") || HasPrefix(name, "LAHS") ||
            HasPrefix(name, "SFHS") || HasPrefix(name, "VEGHS") ||
            HasPrefix(name, "HOUSE") || HasPrefix(name, "SAFE") ||
            HasPrefix(name, "MADD") || HasPrefix(name, "SWEET") ||
            HasPrefix(name, "RYDER") || HasPrefix(name, "SMOKE") ||
            HasPrefix(name, "OGLOC"))
            return {VI::House, "", "Дом", "House", pack(66, 186, 108), kWhite, false};
        if (HasPrefix(name, "WAREH") || HasPrefix(name, "FACT") ||
            HasPrefix(name, "GARAG") || HasPrefix(name, "CRACK") ||
            HasPrefix(name, "CARTER"))
            return {VI::Building, "", "Помещение", "Building", pack(116, 148, 186), kWhite, false};

        // Any other enterable interior (including Extended Interiors Enterable custom doors!)
        return {VI::DoorOpen, "", "Интерьер", "Interior", pack(78, 164, 178), kWhite, false};
    }

    static bool ValidateEntryExitPool(const sa::CPoolRaw* pool) {
        if (!pool || IsBadReadPtr(pool, sizeof(sa::CPoolRaw))) return false;
        if (pool->size < 64 || pool->size > 16384) return false;
        if (!pool->objects || !pool->byteMap) return false;
        if (IsBadReadPtr(pool->byteMap, static_cast<size_t>(pool->size))) return false;
        if (IsBadReadPtr(pool->objects, static_cast<size_t>(pool->size) * kEntryExitStride)) return false;

        int validCount = 0;
        const int checkLimit = std::min(pool->size, 512);
        for (int i = 0; i < checkLimit; ++i) {
            if ((pool->byteMap[i] & 0x80u) != 0u) continue;
            const uint8_t* ee = pool->objects + static_cast<size_t>(i) * kEntryExitStride;
            int printable = 0;
            for (int k = 0; k < 8 && ee[k] != 0; ++k) {
                if (ee[k] >= 0x20 && ee[k] <= 0x7E) ++printable;
                else { printable = -1; break; }
            }
            if (printable < 2) continue;
            const float l   = *reinterpret_cast<const float*>(ee + 0x08);
            const float b   = *reinterpret_cast<const float*>(ee + 0x0C);
            const float r   = *reinterpret_cast<const float*>(ee + 0x10);
            const float top = *reinterpret_cast<const float*>(ee + 0x14);
            const float ez  = *reinterpret_cast<const float*>(ee + 0x18);
            if (std::isfinite(l) && std::isfinite(b) && std::isfinite(r) && std::isfinite(top) && std::isfinite(ez) &&
                std::fabs(l) <= 3100.0f && std::fabs(r) <= 3100.0f &&
                std::fabs(b) <= 3100.0f && std::fabs(top) <= 3100.0f &&
                std::fabs(r - l) <= 120.0f && std::fabs(top - b) <= 120.0f &&
                ez >= -120.0f && ez <= 2200.0f)
            {
                if (++validCount >= 8) return true;
            }
        }
        return false;
    }

    static const sa::CPoolRaw* ResolveEntryExitPool(uintptr_t& outPtrAddr) {
        outPtrAddr = 0;
        // 1. Inspect CEntryExitManager::GetEntryExit (0x0043EF00) for mov reg, [mp_poolEntryExits]
        //    Automatically follows Limit Adjuster pool relocations too!
        const uint8_t* fn = reinterpret_cast<const uint8_t*>(0x0043EF00);
        if (!IsBadReadPtr(fn, 24)) {
            for (int i = 0; i < 18; ++i) {
                uintptr_t candAddr = 0;
                if (fn[i] == 0xA1u) {
                    candAddr = *reinterpret_cast<const uintptr_t*>(fn + i + 1);
                } else if (fn[i] == 0x8Bu && (fn[i + 1] & 0xC7u) == 0x05u) {
                    candAddr = *reinterpret_cast<const uintptr_t*>(fn + i + 2);
                }
                if (candAddr >= 0x00400000u && candAddr < 0x7FFF0000u && !IsBadReadPtr(reinterpret_cast<const void*>(candAddr), 4)) {
                    const auto* p = *reinterpret_cast<const sa::CPoolRaw* const*>(candAddr);
                    if (ValidateEntryExitPool(p)) {
                        outPtrAddr = candAddr;
                        return p;
                    }
                }
            }
        }

        // 2. Scan CEntryExitManager static globals (0x0096A7A0 .. 0x0096A810) for CPool<CEntryExit>*
        for (uintptr_t addr = 0x0096A7A0u; addr <= 0x0096A810u; addr += 4u) {
            if (IsBadReadPtr(reinterpret_cast<const void*>(addr), 4)) continue;
            const auto* p = *reinterpret_cast<const sa::CPoolRaw* const*>(addr);
            if (ValidateEntryExitPool(p)) {
                outPtrAddr = addr;
                return p;
            }
        }
        return nullptr;
    }

    void Refresh(bool force = false) {
        const uint32_t nowMs = GetTickCount();
        if (!force && lastScanMs != 0 && (nowMs - lastScanMs) < 1500u) return;
        lastScanMs = nowMs;
        markers.clear();

        uintptr_t poolPtrAddr = 0;
        const sa::CPoolRaw* pool = ResolveEntryExitPool(poolPtrAddr);

        static bool s_loggedOnce = false;
        int dbgLogged = s_loggedOnce ? 99 : 0;
        if (pool) {
            const int limit = std::min(pool->size, 8192);
            markers.reserve(400);

            for (int i = 0; i < limit; ++i) {
                if ((pool->byteMap[i] & 0x80u) != 0u) continue;
                const uint8_t* ee = pool->objects + static_cast<size_t>(i) * kEntryExitStride;

                const uint16_t flags = *reinterpret_cast<const uint16_t*>(ee + 0x30);
                if ((flags & 0x8000u) != 0u) continue; // DELETE_ENEX
                if ((flags & 0x4000u) == 0u) continue; // !ENABLE_ACCESS (locked / no yellow cone in world)
                if ((flags & 0x1000u) != 0u) continue; // BURGLARY_ACCESS (burglary-only houses)

                // Only outdoor entrances (ee->m_nArea is the area THIS marker sits in: 0 = exterior!)
                const uint8_t ownArea = ee[0x32];
                if (ownArea != 0u) continue;

                const float l   = *reinterpret_cast<const float*>(ee + 0x08);
                const float b   = *reinterpret_cast<const float*>(ee + 0x0C);
                const float r   = *reinterpret_cast<const float*>(ee + 0x10);
                const float top = *reinterpret_cast<const float*>(ee + 0x14);
                const float ez  = *reinterpret_cast<const float*>(ee + 0x18);
                if (!std::isfinite(l) || !std::isfinite(b) || !std::isfinite(r) || !std::isfinite(top) || !std::isfinite(ez)) {
                    continue;
                }
                const float ex = (l + r) * 0.5f;
                const float ey = (b + top) * 0.5f;
                if (std::fabs(ex) > 3050.0f || std::fabs(ey) > 3050.0f || ez <= -40.0f || ez >= 750.0f) {
                    continue;
                }

                // Follow m_pLink (+0x38): for linked interior doors, ee->m_vecExitPos is the street return point,
                // while link->m_nArea (> 0) and link->m_vecExitPos are the actual destination interior!
                const uint8_t* link = *reinterpret_cast<const uint8_t* const*>(ee + 0x38);
                uint8_t targetArea = 0u;
                const uint8_t* nameSrc = ee;
                if (link && !IsBadReadPtr(link, kEntryExitStride)) {
                    targetArea = link[0x32];
                    if (ee[0x00] == '\0' && link[0x00] != '\0') nameSrc = link;
                }

                if (targetArea == 0u) {
                    const float ox = *reinterpret_cast<const float*>(ee + 0x20);
                    const float oy = *reinterpret_cast<const float*>(ee + 0x24);
                    const float oz = *reinterpret_cast<const float*>(ee + 0x28);
                    const bool  exitValid = std::isfinite(ox) && std::isfinite(oy) && std::isfinite(oz);
                    if (!exitValid) continue;
                    if (oz >= 750.0f || oz <= -40.0f) {
                        // Direct unlinked entrance into an interior
                        targetArea = 1u;
                    } else {
                        // Exterior-to-exterior yellow warp marker (e.g. skyscraper ground <-> roof elevator)
                        const float d3 = std::sqrt((ox - ex) * (ox - ex) + (oy - ey) * (oy - ey) + (oz - ez) * (oz - ez));
                        if (d3 < 6.0f) continue;
                    }
                }

                // Deduplicate paired/adjacent entrances within 4.5m
                bool dup = false;
                for (const auto& m : markers) {
                    const float dx = m.x - ex;
                    const float dy = m.y - ey;
                    if (dx * dx + dy * dy < 20.25f) {
                        dup = true;
                        break;
                    }
                }
                if (dup) continue;

                char nameBuf[9] = {};
                std::memcpy(nameBuf, nameSrc + 0x00, 8);
                nameBuf[8] = '\0';

                WorldEntranceMarker mk{};
                mk.x      = ex;
                mk.y      = ey;
                mk.z      = ez;
                mk.area   = targetArea;
                mk.visual = ClassifyEntryExit(nameBuf, targetArea);
                markers.push_back(mk);

                if (dbgLogged < 8) {
                    ++dbgLogged;
                    modlog::Info("[WorldMap] EnEx[%d] '%s' pos=(%.1f,%.1f,%.1f) flags=0x%04X link=%p targetArea=%u -> %s",
                                 i, nameBuf, ex, ey, ez, flags, static_cast<const void*>(link),
                                 static_cast<unsigned>(targetArea), mk.visual.nameEng);
                }
            }
        }

        // Bomb Shops (8-Ball Autos El Corona LS & Welding & Weddings Redsands East LV — live CGarages + exact fallback!)
        {
            const BlipVisual bombVis{
                modbus::VectorIcon::Bomb, "", "Минирование авто", "Bomb Shop",
                (212u << 24) | (54u << 16) | (48u << 8) | 250u,
                (252u << 24) | (252u << 16) | (255u << 8) | 255u,
                false
            };
            auto addBombShop = [&](float bx, float by, float bz) {
                if (!std::isfinite(bx) || !std::isfinite(by) || !std::isfinite(bz)) return;
                if (std::fabs(bx) > 3050.0f || std::fabs(by) > 3050.0f) return;
                for (const auto& m : markers) {
                    const float dx = m.x - bx;
                    const float dy = m.y - by;
                    if (dx * dx + dy * dy < 625.0f) return;
                }
                markers.push_back({bx, by, bz, 1u, bombVis});
            };

            const int32_t numGarages = sa::garages::GetCount();
            for (int32_t i = 0; i < numGarages; ++i) {
                const uint8_t* g = sa::garages::GetGarageAt(i);
                if (!g) continue;
                const uint8_t gtype = g[0x4C]; // 2=BOMBSHOP1, 3=BOMBSHOP2, 4=BOMBSHOP3
                if (gtype < 2u || gtype > 4u) continue;
                const float gx  = *reinterpret_cast<const float*>(g + 0x00);
                const float gy  = *reinterpret_cast<const float*>(g + 0x04);
                const float gz  = *reinterpret_cast<const float*>(g + 0x08);
                const float dx1 = *reinterpret_cast<const float*>(g + 0x0C);
                const float dy1 = *reinterpret_cast<const float*>(g + 0x10);
                const float dx2 = *reinterpret_cast<const float*>(g + 0x14);
                const float dy2 = *reinterpret_cast<const float*>(g + 0x18);
                addBombShop(gx + (dx1 + dx2) * 0.5f, gy + (dy1 + dy2) * 0.5f, gz);
            }

            // Guaranteed fallback for San Andreas's 2 Bomb Shops (El Corona LS & Redsands East LV)
            addBombShop(1848.8f, -1856.3f, 13.4f); // 8-Ball Autos (El Corona, Los Santos)
            addBombShop(2006.1f,  2310.7f, 10.8f); // Welding & Weddings (Redsands East, Las Venturas)
        }

        // Outdoor San Andreas Gas Stations (no native CEntryExit doors — auto-deduplicated with enex & More Radar Blips!)
        {
            struct GasPos { float x, y, z; };
            static constexpr GasPos kGasStations[] = {
                { 1940.5f, -1772.9f, 13.4f}, // Idlewood (LS)
                { 1004.0f,  -939.5f, 42.2f}, // Mulholland (LS)
                {  656.5f,  -565.0f, 16.3f}, // Dillimore
                { 1381.9f,   459.2f, 20.3f}, // Montgomery
                {-1605.7f, -2714.4f, 48.5f}, // Whetstone / Angel Pine
                {-2244.1f, -2560.6f, 31.9f}, // Angel Pine
                {-1675.9f,   413.5f,  7.2f}, // Easter Basin (SF)
                {-2408.8f,   976.1f, 45.3f}, // Juniper Hollow (SF)
                {-1471.5f,  1864.2f, 32.6f}, // Tierra Robada
                { -736.9f,  2744.2f, 47.2f}, // El Quebrados
                {   70.1f,  1218.7f, 18.8f}, // Fort Carson
                {  612.0f,  1694.7f,  7.0f}, // Bone County
                { 2115.2f,   920.1f, 10.8f}, // Come-A-Lot (LV)
                { 2202.2f,  2474.3f, 10.8f}, // Emerald Isle (LV)
                { 2639.9f,  1106.2f, 10.8f}, // Strip South (LV)
                { 1596.0f,  2199.5f, 10.8f}  // Redsands (LV)
            };
            const BlipVisual gasVis{
                modbus::VectorIcon::Fuel, "", "Заправка", "Gas Station",
                (232u << 24) | (146u << 16) | (44u << 8) | 246u,
                (252u << 24) | (252u << 16) | (255u << 8) | 255u,
                false
            };
            for (const auto& g : kGasStations) {
                bool dup = false;
                for (const auto& m : markers) {
                    const float dx = m.x - g.x;
                    const float dy = m.y - g.y;
                    if (dx * dx + dy * dy < 625.0f) { dup = true; break; }
                }
                if (!dup) {
                    markers.push_back({g.x, g.y, g.z, 1u, gasVis});
                }
            }
        }

        if (!s_loggedOnce) {
            s_loggedOnce = true;
            modlog::Info("[WorldMap] EntryExit pool @ 0x%08X -> %p (size=%d), total markers=%zu.",
                         static_cast<uint32_t>(poolPtrAddr),
                         static_cast<const void*>(pool),
                         pool ? pool->size : -1,
                         markers.size());
        }
    }
};

inline EntryExitScanner& GetEntryExits() {
    static EntryExitScanner s;
    return s;
}

// ============================================================================
// Live 100% Collectibles & Utility Pickups Scanner
// Tags (100), Oysters (50), Horseshoes (50), Snapshots (50), Stunt Jumps (70),
// Police Bribes, Health, Armor & Street Weapons — collected items auto-hide!
// ============================================================================
struct WorldCollectible {
    float      x           = 0.0f;
    float      y           = 0.0f;
    float      z           = 0.0f;
    bool       isMinorUtil = false; // true = Health/Armor/Weapon/Indoor utility
    bool       isIndoor    = false; // true = inside an interior (Z >= 750 or Z <= -60)
    BlipVisual visual{};
};

struct CollectibleScanner {
    static constexpr size_t kStuntJumpStride = 0x44; // Verified sizeof(CStuntJump) in GTA SA 1.0 US

    uint32_t lastScanMs = 0;
    std::vector<WorldCollectible> items;

    static bool ValidateStuntPool(const sa::CPoolRaw* pool) {
        if (!pool || IsBadReadPtr(pool, sizeof(sa::CPoolRaw))) return false;
        if (pool->size < 64 || pool->size > 1024) return false;
        if (!pool->objects || !pool->byteMap) return false;
        if (IsBadReadPtr(pool->byteMap, static_cast<size_t>(pool->size))) return false;
        if (IsBadReadPtr(pool->objects, static_cast<size_t>(pool->size) * kStuntJumpStride)) return false;

        int valid = 0;
        const int lim = std::min(pool->size, 256);
        for (int i = 0; i < lim; ++i) {
            if ((pool->byteMap[i] & 0x80u) != 0u) continue;
            const uint8_t* sj = pool->objects + static_cast<size_t>(i) * kStuntJumpStride;
            const float x0 = *reinterpret_cast<const float*>(sj + 0x00);
            const float y0 = *reinterpret_cast<const float*>(sj + 0x04);
            const float z0 = *reinterpret_cast<const float*>(sj + 0x08);
            const float x1 = *reinterpret_cast<const float*>(sj + 0x0C);
            const float y1 = *reinterpret_cast<const float*>(sj + 0x10);
            const float z1 = *reinterpret_cast<const float*>(sj + 0x14);
            const int32_t reward = *reinterpret_cast<const int32_t*>(sj + 0x3C);
            if (std::isfinite(x0) && std::isfinite(y0) && std::isfinite(z0) &&
                std::isfinite(x1) && std::isfinite(y1) && std::isfinite(z1) &&
                std::fabs(x0) <= 3100.0f && std::fabs(y0) <= 3100.0f &&
                std::fabs(x1 - x0) <= 120.0f && std::fabs(y1 - y0) <= 120.0f &&
                z0 >= -50.0f && z0 <= 600.0f &&
                reward >= 100 && reward <= 10000)
            {
                if (++valid >= 5) return true;
            }
        }
        return false;
    }

    static const sa::CPoolRaw* ResolveStuntJumpPool() {
        for (uintptr_t addr = 0x00A9A870u; addr <= 0x00A9A8B8u; addr += 4u) {
            if (IsBadReadPtr(reinterpret_cast<const void*>(addr), 4)) continue;
            const auto* p = *reinterpret_cast<const sa::CPoolRaw* const*>(addr);
            if (ValidateStuntPool(p)) return p;
        }
        return nullptr;
    }

    void Refresh(bool force = false) {
        const uint32_t nowMs = GetTickCount();
        if (!force && lastScanMs != 0 && (nowMs - lastScanMs) < 1200u) return;
        lastScanMs = nowMs;
        items.clear();
        items.reserve(450);

        auto pack = [](uint8_t r, uint8_t g, uint8_t b, uint8_t a = 246u) -> uint32_t {
            return (static_cast<uint32_t>(r) << 24) | (static_cast<uint32_t>(g) << 16) |
                   (static_cast<uint32_t>(b) << 8)  | static_cast<uint32_t>(a);
        };
        const uint32_t kWhite = pack(252, 252, 255, 255);
        const uint32_t kDark  = pack(12, 14, 18, 255);
        using VI = modbus::VectorIcon;

        const BlipVisual visTag       {VI::Brush,      "", "Граффити",          "Gang Tag",     pack(56, 198, 96),   kWhite, false};
        const BlipVisual visOyster    {VI::Shell,      "", "Ракушка",           "Oyster",       pack(44, 192, 214),  kWhite, false};
        const BlipVisual visHorseshoe {VI::Magnet,     "", "Подкова",           "Horseshoe",    pack(236, 188, 48),  kDark,  false};
        const BlipVisual visSnapshot  {VI::Camera,     "", "Снимок",            "Snapshot",     pack(150, 98, 232),  kWhite, false};
        const BlipVisual visStunt     {VI::ChevronsUp, "", "Уникальный прыжок", "Stunt Jump",   pack(238, 132, 42),  kWhite, false};
        const BlipVisual visBribe     {VI::StarFilled, "", "Снижение розыска",  "Police Bribe", pack(56, 152, 246),  kWhite, false};
        const BlipVisual visHealth    {VI::Heart,      "", "Аптечка",           "Health",       pack(64, 206, 98),   kWhite, false};
        const BlipVisual visArmor     {VI::Shield,     "", "Бронежилет",        "Body Armor",   pack(72, 168, 242),  kWhite, false};
        const BlipVisual visWeapon    {VI::Weapon,     "", "Оружие",            "Weapon",       pack(232, 172, 52),  kDark,  false};
        const BlipVisual visWardrobe  {VI::Shirt,      "", "Гардероб",          "Wardrobe",     pack(68, 178, 148),  kWhite, false};
        const BlipVisual visSave      {VI::Save,       "", "Сохранение",        "Save Game",    pack(72, 174, 238),  kWhite, false};

        // 1. Unsprayed Gang Tags (CTagManager::ms_tagDesc @ 0x00A9A8C0, count @ 0x00A9AD70)
        {
            const int32_t numTags = std::clamp(*reinterpret_cast<const int32_t*>(0x00A9AD70), 0, 150);
            const uint8_t* tagArr = reinterpret_cast<const uint8_t*>(0x00A9A8C0);
            for (int32_t i = 0; i < numTags; ++i) {
                const uint8_t* td    = tagArr + static_cast<size_t>(i) * 8u;
                const uint8_t* ent   = *reinterpret_cast<const uint8_t* const*>(td + 0x00);
                const uint8_t  alpha = td[0x04];
                if (!ent || alpha > 228u || IsBadReadPtr(ent, 0x38)) continue; // Already sprayed (>228)

                float tx = 0.0f, ty = 0.0f, tz = 0.0f;
                const auto* mat = *reinterpret_cast<const sa::CMatrix* const*>(ent + 0x14);
                if (mat && !IsBadReadPtr(mat, sizeof(sa::CMatrix))) {
                    tx = mat->pos.x; ty = mat->pos.y; tz = mat->pos.z;
                } else {
                    tx = *reinterpret_cast<const float*>(ent + 0x04);
                    ty = *reinterpret_cast<const float*>(ent + 0x08);
                    tz = *reinterpret_cast<const float*>(ent + 0x0C);
                }
                if (std::isfinite(tx) && std::isfinite(ty) && std::isfinite(tz) &&
                    std::fabs(tx) <= 3050.0f && std::fabs(ty) <= 3050.0f && tz > -40.0f && tz < 750.0f)
                {
                    items.push_back({tx, ty, tz, false, false, visTag});
                }
            }
        }

        // 2. Uncollected Pickups: Oysters (953), Horseshoes (954), Snapshots (1253), Police Bribes (1247),
        //    Health (1240), Armor (1242), Weapons (321..372), plus Indoor Wardrobe (1275) & Save Disk (1277)
        {
            const uint8_t* pickupBase = reinterpret_cast<const uint8_t*>(0x009788C0);
            for (int i = 0; i < 620; ++i) {
                const uint8_t* pk = pickupBase + static_cast<size_t>(i) * 0x20u;
                const uint8_t ptype = pk[0x1C];
                const uint8_t pflag = pk[0x1D];
                if (ptype == 0u || (pflag & 0x01u) != 0u) continue;

                const int16_t model = *reinterpret_cast<const int16_t*>(pk + 0x18);
                const float px = static_cast<float>(*reinterpret_cast<const int16_t*>(pk + 0x10)) * 0.125f;
                const float py = static_cast<float>(*reinterpret_cast<const int16_t*>(pk + 0x12)) * 0.125f;
                const float pz = static_cast<float>(*reinterpret_cast<const int16_t*>(pk + 0x14)) * 0.125f;
                if (std::fabs(px) > 3050.0f || std::fabs(py) > 3050.0f || pz <= -200.0f || pz >= 2200.0f) continue;

                const bool indoor = (pz >= 750.0f || pz <= -60.0f);
                if (model == 953) {
                    items.push_back({px, py, pz, false, indoor, visOyster});
                } else if (model == 954) {
                    items.push_back({px, py, pz, false, indoor, visHorseshoe});
                } else if (model == 1253) {
                    items.push_back({px, py, pz, false, indoor, visSnapshot});
                } else if (model == 1247) {
                    items.push_back({px, py, pz, false, indoor, visBribe});
                } else if (model == 1240) {
                    items.push_back({px, py, pz, true, indoor, visHealth});
                } else if (model == 1242) {
                    items.push_back({px, py, pz, true, indoor, visArmor});
                } else if (model == 1275) {
                    items.push_back({px, py, pz, true, indoor, visWardrobe});
                } else if (model == 1277) {
                    items.push_back({px, py, pz, true, indoor, visSave});
                } else if (model >= 321 && model <= 372) {
                    items.push_back({px, py, pz, true, indoor, visWeapon});
                }
            }
        }

        // 3. Uncompleted Unique Stunt Jumps (CStuntJumpManager::mp_poolStuntJumps)
        if (const sa::CPoolRaw* sjPool = ResolveStuntJumpPool()) {
            const int lim = std::min(sjPool->size, 512);
            for (int i = 0; i < lim; ++i) {
                if ((sjPool->byteMap[i] & 0x80u) != 0u) continue;
                const uint8_t* sj = sjPool->objects + static_cast<size_t>(i) * kStuntJumpStride;
                if (sj[0x40] != 0u) continue; // Already completed!
                const float x0 = *reinterpret_cast<const float*>(sj + 0x00);
                const float y0 = *reinterpret_cast<const float*>(sj + 0x04);
                const float z0 = *reinterpret_cast<const float*>(sj + 0x08);
                const float x1 = *reinterpret_cast<const float*>(sj + 0x0C);
                const float y1 = *reinterpret_cast<const float*>(sj + 0x10);
                const float z1 = *reinterpret_cast<const float*>(sj + 0x14);
                const float cx = (x0 + x1) * 0.5f;
                const float cy = (y0 + y1) * 0.5f;
                const float cz = (z0 + z1) * 0.5f;
                if (std::isfinite(cx) && std::isfinite(cy) && std::isfinite(cz) &&
                    std::fabs(cx) <= 3050.0f && std::fabs(cy) <= 3050.0f && cz > -40.0f && cz < 600.0f)
                {
                    items.push_back({cx, cy, cz, false, false, visStunt});
                }
            }
        }
    }
};

inline CollectibleScanner& GetCollectibles() {
    static CollectibleScanner s;
    return s;
}

} // namespace sa_map
