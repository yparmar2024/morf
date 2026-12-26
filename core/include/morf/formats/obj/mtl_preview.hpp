/* morf - core/include/morf/formats/obj/mtl_preview.hpp
 * Read diffuse preview colors from Wavefront MTL libraries.
 */
#pragma once

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace Morf {
    struct MaterialColor {
            float r = 0.0f;
            float g = 0.0f;
            float b = 0.0f;
    };

    struct MaterialLibrary {
            std::unordered_map<std::string, MaterialColor> colors;
            std::unordered_map<std::string, std::filesystem::path> diffuseMaps;
            std::vector<std::string> warnings;
    };

    MaterialLibrary readMaterialLibrary(const std::filesystem::path& path);
} // namespace Morf
