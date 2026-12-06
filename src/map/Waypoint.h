#pragma once
#include "pch.h"
#include <mutex>
#include <optional>

namespace F4SE { class SerializationInterface; }

namespace fo76mm {
    // Stored in live world coords, so it needs no FormID resolution on load and survives load-order changes.
    class Waypoint {
    public:
        struct Pos { float x, y, z; };

        static Waypoint& Get();

        void               Set(float x, float y, float z);
        void               Clear();
        std::optional<Pos> Current();

        void WriteCoSave(const F4SE::SerializationInterface*);
        bool LoadRecord(const F4SE::SerializationInterface*, std::uint32_t type,
                        std::uint32_t version, std::uint32_t length);

    private:
        std::mutex         mtx_;
        std::optional<Pos> pos_;
    };
}
