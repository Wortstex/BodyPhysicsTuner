# Body Physics Tuner

Tune your character's SMP body physics in game and see the change in about a second.
Gravity, weight, sag, calm, firmness, range and bounce, for each body part.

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

## Good to know
- Only your character is changed. NPCs keep their own physics.
- Your physics files are never edited. The tuner writes its own copy and switches your character to it.
- RaceMenu is safe: the tuner pauses while it's open and puts your tuning back afterwards.
- Something wrong? Press **Rescan**, or set **Use my tuning** to **Off**. The log is
  `Documents\My Games\Skyrim Special Edition\SKSE\BodyPhysicsTuner.log`.

Uses SKSE Menu Framework's header (MIT, Thiago099), CommonLibSSE-NG and pugixml.
