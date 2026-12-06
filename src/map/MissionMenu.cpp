#include "pch.h"
#include "map/MissionMenu.h"
#include "map/TextEncoding.h"
#include <nlohmann/json.hpp>
#include <map>

namespace fo76mm::missions {
namespace {
    struct Source {
        std::string_view key;
        std::uint32_t quest;
        std::uint32_t menu;
        const char* script;
        int choices;
    };
    constexpr Source sources[]{
        {"dailyOps", 0xFFC000, 0xFFC001, "B21:B21_TFA_DailyOps", 6},
        {"expeditions", 0xFFF018, 0xFFF019, "B21:B21_TFA_ExpeditionController", 10},
        {"raids", 0xFFF170, 0xFFF171, "B21:B21_TFA_RaidController", 2},
    };

    // Tales expedition menu buttons: the controller's Missions first, then its StoryQuests.
    constexpr int kExpeditionMissions = 5;

    template<class T> T* Form(std::uint32_t id)
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        if (data) for (const char* plugin : {"B21_TalesFromAppalachia.esm", "B21_TalesFromAppalachia.esp"})
            if (auto* form = data->LookupForm<T>(id, plugin)) return form;
        return nullptr;
    }

    RE::BSTSmartPointer<RE::BSScript::Object> Controller(const Source& source)
    {
        using namespace RE::BSScript;
        RE::BSTSmartPointer<Object> script;
        auto* quest = Form<RE::TESQuest>(source.quest);
        auto* vm = Internal::VirtualMachine::GetSingleton();
        if (quest && vm && (quest->data.flags & 1)) {
            const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(GetVMTypeID<RE::TESQuest>(), quest);
            vm->FindBoundObject(handle, source.script, false, script, false);
        }
        return script;
    }

    bool CanDispatch(const RE::BSTSmartPointer<RE::BSScript::Object>& script)
    {
        if (!script || !script->GetTypeInfo()) return false;
        const auto* type = script->GetTypeInfo();
        const auto* functions = type->GetMemberFuncIter();
        for (std::uint32_t i = 0; i < type->GetNumMemberFuncs(); ++i)
            if (functions[i].func && functions[i].func->GetName() == "SelectFromMap") return true;
        return false;
    }

    nlohmann::json FullRewardReadyAt(const RE::BSTSmartPointer<RE::BSScript::Object>& script)
    {
        using namespace RE::BSScript;
        const auto* value = script ? script->GetProperty("RewardReadyAt") : nullptr;
        if (!value || !value->is<Array>()) return nullptr;
        const auto array = get<Array>(*value);
        if (!array) return nullptr;
        RE::BSAutoLock<RE::BSSpinLock> lock(array->elementsLock);
        if (array->size() != 3) return nullptr;
        std::int64_t deadline = 0;
        for (const auto& item : *array) {
            if (!item.is<std::int32_t>()) return nullptr;
            const auto seconds = get<std::int32_t>(item);
            if (seconds < 0) return nullptr;
            deadline = std::max(deadline, static_cast<std::int64_t>(seconds));
        }
        // Tales saves seconds since 2020-01-01; the map clock uses Unix time.
        return deadline ? deadline + 1577836800 : 0;
    }

    // The controller's RaidMarkers property, as the map's location marker ids ("%X" of the low 24 bits).
    nlohmann::json RaidMarkers(const RE::BSTSmartPointer<RE::BSScript::Object>& script)
    {
        using namespace RE::BSScript;
        auto markers = nlohmann::json::array();
        const auto* value = script ? script->GetProperty("RaidMarkers") : nullptr;
        if (!value || !value->is<Array>()) return markers;
        const auto array = get<Array>(*value);
        if (!array) return markers;
        RE::BSAutoLock<RE::BSSpinLock> lock(array->elementsLock);
        for (const auto& item : *array) {
            if (!item.is<Object>()) continue;
            const auto object = get<Object>(item);
            auto* ref = object ? static_cast<RE::TESObjectREFR*>(object->Resolve(GetVMTypeID<RE::TESObjectREFR>())) : nullptr;
            if (ref) markers.push_back(std::format("{:X}", ref->GetFormID() & 0xFFFFFF));
        }
        return markers;
    }

