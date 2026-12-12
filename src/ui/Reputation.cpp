#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"
#include "ui/Theme.h"

#include "fusionui/Kit.h"
#include "fusionui/Paths.h"
#include "map/view/Reputation.h"
#include "ui/MapClient.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <fstream>
#include <unordered_map>

namespace fo76mm::ui {
    namespace {
        using Rect = std::array<float, 4>;
        using Text = std::array<float, 3>;
        struct Artwork {
            float width{}, headerHeight{}, rowHeight{};
            Rect header{}, row{}, fill{}, emblem{};
            Text title{}, name{}, status{};
            std::array<float, 201> meterScales{};
            std::unordered_map<std::string, ImVec2> uv;
        };

        const std::optional<Artwork>& SourceArtwork() {
            static const auto art = []() -> std::optional<Artwork> {
                try {
                    std::ifstream file(fusionui::PluginAssetDir() / "reputation/catalog.json");
                    const auto j = nlohmann::json::parse(file);
                    if (j.at("version") != 2) {
                        spdlog::warn("map reputation: regenerate BACUP reputation artwork for HUD color support (catalog v2)");
                        return {};
                    }
                    const auto& l = j.at("layout");
                    Artwork a;
                    a.width = l.at("width"); a.headerHeight = l.at("headerHeight"); a.rowHeight = l.at("rowHeight");
                    a.header = l.at("headerRect").get<Rect>(); a.row = l.at("rowRect").get<Rect>(); a.fill = l.at("fillRect").get<Rect>();
                    a.emblem = l.at("emblemRect").get<Rect>();
                    a.title = l.at("title").get<Text>(); a.name = l.at("name").get<Text>(); a.status = l.at("status").get<Text>();
                    a.meterScales = l.at("meterScales").get<std::array<float, 201>>();
                    for (const auto& [name, image] : j.at("images").items()) {
                        const auto uv = image.at("uv").get<std::array<float, 2>>();
                        a.uv.emplace(name, ImVec2{uv[0], uv[1]});
                    }
                    if (!(a.width > 0 && a.headerHeight > 0 && a.rowHeight > 0)) return {};
                    return a;
                } catch (const std::exception& e) {
                    spdlog::warn("map reputation: BACUP artwork unavailable: {}", e.what());
                    return {};
                }
            }();
            return art;
        }

        std::string Label(const ReputationState& data, const char* key, const char* fallback) {
            const auto found = data.labels.find(key);
            return found != data.labels.end() && !found->second.empty() ? found->second : fallback;
        }

        std::vector<const ReputationRow*> Rows(const MapState& model) {
            std::vector<const ReputationRow*> rows;
            if (!model.world || model.world->worldspace != "Appalachia" || !model.config->showReputation || model.nuke->active) return rows;
            for (const auto& row : model.reputation->factions)
                if ((row.code == "Crater" || row.code == "Foundation") && row.tierIndex >= 0 && row.tierIndex <= 6 &&
                    std::isfinite(row.progress)) rows.push_back(&row);
            return rows;
        }
    }

    float ReputationHeight(const MapState& model, float scale) {
        const auto rows = Rows(model);
        if (rows.empty()) return 0;
        const auto& source = SourceArtwork();
        return source ? (source->headerHeight + source->rowHeight * static_cast<float>(rows.size())) * scale : 0;
    }

    void DrawReputation(ImDrawList* list, MapClient& client, ImVec2 bottomRight, float scale) {
        const auto& model = client.Model();
        const auto rows = Rows(model);
        if (rows.empty()) return;
        const auto& data = *model.reputation;
        const auto& source = SourceArtwork();
        if (!source) return;
        const auto& a = *source;
        const auto texture = [&](const std::string& name) { return client.MapTexture("reputation/" + name + ".dds"); };
        if (!texture("header") || !texture("fill")) return;
        for (const auto* row : rows) {
            const auto name = row->code + "-" + std::to_string(row->tierIndex);
            if (!a.uv.contains(name) || !texture(name)) return;
            const auto emblem = row->code + "-emblem";
            if (!a.uv.contains(emblem) || !texture(emblem)) return;
        }
        if (!a.uv.contains("header") || !a.uv.contains("fill")) return;
        const ImVec2 origin{bottomRight.x - a.width * scale,
                            bottomRight.y - (a.headerHeight + a.rowHeight * static_cast<float>(rows.size())) * scale};
        const auto draw = [&](const std::string& name, const Rect& rect, float y, ImU32 tint = IM_COL32_WHITE) {
            const ImVec2 min{origin.x + rect[0] * scale, origin.y + (y + rect[1]) * scale};
            list->AddImage(texture(name)->Id(), min, {min.x + rect[2] * scale, min.y + rect[3] * scale}, {0, 0}, a.uv.at(name), tint);
        };
        const auto text = [&](const std::string& value, const Text& spec, float y, ImFont* font, ImU32 color, float maxWidth) {
            float size = spec[2] * scale;
            const float width = font->CalcTextSizeA(size, FLT_MAX, 0, value.c_str()).x;
            if (width > maxWidth * scale) size *= maxWidth * scale / width;
            list->AddText(font, size, {origin.x + spec[0] * scale, origin.y + (y + spec[1]) * scale}, color, value.c_str());
        };
        const auto& fonts = fo76mm::ui::theme::Fonts();
        draw("header", a.header, 0);
        text(Label(data, "$REPUTATION", "REPUTATION"), a.title, 0, fonts.bold, theme::Gold(), a.width - 26);
        float y = a.headerHeight;
        for (const auto* row : rows) {
            draw(row->code + "-" + std::to_string(row->tierIndex), a.row, y);
            draw(row->code + "-emblem", a.emblem, y, theme::Ink());
            auto name = row->name;
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            text(name, a.name, y, fonts.bold, theme::Ink(), 285);
            text(row->tier, a.status, y, fonts.regular, theme::Ink(), 285);
            auto fill = a.fill;
            fill[2] *= a.meterScales[view::ReputationMeterFrame(row->maximum ? 1.0 : row->progress) - 1];
            if (fill[2] > 0) draw("fill", fill, y, theme::Ink());
            y += a.rowHeight;
        }
    }
}
