# Skyrim VR Heat Vision

Superman-style twin crimson eye-beams for **Skyrim VR** with native **VRIK head-cast detection**, **Dismembering Framework** slicing dismemberment, and live hot-reloadable `.ini` tuning.

## Features
- **Twin Red Heat Vision Beams**:
  - In **Skyrim VR**, two beams follow the headset pose, one from each eye. This includes VRIK gestures and hand casts.
  - The beams travel side by side in open air and converge at the projectile's impact point. Casting input still determines where the spell hits.
- **Balanced Slicing Damage (75 DPS)**:
  - Matches vanilla *Lightning Storm*'s 75 damage/sec as a 1-handed, instant-start concentration toggle spell.
  - Untyped slicing energy (no Fire resistance check) so it still damages fire-immune enemies (Flame Atronachs, Fire Dragons, Dunmer) without triggering ash-pile overrides.
- **Dismembering Framework Integration**:
  - Hooks Dismembering Framework's native SKSE C++ API (Nexus 1.x) using the exact 3D point where your beam hits — slicing off heads, arms, or legs right where you aim.
  - Gracefully disabled if Dismembering Framework is not installed.
- **Zero-Script Mid-Game Safety**:
  - ESL-flagged Light Plugin (`SkyrimVRHeatVision.esp`, Form Version 44) + native SKSEVR `.dll`.
  - Automatically grants the **Heat Vision** spell on spawn (`kNewGame` / `kPostLoadGame`) with **zero Papyrus scripts** saved in your save file.
  - Safe to install, update (remove old version in MO2, install new versioned `.zip`), or uninstall mid-game.
- **Live `.ini` Hot-Reload**:
  - Edit `SKSE/Plugins/HeatVisionVR.ini` while paused and close any menu in-game to apply new eye spacing (IPD), vertical offset, beam thickness, color, damage, Magicka cost, or dismemberment settings immediately — no restart needed.

## Requirements (MO2)
All included in updated **FUS Essentials** plus Dismembering Framework:
- **SKSEVR** & **VR Address Library for SKSEVR**
- **Skyrim VR ESL Support**
- **VRIK** (for head-cast gesture heat vision)
- **Dismembering Framework** (Nexus 1.x + Official Asset Packs)

## Installation (Mod Organizer 2)
1. Download the versioned archive (e.g., `SkyrimVR-HeatVision-v0.1.0-beta.4.zip`) from the [Releases](../../releases) page.
2. In Mod Organizer 2, click **Install a new mod from an archive** and select the `.zip`.
3. Enable the mod in the left pane and make sure `SkyrimVRHeatVision.esp` (ESL) is checked in the right pane.
4. Load your save. **Heat Vision** is automatically added to your Destruction spells. Equip it or bind it to a VRIK gesture.

## Updating / Uninstalling
- **Update**: Uncheck/remove the previous version in MO2 and install the new versioned `.zip`.
- **Uninstall**: Unequip the spell (and unbind it from VRIK if desired), then uncheck/delete the mod in MO2. Because there are no saved scripts or external system hooks, removal is completely clean.
