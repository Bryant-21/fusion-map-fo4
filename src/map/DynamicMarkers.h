#pragma once
#include "pch.h"
#include <string_view>

namespace F4SE {
    class SerializationInterface;
}

namespace fo76mm::dynmarkers {
    // public cross-plugin wire contract
    // Any F4SE plugin can put a live marker on this map without linking against it or
    // knowing anything about map packs. Copy the block down to "end wire contract"
    // (it needs only <cstdint>), fill a RegisterMessage, and send it:
    //
    //     RegisterMessage m{};
    //     m.magic   = kMessageMagic;
    //     m.version = kMessageVersion;
    //     m.size    = sizeof(m);
    //     m.op      = kOpRegister;                 // or kOpClear to remove
    //     m.worldspaceFormID = ws->GetFormID();    // runtime FormID of the marker's WRLD
    //     m.x = x; m.y = y; m.z = z;               // live world coords
    //     std::strncpy(m.id,    "MyPlugin.thing", sizeof(m.id)    - 1);
    //     std::strncpy(m.label, "My Thing",       sizeof(m.label) - 1);
    //     std::strncpy(m.icon,  "custom_star",    sizeof(m.icon)  - 1);
    //     F4SE::GetMessagingInterface()->Dispatch(
    //         kMessageType, &m, sizeof(m), kReceiverPluginName);
    //
    // Re-sending the same id replaces the marker in place, so a moving object just re-registers. The map stores
    // world coordinates only, never a FormID for the marker itself, so a registration survives load-order changes
    // the way the user's own waypoint does.
    inline constexpr const char* kReceiverPluginName = "FusionMap";

    // Distinctive so it cannot collide with F4SE's own message ids (0..10) or with a
    // broadcast from an unrelated plugin: 'B','2','M','K'.
    inline constexpr std::uint32_t kMessageType = 0x42324D4BU;
    inline constexpr std::uint32_t kMessageMagic = 0x42324D4BU;
    inline constexpr std::uint32_t kMessageVersion = 1U;

    inline constexpr std::uint32_t kOpRegister = 0U;
    inline constexpr std::uint32_t kOpClear = 1U;

    inline constexpr std::size_t kIdCapacity = 64;
    inline constexpr std::size_t kLabelCapacity = 96;
    inline constexpr std::size_t kIconCapacity = 64;

    // All three char arrays must contain a NUL terminator, or the message is rejected. `label` is UTF-8 and reaches
    // the map unchanged. `icon` is the basename of an SVG in the view's icons/ directory (e.g. "custom_star"); an
    // unknown name draws no glyph.
    struct RegisterMessage {
        std::uint32_t magic;
        std::uint32_t version;
        std::uint32_t size;
        std::uint32_t op;
        std::uint32_t worldspaceFormID;
        float x;
        float y;
        float z;
        char id[kIdCapacity];
        char label[kLabelCapacity];
        char icon[kIconCapacity];
    };
    static_assert(sizeof(RegisterMessage) == 256, "wire layout is public; do not repack");
    // end public cross-plugin wire contract

    struct Marker {
        std::string id, label, icon;
        float x, y, z;
        std::uint32_t worldspaceFormID;
    };

    void                Register(Marker);
    void                Clear(std::string_view a_id);
    void                ClearAll();
    std::vector<Marker> All();

    void OnPluginMessage(void* message);  // an F4SE::MessagingInterface::Message*

    void WriteCoSave(const F4SE::SerializationInterface*);
    bool LoadRecord(const F4SE::SerializationInterface*, std::uint32_t type,
                    std::uint32_t version, std::uint32_t length);
}
