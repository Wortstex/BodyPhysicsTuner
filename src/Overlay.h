#pragma once

#include "PhysicsXml.h"

// "Show on my body": finds the skin of the body part you are editing on your real character, every frame,
// exactly where physics and animation put it, and hands it to the menu as painted triangles (or dots).
// It can also mark the physics bones and the X/Y/Z directions their springs use.
// The game data is read on the main thread; the menu only draws the result.
namespace Overlay
{
    struct Marker
    {
        std::string name;
        float       x = 0, y = 0;  // 0..1 of the screen
        bool        hasAxes = false;
        float       axis[3][2]{};  // end point of the X, Y and Z arrow, 0..1 of the screen
        bool        axisVisible[3]{};
    };

    struct Point
    {
        float x = 0, y = 0;  // 0..1 of the screen
        float weight = 0;    // 0..1 how much this skin belongs to the part
    };

    struct Triangle
    {
        Point corner[3];
    };

    struct Request
    {
        std::shared_ptr<const PhysicsXml::File> file;
        int                                     part = -1;
        RE::FormID                              addon = 0;   // the item that carries the physics file
        bool                                    axes = false;
        bool                                    paint = true;  // triangles, else dots
    };

    // Call every frame the menu is shown. An empty request means "show nothing".
    void Want(const Request& a_request);

    // From Frame, right after physics: reads the skin if the menu asked for it
    void OnFrame();

    std::vector<Marker>   Markers();
    std::vector<Point>    Points();
    std::vector<Triangle> Triangles();
    std::string           MeshName();  // the mesh the part was found on, "" = not found
}
