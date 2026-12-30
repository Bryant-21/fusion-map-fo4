#include "map/MapModel.h"
#include "ui/UiText.h"

#include "map/view/Palette.h"
#include "map/MapPreferences.h"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

namespace fo76mm {
    namespace {
        using nlohmann::json;

        double Num(const json& j, const char* key, double fallback) {
            const auto it = j.find(key);
            return it != j.end() && it->is_number() ? it->get<double>() : fallback;
        }

        bool Bool(const json& j, const char* key, bool fallback) {
            const auto it = j.find(key);
            return it != j.end() && it->is_boolean() ? it->get<bool>() : fallback;
        }

        std::string Str(const json& j, const char* key, std::string fallback = {}) {
            const auto it = j.find(key);
            if (it == j.end()) return fallback;
            if (it->is_string()) return it->get<std::string>();
            if (it->is_number_integer()) return std::to_string(it->get<std::int64_t>());
            return fallback;
        }

        const json& Arr(const json& j, const char* key) {
            static const json empty = json::array();
            const auto it = j.find(key);
            return it != j.end() && it->is_array() ? *it : empty;
        }

        view::MarkerKind KindOf(const std::string& kind) {
            if (kind == "quest") return view::MarkerKind::Quest;
            if (kind == "event") return view::MarkerKind::Event;
            if (kind == "actor") return view::MarkerKind::Actor;
            if (kind == "pin") return view::MarkerKind::Pin;
            return view::MarkerKind::Location;
        }

        view::Marker ParseMarker(const json& j) {
            view::Marker m;
            m.id = Str(j, "id");
            m.name = Str(j, "name");
            m.sym = Str(j, "sym");
            m.px = Num(j, "px", 0);
            m.py = Num(j, "py", 0);
            m.kind = KindOf(Str(j, "kind"));
            m.st = static_cast<int>(Num(j, "st", 0));
            m.ft = Bool(j, "ft", true);
            m.disabled = Bool(j, "disabled", false);
            if (const auto it = j.find("travel_min"); it != j.end() && it->is_number()) m.travelMin = it->get<double>();
            if (const auto it = j.find("distance"); it != j.end() && it->is_number()) m.distance = it->get<double>();
            m.interior = Str(j, "interior");
            m.town = Str(j, "town");
            m.favoriteKey = Str(j, "favorite_key");
            m.destination = Str(j, "destination");
            m.activity = Str(j, "activity");
            m.tracked = Bool(j, "tracked", true);
            m.mainQuest = Bool(j, "mainQuest", false);
            m.hostile = Bool(j, "hostile", false);
            m.neutral = Bool(j, "neutral", false);
            m.companion = Bool(j, "companion", false);
            m.pet = Bool(j, "pet", false);
            m.vendor = Bool(j, "vendor", false);
            m.traveling = Bool(j, "traveling", false);
            m.detected = Bool(j, "detected", false);
            m.seen = Bool(j, "seen", true);
            m.deg = Num(j, "deg", 0);
            m.dead = Bool(j, "dead", false);
            m.level = static_cast<int>(Num(j, "level", 0));
            m.enemyLevel = static_cast<int>(Num(j, "enemy_level", 0));
            m.stars = static_cast<int>(Num(j, "stars", 0));
            m.floor = static_cast<int>(Num(j, "floor", -1));
            m.team = static_cast<std::uint32_t>(Num(j, "team", 0));
            m.teamPlace = static_cast<int>(Num(j, "teamPlace", 0));
            m.locationCategory = Str(j, "category");
            m.locationCategory = view::ClassifyLocation(m);
            return m;
        }

        std::optional<double> OptNum(const json& j, const char* key) {
            const auto it = j.find(key);
            if (it == j.end() || !it->is_number() || !std::isfinite(it->get<double>())) return std::nullopt;
            return it->get<double>();
        }

        WorldState::Workshop ParseWorkshop(const json& s) {
            WorldState::Workshop ws;
            ws.id = Str(s, "id");
            ws.name = Str(s, "name");
            ws.sym = Str(s, "sym");
            ws.markerId = Str(s, "markerId");
            ws.px = Num(s, "px", 0);
            ws.py = Num(s, "py", 0);
            ws.discovered = Bool(s, "discovered", false);
            ws.underAttack = Bool(s, "underAttack", false);
            if (const auto owned = s.find("owned"); owned != s.end() && owned->is_boolean()) ws.owned = owned->get<bool>();
            if (const auto stats = s.find("stats"); stats != s.end() && stats->is_object()) {
                ws.stats.population = OptNum(*stats, "population");
                ws.stats.happiness = OptNum(*stats, "happiness");
                ws.stats.food = OptNum(*stats, "food");
                ws.stats.water = OptNum(*stats, "water");
                ws.stats.power = OptNum(*stats, "power");
                ws.stats.defense = OptNum(*stats, "defense");
                ws.stats.beds = OptNum(*stats, "beds");
            }
            return ws;
        }

        std::vector<std::string> Strings(const json& j, const char* key) {
            std::vector<std::string> out;
            for (const auto& v : Arr(j, key))
                if (v.is_string()) out.push_back(v.get<std::string>());
            return out;
        }

        std::unordered_map<std::string, std::string> Labels(const json& j) {
            std::unordered_map<std::string, std::string> out;
            if (const auto it = j.find("labels"); it != j.end() && it->is_object())
                for (const auto& [key, value] : it->items())
                    if (value.is_string()) out[key] = value.get<std::string>();
            return out;
        }

