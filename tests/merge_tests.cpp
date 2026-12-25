#include "morf/compare/mesh_diff.hpp"
#include "morf/formats/obj/obj_io.hpp"
#include "morf/geometry/aabb.hpp"
#include "morf/merge/comparison_session.hpp"
#include "test_support.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstdint>
#include <limits>
#include <utility>

using namespace Morf;
using namespace Morf::Test;

namespace {
    struct MergeCase {
            PolygonMesh base, ours, theirs;
            Delta left, right;
            ComparisonSession session;

            MergeCase(PolygonMesh b, PolygonMesh o, PolygonMesh t)
                : base(std::move(b)), ours(std::move(o)), theirs(std::move(t)),
                  left(MeshDiff::computeDelta(base, ours)), right(MeshDiff::computeDelta(base, theirs)),
                  session({&base.getVertices(), &ours.getVertices(), &theirs.getVertices()},
                          {&left.common, &left.added, &left.removed, &right.common, &right.added, &right.removed},
                          "merge") {}
            MergeCase(const MergeCase&) = delete;
            MergeCase& operator=(const MergeCase&) = delete;
    };
} // namespace

TEST_CASE("An unchanged merge preserves a simple mesh", "[merge]") {
    MergeCase merge(triangle(), triangle(), triangle());
    REQUIRE(merge.session.isResolved());
    const auto [vertices, faces] = merge.session.getMergedGeometry();
    REQUIRE(vertices == merge.base.getVertices());
    REQUIRE(faces == merge.base.getFaces());
}

TEST_CASE("An unchanged side preserves the changed side", "[merge]") {
    bool changeOurs = GENERATE(true, false);
    MergeCase merge(triangle(), triangle(changeOurs ? 10 : 0), triangle(changeOurs ? 0 : 10));
    REQUIRE(merge.session.isResolved());
    const auto [vertices, faces] = merge.session.getMergedGeometry();
    REQUIRE(vertices == triangle(10).getVertices());
    REQUIRE(faces == triangle(10).getFaces());
}

TEST_CASE("Identical edits are included once", "[merge]") {
    MergeCase merge(triangle(), triangle(10), triangle(10));
    REQUIRE(merge.session.isResolved());
    const auto [vertices, faces] = merge.session.getMergedGeometry();
    REQUIRE(vertices == triangle(10).getVertices());
    REQUIRE(faces.size() == 1);
}

TEST_CASE("Independent additions from each side survive", "[merge]") {
    MergeCase merge({}, triangle(), triangle(10));
    REQUIRE(merge.session.isResolved());
    const auto [vertices, faces] = merge.session.getMergedGeometry();
    REQUIRE(vertices.size() == 6);
    REQUIRE(faces == std::vector<std::vector<std::size_t>>{{0, 1, 2}, {3, 4, 5}});
    REQUIRE(vertices[0][0] == 0);
    REQUIRE(vertices[3][0] == 10);
}

TEST_CASE("Overlapping alternatives can be resolved with either side", "[merge]") {
    bool chooseOurs = GENERATE(true, false);
    MergeCase merge({}, triangle(), triangle(.2f));
    REQUIRE_FALSE(merge.session.isResolved());
    REQUIRE(merge.session.getTotalConflicts() == 2);
    while (!merge.session.isResolved()) {
        if (chooseOurs)
            merge.session.acceptOurs();
        else
            merge.session.acceptTheirs();
    }
    const auto [vertices, faces] = merge.session.getMergedGeometry();
    REQUIRE(vertices == triangle(chooseOurs ? 0 : .2f).getVertices());
    REQUIRE(faces.size() == 1);
}

TEST_CASE("Resolving a removal against an addition keeps the original faces reusable", "[merge]") {
    const bool keepOurs = GENERATE(true, false);
    auto extended = triangle();
    extended.addVertex({1, 1, 0});
    extended.addFace({2, 1, 3});
    MergeCase merge(triangle(), keepOurs ? extended : PolygonMesh{}, keepOurs ? PolygonMesh{} : extended);
    REQUIRE(merge.session.getTotalConflicts() == 2);
    merge.session.autoMerge();
    REQUIRE(merge.session.getTotalConflicts() == 2);
    for (int i = 0; i < 2; ++i) {
        if (keepOurs)
            merge.session.acceptOurs();
        else
            merge.session.acceptTheirs();
    }
    REQUIRE(merge.session.isResolved());
    const auto result = merge.session.getMergedGeometry();
    REQUIRE(result.first == extended.getVertices());
    REQUIRE(result.second == extended.getFaces());
    REQUIRE(merge.session.getMergedGeometry() == result);
    REQUIRE(merge.base.getFaces() == triangle().getFaces());
    REQUIRE((keepOurs ? merge.ours : merge.theirs).getFaces() == extended.getFaces());
}

TEST_CASE("Conflict navigation wraps and automatic merging keeps selection valid", "[merge]") {
    auto ours = triangle(), theirs = triangle(.2f);
    const auto secondOurs = triangle(10);
    const auto secondTheirs = triangle(10.2f);
    for (const auto& v : secondOurs.getVertices()) ours.addVertex(v);
    for (const auto& v : secondTheirs.getVertices()) theirs.addVertex(v);
    ours.addFace({3, 4, 5});
    theirs.addFace({3, 4, 5});
    MergeCase merge({}, ours, theirs);
    REQUIRE(merge.session.getTotalConflicts() == 4);
    merge.session.prevConflict();
    REQUIRE(merge.session.getSelectedIndex() == 3);
    merge.session.nextConflict();
    REQUIRE(merge.session.getSelectedIndex() == 0);
    merge.session.prevConflict();
    merge.session.acceptTheirs();
    merge.session.autoMerge();
    REQUIRE(merge.session.getTotalConflicts() == 2);
    REQUIRE(merge.session.getSelectedIndex() == 1);
    merge.session.acceptOurs();
    merge.session.autoMerge();
    REQUIRE(merge.session.isResolved());
    REQUIRE(merge.session.getSelectedIndex() == 0);
    merge.session.acceptOurs();
    merge.session.acceptTheirs();
    merge.session.nextConflict();
    merge.session.prevConflict();
    REQUIRE(merge.session.isResolved());
}

TEST_CASE("Automatic merging preserves matched and independent addition order", "[merge]") {
    auto appendTriangle = [](PolygonMesh& mesh, float offset) {
        const auto tri = triangle(offset);
        const auto firstVertex = mesh.getVertices().size();
        for (const auto& v : tri.getVertices()) mesh.addVertex(v);
        mesh.addFace({firstVertex, firstVertex + 1, firstVertex + 2});
    };

    PolygonMesh base, ours, theirs;
    appendTriangle(base, 40);
    appendTriangle(base, 50);

    appendTriangle(ours, 0);
    appendTriangle(ours, 5);
    appendTriangle(ours, 10);
    appendTriangle(ours, 30);

    appendTriangle(theirs, 5);
    appendTriangle(theirs, 20);
    appendTriangle(theirs, 30.2f);
    appendTriangle(theirs, 50);

    MergeCase merge(std::move(base), std::move(ours), std::move(theirs));
    REQUIRE(merge.session.getCommonBaseIndices().empty());
    REQUIRE(merge.session.getOurBaseIndices() ==
            std::vector<std::vector<std::size_t>>{{3, 4, 5}, {0, 1, 2}, {6, 7, 8}});
    REQUIRE(merge.session.getTheirBaseIndices() == std::vector<std::vector<std::size_t>>{{3, 4, 5}});
    REQUIRE(merge.session.getOurAddedIndices() == std::vector<std::vector<std::size_t>>{{9, 10, 11}});
    REQUIRE(merge.session.getTheirAddedIndices() == std::vector<std::vector<std::size_t>>{{6, 7, 8}});
    REQUIRE(merge.session.getOurRemovedIndices().empty());
    REQUIRE(merge.session.getTheirRemovedIndices().empty());
    REQUIRE(merge.session.getTotalConflicts() == 2);

    const auto expectedOurBase = merge.session.getOurBaseIndices();
    const auto expectedTheirBase = merge.session.getTheirBaseIndices();
    merge.session.autoMerge();
    REQUIRE(merge.session.getOurBaseIndices() == expectedOurBase);
    REQUIRE(merge.session.getTheirBaseIndices() == expectedTheirBase);
    REQUIRE(merge.session.getTotalConflicts() == 2);
}

