#pragma once

#include "PhysicsXml.h"
#include "Settings.h"

// The core: finds your character's body physics file, writes tuned copies and
// switches your character to them through FSMP. Player only, never during RaceMenu.
namespace Tuner
{
    enum class Light
    {
        Waiting,  // grey
        Good,     // green
        Busy,     // yellow
        Problem   // red
    };

    struct Snapshot
    {
        std::string                              status;
        Light                                    light = Light::Waiting;
        std::string                              sourceFile;  // e.g. "3BBB-Amazing.xml"
        std::string                              sourcePath;  // full Data-relative path
        std::shared_ptr<const PhysicsXml::File>  file;
        bool                                     paused = false;
        bool                                     tuningActive = false;
    };

    void Init();          // once, when game data is loaded
    void OnGameLoaded();  // after a save is loaded or a new game starts

    // Safe to call from the menu (any thread)
    Snapshot GetSnapshot();
    void     Apply(const TuneSet& a_tune);  // show these values on your character now
    void     ShowOriginal();                // switch back to the file's own physics
    void     Rescan();                      // look for the physics file again
    void     SetMode(Mode a_mode, const TuneSet& a_saved);
    void     SetSaved(const TuneSet& a_saved);  // remember saved values without changing anything on screen
}
