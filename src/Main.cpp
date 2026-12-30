#include "pch.h"

#include "Config.h"
#include "Logger.h"
#include "Paths.h"
#include "fusionui/FusionUI.h"
#include "fusionui/Paths.h"
#include "fusionframework/Require.h"
#include "fusionframework/Translations.h"
#include "map/DiscoveryTracker.h"
#include "map/DynamicMarkers.h"
#include "map/InstantTravel.h"
#include "map/LiveMap.h"
#include "map/MapBridge.h"
#include "map/MapHotkey.h"
#include "map/MapRegistry.h"
#include "map/RouteLink.h"
#include "map/TalesLink.h"
#include "map/Waypoint.h"
#include "map/MapPins.h"
#include "map/TrailRecorder.h"
#include "map/TerrainRuntime.h"
#include "map/RealisticMap.h"
#include "map/PipboyMap.h"
#include "map/RealtimePipboy.h"
#include "ui/UiText.h"

static_assert(COMMONLIB_RUNTIMECOUNT == 3);
extern "C" F4SE::PluginVersionData F4SEPlugin_Version;

namespace {

bool begin_nuke_target_selection(std::monostate, float radius)
{
    return fo76mm::MapBridge::Get().BeginNukeTargetSelection(radius);
}

std::uint32_t get_nuke_target_selection_state(std::monostate)
{
    return fo76mm::MapBridge::Get().NukeTargetSelectionState();
}

float get_nuke_target_world_x(std::monostate)
{
    return fo76mm::MapBridge::Get().NukeTargetWorldX();
}

float get_nuke_target_world_y(std::monostate)
{
    return fo76mm::MapBridge::Get().NukeTargetWorldY();
}

void reset_nuke_target_selection(std::monostate)
{
    fo76mm::MapBridge::Get().ResetNukeTargetSelection();
}

std::uint32_t activate_nuke_layer(std::monostate, RE::TESObjectREFR* center, float radius)
{
    return fo76mm::MapBridge::Get().ActivateNukeLayer(center, radius);
}

bool register_papyrus(RE::BSScript::IVirtualMachine* vm)
{
    if (!vm) return false;
    vm->BindNativeMethod("FusionMap", "BeginNukeTargetSelection", begin_nuke_target_selection, false, false);
    vm->BindNativeMethod("FusionMap", "GetNukeTargetSelectionState", get_nuke_target_selection_state, false, false);
    vm->BindNativeMethod("FusionMap", "GetNukeTargetWorldX", get_nuke_target_world_x, false, false);
    vm->BindNativeMethod("FusionMap", "GetNukeTargetWorldY", get_nuke_target_world_y, false, false);
    vm->BindNativeMethod("FusionMap", "GetNukeTargetWorldID",
        +[](std::monostate) { return fo76mm::MapBridge::Get().NukeTargetWorldID(); }, false, false);
    vm->BindNativeMethod("FusionMap", "ResetNukeTargetSelection", reset_nuke_target_selection, false, false);
    vm->BindNativeMethod("FusionMap", "ActivateNukeLayer", activate_nuke_layer, false, false);
    vm->BindNativeMethod("FusionMap", "SetNukeMapData",
        +[](std::monostate, RE::TESWorldSpace* world, RE::BSFixedString json) {
            return fo76mm::MapBridge::Get().SetNukeMapData(world, json.c_str());
        }, false, false);
    vm->BindNativeMethod("FusionMap", "SetEventMapData",
        +[](std::monostate, RE::TESQuest* quest, RE::BSFixedString json) {
            return fo76mm::MapBridge::Get().SetEventMapData(quest, json.c_str());
        }, false, false);
    return true;
}

void cosave_save(const F4SE::SerializationInterface* intfc)
{
    fo76mm::DiscoveryTracker::WriteCoSave(intfc);
    fo76mm::Waypoint::Get().WriteCoSave(intfc);
    fo76mm::MapPins::Get().WriteCoSave(intfc);
    fo76mm::TrailRecorder::Get().WriteCoSave(intfc);
    fo76mm::dynmarkers::WriteCoSave(intfc);
}

void cosave_load(const F4SE::SerializationInterface* intfc)
{
    std::uint32_t type = 0, ver = 0, len = 0;
    while (intfc->GetNextRecordInfo(type, ver, len)) {
        if (fo76mm::DiscoveryTracker::LoadRecord(intfc, type, ver, len)) continue;
        if (fo76mm::Waypoint::Get().LoadRecord(intfc, type, ver, len)) continue;
        if (fo76mm::MapPins::Get().LoadRecord(intfc, type, ver, len)) continue;
        if (fo76mm::TrailRecorder::Get().LoadRecord(intfc, type, ver, len)) continue;
        if (fo76mm::dynmarkers::LoadRecord(intfc, type, ver, len)) continue;
        spdlog::warn("co-save: unhandled record {:08X}", type);
    }
}

void cosave_revert(const F4SE::SerializationInterface*)
{
    fo76mm::DiscoveryTracker::Clear();
    fo76mm::Waypoint::Get().Clear();
    fo76mm::MapPins::Get().Clear();
    fo76mm::TrailRecorder::Get().Clear();
    fo76mm::dynmarkers::ClearAll();
    fo76mm::routes::Store().Clear();
    fo76mm::MapBridge::Get().ClearSession();
}

// F4SE keeps one all-senders listener per plugin and silently drops later ones, so every
// plugin-to-plugin channel goes through this single listener.
void on_plugin_message(F4SE::MessagingInterface::Message* msg)
{
    fo76mm::dynmarkers::OnPluginMessage(msg);
    fo76mm::tales::OnPluginMessage(msg);
    fo76mm::routes::OnPluginMessage(msg);
    if (msg && msg->type == fusionui::kOpenWindowMessage) {
        auto& map = fo76mm::MapBridge::Get();
        if (!map.IsOpen()) map.Toggle();
    }
}

void on_message(F4SE::MessagingInterface::Message* msg)
{
    if (!msg) return;
    if (msg->type == F4SE::MessagingInterface::kPostLoad) {
        // F4SE's null sender covers only plugins already discovered; OG loads them incrementally.
        if (!F4SE::GetMessagingInterface()->RegisterListener(on_plugin_message, std::string_view{}))
            spdlog::error("plugin message listener failed; dynamic markers, routes and the Tales link are unavailable");
    }
    if (msg->type == F4SE::MessagingInterface::kPreLoadGame) {
        // FusionUI closes the map here without telling MapBridge; the save must not load into map mode.
        fo76mm::live::Leave();
        fo76mm::TrailRecorder::Get().SetReady(false);
        fo76mm::realtime_pipboy::Reset();
    }
    if (msg->type == F4SE::MessagingInterface::kPostLoadGame || msg->type == F4SE::MessagingInterface::kNewGame)
        fo76mm::TrailRecorder::Get().SetReady(true);
    if (msg->type == F4SE::MessagingInterface::kGameDataReady) {
        fusionframework::translations::Load("FusionMap");
        std::vector<std::filesystem::path> terrainPlugins;
        if (auto* data = RE::TESDataHandler::GetSingleton())
            for (const auto* file : data->files)
                if (file && file->IsActive()) terrainPlugins.push_back(fo76mm::paths::game_root_dir() / "Data" / file->GetFilename());
        spdlog::info("map terrain: automatic generation from {} active plugins", terrainPlugins.size());
        fo76mm::realistic::Configure(terrainPlugins, fo76mm::paths::game_root_dir() / "Data",
            fo76mm::paths::data_dir() / "realistic-cache", fusionui::PluginAssetDir() / "fsm_world_render.dll");
        fo76mm::topo::ConfigureRuntime(std::move(terrainPlugins));
        // Every pack must be registered before the hotkey can open the map.
        const auto mapsRoot = fusionui::PluginAssetDir() / "maps";
        fo76mm::MapRegistry::Get().Init(mapsRoot, "maps");
        fo76mm::MapPins::RegisterCompass();
        fo76mm::MapHotkey::Register();
        fo76mm::MapBridge::Get().Install();
        fo76mm::live::Install();
        fo76mm::instant_travel::Install();
        const auto& cfg = fo76mm::Config();
        if (cfg.pipboyMap) fo76mm::pipboy::Install();
        if (fusionui::Available()) fo76mm::realtime_pipboy::Install();
        fo76mm::DiscoveryTracker::Get().Configure(cfg.sightRadius, cfg.discoverRadius);
        fo76mm::DiscoveryTracker::Get().StartSweep();
        fo76mm::TrailRecorder::Get().Start();
    }
}

} // namespace

