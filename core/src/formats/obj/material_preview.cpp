// morf - core/src/formats/obj/material_preview.cpp
#include "morf/formats/obj/material_preview.hpp"

#include <limits>
#include <ostream>
#include <unordered_map>
#include <unordered_set>

namespace Morf {
    namespace {
        constexpr MaterialColor neutral{0.72f, 0.72f, 0.72f};
        constexpr std::size_t noMatch = std::numeric_limits<std::size_t>::max();
    } // namespace

    MaterialPreview::MaterialPreview(const MaterialLibrary& library, const FaceNames& names,
                                     const std::array<const DeltaSources*, 2>& sources, std::ostream& diagnostics)
        : MaterialPreview(Libraries{&library, &library, &library}, names, sources, diagnostics) {}

    MaterialPreview::MaterialPreview(const Libraries& libraries, const FaceNames& names,
                                     const std::array<const DeltaSources*, 2>& sources, std::ostream& diagnostics) {
        std::unordered_map<const MaterialLibrary*, std::unordered_set<std::string>> warnedByLibrary;
        for (std::size_t side = 0; side < names.size(); ++side) {
            auto& colors = colors_[side];
            const auto* library = libraries[side];
            if (!library) {
                colors.assign(names[side].size(), neutral);
                continue;
            }
            auto& warned = warnedByLibrary[library];
            colors.reserve(names[side].size());
            for (const auto& name : names[side]) {
                auto material = library->colors.find(name);
                if (material == library->colors.end()) {
                    colors.push_back(neutral);
                    if (!name.empty() && warned.insert(name).second)
                        diagnostics << "WARNING: Material '" << name
                                    << "' has no diffuse color in the preview library.\n";
                } else {
                    colors.push_back(material->second);
                }
            }
        }

        for (std::size_t side = 0; side < sources.size(); ++side) {
            if (!sources[side]) continue;
            auto& matches = commonTargetFaces_[side];
            matches.resize(names[0].size(), noMatch);
            const auto& delta = *sources[side];
            for (std::size_t face = 0; face < delta.commonBase.size(); ++face)
                matches.at(delta.commonBase[face]) = delta.commonTarget.at(face);
        }
    }

    MaterialColor MaterialPreview::color(ModelSide side, std::size_t sourceFace) const {
        return colors_[static_cast<std::size_t>(side)].at(sourceFace);
    }

    MaterialColor MaterialPreview::commonColor(ModelSide side, std::size_t baseSourceFace) const {
        if (side != ModelSide::Base) {
            const auto& matches = commonTargetFaces_[static_cast<std::size_t>(side) - 1];
            if (!matches.empty() && matches.at(baseSourceFace) != noMatch) return color(side, matches[baseSourceFace]);
        }
        return color(ModelSide::Base, baseSourceFace);
    }
} // namespace Morf
