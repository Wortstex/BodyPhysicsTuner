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

    struct Spring  // <generic-constraint>
    {
        std::string bodyA;
        std::string bodyB;
        Props       props;
        Part        part = Part::Other;
    };

    struct PartInfo
    {
        int                      bones = 0;    // dynamic bones
        int                      springs = 0;  // generic constraints
        float                    fileGravity = 0.0f;
        std::vector<std::string> boneNames;
    };

    struct File
    {
        std::string                        dataPath;  // path relative to Data, as FSMP uses it
        pugi::xml_document                 doc;
        std::vector<Bone>                  bones;
        std::vector<Spring>                springs;
        std::vector<pugi::xml_node>        passthrough;  // shapes, other constraint types...
        std::array<PartInfo, kPartCount>   parts{};
        std::string                        error;

        [[nodiscard]] int BodyBones() const;  // dynamic bones outside "Other"
    };

    std::shared_ptr<File> Load(const std::string& a_dataPath);
    std::string           Generate(const File& a_file, const TuneSet& a_tune);
}
