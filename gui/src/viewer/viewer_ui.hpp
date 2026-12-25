#pragma once
#include "morf/merge/comparison_session.hpp"
#include "raylib.h"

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

            explicit ViewerUi(bool preview = false);
            ~ViewerUi();
            ViewerUi(const ViewerUi&) = delete;
            ViewerUi& operator=(const ViewerUi&) = delete;

            ViewerLayout layout(int screenWidth, int screenHeight, bool split) const;
            bool cameraEnabled(const ViewerLayout& layout, bool confirming);
            Action draw(const ComparisonSession& session, const ViewerLayout& layout, Dialog dialog);
            bool toggleTints() { return showTints_ = !showTints_; }
            bool toggleMaterials() {
                if (preview_) showMaterials_ = !showMaterials_;
                return preview_ && showMaterials_;
            }
            bool toggleSidebar() { return sidebarOpen_ = !sidebarOpen_; }

        private:
            Font regular_;
            Font bold_;
            Action pressed_ = Action::None;
            Action hovered_ = Action::None;
            bool draggingUi_ = false;
            bool modal_ = false;
            bool preview_;
            bool showTints_ = true;
            bool showMaterials_ = true;
            bool sidebarOpen_ = false;

            void button(Rectangle bounds, Action action, const char* text, Color fill, int icon = 0,
                        bool outlined = false);
            void toggle(Rectangle bounds, Action action, const char* text, bool active);
            void header(const ComparisonSession& session, const ViewerLayout& layout);
            void toolbar(const ComparisonSession& session, const ViewerLayout& layout);
            void panel(const ComparisonSession& session, const ViewerLayout& layout);
            void confirmation(bool resolved, Dialog dialog);
    };
} // namespace Morf
