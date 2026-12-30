#include "pch.h"
#include "map/Waypoint.h"

namespace fo76mm {
    namespace {
        constexpr std::uint32_t kRecordType =
            (std::uint32_t('W') << 24) | (std::uint32_t('A') << 16) |
            (std::uint32_t('Y') << 8) | std::uint32_t('P');
        constexpr std::uint32_t kRecordVersion = 2;
    }

    Waypoint& Waypoint::Get() { static Waypoint w; return w; }

    void Waypoint::Set(const Pos& pos) {
        std::scoped_lock lk(mtx_);
        pos_ = pos;
    }

    void Waypoint::Clear() {
        std::scoped_lock lk(mtx_);
        pos_.reset();
    }

    std::optional<Waypoint::Pos> Waypoint::Current() {
        std::scoped_lock lk(mtx_);
        return pos_;
    }

    void Waypoint::WriteCoSave(const F4SE::SerializationInterface* intfc) {
        std::scoped_lock lk(mtx_);
        if (!intfc->OpenRecord(kRecordType, kRecordVersion)) return;
        const std::uint8_t has = pos_ ? 1 : 0;
        intfc->WriteRecordData(has);
        if (pos_) {
            intfc->WriteRecordData(pos_->x);
            intfc->WriteRecordData(pos_->y);
            intfc->WriteRecordData(pos_->z);
            intfc->WriteRecordData(pos_->atlas);
        }
        spdlog::info("waypoint co-save saved: {}", has ? "set" : "none");
    }

    bool Waypoint::LoadRecord(const F4SE::SerializationInterface* intfc, std::uint32_t type,
                              std::uint32_t version, std::uint32_t) {
        if (type != kRecordType) return false;
        if (version < 1 || version > kRecordVersion) {
            spdlog::warn("waypoint co-save v{} unknown; skipping", version);
            return true;
        }
        std::uint8_t has = 0;
        intfc->ReadRecordData(has);
        std::scoped_lock lk(mtx_);
        if (has) {
            Pos p{};
            intfc->ReadRecordData(p.x);
            intfc->ReadRecordData(p.y);
            intfc->ReadRecordData(p.z);
            if (version >= 2) intfc->ReadRecordData(p.atlas);
            pos_ = p;
        } else {
            pos_.reset();
        }
        spdlog::info("waypoint co-save loaded: {}", has ? "set" : "none");
        return true;
    }
}
