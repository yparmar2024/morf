// morf - core/include/morf/formats/obj/material_preview.hpp
#pragma once

#include "morf/compare/delta.hpp"
#include "morf/formats/obj/mtl_preview.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <iosfwd>
#include <vector>

namespace Morf {
    class ObjModel;

    enum class ModelSide { Base, Ours, Theirs };

    struct TexCoord {
            float u = 0.0f;
            float v = 0.0f;
    };

    struct FaceTexCoords {
            // 1-to-1 with accepted OBJ faces in conversion order.
            // Corners are cyclically rotated to match PolygonMesh::getCanonicalFaces()
            // (starting at the lexicographically smallest XYZ vertex).
            // Face i spans cornerVtIndices[offsets[i] .. offsets[i + 1]).
            // An entry of -1 indicates the face corner had no vt coordinate.
            std::vector<TexCoord> pool;
            std::vector<std::size_t> offsets;
            std::vector<int> cornerVtIndices;

            bool empty() const { return offsets.size() <= 1 || pool.empty(); }
            std::size_t faceCount() const { return offsets.empty() ? 0 : offsets.size() - 1; }
            bool hasFullFace(std::size_t sourceFace) const;
            std::size_t cornerCount(std::size_t sourceFace) const;
            TexCoord corner(std::size_t sourceFace, std::size_t cornerIndex) const;
    };

    FaceTexCoords extractFaceTexCoords(const ObjModel& model);

    class MaterialPreview {
        public:
            struct FaceRef {
                    ModelSide side = ModelSide::Base;
                    std::size_t sourceFace = 0;
            };

            using FaceNames = std::array<std::vector<std::string>, 3>;
            using FaceTexCoordsBySide = std::array<FaceTexCoords, 3>;
            using Libraries = std::array<const MaterialLibrary*, 3>;

        private:
            std::array<std::vector<MaterialColor>, 3> colors_;
            std::vector<std::filesystem::path> diffuseMapPaths_;
            std::array<std::vector<int>, 3> diffuseMapIndices_;
            FaceTexCoordsBySide texCoords_;
            std::array<std::vector<std::size_t>, 2> commonTargetFaces_;

        public:
            MaterialPreview(const MaterialLibrary& library, const FaceNames& names,
                            const std::array<const DeltaSources*, 2>& sources, std::ostream& diagnostics);
            MaterialPreview(const Libraries& libraries, const FaceNames& names,
                            const std::array<const DeltaSources*, 2>& sources, std::ostream& diagnostics);

            void setFaceTexCoords(FaceTexCoordsBySide texCoords);

            FaceRef commonFace(ModelSide side, std::size_t baseSourceFace) const;
            MaterialColor color(ModelSide side, std::size_t sourceFace) const;
            MaterialColor commonColor(ModelSide side, std::size_t baseSourceFace) const;

            bool hasAnyDiffuseMaps() const { return !diffuseMapPaths_.empty(); }
            const std::filesystem::path* diffuseMap(ModelSide side, std::size_t sourceFace) const;
            const std::filesystem::path* commonDiffuseMap(ModelSide side, std::size_t baseSourceFace) const;
            bool hasFaceTexCoords(ModelSide side, std::size_t sourceFace) const;
            const FaceTexCoords& faceTexCoords(ModelSide side) const {
                return texCoords_[static_cast<std::size_t>(side)];
            }
    };
} // namespace Morf
