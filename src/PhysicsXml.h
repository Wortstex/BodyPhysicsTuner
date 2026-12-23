#pragma once

#include "Settings.h"

// Reads an SMP physics XML, works out the final value of every bone and spring
// (SMP's "default" blocks are inherited top to bottom), and writes a clean copy
// with your slider values applied.
namespace PhysicsXml
{
    // Property tag -> the XML element holding its value (points into the source document)
    using Props = std::vector<std::pair<std::string, pugi::xml_node>>;

    struct Bone
    {
        std::string name;
        Props       props;
        Part        part = Part::Other;
        bool        dynamic = false;  // mass > 0, i.e. moved by physics
    };

    // A spring between two bones. FSMP knows three kinds:
    //  generic    - <generic-constraint>: 6 directions, all the sliders work
    //  stiffspring - <stiffspring-constraint>: keeps a distance, like a rubber band (firmness, calm, range, hang)
    //  conetwist  - <conetwist-constraint>: a joint with angle limits only (range, tilt room)
    enum class SpringKind
    {
        Generic,
        StiffSpring,
        ConeTwist
    };

    struct Spring
    {
        SpringKind  kind = SpringKind::Generic;
        std::string bodyA;
        std::string bodyB;
        Props       props;
        Part        part = Part::Other;
        int         group = -1;  // index of its <constraint-group>, -1 = none
    };

    struct PartInfo
    {
        int                      bones = 0;    // dynamic bones
        int                      springs = 0;  // all springs
        int                      genericSprings = 0;
        int                      stiffSprings = 0;
        int                      coneSprings = 0;
        float                    fileGravity = 0.0f;
        bool                     hasSag = false;  // the file has a built-in resting offset for this part
        std::vector<std::string> boneNames;
    };

    struct ShapeInfo  // a collision shape (<per-triangle-shape> / <per-vertex-shape>)
    {
        std::string              name;
        std::string              kind;
        std::vector<std::string> tags;           // its own tags
        std::vector<std::string> noCollideTags;  // tags it ignores
        std::vector<std::string> canCollideTags;  // if not empty: it ONLY touches these tags
        std::string              shared = "public";  // public / internal / external / private
        float                    margin = 0.0f;
        float                    penetration = 0.0f;
    };

    struct File
    {
        std::string                        dataPath;  // path relative to Data, as FSMP uses it
        pugi::xml_document                 doc;
        std::vector<Bone>                  bones;
        std::vector<Spring>                springs;
        std::vector<pugi::xml_node>        passthrough;  // shapes, other constraint types...
        std::array<PartInfo, kPartCount>   parts{};
        std::vector<ShapeInfo>             shapes;
        int                                groups = 0;  // <constraint-group> count
        std::string                        error;

        [[nodiscard]] int BodyBones() const;  // dynamic bones outside "Other"
    };

    // What the engine does with the file, needed to get sizes of effects right.
    struct Env
    {
        // Bullet never uses more spring strength than this times the mass (it would explode): (steps per second)^2 / 16
        float capPerMass = 225.0f;
        // For each spring of File::springs: how its X/Y/Z position numbers change when the part drops one
        // unit toward the real floor. Empty = unknown, a sensible guess is used.
        std::vector<Axis3> sag;
        // For each spring: an unused bone that can help to hold this part ("Real size", breasts). Empty = none.
        std::vector<std::string> helper;
        // For each spring that holds a breast: where the breast bone sits, seen from the bone it hangs on (0,0,0 = unknown)
        std::vector<Axis3> arm;
        // First of 32 numbers to recognize our bones inside FSMP (see Forces.h). 0 = no plugin forces.
        std::uint32_t firstTag = 0;
    };

    // How a spring's numbers are laid out
    struct SpringFrame
    {
        bool  movingIsA = true;   // bodyA is the bone that moves (else bodyB)
        bool  refA = false;       // <useLinearReferenceFrameA>
        bool  frameInA = false;   // the frame is given on bodyA (else on bodyB)
        float quat[4]{ 0, 0, 0, 1 };
        // +1: a higher number = the part moved ALONG the frame's arrow. -1: the opposite way (3BA works like that)
        [[nodiscard]] float Sign() const { return movingIsA == refA ? 1.0f : -1.0f; }
    };

