#pragma once

#include "Settings.h"

// Puts your saved tuning on NPCs near you, each measured for their own body size.
// Works one NPC at a time (about 4 per second) so the game doesn't stutter.
// Nothing is saved into your save game: on load it is simply put on again if NPCs are on.
namespace Npcs
{
    struct Row
    {
        std::string name;
        std::string status;
        float       sizeRatio = 0.0f;  // biggest part's size compared to normal (0 = not measured)
    };

    struct Snapshot
    {
        bool             on = false;
        int              tuned = 0;    // NPCs that have your tuning right now
        int              waiting = 0;  // NPCs still in the queue
        std::vector<Row> rows;
    };

    void Init();
    void OnGameLoaded();

    void TurnOn(const Tuning& a_tuning, int a_max);  // apply to NPCs near you now, and to NPCs who show up later
    void TurnOff();                                  // give every tuned NPC their original physics back
    void Update(const Tuning& a_tuning, int a_max);  // new values: re-apply to the tuned NPCs (only if on)

    Snapshot GetSnapshot();
}
