# GTASAV-Mods-Bundle

A modular pack of **8 C++20 32-bit ASI plugins** for **GTA San Andreas 1.0 US (Hoodlum)**. It brings GTA V / GTA Online mechanics, ETS 2-style vehicle wear, and a full Dear ImGui UI overhaul to GTA SA while keeping the classic dark San Andreas look.

The only requirement is **Ultimate ASI Loader** (no CLEO, no MoonLoader, no external runtimes). You can install the whole bundle or only the plugins you want — every module detects the others automatically at runtime through a shared bus (`mod_bus.hpp`).

---

## Screenshots

| Main Menu (SA-COOP Multiplayer) | ModLoader Integration |
|---|---|
| ![SA-COOP Tab](screenshots/menu-sacoop.png) | ![ModLoader Tab](screenshots/menu-modloader.png) |

| Redefine Controls | Multi-Language & GXT Switching |
|---|---|
| ![Controls](screenshots/menu-controls.png) | ![Languages](screenshots/menu-language.png) |

| HUD, Radar & Subtitles | Inline Keycap Icons in Tutorials |
|---|---|
| ![HUD](screenshots/hud-overview.png) | ![Keycap Icons](screenshots/hud-keycap-tutorial.png) |

| Weapon Wheel & Stats | 90s Mobile Phone Hub |
|---|---|
| ![Weapon Wheel](screenshots/weapon-wheel.png) | ![Phone](screenshots/phone-hub.png) |

| Vehicle Workshop & Wear | Performance Preview & 3D Camera |
|---|---|
| ![Workshop](screenshots/workshop-main.png) | ![Engine Upgrade](screenshots/workshop-engine.png) |

| Ammu-Nation Store | Weapon Attachments & Stats |
|---|---|
| ![Ammu-Nation](screenshots/ammu-categories.png) | ![Weapon Attachments](screenshots/ammu-barrel.png) |

---

## Key Features

- **Full Dear ImGui (DX9) + Unicode TTF UI Overhaul:** Replaces vanilla RenderWare menus, main/pause screens, loading screens, HUD, radar frame, subtitles, mission banners, timers/counters, help boxes, and shop menus with crisp ImGui rendering.
- **Custom Fonts:** Includes built-in font presets plus live loading of custom `.ttf` / `.otf` files dropped into `fonts/`, switchable right from `Options -> Display -> UI Font` or `GTA5UIKit.ini`.
- **Automatic Multi-Language & `.gxt` Support:** Reads all `.gxt` files in the game's `text/` folder (English, Russian MSKL/CP1251, Spanish, French, German, Italian, etc.), syncs mod translations from `lang/*.ini` automatically, and lets you add new language files on the fly.
- **Inline Vector Keycap & Mouse Icons:** Replaces GTA SA's raw `~k~~ACTION~` control names inside tutorial/help notifications with clean inline keycap pills and mouse icons across all `.gxt` languages.
- **Unified Mouse & Keyboard Controls:** Consistent navigation everywhere — `W`/`S`, arrows, or mouse wheel to scroll; `A`/`D` or left/right arrows to change values; `Q`/`E` to switch tabs/pages; `LMB`/`F`/`Enter` to select; `RMB`/`Backspace`/`Esc` to go back; clickable bottom hint pills.
- **Interactive 3D Shop Cameras:** Hold `LMB` outside the menu to orbit the camera (or rotate the 3D weapon model in Ammu-Nation), use mouse wheel to zoom, and press `C` to reset — works in workshops, dealerships, Ammu-Nation, clothing stores, barbers, and tattoo parlors.
- **Singleplayer & SA-COOP Ready:** Works in both singleplayer (clean New Game and `GTASAsf1..8` save slots without modifying `.b` files) and **SA-COOP** (isolated per-player profiles `*_coop_<Nick>.ini`, no slow-motion in weapon wheel/menus, input and entity guards).

---

## Modules

