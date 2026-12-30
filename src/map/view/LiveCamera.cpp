#include "map/view/LiveCamera.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace fo76mm::view {
    namespace {
        double Focal(const LiveLens& lens, Viewport vp) { return vp.width / 2 / lens.tanHalfX; }

        bool SolveOnPlane(const LiveProjection& p, double nx, double ny, double h, double& wx, double& wy) {
            const double* m = p.m;
            const double a1 = m[0] - nx * m[12], b1 = m[1] - nx * m[13], c1 = (m[2] - nx * m[14]) * h + m[3] - nx * m[15];
            const double a2 = m[4] - ny * m[12], b2 = m[5] - ny * m[13], c2 = (m[6] - ny * m[14]) * h + m[7] - ny * m[15];
            const double det = a1 * b2 - a2 * b1;
            if (std::abs(det) < 1e-18) return false;
            wx = (b1 * c2 - c1 * b2) / det;
            wy = (a2 * c1 - a1 * c2) / det;
            return m[12] * wx + m[13] * wy + m[14] * h + m[15] > 0;
        }
    }

    double LiveMaxScale(const LiveLens& lens, Viewport vp, const maptf::Affine& affine) {
        return Focal(lens, vp) * std::sin(lens.pitch) / (lens.minHeight * affine.sx);
    }

    void ClampLiveZoom(View& v, Viewport vp, double mapW, double mapH, double maxScale) {
        v.maxScale = maxScale;
        const double cover = CoverScale(vp, mapW, mapH), limit = std::max(maxScale, cover);
        if (v.s > limit) ZoomAt(v, limit / v.s, vp.width / 2, vp.height / 2, vp, mapW, mapH);
        // The flat map zooms out past cover; the camera must not be posed from that height.
        else if (v.s < cover) ZoomAt(v, cover / v.s, vp.width / 2, vp.height / 2, vp, mapW, mapH);
    }

    LivePose FrameLivePose(const View& v, Viewport vp, const maptf::Affine& affine, const LiveLens& lens,
                           double groundZ, double lowestGround) {
        double gx = 0, gy = 0;
        maptf::AffinePixelToWorld(affine, (vp.width / 2 - v.tx) / v.s, (vp.height / 2 - v.ty) / v.s, gx, gy);
        const double distance = Focal(lens, vp) / (v.s * affine.sx);
        const double sinP = std::sin(lens.pitch), cosP = std::cos(lens.pitch);
        LivePose pose{gx, gy - distance * cosP, groundZ + distance * sinP};
        // The top screen edge meets the lowest ground this deep; near the horizon the slope bottoms out.
        const double height = std::max(pose.z - lowestGround, 1.0);
        const double slope = std::max(sinP - lens.tanHalfY * cosP, 0.05);
        // BGSTerrainManager::RecomputeQuickCullData drops LOD chunks past far * cos(pitch) along the ground, so far
        // must reach the top edge's ground on the flat, which is further than its depth.
        const double topReach = height / slope * (cosP + lens.tanHalfY * sinP);
        pose.farPlane = std::max(topReach / cosP * 1.25, distance * 2);
        pose.nearPlane = std::max(128.0, distance * 0.01);
        pose.focusX = gx;
        pose.focusY = gy;
        return pose;
    }

    QuickCull QuickCullPassingAll(double x, double y, double reach) {
        // The near edge keeps some width (a zero-length line culls everything) and the side lines run near to far
        // corner crosswise, as the engine's do.
        const double south = y - 2 * reach, north = y + 2 * reach, side = 4 * reach, nearWidth = 1;
        return {{x + nearWidth, south}, {x - side, north}, {x - nearWidth, south}, {x + side, north}};
    }

    bool ProjectWorld(const LiveProjection& p, double wx, double wy, double wz, double& x, double& y) {
        const double* m = p.m;
        constexpr double kMinDepth = 1.0;
        const double w = m[12] * wx + m[13] * wy + m[14] * wz + m[15];
        // Behind the camera a point keeps its direction and lands far off screen, so lines to it still leave the right edge.
        const double depth = std::max(w, kMinDepth);
        const double nx = (m[0] * wx + m[1] * wy + m[2] * wz + m[3]) / depth;
        const double ny = (m[4] * wx + m[5] * wy + m[6] * wz + m[7]) / depth;
        const double sx = (p.portRight - p.portLeft) * 0.5 * nx + (p.portRight + p.portLeft) * 0.5;
        const double sy = (p.portTop - p.portBottom) * 0.5 * ny + (p.portTop + p.portBottom) * 0.5;
        x = sx * p.width;
        y = (1 - sy) * p.height;
        return w > kMinDepth;
    }

    void LiveMapToScreen(const LiveProjection& p, double px, double py, double& x, double& y) {
        double wx = 0, wy = 0;
        maptf::AffinePixelToWorld(p.affine, px, py, wx, wy);
        ProjectWorld(p, wx, wy, p.ground ? p.ground(wx, wy) : p.groundZ, x, y);
    }

    void LiveScreenToMap(const LiveProjection& p, double x, double y, double& px, double& py) {
        px = py = std::numeric_limits<double>::quiet_NaN();
        const double sx = x / p.width, sy = 1 - y / p.height;
        const double nx = (sx - (p.portRight + p.portLeft) * 0.5) / ((p.portRight - p.portLeft) * 0.5);
        const double ny = (sy - (p.portTop + p.portBottom) * 0.5) / ((p.portTop - p.portBottom) * 0.5);
        double wx = 0, wy = 0, h = p.groundZ;
        // A few fixed-point steps settle the ray on uneven ground.
        for (int step = 0; step < 4; ++step) {
            if (!SolveOnPlane(p, nx, ny, h, wx, wy)) return;
            if (!p.ground) break;
            h = p.ground(wx, wy);
        }
        if (p.ground && !SolveOnPlane(p, nx, ny, h, wx, wy)) return;
        maptf::AffineWorldToPixel(p.affine, wx, wy, px, py);
    }
}
