// morf - cli/src/command/merge.cpp
#include "command/load_models.hpp"
#include "command/merge.hpp"
#include "morf/compare/mesh_diff.hpp"
#include "morf/formats/obj/material_preview.hpp"
#include "morf/formats/obj/obj_io.hpp"
#include "morf/geometry/mesh.hpp"
#include "morf/merge/comparison_session.hpp"
#include "morf/viewer/viewer.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace Morf {
    static void checkPreviewOutput(const std::vector<std::filesystem::path>& previewPaths,
                                   const std::string& outputPath) {
        for (const auto& mtlPath : previewPaths) {
            if (mtlPath.empty()) continue;
            std::error_code error;
            if (std::filesystem::equivalent(mtlPath, outputPath, error))
                throw std::runtime_error("The merge output and preview library refer to the same file.");
            if (error)
                throw std::runtime_error(
                    "Could not verify that the merge output and preview library are separate files: " +
                    error.message());
        }
    }

    int Merge::run(const std::string& baseFilePath, const std::string& ourFilePath, const std::string& theirFilePath,
                   const std::string& outputFilePath, bool benchmark, const std::string& mtlPath,
                   const std::array<std::string, 3>& sidecarSourcePaths) {
        const auto libraries =
            loadPreviewLibraries(mtlPath, {sidecarSourcePaths[0].empty() ? baseFilePath : sidecarSourcePaths[0],
                                           sidecarSourcePaths[1].empty() ? ourFilePath : sidecarSourcePaths[1],
                                           sidecarSourcePaths[2].empty() ? theirFilePath : sidecarSourcePaths[2]});
        if (!std::filesystem::exists(baseFilePath)) {
            throw std::runtime_error("Base file '" + baseFilePath + "' does not exist.");
        }
        if (!std::filesystem::exists(ourFilePath)) {
            throw std::runtime_error("Our file '" + ourFilePath + "' does not exist.");
        }
        if (!std::filesystem::exists(theirFilePath)) {
            throw std::runtime_error("Their file '" + theirFilePath + "' does not exist.");
        }

        const auto& outputPath = outputFilePath.empty() ? ourFilePath : outputFilePath;
        if (!benchmark) checkPreviewOutput(libraries.paths, outputPath);

        const bool hasPreview = libraries.hasAny();
        const bool hasTextures = libraries.hasAnyDiffuseMaps();
        MaterialPreview::FaceNames names;
        MaterialPreview::FaceTexCoordsBySide texCoords;
        const std::array<std::vector<std::string>*, 3> faceNames = {
            hasPreview ? &names[0] : nullptr, hasPreview ? &names[1] : nullptr, hasPreview ? &names[2] : nullptr};
        const std::array<FaceTexCoords*, 3> faceTexCoords = {hasTextures ? &texCoords[0] : nullptr,
                                                             hasTextures ? &texCoords[1] : nullptr,
                                                             hasTextures ? &texCoords[2] : nullptr};
        const auto [baseModel, ourModel, theirModel] =
            loadObjModels(std::array{baseFilePath, ourFilePath, theirFilePath},
                          {"Base model", "Our model", "Their model"}, faceNames, faceTexCoords);
        const bool trackSources = hasPreview || !benchmark;
        DeltaSources ourSources, theirSources;
        const std::array<const DeltaSources*, 2> tracked = {trackSources ? &ourSources : nullptr,
                                                            trackSources ? &theirSources : nullptr};
        const auto [ourDelta, theirDelta] =
            MeshDiff::computeMergeDeltas(baseModel, ourModel, theirModel, trackSources ? &ourSources : nullptr,
                                         trackSources ? &theirSources : nullptr);
        std::optional<MaterialPreview> preview;
        if (hasPreview) {
            preview.emplace(libraries.bySide, names, tracked, std::cerr);
            if (hasTextures) preview->setFaceTexCoords(std::move(texCoords));
        }

        Viewer viewer;
        const std::array<const std::vector<std::array<float, 3>>*, 3> verticePtrs = {
            &baseModel.getVertices(), &ourModel.getVertices(), &theirModel.getVertices()};
        const std::array<const std::vector<std::vector<std::size_t>>*, 6> indicePtrs = {
            &ourDelta.common,   &ourDelta.added,   &ourDelta.removed,
            &theirDelta.common, &theirDelta.added, &theirDelta.removed};

        ComparisonSession session(verticePtrs, indicePtrs, "merge", tracked);
        if (benchmark) return 0;
        if (!viewer.run(session, preview ? &*preview : nullptr))
            throw std::runtime_error("Merge canceled; no output was saved.");

        if (session.isResolved()) {
            const auto model = ObjIO::merge(session, baseModel, ourModel, theirModel, tracked);
            checkPreviewOutput(libraries.paths, outputPath);
            ObjIO::write(outputPath, model);
        } else {
            throw std::runtime_error("Merge aborted with " + std::to_string(session.getTotalConflicts()) +
                                     " conflicts left unresolved.");
        }

        return 0;
    }
} // namespace Morf