    // Whether the controller's Master (the RD01 raid quest) is running.
    bool RaidActive(const RE::BSTSmartPointer<RE::BSScript::Object>& script)
    {
        using namespace RE::BSScript;
        const auto* value = script ? script->GetProperty("Master") : nullptr;
        if (!value || !value->is<Object>()) return false;
        const auto object = get<Object>(*value);
        auto* quest = object ? static_cast<RE::TESQuest*>(object->Resolve(GetVMTypeID<RE::TESQuest>())) : nullptr;
        return quest && (quest->data.flags & 1);
    }

    std::string ExpeditionQuest(const RE::BSTSmartPointer<RE::BSScript::Object>& script, int choice)
    {
        using namespace RE::BSScript;
        const auto* value = script ? script->GetProperty(choice < kExpeditionMissions ? "Missions" : "StoryQuests") : nullptr;
        if (choice >= kExpeditionMissions) choice -= kExpeditionMissions;
        if (!value || !value->is<Array>()) return {};
        const auto array = get<Array>(*value);
        if (!array) return {};
        RE::BSAutoLock<RE::BSSpinLock> lock(array->elementsLock);
        if (static_cast<std::size_t>(choice) >= array->size()) return {};
        const auto& item = (*array)[choice];
        if (!item.is<Object>()) return {};
        const auto object = get<Object>(item);
        auto* quest = object ? static_cast<RE::TESQuest*>(object->Resolve(GetVMTypeID<RE::TESQuest>())) : nullptr;
        return quest ? std::format("{:06x}", quest->GetFormID() & 0xFFFFFF) : "";
    }
}

nlohmann::json Snapshot()
{
    auto result = nlohmann::json::object();
    for (const auto& source : sources) {
        auto* menu = Form<RE::BGSMessage>(source.menu);
        auto* quest = Form<RE::TESQuest>(source.quest);
        const auto script = menu && quest ? Controller(source) : RE::BSTSmartPointer<RE::BSScript::Object>{};
        // Why a mission button reads "unavailable", logged only when it changes.
        static std::map<std::string_view, std::string> lastState;
        const auto state = std::format("menu={} quest={} running={} script={} dispatch={}{}", menu != nullptr, quest != nullptr,
                                       quest && (quest->data.flags & 1), script != nullptr, CanDispatch(script),
                                       source.key == "dailyOps" ? " rewardReadyAt=" + FullRewardReadyAt(script).dump() : "");
        if (auto& last = lastState[source.key]; last != state) {
            last = state;
            spdlog::info("missions: {} {}", source.key, state);
        }
        if (!menu || !quest) continue;
        auto choices = nlohmann::json::array();
        int index = 0;
        for (auto* button : menu->buttonList) {
            if (index >= source.choices) break;
            const auto quest = source.key == "expeditions" ? ExpeditionQuest(script, index) : "";
            const auto image = source.key == "dailyOps" ? (index < 4
                ? std::string(index % 2 ? "missions/decryption.dds" : "missions/uplink.dds") : "")
                : (!quest.empty() && index < kExpeditionMissions ? "missions/expedition-" + quest + ".dds" : "");
            choices.push_back({{"id", index++}, {"label", button ? text::GameToUtf8(button->text.QString()) : ""},
                               {"image", image}, {"quest", quest}});
        }
        result[source.key] = {{"ready", CanDispatch(script) && index == source.choices}, {"choices", choices}};
        if (source.key == "dailyOps") result[source.key]["fullRewardReadyAt"] = FullRewardReadyAt(script);
        if (source.key == "raids") {
            result[source.key]["markers"] = RaidMarkers(script);
            result[source.key]["active"] = RaidActive(script);
        }
    }
    return result;
}

bool Available(std::string_view kind, int choice)
{
    for (const auto& source : sources)
        if (source.key == kind && choice >= 0 && choice < source.choices) return CanDispatch(Controller(source));
    return false;
}

bool Launch(std::string_view kind, int choice)
{
    for (const auto& source : sources) {
        if (source.key != kind || choice < 0 || choice >= source.choices) continue;
        const auto script = Controller(source);
        if (!CanDispatch(script)) return false;
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        return static_cast<RE::BSScript::IVirtualMachine*>(vm)->DispatchMethodCall(script->GetHandle(), source.script,
            "SelectFromMap", RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{}, choice);
    }
    return false;
}
}
