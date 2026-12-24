/* morf - core/include/morf/geometry/mesh.hpp
 * Polygon mesh used for comparison and rendering.
 */
#pragma once
#include "morf/geometry/mesh_annotation.hpp"

#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace Morf {
    class PolygonMesh {
        private:
            std::vector<MeshAnnotation> annotations;
            std::vector<std::array<float, 3>> vertices;
            std::vector<std::vector<std::size_t>> faces;

        public:
            const std::vector<MeshAnnotation>& getAnnotations() const { return annotations; }
            const std::vector<std::array<float, 3>>& getVertices() const { return vertices; }
            const std::vector<std::vector<std::size_t>>& getFaces() const { return faces; }

            void annotate(MeshAnnotation::Kind kind, std::string text) {
                annotations.push_back({kind, std::move(text), vertices.size(), faces.size()});
            }

            void addVertex(const std::array<float, 3>& v) { vertices.push_back(v); }
            void addFace(std::vector<std::size_t> f) { faces.push_back(std::move(f)); }

            std::vector<std::vector<std::size_t>> getCanonicalForm() const;
    };
} // namespace Morf