| Plugin | Folder | What it does |
|---|---|---|
| **GTA5UIKit.asi** | `ModDev_UIKit/` | Core ImGui DX9 host, Unicode font loader, language/GXT manager, shared component kit, HUD/radar/subtitle overhaul, and restyling of vanilla GTA SA menus (barbers, tattoos, gyms, betting) and top-left help notifications. |
| **GTA5ModernMenu.asi** | `ModDev_ModernMenu/` | Modernized Main Menu and Pause Menu with top tabs (`Q`/`E` or mouse), live Player Overview, scrollable Stats/Brief/Saves/Controls, framed native Interactive Map, and built-in `Mods` (ModLoader) and `Multiplayer` (SA-COOP) tabs. |
| **GTA5Progression.asi** | `ModDev_Progression/` | Rank 1–25 XP system with top-center XP bar, rising `+XP` popups, hostile-only combat XP (plus missions, territories, wanted escapes, stunts, collectibles), and rank-gated unlocks across shops and the phone. |
| **GTA5AmmuNation.asi** | `ModDev_GTA5Weapons/` | Revamped Ammu-Nation with weapon attachments (suppressor, compensator, extended/drum mags, reflex/scope optics with RMB zoom, foregrip, heavy barrel, 3D laser sight), optional 3D weapon parts, custom audio (`bass.dll` optional), multi-weapon inventory per slot, and an 8-sector Weapon Wheel (`TAB` / Mouse Wheel, no slow-mo). |
| **GTA5GarageAndTuning.asi** | `ModDev_GTA5Garage/` | Performance and visual tuning across all 5 workshops for any land vehicle (including bikes and lowrider/tuner shops), 10 personal vehicles with safehouse persistence, mechanic delivery, insurance, ETS 2-style mechanical wear and servicing, and dealerships in LS, SF, and LV. |
| **GTA5Inventory.asi** | `ModDev_Inventory/` | Takeaway snacks and meals from Burger Shot, Cluckin' Bell, Well Stacked Pizza, and diners stored in pocket inventory, plus 4 tiers of spare body armor (also buyable in Ammu-Nation). Uses `F7` standalone or embeds into the Phone. |
| **GTA5Phone.asi** | `ModDev_Phone/` | 1990s mobile phone (`F6`) with 4 LCD themes, ringtones, silent mode, and handset animation. Connects Contacts (Mechanic, Wanted-level removal, Insurance, EMS), Food & Armor, CJ Wardrobe (8 auto-equip outfits + restyled clothing stores), Online Dealership, Arsenal, Rank & Unlocks, and SA-COOP Player List (`F2`). |
| **GTA5EarlyUnlock.asi** | `ModDev_EarlyUnlock/` | Opens all mod shops, dealerships, Ammu-Nation branches, clothing shops, barbers, tattoo parlors, gyms, and restaurants from the start of a new game, with mission-safety guards and duplicate-free radar blips. |

---

## Compatibility & Integrations

Built and tested for **GTA San Andreas 1.0 US (Hoodlum)** alongside:

- **[SA-COOP](https://github.com/Karimov-Akbar/sa-coop)** — Dedicated `Multiplayer` tab in the main menu (`coop.ini` editor, Host/Join launch, startup popup suppression, dark UI styling for SA-COOP windows, mid-session save/load lock, per-player save isolation, shared cooldowns).
- **[ModLoader](https://github.com/thelink2012/modloader)** — Dedicated `Mods` tab in the main/pause menu with live `modloader.ini` config, per-mod enable/disable toggles, and priority controls.
- **[Widescreen Fix](https://github.com/ThirteenAG/WidescreenFixesPack)** — Aspect-ratio scaling sync, `30–240 FPS` Frame Limiter and `Cutscene Borders` controls inside `Options -> Display`.
- **[SilentPatch](https://github.com/CookiePLMonster/SilentPatch)** — Safe chained hooks with no address conflicts.
- **Proper Shaders / DXVK** — Full RenderWare 3.6 render-state guards and clean D3D9 device reset handling.
- **ModelExtras & Limit Adjusters** — Relocated handling table and extended model-info support.
- **MSKL / SanLtd & Standard `.gxt` Translations** — Full Unicode decoding for Russian (MSKL + CP1251) and official Western `.gxt` tables (English, Spanish, French, German, Italian).

---

## Installation

1. Make sure you have **GTA San Andreas 1.0 US (Hoodlum)** and **Ultimate ASI Loader** (with **ModLoader** recommended).
2. Copy the `GTASAV` folder from `dist/GTASAV/` (or the latest GitHub Release archive) into your `Grand Theft Auto San Andreas/modloader/` folder:
   ```text
   Grand Theft Auto San Andreas/
   └── modloader/
       └── GTASAV/
           ├── GTA5UIKit.asi
           ├── GTA5ModernMenu.asi
           ├── GTA5Progression.asi
           ├── GTA5AmmuNation.asi
           ├── GTA5GarageAndTuning.asi
           ├── GTA5Inventory.asi
           ├── GTA5Phone.asi
           ├── GTA5EarlyUnlock.asi
           ├── fonts/
           ├── lang/
           └── *.ini
   ```
3. *(Optional)* Drop any `.ttf` or `.otf` font files into `modloader/GTASAV/fonts/` and select them in-game under `Options -> Display -> UI Font`.
4. *(Optional)* Add or edit translations in `modloader/GTASAV/lang/*.ini`.

---

## Building from Source

Requires 32-bit MinGW-w64 (`pacman -S mingw-w64-i686-gcc` in MSYS2):

```powershell
# Compile all 8 plugins into dist\GTASAV\
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-all.ps1 -OverwriteIni

# Build only specific modules
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-all.ps1 -Only GTA5UIKit,GTA5ModernMenu
```

---

## License

[MIT](LICENSE)
