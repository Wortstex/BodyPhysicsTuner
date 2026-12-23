#pragma once

#include "PhysicsXml.h"

// Forces of our own inside FSMP's physics.
//
// A physics file can only say "spring here, limit there", and every change to it restarts the physics. FSMP also has an official
// interface for plugins: right before each calculation it calls us, and we may add forces. That's used for
//   * the speed brake (slows only fast movement, so nothing gets thrown around),
//   * a rounded ribcage the breasts rest on,
//   * sliders that work at once: the difference to the values in the file is added as a force.
//
// If this FSMP version doesn't have a matching interface, nothing here runs and the physics file does everything alone.
class btCollisionObject;
template <typename T>
class btAlignedObjectArray;

namespace Forces
{
    void Listen();     // when all plugins are loaded: tell FSMP we'd like to talk
    bool Connected();  // FSMP answered and its version fits
    std::string Status();  // for the menu

    // The springs of one generated file, as FSMP will use them. Old ones are forgotten by themselves.
    void Add(const std::vector<PhysicsXml::LiveSpring>& a_springs);
    // New wishes for springs that are already in use (same tags): works from the next calculation on, without a restart
    void Change(const std::vector<PhysicsXml::LiveSpring>& a_springs);

    // a free range of tags for one file
    std::uint32_t NewTags();

    int Working();  // how many of our bones were found in the last calculation

    // one calculation (public for tests)
    void Step(const btAlignedObjectArray<btCollisionObject*>& a_objects, float a_time);
}
