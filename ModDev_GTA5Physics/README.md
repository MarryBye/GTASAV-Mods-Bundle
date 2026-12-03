# GTA5Physics (`GTA5Physics.asi`)

Standalone C++20 32-bit ASI plugin for **GTA San Andreas 1.0 US (Hoodlum)** bringing GTA 5-inspired character movement kinematics, analytical 2-bone Foot-IK, Wall-Stop, and Dynamic Door Push-Open.

## Features
- **Human Locomotion Momentum:** Speed-dependent turn inertia eliminates instant 180-degree snaps while jogging or sprinting while preserving snappy aiming controls and natural deceleration curves on sharp reversals.
- **Procedural GTA 5 Body Dynamics:** Cornering lean (banking), acceleration/braking spine pitch, natural breathing cadence, knee/waist-deep water wading resistance & posture, and subtle head/neck glance toward the camera look direction.
- **Analytical 2-Bone Foot-IK & Slope Alignment:** Real-time per-foot ground raycasts, anatomical Law-of-Cosines leg placement on uneven terrain, and surface-normal ankle tilt — works for CJ and nearby NPCs while automatically yielding during jumps and to **Proper Ragdoll**.
- **GTA 5 Wall-Stop:** Cleanly transitions CJ to standing idle when pushing straight into solid static walls instead of running in place, while keeping shallow-angle sliding and instant turning away.
- **GTA 5 Dynamic Door / Movable Object Push-Open:** Walking into a swinging door or movable prop extends CJ's right hand forward to push it open; sprinting twists his shoulder and folds his elbow to barge through with real physical contact impulse.
- **Low-Obstacle Auto-Step-Over:** Smoothly steps over low flat obstacles (`0.19m..0.54m`) without needing to jump.
- **Ped-Only Architecture:** Installs zero vehicle hooks — 100% compatible with vehicle physics mods (e.g. Izzy's `LivelyVehiclePhysics.asi`), `Proper Ragdoll`, `SA Leeds Moveset`, and `SA-COOP`.

## Configuration
Edit `GTA5Physics.ini` to toggle or tune individual ped movement, Wall-Stop, Door Push, Step-Over, and Foot-IK parameters.
