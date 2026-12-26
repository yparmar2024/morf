#include "morf/formats/obj/mtl_preview.hpp"
#include "test_support.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <stdexcept>
#include <string>

using namespace Morf;
using namespace Morf::Test;

TEST_CASE("MTL reads material names and RGB Kd colors", "[mtl]") {
    const auto library = readMaterialLibrary(std::filesystem::path(MORF_FIXTURES_DIR) / "materials.mtl");
    REQUIRE(library.warnings.empty());
    REQUIRE(library.colors.size() == 2);
    REQUIRE(library.colors.at("red").r == Catch::Approx(1.0f));
    REQUIRE(library.colors.at("red").g == Catch::Approx(0.0f));
    REQUIRE(library.colors.at("red").b == Catch::Approx(0.0f));
    REQUIRE(library.colors.at("blue").r == Catch::Approx(0.0f));
    REQUIRE(library.colors.at("blue").g == Catch::Approx(0.0f));
    REQUIRE(library.colors.at("blue").b == Catch::Approx(1.0f));
}

TEST_CASE("MTL handles CRLF, comments, extra keywords, and unterminated lines", "[mtl]") {
    Workspace work;
    const auto file = work.write("preview.mtl", "# header\r\n"
                                                "  newmtl  shiny metal  # inline comment\r\n"
                                                "Ka 0.1 0.1 0.1\r\n"
                                                "illum 2\r\n"
                                                "Kd 0.25 0.5 0.75 # diffuse\r\n"
                                                "map_Kd texture.png\r\n"
                                                "newmtl bare\r\n"
                                                "Ns 10\r\n"
                                                "newmtl last\r\n"
                                                "Kd 0 1 0.2");
    const auto library = readMaterialLibrary(file);
    REQUIRE(library.warnings.empty());
    REQUIRE(library.colors.size() == 2);
    REQUIRE(library.colors.count("bare") == 0);
    REQUIRE(library.colors.at("shiny metal").r == Catch::Approx(0.25f));
    REQUIRE(library.colors.at("shiny metal").g == Catch::Approx(0.5f));
    REQUIRE(library.colors.at("shiny metal").b == Catch::Approx(0.75f));
    REQUIRE(library.diffuseMaps.size() == 1);
    REQUIRE(library.diffuseMaps.at("shiny metal") == (file.parent_path() / "texture.png").lexically_normal());
    REQUIRE(library.colors.at("last").g == Catch::Approx(1.0f));
    REQUIRE(library.colors.at("last").b == Catch::Approx(0.2f));
}

TEST_CASE("MTL resolves relative and quoted map_Kd paths and validates warnings", "[mtl]") {
    Workspace work;
    std::filesystem::create_directories(work.path("sub/dir"));
    const auto absTex = (work.path("abs.png")).lexically_normal();
    const auto file = work.write("sub/dir/tex.mtl", "map_Kd orphan.png\n"
                                                    "newmtl rel\n"
                                                    "map_Kd ../textures/albedo.png\n"
                                                    "map_Kd duplicate.png\n"
                                                    "newmtl quoted\n"
                                                    "map_Kd \"my diffuse.png\"\n"
                                                    "newmtl absolute\n"
                                                    "map_Kd " +
                                                        absTex.string() +
                                                        "\n"
                                                        "newmtl empty_map\n"
                                                        "map_Kd   \n");
    const auto library = readMaterialLibrary(file);
    REQUIRE(library.diffuseMaps.size() == 3);
    REQUIRE(library.diffuseMaps.at("rel") == (file.parent_path() / "../textures/albedo.png"));
    REQUIRE(library.diffuseMaps.at("quoted") == (file.parent_path() / "my diffuse.png"));
    REQUIRE(library.diffuseMaps.at("absolute") == absTex);
    REQUIRE(library.warnings.size() == 3);
    REQUIRE(library.warnings[0].find("line 1") != std::string::npos);
    REQUIRE(library.warnings[1].find("line 4") != std::string::npos);
    REQUIRE(library.warnings[2].find("line 10") != std::string::npos);
}

