// morf - cli/src/command/diff.cpp
#include "command/diff.hpp"
#include "command/load_models.hpp"
#include "morf/compare/mesh_diff.hpp"
#include "morf/formats/obj/material_preview.hpp"
#include "morf/geometry/mesh.hpp"
#include "morf/merge/comparison_session.hpp"
#include "morf/viewer/viewer.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <vector>

namespace Morf {
    int Diff::run(const std::string& baseFilePath, const std::string& targetFilePath, bool benchmark,
                  const std::string& mtlPath, const std::array<std::string, 2>& sidecarSourcePaths) {
        const auto libraries = loadPreviewLibraries(
            mtlPath, {sidecarSourcePaths[0].empty() ? baseFilePath : sidecarSourcePaths[0], std::nullopt,
                      sidecarSourcePaths[1].empty() ? targetFilePath : sidecarSourcePaths[1]});
        if (!std::filesystem::exists(baseFilePath)) {
            throw std::runtime_error("Base file '" + baseFilePath + "' does not exist.");
        }
        if (!std::filesystem::exists(targetFilePath)) {
            throw std::runtime_error("Target file '" + targetFilePath + "' does not exist.");
        }

        const bool hasPreview = libraries.hasAny();
        const bool hasTextures = libraries.hasAnyDiffuseMaps();
        MaterialPreview::FaceNames names;
        MaterialPreview::FaceTexCoordsBySide texCoords;
        const std::array<std::vector<std::string>*, 2> faceNames = {hasPreview ? &names[0] : nullptr,
                                                                    hasPreview ? &names[2] : nullptr};
        const std::array<FaceTexCoords*, 2> faceTexCoords = {hasTextures ? &texCoords[0] : nullptr,
                                                             hasTextures ? &texCoords[2] : nullptr};
        const auto [baseModel, targetModel] = loadObjModels(std::array{baseFilePath, targetFilePath},
                                                            {"Base model", "Target model"}, faceNames, faceTexCoords);
        DeltaSources sources;
        auto* tracked = hasPreview ? &sources : nullptr;
        Delta delta = MeshDiff::computeDelta(baseModel, targetModel, tracked);
        std::optional<MaterialPreview> preview;
        if (hasPreview) {
            preview.emplace(libraries.bySide, names, std::array<const DeltaSources*, 2>{nullptr, tracked}, std::cerr);
            if (hasTextures) preview->setFaceTexCoords(std::move(texCoords));
        }

        Viewer viewer;
        const std::array<const std::vector<std::array<float, 3>>*, 3> verticePtrs = {
            &baseModel.getVertices(), &baseModel.getVertices(), &targetModel.getVertices()};
        const std::array<const std::vector<std::vector<std::size_t>>*, 6> indicePtrs = {
            nullptr, nullptr, nullptr, &delta.common, &delta.added, &delta.removed};

        ComparisonSession session(verticePtrs, indicePtrs, "diff", {nullptr, tracked});
        if (benchmark) return 0;
        viewer.run(session, preview ? &*preview : nullptr);

        return 0;
    }
} // namespace Morf
