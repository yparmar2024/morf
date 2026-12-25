#include "command/load_models.hpp"
#include "morf/compare/mesh_diff.hpp"
#include "morf/formats/obj/material_preview.hpp"
#include "morf/formats/obj/obj_io.hpp"
#include "morf/merge/comparison_session.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <sstream>

using namespace Morf;

namespace {
    std::filesystem::path fixture(const char* name) { return std::filesystem::path(MORF_FIXTURES_DIR) / name; }

    PolygonMesh load(const char* name, std::vector<std::string>* materials = nullptr) {
        std::ostringstream warnings;
        return ObjIO::convert(ObjIO::parse(fixture(name).string(), warnings, materials));
    }

    std::array<float, 3> rgb(MaterialColor color) { return {color.r, color.g, color.b}; }

    void sameGeometry(const Delta& withPreview, const Delta& withoutPreview) {
        REQUIRE(withPreview.common == withoutPreview.common);
        REQUIRE(withPreview.added == withoutPreview.added);
        REQUIRE(withPreview.removed == withoutPreview.removed);
    }
} // namespace

TEST_CASE("Preview applies one explicit library and keeps assignments across OBJ boundaries", "[mtl-preview]") {
    MaterialPreview::FaceNames names;
    load("materials_boundaries.obj", &names[0]);
    load("materials_precedence.obj", &names[1]);
    load("materials_precedence.obj", &names[2]);
    REQUIRE(names[0] == std::vector<std::string>{"red", "red", "red", "blue"});
    REQUIRE(names[1] == std::vector<std::string>{"dark", "red", "green"});

    std::ostringstream warnings;
    const auto library = readMaterialLibrary(fixture("materials_precedence.mtl"));
    const MaterialPreview preview(library, names, {}, warnings);
    REQUIRE(rgb(preview.color(ModelSide::Base, 0)) == std::array{0.0f, 0.0f, 1.0f});
    REQUIRE(rgb(preview.color(ModelSide::Ours, 0)) == std::array{1.0f, 1.0f, 1.0f});
    REQUIRE(rgb(preview.color(ModelSide::Theirs, 2)) == std::array{1.0f, 0.0f, 0.0f});

    const auto palette = readMaterialLibrary(fixture("materials_dark_red_green.mtl"));
    const MaterialPreview darkRedGreen(palette, names, {}, warnings);
    REQUIRE(rgb(darkRedGreen.color(ModelSide::Ours, 0)) == std::array{0.1f, 0.1f, 0.1f});
    REQUIRE(rgb(darkRedGreen.color(ModelSide::Ours, 1)) == std::array{1.0f, 0.0f, 0.0f});
    REQUIRE(rgb(darkRedGreen.color(ModelSide::Ours, 2)) == std::array{0.0f, 1.0f, 0.0f});
}

TEST_CASE("Material-only edits keep geometry common and expose both source colors", "[mtl-preview]") {
    MaterialPreview::FaceNames names;
    const auto base = load("materials.obj", &names[0]);
    const auto target = load("materials_swapped.obj", &names[2]);
    DeltaSources sources;
    const auto delta = MeshDiff::computeDelta(base, target, &sources);
    sameGeometry(delta, MeshDiff::computeDelta(load("materials.obj"), load("materials_swapped.obj")));
    REQUIRE(delta.common.size() == 2);
    REQUIRE(delta.added.empty());
    REQUIRE(delta.removed.empty());

    std::ostringstream warnings;
    const auto library = readMaterialLibrary(fixture("materials.mtl"));
    MaterialPreview preview(library, names, {nullptr, &sources}, warnings);
    REQUIRE(rgb(preview.commonColor(ModelSide::Base, 0)) == std::array{1.0f, 0.0f, 0.0f});
    REQUIRE(rgb(preview.commonColor(ModelSide::Theirs, 0)) == std::array{0.0f, 0.0f, 1.0f});
    REQUIRE(warnings.str().empty());
}

