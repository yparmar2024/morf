// morf - cli/src/command/merge.cpp
#include "command/load_models.hpp"
#include "command/merge.hpp"
#include "morf/compare/mesh_diff.hpp"
#include "morf/formats/obj/material_preview.hpp"
#include "morf/formats/obj/obj_io.hpp"
#include "morf/geometry/mesh.hpp"
#include "morf/merge/comparison_session.hpp"
#include "morf/viewer/viewer.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace Morf {
    static std::string getExtension(const std::string& filePath) {
        std::string ext = std::filesystem::path(filePath).extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        return ext;
    }

    static void checkPreviewOutput(const std::string& mtlPath, const std::string& outputPath) {
        if (mtlPath.empty()) return;
        std::error_code error;
        if (std::filesystem::equivalent(mtlPath, outputPath, error))
            throw std::runtime_error("The merge output and preview library refer to the same file.");
        if (error)
            throw std::runtime_error("Could not verify that the merge output and preview library are separate files: " +
                                     error.message());
    }

    int Merge::run(const std::string& baseFilePath, const std::string& ourFilePath, const std::string& theirFilePath,
                   const std::string& outputFilePath, bool benchmark, const std::string& mtlPath) {
        const auto library = loadPreviewLibrary(mtlPath);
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
        if (!benchmark) checkPreviewOutput(mtlPath, outputPath);

        // TODO: Parse extension and then the compute model based on that, create a Format Factory
        // For now, assume .obj file format
        MaterialPreview::FaceNames names;
        const std::array<std::vector<std::string>*, 3> faceNames = {
            library ? &names[0] : nullptr, library ? &names[1] : nullptr, library ? &names[2] : nullptr};
        const auto [baseModel, ourModel, theirModel] =
            loadObjModels(std::array{baseFilePath, ourFilePath, theirFilePath},
                          {"Base model", "Our model", "Their model"}, faceNames);
        DeltaSources ourSources, theirSources;
        const std::array<const DeltaSources*, 2> tracked = {library ? &ourSources : nullptr,
                                                            library ? &theirSources : nullptr};
        const auto [ourDelta, theirDelta] = MeshDiff::computeMergeDeltas(
            baseModel, ourModel, theirModel, library ? &ourSources : nullptr, library ? &theirSources : nullptr);
        std::optional<MaterialPreview> preview;
        if (library) preview.emplace(*library, names, tracked, std::cerr);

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
            auto [mergedVertices, mergedFaces] = session.getMergedGeometry();

            PolygonMesh model;
            model.reserve(mergedVertices.size(), mergedFaces.size());
            for (const auto& v : mergedVertices) model.addVertex(v);
            for (auto& f : mergedFaces) model.addFace(std::move(f));

            checkPreviewOutput(mtlPath, outputPath);
            ObjIO::write(outputPath, model);
        } else {
            throw std::runtime_error("Merge aborted with " + std::to_string(session.getTotalConflicts()) +
                                     " conflicts left unresolved.");
        }

        return 0;
    }
} // namespace Morf
