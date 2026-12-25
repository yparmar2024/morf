#include "imgui.h"
#include "morf/compare/mesh_diff.hpp"
#include "morf/formats/obj/obj_io.hpp"
#include "morf/merge/comparison_session.hpp"
#include "test_support.hpp"
#include "viewer_ui.hpp"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <string>

using namespace Morf;
using namespace Morf::Test;

namespace {
    struct Point {
            float x;
            float y;
    };

    struct SessionFixture {
            Workspace workspace;
            PolygonMesh base;
            PolygonMesh ours;
            PolygonMesh theirs;
            Delta left;
            Delta right;
            ComparisonSession session;

            SessionFixture(const std::string& baseObj, const std::string& oursObj, const std::string& theirsObj,
                           const std::string& mode)
                : base(ObjIO::convert(ObjIO::parse(workspace.write("base.obj", baseObj).string()))),
                  ours(ObjIO::convert(ObjIO::parse(workspace.write("ours.obj", oursObj).string()))),
                  theirs(ObjIO::convert(ObjIO::parse(workspace.write("theirs.obj", theirsObj).string()))),
                  left(MeshDiff::computeDelta(base, ours)), right(MeshDiff::computeDelta(base, theirs)),
                  session({&base.getVertices(), &ours.getVertices(), &theirs.getVertices()},
                          {&left.common, &left.added, &left.removed, &right.common, &right.added, &right.removed},
                          mode) {}
            SessionFixture(const SessionFixture&) = delete;
            SessionFixture& operator=(const SessionFixture&) = delete;
    };

    const std::string kBaseObj = "v 50 0 0\n"
                                 "v 51 0 0\n"
                                 "v 50 1 0\n"
                                 "f 1 2 3\n";

    const std::string kDiffTheirsObj = "v 50 0 0\n"
                                       "v 51 0 0\n"
                                       "v 50 1 0\n"
                                       "v 0 0 0\n"
                                       "v 1 0 0\n"
                                       "v 0 1 0\n"
                                       "f 1 2 3\n"
                                       "f 4 5 6\n";

    const std::string kConflictOursObj = "v 50 0 0\n"
                                         "v 51 0 0\n"
                                         "v 50 1 0\n"
                                         "v 0 0 0\n"
                                         "v 1 0 0\n"
                                         "v 0 1 0\n"
                                         "f 1 2 3\n"
                                         "f 4 5 6\n";

    const std::string kConflictTheirsObj = "v 50 0 0\n"
                                           "v 51 0 0\n"
                                           "v 50 1 0\n"
                                           "v 0.2 0 0\n"
                                           "v 1.2 0 0\n"
                                           "v 0.2 1 0\n"
                                           "f 1 2 3\n"
                                           "f 4 5 6\n";

    const std::string kResolvedOursObj = "v 10 0 0\n"
                                         "v 11 0 0\n"
                                         "v 10 1 0\n"
                                         "f 1 2 3\n";

    void configureFrame(ImGuiIO& io, int width, int height) {
        io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
        io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
        io.DeltaTime = 1.0f / 60.0f;
    }

    ViewerUi::Action runFrame(ViewerUi& ui, const ComparisonSession& session, const ViewerLayout& layout,
                              ViewerUi::Dialog dialog, int width, int height) {
        ImGui::SetCurrentContext(ui.context());
        configureFrame(ImGui::GetIO(), width, height);
        ImGui::NewFrame();
        const auto action = ui.buildUi(session, layout, dialog);
        ImGui::EndFrame();
        return action;
    }

    ViewerUi::Action hoverAt(ViewerUi& ui, const ComparisonSession& session, const ViewerLayout& layout,
                             ViewerUi::Dialog dialog, float x, float y, int width, int height) {
        ImGui::SetCurrentContext(ui.context());
        ImGui::GetIO().AddMousePosEvent(x, y);
        return runFrame(ui, session, layout, dialog, width, height);
    }

