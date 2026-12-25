/* morf - core/include/morf/merge/comparison_session.hpp
 * Session logic to store current model states
 */
#pragma once
#include "morf/compare/delta.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace Morf {
    class ComparisonSession {
        public:
            struct Faces {
                    std::vector<std::vector<std::size_t>> indices;
                    std::vector<std::size_t> sources;
            };

            enum class FaceBucket : std::size_t {
                CommonBase = 0,
                OurBase,
                TheirBase,
                OurAdds,
                OurRemoves,
                TheirAdds,
                TheirRemoves,
                Count
            };
            static constexpr std::size_t faceBucketCount = static_cast<std::size_t>(FaceBucket::Count);
            using FaceRevisions = std::array<std::uint64_t, faceBucketCount>;

        private:
            struct FaceList : Faces {
                    void take(FaceList& from, std::size_t index);
                    void erase(std::size_t index);
                    void reserve(std::size_t capacity, bool trackSources);
                    bool empty() const { return indices.empty(); }
                    std::size_t size() const { return indices.size(); }
                    const std::vector<std::size_t>& operator[](std::size_t index) const { return indices[index]; }
            };
            const std::vector<std::array<float, 3>>& baseVertices_;
            const std::vector<std::array<float, 3>>& leftVertices_;
            const std::vector<std::array<float, 3>>& rightVertices_;

            FaceList inactiveBaseIndices_;
            FaceList inactiveLeftIndices_;
            FaceList inactiveRightIndices_;

            FaceList activeLeftAdds_;
            FaceList activeLeftRemoves_;
            FaceList activeRightAdds_;
            FaceList activeRightRemoves_;

            const std::string mode_;
            std::uint64_t sessionId_ = 0;
            FaceRevisions revisions_{};
            int selected_ = 0;

            void bumpRevision(FaceBucket bucket) noexcept { ++revisions_[static_cast<std::size_t>(bucket)]; }

        public:
            // Vertex vectors are borrowed: keep them alive and unchanged for the session's lifetime.
            // Face vectors are copied during construction.
            ComparisonSession(const std::array<const std::vector<std::array<float, 3>>*, 3>& verticePtrs,
                              const std::array<const std::vector<std::vector<std::size_t>>*, 6>& indicePtrs,
                              const std::string& mode, const std::array<const DeltaSources*, 2>& sources = {});
            ComparisonSession(const ComparisonSession& other);
            ComparisonSession(ComparisonSession&& other) noexcept;
            void autoMerge();

            int getTotalConflicts() const;
            void nextConflict();
            void prevConflict();
            void acceptOurs();
            void acceptTheirs();

            bool isResolved() const {
                return (mode_ == "diff" || (mode_ == "merge" && activeLeftAdds_.empty() && activeLeftRemoves_.empty() &&
                                            activeRightAdds_.empty() && activeRightRemoves_.empty()))
                           ? true
                           : false;
            }
            const std::string& getMode() const { return mode_; }
            std::uint64_t getSessionId() const noexcept { return sessionId_; }
            const FaceRevisions& getFaceRevisions() const noexcept { return revisions_; }
            int getSelectedIndex() const { return selected_; }

            const std::vector<std::array<float, 3>>& getBaseVertices() const { return baseVertices_; }
            const std::vector<std::array<float, 3>>& getOurVertices() const { return leftVertices_; }
            const std::vector<std::array<float, 3>>& getTheirVertices() const { return rightVertices_; }

            const std::vector<std::vector<std::size_t>>& getCommonBaseIndices() const {
                return inactiveBaseIndices_.indices;
            }
            const std::vector<std::vector<std::size_t>>& getOurBaseIndices() const {
                return inactiveLeftIndices_.indices;
            }
            const std::vector<std::vector<std::size_t>>& getTheirBaseIndices() const {
                return inactiveRightIndices_.indices;
            }

            const std::vector<std::vector<std::size_t>>& getOurAddedIndices() const { return activeLeftAdds_.indices; }
            const std::vector<std::vector<std::size_t>>& getOurRemovedIndices() const {
                return activeLeftRemoves_.indices;
            }
            const std::vector<std::vector<std::size_t>>& getTheirAddedIndices() const {
                return activeRightAdds_.indices;
            }
            const std::vector<std::vector<std::size_t>>& getTheirRemovedIndices() const {
                return activeRightRemoves_.indices;
            }

            const Faces& getCommonBaseFaces() const { return inactiveBaseIndices_; }
            const Faces& getOurBaseFaces() const { return inactiveLeftIndices_; }
            const Faces& getTheirBaseFaces() const { return inactiveRightIndices_; }
            const Faces& getOurAddedFaces() const { return activeLeftAdds_; }
            const Faces& getOurRemovedFaces() const { return activeLeftRemoves_; }
            const Faces& getTheirAddedFaces() const { return activeRightAdds_; }
            const Faces& getTheirRemovedFaces() const { return activeRightRemoves_; }

            const std::pair<std::vector<std::array<float, 3>>, std::vector<std::vector<std::size_t>>>
            getMergedGeometry() const;
    };
} // namespace Morf
