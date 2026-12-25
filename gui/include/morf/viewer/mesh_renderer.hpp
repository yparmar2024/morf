/* morf - gui/include/morf/viewer/mesh_renderer.hpp
 * Rendering logic to convert internal model to Raylib-facing model
 */
#pragma once
#include "morf/merge/comparison_session.hpp"
#include "raylib.h"

#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>

namespace Morf {
    enum class ModelSide;
    class MaterialPreview;

    class MeshRenderer {
        private:
            enum class Change { None, Added, Removed };

            struct RenderGroup {
                    ::Model model{};
                    std::vector<Vector3> outline;
                    std::vector<const Texture2D*> textureOrder;
                    std::optional<BoundingBox> bounds;
            };

            struct DrawEntry {
                    int meshBegin = 0;
                    int meshEnd = 0;
                    int materialIndex = 0;
                    bool fromDelta = false;
            };

            struct CachedCommonGroup {
                    RenderGroup primary;
                    RenderGroup delta;
                    std::vector<DrawEntry> drawOrder;
                    std::size_t prefixCount = 0;
            };

            CachedCommonGroup baseCommon_, leftBaseCommon_, rightBaseCommon_;
            CachedCommonGroup ourCommon_, theirCommon_;
            RenderGroup ourAdds_, ourRemoves_, theirAdds_, theirRemoves_;

            const MaterialPreview* preview_;
            std::unordered_map<std::string, std::optional<Texture2D>> textureCache_;
            std::unordered_map<std::string, const Texture2D*> texturePathCache_;
            Shader lighting_{};
            std::optional<BoundingBox> bounds_;
            std::uint64_t cachedSessionId_ = 0;
            ComparisonSession::FaceRevisions cachedRevisions_{};
            int tintLocation_ = -1;
            int useMaterialsLocation_ = -1;
            bool showTints_ = true;
            bool showMaterials_ = true;
            bool cachedResolved_ = false;
            bool hasCache_ = false;

            std::optional<BoundingBox> computeBounds() const;
            const Texture2D* loadTexture(const std::filesystem::path& path);
            bool commonBasePrefixMatchesSide(const ComparisonSession& session, std::size_t count, ModelSide side) const;
            RenderGroup buildGroup(const std::vector<std::array<float, 3>>& vertices,
                                   const ComparisonSession::Faces& faces, ModelSide side, Change change,
                                   bool common = false, bool overlay = false, std::size_t start = 0,
                                   std::size_t end = std::numeric_limits<std::size_t>::max());
            void rebuildDelta(CachedCommonGroup& target, const std::vector<std::array<float, 3>>& vertices,
                              const ComparisonSession::Faces& faces, ModelSide side, Change change, bool common);
            static std::vector<DrawEntry> buildDrawOrder(const RenderGroup& primary, const RenderGroup& delta);
            static void unloadGroup(RenderGroup& group);
            static void unloadCachedGroup(CachedCommonGroup& group);
            void unloadTextures();
            void unloadModels();
            void initLighting();
            void setChangeTint(Change change) const;
            void drawGroup(const RenderGroup& group, Change change = Change::None) const;
            void drawCachedGroup(const CachedCommonGroup& group, Change change = Change::None) const;
            void drawOutline(const RenderGroup& group) const;
            void drawOutlines(const CachedCommonGroup& accepted, const RenderGroup& added,
                              const RenderGroup& removed) const;

        public:
            explicit MeshRenderer(const MaterialPreview* preview = nullptr) : preview_(preview) {}
            ~MeshRenderer();
            MeshRenderer(const MeshRenderer&) = delete;
            MeshRenderer& operator=(const MeshRenderer&) = delete;

            void createModels(const ComparisonSession& session);
            void updateModels(const ComparisonSession& session);
            std::optional<BoundingBox> bounds() const { return bounds_; }
            void setShowTints(bool show) { showTints_ = show; }
            void setShowMaterials(bool show) {
                if (preview_) showMaterials_ = show;
            }
            void drawFullView() const;
            void drawLeftView() const;
            void drawRightView() const;
            void drawHighlight(const ComparisonSession& session);
    };
} // namespace Morf
