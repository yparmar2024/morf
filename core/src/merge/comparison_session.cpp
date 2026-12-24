// morf - core/src/merge/comparison_session.cpp
#include "morf/geometry/aabb.hpp"
#include "morf/merge/comparison_session.hpp"
#include "morf/performance/timing.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace Morf {
    namespace {
        const std::vector<std::array<float, 3>>& requireVertices(const std::vector<std::array<float, 3>>* vertices) {
            if (!vertices) throw std::invalid_argument("Session requires non-null vertex arrays.");
            return *vertices;
        }
    } // namespace
    ComparisonSession::ComparisonSession(const std::array<const std::vector<std::array<float, 3>>*, 3>& verticePtrs,
                                         const std::array<const std::vector<std::vector<std::size_t>>*, 6>& indicePtrs,
                                         const std::string& mode)
        : baseVertices_(requireVertices(verticePtrs[0])), leftVertices_(requireVertices(verticePtrs[1])),
          rightVertices_(requireVertices(verticePtrs[2])), mode_(mode) {
        ScopedPhase phase("Prepare session");
        if (mode_ != "diff" && mode_ != "merge") throw std::invalid_argument("Invalid session mode.");
        // Common and removed faces use base indices; additions use their own side.
        const std::array<const std::vector<std::array<float, 3>>*, 6> faceVertices = {
            &baseVertices_, &leftVertices_, &baseVertices_, &baseVertices_, &rightVertices_, &baseVertices_};
        for (std::size_t i = mode_ == "diff" ? 3 : 0; i < indicePtrs.size(); ++i) {
            if (!indicePtrs[i]) throw std::invalid_argument("Session requires non-null face arrays.");
            const auto& vertices = *faceVertices[i];
            for (const auto& face : *indicePtrs[i]) {
                if (face.size() < 3) throw std::invalid_argument("Face must have at least three vertices.");
                for (auto index : face)
                    if (index >= vertices.size()) throw std::out_of_range("Session face index out of range.");
            }
        }
        if (mode_ == "diff") {
            inactiveBaseIndices_ = *(indicePtrs[3]);
            inactiveLeftIndices_ = {};
            inactiveRightIndices_ = {};

            activeLeftAdds_ = {};
            activeLeftRemoves_ = {};
            activeRightAdds_ = *(indicePtrs[4]);
            activeRightRemoves_ = *(indicePtrs[5]);
        } else if (mode_ == "merge") {
            auto isLess = [&](const std::vector<std::size_t>& a, const std::vector<std::size_t>& b) -> bool {
                if (a.size() != b.size()) return a.size() < b.size();

                for (std::size_t i = 0; i < a.size(); ++i) {
                    if (baseVertices_[a[i]] < baseVertices_[b[i]]) return true;
                    if (baseVertices_[a[i]] > baseVertices_[b[i]]) return false;
                }
                return false;
            };

            std::set_intersection((*indicePtrs[0]).begin(), (*indicePtrs[0]).end(), (*indicePtrs[3]).begin(),
                                  (*indicePtrs[3]).end(), std::back_inserter(inactiveBaseIndices_), isLess);
            inactiveLeftIndices_ = {};
            inactiveRightIndices_ = {};

            activeLeftAdds_ = *(indicePtrs[1]);
            activeLeftRemoves_ = *(indicePtrs[2]);
            activeRightAdds_ = *(indicePtrs[4]);
            activeRightRemoves_ = *(indicePtrs[5]);

            autoMerge();
        }
    }

    void ComparisonSession::autoMerge() {
        ScopedPhase phase("Resolve independent edits");
        static_assert(std::is_nothrow_move_constructible_v<std::vector<std::size_t>> &&
                          std::is_nothrow_move_assignable_v<std::vector<std::size_t>> &&
                          std::is_nothrow_destructible_v<std::vector<std::size_t>>,
                      "autoMerge commit requires nothrow vector element transfers.");

        const auto isLess = [&](const std::vector<std::size_t>& baseFace,
                                const std::vector<std::array<float, 3>>& baseVertices,
                                const std::vector<std::size_t>& targetFace,
                                const std::vector<std::array<float, 3>>& targetVertices) -> bool {
            if (baseFace.size() != targetFace.size()) return baseFace.size() < targetFace.size();

            for (std::size_t i = 0; i < baseFace.size(); ++i) {
                if (baseVertices[baseFace[i]] < targetVertices[targetFace[i]]) return true;
                if (baseVertices[baseFace[i]] > targetVertices[targetFace[i]]) return false;
            }
            return false;
        };

        enum class FaceAction : std::uint8_t {
            Discard,
            MatchedInactive,
            Remaining,
            KeepActive,
        };

        std::vector<FaceAction> leftAddPlan(activeLeftAdds_.size(), FaceAction::Remaining);
        std::vector<FaceAction> rightAddPlan(activeRightAdds_.size(), FaceAction::Remaining);

        {
            std::size_t i = 0, j = 0;
            while (i < activeLeftAdds_.size() && j < activeRightAdds_.size()) {
                const auto& leftFace = activeLeftAdds_[i];
                const auto& rightFace = activeRightAdds_[j];

                if (isLess(leftFace, leftVertices_, rightFace, rightVertices_)) {
                    ++i;
                } else if (isLess(rightFace, rightVertices_, leftFace, leftVertices_)) {
                    ++j;
                } else {
                    leftAddPlan[i] = FaceAction::MatchedInactive;
                    rightAddPlan[j] = FaceAction::Discard;
                    ++i;
                    ++j;
                }
            }
        }

        std::vector<FaceAction> leftRemovePlan(activeLeftRemoves_.size(), FaceAction::Remaining);
        std::vector<FaceAction> rightRemovePlan(activeRightRemoves_.size(), FaceAction::Remaining);

        {
            std::size_t i = 0, j = 0;
            while (i < activeLeftRemoves_.size() && j < activeRightRemoves_.size()) {
                const auto& leftFace = activeLeftRemoves_[i];
                const auto& rightFace = activeRightRemoves_[j];

                if (isLess(leftFace, baseVertices_, rightFace, baseVertices_)) {
                    ++i;
                } else if (isLess(rightFace, baseVertices_, leftFace, baseVertices_)) {
                    ++j;
                } else {
                    leftRemovePlan[i] = FaceAction::Discard;
                    rightRemovePlan[j] = FaceAction::Discard;
                    ++i;
                    ++j;
                }
            }
        }

        const auto remainingIndices = [](const std::vector<FaceAction>& plan) {
            std::vector<std::size_t> remaining;
            remaining.reserve(std::count(plan.begin(), plan.end(), FaceAction::Remaining));
            for (std::size_t i = 0; i < plan.size(); ++i)
                if (plan[i] == FaceAction::Remaining) remaining.push_back(i);
            return remaining;
        };
        const auto remainingRightAdds = remainingIndices(rightAddPlan);
        const auto remainingRightRemoves = remainingIndices(rightRemovePlan);

        // Merge conflicts only occur between the following:
        // - left adds to right adds
        // - left adds to right removes
        // - left removes to right adds
        for (std::size_t i = 0; i < activeLeftAdds_.size(); ++i) {
            if (leftAddPlan[i] == FaceAction::MatchedInactive) continue;
            const AABB lBox = getFaceBox(activeLeftAdds_[i], leftVertices_);

            for (std::size_t j : remainingRightAdds) {
                if (boxesOverlap(lBox, getFaceBox(activeRightAdds_[j], rightVertices_))) {
                    leftAddPlan[i] = FaceAction::KeepActive;
                    rightAddPlan[j] = FaceAction::KeepActive;
                }
            }

            for (std::size_t j : remainingRightRemoves) {
                if (boxesOverlap(lBox, getFaceBox(activeRightRemoves_[j], baseVertices_))) {
                    leftAddPlan[i] = FaceAction::KeepActive;
                    rightRemovePlan[j] = FaceAction::KeepActive;
                }
            }
        }

        for (std::size_t i = 0; i < activeLeftRemoves_.size(); ++i) {
            if (leftRemovePlan[i] == FaceAction::Discard) continue;
            const AABB lBox = getFaceBox(activeLeftRemoves_[i], baseVertices_);

            for (std::size_t j : remainingRightAdds) {
                if (boxesOverlap(lBox, getFaceBox(activeRightAdds_[j], rightVertices_))) {
                    leftRemovePlan[i] = FaceAction::KeepActive;
                    rightAddPlan[j] = FaceAction::KeepActive;
                }
            }
        }

        const auto inactiveLeftAddCount =
            static_cast<std::size_t>(std::count_if(leftAddPlan.begin(), leftAddPlan.end(),
                                                   [](FaceAction action) { return action != FaceAction::KeepActive; }));
        const auto inactiveRightAddCount =
            static_cast<std::size_t>(std::count(rightAddPlan.begin(), rightAddPlan.end(), FaceAction::Remaining));

        // Reserve destination vectors before moving any faces so commit cannot throw.
        if (inactiveLeftAddCount > 0) {
            inactiveLeftIndices_.reserve(inactiveLeftIndices_.size() + inactiveLeftAddCount);
        }
        if (inactiveRightAddCount > 0) {
            inactiveRightIndices_.reserve(inactiveRightIndices_.size() + inactiveRightAddCount);
        }

        for (std::size_t i = 0; i < activeLeftAdds_.size(); ++i) {
            if (leftAddPlan[i] == FaceAction::MatchedInactive) {
                inactiveLeftIndices_.push_back(std::move(activeLeftAdds_[i]));
            }
        }
        for (std::size_t i = 0; i < activeLeftAdds_.size(); ++i) {
            if (leftAddPlan[i] == FaceAction::Remaining) {
                inactiveLeftIndices_.push_back(std::move(activeLeftAdds_[i]));
            }
        }
        for (std::size_t i = 0; i < activeRightAdds_.size(); ++i) {
            if (rightAddPlan[i] == FaceAction::Remaining) {
                inactiveRightIndices_.push_back(std::move(activeRightAdds_[i]));
            }
        }

        const auto compactActive = [](std::vector<std::vector<std::size_t>>& faces,
                                      const std::vector<FaceAction>& plan) noexcept {
            std::size_t write = 0;
            for (std::size_t read = 0; read < faces.size(); ++read) {
                if (plan[read] == FaceAction::KeepActive) {
                    if (write != read) faces[write] = std::move(faces[read]);
                    ++write;
                }
            }
            faces.resize(write);
        };

        compactActive(activeLeftAdds_, leftAddPlan);
        compactActive(activeRightAdds_, rightAddPlan);
        compactActive(activeLeftRemoves_, leftRemovePlan);
        compactActive(activeRightRemoves_, rightRemovePlan);

        const int total = getTotalConflicts();
        selected_ = total > 0 ? std::min(selected_, total - 1) : 0;
    }

    int ComparisonSession::getTotalConflicts() const {
        return activeLeftAdds_.size() + activeLeftRemoves_.size() + activeRightAdds_.size() +
               activeRightRemoves_.size();
    };

    void ComparisonSession::nextConflict() {
        int total = getTotalConflicts();
        if (total > 0) selected_ = (selected_ + 1) % total;
    };

    void ComparisonSession::prevConflict() {
        int total = getTotalConflicts();
        if (total > 0) selected_ = (selected_ - 1 + total) % total;
    };

    void ComparisonSession::acceptOurs() {
        if (getTotalConflicts() == 0) return;
        int idx = selected_;

        if (idx < activeLeftAdds_.size()) {
            inactiveLeftIndices_.push_back(std::move(activeLeftAdds_[idx]));
            activeLeftAdds_.erase(activeLeftAdds_.begin() + idx);
        } else if ((idx -= activeLeftAdds_.size()) < activeLeftRemoves_.size()) {
            activeLeftRemoves_.erase(activeLeftRemoves_.begin() + idx);
        } else if ((idx -= activeLeftRemoves_.size()) < activeRightAdds_.size()) {
            activeRightAdds_.erase(activeRightAdds_.begin() + idx);
        } else {
            idx -= activeRightAdds_.size();
            inactiveBaseIndices_.push_back(std::move(activeRightRemoves_[idx]));
            activeRightRemoves_.erase(activeRightRemoves_.begin() + idx);
        }
        if (getTotalConflicts() > 0 && selected_ >= getTotalConflicts()) selected_ = getTotalConflicts() - 1;
    }

    void ComparisonSession::acceptTheirs() {
        if (getTotalConflicts() == 0) return;
        int idx = selected_;

        if (idx < activeLeftAdds_.size()) {
            activeLeftAdds_.erase(activeLeftAdds_.begin() + idx);
        } else if ((idx -= activeLeftAdds_.size()) < activeLeftRemoves_.size()) {
            inactiveBaseIndices_.push_back(std::move(activeLeftRemoves_[idx]));
            activeLeftRemoves_.erase(activeLeftRemoves_.begin() + idx);
        } else if ((idx -= activeLeftRemoves_.size()) < activeRightAdds_.size()) {
            inactiveRightIndices_.push_back(std::move(activeRightAdds_[idx]));
            activeRightAdds_.erase(activeRightAdds_.begin() + idx);
        } else {
            idx -= activeRightAdds_.size();
            activeRightRemoves_.erase(activeRightRemoves_.begin() + idx);
        }
        if (getTotalConflicts() > 0 && selected_ >= getTotalConflicts()) selected_ = getTotalConflicts() - 1;
    }

    const std::pair<std::vector<std::array<float, 3>>, std::vector<std::vector<std::size_t>>>
    ComparisonSession::getMergedGeometry() const {
        std::vector<std::array<float, 3>> mergedVertices;
        std::vector<std::vector<std::size_t>> mergedIndices;
        std::map<std::array<float, 3>, std::size_t> vertexMap;
        std::set<std::vector<std::size_t>> uniqueFaces;

        auto addFace = [&](const std::vector<std::size_t>& faceIndices,
                           const std::vector<std::array<float, 3>>& sourceVertices) {
            std::vector<std::size_t> newFaceIndices;
            newFaceIndices.reserve(faceIndices.size());
            for (std::size_t vIdx : faceIndices) {
                const auto& pt = sourceVertices[vIdx];

                const auto [it, inserted] = vertexMap.try_emplace(pt, mergedVertices.size());
                if (inserted) mergedVertices.push_back(pt);
                newFaceIndices.push_back(it->second);
            }

            if (uniqueFaces.insert(newFaceIndices).second) {
                mergedIndices.push_back(std::move(newFaceIndices));
            }
        };

        for (const auto& f : inactiveBaseIndices_) addFace(f, baseVertices_);
        for (const auto& f : inactiveLeftIndices_) addFace(f, leftVertices_);
        for (const auto& f : inactiveRightIndices_) addFace(f, rightVertices_);

        return {std::move(mergedVertices), std::move(mergedIndices)};
    }
} // namespace Morf
