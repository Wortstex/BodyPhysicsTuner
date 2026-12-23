# Body Physics Tuner

Tune your character's SMP body physics in game and see the change in about a second.
Gravity, Let it hang, weight, sag, calm, firmness, range and bounce for each body part,
plus every SMP setting under **Advanced**, and tabs for **Collision**, **Size** (bigger parts = heavier,
measured in millilitres on the real body), **NPCs** (your tuning on nearby NPCs), **CBPC** and an **XML editor**
for single values. If SOFTBODY's body is on your character, it gets its own **SOFTBODY** tab.

## Needs
- SKSE, Address Library
- FSMP (Faster HDT-SMP)
- SKSE Menu Framework
- A body with SMP physics turned on (for example CBBE 3BA with its SMP toggle)

## Install
Install the zip with Vortex or MO2. That's it.

## Use
1. Load a save. Turn on your body's SMP physics if it isn't on.
2. Open the SKSE Menu Framework menu -> **Body Physics Tuner**.
3. Pick a body part tab and move the sliders. Hover **(?)** to see what a slider does.
4. Press **Save** when you like it.

Changes not visible? Open the **Settings** tab: "Keep the game running" must be on (the menu framework freezes time by default).
Right-click any slider for your own min/max. Presets are in the **Settings** tab.

Want a part to hang lower? Use **Let it hang**. The green line below the sliders says how many cm it hangs.

## Good to know
- Only your character is changed, unless you turn on the **NPCs** tab.
- Your SMP files are never edited. The tuner writes its own copy and switches your character to it.
- The **CBPC** tab is different: CBPC has no per-character settings, so it edits CBPC's config file
  (backed up first) and affects everyone using it. **Restore original CBPC file** undoes it.
- Another mod keeps switching your physics file (for example Shape Physics)? The tuner puts its values on top a few times,
  then rests for a minute and tells you, instead of restarting your physics forever.
- Real size (Size tab): breasts of 3BA-like bodies get a two-sided spring based on measurements of a real breast (Cai, Chen et al. 2018):
  soft while rising, about 9x as firm when dropping. It uses the empty skeleton bones `NPC L/R ScaleBreast` (XP32 / XPMSSE) if nothing else does.
- Extra forces (Size tab): uses FSMP's official plugin interface (version 2) for the speed brake, a rounded ribcage and sliders that show while
  you drag them. If your FSMP has no matching interface, the tuner says so and works without it.
- Pose keeper: puts the physics pose back in frames where FSMP skips it (that showed as flicker), and can record your movement
  (Settings tab) to `BodyPhysicsTuner_motion.csv` in the log folder.
- RaceMenu is safe: the tuner pauses while it's open and puts your tuning back afterwards. Optional: keep your tuning and live physics running in RaceMenu (Settings tab). The game stays paused there, only the physics keeps running. The weight follows your RaceMenu sliders about a second after you let go.
- Logs: `Documents/My Games/Skyrim Special Edition/SKSE/BodyPhysicsTuner.log` (this session) and `BodyPhysicsTuner.prev.log` (the one before).
- Something wrong? Press **Rescan**, or set **Use my tuning** to **Off**. The log is
  `Documents\My Games\Skyrim Special Edition\SKSE\BodyPhysicsTuner.log`.

Uses SKSE Menu Framework's header (MIT, Thiago099), CommonLibSSE-NG, pugixml and headers of the Bullet physics library (zlib license, `src/ext/bullet`).
