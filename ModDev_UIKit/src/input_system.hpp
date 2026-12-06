#pragma once
#include <windows.h>

namespace uikit_input {

void Init(HMODULE hModule);
void OnGameFrame();     // Runs every CGame::Process frame right after CPad::UpdatePads (SilentPatch-safe!)
void TickFromPresent(); // Keeps UI bindings responsive during Main Menu / Pause Menu
void Shutdown();

} // namespace uikit_input
