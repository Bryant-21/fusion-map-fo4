#pragma once

#include "map/MapTransform.h"
#include "map/view/ViewTransform.h"

#include <functional>

// World axes are FO4's: +x east, +y north, +z up. The yaw stays fixed so north stays up.
namespace fo76mm::view {
    using GroundFn = std::function<double(double wx, double wy)>;

    struct LiveLens {
        double pitch = 0;                     // radians below the horizon
        double tanHalfX = 0, tanHalfY = 0;
        double minHeight = 0;                 // closest the camera comes to the ground under the screen centre
    };

    struct LivePose {
        double x = 0, y = 0, z = 0, nearPlane = 0, farPlane = 0;
        double focusX = 0, focusY = 0;   // the ground point under the screen centre
    };

    // The world camera's projection as NiCamera::WorldPtToScreenPt3 applies it.
    struct LiveProjection {
        double m[16]{};                                   // NiCamera::worldToCam, row-major
        double portLeft = 0, portRight = 1, portTop = 1, portBottom = 0;
        double width = 0, height = 0;                     // screen pixels
        maptf::Affine affine{};                           // map pixels <-> world
        double groundZ = 0;                               // ground under the screen centre
        GroundFn ground;                                  // markers sit on it; empty puts them at groundZ
    };

    // The 2D scale at which the camera sits minHeight above the ground under the screen centre.
    double LiveMaxScale(const LiveLens& lens, Viewport vp, const maptf::Affine& affine);
    void ClampLiveZoom(View& v, Viewport vp, double mapW, double mapH, double maxScale);
    LivePose FrameLivePose(const View& v, Viewport vp, const maptf::Affine& affine, const LiveLens& lens,
                           double groundZ, double lowestGround);

    struct Point2 {
        double x = 0, y = 0;
    };
    // BGSTerrainManager::QuickCullData, in the engine's field order. Each frame a LOD chunk whose box lies wholly clockwise
    // of nearRight->nearLeft, farLeft->nearLeft, farRight->farLeft or nearRight->farRight skips its 3D multibound test.
    struct QuickCull {
        Point2 nearLeft, farLeft, nearRight, farRight;
    };
    // A quick cull that keeps every chunk within `reach` of (x, y), so the 3D test alone decides.
    QuickCull QuickCullPassingAll(double x, double y, double reach);

    // False when the point is behind the camera; x, y then still point off screen the right way.
    bool ProjectWorld(const LiveProjection& p, double wx, double wy, double wz, double& x, double& y);
    void LiveMapToScreen(const LiveProjection& p, double px, double py, double& x, double& y);
    // NaN above the horizon.
    void LiveScreenToMap(const LiveProjection& p, double x, double y, double& px, double& py);
}
