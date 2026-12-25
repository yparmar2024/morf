#define RAYGUI_IMPLEMENTATION
#include "raygui.h"
#include "viewer_ui.hpp"

#include <algorithm>
#include <cmath>

namespace Morf {
    namespace {
        // Distinct Morf palette: cool graphite-slate chrome with cobalt-cyan accents.
        constexpr Color chrome{22, 27, 36, 255};
        constexpr Color surface{34, 41, 54, 255};
        constexpr Color control{46, 56, 73, 255};
        constexpr Color line{58, 70, 89, 255};
        constexpr Color primary{48, 108, 224, 255};
        constexpr Color danger{176, 52, 66, 255};
        constexpr Color text{241, 245, 252, 255};
        constexpr Color accent{116, 186, 255, 255};
        constexpr Color muted{168, 180, 199, 255};
        constexpr Color added{81, 223, 155, 255};
        constexpr Color removed{255, 120, 131, 255};
        constexpr Color warning{235, 172, 72, 255};
        constexpr Color toggleOn{32, 66, 118, 255};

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
            if (maxWidth <= 0.0f) return;
            const auto width = MeasureTextEx(font, value, size, 0).x;
            const float scale = width > maxWidth ? maxWidth / width : 1.0f;
            DrawTextEx(font, value, {std::round(centerX - width * scale / 2), std::round(centerY - size * scale / 2)},
                       size * scale, 0, color);
        }

