// morf - gui/src/viewer/mesh_renderer.cpp
#include "morf/formats/obj/material_preview.hpp"
#include "morf/merge/comparison_session.hpp"
#include "morf/viewer/mesh_renderer.hpp"
#include "raymath.h"
#include "tesselator.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <unordered_map>

namespace Morf {
    const char* lightingVs = R"(#version 330
    in vec3 vertexPosition;
    in vec2 vertexTexCoord;
    in vec3 vertexNormal;
    in vec4 vertexColor;
    uniform mat4 mvp;
    uniform mat4 matModel;
    uniform float depthBias;
    out vec2 fragTexCoord;
    out vec4 fragColor;
    out vec3 fragNormal;
    void main() {
        fragTexCoord = vertexTexCoord;
        fragColor = vertexColor;
        fragNormal = normalize(vec3(matModel * vec4(vertexNormal, 0.0)));
        gl_Position = mvp * vec4(vertexPosition, 1.0);
        gl_Position.z += depthBias * gl_Position.w;
    }
    )";
    const char* lightingFs = R"(#version 330
    in vec2 fragTexCoord;
    in vec4 fragColor;
    in vec3 fragNormal;
    uniform sampler2D texture0;
    uniform vec4 colDiffuse;
    uniform vec4 changeTint;
    uniform float useMaterials;
    uniform vec4 ambient;
    uniform vec3 lightPos;
    uniform vec4 lightColor;
    out vec4 finalColor;
    void main() {
        vec3 normal = normalize(fragNormal);
        vec3 lightDir = normalize(lightPos);
        float diff = abs(dot(normal, lightDir));
        vec4 texel = texture(texture0, fragTexCoord);
        vec4 material = fragColor * colDiffuse;
        vec4 surface = texel * material;
        // Neutral gray matches MaterialPreview's fallback diffuse color, ignoring texture alpha when off.
        vec3 baseColor = mix(vec3(0.72), surface.rgb, useMaterials);
        float baseAlpha = mix(material.a, surface.a, useMaterials);
        vec3 tinted = mix(baseColor, changeTint.rgb, changeTint.a);
        finalColor = vec4(tinted * (ambient.rgb + diff * lightColor.rgb), baseAlpha);
    }
    )";

    namespace {
        std::string canonicalTextureKey(const std::filesystem::path& path) {
            std::error_code ec;
            const auto canonical = std::filesystem::weakly_canonical(path, ec);
            return (ec ? path.lexically_normal() : canonical).string();
        }

        unsigned char colorChannel(float value) { return static_cast<unsigned char>(std::lround(value * 255.0f)); }
    } // namespace

    static ::Model buildModel(const std::vector<std::array<float, 3>>& vertices,
                              const std::vector<std::vector<std::size_t>>& indices, Color color,
                              const std::vector<Color>& faceColors,
                              const std::vector<const Texture2D*>& faceTextures = {},
                              const std::vector<MaterialPreview::FaceRef>& faceSources = {},
                              const MaterialPreview* preview = nullptr, std::size_t start = 0,
                              std::size_t end = std::numeric_limits<std::size_t>::max(),
                              std::vector<const Texture2D*>* outTextureOrder = nullptr) {
        if (outTextureOrder) outTextureOrder->clear();
        end = std::min(end, indices.size());
        if (start >= end) return {0};
        const std::size_t faceCount = end - start;
        for (std::size_t i = start; i < end; ++i) {
            const auto& face = indices[i];
            if (face.size() < 3 || face.size() > static_cast<std::size_t>(INT_MAX / 3))
                throw std::runtime_error("Invalid face size for rendering.");
            for (auto index : face)
                if (index >= vertices.size()) throw std::out_of_range("Render face index out of range.");
        }

        // Partition faces by diffuse texture handle (nullptr for untextured / Kd-only faces).
        struct TextureBucket {
                const Texture2D* texture = nullptr;
                std::vector<std::size_t> faces;
        };
        std::vector<TextureBucket> buckets;
        if (faceTextures.empty()) {
            TextureBucket all;
            all.faces.reserve(faceCount);
            for (std::size_t face = 0; face < faceCount; ++face) all.faces.push_back(face);
            buckets.push_back(std::move(all));
        } else {
            std::unordered_map<const Texture2D*, std::size_t> bucketIndex;
            for (std::size_t face = 0; face < faceCount; ++face) {
                const Texture2D* tex = faceTextures[face];
                auto [it, inserted] = bucketIndex.emplace(tex, buckets.size());
                if (inserted) buckets.push_back({tex, {}});
                buckets[it->second].faces.push_back(face);
            }
        }
        // Record first-seen texture order before tessellation or Raylib allocations so
        // zero-triangle faces still preserve bucket order and exceptions cannot leak model arrays.
        if (outTextureOrder) {
            outTextureOrder->reserve(buckets.size());
            for (const auto& bucket : buckets) outTextureOrder->push_back(bucket.texture);
        }

        ::Model model = {0};
        std::vector<Mesh> meshes;
        std::vector<int> meshMaterialIndices;
        struct MeshCleanup {
                std::vector<Mesh>& meshes;
                bool transferred = false;
                explicit MeshCleanup(std::vector<Mesh>& meshes) : meshes(meshes) {}
                ~MeshCleanup() {
                    if (!transferred)
                        for (auto mesh : meshes) UnloadMesh(mesh);
                }
        } cleanup{meshes};

        // Temporary mesh accumulators
        std::vector<float> meshVertices;
        std::vector<float> meshTexCoords;
        std::vector<float> meshNormals;
        std::vector<unsigned char> meshColors;
        std::vector<unsigned short> meshIndices;

        struct VertexKey {
                Vector3 position, normal;
                Vector2 texCoord;
                unsigned int color;
        };

        struct VertexHash {
                std::size_t operator()(const VertexKey& key) const {
                    std::size_t h1 = std::hash<float>{}(key.position.x) ^ (std::hash<float>{}(key.normal.x) << 1);
                    std::size_t h2 = std::hash<float>{}(key.position.y) ^ (std::hash<float>{}(key.normal.y) << 1);
                    std::size_t h3 = std::hash<float>{}(key.position.z) ^ (std::hash<float>{}(key.normal.z) << 1);
                    std::size_t h4 = std::hash<float>{}(key.texCoord.x) ^ (std::hash<float>{}(key.texCoord.y) << 1);
                    return h1 ^ (h2 << 1) ^ (h3 << 2) ^ (h4 << 3) ^ std::hash<unsigned int>{}(key.color);
                }
        };
        struct VertexEqual {
                bool operator()(const VertexKey& a, const VertexKey& b) const {
                    return a.position.x == b.position.x && a.position.y == b.position.y &&
                           a.position.z == b.position.z && a.normal.x == b.normal.x && a.normal.y == b.normal.y &&
                           a.normal.z == b.normal.z && a.texCoord.x == b.texCoord.x && a.texCoord.y == b.texCoord.y &&
                           a.color == b.color;
                }
        };

        std::unordered_map<VertexKey, unsigned short, VertexHash, VertexEqual> vertexMap;

        auto createMesh = [&](int matIdx, bool hasTexCoords) -> void {
            if (meshIndices.empty()) return;

            // Transfer ownership before allocating or uploading any resources.
            // MeshCleanup also covers failures during allocation and upload.
            meshes.push_back({0});
            meshMaterialIndices.push_back(matIdx);
            Mesh& mesh = meshes.back();
            mesh.vertexCount = static_cast<int>(meshVertices.size() / 3);
            mesh.triangleCount = static_cast<int>(meshIndices.size() / 3);
            mesh.vertices = (float*)MemAlloc(meshVertices.size() * sizeof(float));
            mesh.indices = (unsigned short*)MemAlloc(meshIndices.size() * sizeof(unsigned short));
            mesh.normals = (float*)MemAlloc(meshNormals.size() * sizeof(float));

            if (!mesh.vertices || !mesh.indices || !mesh.normals) {
                throw std::runtime_error("Failed to allocate render mesh.");
            }
            memcpy(mesh.vertices, meshVertices.data(), meshVertices.size() * sizeof(float));
            memcpy(mesh.indices, meshIndices.data(), meshIndices.size() * sizeof(unsigned short));
            memcpy(mesh.normals, meshNormals.data(), meshNormals.size() * sizeof(float));

            if (hasTexCoords && !meshTexCoords.empty()) {
                mesh.texcoords = (float*)MemAlloc(meshTexCoords.size() * sizeof(float));
                if (!mesh.texcoords) throw std::runtime_error("Failed to allocate render texture coordinates.");
                memcpy(mesh.texcoords, meshTexCoords.data(), meshTexCoords.size() * sizeof(float));
            }

            if (!meshColors.empty()) {
                mesh.colors = static_cast<unsigned char*>(MemAlloc(meshColors.size()));
                if (!mesh.colors) throw std::runtime_error("Failed to allocate render colors.");
                memcpy(mesh.colors, meshColors.data(), meshColors.size());
            }

            UploadMesh(&mesh, false);

            meshVertices.clear();
            meshTexCoords.clear();
            meshIndices.clear();
            meshNormals.clear();
            meshColors.clear();
            vertexMap.clear();
        };

        std::vector<float> contourVertices;
        std::vector<Vector2> contourUvs;
        std::unique_ptr<TESStesselator, decltype(&tessDeleteTess)> tessOwner(tessNewTess(nullptr), tessDeleteTess);
        auto* tess = tessOwner.get();
        if (!tess) throw std::runtime_error("Failed to allocate tessellator.");

        for (std::size_t b = 0; b < buckets.size(); ++b) {
            const auto& bucket = buckets[b];
            const bool isTextured = bucket.texture != nullptr;

            for (std::size_t face : bucket.faces) {
                const auto& contour = indices[start + face];
                const Color baseColor = faceColors.empty() ? WHITE : faceColors[face];
                // Preserve authored texture colors rather than multiplying by Kd.
                const Color diffuse = isTextured ? Color{255, 255, 255, baseColor.a} : baseColor;
                const auto packedColor = (static_cast<unsigned int>(diffuse.r) << 24) |
                                         (static_cast<unsigned int>(diffuse.g) << 16) |
                                         (static_cast<unsigned int>(diffuse.b) << 8) | diffuse.a;
                const int numVertices = static_cast<int>(contour.size());

                contourVertices.clear();
                contourVertices.reserve(numVertices * 3);
                contourUvs.clear();
                if (isTextured) {
                    const auto ref = faceSources[face];
                    const auto& texCoords = preview->faceTexCoords(ref.side);
                    contourUvs.reserve(numVertices);
                    for (int k = 0; k < numVertices; ++k) {
                        const auto vt = texCoords.corner(ref.sourceFace, static_cast<std::size_t>(k));
                        // OBJ vt has bottom-left origin; OpenGL/Raylib images have top-left origin.
                        contourUvs.push_back({vt.u, 1.0f - vt.v});
                    }
                }

                for (std::size_t idx : contour) {
                    contourVertices.push_back(vertices[idx][0]);
                    contourVertices.push_back(vertices[idx][1]);
                    contourVertices.push_back(vertices[idx][2]);
                }

                tessAddContour(tess, 3, contourVertices.data(), 3 * sizeof(float), numVertices);
                if (!tessTesselate(tess, TESS_WINDING_ODD, TESS_POLYGONS, 3, 3, nullptr))
                    throw std::runtime_error("Failed to tessellate face.");

                const float* tessVertices = tessGetVertices(tess);
                const int* tessIndices = tessGetElements(tess);
                const int* tessVertIndices = isTextured ? tessGetVertexIndices(tess) : nullptr;
                const int totalVertices = tessGetVertexCount(tess);
                const int totalTriangles = tessGetElementCount(tess);

                if (totalTriangles < 0 || totalVertices < 0 || (totalTriangles > 0 && (!tessVertices || !tessIndices)))
                    throw std::runtime_error("Invalid tessellation output.");
                for (std::size_t k = 0; k < 3 * static_cast<std::size_t>(totalTriangles); ++k)
                    if (tessIndices[k] < 0 || tessIndices[k] >= totalVertices)
                        throw std::runtime_error("Invalid tessellation vertex index.");

                Vector3 computedNormal = {0};
                for (std::size_t i = 0; i < 3 * static_cast<std::size_t>(totalTriangles); ++i) {
                    // Flush only between triangles; a single large polygon can exceed 16-bit indices.
                    if (i % 3 == 0 && meshVertices.size() / 3 + 3 > USHRT_MAX)
                        createMesh(static_cast<int>(b), isTextured);
                    int idx = tessIndices[i];
                    Vector3 v = {tessVertices[(3 * idx)], tessVertices[(3 * idx) + 1], tessVertices[(3 * idx) + 2]};
                    Vector2 uv = {0.0f, 0.0f};
                    if (isTextured) {
                        const int origIdx = tessVertIndices ? tessVertIndices[idx] : TESS_UNDEF;
                        if (origIdx >= 0 && origIdx < numVertices) {
                            uv = contourUvs[static_cast<std::size_t>(origIdx)];
                        } else {
                            // Synthesized vertex (e.g. self-intersection): fall back to nearest contour corner UV.
                            float bestDistSq = std::numeric_limits<float>::max();
                            for (int k = 0; k < numVertices; ++k) {
                                const float dx = v.x - contourVertices[3 * k];
                                const float dy = v.y - contourVertices[3 * k + 1];
                                const float dz = v.z - contourVertices[3 * k + 2];
                                const float distSq = dx * dx + dy * dy + dz * dz;
                                if (distSq < bestDistSq) {
                                    bestDistSq = distSq;
                                    uv = contourUvs[static_cast<std::size_t>(k)];
                                }
                            }
                        }
                    }

                    // If it's the first index of a triangle, fetch the other two vertices to compute a normal
                    // for our shader, and re-use that normal for the remaining indices, repeat for each triangle
                    if (i % 3 == 0) {
                        int idx1 = tessIndices[i + 1];
                        int idx2 = tessIndices[i + 2];
                        Vector3 v1 = {tessVertices[3 * (idx1)], tessVertices[(3 * idx1) + 1],
                                      tessVertices[(3 * idx1) + 2]};
                        Vector3 v2 = {tessVertices[(3 * idx2)], tessVertices[(3 * idx2) + 1],
                                      tessVertices[(3 * idx2) + 2]};
                        computedNormal =
                            Vector3Normalize(Vector3CrossProduct(Vector3Subtract(v1, v), Vector3Subtract(v2, v)));
                    }

                    VertexKey key{v, computedNormal, uv, packedColor};
                    if (vertexMap.find(key) != vertexMap.end()) {
                        meshIndices.push_back(vertexMap[key]);
                    } else {
                        vertexMap[key] = meshVertices.size() / 3;
                        meshIndices.push_back(meshVertices.size() / 3);

                        meshVertices.push_back(v.x);
                        meshVertices.push_back(v.y);
                        meshVertices.push_back(v.z);

                        if (isTextured) {
                            meshTexCoords.push_back(uv.x);
                            meshTexCoords.push_back(uv.y);
                        }

                        meshNormals.push_back(computedNormal.x);
                        meshNormals.push_back(computedNormal.y);
                        meshNormals.push_back(computedNormal.z);
                        if (!faceColors.empty())
                            meshColors.insert(meshColors.end(), {diffuse.r, diffuse.g, diffuse.b, diffuse.a});
                    }
                }
            }
            createMesh(static_cast<int>(b), isTextured);
        }
        tessOwner.reset();

        if (meshes.empty()) return {0};

        model.transform = MatrixIdentity();
        model.meshCount = (int)meshes.size();
        model.meshes = (::Mesh*)MemAlloc(meshes.size() * sizeof(::Mesh));
        model.materialCount = (int)buckets.size();
        model.materials = (::Material*)MemAlloc(buckets.size() * sizeof(::Material));
        model.meshMaterial = (int*)MemAlloc(meshes.size() * sizeof(int));
        if (!model.meshes || !model.materials || !model.meshMaterial) {
            MemFree(model.meshes);
            MemFree(model.materials);
            MemFree(model.meshMaterial);
            throw std::runtime_error("Failed to allocate render model.");
        }
        memcpy(model.meshes, meshes.data(), meshes.size() * sizeof(::Mesh));
        for (std::size_t i = 0; i < buckets.size(); ++i) {
            model.materials[i] = LoadMaterialDefault();
            if (!model.materials[i].maps) {
                for (std::size_t j = 0; j < i; ++j) {
                    MemFree(model.materials[j].maps);
                }
                MemFree(model.meshes);
                MemFree(model.materials);
                MemFree(model.meshMaterial);
                throw std::runtime_error("Failed to allocate render material.");
            }
            model.materials[i].maps[MATERIAL_MAP_DIFFUSE].color = color;
            if (buckets[i].texture) model.materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = *buckets[i].texture;
        }

        for (std::size_t i = 0; i < meshes.size(); ++i) model.meshMaterial[i] = meshMaterialIndices[i];

        cleanup.transferred = true;
        return model;
    }

    const Texture2D* MeshRenderer::loadTexture(const std::filesystem::path& path) {
        const std::string rawKey = path.string();
        if (const auto memo = texturePathCache_.find(rawKey); memo != texturePathCache_.end()) return memo->second;

        // Check existence before canonicalizing so 'missing/../image.png' cannot alias valid 'image.png'.
        std::error_code statusError;
        if (!std::filesystem::is_regular_file(path, statusError) || statusError) {
            std::cerr << "WARNING: Diffuse texture '" << path.string() << "' could not be found; falling back to Kd.\n";
            texturePathCache_.emplace(rawKey, nullptr);
            return nullptr;
        }

        const std::string key = canonicalTextureKey(path);
        const auto existing = textureCache_.find(key);
        if (existing != textureCache_.end()) {
            const Texture2D* ptr = existing->second ? &*existing->second : nullptr;
            texturePathCache_.emplace(rawKey, ptr);
            return ptr;
        }

        // Decode via the canonical path so symlink extension aliases behave identically regardless of load order.
        Image image = LoadImage(key.c_str());
        if (!image.data) {
            std::cerr << "WARNING: Failed to decode diffuse texture '" << key << "'; falling back to Kd.\n";
            texturePathCache_.emplace(rawKey, nullptr);
            return nullptr;
        }

        Texture2D texture = LoadTextureFromImage(image);
        UnloadImage(image);
        if (texture.id == 0) {
            std::cerr << "WARNING: Failed to upload diffuse texture '" << key << "'; falling back to Kd.\n";
            texturePathCache_.emplace(rawKey, nullptr);
            return nullptr;
        }

        SetTextureWrap(texture, TEXTURE_WRAP_REPEAT);
        auto [it, inserted] = textureCache_.emplace(key, texture);
        const Texture2D* ptr = &*it->second;
        texturePathCache_.emplace(rawKey, ptr);
        return ptr;
    }

    bool MeshRenderer::commonBasePrefixMatchesSide(const ComparisonSession& session, std::size_t count,
                                                   ModelSide side) const {
        if (!preview_) return true;
        const auto& faces = session.getCommonBaseFaces();
        if (count > faces.indices.size() || count > faces.sources.size()) return false;

        const bool tryTextures = preview_->hasAnyDiffuseMaps();
        struct PathInfo {
                const Texture2D* texture = nullptr;
                bool resolved = false;
                bool unloadedValid = false;
        };
        std::unordered_map<const std::filesystem::path*, PathInfo> pathCache;
        const auto resolvePath = [&](const std::filesystem::path* mapPath) -> const PathInfo& {
            auto& info = pathCache[mapPath];
            if (info.resolved) return info;
            info.resolved = true;

            // Mirror loadTexture(): check raw-path memo and file existence before canonicalizing so
            // 'missing/../image.png' cannot alias a valid 'image.png' in textureCache_.
            const std::string rawKey = mapPath->string();
            if (const auto memo = texturePathCache_.find(rawKey); memo != texturePathCache_.end()) {
                info.texture = memo->second;
                return info;
            }
            std::error_code statusError;
            if (!std::filesystem::is_regular_file(*mapPath, statusError) || statusError) return info;

            const std::string key = canonicalTextureKey(*mapPath);
            if (const auto it = textureCache_.find(key); it != textureCache_.end() && it->second) {
                info.texture = &*it->second;
            } else {
                info.unloadedValid = true;
            }
            return info;
        };

        const auto& baseTexCoords = preview_->faceTexCoords(ModelSide::Base);
        for (std::size_t faceIdx = 0; faceIdx < count; ++faceIdx) {
            const std::size_t source = faces.sources[faceIdx];
            const MaterialPreview::FaceRef baseRef{ModelSide::Base, source};
            const MaterialPreview::FaceRef sideRef = preview_->commonFace(side, source);
            if (baseRef.side == sideRef.side && baseRef.sourceFace == sideRef.sourceFace) continue;

            const std::size_t cornerCount = faces.indices[faceIdx].size();
            const std::filesystem::path* baseMap = nullptr;
            const std::filesystem::path* sideMap = nullptr;
            bool baseEligible = false;
            bool sideEligible = false;
            if (tryTextures) {
                baseMap = preview_->diffuseMap(baseRef.side, baseRef.sourceFace);
                if (baseMap && baseTexCoords.hasFullFace(baseRef.sourceFace) &&
                    baseTexCoords.cornerCount(baseRef.sourceFace) == cornerCount) {
                    baseEligible = true;
                }
                sideMap = preview_->diffuseMap(sideRef.side, sideRef.sourceFace);
                const auto& sideTexCoords = preview_->faceTexCoords(sideRef.side);
                if (sideMap && sideTexCoords.hasFullFace(sideRef.sourceFace) &&
                    sideTexCoords.cornerCount(sideRef.sourceFace) == cornerCount) {
                    sideEligible = true;
                }
            }

            const Texture2D* baseTex = nullptr;
            const Texture2D* sideTex = nullptr;
            if (baseEligible) {
                const auto& baseInfo = resolvePath(baseMap);
                if (baseInfo.unloadedValid) return false;
                baseTex = baseInfo.texture;
            }
            if (sideEligible) {
                const auto& sideInfo = resolvePath(sideMap);
                if (sideInfo.unloadedValid) return false;
                sideTex = sideInfo.texture;
            }
            if (baseTex != sideTex) return false;
            if (baseTex) {
                const auto& sideTexCoords = preview_->faceTexCoords(sideRef.side);
                for (std::size_t k = 0; k < cornerCount; ++k) {
                    const auto a = baseTexCoords.corner(baseRef.sourceFace, k);
                    const auto b = sideTexCoords.corner(sideRef.sourceFace, k);
                    if (a.u != b.u || a.v != b.v) return false;
                }
                continue;
            }

            const auto baseRgb = preview_->color(baseRef.side, baseRef.sourceFace);
            const auto sideRgb = preview_->color(sideRef.side, sideRef.sourceFace);
            if (colorChannel(baseRgb.r) != colorChannel(sideRgb.r) ||
                colorChannel(baseRgb.g) != colorChannel(sideRgb.g) ||
                colorChannel(baseRgb.b) != colorChannel(sideRgb.b)) {
                return false;
            }
        }
        return true;
    }

    MeshRenderer::RenderGroup MeshRenderer::buildGroup(const std::vector<std::array<float, 3>>& vertices,
                                                       const ComparisonSession::Faces& faces, ModelSide side,
                                                       Change change, bool common, bool overlay, std::size_t start,
                                                       std::size_t end) {
        RenderGroup group;
        end = std::min(end, faces.indices.size());
        if (start >= end) return group;
        const std::size_t count = end - start;

        std::vector<Color> colors;
        std::vector<const Texture2D*> textures;
        std::vector<MaterialPreview::FaceRef> sources;
        Color defaultColor = LIGHTGRAY;
        if (preview_) {
            const bool hasSources = faces.sources.size() >= end;
            if (hasSources) {
                const bool tryTextures = preview_->hasAnyDiffuseMaps();
                bool anyTextured = false;
                colors.reserve(count);
                if (tryTextures) {
                    textures.reserve(count);
                    sources.reserve(count);
                }
                for (std::size_t faceIdx = start; faceIdx < end; ++faceIdx) {
                    const std::size_t source = faces.sources[faceIdx];
                    const MaterialPreview::FaceRef ref =
                        common ? preview_->commonFace(side, source) : MaterialPreview::FaceRef{side, source};
                    const auto rgb = preview_->color(ref.side, ref.sourceFace);
                    colors.push_back({colorChannel(rgb.r), colorChannel(rgb.g), colorChannel(rgb.b),
                                      static_cast<unsigned char>(overlay ? 195 : 255)});
                    if (tryTextures) {
                        const Texture2D* tex = nullptr;
                        if (const auto* mapPath = preview_->diffuseMap(ref.side, ref.sourceFace)) {
                            const auto& faceTexCoords = preview_->faceTexCoords(ref.side);
                            if (faceTexCoords.hasFullFace(ref.sourceFace) &&
                                faceTexCoords.cornerCount(ref.sourceFace) == faces.indices[faceIdx].size()) {
                                tex = loadTexture(*mapPath);
                            }
                        }
                        if (tex) anyTextured = true;
                        textures.push_back(tex);
                        sources.push_back(ref);
                    }
                }
                if (!anyTextured) {
                    textures.clear();
                    sources.clear();
                }
            }
            defaultColor = WHITE;
            if (change != Change::None) {
                // Use polygon boundaries so internal tessellation edges stay hidden.
                for (std::size_t faceIdx = start; faceIdx < end; ++faceIdx) {
                    const auto& face = faces.indices[faceIdx];
                    for (std::size_t i = 0; i < face.size(); ++i) {
                        const auto& a = vertices[face[i]];
                        const auto& b = vertices[face[(i + 1) % face.size()]];
                        const Vector3 startPt{a[0], a[1], a[2]}, endPt{b[0], b[1], b[2]};
                        if (change == Change::Removed) {
                            for (int dash = 0; dash < 4; ++dash) {
                                group.outline.push_back(Vector3Lerp(startPt, endPt, dash / 4.0f));
                                group.outline.push_back(Vector3Lerp(startPt, endPt, (dash + 0.55f) / 4.0f));
                            }
                        } else {
                            group.outline.push_back(startPt);
                            group.outline.push_back(endPt);
                        }
                    }
                }
            }
        } else if (change == Change::Added) {
            defaultColor = {0, 255, 0, 180};
        } else if (change == Change::Removed) {
            defaultColor = {255, 0, 0, 180};
        }

        group.model = buildModel(vertices, faces.indices, defaultColor, colors, textures, sources, preview_, start, end,
                                 &group.textureOrder);
        if (preview_ || change == Change::None) {
            for (int i = 0; i < group.model.materialCount; ++i) group.model.materials[i].shader = lighting_;
        }
        if (group.model.meshCount > 0) group.bounds = GetModelBoundingBox(group.model);
        return group;
    }

    std::vector<MeshRenderer::DrawEntry> MeshRenderer::buildDrawOrder(const RenderGroup& primary,
                                                                      const RenderGroup& delta) {
        if (primary.textureOrder.empty() || delta.model.meshCount == 0) return {};

        const auto collectRanges = [](const RenderGroup& group) {
            std::vector<std::pair<int, int>> ranges(group.textureOrder.size(), {0, 0});
            const auto& model = group.model;
            for (int i = 0; i < model.meshCount;) {
                const int mat = model.meshMaterial[i];
                int end = i + 1;
                while (end < model.meshCount && model.meshMaterial[end] == mat) ++end;
                if (mat >= 0 && static_cast<std::size_t>(mat) < ranges.size())
                    ranges[static_cast<std::size_t>(mat)] = {i, end};
                i = end;
            }
            return ranges;
        };

        const auto primaryRanges = collectRanges(primary);
        const auto deltaRanges = collectRanges(delta);
        std::unordered_map<const Texture2D*, std::size_t> deltaBucketIndex;
        deltaBucketIndex.reserve(delta.textureOrder.size());
        for (std::size_t d = 0; d < delta.textureOrder.size(); ++d) {
            deltaBucketIndex.emplace(delta.textureOrder[d], d);
        }

        std::vector<DrawEntry> order;
        order.reserve(static_cast<std::size_t>(primary.model.meshCount + delta.model.meshCount));
        std::vector<bool> deltaUsed(delta.textureOrder.size(), false);
        for (std::size_t p = 0; p < primary.textureOrder.size(); ++p) {
            const auto& [pBegin, pEnd] = primaryRanges[p];
            if (pBegin < pEnd) order.push_back({pBegin, pEnd, static_cast<int>(p), false});
            const auto it = deltaBucketIndex.find(primary.textureOrder[p]);
            if (it != deltaBucketIndex.end()) {
                const std::size_t d = it->second;
                deltaUsed[d] = true;
                const auto& [dBegin, dEnd] = deltaRanges[d];
                if (dBegin < dEnd) order.push_back({dBegin, dEnd, static_cast<int>(d), true});
            }
        }
        for (std::size_t d = 0; d < delta.textureOrder.size(); ++d) {
            if (deltaUsed[d]) continue;
            const auto& [dBegin, dEnd] = deltaRanges[d];
            if (dBegin < dEnd) order.push_back({dBegin, dEnd, static_cast<int>(d), true});
        }
        return order;
    }

    void MeshRenderer::rebuildDelta(CachedCommonGroup& target, const std::vector<std::array<float, 3>>& vertices,
                                    const ComparisonSession::Faces& faces, ModelSide side, Change change, bool common) {
        RenderGroup next = buildGroup(vertices, faces, side, change, common, false, target.prefixCount);
        std::vector<DrawEntry> nextOrder;
        try {
            nextOrder = buildDrawOrder(target.primary, next);
        } catch (...) {
            unloadGroup(next);
            throw;
        }
        unloadGroup(target.delta);
        target.delta = std::move(next);
        target.drawOrder = std::move(nextOrder);
    }

    void MeshRenderer::unloadTextures() {
        texturePathCache_.clear();
        for (auto& [key, texture] : textureCache_) {
            if (texture && texture->id != 0) UnloadTexture(*texture);
        }
        textureCache_.clear();
    }

    void MeshRenderer::createModels(const ComparisonSession& session) {
        unloadModels();
        initLighting();

        const auto& base = session.getBaseVertices();
        const auto& ours = session.getOurVertices();
        const auto& theirs = session.getTheirVertices();
        const auto& commonFaces = session.getCommonBaseFaces();
        const auto& ourBaseFaces = session.getOurBaseFaces();
        const auto& theirBaseFaces = session.getTheirBaseFaces();
        const auto accepted = preview_ ? Change::Added : Change::None;

        if (preview_ && !session.isResolved()) {
            leftBaseCommon_.primary = buildGroup(base, commonFaces, ModelSide::Ours, Change::None, true);
            leftBaseCommon_.prefixCount = commonFaces.indices.size();
            rightBaseCommon_.primary = buildGroup(base, commonFaces, ModelSide::Theirs, Change::None, true);
            rightBaseCommon_.prefixCount = commonFaces.indices.size();
        } else {
            const auto side = session.getMode() == "diff" ? ModelSide::Theirs : ModelSide::Base;
            baseCommon_.primary = buildGroup(base, commonFaces, side, Change::None, true);
            baseCommon_.prefixCount = commonFaces.indices.size();
        }
        ourCommon_.primary = buildGroup(ours, ourBaseFaces, ModelSide::Ours, accepted);
        ourCommon_.prefixCount = ourBaseFaces.indices.size();
        theirCommon_.primary = buildGroup(theirs, theirBaseFaces, ModelSide::Theirs, accepted);
        theirCommon_.prefixCount = theirBaseFaces.indices.size();
        ourAdds_ = buildGroup(ours, session.getOurAddedFaces(), ModelSide::Ours, Change::Added, false, true);
        ourRemoves_ = buildGroup(base, session.getOurRemovedFaces(), ModelSide::Base, Change::Removed, false, true);
        theirAdds_ = buildGroup(theirs, session.getTheirAddedFaces(), ModelSide::Theirs, Change::Added, false, true);
        theirRemoves_ = buildGroup(base, session.getTheirRemovedFaces(), ModelSide::Base, Change::Removed, false, true);

        cachedSessionId_ = session.getSessionId();
        cachedResolved_ = session.isResolved();
        cachedRevisions_ = session.getFaceRevisions();
        hasCache_ = true;
        bounds_ = computeBounds();
    }

    void MeshRenderer::updateModels(const ComparisonSession& session) {
        const auto& commonFaces = session.getCommonBaseFaces();
        const auto& ourBaseFaces = session.getOurBaseFaces();
        const auto& theirBaseFaces = session.getTheirBaseFaces();
        const bool resolved = session.isResolved();

        if (!hasCache_ || cachedSessionId_ == 0 || cachedSessionId_ != session.getSessionId() ||
            (preview_ && cachedResolved_ && !resolved) || ourCommon_.prefixCount > ourBaseFaces.indices.size() ||
            theirCommon_.prefixCount > theirBaseFaces.indices.size() ||
            (preview_ && !cachedResolved_ ? (leftBaseCommon_.prefixCount > commonFaces.indices.size() ||
                                             rightBaseCommon_.prefixCount > commonFaces.indices.size())
                                          : (baseCommon_.prefixCount > commonFaces.indices.size()))) {
            createModels(session);
            return;
        }

        initLighting();
        const auto& revs = session.getFaceRevisions();
        const auto changed = [&](ComparisonSession::FaceBucket bucket) {
            const auto i = static_cast<std::size_t>(bucket);
            return revs[i] != cachedRevisions_[i];
        };
        const auto markSynced = [&](ComparisonSession::FaceBucket bucket) {
            const auto i = static_cast<std::size_t>(bucket);
            cachedRevisions_[i] = revs[i];
        };

        const auto& base = session.getBaseVertices();
        const auto& ours = session.getOurVertices();
        const auto& theirs = session.getTheirVertices();
        const auto accepted = preview_ ? Change::Added : Change::None;
        bool anyChanged = false;

        if (preview_ && !resolved) {
            if (changed(ComparisonSession::FaceBucket::CommonBase)) {
                rebuildDelta(leftBaseCommon_, base, commonFaces, ModelSide::Ours, Change::None, true);
                rebuildDelta(rightBaseCommon_, base, commonFaces, ModelSide::Theirs, Change::None, true);
                markSynced(ComparisonSession::FaceBucket::CommonBase);
                anyChanged = true;
            }
        } else if (preview_ && !cachedResolved_ && resolved) {
            const auto side = session.getMode() == "diff" ? ModelSide::Theirs : ModelSide::Base;
            const bool reuseOurs = side == ModelSide::Base && leftBaseCommon_.prefixCount > 0 &&
                                   commonBasePrefixMatchesSide(session, leftBaseCommon_.prefixCount, ModelSide::Ours);
            const bool reuseTheirs =
                !reuseOurs && side == ModelSide::Base && rightBaseCommon_.prefixCount > 0 &&
                commonBasePrefixMatchesSide(session, rightBaseCommon_.prefixCount, ModelSide::Theirs);

            if (reuseOurs || reuseTheirs) {
                CachedCommonGroup& donor = reuseOurs ? leftBaseCommon_ : rightBaseCommon_;
                CachedCommonGroup& other = reuseOurs ? rightBaseCommon_ : leftBaseCommon_;
                RenderGroup nextDelta =
                    buildGroup(base, commonFaces, side, Change::None, true, false, donor.prefixCount);
                std::vector<DrawEntry> nextOrder;
                try {
                    nextOrder = buildDrawOrder(donor.primary, nextDelta);
                } catch (...) {
                    unloadGroup(nextDelta);
                    throw;
                }
                unloadCachedGroup(other);
                unloadGroup(donor.delta);
                unloadCachedGroup(baseCommon_);
                baseCommon_.primary = std::move(donor.primary);
                baseCommon_.prefixCount = donor.prefixCount;
                baseCommon_.delta = std::move(nextDelta);
                baseCommon_.drawOrder = std::move(nextOrder);
                donor.primary = {};
                donor.prefixCount = 0;
                donor.drawOrder.clear();
            } else {
                RenderGroup nextBase = buildGroup(base, commonFaces, side, Change::None, true);
                unloadCachedGroup(leftBaseCommon_);
                unloadCachedGroup(rightBaseCommon_);
                unloadCachedGroup(baseCommon_);
                baseCommon_.primary = std::move(nextBase);
                baseCommon_.prefixCount = commonFaces.indices.size();
            }
            cachedResolved_ = true;
            markSynced(ComparisonSession::FaceBucket::CommonBase);
            anyChanged = true;
        } else if (changed(ComparisonSession::FaceBucket::CommonBase)) {
            const auto side = session.getMode() == "diff" ? ModelSide::Theirs : ModelSide::Base;
            rebuildDelta(baseCommon_, base, commonFaces, side, Change::None, true);
            markSynced(ComparisonSession::FaceBucket::CommonBase);
            anyChanged = true;
        }

        if (changed(ComparisonSession::FaceBucket::OurBase)) {
            rebuildDelta(ourCommon_, ours, ourBaseFaces, ModelSide::Ours, accepted, false);
            markSynced(ComparisonSession::FaceBucket::OurBase);
            anyChanged = true;
        }
        if (changed(ComparisonSession::FaceBucket::TheirBase)) {
            rebuildDelta(theirCommon_, theirs, theirBaseFaces, ModelSide::Theirs, accepted, false);
            markSynced(ComparisonSession::FaceBucket::TheirBase);
            anyChanged = true;
        }

        const auto rebuildActive = [&](RenderGroup& target, const std::vector<std::array<float, 3>>& vertices,
                                       const ComparisonSession::Faces& faces, ModelSide side, Change change,
                                       ComparisonSession::FaceBucket bucket) {
            if (!changed(bucket)) return;
            RenderGroup next = buildGroup(vertices, faces, side, change, false, true);
            unloadGroup(target);
            target = std::move(next);
            markSynced(bucket);
            anyChanged = true;
        };

        rebuildActive(ourAdds_, ours, session.getOurAddedFaces(), ModelSide::Ours, Change::Added,
                      ComparisonSession::FaceBucket::OurAdds);
        rebuildActive(ourRemoves_, base, session.getOurRemovedFaces(), ModelSide::Base, Change::Removed,
                      ComparisonSession::FaceBucket::OurRemoves);
        rebuildActive(theirAdds_, theirs, session.getTheirAddedFaces(), ModelSide::Theirs, Change::Added,
                      ComparisonSession::FaceBucket::TheirAdds);
        rebuildActive(theirRemoves_, base, session.getTheirRemovedFaces(), ModelSide::Base, Change::Removed,
                      ComparisonSession::FaceBucket::TheirRemoves);

        cachedResolved_ = resolved;
        if (anyChanged) bounds_ = computeBounds();
    }

    std::optional<BoundingBox> MeshRenderer::computeBounds() const {
        std::optional<BoundingBox> bounds;
        for (const auto* group :
             {&baseCommon_.primary, &baseCommon_.delta, &leftBaseCommon_.primary, &leftBaseCommon_.delta,
              &rightBaseCommon_.primary, &rightBaseCommon_.delta, &ourCommon_.primary, &ourCommon_.delta,
              &theirCommon_.primary, &theirCommon_.delta, &ourAdds_, &ourRemoves_, &theirAdds_, &theirRemoves_}) {
            if (!group->bounds) continue;
            const auto& box = *group->bounds;
            if (bounds) {
                bounds->min = Vector3Min(bounds->min, box.min);
                bounds->max = Vector3Max(bounds->max, box.max);
            } else {
                bounds = box;
            }
        }
        return bounds;
    }

    void MeshRenderer::setChangeTint(Change change) const {
        if (!preview_) return;
        const float useMaterials = showMaterials_ && (showTints_ || change == Change::None) ? 1.0f : 0.0f;
        float tint[4]{};
        if (showTints_ && change == Change::Added) {
            tint[1] = 1.0f;
            tint[2] = 0.2f;
            tint[3] = 0.45f;
        } else if (showTints_ && change == Change::Removed) {
            tint[0] = 1.0f;
            tint[1] = 0.1f;
            tint[3] = 0.45f;
        }
        SetShaderValue(lighting_, useMaterialsLocation_, &useMaterials, SHADER_UNIFORM_FLOAT);
        SetShaderValue(lighting_, tintLocation_, tint, SHADER_UNIFORM_VEC4);
    }

    void MeshRenderer::drawGroup(const RenderGroup& group, Change change) const {
        if (group.model.meshCount == 0) return;
        setChangeTint(change);
        DrawModel(group.model, {0, 0, 0}, 1.0f, WHITE);
    }

    void MeshRenderer::drawCachedGroup(const CachedCommonGroup& group, Change change) const {
        if (group.drawOrder.empty()) {
            // Only bypass interleaving when prefix is truly empty (no faces) or delta has no meshes.
            if (group.primary.textureOrder.empty()) {
                drawGroup(group.delta, change);
            } else if (group.delta.model.meshCount == 0) {
                drawGroup(group.primary, change);
            }
            return;
        }

        setChangeTint(change);
        for (const auto& entry : group.drawOrder) {
            const ::Model& model = entry.fromDelta ? group.delta.model : group.primary.model;
            for (int i = entry.meshBegin; i < entry.meshEnd; ++i) {
                DrawMesh(model.meshes[i], model.materials[entry.materialIndex], model.transform);
            }
        }
    }

    void MeshRenderer::drawOutline(const RenderGroup& group) const {
        const auto& lines = group.outline;
        for (std::size_t i = 0; i < lines.size(); i += 2) DrawLine3D(lines[i], lines[i + 1], GRAY);
    }

    void MeshRenderer::drawOutlines(const CachedCommonGroup& accepted, const RenderGroup& added,
                                    const RenderGroup& removed) const {
        if (!preview_) return;
        drawOutline(accepted.primary);
        drawOutline(accepted.delta);
        drawOutline(added);
        drawOutline(removed);
    }

    void MeshRenderer::drawFullView() const {
        drawCachedGroup(baseCommon_);
        drawCachedGroup(ourCommon_, Change::Added);
        drawCachedGroup(theirCommon_, Change::Added);

        BeginBlendMode(BLEND_ALPHA);
        drawGroup(ourAdds_, Change::Added);
        drawGroup(ourRemoves_, Change::Removed);
        drawGroup(theirAdds_, Change::Added);
        drawGroup(theirRemoves_, Change::Removed);
        EndBlendMode();
        drawOutlines(ourCommon_, ourAdds_, ourRemoves_);
        drawOutlines(theirCommon_, theirAdds_, theirRemoves_);
    }

    void MeshRenderer::drawLeftView() const {
        drawCachedGroup(preview_ ? leftBaseCommon_ : baseCommon_);
        drawCachedGroup(ourCommon_, Change::Added);

        BeginBlendMode(BLEND_ALPHA);
        drawGroup(ourAdds_, Change::Added);
        drawGroup(ourRemoves_, Change::Removed);
        EndBlendMode();
        drawOutlines(ourCommon_, ourAdds_, ourRemoves_);
    }

    void MeshRenderer::drawRightView() const {
        drawCachedGroup(preview_ ? rightBaseCommon_ : baseCommon_);
        drawCachedGroup(theirCommon_, Change::Added);

        BeginBlendMode(BLEND_ALPHA);
        drawGroup(theirAdds_, Change::Added);
        drawGroup(theirRemoves_, Change::Removed);
        EndBlendMode();
        drawOutlines(theirCommon_, theirAdds_, theirRemoves_);
    }

    void MeshRenderer::drawHighlight(const ComparisonSession& session) {
        if (session.getTotalConflicts() == 0) return;

        int idx = session.getSelectedIndex();
        const std::vector<std::size_t>* face = nullptr;
        const std::vector<std::array<float, 3>>* vertices = nullptr;

        if (idx < session.getOurAddedIndices().size()) {
            face = &session.getOurAddedIndices()[idx];
            vertices = &session.getOurVertices();
        } else if ((idx -= session.getOurAddedIndices().size()) < session.getOurRemovedIndices().size()) {
            face = &session.getOurRemovedIndices()[idx];
            vertices = &session.getBaseVertices();
        } else if ((idx -= session.getOurRemovedIndices().size()) < session.getTheirAddedIndices().size()) {
            face = &session.getTheirAddedIndices()[idx];
            vertices = &session.getTheirVertices();
        } else {
            idx -= session.getTheirAddedIndices().size();
            face = &session.getTheirRemovedIndices()[idx];
            vertices = &session.getBaseVertices();
        }

        std::vector<Vector3> points;
        points.reserve(face->size());
        for (std::size_t vIdx : *face) {
            points.push_back({(*vertices)[vIdx][0], (*vertices)[vIdx][1], (*vertices)[vIdx][2]});
        }
        if (points.size() < 3) return;

        float pulse = (sinf(GetTime() * 6.0f) + 1.0f) / 2.0f;

        unsigned char fillAlpha = (unsigned char)(50 + pulse * 100);
        Color highlightColor = {255, 255, 255, fillAlpha};
        for (std::size_t i = 1; i < points.size() - 1; ++i)
            DrawTriangle3D(points[0], points[i], points[i + 1], highlightColor);

        unsigned char edgeAlpha = (unsigned char)(100 + pulse * 155);
        Color edgeColor = {0, 0, 0, edgeAlpha};
        for (std::size_t i = 0; i < points.size(); ++i)
            DrawLine3D(points[i], points[(i + 1) % points.size()], edgeColor);
    }

    MeshRenderer::~MeshRenderer() {
        unloadModels();
        unloadTextures();
        if (lighting_.id) UnloadShader(lighting_);
    }

    void MeshRenderer::unloadGroup(RenderGroup& group) {
        if (group.model.meshCount) {
            for (int i = 0; i < group.model.materialCount; ++i) {
                if (group.model.materials[i].maps) {
                    // Cached textures are owned by textureCache_; prevent UnloadModel from freeing them.
                    group.model.materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = Texture2D{};
                }
            }
            UnloadModel(group.model);
        }
        group = {};
    }

    void MeshRenderer::unloadCachedGroup(CachedCommonGroup& group) {
        unloadGroup(group.primary);
        unloadGroup(group.delta);
        group.drawOrder.clear();
        group.prefixCount = 0;
    }

    void MeshRenderer::unloadModels() {
        bounds_.reset();
        hasCache_ = false;
        cachedSessionId_ = 0;
        cachedResolved_ = false;
        cachedRevisions_ = {};
        for (auto* cached : {&baseCommon_, &leftBaseCommon_, &rightBaseCommon_, &ourCommon_, &theirCommon_}) {
            unloadCachedGroup(*cached);
        }
        for (auto* group : {&ourAdds_, &ourRemoves_, &theirAdds_, &theirRemoves_}) {
            unloadGroup(*group);
        }
    }

    void MeshRenderer::initLighting() {
        if (lighting_.id) return;
        lighting_ = LoadShaderFromMemory(lightingVs, lightingFs);

        const float ambient[4] = {0.5f, 0.5f, 0.5f, 1.0f};
        const float lightDir[3] = {0.5f, 1.0f, 0.8f};
        const float lightCol[4] = {0.9f, 0.9f, 0.9f, 1.0f};
        const float useMaterials = 1.0f;

        SetShaderValue(lighting_, GetShaderLocation(lighting_, "ambient"), ambient, SHADER_UNIFORM_VEC4);
        SetShaderValue(lighting_, GetShaderLocation(lighting_, "lightPos"), lightDir, SHADER_UNIFORM_VEC3);
        SetShaderValue(lighting_, GetShaderLocation(lighting_, "lightColor"), lightCol, SHADER_UNIFORM_VEC4);
        tintLocation_ = GetShaderLocation(lighting_, "changeTint");
        useMaterialsLocation_ = GetShaderLocation(lighting_, "useMaterials");
        SetShaderValue(lighting_, useMaterialsLocation_, &useMaterials, SHADER_UNIFORM_FLOAT);
        // Leave a little depth separation for the coplanar polygon outlines.
        const float depthBias = preview_ ? 0.0000005f : 0.0f;
        SetShaderValue(lighting_, GetShaderLocation(lighting_, "depthBias"), &depthBias, SHADER_UNIFORM_FLOAT);
    }
} // namespace Morf
