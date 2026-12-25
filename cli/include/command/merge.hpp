/* morf - cli/include/command/merge.hpp
 * Merge command specific logic
 */
#pragma once
#include <array>
#include <string>

namespace Morf {
    class Merge {
        public:
            static int run(const std::string& baseFilePath, const std::string& ourFilePath,
                           const std::string& theirFilePath, const std::string& outputFilePath = "",
                           bool benchmark = false, const std::string& mtlPath = "",
                           const std::array<std::string, 3>& sidecarSourcePaths = {});
    };
} // namespace Morf
