#include "pch.h"
#include "map/MapPins.h"

namespace fo76mm {
    namespace { constexpr std::uint32_t kPinsRecord = 0x50494E53; }
    MapPins& MapPins::Get() { static MapPins pins; return pins; }
    void MapPins::WriteCoSave(const F4SE::SerializationInterface* serial) {
        const auto json = Snapshot().dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        if (serial->OpenRecord(kPinsRecord, 1)) serial->WriteRecordData(json.data(), static_cast<std::uint32_t>(json.size()));
    }
    bool MapPins::LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length) {
        if (type != kPinsRecord) return false;
        if (version != 1 || length > 1024 * 1024) { spdlog::warn("Skipping map pins record v{} size {}", version, length); return true; }
        std::string json(length, '\0');
        if (serial->ReadRecordData(json.data(), length) != length || !Restore(nlohmann::json::parse(json, nullptr, false)))
            spdlog::warn("Invalid map pins record; ignoring it");
        return true;
    }
}
