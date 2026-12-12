#pragma once

#include "map/ExplorationTrail.h"
#include "map/ExplorationFog.h"
#include <atomic>
#include <mutex>

namespace F4SE { class SerializationInterface; }

namespace fo76mm {
    class TrailRecorder {
    public:
        static TrailRecorder& Get();
        void Start();
        void Configure(bool record, double interval);
        void SetReady(bool ready);
        void SetLoading(bool loading);
        bool CanRecord() const { return ready_ && !loading_ && record_; }
        bool CanSample() const { return ready_ && !loading_; }
        void Observe(std::uint32_t world, std::uint32_t sourceWorld, float x, float y);
        void Break();
        void Clear();
        void ClearWorld(std::uint32_t world);
        struct Snapshot {
            std::vector<trail::Point> points;
            std::uint64_t revision = 0;
            bool full = false;
            std::uint32_t currentSession = 0;
            std::size_t storedBytes = 0;
        };
        Snapshot ForWorld(std::uint32_t world) const;
        std::uint64_t Revision() const;
        std::uint64_t FogRevision() const;
        void RevealFog(std::uint32_t world, double x, double y);
        std::pair<std::vector<fog::Cell>, std::uint64_t> FogForWorld(std::uint32_t world) const;
        void WriteCoSave(const F4SE::SerializationInterface*);
        bool LoadRecord(const F4SE::SerializationInterface*, std::uint32_t type, std::uint32_t version, std::uint32_t length);
    private:
        mutable std::mutex mutex_;
        trail::History history_;
        fog::History fog_;
        std::atomic_bool ready_{false}, loading_{false}, record_{true};
        double interval_ = 5;
        std::once_flag started_;
    };
}
