// morf - gui/src/viewer/viewer.cpp
#include "morf/merge/comparison_session.hpp"
#include "morf/performance/timing.hpp"
#include "morf/viewer/viewer.hpp"
#include "raymath.h"
#include "rcamera.h"
#include "rlgl.h"
#include "viewer_ui.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Morf {
    Viewer::Viewer() {
        camera_.target = {0.5f, 0.5f, 0.5f};
        camera_.up = {0.0f, 1.0f, 0.0f};
        camera_.fovy = 45.0f;
        camera_.projection = CAMERA_PERSPECTIVE;

        float dist = 5.0f;
        float yaw = -0.58f;
        float pitch = 0.32f;
        camera_.position = {camera_.target.x + dist * cosf(pitch) * cosf(yaw), camera_.target.y + dist * sinf(pitch),
                            camera_.target.z + dist * cosf(pitch) * sinf(yaw)};
    }

    bool Viewer::run(ComparisonSession& session, const MaterialPreview* preview) {
        ScopedPhase startup("Viewer startup (window and meshes)");
        SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI);
        // macOS can shrink a display-sized window before Raylib installs its resize callback.
        // Maximize after initialization so drawing and mouse input use the same content area.
        InitWindow(960, 540, "morf - Raylib Viewer");
        if (!IsWindowReady()) throw std::runtime_error("Failed to initialize viewer window.");
        SetWindowMinSize(std::max(620, GetMonitorWidth(0) / 2), std::max(320, GetMonitorHeight(0) / 2));
        MaximizeWindow();
        rlDisableBackfaceCulling();
        SetTargetFPS(60);

        struct ViewerCleanup {
                ~ViewerCleanup() { CloseWindow(); }
        } cleanup;
        MeshRenderer renderer(preview);
        ViewerUi ui(preview != nullptr);
        renderer.createModels(session);

        if (preview || session.isResolved())
            fitModel(renderer, !session.isResolved());
        else
            focusOnFace(session);
        startup.stop();
        PhaseTimings::reportStartup();

        bool exitRequested = false;
        ViewerUi::Dialog dialog = ViewerUi::Dialog::None;
        bool saveRequested = false;
        while (!exitRequested) {
            if (WindowShouldClose()) {
                if (session.getMode() == "diff") break;
                dialog = dialog == ViewerUi::Dialog::GeometrySave ? ViewerUi::Dialog::None : ViewerUi::Dialog::Leave;
            }
            if (ui.cameraEnabled(!session.isResolved(), dialog != ViewerUi::Dialog::None)) updateCamera();
            if (dialog == ViewerUi::Dialog::None && IsKeyPressed(KEY_F)) fitModel(renderer, !session.isResolved());

            BeginDrawing();

            ClearBackground({36, 43, 56, 255});

            if (session.isResolved()) {
                BeginMode3D(camera_);

                renderer.drawFullView();

                EndMode3D();
            } else {
                // OpenGL viewports use framebuffer pixels; GUI and mouse coordinates use window units.
                const int renderWidth = GetRenderWidth();
                const int renderHeight = GetRenderHeight();
                const int leftWidth = renderWidth / 2;
                rlViewport(0, 0, leftWidth, renderHeight);
                BeginMode3D(camera_);

                rlMatrixMode(RL_PROJECTION);
                rlLoadIdentity();

                double aspect = (double)(GetScreenWidth() / 2.0f) / (double)GetScreenHeight();
                double top = 0.01 * tan(camera_.fovy * 0.5 * DEG2RAD);
                double right = top * aspect;

                rlFrustum(-right, right, -top, top, 0.01, 1000.0);
                rlMatrixMode(RL_MODELVIEW);

                renderer.drawLeftView();
                renderer.drawHighlight(session);

                EndMode3D();

                rlViewport(leftWidth, 0, renderWidth - leftWidth, renderHeight);
                BeginMode3D(camera_);

                rlMatrixMode(RL_PROJECTION);
                rlLoadIdentity();

                rlFrustum(-right, right, -top, top, 0.01, 1000.0);
                rlMatrixMode(RL_MODELVIEW);

                renderer.drawRightView();
                renderer.drawHighlight(session);

                EndMode3D();

                rlViewport(0, 0, renderWidth, renderHeight);
            }

            using Action = ViewerUi::Action;
            const auto action = ui.draw(session, dialog);
            EndDrawing();

            switch (action) {
            case Action::Exit:
            case Action::Discard:
                exitRequested = true;
                break;
            case Action::SaveAndExit:
            case Action::Save:
                if (preview && dialog != ViewerUi::Dialog::GeometrySave) {
                    dialog = ViewerUi::Dialog::GeometrySave;
                    break;
                }
                saveRequested = true;
                exitRequested = true;
                break;
            case Action::Leave:
                dialog = ViewerUi::Dialog::Leave;
                break;
            case Action::KeepEditing:
                dialog = ViewerUi::Dialog::None;
                break;
            case Action::ToggleTints:
                renderer.setShowTints(ui.toggleTints());
                break;
            case Action::Fit:
                fitModel(renderer, !session.isResolved());
                break;
            case Action::Previous:
                session.prevConflict();
                focusOnFace(session);
                break;
            case Action::Next:
                session.nextConflict();
                focusOnFace(session);
                break;
            case Action::Ours:
            case Action::Theirs:
                if (action == Action::Ours)
                    session.acceptOurs();
                else
                    session.acceptTheirs();
                renderer.createModels(session);
                focusOnFace(session);
                break;
            case Action::None:
                break;
            }
        }
        rlEnableBackfaceCulling();
        return saveRequested;
    }

    void Viewer::fitModel(const MeshRenderer& renderer, bool split) {
        const auto box = renderer.bounds();
        const float height = GetScreenHeight();
        const float width = GetScreenWidth() / (split ? 2.0f : 1.0f);
        const int margin = std::max(ViewerUi::headerHeight, split ? ViewerUi::toolbarHeight : ViewerUi::footerHeight);
        if (!box || width <= 0 || height <= 2 * margin) return;

        // Keep the orbit direction. Fit all eight corners in perspective, leaving
        // room for the controls above and below the center of the viewport.
        const Vector3 center = Vector3Lerp(box->min, box->max, 0.5f);
        const Vector3 forward = GetCameraForward(&camera_);
        const Vector3 right = Vector3Normalize(GetCameraRight(&camera_));
        const Vector3 up = Vector3CrossProduct(right, forward);
        const float slope = 0.90f * std::tan(camera_.fovy * DEG2RAD * 0.5f) / height;
        float distance = 0.0f;
        for (float x : {box->min.x, box->max.x}) {
            for (float y : {box->min.y, box->max.y}) {
                for (float z : {box->min.z, box->max.z}) {
                    const auto offset = Vector3Subtract({x, y, z}, center);
                    const float horizontal = std::abs(Vector3DotProduct(offset, right)) / (slope * width);
                    const float vertical = std::abs(Vector3DotProduct(offset, up)) / (slope * (height - 2 * margin));
                    distance = std::max(distance,
                                        std::max({horizontal, vertical, 0.02f}) - Vector3DotProduct(offset, forward));
                }
            }
        }
        if (!std::isfinite(distance)) return;
        camera_.target = center;
        camera_.position = Vector3Subtract(center, Vector3Scale(forward, distance));
    }

    void Viewer::updateCamera() {
        Vector2 delta = GetMouseDelta();
        float wheel = GetMouseWheelMove();

        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            float dist = Vector3Distance(camera_.position, camera_.target);
            CameraMoveRight(&camera_, -delta.x * panSens * dist, true);
            CameraMoveUp(&camera_, delta.y * panSens * dist);
        }

        if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            CameraYaw(&camera_, -delta.x * rotSens, true);
            CameraPitch(&camera_, -delta.y * rotSens, true, true, false);
        }

        if (wheel != 0.0f) {
            CameraMoveToTarget(&camera_, -wheel * zoomSpeed);
            float dist = Vector3Distance(camera_.position, camera_.target);
            if (dist < 0.5f) {
                CameraMoveToTarget(&camera_, dist - 0.5f);
            }
        }
    }

    void Viewer::focusOnFace(const ComparisonSession& session) {
        if (session.getTotalConflicts() == 0) return;

        int idx = session.getSelectedIndex();
        const std::vector<std::size_t>* face = nullptr;
        const std::vector<std::array<float, 3>>* vertices = nullptr;

        if (idx < session.getOurAddedIndices().size()) {
            face = &session.getOurAddedIndices()[idx];
            vertices = &session.getOurVertices();
        } else if ((idx -= session.getOurAddedIndices().size()) < session.getOurRemovedIndices().size()) {
            face = &session.getOurRemovedIndices()[idx];
            vertices = &session.getBaseVertices();
        } else if ((idx -= session.getOurRemovedIndices().size()) < session.getTheirAddedIndices().size()) {
            face = &session.getTheirAddedIndices()[idx];
            vertices = &session.getTheirVertices();
        } else {
            idx -= session.getTheirAddedIndices().size();
            face = &session.getTheirRemovedIndices()[idx];
            vertices = &session.getBaseVertices();
        }

        Vector3 center = {0, 0, 0};
        for (std::size_t vIdx : *face) {
            center.x += (*vertices)[vIdx][0];
            center.y += (*vertices)[vIdx][1];
            center.z += (*vertices)[vIdx][2];
        }
        float invN = 1.0f / face->size();
        center.x *= invN;
        center.y *= invN;
        center.z *= invN;

        Vector3 normal = {0, 0, 0};
        const auto& v0 = (*vertices)[(*face)[0]];
        for (std::size_t k = 1; k < face->size() - 1; ++k) {
            const auto& v1 = (*vertices)[(*face)[k]];
            const auto& v2 = (*vertices)[(*face)[k + 1]];

            float e1x = v1[0] - v0[0], e1y = v1[1] - v0[1], e1z = v1[2] - v0[2];
            float e2x = v2[0] - v0[0], e2y = v2[1] - v0[1], e2z = v2[2] - v0[2];

            normal.x += (e1y * e2z - e1z * e2y);
            normal.y += (e1z * e2x - e1x * e2z);
            normal.z += (e1x * e2y - e1y * e2x);
        }

        float len = sqrtf(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
        if (len > 0.0f) {
            normal.x /= len;
            normal.y /= len;
            normal.z /= len;
        } else {
            normal = {0, 1, 0};
        }

        normal.z = -normal.z;
        float pitch = asinf(normal.y);
        float yaw = atan2(normal.z, normal.x);

        if (pitch > 1.5f) pitch = 1.5f;
        if (pitch < -1.5f) pitch = -1.5f;

        Vector3 safeNormal = {cosf(pitch) * cosf(yaw), sinf(pitch), cosf(pitch) * sinf(yaw)};

        float dist = Vector3Distance(camera_.position, camera_.target);
        if (dist < 0.5f) dist = 5.0f;

        camera_.position = {center.x + safeNormal.x * dist, center.y + safeNormal.y * dist,
                            center.z + safeNormal.z * dist};
        camera_.target = center;
    }
} // namespace Morf
