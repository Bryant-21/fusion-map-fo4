#include "map/view/Markers.h"
#include "ui/UiText.h"

#include "map/view/MarkerIconKey.h"
#include "map/view/TravelText.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <map>
#include <utility>

namespace fo76mm::view {
    namespace {
        bool IsActor(const Marker& m) { return m.kind == MarkerKind::Actor; }
        bool IsPin(const Marker& m) { return m.kind == MarkerKind::Pin; }
        bool IsFriendlyVendor(const Marker& m) { return m.vendor && !m.hostile && !m.companion; }

        std::optional<std::uint32_t> ParseHexPrefix(std::string_view id) {
            std::uint64_t value = 0;
            std::size_t digits = 0;
            for (const char c : id) {
                if (!std::isxdigit(static_cast<unsigned char>(c))) break;
                value = value * 16 + static_cast<std::uint64_t>(std::isdigit(static_cast<unsigned char>(c))
                                                                    ? c - '0'
                                                                    : std::tolower(static_cast<unsigned char>(c)) - 'a' + 10);
                if (++digits > 8) return std::nullopt;
            }
            if (digits == 0) return std::nullopt;
            return static_cast<std::uint32_t>(value);
        }

        bool IsAllHex(std::string_view id) {
            return !id.empty() &&
                   std::all_of(id.begin(), id.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
        }
    }

    int StateOf(const Marker& m, const VisibilityContext& ctx) {
        int disc = 0;
        if (ctx.discovery) {
            if (const auto key = ParseHexPrefix(m.id)) {
                if (const auto it = ctx.discovery->find(*key); it != ctx.discovery->end()) disc = it->second;
            }
        }
        return std::max(m.st, disc);
    }

    CollectionProgress CountCollection(const std::vector<Marker>& list, const VisibilityContext& ctx,
                                       const std::unordered_map<std::uint32_t, bool>& cleared) {
        CollectionProgress p;
        for (const auto& m : list) {
            if (m.kind != MarkerKind::Location || m.disabled || m.sym == "fo4_Door") continue;
            const auto key = ParseHexPrefix(m.id);
            if (!key) continue;
            ++p.markers;
            if (StateOf(m, ctx) >= 2) ++p.discovered;
            if (const auto it = cleared.find(*key); it != cleared.end()) {
                ++p.clearable;
                if (it->second) ++p.cleared;
            }
        }
        return p;
    }

    bool IsActivity(const Marker& m) { return m.kind == MarkerKind::Quest || m.kind == MarkerKind::Event; }

    bool NormalLocationVisible(const Marker& m, const VisibilityContext& ctx) {
        if (!ctx.doors && m.sym == "fo4_Door") return false;
        return !IsActivity(m) && !IsActor(m) && !IsPin(m) && m.id != PowerArmorId &&
               (ctx.showAll || (!m.disabled && StateOf(m, ctx) >= 1)) && MatchesLocationFilter(m, ctx.locationCategories);
    }

    bool IsShown(const Marker& m, const VisibilityContext& ctx) {
        if (m.disabled && !ctx.showAll) return false;
        if (IsActor(m)) {
            const auto& f = ctx.actors;
            if (m.dead) return ctx.layers.actors && ctx.playerWorld && f.corpses && (!f.legendaryOnly || m.stars > 0);
            return ctx.layers.actors && ctx.playerWorld &&
                   ((f.vendors && IsFriendlyVendor(m)) || (m.companion ? f.companions : m.hostile ? f.enemies : m.neutral ? f.neutral : f.friendly)) &&
                   (!f.legendaryOnly || m.stars > 0) &&
                   (!f.detectedOnly || m.detected);
        }
        if (IsPin(m) || m.id == PowerArmorId) return !ctx.nukeTargeting;
        if (m.kind == MarkerKind::Cluster) return ctx.layers.locations;
        if (m.kind == MarkerKind::Event) return ctx.layers.events;
        if (m.kind == MarkerKind::Quest) return ctx.layers.quests && (m.tracked || ctx.untrackedQuests);
        return ctx.layers.locations && NormalLocationVisible(m, ctx);
    }

    bool HasDiscoveredTravel(const Marker& m, const VisibilityContext& ctx) {
        return !m.disabled && !IsActivity(m) && !IsActor(m) && !IsPin(m) && StateOf(m, ctx) >= 2;
    }

    bool CanTravel(const Marker& m, const VisibilityContext& ctx, bool ftAll, bool fastTravelAllowed) {
        if (m.disabled || IsActivity(m) || IsActor(m) || IsPin(m) || m.kind == MarkerKind::Cluster || !IsAllHex(m.id)) return false;
        return ftAll || (m.ft && HasDiscoveredTravel(m, ctx) && fastTravelAllowed);
    }

