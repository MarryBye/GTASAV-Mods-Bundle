#pragma once
#include <cstdint>
#include <windows.h>

namespace uikit_imgui {

// Installs lazy D3D9 Present/Reset + WndProc hooks, scans lang\*.ini, and exposes modbus::ImGuiApi on SharedBus.
void Init(HMODULE hModule, const char* configuredLangCode);

// Ensures D3D9 device & WndProc are hooked (safe to call every frame / during loading screen).
void EnsureAttached();

// Advances per-frame mouse/hint click snapshot & auto .gxt language sync at start of game tick.
void BeginInputTick();

// Clean shutdown on DLL_PROCESS_DETACH.
void Shutdown();

} // namespace uikit_imgui
