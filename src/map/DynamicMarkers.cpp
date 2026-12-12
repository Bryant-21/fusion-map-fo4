#include "pch.h"
#include "map/DynamicMarkers.h"
#include "map/MapBridge.h"

#include <cmath>
#include <cstring>
#include <mutex>

namespace fo76mm::dynmarkers {
    namespace {
        constexpr std::uint32_t kRecordType =
            (std::uint32_t('D') << 24) | (std::uint32_t('Y') << 16) |
            (std::uint32_t('N') << 8) | std::uint32_t('M');
        constexpr std::uint32_t kRecordVersion = 1;

        // A plugin re-registering in a loop must not grow the co-save without bound.
        constexpr std::size_t kMaxMarkers = 256;

        struct State {
            std::mutex          mtx;
            std::vector<Marker> markers;
        };

        State& Get() { static State s; return s; }

        // Rejects an unterminated array outright: a sender that fills the buffer to the last byte is malformed,
        // not merely verbose.
        std::string BoundedString(const char* buf, std::size_t cap) {
            const auto* end = static_cast<const char*>(std::memchr(buf, '\0', cap));
            return end ? std::string(buf, static_cast<std::size_t>(end - buf)) : std::string{};
        }

        void WriteString(const F4SE::SerializationInterface* intfc, const std::string& s) {
            const auto len = static_cast<std::uint16_t>(s.size());
            intfc->WriteRecordData(len);
            if (len) intfc->WriteRecordData(s.data(), static_cast<std::uint32_t>(len));
        }

        template <class T>
        bool ReadPod(const F4SE::SerializationInterface* intfc, std::uint32_t& remaining, T& out) {
            constexpr auto size = static_cast<std::uint32_t>(sizeof(T));
            if (remaining < size || intfc->ReadRecordData(out) != size) return false;
            remaining -= size;
            return true;
        }

        bool ReadString(const F4SE::SerializationInterface* intfc, std::uint32_t& remaining,
                        std::size_t cap, std::string& out) {
            std::uint16_t len = 0;
            if (!ReadPod(intfc, remaining, len)) return false;
            const auto size = static_cast<std::uint32_t>(len);
            if (size > cap || remaining < size) return false;
            out.assign(len, '\0');
            if (size && intfc->ReadRecordData(out.data(), size) != size) return false;
            remaining -= size;
            return true;
        }

        void F4SEAPI OnPluginMessage(F4SE::MessagingInterface::Message* msg) {
            if (!msg || msg->type != kMessageType) return;
            const char* sender = msg->sender ? msg->sender : "<unknown>";

            if (!msg->data || msg->dataLen != sizeof(RegisterMessage)) {
                spdlog::warn("dynamic marker from '{}' ignored: {} bytes, expected {}",
                             sender, msg->dataLen, sizeof(RegisterMessage));
                return;
            }
            RegisterMessage m{};
            std::memcpy(std::addressof(m), msg->data, sizeof(m));
            if (m.magic != kMessageMagic || m.version != kMessageVersion ||
                m.size != sizeof(RegisterMessage)) {
                spdlog::warn("dynamic marker from '{}' ignored: magic {:#010x} version {} size {}",
                             sender, m.magic, m.version, m.size);
                return;
            }

            const auto id = BoundedString(m.id, kIdCapacity);
            if (id.empty()) {
                spdlog::warn("dynamic marker from '{}' ignored: empty or unterminated id", sender);
                return;
            }
            if (m.op == kOpClear) {
                Clear(id);
                MapBridge::RequestLiveMarkers();
                spdlog::info("dynamic marker '{}' cleared by '{}'", id, sender);
                return;
            }
            if (m.op != kOpRegister) {
                spdlog::warn("dynamic marker '{}' from '{}' ignored: unknown op {}",
                             id, sender, m.op);
                return;
            }

            const auto label = BoundedString(m.label, kLabelCapacity);
            const auto icon = BoundedString(m.icon, kIconCapacity);
            if (m.worldspaceFormID == 0 || !std::isfinite(m.x) || !std::isfinite(m.y) ||
                !std::isfinite(m.z)) {
                spdlog::warn("dynamic marker '{}' from '{}' ignored: worldspace {:#010x} at ({},{},{})",
                             id, sender, m.worldspaceFormID, m.x, m.y, m.z);
                return;
            }

            Register(Marker{
                id,
                label.empty() ? id : label,
                icon.empty() ? std::string{"custom_star"} : icon,
                m.x, m.y, m.z,
                m.worldspaceFormID,
            });
            MapBridge::RequestLiveMarkers();
            spdlog::info("dynamic marker '{}' from '{}' at ({:.1f},{:.1f},{:.1f}) in worldspace {:08X}",
                         id, sender, m.x, m.y, m.z, m.worldspaceFormID);
        }
    }

