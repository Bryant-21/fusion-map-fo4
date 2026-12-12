#include "pch.h"
#include "map/DiscoveryTracker.h"
#include "map/MapRegistry.h"
#include "fusionframework/Task.h"

#include <chrono>

namespace fo76mm {
    namespace {
        constexpr std::uint32_t kRecordType =
            (std::uint32_t('D') << 24) | (std::uint32_t('I') << 16) |
            (std::uint32_t('S') << 8) | std::uint32_t('C');
        constexpr std::uint32_t kRecordVersion = 1;
    }

    DiscoveryTracker& DiscoveryTracker::Get() { static DiscoveryTracker t; return t; }

    void DiscoveryTracker::Configure(float sightRadius, float discoverRadius) {
        std::scoped_lock lk(mtx_);
        sightR2_ = static_cast<double>(sightRadius) * sightRadius;
        discoverR2_ = static_cast<double>(discoverRadius) * discoverRadius;
    }

    void DiscoveryTracker::StartSweep() {
        if (sweeping_.exchange(true)) return;
        fusionframework::task::Every(std::chrono::seconds(2), {}, [] { DiscoveryTracker::Get().Sweep(); });
    }

    void DiscoveryTracker::Sweep() {
        // Proximity discovery is for converted packs only; native FO4 worldspaces carry the engine's own marker
        // discovery flags, read live at enumeration.
        const MapPack* w = MapRegistry::Get().Current();
        if (!w || w->nativeDiscovery) return;
        auto* pc = RE::PlayerCharacter::GetSingleton();
        auto* tes = RE::TES::GetSingleton();
        if (!pc || !pc->GetParentCell() || !pc->GetParentCell()->IsExterior() || !tes || !tes->worldSpace) return;
        const auto& markers = MapRegistry::Get().MarkerRefs(tes->worldSpace);
        const double px = static_cast<double>(pc->GetPositionX());
        const double py = static_cast<double>(pc->GetPositionY());

        std::scoped_lock lk(mtx_);
        for (const auto& handle : markers) {
            const auto ref = handle.get();
            if (!ref) continue;
            const double dx = static_cast<double>(ref->GetPositionX()) - px;
            const double dy = static_cast<double>(ref->GetPositionY()) - py;
            const double d2 = dx * dx + dy * dy;
            State next = State::kUnknown;
            if (d2 <= discoverR2_) next = State::kDiscovered;
            else if (d2 <= sightR2_) next = State::kSighted;
            if (next == State::kUnknown) continue;
            auto& cur = states_[ref->GetFormID()];
            if (static_cast<std::uint8_t>(next) > static_cast<std::uint8_t>(cur)) cur = next;
        }
    }

    DiscoveryTracker::State DiscoveryTracker::GetState(std::uint32_t fullFormID) {
        std::scoped_lock lk(mtx_);
        auto it = states_.find(fullFormID);
        return it == states_.end() ? State::kUnknown : it->second;
    }

    void DiscoveryTracker::WriteCoSave(const F4SE::SerializationInterface* intfc) {
        auto& self = Get();
        std::scoped_lock lk(self.mtx_);
        if (!intfc->OpenRecord(kRecordType, kRecordVersion)) return;
        std::uint32_t count = 0;
        for (const auto& [fid, st] : self.states_)
            if (st != State::kUnknown) ++count;
        intfc->WriteRecordData(count);
        for (const auto& [fid, st] : self.states_) {
            if (st == State::kUnknown) continue;
            const std::uint32_t f = fid;
            const std::uint8_t s = static_cast<std::uint8_t>(st);
            intfc->WriteRecordData(f);
            intfc->WriteRecordData(s);
        }
        spdlog::info("discovery co-save saved: {} markers", count);
    }

    bool DiscoveryTracker::LoadRecord(const F4SE::SerializationInterface* intfc,
                                      std::uint32_t type, std::uint32_t ver, std::uint32_t) {
        if (type != kRecordType) return false;
        if (ver != kRecordVersion) {
            spdlog::warn("discovery co-save v{} unknown; skipping", ver);
            return true;
        }
        auto& self = Get();
        std::uint32_t count = 0;
        intfc->ReadRecordData(count);
        std::scoped_lock lk(self.mtx_);
        self.states_.clear();
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint32_t fid = 0;
            std::uint8_t st = 0;
            // A damaged count must not spin billions of reads past the record's end.
            if (intfc->ReadRecordData(fid) != sizeof(fid) || intfc->ReadRecordData(st) != sizeof(st)) break;
            if (auto resolved = intfc->ResolveFormID(fid))
                self.states_[*resolved] = static_cast<State>(st);
        }
        spdlog::info("discovery co-save loaded: {} markers", self.states_.size());
        return true;
    }

    void DiscoveryTracker::Clear() {
        auto& self = Get();
        std::scoped_lock lk(self.mtx_);
        self.states_.clear();
    }
}
