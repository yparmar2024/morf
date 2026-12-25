// morf - core/src/merge/comparison_session.cpp
#include "morf/geometry/aabb.hpp"
#include "morf/merge/comparison_session.hpp"
#include "morf/performance/timing.hpp"

#include <algorithm>
#include <cstdint>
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
    void ComparisonSession::FaceList::take(FaceList& from, std::size_t index) {
        const bool tracked = !from.sources.empty();
        if (tracked) sources.push_back(from.sources[index]);
        try {
            indices.push_back(std::move(from.indices[index]));
        } catch (...) {
            if (tracked) sources.pop_back();
            throw;
        }
    }

    void ComparisonSession::FaceList::erase(std::size_t index) {
        indices.erase(indices.begin() + index);
        if (!sources.empty()) sources.erase(sources.begin() + index);
    }

    void ComparisonSession::FaceList::reserve(std::size_t capacity, bool trackSources) {
        indices.reserve(capacity);
        if (trackSources) sources.reserve(capacity);
    }

    ComparisonSession::ComparisonSession(const std::array<const std::vector<std::array<float, 3>>*, 3>& verticePtrs,
                                         const std::array<const std::vector<std::vector<std::size_t>>*, 6>& indicePtrs,
                                         const std::string& mode, const std::array<const DeltaSources*, 2>& sources)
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
        if (mode_ == "merge" && static_cast<bool>(sources[0]) != static_cast<bool>(sources[1]))
            throw std::invalid_argument("Both merge sides must track source faces together.");
        const auto loadFaces = [&](std::size_t input, const std::vector<std::size_t> DeltaSources::* member) {
            FaceList faces;
            const auto* side = sources[input / 3];
            faces.indices = *indicePtrs[input];
            if (side) {
                faces.sources = side->*member;
                if (faces.size() != faces.sources.size())
                    throw std::invalid_argument("Geometry and source face counts differ.");
            }
            return faces;
        };

        activeRightAdds_ = loadFaces(4, &DeltaSources::added);
        activeRightRemoves_ = loadFaces(5, &DeltaSources::removed);
        if (mode_ == "diff") {
            inactiveBaseIndices_ = loadFaces(3, &DeltaSources::commonBase);
        } else {
            auto isLess = [&](const std::vector<std::size_t>& a, const std::vector<std::size_t>& b) -> bool {
                if (a.size() != b.size()) return a.size() < b.size();

                for (std::size_t i = 0; i < a.size(); ++i) {
                    if (baseVertices_[a[i]] < baseVertices_[b[i]]) return true;
                    if (baseVertices_[a[i]] > baseVertices_[b[i]]) return false;
                }
                return false;
            };

            const auto& leftCommon = *indicePtrs[0];
            const auto& rightCommon = *indicePtrs[3];
            if (sources[0] && (sources[0]->commonBase.size() != leftCommon.size() ||
                               sources[1]->commonBase.size() != rightCommon.size()))
                throw std::invalid_argument("Geometry and common source face counts differ.");
            std::size_t left = 0, right = 0;
            while (left < leftCommon.size() && right < rightCommon.size()) {
                if (isLess(leftCommon[left], rightCommon[right])) {
                    ++left;
                } else if (isLess(rightCommon[right], leftCommon[left])) {
                    ++right;
                } else {
                    inactiveBaseIndices_.indices.push_back(leftCommon[left]);
                    if (sources[0]) inactiveBaseIndices_.sources.push_back(sources[0]->commonBase[left]);
                    ++left;
                    ++right;
                }
            }

            activeLeftAdds_ = loadFaces(1, &DeltaSources::added);
            activeLeftRemoves_ = loadFaces(2, &DeltaSources::removed);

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

        const auto hasRemaining = [](const std::vector<FaceAction>& plan) {
            return std::any_of(plan.begin(), plan.end(),
                               [](FaceAction action) { return action == FaceAction::Remaining; });
        };
        const bool hasLeftAdds = hasRemaining(leftAddPlan);
        const bool hasLeftRemoves = hasRemaining(leftRemovePlan);

        struct FaceBoxCandidate {
                std::size_t index;
                AABB box;
        };
        const auto buildCandidates = [](const FaceList& faces, const std::vector<std::array<float, 3>>& vertices,
                                        const std::vector<FaceAction>& plan) {
            std::vector<FaceBoxCandidate> candidates;
            candidates.reserve(static_cast<std::size_t>(std::count(plan.begin(), plan.end(), FaceAction::Remaining)));
            for (std::size_t i = 0; i < plan.size(); ++i) {
                if (plan[i] == FaceAction::Remaining) {
                    candidates.push_back({i, getFaceBox(faces[i], vertices)});
                }
            }
            return candidates;
        };
        const auto rightAddCandidates = (hasLeftAdds || hasLeftRemoves)
                                            ? buildCandidates(activeRightAdds_, rightVertices_, rightAddPlan)
                                            : std::vector<FaceBoxCandidate>{};
        const auto rightRemoveCandidates = hasLeftAdds
                                               ? buildCandidates(activeRightRemoves_, baseVertices_, rightRemovePlan)
                                               : std::vector<FaceBoxCandidate>{};

        // Merge conflicts only occur between the following:
        // - left adds to right adds
        // - left adds to right removes
        // - left removes to right adds
        if (hasLeftAdds && (!rightAddCandidates.empty() || !rightRemoveCandidates.empty())) {
            for (std::size_t i = 0; i < activeLeftAdds_.size(); ++i) {
                if (leftAddPlan[i] == FaceAction::MatchedInactive) continue;
                const AABB lBox = getFaceBox(activeLeftAdds_[i], leftVertices_);

                for (const auto& candidate : rightAddCandidates) {
                    if (boxesOverlap(lBox, candidate.box)) {
                        leftAddPlan[i] = FaceAction::KeepActive;
                        rightAddPlan[candidate.index] = FaceAction::KeepActive;
                    }
                }

                for (const auto& candidate : rightRemoveCandidates) {
                    if (boxesOverlap(lBox, candidate.box)) {
                        leftAddPlan[i] = FaceAction::KeepActive;
                        rightRemovePlan[candidate.index] = FaceAction::KeepActive;
                    }
                }
            }
        }

        if (hasLeftRemoves && !rightAddCandidates.empty()) {
            for (std::size_t i = 0; i < activeLeftRemoves_.size(); ++i) {
                if (leftRemovePlan[i] == FaceAction::Discard) continue;
                const AABB lBox = getFaceBox(activeLeftRemoves_[i], baseVertices_);

                for (const auto& candidate : rightAddCandidates) {
                    if (boxesOverlap(lBox, candidate.box)) {
                        leftRemovePlan[i] = FaceAction::KeepActive;
                        rightAddPlan[candidate.index] = FaceAction::KeepActive;
                    }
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
            inactiveLeftIndices_.reserve(inactiveLeftIndices_.size() + inactiveLeftAddCount,
                                         !activeLeftAdds_.sources.empty());
        }
        if (inactiveRightAddCount > 0) {
            inactiveRightIndices_.reserve(inactiveRightIndices_.size() + inactiveRightAddCount,
                                          !activeRightAdds_.sources.empty());
        }

        for (std::size_t i = 0; i < activeLeftAdds_.size(); ++i) {
            if (leftAddPlan[i] == FaceAction::MatchedInactive) {
                inactiveLeftIndices_.take(activeLeftAdds_, i);
            }
        }
        for (std::size_t i = 0; i < activeLeftAdds_.size(); ++i) {
            if (leftAddPlan[i] == FaceAction::Remaining) {
                inactiveLeftIndices_.take(activeLeftAdds_, i);
            }
        }
        for (std::size_t i = 0; i < activeRightAdds_.size(); ++i) {
            if (rightAddPlan[i] == FaceAction::Remaining) {
                inactiveRightIndices_.take(activeRightAdds_, i);
            }
        }

        const auto compactActive = [](FaceList& faces, const std::vector<FaceAction>& plan) noexcept {
            std::size_t write = 0;
            for (std::size_t read = 0; read < faces.size(); ++read) {
                if (plan[read] == FaceAction::KeepActive) {
                    if (write != read) {
                        faces.indices[write] = std::move(faces.indices[read]);
                        if (!faces.sources.empty()) faces.sources[write] = faces.sources[read];
                    }
                    ++write;
                }
            }
            faces.indices.resize(write);
            if (!faces.sources.empty()) faces.sources.resize(write);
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
            inactiveLeftIndices_.take(activeLeftAdds_, idx);
            activeLeftAdds_.erase(idx);
        } else if ((idx -= activeLeftAdds_.size()) < activeLeftRemoves_.size()) {
            activeLeftRemoves_.erase(idx);
        } else if ((idx -= activeLeftRemoves_.size()) < activeRightAdds_.size()) {
            activeRightAdds_.erase(idx);
        } else {
            idx -= activeRightAdds_.size();
            inactiveBaseIndices_.take(activeRightRemoves_, idx);
            activeRightRemoves_.erase(idx);
        }
        if (getTotalConflicts() > 0 && selected_ >= getTotalConflicts()) selected_ = getTotalConflicts() - 1;
    }

    void ComparisonSession::acceptTheirs() {
        if (getTotalConflicts() == 0) return;
        int idx = selected_;

        if (idx < activeLeftAdds_.size()) {
            activeLeftAdds_.erase(idx);
        } else if ((idx -= activeLeftAdds_.size()) < activeLeftRemoves_.size()) {
            inactiveBaseIndices_.take(activeLeftRemoves_, idx);
            activeLeftRemoves_.erase(idx);
        } else if ((idx -= activeLeftRemoves_.size()) < activeRightAdds_.size()) {
            inactiveRightIndices_.take(activeRightAdds_, idx);
            activeRightAdds_.erase(idx);
        } else {
            idx -= activeRightAdds_.size();
            activeRightRemoves_.erase(idx);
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

        for (const auto& f : inactiveBaseIndices_.indices) addFace(f, baseVertices_);
        for (const auto& f : inactiveLeftIndices_.indices) addFace(f, leftVertices_);
        for (const auto& f : inactiveRightIndices_.indices) addFace(f, rightVertices_);

        return {std::move(mergedVertices), std::move(mergedIndices)};
    }
} // namespace Morf