    ViewerUi::Action clickAt(ViewerUi& ui, const ComparisonSession& session, const ViewerLayout& layout,
                             ViewerUi::Dialog dialog, float x, float y, int width, int height) {
        ImGui::SetCurrentContext(ui.context());
        ImGuiIO& io = ImGui::GetIO();

        io.AddMousePosEvent(x, y);
        (void)runFrame(ui, session, layout, dialog, width, height);

        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        const auto pressAction = runFrame(ui, session, layout, dialog, width, height);

        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        const auto releaseAction = runFrame(ui, session, layout, dialog, width, height);

        return releaseAction != ViewerUi::Action::None ? releaseAction : pressAction;
    }

    Point headerActionCenter(const ViewerLayout& layout, const ComparisonSession& session) {
        const bool diff = session.getMode() == "diff";
        const bool ready = !diff && session.isResolved();
        const float actionW = ready ? 116.0f : (diff ? 72.0f : 104.0f);
        const float actionX = layout.topBar.width - actionW - 12.0f;
        return {actionX + actionW * 0.5f, layout.topBar.height * 0.5f};
    }

    Point panelButtonCenter(const ViewerLayout& layout, const ComparisonSession& session) {
        const bool diff = session.getMode() == "diff";
        const bool ready = !diff && session.isResolved();
        const float actionW = ready ? 116.0f : (diff ? 72.0f : 104.0f);
        const float actionX = layout.topBar.width - actionW - 12.0f;
        const float panelW = layout.topBar.width < 700.0f ? 32.0f : 80.0f;
        const float panelX = actionX - panelW - 8.0f;
        return {panelX + panelW * 0.5f, layout.topBar.height * 0.5f};
    }

    Point collapseButtonCenter(const ViewerLayout& layout) {
        return {layout.sidebar.x + layout.sidebar.width - 22.0f, layout.sidebar.y + 17.0f};
    }

    struct ToolbarCenters {
            Point fit{};
            Point materials{};
            Point tints{};
            Point ours{};
            Point previous{};
            Point next{};
            Point theirs{};
    };

    ToolbarCenters toolbarCenters(const ViewerLayout& layout, bool split, bool preview) {
        ToolbarCenters c{};
        const float width = layout.bottomBar.width;
        const float cy = layout.bottomBar.y + layout.bottomBar.height * 0.5f;
        const bool narrowSplit = split && width < 820.0f;

        float leftX = 12.0f;
        const float fitW = narrowSplit ? 32.0f : 72.0f;
        c.fit = {leftX + fitW * 0.5f, cy};
        leftX += fitW + 6.0f;

        if (preview) {
            const float matW = narrowSplit ? 54.0f : 86.0f;
            c.materials = {leftX + matW * 0.5f, cy};
            leftX += matW + 6.0f;

            const float tintW = narrowSplit ? 56.0f : 68.0f;
            c.tints = {leftX + tintW * 0.5f, cy};
            leftX += tintW + 10.0f;
        }

        if (split) {
            const float gap = 6.0f;
            float acceptW = narrowSplit ? 92.0f : 114.0f;
            float navW = narrowSplit ? 28.0f : 32.0f;
            float counterW = narrowSplit ? 54.0f : 112.0f;
            float groupW = acceptW * 2.0f + navW * 2.0f + counterW + gap * 4.0f;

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

            c.ours = {startX + acceptW * 0.5f, cy};
            startX += acceptW + gap;
            c.previous = {startX + navW * 0.5f, cy};
            startX += navW + gap + counterW + gap;
            c.next = {startX + navW * 0.5f, cy};
            startX += navW + gap;
            c.theirs = {startX + acceptW * 0.5f, cy};
        }
        return c;
    }

    float modalButtonX(int displayWidth, int buttonCount, float gap, float maxBtnW, int index) {
        const float cardW = std::min(460.0f, std::max(240.0f, static_cast<float>(displayWidth) - 32.0f));
        const float innerW = cardW - 48.0f;
        const float minBtnW = buttonCount == 2 && gap > 11.0f ? 80.0f : 72.0f;
        const float btnW =
            std::min(maxBtnW, std::max(minBtnW, (innerW - gap * static_cast<float>(buttonCount - 1)) / buttonCount));
        const float totalW = btnW * static_cast<float>(buttonCount) + gap * static_cast<float>(buttonCount - 1);
        const float startX = static_cast<float>(displayWidth) * 0.5f - totalW * 0.5f;
        return startX + static_cast<float>(index) * (btnW + gap) + btnW * 0.5f;
    }

