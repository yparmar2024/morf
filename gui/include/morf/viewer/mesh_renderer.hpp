/* morf - gui/include/morf/viewer/mesh_renderer.hpp
 * Rendering logic to convert internal model to Raylib-facing model
 */
#pragma once
#include "morf/merge/comparison_session.hpp"
#include "raylib.h"

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>

namespace Morf {
    class MaterialPreview;

    class MeshRenderer {
        private:
            enum class Change { None, Added, Removed };

            struct RenderGroup {
                    ::Model model{};
                    std::vector<Vector3> outline;
            };

            RenderGroup baseCommon_, leftBaseCommon_, rightBaseCommon_;
            RenderGroup ourCommon_, theirCommon_;
            RenderGroup ourAdds_, ourRemoves_, theirAdds_, theirRemoves_;

            const MaterialPreview* preview_;
            std::unordered_map<std::string, std::optional<Texture2D>> textureCache_;
            std::unordered_map<std::string, const Texture2D*> texturePathCache_;
            Shader lighting_{};
            std::optional<BoundingBox> bounds_;
            int tintLocation_ = -1;
            int useMaterialsLocation_ = -1;
            bool showTints_ = true;
            bool showMaterials_ = true;

            std::optional<BoundingBox> computeBounds() const;
            const Texture2D* loadTexture(const std::filesystem::path& path);
            void unloadTextures();
            void unloadModels();
            void initLighting();
            void drawGroup(const RenderGroup& group, Change change = Change::None) const;
            void drawOutlines(const RenderGroup& accepted, const RenderGroup& added, const RenderGroup& removed) const;

        public:
            explicit MeshRenderer(const MaterialPreview* preview = nullptr) : preview_(preview) {}
            ~MeshRenderer();
            MeshRenderer(const MeshRenderer&) = delete;
            MeshRenderer& operator=(const MeshRenderer&) = delete;

            void createModels(const ComparisonSession& session);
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
