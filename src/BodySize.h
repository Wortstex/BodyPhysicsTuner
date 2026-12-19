#pragma once

#include "PhysicsXml.h"
#include "Settings.h"

// Measures how big each body part really is, from the actual body mesh in game
// (after BodySlide, RaceMenu morphs and the weight slider are applied).
//
// How: every triangle of the body mesh that is skinned to a part's physics bones
// (for example the breast bones) counts toward that part. The volume those
// triangles enclose around their center is the part's "size". It grows with the
// cube of the part's size, like real mass does.
//
// The number itself has no unit that means anything. It is always compared to
// a "normal" size you choose, so x2 means "twice the volume of normal".
namespace BodySize
{
    using Sizes = std::array<double, kPartCount>;

    // A plain view of one skinned mesh, so the math can be tested without the game.
    struct MeshView
    {
        const std::uint8_t* vertices = nullptr;
        std::uint32_t       vertexCount = 0;
        std::uint32_t       stride = 0;        // bytes per vertex
        std::uint32_t       posOffset = 0;     // where the position starts in a vertex
        bool                fullPrecision = false;  // 3 floats instead of 3 half floats
        std::uint32_t       skinOffset = 0;    // 4 half-float weights, then 4 byte bone indices

        struct Partition
        {
            const std::uint16_t* triangles = nullptr;  // 3 vertex indices per triangle
            std::uint32_t        triangleCount = 0;
            std::vector<int>     boneToPart;           // partition bone index -> Part, or -1
        };
        std::vector<Partition> partitions;
    };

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
    Sizes Measure(RE::Actor* a_actor, const PhysicsXml::File& a_file);

    // Where a body part really is on the skinned mesh right now (main thread only):
    // a sample of its surface points in world space, and for each physics bone the center of the skin it moves.
    struct Highlight
    {
        std::vector<RE::NiPoint3>                     points;
        std::vector<float>                            weights;      // 0..1, how much of the point belongs to the part
        std::vector<std::pair<std::string, RE::NiPoint3>> boneCenters;
    };
    Highlight HighlightPart(RE::Actor* a_actor, const PhysicsXml::File& a_file, int a_part, std::size_t a_maxPoints);

    // What each collision shape of the file really is on the character (main thread only).
    struct ShapeReport
    {
        std::string                 name;
        bool                        found = false;      // a mesh with this name is on the character
        std::uint32_t               vertices = 0;
        std::array<bool, kPartCount> parts{};           // body parts whose MOVING bones are in this mesh
        bool                        moves = false;      // any moving bone at all (false = fixed/kinematic)
    };
    std::vector<ShapeReport> InspectShapes(RE::Actor* a_actor, const PhysicsXml::File& a_file, const std::vector<std::string>& a_extraMeshes);
#endif
}