TEST_CASE("Coincident faces keep their individual material assignments and comparison order", "[mtl-preview]") {
    MaterialPreview::FaceNames names;
    const auto base = load("materials_coincident.obj", &names[0]);
    const auto target = load("materials.obj", &names[2]);
    DeltaSources sources;
    const auto delta = MeshDiff::computeDelta(base, target, &sources);
    sameGeometry(delta, MeshDiff::computeDelta(base, target));
    REQUIRE(delta.common.size() == 2);
    REQUIRE(delta.removed.size() == 2);
    auto ordinals = sources.commonBase;
    ordinals.insert(ordinals.end(), sources.removed.begin(), sources.removed.end());
    std::sort(ordinals.begin(), ordinals.end());
    REQUIRE(ordinals == std::vector<std::size_t>{0, 1, 2, 3});

    std::ostringstream warnings;
    MaterialPreview preview(readMaterialLibrary(fixture("materials.mtl")), names, {nullptr, &sources}, warnings);
    for (std::size_t i = 0; i < sources.removed.size(); ++i) {
        const auto source = sources.removed[i];
        REQUIRE(rgb(preview.color(ModelSide::Base, source)) ==
                (names[0][source] == "red" ? std::array{1.0f, 0.0f, 0.0f} : std::array{0.0f, 0.0f, 1.0f}));
    }
}

TEST_CASE("Missing assignments and absent diffuse colors share neutral fallback", "[mtl-preview]") {
    MaterialPreview::FaceNames names;
    load("materials_missing_names.obj", &names[0]);
    load("materials_missing_names.obj", &names[2]);
    REQUIRE(names[0] == std::vector<std::string>{"", "missing"});
    std::ostringstream warnings;
    MaterialPreview preview(readMaterialLibrary(fixture("materials.mtl")), names, {}, warnings);
    REQUIRE(rgb(preview.color(ModelSide::Base, 0)) == rgb(preview.color(ModelSide::Theirs, 1)));
    const auto diagnostic = warnings.str();
    REQUIRE(diagnostic.find("'missing'") != std::string::npos);
    REQUIRE(diagnostic.find("'missing'") == diagnostic.rfind("'missing'"));

    load("materials.obj", &names[2]);
    warnings.str("");
    warnings.clear();
    MaterialPreview withoutBlue(readMaterialLibrary(fixture("materials_dark_red_green.mtl")), names, {}, warnings);
    REQUIRE(rgb(withoutBlue.color(ModelSide::Theirs, 1)) == rgb(preview.color(ModelSide::Base, 0)));
    REQUIRE(warnings.str().find("'blue'") != std::string::npos);
}

TEST_CASE("Merge preview follows source faces from both panels through a conflict decision", "[mtl-preview]") {
    MaterialPreview::FaceNames names;
    const auto base = load("materials.obj", &names[0]);
    const auto ours = load("materials_changed_face.obj", &names[1]);
    const auto swapped = load("materials_swapped.obj", &names[2]);
    PolygonMesh theirs;
    auto vertices = swapped.getVertices();
    vertices[5][1] = 3.0f;
    for (const auto& vertex : vertices) theirs.addVertex(vertex);
    for (const auto& face : swapped.getFaces()) theirs.addFace(face);

    DeltaSources leftSources, rightSources;
    const auto left = MeshDiff::computeDelta(base, ours, &leftSources);
    const auto right = MeshDiff::computeDelta(base, theirs, &rightSources);
    sameGeometry(left, MeshDiff::computeDelta(base, ours));
    sameGeometry(right, MeshDiff::computeDelta(base, theirs));
    REQUIRE(left.common.size() == 1);
    REQUIRE(leftSources.removed == std::vector<std::size_t>{1});
    REQUIRE(leftSources.added == std::vector<std::size_t>{1});

    const std::array vertexPtrs{&base.getVertices(), &ours.getVertices(), &theirs.getVertices()};
    const std::array facePtrs{&left.common, &left.added, &left.removed, &right.common, &right.added, &right.removed};
    ComparisonSession session(vertexPtrs, facePtrs, "merge", {&leftSources, &rightSources});
    ComparisonSession geometryOnly(vertexPtrs, facePtrs, "merge");
    std::ostringstream warnings;
    MaterialPreview preview(readMaterialLibrary(fixture("materials.mtl")), names, {&leftSources, &rightSources},
                            warnings);
    REQUIRE(session.getTotalConflicts() == 2);
    REQUIRE(session.getTotalConflicts() == geometryOnly.getTotalConflicts());
    REQUIRE(session.getCommonBaseFaces().sources == std::vector<std::size_t>{0});
    REQUIRE(rgb(preview.commonColor(ModelSide::Ours, 0)) == std::array{1.0f, 0.0f, 0.0f});
    REQUIRE(rgb(preview.commonColor(ModelSide::Theirs, 0)) == std::array{0.0f, 0.0f, 1.0f});
    REQUIRE(rgb(preview.color(ModelSide::Ours, session.getOurAddedFaces().sources.at(0))) ==
            std::array{0.0f, 0.0f, 1.0f});
    REQUIRE(rgb(preview.color(ModelSide::Theirs, session.getTheirAddedFaces().sources.at(0))) ==
            std::array{1.0f, 0.0f, 0.0f});

    session.acceptTheirs();
    session.acceptTheirs();
    geometryOnly.acceptTheirs();
    geometryOnly.acceptTheirs();
    REQUIRE(session.isResolved());
    REQUIRE(session.getMergedGeometry() == geometryOnly.getMergedGeometry());
    REQUIRE(session.getTheirBaseFaces().sources == std::vector<std::size_t>{1});
    REQUIRE(rgb(preview.color(ModelSide::Theirs, session.getTheirBaseFaces().sources.at(0))) ==
            std::array{1.0f, 0.0f, 0.0f});
}

