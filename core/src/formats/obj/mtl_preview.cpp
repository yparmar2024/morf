// morf - core/src/formats/obj/mtl_preview.cpp
#include "morf/formats/obj/mtl_preview.hpp"
#include "morf/io/mapped_file.hpp"

#include <cmath>
#include <cstddef>
#include <istream>
#include <locale>
#include <streambuf>
#include <string>
#include <string_view>
#include <unordered_set>

namespace Morf {
    namespace {
        class ViewBuffer : public std::streambuf {
            public:
                explicit ViewBuffer(std::string_view view) {
                    // streambuf's get area requires char*, but this buffer only exposes reads.
                    if (!view.empty()) {
                        auto* begin = const_cast<char*>(view.data());
                        setg(begin, begin, begin + view.size());
                    }
                }
        };

        std::string_view stripComment(std::string_view line) {
            bool inQuotes = false;
            for (std::size_t i = 0; i < line.size(); ++i) {
                if (line[i] == '"') {
                    inQuotes = !inQuotes;
                } else if (line[i] == '#' && !inQuotes) {
                    return line.substr(0, i);
                }
            }
            return line;
        }

        std::string_view trimWhitespace(std::string_view view, const std::ctype<char>& whitespace) {
            std::size_t start = 0;
            while (start < view.size() && whitespace.is(std::ctype_base::space, view[start])) ++start;
            std::size_t end = view.size();
            while (end > start && whitespace.is(std::ctype_base::space, view[end - 1])) --end;
            return view.substr(start, end - start);
        }

        std::string_view takeToken(std::string_view& input, const std::ctype<char>& whitespace) {
            std::size_t start = 0;
            while (start < input.size() && whitespace.is(std::ctype_base::space, input[start])) ++start;
            input.remove_prefix(start);
            std::size_t length = 0;
            while (length < input.size() && !whitespace.is(std::ctype_base::space, input[length])) ++length;
            const auto token = input.substr(0, length);
            input.remove_prefix(length);
            return token;
        }

        std::string formatWarning(const std::string& filePath, std::size_t lineNumber, const std::string& message) {
            return "MTL warning in '" + filePath + "' at line " + std::to_string(lineNumber) + ": " + message;
        }

        bool isValidChannel(float value) { return std::isfinite(value) && value >= 0.0f && value <= 1.0f; }

        bool parseRgbColor(std::string_view args, MaterialColor& color) {
            ViewBuffer buffer(args);
            std::istream stream(&buffer);
            stream.imbue(std::locale::classic());
            float r = 0.0f;
            float g = 0.0f;
            float b = 0.0f;
            if (!(stream >> r >> g >> b)) return false;
            stream >> std::ws;
            if (!stream.eof()) return false;
            if (!isValidChannel(r) || !isValidChannel(g) || !isValidChannel(b)) return false;
            color = {r, g, b};
            return true;
        }
    } // namespace

    MaterialLibrary readMaterialLibrary(const std::filesystem::path& path) {
        const std::string filePath = path.string();
        MappedFile file(filePath);
        MaterialLibrary library;
        std::unordered_set<std::string> seenMaterials;
        std::string currentMaterial;
        bool skipBlock = false;
        std::string_view line;
        std::size_t lineNumber = 0;
        const auto& whitespace = std::use_facet<std::ctype<char>>(std::locale::classic());

        while (file.readLine(line)) {
            ++lineNumber;
            line = stripComment(line);
            const auto keyword = takeToken(line, whitespace);
            if (keyword.empty()) continue;

            if (keyword == "newmtl") {
                const auto name = trimWhitespace(line, whitespace);
                if (name.empty()) {
                    currentMaterial.clear();
                    skipBlock = true;
                    library.warnings.push_back(formatWarning(filePath, lineNumber, "missing material name."));
                    continue;
                }
                std::string materialName(name);
                if (!seenMaterials.insert(materialName).second) {
                    currentMaterial.clear();
                    skipBlock = true;
                    library.warnings.push_back(
                        formatWarning(filePath, lineNumber, "duplicate material definition '" + materialName + "'."));
                    continue;
                }
                currentMaterial = std::move(materialName);
                skipBlock = false;
            } else if (keyword == "Kd") {
                if (skipBlock) continue;
                if (currentMaterial.empty()) {
                    library.warnings.push_back(formatWarning(filePath, lineNumber, "Kd defined before newmtl."));
                    continue;
                }
                MaterialColor color;
                if (!parseRgbColor(line, color)) {
                    library.warnings.push_back(
                        formatWarning(filePath, lineNumber, "malformed Kd color for '" + currentMaterial + "'."));
                    continue;
                }
                if (library.colors.find(currentMaterial) != library.colors.end()) {
                    library.warnings.push_back(
                        formatWarning(filePath, lineNumber, "duplicate Kd definition for '" + currentMaterial + "'."));
                    continue;
                }
                library.colors.emplace(currentMaterial, color);
            } else if (keyword == "map_Kd") {
                if (skipBlock) continue;
                if (currentMaterial.empty()) {
                    library.warnings.push_back(formatWarning(filePath, lineNumber, "map_Kd defined before newmtl."));
                    continue;
                }
                auto rawPath = trimWhitespace(line, whitespace);
                if (rawPath.size() >= 2 && rawPath.front() == '"' && rawPath.back() == '"') {
                    rawPath.remove_prefix(1);
                    rawPath.remove_suffix(1);
                }
                if (rawPath.empty()) {
                    library.warnings.push_back(
                        formatWarning(filePath, lineNumber, "missing map_Kd path for '" + currentMaterial + "'."));
                    continue;
                }
                if (library.diffuseMaps.find(currentMaterial) != library.diffuseMaps.end()) {
                    library.warnings.push_back(formatWarning(
                        filePath, lineNumber, "duplicate map_Kd definition for '" + currentMaterial + "'."));
                    continue;
                }
                std::filesystem::path mapPath(rawPath);
                if (mapPath.is_relative() && !path.parent_path().empty()) mapPath = path.parent_path() / mapPath;
                // Preserve the joined path so the OS resolves symlinks before '..' segments.
                library.diffuseMaps.emplace(currentMaterial, std::move(mapPath));
            }
        }

        return library;
    }
} // namespace Morf