    void Register(Marker marker) {
        auto& state = Get();
        std::scoped_lock lk(state.mtx);
        for (auto& existing : state.markers) {
            if (existing.id == marker.id) {
                existing = std::move(marker);
                return;
            }
        }
        if (state.markers.size() >= kMaxMarkers) {
            spdlog::warn("dynamic marker '{}' dropped: {} already registered",
                         marker.id, state.markers.size());
            return;
        }
        state.markers.push_back(std::move(marker));
    }

    void Clear(std::string_view a_id) {
        auto& state = Get();
        std::scoped_lock lk(state.mtx);
        std::erase_if(state.markers, [&](const Marker& m) { return m.id == a_id; });
    }

    void ClearAll() {
        auto& state = Get();
        std::scoped_lock lk(state.mtx);
        state.markers.clear();
    }

    std::vector<Marker> All() {
        auto& state = Get();
        std::scoped_lock lk(state.mtx);
        return state.markers;
    }

    void OnPluginMessage(void* message) {
        OnPluginMessage(static_cast<F4SE::MessagingInterface::Message*>(message));
    }

    void WriteCoSave(const F4SE::SerializationInterface* intfc) {
        auto& state = Get();
        std::scoped_lock lk(state.mtx);
        if (!intfc->OpenRecord(kRecordType, kRecordVersion)) return;
        const auto count = static_cast<std::uint32_t>(state.markers.size());
        intfc->WriteRecordData(count);
        for (const auto& m : state.markers) {
            intfc->WriteRecordData(m.worldspaceFormID);
            intfc->WriteRecordData(m.x);
            intfc->WriteRecordData(m.y);
            intfc->WriteRecordData(m.z);
            WriteString(intfc, m.id);
            WriteString(intfc, m.label);
            WriteString(intfc, m.icon);
        }
        spdlog::info("dynamic markers co-save saved: {}", count);
    }

    bool LoadRecord(const F4SE::SerializationInterface* intfc, std::uint32_t type,
                    std::uint32_t version, std::uint32_t length) {
        if (type != kRecordType) return false;
        if (version != kRecordVersion) {
            spdlog::warn("dynamic markers co-save v{} unknown; skipping", version);
            return true;
        }

        std::uint32_t remaining = length;
        std::uint32_t count = 0;
        std::vector<Marker> loaded;
        bool truncated = !ReadPod(intfc, remaining, count);
        std::uint32_t dropped = 0;
        for (std::uint32_t i = 0; !truncated && i < count && i < kMaxMarkers; ++i) {
            Marker m{};
            std::uint32_t savedWorldspace = 0;
            if (!ReadPod(intfc, remaining, savedWorldspace) ||
                !ReadPod(intfc, remaining, m.x) ||
                !ReadPod(intfc, remaining, m.y) ||
                !ReadPod(intfc, remaining, m.z) ||
                !ReadString(intfc, remaining, kIdCapacity, m.id) ||
                !ReadString(intfc, remaining, kLabelCapacity, m.label) ||
                !ReadString(intfc, remaining, kIconCapacity, m.icon)) {
                truncated = true;
                break;
            }
            // The worldspace is the one FormID we keep, so it has to be remapped through
            // the save's load order; a marker whose plugin is gone is dropped.
            const auto resolved = intfc->ResolveFormID(savedWorldspace);
            if (!resolved || *resolved == 0 || m.id.empty()) {
                ++dropped;
                continue;
            }
            m.worldspaceFormID = *resolved;
            loaded.push_back(std::move(m));
        }
        if (truncated) {
            spdlog::warn("dynamic markers co-save truncated after {} of {}; discarding",
                         loaded.size(), count);
            loaded.clear();
        }

        auto& state = Get();
        std::scoped_lock lk(state.mtx);
        state.markers = std::move(loaded);
        spdlog::info("dynamic markers co-save loaded: {} ({} dropped)",
                     state.markers.size(), dropped);
        return true;
    }
}
