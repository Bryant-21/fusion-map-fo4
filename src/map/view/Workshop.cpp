#include "map/view/Workshop.h"
#include "ui/UiText.h"

#include <algorithm>
#include <cmath>

namespace fo76mm::view {
    bool WorkshopAttackActive(bool running, int stage, int start, int done) {
        return running && start >= 0 && done > start && stage >= start && stage < done;
    }
    std::optional<double> LocalBalance(std::optional<double> population, std::optional<double> rating) {
        if (!population || !rating || !std::isfinite(*population) || !std::isfinite(*rating)) return {};
        return std::floor(*rating) - std::ceil(*population);
    }

    int WorkshopShortages(const WorkshopStats& stats) {
        int shortages = 0;
        for (const auto rating : {stats.food, stats.water, stats.beds})
            if (const auto balance = LocalBalance(stats.population, rating); balance && *balance < 0) ++shortages;
        return shortages;
    }

    bool WorkshopBefore(const WorkshopStats& a, const std::string& aName, const WorkshopStats& b,
                         const std::string& bName, WorkshopSort sort) {
        if (sort == WorkshopSort::Shortages && WorkshopShortages(a) != WorkshopShortages(b))
            return WorkshopShortages(a) > WorkshopShortages(b);
        if (sort == WorkshopSort::Population || sort == WorkshopSort::Happiness) {
            const auto va = sort == WorkshopSort::Population ? a.population : a.happiness;
            const auto vb = sort == WorkshopSort::Population ? b.population : b.happiness;
            const bool validA = va && std::isfinite(*va), validB = vb && std::isfinite(*vb);
            if (validA != validB) return validA;
            if (validA && *va != *vb) return sort == WorkshopSort::Population ? *va > *vb : *va < *vb;
        }
        return aName < bName;
    }

    std::vector<WorkshopStatRow> StatRows(const WorkshopStats& stats, bool showShortages) {
        struct Rating {
            std::string label;
            const std::optional<double>& value;
            bool needs;
        };
        const Rating ratings[]{{i18n::Text("Population"), stats.population, false}, {i18n::Text("Happiness"), stats.happiness, false},
                               {i18n::Text("Food"), stats.food, true},             {i18n::Text("Water"), stats.water, true},
                               {i18n::Text("Power"), stats.power, false},          {i18n::Text("Defense"), stats.defense, false},
                               {i18n::Text("Beds"), stats.beds, true}};
        std::vector<WorkshopStatRow> rows;
        for (const auto& rating : ratings) {
            if (!rating.value || !std::isfinite(*rating.value)) continue;
            const auto amount = std::floor(*rating.value);
            const bool shortage = showShortages && rating.needs && stats.population && amount < *stats.population;
            rows.push_back({rating.label,
                            std::to_string(static_cast<long long>(amount)) + (&rating.value == &stats.happiness ? "%" : "") +
                                (shortage ? " !" : ""),
                            shortage});
        }
        return rows;
    }

    std::vector<std::string> SupplyConnections(double px, double py, const std::vector<SupplyLine>& lines,
                                               const std::vector<Place>& places) {
        const auto touches = [](double ax, double ay, double bx, double by) { return std::hypot(ax - bx, ay - by) <= 2; };
        std::vector<std::string> names;
        for (const auto& line : lines) {
            double ox, oy;
            if (touches(px, py, line.ax, line.ay)) ox = line.bx, oy = line.by;
            else if (touches(px, py, line.bx, line.by)) ox = line.ax, oy = line.ay;
            else continue;
            const auto place = std::find_if(places.begin(), places.end(), [&](const Place& p) { return touches(p.px, p.py, ox, oy); });
            auto name = place == places.end() ? i18n::Text("Connected workshop") : place->name;
            if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(std::move(name));
        }
        return names;
    }
}
