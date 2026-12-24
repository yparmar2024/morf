#include "morf/formats/obj/obj_io.hpp"
#include "morf/viewer/camera_projection.hpp"
#include "raymath.h"
#include "rcamera.h"
#include "test_support.hpp"

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <optional>

using namespace Morf;
using namespace Morf::Test;

namespace {
    Camera3D makeViewerCamera() {
        Camera3D camera{};
        camera.target = {0.5f, 0.5f, 0.5f};
        camera.up = {0.0f, 1.0f, 0.0f};
        camera.fovy = 45.0f;
        camera.projection = CAMERA_PERSPECTIVE;

        const float dist = 5.0f;
        const float yaw = -0.58f;
        const float pitch = 0.32f;
        camera.position = {camera.target.x + dist * std::cos(pitch) * std::cos(yaw),
                           camera.target.y + dist * std::sin(pitch),
                           camera.target.z + dist * std::cos(pitch) * std::sin(yaw)};
        return camera;
    }

    BoundingBox boxFromMesh(const PolygonMesh& mesh) {
        const auto& verts = mesh.getVertices();
        REQUIRE_FALSE(verts.empty());
        BoundingBox box{{verts[0][0], verts[0][1], verts[0][2]}, {verts[0][0], verts[0][1], verts[0][2]}};
        for (const auto& v : verts) {
            box.min = Vector3Min(box.min, {v[0], v[1], v[2]});
            box.max = Vector3Max(box.max, {v[0], v[1], v[2]});
        }
        return box;
    }

    struct NdcPoint {
            float x;
            float y;
            float z;
            float w;
    };

    NdcPoint projectToNdc(const Camera3D& camera, double aspect, const ClipPlanes& clip, Vector3 p) {
        const Matrix view = GetCameraViewMatrix(const_cast<Camera3D*>(&camera));
        const Matrix proj = MatrixPerspective(camera.fovy * DEG2RAD, aspect, clip.near, clip.far);
        const Matrix m = MatrixMultiply(view, proj);
        const float cx = m.m0 * p.x + m.m4 * p.y + m.m8 * p.z + m.m12;
        const float cy = m.m1 * p.x + m.m5 * p.y + m.m9 * p.z + m.m13;
        const float cz = m.m2 * p.x + m.m6 * p.y + m.m10 * p.z + m.m14;
        const float cw = m.m3 * p.x + m.m7 * p.y + m.m11 * p.z + m.m15;
        return {cx / cw, cy / cw, cz / cw, cw};
    }

    void requireBoxInClipVolume(const Camera3D& camera, double aspect, const ClipPlanes& clip, const BoundingBox& box,
                                bool requireFullNdcXy) {
        REQUIRE(std::isfinite(clip.near));
        REQUIRE(std::isfinite(clip.far));
        REQUIRE(clip.near > 0.0);
        REQUIRE(clip.far > clip.near);
        for (float x : {box.min.x, box.max.x}) {
            for (float y : {box.min.y, box.max.y}) {
                for (float z : {box.min.z, box.max.z}) {
                    const auto ndc = projectToNdc(camera, aspect, clip, {x, y, z});
                    REQUIRE(ndc.w > 0.0f);
                    REQUIRE(ndc.z >= -1.0f);
                    REQUIRE(ndc.z <= 1.0f);
                    if (requireFullNdcXy) {
                        REQUIRE(ndc.x >= -1.0f);
                        REQUIRE(ndc.x <= 1.0f);
                        REQUIRE(ndc.y >= -1.0f);
                        REQUIRE(ndc.y <= 1.0f);
                    }
                }
            }
        }
    }
} // namespace

TEST_CASE("Fitted large OBJ quad exceeds 1000 units and stays inside full and split clip planes", "[viewer]") {
    Workspace workspace;
    const auto path = workspace.write("large_quad.obj", "v -1000 -1000 0\n"
                                                        "v 1000 -1000 0\n"
                                                        "v 1000 1000 0\n"
                                                        "v -1000 1000 0\n"
                                                        "f 1 2 3 4\n");
    const PolygonMesh mesh = ObjIO::convert(ObjIO::parse(path.string()));
    const BoundingBox box = boxFromMesh(mesh);

    SECTION("full view projection") {
        auto camera = makeViewerCamera();
        const float width = 1280.0f;
        const float height = 720.0f;
        fitCameraToBounds(camera, box, width, height, 60.0f);
        REQUIRE(Vector3Distance(camera.position, camera.target) > 1000.0f);

        const auto clip = computeClipPlanes(camera, box);
        REQUIRE(clip.far > 1000.0);
        requireBoxInClipVolume(camera, static_cast<double>(width) / height, clip, box, true);
    }

    SECTION("split view projection") {
        auto camera = makeViewerCamera();
        const float splitWidth = 640.0f;
        const float height = 720.0f;
        fitCameraToBounds(camera, box, splitWidth, height, 68.0f);
        REQUIRE(Vector3Distance(camera.position, camera.target) > 1000.0f);

        const auto clip = computeClipPlanes(camera, box);
        REQUIRE(clip.far > 1000.0);
        requireBoxInClipVolume(camera, static_cast<double>(splitWidth) / height, clip, box, true);
    }
}