// Pre-NG F4SE on 1.10.163 sees the plugin only through this classic Query export; NG/AE F4SE read
// PluginVersionData (F4SEPlugin_Version) and ignore it.
F4SE_EXPORT bool F4SEAPI F4SEPlugin_Query(const F4SE::QueryInterface* a_f4se, F4SE::PluginInfo* a_info)
{
    if (!a_f4se || !a_info) return false;
    if (a_f4se->RuntimeVersion() != F4SE::RUNTIME_1_10_163) return false;
    a_info->infoVersion = F4SE::PluginInfo::kVersion;
    a_info->name = "FusionMap";
    a_info->version = F4SEPlugin_Version.pluginVersion;
    return true;
}

F4SE_PLUGIN_LOAD(const F4SE::LoadInterface* a_f4se)
{
    F4SE::InitInfo info{};
    info.log = false;
    F4SE::Init(a_f4se, info);
    fo76mm::logger::init();
    spdlog::info("FusionMap loaded");
    if (!fusionframework::require::Check("Fusion Map", {fusionframework::require::kFramework}).empty())
        return true;
    fo76mm::i18n::textSource = [](std::string_view english) { return fusionframework::translations::Text(english); };

    if (auto* serial = F4SE::GetSerializationInterface()) {
        serial->SetUniqueID(fo76mm::DiscoveryTracker::kUniqueID);
        serial->SetSaveCallback(cosave_save);
        serial->SetLoadCallback(cosave_load);
        serial->SetRevertCallback(cosave_revert);
    } else {
        spdlog::error("no SerializationInterface; discovery/waypoint will not persist");
    }
    if (auto* msg = F4SE::GetMessagingInterface()) {
        if (!msg->RegisterListener(on_message)) spdlog::error("RegisterListener failed");
    } else {
        spdlog::error("no MessagingInterface");
    }
    if (auto* papyrus = F4SE::GetPapyrusInterface()) {
        if (!papyrus->Register(register_papyrus)) spdlog::error("Papyrus registration failed");
    } else {
        spdlog::error("no PapyrusInterface; nuke targeting disabled");
    }
    return true;
}
