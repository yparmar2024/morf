/* morf - core/include/morf/formats/obj/obj_io.hpp
 * Read, convert, and write OBJ models.
 */
#pragma once
#include "morf/formats/obj/obj_model.hpp"
#include "morf/geometry/mesh.hpp"

#include <array>
#include <iosfwd>
#include <string>

namespace Morf {
    class ComparisonSession;
    struct DeltaSources;
    class ObjIO {
        public:
            static ObjModel parse(const std::string& filePath);
            // When requested, collect one material name per accepted face in conversion order.
            static ObjModel parse(const std::string& filePath, std::ostream& diagnostics,
                                  std::vector<std::string>* faceMaterials = nullptr);
            static PolygonMesh convert(const ObjModel& model);
            static PolygonMesh merge(const ComparisonSession& session, const PolygonMesh& base, const PolygonMesh& ours,
                                     const PolygonMesh& theirs, const std::array<const DeltaSources*, 2>& sources = {});
            static void write(const std::string& filePath, const PolygonMesh& model);
    };
} // namespace Morf
