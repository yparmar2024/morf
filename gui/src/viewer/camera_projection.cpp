// morf - gui/src/viewer/camera_projection.cpp
#include "morf/viewer/camera_projection.hpp"
#include "raymath.h"
#include "rcamera.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>

namespace Morf {
    void fitCameraToBounds(Camera3D& camera, const BoundingBox& box, float viewportWidth, float viewportHeight,
                           float verticalMargin) {
        if (viewportWidth <= 0.0f || viewportHeight <= 2.0f * verticalMargin) return;

        const Vector3 center = Vector3Lerp(box.min, box.max, 0.5f);
        const Vector3 forward = GetCameraForward(&camera);
        const Vector3 right = Vector3Normalize(GetCameraRight(&camera));
        const Vector3 up = Vector3CrossProduct(right, forward);
        const float slope = 0.90f * std::tan(camera.fovy * DEG2RAD * 0.5f) / viewportHeight;
        float distance = 0.0f;
        for (float x : {box.min.x, box.max.x}) {
            for (float y : {box.min.y, box.max.y}) {
                for (float z : {box.min.z, box.max.z}) {
                    const auto offset = Vector3Subtract({x, y, z}, center);
                    const float horizontal = std::abs(Vector3DotProduct(offset, right)) / (slope * viewportWidth);
                    const float vertical =
                        std::abs(Vector3DotProduct(offset, up)) / (slope * (viewportHeight - 2.0f * verticalMargin));
                    distance = std::max(distance,
                                        std::max({horizontal, vertical, 0.02f}) - Vector3DotProduct(offset, forward));
                }
            }
        }
        if (!std::isfinite(distance)) return;
        camera.target = center;
        camera.position = Vector3Subtract(center, Vector3Scale(forward, distance));
    }

    ClipPlanes computeClipPlanes(const Camera3D& camera, const std::optional<BoundingBox>& bounds) {
        constexpr double kDefaultNear = 0.01;
        constexpr double kDefaultFar = 1000.0;
        constexpr double kMinFar = 1e-3;
        // Raylib's default 1000 / 0.01 ratio is 1e5; keep worst-case inside the 24-bit depth budget.
        constexpr double kMaxDepthRatio = 1e5;

        const Vector3 viewVec = Vector3Subtract(camera.target, camera.position);
        const double targetDist = static_cast<double>(Vector3Length(viewVec));
        const Vector3 forward = targetDist > 0.0 ? Vector3Scale(viewVec, 1.0f / static_cast<float>(targetDist))
                                                 : Vector3{0.0f, 0.0f, -1.0f};

        if (!bounds || !std::isfinite(targetDist)) {
            const double farPlane = std::isfinite(targetDist) ? std::max(kDefaultFar, targetDist * 2.0) : kDefaultFar;
            const double nearPlane = std::clamp(kDefaultNear, farPlane / kMaxDepthRatio, farPlane * 0.5);
            return {nearPlane, farPlane};
        }

        const Vector3 center = Vector3Lerp(bounds->min, bounds->max, 0.5f);
        const Vector3 half = Vector3Scale(Vector3Subtract(bounds->max, bounds->min), 0.5f);
        const double radius = static_cast<double>(Vector3Length(half));
        const double centerDepth =
            static_cast<double>(Vector3DotProduct(Vector3Subtract(center, camera.position), forward));
        const double halfDepth = static_cast<double>(std::abs(forward.x) * half.x + std::abs(forward.y) * half.y +
                                                     std::abs(forward.z) * half.z);
        const double minDepth = centerDepth - halfDepth;
        const double maxDepth = centerDepth + halfDepth;

        if (!std::isfinite(minDepth) || !std::isfinite(maxDepth) || !std::isfinite(radius)) {
            return {kDefaultNear, kDefaultFar};
        }

        const double farPlane = maxDepth > 0.0 ? std::max({maxDepth * 1.25, maxDepth + radius * 0.25, kMinFar})
                                               : std::max({targetDist * 2.0, radius * 2.0, kDefaultFar});

        // When the camera sits inside the AABB (e.g. zoom-in or focusOnFace), keep near tight
        // enough not to clip nearby faces even if targetDist is large.
        const double candidateNear = minDepth > 0.0 ? minDepth * 0.5 : std::min(kDefaultNear, farPlane * 1e-3);
        const double nearPlane = std::clamp(candidateNear, farPlane / kMaxDepthRatio, farPlane * 0.5);
        return {nearPlane, farPlane};
    }

    void applyPerspectiveProjection(const Camera3D& camera, double aspect, const ClipPlanes& clip) {
        if (aspect <= 0.0 || clip.near <= 0.0 || clip.far <= clip.near || camera.fovy <= 0.0f ||
            camera.fovy >= 180.0f) {
            return;
        }
        rlMatrixMode(RL_PROJECTION);
        rlLoadIdentity();
        const double top = clip.near * std::tan(camera.fovy * 0.5 * DEG2RAD);
        const double right = top * aspect;
        rlFrustum(-right, right, -top, top, clip.near, clip.far);
        rlMatrixMode(RL_MODELVIEW);
    }
} // namespace Morf