TEST_CASE("Clip planes adapt cleanly across zoom out, zoom in, tiny meshes, and edge cases", "[viewer]") {
    const BoundingBox largeCube{{-1000.0f, -1000.0f, -1000.0f}, {1000.0f, 1000.0f, 1000.0f}};

    SECTION("zooming out past fitted distance extends far plane without clipping") {
        auto camera = makeViewerCamera();
        fitCameraToBounds(camera, largeCube, 1280.0f, 720.0f, 60.0f);
        CameraMoveToTarget(&camera, 10000.0f);

        const auto clip = computeClipPlanes(camera, largeCube);
        requireBoxInClipVolume(camera, 1280.0 / 720.0, clip, largeCube, true);
    }

    SECTION("zooming inside bounding box keeps near positive and target unclipped") {
        auto camera = makeViewerCamera();
        camera.target = {0.0f, 0.0f, 0.0f};
        camera.position = {0.0f, 0.0f, 0.5f};

        const auto clip = computeClipPlanes(camera, largeCube);
        REQUIRE(clip.near > 0.0);
        REQUIRE(clip.near < 0.5);
        REQUIRE(clip.far > 1000.0);
        REQUIRE(clip.far / clip.near <= 100000.1);

        const auto targetNdc = projectToNdc(camera, 16.0 / 9.0, clip, camera.target);
        REQUIRE(targetNdc.w > 0.0f);
        REQUIRE(targetNdc.z >= -1.0f);
        REQUIRE(targetNdc.z <= 1.0f);
    }

    SECTION("zooming inside large cube with distant target does not clip nearby geometry") {
        auto camera = makeViewerCamera();
        camera.target = {0.0f, 0.0f, -900.0f};
        camera.position = {0.0f, 0.0f, 0.0f};

        const auto clip = computeClipPlanes(camera, largeCube);
        REQUIRE(clip.near > 0.0);
        REQUIRE(clip.near < 0.1);
        REQUIRE(clip.far > 1000.0);
    }

    SECTION("a wide plane viewed face-on uses its depth, not its width") {
        const BoundingBox flat{{-3000000.0f, -1.0f, 0.0f}, {3000000.0f, 1.0f, 0.0f}};
        auto camera = makeViewerCamera();
        camera.target = {0.0f, 0.0f, 0.0f};
        camera.position = {0.0f, 0.0f, 5.0f};
        const auto clip = computeClipPlanes(camera, flat);
        REQUIRE(clip.near > 0.0);
        REQUIRE(clip.near < 5.0);
        REQUIRE(clip.far > 5.0);
        REQUIRE(clip.far < 10.0);
    }

    SECTION("tiny mesh below default 0.01 near plane remains unclipped") {
        const BoundingBox tiny{{-0.001f, -0.001f, -0.001f}, {0.001f, 0.001f, 0.001f}};
        auto camera = makeViewerCamera();
        fitCameraToBounds(camera, tiny, 1280.0f, 720.0f, 60.0f);
        requireBoxInClipVolume(camera, 1280.0 / 720.0, computeClipPlanes(camera, tiny), tiny, true);

        camera.target = {0.0f, 0.0f, 0.0f};
        camera.position = {0.0f, 0.0f, 0.006f};
        const auto closeClip = computeClipPlanes(camera, tiny);
        REQUIRE(closeClip.near < 0.01);
        requireBoxInClipVolume(camera, 1280.0 / 720.0, closeClip, tiny, false);
    }

    SECTION("small mesh far from world origin uses tight view-depth bounds") {
        const BoundingBox offsetBox{{9999.0f, 9999.0f, 9999.0f}, {10001.0f, 10001.0f, 10001.0f}};
        auto camera = makeViewerCamera();
        fitCameraToBounds(camera, offsetBox, 1280.0f, 720.0f, 60.0f);

        const auto clip = computeClipPlanes(camera, offsetBox);
        REQUIRE(clip.far < 50.0);
        REQUIRE(clip.far / clip.near < 20.0);
        requireBoxInClipVolume(camera, 1280.0 / 720.0, clip, offsetBox, true);
    }

    SECTION("empty bounds and bounds behind camera produce finite positive clip planes") {
        auto camera = makeViewerCamera();
        const auto emptyClip = computeClipPlanes(camera, std::nullopt);
        REQUIRE(emptyClip.near > 0.0);
        REQUIRE(emptyClip.far > emptyClip.near);

        camera.target = {0.0f, 0.0f, -5000.0f};
        camera.position = {0.0f, 0.0f, -4000.0f};
        const auto behindClip = computeClipPlanes(camera, largeCube);
        REQUIRE(std::isfinite(behindClip.near));
        REQUIRE(std::isfinite(behindClip.far));
        REQUIRE(behindClip.near > 0.0);
        REQUIRE(behindClip.far > behindClip.near);
    }
}
