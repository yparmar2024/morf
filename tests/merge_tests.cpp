#include "morf/compare/mesh_diff.hpp"
#include "morf/formats/obj/obj_io.hpp"
#include "morf/merge/comparison_session.hpp"
#include "test_support.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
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