    float probeModalButtonY(ViewerUi& ui, const ComparisonSession& session, const ViewerLayout& layout,
                            ViewerUi::Dialog dialog, float x, int width, int height) {
        // Ensure the popup is open before sweeping vertically for the hand cursor on the button.
        (void)runFrame(ui, session, layout, dialog, width, height);
        const float centerY = static_cast<float>(height) * 0.5f;
        for (float y = centerY; y <= centerY + 140.0f; y += 6.0f) {
            (void)hoverAt(ui, session, layout, dialog, x, y, width, height);
            if (ImGui::GetMouseCursor() == ImGuiMouseCursor_Hand) return y;
        }
        FAIL("Could not locate modal button at x=" << x);
        return centerY;
    }
} // namespace

TEST_CASE("ViewerUi layout geometry handles diff, split, docked sidebar, overlay sidebar, and tiny widths",
          "[viewer][ui]") {
    ViewerUi ui(true, true);

    SECTION("diff vs split bar heights with sidebar closed") {
        const auto diff = ui.layout(1280, 720, false);
        REQUIRE(diff.topBar.x == 0.0f);
        REQUIRE(diff.topBar.y == 0.0f);
        REQUIRE(diff.topBar.width == 1280.0f);
        REQUIRE(diff.topBar.height == ViewerUi::topBarHeight);
        REQUIRE(diff.bottomBar.height == ViewerUi::bottomBarHeight);
        REQUIRE(diff.bottomBar.y == 720.0f - ViewerUi::bottomBarHeight);
        REQUIRE_FALSE(diff.sidebarOpen);
        REQUIRE_FALSE(diff.sidebarOverlay);
        REQUIRE(diff.sidebar.width == 0.0f);
        REQUIRE(diff.viewport.x == 0.0f);
        REQUIRE(diff.viewport.y == ViewerUi::topBarHeight);
        REQUIRE(diff.viewport.width == 1280.0f);
        REQUIRE(diff.viewport.height == 720.0f - ViewerUi::topBarHeight - ViewerUi::bottomBarHeight);

        const auto split = ui.layout(1280, 720, true);
        REQUIRE(split.topBar.height == ViewerUi::topBarHeight);
        REQUIRE(split.bottomBar.height == ViewerUi::splitBottomBarHeight);
        REQUIRE(split.bottomBar.y == 720.0f - ViewerUi::splitBottomBarHeight);
        REQUIRE(split.viewport.height == 720.0f - ViewerUi::topBarHeight - ViewerUi::splitBottomBarHeight);
    }

    SECTION("sidebar open wide is docked and shrinks viewport") {
        REQUIRE(ui.toggleSidebar());
        const auto wide = ui.layout(1280, 720, false);
        REQUIRE(wide.sidebarOpen);
        REQUIRE_FALSE(wide.sidebarOverlay);
        REQUIRE(wide.sidebar.width == ViewerUi::sidebarWidth);
        REQUIRE(wide.sidebar.x == 1280.0f - ViewerUi::sidebarWidth);
        REQUIRE(wide.viewport.width == 1280.0f - ViewerUi::sidebarWidth);
        REQUIRE(wide.viewport.height == wide.sidebar.height);

        const auto boundary = ui.layout(ViewerUi::minDockedWidth, 720, true);
        REQUIRE_FALSE(boundary.sidebarOverlay);
        REQUIRE(boundary.viewport.width == static_cast<float>(ViewerUi::minDockedWidth - ViewerUi::sidebarWidth));
    }

    SECTION("sidebar open narrow overlays full-width viewport and clamps on tiny widths") {
        REQUIRE(ui.toggleSidebar());
        const auto narrow = ui.layout(620, 320, true);
        REQUIRE(narrow.sidebarOpen);
        REQUIRE(narrow.sidebarOverlay);
        REQUIRE(narrow.sidebar.width == ViewerUi::sidebarWidth);
        REQUIRE(narrow.sidebar.x == 620.0f - ViewerUi::sidebarWidth);
        REQUIRE(narrow.viewport.width == 620.0f);
        REQUIRE(narrow.viewport.height == 320.0f - ViewerUi::topBarHeight - ViewerUi::splitBottomBarHeight);

        const auto tiny = ui.layout(200, 320, false);
        REQUIRE(tiny.sidebarOverlay);
        REQUIRE(tiny.sidebar.width == 176.0f);
        REQUIRE(tiny.sidebar.x == 24.0f);
        REQUIRE(tiny.viewport.width == 200.0f);

        const auto ultraTiny = ui.layout(16, 40, false);
        REQUIRE(ultraTiny.sidebar.width == 0.0f);
        REQUIRE(ultraTiny.viewport.height == 0.0f);
    }
}

