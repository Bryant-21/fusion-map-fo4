#pragma once

namespace fo76mm::view {
    struct LiveProjection;

    struct Viewport {
        double width, height;
    };

    inline constexpr double kMaxScale = 8.0;

    // screen = t + map * s, or through the world camera while the live map shows (pan and zoom still move s, t).
    struct View {
        double s = 1, tx = 0, ty = 0;
        const LiveProjection* live = nullptr;
        double maxScale = kMaxScale;   // lower while live: the camera's minimum height
    };

    // Map-space centre normalized by map size, and scale relative to cover.
    struct SavedView {
        double x, y, zoom;
    };

    inline constexpr double kInitialCoverMultiplier = 2.0;

    double CoverScale(Viewport vp, double mapW, double mapH);
    double FitScale(Viewport vp, double mapW, double mapH);
    void Clamp(View& v, Viewport vp, double mapW, double mapH);
    void ZoomAt(View& v, double factor, double cx, double cy, Viewport vp, double mapW, double mapH);
    void CenterOn(View& v, double px, double py, Viewport vp, double mapW, double mapH);
    View Initial(double playerPx, double playerPy, Viewport vp, double mapW, double mapH);
    void MapToScreen(const View& v, double px, double py, double& x, double& y);
    void ScreenToMap(const View& v, double x, double y, double& px, double& py);
    double RelativeZoom(const View& v, Viewport vp, double mapW, double mapH);

    // pipboy_mappage.swf MapHolder: an off-screen quest marker sits where the line from the frame's centre to it
    // crosses the frame. False (x, y untouched) while the point is inside.
    inline bool ClampToEdge(double left, double top, double right, double bottom, double& x, double& y) {
        if (x >= left && x <= right && y >= top && y <= bottom) return false;
        const double cx = (left + right) / 2, cy = (top + bottom) / 2, dx = x - cx, dy = y - cy;
        const double tx = dx == 0 ? 1e300 : (dx > 0 ? right - cx : left - cx) / dx;
        const double ty = dy == 0 ? 1e300 : (dy > 0 ? bottom - cy : top - cy) / dy;
        const double t = tx < ty ? tx : ty;
        x = cx + dx * t;
        y = cy + dy * t;
        return true;
    }

    bool IsValid(SavedView saved);
    SavedView Save(const View& v, Viewport vp, double mapW, double mapH);
    View Restore(SavedView saved, Viewport vp, double mapW, double mapH);
}
