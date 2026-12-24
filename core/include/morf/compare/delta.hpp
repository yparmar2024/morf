/* morf - core/include/morf/compare/delta.hpp
 * Delta object structure for changes
 */
#pragma once
#include <cstddef>
#include <vector>

namespace Morf {
    // Ordinals in the original face arrays, aligned with the corresponding Delta lists.
    struct DeltaSources {
            std::vector<std::size_t> commonBase;
            std::vector<std::size_t> commonTarget;
            std::vector<std::size_t> added;
            std::vector<std::size_t> removed;
    };

    struct Delta {
            std::vector<std::vector<std::size_t>> common;  // Uses base indices
            std::vector<std::vector<std::size_t>> added;   // Uses target indices
            std::vector<std::vector<std::size_t>> removed; // Uses base indices
    };
} // namespace Morf