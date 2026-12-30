#include "pch.h"
#include "map/MapBridge.h"
#include "ui/UiText.h"
#include "map/MapRegistry.h"
#include "fusionframework/contracts/FusionWorld.h"
#include "map/Country.h"
#include "map/RegionData.h"
#include "map/MapHotkey.h"
#include "map/MapCellPolicy.h"
#include "map/SurvivalTravelPolicy.h"
#include "map/DiscoveryTracker.h"
#include "map/DynamicMarkers.h"
#include "map/EnemyLevels.h"
#include "map/MarkerColorFiles.h"
#include "map/MapMarkerPresentation.h"
#include "map/MapTransform.h"
#include "map/MapOverlayData.h"
#include "map/NearbyActorPolicy.h"
#include "fusionframework/Api.h"
#include "fusionframework/contracts/B21Teams.h"
#include "map/MapPins.h"
#include "map/TrailRecorder.h"
#include "map/EventMapData.h"
#include "map/MapPreferences.h"
#include "map/CharacterInfo.h"
#include "map/UiSettingsFile.h"
#include "map/MapViewState.h"
#include "map/QuestMarkerPresentation.h"
#include "map/QuestArt.h"
#include "map/QuestTargetIndex.h"
#include "map/TextEncoding.h"
#include "map/TravelEstimator.h"
#include "map/TravelPayment.h"
#include "map/MissionMenu.h"
#include "map/PhotoGallery.h"
#include "map/ChallengeMenu.h"
#include "map/Waypoint.h"
#include "map/MapModel.h"
#include "map/InteriorFloors.h"
#include "map/InteriorMap.h"
#include "map/InstantTravel.h"
#include "map/LiveMap.h"
#include "map/RealtimePipboy.h"
#include "map/RealtimePipboyPolicy.h"
#include "map/RealisticMap.h"
#include "map/TerrainRuntime.h"
#include "GameIDs.h"
#include "ui/CountryTiles.h"
#include "ui/MapClient.h"
#include "ui/Views.h"
#include "fusionui/FusionUI.h"
#include "fusionui/Common.h"
#include "fusionui/Paths.h"
#include "fusionui/Tasks.h"
#include "fusionui/fo4/MenuRefs.h"
#include "fusionhud/ViewYaw.h"
#include "Config.h"
#include "Paths.h"

#include <nlohmann/json.hpp>
#include <RE/H/HUDMenuUtils.h>
#include <RE/B/BGSRefAlias.h>
#include <charconv>
#include <cmath>
#include <format>
#include <numbers>
#include <set>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace RE::BSScript { IStackCallbackFunctor::~IStackCallbackFunctor() = default; }

namespace fo76mm {
    namespace cfg = ui_settings::cfg;
    namespace menurefs = fusionui::fo4::menurefs;

    namespace {
        struct CompassHeap {};
        using CompassMarkers = RE::BSTObjectArena<RE::HUDMarkerData, CompassHeap, 48>;
        static_assert(sizeof(CompassMarkers) == 0x38);

        std::vector<RE::ObjectRefHandle> CompassActors() {
            std::vector<RE::ObjectRefHandle> actors;
            static REL::Relocation<std::byte**> singleton{ids::HUDDataModelSingleton};
            auto* model = *singleton;
            if (!model) return actors;
            // OG and AE share the retail HUDDataModel layout; only read the heap arena under its native lock.
            const RE::BSAutoLock lock{*reinterpret_cast<RE::BSSpinLock*>(model + 0x1398)};
            const auto& markers = *reinterpret_cast<const CompassMarkers*>(model + 0x1340);
            for (const auto& marker : markers) {
                const auto type = marker.markerIconType;
                if (type != RE::MarkerIconTypes::kEnemy && type != RE::MarkerIconTypes::kEnemyTargeted &&
                    type != RE::MarkerIconTypes::kDogmeat && type != RE::MarkerIconTypes::kTeammate &&
                    type != RE::MarkerIconTypes::kRecon) continue;
                if (marker.marketTarget && std::find(actors.begin(), actors.end(), marker.marketTarget) == actors.end())
                    actors.push_back(marker.marketTarget);
            }
            return actors;
        }

        // The container menu's own test of what it lists, so non-playable skins and hidden items are not loot; it skips caps.
        bool HasLoot(RE::Actor& actor) {
            using IsValidItem = bool (*)(const RE::BGSInventoryItem&, std::uint32_t);
            static REL::Relocation<IsValidItem> isValid{ids::InventoryIsValidItem};
            auto* inventory = actor.inventoryList;
            if (!inventory) return false;
            RE::BSAutoReadLock guard{inventory->rwLock};
            for (const auto& item : inventory->data) {
                if (!item.object) continue;
                std::uint32_t index = 0;
                for (const auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index)
                    if (stack->count > 0 && (item.object->GetFormID() == 0xF || isValid(item, index))) return true;
            }
            return false;
        }
        // Indexed by FO4 MARKER_TYPE value (RE/M/MARKER_TYPE.h), 0x00..0x5A.
        constexpr const char* kSym[] = {
            "Cave", "City", "DiamondCity", "Encampment", "Industrial", "GovtBuilding", "Metro", "MilitaryBase",        // 00-07
            "Landmark", "Office", "RuinsTown", "RuinsUrban", "Sanctuary", "Settlement", "Sewer", "Vault",              // 08-0F
            "Airfield", "BunkerHill", "Camper", "Car", "Church", "CountryClub", "CustomHouse", "DriveIn",              // 10-17
            "ElevatedHighway", "FaneuilHall", "Farm", "FillingStation", "Forest", "GoodNeighbor", "Graveyard", "Hospital", // 18-1F
            "IndustrialDome", "IndustrialStacks", "Institute", "IrishPride", "Junkyard", "Observatory", "Pier", "PondOrLake", // 20-27
            "Quarry", "RadioactiveArea", "RadioTower", "Salem", "School", "Shipwreck", "Submarine", "SwanPond",        // 28-2F
            "SynthHead",                                                                                                 // 30
            "Town", "BOS", "Brownstone", "Bunker", "Castle", "Skyscraper", "Libertalia",                               // 31-37
            "Lowrise", "Minutemen", "PoliceStation", "Prydwen", "RailroadFaction", "Railroad", "Satellite", "Sentinel", // 38-3F
            "USSConstitution", "Mechanist", "RaiderSettlement", "VassalSettlement", "PotentialVassalSettlement", "BottlingPlant", "Galactic", "Hub", // 40-47
            "KiddieKingdom", "Monorail", "Rides", "Safari", "WildWest", "POI", "Disciples", "Operators",               // 48-4F
            "Pack", "Door", "POI", "Quest", "QuestDoor", "QuestMultiple", "PlayerSet", "PlayerLocation",               // 50-57
            "PowerArmor", "Dogmeat", "Teammate",                                                                        // 58-5A
        };
        std::string TypeToSym(std::uint32_t type) {
            constexpr std::uint32_t n = sizeof(kSym) / sizeof(kSym[0]);
            return std::string("fo4_") + (type < n ? kSym[type] : "POI");
        }

        std::uint8_t MarkerFlags(RE::MapMarkerData* md) {
            return md->flags.underlying();
        }
        std::uint8_t MarkerOrigFlags(RE::MapMarkerData* md) {
            return md->originalFlags.underlying();
        }
        std::uint16_t MarkerType(RE::MapMarkerData* md) {
            return md->type.underlying();
        }
        RE::BGSKeyword* Keyword(std::uint32_t formID) {
            auto* data = RE::TESDataHandler::GetSingleton();
            return data ? data->LookupForm<RE::BGSKeyword>(formID, "Fallout4.esm") : nullptr;
        }

        // Converted data links a map marker and its interior arrival point with MapLinkedTravelMarkerKeyword; the
        // map offers both destinations.
        RE::TESObjectREFR* InteriorTravelPoint(RE::TESObjectREFR* marker) {
            auto* data = RE::TESDataHandler::GetSingleton();
            static const std::array<RE::BGSKeyword*, 2> linkedTravel{
                data ? data->LookupForm<RE::BGSKeyword>(0x632375, "SeventySix.esm") : nullptr,
                data ? data->LookupForm<RE::BGSKeyword>(0xA95, "B21_Vehicles.esp") : nullptr};
            for (auto* keyword : linkedTravel) {
                auto* point = marker && keyword ? marker->GetLinkedRef(keyword) : nullptr;
                auto* cell = point ? point->GetParentCell() : nullptr;
                if (cell && cell->IsInterior() && !point->IsDisabled()) return point;
            }
            return nullptr;
        }

        std::string InteriorTravelName(RE::TESObjectREFR* point) {
            auto* cell = point->GetParentCell();
            std::string_view name = RE::TESFullName::GetFullName(*cell);
            if (name.empty()) {
                if (auto* location = cell->GetLocation()) name = RE::TESFullName::GetFullName(*location);
            }
            return name.empty() ? i18n::Text("Interior") : text::GameToUtf8(std::string{name}.c_str());
        }

        bool HasKeyword(RE::TESObjectREFR* ref, RE::BGSKeyword* keyword) {
            if (!ref || !keyword) return false;
            if (ref->HasKeyword(keyword)) return true;
            auto* base = ref->GetObjectReference();
            auto* keywordForm = base ? base->As<RE::BGSKeywordForm>() : nullptr;
            return keywordForm && keywordForm->HasKeyword(keyword);
        }

        std::string MarkerSym(RE::TESObjectREFR* ref, RE::MapMarkerData* md) {
            if (!ref || !md) return "fo4_POI";
            const auto* file = ref->GetFile(0);
            if (file && ref->GetLocalFormID() == 0xFFF028 &&
                (_stricmp(file->filename, "B21_TalesFromAppalachia.esm") == 0 ||
                 _stricmp(file->filename, "B21_TalesFromAppalachia.esp") == 0)) {
                return "b21_Camp";
            }
            if (MarkerType(md) == 0x0D) {
                static auto* mapMarkerRefType = Keyword(0x02271F);   // MapMarkerRefType
                static auto* raiderWorkshop = Keyword(0x249FD7);     // WorkshopType02
                static auto* vassalWorkshop = Keyword(0x249FDA);     // WorkshopType02Vassal
                static auto* potentialVassal = Keyword(0x249FD9);    // WorkshopType02VassalPotential
                auto* workshop = ref->GetLinkedRef(mapMarkerRefType);
                if (HasKeyword(workshop, vassalWorkshop)) return "fo4_VassalSettlement";
                if (HasKeyword(workshop, potentialVassal)) return "fo4_PotentialVassalSettlement";
                if (HasKeyword(workshop, raiderWorkshop)) return "fo4_RaiderSettlement";
            }
            return TypeToSym(MarkerType(md));
        }

        std::uint32_t HandleValue(RE::ObjectRefHandle handle) {
            return handle.get_handle();
        }

        bool travelFromAllInteriors = false;
        // Skips Survival's list of allowed destinations.
        bool survivalFastTravel = false;

        // Only the cell greys the map out. Everything else that can change while the map is open (hostiles near, a
        // script block, weight) is asked of the engine on the click, so the player reads its reason.
        bool FastTravelAllowedNow() {
            const auto* pc = RE::PlayerCharacter::GetSingleton();
            const auto* cell = pc ? pc->GetParentCell() : nullptr;
            return cell && (map_cell::AllowsFastTravel(cell->cellFlags.underlying()) || (travelFromAllInteriors && cell->IsInterior()));
        }

        // The engine's own refusal text, e.g. "You are carrying too much to fast travel."; empty when travel may start.
        std::string EngineFastTravelRefusal(RE::PlayerCharacter* pc) {
            RE::BSString failure;
            using CanFastTravel = bool (*)(RE::PlayerCharacter*, std::uint32_t, RE::BSString*);
            static REL::Relocation<CanFastTravel> canFastTravel{ids::PlayerCanFastTravel};
            // No marker id: the only marker-specific check is the vertibird's exterior rule.
            if (canFastTravel(pc, 0xFFFFFFFF, &failure)) return {};
            // The cell test is CanFastTravel's last for marker id -1, so its message means every other check passed.
            if (const auto* cell = pc->GetParentCell(); travelFromAllInteriors && cell && cell->IsInterior() && failure.c_str()) {
                const auto* cellRefusal = RE::GameSettingCollection::GetSingleton()->GetSetting("sNoFastTravelCell");
                if (cellRefusal && cellRefusal->GetString() == failure.c_str()) return {};
            }
            const std::string text = failure.c_str() ? text::GameToUtf8(failure.c_str()) : std::string{};
            return text.empty() ? i18n::Text("Fast travel is unavailable here.") : text;
        }

        // A vertibird flies the player there itself, so paid travel charges nothing for it.
        // shortcut: any mount counts (Fallout 4's only one is the vertibird, as its CanFastTravel assumes); check the mount if a mod adds others.
        bool OnVertibird() {
            auto* pc = RE::PlayerCharacter::GetSingleton();
            return pc && pc->GetMountHandle().get();
        }

        // Flyable Personal Vertibird lets its vertibird fly only while the Pip-Boy is open (its OnMenuOpenCloseEvent), so
        // the engine teleported a rider who travelled from this map. Do what that handler does around the trip.
        void PrepareFlyablePersonalVertibird(RE::PlayerCharacter* pc) {
            constexpr const char* kScript = "FPVertibird:FPVertibirdscript";
            const auto mount = pc->GetMountHandle().get();
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            if (!mount || !vm) return;
            const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(RE::BSScript::GetVMTypeID<RE::Actor>(), mount.get());
            RE::BSTSmartPointer<RE::BSScript::Object> object;
            if (!vm->FindBoundObject(handle, kScript, false, object, false)) return;
            // Now, not through Papyrus: the engine reads it on the next frame.
            static REL::Relocation<void (*)(RE::BSScript::IVirtualMachine*, std::uint32_t, RE::Actor*, bool, bool, bool)> setAllowFlying{
                ids::ActorSetAllowFlying};
            setAllowFlying(vm, 0, mount.get(), true, false, true);
            // Its Pip-Boy close then finishes the trip as after a Pip-Boy fast travel.
            for (const bool opening : {true, false}) {
                static_cast<RE::BSScript::IVirtualMachine*>(vm)->DispatchMethodCall(handle, kScript, "OnMenuOpenCloseEvent",
                    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{}, RE::BSFixedString("PipboyMenu"), opening);
            }
            spdlog::info("Travel: Flyable Personal Vertibird {:08X} allowed to fly", mount->GetFormID());
        }

        std::string GameSettingRefusal(const char* name) {
            auto* setting = RE::GameSettingCollection::GetSingleton()->GetSetting(name);
            const std::string text = setting && setting->GetString().data() ? text::GameToUtf8(setting->GetString().data()) : std::string{};
            return text.empty() ? i18n::Text("Fast travel is unavailable here.") : text;
        }

        template <class T>
        T* DefaultObjectForm(RE::TESFormID id) {
            auto* object = RE::TESForm::GetFormByID<RE::BGSDefaultObject>(id);
            return object ? object->GetForm<T>() : nullptr;
        }

        // CanFastTravel checks a vertibird only for a Pip-Boy marker id, which this map has none of: the engine flies
        // to a destination in the vertibird's worldspace and teleports to any other, so refuse those as the Pip-Boy does.
        std::string VertibirdRefusal(RE::PlayerCharacter* pc, RE::TESObjectREFR& destination) {
            // The engine dereferences the handle it is passed.
            static REL::Relocation<bool (*)(RE::PlayerCharacter*, const RE::ObjectRefHandle*)> canFly{ids::PlayerCanTravelByFlyingMount};
            if (!OnVertibird()) return {};
            const auto handle = destination.GetHandle();
            if (canFly(pc, &handle)) return {};
            return GameSettingRefusal("sNoFastTravelVertibirdExterior");
        }

        // The stock map also asks nsPipboyMenu::CheckHardcoreFastTravel per marker, which CanFastTravel leaves out:
        // Survival's travel list, which Safe Travels and similar mods fill to allow destinations.
        bool SurvivalAllows(RE::PlayerCharacter* pc, const RE::TESObjectREFR* marker) {
            if (survivalFastTravel || pc->GetDifficultyLevel() != RE::DifficultyLevel::kTrueSurvival) return true;
            const auto* rule = DefaultObjectForm<RE::TESGlobal>(0x000851);     // HardcoreAllowFastTravelGlobal_DO
            const auto* list = DefaultObjectForm<RE::BGSListForm>(0x000853);   // HardcoreAllowFastTravelList_DO
            return survival_travel::AllowsFastTravel(true, rule ? std::optional{rule->GetValue()} : std::nullopt,
                marker && list && list->ContainsItem(marker), OnVertibird());
        }

        std::string PipboyGameString(const char* value) {
            if (!value || !*value) return {};
            std::string out = text::GameToUtf8(value);
            return out.rfind("<ID=", 0) == 0 ? std::string{} : out;
        }

        template <class T>
        const T& PipboyPrimitivePayload(RE::PipboyValue* value) {
            return *reinterpret_cast<const T*>(reinterpret_cast<const std::byte*>(value) + sizeof(RE::PipboyValue));
        }

        std::uintptr_t VTable(RE::PipboyValue* value) {
            return value ? *reinterpret_cast<const std::uintptr_t*>(value) : 0;
        }

        std::string PipboyStringValue(RE::PipboyValue* value) {
            if (!value || value->GetType() != RE::PipboyValue::kString) return {};
            const auto vtable = VTable(value);

            if (vtable == RE::VTABLE::PipboyPrimitiveValue_BGSLocalizedString_[0].address()) {
                return PipboyGameString(PipboyPrimitivePayload<RE::BGSLocalizedString>(value).c_str());
            }
            if (vtable == RE::VTABLE::PipboyPrimitiveValue_BSFixedStringCS_[0].address()) {
                return PipboyGameString(PipboyPrimitivePayload<RE::BSFixedStringCS>(value).c_str());
            }
            if (vtable == RE::VTABLE::PipboyPrimitiveValue_BSFixedString_[0].address()) {
                return PipboyGameString(PipboyPrimitivePayload<RE::BSFixedString>(value).c_str());
            }
            if (vtable == RE::VTABLE::PipboyPrimitiveValue_BSStringT_char_1_DynamicMemoryManagementPol__[0].address()) {
                return PipboyGameString(PipboyPrimitivePayload<RE::BSString>(value).c_str());
            }
            return {};
        }

        std::string PipboyMemberString(RE::PipboyObject* object, const char* key) {
            if (!object || !key) return {};
            return PipboyStringValue(object->GetMember<RE::PipboyValue*>(RE::BSFixedString(key)));
        }

        std::optional<std::int32_t> PipboyIntegerValue(RE::PipboyValue* value) {
            if (!value) return std::nullopt;
            switch (value->GetType()) {
            case RE::PipboyValue::kBool:
                return PipboyPrimitivePayload<bool>(value) ? 1 : 0;
            case RE::PipboyValue::kInt8:
                return static_cast<std::int32_t>(PipboyPrimitivePayload<std::int8_t>(value));
            case RE::PipboyValue::kUint8:
                return static_cast<std::int32_t>(PipboyPrimitivePayload<std::uint8_t>(value));
            case RE::PipboyValue::kInt32:
                return PipboyPrimitivePayload<std::int32_t>(value);
            case RE::PipboyValue::kUint32:
                return static_cast<std::int32_t>(PipboyPrimitivePayload<std::uint32_t>(value));
            default:
                return std::nullopt;
            }
        }

        std::optional<std::int32_t> PipboyMemberInteger(RE::PipboyObject* object, const char* key) {
            if (!object || !key) return std::nullopt;
            return PipboyIntegerValue(object->GetMember<RE::PipboyValue*>(RE::BSFixedString(key)));
        }

        std::optional<double> PipboyNumberValue(RE::PipboyValue* value) {
            if (!value) return std::nullopt;
            if (value->GetType() == RE::PipboyValue::kFloat) {
                return static_cast<double>(PipboyPrimitivePayload<float>(value));
            }
            if (auto integer = PipboyIntegerValue(value)) return static_cast<double>(*integer);
            return std::nullopt;
        }

        std::optional<double> PipboyMemberNumber(RE::PipboyObject* object, const char* key) {
            if (!object || !key) return std::nullopt;
            return PipboyNumberValue(object->GetMember<RE::PipboyValue*>(RE::BSFixedString(key)));
        }

        RE::PipboyObject* PipboyObjectValue(RE::PipboyValue* value) {
            return value && value->GetType() == RE::PipboyValue::kObject ?
                static_cast<RE::PipboyObject*>(value) : nullptr;
        }

        RE::PipboyArray* PipboyArrayValue(RE::PipboyValue* value) {
            return value && value->GetType() == RE::PipboyValue::kArray ?
                static_cast<RE::PipboyArray*>(value) : nullptr;
        }

        RE::PipboyArray* PipboyMemberArray(RE::PipboyObject* object, const char* key) {
            if (!object || !key) return nullptr;
            return PipboyArrayValue(object->GetMember<RE::PipboyValue*>(RE::BSFixedString(key)));
        }

        std::string Lower(const char* value) {
            std::string out(value ? value : "");
            for (char& c : out) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return out;
        }

        std::string QuestMarkerSymbolFromInteger(std::int32_t value) {
            switch (value) {
            case 0x01:  // MarkerIconTypes::kQuest
            case 0x53:  // MARKER_TYPE::kQuest
                return "fo4_Quest";
            case 0x02:  // MarkerIconTypes::kQuestDoor
            case 0x54:  // MARKER_TYPE::kQuestDoor
                return "fo4_QuestDoor";
            case 0x55:  // MARKER_TYPE::kQuestMultiple
                return "fo4_QuestMultiple";
            default:
                return {};
            }
        }

        std::string QuestMarkerSymbolFromText(const std::string& text) {
            const std::string lower = Lower(text.c_str());
            if (lower.empty()) return {};
            if (lower.find("questmarkerdoor") != std::string::npos ||
                lower.find("questdoor") != std::string::npos ||
                (lower.find("quest") != std::string::npos &&
                 lower.find("marker") != std::string::npos &&
                 lower.find("door") != std::string::npos)) {
                return "fo4_QuestDoor";
            }
            if (lower.find("questmultiple") != std::string::npos ||
                (lower.find("quest") != std::string::npos &&
                 lower.find("multiple") != std::string::npos)) {
                return "fo4_QuestMultiple";
            }
            if (lower.find("questmarker") != std::string::npos || lower == "quest") {
                return "fo4_Quest";
            }
            return {};
        }

        bool LooksLikeMarkerTypeKey(const char* key) {
            const std::string lower = Lower(key);
            return lower.find("clip") != std::string::npos ||
                   lower.find("icon") != std::string::npos ||
                   lower.find("marker") != std::string::npos ||
                   lower == "type";
        }

        std::string QuestMarkerSymbol(RE::PipboyObject* markerObject, const char* fallback, RE::TESObjectREFR* ref = nullptr) {
            const auto markerType = PipboyMemberInteger(markerObject, "Type");
            auto* base = ref ? ref->GetObjectReference() : nullptr;
            const bool onDoor = PipboyMemberInteger(markerObject, "OnDoor").value_or(0) != 0 ||
                PipboyMemberInteger(markerObject, "onDoor").value_or(0) != 0 ||
                (base && base->formType == RE::ENUM_FORM_ID::kDOOR);
            const bool shared = PipboyMemberInteger(markerObject, "Shared").value_or(0) != 0;
            if (markerType || onDoor || shared) {
                return std::string(quest_marker::Symbol(quest_marker::SelectIcon(markerType, onDoor, shared)));
            }

            const bool preferDoorFallback = fallback && std::string(fallback) == "fo4_QuestDoor";
            static constexpr const char* kPreferredFields[] = {
                "clip",
                "clipName",
                "icon",
                "iconName",
                "markerIcon",
                "markerIconType",
                "markerType",
                "type",
            };
            for (const char* field : kPreferredFields) {
                if (auto value = PipboyMemberInteger(markerObject, field)) {
                    if (auto sym = QuestMarkerSymbolFromInteger(*value); !sym.empty()) {
                        if (!preferDoorFallback || sym != "fo4_Quest") return sym;
                    }
                }
                if (auto sym = QuestMarkerSymbolFromText(PipboyMemberString(markerObject, field)); !sym.empty()) {
                    if (!preferDoorFallback || sym != "fo4_Quest") return sym;
                }
            }

            if (markerObject) {
                for (const auto& member : markerObject->memberMap) {
                    if (!LooksLikeMarkerTypeKey(member.first.c_str())) continue;
                    if (auto value = PipboyIntegerValue(member.second)) {
                        if (auto sym = QuestMarkerSymbolFromInteger(*value); !sym.empty()) {
                            if (!preferDoorFallback || sym != "fo4_Quest") return sym;
                        }
                    }
                    if (auto sym = QuestMarkerSymbolFromText(PipboyStringValue(member.second)); !sym.empty()) {
                        if (!preferDoorFallback || sym != "fo4_Quest") return sym;
                    }
                }
            }

            return fallback && *fallback ? fallback : "fo4_Quest";
        }

        bool LooksLikeQuestLabelKey(const char* key) {
            const std::string lower = Lower(key);
            return lower.find("objective") != std::string::npos ||
                   lower.find("text") != std::string::npos ||
                   lower.find("label") != std::string::npos ||
                   lower == "name";
        }

        std::string RefDisplayName(RE::TESObjectREFR* ref) {
            const char* name = ref ? ref->GetDisplayFullName() : nullptr;
            return PipboyGameString(name);
        }

