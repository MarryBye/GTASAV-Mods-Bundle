# GTASAV-Mods-Bundle

An all-in-one **C++20 32-bit ASI plugin (`GTASAV.asi`)** for **GTA San Andreas 1.0 US (Hoodlum)** unifying 10 modular subsystems: GTA V / GTA Online gameplay mechanics, GTA 5 character kinematics & Foot-IK, ETS 2-style vehicle wear, a full Dear ImGui UI & Theme overhaul, and an **In-Game Mod Manager & Universal `.INI` Configurator** with live config reload.

The only requirement is **Ultimate ASI Loader** (no CLEO, no MoonLoader, no external runtimes). Every gameplay module — including the developer testing sandbox — can be toggled on/off and configured live inside the game menu (`Mods -> GTASAV`) without restarting.

---

## Character Kinematics & Physics (`GTASAV.asi` — Physics Module)

| GTA 5 Wall-Stop | Dynamic Door Push (Walk Hand / Sprint Elbow) | Locomotion Momentum & Banking |
|---|---|---|
| ![Wall-Stop](screenshots/physics-wall-stop.gif) | ![Door Push](screenshots/physics-door-push.gif) | ![Momentum & Lean](screenshots/physics-momentum.gif) |

---

## Screenshots

### Mod Manager, `.INI` Configurator & Controls Studio

| In-Game Mod Manager (Filter & Sort) | Universal `.INI` Configurator & Live Module Switches |
|---|---|
| ![Mod Manager](screenshots/menu-modloader.jpg) | ![Universal INI Configurator](screenshots/menu-mod-config.jpg) |

| Controls Studio (2-Column Categories) | Multi-Device Keybind Editor (KB + Gamepad) |
|---|---|
| ![Controls Studio](screenshots/menu-controls.jpg) | ![Keybind Editor](screenshots/menu-controls-bind.jpg) |

| Main Menu (SA-COOP Multiplayer) | Multi-Language & `.gxt` Switching |
|---|---|
| ![SA-COOP Tab](screenshots/menu-sacoop.jpg) | ![Languages](screenshots/menu-language.jpg) |

### Vector Map, A* GPS & Smart Radar

| Interactive Vector Pause Map, Waypoints & A* Road GPS | Radar: Blips, Weapon / Health / Armor Pickups |
|---|---|
| ![Vector Map & GPS](screenshots/map-vector-gps.jpg) | ![Radar Blips & Pickups](screenshots/radar-blips-pickups.jpg) |

| Procedural Interior Radar (Floor 1) | Interior Radar with Automatic Floor Detection (Floor 2) |
|---|---|
| ![Interior Radar 1F](screenshots/radar-interior-1f.jpg) | ![Interior Radar 2F](screenshots/radar-interior-2f.jpg) |

| Police (Blue) & Hostile (Red) Radar Blips |
|---|
| ![Police Blips](screenshots/radar-police.jpg) |

### Live Theme Engine & HUD Styles

| Theme & UI Customizer (Midnight Glass) | Theme & UI Customizer (Vice Neon) |
|---|---|
| ![Midnight Glass Theme](screenshots/theme-midnight.jpg) | ![Vice Neon Theme](screenshots/theme-vice-neon.png) |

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

| GTA 5 Radio Wheel (`TAB` / `R` + 12 Native Logos) | 9-Sector Weapon Wheel & Stats |
|---|---|
| ![Radio Wheel](screenshots/radio-wheel.jpg) | ![Weapon Wheel](screenshots/weapon-wheel.jpg) |

| Ammu-Nation 3D Preview & Attachments | 90s Mobile Phone / Pager Hub |
|---|---|
| ![Ammu-Nation](screenshots/ammu-nation.jpg) | ![Phone Hub](screenshots/phone-hub.jpg) |

| Vehicle Workshop & Wear | Performance Preview & 3D Camera |
|---|---|
| ![Workshop](screenshots/workshop-main.jpg) | ![Engine Upgrade](screenshots/workshop-engine.png) |

| Takeaway Restaurants & Pocket Inventory | Inline Keycap Icons in Tutorials |
|---|---|
| ![Takeaway Restaurant](screenshots/food-shop.jpg) | ![Keycap Icons](screenshots/hud-keycap-tutorial.png) |

---

## Key Features

