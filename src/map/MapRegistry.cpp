#include "pch.h"
#include "map/MapRegistry.h"
#include "map/GameFiles.h"
#include "map/ImageSize.h"
#include "map/TextEncoding.h"
#include "map/WorldPicker.h"
#include "fusionui/GameStyle.h"

namespace fo76mm {
    namespace {
        bool EqualsCI(std::string_view a, std::string_view b) {
            if (a.size() != b.size()) return false;
            for (std::size_t i = 0; i < a.size(); ++i)
                if (std::tolower(static_cast<unsigned char>(a[i])) !=
                    std::tolower(static_cast<unsigned char>(b[i]))) return false;
            return true;
        }

        RE::TESWorldSpace* FindWorld(std::string_view editorID) {
            auto* data = RE::TESDataHandler::GetSingleton();
            if (!data || editorID.empty()) return nullptr;
            for (auto* world : data->GetFormArray<RE::TESWorldSpace>())
                if (world && !world->editorID.empty() && EqualsCI(world->editorID.c_str(), editorID)) return world;
            return nullptr;
        }

        std::optional<MapPackLoader::WorldImage> WorldImageOf(RE::TESWorldSpace* world) {
            if (!world) return std::nullopt;
            const char* icon = static_cast<RE::TESTexture*>(world)->textureName.c_str();
            const auto path = MapPackLoader::GameTexturePath(icon ? icon : "");
            if (path.empty()) return std::nullopt;
            int w = 0, h = 0;
            if (const auto found = gamefiles::Read(path, 128); !imgsize::ReadDdsHeader(found, w, h)) {
                const auto archived = gamefiles::ReadArchived(path, 128);
                if (!imgsize::ReadDdsHeader(archived, w, h)) {
                    spdlog::warn("MapRegistry: {} map image {} is missing or not a DDS (read {} bytes, {} from the archives)",
                                 world->editorID.c_str(), path, found.size(), archived.size());
                    return std::nullopt;
                }
            }
            return MapPackLoader::WorldImage{std::string(MapPackLoader::kGameFilePrefix) + path, w, h};
        }

        // fusionui::gamestyle of the plugin defining `world`; empty for Fallout 4.
        std::string_view GameOf(RE::TESWorldSpace* world) {
            const auto* file = world->GetFile(0);
            if (!file) return {};
            std::vector<std::string_view> masters;
            for (std::uint32_t i = 0; i < file->masterCount && file->masterPtrs; ++i)
                if (const auto* master = file->masterPtrs[i]) masters.push_back(master->GetFilename());
            return fusionui::gamestyle::WorldStyleOf(file->GetFilename(), masters);
        }

