#include "pch.h"
#include "map/TrailRecorder.h"
#include "map/MapBridge.h"
#include "fusionframework/Task.h"

#include <chrono>

namespace fo76mm {
    namespace { constexpr std::uint32_t kTrailRecord = 0x5452414C, kFogRecord = 0x464F4757; }

    TrailRecorder& TrailRecorder::Get() { static TrailRecorder recorder; return recorder; }

    void TrailRecorder::Start() {
        std::call_once(started_, [] {
            fusionframework::task::Every(std::chrono::seconds(1), {}, [] { MapBridge::Get().SampleTrail(); });
        });
    }

    void TrailRecorder::Configure(bool record, double interval) {
        std::scoped_lock lock(mutex_);
        if (record_ != record || interval_ != interval) history_.Break();
        record_ = record;
        interval_ = interval;
    }

    void TrailRecorder::SetReady(bool ready) {
        std::scoped_lock lock(mutex_);
        if (ready && !ready_) history_.BeginSession();
        else history_.Break();
        ready_ = ready;
    }
    void TrailRecorder::SetLoading(bool loading) { loading_ = loading; Break(); }

    void TrailRecorder::Observe(std::uint32_t world, std::uint32_t sourceWorld, float x, float y) {
        std::scoped_lock lock(mutex_);
        if (CanSample()) fog_.Reveal(world, x, y);
        if (!CanRecord()) { history_.Break(); return; }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const auto timestamp = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        history_.Observe(world, sourceWorld, x, y, seconds, interval_, static_cast<std::uint64_t>(std::max<std::int64_t>(0, timestamp)));
    }

    void TrailRecorder::Break() { std::scoped_lock lock(mutex_); history_.Break(); }
    void TrailRecorder::Clear() { ready_ = false; std::scoped_lock lock(mutex_); history_.Clear(); fog_.Clear(); }
    void TrailRecorder::ClearWorld(std::uint32_t world) { std::scoped_lock lock(mutex_); history_.ClearWorld(world); }
    std::uint64_t TrailRecorder::Revision() const { std::scoped_lock lock(mutex_); return history_.Revision(); }
    std::uint64_t TrailRecorder::FogRevision() const { std::scoped_lock lock(mutex_); return fog_.Revision(); }

    void TrailRecorder::RevealFog(std::uint32_t world, double x, double y) {
        std::scoped_lock lock(mutex_);
        if (CanSample()) fog_.Reveal(world, x, y);
    }

    std::pair<std::vector<fog::Cell>, std::uint64_t> TrailRecorder::FogForWorld(std::uint32_t world) const {
        std::scoped_lock lock(mutex_);
        return {fog_.Cells(world), fog_.Revision()};
    }

    TrailRecorder::Snapshot TrailRecorder::ForWorld(std::uint32_t world) const {
        std::scoped_lock lock(mutex_);
        return {history_.Points(world), history_.Revision(), history_.Full(), history_.CurrentSession(), history_.StoredBytes()};
    }

    void TrailRecorder::WriteCoSave(const F4SE::SerializationInterface* serial) {
        std::scoped_lock lock(mutex_);
        history_.Break();
        const auto bytes = history_.Encode();
        if (serial->OpenRecord(kTrailRecord, 1)) serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size()));
        const auto fog = fog_.Encode();
        if (serial->OpenRecord(kFogRecord, 1)) serial->WriteRecordData(fog.data(), static_cast<std::uint32_t>(fog.size()));
    }

    bool TrailRecorder::LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
                                   std::uint32_t version, std::uint32_t length) {
        if (type == kFogRecord) {
            if (version != 1 || length > fog::MaxBytes) { spdlog::warn("Skipping fog record v{} size {}", version, length); return true; }
            std::vector<std::uint8_t> bytes(length);
            std::scoped_lock lock(mutex_);
            if (serial->ReadRecordData(bytes.data(), length) != length ||
                !fog_.Decode(bytes, [serial](std::uint32_t world) { return serial->ResolveFormID(world); }))
                spdlog::warn("Invalid exploration fog record; ignoring it");
            return true;
        }
        if (type != kTrailRecord) return false;
        if (version != 1 || length > trail::MaxBytes) {
            spdlog::warn("Skipping exploration trail record v{} size {}", version, length);
            return true;
        }
        std::vector<std::uint8_t> bytes(length);
        std::scoped_lock lock(mutex_);
        if (serial->ReadRecordData(bytes.data(), length) != length ||
            !history_.Decode(bytes, [serial](std::uint32_t world) { return serial->ResolveFormID(world); }))
            spdlog::warn("Invalid exploration trail record; ignoring it");
        return true;
    }
}