        void leftLabel(Font font, const char* value, float leftX, float centerY, float size, Color color,
                       float maxWidth) {
            if (maxWidth <= 0.0f) return;
            const auto width = MeasureTextEx(font, value, size, 0).x;
            const float scale = width > maxWidth ? maxWidth / width : 1.0f;
            DrawTextEx(font, value, {std::round(leftX), std::round(centerY - size * scale / 2)}, size * scale, 0,
                       color);
        }
    } // namespace

    ViewerUi::ViewerUi(bool preview) : regular_(loadFont(false)), bold_(loadFont(true)), preview_(preview) {}

    ViewerUi::~ViewerUi() {
        UnloadFont(regular_);
        UnloadFont(bold_);
    }

    ViewerLayout ViewerUi::layout(int screenWidth, int screenHeight, bool split) const {
        ViewerLayout l{};
        const float w = static_cast<float>(std::max(0, screenWidth));
        const float h = static_cast<float>(std::max(0, screenHeight));
        const float topH = static_cast<float>(topBarHeight);
        const float botH = static_cast<float>(split ? splitBottomBarHeight : bottomBarHeight);
        const float contentH = std::max(0.0f, h - topH - botH);

        l.topBar = {0.0f, 0.0f, w, std::min(topH, h)};
        l.bottomBar = {0.0f, std::max(topH, h - botH), w, std::min(botH, std::max(0.0f, h - topH))};
        l.sidebarOpen = sidebarOpen_;

        if (sidebarOpen_) {
            l.sidebarOverlay = screenWidth < minDockedWidth;
            const float actualW = std::min(static_cast<float>(sidebarWidth), std::max(0.0f, w - 24.0f));
            l.sidebar = {w - actualW, topH, actualW, contentH};
            l.viewport = {0.0f, topH, l.sidebarOverlay ? w : std::max(0.0f, w - actualW), contentH};
        } else {
            l.sidebar = {w, topH, 0.0f, contentH};
            l.viewport = {0.0f, topH, w, contentH};
        }
        return l;
    }

    bool ViewerUi::cameraEnabled(const ViewerLayout& l, bool confirming) {
        const Vector2 mouse = GetMousePosition();
        const bool onUi = confirming || CheckCollisionPointRec(mouse, l.topBar) ||
                          CheckCollisionPointRec(mouse, l.bottomBar) ||
                          (l.sidebarOpen && CheckCollisionPointRec(mouse, l.sidebar));
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) draggingUi_ = false;
        if (onUi && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)))
            draggingUi_ = true;
        return !onUi && !draggingUi_;
    }

    void ViewerUi::button(Rectangle bounds, Action action, const char* caption, Color fill, int icon, bool outlined) {
        const bool inDialog = action == Action::KeepEditing || action == Action::Save || action == Action::Discard;
        Color border = line;
        if (inDialog == modal_ && CheckCollisionPointRec(GetMousePosition(), bounds)) {
            hovered_ = action;
            fill = ColorBrightness(fill, pressed_ == action ? -0.18f : 0.14f);
            border = accent;
        }

        DrawRectangleRounded(bounds, 0.3f, 6, fill);
        if (outlined) DrawRectangleRoundedLines(bounds, 0.3f, 6, 1.0f, border);

        const float x = bounds.x + bounds.width / 2;
        const float y = bounds.y + bounds.height / 2;
        if (icon != 0 && caption[0] == '\0') {
            GuiDrawIcon(icon, static_cast<int>(x) - 8, static_cast<int>(y) - 8, 1, text);
        } else if (icon != 0) {
            const float maxText = std::max(0.0f, bounds.width - 34.0f);
            const float tw = std::min(maxText, MeasureTextEx(bold_, caption, 14, 0).x);
            const float startX = x - (22.0f + tw) * 0.5f;
            GuiDrawIcon(icon, static_cast<int>(startX), static_cast<int>(y) - 8, 1, text);
            leftLabel(bold_, caption, startX + 22.0f, y, 14, text, maxText);
        } else {
            label(bold_, caption, x, y, 14, text, bounds.width - 14);
        }
    }

    void ViewerUi::toggle(Rectangle bounds, Action action, const char* caption, bool active) {
        Color fill = active ? toggleOn : control;
        Color border = active ? accent : line;
        if (!modal_ && CheckCollisionPointRec(GetMousePosition(), bounds)) {
            hovered_ = action;
            fill = ColorBrightness(fill, pressed_ == action ? -0.15f : 0.15f);
            border = accent;
        }

        DrawRectangleRounded(bounds, 0.35f, 6, fill);
        DrawRectangleRoundedLines(bounds, 0.35f, 6, 1.0f, border);
        const float cy = bounds.y + bounds.height * 0.5f;
        const float maxText = std::max(0.0f, bounds.width - 26.0f);
        const float tw = std::min(maxText, MeasureTextEx(bold_, caption, 13, 0).x);
        const float groupW = 7.0f + 6.0f + tw;
        const float startX = bounds.x + (bounds.width - groupW) * 0.5f;
        DrawCircle(static_cast<int>(startX + 3.5f), static_cast<int>(cy), 3.5f, active ? accent : line);
        leftLabel(bold_, caption, startX + 13.0f, cy, 13, active ? text : muted, maxText);
    }

    void ViewerUi::header(const ComparisonSession& session, const ViewerLayout& l) {
        const float width = l.topBar.width;
        const float height = l.topBar.height;
        const float cy = height * 0.5f;
        const bool diff = session.getMode() == "diff";
        const bool ready = !diff && session.isResolved();

        DrawRectangleRec(l.topBar, chrome);
        DrawRectangle(0, static_cast<int>(height) - 1, static_cast<int>(width), 1, line);
        GuiDrawIcon(ICON_CUBE, 12, static_cast<int>(cy) - 16, 2, accent);
        label(bold_, "morf", 72, cy, 21, text, 52);
        DrawRectangle(106, 12, 1, static_cast<int>(height) - 24, line);
        leftLabel(regular_, diff ? "Model diff" : "Merge review", 118, cy, 14, muted, 102);

        const float actionW = ready ? 116.0f : (diff ? 72.0f : 104.0f);
        const Rectangle action{width - actionW - 12.0f, cy - 15.0f, actionW, 30.0f};
        if (diff)
            button(action, Action::Exit, "Exit", control, 0, true);
        else if (ready)
            button(action, Action::SaveAndExit, "Save & Exit", primary);
        else
            button(action, Action::Leave, "Leave merge", control, 0, true);

        const bool compactPanel = width < 700.0f;
        const float panelW = compactPanel ? 32.0f : 80.0f;
        const Rectangle panelButton{action.x - panelW - 8.0f, cy - 15.0f, panelW, 30.0f};
        button(panelButton, Action::ToggleSidebar, compactPanel ? "" : "Panel", sidebarOpen_ ? toggleOn : control,
               ICON_BOX_RIGHT, true);

        float right = panelButton.x - 14.0f;
        if (ready && right > 240.0f) {
            const Color statusColor = preview_ ? warning : added;
            const char* status = preview_ ? "Ready (OBJ only)" : "Ready to save";
            const float tw = std::min(120.0f, MeasureTextEx(bold_, status, 13, 0).x);
            label(bold_, status, right - tw * 0.5f, cy, 13, statusColor, 120.0f);
            GuiDrawIcon(preview_ ? ICON_INFO : ICON_OK_TICK, static_cast<int>(right - tw) - 20,
                        static_cast<int>(cy) - 8, 1, statusColor);
        } else if (right > 260.0f) {
            // In merge mode only unresolved faces are colored, so show totals only in diff mode.
            auto legend = [&](bool positive, const char* name, std::size_t count) {
                const Color color = positive ? added : removed;
                const char* title = diff && width >= 760.0f ? TextFormat("%s %zu", name, count) : name;
                const float maxWidth = diff && width >= 760.0f ? 112.0f : 62.0f;
                const float length = std::min(maxWidth, MeasureTextEx(regular_, title, 13, 0).x);
                if (right - length - 20.0f < 224.0f) return;
                label(regular_, title, right - length * 0.5f, cy, 13, color, maxWidth);
                const int marker = static_cast<int>(right - length) - 14;
                DrawRectangle(marker, static_cast<int>(cy) - 1, 9, 2, color);
                if (positive) DrawRectangle(marker + 3, static_cast<int>(cy) - 4, 2, 9, color);
                right = static_cast<float>(marker) - 14.0f;
            };
            legend(false, "Removed", session.getTheirRemovedIndices().size());
            legend(true, "Added", session.getTheirAddedIndices().size());
        }
    }

    void ViewerUi::toolbar(const ComparisonSession& session, const ViewerLayout& l) {
        const float width = l.bottomBar.width;
        const float y = l.bottomBar.y;
        const float height = l.bottomBar.height;
        const float cy = y + height * 0.5f;
        const bool split = !session.isResolved();

        DrawRectangleRec(l.bottomBar, chrome);
        DrawRectangle(0, static_cast<int>(y), static_cast<int>(width), 1, line);

        const bool narrowSplit = split && width < 820.0f;
        float leftX = 12.0f;
        const float fitW = narrowSplit ? 32.0f : 72.0f;
        button({leftX, cy - 14.0f, fitW, 28.0f}, Action::Fit, narrowSplit ? "" : "Fit (F)", control,
               narrowSplit ? ICON_ZOOM_ALL : 0, true);
        leftX += fitW + 6.0f;

        if (preview_) {
            const float matW = narrowSplit ? 54.0f : 76.0f;
            toggle({leftX, cy - 14.0f, matW, 28.0f}, Action::ToggleMaterials, narrowSplit ? "Mat" : "Materials",
                   showMaterials_);
            leftX += matW + 6.0f;
            const float tintW = narrowSplit ? 56.0f : 68.0f;
            toggle({leftX, cy - 14.0f, tintW, 28.0f}, Action::ToggleTints, "Tints", showTints_);
            leftX += tintW + 10.0f;
        }

        if (!split) {
            const float avail = width - leftX - 16.0f;
            if (avail >= 240.0f) {
                label(regular_, "Left drag pan  /  Right drag orbit  /  Scroll zoom", leftX + avail * 0.5f, cy, 13,
                      muted, avail);
            }
            return;
        }

        // Split merge seam and side badges stay locked to the 3D viewport when the panel docks.
        const float seamX = std::round(l.viewport.x + l.viewport.width * 0.5f);
        DrawRectangle(static_cast<int>(seamX) - 1, static_cast<int>(l.viewport.y), 2,
                      static_cast<int>(l.viewport.height), line);
        const bool left = static_cast<std::size_t>(session.getSelectedIndex()) <
                          session.getOurAddedIndices().size() + session.getOurRemovedIndices().size();
        auto side = [&](float x, const char* name, bool active) {
            const Rectangle badge{x, l.viewport.y + 12.0f, 82.0f, 26.0f};
            DrawRectangleRounded(badge, 0.3f, 6, ColorAlpha(chrome, 0.9f));
            DrawRectangleRoundedLines(badge, 0.3f, 6, 1.0f, active ? accent : line);
            DrawCircle(static_cast<int>(x + 14.0f), static_cast<int>(badge.y + 13.0f), 4.0f, active ? accent : line);
            leftLabel(bold_, name, x + 25.0f, badge.y + 13.0f, 13, active ? text : muted, 48.0f);
        };
        side(l.viewport.x + 12.0f, "Ours", left);
        if (l.viewport.width >= 220.0f) side(seamX + 12.0f, "Theirs", !left);

        const float acceptW = narrowSplit ? 92.0f : 114.0f;
        const float navW = narrowSplit ? 28.0f : 32.0f;
        const float counterW = narrowSplit ? 54.0f : 112.0f;
        const float gap = 6.0f;
        const float groupW = acceptW * 2.0f + navW * 2.0f + counterW + gap * 4.0f;
        float startX = std::max(leftX, (width - groupW) * 0.5f);
        startX = std::min(startX, width - groupW - 12.0f);

        button({startX, cy - 15.0f, acceptW, 30.0f}, Action::Ours, narrowSplit ? "Ours" : "Accept Ours", primary);
        startX += acceptW + gap;
        button({startX, cy - 15.0f, navW, 30.0f}, Action::Previous, "", control, ICON_ARROW_LEFT, true);
        startX += navW + gap;
        const char* counter =
            narrowSplit ? TextFormat("%d / %d", session.getSelectedIndex() + 1, session.getTotalConflicts())
                        : TextFormat("Conflict %d of %d", session.getSelectedIndex() + 1, session.getTotalConflicts());
        label(bold_, counter, startX + counterW * 0.5f, cy, 13, text, counterW);
        startX += counterW + gap;
        button({startX, cy - 15.0f, navW, 30.0f}, Action::Next, "", control, ICON_ARROW_RIGHT, true);
        startX += navW + gap;
        button({startX, cy - 15.0f, acceptW, 30.0f}, Action::Theirs, narrowSplit ? "Theirs" : "Accept Theirs", primary);
    }

    void ViewerUi::panel(const ComparisonSession& session, const ViewerLayout& l) {
        if (!l.sidebarOpen || l.sidebar.width <= 0.0f || l.sidebar.height <= 0.0f) return;

        const bool diff = session.getMode() == "diff";
        const bool split = !session.isResolved();
        const float x = l.sidebar.x;
        const float y = l.sidebar.y;
        const float w = l.sidebar.width;
        const float h = l.sidebar.height;
        const float innerX = x + 12.0f;
        const float innerW = std::max(0.0f, w - 24.0f);

        if (l.sidebarOverlay) {
            DrawRectangle(static_cast<int>(x) - 6, static_cast<int>(y), 6, static_cast<int>(h), Fade(BLACK, 0.28f));
        }
        DrawRectangleRec(l.sidebar, chrome);
        DrawRectangle(static_cast<int>(x), static_cast<int>(y), 1, static_cast<int>(h), line);

        leftLabel(bold_, "View", innerX, y + 18.0f, 14, text, innerW - 32.0f);
        button({x + w - 34.0f, y + 5.0f, 24.0f, 24.0f}, Action::ToggleSidebar, "", control, ICON_ARROW_RIGHT, true);
        DrawRectangle(static_cast<int>(x), static_cast<int>(y + 34.0f), static_cast<int>(w), 1, line);

        float curY = y + 46.0f;
        const float maxY = y + h - 8.0f;

        if (preview_) {
            if (curY + 14.0f <= maxY) {
                leftLabel(bold_, "Preview legend", innerX, curY + 6.0f, 12, muted, innerW);
                curY += 20.0f;
            }
            if (curY + 14.0f <= maxY) {
                leftLabel(regular_, "Solid added / Dashed removed", innerX, curY + 6.0f, 12, text, innerW);
                curY += 20.0f;
            }
            if (curY + 14.0f <= maxY) {
                leftLabel(regular_, "Materials off: neutral gray", innerX, curY + 6.0f, 12, muted, innerW);
                curY += 22.0f;
            }
            if (!diff && split && curY + 38.0f <= maxY) {
                const Rectangle warn{innerX, curY, innerW, 38.0f};
                DrawRectangleRounded(warn, 0.16f, 6, surface);
                DrawRectangleRoundedLines(warn, 0.16f, 6, 1.0f, ColorAlpha(warning, 0.7f));
                leftLabel(regular_, "Save writes OBJ only; discards", innerX + 8.0f, curY + 12.0f, 11.5f, warning,
                          innerW - 16.0f);
                leftLabel(regular_, "MTL refs and face assignments.", innerX + 8.0f, curY + 27.0f, 11.5f, muted,
                          innerW - 16.0f);
                curY += 48.0f;
            }
        } else if (curY + 16.0f <= maxY) {
            leftLabel(regular_, "No MTL library loaded.", innerX, curY + 8.0f, 12, muted, innerW);
            curY += 28.0f;
        }

        if (curY + 36.0f <= maxY) {
            DrawRectangle(static_cast<int>(innerX), static_cast<int>(curY), static_cast<int>(innerW), 1, line);
            curY += 12.0f;
            leftLabel(bold_, "Shortcuts", innerX, curY + 6.0f, 12, muted, innerW);
            curY += 22.0f;
            auto shortcut = [&](const char* key, const char* desc) {
                if (curY + 14.0f > maxY) return;
                leftLabel(bold_, key, innerX, curY + 6.0f, 12, accent, 52.0f);
                leftLabel(regular_, desc, innerX + 54.0f, curY + 6.0f, 12, muted, innerW - 54.0f);
                curY += 18.0f;
            };
            shortcut("F", "Fit model");
            shortcut("Tab", "Hide / show panel");
            if (preview_) {
                shortcut("M", "Materials on / off");
                shortcut("T", "Tints on / off");
            }
            if (split) shortcut("[ / ]", "Prev / next conflict");
            shortcut("Esc", diff ? "Exit" : "Leave / cancel");
        }
    }

    void ViewerUi::confirmation(bool resolved, Dialog dialog) {
        const float sw = static_cast<float>(GetScreenWidth());
        const float sh = static_cast<float>(GetScreenHeight());
        const float x = sw * 0.5f;
        const float y = sh * 0.5f;
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, 0.6f));
        const float cardW = std::min(460.0f, sw - 32.0f);
        const Rectangle card{x - cardW * 0.5f, y - 90.0f, cardW, 180.0f};
        DrawRectangleRounded(card, 0.12f, 8, chrome);
        DrawRectangleRoundedLines(card, 0.12f, 8, 1.0f, dialog == Dialog::GeometrySave ? warning : line);

        if (dialog == Dialog::GeometrySave) {
            label(bold_, "Overwrite OBJ?", x, y - 54.0f, 22, text, cardW - 40.0f);
            label(regular_, "Saving will discard authored material references", x, y - 22.0f, 16, muted, cardW - 40.0f);
            label(regular_, "and face assignments.", x, y, 16, muted, cardW - 40.0f);
            button({x - 140.0f, y + 26.0f, 126.0f, 38.0f}, Action::KeepEditing, "Keep Editing", control, 0, true);
            button({x + 14.0f, y + 26.0f, 126.0f, 38.0f}, Action::Save, "Overwrite", primary);
            return;
        }
        label(bold_, "Leave merge?", x, y - 54.0f, 22, text, cardW - 40.0f);
        label(regular_,
              resolved ? "Save the merged model before leaving?" : "Unresolved conflicts remain. Discard this merge?",
              x, y - 14.0f, 16, muted, cardW - 40.0f);
        if (resolved) button({x + 74.0f, y + 26.0f, 124.0f, 38.0f}, Action::Save, "Save", primary);
        button({x + (resolved ? -62.0f : 12.0f), y + 26.0f, 124.0f, 38.0f}, Action::Discard, "Discard", danger);
        button({x - (resolved ? 198.0f : 136.0f), y + 26.0f, 124.0f, 38.0f}, Action::KeepEditing, "Keep Editing",
               resolved ? control : primary, 0, resolved);
    }

    ViewerUi::Action ViewerUi::draw(const ComparisonSession& session, const ViewerLayout& l, Dialog dialog) {
        const bool wasHovering = hovered_ != Action::None;
        const bool wasModal = modal_;
        hovered_ = Action::None;
        modal_ = dialog != Dialog::None;
        if (modal_ != wasModal) pressed_ = Action::None;

        toolbar(session, l);
        panel(session, l);
        header(session, l);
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
