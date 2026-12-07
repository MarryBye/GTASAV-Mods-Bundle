# GTASAV-Mods-Bundle

A modular pack of **9 C++20 32-bit ASI plugins** for **GTA San Andreas 1.0 US (Hoodlum)**. It brings GTA V / GTA Online mechanics, GTA 5 character kinematics & Foot-IK, ETS 2-style vehicle wear, and a full Dear ImGui UI & Theme overhaul to GTA SA.

The only requirement is **Ultimate ASI Loader** (no CLEO, no MoonLoader, no external runtimes). You can install the whole bundle or only the plugins you want — every module detects the others automatically at runtime through a shared bus (`mod_bus.hpp`).

---

## Character Kinematics & Physics (`GTA5Physics.asi`)

| GTA 5 Wall-Stop | Dynamic Door Push (Walk Hand / Sprint Elbow) | Locomotion Momentum & Banking |
|---|---|---|
| ![Wall-Stop](screenshots/physics-wall-stop.gif) | ![Door Push](screenshots/physics-door-push.gif) | ![Momentum & Lean](screenshots/physics-momentum.gif) |

---

## Screenshots

### Live Theme Engine & HUD Styles

| Theme & UI Customizer (Midnight Glass) | Theme & UI Customizer (Vice Neon) |
|---|---|
| ![Midnight Glass Theme](screenshots/theme-midnight.png) | ![Vice Neon Theme](screenshots/theme-vice-neon.png) |

| GTA V / VI Frameless HUD & Foot-IK on Curbs | GTA SA Classic HUD (Dear ImGui) |
|---|---|
| ![GTA V / VI HUD](screenshots/hud-gtav-square.png) | ![GTA SA Classic HUD](screenshots/hud-gtasa-classic.png) |

| GTA IV Circle Ring Radar | GTA SA Classic + Circle Radar |
|---|---|
| ![Circle Ring Radar](screenshots/hud-gtav-circle.png) | ![Classic Circle Radar](screenshots/hud-gtasa-circle.png) |

| Top-Right Vitals Layout | GTA 6 Crosshair & Over-The-Shoulder Aim |
|---|---|
| ![Top-Right Vitals](screenshots/hud-gtav-topvitals.png) | ![Aiming & Crosshair](screenshots/aim-crosshair.png) |

### Gameplay, Wheels, Shops & Menus

| GTA 5 Radio Wheel (12 Native Logos) | Weapon Wheel & Stats |
|---|---|
| ![Radio Wheel](screenshots/radio-wheel.png) | ![Weapon Wheel](screenshots/weapon-wheel.png) |

| Ammu-Nation 3D Preview & Rank XP | 90s Mobile Phone / Pager Hub |
|---|---|
| ![Ammu-Nation](screenshots/ammu-nation.png) | ![Phone Hub](screenshots/phone-hub.png) |

| Vehicle Workshop & Wear | Performance Preview & 3D Camera |
|---|---|
| ![Workshop](screenshots/workshop-main.png) | ![Engine Upgrade](screenshots/workshop-engine.png) |

| Inline Keycap Icons in Tutorials | Multi-Language & `.gxt` Switching |
|---|---|
| ![Keycap Icons](screenshots/hud-keycap-tutorial.png) | ![Languages](screenshots/menu-language.png) |

| Main Menu (SA-COOP Multiplayer) | ModLoader Integration |
|---|---|
| ![SA-COOP Tab](screenshots/menu-sacoop.png) | ![ModLoader Tab](screenshots/menu-modloader.png) |

| Redefine Controls | |
|---|---|
| ![Controls](screenshots/menu-controls.png) | |

---

## Key Features

