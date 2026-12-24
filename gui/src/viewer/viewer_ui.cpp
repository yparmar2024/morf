#define RAYGUI_IMPLEMENTATION
#include "raygui.h"
#include "viewer_ui.hpp"

#include <algorithm>
#include <cmath>

namespace Morf {
    namespace {
        constexpr Color panel{24, 29, 39, 255};
        constexpr Color line{60, 69, 84, 255};
        constexpr Color secondary{50, 60, 77, 255};
        constexpr Color primary{46, 94, 215, 255};
        constexpr Color text{244, 247, 252, 255};
        constexpr Color accent{131, 170, 255, 255};
        constexpr Color muted{184, 194, 210, 255};
        constexpr Color added{81, 223, 155, 255};
        constexpr Color removed{255, 120, 131, 255};

        // Use a local typeface when available. The built-in font keeps the viewer portable.
        Font loadFont(bool bold) {
#if defined(__APPLE__)
            const char* path = bold ? "/System/Library/Fonts/Supplemental/Arial Bold.ttf"
                                    : "/System/Library/Fonts/Supplemental/Arial.ttf";
#elif defined(_WIN32)
            const char* path = bold ? "C:/Windows/Fonts/arialbd.ttf" : "C:/Windows/Fonts/arial.ttf";
#else
            const char* path = bold ? "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
                                    : "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
#endif
            if (!FileExists(path)) return GetFontDefault();
            auto font = LoadFontEx(path, 32, nullptr, 0);
            if (!IsFontReady(font)) return GetFontDefault();
            if (font.texture.id != GetFontDefault().texture.id) SetTextureFilter(font.texture, TEXTURE_FILTER_BILINEAR);
            return font;
        }

        void label(Font font, const char* value, float centerX, float centerY, float size, Color color,
                   float maxWidth) {
            const auto width = MeasureTextEx(font, value, size, 0).x;
            const float scale = width > maxWidth ? maxWidth / width : 1.0f;
            DrawTextEx(font, value, {std::round(centerX - width * scale / 2), std::round(centerY - size * scale / 2)},
                       size * scale, 0, color);
        }
        Rectangle previewControlArea(bool split) { return {16, split ? 116.0f : 76.0f, 328, 32}; }
    } // namespace

    ViewerUi::ViewerUi(bool preview) : regular_(loadFont(false)), bold_(loadFont(true)), preview_(preview) {}

    ViewerUi::~ViewerUi() {
        UnloadFont(regular_);
        UnloadFont(bold_);
    }

