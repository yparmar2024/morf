// morf - core/src/merge/comparison_session.cpp
#include "morf/geometry/aabb.hpp"
#include "morf/merge/comparison_session.hpp"
#include "morf/performance/timing.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace Morf {
    namespace {
        std::atomic<std::uint64_t> nextSessionId{1};

        enum class FaceAction : std::uint8_t {
            Discard,
            MatchedInactive,
            Remaining,
            KeepActive,
        };

        struct FaceBoxCandidate {
                std::size_t index;
                AABB box;
        };

        const std::vector<std::array<float, 3>>& requireVertices(const std::vector<std::array<float, 3>>* vertices) {
            if (!vertices) throw std::invalid_argument("Session requires non-null vertex arrays.");
            return *vertices;
        }

        std::array<float, 2> axisBounds(const AABB& box, int axis) {
            if (axis == 0) return {box.minX, box.maxX};
            if (axis == 1) return {box.minY, box.maxY};
            return {box.minZ, box.maxZ};
        }

        void markOverlapsPairwise(const std::vector<FaceBoxCandidate>& left, const std::vector<FaceBoxCandidate>& right,
                                  std::vector<FaceAction>& leftPlan, std::vector<FaceAction>& rightPlan) {
            for (const auto& a : left) {
                for (const auto& b : right) {
                    if (boxesOverlap(a.box, b.box)) {
                        leftPlan[a.index] = FaceAction::KeepActive;
                        rightPlan[b.index] = FaceAction::KeepActive;
                    }
                }
            }
        }

        void markConflicts(const std::vector<FaceBoxCandidate>& left, const std::vector<FaceBoxCandidate>& right,
                           std::vector<FaceAction>& leftPlan, std::vector<FaceAction>& rightPlan) {
            if (left.empty() || right.empty()) return;
            // Keep cached pairwise scans for small or highly imbalanced groups where event sorting costs more.
            constexpr std::size_t kSweepPairwiseLimit = 4096;
            constexpr std::size_t kSweepMinSideSize = 3;
            if (left.size() <= kSweepPairwiseLimit / right.size() ||
                std::min(left.size(), right.size()) < kSweepMinSideSize) {
                markOverlapsPairwise(left, right, leftPlan, rightPlan);
                return;
            }

            const std::array<const std::vector<FaceBoxCandidate>*, 2> lists{&left, &right};
            const std::array<std::vector<FaceAction>*, 2> plans{&leftPlan, &rightPlan};

            // Pick the axis with the highest spread-to-width ratio to keep the active sets small.
            // Fall back to pairwise comparison on non-finite bounds so sorting keeps a strict weak ordering.
            int axis = 0;
            double bestScore = -1.0;
            for (int dim = 0; dim < 3; ++dim) {
                double minCoord = std::numeric_limits<double>::infinity();
                double maxCoord = -minCoord;
                double totalWidth = 0.0;
                for (const auto* list : lists) {
                    for (const auto& item : *list) {
                        const auto range = axisBounds(item.box, dim);
                        if (!std::isfinite(range[0]) || !std::isfinite(range[1])) {
                            markOverlapsPairwise(left, right, leftPlan, rightPlan);
                            return;
                        }
                        minCoord = std::min(minCoord, static_cast<double>(range[0]));
                        maxCoord = std::max(maxCoord, static_cast<double>(range[1]));
                        totalWidth += static_cast<double>(range[1]) - static_cast<double>(range[0]);
                    }
                }
                const double score = (maxCoord - minCoord) / std::max(totalWidth, 1e-20);
                if (score > bestScore) {
                    bestScore = score;
                    axis = dim;
                }
            }

            struct Event {
                    float point;
                    std::size_t index;
                    unsigned side;
                    bool end;
            };
            std::vector<Event> events;
            events.reserve(2 * (left.size() + right.size()));
            std::array<std::vector<std::size_t>, 2> active;
            std::array<std::vector<std::size_t>, 2> position;
            std::array<std::size_t, 2> unmarked{};
            for (unsigned side = 0; side < 2; ++side) {
                const auto& list = *lists[side];
                active[side].reserve(list.size());
                position[side].resize(list.size());
                for (std::size_t i = 0; i < list.size(); ++i) {
                    const auto range = axisBounds(list[i].box, axis);
                    events.push_back({range[0], i, side, false});
                    events.push_back({range[1], i, side, true});
                }
            }
            // Closed-interval semantics: starts precede ends at equal coordinates so touching/zero-width boxes overlap.
            std::sort(events.begin(), events.end(), [](const Event& a, const Event& b) {
                if (a.point != b.point) return a.point < b.point;
                return a.end < b.end;
            });

            for (const Event& event : events) {
                const unsigned side = event.side;
                const unsigned opposite = 1 - side;
                const auto& item = (*lists[side])[event.index];
                auto& state = (*plans[side])[item.index];
                if (event.end) {
                    if (state != FaceAction::KeepActive) --unmarked[side];
                    const std::size_t at = position[side][event.index];
                    active[side][at] = active[side].back();
                    position[side][active[side][at]] = at;
                    active[side].pop_back();
                    continue;
                }
                for (const std::size_t oppositeIndex : active[opposite]) {
                    if (state == FaceAction::KeepActive && unmarked[opposite] == 0) break;
                    const auto& other = (*lists[opposite])[oppositeIndex];
                    auto& otherState = (*plans[opposite])[other.index];
                    if (state == FaceAction::KeepActive && otherState == FaceAction::KeepActive) continue;
                    if (boxesOverlap(item.box, other.box)) {
                        state = FaceAction::KeepActive;
                        if (otherState != FaceAction::KeepActive) {
                            otherState = FaceAction::KeepActive;
                            --unmarked[opposite];
                        }
                    }
                }
                if (state != FaceAction::KeepActive) ++unmarked[side];
                position[side][event.index] = active[side].size();
                active[side].push_back(event.index);
            }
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
          rightVertices_(requireVertices(verticePtrs[2])), mode_(mode),
          sessionId_(nextSessionId.fetch_add(1, std::memory_order_relaxed)) {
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
            const auto leftAddCandidates = buildCandidates(activeLeftAdds_, leftVertices_, leftAddPlan);
            markConflicts(leftAddCandidates, rightAddCandidates, leftAddPlan, rightAddPlan);
            markConflicts(leftAddCandidates, rightRemoveCandidates, leftAddPlan, rightRemovePlan);
        }

        if (hasLeftRemoves && !rightAddCandidates.empty()) {
            const auto leftRemoveCandidates = buildCandidates(activeLeftRemoves_, baseVertices_, leftRemovePlan);
            markConflicts(leftRemoveCandidates, rightAddCandidates, leftRemovePlan, rightAddPlan);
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
        for (auto& rev : revisions_) ++rev;
    }

    ComparisonSession::ComparisonSession(const ComparisonSession& other)
        : baseVertices_(other.baseVertices_), leftVertices_(other.leftVertices_), rightVertices_(other.rightVertices_),
          inactiveBaseIndices_(other.inactiveBaseIndices_), inactiveLeftIndices_(other.inactiveLeftIndices_),
          inactiveRightIndices_(other.inactiveRightIndices_), activeLeftAdds_(other.activeLeftAdds_),
          activeLeftRemoves_(other.activeLeftRemoves_), activeRightAdds_(other.activeRightAdds_),
          activeRightRemoves_(other.activeRightRemoves_), mode_(other.mode_),
          sessionId_(nextSessionId.fetch_add(1, std::memory_order_relaxed)), revisions_{}, selected_(other.selected_) {}

    ComparisonSession::ComparisonSession(ComparisonSession&& other) noexcept
        : baseVertices_(other.baseVertices_), leftVertices_(other.leftVertices_), rightVertices_(other.rightVertices_),
          inactiveBaseIndices_(std::move(other.inactiveBaseIndices_)),
          inactiveLeftIndices_(std::move(other.inactiveLeftIndices_)),
          inactiveRightIndices_(std::move(other.inactiveRightIndices_)),
          activeLeftAdds_(std::move(other.activeLeftAdds_)), activeLeftRemoves_(std::move(other.activeLeftRemoves_)),
          activeRightAdds_(std::move(other.activeRightAdds_)),
          activeRightRemoves_(std::move(other.activeRightRemoves_)), mode_(other.mode_),
          sessionId_(std::exchange(other.sessionId_, 0)), revisions_(other.revisions_), selected_(other.selected_) {}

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
            bumpRevision(FaceBucket::OurBase);
            bumpRevision(FaceBucket::OurAdds);
        } else if ((idx -= activeLeftAdds_.size()) < activeLeftRemoves_.size()) {
            activeLeftRemoves_.erase(idx);
            bumpRevision(FaceBucket::OurRemoves);
        } else if ((idx -= activeLeftRemoves_.size()) < activeRightAdds_.size()) {
            activeRightAdds_.erase(idx);
            bumpRevision(FaceBucket::TheirAdds);
        } else {
            idx -= activeRightAdds_.size();
            inactiveBaseIndices_.take(activeRightRemoves_, idx);
            activeRightRemoves_.erase(idx);
            bumpRevision(FaceBucket::CommonBase);
            bumpRevision(FaceBucket::TheirRemoves);
        }
        if (getTotalConflicts() > 0 && selected_ >= getTotalConflicts()) selected_ = getTotalConflicts() - 1;
    }

    void ComparisonSession::acceptTheirs() {
        if (getTotalConflicts() == 0) return;
        int idx = selected_;

        if (idx < activeLeftAdds_.size()) {
            activeLeftAdds_.erase(idx);
            bumpRevision(FaceBucket::OurAdds);
        } else if ((idx -= activeLeftAdds_.size()) < activeLeftRemoves_.size()) {
            inactiveBaseIndices_.take(activeLeftRemoves_, idx);
            activeLeftRemoves_.erase(idx);
            bumpRevision(FaceBucket::CommonBase);
            bumpRevision(FaceBucket::OurRemoves);
        } else if ((idx -= activeLeftRemoves_.size()) < activeRightAdds_.size()) {
            inactiveRightIndices_.take(activeRightAdds_, idx);
            activeRightAdds_.erase(idx);
            bumpRevision(FaceBucket::TheirBase);
            bumpRevision(FaceBucket::TheirAdds);
        } else {
            idx -= activeRightAdds_.size();
            activeRightRemoves_.erase(idx);
            bumpRevision(FaceBucket::TheirRemoves);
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
