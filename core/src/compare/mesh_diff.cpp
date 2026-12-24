// morf - core/src/compare/mesh_diff.cpp
#include "morf/compare/mesh_diff.hpp"
#include "morf/performance/timing.hpp"

#include <cstddef>
#include <utility>
#include <vector>

namespace Morf {
    static Delta compareWithBase(const PolygonMesh& base, std::vector<std::vector<std::size_t>> baseCanon,
                                 const PolygonMesh& target) {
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
        auto targetCanon = target.getCanonicalForm();
        const auto& bVerts = base.getVertices();
        const auto& tVerts = target.getVertices();

        std::size_t i = 0, j = 0;
        while (i < baseCanon.size() && j < targetCanon.size()) {
            auto& b = baseCanon[i];
            auto& t = targetCanon[j];

            if (isLess(b, bVerts, t, tVerts)) {
                delta.removed.push_back(std::move(b));
                i++;
            } else if (isLess(t, tVerts, b, bVerts)) {
                delta.added.push_back(std::move(t));
                j++;
            } else {
                delta.common.push_back(std::move(b));
                i++;
                j++;
            }
        }
        while (i < baseCanon.size()) delta.removed.push_back(std::move(baseCanon[i++]));
        while (j < targetCanon.size()) delta.added.push_back(std::move(targetCanon[j++]));

        return delta;
    }

    Delta MeshDiff::computeDelta(const PolygonMesh& base, const PolygonMesh& target) {
        ScopedPhase phase("Compare models");
        return compareWithBase(base, base.getCanonicalForm(), target);
    }

    std::pair<Delta, Delta> MeshDiff::computeMergeDeltas(const PolygonMesh& base, const PolygonMesh& ours,
                                                         const PolygonMesh& theirs) {
        std::vector<std::vector<std::size_t>> baseCanon;
        std::pair<Delta, Delta> deltas;
        {
            ScopedPhase phase("Compare models");
            baseCanon = base.getCanonicalForm();
            // Each delta owns every base face in either common or removed.
            // Give the first comparison a copy and the second the original storage.
            deltas.first = compareWithBase(base, baseCanon, ours);
        }
        {
            ScopedPhase phase("Compare models");
            deltas.second = compareWithBase(base, std::move(baseCanon), theirs);
        }
        return deltas;
    }
} // namespace Morf