TEST_CASE("Session validates null sources and invalid face indices", "[merge]") {
    const auto mesh = triangle();
    const std::vector<std::vector<std::size_t>> empty, bad{{0, 1, 99}};
    std::array<const std::vector<std::array<float, 3>>*, 3> vertices{&mesh.getVertices(), &mesh.getVertices(),
                                                                     &mesh.getVertices()};
    std::array<const std::vector<std::vector<std::size_t>>*, 6> faces{&empty, &empty, &empty, &empty, &empty, &empty};
    SECTION("null vertex source") { vertices[0] = nullptr; }
    SECTION("null faces") { faces[0] = nullptr; }
    SECTION("invalid vertex reference") { faces[1] = &bad; }
    REQUIRE_THROWS(ComparisonSession(vertices, faces, "merge"));
}

TEST_CASE("Automatic merging treats zero-width and touching AABBs as conflicting", "[merge]") {
    PolygonMesh touching;
    touching.addVertex({1, 1, 0});
    touching.addVertex({2, 1, 0});
    touching.addVertex({1, 2, 0});
    touching.addFace({0, 1, 2});

    const auto separated = triangle(1.5f);

    SECTION("touching additions conflict while separated ones do not") {
        MergeCase touch({}, triangle(), touching);
        REQUIRE_FALSE(touch.session.isResolved());
        REQUIRE(touch.session.getTotalConflicts() == 2);

        MergeCase disjoint({}, triangle(), separated);
        REQUIRE(disjoint.session.isResolved());
        REQUIRE(disjoint.session.getTotalConflicts() == 0);
    }

    SECTION("touching addition and removal conflict on either side") {
        const bool addOnOurs = GENERATE(true, false);
        auto withTouching = triangle();
        for (const auto& v : touching.getVertices()) withTouching.addVertex(v);
        withTouching.addFace({3, 4, 5});

        MergeCase touch(triangle(), addOnOurs ? withTouching : PolygonMesh{}, addOnOurs ? PolygonMesh{} : withTouching);
        REQUIRE_FALSE(touch.session.isResolved());
        REQUIRE(touch.session.getTotalConflicts() == 2);

        auto withSeparated = triangle();
        for (const auto& v : separated.getVertices()) withSeparated.addVertex(v);
        withSeparated.addFace({3, 4, 5});

        MergeCase disjoint(triangle(), addOnOurs ? withSeparated : PolygonMesh{},
                           addOnOurs ? PolygonMesh{} : withSeparated);
        REQUIRE(disjoint.session.isResolved());
        REQUIRE(disjoint.session.getTotalConflicts() == 0);
    }
}

namespace {
    PolygonMesh parseMesh(const std::string& contents) {
        Workspace work;
        return ObjIO::convert(ObjIO::parse(work.write("source.obj", contents).string()));
    }

    std::string savedMerge(const MergeCase& merge) {
        Workspace work;
        const auto output = work.path("merged.obj");
        const auto mesh = ObjIO::merge(merge.session, merge.base, merge.ours, merge.theirs);
        ObjIO::write(output.string(), mesh);
        const auto restored = ObjIO::convert(ObjIO::parse(output.string()));
        REQUIRE(restored.getAnnotations() == mesh.getAnnotations());
        REQUIRE(restored.getVertices() == mesh.getVertices());
        REQUIRE(restored.getFaces() == mesh.getFaces());
        return read(output);
    }

    const std::string points = "v 0 0 0\nv 1 0 0\nv 0 1 0\n";
} // namespace

TEST_CASE("Metadata-only edits use the changed side and preserve empty declarations", "[obj][merge]") {
    const auto base = parseMesh("# before\no original\n" + points + "g old\nf 1 2 3\n");
    const std::string edited = "# after\no empty\no new name\n" + points + "g left right\nf 1 2 3\n";
    const auto changed = parseMesh(edited);
    const auto delta = MeshDiff::computeDelta(base, changed);
    REQUIRE(delta.added.empty());
    REQUIRE(delta.removed.empty());
    REQUIRE(savedMerge(MergeCase(base, base, changed)) == edited);
    REQUIRE(savedMerge(MergeCase(base, changed, base)) == edited);
}

TEST_CASE("Simultaneous edits keep both names, memberships and distinct comments", "[obj][merge]") {
    MergeCase merge(parseMesh("# license\n" + points + "o base\ng common\nf 1 2 3\n"),
                    parseMesh("# license\n# local\n" + points + "o ours\ng common red\nf 2 3 1\n"),
                    parseMesh("# license\n# incoming\nv 1 0 0\nv 0 1 0\nv 0 0 0\no theirs\ng common blue\nf 3 1 2\n"));
    REQUIRE(merge.session.isResolved());
    const auto saved = savedMerge(merge);
    REQUIRE(saved == "# license\n# local\n# incoming\n" + points +
                         "o ours\n# morf: alternate object (theirs): theirs\ng common red blue\nf 2 3 1\n");
    REQUIRE(savedMerge(merge) == saved);
}

TEST_CASE("Independent metadata edits keep duplicate polygons and group resets", "[obj][merge]") {
    MergeCase merge(parseMesh(points + "o base\ng old\nf 1 2 3\ng\nf 1 2 3\n"),
                    parseMesh(points + "o edited\ng old\nf 1 2 3\ng\nf 1 2 3\n"),
                    parseMesh(points + "o base\ng new\nf 1 2 3\ng\nf 1 2 3\n"));
    REQUIRE(savedMerge(merge) == points + "o edited\ng new\nf 1 2 3\ng\nf 1 2 3\n");
}

TEST_CASE("Incoming replacement stays between neighboring objects with its comments", "[obj][merge]") {
    const auto prefix = points + "v 3 0 0\nv 4 0 0\nv 3 1 0\n";
    const std::string begin = "o first\nf 1 2 3\n# middle\no middle\nf 4 5 6\n# last\no last\nf 1 3 2\n";
    const auto base = parseMesh(prefix + begin);
    MergeCase merge(base, base, parseMesh(points + "v 5 0 0\nv 6 0 0\nv 5 1 0\n" + begin));
    REQUIRE(savedMerge(merge) == points + "v 5 0 0\nv 6 0 0\nv 5 1 0\n" + begin);
}

TEST_CASE("Only accepted geometry activates its object and groups", "[obj][merge]") {
    bool chooseOurs = GENERATE(true, false);
    const std::string ours = points + "o ours\ng a\nf 1 2 3\n";
    const std::string theirs = "v 0 0 0\nv 1 0 0\nv 0 2 0\no theirs\ng b\nf 1 2 3\n";
    MergeCase merge({}, parseMesh(ours), parseMesh(theirs));
    REQUIRE_THROWS(ObjIO::merge(merge.session, merge.base, merge.ours, merge.theirs));
    while (!merge.session.isResolved()) {
        if (chooseOurs)
            merge.session.acceptOurs();
        else
            merge.session.acceptTheirs();
    }
    REQUIRE(savedMerge(merge) == (chooseOurs ? ours : theirs));
}

