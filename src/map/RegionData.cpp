#include "pch.h"
#include "map/RegionData.h"
#include "map/TextEncoding.h"

#include <RE/T/TESRegionData.h>
#include <RE/T/TESRegionPoint.h>

namespace fo76mm {
    namespace {
        // FO4 PDB TESRegionDataMap: localized name at 0x10; AE LoadRegionDataMap still loads at +0x10.
        struct RegionDataMap : RE::TESRegionData {
            RE::BGSLocalizedString name;
        };
        static_assert(sizeof(RegionDataMap) == 0x18);
    }

    std::vector<view::MapRegion> ReadMapRegions(RE::TESWorldSpace* world) {
        std::vector<view::MapRegion> regions;
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!world || !data) return regions;
        for (auto* region : data->GetFormArray<RE::TESRegion>()) {
            // REGN flag 0x40 denotes a border, even when that border also has a map name.
            if (!region || region->worldSpace != world || region->IsDeleted() || (region->GetFormFlags() & 0x40) ||
                !region->dataList || !region->pointLists) continue;
            view::MapRegion result;
            // Both incomplete CommonLib list types have a non-virtual BSSimpleList base at offset zero (FO4 PDB).
            // Use mutable iterators: this CommonLib revision's const begin() omits its return.
            auto* entries = reinterpret_cast<RE::BSSimpleList<RE::TESRegionData*>*>(region->dataList);
            for (auto* entry : *entries) {
                if (entry && !entry->ignore && entry->GetID() == RE::REGION_DATA_ID::kMapID) {
                    result.name = text::GameToUtf8(static_cast<RegionDataMap*>(entry)->name.QString());
                    break;
                }
            }
            if (result.name.empty()) continue;
            for (auto* points : *region->pointLists) {
                if (!points) continue;
                auto* polygon = reinterpret_cast<RE::BSSimpleList<RE::TESRegionPoint*>*>(points);
                view::RegionPolygon outline;
                for (const auto* point : *polygon)
                    if (point) outline.emplace_back(point->point.x, point->point.y);
                if (outline.size() >= 3) result.polygons.push_back(std::move(outline));
            }
            if (!result.polygons.empty()) regions.push_back(std::move(result));
        }
        return regions;
    }
}
