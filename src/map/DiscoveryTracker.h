#pragma once
#include "pch.h"
#include <map>
#include <mutex>

namespace F4SE { class SerializationInterface; }

namespace fo76mm {
    // Three-state discovery, persisted in the co-save and keyed by full FormID:
    //   kUnknown    never seen        -> hidden on the map
    //   kSighted    seen at range     -> shown but greyed, no fast travel
    //   kDiscovered approached close  -> shown, fast-travelable
    class DiscoveryTracker {
    public:
        enum class State : std::uint8_t { kUnknown = 0, kSighted = 1, kDiscovered = 2 };

        static constexpr std::uint32_t kUniqueID =
            (std::uint32_t('F') << 24) | (std::uint32_t('O') << 16) |
            (std::uint32_t('M') << 8) | std::uint32_t('C');

        static DiscoveryTracker& Get();

        void Configure(float sightRadius, float discoverRadius);
        void StartSweep();  // idempotent

        State       GetState(std::uint32_t fullFormID);

        static void WriteCoSave(const F4SE::SerializationInterface*);
        static bool LoadRecord(const F4SE::SerializationInterface*, std::uint32_t type,
                               std::uint32_t version, std::uint32_t length);
        static void Clear();

    private:
        void Sweep();                            // runs on the game thread (AddTask)

        std::mutex                     mtx_;
        std::map<std::uint32_t, State> states_;        // full FormID -> state
        double                         sightR2_{ 1.0e8 };
        double                         discoverR2_{ 4.0e6 };
        std::atomic_bool               sweeping_{ false };
    };
}
