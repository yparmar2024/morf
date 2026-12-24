/* morf - gui/include/morf/viewer/camera_projection.hpp
 * Camera fitting and perspective clip-plane derivation from visible bounds.
 */
#pragma once
#include "raylib.h"

#include <optional>

namespace Morf {
    struct ClipPlanes {
            double near;
            double far;
    };

    // Fit a perspective camera to all eight corners of box while keeping its orbit direction.
    void fitCameraToBounds(Camera3D& camera, const BoundingBox& box, float viewportWidth, float viewportHeight,
                           float verticalMargin);

    // Derive positive, depth-buffer-safe near/far planes covering visible bounds from camera's current pose.
    ClipPlanes computeClipPlanes(const Camera3D& camera, const std::optional<BoundingBox>& bounds);

    // Override Raylib's active projection matrix after BeginMode3D() with the derived perspective frustum.
    void applyPerspectiveProjection(const Camera3D& camera, double aspect, const ClipPlanes& clip);
} // namespace Morf
