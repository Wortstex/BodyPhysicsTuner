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

    // Two physics files can be tuned side by side: your body's own (3BA...) and SOFTBODY's
    enum Channel : int
    {
        kBody = 0,
        kSoftbody = 1,
        kChannels = 2
    };

    // everything about one physics file
    struct View
    {
        std::string                              status;
        Light                                    light = Light::Waiting;
        std::string                              sourceFile;  // e.g. "3BBB-Amazing.xml"
        std::string                              sourcePath;  // full Data-relative path
        std::shared_ptr<const PhysicsXml::File>  file;
        bool                                     tuningActive = false;
        int                                      lastChangedValues = 0;  // proof that the last apply changed something
        std::vector<std::string>                 lastChanges;            // readable list of those values
        double                                   lastApplySeconds = 0.0; // steady clock time of the last successful apply (0 = never)
        std::array<PhysicsXml::Drop, kPartCount> dropFile{};             // where each part rests with the untouched file
        std::array<PhysicsXml::Drop, kPartCount> dropNow{};              // ... with your tuning
        std::array<int, kPartCount>              capped{};               // springs at the engine's strength limit
        std::array<Axis3, kPartCount>            downOf{};               // how the spring numbers change when the part drops (0,0,0 = not known)
        std::string                              fight;                  // another mod keeps changing the file: its file, "" = no

        std::vector<BodySize::ShapeReport>       shapeReports;           // what each collision shape is on your character
        bool                                     shapesInspected = false;
        std::string                              physicsItem;            // name of the item that carries the body physics
        std::string                              physicsModel;           // its .nif (meshes\...) - added collision meshes go in here
        RE::FormID                               addonID = 0;
        std::string                              activeFile;              // the generated file your character uses
    };

    struct Snapshot : View  // the body's own file, plus everything shared
    {
        View                                     soft;                   // SOFTBODY's file (soft.file empty = not on you)
        std::string                              softPlugin;             // SOFTBODY's plugin in your load order, "" = not installed
        std::string                              shapePhysics;           // the Shape Physics mod is loaded
        bool                                     paused = false;
        bool                                     raceMenuOpen = false;
        bool                                     raceMenuLive = false;   // we keep RaceMenu un-paused
        int                                      racePauses = 0;         // pauses other mods added there in the last seconds

        std::vector<std::shared_ptr<const Cbpc::File>> cbpcFiles;
        std::string                              cbpcStatus;

        // real size
        BodySize::Sizes measured{};   // last measurement of your body (0 = not found)
        BodySize::Sizes normal{};     // the size that counts as x1
        BodySize::Scale scale{};      // what that did to the physics
        std::string     support;  // how "Real size" holds the breasts; empty = with the helper bone
        bool            hasMeasured = false;
    };

    void Init();          // once, when game data is loaded
    void OnGameLoaded();  // after a save is loaded or a new game starts

    // Safe to call from the menu (any thread)
    Snapshot GetSnapshot();

    // for Frame, every frame
    struct FrameInfo
    {
        std::shared_ptr<const PhysicsXml::File> file;
        bool                                    active = false;  // your tuning is on the character
        std::string                             activeFile;
        bool                                    busy = false;    // a new file is on its way
    };
    FrameInfo GetFrameInfo();
    bool      InRaceMenu();
    bool      PhysicsDespitePause();  // RaceMenu is open and you want physics there
    void     Apply(const Tuning& a_tuning, Channel a_channel = kBody);  // show these values on your character now
    void     Preview(const Tuning& a_tuning);  // while you drag a slider: shown with plugin forces, nothing is saved or restarted
    float    Stretch();                    // squash and stretch, 0 = off
    void     ShowOriginal();                // switch back to the files' own physics
    void     ApplyBoth(const Tuning& a_body, const Tuning& a_soft);
    void     Rescan();                      // look for the physics files again
    void     SetMode(Mode a_mode, const Tuning& a_body, const Tuning& a_soft);
    void     SetSaved(const Tuning& a_body, const Tuning& a_soft);  // remember saved values without changing anything on screen
    void     ReportFps(float a_fps);        // the engine's spring strength limit depends on how often it calculates
    float    CapPerMass();

    // Real size
    void            UseCurrentSizeAsNormal();     // your shape right now becomes x1
    void            MeasureAgain();               // re-measure and re-apply
    BodySize::Sizes NormalSize();
    void            SetNormalSize(const BodySize::Sizes& a_normal);  // e.g. from a preset

    void InspectShapes(std::vector<std::string> a_extraMeshes = {}, Channel a_channel = kBody);  // look at your character's meshes for the Collision tab

    // CBPC (writes CBPC's own config file, then "cbpc reload")
    void ApplyCbpc(std::shared_ptr<const Cbpc::File> a_file, const CbpcTunes& a_tunes);
    void RestoreCbpc(std::shared_ptr<const Cbpc::File> a_file);
}