- **Full Dear ImGui (DX9) + Global RenderWare Interceptor:** Replaces vanilla RenderWare menus, main/pause screens, loading screens, HUD, subtitles, mission banners, timers/counters, help boxes, and shop menus — and globally intercepts remaining `CFont::PrintString` & `CSprite2d::DrawRect` calls into crisp Unicode Dear ImGui.
- **Live Theme & HUD Customizer:** Built-in presets (`Modern SA`, `GTA V Blue`, `Midnight Glass`, `Vice Neon`, `Warm Noir`, `Minimal Frameless`, `Grove Street`, `Cyber Gold`), granular color/glass/rounding/opacity controls, switchable **`GTA V / VI`** frameless HUD or **`GTA SA Classic (ImGui)`** HUD, plus Square (GTA V) / Circle Ring (GTA IV) radar shapes.
- **GTA 5 Character Kinematics & Analytical Foot-IK (`GTA5Physics.asi`):** Natural 2-bone Foot-IK & slope ankle alignment (CJ + nearby NPCs), speed-dependent locomotion momentum & cornering lean, camera head glance, low-obstacle auto-step-over, **GTA 5 Wall-Stop**, and **Dynamic Door Push-Open** (hand forward on walk, elbow/shoulder barge on sprint). Pure ped-only hooks — 100% compatible with vehicle physics mods.
- **GTA 5 Radio Wheel & GTA 6 Aiming:** Hold `R` in vehicles for a 12-station Radio Wheel using native `FRONTEN1.TXD` station icons, plus GTA 6-style dynamic ImGui crosshair and over-the-shoulder aiming camera.
- **Custom Fonts & Multi-Language `.gxt` Support:** Load any `.ttf`/`.otf` from `fonts/`, automatically sync with any game `text/*.gxt` (English, Russian MSKL/CP1251, German, Spanish, French, Italian), and add custom `lang/*.ini` packs live.
- **Unified Mouse & Keyboard Controls + Interactive 3D Shop Cameras:** Consistent navigation everywhere (`W`/`S`, arrows, mouse wheel, `Q`/`E` tabs, `LMB`/`F`/`Enter`, `RMB`/`Backspace`, clickable bottom hint pills) plus `LMB`-drag orbit and scroll zoom in every shop.
- **Singleplayer & SA-COOP Ready:** Works cleanly in both singleplayer (`GTASAsf1..8` without mutating `.b` files) and **SA-COOP** (`*_coop_<Nick>.ini` per-player profiles, zero slow-motion in wheels/menus).

---

## Modules

| Plugin | Folder | What it does |
|---|---|---|
| **GTA5UIKit.asi** | `ModDev_UIKit/` | Core ImGui DX9 host, Live Theme Engine, Unicode font loader, language/GXT manager, shared component kit, frameless `GTA V / VI` & `GTA SA Classic` HUD, Radio Wheel, GTA 6 crosshair & OTS aim camera, subtitle/loading overhaul, and global RenderWare UI interception. |
| **GTA5ModernMenu.asi** | `ModDev_ModernMenu/` | Modernized Main Menu and Pause Menu with top tabs (`Q`/`E` or mouse), live `Theme & UI` editor, Player Overview, scrollable Stats/Brief/Saves/Controls, framed native Interactive Map, and built-in `Mods` (ModLoader) and `Multiplayer` (SA-COOP) tabs. |
| **GTA5Physics.asi** | `ModDev_GTA5Physics/` | GTA 5 ped kinematics: analytical 2-bone Foot-IK & slope foot alignment (CJ + nearby NPCs), locomotion momentum & cornering lean, camera head look-at, water wading, low-obstacle step-over, Wall-Stop, and Dynamic Door Push-Open (hand walk / elbow sprint). Ped-only — leaves vehicle physics untouched. |
| **GTA5Progression.asi** | `ModDev_Progression/` | Rank 1–25 XP system with top-center XP bar, rising `+XP` popups, hostile-only combat XP (plus missions, territories, wanted escapes, stunts, collectibles), and rank-gated unlocks across shops and the phone. |
| **GTA5AmmuNation.asi** | `ModDev_GTA5Weapons/` | Revamped Ammu-Nation with interactive 3D weapon preview, **addon weapon support** (Fastman92 Limit Adjuster / ModLoader), weapon attachments (suppressor, compensator, extended/drum mags, reflex/scope optics with RMB zoom, foregrip, heavy barrel, 3D laser sight), optional 3D weapon parts, custom audio (`bass.dll` optional), automatic multi-weapon pickup per slot, and a complete 9-sector Weapon Wheel (configurable `TAB` / Mouse Wheel trigger, no slow-mo). |
| **GTA5GarageAndTuning.asi** | `ModDev_GTA5Garage/` | Performance and visual tuning across all 5 workshops for any land vehicle (including bikes, lowrider/tuner shops, and **addon vehicles**), 10 personal vehicles with safehouse persistence, mechanic delivery, insurance, ETS 2-style mechanical wear and servicing, and dealerships in LS, SF, and LV (including an Addon Vehicles class). |
| **GTA5Inventory.asi** | `ModDev_Inventory/` | Takeaway snacks and meals from Burger Shot, Cluckin' Bell, Well Stacked Pizza, and diners stored in pocket inventory, plus 4 tiers of spare body armor (also buyable in Ammu-Nation). Uses `F7` standalone or embeds into the Phone. |
| **GTA5Phone.asi** | `ModDev_Phone/` | 1990s mobile phone / pager (`F6`) with 4 LCD themes, ringtones, silent mode, and handset animation. Connects Contacts (Mechanic, Wanted-level removal, Insurance, EMS), Food & Armor, CJ Wardrobe (8 auto-equip outfits + restyled clothing stores), Online Dealership, Arsenal, Rank & Unlocks, and SA-COOP Player List (`F2`). |
| **GTA5EarlyUnlock.asi** | `ModDev_EarlyUnlock/` | Opens all mod shops, dealerships, Ammu-Nation branches, clothing shops, barbers, tattoo parlors, gyms, and restaurants from the start of a new game, with mission-safety guards and duplicate-free radar blips. |

