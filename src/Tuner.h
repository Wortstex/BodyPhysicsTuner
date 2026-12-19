#pragma once

#include "BodySize.h"
#include "Cbpc.h"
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
        int                                      lastChangedValues = 0;  // proof that the last apply changed something
        std::vector<std::string>                 lastChanges;            // readable list of those values
        double                                   lastApplySeconds = 0.0; // steady clock time of the last successful apply (0 = never)
        bool                                     raceMenuOpen = false;
        bool                                     raceMenuLive = false;   // RaceMenu was un-paused by us

        std::vector<BodySize::ShapeReport>       shapeReports;           // what each collision shape is on your character
        bool                                     shapesInspected = false;
        std::string                              physicsItem;            // name of the item that carries the body physics
        std::string                              physicsModel;           // its .nif (meshes\...) - added collision meshes go in here
        std::string                              activeFile;              // the generated file your character uses

        std::vector<std::shared_ptr<const Cbpc::File>> cbpcFiles;
        std::string                              cbpcStatus;

        // real size
        BodySize::Sizes measured{};   // last measurement of your body (0 = not found)
        BodySize::Sizes normal{};     // the size that counts as x1
        BodySize::Scale scale{};      // what that did to the physics
        bool            hasMeasured = false;
    };

    void Init();          // once, when game data is loaded
    void OnGameLoaded();  // after a save is loaded or a new game starts

    // Safe to call from the menu (any thread)
    Snapshot GetSnapshot();
    void     Apply(const Tuning& a_tuning);  // show these values on your character now
    void     ShowOriginal();                // switch back to the file's own physics
    void     Rescan();                      // look for the physics file again
    void     SetMode(Mode a_mode, const Tuning& a_saved);
    void     SetSaved(const Tuning& a_saved);  // remember saved values without changing anything on screen

    // Real size
    void            UseCurrentSizeAsNormal();     // your shape right now becomes x1
    void            MeasureAgain();               // re-measure and re-apply
    BodySize::Sizes NormalSize();
    void            SetNormalSize(const BodySize::Sizes& a_normal);  // e.g. from a preset

    void InspectShapes(std::vector<std::string> a_extraMeshes = {});  // look at your character's meshes for the Collision tab

    // CBPC (writes CBPC's own config file, then "cbpc reload")
    void ApplyCbpc(std::shared_ptr<const Cbpc::File> a_file, const CbpcTunes& a_tunes);
    void RestoreCbpc(std::shared_ptr<const Cbpc::File> a_file);
}
