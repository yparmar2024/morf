/* morf - core/include/morf/formats/obj/obj_model.hpp
 * Model for .obj file format
 */
#pragma once
#include "morf/geometry/mesh_annotation.hpp"

#include <string>
#include <utility>
#include <vector>

namespace Morf {
    struct Vertex {
            float x, y, z;
    };

    struct VertexTexture {
            float u = 0.0f, v = 0.0f, w = 0.0f;
    };

    struct VertexNormal {
            float x, y, z;
    };

    struct VertexData {
            int vIdx = -1, vtIdx = -1, vnIdx = -1;
    };

    struct Face {
            std::vector<VertexData> vertexData;
    };

    struct Object {
            std::string name;
            std::vector<Face> faces;
    };

    class ObjModel {
        private:
            std::vector<MeshAnnotation> annotations;
            std::size_t faceCount = 0;
            std::vector<Vertex> vertices;
            std::vector<VertexTexture> textureVertices;
            std::vector<VertexNormal> normalVertices;
            std::vector<Object> objects;

        public:
            const std::vector<MeshAnnotation>& getAnnotations() const { return annotations; }
            const std::vector<Vertex>& getVertices() const { return vertices; }
            const std::vector<VertexTexture>& getTextureVertices() const { return textureVertices; }
            const std::vector<VertexNormal>& getNormalVertices() const { return normalVertices; }
            const std::vector<Object>& getObjects() const { return objects; }

            void annotate(MeshAnnotation::Kind kind, std::string text) {
                annotations.push_back({kind, std::move(text), vertices.size(), faceCount});
            }
            void addVertex(const Vertex& v) { vertices.push_back(v); }
            void addTextureVertex(const VertexTexture& vt) { textureVertices.push_back(vt); }
            void addNormalVertex(const VertexNormal& vn) { normalVertices.push_back(vn); }
            void addFace(Face f) {
                if (objects.empty()) {
                    Object object{"default", {}};
                    object.faces.push_back(std::move(f));
                    objects.push_back(std::move(object));
                } else {
                    objects.back().faces.push_back(std::move(f));
                }
                ++faceCount;
            }
            void addObject(Object o) {
                objects.push_back(std::move(o));
                try {
                    annotate(MeshAnnotation::Kind::Object, objects.back().name);
                } catch (...) {
                    objects.pop_back();
                    throw;
                }
                faceCount += objects.back().faces.size();
            }
    };
} // namespace Morf
