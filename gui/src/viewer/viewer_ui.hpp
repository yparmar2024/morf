#pragma once
#include "morf/merge/comparison_session.hpp"
#include "raylib.h"

struct ImFont;
struct ImGuiContext;

namespace Morf {
    struct ViewerLayout {
            Rectangle topBar{};
            Rectangle bottomBar{};
            Rectangle sidebar{};
            Rectangle viewport{};
            bool sidebarOpen = false;
            bool sidebarOverlay = false;
    };

    class ViewerUi {
        public:
            static constexpr int topBarHeight = 46;
            static constexpr int bottomBarHeight = 44;
            static constexpr int splitBottomBarHeight = 50;
            static constexpr int minDockedWidth = 860;
            static constexpr int sidebarWidth = 240;

            enum class Dialog { None, Leave, GeometrySave };

            enum class Action {
                None,
                Fit,
                ToggleTints,
                ToggleMaterials,
                ToggleSidebar,
                Exit,
                Leave,
                SaveAndExit,
                Save,
                KeepEditing,
                Discard,
                Previous,
                Next,
                Ours,
                Theirs
            };

            explicit ViewerUi(bool preview = false, bool headless = false);
            ~ViewerUi();
            ViewerUi(const ViewerUi&) = delete;
            ViewerUi& operator=(const ViewerUi&) = delete;

            ViewerLayout layout(int screenWidth, int screenHeight, bool split) const;
            bool cameraEnabled(const ViewerLayout& layout, bool confirming);
            bool cameraEnabledAt(const ViewerLayout& layout, bool confirming, Vector2 mouse, bool leftDown,
                                 bool rightDown, bool leftPressed, bool rightPressed, bool wantCaptureMouse);
            // Builds widgets inside an already-started Dear ImGui frame (exposed for headless tests).
            Action buildUi(const ComparisonSession& session, const ViewerLayout& layout, Dialog dialog);
            // Full Raylib + Dear ImGui frame pass between BeginDrawing()/EndDrawing().
            Action draw(const ComparisonSession& session, const ViewerLayout& layout, Dialog dialog);

            bool showTints() const { return showTints_; }
            bool showMaterials() const { return preview_ && showMaterials_; }
            bool sidebarOpen() const { return sidebarOpen_; }
            bool toggleTints() { return showTints_ = !showTints_; }
            bool toggleMaterials() {
                if (preview_) showMaterials_ = !showMaterials_;
                return preview_ && showMaterials_;
            }
            bool toggleSidebar() { return sidebarOpen_ = !sidebarOpen_; }
            ImGuiContext* context() const { return context_; }
            // Exposed for tests verifying font atlas reload and fallback invariants across DPI changes.
            void loadFontsWithPaths(float scale, const char* regularPath, const char* boldPath);
            bool hasValidFonts() const;

        private:
            ImGuiContext* context_ = nullptr;
            ImFont* regular_ = nullptr;
            ImFont* bold_ = nullptr;
            ImFont* title_ = nullptr;
            Dialog activeDialog_ = Dialog::None;
            float fontScale_ = 0.0f;
            bool headless_ = false;
            bool draggingUi_ = false;
            bool modal_ = false;
            bool preview_;
            bool showTints_ = true;
            bool showMaterials_ = true;
            bool sidebarOpen_ = false;

            void configureStyle();
            void loadFonts(float scale);
            Action header(const ComparisonSession& session, const ViewerLayout& layout);
            Action toolbar(const ComparisonSession& session, const ViewerLayout& layout);
            void splitOverlay(const ComparisonSession& session, const ViewerLayout& layout);
            Action panel(const ComparisonSession& session, const ViewerLayout& layout);
            Action confirmation(bool resolved, Dialog dialog);
    };
} // namespace Morf