        ActivityEntry ParseActivityEntry(const json& j) {
            ActivityEntry e;
            e.base.id = Str(j, "id");
            e.base.name = Str(j, "name");
            e.base.kind = Str(j, "kind", "quest");
            e.base.sym = Str(j, "sym");
            e.base.description = Str(j, "description");
            e.base.tracked = Bool(j, "tracked", false);
            e.base.hasPoint = OptNum(j, "px").has_value() && OptNum(j, "py").has_value();
            e.base.px = Num(j, "px", 0);
            e.base.py = Num(j, "py", 0);
            e.stage = static_cast<int>(Num(j, "stage", 0));
            e.art = Str(j, "art");
            e.category = Str(j, "category", "side");
            e.recent = static_cast<int>(Num(j, "recent", -1));
            for (const auto& o : Arr(j, "objectives")) {
                if (!o.is_object()) continue;
                const auto state = Str(o, "state");
                e.objectives.push_back({Str(o, "text"), state == "done"     ? Objective::State::Done
                                                        : state == "failed" ? Objective::State::Failed
                                                                            : Objective::State::Active});
                e.base.objectiveTexts.push_back(e.objectives.back().text);
            }
            if (const auto d = j.find("details"); d != j.end() && d->is_object()) {
                e.phase = Str(*d, "phase");
                e.difficulty = Str(*d, "difficulty");
                e.remainingSeconds = OptNum(*d, "remainingSeconds");
                e.rewards = Strings(*d, "rewards");
            }
            return e;
        }

        ActivityMarker ParseActivityMarker(const json& j) {
            ActivityMarker a;
            a.marker = ParseMarker(j);
            a.sourceHandle = static_cast<std::uint32_t>(Num(j, "sourceHandle", 0));
            a.rx = Num(j, "rx", 0);
            a.ry = Num(j, "ry", 0);
            a.area = Bool(j, "area", false);
            a.inside = Bool(j, "inside", false);
            a.distance = OptNum(j, "distance");
            return a;
        }

        MissionSource ParseMissionSource(const json& j, const char* key) {
            MissionSource source;
            const auto it = j.find(key);
            if (it == j.end() || !it->is_object()) return source;
            source.present = true;
            source.ready = Bool(*it, "ready", false);
            source.active = Bool(*it, "active", false);
            source.fullRewardReadyAt = OptNum(*it, "fullRewardReadyAt");
            for (const auto& c : Arr(*it, "choices"))
                if (c.is_object())
                    source.choices.push_back({static_cast<int>(Num(c, "id", 0)), Str(c, "label"), Str(c, "image"), Str(c, "quest")});
            for (const auto& marker : Arr(*it, "markers"))
                if (marker.is_string() && !marker.get<std::string>().empty()) source.markers.push_back(marker.get<std::string>());
            return source;
        }

        std::string ChallengeSummary(const json& j) {
            std::string summary;
            for (const std::string key : {"daily", "weekly"}) {
                const auto it = j.find(key);
                if (it == j.end() || !it->is_object()) continue;
                const auto completed = it->find("completed"), total = it->find("total");
                if (completed == it->end() || total == it->end() || !completed->is_number_integer() || !total->is_number_integer())
                    continue;
                const auto c = completed->get<std::int64_t>(), t = total->get<std::int64_t>();
                if (c < 0 || t < c) continue;
                if (!summary.empty()) summary += " \xC2\xB7 ";
                summary += key == "daily" ? i18n::Format("Daily {}/{}", c, t) : i18n::Format("Weekly {}/{}", c, t);
            }
            return summary;
        }

        void ApplyIconColors(const PreferencesState& p) {
            view::SetIconColors({view::ParseColor(p.iconEnemyColor), view::ParseColor(p.iconFriendlyColor),
                view::ParseColor(p.iconCompanionColor), view::ParseColor(p.iconQuestColor), view::ParseColor(p.iconPlayerColor)});
        }

        std::shared_ptr<std::vector<view::Marker>> ParseActors(const json& j) {
            auto actors = std::make_shared<std::vector<view::Marker>>();
            for (const auto& m : Arr(j, "actors")) {
                if (!m.is_object() || Str(m, "name").empty()) continue;
                auto actor = ParseMarker(m);
                actor.kind = view::MarkerKind::Actor;
                actor.ft = false;
                actor.stars = std::clamp(actor.stars, 0, 5);
                actor.level = std::max(0, actor.level);
                actors->push_back(std::move(actor));
            }
            return actors;
        }

        std::shared_ptr<ActivitiesState> ParseActivities(const json& j) {
            auto a = std::make_shared<ActivitiesState>();
            a->world = Str(j, "world");
            for (const auto& e : Arr(j, "entries"))
                if (e.is_object()) a->entries.push_back(ParseActivityEntry(e));
            for (const auto& m : Arr(j, "markers"))
                if (m.is_object()) a->markers.push_back(ParseActivityMarker(m));
            for (const auto& s : Arr(j, "workshops"))
                if (s.is_object()) a->workshops.push_back(ParseWorkshop(s));
            for (const auto& area : Arr(j, "areas")) {
                if (!area.is_object()) continue;
                auto parsed = ParseActivityMarker(area);
                if (parsed.rx > 0 && parsed.ry > 0 && std::isfinite(parsed.rx) && std::isfinite(parsed.ry))
                    a->areas.push_back(std::move(parsed));
            }
            if (const auto missions = j.find("missions"); missions != j.end() && missions->is_object()) {
                a->dailyOps = ParseMissionSource(*missions, "dailyOps");
                a->expeditions = ParseMissionSource(*missions, "expeditions");
                a->raids = ParseMissionSource(*missions, "raids");
            }
            if (const auto c = j.find("challenges"); c != j.end() && c->is_object() && Bool(*c, "available", false)) {
                a->challengesAvailable = true;
                a->challengesSummary = ChallengeSummary(*c);
            }
            return a;
        }

