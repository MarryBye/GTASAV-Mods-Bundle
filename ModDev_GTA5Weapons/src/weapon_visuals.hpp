#pragma once
#include <cstdint>
#include "weapon_data.hpp"

namespace wvis {

// Installs RenderEffects hook (0x0053E1E0 -> CWeaponEffects::Render) for 3D attachments + laser beam
void InstallHooks();

// Live preview override when browsing attachments inside Ammu-Nation
// previewObjHandle: optional floating 3D showcase CObject handle to attach 3D mods onto directly!
void SetPreviewOverride(bool active, uint32_t weaponId, const wdata::WeaponLoadout& previewLoadout,
                        int32_t previewObjHandle = -1);

} // namespace wvis
