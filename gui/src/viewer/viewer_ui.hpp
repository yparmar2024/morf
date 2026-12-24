#pragma once
#include "morf/merge/comparison_session.hpp"
#include "raylib.h"

namespace Morf {
    class ViewerUi {
        public:
            static constexpr int headerHeight = 60;
            static constexpr int toolbarHeight = 68;
            static constexpr int footerHeight = 38;

            enum class Action {
                None,
                Fit,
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

            ViewerUi();
            ~ViewerUi();
            ViewerUi(const ViewerUi&) = delete;
            ViewerUi& operator=(const ViewerUi&) = delete;

            bool cameraEnabled(bool split, bool confirming);
            Action draw(const ComparisonSession& session, bool confirming);

        private:
            Font regular_;
            Font bold_;
            Action pressed_ = Action::None;
            Action hovered_ = Action::None;
            bool draggingUi_ = false;
            bool modal_ = false;

            void button(Rectangle bounds, Action action, const char* text, Color fill, int icon = 0);
            void header(const ComparisonSession& session);
            void toolbar(const ComparisonSession& session);
            void confirmation(bool resolved);
    };
} // namespace Morf