TEST_CASE("Equal face keys pair by authored order after sorting", "[mtl-preview]") {
    PolygonMesh base, target;
    for (auto* mesh : {&base, &target}) {
        for (const auto& vertex :
             {std::array{0.0f, 0.0f, 0.0f}, std::array{1.0f, 0.0f, 0.0f}, std::array{0.0f, 1.0f, 0.0f}})
            mesh->addVertex(vertex);
    }
    for (int i = 0; i < 80; ++i) base.addFace({0, 1, 2});
    target.addFace({0, 1, 2});
    DeltaSources sources;
    const auto delta = MeshDiff::computeDelta(base, target, &sources);
    REQUIRE(delta.common.size() == 1);
    REQUIRE(sources.commonBase == std::vector<std::size_t>{0});
    REQUIRE(sources.removed.front() == 1);
    REQUIRE(sources.removed.back() == 79);
    REQUIRE(std::is_sorted(sources.removed.begin(), sources.removed.end()));
}

TEST_CASE("Per-side libraries apply distinct palettes and keep missing sides neutral", "[mtl-preview]") {
    MaterialPreview::FaceNames names;
    const auto base = load("materials.obj", &names[0]);
    const auto ours = load("materials_changed_face.obj", &names[1]);
    const auto theirs = load("materials_swapped.obj", &names[2]);
    const auto baseNoPreview = load("materials.obj");
    const auto oursNoPreview = load("materials_changed_face.obj");
    const auto theirsNoPreview = load("materials_swapped.obj");

    DeltaSources leftSources, rightSources;
    const auto left = MeshDiff::computeDelta(base, ours, &leftSources);
    const auto right = MeshDiff::computeDelta(base, theirs, &rightSources);
    sameGeometry(left, MeshDiff::computeDelta(baseNoPreview, oursNoPreview));
    sameGeometry(right, MeshDiff::computeDelta(baseNoPreview, theirsNoPreview));

    MaterialLibrary baseLib, oursLib, theirsLib;
    baseLib.colors = {{"red", {1.0f, 0.0f, 0.0f}}, {"blue", {0.0f, 0.0f, 1.0f}}};
    oursLib.colors = {{"red", {0.0f, 1.0f, 0.0f}}, {"blue", {1.0f, 1.0f, 0.0f}}};
    theirsLib.colors = {{"red", {0.5f, 0.0f, 0.5f}}, {"blue", {0.0f, 1.0f, 1.0f}}};

    std::ostringstream warnings;
    const MaterialPreview distinct(MaterialPreview::Libraries{&baseLib, &oursLib, &theirsLib}, names,
                                   {&leftSources, &rightSources}, warnings);
    REQUIRE(warnings.str().empty());
    REQUIRE(rgb(distinct.commonColor(ModelSide::Base, 0)) == std::array{1.0f, 0.0f, 0.0f});
    REQUIRE(rgb(distinct.commonColor(ModelSide::Ours, 0)) == std::array{0.0f, 1.0f, 0.0f});
    REQUIRE(rgb(distinct.commonColor(ModelSide::Theirs, 0)) == std::array{0.0f, 1.0f, 1.0f});
    REQUIRE(rgb(distinct.color(ModelSide::Base, 1)) == std::array{0.0f, 0.0f, 1.0f});
    REQUIRE(rgb(distinct.color(ModelSide::Ours, 1)) == std::array{1.0f, 1.0f, 0.0f});
    REQUIRE(rgb(distinct.color(ModelSide::Theirs, 1)) == std::array{0.5f, 0.0f, 0.5f});

    // Missing library on one side yields neutral only for that side without missing-material warnings.
    warnings.str("");
    warnings.clear();
    const MaterialPreview missingOurs(MaterialPreview::Libraries{&baseLib, nullptr, &theirsLib}, names,
                                      {&leftSources, &rightSources}, warnings);
    REQUIRE(warnings.str().empty());
    const auto neutralColor = std::array{0.72f, 0.72f, 0.72f};
    REQUIRE(rgb(missingOurs.commonColor(ModelSide::Base, 0)) == std::array{1.0f, 0.0f, 0.0f});
    REQUIRE(rgb(missingOurs.commonColor(ModelSide::Ours, 0)) == neutralColor);
    REQUIRE(rgb(missingOurs.color(ModelSide::Ours, 1)) == neutralColor);
    REQUIRE(rgb(missingOurs.commonColor(ModelSide::Theirs, 0)) == std::array{0.0f, 1.0f, 1.0f});

    // Missing material warnings deduplicate per library instance.
    MaterialLibrary emptyA, emptyB;
    warnings.str("");
    warnings.clear();
    (void)MaterialPreview(MaterialPreview::Libraries{&emptyA, &emptyA, &emptyB}, names, {}, warnings);
    const auto diagnostic = warnings.str();
    std::size_t redWarnings = 0;
    for (std::size_t pos = diagnostic.find("'red'"); pos != std::string::npos; pos = diagnostic.find("'red'", pos + 1))
        ++redWarnings;
    REQUIRE(redWarnings == 2);
}

