#pragma once
#include <algorithm>
#include <cmath>
#include <string_view>

// World units -> map pixels. Appalachia uses a hand-calibrated survey transform; keep it in sync with
// scripts/fo76_map/transform.py or the player triangle drifts.
// Worldspaces with a WRLD map use an affine from the WRLD MNAM cell grid: maps made for FO4's Pip-Boy as the
// Pip-Boy places them (AffineFromPipboy), converted worlds' maps over the whole texture, and map.json packs over a
// measured pixel rectangle:
//    worldLeft = nwCellX*4096   worldTop = (nwCellY+1)*4096
//    px = (wx - worldLeft) * sx ;  py = (worldTop - wy) * sy   (north up)
namespace fo76mm::maptf {
    // A child world's ONAM scale applies about the centre of its object bounds (NAM0/NAM9), then its offset, as
    // TESWorldSpace::AdjustMapMarkerCoord places the game's own markers and player arrow.
    inline bool ParentMapToChildWorld(double scale, double offsetX, double offsetY, double centreX, double centreY,
                                       double& wx, double& wy) noexcept {
        if (!std::isfinite(scale) || scale <= 0.0) return false;
        wx = (wx - offsetX - centreX) / scale + centreX;
        wy = (wy - offsetY - centreY) / scale + centreY;
        return std::isfinite(wx) && std::isfinite(wy);
    }

    inline void ChildWorldToParentMap(double scale, double offsetX, double offsetY, double centreX, double centreY,
                                      double& wx, double& wy) noexcept {
        wx = (wx - centreX) * scale + centreX + offsetX;
        wy = (wy - centreY) * scale + centreY + offsetY;
    }

    struct Affine {
        double worldLeft;   // world X at pixel column 0
        double worldTop;    // world Y at pixel row 0 (north edge)
        double sx;          // pixels per world unit, X
        double sy;          // pixels per world unit, Y
    };

    inline constexpr Affine AffineFromCells(int nwCellX, int nwCellY,
                                            int seCellX, int seCellY,
                                            double mapW, double mapH) noexcept {
        constexpr double CELL = 4096.0;
        const double worldLeft  = nwCellX * CELL;
        const double worldRight = (seCellX + 1) * CELL;
        const double worldTop   = (nwCellY + 1) * CELL;
        const double worldBot   = seCellY * CELL;
        return Affine{ worldLeft, worldTop,
                       mapW / (worldRight - worldLeft),
                       mapH / (worldTop - worldBot) };
    }

    // The frame offset is folded into worldLeft/worldTop so callers keep using the same world<->pixel helpers.
    inline constexpr Affine AffineFromCellsFrame(int nwCellX, int nwCellY,
                                                 int seCellX, int seCellY,
                                                 double x0, double y0,
                                                 double x1, double y1) noexcept {
        constexpr double CELL = 4096.0;
        const double worldLeft  = nwCellX * CELL;
        const double worldRight = (seCellX + 1) * CELL;
        const double worldTop   = (nwCellY + 1) * CELL;
        const double worldBot   = seCellY * CELL;
        const double sx = (x1 - x0) / (worldRight - worldLeft);
        const double sy = (y1 - y0) / (worldTop - worldBot);
        return Affine{ worldLeft - x0 / sx, worldTop + y0 / sy, sx, sy };
    }

    // The Pip-Boy's own world map placement, for maps made for FO4's Pip-Boy (FO4, its DLC, FO4 mods, London):
    // the engine hands pipboy_mappage.swf the MNAM corners (cell * 4096, no +1: PipboyMapData::UpdateWorldMapExtents)
    // and WorldMapHolder draws them inside gutters, fractions of the texture's width/height chosen by texture name.
    struct PipboyGutters {
        double left, top, right, bottom;
    };

