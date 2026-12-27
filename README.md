# Skyrim VR Heat Vision

Two headset-aimed Destruction spells for Skyrim VR. Both use stamina and work with VRIK cast gestures.

| Spell | Base damage/sec | Stamina/sec | Beam width | Force setting |
| --- | ---: | ---: | ---: | --- |
| Heat Vision | 90 | 12 | 1× | 2.0 |
| Heat Vision - Overdrive | 180 | 24 | 2× with moving red mist | 50% of Lightning Storm |

## Installation and controls

1. Install SKSEVR, VR Address Library for SKSEVR and Skyrim VR ESL Support. Install VRIK to use gestures. Dismembering Framework 1.x and its asset packs are optional.
2. Disable the old mod in MO2 and install the complete [release ZIP](../../releases). Enable the mod and check `SkyrimVRHeatVision.esp`. Use the new INI to get the updated defaults.
3. Load your save. Find both spells under Destruction. Bind each to a single cast gesture in VRIK, or equip and cast normally. Rebind an older gesture if it still treats Heat Vision as a concentration spell.
4. Cast once to start. Look where you want to hit. Cast the same spell to stop or the other spell to switch. The two spells cannot stack.

Every tenth of a second, the plugin traces one ray from the headset for both eyes. The first collision determines where the beams meet. A living target takes player-attributed damage and a bounded push along the beam. This uses direct actor damage, so effects from other mods that require a projectile or magic hit event may not trigger. The spell shuts off when you cannot pay for another pulse, on death, or when loading a save. Recovering stamina leaves it off. Paused gameplay does not consume stamina. With god mode (`tgm`) enabled, either spell works at zero stamina and leaves stamina regeneration alone. Disable god mode to resume normal costs on the next pulse.

## Tuning

Edit `SKSE/Plugins/HeatVisionVR.ini` and close an in-game menu to reload changes. Adjust normal and Overdrive values under `[Spell]` and `[Strong]`. Set `fMistAlpha = 0` to hide the mist. Eye spacing and offsets affect the twin visuals. The attack follows the center of the headset.

The plugin reads Lightning Storm's projectile force from the loaded game and uses a reference of 8 if it cannot find a positive value. Check `Documents/My Games/Skyrim VR/SKSE/HeatVisionVR.log` for the resolved forces and the first damaged actor’s health before and after a pulse. Actual movement depends on game physics and other mods.

Dismembering Framework receives the closest humanoid joint within 22 Skyrim units of a lethal hit or corpse hit. Set `fSliceAssistRadius = 0` to pass the exact impact. DF's eligibility and chance checks apply by default. The plugin uses no Papyrus scripts.