        std::shared_ptr<PhotoGalleryState> ParsePhotos(const json& j, const PhotoGalleryState& previous) {
            auto p = std::make_shared<PhotoGalleryState>();
            p->known = true;
            p->providerAvailable = Bool(j, "providerAvailable", previous.providerAvailable);
            p->available = Bool(j, "available", false);
            p->captureEnabled = Bool(j, "captureEnabled", false);
            p->error = Str(j, "error");
            if (p->available)
                for (const auto& photo : Arr(j, "photos")) {
                    if (!photo.is_object() || Str(photo, "id").empty()) continue;
                    p->photos.push_back({Str(photo, "id"), Str(photo, "name"), Str(photo, "provenance"),
                                         static_cast<std::int64_t>(Num(photo, "modified", 0)),
                                         static_cast<int>(Num(photo, "width", 0)), static_cast<int>(Num(photo, "height", 0))});
                }
            return p;
        }

        std::shared_ptr<OverlaysState> ParseOverlays(const json& j) {
            auto o = std::make_shared<OverlaysState>();
            for (const auto& z : Arr(j, "zones")) {
                if (!z.is_object()) continue;
                const auto rx = Num(z, "rx", 0), ry = Num(z, "ry", 0);
                if (!(rx > 0) || !(ry > 0)) continue;
                // Tales sends inbound as 1 / 0.
                const auto inbound = z.find("inbound");
                const bool isInbound = inbound != z.end() && ((inbound->is_boolean() && inbound->get<bool>()) ||
                                                              (inbound->is_number() && inbound->get<double>() != 0));
                o->zones.push_back({Num(z, "px", 0), Num(z, "py", 0), rx, ry, Str(z, "label"), OptNum(z, "remaining"), isInbound});
            }
            for (const auto& polygon : Arr(j, "exclusions")) {
                if (!polygon.is_array()) continue;
                std::vector<std::pair<double, double>> points;
                for (const auto& point : polygon)
                    if (point.is_array() && point.size() == 2 && point[0].is_number() && point[1].is_number())
                        points.emplace_back(point[0].get<double>(), point[1].get<double>());
                if (points.size() >= 3) o->exclusions.push_back(std::move(points));
            }
            return o;
        }

        std::shared_ptr<ReputationState> ParseReputation(const json& j) {
            auto r = std::make_shared<ReputationState>();
            for (const auto& f : Arr(j, "factions")) {
                if (!f.is_object()) continue;
                int tierIndex = -1;
                if (const auto tier = f.find("tierIndex"); tier != f.end() && tier->is_number_integer() && *tier >= 0 && *tier <= 6)
                    tierIndex = tier->get<int>();
                r->factions.push_back({Str(f, "code"), Str(f, "name"), Str(f, "tier"), Num(f, "value", 0),
                                       std::clamp(Num(f, "progress", 0), 0.0, 1.0), Num(f, "remaining", 0),
                                       Bool(f, "maximum", false), tierIndex});
            }
            r->labels = Labels(j);
            return r;
        }

        std::shared_ptr<RespawnState> ParseRespawnOpen(const json& j) {
            auto r = std::make_shared<RespawnState>();
            r->active = true;
            r->sequence = static_cast<std::uint32_t>(Num(j, "sequence", 0));
            for (const auto& c : Arr(j, "choices"))
                if (c.is_object())
                    r->choices.push_back({static_cast<std::uint32_t>(Num(c, "id", 0)), Str(c, "name"), Num(c, "px", 0), Num(c, "py", 0),
                                          c.contains("px") && c.contains("py")});
            r->labels = Labels(j);
            return r;
        }

        std::shared_ptr<WorldState> ParseWorld(const json& j) {
            auto w = std::make_shared<WorldState>();
            w->id = Str(j, "id");
            w->worldspace = Str(j, "worldspace");
            w->terrainPlugin = Str(j, "terrain_plugin");
            w->terrainObject = static_cast<std::uint32_t>(Num(j, "terrain_object", 0));
            w->scenePlugin = Str(j, "scene_plugin");
            w->sceneObject = static_cast<std::uint32_t>(Num(j, "scene_object", 0));
            w->title = Str(j, "title");
            w->image = Str(j, "image");
            w->nukeImage = Str(j, "nuke_image");
            w->settingsKey = Str(j, "marker_settings_key");
            w->mapW = Num(j, "map_w", 0);
            w->mapH = Num(j, "map_h", 0);
            w->markerScale = Num(j, "marker_scale", 0.75);
            w->markerDefaultScale = Num(j, "marker_default_scale", 0.75);
            w->markerColorize = Bool(j, "marker_colorize", false);
            w->markerColor = Str(j, "marker_color");
            w->markerColorSet = Str(j, "marker_color_set");
            w->markerDefaultColor = Str(j, "marker_default_color");
            w->hasBaked = Bool(j, "has_baked", false);
            w->playerWorld = Bool(j, "player_world", true);
            if (const auto b = j.find("world_bounds"); b != j.end() && b->is_object())
                w->worldBounds = {Num(*b, "left", 0), Num(*b, "top", 0), Num(*b, "right", 0), Num(*b, "bottom", 0)};
            if (const auto it = j.find("saved_view"); it != j.end() && it->is_object()) {
                const view::SavedView saved{Num(*it, "x", NAN), Num(*it, "y", NAN), Num(*it, "zoom", NAN)};
                if (view::IsValid(saved)) w->savedView = saved;
            }
            for (const auto& m : Arr(j, "markers"))
                if (m.is_object()) w->markers.push_back(ParseMarker(m));
            for (const auto& r : Arr(j, "region_labels")) {
                if (!r.is_object()) continue;
                view::RegionLabel label{Str(r, "name"), Num(r, "px", NAN), Num(r, "py", NAN)};
                if (!label.name.empty() && std::isfinite(label.px) && std::isfinite(label.py) &&
                    label.px >= 0 && label.py >= 0 && label.px <= w->mapW && label.py <= w->mapH)
                    w->regionLabels.push_back(std::move(label));
            }
            for (const auto& f : Arr(j, "favorites"))
                if (f.is_string()) w->favorites.push_back(f.get<std::string>());
            if (const auto it = j.find("supply_lines"); it != j.end() && it->is_object()) {
                for (const auto& line : Arr(*it, "lines")) {
                    const auto a = line.find("a"), b = line.find("b");
                    if (a == line.end() || b == line.end() || !a->is_object() || !b->is_object()) continue;
                    w->supplyLines.push_back({Num(*a, "px", 0), Num(*a, "py", 0), Num(*b, "px", 0), Num(*b, "py", 0)});
                }
                for (const auto& p : Arr(*it, "points"))
                    if (p.is_object()) w->supplyPoints.emplace_back(Num(p, "px", 0), Num(p, "py", 0));
            }
            for (const auto& s : Arr(j, "workshops"))
                if (s.is_object()) w->workshops.push_back(ParseWorkshop(s));
            // A workshop location is the player's only while WorkshopScript.OwnedByPlayer says so.
            for (auto& marker : w->markers) {
                marker.workshop = marker.kind == view::MarkerKind::Location &&
                    std::ranges::any_of(w->workshops, [&](const WorldState::Workshop& ws) {
                        return ws.owned.value_or(false) && !ws.markerId.empty() && ws.markerId == marker.id;
                    });
                if (marker.workshop) marker.locationCategory = view::ClassifyLocation(marker);
            }
            for (const auto& m : Arr(j, "available_maps"))
                if (m.is_object()) w->availableMaps.push_back({
                    Str(m, "id"), Str(m, "title"), Str(m, "image"),
                    Num(m, "left", 0), Num(m, "top", 0), Num(m, "right", 0), Num(m, "bottom", 0),
                    Num(m, "u0", 0), Num(m, "v0", 0), Num(m, "u1", 1), Num(m, "v1", 1),
                    {Str(m, "terrain_world"), Str(m, "terrain_plugin"), static_cast<std::uint32_t>(Num(m, "terrain_object", 0)),
                     {Num(m, "west", 0), Num(m, "north", 0), Num(m, "east", 0), Num(m, "south", 0)}}});
            for (const auto& t : Arr(j, "towns"))
                if (t.is_object()) w->towns.push_back({Str(t, "name"), Num(t, "x", 0), Num(t, "y", 0),
                    std::clamp(static_cast<int>(Num(t, "size", 0)), 0, 2)});
            w->localX = Num(j, "local_x", 0);
            w->localY = Num(j, "local_y", 0);
            return w;
        }

