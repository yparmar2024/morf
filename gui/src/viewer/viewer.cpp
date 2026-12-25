// morf - gui/src/viewer/viewer.cpp
#include "morf/merge/comparison_session.hpp"
#include "morf/performance/timing.hpp"
#include "morf/viewer/camera_projection.hpp"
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
        // Handle Escape explicitly so dialogs dismiss cleanly without exiting the app.
        SetExitKey(KEY_NULL);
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

        const auto initialLayout = ui.layout(GetScreenWidth(), GetScreenHeight(), !session.isResolved());
        if (preview || session.isResolved())
            fitModel(renderer, initialLayout.viewport, !session.isResolved());
        else
            focusOnFace(session);
        startup.stop();
        PhaseTimings::reportStartup();

        bool exitRequested = false;
        ViewerUi::Dialog dialog = ViewerUi::Dialog::None;
        bool saveRequested = false;
        while (!exitRequested) {
            const int screenWidth = GetScreenWidth();
            const int screenHeight = GetScreenHeight();
            const bool split = !session.isResolved();
            const auto frameLayout = ui.layout(screenWidth, screenHeight, split);

            if (WindowShouldClose()) {
                if (session.getMode() == "diff") break;
                dialog = dialog == ViewerUi::Dialog::GeometrySave ? ViewerUi::Dialog::None : ViewerUi::Dialog::Leave;
            }

            if (IsKeyPressed(KEY_ESCAPE)) {
                if (dialog != ViewerUi::Dialog::None) {
                    dialog = ViewerUi::Dialog::None;
                } else if (session.getMode() == "diff") {
                    exitRequested = true;
                } else {
                    dialog = ViewerUi::Dialog::Leave;
                }
            }

            if (ui.cameraEnabled(frameLayout, dialog != ViewerUi::Dialog::None)) updateCamera();

            using Action = ViewerUi::Action;
            Action keyAction = Action::None;
            if (dialog == ViewerUi::Dialog::None) {
                if (IsKeyPressed(KEY_F)) keyAction = Action::Fit;
                if (IsKeyPressed(KEY_TAB)) keyAction = Action::ToggleSidebar;
                if (preview && IsKeyPressed(KEY_T)) keyAction = Action::ToggleTints;
                if (preview && IsKeyPressed(KEY_M)) keyAction = Action::ToggleMaterials;
                if (split && (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_LEFT_BRACKET))) keyAction = Action::Previous;
                if (split && (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_RIGHT_BRACKET))) keyAction = Action::Next;
            }

            BeginDrawing();

            ClearBackground({29, 35, 46, 255});

            // OpenGL viewports use bottom-left framebuffer pixels; GUI/mouse use top-left window units.
            const int renderWidth = GetRenderWidth();
            const int renderHeight = GetRenderHeight();
            const float scaleX =
                screenWidth > 0 ? static_cast<float>(renderWidth) / static_cast<float>(screenWidth) : 1.0f;
            const float scaleY =
                screenHeight > 0 ? static_cast<float>(renderHeight) / static_cast<float>(screenHeight) : 1.0f;
            const int vpX = std::clamp(static_cast<int>(std::lround(frameLayout.viewport.x * scaleX)), 0, renderWidth);
            const int vpY =
                std::clamp(static_cast<int>(std::lround((static_cast<float>(screenHeight) -
                                                         (frameLayout.viewport.y + frameLayout.viewport.height)) *
                                                        scaleY)),
                           0, renderHeight);
            const int vpW =
                std::clamp(static_cast<int>(std::lround(frameLayout.viewport.width * scaleX)), 0, renderWidth - vpX);
            const int vpH =
                std::clamp(static_cast<int>(std::lround(frameLayout.viewport.height * scaleY)), 0, renderHeight - vpY);
            const auto clipPlanes = computeClipPlanes(camera_, renderer.bounds());

            if (!split) {
                if (vpW > 0 && vpH > 0) {
                    rlViewport(vpX, vpY, vpW, vpH);
                    BeginMode3D(camera_);
                    applyPerspectiveProjection(camera_, static_cast<double>(vpW) / static_cast<double>(vpH),
                                               clipPlanes);
                    renderer.drawFullView();
                    EndMode3D();
                }
            } else {
                const int leftWidth = vpW / 2;
                const int rightWidth = vpW - leftWidth;
                if (vpH > 0 && leftWidth > 0) {
                    rlViewport(vpX, vpY, leftWidth, vpH);
                    BeginMode3D(camera_);
                    applyPerspectiveProjection(camera_, static_cast<double>(leftWidth) / static_cast<double>(vpH),
                                               clipPlanes);
                    renderer.drawLeftView();
                    renderer.drawHighlight(session);
                    EndMode3D();
                }

                if (vpH > 0 && rightWidth > 0) {
                    rlViewport(vpX + leftWidth, vpY, rightWidth, vpH);
                    BeginMode3D(camera_);
                    applyPerspectiveProjection(camera_, static_cast<double>(rightWidth) / static_cast<double>(vpH),
                                               clipPlanes);
                    renderer.drawRightView();
                    renderer.drawHighlight(session);
                    EndMode3D();
                }
            }

            rlViewport(0, 0, renderWidth, renderHeight);

            const auto uiAction = ui.draw(session, frameLayout, dialog);
            EndDrawing();

            const Action action = uiAction != Action::None ? uiAction : keyAction;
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
                if (preview) renderer.setShowTints(ui.toggleTints());
                break;
            case Action::ToggleMaterials:
                if (preview) renderer.setShowMaterials(ui.toggleMaterials());
                break;
            case Action::ToggleSidebar:
                ui.toggleSidebar();
                break;
            case Action::Fit: {
                const auto fitLayout = ui.layout(screenWidth, screenHeight, !session.isResolved());
                fitModel(renderer, fitLayout.viewport, !session.isResolved());
                break;
            }
            case Action::Previous:
                session.prevConflict();
                focusOnFace(session);
                break;
            case Action::Next:
                session.nextConflict();
                focusOnFace(session);
                break;
            case Action::Ours:
            case Action::Theirs: {
                if (action == Action::Ours)
                    session.acceptOurs();
                else
                    session.acceptTheirs();
                renderer.createModels(session);
                const bool nowSplit = !session.isResolved();
                if (!nowSplit) {
                    const auto nextLayout = ui.layout(screenWidth, screenHeight, false);
                    fitModel(renderer, nextLayout.viewport, false);
                } else {
                    focusOnFace(session);
                }
                break;
            }
            case Action::None:
                break;
            }
        }
        rlEnableBackfaceCulling();
        return saveRequested;
    }

    void Viewer::fitModel(const MeshRenderer& renderer, Rectangle viewport, bool split) {
        const auto box = renderer.bounds();
        const float height = viewport.height;
        const float width = viewport.width / (split ? 2.0f : 1.0f);
        constexpr float margin = 20.0f;
        if (!box) return;
        fitCameraToBounds(camera_, *box, width, height, margin);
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
