#pragma once
#include <cstdint>
#include <windows.h>

namespace uikit_imgui {

// Installs lazy D3D9 Present/Reset + WndProc + CText::Load hooks, scans fonts/ + lang/ + text/*.gxt, and exposes ImGuiApi.
void Init(HMODULE hModule, const char* configuredLangCode, const char* configuredFontId, const char* configuredGameGxt);

// Ensures D3D9 device & WndProc are hooked (safe to call every frame / during loading screen).
void EnsureAttached();

// Advances per-frame mouse/hint click snapshot & auto .gxt language sync at start of game tick.
void BeginInputTick();

// Reloads theme, language, font, and game GXT live from INI without restarting.
void ReloadFromIni(const char* configuredLangCode, const char* configuredFontId, const char* configuredGameGxt);

// Clean shutdown on DLL_PROCESS_DETACH.
void Shutdown();

} // namespace uikit_imgui
