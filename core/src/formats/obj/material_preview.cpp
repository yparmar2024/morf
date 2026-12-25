// morf - core/src/formats/obj/material_preview.cpp
#include "morf/formats/obj/material_preview.hpp"
#include "morf/formats/obj/obj_model.hpp"

#include <algorithm>
#include <limits>
#include <ostream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace Morf {
    namespace {
        constexpr MaterialColor neutral{0.72f, 0.72f, 0.72f};
        constexpr std::size_t noMatch = std::numeric_limits<std::size_t>::max();
    } // namespace

    bool FaceTexCoords::hasFullFace(std::size_t sourceFace) const {
        if (sourceFace + 1 >= offsets.size()) return false;
        const std::size_t begin = offsets[sourceFace];
        const std::size_t end = offsets[sourceFace + 1];
        if (end - begin < 3) return false;
        for (std::size_t i = begin; i < end; ++i) {
            const int idx = cornerVtIndices[i];
            if (idx < 0 || static_cast<std::size_t>(idx) >= pool.size()) return false;
        }
        return true;
    }

    std::size_t FaceTexCoords::cornerCount(std::size_t sourceFace) const {
        if (sourceFace + 1 >= offsets.size()) return 0;
        return offsets[sourceFace + 1] - offsets[sourceFace];
    }

    TexCoord FaceTexCoords::corner(std::size_t sourceFace, std::size_t cornerIndex) const {
        const int vtIdx = cornerVtIndices.at(offsets.at(sourceFace) + cornerIndex);
        return pool.at(static_cast<std::size_t>(vtIdx));
    }

    FaceTexCoords extractFaceTexCoords(const ObjModel& model) {
        FaceTexCoords result;
        const auto& textureVertices = model.getTextureVertices();
        if (textureVertices.empty()) return result;

        std::size_t faceCount = 0;
        std::size_t cornerCount = 0;
        for (const auto& object : model.getObjects()) {
            faceCount += object.faces.size();
            for (const auto& face : object.faces) cornerCount += face.vertexData.size();
        }
        if (faceCount == 0) return result;

        result.pool.reserve(textureVertices.size());
        for (const auto& vt : textureVertices) result.pool.push_back({vt.u, vt.v});

        const auto& vertices = model.getVertices();
        result.offsets.reserve(faceCount + 1);
        result.cornerVtIndices.reserve(cornerCount);
        result.offsets.push_back(0);
        for (const auto& object : model.getObjects()) {
            for (const auto& face : object.faces) {
                const auto& corners = face.vertexData;
                std::size_t start = 0;
                if (!corners.empty() && !vertices.empty()) {
                    bool validVerts = true;
                    for (const auto& corner : corners) {
                        if (corner.vIdx < 0 || static_cast<std::size_t>(corner.vIdx) >= vertices.size()) {
                            validVerts = false;
                            break;
                        }
                    }
                    if (validVerts) {
                        // Match PolygonMesh::getCanonicalFaces() cyclic rotation so corner UVs
                        // stay aligned with canonicalized Delta/ComparisonSession face contours.
                        auto minIter = std::min_element(corners.begin(), corners.end(),
                                                        [&vertices](const VertexData& a, const VertexData& b) {
                                                            const auto& vA = vertices[static_cast<std::size_t>(a.vIdx)];
                                                            const auto& vB = vertices[static_cast<std::size_t>(b.vIdx)];
                                                            if (vA.x != vB.x) return vA.x < vB.x;
                                                            if (vA.y != vB.y) return vA.y < vB.y;
                                                            return vA.z < vB.z;
                                                        });
                        start = static_cast<std::size_t>(minIter - corners.begin());
                    }
                }
                for (std::size_t i = 0; i < corners.size(); ++i)
                    result.cornerVtIndices.push_back(corners[(start + i) % corners.size()].vtIdx);
                result.offsets.push_back(result.cornerVtIndices.size());
            }
        }
        return result;
    }

    MaterialPreview::MaterialPreview(const MaterialLibrary& library, const FaceNames& names,
                                     const std::array<const DeltaSources*, 2>& sources, std::ostream& diagnostics)
        : MaterialPreview(Libraries{&library, &library, &library}, names, sources, diagnostics) {}

    MaterialPreview::MaterialPreview(const Libraries& libraries, const FaceNames& names,
                                     const std::array<const DeltaSources*, 2>& sources, std::ostream& diagnostics) {
        std::unordered_map<const MaterialLibrary*, std::unordered_set<std::string>> warnedByLibrary;
        std::unordered_map<std::string, int> mapPathToIndex;
        for (std::size_t side = 0; side < names.size(); ++side) {
            auto& colors = colors_[side];
            auto& mapIndices = diffuseMapIndices_[side];
            const auto* library = libraries[side];
            if (!library) {
                colors.assign(names[side].size(), neutral);
                mapIndices.assign(names[side].size(), -1);
                continue;
            }
            auto& warned = warnedByLibrary[library];
            colors.reserve(names[side].size());
            mapIndices.reserve(names[side].size());
            for (const auto& name : names[side]) {
                const auto mapIt = library->diffuseMaps.find(name);
                if (mapIt != library->diffuseMaps.end()) {
                    const auto key = mapIt->second.string();
                    auto [it, inserted] = mapPathToIndex.emplace(key, static_cast<int>(diffuseMapPaths_.size()));
                    if (inserted) diffuseMapPaths_.push_back(mapIt->second);
                    mapIndices.push_back(it->second);
                } else {
                    mapIndices.push_back(-1);
                }

                const auto material = library->colors.find(name);
                if (material == library->colors.end()) {
                    colors.push_back(neutral);
                    if (mapIt == library->diffuseMaps.end() && !name.empty() && warned.insert(name).second)
                        diagnostics << "WARNING: Material '" << name
                                    << "' has no diffuse color in the preview library.\n";
                } else {
                    colors.push_back(material->second);
                }
            }
        }

        for (std::size_t side = 0; side < sources.size(); ++side) {
            if (!sources[side]) continue;
            auto& matches = commonTargetFaces_[side];
            matches.resize(names[0].size(), noMatch);
            const auto& delta = *sources[side];
            for (std::size_t face = 0; face < delta.commonBase.size(); ++face)
                matches.at(delta.commonBase[face]) = delta.commonTarget.at(face);
        }
    }

    void MaterialPreview::setFaceTexCoords(FaceTexCoordsBySide texCoords) { texCoords_ = std::move(texCoords); }

    MaterialPreview::FaceRef MaterialPreview::commonFace(ModelSide side, std::size_t baseSourceFace) const {
        if (side != ModelSide::Base) {
            const auto& matches = commonTargetFaces_[static_cast<std::size_t>(side) - 1];
            if (!matches.empty() && matches.at(baseSourceFace) != noMatch) return {side, matches[baseSourceFace]};
        }
        return {ModelSide::Base, baseSourceFace};
    }

    MaterialColor MaterialPreview::color(ModelSide side, std::size_t sourceFace) const {
        return colors_[static_cast<std::size_t>(side)].at(sourceFace);
    }

    MaterialColor MaterialPreview::commonColor(ModelSide side, std::size_t baseSourceFace) const {
        const auto ref = commonFace(side, baseSourceFace);
        return color(ref.side, ref.sourceFace);
    }

    const std::filesystem::path* MaterialPreview::diffuseMap(ModelSide side, std::size_t sourceFace) const {
        const int idx = diffuseMapIndices_[static_cast<std::size_t>(side)].at(sourceFace);
        if (idx < 0) return nullptr;
        return &diffuseMapPaths_[static_cast<std::size_t>(idx)];
    }

    const std::filesystem::path* MaterialPreview::commonDiffuseMap(ModelSide side, std::size_t baseSourceFace) const {
        const auto ref = commonFace(side, baseSourceFace);
        return diffuseMap(ref.side, ref.sourceFace);
    }

    bool MaterialPreview::hasFaceTexCoords(ModelSide side, std::size_t sourceFace) const {
        return texCoords_[static_cast<std::size_t>(side)].hasFullFace(sourceFace);
    }
} // namespace Morf