        std::shared_ptr<ConfigState> ParseConfig(const json& j) {
            auto c = std::make_shared<ConfigState>();
            c->debug = Bool(j, "debug", false);
            c->fastTravelAllowed = Bool(j, "fastTravelAllowed", true);
            c->freeTravel = Bool(j, "freeTravel", false);
            if (const auto s = j.find("settings"); s != j.end() && s->is_object()) {
                c->mapMode = Str(*s, "mapMode", c->mapMode);
                c->crt = Bool(*s, "crt", false);
                c->crtCurve = Bool(*s, "crtCurve", false);
                c->crtFlicker = Bool(*s, "crtFlicker", false);
                c->scanlines = Bool(*s, "scanlines", false);
                c->topoInterval = std::clamp(Num(*s, "topoInterval", 0), 0.0, 4096.0);
                c->topoRelief = std::clamp(Num(*s, "topoRelief", 2), 0.0, 6.0);
                c->topoLight = std::clamp(Num(*s, "topoLight", 315), 0.0, 360.0);
                c->topoContours = Bool(*s, "topoContours", true);
                c->topoCoast = Bool(*s, "topoCoast", true);
                c->topoUnderwater = Bool(*s, "topoUnderwater", c->mapMode == "topo_ocean");
                c->showAll = Bool(*s, "showAll", false);
                c->fastTravelAll = Bool(*s, "fastTravelAll", false);
                c->activityOpen = Bool(*s, "activityOpen", true);
                c->showReputation = Bool(*s, "showReputation", true);
                c->activityTab = Str(*s, "activityTab", c->activityTab);
                c->cursorSpeed = std::clamp(Num(*s, "cursorSpeed", c->cursorSpeed), 0.5, 4.0);
                if (const auto l = s->find("layers"); l != s->end() && l->is_object()) {
                    auto& layers = c->layers;
                    layers.locations = Bool(*l, "locations", true);
                    layers.quests = Bool(*l, "quests", true);
                    layers.actors = Bool(*l, "actors", true);
                    layers.events = Bool(*l, "events", true);
                    layers.zones = Bool(*l, "zones", true);
                }
            }
            if (!c->debug) c->showAll = c->fastTravelAll = false;
            return c;
        }

