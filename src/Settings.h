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
Part ClassifyBone(std::string_view a_boneName);

// The slider values for one body part. 1.0 means "as the file has it".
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

    [[nodiscard]] bool IsDefault() const;
    bool operator==(const PartTune&) const = default;
};

using TuneSet = std::array<PartTune, kPartCount>;

enum class Mode : int
{
    Off = 0,     // the body keeps its original physics file
    Player = 1   // your saved tuning is applied to your character automatically
};

struct Settings
{
    Mode    mode = Mode::Player;
    bool    livePreview = true;
    TuneSet saved{};

    static Settings& Get();
    void Load();
    void Save() const;
};
