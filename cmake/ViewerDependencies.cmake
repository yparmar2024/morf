include(FetchContent)
FetchContent_Declare(
    raylib
    GIT_REPOSITORY  https://github.com/raysan5/raylib.git
    GIT_TAG         5.0
    GIT_SHALLOW     TRUE
)
FetchContent_Declare(
    libtess2
    GIT_REPOSITORY https://github.com/memononen/libtess2.git
    GIT_TAG        v1.0.2
    GIT_SHALLOW    TRUE
)
# Dear ImGui (MIT license) pinned to v1.90.9 for ImTextureID compatibility with rlImGui below.
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.90.9
    GIT_SHALLOW    TRUE
)
# rlImGui (zlib license) pinned to a Raylib 5.0 / ImGui 1.90.x compatible commit.
FetchContent_Declare(
    rlimgui
    GIT_REPOSITORY https://github.com/raylib-extras/rlImGui.git
    GIT_TAG        d765c1ef3d37cf939f88aaa272a59a2713d654c9
)
FetchContent_MakeAvailable(raylib libtess2 imgui rlimgui)

# The pinned libtess2 release has no CMake target.
add_library(libtess2 STATIC
    "${libtess2_SOURCE_DIR}/Source/bucketalloc.c"
    "${libtess2_SOURCE_DIR}/Source/dict.c"
    "${libtess2_SOURCE_DIR}/Source/geom.c"
    "${libtess2_SOURCE_DIR}/Source/mesh.c"
    "${libtess2_SOURCE_DIR}/Source/priorityq.c"
    "${libtess2_SOURCE_DIR}/Source/sweep.c"
    "${libtess2_SOURCE_DIR}/Source/tess.c"
)
target_include_directories(libtess2 PUBLIC "${libtess2_SOURCE_DIR}/Include")

# Build Dear ImGui + rlImGui without Font Awesome (NO_FONT_AWESOME) to avoid bundling
# third-party icon font data; Morf draws lightweight vector icons with ImDrawList.
add_library(morfImGui STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${rlimgui_SOURCE_DIR}/rlImGui.cpp"
)
target_include_directories(morfImGui SYSTEM PUBLIC
    "${imgui_SOURCE_DIR}"
    "${rlimgui_SOURCE_DIR}"
)
target_compile_definitions(morfImGui PUBLIC NO_FONT_AWESOME)
target_compile_features(morfImGui PRIVATE cxx_std_17)
target_link_libraries(morfImGui PUBLIC raylib)