TEST_CASE("Header and vertex comments stay on opposite sides of a leading object", "[obj][merge]") {
    const std::string prefix = "# heading\no cube\n# vertices\n";
    const auto ours = parseMesh(prefix + points + "f 1 2 3\n");
    const auto edited = prefix + "v 0 0 0\nv 1 0 0\nv 0 2 0\nf 1 2 3\n";
    MergeCase merge(ours, ours, parseMesh(edited));
    REQUIRE(savedMerge(merge) == edited);
}

TEST_CASE("Independent additions retain source sections and remap vertex indices", "[obj][merge]") {
    const std::string extra = "v 8 0 0\nv 9 0 0\nv 8 1 0\n";
    MergeCase merge({}, parseMesh(points + "o local\ng red\nf 1 2 3\n"),
                    parseMesh(extra + "o incoming\ng blue\nf 3 1 2\n"));
    REQUIRE(savedMerge(merge) == points + extra + "o local\ng red\nf 1 2 3\no incoming\ng blue\nf 6 4 5\n");
}

TEST_CASE("A replacement inherits the shared faces' resolution for the same object and groups", "[obj][merge]") {
    const std::string faces = "f 1 2 4\nf 1 2 3\n";
    auto side = [&](std::string name, int z) {
        return parseMesh("o " + name + "\n" + points + "v 0 0 " + std::to_string(z) + "\ng common " + name + "\n" +
                         faces);
    };
    MergeCase merge(side("base", 1), side("ours", 2), side("theirs", 3));
    while (!merge.session.isResolved()) merge.session.acceptTheirs();
    REQUIRE(savedMerge(merge) ==
            "o ours\n# morf: alternate object (theirs): theirs\n" + points + "v 0 0 3\ng common ours theirs\n" + faces);
}

namespace {
    struct TrackedMergeCase {
            PolygonMesh base, ours, theirs;
            DeltaSources leftSources, rightSources;
            Delta left, right;
            ComparisonSession session;

            TrackedMergeCase(PolygonMesh b, PolygonMesh o, PolygonMesh t)
                : base(std::move(b)), ours(std::move(o)), theirs(std::move(t)),
                  left(MeshDiff::computeDelta(base, ours, &leftSources)),
                  right(MeshDiff::computeDelta(base, theirs, &rightSources)),
                  session({&base.getVertices(), &ours.getVertices(), &theirs.getVertices()},
                          {&left.common, &left.added, &left.removed, &right.common, &right.added, &right.removed},
                          "merge", {&leftSources, &rightSources}) {}
            TrackedMergeCase(const TrackedMergeCase&) = delete;
            TrackedMergeCase& operator=(const TrackedMergeCase&) = delete;
    };

    std::string savedMerge(const TrackedMergeCase& merge) {
        Workspace work;
        const auto output = work.path("merged.obj");
        const auto mesh = ObjIO::merge(merge.session, merge.base, merge.ours, merge.theirs,
                                       {&merge.leftSources, &merge.rightSources});
        ObjIO::write(output.string(), mesh);
        const auto restored = ObjIO::convert(ObjIO::parse(output.string()));
        REQUIRE(restored.getAnnotations() == mesh.getAnnotations());
        REQUIRE(restored.getVertices() == mesh.getVertices());
        REQUIRE(restored.getFaces() == mesh.getFaces());
        return read(output);
    }
} // namespace

TEST_CASE("Tracked merge preserves group provenance when only the second coincident face is kept", "[obj][merge]") {
    const bool onOurs = GENERATE(true, false);
    const std::string duplicate = points + points + "g first\nf 1 2 3\ng second\nf 4 5 6\n";
    const std::string overlapping = "v 0 0 0\nv 1 0 0\nv 0 2 0\ng other\nf 1 2 3\n";
    TrackedMergeCase merge({}, parseMesh(onOurs ? duplicate : overlapping),
                           parseMesh(onOurs ? overlapping : duplicate));
    REQUIRE(merge.session.getTotalConflicts() == 3);
    if (onOurs) {
        merge.session.acceptTheirs(); // reject first
        merge.session.acceptOurs();   // keep second
        merge.session.acceptOurs();   // reject theirs
        REQUIRE(merge.session.isResolved());
        REQUIRE(merge.session.getOurBaseFaces().sources == std::vector<std::size_t>{1});
        REQUIRE(merge.session.getTheirBaseFaces().sources.empty());
    } else {
        merge.session.acceptTheirs(); // reject ours
        merge.session.acceptOurs();   // reject first
        merge.session.acceptTheirs(); // keep second
        REQUIRE(merge.session.isResolved());
        REQUIRE(merge.session.getOurBaseFaces().sources.empty());
        REQUIRE(merge.session.getTheirBaseFaces().sources == std::vector<std::size_t>{1});
    }
    REQUIRE(savedMerge(merge) == points + "g second\nf 1 2 3\n");
}

TEST_CASE("Tracked merge preserves cross-side metadata correspondence for coincident and matched faces",
          "[obj][merge]") {
    SECTION("independent metadata edits on duplicate polygons") {
        TrackedMergeCase merge(parseMesh(points + "o base\ng first\nf 1 2 3\ng second\nf 1 2 3\n"),
                               parseMesh(points + "o edited\ng first\nf 1 2 3\ng second\nf 1 2 3\n"),
                               parseMesh(points + "o base\ng first\nf 1 2 3\ng updated\nf 1 2 3\n"));
        REQUIRE(merge.session.isResolved());
        REQUIRE(savedMerge(merge) == points + "o edited\ng first\nf 1 2 3\ng updated\nf 1 2 3\n");
    }

    SECTION("identical additions matched across sides keep combined metadata") {
        TrackedMergeCase merge({}, parseMesh(points + "o ours\ng common red\nf 1 2 3\n"),
                               parseMesh(points + "o theirs\ng common blue\nf 1 2 3\n"));
        REQUIRE(merge.session.isResolved());
        REQUIRE(merge.session.getOurBaseFaces().sources == std::vector<std::size_t>{0});
        REQUIRE(savedMerge(merge) ==
                points + "o ours\n# morf: alternate object (theirs): theirs\ng common red blue\nf 1 2 3\n");
    }
}

TEST_CASE("Tracked merge rejects out-of-range or incomplete source vectors", "[obj][merge]") {
    const auto base = parseMesh(points + "o base\nf 1 2 3\n");
    const auto ours = parseMesh(points + "o ours\nf 1 2 3\n");
    const auto theirs = parseMesh(points + "o theirs\nf 1 2 3\n");
    const std::vector<std::vector<std::size_t>> face{{0, 1, 2}};
    const std::vector<std::vector<std::size_t>> empty;
    const std::array<const std::vector<std::array<float, 3>>*, 3> vertices{&base.getVertices(), &ours.getVertices(),
                                                                           &theirs.getVertices()};
    const std::array<const std::vector<std::vector<std::size_t>>*, 6> faces{&face, &empty, &empty,
                                                                            &face, &empty, &empty};
    DeltaSources bad, valid;
    valid.commonBase = {0};
    bad.commonBase = {99};
    ComparisonSession session(vertices, faces, "merge", {&bad, &valid});
    REQUIRE_THROWS(ObjIO::merge(session, base, ours, theirs));
}

