/* morf - cli/include/command/diff.hpp
 * Diff command specific logic
 */
#pragma once
#include <array>
#include <string>

namespace Morf {
    class Diff {
        public:
            static int run(const std::string& baseFilePath, const std::string& targetFilePath, bool benchmark = false,
                           const std::string& mtlPath = "", const std::array<std::string, 2>& sidecarSourcePaths = {});
    };
} // namespace Morf
