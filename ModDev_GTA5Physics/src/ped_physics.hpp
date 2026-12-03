#pragma once
#include "sa_sdk.hpp"

namespace gta5phys::ped {

void InstallHooks();
void TickPreScripts();
void OnWorldReset();
void Shutdown();

} // namespace gta5phys::ped