        std::string QuestMarkerName(RE::PipboyObject* markerObject, RE::TESObjectREFR* ref) {
            const std::string refName = RefDisplayName(ref);
            static constexpr const char* kPreferredFields[] = {
                "objectiveText",
                "displayText",
                "text",
                "label",
            };
            for (const char* field : kPreferredFields) {
                if (auto value = PipboyMemberString(markerObject, field); !value.empty()) return value;
            }
            if (auto value = PipboyMemberString(markerObject, "name"); !value.empty() && value != refName) return value;

            std::string firstLabel;
            if (markerObject) {
                for (const auto& member : markerObject->memberMap) {
                    const std::string value = PipboyStringValue(member.second);
                    if (value.empty()) continue;
                    if (Config().showDebugToggles) spdlog::info("  quest marker string {}={}", member.first.c_str(), value);
                    if (firstLabel.empty() && value != refName && LooksLikeQuestLabelKey(member.first.c_str())) firstLabel = value;
                }
            }
            return firstLabel.empty() ? i18n::Text("Quest Objective") : firstLabel;
        }

        // "" when unavailable.
        std::string PipboyColorHex() {
            const auto read = [](const char* key) -> float {
                auto* s = RE::GetINISetting(key);
                return s ? std::clamp(s->GetFloat(), 0.0f, 1.0f) : -1.0f;
            };
            const float r = read("fPipboyEffectColorR:Pipboy");
            const float g = read("fPipboyEffectColorG:Pipboy");
            const float b = read("fPipboyEffectColorB:Pipboy");
            if (r < 0.0f || g < 0.0f || b < 0.0f) return {};
            const auto ch = [](float v) { return static_cast<int>(std::lround(v * 255.0f)); };
            char buf[8];
            std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", ch(r), ch(g), ch(b));
            return buf;
        }

        bool ProjectToParentMap(RE::TESWorldSpace* world, RE::TESWorldSpace* root,
                                double& wx, double& wy) {
            const bool country = MapRegistry::Get().IsCountry(root);
            while (world && (country || world != root)) {
                if (const auto offset = country ? MapRegistry::Get().AtlasOffset(world) : std::nullopt) {
                    wx += offset->first;
                    wy += offset->second;
                    return true;
                }
                auto* parent = world->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kMap);
                if (!parent) return false;
                const auto& offset = world->worldMapOffsetData;
                maptf::ChildWorldToParentMap(offset.mapScale, offset.mapOffsetX, offset.mapOffsetY,
                                             (world->minimumCoords.x + world->maximumCoords.x) / 2.0,
                                             (world->minimumCoords.y + world->maximumCoords.y) / 2.0, wx, wy);
                world = parent;
            }
            return world == root;
        }

        // The Pip-Boy gives a target's place in the player's own worldspace; the country's map holds many.
        void PlaceTarget(const RE::TESObjectREFR* ref, RE::TESWorldSpace* root, std::optional<double>& x, std::optional<double>& y) {
            if (!MapRegistry::Get().IsCountry(root)) return;
            if (ref && ref->GetWorldSpace()) {
                double wx = ref->GetPositionX(), wy = ref->GetPositionY();
                if (ProjectToParentMap(ref->GetWorldSpace(), root, wx, wy)) {
                    x = wx;
                    y = wy;
                    return;
                }
            }
            RE::TESWorldSpace* world = nullptr;
            RE::NiPoint3 position;
            if (!x || !y || !MapRegistry::Get().PlayerMapPosition(world, position) || !ProjectToParentMap(world, root, *x, *y)) x.reset();
        }

