#pragma once

#include "PhysicsXml.h"
#include "Settings.h"

// Measures how big each body part really is, from the actual body mesh in game
// (after BodySlide, RaceMenu morphs and the weight slider are applied).
//
// How: the skin that a part's physics bones move (left and right separately) is a bulge on the body.
// Its edge gives the plane it sits on, and the volume between the skin and that plane is the part's size,
// in millilitres. It grows with the cube of the part's size, like real mass does.
namespace BodySize
{
    using Sizes = std::array<double, kPartCount>;  // millilitres, both sides together; 0 = not found

    inline constexpr double kMlPerUnit3 = 1.425 * 1.425 * 1.425;  // one game unit is about 1.425 cm

    // A plain view of one skinned mesh, so the math can be tested without the game.
    struct MeshView
    {
        const std::uint8_t* vertices = nullptr;  // each vertex starts with its position as 3 full floats
        std::uint32_t       vertexCount = 0;
        std::uint32_t       stride = 0;          // bytes per vertex
        std::uint32_t       skinOffset = 0;      // 4 half-float weights, then 4 byte bone indices
        std::vector<int>    boneGroup;           // bone index of the whole mesh -> Part * 3 + side, or -1

        struct Triangles
        {
            const std::uint16_t* list = nullptr;  // 3 vertex indices per triangle
            std::uint32_t        count = 0;
        };
        std::vector<Triangles> triangles;
    };

    int   SideOf(std::string_view a_boneName);  // 0 = middle, 1 = left, 2 = right
    Sizes MeasureView(const MeshView& a_mesh);

    // How the measured size turns into physics.
    struct Scale
    {
        std::array<float, kPartCount> ratio{};  // size compared to normal (1 = normal)
        std::array<float, kPartCount> mass{};   // multiplier for the bones' mass
        std::array<float, kPartCount> room{};   // multiplier for how far they may move
    };

    // effect 1 = physically real: twice the volume = twice the mass.
    Scale ComputeScale(const Sizes& a_measured, const Sizes& a_normal, const SizeTune& a_tune);

#ifndef BPT_TEST
    // Measures the actor's body (main thread only). Parts that can't be found are 0.
    // a_addon = the item that carries the physics file; its hidden collision meshes are not your body.
    Sizes Measure(RE::Actor* a_actor, const PhysicsXml::File& a_file, RE::FormID a_addon);

    // Which way "down to the floor" is for every spring of the file (for PhysicsXml::Env).
    // Empty if the actor isn't upright right now or its skeleton isn't loaded.
    std::vector<Axis3> SagDirections(RE::Actor* a_actor, const PhysicsXml::File& a_file);

    // For every spring that holds a breast: where the breast bone sits, seen from the bone it hangs on (for PhysicsXml::Env).
    // 0,0,0 = unknown, then the breast sinks without tilting
    std::vector<Axis3> BreastArms(RE::Actor* a_actor, const PhysicsXml::File& a_file);

    // For every spring that holds a breast: an unused bone of the skeleton that can support it (for PhysicsXml::Env).
    // Empty name = none that is safe to use. a_why (optional) says what was found.
    std::vector<std::string> HelperBones(RE::Actor* a_actor, const PhysicsXml::File& a_file, std::string* a_why = nullptr);

    // Where a body part really is on the skinned mesh right now (main thread only)
    struct Highlight
    {
        std::vector<RE::NiPoint3>                 points;     // the part's skin in world space
        std::vector<float>                        weights;    // 0..1, how much of each point belongs to the part
        std::vector<std::array<std::uint16_t, 3>> triangles;  // indices into points
        std::vector<std::pair<std::string, RE::NiPoint3>> boneCenters;  // center of the skin each physics bone moves
        bool                                      inverted = false;  // triangles go clockwise instead of counter-clockwise
        std::string                               mesh;       // name of the mesh it was found on
    };
    Highlight HighlightPart(RE::Actor* a_actor, const std::shared_ptr<const PhysicsXml::File>& a_file, int a_part, RE::FormID a_addon);

    // What each collision shape of the file really is on the character (main thread only).
    struct ShapeReport
    {
        std::string                 name;
        bool                        found = false;      // a mesh with this name is on the character
        std::uint32_t               vertices = 0;
        std::array<bool, kPartCount> parts{};           // body parts whose MOVING bones are in this mesh
        bool                        moves = false;      // any moving bone at all (false = fixed/kinematic)
        std::vector<std::string>    movingBones;        // names of those moving bones
        bool                        itemChecked = false; // we could look inside the physics item itself
        bool                        inItem = false;     // the mesh is inside the physics item's .nif (where FSMP looks)
    };
    // a_addon = the armor addon that carries the physics file (FSMP only looks inside its .nif)
    std::vector<ShapeReport> InspectShapes(RE::Actor* a_actor, const PhysicsXml::File& a_file, const std::vector<std::string>& a_extraMeshes, RE::FormID a_addon);
#endif
}
