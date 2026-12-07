#pragma once
#include <algorithm>
#include <string>
#include <windows.h>
#include "common_utils.hpp"
#include "gtasav_config.hpp"

namespace gta5phys {

struct PhysicsConfig {
    bool  enableLog              = true;

    // Ped movement & procedural GTA 5 body animation
    bool  enableHumanMomentum    = true;
    float momentumStrength       = 1.0f;
    bool  enableProceduralMotion = true;
    float leanStrength           = 1.0f;
    bool  enableHeadLookAt       = true;
    bool  enableWaterWading      = true;

    // GTA 5 Environment Interactions (Wall-Stop, Dynamic Door/Object Push, Low-Obstacle Step-Over)
    bool  enableWallStop         = true;
    bool  enableDoorPush         = true;
    bool  enableLowStepOver      = true;

    // Analytical 2-bone Foot-IK (natural height & slope alignment without squashing CJ into the ground)
    bool  enableFootIK           = true;
    bool  enableNpcFootIK        = true;
    float npcFootIKRadius        = 22.0f;
    float footSlopeAlign         = 1.0f;
    float maxPelvisDrop          = 0.18f;
};

inline PhysicsConfig& Cfg() {
    static PhysicsConfig s{};
    return s;
}

inline void LoadConfig(HMODULE hModule) {
    (void)hModule;
    const std::string ini = gtasav_cfg::ResolveIniPath("GTA5Physics.ini");
    const char* p = ini.c_str();
    const char* movSec = gtasav_cfg::ResolveSection("PhysicsMovement", "PedMovement");
    const char* ikSec  = gtasav_cfg::ResolveSection("PhysicsFootIK",   "PedFootIK");
    auto& c = Cfg();

    c.enableLog              = common::IniReadBool (p, "General", "EnableLog",              true);

    c.enableHumanMomentum    = common::IniReadBool (p, movSec,    "EnableHumanMomentum",    true);
    c.momentumStrength       = std::clamp(common::IniReadFloat(p, movSec, "MomentumStrength", 1.0f), 0.35f, 1.80f);
    c.enableProceduralMotion = common::IniReadBool (p, movSec,    "EnableProceduralMotion", true);
    c.leanStrength           = std::clamp(common::IniReadFloat(p, movSec, "LeanStrength", 1.0f), 0.0f, 1.80f);
    c.enableHeadLookAt       = common::IniReadBool (p, movSec,    "EnableHeadLookAt",       true);
    c.enableWaterWading      = common::IniReadBool (p, movSec,    "EnableWaterWading",      true);

    c.enableWallStop         = common::IniReadBool (p, movSec,    "EnableWallStop",         true);
    c.enableDoorPush         = common::IniReadBool (p, movSec,    "EnableDoorPush",         true);
    c.enableLowStepOver      = common::IniReadBool (p, movSec,    "EnableLowStepOver",      true);

    c.enableFootIK           = common::IniReadBool (p, ikSec,     "EnableFootIK",           true);
    c.enableNpcFootIK        = common::IniReadBool (p, ikSec,     "EnableNpcFootIK",        true);
    c.npcFootIKRadius        = std::clamp(common::IniReadFloat(p, ikSec, "NpcFootIKRadius", 22.0f), 6.0f, 45.0f);
    c.footSlopeAlign         = std::clamp(common::IniReadFloat(p, ikSec, "FootSlopeAlign", 1.0f), 0.0f, 1.35f);
    c.maxPelvisDrop          = std::clamp(common::IniReadFloat(p, ikSec, "MaxPelvisDrop", 0.18f), 0.06f, 0.28f);
}

} // namespace gta5phys