TEST_CASE("Preview carries OBJ face-corner UVs across seams, negative indices, missing UVs, and n-gons",
          "[mtl-preview]") {
    Test::Workspace work;
    const auto objPath = work.write("uvs.obj", "v 0 0 0\n"
                                               "v 1 0 0\n"
                                               "v 1 1 0\n"
                                               "v 0 1 0\n"
                                               "v 2 0 0\n"
                                               "v 2 1 0\n"
                                               "v 0.5 1.5 0\n"
                                               "vt 0.0 0.0\n"
                                               "vt 0.5 0.0\n"
                                               "vt 0.5 1.0\n"
                                               "vt 0.0 1.0\n"
                                               "vt 1.0 0.0\n"
                                               "vt 1.0 1.0\n"
                                               "vt 0.25 0.75\n"
                                               "vn 0 0 1\n"
                                               "usemtl texmat\n"
                                               // Face 0: quad with v/vt/vn
                                               "f 1/1/1 2/2/1 3/3/1 4/4/1\n"
                                               // Face 1: seam shares v2/v3 with different vt using negative indices
                                               "f 2/-3/1 5/-3/1 6/-2/1 3/-2/1\n"
                                               // Face 2: missing UVs (v//vn)
                                               "f 1//1 2//1 3//1\n"
                                               // Face 3: partial UVs (only 2 corners have vt)
                                               "f 1/1 2 3/3\n"
                                               // Face 4: pentagon n-gon with full UVs
                                               "f 1/1 2/2 3/3 7/7 4/4\n");
    const auto mtlPath = work.write("uvs.mtl", "newmtl texmat\n"
                                               "map_Kd albedo.png\n");

    MaterialPreview::FaceNames names;
    MaterialPreview::FaceTexCoordsBySide texCoords;
    std::ostringstream warnings;
    const auto parsed = ObjIO::parse(objPath.string(), warnings, &names[0]);
    texCoords[0] = extractFaceTexCoords(parsed);
    const auto mesh = ObjIO::convert(parsed);
    REQUIRE(mesh.getFaces().size() == 5);
    REQUIRE(texCoords[0].faceCount() == 5);

    const auto library = readMaterialLibrary(mtlPath);
    REQUIRE(library.warnings.empty());
    MaterialPreview preview(library, names, {}, warnings);
    preview.setFaceTexCoords(std::move(texCoords));
    REQUIRE(warnings.str().empty());
    REQUIRE(preview.hasAnyDiffuseMaps());
    REQUIRE(preview.diffuseMap(ModelSide::Base, 0) != nullptr);
    REQUIRE(*preview.diffuseMap(ModelSide::Base, 0) == (work.path("albedo.png")).lexically_normal());

    // Face 0: v/vt/vn full UVs
    REQUIRE(preview.hasFaceTexCoords(ModelSide::Base, 0));
    REQUIRE(preview.faceTexCoords(ModelSide::Base).corner(0, 2).u == Catch::Approx(0.5f));
    REQUIRE(preview.faceTexCoords(ModelSide::Base).corner(0, 2).v == Catch::Approx(1.0f));

    // Face 1: negative indices resolved cleanly and differ from face 0 at shared vertices
    REQUIRE(preview.hasFaceTexCoords(ModelSide::Base, 1));
    REQUIRE(preview.faceTexCoords(ModelSide::Base).corner(1, 0).u == Catch::Approx(1.0f));
    REQUIRE(preview.faceTexCoords(ModelSide::Base).corner(1, 0).v == Catch::Approx(0.0f));
    REQUIRE(preview.faceTexCoords(ModelSide::Base).corner(1, 2).u == Catch::Approx(1.0f));
    REQUIRE(preview.faceTexCoords(ModelSide::Base).corner(1, 2).v == Catch::Approx(1.0f));

    // Face 2 & 3: absent or partial UVs report false
    REQUIRE_FALSE(preview.hasFaceTexCoords(ModelSide::Base, 2));
    REQUIRE_FALSE(preview.hasFaceTexCoords(ModelSide::Base, 3));

    // Face 4: pentagon preserves all 5 corner UVs
    REQUIRE(preview.hasFaceTexCoords(ModelSide::Base, 4));
    REQUIRE(preview.faceTexCoords(ModelSide::Base).cornerCount(4) == 5);
    REQUIRE(preview.faceTexCoords(ModelSide::Base).corner(4, 3).u == Catch::Approx(0.25f));
    REQUIRE(preview.faceTexCoords(ModelSide::Base).corner(4, 3).v == Catch::Approx(0.75f));

    // Geometry diff is unaffected by preview UV extraction
    std::ostringstream plainWarnings;
    const auto plain = ObjIO::convert(ObjIO::parse(objPath.string(), plainWarnings));
    DeltaSources sources;
    const auto withSources = MeshDiff::computeDelta(mesh, plain, &sources);
    const auto withoutSources = MeshDiff::computeDelta(plain, plain);
    sameGeometry(withSources, withoutSources);
}