TEST_CASE("ViewerUi cameraEnabledAt gates camera on chrome, modal, capture, and drag lock", "[viewer][ui]") {
    ViewerUi ui(true, true);
    REQUIRE(ui.toggleSidebar());
    const auto layout = ui.layout(1280, 720, false);

    REQUIRE(ui.cameraEnabledAt(layout, false, {500.0f, 300.0f}, false, false, false, false, false));
    REQUIRE_FALSE(ui.cameraEnabledAt(layout, false, {500.0f, 10.0f}, false, false, false, false, false));
    REQUIRE_FALSE(ui.cameraEnabledAt(layout, false, {500.0f, 700.0f}, false, false, false, false, false));
    REQUIRE_FALSE(ui.cameraEnabledAt(layout, false, {1200.0f, 300.0f}, false, false, false, false, false));
    REQUIRE_FALSE(ui.cameraEnabledAt(layout, true, {500.0f, 300.0f}, false, false, false, false, false));
    REQUIRE_FALSE(ui.cameraEnabledAt(layout, false, {500.0f, 300.0f}, false, false, false, false, true));

    SECTION("left press on top bar locks camera while dragging into viewport until released") {
        REQUIRE_FALSE(ui.cameraEnabledAt(layout, false, {500.0f, 10.0f}, true, false, true, false, false));
        REQUIRE_FALSE(ui.cameraEnabledAt(layout, false, {500.0f, 300.0f}, true, false, false, false, false));
        REQUIRE(ui.cameraEnabledAt(layout, false, {500.0f, 300.0f}, false, false, false, false, false));
    }

    SECTION("right press on modal locks camera until both mouse buttons are released") {
        REQUIRE_FALSE(ui.cameraEnabledAt(layout, true, {500.0f, 300.0f}, false, true, false, true, false));
        REQUIRE_FALSE(ui.cameraEnabledAt(layout, false, {500.0f, 300.0f}, true, false, false, false, false));
        REQUIRE(ui.cameraEnabledAt(layout, false, {500.0f, 300.0f}, false, false, false, false, false));
    }
}

TEST_CASE("ViewerUi headless context disables ini/log files and keyboard navigation", "[viewer][ui]") {
    ViewerUi ui(false, true);
    REQUIRE(ui.context() != nullptr);
    ImGui::SetCurrentContext(ui.context());
    const ImGuiIO& io = ImGui::GetIO();
    REQUIRE(io.IniFilename == nullptr);
    REQUIRE(io.LogFilename == nullptr);
    REQUIRE((io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard) == 0);
    REQUIRE_FALSE(ui.showMaterials());
    REQUIRE_FALSE(ui.toggleMaterials());
    REQUIRE_FALSE(ui.showMaterials());
}

TEST_CASE("ViewerUi preview diff buttons trigger actions and sidebar toggles open/closed", "[viewer][ui]") {
    SessionFixture fixture(kBaseObj, kBaseObj, kDiffTheirsObj, "diff");
    ViewerUi ui(true, true);
    constexpr int width = 1280;
    constexpr int height = 720;

    auto layout = ui.layout(width, height, false);
    const auto panelPt = panelButtonCenter(layout, fixture.session);
    REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, panelPt.x, panelPt.y, width, height) ==
            ViewerUi::Action::ToggleSidebar);
    REQUIRE(ui.toggleSidebar());

    layout = ui.layout(width, height, false);
    REQUIRE(layout.sidebarOpen);
    const auto collapsePt = collapseButtonCenter(layout);
    REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, collapsePt.x, collapsePt.y, width, height) ==
            ViewerUi::Action::ToggleSidebar);
    REQUIRE_FALSE(ui.toggleSidebar());

    layout = ui.layout(width, height, false);
    const auto bar = toolbarCenters(layout, false, true);
    REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, bar.materials.x, bar.materials.y, width,
                    height) == ViewerUi::Action::ToggleMaterials);
    REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, bar.tints.x, bar.tints.y, width, height) ==
            ViewerUi::Action::ToggleTints);
    REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, bar.fit.x, bar.fit.y, width, height) ==
            ViewerUi::Action::Fit);

    const auto exitPt = headerActionCenter(layout, fixture.session);
    REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, exitPt.x, exitPt.y, width, height) ==
            ViewerUi::Action::Exit);
}