        std::shared_ptr<PreferencesState> ParsePreferences(const json& j) {
            auto p = std::make_shared<PreferencesState>();
            p->friendly = Bool(j, "friendly", p->friendly);
            p->enemies = Bool(j, "enemies", p->enemies);
            p->companions = Bool(j, "companions", p->companions);
            p->corpses = Bool(j, "corpses", p->corpses);
            p->vendors = Bool(j, "vendors", p->vendors);
            p->legendaryOnly = Bool(j, "legendaryOnly", p->legendaryOnly);
            p->detectedOnly = Bool(j, "detectedOnly", p->detectedOnly);
            p->alternateColors = Bool(j, "alternateColors", p->alternateColors);
            if (const auto* palette = view::FindColorblindPalette(Str(j, "colorblindPalette"))) p->colorblindPalette = palette->id;
            p->clusters = Bool(j, "clusters", p->clusters);
            p->legend = Bool(j, "legend", p->legend);
            p->questMarkerPreview = Bool(j, "questMarkerPreview", p->questMarkerPreview);
            p->paidTravel = Bool(j, "paidTravel", p->paidTravel);
            p->travelFromAllInteriors = Bool(j, "travelFromAllInteriors", p->travelFromAllInteriors);
            p->survivalFastTravel = Bool(j, "survivalFastTravel", p->survivalFastTravel);
            p->instantFastTravel = Bool(j, "instantFastTravel", p->instantFastTravel);
            p->arrowQuestNames = Bool(j, "arrowQuestNames", p->arrowQuestNames);
            const auto normalized = NormalizeMapPreferences(j);
            p->neutral = normalized["neutral"];
            p->minimap = normalized["minimap"];
            p->minimapRealistic = normalized["minimapRealistic"];
            p->minimapShape = normalized["minimapShape"];
            p->minimapStyle = normalized["minimapStyle"];
            p->glanceStyle = normalized["glanceStyle"];
            p->minimapBorder = normalized["minimapBorder"];
            p->interiorDoors = normalized["interiorDoors"];
            p->outdoorDoors = normalized["outdoorDoors"];
            p->outdoorDoorRange = normalized["outdoorDoorRange"];
            p->travelCostMultiplier = normalized["travelCostMultiplier"];
            p->townNames = normalized["townNames"];
            p->untrackedQuests = normalized["untrackedQuests"];
            p->enemyLevels = normalized["enemyLevels"];
            p->characterInfo = normalized["characterInfo"];
            p->worldSwitcher = normalized["worldSwitcher"];
            p->minimapX = normalized["minimapX"];
            p->minimapY = normalized["minimapY"];
            p->minimapSize = normalized["minimapSize"];
            p->minimapRange = normalized["minimapRange"];
            p->minimapInteriorRange = normalized["minimapInteriorRange"];
            p->minimapNorthUp = normalized["minimapNorthUp"];
            p->minimapOpacity = normalized["minimapOpacity"];
            p->minimapIconScale = normalized["minimapIconScale"];
            p->minimapEnemyShape = normalized["minimapEnemyShape"];
            p->minimapFriendlyShape = normalized["minimapFriendlyShape"];
            p->minimapCompanionShape = normalized["minimapCompanionShape"];
            p->minimapQuestEdge = normalized["minimapQuestEdge"];
            p->minimapSightOnly = normalized["minimapSightOnly"];
            p->minimapEnemiesInCombat = normalized["minimapEnemiesInCombat"];
            p->teamMap = normalized["teamMap"];
            p->teamMinimap = normalized["teamMinimap"];
            p->travelingVendors = normalized["travelingVendors"];
            p->iconEnemyColor = normalized["iconEnemyColor"];
            p->iconFriendlyColor = normalized["iconFriendlyColor"];
            p->iconCompanionColor = normalized["iconCompanionColor"];
            p->iconQuestColor = normalized["iconQuestColor"];
            p->iconPlayerColor = normalized["iconPlayerColor"];
            p->interfaceScale = normalized["interfaceScale"];
            p->uiColor = normalized["uiColor"];
            p->workshopMode = normalized["workshopMode"];
            p->questTab = normalized["questTab"];
            p->questSort = normalized["questSort"];
            p->questArt = normalized["questArt"];
            p->mOpens = normalized["mOpens"];
            p->glanceRange = normalized["glanceRange"];
            p->glanceRealistic = normalized["glanceRealistic"];
            p->glanceHold = normalized["glanceHold"];
            p->realisticSize = normalized["realisticSize"];
            p->pauseGame = normalized["pauseGame"];
            p->twelveHourClock = normalized["twelveHourClock"];
            p->fogOfWar = normalized["fogOfWar"];
            p->recordTrail = normalized["recordTrail"];
            p->showTrail = normalized["showTrail"];
            p->trailAllSessions = normalized["trailAllSessions"];
            p->showSupplyLines = normalized["showSupplyLines"];
            p->trailInterval = normalized["trailInterval"];
            p->locationCategories = normalized["locationCategories"];
            p->savedLocationCategories = normalized["savedLocationCategories"];
            p->actorRadius = std::clamp(Num(j, "actorRadius", p->actorRadius), 4096.0, 16384.0);
            p->textScale = std::clamp(Num(j, "textSize", p->textScale), 1.0, 1.4);
            return p;
        }

        std::shared_ptr<StatusState> ParseStatus(const json& j) {
            auto s = std::make_shared<StatusState>();
            if (const auto c = j.find("calendar"); c != j.end() && c->is_object()) {
                s->hasCalendar = true;
                s->year = static_cast<int>(Num(*c, "year", 0));
                s->month = static_cast<int>(Num(*c, "month", 0));
                s->day = static_cast<int>(Num(*c, "day", 0));
                s->hour = static_cast<int>(Num(*c, "hour", 0));
                s->minute = static_cast<int>(Num(*c, "minute", 0));
                s->clock = Num(*c, "clock", s->hour * 60 + s->minute);
            }
            s->caps = Num(j, "caps", -1);
            s->scrip = Num(j, "scrip", -1);
            s->weight = Num(j, "currentWeight", -1);
            s->maxWeight = Num(j, "maxWeight", -1);
            s->level = Num(j, "level", -1);
            s->health = Num(j, "health", -1);
            s->maxHealth = Num(j, "maxHealth", -1);
            s->weapon = Str(j, "weapon");
            return s;
        }

        std::shared_ptr<TravelQuote> ParseTravelQuote(const json& j) {
            auto q = std::make_shared<TravelQuote>();
            q->request = static_cast<std::uint32_t>(Num(j, "request", 0));
            q->world = Str(j, "world");
            q->error = Str(j, "error");
            q->quote = Str(j, "quote");
            q->name = Str(j, "name");
            q->cost = static_cast<int>(Num(j, "cost", -1));
            q->caps = static_cast<int>(Num(j, "caps", 0));
            q->discount = static_cast<int>(Num(j, "discount", 0));
            q->differentRegion = Bool(j, "differentRegion", false);
            return q;
        }
    }

