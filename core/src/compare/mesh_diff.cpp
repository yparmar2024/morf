// morf - core/src/compare/mesh_diff.cpp
#include "morf/compare/mesh_diff.hpp"
#include "morf/performance/timing.hpp"

#include <cstddef>
#include <utility>
#include <vector>

namespace Morf {
    static Delta compareWithBase(const PolygonMesh& base, std::vector<CanonicalFace> baseCanon,
                                 const PolygonMesh& target, DeltaSources* sources) {
        const auto isLess = [&](const std::vector<std::size_t>& baseFace,
                                const std::vector<std::array<float, 3>>& baseVertices,
                                const std::vector<std::size_t>& targetFace,
                                const std::vector<std::array<float, 3>>& targetVertices) -> bool {
            if (baseFace.size() != targetFace.size()) return baseFace.size() < targetFace.size();

            for (std::size_t i = 0; i < baseFace.size(); ++i) {
                if (baseVertices[baseFace[i]] < targetVertices[targetFace[i]]) return true;
                if (baseVertices[baseFace[i]] > targetVertices[targetFace[i]]) return false;
            }
            return false;
        };

        Delta delta;
        auto targetCanon = target.getCanonicalFaces();
        if (sources) *sources = {};
        const auto& bVerts = base.getVertices();
        const auto& tVerts = target.getVertices();

        std::size_t i = 0, j = 0;
        while (i < baseCanon.size() && j < targetCanon.size()) {
            auto& b = baseCanon[i].indices;
            auto& t = targetCanon[j].indices;

            if (isLess(b, bVerts, t, tVerts)) {
                delta.removed.push_back(std::move(b));
                if (sources) sources->removed.push_back(baseCanon[i].source);
                i++;
            } else if (isLess(t, tVerts, b, bVerts)) {
                delta.added.push_back(std::move(t));
                if (sources) sources->added.push_back(targetCanon[j].source);
                j++;
            } else {
                delta.common.push_back(std::move(b));
                if (sources) {
                    sources->commonBase.push_back(baseCanon[i].source);
                    sources->commonTarget.push_back(targetCanon[j].source);
                }
                i++;
                j++;
            }
        }
        for (; i < baseCanon.size(); ++i) {
            delta.removed.push_back(std::move(baseCanon[i].indices));
            if (sources) sources->removed.push_back(baseCanon[i].source);
        }
        for (; j < targetCanon.size(); ++j) {
            delta.added.push_back(std::move(targetCanon[j].indices));
            if (sources) sources->added.push_back(targetCanon[j].source);
        }

        return delta;
    }
    Delta MeshDiff::computeDelta(const PolygonMesh& base, const PolygonMesh& target, DeltaSources* sources) {
        ScopedPhase phase("Compare models");
        return compareWithBase(base, base.getCanonicalFaces(), target, sources);
    }

    std::pair<Delta, Delta> MeshDiff::computeMergeDeltas(const PolygonMesh& base, const PolygonMesh& ours,
                                                         const PolygonMesh& theirs, DeltaSources* ourSources,
                                                         DeltaSources* theirSources) {
        std::vector<CanonicalFace> baseCanon;
        std::pair<Delta, Delta> deltas;
        {
            ScopedPhase phase("Compare models");
            baseCanon = base.getCanonicalFaces();
            deltas.first = compareWithBase(base, baseCanon, ours, ourSources);
        }
        {
            ScopedPhase phase("Compare models");
            deltas.second = compareWithBase(base, std::move(baseCanon), theirs, theirSources);
        }
        return deltas;
    }
} // namespace Morf
