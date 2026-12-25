#include "imgui.h"
#include "imgui_impl_raylib.h"
#include "rlImGui.h"
#include "rlgl.h"
#include "viewer_ui.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace Morf {
    namespace {
        // Distinct Morf palette: cool graphite-slate chrome with cobalt-cyan accents.
        constexpr Color kChrome{22, 27, 36, 255};
        constexpr Color kSurface{34, 41, 54, 255};
        constexpr Color kControl{46, 56, 73, 255};
        constexpr Color kLine{58, 70, 89, 255};
        constexpr Color kPrimary{48, 108, 224, 255};
        constexpr Color kDanger{176, 52, 66, 255};
        constexpr Color kText{241, 245, 252, 255};
        constexpr Color kAccent{116, 186, 255, 255};
        constexpr Color kMuted{168, 180, 199, 255};
        constexpr Color kAdded{81, 223, 155, 255};
        constexpr Color kRemoved{255, 120, 131, 255};
        constexpr Color kWarning{235, 172, 72, 255};
        constexpr Color kToggleOn{32, 66, 118, 255};

        ImVec4 toVec4(Color c, float alphaScale = 1.0f) {
            return ImVec4(static_cast<float>(c.r) / 255.0f, static_cast<float>(c.g) / 255.0f,
                          static_cast<float>(c.b) / 255.0f, (static_cast<float>(c.a) / 255.0f) * alphaScale);
        }

        ImU32 toU32(Color c, float alphaScale = 1.0f) { return ImGui::ColorConvertFloat4ToU32(toVec4(c, alphaScale)); }

        Color brightness(Color c, float factor) {
            auto adjust = [factor](unsigned char channel) -> unsigned char {
                float v = static_cast<float>(channel);
                if (factor < 0.0f)
                    v *= (1.0f + factor);
                else
                    v = v + (255.0f - v) * factor;
                return static_cast<unsigned char>(std::clamp(std::lround(v), 0L, 255L));
            };
            return Color{adjust(c.r), adjust(c.g), adjust(c.b), c.a};
        }

        // Use a local typeface when available. Dear ImGui's embedded default keeps the viewer portable.
        const char* systemFontPath(bool bold) {
#if defined(__APPLE__)
            const char* path = bold ? "/System/Library/Fonts/Supplemental/Arial Bold.ttf"
                                    : "/System/Library/Fonts/Supplemental/Arial.ttf";
#elif defined(_WIN32)
            const char* path = bold ? "C:/Windows/Fonts/arialbd.ttf" : "C:/Windows/Fonts/arial.ttf";
#else
            const char* path = bold ? "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
                                    : "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
#endif
            std::error_code ec;
            return std::filesystem::exists(path, ec) ? path : nullptr;
        }

        enum class IconKind { None, Cube, PanelRight, ArrowLeft, ArrowRight, ZoomAll, Info, OkTick };

        constexpr const char* kLeavePopupId = "Leave merge?##morf_leave";
        constexpr const char* kOverwritePopupId = "Overwrite OBJ?##morf_overwrite";

        constexpr ImGuiWindowFlags kChromeWindowFlags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

        void drawFittedText(ImDrawList* drawList, ImFont* font, float size, ImVec2 center, ImU32 color,
                            const char* text, float maxWidth, bool leftAligned = false) {
            if (!drawList || !text || text[0] == '\0' || maxWidth <= 0.0f) return;
            ImFont* f = font ? font : ImGui::GetFont();
            const ImVec2 raw = f->CalcTextSizeA(size, 10000.0f, 0.0f, text);
            const float scale = raw.x > maxWidth && raw.x > 0.0f ? maxWidth / raw.x : 1.0f;
            const float actualSize = size * scale;
            const float w = raw.x * scale;
            const float h = raw.y * scale;
            const float x = leftAligned ? std::round(center.x) : std::round(center.x - w * 0.5f);
            const float y = std::round(center.y - h * 0.5f);
            drawList->AddText(f, actualSize, ImVec2(x, y), color, text);
        }

        void drawIcon(ImDrawList* drawList, IconKind kind, ImVec2 center, float size, ImU32 color) {
            if (!drawList || kind == IconKind::None) return;
            const float r = size * 0.5f;
            const float t = std::max(1.2f, size * 0.11f);
            switch (kind) {
            case IconKind::Cube: {
                const float hx = r * 0.86f;
                const float hy = r * 0.48f;
                const ImVec2 top{center.x, center.y - r};
                const ImVec2 tr{center.x + hx, center.y - hy};
                const ImVec2 br{center.x + hx, center.y + hy};
                const ImVec2 bot{center.x, center.y + r};
                const ImVec2 bl{center.x - hx, center.y + hy};
                const ImVec2 tl{center.x - hx, center.y - hy};
                const ImVec2 pts[6] = {top, tr, br, bot, bl, tl};
                drawList->AddPolyline(pts, 6, color, ImDrawFlags_Closed, t);
                drawList->AddLine(center, top, color, t * 0.85f);
                drawList->AddLine(center, br, color, t * 0.85f);
                drawList->AddLine(center, bl, color, t * 0.85f);
                break;
            }
            case IconKind::PanelRight: {
                const ImVec2 min{center.x - r, center.y - r * 0.82f};
                const ImVec2 max{center.x + r, center.y + r * 0.82f};
                drawList->AddRect(min, max, color, 2.0f, 0, t);
                const float splitX = max.x - size * 0.34f;
                drawList->AddLine(ImVec2(splitX, min.y), ImVec2(splitX, max.y), color, t);
                drawList->AddRectFilled(ImVec2(splitX + 1.0f, min.y + 1.0f), ImVec2(max.x - 1.0f, max.y - 1.0f),
                                        (color & 0x00FFFFFFu) | 0x55000000u);
                break;
            }
            case IconKind::ArrowLeft: {
                const float dx = r * 0.38f;
                const float dy = r * 0.62f;
                drawList->AddLine(ImVec2(center.x + dx, center.y - dy), ImVec2(center.x - dx, center.y), color, t);
                drawList->AddLine(ImVec2(center.x - dx, center.y), ImVec2(center.x + dx, center.y + dy), color, t);
                break;
            }
            case IconKind::ArrowRight: {
                const float dx = r * 0.38f;
                const float dy = r * 0.62f;
                drawList->AddLine(ImVec2(center.x - dx, center.y - dy), ImVec2(center.x + dx, center.y), color, t);
                drawList->AddLine(ImVec2(center.x + dx, center.y), ImVec2(center.x - dx, center.y + dy), color, t);
                break;
            }
            case IconKind::ZoomAll: {
                const float d = r * 0.82f;
                const float l = r * 0.48f;
                // Four corner brackets framing the model.
                drawList->AddLine({center.x - d, center.y - d}, {center.x - d + l, center.y - d}, color, t);
                drawList->AddLine({center.x - d, center.y - d}, {center.x - d, center.y - d + l}, color, t);
                drawList->AddLine({center.x + d, center.y - d}, {center.x + d - l, center.y - d}, color, t);
                drawList->AddLine({center.x + d, center.y - d}, {center.x + d, center.y - d + l}, color, t);
                drawList->AddLine({center.x - d, center.y + d}, {center.x - d + l, center.y + d}, color, t);
                drawList->AddLine({center.x - d, center.y + d}, {center.x - d, center.y + d - l}, color, t);
                drawList->AddLine({center.x + d, center.y + d}, {center.x + d - l, center.y + d}, color, t);
                drawList->AddLine({center.x + d, center.y + d}, {center.x + d, center.y + d - l}, color, t);
                break;
            }
            case IconKind::Info: {
                drawList->AddCircle(center, r * 0.9f, color, 16, t);
                drawList->AddCircleFilled(ImVec2(center.x, center.y - r * 0.40f), std::max(1.0f, t * 0.65f), color);
                drawList->AddLine(ImVec2(center.x, center.y - r * 0.08f), ImVec2(center.x, center.y + r * 0.48f), color,
                                  t);
                break;
            }
            case IconKind::OkTick: {
                drawList->AddCircle(center, r * 0.9f, color, 16, t);
                const ImVec2 a{center.x - r * 0.42f, center.y + r * 0.02f};
                const ImVec2 b{center.x - r * 0.12f, center.y + r * 0.36f};
                const ImVec2 c{center.x + r * 0.46f, center.y - r * 0.30f};
                drawList->AddLine(a, b, color, t);
                drawList->AddLine(b, c, color, t);
                break;
            }
            case IconKind::None:
                break;
            }
        }

        bool actionButton(const char* id, ImVec2 pos, ImVec2 size, const char* caption, Color fill, ImFont* font,
                          float fontSize, IconKind icon = IconKind::None, bool outlined = false, bool modalOpen = false,
                          float rounding = 6.0f) {
            ImGui::SetCursorScreenPos(pos);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, rounding);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, outlined ? 1.0f : 0.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, toVec4(fill));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, toVec4(modalOpen ? fill : brightness(fill, 0.14f)));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, toVec4(modalOpen ? fill : brightness(fill, -0.18f)));
            ImGui::PushStyleColor(ImGuiCol_Border, toVec4(kLine));

            const bool clicked = ImGui::Button(id, size) && !modalOpen;
            const bool hovered = !modalOpen && ImGui::IsItemHovered();
            const bool active = !modalOpen && ImGui::IsItemActive();

            ImDrawList* drawList = ImGui::GetWindowDrawList();
            if (outlined && (hovered || active)) {
                drawList->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), toU32(kAccent), rounding, 0, 1.0f);
            }
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

            const float cx = pos.x + size.x * 0.5f;
            const float cy = pos.y + size.y * 0.5f;
            const bool hasText = caption && caption[0] != '\0';
            if (icon != IconKind::None && !hasText) {
                drawIcon(drawList, icon, ImVec2(cx, cy), 13.0f, toU32(kText));
            } else if (icon != IconKind::None) {
                ImFont* f = font ? font : ImGui::GetFont();
                const float maxText = std::max(0.0f, size.x - 32.0f);
                const float tw = std::min(maxText, f->CalcTextSizeA(fontSize, 10000.0f, 0.0f, caption).x);
                const float startX = cx - (20.0f + tw) * 0.5f;
                drawIcon(drawList, icon, ImVec2(startX + 7.0f, cy), 13.0f, toU32(kText));
                drawFittedText(drawList, f, fontSize, ImVec2(startX + 20.0f, cy), toU32(kText), caption, maxText, true);
            } else if (hasText) {
                drawFittedText(drawList, font, fontSize, ImVec2(cx, cy), toU32(kText), caption, size.x - 12.0f);
            }

            ImGui::PopStyleColor(4);
            ImGui::PopStyleVar(2);
            return clicked;
        }

        bool togglePill(const char* id, ImVec2 pos, ImVec2 size, const char* caption, bool active, ImFont* font,
                        bool modalOpen) {
            const Color fill = active ? kToggleOn : kControl;
            const Color border = active ? kAccent : kLine;
            ImGui::SetCursorScreenPos(pos);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, toVec4(fill));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, toVec4(modalOpen ? fill : brightness(fill, 0.15f)));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, toVec4(modalOpen ? fill : brightness(fill, -0.15f)));
            ImGui::PushStyleColor(ImGuiCol_Border, toVec4(border));

            const bool clicked = ImGui::Button(id, size) && !modalOpen;
            const bool hovered = !modalOpen && ImGui::IsItemHovered();
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            if (hovered) {
                drawList->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), toU32(kAccent), 7.0f, 0, 1.0f);
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }

            ImFont* f = font ? font : ImGui::GetFont();
            const float cy = pos.y + size.y * 0.5f;
            const float fontSize = 13.0f;
            const float maxText = std::max(0.0f, size.x - 24.0f);
            const float tw = std::min(maxText, f->CalcTextSizeA(fontSize, 10000.0f, 0.0f, caption).x);
            const float groupW = 7.0f + 6.0f + tw;
            const float startX = pos.x + (size.x - groupW) * 0.5f;
            drawList->AddCircleFilled(ImVec2(startX + 3.5f, cy), 3.5f, toU32(active ? kAccent : kLine), 12);
            drawFittedText(drawList, f, fontSize, ImVec2(startX + 13.0f, cy), toU32(active ? kText : kMuted), caption,
                           maxText, true);

            ImGui::PopStyleColor(4);
            ImGui::PopStyleVar(2);
            return clicked;
        }

        bool modalButton(const char* label, ImVec2 size, Color fill, ImFont* font, bool outlined = false) {
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, outlined ? 1.0f : 0.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, toVec4(fill));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, toVec4(brightness(fill, 0.14f)));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, toVec4(brightness(fill, -0.18f)));
            ImGui::PushStyleColor(ImGuiCol_Border, toVec4(kLine));
            ImGui::PushStyleColor(ImGuiCol_Text, toVec4(kText));
            if (font) ImGui::PushFont(font);
            const bool clicked = ImGui::Button(label, size);
            if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (outlined && ImGui::IsItemHovered()) {
                ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), toU32(kAccent),
                                                    6.0f, 0, 1.0f);
            }
            if (font) ImGui::PopFont();
            ImGui::PopStyleColor(5);
            ImGui::PopStyleVar(2);
            return clicked;
        }

        float currentDpiScale(int screenWidth, int renderWidth) {
            if (screenWidth > 0 && renderWidth > 0) {
                return std::clamp(static_cast<float>(renderWidth) / static_cast<float>(screenWidth), 1.0f, 3.0f);
            }
            const Vector2 dpi = GetWindowScaleDPI();
            return std::clamp(std::max(dpi.x, dpi.y), 1.0f, 3.0f);
        }
    } // namespace

    ViewerUi::ViewerUi(bool preview, bool headless) : headless_(headless), preview_(preview) {
        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);

        ImGuiIO& io = ImGui::GetIO();
        // Morf is launched from Git inside user repositories; never drop imgui.ini files there.
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        // Keep Tab, Arrow, and Escape handled explicitly by Morf rather than ImGui focus navigation.
        io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;

        configureStyle();

        if (!headless_) {
            ImGui_ImplRaylib_Init();
            loadFonts(currentDpiScale(GetScreenWidth(), GetRenderWidth()));
        } else {
            loadFonts(1.0f);
        }
    }

    ViewerUi::~ViewerUi() {
        if (!context_) return;
        ImGui::SetCurrentContext(context_);
        if (!headless_) {
            ImGui_ImplRaylib_Shutdown();
        }
        ImGui::DestroyContext(context_);
        context_ = nullptr;
    }

    void ViewerUi::configureStyle() {
        ImGui::StyleColorsDark();
        ImGuiStyle& style = ImGui::GetStyle();
        style.WindowRounding = 0.0f;
        style.ChildRounding = 6.0f;
        style.FrameRounding = 6.0f;
        style.PopupRounding = 10.0f;
        style.WindowBorderSize = 0.0f;
        style.FrameBorderSize = 0.0f;
        style.PopupBorderSize = 1.0f;
        style.WindowPadding = ImVec2(0.0f, 0.0f);
        style.ItemSpacing = ImVec2(6.0f, 6.0f);
        style.ScrollbarSize = 8.0f;
        style.ScrollbarRounding = 4.0f;

        ImVec4* colors = style.Colors;
        colors[ImGuiCol_WindowBg] = toVec4(kChrome);
        colors[ImGuiCol_PopupBg] = toVec4(kChrome);
        colors[ImGuiCol_Border] = toVec4(kLine);
        colors[ImGuiCol_Text] = toVec4(kText);
        colors[ImGuiCol_TextDisabled] = toVec4(kMuted);
        colors[ImGuiCol_Button] = toVec4(kControl);
        colors[ImGuiCol_ButtonHovered] = toVec4(brightness(kControl, 0.14f));
        colors[ImGuiCol_ButtonActive] = toVec4(brightness(kControl, -0.18f));
        colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.60f);
        colors[ImGuiCol_ScrollbarBg] = toVec4(kChrome);
        colors[ImGuiCol_ScrollbarGrab] = toVec4(kLine);
        colors[ImGuiCol_ScrollbarGrabHovered] = toVec4(kMuted);
        colors[ImGuiCol_ScrollbarGrabActive] = toVec4(kAccent);
    }

    void ViewerUi::loadFontsWithPaths(float scale, const char* regularPath, const char* boldPath) {
        ImGui::SetCurrentContext(context_);
        ImGuiIO& io = ImGui::GetIO();
        const float clampedScale = std::clamp(scale, 1.0f, 3.0f);

        // Destroy the old GPU font atlas before clearing fonts when DPI scale changes.
        if (!headless_ && io.Fonts->TexID != nullptr) {
            ImGui_ImplRaylib_Shutdown();
            ImGui_ImplRaylib_Init();
        }

        // Clear all cached pointers before io.Fonts->Clear() frees the old ImFont instances.
        regular_ = nullptr;
        bold_ = nullptr;
        title_ = nullptr;
        io.FontDefault = nullptr;
        io.Fonts->Clear();

        const float baseSize = 14.0f;
        const float pixelSize = std::round(baseSize * clampedScale);
        auto usablePath = [](const char* path) -> const char* {
            if (!path || path[0] == '\0') return nullptr;
            std::error_code ec;
            return std::filesystem::exists(path, ec) ? path : nullptr;
        };
        regularPath = usablePath(regularPath);
        boldPath = usablePath(boldPath);

        if (regularPath) {
            regular_ = io.Fonts->AddFontFromFileTTF(regularPath, pixelSize);
        }
        if (!regular_) {
            ImFontConfig cfg;
            cfg.SizePixels = std::round(13.0f * clampedScale);
            cfg.OversampleH = 2;
            cfg.OversampleV = 2;
            regular_ = io.Fonts->AddFontDefault(&cfg);
        }
        if (boldPath) {
            bold_ = io.Fonts->AddFontFromFileTTF(boldPath, pixelSize);
            title_ = io.Fonts->AddFontFromFileTTF(boldPath, std::round(21.0f * clampedScale));
        }
        if (!bold_) {
            bold_ = regular_;
        }
        if (!title_) {
            title_ = bold_;
        }

        io.FontDefault = regular_;
        io.FontGlobalScale = 1.0f / clampedScale;
        fontScale_ = clampedScale;

        if (!headless_) {
            Imgui_ImplRaylib_BuildFontAtlas();
        } else {
            unsigned char* pixels = nullptr;
            int width = 0;
            int height = 0;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        }
    }

    void ViewerUi::loadFonts(float scale) {
        const float clampedScale = std::clamp(scale, 1.0f, 3.0f);
        if (fontScale_ == clampedScale && regular_ != nullptr) return;
        loadFontsWithPaths(clampedScale, systemFontPath(false), systemFontPath(true));
    }

    bool ViewerUi::hasValidFonts() const {
        if (!context_ || !regular_ || !bold_ || !title_) return false;
        ImGui::SetCurrentContext(context_);
        const ImGuiIO& io = ImGui::GetIO();
        if (!io.FontDefault) return false;
        auto inAtlas = [&io](const ImFont* target) {
            for (const ImFont* font : io.Fonts->Fonts) {
                if (font == target) return true;
            }
            return false;
        };
        return inAtlas(regular_) && inAtlas(bold_) && inAtlas(title_) && inAtlas(io.FontDefault);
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

    bool ViewerUi::cameraEnabledAt(const ViewerLayout& l, bool confirming, Vector2 mouse, bool leftDown, bool rightDown,
                                   bool leftPressed, bool rightPressed, bool wantCaptureMouse) {
        const bool onChrome = CheckCollisionPointRec(mouse, l.topBar) || CheckCollisionPointRec(mouse, l.bottomBar) ||
                              (l.sidebarOpen && CheckCollisionPointRec(mouse, l.sidebar));
        const bool onUi = confirming || onChrome || wantCaptureMouse;
        if (!leftDown && !rightDown) draggingUi_ = false;
        if (onUi && (leftPressed || rightPressed)) draggingUi_ = true;
        return !onUi && !draggingUi_;
    }

    bool ViewerUi::cameraEnabled(const ViewerLayout& l, bool confirming) {
        // Test current-frame chrome rectangles and modal state only; ImGui's WantCaptureMouse reflects the prior frame.
        return cameraEnabledAt(l, confirming, GetMousePosition(), IsMouseButtonDown(MOUSE_BUTTON_LEFT),
                               IsMouseButtonDown(MOUSE_BUTTON_RIGHT), IsMouseButtonPressed(MOUSE_BUTTON_LEFT),
                               IsMouseButtonPressed(MOUSE_BUTTON_RIGHT), false);
    }

    ViewerUi::Action ViewerUi::header(const ComparisonSession& session, const ViewerLayout& l) {
        Action result = Action::None;
        if (l.topBar.width <= 0.0f || l.topBar.height <= 0.0f) return result;

        ImGui::SetNextWindowPos(ImVec2(l.topBar.x, l.topBar.y), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(l.topBar.width, l.topBar.height), ImGuiCond_Always);
        ImGui::Begin("##morf_topbar", nullptr, kChromeWindowFlags);

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const float width = l.topBar.width;
        const float height = l.topBar.height;
        const float cy = height * 0.5f;
        const bool diff = session.getMode() == "diff";
        const bool ready = !diff && session.isResolved();

        drawList->AddLine(ImVec2(0.0f, height - 0.5f), ImVec2(width, height - 0.5f), toU32(kLine), 1.0f);
        drawIcon(drawList, IconKind::Cube, ImVec2(26.0f, cy), 22.0f, toU32(kAccent));
        drawFittedText(drawList, bold_, 20.0f, ImVec2(72.0f, cy), toU32(kText), "morf", 52.0f);
        drawList->AddLine(ImVec2(106.5f, 12.0f), ImVec2(106.5f, height - 12.0f), toU32(kLine), 1.0f);
        drawFittedText(drawList, regular_, 14.0f, ImVec2(118.0f, cy), toU32(kMuted),
                       diff ? "Model diff" : "Merge review", 102.0f, true);

        const float actionW = ready ? 116.0f : (diff ? 72.0f : 104.0f);
        const ImVec2 actionPos{width - actionW - 12.0f, cy - 15.0f};
        if (diff) {
            if (actionButton("##exit", actionPos, ImVec2(actionW, 30.0f), "Exit", kControl, bold_, 14.0f,
                             IconKind::None, true, modal_)) {
                result = Action::Exit;
            }
        } else if (ready) {
            if (actionButton("##save_exit", actionPos, ImVec2(actionW, 30.0f), "Save & Exit", kPrimary, bold_, 14.0f,
                             IconKind::None, false, modal_)) {
                result = Action::SaveAndExit;
            }
        } else {
            if (actionButton("##leave", actionPos, ImVec2(actionW, 30.0f), "Leave merge", kControl, bold_, 14.0f,
                             IconKind::None, true, modal_)) {
                result = Action::Leave;
            }
        }

        const bool compactPanel = width < 700.0f;
        const float panelW = compactPanel ? 32.0f : 80.0f;
        const ImVec2 panelPos{actionPos.x - panelW - 8.0f, cy - 15.0f};
        if (actionButton("##toggle_panel", panelPos, ImVec2(panelW, 30.0f), compactPanel ? "" : "Panel",
                         sidebarOpen_ ? kToggleOn : kControl, bold_, 14.0f, IconKind::PanelRight, true, modal_)) {
            result = Action::ToggleSidebar;
        }

        float right = panelPos.x - 14.0f;
        if (ready && right > 240.0f) {
            const Color statusColor = preview_ ? kWarning : kAdded;
            const char* status = preview_ ? "Ready (OBJ only)" : "Ready to save";
            const float maxStatus = std::max(0.0f, std::min(126.0f, right - 246.0f));
            const float tw = std::min(maxStatus, bold_->CalcTextSizeA(13.0f, 10000.0f, 0.0f, status).x);
            if (maxStatus >= 40.0f) {
                drawFittedText(drawList, bold_, 13.0f, ImVec2(right - tw * 0.5f, cy), toU32(statusColor), status,
                               maxStatus);
                drawIcon(drawList, preview_ ? IconKind::Info : IconKind::OkTick, ImVec2(right - tw - 12.0f, cy), 13.0f,
                         toU32(statusColor));
            }
        } else if (right > 260.0f) {
            // In merge mode only unresolved faces are colored, so show totals only in diff mode.
            auto legend = [&](bool positive, const char* name, std::size_t count) {
                const Color color = positive ? kAdded : kRemoved;
                char buffer[64]{};
                const bool showCount = diff && width >= 760.0f;
                if (showCount)
                    std::snprintf(buffer, sizeof(buffer), "%s %zu", name, count);
                else
                    std::snprintf(buffer, sizeof(buffer), "%s", name);
                const float maxWidth = showCount ? 112.0f : 62.0f;
                const float length = std::min(maxWidth, regular_->CalcTextSizeA(13.0f, 10000.0f, 0.0f, buffer).x);
                if (right - length - 20.0f < 224.0f) return;
                drawFittedText(drawList, regular_, 13.0f, ImVec2(right - length * 0.5f, cy), toU32(color), buffer,
                               maxWidth);
                const float markerX = std::round(right - length - 14.0f);
                drawList->AddRectFilled(ImVec2(markerX, std::round(cy - 1.0f)),
                                        ImVec2(markerX + 9.0f, std::round(cy + 1.0f)), toU32(color));
                if (positive) {
                    drawList->AddRectFilled(ImVec2(markerX + 3.5f, std::round(cy - 4.5f)),
                                            ImVec2(markerX + 5.5f, std::round(cy + 4.5f)), toU32(color));
                }
                right = markerX - 14.0f;
            };
            legend(false, "Removed", session.getTheirRemovedIndices().size());
            legend(true, "Added", session.getTheirAddedIndices().size());
        }

        ImGui::End();
        return result;
    }

    ViewerUi::Action ViewerUi::toolbar(const ComparisonSession& session, const ViewerLayout& l) {
        Action result = Action::None;
        if (l.bottomBar.width <= 0.0f || l.bottomBar.height <= 0.0f) return result;

        ImGui::SetNextWindowPos(ImVec2(l.bottomBar.x, l.bottomBar.y), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(l.bottomBar.width, l.bottomBar.height), ImGuiCond_Always);
        ImGui::Begin("##morf_bottombar", nullptr, kChromeWindowFlags);

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const float width = l.bottomBar.width;
        const float y = l.bottomBar.y;
        const float height = l.bottomBar.height;
        const float cy = y + height * 0.5f;
        const bool split = !session.isResolved();

        drawList->AddLine(ImVec2(0.0f, y + 0.5f), ImVec2(width, y + 0.5f), toU32(kLine), 1.0f);

        const bool narrowSplit = split && width < 820.0f;
        float leftX = 12.0f;
        const float fitW = narrowSplit ? 32.0f : 72.0f;
        if (actionButton("##fit", ImVec2(leftX, cy - 14.0f), ImVec2(fitW, 28.0f), narrowSplit ? "" : "Fit (F)",
                         kControl, bold_, 13.0f, narrowSplit ? IconKind::ZoomAll : IconKind::None, true, modal_)) {
            result = Action::Fit;
        }
        leftX += fitW + 6.0f;

        if (preview_) {
            const float matW = narrowSplit ? 54.0f : 86.0f;
            if (togglePill("##materials", ImVec2(leftX, cy - 14.0f), ImVec2(matW, 28.0f),
                           narrowSplit ? "Mat" : "Materials", showMaterials_, bold_, modal_)) {
                result = Action::ToggleMaterials;
            }
            leftX += matW + 6.0f;
            const float tintW = narrowSplit ? 56.0f : 68.0f;
            if (togglePill("##tints", ImVec2(leftX, cy - 14.0f), ImVec2(tintW, 28.0f), "Tints", showTints_, bold_,
                           modal_)) {
                result = Action::ToggleTints;
            }
            leftX += tintW + 10.0f;
        }

        if (!split) {
            const float avail = width - leftX - 16.0f;
            if (avail >= 240.0f) {
                drawFittedText(drawList, regular_, 13.0f, ImVec2(leftX + avail * 0.5f, cy), toU32(kMuted),
                               "Left drag pan  /  Right drag orbit  /  Scroll zoom", avail);
            }
            ImGui::End();
            return result;
        }

        const float gap = 6.0f;
        float acceptW = narrowSplit ? 92.0f : 114.0f;
        float navW = narrowSplit ? 28.0f : 32.0f;
        float counterW = narrowSplit ? 54.0f : 112.0f;
        float groupW = acceptW * 2.0f + navW * 2.0f + counterW + gap * 4.0f;

        // Keep controls non-overlapping even if a window is forced below the recommended min width.
        const float maxGroupW = std::max(0.0f, width - leftX - 12.0f);
        if (groupW > maxGroupW && maxGroupW > 0.0f) {
            const float shrink = maxGroupW / groupW;
            acceptW *= shrink;
            navW *= shrink;
            counterW *= shrink;
            groupW = acceptW * 2.0f + navW * 2.0f + counterW + gap * 4.0f;
        }

        float startX = std::max(leftX, (width - groupW) * 0.5f);
        startX = std::min(startX, width - groupW - 12.0f);

        if (actionButton("##accept_ours", ImVec2(startX, cy - 15.0f), ImVec2(acceptW, 30.0f),
                         narrowSplit ? "Ours" : "Accept Ours", kPrimary, bold_, 13.0f, IconKind::None, false, modal_)) {
            result = Action::Ours;
        }
        startX += acceptW + gap;
        if (actionButton("##prev_conflict", ImVec2(startX, cy - 15.0f), ImVec2(navW, 30.0f), "", kControl, bold_, 13.0f,
                         IconKind::ArrowLeft, true, modal_)) {
            result = Action::Previous;
        }
        startX += navW + gap;

        char counter[64]{};
        if (narrowSplit)
            std::snprintf(counter, sizeof(counter), "%d / %d", session.getSelectedIndex() + 1,
                          session.getTotalConflicts());
        else
            std::snprintf(counter, sizeof(counter), "Conflict %d of %d", session.getSelectedIndex() + 1,
                          session.getTotalConflicts());
        drawFittedText(drawList, bold_, 13.0f, ImVec2(startX + counterW * 0.5f, cy), toU32(kText), counter, counterW);
        startX += counterW + gap;

        if (actionButton("##next_conflict", ImVec2(startX, cy - 15.0f), ImVec2(navW, 30.0f), "", kControl, bold_, 13.0f,
                         IconKind::ArrowRight, true, modal_)) {
            result = Action::Next;
        }
        startX += navW + gap;
        if (actionButton("##accept_theirs", ImVec2(startX, cy - 15.0f), ImVec2(acceptW, 30.0f),
                         narrowSplit ? "Theirs" : "Accept Theirs", kPrimary, bold_, 13.0f, IconKind::None, false,
                         modal_)) {
            result = Action::Theirs;
        }

        ImGui::End();
        return result;
    }

    void ViewerUi::splitOverlay(const ComparisonSession& session, const ViewerLayout& l) {
        if (session.isResolved() || l.viewport.width <= 0.0f || l.viewport.height <= 0.0f) return;

        // Draw non-interactively on the background draw list so WantCaptureMouse stays false in the viewport.
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        const float seamX = std::round(l.viewport.x + l.viewport.width * 0.5f);
        drawList->AddRectFilled(ImVec2(seamX - 1.0f, l.viewport.y),
                                ImVec2(seamX + 1.0f, l.viewport.y + l.viewport.height), toU32(kLine));

        const bool leftActive = static_cast<std::size_t>(session.getSelectedIndex()) <
                                session.getOurAddedIndices().size() + session.getOurRemovedIndices().size();
        auto sideBadge = [&](float x, const char* name, bool active) {
            const ImVec2 min{x, l.viewport.y + 12.0f};
            const ImVec2 max{x + 82.0f, min.y + 26.0f};
            drawList->AddRectFilled(min, max, toU32(kChrome, 0.9f), 7.0f);
            drawList->AddRect(min, max, toU32(active ? kAccent : kLine), 7.0f, 0, 1.0f);
            drawList->AddCircleFilled(ImVec2(x + 14.0f, min.y + 13.0f), 4.0f, toU32(active ? kAccent : kLine), 12);
            drawFittedText(drawList, bold_, 13.0f, ImVec2(x + 25.0f, min.y + 13.0f), toU32(active ? kText : kMuted),
                           name, 48.0f, true);
        };
        sideBadge(l.viewport.x + 12.0f, "Ours", leftActive);
        if (l.viewport.width >= 220.0f) sideBadge(seamX + 12.0f, "Theirs", !leftActive);
    }

    ViewerUi::Action ViewerUi::panel(const ComparisonSession& session, const ViewerLayout& l) {
        Action result = Action::None;
        if (!l.sidebarOpen || l.sidebar.width <= 0.0f || l.sidebar.height <= 0.0f) return result;

        const bool diff = session.getMode() == "diff";
        const bool split = !session.isResolved();
        const float x = l.sidebar.x;
        const float y = l.sidebar.y;
        const float w = l.sidebar.width;
        const float h = l.sidebar.height;

        if (l.sidebarOverlay) {
            ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(x - 6.0f, y), ImVec2(x, y + h), IM_COL32(0, 0, 0, 72));
        }

        ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
        // Allow scrolling inside the panel only if the window becomes too short vertically.
        ImGui::Begin("##morf_sidebar", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                         ImGuiWindowFlags_NoFocusOnAppearing);

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const float innerX = x + 12.0f;
        const float innerW = std::max(0.0f, w - 24.0f);

        drawList->AddLine(ImVec2(x + 0.5f, y), ImVec2(x + 0.5f, y + h), toU32(kLine), 1.0f);
        drawFittedText(drawList, bold_, 14.0f, ImVec2(innerX, y + 17.0f), toU32(kText), "View", innerW - 34.0f, true);
        if (actionButton("##collapse_panel", ImVec2(x + w - 34.0f, y + 5.0f), ImVec2(24.0f, 24.0f), "", kControl, bold_,
                         13.0f, IconKind::ArrowRight, true, modal_, 5.0f)) {
            result = Action::ToggleSidebar;
        }
        drawList->AddLine(ImVec2(x, y + 34.5f), ImVec2(x + w, y + 34.5f), toU32(kLine), 1.0f);

        // Scrollable content area below the pinned "View" header.
        if (h <= 35.0f) {
            ImGui::End();
            return result;
        }
        ImGui::SetCursorScreenPos(ImVec2(x, y + 35.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
        ImGui::BeginChild("##morf_sidebar_body", ImVec2(w, std::max(0.0f, h - 35.0f)), false,
                          ImGuiWindowFlags_AlwaysUseWindowPadding);
        ImGui::PushFont(regular_);

        if (preview_) {
            ImGui::PushFont(bold_);
            ImGui::TextColored(toVec4(kMuted), "Preview legend");
            ImGui::PopFont();
            ImGui::TextColored(toVec4(kText), "Solid added / Dashed removed");
            ImGui::TextColored(toVec4(kMuted), "Materials off: neutral gray");
            if (!diff && split) {
                ImGui::Spacing();
                constexpr const char* kWarnLine1 = "Save writes OBJ only; discards";
                constexpr const char* kWarnLine2 = "MTL refs and face assignments.";
                constexpr float kPadX = 8.0f;
                constexpr float kPadY = 7.0f;
                const float cardW = std::max(40.0f, ImGui::GetContentRegionAvail().x);
                const float wrapW = std::max(20.0f, cardW - kPadX * 2.0f);
                ImFont* f = regular_ ? regular_ : ImGui::GetFont();
                const float fontSize = f->FontSize * ImGui::GetIO().FontGlobalScale;
                const float h1 = f->CalcTextSizeA(fontSize, wrapW, wrapW, kWarnLine1).y;
                const float h2 = f->CalcTextSizeA(fontSize, wrapW, wrapW, kWarnLine2).y;
                const float cardH = std::ceil(kPadY * 2.0f + h1 + ImGui::GetStyle().ItemSpacing.y + h2 + 2.0f);

                ImGui::PushStyleColor(ImGuiCol_ChildBg, toVec4(kSurface));
                ImGui::PushStyleColor(ImGuiCol_Border, toVec4(kWarning, 0.7f));
                ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(kPadX, kPadY));
                ImGui::BeginChild("##morf_obj_warning", ImVec2(cardW, cardH), ImGuiChildFlags_Border,
                                  ImGuiWindowFlags_AlwaysUseWindowPadding | ImGuiWindowFlags_NoScrollbar |
                                      ImGuiWindowFlags_NoScrollWithMouse);
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
                ImGui::TextColored(toVec4(kWarning), "%s", kWarnLine1);
                ImGui::TextColored(toVec4(kMuted), "%s", kWarnLine2);
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::PopStyleVar(3);
                ImGui::PopStyleColor(2);
            }
        } else {
            ImGui::TextColored(toVec4(kMuted), "No MTL library loaded.");
        }

        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Separator, toVec4(kLine));
        ImGui::Separator();
        ImGui::PopStyleColor();
        ImGui::Spacing();

        ImGui::PushFont(bold_);
        ImGui::TextColored(toVec4(kMuted), "Shortcuts");
        ImGui::PopFont();

        auto shortcut = [&](const char* key, const char* desc) {
            ImGui::PushFont(bold_);
            ImGui::TextColored(toVec4(kAccent), "%s", key);
            ImGui::PopFont();
            ImGui::SameLine(56.0f);
            ImGui::TextColored(toVec4(kMuted), "%s", desc);
        };
        shortcut("F", "Fit model");
        shortcut("Tab", "Hide / show panel");
        if (preview_) {
            shortcut("M", "Materials on / off");
            shortcut("T", "Tints on / off");
        }
        if (split) shortcut("[ / ]", "Prev / next conflict");
        shortcut("Esc", diff ? "Exit" : "Leave / cancel");

        ImGui::PopFont();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::End();
        return result;
    }

    ViewerUi::Action ViewerUi::confirmation(bool resolved, Dialog dialog) {
        Action result = Action::None;
        // Compute exact modal height so BeginPopupModal renders centered on the very first frame (no 1-frame lag).
        constexpr ImGuiWindowFlags kModalFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                                                 ImGuiWindowFlags_NoScrollWithMouse;

        auto popupIdFor = [](Dialog d) -> const char* {
            if (d == Dialog::GeometrySave) return kOverwritePopupId;
            if (d == Dialog::Leave) return kLeavePopupId;
            return nullptr;
        };

        if (dialog == Dialog::None) {
            if (const char* oldId = popupIdFor(activeDialog_)) {
                if (ImGui::IsPopupOpen(oldId) && ImGui::BeginPopupModal(oldId, nullptr, kModalFlags)) {
                    ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
            }
            activeDialog_ = Dialog::None;
            return result;
        }

        const char* activeId = popupIdFor(dialog);
        if (!ImGui::IsPopupOpen(activeId)) ImGui::OpenPopup(activeId);
        activeDialog_ = dialog;

        constexpr float kPadX = 24.0f;
        constexpr float kPadY = 22.0f;
        constexpr float kButtonH = 38.0f;
        constexpr float kAfterBodyGap = 16.0f;
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const float cardW = std::min(460.0f, std::max(240.0f, display.x - 32.0f));
        const float contentW = std::max(100.0f, cardW - kPadX * 2.0f);
        const char* titleText = dialog == Dialog::GeometrySave ? "Overwrite OBJ?" : "Leave merge?";
        const char* bodyText = dialog == Dialog::GeometrySave
                                   ? "Saving will discard authored material references and face assignments."
                                   : (resolved ? "Save the merged model before leaving?"
                                               : "Unresolved conflicts remain. Discard this merge?");

        ImFont* titleFont = title_ ? title_ : (bold_ ? bold_ : ImGui::GetFont());
        ImFont* bodyFont = regular_ ? regular_ : ImGui::GetFont();
        const float fontScale = ImGui::GetIO().FontGlobalScale;
        const float titleSize = titleFont->FontSize * fontScale;
        const float bodySize = bodyFont->FontSize * fontScale;
        const float titleH = titleFont->CalcTextSizeA(titleSize, contentW, contentW, titleText).y;
        const float bodyH = bodyFont->CalcTextSizeA(bodySize, contentW, contentW, bodyText).y;
        const float spacingY = ImGui::GetStyle().ItemSpacing.y;
        // Include Dummy + ItemSpacing before/after Dummy to match ImGui vertical cursor advancement.
        const float cardH = std::ceil(kPadY * 2.0f + titleH + spacingY * 2.0f + bodyH + spacingY * 2.0f +
                                      kAfterBodyGap + kButtonH + 2.0f);

        ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(cardW, cardH), ImGuiCond_Always);

        const Color borderColor = dialog == Dialog::GeometrySave ? kWarning : kLine;
        ImGui::PushStyleColor(ImGuiCol_Border, toVec4(borderColor));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, toVec4(kChrome));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(kPadX, kPadY));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);

        if (ImGui::BeginPopupModal(activeId, nullptr, kModalFlags)) {
            const float innerW = std::max(100.0f, ImGui::GetContentRegionAvail().x);
            auto centeredTitle = [&](const char* title) {
                const float tw = titleFont->CalcTextSizeA(titleSize, 10000.0f, 0.0f, title).x;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (innerW - tw) * 0.5f));
                ImGui::PushFont(titleFont);
                ImGui::TextColored(toVec4(kText), "%s", title);
                ImGui::PopFont();
            };
            auto centeredWrappedBody = [&](const char* body) {
                const ImVec2 wrapped = bodyFont->CalcTextSizeA(bodySize, innerW, innerW, body);
                const float startX = ImGui::GetCursorPosX();
                if (wrapped.x < innerW) ImGui::SetCursorPosX(startX + (innerW - wrapped.x) * 0.5f);
                ImGui::PushFont(bodyFont);
                ImGui::PushTextWrapPos(startX + innerW);
                ImGui::TextColored(toVec4(kMuted), "%s", body);
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
            };

            if (dialog == Dialog::GeometrySave) {
                centeredTitle(titleText);
                ImGui::Spacing();
                centeredWrappedBody(bodyText);
                ImGui::Dummy(ImVec2(0.0f, kAfterBodyGap));

                const float gap = 12.0f;
                const float btnW = std::min(128.0f, std::max(80.0f, (innerW - gap) * 0.5f));
                const float totalW = btnW * 2.0f + gap;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (innerW - totalW) * 0.5f));
                if (modalButton("Keep Editing", ImVec2(btnW, kButtonH), kControl, bold_, true)) {
                    result = Action::KeepEditing;
                }
                ImGui::SameLine(0.0f, gap);
                if (modalButton("Overwrite", ImVec2(btnW, kButtonH), kPrimary, bold_, false)) {
                    result = Action::Save;
                }
            } else {
                centeredTitle(titleText);
                ImGui::Spacing();
                centeredWrappedBody(bodyText);
                ImGui::Dummy(ImVec2(0.0f, kAfterBodyGap));

                const int count = resolved ? 3 : 2;
                const float gap = 10.0f;
                const float btnW = std::min(124.0f, std::max(72.0f, (innerW - gap * (count - 1)) / count));
                const float totalW = btnW * count + gap * (count - 1);
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (innerW - totalW) * 0.5f));

                if (modalButton("Keep Editing", ImVec2(btnW, kButtonH), resolved ? kControl : kPrimary, bold_,
                                resolved)) {
                    result = Action::KeepEditing;
                }
                ImGui::SameLine(0.0f, gap);
                if (modalButton("Discard", ImVec2(btnW, kButtonH), kDanger, bold_, false)) {
                    result = Action::Discard;
                }
                if (resolved) {
                    ImGui::SameLine(0.0f, gap);
                    if (modalButton("Save", ImVec2(btnW, kButtonH), kPrimary, bold_, false)) {
                        result = Action::Save;
                    }
                }
            }
            ImGui::EndPopup();
        }

        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
        return result;
    }

    ViewerUi::Action ViewerUi::buildUi(const ComparisonSession& session, const ViewerLayout& l, Dialog dialog) {
        ImGui::SetCurrentContext(context_);
        modal_ = dialog != Dialog::None;

        splitOverlay(session, l);
        const Action bottomAction = toolbar(session, l);
        const Action sideAction = panel(session, l);
        const Action topAction = header(session, l);
        const Action modalAction = confirmation(session.isResolved(), dialog);

        if (modal_) return modalAction;
        if (topAction != Action::None) return topAction;
        if (sideAction != Action::None) return sideAction;
        return bottomAction;
    }

    ViewerUi::Action ViewerUi::draw(const ComparisonSession& session, const ViewerLayout& l, Dialog dialog) {
        ImGui::SetCurrentContext(context_);
        const int screenWidth = GetScreenWidth();
        const int screenHeight = GetScreenHeight();
        const int renderWidth = GetRenderWidth();
        const int renderHeight = GetRenderHeight();

        loadFonts(currentDpiScale(screenWidth, renderWidth));

        ImGui_ImplRaylib_NewFrame();
        ImGui_ImplRaylib_ProcessEvents();

        ImGuiIO& io = ImGui::GetIO();
        // Match Raylib's logical window size and actual framebuffer scale for HiDPI scissor accuracy.
        io.DisplaySize =
            ImVec2(static_cast<float>(std::max(1, screenWidth)), static_cast<float>(std::max(1, screenHeight)));
        if (screenWidth > 0 && screenHeight > 0 && renderWidth > 0 && renderHeight > 0) {
            io.DisplayFramebufferScale = ImVec2(static_cast<float>(renderWidth) / static_cast<float>(screenWidth),
                                                static_cast<float>(renderHeight) / static_cast<float>(screenHeight));
        }
        // rlImGui at our pinned Raylib 5.0 commit does not guard against zero delta time on frame 1.
        if (io.DeltaTime <= 0.0f) io.DeltaTime = 1.0f / 60.0f;

        ImGui::NewFrame();
        const Action action = buildUi(session, l, dialog);
        ImGui::Render();
        ImGui_ImplRaylib_RenderDrawData(ImGui::GetDrawData());
        // rlImGui re-enables backface culling at the end of RenderDrawData; restore viewer's 3D state.
        rlDisableBackfaceCulling();
        return action;
    }
} // namespace Morf