    const MissionChoice* RaidForMarker(const ActivitiesState& activities, const std::string& markerId) {
        const auto& raids = activities.raids;
        if (!raids.present || raids.choices.empty() || markerId.empty() ||
            std::find(raids.markers.begin(), raids.markers.end(), markerId) == raids.markers.end())
            return nullptr;
        return &raids.choices.front();
    }

    const MissionChoice* RaidAbandonForMarker(const ActivitiesState& activities, const std::string& markerId) {
        if (!activities.raids.active || !RaidForMarker(activities, markerId)) return nullptr;
        for (const auto& choice : activities.raids.choices)
            if (choice.id == 1) return &choice;
        return nullptr;
    }

    void MapState::UseInteriorSurface(const MapState& local) {
        if (!interiorView) return;
        world = local.world && local.world->id.starts_with("interior:") ? local.world : nullptr;
        player = local.player;
        waypoint = local.waypoint;
        activities = local.activities;
        actors = local.actors;
        floors = local.floors;
        pins = local.pins;
        discovery = local.discovery;
        trail = local.trail;
        fog = local.fog;
        overlays = local.overlays;
        infestations = local.infestations;
        pinEditResult = local.pinEditResult;
        pinEditResults = local.pinEditResults;
    }

    MapModel& MapModel::Get() {
        static MapModel model;
        return model;
    }

    MapModel& MapModel::Hud() {
        static MapModel model;
        return model;
    }

    void MapModel::ShareSettings(const MapState& source) {
        std::scoped_lock lock(mutex_);
        state_.preferences = source.preferences;
        state_.config = source.config;
        state_.hudColor = source.hudColor;
        state_.accent = source.accent;
    }