TEST_CASE("ViewerUi preview split merge controls work wide and narrow without capturing viewport mouse",
          "[viewer][ui]") {
    SessionFixture fixture(kBaseObj, kConflictOursObj, kConflictTheirsObj, "merge");
    REQUIRE_FALSE(fixture.session.isResolved());
    REQUIRE(fixture.session.getTotalConflicts() == 2);

    SECTION("wide 1280x720") {
        ViewerUi ui(true, true);
        constexpr int width = 1280;
        constexpr int height = 720;
        const auto layout = ui.layout(width, height, true);
        const auto bar = toolbarCenters(layout, true, true);

        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, bar.ours.x, bar.ours.y, width, height) ==
                ViewerUi::Action::Ours);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, bar.previous.x, bar.previous.y, width,
                        height) == ViewerUi::Action::Previous);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, bar.next.x, bar.next.y, width, height) ==
                ViewerUi::Action::Next);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, bar.theirs.x, bar.theirs.y, width,
                        height) == ViewerUi::Action::Theirs);

        // Open viewport, split seam, and non-interactive Ours/Theirs badges must not capture the mouse.
        const Point viewportPts[] = {{300.0f, 300.0f}, {640.0f, 300.0f}, {50.0f, 71.0f}, {690.0f, 71.0f}};
        for (const auto& pt : viewportPts) {
            (void)hoverAt(ui, fixture.session, layout, ViewerUi::Dialog::None, pt.x, pt.y, width, height);
            REQUIRE_FALSE(ImGui::GetIO().WantCaptureMouse);
        }
    }

    SECTION("narrow 620x420 with overlay sidebar open") {
        ViewerUi ui(true, true);
        constexpr int width = 620;
        constexpr int height = 420;
        REQUIRE(ui.toggleSidebar());
        const auto layout = ui.layout(width, height, true);
        REQUIRE(layout.sidebarOverlay);
        const auto bar = toolbarCenters(layout, true, true);

        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, bar.ours.x, bar.ours.y, width, height) ==
                ViewerUi::Action::Ours);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, bar.previous.x, bar.previous.y, width,
                        height) == ViewerUi::Action::Previous);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, bar.next.x, bar.next.y, width, height) ==
                ViewerUi::Action::Next);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::None, bar.theirs.x, bar.theirs.y, width,
                        height) == ViewerUi::Action::Theirs);

        const Point openPts[] = {{180.0f, 200.0f}, {310.0f, 200.0f}, {50.0f, 71.0f}};
        for (const auto& pt : openPts) {
            (void)hoverAt(ui, fixture.session, layout, ViewerUi::Dialog::None, pt.x, pt.y, width, height);
            REQUIRE_FALSE(ImGui::GetIO().WantCaptureMouse);
        }

        (void)hoverAt(ui, fixture.session, layout, ViewerUi::Dialog::None, 450.0f, 200.0f, width, height);
        REQUIRE(ImGui::GetIO().WantCaptureMouse);
    }
}