TEST_CASE("Tracked merge keeps exact second base occurrence when first is removed", "[obj][merge]") {
    const bool oursReplaces = GENERATE(true, false);
    const std::string baseText = points + "g first\nf 1 2 3\ng second\nf 1 2 3\n";
    const std::string replacerText = "v 0 0 0\nv 1 0 0\nv 0 2 0\ng replacer\nf 1 2 3\n";
    const std::string retainedText =
        points + "v 0 3 0\ng first\nf 1 2 3\ng second_renamed\nf 1 2 3\ng extra\nf 1 2 4\n";
    TrackedMergeCase merge(parseMesh(baseText), parseMesh(oursReplaces ? replacerText : retainedText),
                           parseMesh(oursReplaces ? retainedText : replacerText));
    REQUIRE(merge.session.getTotalConflicts() == 4);
    if (oursReplaces) {
        merge.session.acceptTheirs(); // reject ours replacement
        merge.session.acceptOurs();   // remove A (base 0)
        merge.session.acceptTheirs(); // keep B (base 1)
        merge.session.acceptOurs();   // reject theirs extra addition
    } else {
        merge.session.acceptTheirs(); // reject ours extra addition
        merge.session.acceptOurs();   // reject theirs replacement
        merge.session.acceptTheirs(); // remove A (base 0)
        merge.session.acceptOurs();   // keep B (base 1)
    }
    REQUIRE(merge.session.isResolved());
    REQUIRE(merge.session.getCommonBaseFaces().sources == std::vector<std::size_t>{1});
    REQUIRE(savedMerge(merge) == points + "g second_renamed\nf 1 2 3\n");
}

TEST_CASE("OBJ merge validates optional source correspondence pointers", "[obj][merge]") {
    const auto base = parseMesh(points + "o base\nf 1 2 3\n");
    const auto ours = parseMesh(points + "o ours\nf 1 2 3\n");
    const auto theirs = parseMesh(points + "o theirs\nf 1 2 3\n");
    const std::vector<std::vector<std::size_t>> face{{0, 1, 2}};
    const std::vector<std::vector<std::size_t>> empty;
    const std::array<const std::vector<std::array<float, 3>>*, 3> vertices{&base.getVertices(), &ours.getVertices(),
                                                                           &theirs.getVertices()};
    const std::array<const std::vector<std::vector<std::size_t>>*, 6> faces{&face, &empty, &empty,
                                                                            &face, &empty, &empty};
    DeltaSources leftSources, rightSources;
    leftSources.commonBase = {0};
    leftSources.commonTarget = {0};
    rightSources.commonBase = {0};
    rightSources.commonTarget = {0};
    ComparisonSession untracked(vertices, faces, "merge");
    REQUIRE_THROWS(ObjIO::merge(untracked, base, ours, theirs, {&leftSources, nullptr}));
    REQUIRE_THROWS(ObjIO::merge(untracked, base, ours, theirs, {&leftSources, &rightSources}));
}
TEST_CASE("A group rename survives on a replaced face in a later object", "[obj][merge]") {
    bool renameOurs = GENERATE(true, false);
    auto doc = [&](int z, const std::string& group) {
        return points + "v 0 0 " + std::to_string(z) + "\no first\ng " + group + "\nf 1 2 3\no second\nf 1 2 4\n";
    };
    const auto base = parseMesh(doc(1, "initial"));
    const auto renamer = parseMesh(doc(1, "renamed"));
    const auto replacer = parseMesh(doc(2, "initial"));
    MergeCase merge(base, renameOurs ? renamer : replacer, renameOurs ? replacer : renamer);
    REQUIRE(merge.session.isResolved());
    REQUIRE(savedMerge(merge) == doc(2, "renamed"));
}

TEST_CASE("One-triangle whole-section rename survives moved geometry replacement", "[obj][merge]") {
    const bool renameOurs = GENERATE(true, false);
    const std::string moved = "v 0 0 0\nv 1 0 0\nv 0 2 0\n";
    auto doc = [](const std::string& name, const std::string& verts) {
        return verts + "o " + name + "\ng " + name + "\nf 1 2 3\n";
    };
    const auto base = parseMesh(doc("original", points));
    const auto renamer = parseMesh(doc("renamed", points));
    const auto replacer = parseMesh(doc("original", moved));

    SECTION("tracked merge") {
        TrackedMergeCase merge(base, renameOurs ? renamer : replacer, renameOurs ? replacer : renamer);
        while (!merge.session.isResolved()) {
            if (renameOurs)
                merge.session.acceptTheirs();
            else
                merge.session.acceptOurs();
        }
        REQUIRE(savedMerge(merge) == doc("renamed", moved));
    }

    SECTION("untracked identical-geometry fallback") {
        MergeCase merge(base, renameOurs ? renamer : replacer, renameOurs ? replacer : renamer);
        while (!merge.session.isResolved()) {
            if (renameOurs)
                merge.session.acceptTheirs();
            else
                merge.session.acceptOurs();
        }
        REQUIRE(savedMerge(merge) == doc("renamed", moved));
    }
}

TEST_CASE("Whole-section rename inference skips ambiguous section layouts", "[obj][merge]") {
    const std::string second = "v 4 0 0\nv 5 0 0\nv 4 1 0\n";
    const std::string movedFirst = "v 0 0 0\nv 1 0 0\nv 0 2 0\n";
    auto acceptTheirs = [](auto& merge) {
        while (!merge.session.isResolved()) merge.session.acceptTheirs();
    };

    SECTION("coincident sections reordered on the other side") {
        const auto base = parseMesh(points + "o first\ng first\nf 1 2 3\no second\ng second\nf 1 2 3\n");
        const auto ours = parseMesh(points + "o second\ng second\nf 1 2 3\no first\ng first\nf 1 2 3\n");
        const auto theirs = parseMesh(movedFirst + "o first\ng first\nf 1 2 3\no second\ng second\nf 1 2 3\n");
        TrackedMergeCase merge(base, ours, theirs);
        acceptTheirs(merge);
        const auto saved = savedMerge(merge);
        const auto first = saved.find("o first\ng first\n");
        const auto second = saved.find("o second\ng second\n");
        REQUIRE(first != std::string::npos);
        REQUIRE(second != std::string::npos);
        REQUIRE(first < second);
    }

    SECTION("duplicate object declaration names") {
        const auto base = parseMesh(points + second + "o part\nf 1 2 3\no other\nf 4 5 6\no part\nf 1 3 2\n");
        const auto ours = parseMesh(points + second + "o renamed\nf 1 2 3\no other\nf 4 5 6\no part\nf 1 3 2\n");
        const auto theirs = parseMesh(movedFirst + second + "o part\nf 1 2 3\no other\nf 4 5 6\no part\nf 1 3 2\n");
        TrackedMergeCase merge(base, ours, theirs);
        acceptTheirs(merge);
        const auto saved = savedMerge(merge);
        REQUIRE(saved.find("o renamed\n") == std::string::npos);
        REQUIRE(saved.find("v 0 2 0\n") != std::string::npos);
    }

    SECTION("deleted section on replacement side") {
        const auto base = parseMesh(points + second + "o first\ng first\nf 1 2 3\no second\ng second\nf 4 5 6\n");
        const auto ours = parseMesh(points + second + "o renamed\ng renamed\nf 1 2 3\no second\ng second\nf 4 5 6\n");
        const auto theirs = parseMesh(movedFirst + "o first\ng first\nf 1 2 3\n");
        TrackedMergeCase merge(base, ours, theirs);
        acceptTheirs(merge);
        const auto saved = savedMerge(merge);
        REQUIRE(saved.find("o renamed\n") == std::string::npos);
        REQUIRE(saved.find("g renamed\n") == std::string::npos);
        REQUIRE(saved.find("v 0 2 0\n") != std::string::npos);
    }

    SECTION("reordered sections on replacement side") {
        const auto base = parseMesh(points + second + "o first\ng first\nf 1 2 3\no second\ng second\nf 4 5 6\n");
        const auto ours = parseMesh(points + second + "o renamed\ng renamed\nf 1 2 3\no second\ng second\nf 4 5 6\n");
        const auto theirs = parseMesh(movedFirst + second + "o second\ng second\nf 4 5 6\no first\ng first\nf 1 2 3\n");
        TrackedMergeCase merge(base, ours, theirs);
        acceptTheirs(merge);
        const auto saved = savedMerge(merge);
        REQUIRE(saved.find("o renamed\n") == std::string::npos);
        REQUIRE(saved.find("g renamed\n") == std::string::npos);
        REQUIRE(saved.find("v 0 2 0\n") != std::string::npos);
    }
}

