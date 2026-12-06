#include "map/view/ViewTransform.h"
#include "map/view/LiveCamera.h"

#include <algorithm>
#include <cmath>

namespace fo76mm::view {
    namespace {
        double ClampScale(double s, double maxScale, Viewport vp, double mapW, double mapH) {
            return std::max(CoverScale(vp, mapW, mapH), std::min(maxScale, s));
        }

        double ClampAxis(double t, double scaledSize, double viewSize) {
            if (scaledSize <= viewSize) return (viewSize - scaledSize) / 2;
            return std::min(0.0, std::max(viewSize - scaledSize, t));
        }
    }

    double CoverScale(Viewport vp, double mapW, double mapH) { return std::max(vp.width / mapW, vp.height / mapH); }

    void Clamp(View& v, Viewport vp, double mapW, double mapH) {
        v.s = ClampScale(v.s, v.maxScale, vp, mapW, mapH);
        // The tilted live camera sees less ground at the bottom of the screen than the flat frame, so live the pan
        // stops when the screen centre reaches a map edge, as Skyrim's map camera does.
        if (v.live) {
            v.tx = std::clamp(v.tx, vp.width / 2 - mapW * v.s, vp.width / 2);
            v.ty = std::clamp(v.ty, vp.height / 2 - mapH * v.s, vp.height / 2);
            return;
        }
        v.tx = ClampAxis(v.tx, mapW * v.s, vp.width);
        v.ty = ClampAxis(v.ty, mapH * v.s, vp.height);
    }

    void ZoomAt(View& v, double factor, double cx, double cy, Viewport vp, double mapW, double mapH) {
        const double ns = ClampScale(v.s * factor, v.maxScale, vp, mapW, mapH);
        if (ns == v.s) return;
        const double wx = (cx - v.tx) / v.s;
        const double wy = (cy - v.ty) / v.s;
        v.s = ns;
        v.tx = cx - wx * v.s;
        v.ty = cy - wy * v.s;
        Clamp(v, vp, mapW, mapH);
    }

    void CenterOn(View& v, double px, double py, Viewport vp, double mapW, double mapH) {
        v.tx = vp.width / 2 - px * v.s;
        v.ty = vp.height / 2 - py * v.s;
        Clamp(v, vp, mapW, mapH);
    }

    View Initial(double playerPx, double playerPy, Viewport vp, double mapW, double mapH) {
        View v{CoverScale(vp, mapW, mapH) * kInitialCoverMultiplier, 0, 0};
        CenterOn(v, playerPx, playerPy, vp, mapW, mapH);
        return v;
    }

    void MapToScreen(const View& v, double px, double py, double& x, double& y) {
        if (v.live) return LiveMapToScreen(*v.live, px, py, x, y);
        x = v.tx + px * v.s;
        y = v.ty + py * v.s;
    }

    void ScreenToMap(const View& v, double x, double y, double& px, double& py) {
        if (v.live) return LiveScreenToMap(*v.live, x, y, px, py);
        px = (x - v.tx) / v.s;
        py = (y - v.ty) / v.s;
    }

    double RelativeZoom(const View& v, Viewport vp, double mapW, double mapH) {
        return std::max(1.0, v.s / CoverScale(vp, mapW, mapH));
    }

    bool IsValid(SavedView saved) {
        return std::isfinite(saved.x) && std::isfinite(saved.y) && std::isfinite(saved.zoom) && saved.x >= 0 &&
               saved.x <= 1 && saved.y >= 0 && saved.y <= 1 && saved.zoom >= 1 && saved.zoom <= 4096;
    }

    SavedView Save(const View& v, Viewport vp, double mapW, double mapH) {
        return {(vp.width / 2 - v.tx) / v.s / mapW, (vp.height / 2 - v.ty) / v.s / mapH,
                v.s / CoverScale(vp, mapW, mapH)};
    }

    View Restore(SavedView saved, Viewport vp, double mapW, double mapH) {
        View v{ClampScale(saved.zoom * CoverScale(vp, mapW, mapH), kMaxScale, vp, mapW, mapH), 0, 0};
        CenterOn(v, saved.x * mapW, saved.y * mapH, vp, mapW, mapH);
        return v;
    }
}
