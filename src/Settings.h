#pragma once

// Body parts the tuner knows about. Bones are sorted into these by name.
enum class Part : int
{
    Breasts = 0,
    Butt,
    Belly,
    Legs,
    Genitals,
    Other,
    Count
};

inline constexpr int kPartCount = static_cast<int>(Part::Count);

const char* PartName(Part a_part);
Part        ClassifyBone(std::string_view a_boneName);

struct Axis3
{
    float x = 1.0f;
    float y = 1.0f;
    float z = 1.0f;

    float& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
    float  operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
    bool   operator==(const Axis3&) const = default;
};

inline constexpr Axis3 kZero3{ 0.0f, 0.0f, 0.0f };

// Everything SMP lets you change on a bone and its spring, per axis.
// Multipliers are 1.0 = unchanged, offsets are 0 = unchanged.
struct Advanced
{
    // springs (<generic-constraint>)
    Axis3 lowerLimit;                 // x multiplier, how far it may move in the negative direction
    Axis3 upperLimit;                 // x multiplier, positive direction
    Axis3 angLowerLimit;              // x multiplier
    Axis3 angUpperLimit;              // x multiplier
    Axis3 stiffness;                  // x multiplier
    Axis3 angStiffness;               // x multiplier
    Axis3 springDamping;              // x multiplier
    Axis3 angSpringDamping;           // x multiplier
    Axis3 restOffset = kZero3;        // + units, added to the resting position (linearEquilibrium)
    Axis3 restAngle = kZero3;         // + radians, added to the resting tilt (angularEquilibrium)
    Axis3 linBounce;                  // x multiplier
    Axis3 angBounce;                  // x multiplier

    // bones (<bone>)
    Axis3 inertia;                    // x multiplier
    Axis3 comOffset = kZero3;         // + units, moves the center of mass
    float friction = 1.0f;            // x multiplier
    float rollingFriction = 1.0f;     // x multiplier
    float marginMultiplier = 1.0f;    // x multiplier (collision padding of this bone)

    bool operator==(const Advanced&) const = default;
};

// The slider values for one body part.
struct PartTune
{
    bool  customGravity = false;  // false = keep the file's gravity
    float gravity = 0.5f;         // absolute gravity-factor when customGravity is on
    float weight = 1.0f;          // mass multiplier
    float sag = 1.0f;             // resting-offset (linearEquilibrium) multiplier
    float calm = 1.0f;            // damping strength (higher = settles faster)
    float firmness = 1.0f;        // spring stiffness multiplier
    float range = 1.0f;           // movement-limit multiplier
    float bounce = 1.0f;          // rebound multiplier
    float hang = 0.0f;            // 0..1 "Let it hang": soft and free along the hang axis, pulled by gravity
    int   hangAxis = -1;          // -1 = find the real 'down' automatically, 0 = X, 1 = Y, 2 = Z
    Advanced adv{};

    [[nodiscard]] bool IsDefault() const;
    bool operator==(const PartTune&) const = default;
};

using TuneSet = std::array<PartTune, kPartCount>;

// Collision settings for one collision shape of the physics file.
struct ShapeTune
{
    float                    margin = 1.0f;       // x multiplier
    float                    penetration = 1.0f;  // x multiplier
    std::vector<std::string> allowTags;           // "no-collide-with-tag" rules that are switched off
    std::vector<std::string> blockTags;           // "no-collide-with-tag" rules that are added
    float                    skinThreshold = 0.0f;  // 0 = off; only skin a moving bone controls by more than this collides

    bool operator==(const ShapeTune&) const = default;
};

using ShapeTunes = std::map<std::string, ShapeTune>;  // by shape name

// A collision mesh you added yourself (e.g. an invisible "VirtualTorso" made in Outfit Studio).
// It must be inside the same .nif the physics file is attached to. Its tag is its mesh name.
struct ExtraShape
{
    std::string mesh;
    bool        perVertex = false;  // false = triangles (precise), true = points (cheaper)
    float       margin = 0.3f;      // padding, game units
    float       penetration = 1.0f; // sink-in allowed, game units (triangles only)

    bool operator==(const ExtraShape&) const = default;
};

// "Real size": bigger body parts (measured from the real mesh) get more mass.
struct SizeTune
{
    bool  enabled = false;
    float effect = 1.0f;  // 1 = physically real (twice the volume = twice the mass)
    float heavy = 1.0f;   // how heavy big parts feel: how far they hang and how slowly they swing

