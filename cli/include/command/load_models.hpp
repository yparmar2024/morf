#pragma once
#include "morf/formats/obj/material_preview.hpp"
#include "morf/formats/obj/mtl_preview.hpp"
#include "morf/formats/obj/obj_io.hpp"
#include "morf/performance/timing.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace Morf {
    struct LoadedPreviewLibraries {
            std::vector<std::unique_ptr<MaterialLibrary>> owned;
            std::vector<std::filesystem::path> paths;
            MaterialPreview::Libraries bySide{};
            bool hasAny() const { return !owned.empty(); }
            bool hasAnyDiffuseMaps() const {
                for (const auto& library : owned) {
                    if (library && !library->diffuseMaps.empty()) return true;
                }
                return false;
            }
    };

    inline std::filesystem::path sidecarMtlPath(const std::filesystem::path& objPath) {
        std::filesystem::path sidecar = objPath;
        sidecar.replace_extension(".mtl");
        return sidecar;
    }

    inline bool sameParentDirectory(const std::filesystem::path& a, const std::filesystem::path& b) {
        if (a == b) return true;
        const auto dirA = a.empty() ? std::filesystem::path(".") : a;
        const auto dirB = b.empty() ? std::filesystem::path(".") : b;
        std::error_code equivError;
        return std::filesystem::equivalent(dirA, dirB, equivError) && !equivError;
    }

    inline LoadedPreviewLibraries
    loadPreviewLibraries(const std::string& explicitMtlPath,
                         const std::array<std::optional<std::string>, 3>& sidecarSourcePaths) {
        LoadedPreviewLibraries result;
        if (!explicitMtlPath.empty()) {
            auto library = std::make_unique<MaterialLibrary>(readMaterialLibrary(explicitMtlPath));
            for (const auto& warning : library->warnings) std::cerr << "WARNING: " << warning << '\n';
            const auto* pointer = library.get();
            result.owned.push_back(std::move(library));
            result.paths.emplace_back(explicitMtlPath);
            result.bySide = {pointer, pointer, pointer};
            return result;
        }

        std::vector<std::filesystem::path> failedPaths;
        for (std::size_t side = 0; side < sidecarSourcePaths.size(); ++side) {
            if (!sidecarSourcePaths[side]) continue;
            const auto sidecar = sidecarMtlPath(*sidecarSourcePaths[side]);
            std::error_code statusError;
            const auto entryStatus = std::filesystem::symlink_status(sidecar, statusError);
            if (statusError == std::errc::no_such_file_or_directory ||
                (!statusError && entryStatus.type() == std::filesystem::file_type::not_found)) {
                continue;
            }

            // Reuse an already-loaded library only when both sides resolve to the same file
            // in the same directory, so relative map_Kd paths stay anchored to each MTL's directory.
            const MaterialLibrary* existing = nullptr;
            for (std::size_t i = 0; i < result.paths.size(); ++i) {
                std::error_code equivError;
                const bool sameFile =
                    sidecar == result.paths[i] ||
                    (std::filesystem::equivalent(sidecar, result.paths[i], equivError) && !equivError);
                if (sameFile && sameParentDirectory(sidecar.parent_path(), result.paths[i].parent_path())) {
                    existing = result.owned[i].get();
                    break;
                }
            }
            if (existing) {
                result.bySide[side] = existing;
                continue;
            }

            bool alreadyFailed = false;
            for (const auto& failed : failedPaths) {
                if (sidecar == failed) {
                    alreadyFailed = true;
                    break;
                }
            }
            if (alreadyFailed) continue;

            if (statusError) {
                std::cerr << "WARNING: Could not inspect sidecar material library '" << sidecar.string()
                          << "': " << statusError.message() << '\n';
                failedPaths.push_back(sidecar);
                continue;
            }

            try {
                // Implicit sidecars are best-effort; a caught open/map error must not mark the command failed.
                MaterialLibrary parsed;
                {
                    PhaseTimings suppress(false);
                    parsed = readMaterialLibrary(sidecar);
                }
                auto library = std::make_unique<MaterialLibrary>(std::move(parsed));
                for (const auto& warning : library->warnings) std::cerr << "WARNING: " << warning << '\n';
                const auto* pointer = library.get();
                result.owned.push_back(std::move(library));
                result.paths.push_back(sidecar);
                result.bySide[side] = pointer;
            } catch (const std::exception& error) {
                std::cerr << "WARNING: Could not read sidecar material library '" << sidecar.string()
                          << "': " << error.what() << '\n';
                failedPaths.push_back(sidecar);
            }
        }
        return result;
    }

    template <std::size_t Count>
    std::array<PolygonMesh, Count> loadObjModels(const std::array<std::string, Count>& paths,
                                                 const std::array<const char*, Count>& labels,
                                                 const std::array<std::vector<std::string>*, Count>& faceNames = {},
                                                 const std::array<FaceTexCoords*, Count>& faceTexCoords = {}) {
        // Futures wait for their workers on exit, so the worker outputs must outlive them.
        std::array<std::ostringstream, Count> diagnostics;
        std::array<PhaseTimings::WorkerPhases, Count> workerPhases;
        const bool timingEnabled = PhaseTimings::isActive();
        ScopedPhase loading("Load OBJ inputs (wall)");
        std::array<std::future<PolygonMesh>, Count> loads;
        for (std::size_t i = 0; i < Count; ++i) {
            loads[i] =
                std::async(std::launch::async, [&paths, &diagnostics, &workerPhases, timingEnabled, label = labels[i],
                                                names = faceNames[i], texCoords = faceTexCoords[i], i] {
                    PhaseTimings timings(timingEnabled, workerPhases[i]);
                    ScopedPhase phase(label);
                    const auto parsed = ObjIO::parse(paths[i], diagnostics[i], names);
                    if (texCoords) *texCoords = extractFaceTexCoords(parsed);
                    return ObjIO::convert(parsed);
                });
        }

        // Report warnings and propagate errors in input order.
        std::array<PolygonMesh, Count> models;
        for (std::size_t i = 0; i < Count; ++i) {
            if (timingEnabled) {
                loads[i].wait();
                PhaseTimings::collectWorker(workerPhases[i]);
            }
            models[i] = loads[i].get();
            const auto warnings = diagnostics[i].str();
            if (!warnings.empty()) std::cerr << warnings;
        }
        return models;
    }
} // namespace Morf