    void MapModel::Apply(std::string_view name, std::string_view payload) {
        if (name == "setInteriorView" || name == "setInteriorAvailable") {
            std::scoped_lock lock(mutex_);
            (name == "setInteriorView" ? state_.interiorView : state_.interiorAvailable) = payload == "true";
            return;
        }
        if (name == "setMapNotice") {
            std::scoped_lock lock(mutex_);
            notices_.emplace_back(payload);
            return;
        }
        if (name == "B21RespawnNotice") {
            std::scoped_lock lock(mutex_);
            auto respawn = std::make_shared<RespawnState>(*state_.respawn);
            respawn->notice = payload;
            ++respawn->notices;
            state_.respawn = std::move(respawn);
            return;
        }
        if (name == "pinEditResult") {
            std::scoped_lock lock(mutex_);
            state_.pinEditResult = payload;
            ++state_.pinEditResults;
            return;
        }
        if (name == "centerMarker") {
            std::scoped_lock lock(mutex_);
            state_.centerMarker = payload;
            ++state_.centerMarkerRequests;
            return;
        }
        if (name == "setInputDevice") {
            std::scoped_lock lock(mutex_);
            state_.gamepad = payload == "gamepad";
            return;
        }
        if (name == "setAccent" || name == "setHudColor") {
            const auto c = view::ParseColor(payload);
            if (!c) return;
            std::scoped_lock lock(mutex_);
            auto& color = name == "setHudColor" ? state_.hudColor : state_.accent;
            color = 0xFF000000u | static_cast<std::uint32_t>(c->b) << 16 | static_cast<std::uint32_t>(c->g) << 8 |
                    static_cast<std::uint32_t>(c->r);
            return;
        }
        if (name == "onShow" || name == "onHide" || name == "centerPlayer" || name == "resetMapSession") {
            std::scoped_lock lock(mutex_);
            if (name == "onShow") ++state_.showCount;
            else if (name == "onHide") ++state_.hideCount;
            else if (name == "centerPlayer") ++state_.centerRequests;
            else {
                ++state_.sessionResets;
                state_.world.reset();
                state_.pins = std::make_shared<std::vector<Pin>>();
                state_.trail = std::make_shared<TrailState>();
                state_.fog = std::make_shared<FogState>();
                state_.infestations = std::make_shared<InfestationsState>();
                state_.liveMarkers = std::make_shared<LiveMarkersState>();
                state_.destinationPick = std::make_shared<DestinationPickState>();
                state_.travelQuote.reset();
            }
            return;
        }

        const auto j = json::parse(payload, nullptr, false);
        if (j.is_discarded()) return;

        if (name == "setDiscovery") {
            if (!j.is_array()) return;
            auto disc = std::make_shared<std::unordered_map<std::uint32_t, int>>();
            auto cleared = std::make_shared<std::unordered_map<std::uint32_t, bool>>();
            for (const auto& entry : j) {
                if (!entry.is_array() || entry.size() < 2 || !entry[0].is_number_unsigned() || !entry[1].is_number()) continue;
                const auto id = entry[0].get<std::uint32_t>();
                (*disc)[id] = entry[1].get<int>();
                if (entry.size() > 2 && entry[2].is_number()) (*cleared)[id] = entry[2].get<int>() != 0;
            }
            std::scoped_lock lock(mutex_);
            state_.discovery = std::move(disc);
            state_.cleared = std::move(cleared);
            return;
        }
        if (!j.is_object()) return;

        std::scoped_lock lock(mutex_);
        if (name == "setWorld") {
            state_.world = ParseWorld(j);
            if (state_.trail->world != state_.world->id) state_.trail = std::make_shared<TrailState>();
            if (state_.fog->world != state_.world->id) state_.fog = std::make_shared<FogState>();
        } else if (name == "setConfig") {
            state_.config = ParseConfig(j);
        } else if (name == "setMapPreferences") {
            state_.preferences = ParsePreferences(j);
            ApplyIconColors(*state_.preferences);
        } else if (name == "setExplorationFog") {
            if (!state_.world || Str(j, "world") != state_.world->id) return;
            auto fog = std::make_shared<FogState>();
            fog->world = state_.world->id;
            for (const auto& cell : Arr(j, "cells")) {
                if (!cell.is_array() || cell.size() != 4 || !std::ranges::all_of(cell, [](const auto& n) { return n.is_number(); })) continue;
                fog::Rect rect{cell[0].get<double>(), cell[1].get<double>(), cell[2].get<double>(), cell[3].get<double>()};
                if (std::isfinite(rect.left) && std::isfinite(rect.top) && std::isfinite(rect.right) && std::isfinite(rect.bottom) &&
                    rect.left < rect.right && rect.top < rect.bottom && fog->explored.size() < fog::MaxCells) fog->explored.push_back(rect);
            }
            state_.fog = std::move(fog);
        } else if (name == "setExplorationTrail") {
            if (!state_.world || Str(j, "world") != state_.world->id) return;
            auto trail = std::make_shared<TrailState>();
            trail->world = state_.world->id;
            trail->full = Bool(j, "full", false);
            trail->currentSession = static_cast<std::uint32_t>(std::clamp(Num(j, "currentSession", 0), 0.0, static_cast<double>(UINT32_MAX)));
            trail->storedBytes = static_cast<std::size_t>(std::clamp(Num(j, "storedBytes", 0), 0.0, static_cast<double>(fo76mm::trail::MaxBytes)));
            bool start = true;
            for (const auto& p : Arr(j, "points")) {
                if (!p.is_array() || (p.size() != 3 && p.size() != 5) || !p[0].is_number() || !p[1].is_number() || !p[2].is_boolean()) {
                    start = true;
                    continue;
                }
                const float x = p[0].get<float>(), y = p[1].get<float>();
                if (!std::isfinite(x) || !std::isfinite(y)) { start = true; continue; }
                if (p.size() == 5 && (!p[3].is_number_unsigned() || !p[4].is_number_unsigned() || p[4].get<std::uint64_t>() > UINT32_MAX)) {
                    start = true;
                    continue;
                }
                trail->points.push_back({x, y, start || p[2].get<bool>(), p.size() == 5 ? p[3].get<std::uint64_t>() : 0,
                                        p.size() == 5 ? p[4].get<std::uint32_t>() : 0});
                start = false;
                if (trail->points.size() == trail::MaxPoints) break;
            }
            state_.trail = std::move(trail);
        } else if (name == "setMapPins") {
            // Pins for a region other than the one on screen are stale.
            if (!state_.world || Str(j, "world") != state_.world->id) return;
            auto pins = std::make_shared<std::vector<Pin>>();
            for (const auto& p : Arr(j, "pins")) {
                if (!p.is_object() || Num(p, "id", 0) <= 0 || !p.contains("name") || !p["name"].is_string()) continue;
                pins->push_back({static_cast<std::uint32_t>(Num(p, "id", 0)), Str(p, "region"), Str(p, "name"),
                                 Str(p, "category", "note"), Num(p, "x", 0), Num(p, "y", 0), Num(p, "px", 0), Num(p, "py", 0)});
            }
            state_.pins = std::move(pins);
        } else if (name == "setPlayer") {
            state_.player = std::make_shared<PlayerState>(
                PlayerState{Num(j, "px", 0), Num(j, "py", 0), Num(j, "deg", 0), Bool(j, "show", false), Bool(j, "combat", false)});
        } else if (name == "setWaypoint") {
            const bool show = !(j.contains("show") && j["show"] == false) && j.contains("px") && j["px"].is_number();
            state_.waypoint = std::make_shared<WaypointState>(WaypointState{show, Num(j, "px", 0), Num(j, "py", 0)});
        } else if (name == "setNukeTargeting") {
            state_.nuke = std::make_shared<NukeTargetingState>(
                NukeTargetingState{Bool(j, "active", false), Num(j, "radiusPx", 0), Num(j, "radiusPxY", 0)});
        } else if (name == "setMapStatus") {
            state_.status = ParseStatus(j);
        } else if (name == "setTravelQuote") {
            state_.travelQuote = ParseTravelQuote(j);
        } else if (name == "setTravelPreview") {
            state_.travelPreview = ParseTravelQuote(j);
        } else if (name == "setFloors") {
            state_.floors = {static_cast<int>(Num(j, "count", 1)), static_cast<int>(Num(j, "shown", -1))};
        } else if (name == "setHudActors") {
            if (!state_.world || Str(j, "world") != state_.world->id) return;
            state_.actors = ParseActors(j);
        } else if (name == "setActivities") {
            if (!state_.world || Str(j, "world") != state_.world->id || !j.contains("entries") || !j["entries"].is_array() ||
                !j.contains("markers") || !j["markers"].is_array())
                return;
            auto activities = ParseActivities(j);
            activities->sequence = ++sequence_;
            state_.activities = std::move(activities);
            // The HUD map's quest refresh carries no NPCs; setHudActors owns them there.
            if (j.contains("actors")) state_.actors = ParseActors(j);
        } else if (name == "setPhotoGalleryAvailability") {
            auto photos = std::make_shared<PhotoGalleryState>(*state_.photos);
            photos->known = true;
            photos->providerAvailable = Bool(j, "available", false);
            state_.photos = std::move(photos);
        } else if (name == "setPhotoGallery") {
            auto photos = ParsePhotos(j, *state_.photos);
            photos->sequence = ++sequence_;
            state_.photos = std::move(photos);
        } else if (name == "setMapOverlays") {
            if (!j.contains("zones") || !j["zones"].is_array() || !j.contains("exclusions") || !j["exclusions"].is_array()) return;
            state_.overlays = ParseOverlays(j);
        } else if (name == "B21TalesInfestations") {
            if (Num(j, "version", 0) != 1 || !j.contains("session") || !j["session"].is_number_unsigned() ||
                j["session"].get<std::uint64_t>() > UINT32_MAX || !j.contains("layers") || !j["layers"].is_array() ||
                !j.contains("fogs") || !j["fogs"].is_array()) return;
            const auto session = j["session"].get<std::uint32_t>();
            if (session < state_.infestations->session) return;
            auto infestations = std::make_shared<InfestationsState>();
            infestations->session = session;
            infestations->world = Str(j, "world");
            for (const auto& row : j["layers"]) {
                if (!row.is_object()) continue;
                const auto src = Str(row, "src");
                const auto scale = OptNum(row, "scale"), period = OptNum(row, "period");
                if (!src.starts_with("infestations/") || !src.ends_with(".dds") ||
                    src.substr(13).find_first_of("/\\:") != std::string::npos || src.find("..") != std::string::npos ||
                    !scale || *scale <= 0 || !period || *period <= 0) continue;
                infestations->layers.push_back({src, *scale, *period});
            }
            for (const auto& row : j["fogs"]) {
                if (!row.is_object()) continue;
                const auto px = OptNum(row, "px"), py = OptNum(row, "py"), radius = OptNum(row, "r");
                if (!px || !py || !radius || *radius <= 0) continue;
                InfestationsState::Fog fog{*px, *py, *radius, Bool(row, "discovered", false), {}, Str(row, "name")};
                const auto sx = OptNum(row, "sx"), sy = OptNum(row, "sy");
                if (fog.discovered && sx && sy) fog.site = std::pair{*sx, *sy};
                infestations->fogs.push_back(std::move(fog));
            }
            state_.infestations = std::move(infestations);
        } else if (name == "setLiveMarkers") {
            auto live = std::make_shared<LiveMarkersState>();
            live->world = Str(j, "world");
            for (const auto& m : Arr(j, "markers"))
                if (m.is_object()) live->markers.push_back(ParseMarker(m));
            for (const auto& r : Arr(j, "routes")) {
                if (!r.is_object()) continue;
                const auto ax = OptNum(r, "ax"), ay = OptNum(r, "ay"), bx = OptNum(r, "bx"), by = OptNum(r, "by");
                if (ax && ay && bx && by) live->routes.push_back({*ax, *ay, *bx, *by});
            }
            state_.liveMarkers = std::move(live);
        } else if (name == "setDestinationPick") {
            const auto sequence = static_cast<std::uint32_t>(Num(j, "sequence", 0));
            if (Bool(j, "active", false))
                state_.destinationPick = std::make_shared<DestinationPickState>(DestinationPickState{true, sequence, Str(j, "title"), Str(j, "label")});
            else if (state_.destinationPick->active && sequence == state_.destinationPick->sequence)
                state_.destinationPick = std::make_shared<DestinationPickState>();
        } else if (name == "B21TalesReputation") {
            state_.reputation = ParseReputation(j);
        } else if (name == "B21RespawnOpen") {
            state_.respawn = ParseRespawnOpen(j);
        } else if (name == "B21RespawnClose") {
            // A close for an older picker must not end the one on screen.
            if (!state_.respawn->active || static_cast<std::uint32_t>(Num(j, "sequence", 0)) != state_.respawn->sequence) return;
            auto respawn = std::make_shared<RespawnState>(*state_.respawn);
            respawn->active = false;
            respawn->choices.clear();
            state_.respawn = std::move(respawn);
        }
    }