    bool ViewerUi::cameraEnabled(bool split, bool confirming) {
        const auto y = GetMousePosition().y;
        const bool onUi = confirming || y < headerHeight ||
                          y >= GetScreenHeight() - (split ? toolbarHeight : footerHeight) ||
                          (preview_ && CheckCollisionPointRec(GetMousePosition(), previewControlArea(split)));
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) draggingUi_ = false;
        if (onUi && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)))
            draggingUi_ = true;
        return !onUi && !draggingUi_;
    }

    void ViewerUi::button(Rectangle bounds, Action action, const char* caption, Color fill, int icon) {
        const bool inDialog = action == Action::KeepEditing || action == Action::Save || action == Action::Discard;
        if (inDialog == modal_ && CheckCollisionPointRec(GetMousePosition(), bounds)) {
            hovered_ = action;
            fill = ColorBrightness(fill, pressed_ == action ? -0.2f : 0.15f);
        }

        DrawRectangleRounded(bounds, 0.35f, 6, fill);
        const float x = bounds.x + bounds.width / 2;
        const float y = bounds.y + bounds.height / 2;
        if (icon != 0)
            GuiDrawIcon(icon, static_cast<int>(x) - 8, static_cast<int>(y) - 8, 1, text);
        else
            label(bold_, caption, x, y, 17, text, bounds.width - 16);
    }

    void ViewerUi::header(const ComparisonSession& session) {
        const int width = GetScreenWidth();
        const bool diff = session.getMode() == "diff";
        const bool ready = !diff && session.isResolved();
        DrawRectangle(0, 0, width, headerHeight, panel);
        DrawRectangle(0, headerHeight - 1, width, 1, line);
        GuiDrawIcon(ICON_CUBE, 16, 14, 2, accent);
        label(bold_, "morf", 79, 29, 26, text, 56);
        DrawRectangle(121, 18, 1, 24, line);
        label(regular_, diff ? "Model diff" : "Merge review", 188, 30, 18, muted, 110);

        if (ready) {
            GuiDrawIcon(ICON_OK_TICK, width - 309, 22, 1, added);
            label(bold_, "Ready to save", width - 223, 30, 17, added, 120);
        } else {
            // In merge mode only unresolved faces are colored. Counts would
            // change as conflicts are accepted, so show totals only in a diff.
            float right = width - 180.0f;
            auto legend = [&](bool positive, const char* name, std::size_t count) {
                const auto color = positive ? added : removed;
                const auto* title = diff && width >= 740 ? TextFormat("%s %zu", name, count) : name;
                const float maxWidth = width >= 740 ? 126 : 68;
                const float length = std::min(maxWidth, MeasureTextEx(regular_, title, 17, 0).x);
                label(regular_, title, right - length / 2, 30, 17, color, maxWidth);
                const int marker = static_cast<int>(right - length) - 18;
                DrawRectangle(marker, 29, 10, 2, color);
                if (positive) DrawRectangle(marker + 4, 25, 2, 10, color);
                right = marker - 18;
            };
            legend(false, "Removed", session.getTheirRemovedIndices().size());
            legend(true, "Added", session.getTheirAddedIndices().size());
        }

        const Rectangle action{width - 156.0f, 12, 136, 36};
        if (diff)
            button(action, Action::Exit, "Exit", secondary);
        else if (ready)
            button(action, Action::SaveAndExit, "Save & Exit", primary);
        else
            button(action, Action::Leave, "Leave merge", secondary);
    }

    void ViewerUi::toolbar(const ComparisonSession& session) {
        const int width = GetScreenWidth();
        const int height = GetScreenHeight();
        const float cx = width / 2.0f;
        const auto* hints = "Left drag to pan     /     Right drag to orbit     /     Scroll to zoom";
        if (session.isResolved()) {
            DrawRectangle(0, height - footerHeight, width, footerHeight, panel);
            DrawRectangle(0, height - footerHeight, width, 1, line);
            const float y = height - footerHeight / 2.0f;
            button({16, y - 14, 120, 28}, Action::Fit, "Fit model (F)", secondary);
            label(regular_, hints, cx + 24, y, 16, muted, width - 256);
            label(regular_, TextFormat("%d FPS", GetFPS()), width - 48, y, 15, muted, 64);
            return;
        }

        DrawRectangle(width / 2 - 1, headerHeight, 2, height - headerHeight - toolbarHeight, line);
        const bool left = static_cast<std::size_t>(session.getSelectedIndex()) <
                          session.getOurAddedIndices().size() + session.getOurRemovedIndices().size();
        auto side = [&](float x, const char* name, bool active) {
            DrawRectangleRounded({x, 76, 90, 32}, 0.25f, 6, panel);
            DrawCircle(static_cast<int>(x) + 15, 92, 4, active ? accent : line);
            label(bold_, name, x + 54, 92, 17, active ? text : muted, 60);
        };
        side(20, "Ours", left);
        side(cx + 20, "Theirs", !left);

        DrawRectangle(0, height - toolbarHeight, width, toolbarHeight, panel);
        DrawRectangle(0, height - toolbarHeight, width, 1, line);
        const float y = height - toolbarHeight / 2.0f;
        const float offset = std::max(cx / 2, 200.0f);
        button({cx - offset - 64, y - 19, 128, 38}, Action::Ours, "Accept Ours", primary);
        button({cx + offset - 64, y - 19, 128, 38}, Action::Theirs, "Accept Theirs", primary);
        button({cx - 128, y - 18, 36, 36}, Action::Previous, "", secondary, ICON_ARROW_LEFT);
        button({cx + 92, y - 18, 36, 36}, Action::Next, "", secondary, ICON_ARROW_RIGHT);
        label(bold_, TextFormat("Conflict %d of %d", session.getSelectedIndex() + 1, session.getTotalConflicts()), cx,
              y, 17, text, 166);
        if (width >= 1024) label(regular_, hints, cx - 60, 30, 15, muted, width - 670);
    }

    void ViewerUi::previewControls(bool split) {
        const auto area = previewControlArea(split);
        DrawRectangleRounded(area, 0.3f, 6, panel);
        button({area.x, area.y, 118, area.height}, Action::ToggleTints, showTints_ ? "Tints on" : "Tints off",
               secondary);
        label(regular_, "Solid added / Dashed removed", area.x + 222, area.y + 16, 14, muted, 194);
    }

    void ViewerUi::confirmation(bool resolved, Dialog dialog) {
        const float x = GetScreenWidth() / 2.0f;
        const float y = GetScreenHeight() / 2.0f;
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, 0.6f));
        DrawRectangleRounded({x - 230, y - 90, 460, 180}, 0.14f, 8, panel);
        if (dialog == Dialog::GeometrySave) {
            label(bold_, "Overwrite OBJ?", x, y - 54, 23, text, 400);
            label(regular_, "Saving will discard authored material references", x, y - 22, 17, muted, 418);
            label(regular_, "and face assignments.", x, y, 17, muted, 418);
            button({x - 142, y + 26, 126, 40}, Action::KeepEditing, "Keep Editing", secondary);
            button({x + 16, y + 26, 126, 40}, Action::Save, "Overwrite", primary);
            return;
        }
        label(bold_, "Leave merge?", x, y - 54, 23, text, 400);
        label(regular_,
              resolved ? "Save the merged model before leaving?" : "Unresolved conflicts remain. Discard this merge?",
              x, y - 14, 18, muted, 418);
        if (resolved) button({x + 80, y + 26, 126, 40}, Action::Save, "Save", primary);
        button({x + (resolved ? -63 : 9), y + 26, 126, 40}, Action::Discard, "Discard", {177, 48, 62, 255});
        button({x - (resolved ? 206 : 135), y + 26, 126, 40}, Action::KeepEditing, "Keep Editing",
               resolved ? secondary : primary);
    }

    ViewerUi::Action ViewerUi::draw(const ComparisonSession& session, Dialog dialog) {
        const bool wasHovering = hovered_ != Action::None;
        hovered_ = Action::None;
        modal_ = dialog != Dialog::None;
        header(session);
        toolbar(session);
        if (preview_) previewControls(!session.isResolved());
        if (modal_) confirmation(session.isResolved(), dialog);
        const bool hovering = hovered_ != Action::None;
        if (hovering != wasHovering) SetMouseCursor(hovering ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);

        // Dragging the camera onto a button must never activate it.
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pressed_ = hovered_;
        const bool clicked = IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && pressed_ == hovered_;
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) pressed_ = Action::None;
        return clicked ? hovered_ : Action::None;
    }
} // namespace Morf
