// morf - core/include/morf/formats/obj/material_preview.hpp
#pragma once

#include "morf/compare/delta.hpp"
#include "morf/formats/obj/mtl_preview.hpp"

#include <array>
#include <iosfwd>

namespace Morf {
    enum class ModelSide { Base, Ours, Theirs };

    class MaterialPreview {
        private:
            std::array<std::vector<MaterialColor>, 3> colors_;
            std::array<std::vector<std::size_t>, 2> commonTargetFaces_;

        public:
            using FaceNames = std::array<std::vector<std::string>, 3>;
            using Libraries = std::array<const MaterialLibrary*, 3>;

            MaterialPreview(const MaterialLibrary& library, const FaceNames& names,
                            const std::array<const DeltaSources*, 2>& sources, std::ostream& diagnostics);
            MaterialPreview(const Libraries& libraries, const FaceNames& names,
                            const std::array<const DeltaSources*, 2>& sources, std::ostream& diagnostics);

            MaterialColor color(ModelSide side, std::size_t sourceFace) const;
            MaterialColor commonColor(ModelSide side, std::size_t baseSourceFace) const;
    };
} // namespace Morf