    bool UsesFullPalette(const Marker& m, const VisibilityContext& ctx) {
        return IsActivity(m) || HasDiscoveredTravel(m, ctx);
    }

    double MarkerBaseScreenSize(double viewportHeight) {
        return std::max(36.0, std::min(56.0, std::round(viewportHeight * 0.032))) * 0.9;
    }

    double MarkerScreenSize(double viewportHeight, double worldMarkerScale, double relativeZoom) {
        return std::round(MarkerBaseScreenSize(viewportHeight) * worldMarkerScale *
                          std::min(2.0, std::sqrt(std::max(1.0, relativeZoom))));
    }

    double ActorScreenSize(double viewportHeight) {
        return std::max(16.0, std::min(26.0, std::round(viewportHeight * 0.02)));
    }

    std::string_view ActorIconKey(const Marker& m, const ActorFilters& filters) {
        if (m.dead) return "hud.enemy.skull";
        if (m.companion) return "compass.teammate";
        // Fusion UI's only store icon; each game style draws its own shop art for it.
        if (filters.vendors && IsFriendlyVendor(m)) return m.traveling ? "map.vendor.traveling" : "compass.vendor.legendary";
        if (m.stars > 0) return "hud.enemy.legendary";
        return "compass.enemy";
    }

    std::string PinCategoryName(std::string_view category) {
        if (category == "loot") return i18n::Text("Loot");
        if (category == "return") return i18n::Text("Return");
        if (category == "home") return i18n::Text("Home");
        return i18n::Text("Note");
    }

    bool PointInPolygon(const std::vector<std::pair<double, double>>& polygon, double x, double y) {
        bool inside = false;
        for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
            const auto [ax, ay] = polygon[j];
            const auto [bx, by] = polygon[i];
            const double cross = (x - ax) * (by - ay) - (y - ay) * (bx - ax);
            if (std::abs(cross) < 0.001 && x >= std::min(ax, bx) && x <= std::max(ax, bx) && y >= std::min(ay, by) &&
                y <= std::max(ay, by))
                return true;
            if ((ay > y) != (by > y) && x < (bx - ax) * (y - ay) / (by - ay) + ax) inside = !inside;
        }
        return inside;
    }

    std::string ZoneLabel(const std::string& label, std::optional<double> remaining, bool inbound) {
        std::string text = label.empty() ? i18n::Text("Nuke zone") : label;
        if (!remaining || !std::isfinite(*remaining) || *remaining < 0) return text;
        const auto seconds = static_cast<long long>(std::ceil(*remaining));
        if (inbound && seconds == 0) return text + "  " + i18n::Text("IMPACT IMMINENT");
        const auto rest = seconds % 60;
        return text + "  " + std::to_string(seconds / 60) + ":" + (rest < 10 ? "0" : "") + std::to_string(rest);
    }

    std::string ActorDetails(const Marker& m) {
        std::string text = i18n::Format("Level {}", m.level);
        if (m.dead) text = i18n::Text("Unlooted corpse") + " \xC2\xB7 " + text;
        else text += std::string(" \xC2\xB7 ") + (m.hostile ? i18n::Text("Hostile") : IsFriendlyVendor(m) ? i18n::Text("Vendor") :
                                                  m.neutral ? i18n::Text("Neutral") : i18n::Text("Friendly"));
        if (m.teamPlace == 1) text += " \xC2\xB7 " + i18n::Text("Waiting");
        if (m.teamPlace == 2) text += " \xC2\xB7 " + i18n::Text("Sent home");
        if (m.stars > 0) {
            text += " \xC2\xB7 ";
            for (int i = 0; i < m.stars; ++i) text += "\xE2\x98\x85";
        }
        return text;
    }

    std::string TipText(const Marker& m, const VisibilityContext& ctx, const GameClock& clock) {
        if (IsPin(m)) return m.name + "\n" + i18n::Format("{} pin", PinCategoryName(m.pinCategory));
        if (!m.destination.empty()) return m.name + "\n" + i18n::Format("Entrance to {}", m.destination);
        if (IsActor(m)) return m.name + "\n" + ActorDetails(m);
        const auto travel = TravelText(m, ctx, clock);
        return travel.empty() ? m.name : m.name + "\n" + i18n::Text("TRAVEL TIME:") + " " + travel;
    }

