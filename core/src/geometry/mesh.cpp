// morf - core/src/geometry/mesh.cpp
#include "morf/geometry/mesh.hpp"
#include "morf/performance/timing.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace Morf {
    std::vector<CanonicalFace> PolygonMesh::getCanonicalFaces() const {
        ScopedPhase phase("Canonicalize model");
        for (const auto& vertex : vertices)
            for (float coordinate : vertex)
                if (!std::isfinite(coordinate)) throw std::runtime_error("Non-finite model coordinate.");
        for (const auto& face : faces) {
            if (face.size() < 3) throw std::runtime_error("Face must have at least three vertices.");
            for (std::size_t index : face)
                if (index >= vertices.size()) throw std::runtime_error("Face index out of range.");
        }
        std::vector<CanonicalFace> canonicalFaces;
        canonicalFaces.reserve(faces.size());
        for (std::size_t source = 0; source < faces.size(); ++source) {
            auto& face = canonicalFaces.emplace_back(CanonicalFace{faces[source], source}).indices;
            auto minIter =
                std::min_element(face.begin(), face.end(), [this](const std::size_t& i, const std::size_t& j) -> bool {
                    const auto& vI = vertices[i];
                    const auto& vJ = vertices[j];

                    if (vI[0] != vJ[0]) return vI[0] < vJ[0];
                    if (vI[1] != vJ[1]) return vI[1] < vJ[1];
                    return vI[2] < vJ[2];
                });
            std::rotate(face.begin(), minIter, face.end());
        }

        std::sort(canonicalFaces.begin(), canonicalFaces.end(),
                  [this](const CanonicalFace& first, const CanonicalFace& second) -> bool {
                      const auto& a = first.indices;
                      const auto& b = second.indices;
                      if (a.size() != b.size()) return a.size() < b.size();
                      for (std::size_t i = 0; i < a.size(); ++i) {
                          const auto& vA = vertices[a[i]];
                          const auto& vB = vertices[b[i]];

                          if (vA[0] != vB[0]) return vA[0] < vB[0];
                          if (vA[1] != vB[1]) return vA[1] < vB[1];
                          if (vA[2] != vB[2]) return vA[2] < vB[2];
                      }
                      // Order coincident occurrences by authored position. Cross-model equality still compares XYZ.
                      return first.source < second.source;
                  });
        return canonicalFaces;
    }

    std::vector<std::vector<std::size_t>> PolygonMesh::getCanonicalForm() const {
        auto canonicalFaces = getCanonicalFaces();
        std::vector<std::vector<std::size_t>> indices;
        indices.reserve(canonicalFaces.size());
        for (auto& face : canonicalFaces) indices.push_back(std::move(face.indices));
        return indices;
    }
} // namespace Morf
