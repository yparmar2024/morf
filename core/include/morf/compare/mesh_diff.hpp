/* morf - core/include/morf/compare/mesh_diff.hpp
 * Engine for computing deltas
 */
#pragma once
#include "morf/compare/delta.hpp"
#include "morf/geometry/mesh.hpp"

#include <utility>

namespace Morf {
    class MeshDiff {
        public:
            static Delta computeDelta(const PolygonMesh& base, const PolygonMesh& target);
            // Returns the base-to-ours and base-to-theirs deltas in that order.
            static std::pair<Delta, Delta> computeMergeDeltas(const PolygonMesh& base, const PolygonMesh& ours,
                                                              const PolygonMesh& theirs);
    };
} // namespace Morf
