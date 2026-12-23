#pragma once

// Work that has to happen at one exact moment of every frame: right after FSMP has put its result on your character,
// and before the frame is drawn.
//
//  * Pose keeper: the animation puts the body back to its un-hung shape every frame. FSMP only puts its result back in
//    frames in which it calculated something. In the others you would see one frame without gravity (flicker). The keeper
//    notices that and puts the last physics pose back.
//  * Dots / painted skin: read here, so they show the shape you see.
//  * Recorder: writes how your character and the physics bones really move, to replay it outside the game.
namespace Frame
{
    void Reserve();  // while the plugin loads
    void InstallEarly();  // when all plugins are loaded, but before FSMP has its place in the frame
    void Install();  // when all plugins are ready (FSMP must have its place in the frame already)
    bool Ready();    // false = not possible on this game version, everything else still works

    // While RaceMenu is open, something recalculates the skeleton at the same moment FSMP writes to it, so bones fall back to
    // their un-hung place at random. Then the pose is also stored in the bones' own data, so a recalculation gives the same
    // shape. This takes it out again (needed before FSMP reads the skeleton fresh).
    void RestoreSkeleton();

    // A bone's own data without physics, also while the pose above is stored in it
    RE::NiTransform RestLocal(const RE::NiAVObject* a_bone);

    // Physics in RaceMenu while the game really stays paused: only FSMP sees a running game, for the moment in which it
    // decides if it calculates. Nothing else notices, so RaceMenu, turning and animations work as they always do.
    // false = not possible here (then the whole game has to be un-paused)
    bool CanRunPaused();

    void StartRecording(float a_delay, float a_seconds, const std::string& a_name);  // a_name: "motion" or "racemenu"
    std::string RecordingStatus();  // "" = nothing to say
    int  Restored();                // frames repaired in the last seconds
}