        // Every worldspace with its own WRLD map (ICON + MNAM bounds) gets a map out of the box, and one
        // without (Skyrim, Starfield) a map the terrain renderer draws on its object bounds; worlds that
        // borrow their parent's map resolve through ForWorldspace instead.
        std::optional<MapPack> PackFromWorld(RE::TESWorldSpace* world) {
            if (!world || world->editorID.empty() ||
                world->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kMap)) return std::nullopt;
            const auto& bounds = world->worldMapData;
            const bool mnam = bounds.seCellX >= bounds.nwCellX && bounds.nwCellY >= bounds.seCellY;
            const auto image = mnam ? WorldImageOf(world) : std::nullopt;
            MapPack pack;
            pack.worldspace = world->editorID.c_str();
            pack.id = "wrld-";
            for (const char c : pack.worldspace)
                pack.id += std::isalnum(static_cast<unsigned char>(c)) ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : '-';
            // FO4's worlds keep the MapIds their old map.json packs had: custom and colorized images and saved views use them.
            for (const auto& [editorID, id] : {std::pair<std::string_view, std::string_view>{"Commonwealth", "commonwealth"},
                     {"DLC03FarHarbor", "farharbor"}, {"NukaWorld", "nukaworld"}})
                if (EqualsCI(pack.worldspace, editorID)) pack.id = id;
            const char* name = world->GetFullName();
            pack.title = name && *name ? text::GameToUtf8(name) : pack.worldspace;
            for (auto& c : pack.title) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (!image) {
                const auto &min = world->minimumCoords, &max = world->maximumCoords;
                if (!MapPackLoader::FrameDrawnPack(pack, min.x, min.y, max.x, max.y)) return std::nullopt;
                return pack;
            }
            pack.imageRel = image->imageRel;
            pack.mapW = image->width;
            pack.mapH = image->height;
            pack.calMode = MapPack::CalMode::Mnam;
            // A map made for FO4's Pip-Boy sits where the Pip-Boy draws it; a converted world's map spans its texture.
            if (const auto game = GameOf(world); game.empty() || game == "london") {
                pack.calMode = MapPack::CalMode::Frame;
                pack.affine = maptf::AffineFromPipboy(bounds.nwCellX, bounds.nwCellY, bounds.seCellX, bounds.seCellY, pack.mapW, pack.mapH,
                    maptf::PipboyGuttersFor(static_cast<RE::TESTexture*>(world)->textureName.c_str()));
            }
            return pack;
        }
    }

    std::vector<RE::TESWorldSpace*> MapWorldspaces(RE::TESWorldSpace* root) {
        std::vector<RE::TESWorldSpace*> worlds;
        if (!root) return worlds;
        worlds.push_back(root);

        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) return worlds;
        for (auto* world : data->GetFormArray<RE::TESWorldSpace>()) {
            if (!world || world == root) continue;
            for (auto* parent = world->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kMap);
                 parent;
                 parent = parent->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kMap)) {
                if (parent == root) {
                    worlds.push_back(world);
                    break;
                }
            }
        }
        return worlds;
    }

    MapRegistry& MapRegistry::Get() { static MapRegistry r; return r; }

    void MapRegistry::Init(const std::filesystem::path& mapsRoot, const std::string& viewRelMaps) {
        packs_ = MapPackLoader::LoadAll(mapsRoot, viewRelMaps,
                                        [](const std::string& m) { spdlog::info("{}", m); },
                                        [](const std::string& worldspace) { return WorldImageOf(FindWorld(worldspace)); });
        const auto fromFiles = packs_.size();
        if (auto* data = RE::TESDataHandler::GetSingleton()) {
            for (auto* world : data->GetFormArray<RE::TESWorldSpace>()) {
                if (!world || DirectForWorldspace(world)) continue;
                if (auto pack = PackFromWorld(world)) {
                    spdlog::info("MapRegistry: worldspace map '{}' -> {} {}x{}", pack->worldspace, pack->imageRel,
                                 pack->mapW, pack->mapH);
                    packs_.push_back(std::move(*pack));
                }
            }
        }
        spdlog::info("MapRegistry: {} pack(s) from map.json, {} from worldspace records", fromFiles,
                     packs_.size() - fromFiles);
    }

    const MapPack* MapRegistry::DirectForWorldspace(RE::TESWorldSpace* ws) const {
        if (!ws) return nullptr;
        const std::string eid = ws->editorID.empty() ? "" : ws->editorID.c_str();
        for (const auto& p : packs_)
            if (EqualsCI(eid, p.worldspace)) return &p;
        return nullptr;
    }

    const MapPack* MapRegistry::ForWorldspace(RE::TESWorldSpace* ws) const {
        for (auto* world = ws; world;
             world = world->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kMap)) {
            if (const auto* pack = DirectForWorldspace(world)) return pack;
        }
        return nullptr;
    }

    RE::TESWorldSpace* MapRegistry::MapRoot(RE::TESWorldSpace* ws) const {
        for (auto* world = ws; world;
             world = world->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kMap)) {
            if (DirectForWorldspace(world)) return world;
        }
        return nullptr;
    }

    RE::TESWorldSpace* MapRegistry::WorldForPack(const MapPack* pack) const {
        return pack ? FindWorld(pack->worldspace) : nullptr;
    }

    // Runs at the first map open, not at data load, so the persistent cells are guaranteed populated.
    void MapRegistry::ScanWorldsOnce() const {
        if (!markerCounts_.empty()) return;
        markerCounts_.reserve(packs_.size());
        int drawnWorlds = 0;
        for (const auto& pack : packs_) {
            const bool drawn = pack.imageRel.starts_with(MapPackLoader::kDrawnPrefix);
            drawnWorlds += drawn;
            auto* lodWorld = drawn ? WorldForPack(&pack) : nullptr;
            while (lodWorld && lodWorld->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kLOD))
                lodWorld = lodWorld->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kLOD);
            terrainLod_.push_back(lodWorld && !lodWorld->editorID.empty() && gamefiles::HasTerrainLod(lodWorld->editorID.c_str()));
            int markers = 0;
            for (auto* world : MapWorldspaces(WorldForPack(&pack))) {
                if (!world->persistentCell) continue;
                for (const auto& ref : world->persistentCell->references) {
                    auto* marker = ref ? ref->GetMapMarkerData() : nullptr;
                    const char* name = marker ? marker->GetFullName() : nullptr;
                    if (name && *name) ++markers;
                }
            }
            markerCounts_.push_back(markers);
        }
        spdlog::info("MapRegistry: {} of {} drawn world(s) have terrain LOD and may list", std::ranges::count(terrainLod_, true),
                     drawnWorlds);
    }

    std::vector<const MapPack*> MapRegistry::AvailableMaps() const {
        ScanWorldsOnce();
        const auto* current = Current();
        std::vector<const MapPack*> result;
        std::vector<world_picker::Candidate> candidates;
        for (const auto& pack : packs_) {
            auto* world = WorldForPack(&pack);
            if (!world || DirectForWorldspace(world) != &pack) continue;
            const auto& bounds = world->worldMapData;
            if (pack.calMode == MapPack::CalMode::Mnam &&
                (bounds.seCellX < bounds.nwCellX || bounds.nwCellY < bounds.seCellY)) continue;
            const auto index = static_cast<std::size_t>(&pack - packs_.data());
            result.push_back(&pack);
            candidates.push_back(world_picker::ForPack(pack, markerCounts_[index], &pack == current, terrainLod_[index]));
        }
        std::vector<const MapPack*> listed;
        for (const auto index : world_picker::Listed(candidates)) listed.push_back(result[index]);
        return listed;
    }

    bool MapRegistry::PlayerMapPosition(RE::TESWorldSpace*& world, RE::NiPoint3& position) const {
        world = nullptr;
        position = {};
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        if (!cell) return false;
        if (cell->IsExterior()) {
            world = cell->worldSpace;
            position = player->data.location;
            return world != nullptr;
        }
        auto* cached = player->cachedWorldspace;
        const auto* cachedPack = ForWorldspace(cached);
        const auto useExterior = [&](RE::TESObjectREFR* anchor) {
            // Persistent exterior refs keep their owning cell even while their attached cell is absent.
            auto* anchorCell = anchor ? anchor->GetSaveParentCell() : nullptr;
            if (!anchorCell || !anchorCell->IsExterior()) return false;
            const auto* anchorPack = ForWorldspace(anchorCell->worldSpace);
            if (!anchorPack) return false;
            const bool sameMap = cachedPack == anchorPack;
            world = sameMap ? cached : anchorCell->worldSpace;
            position = sameMap ? player->exteriorPosition : anchor->data.location;
            return true;
        };
        for (auto* location = player->GetCurrentLocation(); location; location = location->parentLoc) {
            const auto marker = location->worldLocMarker.get();
            if (useExterior(marker.get())) return true;
        }
        // Converted interiors can omit location markers and retain another region's cached world.
        cell->ForEachReference([&](RE::TESObjectREFR* reference) {
            const auto* base = reference->GetObjectReference();
            if (!base || base->GetFormType() != RE::ENUM_FORM_ID::kDOOR || !reference->extraList)
                return RE::BSContainer::ForEachResult::kContinue;
            const auto* teleport = reference->extraList->GetByType<RE::ExtraTeleport>();
            const auto door = teleport && teleport->teleportData ? teleport->teleportData->linkedDoor.get() : nullptr;
            return useExterior(door.get()) ? RE::BSContainer::ForEachResult::kStop :
                RE::BSContainer::ForEachResult::kContinue;
        });
        if (world) return true;
        if (!cachedPack) return false;
        world = cached;
        position = player->exteriorPosition;
        return true;
    }

    const std::vector<RE::ObjectRefHandle>& MapRegistry::MarkerRefs(RE::TESWorldSpace* world) {
        static const std::vector<RE::ObjectRefHandle> none;
        if (!world || !world->persistentCell) return none;
        auto& markers = markerRefs_[world->GetFormID()];
        // An empty list is read again: the cell may not be filled yet.
        if (markers.empty())
            for (const auto& ref : world->persistentCell->references)
                if (ref && ref->GetMapMarkerData()) markers.push_back(ref->GetHandle());
        return markers;
    }

    const std::vector<std::pair<RE::BGSLocation*, std::uint32_t>>& MapRegistry::Clearable() {
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data || !clearable_.empty()) return clearable_;
        for (auto* keyword : data->GetFormArray<RE::BGSKeyword>()) {
            if (!keyword || !(keyword->formEditorID == "LocTypeClearable")) continue;
            for (auto* location : data->GetFormArray<RE::BGSLocation>()) {
                if (!location || !location->HasKeyword(keyword)) continue;
                if (const auto marker = location->worldLocMarker.get()) clearable_.emplace_back(location, marker->GetFormID());
            }
            break;
        }
        return clearable_;
    }

    const MapPack* MapRegistry::Current() const {
        RE::TESWorldSpace* world = nullptr;
        RE::NiPoint3 position;
        return PlayerMapPosition(world, position) ? ForWorldspace(world) : nullptr;
    }
}
