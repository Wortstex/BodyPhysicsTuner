#pragma once

#include "PhysicsXml.h"

// "Show on my body": finds the body part you are editing on your real character's skinned mesh
// (a cloud of dots on its skin, following every movement), puts a marker at the center of the skin
// each physics bone moves, plus the X/Y/Z directions its spring uses (as arrows).
// The game data is read on the main thread a few times per second; the menu only draws the result.
namespace Overlay
{
    struct Marker
    {
        std::string name;
        float       x = 0, y = 0;              // 0..1 of the screen
        bool        hasAxes = false;
        float       axis[3][2]{};              // end point of the X, Y and Z arrow, 0..1 of the screen
        bool        axisVisible[3]{};
    };

    // Call every frame the menu is shown. a_file = nullptr / a_part = -1 means "show nothing".
    void Want(std::shared_ptr<const PhysicsXml::File> a_file, int a_part, bool a_axes);

    struct Point
    {
        float x = 0, y = 0;  // 0..1 of the screen
        float weight = 0;    // 0..1 how much this skin belongs to the part
    };

    std::vector<Marker> Markers();
    std::vector<Point>  Cloud();  // the part's skin, as dots on the real mesh
}