TEST_CASE("Automatic merging reuses right candidates across add and remove conflict loops", "[merge]") {
    auto appendTriangle = [](PolygonMesh& mesh, float offset) {
        const auto tri = triangle(offset);
        const auto firstVertex = mesh.getVertices().size();
        for (const auto& v : tri.getVertices()) mesh.addVertex(v);
        mesh.addFace({firstVertex, firstVertex + 1, firstVertex + 2});
    };

    PolygonMesh base, ours, theirs;
    for (float offset : {0.0f, 10.0f, 20.0f, 30.0f, 30.2f}) appendTriangle(base, offset);
    for (float offset : {20.0f, 30.2f, 10.2f, 20.2f, 40.0f, 50.0f}) appendTriangle(ours, offset);
    for (float offset : {10.0f, 30.0f, 10.5f, 20.5f, 40.0f, 60.0f}) appendTriangle(theirs, offset);

    TrackedMergeCase merge(std::move(base), std::move(ours), std::move(theirs));
    REQUIRE(merge.session.getCommonBaseFaces().sources.empty());
    REQUIRE(merge.session.getOurBaseFaces().sources == std::vector<std::size_t>{4, 5});
    REQUIRE(merge.session.getTheirBaseFaces().sources == std::vector<std::size_t>{5});
    REQUIRE(merge.session.getOurAddedFaces().sources == std::vector<std::size_t>{2, 3});
    REQUIRE(merge.session.getOurRemovedFaces().sources == std::vector<std::size_t>{1});
    REQUIRE(merge.session.getTheirAddedFaces().sources == std::vector<std::size_t>{2, 3});
    REQUIRE(merge.session.getTheirRemovedFaces().sources == std::vector<std::size_t>{2});
    REQUIRE(merge.session.getTotalConflicts() == 6);

    // Resolving the shared right addition (index 3) unblocks both the left addition and left removal on re-merge.
    for (int i = 0; i < 3; ++i) merge.session.nextConflict();
    merge.session.acceptOurs();
    merge.session.autoMerge();

    REQUIRE(merge.session.getOurBaseFaces().sources == std::vector<std::size_t>{4, 5, 2});
    REQUIRE(merge.session.getTheirBaseFaces().sources == std::vector<std::size_t>{5});
    REQUIRE(merge.session.getOurAddedFaces().sources == std::vector<std::size_t>{3});
    REQUIRE(merge.session.getOurRemovedFaces().sources.empty());
    REQUIRE(merge.session.getTheirAddedFaces().sources == std::vector<std::size_t>{3});
    REQUIRE(merge.session.getTheirRemovedFaces().sources == std::vector<std::size_t>{2});
    REQUIRE(merge.session.getTotalConflicts() == 3);
}

TEST_CASE("Automatic merging skips conflict work when no eligible opposite-side edits remain", "[merge]") {
    auto appendTriangle = [](PolygonMesh& mesh, float offset) {
        const auto tri = triangle(offset);
        const auto firstVertex = mesh.getVertices().size();
        for (const auto& v : tri.getVertices()) mesh.addVertex(v);
        mesh.addFace({firstVertex, firstVertex + 1, firstVertex + 2});
    };

    SECTION("overlapping removals on opposite sides do not conflict") {
        PolygonMesh base;
        appendTriangle(base, 0.0f);
        appendTriangle(base, 0.2f);

        MergeCase merge(base, triangle(0.2f), triangle(0.0f));
        REQUIRE(merge.session.isResolved());
        REQUIRE(merge.session.getTotalConflicts() == 0);
        const auto [vertices, faces] = merge.session.getMergedGeometry();
        REQUIRE(vertices.empty());
        REQUIRE(faces.empty());
    }

    SECTION("remaining left additions with no remaining right edits resolve directly") {
        PolygonMesh ours;
        appendTriangle(ours, 0.0f);
        appendTriangle(ours, 10.0f);

        TrackedMergeCase merge({}, std::move(ours), triangle(0.0f));
        REQUIRE(merge.session.isResolved());
        REQUIRE(merge.session.getOurBaseFaces().sources == std::vector<std::size_t>{0, 1});
        REQUIRE(merge.session.getTheirBaseFaces().sources.empty());
    }
}

namespace {
    void appendFace(PolygonMesh& mesh, const std::array<std::array<float, 3>, 3>& verts) {
        const auto start = mesh.getVertices().size();
        for (const auto& v : verts) mesh.addVertex(v);
        mesh.addFace({start, start + 1, start + 2});
    }

    std::array<std::array<float, 3>, 3> boxTri(const std::array<float, 3>& lo, const std::array<float, 3>& hi) {
        return {lo, {hi[0], lo[1], hi[2]}, {lo[0], hi[1], hi[2]}};
    }

    std::array<std::array<float, 3>, 3> axisTri(int axis, float lo, float hi, float crossLo, float crossHi) {
        std::array<float, 3> a{crossLo, crossLo, crossLo};
        std::array<float, 3> b{crossHi, crossHi, crossHi};
        a[axis] = lo;
        b[axis] = hi;
        return boxTri(a, b);
    }

    struct OracleResult {
            ComparisonSession::Faces commonBase, ourBase, theirBase;
            ComparisonSession::Faces ourAdded, ourRemoved, theirAdded, theirRemoved;
    };