    std::optional<std::size_t> MarkerAt(const std::vector<Marker>& list, const VisibilityContext& ctx, const View& v,
                                        double sx, double sy, double markerSize, double actorSize,
                                        const std::function<std::string(std::string_view)>& iconKey) {
        const double radius = (markerSize * 0.65 + 6) / v.s;
        const double radius2 = radius * radius;
        const double actorHit = (actorSize / 2 + 4) / v.s;
        std::optional<std::size_t> best, actorBest;
        double bestD2 = radius2, actorD2 = INFINITY;
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto& m = list[i];
            if (!IsShown(m, ctx)) continue;
            // Measured where the marker is drawn: a live map's tilt moves it off its 2D spot.
            double mx = 0, my = 0;
            MapToScreen(v, m.px, m.py, mx, my);
            const double dx = (sx - mx) / v.s, dy = (sy - my) / v.s;
            const double d2 = dx * dx + dy * dy;
            if (IsActor(m)) {
                if (std::fabs(dx) <= actorHit && std::fabs(dy) <= actorHit && d2 < actorD2) {
                    actorBest = i;
                    actorD2 = d2;
                }
                continue;
            }
            double hitD2 = d2;
            const auto key = iconKey ? iconKey(m.sym) : m.sym;
            if (HasStemTip(key)) {  // the drawn icon rises from the position, so test its box, rank by its centre
                const double sdx = dx * v.s, sdy = dy * v.s;
                if (!HitsIcon(key, static_cast<float>(sdx), static_cast<float>(sdy), static_cast<float>(markerSize), 4.0F)) continue;
                const double cy = sdy + markerSize / 2;
                hitD2 = (sdx * sdx + cy * cy) / (v.s * v.s);
            } else if (d2 > radius2) {
                continue;
            }
            const bool bestIsQuest = best && list[*best].kind == MarkerKind::Quest;
            const bool isQuest = m.kind == MarkerKind::Quest;
            const bool locationOverQuest = best && bestIsQuest && !isQuest;
            const bool questOverLocation = best && !bestIsQuest && isQuest;
            if (locationOverQuest || (hitD2 <= bestD2 && !questOverLocation)) {
                best = i;
                bestD2 = hitD2;
            }
        }
        return actorBest ? actorBest : best;
    }

    std::vector<Marker> GroupMarkers(const std::vector<Marker>& list, const VisibilityContext& ctx, const View& v,
                                     Viewport vp, double relativeZoom, bool clustersEnabled) {
        std::vector<Marker> output;
        const bool grouping = clustersEnabled && relativeZoom <= 1.4 && !ctx.nukeTargeting;
        if (!grouping) {
            std::copy_if(list.begin(), list.end(), std::back_inserter(output), [&](const Marker& m) { return IsShown(m, ctx); });
            return output;
        }

        struct Group {
            double x, y;
            std::vector<std::size_t> members;
        };
        constexpr double kSpan = 34;
        std::vector<Group> groups;
        std::map<std::pair<int, int>, std::vector<std::size_t>> cells;
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto& m = list[i];
            if (!IsShown(m, ctx)) continue;
            if (!NormalLocationVisible(m, ctx)) {
                output.push_back(m);
                continue;
            }
            double x = 0, y = 0;
            MapToScreen(v, m.px, m.py, x, y);
            if (x < -kSpan || y < -kSpan || x > vp.width + kSpan || y > vp.height + kSpan) continue;
            const int gx = static_cast<int>(std::floor(x / kSpan));
            const int gy = static_cast<int>(std::floor(y / kSpan));
            Group* match = nullptr;
            for (int dx = -1; dx <= 1 && !match; ++dx) {
                for (int dy = -1; dy <= 1 && !match; ++dy) {
                    const auto cell = cells.find({gx + dx, gy + dy});
                    if (cell == cells.end()) continue;
                    for (const auto g : cell->second) {
                        if (std::hypot(x - groups[g].x, y - groups[g].y) <= kSpan) {
                            match = &groups[g];
                            break;
                        }
                    }
                }
            }
            if (match) {
                match->members.push_back(i);
            } else {
                cells[{gx, gy}].push_back(groups.size());
                groups.push_back({x, y, {i}});
            }
        }
        for (auto& group : groups) {
            const auto& first = list[group.members.front()];
            if (group.members.size() == 1) {
                output.push_back(first);
                continue;
            }
            Marker cluster;
            cluster.id = "cluster:" + first.id;
            cluster.kind = MarkerKind::Cluster;
            cluster.name = i18n::Format("{} locations \xC2\xB7 Select to expand", group.members.size());
            cluster.px = first.px;
            cluster.py = first.py;
            cluster.members = std::move(group.members);
            output.push_back(std::move(cluster));
        }
        return output;
    }
}
