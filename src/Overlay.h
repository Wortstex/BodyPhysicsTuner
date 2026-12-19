#pragma once

#include "PhysicsXml.h"

// "Show on my body": finds the physics bones of the body part you are editing on your real character
// and gives their screen positions, plus the X/Y/Z directions the springs use (as arrows).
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

    std::vector<Marker> Markers();
}
