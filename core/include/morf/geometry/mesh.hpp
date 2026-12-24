/* morf - core/include/morf/geometry/mesh.hpp
 * Polygon mesh used for comparison and rendering.
 */
#pragma once
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace Morf {
    struct CanonicalFace {
            std::vector<std::size_t> indices;
            std::size_t source = 0;
    };

    class PolygonMesh {
        private:
            std::vector<std::array<float, 3>> vertices;
            std::vector<std::vector<std::size_t>> faces;

        public:
            const std::vector<std::array<float, 3>>& getVertices() const { return vertices; }
            const std::vector<std::vector<std::size_t>>& getFaces() const { return faces; }

            void reserve(std::size_t vertexCount, std::size_t faceCount) {
                vertices.reserve(vertexCount);
                faces.reserve(faceCount);
            }

            void addVertex(const std::array<float, 3>& v) { vertices.push_back(v); }
            void addFace(std::vector<std::size_t> f) { faces.push_back(std::move(f)); }

            std::vector<CanonicalFace> getCanonicalFaces() const;
            std::vector<std::vector<std::size_t>> getCanonicalForm() const;
    };
} // namespace Morf
