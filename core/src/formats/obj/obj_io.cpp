// morf - core/src/formats/obj/obj_io.cpp
#include "morf/formats/obj/obj_io.hpp"
#include "morf/io/mapped_file.hpp"
#include "morf/io/temporary_file.hpp"
#include "morf/performance/timing.hpp"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <istream>
#include <limits>
#include <locale>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace Morf {
    namespace {
        // Preserve formatted numeric extraction without copying the mapped line into a stringstream.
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

        // Records reference the number of vertices and faces already read. Replay
        // vertices first within each gap so every emitted face has valid indices.
        template <class VertexFn, class FaceFn, class AnnotationFn>
        void replay(const std::vector<MeshAnnotation>& annotations, std::size_t vertexCount, std::size_t faceCount,
                    VertexFn vertex, FaceFn face, AnnotationFn annotation) {
            std::size_t v = 0, f = 0;
            auto advance = [&](std::size_t vertices, std::size_t faces) {
                while (v < vertices) vertex(v++);
                while (f < faces) face(f++);
            };
            for (const auto& record : annotations) {
                advance(record.vertexCount, record.faceCount);
                annotation(record);
            }
            advance(vertexCount, faceCount);
        }

        bool parseIndex(std::string_view part, int& index) {
            // stoi accepts a leading '+', whereas from_chars only accepts a leading '-'.
            if (part.front() == '+') {
                part.remove_prefix(1);
                if (part.empty() || part.front() == '-') return false;
            }
            const auto result = std::from_chars(part.data(), part.data() + part.size(), index);
            return result.ec == std::errc{} && result.ptr == part.data() + part.size() && index != 0;
        }
    } // namespace

    ObjModel ObjIO::parse(const std::string& filePath) { return parse(filePath, std::cerr); }

    ObjModel ObjIO::parse(const std::string& filePath, std::ostream& diagnostics,
                          std::vector<std::string>* faceMaterials) {
        ScopedPhase phase("Parse OBJ (includes mapped reads)");
        ObjModel model;
        std::string activeMaterial;
        if (faceMaterials) faceMaterials->clear();
        MappedFile file(filePath);
        std::string_view line;
        std::size_t lineNumber = 0;
        const std::locale locale;
        const auto& whitespace = std::use_facet<std::ctype<char>>(locale);
        std::unordered_map<std::string, int> unknownKeywords;
        std::unordered_map<std::string, int> invalidArgs;

        while (file.readLine(line)) {
            ++lineNumber;
            // Inline comments must not be parsed as coordinates or face references.
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            const auto marker = line.find('#');
            const auto comment = marker == std::string_view::npos ? std::string_view{} : line.substr(marker);
            line = line.substr(0, marker);
            const auto invalidRecord = [&]() {
                return std::runtime_error("Invalid OBJ record in '" + filePath + "' at line " +
                                          std::to_string(lineNumber) + ".");
            };
            const auto keyword = takeToken(line, whitespace);
            if (keyword == "v" || keyword == "vt" || keyword == "vn") {
                ViewBuffer buffer(line);
                std::istream ss(&buffer);
                if (keyword == "v") {
                    float x, y, z;
                    if (!(ss >> x >> y >> z) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
                        throw invalidRecord();
                    model.addVertex({x, y, z});
                } else if (keyword == "vt") {
                    float u = 0.0f, v = 0.0f, w = 0.0f;
                    if (!(ss >> u)) throw invalidRecord();
                    ss >> std::ws;
                    if (!ss.eof()) {
                        if (!(ss >> v)) throw invalidRecord();
                        ss >> std::ws;
                        if (!ss.eof() && !(ss >> w)) throw invalidRecord();
                    }
                    if (!std::isfinite(u) || !std::isfinite(v) || !std::isfinite(w)) throw invalidRecord();
                    model.addTextureVertex({u, v, w});
                } else {
                    float x, y, z;
                    if (!(ss >> x >> y >> z) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
                        throw invalidRecord();
                    model.addNormalVertex({x, y, z});
                }
            } else if (keyword == "f") {
                Face face;
                face.vertexData.reserve(4);
                bool validFace = true;
                for (auto token = takeToken(line, whitespace); !token.empty(); token = takeToken(line, whitespace)) {
                    VertexData vData;
                    auto remaining = token;
                    int slot = 0;

                    while (!remaining.empty()) {
                        const auto separator = remaining.find('/');
                        const auto part = remaining.substr(0, separator);
                        if (slot >= 3 || (slot == 0 && part.empty())) {
                            validFace = false;
                            break;
                        }
                        if (!part.empty()) {
                            int raw;
                            if (!parseIndex(part, raw)) {
                                validFace = false;
                                break;
                            }

                            const std::size_t count = slot == 0   ? model.getVertices().size()
                                                      : slot == 1 ? model.getTextureVertices().size()
                                                                  : model.getNormalVertices().size();
                            // VertexData stores int indices; reject unrepresentable input.
                            if (count > static_cast<std::size_t>(std::numeric_limits<int>::max()))
                                throw invalidRecord();
                            const auto idx =
                                raw > 0 ? static_cast<long long>(raw) - 1 : static_cast<long long>(count) + raw;
                            if (idx < 0 || idx >= static_cast<long long>(count)) {
                                validFace = false;
                                break;
                            }
                            if (slot == 0)
                                vData.vIdx = static_cast<int>(idx);
                            else if (slot == 1)
                                vData.vtIdx = static_cast<int>(idx);
                            else
                                vData.vnIdx = static_cast<int>(idx);
                        }
                        ++slot;
                        if (separator == std::string_view::npos) break;
                        remaining.remove_prefix(separator + 1);
                    }
                    if (vData.vIdx < 0 || token.back() == '/') validFace = false;
                    if (validFace)
                        face.vertexData.push_back(vData);
                    else
                        break;
                }
                if (!validFace) {
                    invalidArgs["invalid vertex indices"]++;
                } else if (face.vertexData.size() < 3) {
                    invalidArgs["faces with less than 3 vertices"]++;
                } else {
                    float nx = 0.0f, ny = 0.0f, nz = 0.0f;
                    const auto& verts = model.getVertices();
                    const auto& v0 = verts[face.vertexData[0].vIdx];

                    for (std::size_t k = 1; k < face.vertexData.size() - 1; ++k) {
                        const auto& v1 = verts[face.vertexData[k].vIdx];
                        const auto& v2 = verts[face.vertexData[k + 1].vIdx];

                        float e1x = v1.x - v0.x, e1y = v1.y - v0.y, e1z = v1.z - v0.z;
                        float e2x = v2.x - v0.x, e2y = v2.y - v0.y, e2z = v2.z - v0.z;

                        nx += (e1y * e2z - e1z * e2y);
                        ny += (e1z * e2x - e1x * e2z);
                        nz += (e1x * e2y - e1y * e2x);
                    }

                    if ((nx * nx + ny * ny + nz * nz) == 0) {
                        invalidArgs["degenerate (zero-area/collinear) faces"]++;
                    } else {
                        model.addFace(std::move(face));
                        if (faceMaterials) faceMaterials->push_back(activeMaterial);
                    }
                }
            } else if (faceMaterials && keyword == "usemtl") {
                const auto start = line.find_first_not_of(" \t\r\n\f\v");
                const auto end = line.find_last_not_of(" \t\r\n\f\v");
                activeMaterial =
                    start == std::string_view::npos ? std::string{} : std::string(line.substr(start, end - start + 1));
            } else if (faceMaterials && keyword == "mtllib") {
                // The explicit preview library supersedes authored references.
                continue;
            } else if (keyword == "o") {
                const auto first = line.find_first_not_of(" \t\r");
                auto name = first == std::string_view::npos
                                ? std::string{}
                                : std::string(line.substr(first, line.find_last_not_of(" \t\r") - first + 1));
                model.addObject({std::move(name), {}});
            } else if (keyword == "g") {
                std::string groups;
                for (auto token = takeToken(line, whitespace); !token.empty(); token = takeToken(line, whitespace)) {
                    if (!groups.empty()) groups += ' ';
                    groups += token;
                }
                model.annotate(MeshAnnotation::Kind::Groups, std::move(groups));
            } else if (!keyword.empty()) {
                unknownKeywords[std::string(keyword)]++;
            }
            if (!comment.empty()) model.annotate(MeshAnnotation::Kind::Comment, std::string(comment));
        }

        if (!unknownKeywords.empty()) {
            diagnostics << "WARNING: Unrecognized OBJ keywords found for " << filePath << ":\n";
            for (const auto& [keyword, count] : unknownKeywords) {
                diagnostics << "WARNING:     > " << keyword << " (" << count << " occurences)\n";
            }
        }
        if (!invalidArgs.empty()) {
            diagnostics << "WARNING: Invalid OBJ args found for " << filePath << ":\n";
            for (const auto& [arg, count] : invalidArgs) {
                diagnostics << "WARNING:     > " << arg << " (" << count << " occurences)\n";
            }
        }
        return model;
    }

    PolygonMesh ObjIO::convert(const ObjModel& model) {
        ScopedPhase phase("Convert to generic model");
        PolygonMesh genericModel;
        std::size_t faceCount = 0;
        for (const auto& object : model.getObjects()) faceCount += object.faces.size();
        genericModel.reserve(model.getVertices().size(), faceCount);

        std::size_t object = 0, localFace = 0;
        replay(
            model.getAnnotations(), model.getVertices().size(), faceCount,
            [&](std::size_t i) {
                const auto& v = model.getVertices()[i];
                genericModel.addVertex({v.x, v.y, v.z});
            },
            [&](std::size_t) {
                while (localFace == model.getObjects()[object].faces.size()) {
                    ++object;
                    localFace = 0;
                }
                const auto& face = model.getObjects()[object].faces[localFace++];
                std::vector<std::size_t> indices;
                indices.reserve(face.vertexData.size());
                for (const auto& corner : face.vertexData) indices.push_back(corner.vIdx);
                genericModel.addFace(std::move(indices));
            },
            [&](const MeshAnnotation& record) { genericModel.annotate(record.kind, record.text); });
        return genericModel;
    }

    void ObjIO::write(const std::string& filePath, const PolygonMesh& model) {
        const std::filesystem::path destination =
            std::filesystem::weakly_canonical(std::filesystem::absolute(filePath));
        TemporaryFile temporary(destination.parent_path());
        std::ofstream file(temporary.path());
        if (!file.is_open()) throw std::runtime_error("Failed to open temporary output for '" + filePath + "'.");
        file << std::setprecision(std::numeric_limits<float>::max_digits10);

        replay(
            model.getAnnotations(), model.getVertices().size(), model.getFaces().size(),
            [&](std::size_t i) {
                const auto& v = model.getVertices()[i];
                file << "v " << v[0] << " " << v[1] << " " << v[2] << "\n";
            },
            [&](std::size_t i) {
                file << "f";
                for (std::size_t idx : model.getFaces()[i]) file << " " << (idx + 1);
                file << "\n";
            },
            [&](const MeshAnnotation& record) {
                if (record.kind != MeshAnnotation::Kind::Comment) {
                    file << (record.kind == MeshAnnotation::Kind::Object ? 'o' : 'g');
                    if (!record.text.empty()) file << ' ';
                }
                file << record.text << '\n';
            });
        file.close();
        if (!file) throw std::runtime_error("Failed while writing '" + filePath + "'.");
        if (std::filesystem::exists(destination))
            std::filesystem::permissions(temporary.path(), std::filesystem::status(destination).permissions());
        std::filesystem::rename(temporary.path(), destination);
    }
} // namespace Morf