    OracleResult bruteForceMergeOracle(const PolygonMesh& base, const PolygonMesh& ours, const PolygonMesh& theirs) {
        const auto& baseV = base.getVertices();
        const auto& leftV = ours.getVertices();
        const auto& rightV = theirs.getVertices();
        DeltaSources leftSources, rightSources;
        const auto left = MeshDiff::computeDelta(base, ours, &leftSources);
        const auto right = MeshDiff::computeDelta(base, theirs, &rightSources);

        auto isLess = [](const std::vector<std::size_t>& a, const std::vector<std::array<float, 3>>& av,
                         const std::vector<std::size_t>& b, const std::vector<std::array<float, 3>>& bv) {
            if (a.size() != b.size()) return a.size() < b.size();
            for (std::size_t i = 0; i < a.size(); ++i) {
                if (av[a[i]] < bv[b[i]]) return true;
                if (av[a[i]] > bv[b[i]]) return false;
            }
            return false;
        };

        OracleResult out;
        for (std::size_t i = 0, j = 0; i < left.common.size() && j < right.common.size();) {
            if (isLess(left.common[i], baseV, right.common[j], baseV)) {
                ++i;
            } else if (isLess(right.common[j], baseV, left.common[i], baseV)) {
                ++j;
            } else {
                out.commonBase.indices.push_back(left.common[i]);
                out.commonBase.sources.push_back(leftSources.commonBase[i]);
                ++i;
                ++j;
            }
        }

        enum class Action : std::uint8_t { Discard, MatchedInactive, Remaining, KeepActive };
        std::vector<Action> laPlan(left.added.size(), Action::Remaining);
        std::vector<Action> raPlan(right.added.size(), Action::Remaining);
        for (std::size_t i = 0, j = 0; i < left.added.size() && j < right.added.size();) {
            if (isLess(left.added[i], leftV, right.added[j], rightV)) {
                ++i;
            } else if (isLess(right.added[j], rightV, left.added[i], leftV)) {
                ++j;
            } else {
                laPlan[i] = Action::MatchedInactive;
                raPlan[j] = Action::Discard;
                ++i;
                ++j;
            }
        }

        std::vector<Action> lrPlan(left.removed.size(), Action::Remaining);
        std::vector<Action> rrPlan(right.removed.size(), Action::Remaining);
        for (std::size_t i = 0, j = 0; i < left.removed.size() && j < right.removed.size();) {
            if (isLess(left.removed[i], baseV, right.removed[j], baseV)) {
                ++i;
            } else if (isLess(right.removed[j], baseV, left.removed[i], baseV)) {
                ++j;
            } else {
                lrPlan[i] = Action::Discard;
                rrPlan[j] = Action::Discard;
                ++i;
                ++j;
            }
        }

        for (std::size_t i = 0; i < left.added.size(); ++i) {
            if (laPlan[i] != Action::Remaining && laPlan[i] != Action::KeepActive) continue;
            const AABB lb = getFaceBox(left.added[i], leftV);
            for (std::size_t j = 0; j < right.added.size(); ++j) {
                if (raPlan[j] != Action::Remaining && raPlan[j] != Action::KeepActive) continue;
                if (boxesOverlap(lb, getFaceBox(right.added[j], rightV))) {
                    laPlan[i] = Action::KeepActive;
                    raPlan[j] = Action::KeepActive;
                }
            }
            for (std::size_t j = 0; j < right.removed.size(); ++j) {
                if (rrPlan[j] != Action::Remaining && rrPlan[j] != Action::KeepActive) continue;
                if (boxesOverlap(lb, getFaceBox(right.removed[j], baseV))) {
                    laPlan[i] = Action::KeepActive;
                    rrPlan[j] = Action::KeepActive;
                }
            }
        }

        for (std::size_t i = 0; i < left.removed.size(); ++i) {
            if (lrPlan[i] != Action::Remaining && lrPlan[i] != Action::KeepActive) continue;
            const AABB lb = getFaceBox(left.removed[i], baseV);
            for (std::size_t j = 0; j < right.added.size(); ++j) {
                if (raPlan[j] != Action::Remaining && raPlan[j] != Action::KeepActive) continue;
                if (boxesOverlap(lb, getFaceBox(right.added[j], rightV))) {
                    lrPlan[i] = Action::KeepActive;
                    raPlan[j] = Action::KeepActive;
                }
            }
        }

        auto append = [](ComparisonSession::Faces& dst, const std::vector<std::vector<std::size_t>>& indices,
                         const std::vector<std::size_t>& sources, std::size_t i) {
            dst.indices.push_back(indices[i]);
            dst.sources.push_back(sources[i]);
        };
        for (std::size_t i = 0; i < left.added.size(); ++i) {
            if (laPlan[i] == Action::MatchedInactive) append(out.ourBase, left.added, leftSources.added, i);
        }
        for (std::size_t i = 0; i < left.added.size(); ++i) {
            if (laPlan[i] == Action::Remaining) append(out.ourBase, left.added, leftSources.added, i);
            if (laPlan[i] == Action::KeepActive) append(out.ourAdded, left.added, leftSources.added, i);
        }
        for (std::size_t i = 0; i < right.added.size(); ++i) {
            if (raPlan[i] == Action::Remaining) append(out.theirBase, right.added, rightSources.added, i);
            if (raPlan[i] == Action::KeepActive) append(out.theirAdded, right.added, rightSources.added, i);
        }
        for (std::size_t i = 0; i < left.removed.size(); ++i) {
            if (lrPlan[i] == Action::KeepActive) append(out.ourRemoved, left.removed, leftSources.removed, i);
        }
        for (std::size_t i = 0; i < right.removed.size(); ++i) {
            if (rrPlan[i] == Action::KeepActive) append(out.theirRemoved, right.removed, rightSources.removed, i);
        }
        return out;
    }

    void requireMatchesOracle(const TrackedMergeCase& merge) {
        const auto expected = bruteForceMergeOracle(merge.base, merge.ours, merge.theirs);
        REQUIRE(merge.session.getCommonBaseFaces().indices == expected.commonBase.indices);
        REQUIRE(merge.session.getCommonBaseFaces().sources == expected.commonBase.sources);
        REQUIRE(merge.session.getOurBaseFaces().indices == expected.ourBase.indices);
        REQUIRE(merge.session.getOurBaseFaces().sources == expected.ourBase.sources);
        REQUIRE(merge.session.getTheirBaseFaces().indices == expected.theirBase.indices);
        REQUIRE(merge.session.getTheirBaseFaces().sources == expected.theirBase.sources);
        REQUIRE(merge.session.getOurAddedFaces().indices == expected.ourAdded.indices);
        REQUIRE(merge.session.getOurAddedFaces().sources == expected.ourAdded.sources);
        REQUIRE(merge.session.getOurRemovedFaces().indices == expected.ourRemoved.indices);
        REQUIRE(merge.session.getOurRemovedFaces().sources == expected.ourRemoved.sources);
        REQUIRE(merge.session.getTheirAddedFaces().indices == expected.theirAdded.indices);
        REQUIRE(merge.session.getTheirAddedFaces().sources == expected.theirAdded.sources);
        REQUIRE(merge.session.getTheirRemovedFaces().indices == expected.theirRemoved.indices);
        REQUIRE(merge.session.getTheirRemovedFaces().sources == expected.theirRemoved.sources);
        const auto total = static_cast<int>(expected.ourAdded.indices.size() + expected.ourRemoved.indices.size() +
                                            expected.theirAdded.indices.size() + expected.theirRemoved.indices.size());
        REQUIRE(merge.session.getTotalConflicts() == total);
        REQUIRE(merge.session.isResolved() == (total == 0));
    }
} // namespace

TEST_CASE("Spatial sweep matches brute-force conflict oracle on sparse and rotated axes", "[merge]") {
    const int axis = GENERATE(0, 1, 2);
    const std::size_t count = 80; // 80 * 80 = 6400 > 4096 forces the sweep path.

    PolygonMesh ours, theirs;
    for (std::size_t i = 0; i < count; ++i) {
        const float start = static_cast<float>(i) * 10.0f;
        appendFace(ours, axisTri(axis, start, start + 1.0f, 0.0f, 100.0f));
        // One in four overlaps on the sweep axis. Half of those miss on the other axes.
        const float shift = (i % 4 == 0) ? 0.5f : 3.0f;
        const float crossOffset = (i % 8 == 0) ? 101.0f : 0.0f;
        appendFace(theirs, axisTri(axis, start + shift, start + shift + 1.0f, crossOffset, crossOffset + 100.0f));
    }

    TrackedMergeCase merge({}, std::move(ours), std::move(theirs));
    requireMatchesOracle(merge);
    REQUIRE(merge.session.getOurAddedFaces().sources.size() == count / 8);
    REQUIRE(merge.session.getTheirAddedFaces().sources.size() == count / 8);
}

TEST_CASE("Spatial sweep matches brute-force oracle on dense clustered overlaps", "[merge]") {
    const std::size_t count = 75;
    PolygonMesh ours, theirs;
    for (std::size_t i = 0; i < count; ++i) {
        const float cluster = static_cast<float>(i / 25) * 100.0f;
        const float jitter = static_cast<float>(i % 25) * 0.05f;
        appendFace(ours, boxTri({cluster + jitter, jitter, 0.0f}, {cluster + jitter + 4.0f, jitter + 4.0f, 1.0f}));
        appendFace(theirs, boxTri({cluster + jitter + 0.25f, jitter + 0.25f, 0.5f},
                                  {cluster + jitter + 4.25f, jitter + 4.25f, 1.5f}));
    }

    TrackedMergeCase merge({}, std::move(ours), std::move(theirs));
    requireMatchesOracle(merge);
    REQUIRE(merge.session.getOurAddedFaces().sources.size() == count);
    REQUIRE(merge.session.getTheirAddedFaces().sources.size() == count);
}