---

## Compatibility & Integrations

Built and tested for **GTA San Andreas 1.0 US (Hoodlum)** alongside:

- **[SA-COOP](https://github.com/Karimov-Akbar/sa-coop)** — Dedicated `Multiplayer` tab in the main menu (`coop.ini` editor, Host/Join launch, startup popup suppression, dark UI styling for SA-COOP windows, mid-session save/load lock, per-player save isolation, shared cooldowns).
- **[ModLoader](https://github.com/thelink2012/modloader)** — Dedicated `Mods` tab in the main/pause menu with live `modloader.ini` config, per-mod enable/disable toggles, and priority controls.
- **[Widescreen Fix](https://github.com/ThirteenAG/WidescreenFixesPack)** — Aspect-ratio scaling sync, `30–240 FPS` Frame Limiter and `Cutscene Borders` controls inside `Options -> Display`.
- **[SilentPatch](https://github.com/CookiePLMonster/SilentPatch)** — Safe chained hooks with no address conflicts.
- **Proper Shaders / DXVK** — Full RenderWare 3.6 render-state guards and clean D3D9 device reset handling.
- **Proper Ragdoll / Vehicle Physics Mods (e.g. Izzy's `LivelyVehiclePhysics`)** — `GTA5Physics.asi` automatically yields skeleton control to ragdolls/tasks and installs zero vehicle hooks.
- **ModelExtras & Limit Adjusters (FLA / OLA)** — Relocated handling & weapon-info tables, extended 16-bit model IDs, and automatic addon vehicle/weapon discovery from `modloader/` and `gta.dat`.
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
           ├── GTA5Physics.asi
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
4. *(Optional)* Customize HUD style, radar shape, and colors live under `Options -> Theme & UI`, or edit translations in `modloader/GTASAV/lang/*.ini`.

---

## Building from Source

Requires 32-bit MinGW-w64 (`pacman -S mingw-w64-i686-gcc` in MSYS2):

```powershell
# Compile all 9 plugins into dist\GTASAV\
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-all.ps1 -OverwriteIni

# Build only specific modules
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-all.ps1 -Only GTA5UIKit,GTA5ModernMenu,GTA5Physics
```

---

## License

[MIT](LICENSE)
