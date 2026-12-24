#pragma once

#include <cstddef>
#include <string>

namespace Morf {
    // Sparse source records. Counts locate a record between vertices/faces without
    // storing strings on every polygon or affecting geometric comparison.
    struct MeshAnnotation {
            enum class Kind { Comment, Object, Groups };
            Kind kind = Kind::Comment;
            std::string text;
            std::size_t vertexCount = 0;
            std::size_t faceCount = 0;
            bool operator==(const MeshAnnotation& other) const {
                return kind == other.kind && text == other.text && vertexCount == other.vertexCount &&
                       faceCount == other.faceCount;
            }
    };
} // namespace Morf