TEST_CASE("Spatial sweep handles touching and zero-width boxes with closed-interval ties", "[merge]") {
    const int axis = GENERATE(0, 1, 2);
    const std::size_t count = 72;
    PolygonMesh ours, theirs;
    for (std::size_t i = 0; i < count; ++i) {
        const float p = static_cast<float>(i) * 5.0f;
        if (i % 3 == 0) {
            // Exact touching endpoint: left.max == right.min on the sweep axis.
            appendFace(ours, axisTri(axis, p, p + 1.0f, 0.0f, 50.0f));
            appendFace(theirs, axisTri(axis, p + 1.0f, p + 2.0f, 0.0f, 50.0f));
        } else if (i % 3 == 1) {
            // Zero-width planar faces at the exact same coordinate.
            appendFace(ours, axisTri(axis, p, p, 0.0f, 50.0f));
            appendFace(theirs, axisTri(axis, p, p, 50.0f, 100.0f));
        } else {
            // Strictly separated near-miss on the sweep axis.
            appendFace(ours, axisTri(axis, p, p + 1.0f, 0.0f, 50.0f));
            appendFace(theirs, axisTri(axis, p + 1.01f, p + 2.0f, 0.0f, 50.0f));
        }
    }

    TrackedMergeCase merge({}, std::move(ours), std::move(theirs));
    requireMatchesOracle(merge);
    REQUIRE(merge.session.getOurAddedFaces().sources.size() == 2 * (count / 3));
    REQUIRE(merge.session.getTheirAddedFaces().sources.size() == 2 * (count / 3));
}

TEST_CASE("Spatial sweep preserves all three pairings and source ordering across matched and active edits", "[merge]") {
    const std::size_t groupSize = 70; // Forces sweep on each of the three bipartite pairings.
    PolygonMesh base, ours, theirs;

    // Group 0: left-add vs right-add (plus matched identical additions).
    for (std::size_t i = 0; i < groupSize; ++i) {
        const float x = static_cast<float>(i) * 10.0f;
        if (i % 7 == 0) {
            appendFace(ours, axisTri(0, x, x + 1.0f, 0.0f, 1.0f));
            appendFace(theirs, axisTri(0, x, x + 1.0f, 0.0f, 1.0f));
        } else {
            appendFace(ours, axisTri(0, x, x + 1.0f, 0.0f, 1.0f));
            const float shift = (i % 2 == 0) ? 0.5f : 3.0f;
            appendFace(theirs, axisTri(0, x + shift, x + shift + 1.0f, 0.0f, 1.0f));
        }
    }

    // Group 1: left-add vs right-remove (plus discarded identical removals).
    for (std::size_t i = 0; i < groupSize; ++i) {
        const float x = 1000.0f + static_cast<float>(i) * 10.0f;
        appendFace(base, axisTri(0, x, x + 1.0f, 0.0f, 1.0f));
        if (i % 5 == 0) {
            // Removed on both sides -> discarded, must not conflict.
            appendFace(ours, axisTri(0, x + 4.0f, x + 5.0f, 0.0f, 1.0f));
        } else {
            // Kept by ours, removed by theirs -> right remove.
            appendFace(ours, axisTri(0, x, x + 1.0f, 0.0f, 1.0f));
            const float shift = (i % 3 == 0) ? 1.0f : 3.0f; // Touching when i % 3 == 0.
            appendFace(ours, axisTri(0, x + shift, x + shift + 1.0f, 0.0f, 1.0f));
        }
    }

    // Group 2: left-remove vs right-add.
    for (std::size_t i = 0; i < groupSize; ++i) {
        const float x = 2000.0f + static_cast<float>(i) * 10.0f;
        appendFace(base, axisTri(0, x, x + 1.0f, 0.0f, 1.0f));
        // Kept by theirs, removed by ours -> left remove.
        appendFace(theirs, axisTri(0, x, x + 1.0f, 0.0f, 1.0f));
        const float shift = (i % 4 == 0) ? 0.25f : 3.5f;
        appendFace(theirs, axisTri(0, x + shift, x + shift + 1.0f, 0.0f, 1.0f));
    }

    TrackedMergeCase merge(std::move(base), std::move(ours), std::move(theirs));
    requireMatchesOracle(merge);
    REQUIRE_FALSE(merge.session.getOurAddedFaces().sources.empty());
    REQUIRE_FALSE(merge.session.getOurRemovedFaces().sources.empty());
    REQUIRE_FALSE(merge.session.getTheirAddedFaces().sources.empty());
    REQUIRE_FALSE(merge.session.getTheirRemovedFaces().sources.empty());
    REQUIRE_FALSE(merge.session.getOurBaseFaces().sources.empty());
    REQUIRE_FALSE(merge.session.getTheirBaseFaces().sources.empty());
}

TEST_CASE("Spatial sweep matches oracle on non-finite coordinates passed directly to session", "[merge]") {
    const std::size_t count = 70;
    const float inf = std::numeric_limits<float>::infinity();
    std::vector<std::array<float, 3>> baseVerts, leftVerts, rightVerts;
    std::vector<std::vector<std::size_t>> empty, leftAdded, rightAdded;

    auto pushTri = [](std::vector<std::array<float, 3>>& verts, std::vector<std::vector<std::size_t>>& faces,
                      const std::array<std::array<float, 3>, 3>& tri) {
        const auto start = verts.size();
        for (const auto& v : tri) verts.push_back(v);
        faces.push_back({start, start + 1, start + 2});
    };

    for (std::size_t i = 0; i < count; ++i) {
        const float x = static_cast<float>(i) * 5.0f;
        if (i == count - 1) {
            pushTri(leftVerts, leftAdded, {{{inf, 0.0f, 0.0f}, {inf, 1.0f, 0.0f}, {inf, 0.0f, 1.0f}}});
        } else {
            pushTri(leftVerts, leftAdded, axisTri(0, x, x + 1.0f, 0.0f, 1.0f));
        }
        const float shift = (i % 2 == 0) ? 0.5f : 2.5f;
        pushTri(rightVerts, rightAdded, axisTri(0, x + shift, x + shift + 1.0f, 0.0f, 1.0f));
    }

    ComparisonSession session({&baseVerts, &leftVerts, &rightVerts},
                              {&empty, &leftAdded, &empty, &empty, &rightAdded, &empty}, "merge");

    std::vector<bool> expectLeft(count, false), expectRight(count, false);
    for (std::size_t i = 0; i < count; ++i) {
        const AABB lb = getFaceBox(leftAdded[i], leftVerts);
        for (std::size_t j = 0; j < count; ++j) {
            if (boxesOverlap(lb, getFaceBox(rightAdded[j], rightVerts))) {
                expectLeft[i] = true;
                expectRight[j] = true;
            }
        }
    }
    std::vector<std::vector<std::size_t>> expectedOurAdded, expectedTheirAdded;
    for (std::size_t i = 0; i < count; ++i) {
        if (expectLeft[i]) expectedOurAdded.push_back(leftAdded[i]);
        if (expectRight[i]) expectedTheirAdded.push_back(rightAdded[i]);
    }

    REQUIRE(session.getOurAddedIndices() == expectedOurAdded);
    REQUIRE(session.getTheirAddedIndices() == expectedTheirAdded);
    REQUIRE(expectedOurAdded.size() == count / 2);
}

