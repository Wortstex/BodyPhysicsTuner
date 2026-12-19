#pragma once

// Thin wrapper around FSMP's built-in DynamicHDT Papyrus functions.
// Calls must be started from the game's main thread (use SKSE's task queue).
// Results arrive later, on a Papyrus thread, through the callback.
namespace DynamicHDT
{
    using StringResult = std::function<void(std::string)>;
    using BoolResult = std::function<void(bool)>;

    // DynamicHDT.QueryCurrentPhysicsFile(actor, armorAddon, verbose)
    bool QueryCurrentPhysicsFile(RE::Actor* a_actor, RE::TESObjectARMA* a_addon, StringResult a_done);

    // DynamicHDT.ReloadPhysicsFile(actor, armorAddon, newPath, persist, verbose)
    bool ReloadPhysicsFile(RE::Actor* a_actor, RE::TESObjectARMA* a_addon, const std::string& a_newPath, BoolResult a_done);
}
