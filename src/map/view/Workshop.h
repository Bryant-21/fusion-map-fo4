#pragma once

#include <optional>
#include <string>
#include <vector>

namespace fo76mm::view {
    // Each rating is absent when the game did not report it, so partial data never shows invented zeros.
    struct WorkshopStats {
        std::optional<double> population, happiness, food, water, power, defense, beds;
    };

    struct WorkshopStatRow {
        std::string label, value;
        bool shortage = false;
    };

    // Food, water and beds below the population are local shortages ("!").
    std::vector<WorkshopStatRow> StatRows(const WorkshopStats& stats, bool showShortages = true);
    std::optional<double> LocalBalance(std::optional<double> population, std::optional<double> rating);
    int WorkshopShortages(const WorkshopStats& stats);
    bool WorkshopAttackActive(bool running, int stage, int start, int done);
    enum class WorkshopSort { Name, Shortages, Population, Happiness };
    bool WorkshopBefore(const WorkshopStats& a, const std::string& aName, const WorkshopStats& b,
                        const std::string& bName, WorkshopSort sort);

    struct SupplyLine {
        double ax, ay, bx, by;
    };
    struct Place {
        std::string name;
        double px, py;
    };

    std::vector<std::string> SupplyConnections(double px, double py, const std::vector<SupplyLine>& lines,
                                               const std::vector<Place>& places);
}