    // One editable number of the file, for the XML editor
    struct RawValue
    {
        std::string key;    // unique, used in Tuning::raw
        std::string label;  // e.g. "linearStiffness z"
        float       value = 0.0f;
    };

    struct Drop
    {
        float units = 0.0f;       // how far the part rests below its modeled place under gravity (standing)
        bool  atLimit = false;    // it's lying on its movement limit
        bool  known = false;
    };

    // The numbers of a spring. Where it rests can change without restarting the physics; how strong it is can't: tested in the
    // simulator, that ends up in a different place than a freshly loaded file.
    struct LiveValues
    {
        Axis3 stiffness{ 0, 0, 0 }, damping{ 0, 0, 0 }, rest{ 0, 0, 0 };              // moving
        Axis3 turnStiffness{ 0, 0, 0 }, turnDamping{ 0, 0, 0 }, turnRest{ 0, 0, 0 };  // turning
        float brake = 0.0f;
        float ribs = 0.0f;
        std::array<float, 3> touchRest{};  // how deep the underside sits in the ribcage when it just hangs

        bool operator==(const LiveValues&) const = default;
    };

    // One spring as the plugin forces need it. Axes: those of the skeleton bone it hangs on.
    struct LiveSpring
    {
        std::uint32_t tag = 0;    // the moving bone
        bool          floor = false;  // the helper bone below a breast
        int           index = 0;  // several springs can hold one bone
        std::string   bodyA, bodyB;
        LiveValues    file, now;
        Axis3         pivot{ 0, 0, 0 };  // where it is attached, seen from the moving bone
        // the ribcage (breasts only)
        int                  outAxis = 1, downAxis = 2;
        float                outSign = 1.0f;
        float                chest = 0.0f;  // its radius, 0 = none
        std::array<Axis3, 3> touch{};       // points on the breast's underside, seen from the attachment
    };

    // The number is hidden in the last digits of the bone's two damping values, where FSMP keeps it and nobody else looks
    inline constexpr std::uint32_t kLastTag = 60000;
    inline float                   TagLinear(std::uint32_t a_tag) { return 0.30f + static_cast<float>(a_tag) / 1048576.0f; }
    inline float                   TagAngular(std::uint32_t a_tag) { return 0.20f + static_cast<float>(a_tag) / 1048576.0f; }
    std::uint32_t                  TagOf(float a_linearDamping, float a_angularDamping);

    struct Result
    {
        std::string xml;
        std::vector<LiveSpring> live;    // empty = no plugin forces
        int         changedValues = 0;  // how many numbers differ from the original file
        std::vector<std::string> changes;  // readable list (first 400), e.g. "L Breast01  mass  2 -> 6"
        std::array<Drop, kPartCount> drop{};     // estimated resting drop with these values
        std::array<int, kPartCount>  capped{};   // springs that already pull as hard as the engine allows
    };

    std::shared_ptr<File> Load(const std::string& a_dataPath);
    // a_mass / a_room: extra multipliers per body part (from "Real size"), 1 = none
    Result Generate(const File& a_file, const Tuning& a_tuning,
        const std::array<float, kPartCount>* a_mass = nullptr, const std::array<float, kPartCount>* a_room = nullptr, const Env* a_env = nullptr);

    // a_wanted can be reached from a_inUse with plugin forces alone, without giving FSMP a new file
    bool                  OnlyLiveChanges(const Result& a_inUse, const Result& a_wanted);

    SpringFrame           FrameOf(const File& a_file, std::size_t a_spring);
    // This spring ties a moving breast bone to the skeleton
    bool                  HoldsBreast(const File& a_file, std::size_t a_spring);
    // Built like 3BA: one spring per side holds the breast, the other breast bones hang on that one
    bool                  HasSimpleBreasts(const File& a_file);
    bool                  IsSoftbody(const File& a_file);  // SOFTBODY's file (many small bones instead of 3)
    std::vector<RawValue> BoneValues(const File& a_file, std::size_t a_bone);
    std::vector<RawValue> SpringValues(const File& a_file, std::size_t a_spring);

    inline constexpr float kGravity = 9.8f / 0.01425f;  // FSMP's gravity, game units per second squared
    inline constexpr float kCmPerUnit = 1.425f;
}
