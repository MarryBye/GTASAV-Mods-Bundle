#include "ped_physics.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <windows.h>

#include "integrations/sacoop.hpp"
#include "log.hpp"
#include "memory.hpp"
#include "mod_bus.hpp"
#include "phys_config.hpp"

namespace gta5phys::ped {

namespace {

constexpr float kPi    = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr int   kMaxBones = 96;
constexpr int   kMaxTrackedPeds = 48;

// Verified RenderWare / GTA SA 1.0 US bone IDs
// Note: CJ (player.dff) skips bone ID 2 (goes 1=Pelvis -> 3=Spine1 -> 4=Neck -> 5=Head),
// while many NPC/custom DFFs include ID 2. We resolve safely with automatic fallbacks!
constexpr int32_t BONE_PELVIS     = 1;
constexpr int32_t BONE_SPINE      = 2;
constexpr int32_t BONE_SPINE1     = 3;
constexpr int32_t BONE_NECK       = 4;
constexpr int32_t BONE_HEAD       = 5;
constexpr int32_t BONE_L_CLAVICLE = 31;
constexpr int32_t BONE_L_UPPERARM = 32;
constexpr int32_t BONE_R_CLAVICLE = 21;
constexpr int32_t BONE_R_UPPERARM = 22;
constexpr int32_t BONE_R_FOREARM  = 23;
constexpr int32_t BONE_R_HAND     = 24;
constexpr int32_t BONE_L_THIGH    = 41;
constexpr int32_t BONE_L_CALF     = 42;
constexpr int32_t BONE_L_FOOT     = 43;
constexpr int32_t BONE_L_TOE      = 44;
constexpr int32_t BONE_R_THIGH    = 51;
constexpr int32_t BONE_R_CALF     = 52;
constexpr int32_t BONE_R_FOOT     = 53;
constexpr int32_t BONE_R_TOE      = 54;

// Verified RenderWare 3.6 RpHAnimNodeInfo (16 bytes, stride 0x10 @ 0x007C51BE)
struct RpHAnimNodeInfo {
    int32_t  nodeID;
    int32_t  nodeIndex;
    int32_t  flags; // bit 0 = POP (0x01), bit 1 = PUSH (0x02) — verified @ 0x007C55A0
    void*    pFrame;
};
static_assert(sizeof(RpHAnimNodeInfo) == 16, "RpHAnimNodeInfo must be 16 bytes");

// Verified GTA SA 1.0 US native bindings
inline void* GetAnimHierarchyFromSkinClump(void* clump) {
    if (!clump) return nullptr;
    return reinterpret_cast<void*(__cdecl*)(void*)>(0x00734A40)(clump);
}
inline int32_t RpHAnimIDGetIndex(void* hier, int32_t boneId) {
    if (!hier) return -1;
    return reinterpret_cast<int32_t(__cdecl*)(void*, int32_t)>(0x007C51A0)(hier, boneId);
}
inline sa::CMatrix* RpHAnimHierarchyGetMatrixArray(void* hier) {
    if (!hier) return nullptr;
    return reinterpret_cast<sa::CMatrix*(__cdecl*)(void*)>(0x007C5120)(hier);
}

struct ResolvedPedBones {
    int pelvis    = -1;
    int spine     = -1;
    int spine1    = -1;
    int neck      = -1;
    int head      = -1;
    int rClavicle = -1;
    int rUpperArm = -1;
    int rForearm  = -1;
    int rHand     = -1;
    int lThigh = -1, lCalf = -1, lFoot = -1;
    int rThigh = -1, rCalf = -1, rFoot = -1;
};

inline int FindBoneFallback(void* hier, int32_t id1, int32_t id2 = -1, int32_t id3 = -1, int32_t id4 = -1) {
    int idx = RpHAnimIDGetIndex(hier, id1);
    if (idx >= 0) return idx;
    if (id2 >= 0) { idx = RpHAnimIDGetIndex(hier, id2); if (idx >= 0) return idx; }
    if (id3 >= 0) { idx = RpHAnimIDGetIndex(hier, id3); if (idx >= 0) return idx; }
    if (id4 >= 0) { idx = RpHAnimIDGetIndex(hier, id4); if (idx >= 0) return idx; }
    return -1;
}

inline bool ResolvePedBones(void* hier, ResolvedPedBones& b) {
    b.pelvis = FindBoneFallback(hier, BONE_PELVIS, BONE_SPINE);
    b.neck   = FindBoneFallback(hier, BONE_NECK);
    b.head   = FindBoneFallback(hier, BONE_HEAD, 6, 7, 8);

    const int rawSpine  = RpHAnimIDGetIndex(hier, BONE_SPINE);
    const int rawSpine1 = RpHAnimIDGetIndex(hier, BONE_SPINE1);
    if (rawSpine >= 0) {
        b.spine  = rawSpine;
        b.spine1 = (rawSpine1 >= 0 && rawSpine1 != rawSpine) ? rawSpine1 : -1;
    } else {
        // CJ player.dff skeleton: 1 (Pelvis) -> 3 (Spine1) -> 4 (Neck) -> 5 (Head)
        b.spine  = rawSpine1;
        b.spine1 = -1;
    }

    b.rClavicle = FindBoneFallback(hier, BONE_R_CLAVICLE);
    b.rUpperArm = FindBoneFallback(hier, BONE_R_UPPERARM);
    b.rForearm  = FindBoneFallback(hier, BONE_R_FOREARM);
    b.rHand     = FindBoneFallback(hier, BONE_R_HAND);

    b.lThigh = FindBoneFallback(hier, BONE_L_THIGH);
    b.lCalf  = FindBoneFallback(hier, BONE_L_CALF);
    b.lFoot  = FindBoneFallback(hier, BONE_L_FOOT, BONE_L_TOE);
    b.rThigh = FindBoneFallback(hier, BONE_R_THIGH);
    b.rCalf  = FindBoneFallback(hier, BONE_R_CALF);
    b.rFoot  = FindBoneFallback(hier, BONE_R_FOOT, BONE_R_TOE);

    return (b.pelvis >= 0 && b.spine >= 0 && b.head >= 0 &&
            b.lThigh >= 0 && b.lCalf >= 0 && b.lFoot >= 0 &&
            b.rThigh >= 0 && b.rCalf >= 0 && b.rFoot >= 0);
}

bool g_loggedPlayerBones = false;
inline bool GetWaterLevelNoWaves(float x, float y, float z, float& outWaterZ) {
    using Fn = bool(__cdecl*)(float, float, float, float*, float*, float*);
    return reinterpret_cast<Fn>(0x006E8580)(x, y, z, &outWaterZ, nullptr, nullptr);
}

// ============================================================================
// Clean 3D Vector & Rodrigues Rotation Helpers (Gimbal-Lock Free)
// ============================================================================
inline float Dot(const sa::CVector& a, const sa::CVector& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline sa::CVector Cross(const sa::CVector& a, const sa::CVector& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}
inline sa::CVector Normalize(const sa::CVector& v, const sa::CVector& fallback = {0.0f, 0.0f, 1.0f}) {
    float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (!std::isfinite(len) || len < 1e-5f) return fallback;
    float inv = 1.0f / len;
    return {v.x * inv, v.y * inv, v.z * inv};
}
inline float WrapAngle(float a) {
    while (a >  kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}
inline float SmoothStep(float edge0, float edge1, float x) {
    float t = std::clamp((x - edge0) / std::max(1e-5f, edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Rodrigues vector rotation around unit axis by angleRad
inline sa::CVector RotateVec(const sa::CVector& v, const sa::CVector& unitAxis, float angleRad) {
    if (std::fabs(angleRad) < 1e-5f) return v;
    float c = std::cos(angleRad);
    float s = std::sin(angleRad);
    sa::CVector kxv = Cross(unitAxis, v);
    float kdv = Dot(unitAxis, v);
    return {
        v.x * c + kxv.x * s + unitAxis.x * kdv * (1.0f - c),
        v.y * c + kxv.y * s + unitAxis.y * kdv * (1.0f - c),
        v.z * c + kxv.z * s + unitAxis.z * kdv * (1.0f - c)
    };
}

inline void RotateMatrixAroundPivot(sa::CMatrix& m, const sa::CVector& pivot,
                                    const sa::CVector& unitAxis, float angleRad)
{
    if (std::fabs(angleRad) < 1e-5f) return;
    m.right = RotateVec(m.right, unitAxis, angleRad);
    m.up    = RotateVec(m.up,    unitAxis, angleRad);
    m.at    = RotateVec(m.at,    unitAxis, angleRad);
    sa::CVector rel = m.pos - pivot;
    m.pos = pivot + RotateVec(rel, unitAxis, angleRad);
}

// Minimal axis-angle taking unit vector 'from' to unit vector 'to'
inline bool ComputeFromToRotation(const sa::CVector& fromU, const sa::CVector& toU,
                                  sa::CVector& outAxis, float& outAngle, float maxAngleRad = kPi)
{
    float d = std::clamp(Dot(fromU, toU), -1.0f, 1.0f);
    if (d > 0.99995f) return false;
    sa::CVector ax = Cross(fromU, toU);
    float len = std::sqrt(ax.x * ax.x + ax.y * ax.y + ax.z * ax.z);
    if (len < 1e-5f) return false;
    outAxis  = {ax.x / len, ax.y / len, ax.z / len};
    outAngle = std::clamp(std::acos(d), -maxAngleRad, maxAngleRad);
    return std::fabs(outAngle) > 1e-4f;
}

// Reconstruct exact bone parent table using verified RpHAnimNodeInfo push/pop flags (0x007C55A0)
inline int BuildParentTable(void* hier, int parentOut[kMaxBones]) {
    int32_t numNodes = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(hier) + 0x04);
    const auto* nodes = *reinterpret_cast<const RpHAnimNodeInfo* const*>(
        reinterpret_cast<const uint8_t*>(hier) + 0x10);
    if (!nodes || numNodes <= 0) return 0;
    if (numNodes > kMaxBones) numNodes = kMaxBones;

    int stack[64];
    int sp = 0;
    int curParent = -1;
    for (int i = 0; i < numNodes; ++i) {
        parentOut[i] = curParent;
        uint32_t fl = static_cast<uint32_t>(nodes[i].flags) & 3u;
        switch (fl) {
            case 0: // Chain link -> next node is child of i
                curParent = i;
                break;
            case 1: // POP -> leaf node, pop saved parent
                curParent = (sp > 0) ? stack[--sp] : -1;
                break;
            case 2: // PUSH -> push current parent, then descend into i
                if (sp < 64) stack[sp++] = curParent;
                curParent = i;
                break;
            case 3: // PUSH | POP -> leaf sibling, keep current parent
                break;
        }
    }
    return numNodes;
}

inline bool IsInSubtree(int nodeIdx, int rootIdx, const int parentTable[kMaxBones]) {
    int cur = nodeIdx;
    int guard = 0;
    while (cur >= 0 && cur < kMaxBones && guard++ < 64) {
        if (cur == rootIdx) return true;
        cur = parentTable[cur];
    }
    return false;
}

inline void RotateSubtree(sa::CMatrix* mats, int numNodes, const int parentTable[kMaxBones],
                          int rootIdx, const sa::CVector& unitAxis, float angleRad)
{
    if (rootIdx < 0 || rootIdx >= numNodes || std::fabs(angleRad) < 1e-4f) return;
    const sa::CVector pivot = mats[rootIdx].pos;
    for (int i = 0; i < numNodes; ++i) {
        if (IsInSubtree(i, rootIdx, parentTable)) {
            RotateMatrixAroundPivot(mats[i], pivot, unitAxis, angleRad);
        }
    }
}

inline void TranslateSubtree(sa::CMatrix* mats, int numNodes, const int parentTable[kMaxBones],
                             int rootIdx, const sa::CVector& delta)
{
    if (rootIdx < 0 || rootIdx >= numNodes) return;
    for (int i = 0; i < numNodes; ++i) {
        if (IsInSubtree(i, rootIdx, parentTable)) {
            mats[i].pos.x += delta.x;
            mats[i].pos.y += delta.y;
            mats[i].pos.z += delta.z;
        }
    }
}

// ============================================================================
// Per-Ped Smoothed Kinematics & Foot-IK State Cache
// ============================================================================
struct PedKinematicsState {
    bool      inUse         = false;
    sa::CPed* ped           = nullptr;
    int32_t   handle        = -1;
    uint32_t  lastFrame     = 0;
    uint32_t  lastTickMs    = 0;

    // Smoothed Foot-IK state
    float       ikMasterWeight    = 0.0f;
    float       pelvisDropZ       = 0.0f;
    float       footTargetZ[2]    = {0.0f, 0.0f};
    bool        footValid[2]      = {false, false};
    sa::CVector footNorm[2]       = {{0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f}};

    // Smoothed procedural upper-body state
    float       prevYaw           = 0.0f;
    bool        yawInited         = false;
    float       smoothYawRate     = 0.0f;
    float       prevFwdSpeed      = 0.0f;
    float       smoothLeanRoll    = 0.0f;
    float       smoothLeanPitch   = 0.0f;
    float       smoothRpgPitch    = 0.0f;
    float       smoothSlopePitch  = 0.0f;
    float       smoothSlopeSigned = 0.0f;
    float       smoothHeadYaw     = 0.0f;
    float       smoothHeadPitch   = 0.0f;
    float       breathPhase       = 0.0f;
    float       idlePhase         = 0.0f;
    float       idleWeight        = 0.0f;
    float       exertion01        = 0.0f;
    float       wading01          = 0.0f;
    float       doorPushBlend     = 0.0f;
    float       doorPushRunBlend  = 0.0f;
};

PedKinematicsState g_pedStates[kMaxTrackedPeds]{};

// Player movement momentum, wall-stop, dynamic door push & low-obstacle auto-step-over tracker (CJ only)
struct PlayerMomentumState {
    bool        inited              = false;
    float       lastYaw             = 0.0f;
    sa::CVector smoothHorizVel      = {};
    float       wadingDepth         = 0.0f;
    float       savedHeadingRate    = 0.0f;
    bool        headingModified     = false;

    // GTA 5 Wall-Stop state
    float       wallStopped01       = 0.0f;

    // GTA 5 Dynamic Door / Movable Object Push-Open state
    float       doorPush01          = 0.0f;
    bool        doorPushIsRun       = false;
    uint32_t    doorPushHoldUntilMs = 0;

    // GTA 5 Low-Obstacle Auto-Step-Over state
    bool        stepUpActive        = false;
    float       stepUpTimer         = 0.0f;
    float       stepUpDuration      = 0.30f;
    float       stepUpHeight        = 0.0f;
    float       stepUpStartZ        = 0.0f;
    float       stepUpTargetZ       = 0.0f;
    sa::CVector stepUpStartPos{};
    sa::CVector stepUpDir{};
    int         stepUpLeadFoot      = 0; // Alternates 0=Left, 1=Right
    uint32_t    stepUpCooldownMs    = 0;
} g_playerMom{};

PedKinematicsState* FindOrAllocPedState(sa::CPed* ped) {
    const int32_t h = sa::GetPedHandle(ped);
    if (h <= 0) return nullptr;
    const uint32_t curFrame = sa::GetFrameCounter();

    int freeIdx = -1;
    int oldestIdx = 0;
    uint32_t oldestAge = 0;

    for (int i = 0; i < kMaxTrackedPeds; ++i) {
        auto& s = g_pedStates[i];
        if (s.inUse && s.ped == ped && s.handle == h) {
            return &s;
        }
        if (!s.inUse || (curFrame - s.lastFrame) > 90u) {
            if (freeIdx < 0) freeIdx = i;
        } else {
            uint32_t age = curFrame - s.lastFrame;
            if (age > oldestAge) {
                oldestAge = age;
                oldestIdx = i;
            }
        }
    }

    int idx = (freeIdx >= 0) ? freeIdx : oldestIdx;
    auto& slot = g_pedStates[idx];
    slot = PedKinematicsState{};
    slot.inUse  = true;
    slot.ped    = ped;
    slot.handle = h;
    return &slot;
}

// ============================================================================
// Safe Ped Upright & Proper-Ragdoll Compatibility Gate
// ============================================================================
bool IsPedEligibleForStandingPhysics(const sa::CPed* ped, bool isPlayer) {
    if (!sa::IsPedValid(ped)) return false;
    if (ped->GetHealth() <= 0.0f) return false;
    if (ped->IsInVehicle() || ped->IsInWater()) return false;
    if (sa::IsCutsceneRunning()) return false;

    // Only apply during standard standing/walking/wandering/aiming/melee states (NEVER fall/knockdown/climb/sit/enter-car!)
    // States 0..12 = None, Idle, Look, Wander, Seek, Flee, Pursue, Follow, Aim/Sniper; 16 = Fight
    const uint32_t st = ped->GetPedState();
    const bool validState = (st <= 12 || st == 16);
    if (!validState) return false;

    // CRITICAL: Must be physically standing on solid ground (bIsStanding = bit 0 of CPed + 0x46C)!
    // Instantly excludes jumps (including jump apex where vel.z == 0!), falls, mid-air vaults & climbs -> ZERO leg distortion!
    const uint32_t pedFlags = *reinterpret_cast<const uint32_t*>(ped->Raw() + 0x46C);
    if ((pedFlags & 0x01u) == 0u) return false;

    // Must not be launching upward or falling fast through the air
    const sa::CVector& vel = *reinterpret_cast<const sa::CVector*>(ped->Raw() + 0x44);
    if (!std::isfinite(vel.x) || !std::isfinite(vel.y) || !std::isfinite(vel.z)) return false;
    if (vel.z < -0.16f || vel.z > 0.11f) return false;

    // If player has an active primary task (Jump, Climb, Vault, EnterCar, ExitCar, Fall, etc.), yield IMMEDIATELY!
    // Only allow aiming/melee combat states (12/16) where standing Foot-IK is desired.
    if (isPlayer && ped->HasActivePrimaryTask()) {
        if (st != 12 && st != 16) {
            return false;
        }
    }

    return true;
}

// Ground raycast directly under a foot, ignoring the ped themselves (0x00B7CD68 = CWorld::pIgnoreEntity)
bool RaycastFootGround(sa::CPed* ped, float x, float y, float topZ, float botZ,
                       float& outGroundZ, sa::CVector& outNormal)
{
    auto** pIgnore = reinterpret_cast<sa::CEntity**>(0x00B7CD68);
    sa::CEntity* prevIgnore = *pIgnore;
    *pIgnore = ped;

    sa::CColPoint cp{};
    sa::CEntity* hitEnt = nullptr;
    const sa::CVector p0{x, y, topZ};
    const sa::CVector p1{x, y, botZ};

    // Hit buildings, vehicles & world objects; never hit peds or see-through/camera-only meshes
    bool hit = sa::ProcessLineOfSight(p0, p1, cp, hitEnt, true, true, false, true, false, false, false, false);
    *pIgnore = prevIgnore;

    if (!hit) return false;
    if (!std::isfinite(cp.m_vecPoint.z) || !std::isfinite(cp.m_vecNormal.z)) return false;
    // Reject vertical walls / ceiling hits (must be walkable surface with normal.z > 0.52)
    if (cp.m_vecNormal.z < 0.52f) return false;

    outGroundZ = cp.m_vecPoint.z;
    outNormal  = Normalize(cp.m_vecNormal, {0.0f, 0.0f, 1.0f});
    return true;
}

// Verified GTA SA 1.0 US CPhysical force & wake natives (0x00542800, 0x005429F0, 0x00542A50)
inline void WakeDynamicObject(sa::CEntity* ent) {
    if (!ent) return;
    uint8_t* raw = reinterpret_cast<uint8_t*>(ent);
    raw[0xB8] = 0; // m_nStaticFrames
    void* movingNode = *reinterpret_cast<void**>(raw + 0xB4);
    if (!movingNode) {
        reinterpret_cast<void(__thiscall*)(void*)>(0x00542800)(ent); // CPhysical::AddToMovingList
    }
}

inline void ApplyObjectMoveForce(sa::CEntity* ent, sa::CVector force) {
    if (!ent) return;
    reinterpret_cast<void(__thiscall*)(void*, sa::CVector)>(0x005429F0)(ent, force);
}

inline void ApplyObjectTurnForce(sa::CEntity* ent, sa::CVector force, sa::CVector relPoint) {
    if (!ent) return;
    reinterpret_cast<void(__thiscall*)(void*, sa::CVector, sa::CVector)>(0x00542A50)(ent, force, relPoint);
}

// Distinguishes movable dynamic world props & hinged swinging doors from solid immovable map geometry.
// Verified against CPhysical::ApplyMoveForce (0x5429F0) & CPhysical::ApplyTurnForce (0x542A50):
//   physFlags +0x40: 0x10 = bDisableTurnForce, 0x20 = bDisableMoveForce, 0x40 = bInfiniteMass
bool IsMovableDoorOrObject(const sa::CEntity* ent, bool& outIsHingedDoor) {
    outIsHingedDoor = false;
    if (!ent || ent->GetEntityType() != sa::ENTITY_TYPE_OBJECT) return false;
    const uint8_t* raw = reinterpret_cast<const uint8_t*>(ent);
    const uint32_t physFlags = *reinterpret_cast<const uint32_t*>(raw + 0x40);
    const float mass     = *reinterpret_cast<const float*>(raw + 0x8C);
    const float turnMass = *reinterpret_cast<const float*>(raw + 0x90);
    if (!std::isfinite(mass) || !std::isfinite(turnMass)) return false;

    const bool canMove = ((physFlags & 0x60u) == 0u) && (mass > 0.5f && mass < 15000.0f);
    const bool canTurn = ((physFlags & 0x10u) == 0u) && (turnMass > 0.5f && turnMass < 30000.0f);
    if (!canMove && !canTurn) return false;

    outIsHingedDoor = (!canMove && canTurn);
    return true;
}

// ============================================================================
// Twist-Free Hierarchical 2-Bone Leg IK Solver (Law of Cosines + Pure Sagittal Pole)
// Rotates the full thigh subtree, then full calf subtree, then preserves clean
// level foot orientation -> ZERO shin/ankle axial twist on stair descent OR curb edges!
// ============================================================================
void SolveLegTwoBoneIK(sa::CMatrix* mats, int numNodes, const int parentTable[kMaxBones],
                       int iThigh, int iCalf, int iFoot,
                       const sa::CVector& pedForward,
                       float desiredAnkleZ, const sa::CVector& groundNormal,
                       float footAlignWeight)
{
    if (iThigh < 0 || iCalf < 0 || iFoot < 0) return;

    const sa::CVector hipPos       = mats[iThigh].pos;
    const sa::CVector origKneePos  = mats[iCalf].pos;
    const sa::CVector origAnklePos = mats[iFoot].pos;

    // Safe vertical shift clamp so curb edges & steep stair steps never fold/hyper-extend legs
    const float zShift   = std::clamp(desiredAnkleZ - origAnklePos.z, -0.28f, 0.28f);
    const bool  hasSlope = (footAlignWeight > 0.01f && groundNormal.z < 0.992f);
    // Early-out on flat ground -> 100% untouched natural animation stride!
    if (std::fabs(zShift) < 0.004f && !hasSlope) return;

    if (std::fabs(zShift) >= 0.004f) {
        const sa::CVector vThigh = origKneePos - hipPos;
        const sa::CVector vCalf  = origAnklePos - origKneePos;
        const float L1 = vThigh.Length();
        const float L2 = vCalf.Length();
        if (!std::isfinite(L1) || !std::isfinite(L2) || L1 < 0.18f || L1 > 0.72f || L2 < 0.18f || L2 > 0.72f) {
            return;
        }

        // Save original animated world foot AND toe bases separately!
        // CRITICAL: In GTA SA player.dff, iToe has a DIFFERENT rest-pose matrix than iFoot —
        // copying iFoot's matrix onto iToe twists the shoe toe! Preserving BOTH keeps shoes 100% undistorted!
        const sa::CVector origFootRight = mats[iFoot].right;
        const sa::CVector origFootUp    = mats[iFoot].up;
        const sa::CVector origFootAt    = mats[iFoot].at;

        int iToe = -1;
        sa::CVector origToeRight{}, origToeUp{}, origToeAt{}, origToeOffset{};
        for (int k = 0; k < numNodes; ++k) {
            if (parentTable[k] == iFoot) {
                iToe = k;
                origToeRight  = mats[k].right;
                origToeUp     = mats[k].up;
                origToeAt     = mats[k].at;
                origToeOffset = mats[k].pos - origAnklePos;
                break;
            }
        }

        sa::CVector targetAnkle{origAnklePos.x, origAnklePos.y, origAnklePos.z + zShift};

        // Clamp distance from hip to targetAnkle strictly inside comfortable anatomical reach
        sa::CVector hipToTarget = targetAnkle - hipPos;
        float dist = hipToTarget.Length();
        const float minReach = std::max(std::fabs(L1 - L2) + 0.16f, (L1 + L2) * 0.54f);
        const float maxReach = (L1 + L2) * 0.992f;
        if (dist < 1e-4f) return;

        if (dist > maxReach) {
            float s = maxReach / dist;
            targetAnkle = hipPos + hipToTarget * s;
            hipToTarget = targetAnkle - hipPos;
            dist = maxReach;
        } else if (dist < minReach) {
            float s = minReach / dist;
            targetAnkle = hipPos + hipToTarget * s;
            hipToTarget = targetAnkle - hipPos;
            dist = minReach;
        }

        const sa::CVector dirTarget = Normalize(hipToTarget, {0.0f, 0.0f, -1.0f});

        // Pure sagittal-plane knee pole strictly along horizontal pedForward:
        // Eliminates 100% of lateral/inward knee twist when descending stairs or straddling curbs!
        const sa::CVector flatFwd = Normalize({pedForward.x, pedForward.y, 0.0f}, pedForward);
        sa::CVector poleInPlane = flatFwd - dirTarget * Dot(flatFwd, dirTarget);
        sa::CVector bendDir = Normalize(poleInPlane, flatFwd);
        if (Dot(bendDir, flatFwd) < 0.25f) {
            bendDir = flatFwd;
        }

        // Law of Cosines for exact anatomical knee position
        const float cosAngle = std::clamp((L1 * L1 + dist * dist - L2 * L2) / (2.0f * L1 * dist), -1.0f, 1.0f);
        const float sinAngle = std::sqrt(std::max(0.0f, 1.0f - cosAngle * cosAngle));
        const sa::CVector newKneePos = hipPos + dirTarget * (L1 * cosAngle) + bendDir * (L1 * sinAngle);

        // 1. Hierarchical Thigh Rotation: rotates iThigh + iCalf + iFoot + iToe together around hipPos!
        //    Guarantees calf inherits thigh's exact roll frame with ZERO axial twist!
        const sa::CVector origThighDir = Normalize(vThigh);
        const sa::CVector newThighDir  = Normalize(newKneePos - hipPos);
        sa::CVector ax1{};
        float ang1 = 0.0f;
        if (ComputeFromToRotation(origThighDir, newThighDir, ax1, ang1, 0.88f)) {
            RotateSubtree(mats, numNodes, parentTable, iThigh, ax1, ang1);
        }

        // 2. Hierarchical Calf Rotation: recompute live calf vector AFTER thigh rotation, then hinge knee!
        const sa::CVector curKneePos = mats[iCalf].pos;
        const sa::CVector curCalfDir = Normalize(mats[iFoot].pos - curKneePos);
        const sa::CVector newCalfDir = Normalize(targetAnkle - curKneePos);
        sa::CVector ax2{};
        float ang2 = 0.0f;
        if (ComputeFromToRotation(curCalfDir, newCalfDir, ax2, ang2, 0.96f)) {
            RotateSubtree(mats, numNodes, parentTable, iCalf, ax2, ang2);
        }

        // 3. Seat ankle cleanly at targetAnkle and restore EACH bone's OWN original orientation
        //    (foot keeps origFootBasis, toe keeps origToeBasis + origToeOffset -> ZERO twisted toes!)
        const sa::CVector ankleErr = targetAnkle - mats[iFoot].pos;
        if (ankleErr.Length() > 0.0005f) {
            TranslateSubtree(mats, numNodes, parentTable, iFoot, ankleErr);
        }

        const sa::CVector curFootPos = mats[iFoot].pos;
        mats[iFoot].right = origFootRight;
        mats[iFoot].up    = origFootUp;
        mats[iFoot].at    = origFootAt;
        if (iToe >= 0) {
            mats[iToe].right = origToeRight;
            mats[iToe].up    = origToeUp;
            mats[iToe].at    = origToeAt;
            mats[iToe].pos   = curFootPos + origToeOffset;
        }
    }

    // 4. Align Foot to real terrain slope normal (only on actual slopes/ramps!)
    if (hasSlope) {
        sa::CVector slopeAx{};
        float slopeAng = 0.0f;
        if (ComputeFromToRotation({0.0f, 0.0f, 1.0f}, groundNormal, slopeAx, slopeAng, 0.52f)) {
            const float appliedAng = slopeAng * std::clamp(footAlignWeight, 0.0f, 1.10f);
            RotateSubtree(mats, numNodes, parentTable, iFoot, slopeAx, appliedAng);
        }
    }
}

// ============================================================================
// Main Per-Ped Render-Time Procedural Animation + Analytical Foot-IK Pass
// Runs right before CEntity::Render inside CPed::Render (0x005E77FC & 0x005E780A)
// ============================================================================
void ApplyPedKinematicsAndFootIK(sa::CPed* ped) {
    const auto& cfg = Cfg();
    if (!cfg.enableFootIK && !cfg.enableProceduralMotion && !cfg.enableHeadLookAt) return;
    if (sa::GetGameState() != 9 || sa::IsPauseMenuActive() || sa::IsCutsceneRunning()) return;
    if (!sa::IsPedValid(ped)) return;

    sa::CPed* playerPed = sa::FindPlayerPed(0);
    const bool isPlayer = (ped == playerPed);

    if (!isPlayer) {
        if (!cfg.enableFootIK || !cfg.enableNpcFootIK) return;
        if (sa::IsPedValid(playerPed)) {
            if (ped->GetPosition().Dist3D(playerPed->GetPosition()) > cfg.npcFootIKRadius) return;
        }
    }

    // Grab live RenderWare skin hierarchy & world-space bone matrix array
    void* clump = *reinterpret_cast<void* const*>(ped->Raw() + 0x18);
    void* hier  = GetAnimHierarchyFromSkinClump(clump);
    if (!hier) return;
    sa::CMatrix* mats = RpHAnimHierarchyGetMatrixArray(hier);
    if (!mats) return;

    int parentTable[kMaxBones];
    const int numNodes = BuildParentTable(hier, parentTable);
    if (numNodes < 12) return;

    ResolvedPedBones bones{};
    if (!ResolvePedBones(hier, bones)) {
        return;
    }

    const int iPelvis = bones.pelvis;
    const int iSpine  = bones.spine;
    const int iSpine1 = bones.spine1;
    const int iNeck   = bones.neck;
    const int iHead   = bones.head;
    const int iLThigh = bones.lThigh;
    const int iLCalf  = bones.lCalf;
    const int iLFoot  = bones.lFoot;
    const int iRThigh = bones.rThigh;
    const int iRCalf  = bones.rCalf;
    const int iRFoot  = bones.rFoot;
    const int iRUpperArm = bones.rUpperArm;
    const int iRForearm  = bones.rForearm;

    if (isPlayer && !g_loggedPlayerBones) {
        g_loggedPlayerBones = true;
        modlog::Info("[PedPhysics] Resolved player skeleton (%d nodes): pelvis=%d spine=%d spine1=%d neck=%d head=%d L=(%d,%d,%d) R=(%d,%d,%d)",
                     numNodes, iPelvis, iSpine, iSpine1, iNeck, iHead,
                     iLThigh, iLCalf, iLFoot, iRThigh, iRCalf, iRFoot);
    }

    PedKinematicsState* st = FindOrAllocPedState(ped);
    if (!st) return;

    // Prevent double-applying if CPed::Render is called twice in one frame (e.g. reflections/mirrors!)
    const uint32_t frame = sa::GetFrameCounter();
    if (st->lastFrame == frame) return;
    st->lastFrame = frame;

    const uint32_t nowMs = GetTickCount();
    float dt = (st->lastTickMs != 0) ? (static_cast<float>(nowMs - st->lastTickMs) * 0.001f) : 0.016f;
    dt = std::clamp(dt, 0.001f, 0.06f);
    st->lastTickMs = nowMs;

    const sa::CVector pedPos   = ped->GetPosition();
    const sa::CVector pedFwd   = Normalize(ped->GetForward(), {0.0f, 1.0f, 0.0f});
    const sa::CVector pedRight = Normalize(ped->GetRight(),   {1.0f, 0.0f, 0.0f});
    const sa::CVector worldUp{0.0f, 0.0f, 1.0f};

    // Bulletproof Proper Ragdoll & Non-Upright Pose Detection:
    // If ped is ragdolled, tumbling, lying down, getting up, climbing or sitting, head-pelvis height or
    // pelvis-to-entity distance breaks upright bounds -> yield immediately with zero artifacts!
    const float headAbovePelvis = mats[iHead].pos.z - mats[iPelvis].pos.z;
    const float pelvisDeltaZ    = std::fabs(mats[iPelvis].pos.z - pedPos.z);
    const float pelvisHorizOff  = mats[iPelvis].pos.Dist2D(pedPos);
    const bool  isUprightPose   = (headAbovePelvis > 0.34f && headAbovePelvis < 1.15f &&
                                   pelvisDeltaZ < 0.48f && pelvisHorizOff < 0.65f);

    const bool eligible = isUprightPose && IsPedEligibleForStandingPhysics(ped, isPlayer);

    // If ped just jumped, left ground, or entered ragdoll/climb/enter-car -> INSTANTLY release skeleton!
    // Prevents ANY 1-frame leg distortion during jumps, vaults, falls, or ragdoll handoff!
    const bool isStanding = (*reinterpret_cast<const uint32_t*>(ped->Raw() + 0x46C) & 0x01u) != 0u;
    if (!isUprightPose || !isStanding || (isPlayer && ped->HasActivePrimaryTask() && ped->GetPedState() != 12 && ped->GetPedState() != 16)) {
        st->ikMasterWeight = 0.0f;
        st->pelvisDropZ    = 0.0f;
        st->footValid[0]   = false;
        st->footValid[1]   = false;
        st->footTargetZ[0] = 0.0f;
        st->footTargetZ[1] = 0.0f;
        st->doorPushBlend  = 0.0f;
        return;
    }

    // Smooth master fade-in when landing back on solid ground
    const float targetMaster = eligible ? 1.0f : 0.0f;
    const float masterRate   = eligible ? 10.0f : 40.0f;
    st->ikMasterWeight += (targetMaster - st->ikMasterWeight) * (1.0f - std::exp(-dt * masterRate));
    if (!eligible && st->ikMasterWeight < 0.02f) {
        st->ikMasterWeight = 0.0f;
        st->pelvisDropZ    = 0.0f;
        return;
    }

    const sa::CVector& vel = *reinterpret_cast<const sa::CVector*>(ped->Raw() + 0x44);
    const float horizSpeed = std::sqrt(vel.x * vel.x + vel.y * vel.y);
    const float fwdSpeed   = vel.x * pedFwd.x + vel.y * pedFwd.y;
    const bool  isAiming   = isPlayer && (sa::camera::IsAimingWeaponCam() || ped->GetPedState() == 12);

    // ------------------------------------------------------------------------
    // 1. CLEAN RELATIVE TERRAIN FOOT-IK SAMPLING & MINIMAL PELVIS REACH DROP
    //    - Flat ground = 0.000m delta (100% untouched stride, ZERO ground squashing!)
    //    - Uneven heights / slopes = legs reach cleanly & feet align to terrain normal
    // ------------------------------------------------------------------------
    float slopePitchTarget = 0.0f;
    float desiredAnkleZ[2] = {mats[iLFoot].pos.z, mats[iRFoot].pos.z};
    float slopeAlignW[2]   = {0.0f, 0.0f};
    bool  applyFootIk[2]   = {false, false};

    if (cfg.enableFootIK && st->ikMasterWeight > 0.01f) {
        const sa::CVector animLFoot = mats[iLFoot].pos;
        const sa::CVector animRFoot = mats[iRFoot].pos;
        const float pelvisZ = mats[iPelvis].pos.z;
        const float rayTopZ = pelvisZ + 0.14f;
        const float rayBotZ = pedPos.z - 1.65f;

        // Center reference ground directly beneath the ped's root
        float centerGroundZ = pedPos.z - 1.0f;
        sa::CVector centerN = worldUp;
        const bool centerOk = RaycastFootGround(ped, pedPos.x, pedPos.y, rayTopZ, rayBotZ, centerGroundZ, centerN);

        // Raycast both feet independently
        float hitZ[2] = {centerGroundZ, centerGroundZ};
        sa::CVector hitN[2] = {worldUp, worldUp};
        bool hitOk[2] = {false, false};

        if (centerOk) {
            hitOk[0] = RaycastFootGround(ped, animLFoot.x, animLFoot.y, rayTopZ + 0.18f, rayBotZ, hitZ[0], hitN[0]);
            hitOk[1] = RaycastFootGround(ped, animRFoot.x, animRFoot.y, rayTopZ + 0.18f, rayBotZ, hitZ[1], hitN[1]);
        }

        // Measure real terrain slope directly under the ped (+ = uphill, - = downhill)
        float rawSlopeSigned = 0.0f;
        if (hitOk[0] && hitOk[1]) {
            const sa::CVector avgN = Normalize(hitN[0] + hitN[1]);
            if (avgN.z < 0.965f) {
                rawSlopeSigned = std::clamp(-Dot(avgN, pedFwd), -0.50f, 0.50f);
            }
        } else if (centerOk && centerN.z < 0.965f) {
            rawSlopeSigned = std::clamp(-Dot(centerN, pedFwd), -0.50f, 0.50f);
        }
        st->smoothSlopeSigned += (rawSlopeSigned - st->smoothSlopeSigned) * (1.0f - std::exp(-dt * 8.0f));

        // Gentle speed fade on fast sprints so sprinting stays crisp & athletic
        const float speedFade   = 1.0f - SmoothStep(0.05f, 0.18f, horizSpeed) * 0.35f;
        const float smoothK     = 1.0f - std::exp(-dt * (12.0f + horizSpeed * 28.0f));
        const float maxSlewStep = (1.75f + horizSpeed * 6.5f) * dt;

        const float nomGroundZ = centerOk ? centerGroundZ : (pedPos.z - 1.0f);
        for (int f = 0; f < 2; ++f) {
            if (hitOk[f]) {
                // Pure relative terrain delta vs ped center ground (0.0 on flat ground!)
                float rawDelta = std::clamp(hitZ[f] - nomGroundZ, -cfg.maxPelvisDrop, 0.24f);
                const float dead = SmoothStep(0.020f, 0.046f, std::fabs(rawDelta));
                const float cleanDelta = rawDelta * dead;

                if (!st->footValid[f]) {
                    st->footTargetZ[f] = cleanDelta;
                    st->footNorm[f]    = hitN[f];
                } else {
                    const float desiredStep = (cleanDelta - st->footTargetZ[f]) * smoothK;
                    st->footTargetZ[f] += std::clamp(desiredStep, -maxSlewStep, maxSlewStep);
                    st->footNorm[f] = Normalize({
                        st->footNorm[f].x + (hitN[f].x - st->footNorm[f].x) * smoothK,
                        st->footNorm[f].y + (hitN[f].y - st->footNorm[f].y) * smoothK,
                        st->footNorm[f].z + (hitN[f].z - st->footNorm[f].z) * smoothK
                    });
                }
                st->footValid[f] = true;
            } else {
                const float desiredStep = (0.0f - st->footTargetZ[f]) * smoothK;
                st->footTargetZ[f] += std::clamp(desiredStep, -maxSlewStep, maxSlewStep);
                st->footValid[f] = (std::fabs(st->footTargetZ[f]) > 0.005f);
            }
        }

        // Minimal pelvis drop ONLY to let the lower foot reach lower ground naturally (NEVER presses CJ into flat/uphill ground!)
        float lowestDelta = 0.0f;
        for (int f = 0; f < 2; ++f) {
            if (st->footValid[f] && st->footTargetZ[f] < lowestDelta) {
                lowestDelta = st->footTargetZ[f];
            }
        }
        const float targetDropZ = std::clamp(lowestDelta * 0.72f * speedFade, -cfg.maxPelvisDrop, 0.0f);
        const float dropK       = 1.0f - std::exp(-dt * 12.0f);
        st->pelvisDropZ += std::clamp((targetDropZ - st->pelvisDropZ) * dropK, -maxSlewStep, maxSlewStep);
        const float appliedDropZ = st->pelvisDropZ * st->ikMasterWeight;

        const float preDropAnkleZ[2] = {animLFoot.z, animRFoot.z};
        const float ikScale  = st->ikMasterWeight * speedFade;
        const float minFootZ = std::min(animLFoot.z, animRFoot.z);
        for (int f = 0; f < 2; ++f) {
            if (st->footValid[f]) {
                const float liftAboveOther = preDropAnkleZ[f] - minFootZ;
                desiredAnkleZ[f] = preDropAnkleZ[f] + st->footTargetZ[f] * ikScale;

                // Align foot cleanly to terrain slope normal while planted on the ground
                const float groundContact = 1.0f - SmoothStep(0.05f, 0.15f, liftAboveOther);
                slopeAlignW[f] = ikScale * groundContact * cfg.footSlopeAlign;
                applyFootIk[f] = true;
            }
        }

        // GTA 5 Low-Obstacle 2-Foot Step-Over Kinematics (lead foot climbs ledge first, trailing foot follows!)
        if (isPlayer && cfg.enableLowStepOver && g_playerMom.stepUpActive && g_playerMom.stepUpDuration > 0.05f) {
            const float u = std::clamp(g_playerMom.stepUpTimer / g_playerMom.stepUpDuration, 0.0f, 1.0f);
            const float h = std::clamp(g_playerMom.stepUpHeight, 0.18f, 0.56f);
            const int lead  = g_playerMom.stepUpLeadFoot & 1;
            const int trail = 1 - lead;
            const float leadLift  = std::sin(std::clamp(u / 0.56f, 0.0f, 1.0f) * kPi) * std::min(0.24f, h * 0.52f);
            const float trailU    = std::clamp((u - 0.42f) / 0.58f, 0.0f, 1.0f);
            const float trailLift = std::sin(trailU * kPi) * std::min(0.22f, h * 0.45f);

            desiredAnkleZ[lead]  = preDropAnkleZ[lead]  + leadLift;
            desiredAnkleZ[trail] = preDropAnkleZ[trail] + trailLift;
            applyFootIk[0] = true;
            applyFootIk[1] = true;
            slopePitchTarget += std::sin(u * kPi) * 0.14f;
        }

        // Shift bones uniformly by appliedDropZ (0.0 on flat ground!)
        if (std::fabs(appliedDropZ) > 0.0005f) {
            for (int i = 0; i < numNodes; ++i) {
                mats[i].pos.z += appliedDropZ;
            }
        }

        // Subtle torso counterbalance on real slopes
        if (std::fabs(st->smoothSlopeSigned) > 0.05f) {
            slopePitchTarget += st->smoothSlopeSigned * 0.24f;
        }
    }

    // ------------------------------------------------------------------------
    // 2. PROCEDURAL GTA 5 BODY KINEMATICS (Idle Weight-Shift, Breathing,
    //    Athletic Sprint Lean, Cornering Banking, Horizon Head Stabilize & Look-At)
    // ------------------------------------------------------------------------
    if (isPlayer && (cfg.enableProceduralMotion || cfg.enableHeadLookAt)) {
        const float curYaw = *reinterpret_cast<const float*>(ped->Raw() + 0x558);
        if (!st->yawInited) {
            st->prevYaw   = curYaw;
            st->yawInited = true;
        }
        const float rawYawRate = WrapAngle(curYaw - st->prevYaw) / dt;
        st->prevYaw = curYaw;
        st->smoothYawRate += (std::clamp(rawYawRate, -8.0f, 8.0f) - st->smoothYawRate) * (1.0f - std::exp(-dt * 11.0f));

        // Longitudinal acceleration (forward takeoff -> athletic forward dive; hard stop -> upright recoil)
        const float fwdAccel = std::clamp((fwdSpeed - st->prevFwdSpeed) / dt, -2.8f, 2.8f);
        st->prevFwdSpeed = fwdSpeed;

        // Physical exertion + organic breathing & GTA 5 idle weight-shift cadence
        const float targetExert = SmoothStep(0.05f, 0.16f, horizSpeed);
        const float exertRate   = (targetExert > st->exertion01) ? 1.3f : 0.35f;
        st->exertion01 += (targetExert - st->exertion01) * (1.0f - std::exp(-dt * exertRate));
        st->breathPhase += dt * (1.85f + st->exertion01 * 2.8f);
        if (st->breathPhase > kTwoPi * 100.0f) st->breathPhase -= kTwoPi * 100.0f;

        const float targetIdle = (!isAiming && horizSpeed < 0.015f) ? st->ikMasterWeight : 0.0f;
        st->idleWeight += (targetIdle - st->idleWeight) * (1.0f - std::exp(-dt * 4.5f));
        st->idlePhase  += dt * 0.62f;
        if (st->idlePhase > kTwoPi * 100.0f) st->idlePhase -= kTwoPi * 100.0f;

        // Water wading posture weight
        const float targetWading = (cfg.enableWaterWading && g_playerMom.wadingDepth > 0.15f)
            ? std::clamp((g_playerMom.wadingDepth - 0.15f) / 0.85f, 0.0f, 1.0f) : 0.0f;
        st->wading01 += (targetWading - st->wading01) * (1.0f - std::exp(-dt * 6.0f));

        // Smooth banking roll & athletic pitch (zeroed cleanly while aiming or wall-stopped!)
        const float wallDamp    = 1.0f - std::clamp(g_playerMom.wallStopped01, 0.0f, 1.0f);
        const float moveWeight  = isAiming ? 0.0f : (st->ikMasterWeight * wallDamp);
        const float speedFactor = SmoothStep(0.022f, 0.145f, horizSpeed);

        // Expressive GTA 5 cornering bank into turns (lean inward along pedForward axis)
        const float targetRoll = std::clamp(-st->smoothYawRate * speedFactor * 0.088f * cfg.leanStrength, -0.28f, 0.28f) * moveWeight;
        // Athletic forward sprint lean + takeoff surge + wading brace
        const float targetPitch = std::clamp(
            (fwdAccel * 0.072f + speedFactor * 0.095f + st->wading01 * 0.10f) * cfg.leanStrength,
            -0.14f, 0.25f) * moveWeight;

        const float leanK = 1.0f - std::exp(-dt * 9.5f);
        st->smoothLeanRoll   += (targetRoll       - st->smoothLeanRoll)   * leanK;
        st->smoothLeanPitch  += (targetPitch      - st->smoothLeanPitch)  * leanK;
        st->smoothSlopePitch += (slopePitchTarget - st->smoothSlopePitch) * (1.0f - std::exp(-dt * 6.5f));

        auto applyTorsoRot = [&](const sa::CVector& axis, float ang) {
            if (std::fabs(ang) < 0.0008f) return;
            if (iSpine1 >= 0) {
                RotateSubtree(mats, numNodes, parentTable, iSpine,  axis, ang * 0.45f);
                RotateSubtree(mats, numNodes, parentTable, iSpine1, axis, ang * 0.55f);
            } else {
                RotateSubtree(mats, numNodes, parentTable, iSpine,  axis, ang);
            }
        };

        if (cfg.enableProceduralMotion) {
            // Subtle relaxed idle upper-body micro balance (never shifts legs/hips off natural stance!)
            if (st->idleWeight > 0.02f) {
                const float swaySin = std::sin(st->idlePhase);
                applyTorsoRot(pedFwd, -swaySin * 0.014f * st->idleWeight * cfg.leanStrength);
            }

            // Natural breathing chest heave (subtle at rest, noticeably deeper after sprinting)
            const float breathPitch = std::sin(st->breathPhase) * (0.016f + st->exertion01 * 0.024f) * (isAiming ? 0.20f : 1.0f);
            const float totalPitch  = st->smoothLeanPitch + st->smoothSlopePitch * moveWeight + breathPitch;

            if (std::fabs(st->smoothLeanRoll) > 0.001f) {
                applyTorsoRot(pedFwd, st->smoothLeanRoll);
                // Horizon-level head counter-stabilization during hard cornering banks (signature GTA 5 polish!)
                if (iHead >= 0) {
                    RotateSubtree(mats, numNodes, parentTable, iHead, pedFwd, -st->smoothLeanRoll * 0.36f);
                }
            }
            if (std::fabs(totalPitch) > 0.001f) {
                const sa::CVector pitchAxis{-pedRight.x, -pedRight.y, -pedRight.z};
                applyTorsoRot(pitchAxis, totalPitch);
                // Keep head looking smoothly ahead instead of staring at the floor when sprinting hard!
                if (iHead >= 0 && st->smoothLeanPitch > 0.01f) {
                    RotateSubtree(mats, numNodes, parentTable, iHead, pitchAxis, -st->smoothLeanPitch * 0.32f);
                }
            }
        }

        // Over-The-Shoulder RPG (35) & Heat-Seeking RPG (36) vertical upper-body pitch:
        // Vanilla rocket_aim only rotates horizontally (hidden in 1st-person) -> pitch CJ's spine/arms/RPG tube
        // smoothly up/down to match the OTS camera pitch 1:1!
        {
            const uint16_t camMode = sa::camera::GetActiveCamMode();
            const sa::CWeapon* aw  = ped->GetActiveWeapon();
            const auto* bus        = modbus::GetBus();
            const bool otsRpgAim   = bus && bus->overTheShoulderCam &&
                                     (camMode == 8 || camMode == 51) &&
                                     aw && (aw->m_nType == 35u || aw->m_nType == 36u);
            float targetRpgPitch = 0.0f;
            if (otsRpgAim) {
                const sa::CMatrix* camMat = *reinterpret_cast<const sa::CMatrix* const*>(0x00B6F03C);
                if (camMat) {
                    const sa::CVector camFwd = Normalize(camMat->up, pedFwd);
                    targetRpgPitch = std::clamp(std::asin(std::clamp(camFwd.z, -0.92f, 0.92f)), -0.82f, 0.92f);
                }
            }
            const float rpgK = 1.0f - std::exp(-dt * (otsRpgAim ? 24.0f : 12.0f));
            st->smoothRpgPitch += (targetRpgPitch - st->smoothRpgPitch) * rpgK;
            if (std::fabs(st->smoothRpgPitch) > 0.0015f) {
                // Negative angle around +pedRight pitches upper torso, arms & RPG tube UPWARD to match camFwd.z!
                // Because camFwd.z already reflects the live camera direction (with or without Invert Mouse Y),
                // the launcher always tracks the exact crosshair pitch naturally.
                applyTorsoRot(pedRight, -st->smoothRpgPitch);
            }
        }

        // GTA 5 Head, Neck & Subtle Upper-Torso Glance Toward Camera Look Direction
        if (cfg.enableHeadLookAt && !isAiming && !modbus::IsAnyModalMenuOpen()) {
            const sa::CMatrix* camMat = *reinterpret_cast<const sa::CMatrix* const*>(0x00B6F03C);
            const sa::CVector camFwd = camMat ? Normalize(camMat->up, pedFwd) : pedFwd;
            const float fwdDot   = camFwd.x * pedFwd.x   + camFwd.y * pedFwd.y;
            const float rightDot = camFwd.x * pedRight.x + camFwd.y * pedRight.y;

            float targetHeadYaw   = 0.0f;
            float targetHeadPitch = 0.0f;
            if (fwdDot > -0.25f) {
                float relYaw = std::atan2(rightDot, std::max(0.05f, fwdDot));
                float fade   = SmoothStep(-0.25f, 0.20f, fwdDot);
                targetHeadYaw   = std::clamp(relYaw * 0.78f, -0.84f, 0.84f) * fade * st->ikMasterWeight;
                targetHeadPitch = std::clamp(camFwd.z * 0.58f, -0.34f, 0.36f) * fade * st->ikMasterWeight;
            }

            const float headK = 1.0f - std::exp(-dt * 8.0f);
            st->smoothHeadYaw   += (targetHeadYaw   - st->smoothHeadYaw)   * headK;
            st->smoothHeadPitch += (targetHeadPitch - st->smoothHeadPitch) * headK;

            if (std::fabs(st->smoothHeadYaw) > 0.002f) {
                // Subtle natural torso shoulder turn (14%) + neck (32%) + head (54%)
                RotateSubtree(mats, numNodes, parentTable, iSpine, worldUp, -st->smoothHeadYaw * 0.14f);
                if (iNeck >= 0 && iNeck != iHead) {
                    RotateSubtree(mats, numNodes, parentTable, iNeck, worldUp, -st->smoothHeadYaw * 0.32f);
                    RotateSubtree(mats, numNodes, parentTable, iHead, worldUp, -st->smoothHeadYaw * 0.54f);
                } else {
                    RotateSubtree(mats, numNodes, parentTable, iHead, worldUp, -st->smoothHeadYaw * 0.80f);
                }
            }
            if (std::fabs(st->smoothHeadPitch) > 0.002f) {
                if (iNeck >= 0 && iNeck != iHead) {
                    RotateSubtree(mats, numNodes, parentTable, iNeck, pedRight, st->smoothHeadPitch * 0.35f);
                    RotateSubtree(mats, numNodes, parentTable, iHead, pedRight, st->smoothHeadPitch * 0.65f);
                } else {
                    RotateSubtree(mats, numNodes, parentTable, iHead, pedRight, st->smoothHeadPitch * 0.85f);
                }
            }
        }

        // GTA 5 Procedural Dynamic Door / Movable Object Push-Open Pose:
        //   - Walking -> extends right arm & hand forward to push the door open
        //   - Running/Sprinting -> twists shoulder forward & folds elbow to barge the door open!
        if (cfg.enableDoorPush && !isAiming) {
            const float tgtPush = g_playerMom.doorPush01 * st->ikMasterWeight;
            const float pushK   = 1.0f - std::exp(-dt * (tgtPush > st->doorPushBlend ? 15.0f : 8.5f));
            st->doorPushBlend += (tgtPush - st->doorPushBlend) * pushK;

            const float tgtRun = g_playerMom.doorPushIsRun ? 1.0f : 0.0f;
            st->doorPushRunBlend += (tgtRun - st->doorPushRunBlend) * (1.0f - std::exp(-dt * 12.0f));

            if (st->doorPushBlend > 0.01f) {
                const float w     = st->doorPushBlend;
                const float runT  = st->doorPushRunBlend;
                const float walkT = 1.0f - runT;
                const int8_t wSlot = ped->GetActiveWeaponSlot();
                const bool oneHandFree = (wSlot <= 2 || wSlot == 8 || wSlot == 10 || wSlot == 12);

                // Subtle torso lead: gentle forward push when walking, shoulder-first twist when running!
                const sa::CVector pitchAxis{-pedRight.x, -pedRight.y, -pedRight.z};
                applyTorsoRot(pitchAxis, (0.07f * walkT + 0.14f * runT) * w);
                if (runT > 0.05f) {
                    // Counter-clockwise around worldUp brings right shoulder forward into the door
                    applyTorsoRot(worldUp, +0.34f * runT * w);
                }

                if (oneHandFree && iRUpperArm >= 0) {
                    // Walking: reach arm forward (+pedRight swings hanging arm toward +pedFwd)
                    // Running: raise & flare upper arm + fold forearm across chest to barge with elbow/shoulder!
                    const float armFwdAng  = (1.02f * walkT + 0.68f * runT) * w;
                    const float armInAng   = (0.20f * walkT) * w;
                    const float armFlare   = (0.46f * runT) * w;
                    const sa::CVector negFwd{-pedFwd.x, -pedFwd.y, -pedFwd.z};

                    RotateSubtree(mats, numNodes, parentTable, iRUpperArm, pedRight, armFwdAng);
                    if (armInAng > 0.005f) {
                        RotateSubtree(mats, numNodes, parentTable, iRUpperArm, worldUp, armInAng);
                    }
                    if (armFlare > 0.005f) {
                        RotateSubtree(mats, numNodes, parentTable, iRUpperArm, negFwd, armFlare);
                    }
                    if (iRForearm >= 0) {
                        if (walkT > 0.05f) {
                            RotateSubtree(mats, numNodes, parentTable, iRForearm, pedRight, 0.22f * walkT * w);
                        }
                        if (runT > 0.05f) {
                            RotateSubtree(mats, numNodes, parentTable, iRForearm, worldUp, +1.12f * runT * w);
                        }
                    }
                }
            }
        } else {
            st->doorPushBlend *= std::exp(-dt * 12.0f);
        }
    } else if (!isPlayer && cfg.enableProceduralMotion && std::fabs(slopePitchTarget) > 0.005f) {
        // Gentle slope balance for walking NPCs on hills/stairs
        st->smoothSlopePitch += (slopePitchTarget - st->smoothSlopePitch) * (1.0f - std::exp(-dt * 6.5f));
        const sa::CVector pitchAxis{-pedRight.x, -pedRight.y, -pedRight.z};
        RotateSubtree(mats, numNodes, parentTable, iSpine, pitchAxis, st->smoothSlopePitch * st->ikMasterWeight);
    }

    // ------------------------------------------------------------------------
    // 3. ANALYTICAL 2-BONE LEG & FOOT-IK SOLVER (Relative Elevation -> Zero Flat-Ground Distortion!)
    // ------------------------------------------------------------------------
    if (cfg.enableFootIK && st->ikMasterWeight > 0.01f) {
        if (applyFootIk[0]) {
            SolveLegTwoBoneIK(mats, numNodes, parentTable,
                              iLThigh, iLCalf, iLFoot, pedFwd,
                              desiredAnkleZ[0], st->footNorm[0], slopeAlignW[0]);
        }
        if (applyFootIk[1]) {
            SolveLegTwoBoneIK(mats, numNodes, parentTable,
                              iRThigh, iRCalf, iRFoot, pedFwd,
                              desiredAnkleZ[1], st->footNorm[1], slopeAlignW[1]);
        }
    }
}

// ============================================================================
// Hooks on CEntity::Render inside CPed::Render (0x005E77FC & 0x005E780A)
// ============================================================================
using FnPedRender = void(__thiscall*)(sa::CPed*);
FnPedRender g_origPedRender1 = nullptr;
FnPedRender g_origPedRender2 = nullptr;

void __fastcall HookedPedRender1(sa::CPed* ped, void*) {
    if (gtasav_cfg::Modules().physics) {
        ApplyPedKinematicsAndFootIK(ped);
    }
    if (g_origPedRender1) g_origPedRender1(ped);
}

void __fastcall HookedPedRender2(sa::CPed* ped, void*) {
    if (gtasav_cfg::Modules().physics) {
        ApplyPedKinematicsAndFootIK(ped);
    }
    if (g_origPedRender2) g_origPedRender2(ped);
}

} // namespace

// ============================================================================
// Per-Frame Human Locomotion Momentum & Water Wading Physics (Pre-Scripts)
// ============================================================================
void TickPreScripts() {
    const auto& cfg = Cfg();
    if (!cfg.enableHumanMomentum && !cfg.enableWaterWading &&
        !cfg.enableWallStop && !cfg.enableDoorPush && !cfg.enableLowStepOver)
    {
        return;
    }
    if (sa::GetGameState() != 9 || sa::IsPauseMenuActive() || sa::IsCutsceneRunning()) {
        g_playerMom.inited        = false;
        g_playerMom.wadingDepth   = 0.0f;
        g_playerMom.wallStopped01 = 0.0f;
        g_playerMom.doorPush01    = 0.0f;
        g_playerMom.stepUpActive  = false;
        return;
    }

    sa::CPed* ped = sa::FindPlayerPed(0);
    if (!sa::IsPedValid(ped) || ped->GetHealth() <= 0.0f || ped->IsInVehicle()) {
        g_playerMom.inited        = false;
        g_playerMom.wadingDepth   = 0.0f;
        g_playerMom.wallStopped01 = 0.0f;
        g_playerMom.doorPush01    = 0.0f;
        g_playerMom.stepUpActive  = false;
        return;
    }

    const float dt = std::clamp(sa::GetTimeStep() / 50.0f, 0.001f, 0.05f);
    const uint32_t nowMs = GetTickCount();
    const bool isAiming = sa::camera::IsAimingWeaponCam() || ped->GetPedState() == 12;
    const uint32_t pedState = ped->GetPedState();

    // 1. Water Depth Wading Detection & Realistic Resistance
    g_playerMom.wadingDepth = 0.0f;
    if (cfg.enableWaterWading && !ped->IsInWater() && (pedState == 0 || pedState == 1)) {
        const sa::CVector pos = ped->GetPosition();
        float waterZ = -9999.0f;
        if (GetWaterLevelNoWaves(pos.x, pos.y, pos.z, waterZ)) {
            float depth = waterZ - (pos.z - 1.0f);
            if (depth > 0.16f && depth < 1.25f) {
                g_playerMom.wadingDepth = depth;
                float drag01 = std::clamp((depth - 0.16f) / 0.85f, 0.0f, 1.0f);
                float damp = 1.0f - drag01 * 0.22f * std::min(1.0f, dt * 30.0f);
                auto& vel = *reinterpret_cast<sa::CVector*>(ped->Raw() + 0x44);
                vel.x *= damp;
                vel.y *= damp;
            }
        }
    }

    float& curRot   = *reinterpret_cast<float*>(ped->Raw() + 0x558);
    float& aimRot   = *reinterpret_cast<float*>(ped->Raw() + 0x55C);
    float& headRate = *reinterpret_cast<float*>(ped->Raw() + 0x560);
    auto&  vel      = *reinterpret_cast<sa::CVector*>(ped->Raw() + 0x44);

    const bool freeOnFoot = !isAiming && !ped->IsInWater() &&
                            (pedState == 0 || pedState == 1) &&
                            !modbus::IsAnyModalMenuOpen() &&
                            !sa::IsPlayerControlsDisabled();

    if (!freeOnFoot) {
        if (g_playerMom.headingModified && g_playerMom.savedHeadingRate > 1.0f) {
            headRate = g_playerMom.savedHeadingRate;
            g_playerMom.headingModified = false;
        }
        g_playerMom.inited        = false;
        g_playerMom.wallStopped01 = 0.0f;
        g_playerMom.doorPush01    = 0.0f;
        g_playerMom.stepUpActive  = false;
        return;
    }

    const float speed = std::sqrt(vel.x * vel.x + vel.y * vel.y);

    // 2. Human Turn-Rate Momentum & Arced Cornering (No Instant Robotic 180-Degree Snaps!)
    if (cfg.enableHumanMomentum) {
        if (!g_playerMom.headingModified) {
            g_playerMom.savedHeadingRate = (headRate > 1.0f) ? headRate : 7.5f;
            g_playerMom.headingModified  = true;
        }

        const float str = cfg.momentumStrength;
        const float sprintT = SmoothStep(0.03f, 0.155f, speed);
        const float targetRate = std::clamp((8.8f - sprintT * 5.6f) / str, 2.2f, 11.5f);
        headRate = targetRate;

        if (!g_playerMom.inited) {
            g_playerMom.lastYaw        = curRot;
            g_playerMom.smoothHorizVel = {vel.x, vel.y, 0.0f};
            g_playerMom.inited         = true;
        } else {
            const float diff = WrapAngle(aimRot - curRot);
            const float absDiff = std::fabs(diff);
            if (speed > 0.085f && absDiff > 1.48f) {
                const float brakeScale = std::clamp(1.0f - (absDiff - 1.48f) * 0.20f * str * std::min(1.0f, dt * 35.0f), 0.72f, 1.0f);
                vel.x *= brakeScale;
                vel.y *= brakeScale;
            }
            g_playerMom.lastYaw = curRot;
        }
    }

    // 3. GTA 5 Environment Interactions:
    //    A. Low-Obstacle Auto-Step-Over (0.19m..0.54m flat ledges that don't require jumping)
    //    B. Dynamic Door / Movable Object Push-Open (hand forward when walking, elbow/shoulder barge when running!)
    //    C. Wall-Stop (clean standing idle when pushing straight into a solid static wall!)
    uint8_t* pad0 = sa::GetPad0();
    const bool padJump     = (*reinterpret_cast<const int16_t*>(pad0 + 0x1C) != 0);
    const bool jumpPressed = padJump || (integrations::sacoop::IsGameWindowFocused() &&
                                         ((GetAsyncKeyState(VK_SHIFT) & 0x8000) || (GetAsyncKeyState(VK_LSHIFT) & 0x8000)));
    const bool activeTask  = ped->HasActivePrimaryTask();
    const bool isStanding  = (*reinterpret_cast<const uint32_t*>(ped->Raw() + 0x46C) & 0x01u) != 0u;

    int16_t& stickX = *reinterpret_cast<int16_t*>(pad0 + 0x00);
    int16_t& stickY = *reinterpret_cast<int16_t*>(pad0 + 0x02);
    const bool stickHeld = (stickX != 0 || stickY != 0);

    // Compute world-space desired movement direction from camera + stick input
    const sa::CVector pedFwd = Normalize({ped->GetForward().x, ped->GetForward().y, 0.0f}, {0.0f, 1.0f, 0.0f});
    sa::CVector inputDir = pedFwd;
    if (stickHeld) {
        const sa::CMatrix* camMat = *reinterpret_cast<const sa::CMatrix* const*>(0x00B6F03C);
        const sa::CVector camFwdXY = camMat ? Normalize({camMat->up.x, camMat->up.y, 0.0f}, pedFwd) : pedFwd;
        const sa::CVector camRightXY{camFwdXY.y, -camFwdXY.x, 0.0f};
        const float fx = camFwdXY.x * static_cast<float>(-stickY) + camRightXY.x * static_cast<float>(stickX);
        const float fy = camFwdXY.y * static_cast<float>(-stickY) + camRightXY.y * static_cast<float>(stickX);
        inputDir = Normalize({fx, fy, 0.0f}, pedFwd);
    }

    // Active Low-Obstacle Step-Over progression
    if (g_playerMom.stepUpActive) {
        if (!cfg.enableLowStepOver || jumpPressed || isAiming || ped->IsInWater() || activeTask) {
            g_playerMom.stepUpActive = false;
        } else {
            g_playerMom.stepUpTimer += dt;
            const float u = std::clamp(g_playerMom.stepUpTimer / std::max(0.12f, g_playerMom.stepUpDuration), 0.0f, 1.0f);
            const float s = u * u * (3.0f - 2.0f * u);
            if (sa::CMatrix* pm = ped->GetMatrix()) {
                const float targetZ = g_playerMom.stepUpStartZ + (g_playerMom.stepUpTargetZ - g_playerMom.stepUpStartZ) * s;
                if (targetZ > pm->pos.z - 0.12f) {
                    pm->pos.z = targetZ;
                }
                const float basePace = (g_playerMom.stepUpDuration < 0.24f) ? 0.072f : 0.046f;
                const float stepSpd  = basePace + 0.026f * u;
                vel.x = g_playerMom.stepUpDir.x * stepSpd;
                vel.y = g_playerMom.stepUpDir.y * stepSpd;
                vel.z = 0.0f;
            }
            if (u >= 1.0f) {
                g_playerMom.stepUpActive     = false;
                g_playerMom.stepUpCooldownMs = nowMs + 340u;
            }
        }
        g_playerMom.wallStopped01 *= std::exp(-dt * 18.0f);
        g_playerMom.doorPush01    *= std::exp(-dt * 14.0f);
        return;
    }

    bool triggeredDoorPush = false;
    bool triggeredWallStop = false;

    if (isStanding && !jumpPressed && !activeTask && std::fabs(vel.z) < 0.10f &&
        integrations::sacoop::IsGameWindowFocused())
    {
        const sa::CVector pos = ped->GetPosition();
        float footGroundZ = pos.z - 1.0f;
        sa::CVector gNorm{0.0f, 0.0f, 1.0f};
        const bool hasFootGround = RaycastFootGround(ped, pos.x, pos.y, pos.z + 0.12f, pos.z - 1.45f, footGroundZ, gNorm);

        if (hasFootGround && stickHeld) {
            auto** pIgnore = reinterpret_cast<sa::CEntity**>(0x00B7CD68);
            sa::CEntity* prevIgn = *pIgnore;
            *pIgnore = ped;

            // --- A. Dynamic Door / Movable Object Push-Open ---
            if (cfg.enableDoorPush) {
                sa::CColPoint cpDoor{};
                sa::CEntity* hitDoor = nullptr;
                const sa::CVector dA{pos.x, pos.y, footGroundZ + 0.96f};
                const sa::CVector dB{pos.x + inputDir.x * 1.02f, pos.y + inputDir.y * 1.02f, footGroundZ + 0.96f};
                if (sa::ProcessLineOfSight(dA, dB, cpDoor, hitDoor, false, false, false, true, false, false, false, false)) {
                    bool isHingedDoor = false;
                    if (IsMovableDoorOrObject(hitDoor, isHingedDoor)) {
                        const float hitDist = std::hypot(cpDoor.m_vecPoint.x - pos.x, cpDoor.m_vecPoint.y - pos.y);
                        if (hitDist < 0.96f) {
                            const bool sprintHeld = (*reinterpret_cast<const int16_t*>(pad0 + 0x20) != 0);
                            const bool isRunning  = (speed >= 0.075f) || (sprintHeld && speed >= 0.045f);
                            triggeredDoorPush = true;
                            g_playerMom.doorPushIsRun       = isRunning;
                            g_playerMom.doorPushHoldUntilMs = nowMs + (isRunning ? 260u : 220u);

                            // Wake dynamic door/prop and apply smooth physical push force at real contact point!
                            if (hitDist < 0.84f) {
                                WakeDynamicObject(hitDoor);
                                const float mass = std::clamp(*reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(hitDoor) + 0x8C), 5.0f, 800.0f);
                                const float impulseScale = (isRunning ? 0.055f : 0.024f) * std::min(mass, 160.0f) * (dt * 50.0f);
                                const sa::CVector pushForce{inputDir.x * impulseScale, inputDir.y * impulseScale, 0.0f};
                                const sa::CVector relPt = cpDoor.m_vecPoint - hitDoor->GetPosition();
                                if (!isHingedDoor) {
                                    ApplyObjectMoveForce(hitDoor, pushForce);
                                }
                                ApplyObjectTurnForce(hitDoor, pushForce * (isHingedDoor ? 1.85f : 0.75f), relPt);
                            }
                        }
                    }
                }
            }

            // --- B. Low-Obstacle Auto-Step-Over (0.19m..0.54m flat ledges, excludes movable doors/props) ---
            bool startedStepOver = false;
            if (!triggeredDoorPush && cfg.enableLowStepOver && nowMs >= g_playerMom.stepUpCooldownMs) {
                sa::CColPoint cpLow{}, cpMid{}, cpWaist{};
                sa::CEntity* hitLow = nullptr;
                sa::CEntity* hitMid = nullptr;
                sa::CEntity* hitWaist = nullptr;

                const sa::CVector lowA{pos.x, pos.y, footGroundZ + 0.16f};
                const sa::CVector lowB{pos.x + pedFwd.x * 0.64f, pos.y + pedFwd.y * 0.64f, footGroundZ + 0.16f};
                bool blockedLow = sa::ProcessLineOfSight(lowA, lowB, cpLow, hitLow, true, false, false, true, false, false, false, false);
                sa::CColPoint cpHit = cpLow;
                sa::CEntity* lowEnt = hitLow;
                if (!blockedLow) {
                    const sa::CVector midA{pos.x, pos.y, footGroundZ + 0.34f};
                    const sa::CVector midB{pos.x + pedFwd.x * 0.66f, pos.y + pedFwd.y * 0.66f, footGroundZ + 0.34f};
                    blockedLow = sa::ProcessLineOfSight(midA, midB, cpMid, hitMid, true, false, false, true, false, false, false, false);
                    cpHit  = cpMid;
                    lowEnt = hitMid;
                }

                bool dummyHinge = false;
                if (blockedLow && IsMovableDoorOrObject(lowEnt, dummyHinge)) {
                    blockedLow = false;
                }

                const sa::CVector waistA{pos.x, pos.y, footGroundZ + 0.90f};
                const sa::CVector waistB{pos.x + pedFwd.x * 0.84f, pos.y + pedFwd.y * 0.84f, footGroundZ + 0.90f};
                const bool blockedHigh = blockedLow && sa::ProcessLineOfSight(waistA, waistB, cpWaist, hitWaist, true, false, false, true, false, false, false, false);

                if (blockedLow && !blockedHigh) {
                    *pIgnore = prevIgn;
                    float ledgeZ = footGroundZ;
                    sa::CVector ledgeN{0.0f, 0.0f, 1.0f};
                    const float hitDist2D = std::hypot(cpHit.m_vecPoint.x - pos.x, cpHit.m_vecPoint.y - pos.y);
                    const float probeDist = std::clamp(hitDist2D + 0.24f, 0.34f, 0.76f);
                    if (RaycastFootGround(ped, pos.x + pedFwd.x * probeDist, pos.y + pedFwd.y * probeDist,
                                          footGroundZ + 0.86f, footGroundZ + 0.14f, ledgeZ, ledgeN))
                    {
                        const float stepH = ledgeZ - footGroundZ;
                        if (stepH >= 0.19f && stepH <= 0.54f && ledgeN.z >= 0.88f) {
                            const float speedScale = 1.0f - SmoothStep(0.03f, 0.14f, speed) * 0.38f;
                            g_playerMom.stepUpActive   = true;
                            g_playerMom.stepUpTimer    = 0.0f;
                            g_playerMom.stepUpDuration = std::clamp((0.20f + stepH * 0.28f) * speedScale, 0.16f, 0.36f);
                            g_playerMom.stepUpHeight   = stepH;
                            g_playerMom.stepUpStartZ   = pos.z;
                            g_playerMom.stepUpTargetZ  = ledgeZ + 1.01f;
                            g_playerMom.stepUpStartPos = pos;
                            g_playerMom.stepUpDir      = pedFwd;
                            g_playerMom.stepUpLeadFoot ^= 1;
                            startedStepOver = true;
                        }
                    }
                    *pIgnore = ped;
                }
            }

            // --- C. GTA 5 Wall-Stop (Stop cleanly in standing idle instead of running in place into walls!) ---
            if (!triggeredDoorPush && !startedStepOver && cfg.enableWallStop) {
                sa::CColPoint cpW1{}, cpW2{};
                sa::CEntity* entW1 = nullptr;
                sa::CEntity* entW2 = nullptr;

                const sa::CVector w1A{pos.x, pos.y, footGroundZ + 0.92f};
                const sa::CVector w1B{pos.x + inputDir.x * 0.62f, pos.y + inputDir.y * 0.62f, footGroundZ + 0.92f};
                const bool hit1 = sa::ProcessLineOfSight(w1A, w1B, cpW1, entW1, true, true, false, true, false, false, false, false);

                const sa::CVector w2A{pos.x, pos.y, footGroundZ + 1.40f};
                const sa::CVector w2B{pos.x + inputDir.x * 0.62f, pos.y + inputDir.y * 0.62f, footGroundZ + 1.40f};
                const bool hit2 = sa::ProcessLineOfSight(w2A, w2B, cpW2, entW2, true, true, false, true, false, false, false, false);

                bool haveWall = false;
                sa::CColPoint cpWall{};
                sa::CEntity* entWall = nullptr;
                if (hit1 && hit2) {
                    const float d1 = std::hypot(cpW1.m_vecPoint.x - pos.x, cpW1.m_vecPoint.y - pos.y);
                    const float d2 = std::hypot(cpW2.m_vecPoint.x - pos.x, cpW2.m_vecPoint.y - pos.y);
                    haveWall = true;
                    cpWall   = (d1 <= d2) ? cpW1 : cpW2;
                    entWall  = (d1 <= d2) ? entW1 : entW2;
                } else if (hit1) {
                    haveWall = true;
                    cpWall   = cpW1;
                    entWall  = entW1;
                } else if (hit2) {
                    haveWall = true;
                    cpWall   = cpW2;
                    entWall  = entW2;
                }

                if (haveWall) {
                    bool dummyHinge = false;
                    const bool isMovable = IsMovableDoorOrObject(entWall, dummyHinge);
                    const float wallDist = std::hypot(cpWall.m_vecPoint.x - pos.x, cpWall.m_vecPoint.y - pos.y);
                    if (!isMovable && std::fabs(cpWall.m_vecNormal.z) < 0.42f && wallDist < 0.56f) {
                        const sa::CVector wallN = Normalize({cpWall.m_vecNormal.x, cpWall.m_vecNormal.y, 0.0f}, {-inputDir.x, -inputDir.y, 0.0f});
                        const float headOn = -Dot(inputDir, wallN);
                        // Stop cleanly only when pushing head-on into the wall (> ~44 deg); shallow angles still slide freely!
                        if (headOn > 0.72f) {
                            triggeredWallStop = true;

                            // Zero stick + sprint for this frame so CPlayerPed::ProcessControl smoothly idles CJ!
                            stickX = 0;
                            stickY = 0;
                            *reinterpret_cast<int16_t*>(pad0 + 0x20) = 0; // ButtonCross (Sprint)

                            // Cancel residual velocity pushing into the wall
                            const float intoWall = -Dot({vel.x, vel.y, 0.0f}, wallN);
                            if (intoWall > 0.0f) {
                                vel.x += wallN.x * intoWall;
                                vel.y += wallN.y * intoWall;
                            }
                            vel.x *= 0.25f;
                            vel.y *= 0.25f;

                            if (uint8_t* pData = reinterpret_cast<uint8_t*>(ped->GetPlayerData())) {
                                float& moveBlend = *reinterpret_cast<float*>(pData + 0x64);
                                if (std::isfinite(moveBlend) && moveBlend > 0.0f) {
                                    moveBlend *= std::exp(-dt * 16.0f);
                                    if (moveBlend < 0.06f) moveBlend = 0.0f;
                                }
                            }
                        }
                    }
                }
            }

            *pIgnore = prevIgn;
        }
    }

    // Smooth Wall-Stop & Door-Push weights
    const float tgtWall = triggeredWallStop ? 1.0f : 0.0f;
    g_playerMom.wallStopped01 += (tgtWall - g_playerMom.wallStopped01) * (1.0f - std::exp(-dt * (triggeredWallStop ? 20.0f : 14.0f)));

    const bool doorActive = triggeredDoorPush || (nowMs < g_playerMom.doorPushHoldUntilMs);
    const float tgtDoor = doorActive ? 1.0f : 0.0f;
    g_playerMom.doorPush01 += (tgtDoor - g_playerMom.doorPush01) * (1.0f - std::exp(-dt * (doorActive ? 16.0f : 9.0f)));
}

void InstallHooks() {
    g_origPedRender1 = reinterpret_cast<FnPedRender>(
        mem::HookCall(0x005E77FC, reinterpret_cast<uintptr_t>(&HookedPedRender1)));
    g_origPedRender2 = reinterpret_cast<FnPedRender>(
        mem::HookCall(0x005E780A, reinterpret_cast<uintptr_t>(&HookedPedRender2)));
    modlog::Info("[PedPhysics] Installed CPed::Render Foot-IK & Procedural Locomotion hooks (0x005E77FC, 0x005E780A).");
}

void OnWorldReset() {
    for (auto& s : g_pedStates) s = PedKinematicsState{};
    g_playerMom = PlayerMomentumState{};
}

void Shutdown() {
    if (g_playerMom.headingModified) {
        if (sa::CPed* ped = sa::FindPlayerPed(0); sa::IsPedValid(ped)) {
            *reinterpret_cast<float*>(ped->Raw() + 0x560) = g_playerMom.savedHeadingRate;
        }
    }
    OnWorldReset();
}

} // namespace gta5phys::ped