    inline PipboyGutters PipboyGuttersFor(std::string_view icon) {
        const auto is = [icon](std::string_view name) {
            return icon.size() == name.size() && std::equal(icon.begin(), icon.end(), name.begin(), [](char a, char b) {
                const auto fold = [](char c) { return c == '/' ? '\\' : c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
                return fold(a) == fold(b);
            });
        };
        if (is("DLC03\\Interface\\Map\\MapFarHarbor.dds")) return {0.00920067, 0.02515624, 0.03374173, 0.00958931};
        if (is("DLC04\\Interface\\Map\\NukaWorldMap.DDS")) return {-0.045, 0.0005, -0.095, -0.155};
        // The Pip-Boy's own placement is up to 15 px off the Commonwealth painting; these fit its roads to the terrain's.
        if (is(R"(Interface\Pip-Boy\WorldMap_d.dds)")) return {68.6 / 2048.0, 70.5 / 2048.0, 68.7 / 2048.0, 69.7 / 2048.0};
        return {55.0 / 2048.0, 55.0 / 2048.0, 58.0 / 2048.0, 58.0 / 2048.0};
    }

    inline constexpr Affine AffineFromPipboy(int nwCellX, int nwCellY, int seCellX, int seCellY,
                                             double mapW, double mapH, const PipboyGutters& g) noexcept {
        constexpr double CELL = 4096.0;
        const double x0 = mapW * g.left, y0 = mapH * g.top;
        const double sx = (mapW * (1.0 - g.right) - x0) / ((seCellX - nwCellX) * CELL);
        const double sy = (mapH * (1.0 - g.bottom) - y0) / ((nwCellY - seCellY) * CELL);
        return Affine{ nwCellX * CELL - x0 / sx, nwCellY * CELL + y0 / sy, sx, sy };
    }

    inline void AffineWorldToPixel(const Affine& a, double wx, double wy,
                                   double& px, double& py) noexcept {
        px = (wx - a.worldLeft) * a.sx;
        py = (a.worldTop - wy) * a.sy;
    }

    inline void AffinePixelToWorld(const Affine& a, double px, double py,
                                   double& wx, double& wy) noexcept {
        wx = a.worldLeft + px / a.sx;
        wy = a.worldTop - py / a.sy;
    }

    inline constexpr double CENTER_X = 340.0;
    inline constexpr double CENTER_Y = 135.0;
    inline constexpr double MAX_RANGE = 582500.0;
    inline constexpr double MAP_PX = 4096.0;

    // Converted worldspaces keep their source coordinates.
    inline constexpr double WORLD_OFFSET = 0.0;

    inline void WorldToPixel(double wx, double wy, double& px, double& py) noexcept {
        constexpr double factor = MAX_RANGE / MAP_PX;  // world units per pixel
        px = (wx - CENTER_X) / factor + MAP_PX / 2.0;
        py = (-wy + CENTER_Y) / factor + MAP_PX / 2.0;
    }

    inline void PlayerToPixel(double fx, double fy, double& px, double& py) noexcept {
        WorldToPixel(fx - WORLD_OFFSET, fy - WORLD_OFFSET, px, py);
    }

    inline void PixelToPlayer(double px, double py, double& fx, double& fy) noexcept {
        constexpr double factor = MAX_RANGE / MAP_PX;
        const double wx = (px - MAP_PX / 2.0) * factor + CENTER_X;
        const double wy = CENTER_Y - (py - MAP_PX / 2.0) * factor;
        fx = wx + WORLD_OFFSET;
        fy = wy + WORLD_OFFSET;
    }

    // WorldToPixel / PixelToPlayer with per-pack calibration (MapPack::survey*). WORLD_OFFSET is 0, so there is no
    // offset term.
    inline void SurveyWorldToPixel(double cx, double cy, double maxRange, double mapPx,
                                   double wx, double wy, double& px, double& py) noexcept {
        const double factor = maxRange / mapPx;
        px = (wx - cx) / factor + mapPx / 2.0;
        py = (-wy + cy) / factor + mapPx / 2.0;
    }
    inline void SurveyPixelToWorld(double cx, double cy, double maxRange, double mapPx,
                                   double px, double py, double& wx, double& wy) noexcept {
        const double factor = maxRange / mapPx;
        wx = (px - mapPx / 2.0) * factor + cx;
        wy = cy - (py - mapPx / 2.0) * factor;
    }
}