- **In-Game Mod Manager & Universal `.INI` Configurator (`Mods` Tab):** Browse, filter (`All` / `ModLoader` / `With Config` / `No Config` / `Enabled` / `Disabled`), sort (`Enabled First` / `Disabled First` / `A-Z`), and configure **both ModLoader mods AND external mods** (`scripts/`, `cleo/`, `plugins/`, game root) right from the Main or Pause menu. Manage On/Off toggles, ModLoader Priority, and **every `.ini` setting** with comment-parsed descriptions, lossless saves, pending-changes confirmation modals (`F5` Save / `R` Discard), and **live reload without restarting** (instant reload for `GTASAV.ini`, automatic cheat-code reload for `Proper Shaders`, `Proper Ragdoll`, `MixSets`, `Manual Driveby Refixed`, CLEO 5 live script hot-reloading, and ModLoader `AutoRefresh`).
- **Unified Single-ASI Distribution (`GTASAV.asi` + `GTASAV.ini`):** All 10 modules (including `DevSandbox`, off by default) ship inside ONE lightweight `GTASAV.asi` with a single `GTASAV.ini` — toggle any module or tweak any parameter live in-game!
- **Full Dear ImGui (DX9) + Global RenderWare Interceptor & Lucide UI Icons:** Replaces vanilla RenderWare menus, main/pause screens, loading screens, HUD, subtitles, mission banners, timers/counters, help boxes, and shop menus with crisp Lucide vector icons — and globally intercepts remaining `CFont::PrintString` & `CSprite2d::DrawRect` calls while keeping 1st-person Sniper/Camera viewfinders clean.
- **Dear ImGui Vector Radar & Interactive Pause Map with A\* GPS:** Procedural road network (loaded from `gta3.img` paths, height-sorted overpasses), streamed building footprints, built-in A\* road GPS to waypoints and mission objectives (auto-trims as you drive, clears on arrival), place/clear waypoints with `RMB`/`T`, Lucide vector blip icons, personal vehicle marker, weapon/health/armor pickup markers, red hostile & blue police blips, and a **procedural interior radar** that scans any interior with automatic floor detection. Toggle live with `VectorRadar=1`.
- **Live Theme & HUD Customizer:** Built-in presets (`Modern SA`, `GTA V Blue`, `Midnight Glass`, `Vice Neon`, `Warm Noir`, `Minimal Frameless`, `Grove Street`, `Cyber Gold`), granular color/glass/rounding/opacity controls, switchable **`GTA V / VI`** frameless HUD or **`GTA SA Classic (ImGui)`** HUD, plus Square (GTA V) / Circle Ring (GTA IV) radar shapes.
- **GTA 5 Character Kinematics & Analytical Foot-IK:** Natural 2-bone Foot-IK & slope ankle alignment (CJ + nearby NPCs), speed-dependent locomotion momentum & cornering lean, camera head glance, low-obstacle auto-step-over, **GTA 5 Wall-Stop**, and **Dynamic Door Push-Open** (hand forward on walk, elbow/shoulder barge on sprint). Pure ped-only hooks — 100% compatible with vehicle physics mods.
- **GTA 5 Radio & Weapon Wheels + GTA 6 Aiming & Over-The-Shoulder RPGs:** Hold `TAB` (or `R`) in vehicles for the 13-station Radio Wheel with live **Vehicle Stats (including wear breakdown)**, **Character Stats**, and **Equipped Weapon Stats** cards; configure Weapon & Radio Wheel triggers independently in Controls Studio; plus GTA 6-style dynamic ImGui crosshair, accuracy-scaled weapon spread, and over-the-shoulder aiming for **all firearms, RPG, and Heat-Seeking RPG** (with 2D target lock-on brackets).
- **Custom Fonts & Multi-Language `.gxt` Support:** Load any `.ttf`/`.otf` from `fonts/`, automatically sync with any game `text/*.gxt` (English, Russian MSKL/CP1251, German, Spanish, French, Italian), and add custom `lang/*.ini` packs live.
- **Unified Mouse & Keyboard Controls + Interactive 3D Shop Cameras:** Consistent navigation everywhere (`W`/`S`, arrows, mouse wheel, `Q`/`E` tabs, `LMB`/`F`/`Enter`, `RMB`/`Backspace`, clickable bottom hint pills) plus `LMB`-drag orbit and scroll zoom in every shop.
- **Singleplayer & SA-COOP Ready:** Works cleanly in both singleplayer (`GTASAsf1..8` without mutating `.b` files) and **SA-COOP** (`*_coop_<Nick>.ini` per-player profiles, zero slow-motion in wheels/menus).

---

## Built-In Modules (Inside `GTASAV.asi`)

All modules live in cleanly isolated source folders (`ModDev_*`) and compile into one unified `GTASAV.asi`. Toggle any module live under `[Modules]` in `GTASAV.ini` or in-game under **`Mods -> GTASAV -> Modules`**:

| Module | Source Folder | What it does |
|---|---|---|
| **UIKit Core** | `ModDev_UIKit/` | Core ImGui DX9 host, Live Theme Engine, Unicode font loader, language/GXT manager, shared component kit, frameless `GTA V / VI` & `GTA SA Classic` HUD, Radio Wheel, GTA 6 crosshair & OTS aim camera, subtitle/loading overhaul, and global RenderWare UI interception. |
| **ModernMenu & Mod Configurator** | `ModDev_ModernMenu/` | Modernized Main Menu and Pause Menu with top tabs (`Q`/`E` or mouse), live `Theme & UI` editor, Controls Studio, Player Overview, scrollable Stats/Brief/Saves, interactive Dear ImGui Vector Map with A\* GPS, **`Mods` tab with universal `.ini` configurator & live reload**, and `Multiplayer` (SA-COOP) tab. |
| **Physics** | `ModDev_GTA5Physics/` | GTA 5 ped kinematics: analytical 2-bone Foot-IK & slope foot alignment (CJ + nearby NPCs), locomotion momentum & cornering lean, camera head look-at, water wading, low-obstacle step-over, Wall-Stop, and Dynamic Door Push-Open (hand walk / elbow sprint). Ped-only — leaves vehicle physics untouched. |
| **Progression** | `ModDev_Progression/` | Rank 1–25 XP system with top-center XP bar, rising `+XP` popups, hostile-only combat XP (plus missions, territories, wanted escapes, stunts, collectibles), and rank-gated unlocks across shops and the phone. |
| **Weapons** | `ModDev_GTA5Weapons/` | Revamped Ammu-Nation with interactive 3D weapon preview, **addon weapon support** (Fastman92 Limit Adjuster / ModLoader), weapon attachments (suppressor, compensator, extended/drum mags, reflex/scope optics with RMB zoom, foregrip, heavy barrel, 3D laser sight), optional 3D weapon parts, custom audio (`bass.dll` optional), automatic multi-weapon pickup per slot, and a complete 9-sector Weapon Wheel (configurable `TAB` / Mouse Wheel trigger, no slow-mo). |
| **Garage** | `ModDev_GTA5Garage/` | Performance and visual tuning across all 5 workshops for any land vehicle (including bikes, lowrider/tuner shops, and **addon vehicles**), 10 personal vehicles with safehouse persistence, mechanic delivery, insurance, ETS 2-style mechanical wear and servicing, and dealerships in LS, SF, and LV (including an Addon Vehicles class). |
| **Inventory** | `ModDev_Inventory/` | Takeaway snacks and meals from Burger Shot, Cluckin' Bell, Well Stacked Pizza, and diners stored in pocket inventory, plus 4 tiers of spare body armor (also buyable in Ammu-Nation). Uses `F7` standalone or embeds into the Phone. |
| **Phone** | `ModDev_Phone/` | 1990s mobile phone / pager (`F6`) with 4 LCD themes, ringtones, silent mode, and handset animation. Connects Contacts (Mechanic, Wanted-level removal, Insurance, EMS), Food & Armor, CJ Wardrobe (8 auto-equip outfits + restyled clothing stores), Online Dealership, Arsenal, Rank & Unlocks, and SA-COOP Player List (`F2`). |
| **EarlyUnlock** | `ModDev_EarlyUnlock/` | Opens all mod shops, dealerships, Ammu-Nation branches, clothing shops, barbers, tattoo parlors, gyms, and restaurants from the start of a new game, with mission-safety guards and duplicate-free radar blips. |
| **DevSandbox** *(OFF by default)* | `ModDev_DevSandbox/` | Developer testing sandbox on Grove Street (all 43+ weapon pickups with fast respawn, 5 quick-access test shop triggers, and optional `$5M` / Max Rank grants). Toggle live via `Mods -> GTASAV -> Modules -> Dev Sandbox Mode`. |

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
2. Copy the `GTASAV` folder from `dist/GTASAV/` (or the latest GitHub Release archive) into your `Grand Theft Auto San Andreas/modloader/` folder *(if upgrading from an older multi-ASI version, remove the old `GTA5*.asi` files so only `GTASAV.asi` is loaded)*:
   ```text
   Grand Theft Auto San Andreas/
   └── modloader/
       └── GTASAV/
           ├── GTASAV.asi
           ├── GTASAV.ini
           ├── icons/
           ├── fonts/
           └── lang/
   ```
3. *(Optional)* Open **`Mods -> GTASAV`** inside the Main or Pause menu to toggle any module (including `Dev Sandbox Mode`) or edit settings live without restarting!
4. *(Optional)* Drop any `.ttf` or `.otf` font files into `modloader/GTASAV/fonts/` and select them in-game under `Options -> Display -> UI Font`.
5. *(Optional)* Customize HUD style, radar shape, and colors live under `Options -> Theme & UI`, or edit translations in `modloader/GTASAV/lang/*.ini`.

---

## Building from Source

Requires 32-bit MinGW-w64 (`pacman -S mingw-w64-i686-gcc` in MSYS2):

```powershell
# Compile unified GTASAV.asi into dist\GTASAV\
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-all.ps1 -OverwriteIni

# Create a release ZIP archive
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-all.ps1 -Version v4.0.0 -CreateZips -OverwriteIni
```

---

## License

[MIT](LICENSE)
