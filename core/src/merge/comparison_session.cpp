// morf - core/src/merge/comparison_session.cpp
#include "morf/geometry/aabb.hpp"
#include "morf/merge/comparison_session.hpp"
#include "morf/performance/timing.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace Morf {
    namespace {
        const std::vector<std::array<float, 3>>& requireVertices(const std::vector<std::array<float, 3>>* vertices) {
            if (!vertices) throw std::invalid_argument("Session requires non-null vertex arrays.");
            return *vertices;
        }
    } // namespace
    void ComparisonSession::FaceList::append(const FaceList& from, std::size_t index) {
        indices.push_back(from.indices[index]);
        if (!from.sources.empty()) sources.push_back(from.sources[index]);
    }

    void ComparisonSession::FaceList::erase(std::size_t index) {
        indices.erase(indices.begin() + index);
        if (!sources.empty()) sources.erase(sources.begin() + index);
    }

    void ComparisonSession::FaceList::clear() {
        indices.clear();
        sources.clear();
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

        FaceList remainingLeftAdds;
        FaceList remainingRightAdds;

        std::size_t i = 0, j = 0;
        while (i < activeLeftAdds_.size() && j < activeRightAdds_.size()) {
            const auto& leftFace = activeLeftAdds_[i];
            const auto& rightFace = activeRightAdds_[j];

            if (isLess(leftFace, leftVertices_, rightFace, rightVertices_)) {
                remainingLeftAdds.append(activeLeftAdds_, i);
                i++;
            } else if (isLess(rightFace, rightVertices_, leftFace, leftVertices_)) {
                remainingRightAdds.append(activeRightAdds_, j);
                j++;
            } else {
                inactiveLeftIndices_.append(activeLeftAdds_, i);
                i++;
                j++;
            }
        }
        while (i < activeLeftAdds_.size()) remainingLeftAdds.append(activeLeftAdds_, i++);
        while (j < activeRightAdds_.size()) remainingRightAdds.append(activeRightAdds_, j++);

        FaceList remainingLeftRemoves;
        FaceList remainingRightRemoves;

        i = 0, j = 0;
        while (i < activeLeftRemoves_.size() && j < activeRightRemoves_.size()) {
            const auto& leftFace = activeLeftRemoves_[i];
            const auto& rightFace = activeRightRemoves_[j];

            if (isLess(leftFace, baseVertices_, rightFace, baseVertices_)) {
                remainingLeftRemoves.append(activeLeftRemoves_, i);
                i++;
            } else if (isLess(rightFace, baseVertices_, leftFace, baseVertices_)) {
                remainingRightRemoves.append(activeRightRemoves_, j);
                j++;
            } else {
                i++;
                j++;
            }
        }
        while (i < activeLeftRemoves_.size()) remainingLeftRemoves.append(activeLeftRemoves_, i++);
        while (j < activeRightRemoves_.size()) remainingRightRemoves.append(activeRightRemoves_, j++);

        // Merge conflicts only occur between the following:
        // - left adds to right adds
        // - left adds to right removes
        // - left removes to right adds
        std::vector<bool> leftAddCollides(remainingLeftAdds.size(), false);
        std::vector<bool> rightAddCollides(remainingRightAdds.size(), false);
        std::vector<bool> leftRemoveCollides(remainingLeftRemoves.size(), false);
        std::vector<bool> rightRemoveCollides(remainingRightRemoves.size(), false);

        for (std::size_t i = 0; i < remainingLeftAdds.size(); ++i) {
            AABB lBox = getFaceBox(remainingLeftAdds[i], leftVertices_);

            for (std::size_t j = 0; j < remainingRightAdds.size(); ++j) {
                if (boxesOverlap(lBox, getFaceBox(remainingRightAdds[j], rightVertices_))) {
                    leftAddCollides[i] = true;
                    rightAddCollides[j] = true;
                }
            }

            for (std::size_t j = 0; j < remainingRightRemoves.size(); ++j) {
                if (boxesOverlap(lBox, getFaceBox(remainingRightRemoves[j], baseVertices_))) {
                    leftAddCollides[i] = true;
                    rightRemoveCollides[j] = true;
                }
            }
        }

        for (std::size_t i = 0; i < remainingLeftRemoves.size(); ++i) {
            AABB lBox = getFaceBox(remainingLeftRemoves[i], baseVertices_);

            for (std::size_t j = 0; j < remainingRightAdds.size(); ++j) {
                if (boxesOverlap(lBox, getFaceBox(remainingRightAdds[j], rightVertices_))) {
                    leftRemoveCollides[i] = true;
                    rightAddCollides[j] = true;
                }
            }
        }

        activeLeftAdds_.clear();
        activeRightAdds_.clear();
        activeLeftRemoves_.clear();
        activeRightRemoves_.clear();

        for (std::size_t i = 0; i < remainingLeftAdds.size(); ++i) {
            if (leftAddCollides[i])
                activeLeftAdds_.append(remainingLeftAdds, i);
            else
                inactiveLeftIndices_.append(remainingLeftAdds, i);
        }
        for (std::size_t i = 0; i < remainingRightAdds.size(); ++i) {
            if (rightAddCollides[i])
                activeRightAdds_.append(remainingRightAdds, i);
            else
                inactiveRightIndices_.append(remainingRightAdds, i);
        }
        for (std::size_t i = 0; i < remainingLeftRemoves.size(); ++i) {
            if (leftRemoveCollides[i]) activeLeftRemoves_.append(remainingLeftRemoves, i);
        }
        for (std::size_t i = 0; i < remainingRightRemoves.size(); ++i) {
            if (rightRemoveCollides[i]) activeRightRemoves_.append(remainingRightRemoves, i);
        }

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
            inactiveLeftIndices_.append(activeLeftAdds_, idx);
            activeLeftAdds_.erase(idx);
        } else if ((idx -= activeLeftAdds_.size()) < activeLeftRemoves_.size()) {
            activeLeftRemoves_.erase(idx);
        } else if ((idx -= activeLeftRemoves_.size()) < activeRightAdds_.size()) {
            activeRightAdds_.erase(idx);
        } else {
            idx -= activeRightAdds_.size();
            inactiveBaseIndices_.append(activeRightRemoves_, idx);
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
            inactiveBaseIndices_.append(activeLeftRemoves_, idx);
            activeLeftRemoves_.erase(idx);
        } else if ((idx -= activeLeftRemoves_.size()) < activeRightAdds_.size()) {
            inactiveRightIndices_.append(activeRightAdds_, idx);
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