TEST_CASE("MTL preserves symlink parent traversal and quoted hash characters in map_Kd", "[mtl]") {
    Workspace work;
    std::filesystem::create_directories(work.path("assets/nested"));
    std::filesystem::create_directories(work.path("declaring"));
    const auto realAlbedo = work.write("assets/albedo.png", "real");
    const auto hashTex = work.write("declaring/paint#1.png", "hash");
    // Decoy file that lexically_normal() would mistakenly select instead of resolving the symlink first.
    (void)work.write("declaring/albedo.png", "decoy");
    std::filesystem::create_directory_symlink("../assets/nested", work.path("declaring/link"));

    const auto mtlFile = work.write("declaring/scene.mtl", "newmtl symlink_parent\n"
                                                           "map_Kd link/../albedo.png\n"
                                                           "newmtl hash_quoted\n"
                                                           "map_Kd \"paint#1.png\" # trailing comment\n");
    const auto library = readMaterialLibrary(mtlFile);
    REQUIRE(library.warnings.empty());
    REQUIRE(library.diffuseMaps.size() == 2);

    const auto resolvedSymlink = library.diffuseMaps.at("symlink_parent");
    REQUIRE(std::filesystem::is_regular_file(resolvedSymlink));
    REQUIRE(std::filesystem::equivalent(resolvedSymlink, realAlbedo));

    const auto resolvedHash = library.diffuseMaps.at("hash_quoted");
    REQUIRE(resolvedHash == (mtlFile.parent_path() / "paint#1.png"));
    REQUIRE(std::filesystem::is_regular_file(resolvedHash));
    REQUIRE(std::filesystem::equivalent(resolvedHash, hashTex));
}

TEST_CASE("MTL reports duplicate material and Kd definitions with file and line", "[mtl]") {
    Workspace work;
    const auto file = work.write("dupes.mtl", "newmtl red\n"
                                              "Kd 1 0 0\n"
                                              "Kd 0 1 0\n"
                                              "newmtl red\n"
                                              "Kd 0 0 1\n"
                                              "newmtl blue\n"
                                              "Kd 0 0 1\n");
    const auto library = readMaterialLibrary(file);
    REQUIRE(library.colors.size() == 2);
    REQUIRE(library.colors.at("red").r == Catch::Approx(1.0f));
    REQUIRE(library.colors.at("red").g == Catch::Approx(0.0f));
    REQUIRE(library.colors.at("red").b == Catch::Approx(0.0f));
    REQUIRE(library.colors.at("blue").b == Catch::Approx(1.0f));
    REQUIRE(library.warnings.size() == 2);
    REQUIRE(library.warnings[0].find(file.string()) != std::string::npos);
    REQUIRE(library.warnings[0].find("line 3") != std::string::npos);
    REQUIRE(library.warnings[1].find(file.string()) != std::string::npos);
    REQUIRE(library.warnings[1].find("line 4") != std::string::npos);
}

TEST_CASE("MTL reports malformed Kd colors with file and line", "[mtl]") {
    Workspace work;
    for (const auto& kd : {"Kd 1 0", "Kd 1 x 0", "Kd 1 0 0 1", "Kd -0.1 0 0", "Kd 1.1 0 0", "Kd 1e999 0 0",
                           "Kd nan 0 0", "Kd spectral file.rfl"}) {
        CAPTURE(kd);
        const auto file = work.write("bad.mtl", std::string("newmtl mat\n") + kd + "\n");
        const auto library = readMaterialLibrary(file);
        REQUIRE(library.colors.empty());
        REQUIRE(library.warnings.size() == 1);
        REQUIRE(library.warnings[0].find(file.string()) != std::string::npos);
        REQUIRE(library.warnings[0].find("line 2") != std::string::npos);
    }
}

TEST_CASE("MTL handles empty files and warns on missing name or Kd before newmtl", "[mtl]") {
    Workspace work;
    const auto empty = readMaterialLibrary(work.write("empty.mtl", ""));
    REQUIRE(empty.colors.empty());
    REQUIRE(empty.warnings.empty());

    const auto file = work.write("order.mtl", "Kd 1 0 0\n"
                                              "newmtl\n"
                                              "Kd 0 1 0\n");
    const auto library = readMaterialLibrary(file);
    REQUIRE(library.colors.empty());
    REQUIRE(library.warnings.size() == 2);
    REQUIRE(library.warnings[0].find("line 1") != std::string::npos);
    REQUIRE(library.warnings[1].find("line 2") != std::string::npos);
}

TEST_CASE("MTL throws runtime_error for unreadable explicit paths", "[mtl]") {
    Workspace work;
    for (const auto& path : {work.path("missing.mtl"), work.path("missing.mtl").parent_path()}) {
        CAPTURE(path.string());
        try {
            (void)readMaterialLibrary(path);
            FAIL("Unreadable explicit MTL path was accepted");
        } catch (const std::runtime_error&) {
        }
    }
}