TEST_CASE("Spatial sweep keeps pairwise fallback for imbalanced groups and matches oracle", "[merge]") {
    PolygonMesh ours, theirs;
    appendFace(ours, axisTri(0, 5.0f, 15.0f, 0.0f, 1.0f));
    appendFace(ours, axisTri(0, 50.0f, 52.0f, 0.0f, 1.0f));
    // Exceed the product cutoff so only the minimum-side cutoff selects pairwise matching.
    for (std::size_t i = 0; i < 2100; ++i) {
        const float x = static_cast<float>(i) * 2.0f;
        appendFace(theirs, axisTri(0, x, x + 1.0f, 0.0f, 1.0f));
    }

    TrackedMergeCase merge({}, std::move(ours), std::move(theirs));
    requireMatchesOracle(merge);
    REQUIRE(merge.session.getOurAddedFaces().sources == std::vector<std::size_t>{0, 1});
}

TEST_CASE("ComparisonSession revisions identify only mutated face buckets across decisions", "[merge]") {
    auto makeFourBranchMerge = []() {
        PolygonMesh base, ours, theirs;
        // Face A at x=0..1 (removed by ours, kept by theirs)
        appendFace(base, axisTri(0, 0.0f, 1.0f, 0.0f, 1.0f));
        // Face B at x=10..11 (removed by theirs, kept by ours)
        appendFace(base, axisTri(0, 10.0f, 11.0f, 0.0f, 1.0f));

        // Ours keeps B, removes A, and adds A_conflict overlapping B (theirRemove).
        appendFace(ours, axisTri(0, 10.0f, 11.0f, 0.0f, 1.0f));
        appendFace(ours, axisTri(0, 10.25f, 11.25f, 0.0f, 1.0f));

        // Theirs keeps A, removes B, and adds B_conflict overlapping A (ourRemove).
        appendFace(theirs, axisTri(0, 0.0f, 1.0f, 0.0f, 1.0f));
        appendFace(theirs, axisTri(0, 0.25f, 1.25f, 0.0f, 1.0f));

        return TrackedMergeCase(std::move(base), std::move(ours), std::move(theirs));
    };

    const auto rev = [](const ComparisonSession& s, ComparisonSession::FaceBucket b) {
        return s.getFaceRevisions()[static_cast<std::size_t>(b)];
    };
    const auto expectOnlyChanged = [&](const ComparisonSession::FaceRevisions& before,
                                       const ComparisonSession::FaceRevisions& after,
                                       std::initializer_list<ComparisonSession::FaceBucket> changedBuckets) {
        for (std::size_t i = 0; i < ComparisonSession::faceBucketCount; ++i) {
            bool expectDiff = false;
            for (auto b : changedBuckets) {
                if (static_cast<std::size_t>(b) == i) expectDiff = true;
            }
            if (expectDiff) {
                REQUIRE(after[i] == before[i] + 1);
            } else {
                REQUIRE(after[i] == before[i]);
            }
        }
    };

    auto mOurs = makeFourBranchMerge();
    auto mTheirs = makeFourBranchMerge();
    REQUIRE(mOurs.session.getSessionId() != 0);
    REQUIRE(mOurs.session.getSessionId() != mTheirs.session.getSessionId());
    REQUIRE(mOurs.session.getTotalConflicts() == 4);

    // mOurs: acceptOurs on each of the 4 branches in order (ourAdd, ourRemove, theirAdd, theirRemove).
    auto before = mOurs.session.getFaceRevisions();
    mOurs.session.acceptOurs(); // ourAdd -> moves to ourBase
    expectOnlyChanged(before, mOurs.session.getFaceRevisions(),
                      {ComparisonSession::FaceBucket::OurBase, ComparisonSession::FaceBucket::OurAdds});
    before = mOurs.session.getFaceRevisions();
    mOurs.session.acceptOurs(); // ourRemove -> discarded
    expectOnlyChanged(before, mOurs.session.getFaceRevisions(), {ComparisonSession::FaceBucket::OurRemoves});
    before = mOurs.session.getFaceRevisions();
    mOurs.session.acceptOurs(); // theirAdd -> discarded
    expectOnlyChanged(before, mOurs.session.getFaceRevisions(), {ComparisonSession::FaceBucket::TheirAdds});
    before = mOurs.session.getFaceRevisions();
    mOurs.session.acceptOurs(); // theirRemove -> restored to commonBase
    expectOnlyChanged(before, mOurs.session.getFaceRevisions(),
                      {ComparisonSession::FaceBucket::CommonBase, ComparisonSession::FaceBucket::TheirRemoves});
    REQUIRE(mOurs.session.isResolved());
    REQUIRE(rev(mOurs.session, ComparisonSession::FaceBucket::CommonBase) == before[0] + 1);

    // mTheirs: acceptTheirs on each of the 4 branches in order (ourAdd, ourRemove, theirAdd, theirRemove).
    before = mTheirs.session.getFaceRevisions();
    mTheirs.session.acceptTheirs(); // ourAdd -> discarded
    expectOnlyChanged(before, mTheirs.session.getFaceRevisions(), {ComparisonSession::FaceBucket::OurAdds});
    before = mTheirs.session.getFaceRevisions();
    mTheirs.session.acceptTheirs(); // ourRemove -> restored to commonBase
    expectOnlyChanged(before, mTheirs.session.getFaceRevisions(),
                      {ComparisonSession::FaceBucket::CommonBase, ComparisonSession::FaceBucket::OurRemoves});
    before = mTheirs.session.getFaceRevisions();
    mTheirs.session.acceptTheirs(); // theirAdd -> moves to theirBase
    expectOnlyChanged(before, mTheirs.session.getFaceRevisions(),
                      {ComparisonSession::FaceBucket::TheirBase, ComparisonSession::FaceBucket::TheirAdds});
    before = mTheirs.session.getFaceRevisions();
    mTheirs.session.acceptTheirs(); // theirRemove -> discarded
    expectOnlyChanged(before, mTheirs.session.getFaceRevisions(), {ComparisonSession::FaceBucket::TheirRemoves});
    REQUIRE(mTheirs.session.isResolved());
}

TEST_CASE("ComparisonSession copies receive distinct cache identities and moves invalidate source", "[merge]") {
    PolygonMesh base, ours, theirs;
    appendFace(base, axisTri(0, 0.0f, 1.0f, 0.0f, 1.0f));
    appendFace(base, axisTri(0, 10.0f, 11.0f, 0.0f, 1.0f));
    appendFace(ours, axisTri(0, 10.0f, 11.0f, 0.0f, 1.0f));
    appendFace(ours, axisTri(0, 10.25f, 11.25f, 0.0f, 1.0f));
    appendFace(theirs, axisTri(0, 0.0f, 1.0f, 0.0f, 1.0f));
    appendFace(theirs, axisTri(0, 0.25f, 1.25f, 0.0f, 1.0f));

    TrackedMergeCase merge(std::move(base), std::move(ours), std::move(theirs));
    const auto origId = merge.session.getSessionId();
    ComparisonSession copy(merge.session);
    REQUIRE(copy.getSessionId() != 0);
    REQUIRE(copy.getSessionId() != origId);
    for (auto rev : copy.getFaceRevisions()) REQUIRE(rev == 0);

    // Divergent choices on the same starting conflict bucket keep independent IDs and revisions.
    merge.session.acceptOurs();
    copy.acceptTheirs();
    REQUIRE(merge.session.getOurBaseFaces().indices.size() == 1);
    REQUIRE(copy.getOurBaseFaces().indices.empty());
    REQUIRE(merge.session.getSessionId() != copy.getSessionId());

    const auto copyId = copy.getSessionId();
    ComparisonSession moved(std::move(copy));
    REQUIRE(moved.getSessionId() == copyId);
    REQUIRE(copy.getSessionId() == 0);
}