        // The engine keeps every running quest's targets current; only its map markers are limited to tracked quests.
        // In the country it also drops those of tracked quests, whose targets no door leads to: `country` brings them all.
        std::unordered_map<std::uint32_t, std::vector<RE::ObjectRefHandle>> UnmarkedQuestTargets(bool local, bool country) {
            static REL::Relocation<RE::ObjectRefHandle* (*)(const RE::TESQuestTarget::REF_DATA*, RE::ObjectRefHandle*, bool)> getReference{
                ids::QuestTargetGetReference};
            static REL::Relocation<RE::ObjectRefHandle* (*)(RE::ObjectRefHandle*, const RE::ObjectRefHandle*, const RE::TeleportPath*,
                std::int32_t, bool)> getTrackingRef{ids::MapMarkerGetTrackingRef};
            std::unordered_map<std::uint32_t, std::vector<RE::ObjectRefHandle>> found;
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player) return found;
            RE::BSAutoLock<RE::BSSpinLock> lock(player->questTargetLock);
            for (const auto& item : player->objectives) {
                const auto* objective = item.objective;
                auto* quest = objective ? objective->ownerQuest : nullptr;
                if (!quest || (quest->GetActive() && !country) || item.instanceID != quest->currentInstanceID ||
                    item.enstanceState.get() != RE::QUEST_OBJECTIVE_STATE::kDisplayed || !objective->targets) continue;
                const auto current = player->questTargets.find(quest);
                if (current == player->questTargets.end() || !current->second) continue;
                for (std::uint32_t i = 0; i < objective->numTargets; ++i) {
                    const auto* target = objective->targets[i];
                    if (!target || std::find(current->second->begin(), current->second->end(), target) == current->second->end()) continue;
                    for (const auto* data : target->target) {
                        if (!data) continue;
                        RE::ObjectRefHandle reference, marked;
                        getReference(data, &reference, true);
                        getTrackingRef(&marked, &reference, &data->teleportPath, local ? 1 : 0, true);
                        if (country && !HandleValue(marked)) marked = reference;
                        auto& handles = found[quest->GetFormID()];
                        if (HandleValue(marked) && std::ranges::none_of(handles, [&](auto handle) { return HandleValue(handle) == HandleValue(marked); }))
                            handles.push_back(marked);
                    }
                }
            }
            return found;
        }

        // Where the Pip-Boy map marks the last-used power armor: the frame, or the way to it.
        RE::NiPointer<RE::TESObjectREFR> PowerArmorMarkerRef(const RE::NiPointer<RE::TESObjectREFR>& frame, bool local) {
            static REL::Relocation<RE::ObjectRefHandle* (*)(RE::ObjectRefHandle*, const RE::ObjectRefHandle*, const RE::TeleportPath*,
                std::int32_t, bool)> getTrackingRef{ids::MapMarkerGetTrackingRef};
            if (!local && frame->GetWorldSpace()) return frame;
            auto* player = RE::PlayerCharacter::GetSingleton();
            RE::ObjectRefHandle marked;
            getTrackingRef(&marked, &player->lastUsedPowerArmor, player->lastUsedPowerArmorMarkerPath, local ? 1 : 0, false);
            return marked.get();
        }

        // FO4's native custom marker, the one the Pip-Boy map's "Place Custom Marker" sets: it shows on the compass
        // and is fast-travelable. CommonLib has PlayerCharacter::playerMapMarker (0xBC4) but not its setter.
        // SetCustomMapMarker(pc, &worldPos, assocCell) reuses or creates the marker ref, links assocCell (the
        // worldspace persistent cell, null-safe) and fires CustomMarkerUpdate.
        // OG id 718111 -> 0xEA7220 (1.10.163);
        // AE id 2233021 -> 0xD63150 (1.11.221).
        void SetCustomMarker(const RE::NiPoint3& position, RE::TESObjectCELL* cell) {
            using set_marker_t = void (*)(RE::PlayerCharacter*, const RE::NiPoint3*, RE::TESForm*);
            static REL::Relocation<set_marker_t> setCustomMapMarker{ REL::ID({ 718111, 2233021 }) };
            if (auto* player = RE::PlayerCharacter::GetSingleton()) setCustomMapMarker(player, &position, cell);
        }

        // The country's towns and places the player knows.
        std::span<const FusionWorld_Label> CountryLabels() {
            const auto* atlas = fusionframework::api::Find<FusionWorld_Api>(kFusionWorldApi);
            const FusionWorld_Label* labels = nullptr;
            const auto count = FUSIONFRAMEWORK_API_HAS(atlas, labels) && atlas->labels ? atlas->labels(&labels) : 0;
            return {labels, count};
        }

        // Null for a Fusion World that only has names.
        const FusionWorld_Api* TravelAtlas() {
            const auto* atlas = fusionframework::api::Find<FusionWorld_Api>(kFusionWorldApi);
            return FUSIONFRAMEWORK_API_HAS(atlas, travel) ? atlas : nullptr;
        }

        std::span<const FusionWorld_Destination> CountryDestinations() {
            const auto* atlas = TravelAtlas();
            const FusionWorld_Destination* places = nullptr;
            const auto count = atlas ? atlas->destinations(&places) : 0;
            return {places, count};
        }

        const FusionWorld_Destination* CountryDestination(std::uint64_t key) {
            const auto places = CountryDestinations();
            const auto found = std::ranges::find(places, key, &FusionWorld_Destination::key);
            return found == places.end() ? nullptr : &*found;
        }

        // Where the frame's outdoor marker stood last: its handle stops resolving once it unloads.
        struct ParkedArmor {
            std::uint32_t handle = 0, world = 0;
            double x = 0, y = 0;
        } parkedArmor;

        void RememberPowerArmor() {
            auto* player = RE::PlayerCharacter::GetSingleton();
            const auto frame = player ? player->lastUsedPowerArmor.get() : nullptr;
            if (!frame) return;
            parkedArmor = {};
            if (frame->IsDisabled() || frame->IsDeleted()) return;
            const auto ref = PowerArmorMarkerRef(frame, false);
            if (auto* world = ref ? ref->GetWorldSpace() : nullptr)
                parkedArmor = {HandleValue(player->lastUsedPowerArmor), world->GetFormID(), ref->GetPositionX(), ref->GetPositionY()};
        }

        // The player's objective list, which saves keep, gains new objectives at its end.
        std::unordered_map<std::uint32_t, int> QuestRecency() {
            std::unordered_map<std::uint32_t, int> recency;
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player) return recency;
            RE::BSAutoLock<RE::BSSpinLock> lock(player->questTargetLock);
            int index = 0;
            for (const auto& item : player->objectives) {
                if (const auto* quest = item.objective ? item.objective->ownerQuest : nullptr) recency[quest->GetFormID()] = index;
                ++index;
            }
            return recency;
        }

        bool ProjectFromParentMap(RE::TESWorldSpace* world, RE::TESWorldSpace* root,
                                  double& wx, double& wy) {
            if (MapRegistry::Get().IsCountry(root)) {
                const auto offset = MapRegistry::Get().AtlasOffset(world);
                if (!offset) return false;
                wx -= offset->first;
                wy -= offset->second;
                return true;
            }
            std::vector<RE::TESWorldSpace*> children;
            while (world && world != root) {
                children.push_back(world);
                world = world->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kMap);
            }
            if (!world || world != root) return false;
            for (auto it = children.rbegin(); it != children.rend(); ++it) {
                const auto& offset = (*it)->worldMapOffsetData;
                const auto &min = (*it)->minimumCoords, &max = (*it)->maximumCoords;
                if (!maptf::ParentMapToChildWorld(offset.mapScale, offset.mapOffsetX, offset.mapOffsetY, (min.x + max.x) / 2.0,
                                                  (min.y + max.y) / 2.0, wx, wy)) return false;
            }
            return true;
        }

        RE::TESObjectREFR* FindMapMarker(const MapPack& pack, std::uint32_t objid, RE::TESWorldSpace*& markerWorld) {
            auto* mapRoot = MapRegistry::Get().WorldForPack(&pack);
            if (!mapRoot) return nullptr;
            const auto worlds = pack.nativeDiscovery ? MapWorldspaces(mapRoot) : std::vector<RE::TESWorldSpace*>{mapRoot};
            for (auto* world : worlds) {
                auto* cell = world->persistentCell;
                if (!cell) continue;
                for (const auto& ptr : cell->references) {
                    RE::TESObjectREFR* ref = ptr.get();
                    if (ref && ref->GetMapMarkerData() && (ref->GetFormID() & 0xFFFFFF) == objid) {
                        markerWorld = world;
                        return ref;
                    }
                }
            }
            return nullptr;
        }

        struct UiSettings {
            std::string mapMode{kDefaultMapMode};
            bool crt{false};
            bool crtCurve{false};
            bool crtFlicker{false};
            bool scanlines{false};
            int topoInterval{0}, topoRelief{200}, topoLight{315};
            bool topoContours{true}, topoCoast{true}, topoUnderwater{false};
            bool showAll{false};
            bool fastTravelAll{false};
            bool activityOpen{true};
            bool showReputation{true};
            std::string activityTab;
        };

        struct MarkerStyleSettings {
            double scale{1.0};
            std::string color, colorSet;
            bool colorize{false};
        };

        std::filesystem::path UiSettingsPath() {
            return paths::data_dir() / L"ui_settings.toml";
        }

        bool DebugTogglesEnabled() {
            return ui_settings::Read(UiSettingsPath()).GetBool("Map", "ShowDebugToggles", Config().showDebugToggles);
        }

        bool ValidMapMode(const std::string& mode) {
            return mode == "vanilla" || mode == "realistic" || mode == "live" || mode == "color" || mode == "dynamic" || mode == "pip" || mode == "custom" ||
                   topo::StyleIndex(mode) >= 0;
        }

        bool ValidMarkerSettingsKey(const std::string& key) {
            return !key.empty() && key.find_first_of("[]\r\n") == std::string::npos;
        }

        bool ValidMarkerColor(const std::string& color) {
            if (color == "pipboy" || color == "hud") return true;
            if (color.size() != 7 || color.front() != '#') return false;
            return std::all_of(color.begin() + 1, color.end(), [](unsigned char ch) {
                return std::isxdigit(ch) != 0;
            });
        }

        std::string MarkerSettingsSection(const std::string& worldspace) {
            return ui_settings::Table("MapIcons", worldspace);
        }

        std::string FavoritesSettingsSection(const std::string& worldspace) {
            return ui_settings::Table("Favorites", worldspace);
        }

        bool ValidFavoriteKey(const std::string& key) {
            if (key.empty() || key.size() > 600 || key.find_first_of(",\r\n") != std::string::npos)
                return false;
            const auto separator = key.find('|');
            if (separator == std::string::npos || separator == 0 || separator % 2 != 0 ||
                separator + 1 >= key.size() || key.size() - separator - 1 > 6 ||
                key.find('|', separator + 1) != std::string::npos)
                return false;
            return std::all_of(key.begin(), key.begin() + separator, [](unsigned char ch) {
                return std::isxdigit(ch) != 0;
            }) && std::all_of(key.begin() + separator + 1, key.end(), [](unsigned char ch) {
                return std::isxdigit(ch) != 0;
            });
        }

        std::string FavoriteKey(RE::TESObjectREFR* ref) {
            if (!ref) return {};
            auto* file = ref->GetFile(0);
            if (!file) return {};
            const auto filename = file->GetFilename();
            if (filename.empty()) return {};

            const auto localID = ref->GetFormID() & (file->IsLight() ? 0xFFFu : 0xFFFFFFu);
            char idhex[8]{};
            std::snprintf(idhex, sizeof(idhex), "%X", localID);
            constexpr char hex[] = "0123456789ABCDEF";
            std::string key;
            key.reserve(filename.size() * 2 + 1 + std::char_traits<char>::length(idhex));
            for (const unsigned char ch : filename) {
                key.push_back(hex[ch >> 4]);
                key.push_back(hex[ch & 0x0F]);
            }
            key.push_back('|');
            key += idhex;
            return ValidFavoriteKey(key) ? key : std::string{};
        }

        std::vector<std::string> LoadFavoriteSettings(const MapPack& pack) {
            std::vector<std::string> favorites;
            if (!ValidMarkerSettingsKey(pack.worldspace)) return favorites;

            const auto encoded = ui_settings::Read(UiSettingsPath()).GetString(FavoritesSettingsSection(pack.worldspace), "Locations", "");
            if (encoded.empty()) return favorites;

            std::set<std::string> unique;
            std::size_t start = 0;
            while (start <= encoded.size()) {
                const auto end = encoded.find(',', start);
                const auto key = encoded.substr(start, end == std::string::npos ? end : end - start);
                if (ValidFavoriteKey(key) && unique.insert(key).second) favorites.push_back(key);
                if (end == std::string::npos) break;
                start = end + 1;
            }
            return favorites;
        }

        bool WriteFavoriteSettings(const nlohmann::json& json) {
            const auto worldspace = json.value("favoriteWorld", std::string{});
            const auto values = json.find("favorites");
            if (!ValidMarkerSettingsKey(worldspace) || values == json.end() || !values->is_array() ||
                values->size() > 512)
                return false;

            std::set<std::string> favorites;
            for (const auto& value : *values) {
                if (!value.is_string()) return false;
                const auto key = value.get<std::string>();
                if (!ValidFavoriteKey(key)) return false;
                favorites.insert(key);
            }

            std::string joined;
            for (const auto& key : favorites) {
                if (!joined.empty()) joined.push_back(',');
                joined += key;
            }
            if (joined.size() >= 32768) return false;
            const auto section = FavoritesSettingsSection(worldspace);
            return ui_settings::Update(UiSettingsPath(), [&](cfg::Document& document) {
                document.Set(section, "Locations", joined);
            });
        }

        // `fallback` covers what the pack has no saved choice for.
        MarkerStyleSettings LoadMarkerStyleSettings(const MapPack& pack, MarkerStyleSettings fallback) {
            auto settings = std::move(fallback);
            const auto document = ui_settings::Read(UiSettingsPath());
            const auto section = MarkerSettingsSection(pack.worldspace);

            if (const auto scale = document.TryGetFloat(section, "Scale"); scale && std::isfinite(*scale))
                settings.scale = std::clamp(*scale, 0.25, 4.0);
            if (const auto color = document.TryGetString(section, "Color"))
                settings.color = *color == "pipboy" ? std::string{} : *color;
            settings.colorize = document.GetBool(section, "Colorize", settings.colorize);
            settings.colorSet = document.GetString(section, "ColorSet", settings.colorSet);
            return settings;
        }

        MarkerStyleSettings LoadMarkerStyleSettings(const MapPack& pack) {
            return LoadMarkerStyleSettings(pack, {pack.markerScale, pack.markerColor});
        }

        bool WriteMarkerStyleSettings(const nlohmann::json& json) {
            const auto worldspace = json.value("markerWorld", std::string{});
            if (!ValidMarkerSettingsKey(worldspace)) return false;

            const auto section = MarkerSettingsSection(worldspace);
            if (json.value("reset", false))
                return ui_settings::Update(UiSettingsPath(), [&](cfg::Document& document) {
                    for (const auto* key : {"Scale", "Color", "Colorize", "ColorSet"}) document.Remove(section, key);
                });

            std::optional<double> scale;
            if (auto it = json.find("scale"); it != json.end() && it->is_number()) {
                const double value = it->get<double>();
                if (std::isfinite(value)) scale = std::clamp(value, 0.25, 4.0);
            }
            std::optional<std::string> color;
            if (auto it = json.find("color"); it != json.end() && it->is_string() && ValidMarkerColor(it->get<std::string>()))
                color = it->get<std::string>();
            std::optional<bool> colorize;
            if (auto it = json.find("colorize"); it != json.end() && it->is_boolean()) colorize = it->get<bool>();
            std::optional<std::string> colorSet;
            if (auto it = json.find("colorSet"); it != json.end() && it->is_string() && it->get_ref<const std::string&>().size() <= 256)
                colorSet = it->get<std::string>();
            if (!scale && !color && !colorize && !colorSet) return false;
            return ui_settings::Update(UiSettingsPath(), [&](cfg::Document& document) {
                if (scale) document.Set(section, "Scale", *scale);
                if (color) document.Set(section, "Color", *color);
                if (colorize) document.Set(section, "Colorize", *colorize);
                if (colorSet && colorSet->empty()) document.Remove(section, "ColorSet");
                else if (colorSet) document.Set(section, "ColorSet", *colorSet);
            });
        }

        void ReloadMarkerColors() { marker_colors::Reload(fusionui::PluginAssetDir() / "colors"); }

        std::optional<UiSettings> LoadUiSettings() {
            const auto path = UiSettingsPath();
            std::error_code ec;
            if (!std::filesystem::exists(path, ec)) return std::nullopt;

            const auto document = ui_settings::Read(path);
            UiSettings settings;
            const auto mode = document.GetString("Map", "MapMode", kDefaultMapMode);
            if (ValidMapMode(mode)) settings.mapMode = mode;
            const auto flag = [&](const char* key, bool fallback) { return document.GetBool("Map", key, fallback); };
            const auto number = [&](const char* key, int fallback) { return static_cast<int>(document.GetInt("Map", key, fallback)); };
            settings.topoInterval = std::clamp(number("TopoInterval", 0), 0, 4096);
            settings.topoRelief = std::clamp(number("TopoRelief", 200), 0, 600);
            settings.topoLight = std::clamp(number("TopoLight", 315), 0, 360);
            settings.topoContours = flag("TopoContours", true);
            settings.topoCoast = flag("TopoCoast", true);
            settings.topoUnderwater = flag("TopoUnderwater", mode == "topo_ocean");
            settings.crt = flag("CRT", false);
            settings.crtCurve = flag("CRTCurve", false);
            settings.crtFlicker = flag("CRTFlicker", false);
            settings.scanlines = flag("Scanlines", false);
            settings.showAll = flag("ShowAll", false);
            settings.fastTravelAll = flag("FastTravelAll", false);
            settings.activityOpen = flag("ActivityOpen", true);
            settings.showReputation = flag("ShowReputation", true);
            const auto tab = document.GetString("Map", "ActivityTab", "");
            if (tab == "quest" || tab == "event" || tab == "workshop") settings.activityTab = tab;
            return settings;
        }

        bool WriteUiSetting(const std::string& name, const nlohmann::json& value) {
            const char* key = nullptr;
            std::function<void(cfg::Document&)> store;
            if (name == "mapMode" && value.is_string()) {
                const auto mode = value.get<std::string>();
                if (!ValidMapMode(mode)) return false;
                key = "MapMode";
                store = [=](cfg::Document& d) { d.Set("Map", key, mode); };
            } else if (name == "activityTab" && value.is_string()) {
                const auto tab = value.get<std::string>();
                if (tab != "quest" && tab != "event" && tab != "workshop") return false;
                key = "ActivityTab";
                store = [=](cfg::Document& d) { d.Set("Map", key, tab); };
            } else if (name == "cursorSpeed" && value.is_number()) {
                // Shared with every Fusion menu, so it isn't the map's own setting.
                fusionui::common::SetPointerMultiplier(static_cast<float>(value.get<double>()));
                return true;
            } else if ((name == "topoInterval" || name == "topoRelief" || name == "topoLight") && value.is_number()) {
                const double number = value.get<double>();
                if (!std::isfinite(number)) return false;
                int stored;
                if (name == "topoInterval") {
                    key = "TopoInterval";
                    stored = static_cast<int>(std::lround(std::clamp(number, 0.0, 4096.0)));
                } else if (name == "topoRelief") {
                    key = "TopoRelief";
                    stored = static_cast<int>(std::lround(std::clamp(number, 0.0, 6.0) * 100));
                } else {
                    key = "TopoLight";
                    stored = static_cast<int>(std::lround(std::clamp(number, 0.0, 360.0)));
                }
                store = [=](cfg::Document& d) { d.Set("Map", key, stored); };
            } else if (value.is_boolean()) {
                if (name == "crt") key = "CRT";
                else if (name == "crtCurve") key = "CRTCurve";
                else if (name == "crtFlicker") key = "CRTFlicker";
                else if (name == "scanlines") key = "Scanlines";
                else if (name == "topoContours") key = "TopoContours";
                else if (name == "topoCoast") key = "TopoCoast";
                else if (name == "topoUnderwater") key = "TopoUnderwater";
                else if (name == "showDebugToggles") key = "ShowDebugToggles";
                else if (name == "showAll") key = "ShowAll";
                else if (name == "fastTravelAll") key = "FastTravelAll";
                else if (name == "activityOpen") key = "ActivityOpen";
                else if (name == "showReputation") key = "ShowReputation";
                if (key) store = [=, flag = value.get<bool>()](cfg::Document& d) { d.Set("Map", key, flag); };
            }
            if (!key) return false;

            const auto path = UiSettingsPath();
            if (!ui_settings::Update(path, store)) {
                spdlog::warn("failed to persist UI setting {} to {}", name, cfg::Utf8(path));
                return false;
            }
            return true;
        }

        void PersistUiSettings(const char* payload) {
            try {
                const auto json = nlohmann::json::parse(payload ? payload : "");
                if (json.contains("viewWorld")) {
                    if (!map_view::Save(UiSettingsPath(), json.at("viewWorld").get<std::string>(), json.at("view")))
                        spdlog::warn("invalid map view or failed to persist it to {}", cfg::Utf8(UiSettingsPath()));
                    return;
                }
                if (json.contains("favoriteWorld")) {
                    if (!WriteFavoriteSettings(json))
                        spdlog::warn("failed to persist favorites to {}", cfg::Utf8(UiSettingsPath()));
                    return;
                }
                if (json.contains("markerWorld")) {
                    if (!WriteMarkerStyleSettings(json))
                        spdlog::warn("failed to persist marker style to {}", cfg::Utf8(UiSettingsPath()));
                    else if (!MapBridge::Get().IsOpen()) MapBridge::Get().UpdateHudMap(true);
                    return;
                }
                if (json.contains("name") && json.contains("value")) {
                    WriteUiSetting(json.at("name").get<std::string>(), json.at("value"));
                    return;
                }
                for (const auto* name : {"mapMode", "crt", "crtCurve", "crtFlicker", "scanlines", "showDebugToggles", "showAll", "fastTravelAll", "activityOpen", "activityTab", "showReputation"}) {
                    if (json.contains(name)) WriteUiSetting(name, json.at(name));
                }
                if (json.contains("layers") && !map_view::SaveLayers(UiSettingsPath(), json.at("layers")))
                    spdlog::warn("invalid map layers or failed to persist them to {}", cfg::Utf8(UiSettingsPath()));
            } catch (const std::exception& e) {
                spdlog::warn("invalid UI settings payload: {}", e.what());
            }
        }

        // A loading screen closing is the signal for every worldspace transition.
        class LoadWatch : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
        public:
            static LoadWatch* Get() { static LoadWatch w; return &w; }
            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& e,
                                                  RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
                if (e.menuName == RE::LoadingMenu::MENU_NAME) {
                    TrailRecorder::Get().SetLoading(e.opening);
                    if (e.opening) interior::Request(0);
                }
                // FusionUI hides the map under the pause menu (FO4 opens it when the window loses focus); the world
                // leaves map mode under it, and the map's next frame after the menu closes takes it back.
                if (e.opening && e.menuName == RE::PauseMenu::MENU_NAME && MapBridge::Get().IsOpen()) live::Leave();
                if (e.opening && e.menuName == RE::PipboyMenu::MENU_NAME && MapBridge::Get().IsOpen()) {
                    spdlog::warn("PipboyMenu opened while map overlay was focused; closing overlay");
                    MapBridge::Get().Close();
                }
                if (e.menuName == RE::LoadingMenu::MENU_NAME && e.opening && MapBridge::Get().IsOpen()) {
                    spdlog::info("loading screen opened; closing map overlay");
                    MapBridge::Get().Close();
                }
                if (e.menuName == RE::LoadingMenu::MENU_NAME && !e.opening) {
                    fusionui::QueueGameTask([] { MapBridge::Get().OnLoadingDone(); });
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };

        void CloseThunk(const char*)       { MapBridge::Get().OnCloseRequested(); }
        void MarkerHoverThunk(const char*) { RE::UIUtils::PlayPipboySound("UIPipBoyMapRollover"); }
        void SettingsThunk(const char* a)  { PersistUiSettings(a); }
        void TravelThunk(const char* a) {
            std::uint64_t id = 0;
            std::uint32_t request = 0, quote = 0;
            bool ftAll = false, interior = false, previewOnly = false;
            std::string world;
            try {
                const auto j = nlohmann::json::parse(a ? a : "");
                if (j.contains("id")) {
                    // object_id arrives as a hex string ("B1051"); accept numeric too.
                    if (j["id"].is_string())
                        id = std::stoull(j["id"].get<std::string>(), nullptr, 16);
                    else
                        id = j["id"].get<std::uint64_t>();
                }
                ftAll = j.value("ftAll", false) && DebugTogglesEnabled();
                interior = j.value("interior", false);
                world = j.at("world").get<std::string>();
                request = j.value("request", 0U);
                quote = j.value("quote", 0U);
                previewOnly = j.value("previewOnly", false);
            } catch (...) { return; }
            if (id == 0) return;
            MapBridge::Get().Travel(id, ftAll, world, interior, request, quote, previewOnly);
        }
        void CycleWorldThunk(const char* value) {
            try {
                const auto data = nlohmann::json::parse(value ? value : "");
                const auto direction = data.at("direction").get<int>();
                const auto world = data.at("world").get<std::string>();
                const auto target = data.value("target", std::string{});
                fusionui::QueueGameTask([direction, world, target] { MapBridge::Get().CycleWorld(direction, world, target); });
            } catch (...) {}
        }
        void CenterPlayerThunk(const char*) {
            fusionui::QueueGameTask([] { MapBridge::Get().CenterPlayer(); });
        }
        void MissionThunk(const char* value) {
            try {
                const auto data = nlohmann::json::parse(value ? value : "");
                const auto kind = data.at("kind").get<std::string>();
                if (!data.at("choice").is_number_integer() || data.at("choice") < 0 || data.at("choice") > 8) return;
                const auto choice = data.at("choice").get<int>();
                fusionui::QueueGameTask([kind, choice] { MapBridge::Get().LaunchMission(kind, choice); });
            } catch (...) {}
        }
        // The Challenges window is B21_Challenges' own FusionUI window; it opens over the map (fusionui::OpenOver),
        // which stays drawn underneath and takes input back when it closes.
        void ChallengesThunk(const char*) {
            fusionui::QueueGameTask([] {
                if (const auto* messaging = F4SE::GetMessagingInterface())
                    messaging->Dispatch(fusionui::kOpenWindowMessage, nullptr, 0, "B21_Challenges");
            });
        }
        void PhotoGalleryThunk(const char* value) { MapBridge::Get().PhotoGallery(value ? value : ""); }
        void RespawnThunk(const char* value) { MapBridge::Get().Respawn(value ? value : ""); }
        void AddWaypointThunk(const char* a) {
            try {
                const auto j = nlohmann::json::parse(a ? a : "");
                MapBridge::Displayed().AddWaypoint(j.at("px").get<double>(), j.at("py").get<double>());
            } catch (...) {}
        }
        void ClearWaypointThunk(const char*) { MapBridge::Get().ClearWaypoint(); }
        void NukeTargetConfirmThunk(const char* a) {
            try {
                const auto j = nlohmann::json::parse(a ? a : "");
                MapBridge::Get().ConfirmNukeTarget(j.at("px").get<double>(), j.at("py").get<double>());
            } catch (...) {}
        }
        void NukeTargetCancelThunk(const char*) { MapBridge::Get().CancelNukeTargetSelection(); }
        void ActivitiesThunk(const char*) {
            fusionui::QueueGameTask([] { MapBridge::Get().RefreshActivities(); });
        }
        void PinThunk(const char* value) {
            const std::string json = value ? value : "";
            fusionui::QueueGameTask([json] { MapBridge::Displayed().EditPin(json); });
        }
        void MapPreferencesThunk(const char* value) {
            const std::string json = value ? value : "";
            fusionui::QueueGameTask([json] { MapBridge::Get().SetMapPreferences(json); });
        }
        void TrackQuestThunk(const char* value) {
            try {
                const auto data = nlohmann::json::parse(value ? value : "");
                MapBridge::Displayed().SetQuestTracked(data.at("id").get<std::uint32_t>(), data.at("tracked").get<bool>());
            } catch (...) {}
        }
    }

    MapBridge& MapBridge::Get() { static MapBridge b; return b; }
    MapBridge& MapBridge::HudBridge() { static MapBridge bridge{true}; return bridge; }
    MapBridge& MapBridge::Displayed() { return Get().open_ && Get().interiorView_ ? HudBridge() : Get(); }

    void MapBridge::WorldToPx(double wx, double wy, double& px, double& py) const {
        if (world_ && surveyActive_)
            maptf::SurveyWorldToPixel(world_->surveyCenterX, world_->surveyCenterY,
                                      world_->surveyMaxRange, world_->surveyMapPx, wx, wy, px, py);
        else
            maptf::AffineWorldToPixel(affine_, wx, wy, px, py);
    }

    void MapBridge::PxToWorld(double px, double py, double& wx, double& wy) const {
        if (world_ && surveyActive_)
            maptf::SurveyPixelToWorld(world_->surveyCenterX, world_->surveyCenterY,
                                      world_->surveyMaxRange, world_->surveyMapPx, px, py, wx, wy);
        else
            maptf::AffinePixelToWorld(affine_, px, py, wx, wy);
    }

    bool MapBridge::ResolveTransform(const MapPack* w) {
        if (!w || (!MapRegistry::Get().IsCountry(w) && (w->mapW <= 0.0 || w->mapH <= 0.0))) return false;
        surveyActive_ = (w->calMode == MapPack::CalMode::Survey);
        affine_ = {};
        if (MapRegistry::Get().IsCountry(w)) {
            const auto before = std::tuple(w->affine.worldLeft, w->affine.worldTop, w->mapW, w->mapH);
            MapRegistry::Get().FrameCountry();
            if (before != std::tuple(w->affine.worldLeft, w->affine.worldTop, w->mapW, w->mapH)) trailWorld_ = fogWorld_ = nullptr;
        }
        if (w->calMode == MapPack::CalMode::Frame) {
            affine_ = w->affine;
        } else if (w->calMode == MapPack::CalMode::Mnam) {
            auto* ws = MapRegistry::Get().WorldForPack(w);
            if (ws) {
                const auto& m = ws->worldMapData;
                if (m.seCellX < m.nwCellX || m.nwCellY < m.seCellY) {
                    spdlog::warn("map pack '{}' has invalid runtime WRLD map bounds ({},{})..({},{})",
                                 w->id, m.nwCellX, m.nwCellY, m.seCellX, m.seCellY);
                    return false;
                }
                affine_ = maptf::AffineFromCells(m.nwCellX, m.nwCellY, m.seCellX, m.seCellY,
                                                 w->mapW, w->mapH);
            } else return false;
        }
        const bool valid = surveyActive_
            ? w->surveyMaxRange > 0.0 && w->surveyMapPx > 0.0
            : std::isfinite(affine_.sx) && std::isfinite(affine_.sy) &&
              affine_.sx > 0.0 && affine_.sy > 0.0;
        if (!valid) spdlog::warn("map pack '{}' has an invalid world-to-map transform", w->id);
        return valid;
    }

    void MapBridge::Install() {
        if (auto* ui = RE::UI::GetSingleton()) ui->RegisterSink<RE::MenuOpenCloseEvent>(LoadWatch::Get());
        fusionui::common::SetCursorIcon("fo4.cursor");
        // Follows the shared FusionUI scale like every other Fusion window; the map text scale option multiplies it.
        fusionui::Register(ui::MapClient::Get(), {"FusionMap", true, true, false, true});
        fusionui::Register(ui::MapClient::Settings(), {.name = "FusionMapSettings", .pausesGame = true,
            .settings = true, .settingsLabel = "Map", .settingsIcon = "\xEF\x89\xB9", .settingsCategory = "Fusion",
            .settingsReset = [] { ui::RequestSettingsReset(); }});
        fusionui::SetSettingsIndex(ui::MapClient::Settings(), ui::SettingsIndex());
        fusionui::Register(ui::MapClient::Minimap(), {.name = "FusionMapMinimap", .modal = false,
            .padPointer = false, .scaleWithResolution = false});
        fusionui::Open(ui::MapClient::Minimap());
        interior::Install();
        ReloadMarkerColors();
        PushMapPreferences();
    }

    std::unordered_map<std::string, void (*)(const char*)> MapBridge::NativeHandlers() {
        return {
            {"fullScreenMapClose", &CloseThunk},
            {"fullScreenMapMarkerHover", &MarkerHoverThunk},
            {"fullScreenMapTravel", &TravelThunk},
            {"fullScreenMapCycleWorld", &CycleWorldThunk},
            {"fullScreenMapCenterPlayer", &CenterPlayerThunk},
            {"fullScreenMapLaunchMission", &MissionThunk},
            {"fullScreenMapChallenges", &ChallengesThunk},
            {"fullScreenMapPhotoGallery", &PhotoGalleryThunk},
            {"fullScreenMapQuestArt", &quest_art::Load},
            {"fullScreenMapRespawn", &RespawnThunk},
            {"fullScreenMapDestination", +[](const char* value) { MapBridge::Get().DestinationPick(value ? value : ""); }},
            {"fullScreenMapAddWaypoint", &AddWaypointThunk},
            {"fullScreenMapClearWaypoint", &ClearWaypointThunk},
            {"fullScreenMapNukeTargetConfirm", &NukeTargetConfirmThunk},
            {"fullScreenMapNukeTargetCancel", &NukeTargetCancelThunk},
            {"fullScreenMapSetSetting", &SettingsThunk},
            {"fullScreenMapRefreshSettings", +[](const char*) { MapBridge::Get().RefreshSettings(); }},
            {"fullScreenMapUpdateHud", +[](const char*) { MapBridge::Get().UpdateHudMap(); }},
            {"fullScreenMapFloor", +[](const char* step) { MapBridge::Get().StepFloor(step ? step : ""); }},
            {"fullScreenMapToggleInterior", +[](const char*) { MapBridge::Get().ToggleInteriorMap(); }},
            {"fullScreenMapRefreshActivities", &ActivitiesThunk},
            {"fullScreenMapEditPin", &PinThunk},
            {"fullScreenMapClearTrail", +[](const char* value) {
                const std::string json = value ? value : "";
                fusionui::QueueGameTask([json] { MapBridge::Get().ClearTrail(json); });
            }},
            {"fullScreenMapPreferences", &MapPreferencesThunk},
            {"fullScreenMapTrackQuest", &TrackQuestThunk},
        };
    }

    void MapBridge::Emit(const char* name, std::string_view payload) { (hud_ ? MapModel::Hud() : MapModel::Get()).Apply(name, payload); }

    void MapBridge::UpdateHudMap(bool refreshWorld) {
        auto& hud = HudBridge();
        if (refreshWorld) hud.world_ = nullptr;
        hud.open_ = false;
        const auto settings = MapModel::Get().Snapshot();
        auto& model = MapModel::Hud();
        model.ShareSettings(settings);
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        auto* menus = RE::UI::GetSingleton();
        const bool fullInterior = open_ && interiorView_;
        const bool fullRealistic = open_ && (settings.config->mapMode == "realistic" || settings.config->mapMode == "live") &&
                                   !settings.nuke->active;
        const bool fullRender = fullInterior;
        if ((!settings.preferences->minimap && !fullRender && !realtime_pipboy::Raised()) || !TrailRecorder::Get().CanSample() || !menus ||
            menurefs::IsOpen<RE::LoadingMenu>() || menurefs::IsOpen<RE::MainMenu>() ||
            (!fullRender && (open_ || menus->menuMode || menurefs::IsOpen<RE::PipboyMenu>())) ||
            !cell || !cell->IsAttached() || !player->Get3D() || player->IsDead(false)) {
            model.SetPlayer({});
            interior::Request(0);
            return;
        }
        bool changed = !model.HasWorld() || !hud.world_;
        int floor = -1;
        if (cell->IsInterior()) {
            // shortcut: one capture serves the minimap and the glance, so a HUD minimap shown while the arm is up
            // draws the glance's style; give each its own capture if that matters.
            const bool localRealistic = realtime_pipboy::Raised() ? settings.preferences->glanceRealistic : settings.preferences->minimapRealistic;
            interior::Request(cell->GetFormID(), 0, fullInterior ? fullRealistic : localRealistic,
                fullInterior && settings.preferences->fogOfWar);
            const auto surface = interior::Snapshot();
            if (surface.cell != cell->GetFormID()) {
                model.SetPlayer({});
                return;
            }
            changed = changed || hud.interiorCell_ != surface.cell || hud.affine_.worldLeft != surface.left || hud.affine_.worldTop != surface.top ||
                hud.interiorPack_.mapW != surface.pixelsX || hud.interiorPack_.mapH != surface.pixelsY;
            hud.interiorCell_ = surface.cell;
            hud.floorCuts_ = surface.floorCuts;
            floor = surface.floor;
            hud.interiorPack_.id = hud.interiorPack_.worldspace = hud.interiorPack_.imageRel = "interior:" + std::to_string(surface.cell);
            hud.interiorPack_.title = PipboyGameString(cell->GetFullName());
            if (hud.interiorPack_.title.empty()) hud.interiorPack_.title = i18n::Text("Interior map");
            hud.interiorPack_.mapW = surface.pixelsX;
            hud.interiorPack_.mapH = surface.pixelsY;
            hud.world_ = &hud.interiorPack_;
            hud.surveyActive_ = false;
            hud.affine_ = {surface.left, surface.top, surface.pixelsX / surface.width, surface.pixelsY / surface.height};
            if (changed) {
                // Fusion Settings edits the world outside while the player is indoors, so an interior takes its colors.
                MarkerStyleSettings outside;
                if (const auto* world = MapRegistry::Get().Current()) outside = LoadMarkerStyleSettings(*world);
                outside.scale = 1.0;
                const auto style = LoadMarkerStyleSettings(hud.interiorPack_, std::move(outside));
                model.Apply("setWorld", nlohmann::json{{"id", hud.world_->id}, {"image", hud.world_->imageRel},
                    {"title", hud.world_->title}, {"map_w", surface.pixelsX}, {"map_h", surface.pixelsY},
                    {"worldspace", hud.world_->worldspace}, {"marker_settings_key", hud.world_->worldspace},
                    {"marker_scale", style.scale}, {"marker_color", style.color}, {"marker_colorize", style.colorize}, {"marker_color_set", style.colorSet},
                    {"saved_view", map_view::Load(UiSettingsPath(), hud.world_->id)},
                    {"world_bounds", {{"left", surface.left}, {"top", surface.top},
                        {"right", surface.left + surface.width}, {"bottom", surface.top - surface.height}}}}.dump());
                model.Apply("setWaypoint", "{}");
                hud.PushPins();
            }
        } else {
            const auto* world = MapRegistry::Get().Current();
            changed = changed || hud.world_ != world || hud.interiorCell_ != 0;
            hud.interiorCell_ = 0;
            hud.floorCuts_.clear();
            if (!world || !hud.ResolveTransform(world)) {
                interior::Request(0);
                model.SetPlayer({});
                return;
            }
            const bool glance = realtime_pipboy::Raised();
            const bool renderExterior = LocalMapStyle(glance ? settings.preferences->glanceStyle : settings.preferences->minimapStyle,
                settings.config->mapMode) == "live";
            interior::Request(renderExterior && cell->worldSpace ? cell->worldSpace->GetFormID() : 0,
                renderExterior ? (glance ? settings.preferences->glanceRange : settings.preferences->minimapRange) : 0,
                glance ? settings.preferences->glanceRealistic : settings.preferences->minimapRealistic);
            hud.world_ = world;
            const auto window = MapRegistry::Get().IsCountry(world) ? MapRegistry::Get().AtlasOffset(cell->worldSpace) : std::nullopt;
            const std::array frame{hud.affine_.worldLeft, hud.affine_.worldTop, world->mapW, world->mapH,
                                   window ? window->first : 0, window ? window->second : 0};
            changed |= std::exchange(hud.hudFrame_, frame) != frame;
            if (changed) { hud.PushWorld(*world); hud.PushPins(); }
        }
        if (changed) {
            // The minimap shows before the map or its settings were ever opened, and only those pushed these.
            PushAccent();
            PushConfig();
            hud.nextHudActors_ = hud.nextHudQuests_ = {};
            hud.trailWorld_ = nullptr;
            hud.doorInputs_ = {};
            hud.doors_.clear();
        }
        hud.open_ = fullInterior;
        if (auto floors = nlohmann::json{{"count", hud.floorCuts_.size() + 1}, {"shown", floor}}.dump(); floors != hud.lastFloors_) {
            hud.lastFloors_ = std::move(floors);
            model.Apply("setFloors", hud.lastFloors_);
        }
        hud.PushPlayer();
        const auto now = std::chrono::steady_clock::now();
        if (now >= hud.nextHudQuests_) {
            hud.nextHudQuests_ = now + std::chrono::seconds(1);
            if (fullInterior) PushStatus();
            auto markers = hud.interiorCell_ ? hud.InteriorMarkers() : nlohmann::json::array();
            auto entries = hud.EnumerateActivities(markers);
            if (!hud.interiorCell_ && settings.preferences->outdoorDoors) {
                auto doors = hud.OutdoorDoors(settings.preferences->outdoorDoorRange,
                    settings.config->layers.quests ? markers : nlohmann::json::array());
                // First, so quest targets draw over them.
                markers.insert(markers.begin(), doors.begin(), doors.end());
            }
            auto activities = nlohmann::json{{"world", hud.world_->id}, {"entries", entries}, {"markers", markers},
                {"missions", missions::Snapshot()}, {"challenges", challenges::Summary()}}.dump();
            if (activities != hud.lastActivities_) {
                hud.lastActivities_ = std::move(activities);
                model.Apply("setActivities", hud.lastActivities_);
            }
            hud.PushWaypoint();
            if (!hud.interiorCell_) {
                hud.PushDiscovery();
                if (settings.preferences->showTrail) hud.PushTrail();
            }
            hud.nextHudActors_ = {};
        }
        if (now >= hud.nextHudActors_) {
            hud.nextHudActors_ = now + std::chrono::milliseconds(100);
            auto actors = nlohmann::json{{"world", hud.world_->id}, {"actors", hud.EnumerateNearbyActors()}}.dump();
            if (actors != hud.lastActors_) {
                hud.lastActors_ = std::move(actors);
                model.Apply("setHudActors", hud.lastActors_);
            }
        }
    }

    void MapBridge::TagFloor(nlohmann::json& marker, float z) const {
        if (!floorCuts_.empty()) marker["floor"] = floors::FloorAt(floorCuts_, z);
    }

    void MapBridge::StepFloor(const std::string& step) {
        if (!open_ || !interiorView_) return;
        interior::StepFloor(step == "up" ? 1 : step == "down" ? -1 : 0);
    }

    nlohmann::json MapBridge::InteriorMarkers() {
        auto markers = nlohmann::json::array();
        auto* pipboy = RE::PipboyDataManager::GetSingleton();
        if (!pipboy) return markers;
        for (const auto& handle : pipboy->mapData.doorRefHandles) {
            const auto ref = handle.get();
            auto* cell = ref ? ref->GetParentCell() : nullptr;
            if (!cell || cell->GetFormID() != interiorCell_ || ref->IsDisabled() || ref->IsDeleted()) continue;
            const auto position = ref->GetPosition();
            double x = 0, y = 0;
            WorldToPx(position.x, position.y, x, y);
            markers.push_back({{"id", std::to_string(ref->GetFormID())}, {"name", PipboyGameString(ref->GetDisplayFullName())},
                {"sym", "fo4_Door"}, {"px", x}, {"py", y}, {"kind", "location"}, {"st", 2}, {"ft", false}});
            TagFloor(markers.back(), position.z);
        }
        return markers;
    }

    nlohmann::json MapBridge::OutdoorDoors(double radius, const nlohmann::json& markers) {
        auto* pipboy = RE::PipboyDataManager::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* playerCell = player ? player->GetParentCell() : nullptr;
        auto* root = MapRegistry::Get().WorldForPack(world_);
        if (!pipboy || !playerCell || !playerCell->worldSpace || !root) return nlohmann::json::array();
        // The game rebuilds this list each time the player enters a cell.
        const auto& handles = pipboy->mapData.doorRefHandles;
        outdoor_door::Inputs inputs{{}, player->GetPositionX(), player->GetPositionY(), radius};
        for (const auto& handle : handles) inputs.loaded.push_back(HandleValue(handle));
        if (outdoor_door::NeedsRescan(doorInputs_, inputs)) {
            doors_.clear();
            for (const auto& handle : handles) {
                const auto ref = handle.get();
                auto* cell = ref ? ref->GetParentCell() : nullptr;
                if (!cell || !cell->IsAttached() || cell->worldSpace != playerCell->worldSpace || ref->IsDisabled() || ref->IsDeleted() ||
                    !ref->extraList || !outdoor_door::InRange(inputs, ref->GetPositionX(), ref->GetPositionY())) continue;
                const auto* teleport = ref->extraList->GetByType<RE::ExtraTeleport>();
                const auto linked = teleport && teleport->teleportData ? teleport->teleportData->linkedDoor.get() : nullptr;
                const auto* linkedCell = linked ? linked->GetParentCell() : nullptr;
                if (!outdoor_door::LeadsElsewhere(linked ? linked->GetFormID() : 0, cell->GetFormID(), linkedCell ? linkedCell->GetFormID() : 0)) continue;
                double x = ref->GetPositionX(), y = ref->GetPositionY(), px = 0, py = 0;
                if (!ProjectToParentMap(cell->worldSpace, root, x, y)) continue;
                WorldToPx(x, y, px, py);
                if (!map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) continue;
                doors_.push_back({{HandleValue(handle), x, y}, {{"id", "door" + std::to_string(ref->GetFormID())},
                    {"name", PipboyGameString(ref->GetDisplayFullName())}, {"sym", "fo4_Door"}, {"px", px}, {"py", py},
                    {"kind", "location"}, {"st", 2}, {"ft", false}}});
            }
            doorInputs_ = std::move(inputs);
        }
        std::vector<outdoor_door::QuestTarget> targets;
        for (const auto& marker : markers) {
            const auto handle = marker.value("sourceHandle", 0U);
            if (handle == 0) continue;
            double x = 0, y = 0;
            PxToWorld(marker["px"], marker["py"], x, y);
            targets.push_back({handle, x, y, marker.value("sym", "") == "fo4_QuestDoor"});
        }
        auto shown = nlohmann::json::array();
        for (const auto& [door, marker] : doors_)
            if (!outdoor_door::ReplacedByQuest(door, targets)) shown.push_back(marker);
        return shown;
    }

    void MapBridge::ToggleInteriorMap() {
        if (!open_ || !interior::Available() || nukeTargetState_ == 1 || respawnActive_ || pick_.Active()) return;
        if (interiorView_) {
            if (!MapRegistry::Get().Current()) return;
            interiorView_ = false;
            PushPlayer();
            RefreshActivities();
        } else interiorView_ = true;
        Emit("setInteriorView", interiorView_ ? "true" : "false");
        UpdateHudMap();
    }

    void MapBridge::Toggle() {
        if (open_) Close();
        else Open();
    }

    bool MapBridge::PreparePipboyMap() {
        if (open_) return false;
        const auto* w = MapRegistry::Get().Current();
        if (!w || !ResolveTransform(w)) return false;
        world_ = w;
        pipboy_ = true;
        ++travelSession_;
        travelConfirmation_.Clear();
        travel_payment::Clear();
        fastTravelAllowedAtOpen_ = FastTravelAllowedNow();
        // The Pip-Boy has its own local map; FSM's interior view stays with the full-screen map.
        Emit("setInteriorAvailable", "false");
        Emit("setInteriorView", "false");
        PushMapPrefetch(*w);
        PushWorld(*w);
        PushLiveMarkers();
        PushAccent();
        PushConfig();
        PushMapPreferences();
        PushPins();
        if (!w->nativeDiscovery) PushDiscovery();
        PushWaypoint();
        PushNukeTargeting();
        PushPlayer();
        Emit("onShow", "");
        lastActivities_.clear();
        RefreshActivities();
        PushMapOverlays();
        return true;
    }

    void MapBridge::ClosePipboyMap() {
        if (!pipboy_) return;
        pipboy_ = false;
        ++travelSession_;
        travelConfirmation_.Clear();
        photos::Clear();
    }

    void MapBridge::LeaveMap() {
        if (open_) Close();
        else if (pipboy_) RE::UIMessageQueue::GetSingleton()->AddMessage(RE::PipboyMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide);
    }

    void MapBridge::RefreshSettings() {
        ReloadMarkerColors();
        PushAccent();
        PushConfig();
        PushMapPreferences();
        if (open_) return;
        const auto* world = MapRegistry::Get().Current();
        if (world && ResolveTransform(world)) {
            world_ = world;
            PushWorld(*world);
        } else Emit("setWorld", "{}");
    }

    void MapBridge::Open() {
        if (!fusionui::Available()) {
            RE::SendHUDMessage::ShowHUDMessage(i18n::Text("Map UI unavailable - see FusionMap.log").c_str(), nullptr, false, true);
            return;
        }
        travel_payment::Clear();
        ReloadMarkerColors();
        const MapPack* w = MapRegistry::Get().Current();
        interior::FollowFloor();
        interiorView_ = interior::Available();
        Emit("setInteriorAvailable", interiorView_ ? "true" : "false");
        if (!w && !interiorView_) return;
        Emit("setInteriorView", interiorView_ ? "true" : "false");
        world_ = w;
        if (w) {
            PushMapPrefetch(*w);
            if (!ResolveTransform(w)) return;
            PushWorld(*w);
            PushLiveMarkers();
        }
        fastTravelAllowedAtOpen_ = FastTravelAllowedNow();
        PushAccent();
        PushConfig();
        PushMapPreferences();
        if (w) {
            PushPins();
            if (!w->nativeDiscovery) PushDiscovery();
            PushWaypoint();
            PushNukeTargeting();
            PushPlayer();
        }
        if (!fusionui::Open(ui::MapClient::Get())) {
            spdlog::info("map: FusionUI refused open");
            return;
        }
        open_ = true;
        if (w) live::Expect(w->id);
        Emit("onShow", "");   // reset center-on-player
        Emit("setInputDevice", fusionui::ActiveDevice() == fusionui::Device::Gamepad ? "gamepad" : "keyboard");
        lastActivities_.clear();
        RefreshActivities();
        PushMapOverlays();
        if (interiorView_) UpdateHudMap();
    }

    RE::TESWorldSpace* MapBridge::LiveWorld(const std::string& pack) const {
        // Map mode culls the loaded cells and the player, so the world must not run under it.
        if (!open_ || !pausesGame_ || interiorView_ || !world_ || world_->id != pack || nukeTargetState_ == 1 ||
            MapRegistry::Get().IsCountry(world_)) return nullptr;
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        auto* ui = RE::UI::GetSingleton();
        if (!cell || !cell->IsExterior() || !ui || menurefs::IsOpen<RE::LoadingMenu>()) return nullptr;
        return MapRegistry::Get().WorldForPack(world_);
    }

    void MapBridge::Close() {
        ++travelSession_;
        travelConfirmation_.Clear();
        photos::Clear();
        if (nukeTargetState_ == 1) nukeTargetState_ = 3;
        // Closing the map any other way abandons the choice: Tales falls back to the nearest safe location.
        // Flags first: Tales answers the cancel by sending respawnClose back into this bridge.
        if (respawnActive_) {
            respawnActive_ = respawnOpenedMap_ = false;
            Emit("B21RespawnClose", nlohmann::json{{"sequence", respawnSequence_}}.dump());
            ReplyRespawn("respawnCancel", "cancel");
        }
        EndDestinationPick({}, false);
        if (open_) {
            Emit("onHide", "");
            fusionui::Close(ui::MapClient::Get());
        }
        // The window closes a frame or more later and draws nothing once open_ is off, so it must be off before the
        // live view goes: the drawn map would flash.
        open_ = false;
        live::Leave();
        interiorView_ = false;
        interior::FollowFloor();
        HudBridge().world_ = nullptr;
        Emit("setInteriorView", "false");
        if (!MapModel::Get().Snapshot().preferences->minimap) interior::Request(0);
    }

    bool MapBridge::BeginNukeTargetSelection(float radius) {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        if (!std::isfinite(radius) || radius <= 0.0F || nukeTargetState_ == 1 ||
            !cell || !MapRegistry::Get().Current()) return false;
        EndDestinationPick({}, false);
        // A missile silo is an interior: the map of the world outside it is offered.
        nukeTargetWorld_ = cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
        nukeTargetRadius_ = radius;
        nukeTargetState_ = 1;
        if (!open_) Open();
        else {
            if (world_ != MapRegistry::Get().Current()) ShowWorld(MapRegistry::Get().Current());
            PushNukeTargeting();
        }
        if (interiorView_) {
            interiorView_ = false;
            Emit("setInteriorView", "false");
        }
        if (!open_) nukeTargetState_ = 3;
        return open_;
    }

    RE::TESWorldSpace* MapBridge::NukeSelectionWorld() const {
        auto* root = MapRegistry::Get().WorldForPack(world_);
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        return cell && cell->worldSpace && MapRegistry::Get().MapRoot(cell->worldSpace) == root
            ? cell->worldSpace : root;
    }

    void MapBridge::ConfirmNukeTarget(double px, double py) {
        if (nukeTargetState_ != 1 || !open_ || !world_) return;
        if (!std::isfinite(px) || !std::isfinite(py) ||
            px < 0.0 || py < 0.0 || px > world_->mapW || py > world_->mapH) return;
        double wx = 0.0, wy = 0.0;
        PxToWorld(px, py, wx, wy);
        if (!std::isfinite(wx) || !std::isfinite(wy)) return;
        auto* root = MapRegistry::Get().WorldForPack(world_);
        if (!root) return;
        auto* targetWorld = NukeSelectionWorld();
        if (!targetWorld) return;
        for (const auto& [worldID, payload] : nukeMapData_) {
            auto* sourceWorld = RE::TESForm::GetFormByID<RE::TESWorldSpace>(worldID);
            if (MapRegistry::Get().MapRoot(sourceWorld) != root) continue;
            const auto data = nlohmann::json::parse(payload);
            for (const auto& polygon : data["exclusions"])
                if (map_overlay::Contains(polygon, wx, wy)) {
                    Emit("setMapNotice", i18n::Text("This target is in an excluded area."));
                    return;
                }
        }
        if (!ProjectFromParentMap(targetWorld, root, wx, wy)) return;
        nukeTargetWorld_ = targetWorld->GetFormID();
        nukeTargetWorldX_ = static_cast<float>(wx);
        nukeTargetWorldY_ = static_cast<float>(wy);
        nukeTargetState_ = 2;
        Close();
    }

    void MapBridge::CancelNukeTargetSelection() {
        if (nukeTargetState_ == 1) nukeTargetState_ = 3;
        Close();
    }

    void MapBridge::ResetNukeTargetSelection() {
        if (nukeTargetState_ == 1) Close();
        nukeTargetState_ = 0;
        nukeTargetWorld_ = 0;
        nukeTargetRadius_ = 0.0F;
        nukeTargetWorldX_ = 0.0F;
        nukeTargetWorldY_ = 0.0F;
    }

    std::uint32_t MapBridge::ActivateNukeLayer(RE::TESObjectREFR* center, float radius) {
        if (!center || radius <= 0.0F) return 0;
        auto* centerCell = center->GetParentCell();
        auto* world = centerCell ? centerCell->worldSpace : nullptr;
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* reEvalKeyword = data ? data->LookupForm<RE::BGSKeyword>(0x002EFE35, "SeventySix.esm") : nullptr;
        if (!data || !world || !reEvalKeyword) return 0;

        const double cx = center->GetPositionX();
        const double cy = center->GetPositionY();
        const double radiusSquared = static_cast<double>(radius) * radius;
        std::uint32_t enabled = 0;
        for (auto* cell : data->GetFormArray<RE::TESObjectCELL>()) {
            if (!cell || cell->worldSpace != world) continue;
            for (const auto& ptr : cell->references) {
                auto* ref = ptr.get();
                if (!ref || !ref->IsDisabled()) continue;
                const double dx = ref->GetPositionX() - cx;
                const double dy = ref->GetPositionY() - cy;
                if (dx * dx + dy * dy > radiusSquared) continue;
                auto* base = ref->GetObjectReference();
                auto* keywords = base ? base->As<RE::BGSKeywordForm>() : nullptr;
                if (!keywords || !keywords->HasKeyword(reEvalKeyword)) continue;
                ref->Enable(false);
                ++enabled;
            }
        }
        spdlog::info("nuke zone activated {} hidden ReEvalOnNuke references", enabled);
        return enabled;
    }

    bool MapBridge::BeginRespawnSelection(std::uint32_t sequence, std::uint32_t world, const nlohmann::json& choices,
                                          const nlohmann::json& labels, fusionframework::tales_map::ReplyFn reply) {
        auto* worldspace = RE::TESForm::GetFormByID<RE::TESWorldSpace>(world);
        const MapPack* pack = MapRegistry::Get().Current();
        auto* root = worldspace ? MapRegistry::Get().MapRoot(worldspace) : nullptr;
        if (!sequence || !reply || !choices.is_array() || choices.empty() || !pack || !root ||
            MapRegistry::Get().ForWorldspace(worldspace) != pack || nukeTargetState_ == 1) return false;
        EndDestinationPick({}, false);
        if (respawnActive_) EndRespawnSelection(respawnSequence_);
        const bool wasOpen = open_;
        if (!open_) Open();
        else if (world_ != pack) ShowWorld(pack);
        if (!open_ || world_ != pack) return false;
        interiorView_ = false;
        Emit("setInteriorView", "false");
        // The saved view may be at the other end of the map, with the choices off screen.
        Emit("centerPlayer", "");

        // Every valid choice is listed; only on-image ones get a marker.
        auto shown = nlohmann::json::array();
        for (const auto& choice : choices) {
            if (!choice.is_object() || !choice["id"].is_number_unsigned() || !choice["x"].is_number() || !choice["y"].is_number())
                continue;
            const auto id = choice["id"].get<std::uint32_t>();
            double x = choice["x"].get<double>(), y = choice["y"].get<double>();
            if (!id || !std::isfinite(x) || !std::isfinite(y)) continue;
            nlohmann::json entry{{"id", id}, {"name", choice.value("name", std::string{})}};
            double px = 0, py = 0;
            if (ProjectToParentMap(worldspace, root, x, y)) {
                WorldToPx(x, y, px, py);
                if (std::isfinite(px) && std::isfinite(py) && map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) {
                    entry["px"] = px;
                    entry["py"] = py;
                }
            }
            shown.push_back(std::move(entry));
        }
        if (shown.empty()) {
            if (!wasOpen) Close();
            return false;
        }
        respawnActive_ = true;
        respawnOpenedMap_ = !wasOpen;
        respawnSequence_ = sequence;
        respawnReply_ = reply;
        Emit("B21RespawnOpen", nlohmann::json{{"sequence", sequence}, {"choices", shown}, {"labels", labels}}.dump(
                                   -1, ' ', false, nlohmann::json::error_handler_t::replace));
        return true;
    }

    void MapBridge::EndRespawnSelection(std::uint32_t sequence) {
        if (!respawnActive_ || sequence != respawnSequence_) return;
        respawnActive_ = false;
        Emit("B21RespawnClose", nlohmann::json{{"sequence", sequence}}.dump());
        if (std::exchange(respawnOpenedMap_, false) && open_) Close();
    }

    // The contract's op plus the fields the Tales respawn handler already reads (operation, version, sequence).
    void MapBridge::ReplyRespawn(const char* op, const char* operation, std::optional<std::uint32_t> id) {
        if (!respawnReply_) return;
        nlohmann::json reply{{"op", op}, {"operation", operation}, {"version", fusionframework::tales_map::kVersion}, {"sequence", respawnSequence_}};
        if (id) reply["id"] = *id;
        respawnReply_(reply.dump().c_str());
    }

    void MapBridge::Respawn(const std::string& request) {
        if (!respawnActive_) return;
        const auto payload = nlohmann::json::parse(request, nullptr, false);
        if (!payload.is_object()) return;
        const auto op = payload.value("op", std::string{});
        if (op == "select" && payload["id"].is_number_unsigned()) ReplyRespawn("respawnSelect", "select", payload["id"].get<std::uint32_t>());
        else if (op == "cancel") ReplyRespawn("respawnCancel", "cancel");
    }

    void MapBridge::BeginDestinationPick(std::uint32_t sequence, const std::string& title, const std::string& label,
                                         routes::ReplyFn reply) {
        const auto refuse = [&](const char* reason) {
            spdlog::info("route pick {} cancelled: {}", sequence, reason);
            reply(routes::CancelledReply(sequence).c_str());
        };
        if (respawnActive_ || nukeTargetState_ == 1 || pipboy_) {
            refuse("the Pip-Boy or another map choice holds the map");
            return;
        }
        // The pick being replaced may have opened the map; closing it is now this one's job.
        bool opened = pick_.Active() && pickOpenedMap_;
        EndDestinationPick({}, false);
        const auto* current = MapRegistry::Get().Current();
        if (!open_) {
            Open();
            opened = open_;
        } else if (current && world_ != current) ShowWorld(current);
        if (!open_ || !world_) {
            if (opened && open_) Close();
            refuse("no map for the player's location");
            return;
        }
        if (interiorView_) {
            interiorView_ = false;
            Emit("setInteriorView", "false");
        }
        pick_.Begin(sequence, reply);
        pickOpenedMap_ = opened;
        Emit("setDestinationPick", nlohmann::json{{"active", true}, {"sequence", sequence},
            {"title", title.empty() ? i18n::Text("Plan route") : title}, {"label", label}}.dump(
                -1, ' ', false, nlohmann::json::error_handler_t::replace));
        spdlog::info("route pick {} open on {}", sequence, world_->id);
    }

    void MapBridge::WithdrawDestinationPick(std::uint32_t sequence) {
        if (!pick_.Withdraw(sequence)) return;
        Emit("setDestinationPick", nlohmann::json{{"active", false}, {"sequence", sequence}}.dump());
        if (std::exchange(pickOpenedMap_, false) && open_) Close();
        spdlog::info("route pick {} withdrawn", sequence);
    }

    void MapBridge::EndDestinationPick(const std::string& picked, bool closeMap) {
        const auto open = pick_.Finish();
        if (!open) return;
        Emit("setDestinationPick", nlohmann::json{{"active", false}, {"sequence", open->sequence}}.dump());
        const bool opened = std::exchange(pickOpenedMap_, false);
        const auto reply = picked.empty() ? routes::CancelledReply(open->sequence) : picked;
        open->reply(reply.c_str());
        spdlog::info("route pick {}: {}", open->sequence, reply);
        if (closeMap && opened && open_) Close();
    }

    void MapBridge::DestinationPick(const std::string& request) {
        if (!pick_.Active()) return;
        const auto payload = nlohmann::json::parse(request, nullptr, false);
        if (!payload.is_object()) return;
        const auto op = payload.value("op", std::string{});
        if (op == "cancel") {
            EndDestinationPick({}, true);
            return;
        }
        if (op != "confirm" || !open_ || !world_ || payload.value("world", std::string{}) != world_->id ||
            !payload["px"].is_number() || !payload["py"].is_number()) return;
        const double px = payload["px"], py = payload["py"];
        auto* root = MapRegistry::Get().WorldForPack(world_);
        if (!root || !map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) return;
        routes::Destination destination{root->GetFormID()};
        PxToWorld(px, py, destination.x, destination.y);
        if (!std::isfinite(destination.x) || !std::isfinite(destination.y)) return;
        const auto marker = payload.value("marker", std::string{});
        std::uint64_t id = 0;
        RE::TESWorldSpace* markerWorld = nullptr;
        if (!marker.empty() && std::from_chars(marker.data(), marker.data() + marker.size(), id, 16).ec == std::errc{}) {
            if (MapRegistry::Get().IsCountry(world_)) {
                if (const auto* place = CountryDestination(id)) {
                    destination.x = place->x * country::kCell;
                    destination.y = place->y * country::kCell;
                    destination.name = place->name;
                }
            } else if (auto* ref = FindMapMarker(*world_, static_cast<std::uint32_t>(id), markerWorld)) {
                double x = ref->GetPositionX(), y = ref->GetPositionY();
                if (ProjectToParentMap(markerWorld, root, x, y)) {
                    destination.x = x;
                    destination.y = y;
                    destination.z = ref->GetPositionZ();
                    destination.name = text::GameToUtf8(ref->GetMapMarkerData()->GetFullName());
                }
            }
        }
        EndDestinationPick(routes::PickedReply(pick_.Sequence(), destination), true);
    }

    void MapBridge::OnCloseRequested() {
        spdlog::info("map closed by the UI");
        Close();
    }

    void MapBridge::Travel(std::uint64_t id, bool ftAll, const std::string& expectedWorld, bool interior,
        std::uint32_t request, std::uint32_t quote, bool previewOnly) {
        if (!Active() || !world_ || world_->id != expectedWorld || nukeTargetState_ == 1) return;
        const auto* requestedWorld = world_;
        const bool nativeFO4 = world_ && world_->nativeDiscovery;
        const bool debugBypass = ftAll && DebugTogglesEnabled();
        // QueueFastTravel mutates heavy game state, so it runs on the game thread.
        fusionui::QueueGameTask([id, debugBypass, nativeFO4, requestedWorld, interior, request, quote, previewOnly, session = travelSession_] {
            auto& bridge = MapBridge::Get();
            if (!bridge.Active() || bridge.world_ != requestedWorld || bridge.nukeTargetState_ == 1 || bridge.travelSession_ != session) return;
            const auto reject = [&](const std::string& message) {
                if (!previewOnly) bridge.travelConfirmation_.Clear();
                const nlohmann::json response{{"request", request}, {"world", requestedWorld->id}, {"error", message}};
                bridge.Emit(previewOnly ? "setTravelPreview" : "setTravelQuote", response.dump().c_str());
            };
            const bool paid = bridge.paidTravel_ && !OnVertibird();
            if (previewOnly && !paid) return;
            auto* pc = RE::PlayerCharacter::GetSingleton();
            if (!pc || !MapRegistry::Get().Current()) { reject(i18n::Text("No eligible map for your current location.")); return; }
            if (!debugBypass) {
                if (!bridge.fastTravelAllowedAtOpen_) {
                    spdlog::info("Travel: fast travel disabled in this cell; refused");
                    reject(i18n::Text("Fast travel is unavailable here."));
                    return;
                }
                if (const auto refusal = previewOnly ? std::string{} : EngineFastTravelRefusal(pc); !refusal.empty()) {
                    spdlog::info("Travel: engine refused: {}", refusal);
                    reject(refusal);
                    return;
                }
            }

            RE::TESWorldSpace* targetWorld = nullptr;
            auto* mapRoot = MapRegistry::Get().WorldForPack(requestedWorld);
            if (!mapRoot) { reject(i18n::Text("This region is unavailable.")); return; }

            struct Way { double length; bool sameRegion; };
            const auto wayTo = [&](double targetX, double targetY) -> std::optional<Way> {
                RE::TESWorldSpace* playerWorld = nullptr;
                RE::NiPoint3 position;
                if (!MapRegistry::Get().PlayerMapPosition(playerWorld, position)) return std::nullopt;
                double x = position.x, y = position.y;
                const bool sameRegion = ProjectToParentMap(playerWorld, mapRoot, x, y);
                return Way{std::hypot(x - targetX, y - targetY), sameRegion};
            };
            // Empty when the player has to answer first, or only asked.
            const auto price = [&](double targetX, double targetY, std::uint64_t destination, const std::string& name) -> std::optional<int> {
                const auto way = wayTo(targetX, targetY);
                if (!way) {
                    reject(i18n::Text("Your travel distance could not be determined.")); return std::nullopt;
                }
                const bool discounted = travel_payment::HasTravelAgent(*pc);
                const int cost = travel_cost::Price(way->length, !way->sameRegion, discounted, bridge.travelCostMultiplier_);
                if (previewOnly) {
                    const nlohmann::json response{{"request", request}, {"world", requestedWorld->id}, {"cost", cost}};
                    bridge.Emit("setTravelPreview", response.dump().c_str());
                    return std::nullopt;
                }
                const auto caps = std::max<std::int64_t>(0, pc->GetGoldAmount());
                if (bridge.travelConfirmation_.Consume(quote, destination, cost) && caps >= cost) return cost;
                const auto token = bridge.travelConfirmation_.Offer(destination, cost);
                const nlohmann::json response{{"request", request}, {"world", requestedWorld->id},
                    {"quote", token}, {"cost", cost}, {"caps", caps}, {"discount", discounted ? 30 : 0},
                    {"differentRegion", !way->sameRegion}, {"name", name}};
                bridge.Emit("setTravelQuote", response.dump().c_str());
                return std::nullopt;
            };
            const auto depart = [&](RE::TESObjectREFR& destination, int cost, bool anywhere) {
                if (bridge.pipboy_ && cost == 0) {
                    // The Pip-Boy map's own FastTravel: PipboyManager queues the trip once the Pip-Boy has closed.
                    RE::PipboyManager::GetSingleton()->fastTravelLocation = destination.GetHandle();
                    bridge.LeaveMap();
                    return;
                }
                const bool fromPipboy = bridge.pipboy_;
                bridge.LeaveMap();   // unfocus/unpause before the engine queues travel

                if (!travel_payment::Queue(*pc, destination, cost, anywhere)) {
                    if (fromPipboy) {
                        RE::SendHUDMessage::ShowHUDMessage(i18n::Text("Travel could not start. No caps were spent.").c_str(), nullptr, false, true);
                        return;
                    }
                    bridge.Open();
                    bridge.Emit("setMapNotice", i18n::Text("Travel could not start. No caps were spent."));
                }
            };

            if (MapRegistry::Get().IsCountry(requestedWorld)) {
                const auto* atlas = TravelAtlas();
                const auto* place = CountryDestination(id);
                if (!place) { reject(i18n::Text("This destination is unavailable.")); return; }
                if (!debugBypass) {
                    if (!place->discovered) { reject(i18n::Text("Discover this location before fast traveling.")); return; }
                    if (!previewOnly && OnVertibird()) { reject(GameSettingRefusal("sNoFastTravelVertibirdExterior")); return; }
                    if (!previewOnly && !SurvivalAllows(pc, nullptr)) { reject(GameSettingRefusal("sNoFastTravelSurvivalMode")); return; }
                }
                const double x = place->x * country::kCell, y = place->y * country::kCell;
                const auto cost = paid ? price(x, y, id, place->name) : 0;
                if (!cost) return;
                if (auto* marker = RE::TESForm::GetFormByID<RE::TESObjectREFR>(atlas->destinationMarker(id))) {
                    spdlog::info("Travel: {} -> QueueFastTravel {:08X}", place->name, marker->GetFormID());
                    depart(*marker, *cost, true);
                    return;
                }
                const auto way = wayTo(x, y);
                const auto minutes = way ? travel_time::Estimator{}.Minutes(way->length) : std::nullopt;
                spdlog::info("Travel: {} without the game's fast travel, {:.0f} min", place->name, minutes.value_or(0));
                bridge.LeaveMap();
                if (atlas->travel(id, static_cast<float>(minutes.value_or(0)))) travel_payment::Charge(*pc, *cost);
                else RE::SendHUDMessage::ShowHUDMessage(i18n::Text("Travel could not start. No caps were spent.").c_str(), nullptr, false, true);
                return;
            }

            auto* target = FindMapMarker(*requestedWorld, static_cast<std::uint32_t>(id), targetWorld);
            if (!target) { reject(i18n::Text("This destination is unavailable.")); return; }
            auto* md = target->GetMapMarkerData();
            if (target->IsDisabled()) {
                spdlog::info("Travel: {:08X} disabled; refused", target->GetFormID());
                reject(i18n::Text("This destination is unavailable."));
                return;
            }

            if (nativeFO4) {
                // Native FO4: travel only to an enabled marker the player has discovered (CanTravelTo flag 0x02, set
                // by the engine on discovery), unless the ftAll debug switch is on. DLC and quest-gated markers
                // (Nuka-World, Far Harbor) ship travelable but stay enable-parented off until their quest.
                if (!debugBypass && !(MarkerFlags(md) & 0x02)) {
                    spdlog::info("Travel: {:08X} not travelable (fl={:#x}); refused",
                                 target->GetFormID(), MarkerFlags(md));
                    reject(i18n::Text("This destination is not available for fast travel."));
                    return;
                }
            } else {
                // Converted packs: gate on the proximity-discovery model, and force the
                // engine travel request directly. Do not mutate marker flags here: changing
                // converted refs can mark them for changeform serialization during travel.
                const auto state = DiscoveryTracker::Get().GetState(target->GetFormID());
                if (state < DiscoveryTracker::State::kDiscovered && !debugBypass) {
                    spdlog::info("Travel: {:08X} not discovered (state {}); refused",
                                 target->GetFormID(), static_cast<int>(state));
                    reject(i18n::Text("Discover this location before fast traveling."));
                    return;
                }
            }

            auto* destination = target;
            if (interior) {
                destination = InteriorTravelPoint(target);
                if (!destination) {
                    spdlog::warn("Travel: {:08X} has no interior travel point; refused", target->GetFormID());
                    reject(i18n::Text("This interior destination is unavailable."));
                    return;
                }
            }
            // In the Pip-Boy the real menu opened, which FPV already answered.
            if (!previewOnly && !bridge.pipboy_) PrepareFlyablePersonalVertibird(pc);
            if (!debugBypass && !previewOnly) {
                if (const auto refusal = VertibirdRefusal(pc, *destination); !refusal.empty()) {
                    spdlog::info("Travel: {:08X} unreachable by vertibird; refused", destination->GetFormID());
                    reject(refusal);
                    return;
                }
                // The list holds map markers, so check the marker even for an interior arrival point.
                if (!SurvivalAllows(pc, target)) {
                    spdlog::info("Travel: {:08X} not on Survival's travel list; refused", target->GetFormID());
                    reject(GameSettingRefusal("sNoFastTravelSurvivalMode"));
                    return;
                }
            }

            int cost = 0;
            if (paid) {
                double targetX = target->GetPositionX(), targetY = target->GetPositionY();
                // Unloaded persistent markers may have no attached parent cell.
                if (!ProjectToParentMap(targetWorld, mapRoot, targetX, targetY)) {
                    reject(i18n::Text("This destination could not be located.")); return;
                }
                const auto asked = price(targetX, targetY, destination->GetFormID(), text::GameToUtf8(md->GetFullName()));
                if (!asked) return;
                cost = *asked;
            }
            spdlog::info("Travel: {:08X} -> QueueFastTravel {:08X} (native={}, ftAll={}, interior={})",
                         target->GetFormID(), destination->GetFormID(), nativeFO4, debugBypass, interior);
            depart(*destination, cost, false);
        });
    }

    bool MapBridge::ShowWorld(const MapPack* world) {
        const auto* previous = world_;
        if (!world || !MapRegistry::Get().WorldForPack(world)) return false;
        if (!ResolveTransform(world)) {
            ResolveTransform(previous);
            return false;
        }
        world_ = world;
        ++travelSession_;
        travelConfirmation_.Clear();
        PushMapPrefetch(*world);
        PushWorld(*world);
        PushLiveMarkers();
        PushPins();
        if (!world->nativeDiscovery) PushDiscovery();
        PushWaypoint();
        PushPlayer();
        lastActivities_.clear();
        RefreshActivities();
        PushMapOverlays();
        PushNukeTargeting();
        spdlog::info("map region {} -> {}", previous ? previous->id : "<none>", world->id);
        return true;
    }

    void MapBridge::CycleWorld(int direction, const std::string& expectedWorld, const std::string& target) {
        if (!Active() || !world_ || world_->id != expectedWorld) return;
        const auto maps = MapRegistry::Get().AvailableMaps();
        if (!target.empty()) {
            for (const auto* pack : maps)
                if (pack->id == target && pack != world_) { ShowWorld(pack); return; }
            return;
        }
        if (direction != -1 && direction != 1) return;
        const auto found = std::find(maps.begin(), maps.end(), world_);
        if (found == maps.end() || maps.size() < 2) return;
        const auto count = static_cast<int>(maps.size());
        auto index = static_cast<int>(found - maps.begin());
        for (int step = 1; step < count; ++step) {
            index = (index + direction + count) % count;
            if (ShowWorld(maps[index])) return;
        }
    }

    void MapBridge::CenterPlayer() {
        if (!Active()) return;
        if (interiorView_) { UpdateHudMap(); Emit("centerPlayer", ""); return; }
        const auto* current = MapRegistry::Get().Current();
        if (!current) return;
        if (world_ != current && !ShowWorld(current)) return;
        PushPlayer();
        Emit("centerPlayer", "");
    }

    void MapBridge::PushStatus() {
        nlohmann::json status{{"calendar", nullptr}, {"caps", nullptr}, {"currentWeight", nullptr}, {"maxWeight", nullptr}, {"scrip", nullptr}};
        if (const auto* calendar = RE::Calendar::GetSingleton(); calendar &&
            calendar->gameYear && calendar->gameMonth && calendar->gameDay && calendar->gameHour) {
            const float year = calendar->gameYear->value, month = calendar->gameMonth->value;
            const float day = calendar->gameDay->value, hour = calendar->gameHour->value;
            if (std::isfinite(year) && year >= 0 && year <= 9999 && std::isfinite(month) && month >= 1 && month < 13 &&
                std::isfinite(day) && day >= 1 && day < 32 && std::isfinite(hour) && hour >= 0 && hour < 24) {
                // The game counts months from 1 and prints a "2" before the year: 287 is 2287.
                status["calendar"] = {{"year", static_cast<int>(year) + 2000}, {"month", static_cast<int>(month) - 1},
                    {"day", static_cast<int>(day)}, {"hour", static_cast<int>(hour)},
                    {"minute", static_cast<int>(hour * 60) % 60}, {"clock", hour * 60}};
            }
        }
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* currency = data ? data->LookupForm<RE::TESObjectMISC>(0x3F7410, "SeventySix.esm") : nullptr;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (player) {
            status["caps"] = std::max<std::int64_t>(0, player->GetGoldAmount());
            if (auto* values = RE::ActorValue::GetSingleton(); values && values->carryWeight) {
                const float weight = player->GetWeightInContainer();
                const float capacity = player->GetActorValue(*values->carryWeight);
                if (std::isfinite(weight) && std::isfinite(capacity)) {
                    status["currentWeight"] = std::max(0.0F, weight);
                    status["maxWeight"] = std::max(0.0F, capacity);
                }
            }
            if (MapModel::Get().Snapshot().preferences->characterInfo) AddCharacterInfo(status, *player);
        }
        if (currency && player) {
            std::uint32_t count = 0;
            if (auto* inventory = player->inventoryList) {
                RE::BSAutoReadLock guard{inventory->rwLock};
                for (const auto& item : inventory->data) if (item.object == currency) { count = item.GetCount(); break; }
            }
            status["scrip"] = count;
        }
        const auto json = status.dump();
        Emit("setMapStatus", json.c_str());
    }

    namespace {
        std::optional<std::pair<std::string, std::uint32_t>> RenderSource(RE::TESWorldSpace* world) {
            const auto* file = world ? world->GetFile(0) : nullptr;
            if (!file) return std::nullopt;
            return std::pair{std::string(file->GetFilename()), world->GetFormID() & (file->IsLight() ? 0xFFFu : 0xFFFFFFu)};
        }

        RE::TESWorldSpace* LandWorld(RE::TESWorldSpace* world) {
            for (int i = 0; world && i < 16; ++i) {
                auto* parent = world->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kLand);
                if (!parent || parent == world) break;
                world = parent;
            }
            return world;
        }

        // Marker ids parse as hex: without the "~", an id like "camp" would alias object_id 0xCA.
        nlohmann::json DynamicMarkerEntry(const dynmarkers::Marker& dyn, double px, double py) {
            // st 2 (discovered): a plugin marks what the player already knows (their vehicles, their camp), so it takes
            // the discovered colours; st 1 drew it muted grey. ft false keeps it off fast travel.
            return {{"name", dyn.label}, {"sym", map_marker::DynamicSymbol(dyn.id, dyn.icon)}, {"px", px}, {"py", py},
                    {"id", "~" + dyn.id}, {"st", 2}, {"ft", false}};
        }

        // A drawn world's whole-world render takes minutes the first time, so it starts when the player
        // arrives instead of at map open. The requests equal MapClient's, so the map picks up these jobs.
        // The terrain heights take seconds and the live map's camera height needs them, so every world reads them.
        void PrewarmWorld(const MapPack& w, const topo::Bounds& bounds) {
            const bool drawn = w.imageRel.starts_with(MapPackLoader::kDrawnPrefix);
            if (!drawn && !Config().liveMap) return;
            auto* world = MapRegistry::Get().WorldForPack(&w);
            if (const auto scene = drawn ? RenderSource(world) : std::nullopt)
                realistic::RequestWorld({w.worldspace, scene->first, scene->second, bounds});
            if (const auto land = RenderSource(LandWorld(world))) topo::RequestTerrain({w.worldspace, land->first, land->second, bounds});
        }
    }

    void MapBridge::OnLoadingDone() {
        MapHotkey::Register();
        MapRegistry::Get().ForgetMarkers();
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        auto* ws = (cell && cell->IsExterior()) ? cell->worldSpace : nullptr;
        const char* eid = cell && cell->IsInterior() ? "<interior>" :
            (ws && !ws->editorID.empty()) ? ws->editorID.c_str() : "<none>";
        const MapPack* w = MapRegistry::Get().Current();
        spdlog::info("worldspace now: {} (map={}, cell={:08X}, name={}, cached={})", eid,
            w ? w->id.c_str() : "<none>", cell ? cell->GetFormID() : 0,
            cell ? cell->GetFullName() : "<none>",
            player && player->cachedWorldspace ? player->cachedWorldspace->editorID.c_str() : "<none>");
        if (open_) Close();
        world_ = w;
        if (w) {
            PushMapPrefetch(*w);
            // The same bounds PushWorld gives the map: a pack calibrated from its WRLD has no affine of its own.
            if (!MapRegistry::Get().IsCountry(w) && ResolveTransform(w)) {
                topo::Bounds bounds;
                PxToWorld(0, 0, bounds.left, bounds.top);
                PxToWorld(w->mapW, w->mapH, bounds.right, bounds.bottom);
                PrewarmWorld(*w, bounds);
            }
        }
    }

    nlohmann::json MapBridge::EnumerateMarkers(const MapPack& w) {
        nlohmann::json arr = nlohmann::json::array();
        auto* mapRoot = MapRegistry::Get().WorldForPack(&w);
        if (!mapRoot) return arr;

        // Keep disabled native markers so Show All can reveal quest-gated locations.
        // Converted packs use proximity discovery because their converted engine flags are unreliable.
        const bool proximity = !w.nativeDiscovery;
        const bool logEach = Config().showDebugToggles;
        auto* pipboy = RE::PipboyDataManager::GetSingleton();

        double playerWorldX = 0.0, playerWorldY = 0.0;
        bool havePlayerPosition = false;
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            RE::TESWorldSpace* playerWorld = nullptr;
            RE::NiPoint3 position;
            const bool positioned = MapRegistry::Get().PlayerMapPosition(playerWorld, position);
            playerWorldX = position.x;
            playerWorldY = position.y;
            havePlayerPosition = positioned &&
                ProjectToParentMap(playerWorld, mapRoot, playerWorldX, playerWorldY);
        }

        const enemy_level::Reader levels;
        // The HUD's own bridge shows no travel times.
        std::optional<travel_time::Estimator> travelTime;
        if (!hud_) travelTime.emplace();

        int total = 0, included = 0;
        std::set<std::uint32_t> workshopMarkers;
        std::unordered_map<std::uint32_t, RE::BGSLocation*> markerLocations;
        std::unordered_map<std::string_view, RE::BGSLocation*> topLocations;  // children of the world's root, by name
        std::unordered_map<std::uint32_t, std::size_t> markerIndex;
        std::vector<std::tuple<std::size_t, std::uint32_t, std::string_view>> townIconMarkers;
        if (auto* data = RE::TESDataHandler::GetSingleton()) {
            std::vector<RE::BGSKeyword*> workshopKeywords;
            for (auto* keyword : data->GetFormArray<RE::BGSKeyword>()) {
                if (keyword && (keyword->formEditorID == "LocTypeWorkshop" || keyword->formEditorID == "LocTypeWorkshopSettlement"))
                    workshopKeywords.push_back(keyword);
            }
            for (auto* location : data->GetFormArray<RE::BGSLocation>()) {
                if (!location) continue;
                const auto marker = location->worldLocMarker.get();
                if (marker) markerLocations.emplace(marker->GetFormID(), location);
                if (location->parentLoc && !location->parentLoc->parentLoc)
                    topLocations.emplace(RE::TESFullName::GetFullName(*location), location);
                if (marker && std::any_of(workshopKeywords.begin(), workshopKeywords.end(),
                    [&](auto* keyword) { return location->HasKeyword(keyword); })) workshopMarkers.insert(marker->GetFormID());
            }
        }
        // The markers in the country's own worldspaces only stand for the part the player is in, and Fusion World names them all.
        const auto mapWorlds = MapRegistry::Get().IsCountry(&w) ? std::vector<RE::TESWorldSpace*>{} : w.nativeDiscovery ? MapWorldspaces(mapRoot) :
            std::vector<RE::TESWorldSpace*>{mapRoot};
        for (auto* markerWorld : mapWorlds) {
            auto* cell = markerWorld->persistentCell;
            if (!cell) continue;
            for (const auto& ptr : cell->references) {
                RE::TESObjectREFR* ref = ptr.get();
                if (!ref) continue;
                auto* md = ref->GetMapMarkerData();
                if (!md) continue;
                const char* nm = md->GetFullName();
                if (!nm || !*nm) continue;  // unnamed (doors, runtime markers): not world-map locations

                const std::uint32_t objid = ref->GetFormID() & 0xFFFFFF;
                const std::uint8_t  fl = MarkerFlags(md);
                const bool disabled = ref->IsDisabled();   // enable-parented (DLC/quest-gated) until enabled
                bool pipboyVisible = false;
                if (pipboy) {
                    const auto it = pipboy->mapData.travelLocationsMarkers.find(md);
                    if (it != pipboy->mapData.travelLocationsMarkers.end()) {
                        pipboyVisible = PipboyMemberInteger(it->second, "Visible").value_or(0) != 0;
                    }
                }
                ++total;

                if (logEach)
                    spdlog::info("  marker {:06X} fl={:#04x} orig={:#04x} pip={} dis={} type={:2} name={}",
                                 objid, fl, MarkerOrigFlags(md), pipboyVisible ? 1 : 0,
                                 disabled ? 1 : 0, MarkerType(md), nm);

                double worldX = ref->GetPositionX();
                double worldY = ref->GetPositionY();
                if (!ProjectToParentMap(markerWorld, mapRoot, worldX, worldY)) continue;
                ++included;

                double px = 0.0, py = 0.0;
                WorldToPx(worldX, worldY, px, py);
                const std::string sym = MarkerSym(ref, md);

                char idhex[12];
                std::snprintf(idhex, sizeof(idhex), "%X", objid);

                nlohmann::json entry{
                    {"name", text::GameToUtf8(nm)},
                    {"sym", sym},
                    {"px", px}, {"py", py},
                    {"id", idhex},
                };
                if (workshopMarkers.contains(ref->GetFormID())) entry["workshop"] = true;
                if (auto* point = InteriorTravelPoint(ref)) entry["interior"] = InteriorTravelName(point);
                const auto favoriteKey = FavoriteKey(ref);
                if (!favoriteKey.empty()) entry["favorite_key"] = favoriteKey;
                if (!proximity) {
                    entry["disabled"] = disabled;
                    const bool travelable = (fl & 0x02) != 0;   // CanTravelTo
                    entry["st"] = map_marker::ResolveLocationState(
                        (fl & 0x01) != 0, pipboyVisible, travelable);
                    entry["ft"] = travelable;
                } else if (pipboyVisible) {
                    entry["st"] = map_marker::ResolveLocationState(false, true, false);
                }
                if (const auto level = levels.At(*markerWorld, enemy_level::CellOf(ref->GetPositionX()), enemy_level::CellOf(ref->GetPositionY())))
                    entry["enemy_level"] = *level;
                if (havePlayerPosition) entry["distance"] = std::hypot(playerWorldX - worldX, playerWorldY - worldY);
                if (travelTime)
                    if (const auto minutes = travelTime->Minutes(*ref, markerWorld); minutes && SurvivalAllows(RE::PlayerCharacter::GetSingleton(), ref))
                        entry["travel_min"] = *minutes;
                markerIndex.emplace(ref->GetFormID(), arr.size());
                if (view::ClassifyLocation(view::Marker{.sym = sym}) == "towns") townIconMarkers.emplace_back(arr.size(), ref->GetFormID(), nm);
                arr.push_back(std::move(entry));
            }
        }

        // A town icon marks a place in a town, not always the town itself (Salem's Museum of Witchcraft), so the
        // name comes from the top location above it and goes on that location's own marker.
        std::set<RE::BGSLocation*> towns;
        for (const auto& [index, formID, name] : townIconMarkers) {
            RE::BGSLocation* location = nullptr;
            if (const auto it = markerLocations.find(formID); it != markerLocations.end()) location = it->second;
            else if (const auto top = topLocations.find(name); top != topLocations.end()) location = top->second;
            if (!location) {
                // Converted worldspaces have no location tree: there the town icon is the town.
                if (proximity) arr[index]["town"] = arr[index]["name"];
                continue;
            }
            while (location->parentLoc && location->parentLoc->parentLoc) location = location->parentLoc;
            if (towns.contains(location)) continue;
            std::size_t target = index;
            if (const auto own = location->worldLocMarker.get())
                if (const auto it = markerIndex.find(own->GetFormID()); it != markerIndex.end()) target = it->second;
            // A location whose marker has another name is no town (Barney's Bunker's marker is the Rook Family House).
            const auto townName = text::GameToUtf8(std::string(RE::TESFullName::GetFullName(*location)).c_str());
            if (townName.empty() || arr[target]["name"] != townName) continue;
            arr[target]["town"] = townName;
            towns.insert(location);
        }

        if (MapRegistry::Get().IsCountry(&w)) {
            for (const auto& place : CountryDestinations()) {
                const double x = place.x * country::kCell, y = place.y * country::kCell;
                double px = 0, py = 0;
                WorldToPx(x, y, px, py);
                if (!map_overlay::InBounds(px, py, w.mapW, w.mapH)) continue;
                // Longer than the id of a reference, so nothing takes it for one.
                nlohmann::json entry{{"name", place.name}, {"sym", TypeToSym(place.marker)}, {"px", px}, {"py", py},
                    {"id", std::format("{:016X}", place.key)}, {"st", place.discovered ? 2 : 1}, {"ft", place.discovered}};
                if (havePlayerPosition) {
                    const double distance = std::hypot(playerWorldX - x, playerWorldY - y);
                    entry["distance"] = distance;
                    if (travelTime && place.discovered && SurvivalAllows(RE::PlayerCharacter::GetSingleton(), nullptr))
                        if (const auto minutes = travelTime->Minutes(distance)) entry["travel_min"] = *minutes;
                }
                arr.push_back(std::move(entry));
            }
            for (const auto& label : TravelAtlas() ? std::span<const FusionWorld_Label>{} : CountryLabels()) {
                if (label.kind != FusionWorld_Place) continue;
                double px = 0, py = 0;
                WorldToPx(label.x * country::kCell, label.y * country::kCell, px, py);
                if (!map_overlay::InBounds(px, py, w.mapW, w.mapH)) continue;
                // Not a hex id, which would name a reference, nor a "~" one, which only lasts until the first live update.
                arr.push_back({{"name", label.name}, {"sym", "fo4_Landmark"}, {"px", px}, {"py", py},
                    {"id", std::format("place:{}:{}", std::lround(label.x * country::kCell), std::lround(label.y * country::kCell))},
                    {"st", 2}, {"ft", false}});
            }
        }

        int questTotal = 0, questIncluded = 0;
        if (pipboy && world_ == MapRegistry::Get().Current()) {
            std::uint32_t questOrdinal = 0;
            const auto appendQuestMarker = [&](RE::ObjectRefHandle handle,
                                               RE::PipboyObject* markerObject) {
                const std::uint32_t rawHandle = HandleValue(handle);
                if (rawHandle == 0 || !markerObject) return false;

                const auto visible = PipboyMemberInteger(markerObject, "Visible");
                if (visible && *visible == 0) return false;

                auto refPtr = handle.get();
                RE::TESObjectREFR* ref = refPtr.get();
                auto worldX = PipboyMemberNumber(markerObject, "X");
                auto worldY = PipboyMemberNumber(markerObject, "Y");
                PlaceTarget(ref, mapRoot, worldX, worldY);
                if (!worldX || !worldY || !std::isfinite(*worldX) || !std::isfinite(*worldY)) return false;

                double px = 0.0, py = 0.0;
                WorldToPx(*worldX, *worldY, px, py);

                char idhex[32];
                std::snprintf(idhex, sizeof(idhex), "q%X_%u", rawHandle, questOrdinal++);
                const std::string symbol = QuestMarkerSymbol(markerObject, "fo4_Quest", ref);
                arr.push_back({
                    {"name", QuestMarkerName(markerObject, ref)},
                    {"sym", symbol},
                    {"px", px}, {"py", py},
                    {"id", idhex},
                    {"st", 1},
                    {"ft", false},
                    {"kind", "quest"},
                });
                if (Config().showDebugToggles) {
                    spdlog::info("  quest target handle={:08X} world=({:.1f},{:.1f}) px=({:.1f},{:.1f}) sym={}",
                                 rawHandle, *worldX, *worldY, px, py, symbol);
                }
                return true;
            };

            for (const auto& pair : pipboy->mapData.worldQuestMarkers) {
                ++questTotal;
                if (appendQuestMarker(pair.first, pair.second)) {
                    ++questIncluded;
                }
            }
        }

        // Markers other plugins registered carry live world coords, not a FormID, so they also work on a proximity
        // pack, whose baked markers.js cannot describe something that moves. ProjectToParentMap filters by
        // worldspace too: false when the marker's world doesn't reach this map's root; a child world folds onto the
        // parent map.
        int dynamicIncluded = 0, dynamicMerged = 0;
        mergedDynamic_.clear();
        for (const auto& dyn : dynmarkers::All()) {
            auto* markerWorld = RE::TESForm::GetFormByID<RE::TESWorldSpace>(dyn.worldspaceFormID);
            if (!markerWorld) continue;
            double worldX = dyn.x;
            double worldY = dyn.y;
            if (!ProjectToParentMap(markerWorld, mapRoot, worldX, worldY)) continue;

            double px = 0.0, py = 0.0;
            WorldToPx(worldX, worldY, px, py);
            const std::string symbol = map_marker::DynamicSymbol(dyn.id, dyn.icon);
            const bool ownedSymbol = map_marker::IsOwnedDynamicSymbol(symbol);
            if (map_marker::MergeDynamicLocation(arr, dyn.label, px, py,
                                                 ownedSymbol ? symbol : "")) {
                ++dynamicMerged;
                mergedDynamic_.insert(dyn.id);
                continue;
            }
            arr.push_back(DynamicMarkerEntry(dyn, px, py));
            ++dynamicIncluded;
        }

        spdlog::info("enumerated {}: {} named markers, {} included from {} map worldspace(s) ({}), {} quest marker(s) included from {} world target(s)",
                     w.id, total, included, mapWorlds.size(), proximity ? "proximity" : "native", questIncluded, questTotal);
        if (dynamicIncluded)
            spdlog::info("  plus {} dynamic marker(s) registered by other plugins", dynamicIncluded);
        if (dynamicMerged)
            spdlog::info("  merged {} dynamic marker(s) with their native locations", dynamicMerged);
        return arr;
    }

    nlohmann::json MapBridge::EnumerateWorkshops() {
        using namespace RE::BSScript;
        auto entries = nlohmann::json::array();
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* vm = Internal::VirtualMachine::GetSingleton();
        auto* root = MapRegistry::Get().WorldForPack(world_);
        auto* parent = data ? data->LookupForm<RE::TESQuest>(0x02058E, "Fallout4.esm") : nullptr;
        // Settlements stay on their own worlds' maps.
        if (!vm || !root || !parent || MapRegistry::Get().IsCountry(root)) return entries;
        std::set<std::uint32_t> attacked;
        std::uint32_t aliasType = 0;
        if (vm->GetTypeIDForScriptObject("ReferenceAlias", aliasType)) {
            for (auto* quest : data->GetFormArray<RE::TESQuest>()) {
                if (!quest || !(quest->data.flags & 1) || (quest->data.flags & 0x42)) continue;
                RE::BSTSmartPointer<Object> attack;
                const auto questHandle = vm->GetObjectHandlePolicy().GetHandleForObject(GetVMTypeID<RE::TESQuest>(), quest);
                vm->FindBoundObject(questHandle, "WorkshopAttackScript", true, attack, false);
                if (!attack) continue;
                const auto* start = attack->GetProperty("attackStartStage"), *done = attack->GetProperty("attackDoneStage");
                const auto* alias = attack->GetProperty("WorkshopAlias");
                if (!start || !done || !start->is<std::int32_t>() || !done->is<std::int32_t>() ||
                    !view::WorkshopAttackActive(true, quest->currentStage, get<std::int32_t>(*start), get<std::int32_t>(*done)) ||
                    !alias || !alias->is<Object>()) continue;
                const auto object = get<Object>(*alias);
                auto* referenceAlias = object ? static_cast<RE::BGSRefAlias*>(object->Resolve(aliasType)) : nullptr;
                if (!referenceAlias || !referenceAlias->owningQuest) continue;
                const auto reference = referenceAlias->owningQuest->GetAliasedRef(referenceAlias->aliasID);
                if (const auto ref = reference.get()) attacked.insert(ref->GetFormID());
            }
        }
        RE::BSTSmartPointer<Object> script;
        const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(GetVMTypeID<RE::TESQuest>(), parent);
        vm->FindBoundObject(handle, "WorkshopParentScript", true, script, false);
        const auto* value = script ? script->GetProperty("Workshops") : nullptr;
        if (!value || !value->is<Array>()) return entries;
        const auto array = get<Array>(*value);
        if (!array) return entries;
        std::vector<RE::BSTSmartPointer<Object>> workshops;
        {
            RE::BSAutoLock<RE::BSSpinLock> guard(array->elementsLock);
            for (const auto& item : *array) if (item.is<Object>()) workshops.push_back(get<Object>(item));
        }
        std::set<std::uint32_t> seen;
        for (const auto& workshop : workshops) {
            auto* ref = workshop ? static_cast<RE::TESObjectREFR*>(workshop->Resolve(GetVMTypeID<RE::TESObjectREFR>())) : nullptr;
            if (!ref || ref->IsDisabled() || !seen.insert(ref->GetFormID()).second) continue;
            const auto* mapValue = workshop->GetProperty("myMapMarker");
            const auto mapObject = mapValue && mapValue->is<Object>() ? get<Object>(*mapValue) : nullptr;
            auto* mapRef = mapObject ? static_cast<RE::TESObjectREFR*>(mapObject->Resolve(GetVMTypeID<RE::TESObjectREFR>())) : nullptr;
            const auto* locationValue = workshop->GetProperty("myLocation");
            const auto locationObject = locationValue && locationValue->is<Object>() ? get<Object>(*locationValue) : nullptr;
            auto* location = locationObject ? static_cast<RE::BGSLocation*>(locationObject->Resolve(GetVMTypeID<RE::BGSLocation>())) : ref->GetCurrentLocation();
            auto name = location ? PipboyGameString(location->GetFullName()) : std::string{};
            if (name.empty() && mapRef && mapRef->GetMapMarkerData()) name = PipboyGameString(mapRef->GetMapMarkerData()->GetFullName());
            if (name.empty()) continue;
            RE::NiPointer<RE::TESObjectREFR> locationMarker;
            auto* anchor = mapRef ? mapRef : ref;
            auto* cell = anchor->GetParentCell();
            // Interior homes use their location's exterior marker, which may belong to a parent location.
            for (auto* loc = location; (!cell || cell->IsInterior()) && loc; loc = loc->parentLoc) {
                locationMarker = loc->worldLocMarker.get();
                if (locationMarker) { anchor = locationMarker.get(); cell = anchor->GetParentCell(); }
            }
            if (!cell || !cell->IsExterior()) continue;
            double x = anchor->GetPositionX(), y = anchor->GetPositionY(), px = 0, py = 0;
            if (!ProjectToParentMap(cell->worldSpace, root, x, y)) continue;
            WorldToPx(x, y, px, py);
            if (!world_ || !map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) continue;
            nlohmann::json entry{{"id", "workshop" + std::to_string(ref->GetFormID())}, {"kind", "workshop"},
                {"name", name}, {"sym", "fo4_Settlement"}, {"px", px}, {"py", py}, {"underAttack", attacked.contains(ref->GetFormID())}};
            auto* markerRef = mapRef && mapRef->GetMapMarkerData() ? mapRef : anchor;
            if (auto* markerData = markerRef->GetMapMarkerData()) {
                char id[12]; std::snprintf(id, sizeof(id), "%X", markerRef->GetFormID() & 0xFFFFFF);
                entry["markerId"] = id;
                entry["sym"] = MarkerSym(markerRef, markerData);
                entry["discovered"] = world_->nativeDiscovery ? (MarkerFlags(markerData) & 0x02) != 0 :
                    DiscoveryTracker::Get().GetState(markerRef->GetFormID()) >= DiscoveryTracker::State::kDiscovered;
            }
            const auto* owned = workshop->GetProperty("OwnedByPlayer");
            if (owned && owned->is<bool>()) entry["owned"] = get<bool>(*owned);
            if (location) entry["location"] = location->GetFormID();
            auto stats = nlohmann::json::object();
            const std::pair<const char*, std::uint32_t> values[] = {
                {"population", 0x12723E}, {"happiness", 0x129157}, {"food", 0x331},
                {"water", 0x332}, {"defense", 0x333}, {"beds", 0x334}, {"power", 0x32E}};
            for (const auto& [key, form] : values) {
                auto* av = data->LookupForm<RE::ActorValueInfo>(form, "Fallout4.esm");
                if (!av) continue;
                const float rating = ref->GetActorValue(*av);
                if (std::isfinite(rating)) stats[key] = std::max(0.0F, rating);
            }
            entry["stats"] = std::move(stats);
            entries.push_back(std::move(entry));
        }
        return entries;
    }

    // The Pip-Boy data has no supply lines; the menu builds them from the caravan links, so read those.
    nlohmann::json MapBridge::EnumerateSupplyLines(const nlohmann::json& workshops) {
        nlohmann::json result{
            {"lines", nlohmann::json::array()},
            {"points", nlohmann::json::array()},
        };
        auto* root = MapRegistry::Get().WorldForPack(world_);
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* caravan = data ? data->LookupForm<RE::BGSKeyword>(0x061C0C, "Fallout4.esm") : nullptr;  // WorkshopCaravanKeyword
        if (!root || !caravan || MapRegistry::Get().IsCountry(root)) return result;
        static REL::Relocation<bool (*)(RE::BGSKeyword&, RE::BSTArray<RE::BSTTuple<std::uint32_t, std::uint32_t>>&)> linkedLocations{
            ids::LocationGetLinkedLocations};
        RE::BSTArray<RE::BSTTuple<std::uint32_t, std::uint32_t>> links;
        linkedLocations(*caravan, links);

        const auto pointAt = [&](std::uint32_t locationId) -> std::optional<std::pair<double, double>> {
            // A location's own marker can sit at another settlement: Outpost Zimonja's is Abernathy Farm's.
            for (const auto& workshop : workshops)
                if (workshop.value("location", 0u) == locationId) return std::pair{workshop["px"].get<double>(), workshop["py"].get<double>()};
            auto* location = RE::TESForm::GetFormByID<RE::BGSLocation>(locationId);
            const auto marker = location ? location->worldLocMarker.get() : nullptr;
            if (!marker) return std::nullopt;
            double x = marker->GetPositionX(), y = marker->GetPositionY();
            if (!ProjectToParentMap(marker->GetWorldSpace(), root, x, y)) return std::nullopt;
            double px = 0.0, py = 0.0;
            WorldToPx(x, y, px, py);
            return std::pair{px, py};
        };

        std::set<std::pair<std::uint32_t, std::uint32_t>> seen;
        std::set<std::pair<double, double>> points;
        for (const auto& link : links) {
            const auto key = std::minmax(link.first, link.second);
            if (key.first == key.second || !seen.insert(key).second) continue;
            const auto a = pointAt(key.first), b = pointAt(key.second);
            if (!a || !b) continue;
            result["lines"].push_back({
                {"a", {{"px", a->first}, {"py", a->second}}},
                {"b", {{"px", b->first}, {"py", b->second}}},
            });
            points.insert(*a);
            points.insert(*b);
        }
        for (const auto& [px, py] : points) result["points"].push_back({{"px", px}, {"py", py}});

        spdlog::info("enumerated {} supply line(s) across {} workshop marker(s)",
                     result["lines"].size(), result["points"].size());
        return result;
    }

    void MapBridge::PushMapPrefetch(const MapPack& w) {
        const nlohmann::json j{{"id", w.id}, {"image", w.imageRel}};
        Emit("prefetchWorld", j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace).c_str());
    }

    void MapBridge::PushWorld(const MapPack& w) {
        const auto markerStyle = LoadMarkerStyleSettings(w);
        double left, top, right, bottom;
        PxToWorld(0, 0, left, top);
        PxToWorld(w.mapW, w.mapH, right, bottom);
        // map_w/map_h size the (possibly non-square) view; image is the view-relative path.
        nlohmann::json j{
            {"id", w.id}, {"worldspace", w.worldspace}, {"title", w.title}, {"image", w.imageRel},
            {"map_w", w.mapW}, {"map_h", w.mapH},
            {"world_bounds", {{"left", left}, {"top", top}, {"right", right}, {"bottom", bottom}}},
            {"marker_scale", markerStyle.scale},
            {"marker_colorize", markerStyle.colorize}, {"marker_color_set", markerStyle.colorSet},
            {"marker_default_scale", w.markerScale},
            {"marker_settings_key", w.worldspace},
            {"saved_view", map_view::Load(UiSettingsPath(), w.id)},
        };
        if (!markerStyle.color.empty()) j["marker_color"] = markerStyle.color;
        auto* sceneWorld = MapRegistry::Get().WorldForPack(&w);
        if (const auto scene = RenderSource(sceneWorld)) {
            j["scene_plugin"] = scene->first;
            j["scene_object"] = scene->second;
        }
        if (const auto land = RenderSource(LandWorld(sceneWorld))) {
            j["terrain_plugin"] = land->first;
            j["terrain_object"] = land->second;
        }
        if (!w.markerColor.empty()) j["marker_default_color"] = w.markerColor;
        if (!w.nukeImageRel.empty()) j["nuke_image"] = w.nukeImageRel;
        // Markers are always live-enumerated from the worldspace's persistent cell. has_baked marks a pack whose
        // markers.js overrides object_id -> icon symbol, so live markers keep the pack's own icons.
        j["markers"] = EnumerateMarkers(w);
        auto regions = ReadMapRegions(MapRegistry::Get().WorldForPack(&w));
        regions.insert(regions.end(), w.regions.begin(), w.regions.end());
        for (auto& region : regions)
            for (auto& polygon : region.polygons)
                for (auto& [x, y] : polygon) WorldToPx(x, y, x, y);
        j["region_labels"] = nlohmann::json::array();
        for (const auto& label : view::BuildRegionLabels(regions, w.mapW, w.mapH))
            j["region_labels"].push_back({{"name", label.name}, {"px", label.px}, {"py", label.py}});
        j["workshops"] = EnumerateWorkshops();
        j["favorites"] = LoadFavoriteSettings(w);
        j["supply_lines"] = EnumerateSupplyLines(j["workshops"]);
        j["has_baked"] = w.hasBakedMarkers;
        j["player_world"] = world_ == MapRegistry::Get().Current();
        j["available_maps"] = nlohmann::json::array();
        const auto connected = MapRegistry::Get().Regions();
        const auto count = connected.size();
        for (const auto* pack : MapRegistry::Get().AvailableMaps()) {
            auto& entry = j["available_maps"].emplace_back(nlohmann::json{{"id", pack->id}, {"title", pack->title}});
            if (MapRegistry::Get().IsCountry(pack)) {
                const auto* atlas = fusionframework::api::Find<FusionWorld_Api>(kFusionWorldApi);
                ui::CountryTiles::Get().SetSource(atlas->drawMap);
                entry["image"] = pack->imageRel;
                j["towns"] = nlohmann::json::array();
                for (const auto& label : CountryLabels())
                    if (label.kind != FusionWorld_Place)
                        j["towns"].push_back({{"name", label.name}, {"x", label.x}, {"y", -label.y}, {"size", label.kind - FusionWorld_Hamlet}});
                continue;
            }
            auto* root = count ? MapRegistry::Get().WorldForPack(pack) : nullptr;
            if (!root) continue;
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto& r = connected[i];
                if (root->GetFormID() != r.world) continue;
                MapBridge projection;
                projection.world_ = pack;
                if (!projection.ResolveTransform(pack)) break;
                if (const auto land = RenderSource(LandWorld(root))) {
                    entry.update({{"terrain_world", pack->worldspace}, {"terrain_plugin", land->first}, {"terrain_object", land->second},
                                  {"west", r.west * 4096.}, {"north", r.north * 4096.},
                                  {"east", r.east * 4096.}, {"south", r.south * 4096.}});
                }
                double x0, y0, x1, y1;
                projection.WorldToPx(r.west * 4096., r.north * 4096., x0, y0);
                projection.WorldToPx(r.east * 4096., r.south * 4096., x1, y1);
                entry.update({{"image", pack->imageRel}, {"left", r.x + r.west}, {"right", r.x + r.east},
                              {"top", -r.y - r.north}, {"bottom", -r.y - r.south},
                              {"u0", x0 / pack->mapW}, {"v0", y0 / pack->mapH},
                              {"u1", x1 / pack->mapW}, {"v1", y1 / pack->mapH}});
                break;
            }
        }
        if (MapRegistry::Get().IsCountry(&w)) {
            for (const auto& map : j["available_maps"]) {
                if (!map.contains("left")) continue;
                double px = 0, py = 0;
                WorldToPx((map["left"].get<double>() + map["right"].get<double>()) / 2 * country::kCell,
                          -(map["top"].get<double>() + map["bottom"].get<double>()) / 2 * country::kCell, px, py);
                j["region_labels"].push_back({{"name", map["title"]}, {"px", px}, {"py", py}});
            }
            if (hud_) j["local_x"] = hudFrame_[4], j["local_y"] = hudFrame_[5];
        }
        // Replace: a stray non-UTF-8 byte in a marker name must not throw.
        const std::string s = j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        Emit("setWorld", s.c_str());
        if (!hud_) { PushTrail(); PushFog(); PushEnemyLevels(); }
    }

    nlohmann::json MapBridge::EnumerateActivities(nlohmann::json& markers) {
        using namespace RE::BSScript;
        auto entries = nlohmann::json::array();
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* pipboy = RE::PipboyDataManager::GetSingleton();
        auto* vm = Internal::VirtualMachine::GetSingleton();
        auto* root = MapRegistry::Get().WorldForPack(world_);
        const auto tales = GetModuleHandleW(L"B21_TalesFromAppalachia.dll");
        using Category = std::uint32_t (*)(std::uint32_t, std::int8_t);
        const auto category = tales ? reinterpret_cast<Category>(GetProcAddress(tales, "B21_GetQuestCategoryV1")) : nullptr;
        const bool playerMap = interiorCell_ != 0 || world_ == MapRegistry::Get().Current();
        activityQuests_.clear();
        if (!data || (!root && !interiorCell_)) return entries;

        std::set<RE::TESQuest*> events;
        RE::BSTSmartPointer<Object> controller;
        const auto talesForm = [&]<class T>(std::uint32_t id) -> T* {
            for (const char* plugin : {"B21_TalesFromAppalachia.esm", "B21_TalesFromAppalachia.esp"})
                if (auto* form = data->LookupForm<T>(id, plugin)) return form;
            return nullptr;
        };
        const auto appendPlaylist = [&](RE::BGSListForm* playlist) {
            if (playlist) playlist->ForEachForm([&](RE::TESForm* form) {
                if (auto* quest = form->As<RE::TESQuest>()) events.insert(quest);
                return RE::BSContainer::ForEachResult::kContinue;
            });
        };
        // The scheduler's native playlists remain readable when a saved script roster fails to bind.
        appendPlaylist(talesForm.operator()<RE::BGSListForm>(0xFFF04D));
        appendPlaylist(talesForm.operator()<RE::BGSListForm>(0xFFF04E));
        // Nuke, seasonal, boss and bounty events never enter rotation but are still events here.
        appendPlaylist(talesForm.operator()<RE::BGSListForm>(0xFFF055));
        auto* eventController = talesForm.operator()<RE::TESQuest>(0xFFF017);
        if (vm && eventController) {
            const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(GetVMTypeID<RE::TESQuest>(), eventController);
            vm->FindBoundObject(handle, "B21:B21_TFA_PublicEventController", true, controller, false);
            for (const char* property : {"PublicEvents", "EnabledPublicEvents"}) {
                const auto* roster = controller ? controller->GetProperty(property) : nullptr;
                if (roster && roster->is<Array>()) {
                    const auto list = get<Array>(*roster);
                    if (list) {
                        RE::BSAutoLock<RE::BSSpinLock> guard(list->elementsLock);
                        for (const auto& item : *list) {
                            if (!item.is<Object>()) continue;
                            const auto object = get<Object>(item);
                            auto* quest = object ? static_cast<RE::TESQuest*>(object->Resolve(GetVMTypeID<RE::TESQuest>())) : nullptr;
                            if (quest) events.insert(quest);
                        }
                    }
                }
            }
            for (const char* property : {"DefaultPlaylist", "SeasonalPlaylist"}) {
                const auto* value = controller ? controller->GetProperty(property) : nullptr;
                if (!value || !value->is<Object>()) continue;
                const auto object = get<Object>(*value);
                appendPlaylist(object ? static_cast<RE::BGSListForm*>(object->Resolve(GetVMTypeID<RE::BGSListForm>())) : nullptr);
            }
        }
        if (lastActivities_.empty())
            spdlog::info("event roster: {} quests, controller={:08X}, script={}", events.size(),
                eventController ? eventController->GetFormID() : 0, bool(controller));

        std::unordered_map<std::uint32_t, RE::PipboyObject*> questDetails;
        if (pipboy && pipboy->questData.questArray) {
            for (auto* value : pipboy->questData.questArray->elements) {
                auto* object = PipboyObjectValue(value);
                const auto id = static_cast<std::uint32_t>(PipboyMemberInteger(object, "formID").value_or(0));
                if (id) questDetails[id] = object;
            }
        }
        std::vector<std::pair<RE::ObjectRefHandle, RE::PipboyObject*>> targets;
        QuestTargetIndex questTargets;
        if (pipboy && playerMap) for (const auto& pair : interiorCell_ ? pipboy->mapData.localQuestMarkers : pipboy->mapData.worldQuestMarkers) {
            auto* object = pair.second;
            if (!object) continue;
            const auto target = targets.size();
            targets.emplace_back(pair.first, object);
            for (const char* key : {"formID", "questID"})
                questTargets.Add(static_cast<std::uint32_t>(PipboyMemberInteger(object, key).value_or(0)), target);
            for (const char* key : {"questId", "questID", "QuestID", "QuestId"}) {
                if (auto* ids = PipboyMemberArray(object, key))
                    for (auto* value : ids->elements)
                        questTargets.Add(static_cast<std::uint32_t>(PipboyIntegerValue(value).value_or(0)), target);
            }
        }
        // Full screen indoors, the HUD bridge is the map.
        const auto unmarked = playerMap && (!hud_ || open_) ? UnmarkedQuestTargets(interiorCell_ != 0, !interiorCell_ && MapRegistry::Get().IsCountry(root))
                                                            : decltype(UnmarkedQuestTargets(false, false)){};
        const auto recency = QuestRecency();
        for (auto* quest : data->GetFormArray<RE::TESQuest>()) {
            if (!quest || !(quest->data.flags & 1) || (quest->data.flags & 0x42)) continue;
            const bool event = events.contains(quest);
            if (event && Lower(world_->worldspace.c_str()) != "appalachia") continue;
            const auto id = quest->GetFormID();
            bool displayed = false;
            for (auto* objective : quest->objectives) displayed = displayed || (objective && objective->state == 1);
            if (!questDetails.contains(id) && (event || !displayed)) continue;
            auto objectives = nlohmann::json::array();
            for (auto* objective : quest->objectives) {
                if (!objective || objective->state == 0 || objective->state == 2 || objective->state == 4) continue;
                RE::BSString parsed;
                parsed.Set(objective->displayText.c_str(), 0xFFFF);
                RE::BGSQuestInstanceText::ParseString(&parsed, quest, quest->currentInstanceID);
                const auto label = PipboyGameString(parsed.c_str());
                if (!label.empty()) objectives.push_back({{"text", label}, {"state", objective->state == 3 ? "done" : objective->state == 5 ? "failed" : "active"}});
            }
            auto* detail = questDetails.contains(id) ? questDetails.at(id) : nullptr;
            // For a quest outside its catalog Tales answers by the type it is asked with.
            const bool claimed = category && category(id, 1) == category(id, 6);
            std::string name;
            if (view::quests::ShowsName(quest->data.questType, claimed)) {
                name = PipboyMemberString(detail, "text");
                if (name.empty()) name = PipboyGameString(quest->GetFullName());
            } else if (!objectives.empty()) {
                const auto open = std::find_if(objectives.begin(), objectives.end(), [](const auto& o) { return o.at("state") == "active"; });
                name = (open == objectives.end() ? objectives.front() : *open).at("text").get<std::string>();
            }
            if (name.empty()) continue;
            const auto questCategory = view::quests::Category(quest->data.questType,
                category ? std::optional(category(id, quest->data.questType)) : std::nullopt);
            const bool mainQuest = questCategory == "main";
            activityQuests_.insert(id);
            nlohmann::json entry{{"id", id}, {"name", name}, {"kind", event ? "event" : "quest"},
                {"sym", event ? "fo76_PublicEvent" : mainQuest ? "b21_MainQuest" : "fo4_Quest"},
                {"tracked", quest->GetActive()}, {"objectives", objectives},
                {"description", PipboyMemberString(detail, "desc")}, {"stage", quest->currentStage},
                {"category", questCategory}};
            if (const auto found = recency.find(id); found != recency.end()) entry["recent"] = found->second;
            if (!quest->swfFile.empty()) entry["art"] = PipboyGameString(quest->swfFile.c_str());
            if (event) {
                const auto metadata = eventMapData_.find(id);
                if (metadata != eventMapData_.end()) {
                    if (metadata->second.first == quest->currentInstanceID) entry["details"] = nlohmann::json::parse(metadata->second.second);
                    else eventMapData_.erase(metadata);
                }
            }
            bool positioned = false;
            const auto place = [&](RE::ObjectRefHandle handle, RE::PipboyObject* object) {
                auto x = PipboyMemberNumber(object, "X"), y = PipboyMemberNumber(object, "Y");
                const auto targetRef = handle.get();
                if (interiorCell_) {
                    const auto* cell = targetRef ? targetRef->GetParentCell() : nullptr;
                    if (!cell || cell->GetFormID() != interiorCell_) return;
                    x = targetRef->GetPositionX(); y = targetRef->GetPositionY();
                } else if (!object) {
                    if (!targetRef) return;
                    double worldX = targetRef->GetPositionX(), worldY = targetRef->GetPositionY();
                    if (!ProjectToParentMap(targetRef->GetWorldSpace(), root, worldX, worldY)) return;
                    x = worldX; y = worldY;
                } else PlaceTarget(targetRef.get(), root, x, y);
                if (!x || !y || !std::isfinite(*x) || !std::isfinite(*y)) return;
                double px = 0, py = 0;
                WorldToPx(*x, *y, px, py);
                if (!map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) return;
                const auto symbol = event ? std::string("fo76_PublicEvent") : QuestMarkerSymbol(object, "fo4_Quest", targetRef.get());
                if (!positioned) { entry["px"] = px; entry["py"] = py; entry["sym"] = mainQuest && !event ? "b21_MainQuest" : symbol; positioned = true; }
                markers.push_back({{"id", "a" + std::to_string(id) + "_" + std::to_string(HandleValue(handle))},
                    {"sourceHandle", HandleValue(handle)}, {"activity", id}, {"kind", event ? "event" : "quest"}, {"name", name},
                    {"sym", symbol},
                    {"px", px}, {"py", py}, {"st", 1}, {"ft", false}, {"tracked", quest->GetActive()},
                    {"mainQuest", mainQuest}});
                if (targetRef) TagFloor(markers.back(), targetRef->GetPositionZ());
                if (symbol == "fo4_QuestDoor" && targetRef && targetRef->extraList) {
                    auto* teleport = targetRef->extraList->GetByType<RE::ExtraTeleport>();
                    const auto door = teleport && teleport->teleportData ? teleport->teleportData->linkedDoor.get() : nullptr;
                    auto* destination = door ? door->GetParentCell() : nullptr;
                    if (destination) markers.back()["destination"] = PipboyGameString(destination->GetFullName());
                }
            };
            for (const auto target : questTargets.For(id)) {
                if (event && positioned) break;
                place(targets[target].first, targets[target].second);
            }
            if (const auto found = unmarked.find(id); !event && !positioned && found != unmarked.end())
                for (const auto handle : found->second) place(handle, nullptr);
            if (event && !positioned) {
                RE::ObjectRefHandle anchor;
                if (quest->nonDormantLocation) anchor = quest->nonDormantLocation->worldLocMarker;
                // Some repeatable events supply their moving anchor through the controller.
                const auto* quests = controller ? controller->GetProperty("AnchorAliasQuests") : nullptr;
                const auto* aliases = controller ? controller->GetProperty("AnchorAliasIDs") : nullptr;
                if (quests && aliases && quests->is<Array>() && aliases->is<Array>()) {
                    const auto q = get<Array>(*quests), a = get<Array>(*aliases);
                    if (q && a) {
                        RE::BSAutoLock<RE::BSSpinLock> qGuard(q->elementsLock);
                        RE::BSAutoLock<RE::BSSpinLock> aGuard(a->elementsLock);
                        for (std::uint32_t i = 0; i < std::min(q->size(), a->size()); ++i) {
                            if (!(*q)[i].is<Object>() || !(*a)[i].is<std::int32_t>()) continue;
                            const auto object = get<Object>((*q)[i]);
                            if (object && object->Resolve(GetVMTypeID<RE::TESQuest>()) == quest)
                                anchor = quest->GetAliasedRef(get<std::uint32_t>((*a)[i]));
                        }
                    }
                }
                const auto ref = anchor.get();
                auto* cell = ref ? ref->GetParentCell() : nullptr;
                if (cell && cell->IsExterior()) {
                    double x = ref->GetPositionX(), y = ref->GetPositionY(), px = 0, py = 0;
                    if (ProjectToParentMap(cell->worldSpace, root, x, y)) {
                        WorldToPx(x, y, px, py);
                        if (map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) {
                            entry["px"] = px; entry["py"] = py;
                            markers.push_back({{"id", "event" + std::to_string(id)}, {"activity", id},
                                {"kind", "event"}, {"name", name}, {"sym", "fo76_PublicEvent"},
                                {"px", px}, {"py", py}, {"st", 1}, {"ft", false}});
                        }
                    }
                }
            }
            entries.push_back(std::move(entry));
        }
        std::unordered_set<std::uint32_t> placed;
        for (const auto& marker : markers)
            if (marker.value("tracked", true)) placed.insert(marker.value("sourceHandle", 0U));
        for (const auto& [reference, object] : targets) {
            const auto handle = HandleValue(reference);
            if (PipboyMemberInteger(object, "Visible").value_or(1) == 0) continue;
            auto x = PipboyMemberNumber(object, "X"), y = PipboyMemberNumber(object, "Y");
            const auto ref = reference.get();
            if (interiorCell_) {
                const auto* cell = ref ? ref->GetParentCell() : nullptr;
                if (!cell || cell->GetFormID() != interiorCell_) continue;
                x = ref->GetPositionX(); y = ref->GetPositionY();
            } else PlaceTarget(ref.get(), root, x, y);
            if (!x || !y) continue;
            if (placed.contains(handle)) continue;
            double px = 0, py = 0; WorldToPx(*x, *y, px, py);
            if (!map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) continue;
            markers.push_back({{"id", "q" + std::to_string(handle)}, {"kind", "quest"},
                {"sourceHandle", handle},
                {"name", QuestMarkerName(object, ref.get())}, {"sym", QuestMarkerSymbol(object, "fo4_Quest", ref.get())},
                {"px", px}, {"py", py}, {"st", 1}, {"ft", false}});
            if (ref) TagFloor(markers.back(), ref->GetPositionZ());
        }
        AppendPowerArmor(markers);
        return entries;
    }

    void MapBridge::AppendPowerArmor(nlohmann::json& markers) {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !HandleValue(player->lastUsedPowerArmor) || RE::PowerArmor::PlayerInPowerArmor()) return;
        double x = 0, y = 0, px = 0, py = 0;
        if (interiorCell_) {
            const auto frame = player->lastUsedPowerArmor.get();
            const auto ref = frame && !frame->IsDisabled() && !frame->IsDeleted() ? PowerArmorMarkerRef(frame, true) : nullptr;
            auto* cell = ref ? ref->GetParentCell() : nullptr;
            if (!cell || cell->GetFormID() != interiorCell_) return;
            x = ref->GetPositionX();
            y = ref->GetPositionY();
        } else {
            RememberPowerArmor();
            x = parkedArmor.x;
            y = parkedArmor.y;
            if (parkedArmor.handle != HandleValue(player->lastUsedPowerArmor) ||
                !ProjectToParentMap(RE::TESForm::GetFormByID<RE::TESWorldSpace>(parkedArmor.world),
                    MapRegistry::Get().WorldForPack(world_), x, y)) return;
        }
        WorldToPx(x, y, px, py);
        if (!map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) return;
        markers.push_back({{"id", view::PowerArmorId}, {"kind", "location"}, {"name", i18n::Text("Power Armor")},
            {"sym", "fo4_PowerArmor"}, {"px", px}, {"py", py}, {"st", 2}, {"ft", false}});
    }

    nlohmann::json MapBridge::EnumerateNearbyActors() {
        auto markers = nlohmann::json::array();
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        auto* root = MapRegistry::Get().WorldForPack(world_);
        const bool local = hud_ && interiorCell_ != 0;
        if (!world_ || !cell || !cell->IsAttached() ||
            (!local && (world_ != MapRegistry::Get().Current() || !root || !cell->IsExterior() || !cell->worldSpace))) {
            AppendTeam(markers);
            AppendTravelingVendors(markers);
            return markers;
        }

        struct Forms {
            RE::ActorValueInfo* b21Rank{};
            RE::ActorValueInfo* convertedRank{};
            RE::TESFaction* companionFaction{};
            std::vector<RE::TESFaction*> vendorFactions;
            std::vector<RE::BGSKeyword*> petKeywords;  // ActorTypeDogmeat, ActorTypeAnimal, ActorTypeCreature
        };
        static const Forms forms = [] {
            Forms found;
            auto* data = RE::TESDataHandler::GetSingleton();
            if (!data) return found;
            found.b21Rank = data->LookupForm<RE::ActorValueInfo>(0x000809, "B21_LegendaryStars.esm");
            if (!found.b21Rank) found.b21Rank = data->LookupForm<RE::ActorValueInfo>(0x000809, "B21_LegendaryStars.esl");
            found.convertedRank = data->LookupForm<RE::ActorValueInfo>(0x54EBCA, "SeventySix.esm");
            found.companionFaction = data->LookupForm<RE::TESFaction>(0x023C01, "Fallout4.esm");
            for (const auto id : {0x06E5A5U, 0x013798U, 0x013795U})
                if (auto* keyword = data->LookupForm<RE::BGSKeyword>(id, "Fallout4.esm")) found.petKeywords.push_back(keyword);
            // Actor::vendorFaction is filled only when barter is asked for, so test membership of every Vendor-flagged
            // faction (FACT 0x4000, as TESFaction::GetVendorFaction reads it).
            for (auto* faction : data->GetFormArray<RE::TESFaction>())
                if (faction && (faction->data.flags & 0x4000)) found.vendorFactions.push_back(faction);
            return found;
        }();
        // Line of sight is a ray cast: each NPC's answer is kept for a while and only a few are cast per update.
        constexpr auto kSightFor = std::chrono::milliseconds(500);
        constexpr std::size_t kSightCastsPerUpdate = 4;
        const auto preferences = MapModel::Get().Snapshot().preferences;
        const bool sightOnly = hud_ && preferences->minimapSightOnly;
        const auto now = std::chrono::steady_clock::now();
        std::vector<std::pair<std::size_t, RE::NiPointer<RE::Actor>>> sighted;
        if (!sightOnly) sight_.clear();
        else std::erase_if(sight_, [&](const auto& entry) { return now - entry.second.second > 20 * kSightFor; });
        std::erase_if(actorFacts_, [&](const auto& entry) { return now >= entry.second.until; });
        auto handles = CompassActors();
        const auto onCompass = handles.size();
        // The game's compass has only the enemies and teammates it shows, so everyone else comes from the loaded actors:
        // friendly and neutral people, corpses, and companions a compass mod or range leaves out.
        if (const auto* processes = RE::ProcessLists::GetSingleton(); processes &&
            (preferences->friendly || preferences->neutral || preferences->vendors || preferences->companions || preferences->corpses)) {
            for (const RE::ObjectRefHandle handle : processes->highActorHandles)
                if (std::find(handles.begin(), handles.begin() + onCompass, handle) == handles.begin() + onCompass) handles.push_back(handle);
        }
        const double range = hud_ ? std::max({preferences->actorRadius, preferences->minimapRange, preferences->glanceRange})
                                  : preferences->actorRadius;
        for (std::size_t i = 0; i < handles.size(); ++i) {
            const auto reference = handles[i].get();
            auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
            if (!actor || actor == player || actor->IsDisabled() || actor->IsDeleted() || !actor->Get3D()) continue;
            const bool dead = actor->IsDead(false);
            if (dead && !preferences->corpses) continue;
            // A corpse the compass has not dropped yet still keeps to the nearby range.
            const bool compass = i < onCompass && !dead;
            auto* actorCell = actor->GetParentCell();
            if (!actorCell || !actorCell->IsAttached() || (local ? actorCell != cell :
                (!actorCell->IsExterior() || actorCell->worldSpace != cell->worldSpace))) continue;
            const auto position = actor->GetPosition();
            if (!compass && (std::hypot(position.x - player->GetPositionX(), position.y - player->GetPositionY()) > range ||
                actor->Get3D()->GetAppCulled() || actor->GetActorValue(*RE::ActorValue::GetSingleton()->invisibility) > 0)) continue;
            auto known = actorFacts_.find(actor->GetFormID());
            // What was learned of an actor alive is dropped when it dies, so a fresh kill shows on the next update.
            if (known == actorFacts_.end() || known->second.dead != dead) {
                using Reaction = std::int32_t (*)(RE::Actor*, RE::Actor*);
                static REL::Relocation<Reaction> reaction{ids::ActorGetFactionFightReaction};
                // Lives differ by actor, so a crowd first seen on one update is not asked about again on one update.
                known = actorFacts_.insert_or_assign(actor->GetFormID(), ActorFacts{dead, dead && HasLoot(*actor),
                    !dead && actor->GetHostileToActor(player),
                    !dead && std::ranges::any_of(forms.vendorFactions, [actor](auto* faction) { return actor->IsInFaction(faction); }),
                    dead ? 0 : reaction(actor, player), now + std::chrono::milliseconds(300 + actor->GetFormID() % 4 * 100)}).first;
            }
            const auto& facts = known->second;
            const bool hostile = compass ? actor->GetHostileToActor(player) : facts.hostile;
            const bool companion = forms.companionFaction && actor->IsInFaction(forms.companionFaction);
            // niFlags bit 26 is what IsPlayerTeammate reads on OG and AE.
            const auto relation = nearby_actor::RelationOf(hostile, (actor->niFlags.flags & (1U << 26)) != 0, facts.reaction);
            if (!nearby_actor::Listed(compass, dead, facts.loot, relation)) continue;
            double x = position.x, y = position.y, px = 0, py = 0;
            if (!local && !ProjectToParentMap(actorCell->worldSpace, root, x, y)) continue;
            WorldToPx(x, y, px, py);
            if (!map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) continue;
            auto name = PipboyGameString(actor->GetDisplayFullName());
            if (name.empty()) continue;
            auto* npc = actor->GetNPC();
            const int stars = nearby_actor::LegendaryStars(forms.b21Rank ? actor->GetActorValue(*forms.b21Rank) : 0,
                forms.convertedRank ? actor->GetActorValue(*forms.convertedRank) : 0,
                npc && npc->HasApplicableKeywordString("EncTypeLegendary"));
            const auto* race = static_cast<const RE::BGSKeywordForm*>(actor->race);
            const bool pet = companion && std::ranges::any_of(forms.petKeywords, [&](const RE::BGSKeyword* keyword) {
                return actor->HasKeyword(keyword) || (race && race->HasKeyword(keyword));
            });
            markers.push_back({{"id", "npc" + std::to_string(actor->GetFormID())}, {"kind", "actor"},
                {"name", name}, {"px", px}, {"py", py}, {"deg", actor->data.angle.z * 180.0 / std::numbers::pi},
                {"level", std::max(0, int(actor->GetLevel()))},
                {"stars", stars}, {"dead", dead}, {"hostile", hostile}, {"ft", false},
                {"neutral", relation != nearby_actor::Relation::Friendly}, {"companion", companion}, {"pet", pet}, {"detected", true},
                {"vendor", facts.vendor}});
            TagFloor(markers.back(), position.z);
            // The minimap shows corpses whatever the sight filter says, so they take no ray casts.
            if (sightOnly && !dead) sighted.emplace_back(markers.size() - 1, actor);
        }
        // Longest unchecked first, so everyone in a crowd gets a turn.
        std::ranges::sort(sighted, {}, [&](const auto& entry) { return sight_[entry.second->GetFormID()].second; });
        for (std::size_t i = 0; i < sighted.size(); ++i) {
            const auto& [index, actor] = sighted[i];
            auto& cached = sight_[actor->GetFormID()];
            if (i < kSightCastsPerUpdate && now - cached.second > kSightFor) {
                bool picked = false;
                cached = {player->HasLOSToTarget(actor.get(), &picked), now};
            }
            markers[index]["seen"] = cached.first;
        }
        AppendTeam(markers);
        AppendTravelingVendors(markers);
        std::sort(markers.begin(), markers.end(), [](const auto& a, const auto& b) { return a["id"] < b["id"]; });
        return markers;
    }

    void MapBridge::AppendTeam(nlohmann::json& markers) {
        const auto preferences = MapModel::Get().Snapshot().preferences;
        static const auto* teams = fusionframework::api::Find<B21Teams_Api>(kB21TeamsApi);
        if (!world_ || !(hud_ ? preferences->teamMinimap : preferences->teamMap) || !FUSIONFRAMEWORK_API_HAS(teams, portrait) ||
            !teams->enabled()) return;
        std::array<B21Teams_MapMember, 96> members{};
        const auto count = std::min<std::size_t>(teams->mapMembers(members.data(), members.size()), members.size());
        auto* root = MapRegistry::Get().WorldForPack(world_);
        const bool local = hud_ && interiorCell_ != 0;
        for (std::size_t i = 0; i < count; ++i) {
            const auto& member = members[i];
            const auto id = "npc" + std::to_string(member.formID);
            if (const auto listed = std::ranges::find_if(markers, [&](const auto& marker) { return marker.value("id", "") == id; });
                listed != markers.end()) {
                (*listed)["team"] = member.formID;
                (*listed)["teamPlace"] = member.place;
                (*listed)["companion"] = true;
                continue;
            }
            auto* actor = RE::TESForm::GetFormByID<RE::Actor>(member.formID);
            if (!actor || actor->IsDisabled() || actor->IsDeleted() || actor->IsDead(false)) continue;
            auto* cell = actor->GetParentCell();
            double x = actor->GetPositionX(), y = actor->GetPositionY(), px = 0, py = 0;
            // shortcut: a member in an interior shows only on that interior's minimap, not at its door on the world map.
            if (local ? !cell || cell->GetFormID() != interiorCell_ : !root || !ProjectToParentMap(actor->GetWorldSpace(), root, x, y)) continue;
            WorldToPx(x, y, px, py);
            if (!map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) continue;
            auto name = PipboyGameString(actor->GetDisplayFullName());
            if (name.empty()) continue;
            markers.push_back({{"id", id}, {"kind", "actor"}, {"name", name}, {"px", px}, {"py", py},
                {"deg", actor->data.angle.z * 180.0 / std::numbers::pi}, {"level", std::max(0, int(actor->GetLevel()))},
                {"ft", false}, {"companion", true}, {"detected", true}, {"team", member.formID}, {"teamPlace", member.place}});
            TagFloor(markers.back(), actor->GetPositionZ());
        }
    }

    void MapBridge::AppendTravelingVendors(nlohmann::json& markers) {
        if (!world_ || hud_ || !MapModel::Get().Snapshot().preferences->travelingVendors) return;
        auto* root = MapRegistry::Get().WorldForPack(world_);
        // CarlaREF, CricketREF, DocWeathersREF, LucasMillerREF: their caravan quests keep them persistent, so an
        // unloaded trader still reports where the caravan has walked.
        for (const std::uint32_t formID : {0x000DC939U, 0x0012FCD0U, 0x0012FCCCU, 0x00130B7AU}) {
            const auto id = "npc" + std::to_string(formID);
            if (std::ranges::any_of(markers, [&](const auto& marker) { return marker.value("id", "") == id; })) continue;
            auto* actor = RE::TESForm::GetFormByID<RE::Actor>(formID);
            if (!actor || actor->IsDisabled() || actor->IsDeleted() || actor->IsDead(false)) continue;
            double x = actor->GetPositionX(), y = actor->GetPositionY(), px = 0, py = 0;
            // An unloaded trader walking between cells has no parent cell, yet keeps a live Commonwealth position.
            auto* world = actor->GetParentCell() ? actor->GetWorldSpace() : RE::TESForm::GetFormByID<RE::TESWorldSpace>(0x3C);
            if (!root || !ProjectToParentMap(world, root, x, y)) continue;
            WorldToPx(x, y, px, py);
            if (!map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) continue;
            auto name = PipboyGameString(actor->GetDisplayFullName());
            if (name.empty()) continue;
            markers.push_back({{"id", id}, {"kind", "actor"}, {"name", name}, {"px", px}, {"py", py},
                {"deg", actor->data.angle.z * 180.0 / std::numbers::pi}, {"level", std::max(0, int(actor->GetLevel()))},
                {"ft", false}, {"vendor", true}, {"traveling", true}, {"detected", true}});
            TagFloor(markers.back(), actor->GetPositionZ());
        }
    }

    nlohmann::json MapBridge::AppendObjectiveAreas(nlohmann::json& entries, nlohmann::json& markers) {
        auto areas = nlohmann::json::array();
        const auto module = GetModuleHandleW(L"B21_TalesFromAppalachia.dll");
        using Read = std::size_t (*)(char*, std::size_t);
        const auto read = module ? reinterpret_cast<Read>(GetProcAddress(module, "B21_GetQuestAreasV1")) : nullptr;
        if (!read) return areas;
        std::string buffer(read(nullptr, 0), '\0');
        if (buffer.empty() || read(buffer.data(), buffer.size()) > buffer.size()) return areas;
        const auto snapshot = nlohmann::json::parse(buffer.c_str(), nullptr, false);
        if (!snapshot.is_object() || snapshot.value("version", 0) != 1 || !snapshot.contains("areas")) return areas;
        auto* root = MapRegistry::Get().WorldForPack(world_);
        for (const auto& area : snapshot["areas"]) {
            auto* sourceWorld = RE::TESForm::GetFormByID<RE::TESWorldSpace>(area.value("world", 0U));
            if (!sourceWorld) continue;
            const auto radius = area.value("radius", 0.0);
            double x = area.at("x"), y = area.at("y"), px{}, py{};
            double edgeX = x + radius, edgeY = y, edge2X = x, edge2Y = y + radius;
            if (radius <= 0 || !ProjectToParentMap(sourceWorld, root, x, y) ||
                !ProjectToParentMap(sourceWorld, root, edgeX, edgeY) || !ProjectToParentMap(sourceWorld, root, edge2X, edge2Y)) continue;
            WorldToPx(x, y, px, py);
            double ex{}, ey{}, ex2{}, ey2{};
            WorldToPx(edgeX, edgeY, ex, ey); WorldToPx(edge2X, edge2Y, ex2, ey2);
            const auto rx = std::hypot(ex - px, ey - py), ry = std::hypot(ex2 - px, ey2 - py);
            if (!std::isfinite(rx) || !std::isfinite(ry) || rx <= 0 || ry <= 0) continue;
            const auto quest = area.at("quest").get<std::uint32_t>();
            const auto handle = area.at("handle").get<std::uint32_t>();
            if (area.value("suppress_point", false)) {
                markers.erase(std::remove_if(markers.begin(), markers.end(), [&](const auto& marker) {
                    return marker.value("sourceHandle", 0U) == handle && marker.value("sym", "") != "fo4_QuestDoor";
                }), markers.end());
            }
            const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& item) { return item.value("id", 0U) == quest; });
            auto marker = nlohmann::json{{"id", "area:" + area.at("id").get<std::string>()}, {"activity", quest},
                {"kind", "quest"}, {"name", entry == entries.end() ? i18n::Text("Search area") : entry->value("name", i18n::Text("Search area"))},
                {"sym", "fo4_Quest"}, {"px", px}, {"py", py}, {"rx", rx}, {"ry", ry},
                {"area", true}, {"inside", area.value("inside", false)}, {"hostile", area.value("hostile", false)},
                {"st", 1}, {"ft", false}, {"tracked", true}};
            areas.push_back(marker);
            if (map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) {
                markers.push_back(marker);
                if (entry != entries.end()) { (*entry)["px"] = px; (*entry)["py"] = py; }
            }
        }
        return areas;
    }

    void MapBridge::RefreshActivities() {
        if (!Active()) return;
        if (interiorView_) { UpdateHudMap(); return; }
        if (!world_) return;
        PushPlayer();
        PushStatus();
        auto markers = nlohmann::json::array();
        auto entries = EnumerateActivities(markers);
        auto areas = AppendObjectiveAreas(entries, markers);
        RE::TESWorldSpace* playerWorld = nullptr;
        RE::NiPoint3 playerPosition;
        if (world_ == MapRegistry::Get().Current() && MapRegistry::Get().PlayerMapPosition(playerWorld, playerPosition)) {
            double x = playerPosition.x, y = playerPosition.y;
            if (ProjectToParentMap(playerWorld, MapRegistry::Get().WorldForPack(world_), x, y)) {
                for (auto& marker : markers) {
                    double mx = 0, my = 0; PxToWorld(marker["px"], marker["py"], mx, my);
                    marker["distance"] = std::hypot(mx - x, my - y);
                }
            }
        }
        nlohmann::json payload{{"world", world_->id}, {"entries", entries}, {"markers", markers},
            {"actors", EnumerateNearbyActors()}, {"workshops", EnumerateWorkshops()}, {"areas", areas},
            {"missions", missions::Snapshot()}, {"challenges", challenges::Summary()}};
        const auto json = payload.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        if (json != lastActivities_) {
            lastActivities_ = json;
            lastActors_.clear();  // this push carried NPCs of its own
            Emit("setActivities", json.c_str());
        }
    }

    void MapBridge::LaunchMission(const std::string& kind, int choice) {
        if (!Active() || nukeTargetState_ == 1 || !missions::Available(kind, choice)) return;
        const bool fromPipboy = pipboy_;
        LeaveMap();
        if (!missions::Launch(kind, choice)) {
            if (fromPipboy) {
                RE::SendHUDMessage::ShowHUDMessage(i18n::Text("Mission controls are unavailable.").c_str(), nullptr, false, true);
                return;
            }
            Open();
            Emit("setMapNotice", i18n::Text("Mission controls are unavailable."));
        }
    }

    void MapBridge::PhotoGallery(const std::string& request) {
        if (!Active()) return;
        try {
            const auto payload = nlohmann::json::parse(request);
            const auto operation = payload.value("op", std::string{});
            if (operation == "status") {
                Emit("setPhotoGalleryAvailability",
                    nlohmann::json{{"available", photos::Available()}}.dump().c_str());
            } else if (operation == "photoMode") {
                if (photos::OpenPhotoMode()) LeaveMap();
                else Emit("setMapNotice", i18n::Text("Photo Mode is unavailable right now."));
            } else if (operation == "list") {
                Emit("setPhotoGallery", photos::Snapshot().dump().c_str());
            } else if (operation == "image") {
                const auto id = payload.value("id", std::string{});
                const auto width = std::clamp(payload.value("width", 360), 64, 4096);
                const auto height = std::clamp(payload.value("height", 240), 64, 4096);
                PhotoImage image;
                image.id = id;
                image.purpose = payload.value("purpose", std::string{});
                if (image.purpose == "viewer" && payload["requestId"].is_number_unsigned())
                    image.requestId = payload["requestId"].get<std::uint32_t>();
                if (auto pixels = photos::Pixels(id, width, height, image.error)) {
                    image.width = pixels->width;
                    image.height = pixels->height;
                    image.rgba = std::move(pixels->rgba);
                }
                MapModel::Get().PushPhotoImage(std::move(image));
            }
        } catch (const std::exception& error) {
            spdlog::warn("Photo gallery request rejected: {}", error.what());
        }
    }

    void MapBridge::SetQuestTracked(std::uint32_t formID, bool tracked) {
        if (!Active() || !activityQuests_.contains(formID)) return;
        auto* quest = RE::TESForm::GetFormByID<RE::TESQuest>(formID);
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!quest || !vm || !(quest->data.flags & 1)) return;
        const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
        const bool queued = static_cast<RE::BSScript::IVirtualMachine*>(vm)->DispatchMethodCall(handle, "Quest", "SetActive",
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{}, tracked);
        if (!queued) Emit("setMapNotice", i18n::Text("Quest tracking could not be changed."));
    }

    bool MapBridge::SetEventMapData(RE::TESQuest* quest, const char* json) {
        if (!quest || !json || std::strlen(json) > 16384) return false;
        const auto data = nlohmann::json::parse(json, nullptr, false);
        if (!ValidEventMapData(data)) return false;
        const auto id = quest->GetFormID();
        if (data.empty()) eventMapData_.erase(id);
        else {
            if (!(quest->data.flags & 1) || (!eventMapData_.contains(id) && eventMapData_.size() >= 128)) return false;
            eventMapData_[id] = {quest->currentInstanceID, data.dump()};
        }
        RefreshActivities();
        return true;
    }

    bool MapBridge::SetNukeMapData(RE::TESWorldSpace* world, const char* json) {
        if (!world || !json || std::strlen(json) > 131072) return false;
        try {
            auto data = nlohmann::json::parse(json);
            if (!map_overlay::Valid(data)) return false;
            auto* root = MapRegistry::Get().MapRoot(world);
            if (!root) return false;
            for (auto& zone : data["zones"]) {
                double x = zone["x"], y = zone["y"];
                double edgeX = x + zone["radius"].get<double>(), edgeY = y;
                if (!ProjectToParentMap(world, root, x, y) || !ProjectToParentMap(world, root, edgeX, edgeY)) return false;
                zone["x"] = x; zone["y"] = y; zone["radius"] = std::abs(edgeX - x);
            }
            for (auto& polygon : data["exclusions"]) for (auto& point : polygon) {
                double x = point[0], y = point[1];
                if (!ProjectToParentMap(world, root, x, y)) return false;
                point = {x, y};
            }
            if (!map_overlay::Valid(data)) return false;
            if (data["zones"].empty() && data["exclusions"].empty()) nukeMapData_.erase(world->GetFormID());
            else nukeMapData_[world->GetFormID()] = data.dump();
            if (Active()) PushMapOverlays();
            return true;
        } catch (...) { return false; }
    }

    void MapBridge::PushMapOverlays() {
        if (!world_) return;
        auto* root = MapRegistry::Get().WorldForPack(world_);
        nlohmann::json result{{"zones", nlohmann::json::array()}, {"exclusions", nlohmann::json::array()}};
        if (root) {
            for (const auto& [worldID, payload] : nukeMapData_) {
                auto* sourceWorld = RE::TESForm::GetFormByID<RE::TESWorldSpace>(worldID);
                if (MapRegistry::Get().MapRoot(sourceWorld) != root) continue;
                auto data = nlohmann::json::parse(payload);
                if (const auto offset = MapRegistry::Get().IsCountry(root) ? MapRegistry::Get().AtlasOffset(sourceWorld) : std::nullopt) {
                    for (auto& zone : data["zones"]) {
                        zone["x"] = zone["x"].get<double>() + offset->first;
                        zone["y"] = zone["y"].get<double>() + offset->second;
                    }
                    for (auto& polygon : data["exclusions"])
                        for (auto& point : polygon) point = {point[0].get<double>() + offset->first, point[1].get<double>() + offset->second};
                }
                for (const auto& zone : data["zones"]) result["zones"].push_back(zone);
                for (const auto& polygon : data["exclusions"]) result["exclusions"].push_back(polygon);
            }
            for (auto& zone : result["zones"]) {
                double px = 0, py = 0, ex = 0, ey = 0;
                const double x = zone["x"], y = zone["y"], radius = zone["radius"];
                WorldToPx(x, y, px, py); WorldToPx(x + radius, y + radius, ex, ey);
                zone["px"] = px; zone["py"] = py;
                zone["rx"] = std::abs(ex - px); zone["ry"] = std::abs(ey - py);
            }
            for (auto& polygon : result["exclusions"]) for (auto& point : polygon) {
                double px = 0, py = 0; WorldToPx(point[0], point[1], px, py);
                point = {px, py};
            }
        }
        Emit("setMapOverlays", result.dump().c_str());
    }

    void MapBridge::RequestLiveMarkers() {
        static std::atomic_bool pending{false};
        if (pending.exchange(true)) return;
        fusionui::QueueGameTask([] {
            pending = false;
            if (auto& bridge = Get(); bridge.Active()) bridge.PushLiveMarkers();
        });
    }

    void MapBridge::PushLiveMarkers() {
        if (!world_) return;
        auto* root = MapRegistry::Get().WorldForPack(world_);
        auto markers = nlohmann::json::array(), routeLines = nlohmann::json::array();
        const auto onMap = [&](std::uint32_t worldID, double x, double y, double& px, double& py) {
            auto* source = RE::TESForm::GetFormByID<RE::TESWorldSpace>(worldID);
            if (!root || !source || !ProjectToParentMap(source, root, x, y)) return false;
            WorldToPx(x, y, px, py);
            return std::isfinite(px) && std::isfinite(py);
        };
        for (const auto& dyn : dynmarkers::All()) {
            double px = 0, py = 0;
            if (!mergedDynamic_.contains(dyn.id) && onMap(dyn.worldspaceFormID, dyn.x, dyn.y, px, py))
                markers.push_back(DynamicMarkerEntry(dyn, px, py));
        }
        for (const auto& route : routes::Store().All()) {
            double toX = 0, toY = 0, fromX = 0, fromY = 0;
            if (!onMap(route.to.world, route.to.x, route.to.y, toX, toY)) continue;
            const auto name = !route.toLabel.empty() ? route.toLabel
                : route.label.empty() ? i18n::Text("Destination") : i18n::Format("Destination: {}", route.label);
            markers.push_back({{"id", "route:" + route.id}, {"name", name}, {"sym", route.icon.empty() ? "fo4_PlayerSet" : route.icon},
                               {"px", toX}, {"py", toY}, {"st", 1}, {"ft", false}});
            if (onMap(route.from.world, route.from.x, route.from.y, fromX, fromY))
                routeLines.push_back({{"ax", fromX}, {"ay", fromY}, {"bx", toX}, {"by", toY}});
        }
        Emit("setLiveMarkers", nlohmann::json{{"world", world_->id}, {"markers", markers}, {"routes", routeLines}}.dump(
                                   -1, ' ', false, nlohmann::json::error_handler_t::replace));
    }

    void MapBridge::ClearSession() {
        interior::Request(0);
        MapModel::Hud().Reset();
        // The HUD map skips a push equal to its last one, which would leave the emptied model empty.
        auto& hud = HudBridge();
        hud.lastActivities_.clear();
        hud.lastActors_.clear();
        hud.lastDiscovery_.clear();
        hud.lastFloors_.clear();
        trailWorld_ = nullptr;
        fogWorld_ = nullptr;
        travel_payment::Clear();
        Close();
        Emit("resetMapSession", "");
        ResetNukeTargetSelection();
        nukeMapData_.clear();
        eventMapData_.clear();
        activityQuests_.clear();
        parkedArmor = {};
        lastActivities_.clear();
        lastDiscovery_.clear();
        MapRegistry::Get().ForgetMarkers();
        MapRegistry::Get().ForgetWindows();
        waypointWorld_ = nullptr;
    }

    void MapBridge::SampleTrail() {
        auto& recorder = TrailRecorder::Get();
        if (!recorder.CanSample()) { recorder.Break(); return; }
        auto* menus = RE::UI::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        if (menus && cell && !menus->menuMode && !menurefs::IsOpen<RE::LoadingMenu>() && !menurefs::IsOpen<RE::MainMenu>())
            RememberPowerArmor();
        if (!menus || menus->menuMode || open_ || menurefs::IsOpen<RE::LoadingMenu>() ||
            menurefs::IsOpen<RE::MainMenu>() || !cell || !cell->IsExterior() || !cell->worldSpace ||
            !player->Get3D() || player->IsDead(false)) {
            recorder.Break();
            return;
        }
        auto* source = cell->worldSpace;
        // The game keeps its marker in one worldspace, and a border crossing (no loading screen) leaves it behind.
        if (std::exchange(waypointWorld_, source) != source)
            if (const auto waypoint = Waypoint::Get().Current(); waypoint && waypoint->atlas)
                if (const auto offset = MapRegistry::Get().AtlasOffset(source))
                    SetCustomMarker({static_cast<float>(waypoint->x - offset->first), static_cast<float>(waypoint->y - offset->second), waypoint->z},
                                    source->persistentCell);
        auto* root = MapRegistry::Get().MapRoot(source);
        if (!root) root = source;
        double x = player->GetPositionX(), y = player->GetPositionY();
        if (!ProjectToParentMap(source, root, x, y)) { recorder.Break(); return; }
        if (MapRegistry::Get().IsCountry(root)) source = root;  // one trail across its windows
        recorder.Observe(root->GetFormID(), source->GetFormID(), static_cast<float>(x), static_cast<float>(y));
    }

    void MapBridge::PushTrail() {
        if (!world_) return;
        auto& recorder = TrailRecorder::Get();
        if (trailWorld_ == world_ && trailRevision_ == recorder.Revision()) return;
        auto* root = MapRegistry::Get().WorldForPack(world_);
        auto snapshot = recorder.ForWorld(root ? root->GetFormID() : 0);
        TrailState trail;
        trail.world = world_->id;
        trail.full = snapshot.full;
        trail.currentSession = snapshot.currentSession;
        trail.storedBytes = snapshot.storedBytes;
        trail.points.reserve(snapshot.points.size());
        bool start = true;
        for (const auto& point : snapshot.points) {
            double px = 0, py = 0;
            WorldToPx(point.x, point.y, px, py);
            if (!std::isfinite(px) || !std::isfinite(py)) { start = true; continue; }
            trail.points.push_back({static_cast<float>(px), static_cast<float>(py), point.start || start, point.timestamp, point.session});
            start = false;
        }
        (hud_ ? MapModel::Hud() : MapModel::Get()).SetTrail(std::move(trail));
        trailWorld_ = world_;
        trailRevision_ = snapshot.revision;
    }

    void MapBridge::ClearTrail(const std::string& json) {
        if (!Active() || !world_ || nukeTargetState_ == 1 || json.size() > 1024) return;
        const auto request = nlohmann::json::parse(json, nullptr, false);
        if (!request.is_object() || !request.contains("world") || request["world"] != world_->id) return;
        auto* root = MapRegistry::Get().WorldForPack(world_);
        if (!root) return;
        TrailRecorder::Get().ClearWorld(root->GetFormID());
        PushTrail();
    }

    void MapBridge::PushFog() {
        if (!world_) return;
        auto& recorder = TrailRecorder::Get();
        if (fogWorld_ == world_ && fogRevision_ == recorder.FogRevision()) return;
        auto* root = MapRegistry::Get().WorldForPack(world_);
        auto [cells, revision] = recorder.FogForWorld(root ? root->GetFormID() : 0);
        FogState fog;
        fog.world = world_->id;
        fog.explored.reserve(cells.size());
        for (const auto& cell : cells) {
            fog::Rect rect{INFINITY, INFINITY, -INFINITY, -INFINITY};
            for (const auto& [dx, dy] : {std::pair{0, 0}, {0, 1}, {1, 0}, {1, 1}}) {
                double px = 0, py = 0;
                WorldToPx((double(cell.x) + dx) * fog::CellSize, (double(cell.y) + dy) * fog::CellSize, px, py);
                rect.left = std::min(rect.left, px); rect.right = std::max(rect.right, px);
                rect.top = std::min(rect.top, py); rect.bottom = std::max(rect.bottom, py);
            }
            if (std::isfinite(rect.left) && std::isfinite(rect.top) && std::isfinite(rect.right) && std::isfinite(rect.bottom))
                fog.explored.push_back(rect);
        }
        MapModel::Get().SetFog(std::move(fog));
        fogWorld_ = world_;
        fogRevision_ = revision;
    }

    void MapBridge::PushEnemyLevels() {
        if (!world_) return;
        const enemy_level::Reader reader;
        EnemyLevelsState levels{world_->id, reader.Player(), {}};
        const auto* root = enemyLevels_ == "map" && !MapRegistry::Get().IsCountry(world_) ? MapRegistry::Get().WorldForPack(world_) : nullptr;
        if (root) {
            double left = 0, top = 0, right = 0, bottom = 0;
            PxToWorld(0, 0, left, top);
            PxToWorld(world_->mapW, world_->mapH, right, bottom);
            const auto cell = [](double coordinate) { return enemy_level::CellOf(std::clamp(coordinate, -1048576.0, 1048576.0)); };
            const int x0 = cell(std::min(left, right)), x1 = cell(std::max(left, right));
            const int y0 = cell(std::min(top, bottom)), y1 = cell(std::max(top, bottom));
            // Runs of one colour, short enough to follow the live map's ground.
            constexpr int kRun = 4;
            for (int y = y0; y <= y1; ++y) {
                int start = x0;
                std::optional<enemy_level::Danger> run;
                for (int x = x0; x <= x1 + 1; ++x) {
                    std::optional<enemy_level::Danger> danger;
                    if (x <= x1)
                        if (const auto level = reader.At(*root, x, y)) danger = enemy_level::Compare(*level, reader.Player());
                    if (danger == run && x - start < kRun) continue;
                    if (run) {
                        double ax = 0, ay = 0, bx = 0, by = 0;
                        WorldToPx(start * enemy_level::CellSize, y * enemy_level::CellSize, ax, ay);
                        WorldToPx(x * enemy_level::CellSize, (y + 1) * enemy_level::CellSize, bx, by);
                        const auto clampX = [&](double v) { return std::clamp(v, 0.0, static_cast<double>(world_->mapW)); };
                        const auto clampY = [&](double v) { return std::clamp(v, 0.0, static_cast<double>(world_->mapH)); };
                        levels.rects.push_back({clampX(std::min(ax, bx)), clampY(std::min(ay, by)),
                            clampX(std::max(ax, bx)), clampY(std::max(ay, by)), *run});
                    }
                    run = danger;
                    start = x;
                }
            }
        }
        MapModel::Get().SetEnemyLevels(std::move(levels));
    }

    void MapBridge::PushPins() {
        if (!world_) return;
        auto pins = nlohmann::json::array();
        for (auto pin : MapPins::Get().Snapshot()) {
            if (pin["region"] != world_->worldspace) continue;
            double px = 0, py = 0; WorldToPx(pin["x"], pin["y"], px, py);
            if (!map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) continue;
            pin["px"] = px; pin["py"] = py; pins.push_back(std::move(pin));
        }
        const nlohmann::json payload{{"world", world_->id}, {"pins", pins}};
        Emit("setMapPins", payload.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace).c_str());
    }

    void MapBridge::EditPin(const std::string& json) {
        if (!Active() || !world_ || nukeTargetState_ == 1 || json.size() > 4096) return;
        try {
            const auto request = nlohmann::json::parse(json);
            if (request.at("world") != world_->id) return;
            const auto id = request.value("id", 0U);
            bool saved = false;
            if (request.value("remove", false)) saved = MapPins::Get().Remove(id, world_->worldspace);
            else {
                const double px = request.at("px"), py = request.at("py");
                if (!map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) return;
                double x = 0, y = 0; PxToWorld(px, py, x, y);
                saved = MapPins::Get().Put({{"id", id}, {"region", world_->worldspace}, {"x", x}, {"y", y},
                    {"name", request.at("name")}, {"category", request.at("category")}}) != 0;
            }
            PushPins();
            Emit("pinEditResult", saved ? std::string("ok") : i18n::Text("Pin could not be saved (limit: 256 per save)."));
        } catch (...) { Emit("pinEditResult", i18n::Text("Invalid pin data.")); }
    }

    void MapBridge::PushMapPreferences() {
        const auto ascii = ui_settings::Read(UiSettingsPath()).GetString("Map", "Preferences", "{}");
        const auto saved = nlohmann::json::parse(ascii, nullptr, false);
        auto preferences = NormalizeMapPreferences(saved);
        preferences["mOpens"] = realtime_pipboy::MOpens(saved, Config().mOpens);
        pausesGame_ = preferences["pauseGame"];
        // Out of map mode before the unpause is queued, so the world never runs a frame in it.
        if (!pausesGame_) live::Leave();
        fusionui::SetPausesGame(ui::MapClient::Get(), pausesGame_);
        if (const std::string mode = preferences["enemyLevels"]; mode != enemyLevels_) {
            enemyLevels_ = mode;
            if (Active()) PushEnemyLevels();
        }
        paidTravel_ = preferences["paidTravel"];
        travelCostMultiplier_ = preferences["travelCostMultiplier"];
        travelFromAllInteriors = preferences["travelFromAllInteriors"];
        survivalFastTravel = preferences["survivalFastTravel"];
        instant_travel::SetEnabled(preferences["instantFastTravel"]);
        opensPipboy_ = preferences["mOpens"] == "pipboy";
        opensStandardPipboy_ = preferences["mOpens"] == "standard";
        glanceHold_ = preferences["glanceHold"];
        realistic::SetSide(preferences["realisticSize"]);
        TrailRecorder::Get().Configure(preferences["recordTrail"], preferences["trailInterval"]);
        travelConfirmation_.Clear();
        Emit("setMapPreferences", preferences.dump().c_str());
    }

    void MapBridge::SetMapPreferences(const std::string& json) {
        if (json.size() > 4096) return;
        const auto source = nlohmann::json::parse(json, nullptr, false);
        if (!source.is_object()) return;
        const auto preferences = NormalizeMapPreferences(source).dump();
        if (!ui_settings::Update(UiSettingsPath(), [&](cfg::Document& d) { d.Set("Map", "Preferences", preferences); })) return;
        PushMapPreferences();
        if (Active()) {
            fastTravelAllowedAtOpen_ = FastTravelAllowedNow();
            PushConfig();
        }
        RefreshActivities();
        UpdateHudMap();
    }

    void MapBridge::ToggleMinimap() {
        auto saved = nlohmann::json::parse(ui_settings::Read(UiSettingsPath()).GetString("Map", "Preferences", "{}"), nullptr, false);
        if (!saved.is_object()) saved = nlohmann::json::object();
        // Saving fills in every preference, which would replace FusionMap.toml's MOpens default.
        saved["mOpens"] = realtime_pipboy::MOpens(saved, Config().mOpens);
        saved["minimap"] = !MapModel::Get().Snapshot().preferences->minimap;
        SetMapPreferences(saved.dump());
    }

    void MapBridge::Input(const char* action, double x, double y) {
        if (std::strcmp(action, "device") == 0) gamepadInput_ = true;
        if (std::strcmp(action, "keyboard") == 0) { gamepadInput_ = false; return; }
        if (!Active()) return;
        const nlohmann::json input{{"action", action}, {"x", x}, {"y", y}};
        Emit("mapInput", input.dump().c_str());
    }

    void MapBridge::PushPlayer() {
        auto& model = hud_ ? MapModel::Hud() : MapModel::Get();
        if (hud_ && interiorCell_) {
            auto* player = RE::PlayerCharacter::GetSingleton();
            const auto position = player->GetPosition();
            double x = 0, y = 0;
            WorldToPx(position.x, position.y, x, y);
            model.SetPlayer({x, y, player->data.angle.z * 180.0 / std::numbers::pi, true, player->IsInCombat(),
                fusionhud::ViewYaw(*player) * 180.0 / std::numbers::pi});
            return;
        }
        const bool here = world_ == MapRegistry::Get().Current();
        if (hud_ && !here) {
            model.SetPlayer({});
            return;
        }
        auto* pc = RE::PlayerCharacter::GetSingleton();
        if (!pc) return;
        RE::TESWorldSpace* currentWorld = nullptr;
        RE::NiPoint3 position;
        if (!MapRegistry::Get().PlayerMapPosition(currentWorld, position)) {
            model.SetPlayer({});
            return;
        }
        auto* mapRoot = MapRegistry::Get().MapRoot(currentWorld);
        if (!mapRoot) return model.SetPlayer({});
        double worldX = position.x;
        double worldY = position.y;
        if (!ProjectToParentMap(currentWorld, mapRoot, worldX, worldY)) return model.SetPlayer({});
        PlayerState marker{};
        marker.deg = pc->data.angle.z * 180.0 / std::numbers::pi;
        marker.view = fusionhud::ViewYaw(*pc) * 180.0 / std::numbers::pi;
        marker.show = here;
        marker.combat = pc->IsInCombat();
        if (here) WorldToPx(worldX, worldY, marker.px, marker.py);
        auto* cell = pc->GetParentCell();
        if (!hud_) {
            if (MapRegistry::Get().IsCountry(mapRoot)) marker.PlaceInRegion(0, 0, worldX, worldY);
            else for (const auto& region : MapRegistry::Get().Regions())
                if (region.world == mapRoot->GetFormID()) {
                    marker.PlaceInRegion(region.x, region.y, worldX, worldY);
                    break;
                }
            if (here) {
                if (cell && cell->IsExterior() && !pc->IsDead(false)) TrailRecorder::Get().RevealFog(mapRoot->GetFormID(), worldX, worldY);
                PushFog();
            }
        }
        model.SetPlayer(marker);
    }

    void MapBridge::PushAccent() {
        const auto hex = PipboyColorHex();
        if (!hex.empty()) Emit("setAccent", hex.c_str());
        const auto hud = RE::HUDMenuUtils::GetGameplayHUDColor();
        const auto channel = [](float value) { return static_cast<int>(std::clamp(value, 0.0F, 1.0F) * 255 + 0.5F); };
        char color[8];
        std::snprintf(color, sizeof(color), "#%02X%02X%02X", channel(hud.r), channel(hud.g), channel(hud.b));
        Emit("setHudColor", color);
    }

    void MapBridge::PushConfig() {
        nlohmann::json j{
            {"debug", DebugTogglesEnabled()},
            {"fastTravelAllowed", fastTravelAllowedAtOpen_},
            {"freeTravel", OnVertibird()}
        };
        if (const auto settings = LoadUiSettings()) {
            j["settings"] = {
                {"mapMode", settings->mapMode},
                {"crt", settings->crt},
                {"crtCurve", settings->crtCurve},
                {"crtFlicker", settings->crtFlicker},
                {"scanlines", settings->scanlines},
                {"topoInterval", settings->topoInterval},
                {"topoRelief", settings->topoRelief / 100.0},
                {"topoLight", settings->topoLight},
                {"topoContours", settings->topoContours},
                {"topoCoast", settings->topoCoast},
                {"topoUnderwater", settings->topoUnderwater},
                {"showAll", settings->showAll},
                {"fastTravelAll", settings->fastTravelAll},
                {"activityOpen", settings->activityOpen},
                {"showReputation", settings->showReputation},
                {"activityTab", settings->activityTab},
                {"cursorSpeed", fusionui::common::PointerMultiplier()},
                {"layers", map_view::LoadLayers(UiSettingsPath())}
            };
        }
        Emit("setConfig", j.dump().c_str());
    }

    void MapBridge::PushDiscovery() {
        if (!world_) return;
        auto& registry = MapRegistry::Get();
        auto* root = registry.WorldForPack(world_);
        const auto worlds = world_->nativeDiscovery ? MapWorldspaces(root) : std::vector<RE::TESWorldSpace*>{root};
        auto* pipboy = RE::PipboyDataManager::GetSingleton();
        // Map marker -> ever cleared, for markers a LocTypeClearable location points at.
        std::unordered_map<std::uint32_t, bool> clearable;
        for (const auto& [location, marker] : registry.Clearable()) {
            auto& cleared = clearable[marker];
            cleared = cleared || location->everCleared;
        }
        std::vector<DiscoveryRow> rows;
        for (auto* world : worlds) {
            for (const auto& handle : registry.MarkerRefs(world)) {
                const auto ref = handle.get();
                auto* marker = ref ? ref->GetMapMarkerData() : nullptr;
                if (!marker) continue;
                int state;
                if (world_->nativeDiscovery) {
                    bool pipboyVisible = false;
                    if (pipboy) {
                        const auto it = pipboy->mapData.travelLocationsMarkers.find(marker);
                        if (it != pipboy->mapData.travelLocationsMarkers.end())
                            pipboyVisible = PipboyMemberInteger(it->second, "Visible").value_or(0) != 0;
                    }
                    const auto flags = MarkerFlags(marker);
                    state = map_marker::ResolveLocationState((flags & 0x01) != 0, pipboyVisible, (flags & 0x02) != 0);
                } else state = static_cast<int>(DiscoveryTracker::Get().GetState(ref->GetFormID()));
                const auto it = clearable.find(ref->GetFormID());
                rows.push_back({ref->GetFormID() & 0xFFFFFF, state, it == clearable.end() ? -1 : it->second ? 1 : 0});
            }
        }
        if (rows == lastDiscovery_) return;
        lastDiscovery_ = std::move(rows);
        auto states = nlohmann::json::array();
        for (const auto& [id, state, cleared] : lastDiscovery_) {
            if (cleared < 0) states.push_back({id, state});
            else states.push_back({id, state, cleared});
        }
        Emit("setDiscovery", states.dump().c_str());
    }

    // UI requests run on the game thread (ui::Native queues them there), so engine reads here
    // (player Z) and the compass MoveTo are safe without marshaling.
    void MapBridge::AddWaypoint(double px, double py) {
        if (!Active() || !world_ || !map_overlay::InBounds(px, py, world_->mapW, world_->mapH)) return;
        const bool local = hud_ && interiorCell_ != 0;
        if ((!local && world_ != MapRegistry::Get().Current()) || nukeTargetState_ == 1) return;
        double fx = 0.0, fy = 0.0;
        PxToWorld(px, py, fx, fy);
        auto* pc = RE::PlayerCharacter::GetSingleton();
        if (!pc) return;
        RE::TESWorldSpace* playerWorld = nullptr;
        RE::NiPoint3 position = pc->GetPosition();
        if (local) {
            const auto* cell = pc->GetParentCell();
            if (!cell || cell->GetFormID() != interiorCell_) return;
        } else if (!MapRegistry::Get().PlayerMapPosition(playerWorld, position) && !playerWorld) return;
        const float z = position.z;
        auto* mapRoot = MapRegistry::Get().WorldForPack(world_);
        const bool country = MapRegistry::Get().IsCountry(world_);
        if (local) Waypoint::Get().Clear();
        else {
            const auto offset = country ? std::optional(std::pair{0.0, 0.0}) : MapRegistry::Get().AtlasOffset(mapRoot);
            Waypoint::Get().Set({static_cast<float>(fx + (offset ? offset->first : 0)), static_cast<float>(fy + (offset ? offset->second : 0)), z,
                                 offset.has_value()});
        }
        spdlog::info("waypoint set: world ({:.1f},{:.1f},{:.1f}) [px {:.0f},{:.0f}]", fx, fy, z, px, py);

        if (country && !ProjectFromParentMap(mapRoot = playerWorld, MapRegistry::Get().WorldForPack(world_), fx, fy)) return;
        SetCustomMarker({ static_cast<float>(fx), static_cast<float>(fy), z },
                        local ? pc->GetParentCell() : mapRoot ? mapRoot->persistentCell : nullptr);
    }

    void MapBridge::ClearWaypoint() {
        Waypoint::Get().Clear();
        spdlog::info("waypoint cleared");

        // RemoveCustomMapMarker(pc) releases the marker handle, clears the path and fires the update.
        // OG id 451422 -> 0xEA7250 (1.10.163); AE id 2233022 -> 0xD632D0 (1.11.221).
        if (auto* pc = RE::PlayerCharacter::GetSingleton()) {
            using remove_marker_t = void (*)(RE::PlayerCharacter*);
            static REL::Relocation<remove_marker_t> removeCustomMapMarker{ REL::ID({ 451422, 2233022 }) };
            removeCustomMapMarker(pc);
        }
    }

    void MapBridge::PushWaypoint() {
        if (hud_ && interiorCell_) {
            auto* player = RE::PlayerCharacter::GetSingleton();
            const auto marker = player ? player->playerMapMarker.get() : RE::NiPointer<RE::TESObjectREFR>{};
            const auto* cell = marker ? marker->GetParentCell() : nullptr;
            if (!cell || cell->GetFormID() != interiorCell_) { Emit("setWaypoint", R"({"show":false})"); return; }
            const auto position = marker->GetPosition();
            double x = 0, y = 0;
            WorldToPx(position.x, position.y, x, y);
            Emit("setWaypoint", nlohmann::json{{"px", x}, {"py", y}}.dump());
            return;
        }
        auto cur = Waypoint::Get().Current();
        if (cur && cur->atlas && !MapRegistry::Get().IsCountry(world_)) {
            if (const auto offset = MapRegistry::Get().AtlasOffset(MapRegistry::Get().WorldForPack(world_))) {
                cur->x -= static_cast<float>(offset->first);
                cur->y -= static_cast<float>(offset->second);
            } else cur.reset();
        }
        if (!cur || world_ != MapRegistry::Get().Current()) { Emit("setWaypoint", "{\"show\":false}"); return; }
        double px = 0.0, py = 0.0;
        WorldToPx(cur->x, cur->y, px, py);
        const nlohmann::json j{ {"px", px}, {"py", py} };
        Emit("setWaypoint", j.dump().c_str());
    }

    void MapBridge::PushNukeTargeting() {
        if (nukeTargetState_ != 1 || nukeTargetRadius_ <= 0.0F) {
            Emit("setNukeTargeting", "{\"active\":false}");
            return;
        }
        auto* targetWorld = NukeSelectionWorld();
        if (!targetWorld) return;
        double centerPx = 0.0, centerPy = 0.0, edgePx = 0.0, edgePy = 0.0;
        double worldX = 0.0, worldY = 0.0;
        double edgeX = worldX + nukeTargetRadius_, edgeY = worldY;
        double yEdgeX = worldX, yEdgeY = worldY + nukeTargetRadius_;
        auto* root = MapRegistry::Get().WorldForPack(world_);
        if (!ProjectToParentMap(targetWorld, root, worldX, worldY) ||
            !ProjectToParentMap(targetWorld, root, edgeX, edgeY) ||
            !ProjectToParentMap(targetWorld, root, yEdgeX, yEdgeY)) return;
        WorldToPx(worldX, worldY, centerPx, centerPy);
        WorldToPx(edgeX, edgeY, edgePx, edgePy);
        double yEdgePx = 0.0, yEdgePy = 0.0;
        WorldToPx(yEdgeX, yEdgeY, yEdgePx, yEdgePy);
        const nlohmann::json j{
            {"active", true},
            {"radiusWorld", nukeTargetRadius_},
            {"radiusPx", std::abs(edgePx - centerPx)},
            {"radiusPxY", std::abs(yEdgePy - centerPy)}
        };
        Emit("setNukeTargeting", j.dump().c_str());
    }
}
