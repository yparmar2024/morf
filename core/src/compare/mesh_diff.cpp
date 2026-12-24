// morf - core/src/compare/mesh_diff.cpp
#include "morf/compare/mesh_diff.hpp"
#include "morf/performance/timing.hpp"

#include <cstddef>
#include <utility>
#include <vector>

namespace Morf {
    Delta MeshDiff::computeDelta(const PolygonMesh& base, const PolygonMesh& target, DeltaSources* sources) {
        ScopedPhase phase("Compare models");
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
        auto baseCanon = base.getCanonicalFaces();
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
} // namespace Morf