TEST_CASE("Preview rotates face-corner UVs to match canonical face vertex order", "[mtl-preview]") {
    Test::Workspace work;
    // Quad authored starting at (1, 1, 0), so canonicalization rotates it by 2 to start at (-1, -1, 0).
    const auto objPath = work.write("rotated.obj", "v 1 1 0\n"
                                                   "v -1 1 0\n"
                                                   "v -1 -1 0\n"
                                                   "v 1 -1 0\n"
                                                   "vt 1.0 1.0\n"
                                                   "vt 0.0 1.0\n"
                                                   "vt 0.0 0.0\n"
                                                   "vt 1.0 0.0\n"
                                                   "usemtl texmat\n"
                                                   "f 1/1 2/2 3/3 4/4\n");
    const auto mtlPath = work.write("rotated.mtl", "newmtl texmat\n"
                                                   "map_Kd quad.png\n");

    MaterialPreview::FaceNames names;
    MaterialPreview::FaceTexCoordsBySide texCoords;
    std::ostringstream warnings;
    const auto parsed = ObjIO::parse(objPath.string(), warnings, &names[0]);
    texCoords[0] = extractFaceTexCoords(parsed);
    const auto mesh = ObjIO::convert(parsed);
    const auto delta = MeshDiff::computeDelta(mesh, mesh);
    REQUIRE(delta.common.size() == 1);

    const auto library = readMaterialLibrary(mtlPath);
    MaterialPreview preview(library, names, {}, warnings);
    preview.setFaceTexCoords(std::move(texCoords));
    REQUIRE(warnings.str().empty());
    REQUIRE(preview.hasFaceTexCoords(ModelSide::Base, 0));

    // Canonical vertex 0 is (-1, -1, 0) -> (0, 0); 1 is (1, -1, 0) -> (1, 0);
    // 2 is (1, 1, 0) -> (1, 1); 3 is (-1, 1, 0) -> (0, 1).
    const std::array<std::pair<float, float>, 4> expected{{{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}};
    for (std::size_t k = 0; k < 4; ++k) {
        const auto uv = preview.faceTexCoords(ModelSide::Base).corner(0, k);
        REQUIRE(uv.u == Catch::Approx(expected[k].first));
        REQUIRE(uv.v == Catch::Approx(expected[k].second));
    }
}

TEST_CASE("Sidecar discovery keeps per-directory map_Kd paths for linked MTL files", "[mtl-preview]") {
    Test::Workspace work;
    const auto dirA = work.path("dir_a");
    const auto dirB = work.path("dir_b");
    const auto dirC = work.path("dir_c");
    std::filesystem::create_directories(dirA);
    std::filesystem::create_directories(dirB);
    std::filesystem::create_directories(dirC);

    const auto objA = work.write("dir_a/model.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl mat\nf 1 2 3\n");
    const auto objB = work.write("dir_b/model.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl mat\nf 1 2 3\n");
    const auto objC = work.write("dir_c/model.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl mat\nf 1 2 3\n");
    const auto mtlA = work.write("dir_a/model.mtl", "newmtl mat\nmap_Kd texture.png\n");
    const auto texA = work.write("dir_a/texture.png", "A");
    const auto texB = work.write("dir_b/texture.png", "B");
    const auto texC = work.write("dir_c/texture.png", "C");

    // Hardlinked sidecar in dir_b and symlinked sidecar in dir_c both point to dir_a/model.mtl.
    std::filesystem::create_hard_link(mtlA, dirB / "model.mtl");
    std::filesystem::create_symlink(mtlA, dirC / "model.mtl");

    const auto loaded = loadPreviewLibraries("", {objA.string(), objB.string(), objC.string()});
    REQUIRE(loaded.owned.size() == 3);
    REQUIRE(loaded.bySide[0] != loaded.bySide[1]);
    REQUIRE(loaded.bySide[0] != loaded.bySide[2]);
    REQUIRE(loaded.bySide[1] != loaded.bySide[2]);
    REQUIRE(loaded.bySide[0]->diffuseMaps.at("mat") == texA.lexically_normal());
    REQUIRE(loaded.bySide[1]->diffuseMaps.at("mat") == texB.lexically_normal());
    REQUIRE(loaded.bySide[2]->diffuseMaps.at("mat") == texC.lexically_normal());

    // Same-directory reuse stays intact for equivalent paths and same-directory links.
    const auto sameObj = work.write("dir_a/other.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl mat\nf 1 2 3\n");
    std::filesystem::create_symlink(mtlA, dirA / "other.mtl");
    const auto reused =
        loadPreviewLibraries("", {objA.string(), (dirA / "." / "model.obj").string(), sameObj.string()});
    REQUIRE(reused.owned.size() == 1);
    REQUIRE(reused.bySide[0] == reused.bySide[1]);
    REQUIRE(reused.bySide[0] == reused.bySide[2]);
}