    float swing = 0.5f;    // how FAR breasts and butt move: 0 = held firmly, 1 = like a bare breast without any support
    float after = 0.7f;    // how LONG they keep moving: 0 = still at once, 1 = wobbles for a long time

    // breasts only, 1 = the normal amount
    float tilt = 1.0f;     // how far they turn down
    float sink = 1.0f;     // how far they slide down (this is what flattens them)
    float side = 1.0f;     // sideways movement
    float front = 1.0f;    // own movement of the front
    float press = 0.1f;    // how far they can be pushed into the chest: 0 = not at all, 1 = as far as the body file allows
    float brake = 0.5f;    // slows fast movement only (needs FSMP's plugin interface)
    float ribs = 1.0f;     // how firmly the ribs push back when a breast is pressed onto them (same)
    float stretch = 0.0f;  // squash and stretch: thinner when stretched, rounder when squashed. 0 = off
    float clear = 1.0f;    // moved a bit away from the chest while they hang, so the underside doesn't end up inside the body

    bool operator==(const SizeTune&) const = default;
};

struct Tuning
{
    TuneSet                 parts{};
    ShapeTunes              shapes{};
    SizeTune                size{};
    std::vector<ExtraShape> extraShapes{};
    std::map<std::string, float> raw{};  // single values you typed yourself ("XML editor"), by PhysicsXml key

    bool operator==(const Tuning&) const = default;
};

// CBPC: multiplier / offset per body part and parameter name ("Breasts|stiffness").
struct CbpcTune
{
    float mul = 1.0f;
    float add = 0.0f;
    bool  operator==(const CbpcTune&) const = default;
};
using CbpcTunes = std::map<std::string, CbpcTune>;

enum class Mode : int
{
    Off = 0,     // the body keeps its original physics file
    Player = 1   // your saved tuning is applied to your character automatically
};

struct Settings
{
    Mode      mode = Mode::Player;
    bool      livePreview = true;
    Tuning    saved{};
    Tuning    softbody{};  // the same kind of tuning, for SOFTBODY's own physics file
    CbpcTunes cbpc{};  // applied to CBPC's own files

    // the volume (in millilitres, both sides together) that counts as "normal" (x1).
    // Breasts start at an average real-life size; 0 = not set, the first measurement fills it in.
    std::array<double, kPartCount> sizeNormal = DefaultNormal();
    static constexpr std::array<double, kPartCount> DefaultNormal() { return { 1000.0, 0.0, 0.0, 0.0, 0.0, 0.0 }; }

    bool npcsOn = false;  // your saved tuning is also put on NPCs near you
    int  npcMax = 15;     // at most this many NPCs at once

    // menu & behaviour
    bool  keepGameRunning = true;   // unfreeze time while the tuner page is open, so physics moves
    bool  showOnBody = true;        // highlight the part being changed on your real character
    int   highlightStyle = 0;       // 0 = painted skin, 1 = dots
    bool  showBones = true;         // markers for the physics bones
    bool  raceMenuKeep = false;     // keep the tuning on while RaceMenu is open
    float raceMenuDelay = 2.0f;     // seconds to wait before (re)applying around RaceMenu
    bool  autoRecord = true;       // record 20 seconds of movement after the physics changed (for checking it outside the game)
    bool  pluginForces = true;      // use FSMP's plugin interface if it's there
    bool  raceMenuLive = false;     // physics runs in RaceMenu (experimental)

    // your own slider limits: slider id -> (min, max)
    std::map<std::string, std::pair<float, float>> ranges;

    static Settings& Get();
    void Load() { LoadFrom(kIniPath); }
    void Save() const { SaveTo(kIniPath); }
    bool LoadFrom(const std::filesystem::path& a_path);
    bool SaveTo(const std::filesystem::path& a_path) const;

    // named presets: everything above in one file under BodyPhysicsTuner\Presets
    static std::vector<std::string> ListPresets();
    static std::filesystem::path    PresetPath(const std::string& a_name);
    static std::string              CleanPresetName(const std::string& a_name);  // safe file name, "" if nothing left
    bool                            SavePreset(const std::string& a_name) const;
    static bool                     DeletePreset(const std::string& a_name);

    static constexpr auto kIniPath = "Data/SKSE/Plugins/BodyPhysicsTuner.ini";
};