TEST_CASE("ViewerUi modal dialogs block background chrome and close cleanly", "[viewer][ui]") {
    constexpr int width = 1280;
    constexpr int height = 720;

    SECTION("unresolved leave modal returns KeepEditing/Discard and blocks background clicks") {
        SessionFixture fixture(kBaseObj, kConflictOursObj, kConflictTheirsObj, "merge");
        ViewerUi ui(true, true);
        const auto layout = ui.layout(width, height, true);

        const float keepX = modalButtonX(width, 2, 10.0f, 124.0f, 0);
        const float discardX = modalButtonX(width, 2, 10.0f, 124.0f, 1);
        const float btnY =
            probeModalButtonY(ui, fixture.session, layout, ViewerUi::Dialog::Leave, keepX, width, height);

        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::Leave, keepX, btnY, width, height) ==
                ViewerUi::Action::KeepEditing);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::Leave, discardX, btnY, width, height) ==
                ViewerUi::Action::Discard);

        const auto leavePt = headerActionCenter(layout, fixture.session);
        const auto bar = toolbarCenters(layout, true, true);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::Leave, leavePt.x, leavePt.y, width, height) ==
                ViewerUi::Action::None);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::Leave, bar.fit.x, bar.fit.y, width, height) ==
                ViewerUi::Action::None);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::Leave, bar.ours.x, bar.ours.y, width, height) ==
                ViewerUi::Action::None);

        (void)hoverAt(ui, fixture.session, layout, ViewerUi::Dialog::None, 300.0f, 300.0f, width, height);
        REQUIRE_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
        // ImGui recomputes WantCaptureMouse on the NewFrame following CloseCurrentPopup().
        (void)hoverAt(ui, fixture.session, layout, ViewerUi::Dialog::None, 300.0f, 300.0f, width, height);
        REQUIRE_FALSE(ImGui::GetIO().WantCaptureMouse);
    }

    SECTION("resolved leave modal saves and transitions cleanly through GeometrySave overwrite modal") {
        SessionFixture fixture(kBaseObj, kResolvedOursObj, kBaseObj, "merge");
        REQUIRE(fixture.session.isResolved());
        ViewerUi ui(true, true);
        const auto layout = ui.layout(width, height, false);

        const float saveX = modalButtonX(width, 3, 10.0f, 124.0f, 2);
        const float leaveBtnY =
            probeModalButtonY(ui, fixture.session, layout, ViewerUi::Dialog::Leave, saveX, width, height);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::Leave, saveX, leaveBtnY, width, height) ==
                ViewerUi::Action::Save);

        const float keepX = modalButtonX(width, 2, 12.0f, 128.0f, 0);
        const float overwriteX = modalButtonX(width, 2, 12.0f, 128.0f, 1);
        const float saveBtnY =
            probeModalButtonY(ui, fixture.session, layout, ViewerUi::Dialog::GeometrySave, overwriteX, width, height);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::GeometrySave, overwriteX, saveBtnY, width,
                        height) == ViewerUi::Action::Save);
        REQUIRE(clickAt(ui, fixture.session, layout, ViewerUi::Dialog::GeometrySave, keepX, saveBtnY, width, height) ==
                ViewerUi::Action::KeepEditing);

        (void)hoverAt(ui, fixture.session, layout, ViewerUi::Dialog::None, 300.0f, 300.0f, width, height);
        REQUIRE_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
        // ImGui recomputes WantCaptureMouse on the NewFrame following CloseCurrentPopup().
        (void)hoverAt(ui, fixture.session, layout, ViewerUi::Dialog::None, 300.0f, 300.0f, width, height);
        REQUIRE_FALSE(ImGui::GetIO().WantCaptureMouse);
    }
}

TEST_CASE("ViewerUi dragging from viewport onto a button does not activate it", "[viewer][ui]") {
    SessionFixture fixture(kBaseObj, kBaseObj, kDiffTheirsObj, "diff");
    ViewerUi ui(true, true);
    constexpr int width = 1280;
    constexpr int height = 720;
    const auto layout = ui.layout(width, height, false);
    const auto exitPt = headerActionCenter(layout, fixture.session);

    ImGui::SetCurrentContext(ui.context());
    ImGuiIO& io = ImGui::GetIO();

    REQUIRE(hoverAt(ui, fixture.session, layout, ViewerUi::Dialog::None, 300.0f, 300.0f, width, height) ==
            ViewerUi::Action::None);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    REQUIRE(runFrame(ui, fixture.session, layout, ViewerUi::Dialog::None, width, height) == ViewerUi::Action::None);

    io.AddMousePosEvent(exitPt.x, exitPt.y);
    REQUIRE(runFrame(ui, fixture.session, layout, ViewerUi::Dialog::None, width, height) == ViewerUi::Action::None);

    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    REQUIRE(runFrame(ui, fixture.session, layout, ViewerUi::Dialog::None, width, height) == ViewerUi::Action::None);
}