    void MapModel::SetConfig(ConfigState config) {
        std::scoped_lock lock(mutex_);
        state_.config = std::make_shared<ConfigState>(std::move(config));
    }

    void MapModel::SetTrail(TrailState trail) {
        std::scoped_lock lock(mutex_);
        if (state_.world && trail.world == state_.world->id) state_.trail = std::make_shared<TrailState>(std::move(trail));
    }

    void MapModel::SetPreferences(PreferencesState preferences) {
        std::scoped_lock lock(mutex_);
        state_.preferences = std::make_shared<PreferencesState>(std::move(preferences));
        ApplyIconColors(*state_.preferences);
    }

    void MapModel::SetFog(FogState fog) {
        std::scoped_lock lock(mutex_);
        if (state_.world && fog.world == state_.world->id) state_.fog = std::make_shared<FogState>(std::move(fog));
    }

    void MapModel::SetEnemyLevels(EnemyLevelsState levels) {
        std::scoped_lock lock(mutex_);
        state_.enemyLevels = std::make_shared<EnemyLevelsState>(std::move(levels));
    }

    void MapModel::SetPlayer(PlayerState player) {
        for (double* value : {&player.px, &player.py, &player.deg, &player.view})
            if (!std::isfinite(*value)) *value = 0;
        std::scoped_lock lock(mutex_);
        if (*state_.player != player) state_.player = std::make_shared<PlayerState>(player);
    }

    void MapModel::SetQuestArt(QuestArt art) {
        std::scoped_lock lock(mutex_);
        state_.questArt = std::make_shared<QuestArt>(std::move(art));
    }

    bool MapModel::HasWorld() {
        std::scoped_lock lock(mutex_);
        return state_.world != nullptr;
    }

    MapState MapModel::Snapshot() {
        std::scoped_lock lock(mutex_);
        return state_;
    }

    std::vector<std::string> MapModel::TakeNotices() {
        std::scoped_lock lock(mutex_);
        return std::exchange(notices_, {});
    }

    void MapModel::PushPhotoImage(PhotoImage image) {
        std::scoped_lock lock(mutex_);
        photoImages_.push_back(std::move(image));
    }

    std::vector<PhotoImage> MapModel::TakePhotoImages() {
        std::scoped_lock lock(mutex_);
        return std::exchange(photoImages_, {});
    }

    void MapModel::Reset() {
        std::scoped_lock lock(mutex_);
        state_ = {};
        notices_.clear();
        photoImages_.clear();
    }
}
