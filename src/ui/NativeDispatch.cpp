#include "pch.h"
#include "ui/NativeDispatch.h"

#include "map/MapBridge.h"
#include "fusionui/Tasks.h"
#include "fusionframework/Api.h"
#include "fusionframework/contracts/B21Teams.h"

namespace fo76mm::ui {
    namespace {
        using Handler = void (*)(const char*);

        const std::unordered_map<std::string, Handler>& Table() {
            static const std::unordered_map<std::string, Handler> table = MapBridge::NativeHandlers();
            return table;
        }
    }

    void Native(std::string name, std::string payload) {
        auto* tasks = F4SE::GetTaskInterface();
        if (!tasks) return;
        if (name == "fullScreenMapUpdateHud") {
            static std::atomic_bool pending{false};
            if (pending.exchange(true)) return;
            fusionui::QueueGameTask([] {
                MapBridge::Get().UpdateHudMap();
                pending = false;
            });
            return;
        }
        fusionui::QueueGameTask([name = std::move(name), payload = std::move(payload)] {
            const auto it = Table().find(name);
            if (it == Table().end()) {
                spdlog::warn("ui::Native: unknown '{}'", name);
                return;
            }
            it->second(payload.c_str());
        });
    }

    std::uint64_t TeamPortrait(std::uint32_t formID, std::uint8_t* rgba) {
        static const auto* teams = fusionframework::api::Find<B21Teams_Api>(kB21TeamsApi);
        return FUSIONFRAMEWORK_API_HAS(teams, portrait) ? teams->portrait(formID, rgba) : 0;
    }
}