TEST_CASE("ViewerUi moving off chrome and pressing viewport in same poll does not latch draggingUi", "[viewer][ui]") {
    SessionFixture fixture(kBaseObj, kBaseObj, kDiffTheirsObj, "diff");
    ViewerUi ui(true, true);
    constexpr int width = 1280;
    constexpr int height = 720;
    const auto layout = ui.layout(width, height, false);

    ImGui::SetCurrentContext(ui.context());
    // Frame N: hover over top bar so ImGui's prior-frame WantCaptureMouse becomes true.
    (void)hoverAt(ui, fixture.session, layout, ViewerUi::Dialog::None, 100.0f, 20.0f, width, height);
    (void)hoverAt(ui, fixture.session, layout, ViewerUi::Dialog::None, 100.0f, 20.0f, width, height);
    REQUIRE(ImGui::GetIO().WantCaptureMouse);

    // Frame N+1 (before NewFrame): pointer moves off chrome into viewport and presses in the same poll.
    // Current-frame hit testing (as used by ViewerUi::cameraEnabled) must allow camera drag without latching.
    REQUIRE(ui.cameraEnabledAt(layout, false, {100.0f, 200.0f}, true, false, true, false, false));
    REQUIRE(ui.cameraEnabledAt(layout, false, {140.0f, 240.0f}, true, false, false, false, false));
    REQUIRE(ui.cameraEnabledAt(layout, false, {180.0f, 260.0f}, false, false, false, false, false));

    // Same invariant with right-drag orbit starting off the sidebar.
    ui.toggleSidebar();
    const auto dockedLayout = ui.layout(width, height, false);
    (void)hoverAt(ui, fixture.session, dockedLayout, ViewerUi::Dialog::None, dockedLayout.sidebar.x + 20.0f, 120.0f,
                  width, height);
    (void)hoverAt(ui, fixture.session, dockedLayout, ViewerUi::Dialog::None, dockedLayout.sidebar.x + 20.0f, 120.0f,
                  width, height);
    REQUIRE(ImGui::GetIO().WantCaptureMouse);
    REQUIRE(ui.cameraEnabledAt(dockedLayout, false, {200.0f, 200.0f}, false, true, false, true, false));
    REQUIRE(ui.cameraEnabledAt(dockedLayout, false, {260.0f, 240.0f}, false, true, false, false, false));

    // Modal safety: confirming == true blocks and latches draggingUi until buttons are released.
    REQUIRE_FALSE(ui.cameraEnabledAt(dockedLayout, true, {200.0f, 200.0f}, true, false, true, false, false));
    REQUIRE_FALSE(ui.cameraEnabledAt(dockedLayout, false, {240.0f, 220.0f}, true, false, false, false, false));
    REQUIRE(ui.cameraEnabledAt(dockedLayout, false, {240.0f, 220.0f}, false, false, false, false, false));
}

TEST_CASE("ViewerUi font atlas reload clears pointers and stays valid without system fonts", "[viewer][ui]") {
    SessionFixture fixture(kBaseObj, kConflictOursObj, kConflictTheirsObj, "merge");
    ViewerUi ui(true, true);
    REQUIRE(ui.hasValidFonts());

    constexpr int width = 1280;
    constexpr int height = 720;
    ui.toggleSidebar();
    const auto layout = ui.layout(width, height, true);

    // Simulate DPI change when system fonts are unavailable (nullptr).
    ui.loadFontsWithPaths(2.0f, nullptr, nullptr);
    REQUIRE(ui.hasValidFonts());
    REQUIRE(runFrame(ui, fixture.session, layout, ViewerUi::Dialog::None, width, height) == ViewerUi::Action::None);
    REQUIRE(runFrame(ui, fixture.session, layout, ViewerUi::Dialog::Leave, width, height) == ViewerUi::Action::None);

    // Simulate another DPI change with nonexistent file paths.
    ui.loadFontsWithPaths(1.5f, "/nonexistent/morf_regular.ttf", "/nonexistent/morf_bold.ttf");
    REQUIRE(ui.hasValidFonts());
    REQUIRE(runFrame(ui, fixture.session, layout, ViewerUi::Dialog::GeometrySave, width, height) ==
            ViewerUi::Action::None);
}
