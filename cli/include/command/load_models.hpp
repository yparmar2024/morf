#pragma once
#include "morf/formats/obj/mtl_preview.hpp"
#include "morf/formats/obj/obj_io.hpp"
#include "morf/performance/timing.hpp"

#include <array>
#include <cstddef>
#include <future>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>

namespace Morf {
    inline std::optional<MaterialLibrary> loadPreviewLibrary(const std::string& path) {
        if (path.empty()) return std::nullopt;
        auto library = readMaterialLibrary(path);
        for (const auto& warning : library.warnings) std::cerr << "WARNING: " << warning << '\n';
        return library;
    }

    template <std::size_t Count>
    std::array<PolygonMesh, Count> loadObjModels(const std::array<std::string, Count>& paths,
                                                 const std::array<const char*, Count>& labels,
                                                 const std::array<std::vector<std::string>*, Count>& faceNames = {}) {
        // Futures wait for their workers on exit, so the worker outputs must outlive them.
        std::array<std::ostringstream, Count> diagnostics;
        std::array<PhaseTimings::WorkerPhases, Count> workerPhases;
        const bool timingEnabled = PhaseTimings::isActive();
        ScopedPhase loading("Load OBJ inputs (wall)");
        std::array<std::future<PolygonMesh>, Count> loads;
        for (std::size_t i = 0; i < Count; ++i) {
            loads[i] = std::async(std::launch::async, [&paths, &diagnostics, &workerPhases, timingEnabled,
                                                       label = labels[i], names = faceNames[i], i] {
                PhaseTimings timings(timingEnabled, workerPhases[i]);
                ScopedPhase phase(label);
                return ObjIO::convert(ObjIO::parse(paths[i], diagnostics[i], names));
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
