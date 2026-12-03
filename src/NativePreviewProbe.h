#pragma once
#include <cstdint>
namespace RE {class IMenu; class Inventory3DManager;}
namespace NativePreviewProbe {
    // Existing UI-input/game-thread dispatch only. No new rendering hooks.
    void Tick(RE::IMenu* menu,RE::Inventory3DManager* inventory,
        std::uint32_t serial,bool active,bool outgoingUnmodified,std::uint32_t now);
}
