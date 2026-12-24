// Restore source order and OBJ declarations only after geometry conflicts have been resolved.
#include "morf/formats/obj/obj_io.hpp"
#include "morf/merge/comparison_session.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <iterator>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Morf {
    namespace {
        using Kind = MeshAnnotation::Kind;
        using Point = std::array<float, 3>;
        using Corners = std::vector<Point>;
        using FaceIndices = std::vector<std::size_t>;
        constexpr std::size_t missing = std::string_view::npos;

        struct CornerHash {
                std::size_t operator()(const Corners& corners) const {
                    std::size_t seed = corners.size();
                    for (const auto& point : corners)
                        for (float coord : point)
                            seed ^= std::hash<float>{}(coord) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
                    return seed;
                }
        };

        struct Match {
                std::size_t base = missing, ours = missing, theirs = missing;
        };

        // The session contains rotated, sorted polygons. When source ordinals are
        // available, anchor each accepted face directly to its source slot before
        // pairing cross-side matches. Otherwise fall back to cyclic coordinate matching.
        std::vector<Match> matchFaces(const ComparisonSession& session, const PolygonMesh& base,
                                      const PolygonMesh& ours, const PolygonMesh& theirs,
                                      const std::array<const DeltaSources*, 2>& sources) {
            const auto& common = session.getCommonBaseFaces();
            const auto& ourAdds = session.getOurBaseFaces();
            const auto& theirAdds = session.getTheirBaseFaces();
            const bool tracked = !common.sources.empty() || !ourAdds.sources.empty() || !theirAdds.sources.empty();
            const std::size_t totalCount = common.indices.size() + ourAdds.indices.size() + theirAdds.indices.size();
            const bool exactCommon = sources[0] != nullptr;
            if (exactCommon && !tracked && totalCount > 0)
                throw std::invalid_argument("Source correspondences require tracked session faces.");

            Corners key;
            auto identify = [&](const PolygonMesh& mesh, const FaceIndices& face) -> const Corners& {
                key.clear();
                for (auto index : face) key.push_back(mesh.getVertices().at(index));
                std::rotate(key.begin(), std::min_element(key.begin(), key.end()), key.end());
                return key;
            };

            if (tracked) {
                if (common.sources.size() != common.indices.size() ||
                    ourAdds.sources.size() != ourAdds.indices.size() ||
                    theirAdds.sources.size() != theirAdds.indices.size())
                    throw std::invalid_argument("Geometry and source face counts differ.");

                struct SlotGroup {
                        std::vector<std::size_t> slots;
                        std::size_t used = 0;
                };
                std::vector<Match> slots;
                slots.reserve(totalCount);
                std::vector<bool> usedBase(base.getFaces().size(), false);
                std::vector<bool> usedOurs(ours.getFaces().size(), false);
                std::vector<bool> usedTheirs(theirs.getFaces().size(), false);
                std::unordered_map<Corners, SlotGroup, CornerHash> commonByKey;
                std::unordered_map<Corners, SlotGroup, CornerHash> oursByKey;
                commonByKey.reserve(common.sources.size());
                oursByKey.reserve(ourAdds.sources.size());

                auto anchor = [&](const ComparisonSession::Faces& bucket, const PolygonMesh& mesh,
                                  std::vector<bool>& used, std::size_t Match::* field,
                                  std::unordered_map<Corners, SlotGroup, CornerHash>* lookup) {
                    for (std::size_t source : bucket.sources) {
                        if (source >= mesh.getFaces().size())
                            throw std::out_of_range("Accepted OBJ face source index out of range.");
                        if (used[source]) throw std::logic_error("Duplicate source for an accepted OBJ face.");
                        used[source] = true;
                        Match match;
                        match.*field = source;
                        if (lookup) (*lookup)[identify(mesh, mesh.getFaces()[source])].slots.push_back(slots.size());
                        slots.push_back(match);
                    }
                };
                anchor(common, base, usedBase, &Match::base, &commonByKey);
                anchor(ourAdds, ours, usedOurs, &Match::ours, &oursByKey);
                anchor(theirAdds, theirs, usedTheirs, &Match::theirs, nullptr);

                // Sort slots within each key by anchored ordinal so coincident
                // cross-side matches pair in authored order even after conflict decisions.
                auto sortSlots = [&](std::unordered_map<Corners, SlotGroup, CornerHash>& table,
                                     std::size_t Match::* field) {
                    for (auto& [_, group] : table) {
                        if (group.slots.size() > 1) {
                            std::sort(group.slots.begin(), group.slots.end(),
                                      [&](std::size_t a, std::size_t b) { return slots[a].*field < slots[b].*field; });
                        }
                    }
                };
                sortSlots(commonByKey, &Match::base);
                sortSlots(oursByKey, &Match::ours);

                auto attachUnclaimed = [&](const PolygonMesh& mesh, const std::vector<bool>& used,
                                           std::size_t Match::* field,
                                           std::unordered_map<Corners, SlotGroup, CornerHash>& primary,
                                           std::unordered_map<Corners, SlotGroup, CornerHash>* secondary) {
                    for (auto& [_, group] : primary) group.used = 0;
                    if (secondary)
                        for (auto& [_, group] : *secondary) group.used = 0;
                    for (std::size_t i = 0; i < mesh.getFaces().size(); ++i) {
                        if (used[i]) continue;
                        const auto& faceKey = identify(mesh, mesh.getFaces()[i]);
                        if (auto it = primary.find(faceKey);
                            it != primary.end() && it->second.used < it->second.slots.size()) {
                            slots[it->second.slots[it->second.used++]].*field = i;
                            continue;
                        }
                        if (secondary) {
                            if (auto it = secondary->find(faceKey);
                                it != secondary->end() && it->second.used < it->second.slots.size()) {
                                slots[it->second.slots[it->second.used++]].*field = i;
                            }
                        }
                    }
                };
                if (exactCommon) {
                    auto buildCommonMap = [&](const DeltaSources& side, const PolygonMesh& target,
                                              std::vector<bool>& reserved) {
                        if (side.commonBase.size() != side.commonTarget.size())
                            throw std::invalid_argument("Common source correspondence counts differ.");
                        std::unordered_map<std::size_t, std::size_t> map;
                        map.reserve(side.commonBase.size());
                        for (std::size_t k = 0; k < side.commonBase.size(); ++k) {
                            const std::size_t from = side.commonBase[k];
                            const std::size_t to = side.commonTarget[k];
                            if (from >= base.getFaces().size() || to >= target.getFaces().size())
                                throw std::out_of_range("Common OBJ face source index out of range.");
                            if (reserved[to] || !map.emplace(from, to).second)
                                throw std::logic_error("Duplicate common source correspondence for an OBJ face.");
                            reserved[to] = true;
                        }
                        return map;
                    };
                    std::vector<bool> reservedOurs(ours.getFaces().size(), false);
                    std::vector<bool> reservedTheirs(theirs.getFaces().size(), false);
                    const auto oursCommon = buildCommonMap(*sources[0], ours, reservedOurs);
                    const auto theirsCommon = buildCommonMap(*sources[1], theirs, reservedTheirs);

                    auto applyCommon = [&](std::size_t Match::* field,
                                           const std::unordered_map<std::size_t, std::size_t>& map,
                                           std::vector<bool>& used) {
                        for (auto& match : slots) {
                            if (match.base == missing) continue;
                            if (auto it = map.find(match.base); it != map.end()) {
                                if (used[it->second])
                                    throw std::logic_error("Duplicate source for an accepted OBJ face.");
                                match.*field = it->second;
                                used[it->second] = true;
                            }
                        }
                    };
                    applyCommon(&Match::ours, oursCommon, usedOurs);
                    applyCommon(&Match::theirs, theirsCommon, usedTheirs);

                    // Only unmatched additions remain to pair cross-side; common faces
                    // are already anchored via exact commonBase/commonTarget ordinals.
                    for (std::size_t i = 0; i < theirs.getFaces().size(); ++i) {
                        if (usedTheirs[i] || reservedTheirs[i]) continue;
                        const auto& faceKey = identify(theirs, theirs.getFaces()[i]);
                        if (auto it = oursByKey.find(faceKey);
                            it != oursByKey.end() && it->second.used < it->second.slots.size()) {
                            slots[it->second.slots[it->second.used++]].theirs = i;
                        }
                    }
                } else {
                    attachUnclaimed(ours, usedOurs, &Match::ours, commonByKey, nullptr);
                    attachUnclaimed(theirs, usedTheirs, &Match::theirs, commonByKey, &oursByKey);
                }

                std::vector<Match> result;
                result.reserve(totalCount);
                for (const auto& match : slots) {
                    if (match.ours != missing)
                        result.push_back(match);
                    else if (match.theirs == missing)
                        throw std::logic_error("Missing source for an accepted OBJ face.");
                }
                const auto localEnd = result.size();
                for (const auto& match : slots)
                    if (match.ours == missing) result.push_back(match);
                std::sort(result.begin(), result.begin() + localEnd,
                          [](const Match& a, const Match& b) { return a.ours < b.ours; });
                std::sort(result.begin() + localEnd, result.end(),
                          [](const Match& a, const Match& b) { return a.theirs < b.theirs; });
                return result;
            }

            struct Range {
                    std::size_t first = 0, count = 0, used = 0;
            };
            std::unordered_map<Corners, Range, CornerHash> accepted;
            accepted.reserve(totalCount);
            for (const auto& f : common.indices) ++accepted[identify(base, f)].count;
            for (const auto& f : ourAdds.indices) ++accepted[identify(ours, f)].count;
            for (const auto& f : theirAdds.indices) ++accepted[identify(theirs, f)].count;

            std::size_t total = 0;
            for (auto& entry : accepted) {
                entry.second.first = total;
                total += entry.second.count;
            }
            std::vector<Match> slots(total);
            std::vector<Match*> order;
            order.reserve(total);
            auto attach = [&](const PolygonMesh& mesh, std::size_t Match::* field) {
                for (auto& entry : accepted) entry.second.used = 0;
                for (std::size_t i = 0; i < mesh.getFaces().size(); ++i) {
                    auto it = accepted.find(identify(mesh, mesh.getFaces()[i]));
                    if (it == accepted.end()) continue;
                    auto& range = it->second;
                    if (range.used == range.count) continue;
                    auto& match = slots[range.first + range.used++];
                    match.*field = i;
                    if (field == &Match::ours || (field == &Match::theirs && match.ours == missing))
                        order.push_back(&match);
                }
            };
            attach(base, &Match::base);
            attach(ours, &Match::ours);
            attach(theirs, &Match::theirs);
            if (order.size() != total) throw std::logic_error("Missing source for an accepted OBJ face.");
            std::vector<Match> result;
            result.reserve(total);
            for (const auto* match : order) result.push_back(*match);
            return result;
        }

        // Local faces keep their source order. Place incoming runs just before
        // their next shared face, including when an entire object was replaced.
        void insertIncoming(std::vector<Match>& matches, std::size_t theirCount) {
            const auto localEnd =
                std::find_if(matches.begin(), matches.end(), [](const auto& m) { return m.ours == missing; });
            if (localEnd == matches.end()) return;
            const auto localCount = static_cast<std::size_t>(localEnd - matches.begin());
            std::vector<std::size_t> next(theirCount, localCount);
            for (std::size_t i = 0; i < localCount; ++i)
                if (matches[i].theirs != missing) next[matches[i].theirs] = i;
            for (std::size_t i = next.size(); i > 1; --i)
                if (next[i - 2] == localCount) next[i - 2] = next[i - 1];

            std::map<std::size_t, std::vector<Match>> additions;
            for (auto it = localEnd; it != matches.end(); ++it) additions[next[it->theirs]].push_back(*it);
            std::vector<Match> ordered;
            ordered.reserve(matches.size());
            auto start = matches.begin();
            for (const auto& [end, incoming] : additions) {
                ordered.insert(ordered.end(), start, matches.begin() + end);
                ordered.insert(ordered.end(), incoming.begin(), incoming.end());
                start = matches.begin() + end;
            }
            ordered.insert(ordered.end(), start, localEnd);
            matches = std::move(ordered);
        }

        struct Section {
                std::string_view object, groups;
                std::size_t objectStart = 0, groupStart = 0;
        };

        // A replacement has no match in the other input. Infer the other side's
        // declarations only when shared faces from this source run agree.
        struct Correspondence {
                struct Names {
                        std::string_view base, other;
                        bool ambiguous = false;
                };
                std::map<std::size_t, Names> objects, groups;

                void observe(Section source, Section base, Section other) {
                    auto record = [](auto& names, std::size_t start, std::string_view from, std::string_view to) {
                        auto& entry = names.try_emplace(start, Names{from, to}).first->second;
                        if (entry.base != from || entry.other != to) entry.ambiguous = true;
                    };
                    record(objects, source.objectStart, base.object, other.object);
                    record(groups, source.groupStart, base.groups, other.groups);
                }

                void infer(Section source, Section& base, Section& other) const {
                    other = source;
                    auto apply = [](const auto& names, std::size_t start, std::string_view& from,
                                    std::string_view& to) {
                        auto it = names.find(start);
                        if (it == names.end() || it->second.ambiguous) return;
                        from = it->second.base;
                        to = it->second.other;
                    };
                    apply(objects, source.objectStart, base.object, other.object);
                    apply(groups, source.groupStart, base.groups, other.groups);
                }
        };
        struct Layout {
                std::map<std::size_t, Section> sections;
                std::vector<const MeshAnnotation*> comments;
                std::size_t leadingObject = missing;

                std::size_t faceCount;
                explicit Layout(const PolygonMesh& mesh) : faceCount(mesh.getFaces().size()) {
                    Section current;
                    sections.emplace(0, current);
                    for (const auto& record : mesh.getAnnotations()) {
                        if (record.kind == Kind::Comment) {
                            comments.push_back(&record);
                            continue;
                        }
                        if (record.kind == Kind::Object) {
                            if (record.vertexCount == 0 && record.faceCount == 0) leadingObject = comments.size();
                            current.object = record.text;
                            current.objectStart = record.faceCount;
                        } else {
                            current.groups = record.text;
                            current.groupStart = record.faceCount;
                        }
                        sections[record.faceCount] = current;
                    }
                }
                Section at(std::size_t face) const {
                    if (face == missing) return {};
                    return std::prev(sections.upper_bound(face))->second;
                }
        };

        struct SectionRun {
                std::size_t start = 0, end = 0;
                std::string_view name;
        };

        std::vector<SectionRun> collectRuns(const Layout& layout, std::size_t Section::* startField,
                                            std::string_view Section::* nameField) {
            std::vector<SectionRun> runs;
            for (auto it = layout.sections.begin(); it != layout.sections.end(); ++it) {
                if (it->first >= layout.faceCount) break;
                const auto next = std::next(it);
                const std::size_t end =
                    next == layout.sections.end() ? layout.faceCount : std::min(next->first, layout.faceCount);
                if (it->first == end) continue;
                const std::size_t start = it->second.*startField;
                if (runs.empty() || runs.back().start != start)
                    runs.push_back({start, end, it->second.*nameField});
                else
                    runs.back().end = end;
            }
            return runs;
        }

        // When a whole section's geometry is replaced, no face is shared by all three
        // inputs. Recover an unchanged declaration rename only when base->renamer face
        // pairs and the replacement section identity are provably unambiguous.
        void inferField(std::map<std::size_t, Correspondence::Names>& target, const Layout& baseLayout,
                        const Layout& replacerLayout, const Layout& renamerLayout,
                        const std::vector<std::size_t>& baseToRenamer, std::size_t Section::* startField,
                        std::string_view Section::* nameField) {
            const auto baseRuns = collectRuns(baseLayout, startField, nameField);
            const auto replacerRuns = collectRuns(replacerLayout, startField, nameField);
            if (baseRuns.empty() || replacerRuns.empty()) return;

            // Do not guess across deleted or reordered base sections.
            std::size_t bi = 0;
            for (const auto& run : replacerRuns)
                if (bi < baseRuns.size() && run.name == baseRuns[bi].name) ++bi;
            if (bi != baseRuns.size()) return;

            std::unordered_map<std::string_view, std::size_t> baseCounts, replacerCounts, replacerStartByName;
            for (const auto& run : baseRuns) ++baseCounts[run.name];
            for (const auto& run : replacerRuns) {
                ++replacerCounts[run.name];
                replacerStartByName[run.name] = run.start;
            }

            const auto renamerRuns = collectRuns(renamerLayout, startField, nameField);
            std::unordered_map<std::size_t, std::size_t> renamerSizeByStart;
            for (const auto& run : renamerRuns) renamerSizeByStart[run.start] = run.end - run.start;

            for (const auto& baseRun : baseRuns) {
                if (baseCounts[baseRun.name] != 1 || replacerCounts[baseRun.name] != 1) continue;
                const std::size_t replacerStart = replacerStartByName[baseRun.name];
                if (target.find(replacerStart) != target.end()) continue;

                std::size_t renamerStart = missing;
                std::string_view renamerName;
                bool valid = true;
                for (std::size_t face = baseRun.start; face < baseRun.end; ++face) {
                    const std::size_t mapped = baseToRenamer[face];
                    if (mapped == missing) {
                        valid = false;
                        break;
                    }
                    const auto mappedSection = renamerLayout.at(mapped);
                    const std::size_t mappedStart = mappedSection.*startField;
                    const std::string_view mappedName = mappedSection.*nameField;
                    if (renamerStart == missing) {
                        renamerStart = mappedStart;
                        renamerName = mappedName;
                    } else if (renamerStart != mappedStart || renamerName != mappedName) {
                        valid = false;
                        break;
                    }
                }
                if (!valid || renamerStart == missing) continue;
                if (renamerSizeByStart[renamerStart] != baseRun.end - baseRun.start) continue;
                target.emplace(replacerStart, Correspondence::Names{baseRun.name, renamerName});
            }
        }

        void inferWholeSections(Correspondence& correspondence, const PolygonMesh& base, const PolygonMesh& renamer,
                                const Layout& baseLayout, const Layout& replacerLayout, const Layout& renamerLayout,
                                const DeltaSources* renamerSources) {
            if (baseLayout.faceCount == 0 || replacerLayout.faceCount == 0 || renamerLayout.faceCount == 0) return;

            std::vector<std::size_t> baseToRenamer(baseLayout.faceCount, missing);
            if (renamerSources) {
                for (std::size_t k = 0; k < renamerSources->commonBase.size(); ++k)
                    baseToRenamer[renamerSources->commonBase[k]] = renamerSources->commonTarget[k];
            } else if (base.getVertices() == renamer.getVertices() && base.getFaces() == renamer.getFaces()) {
                for (std::size_t i = 0; i < baseLayout.faceCount; ++i) baseToRenamer[i] = i;
            } else {
                return;
            }

            inferField(correspondence.objects, baseLayout, replacerLayout, renamerLayout, baseToRenamer,
                       &Section::objectStart, &Section::object);
            inferField(correspondence.groups, baseLayout, replacerLayout, renamerLayout, baseToRenamer,
                       &Section::groupStart, &Section::groups);
        }

        std::string combineGroups(std::string_view ours, std::string_view theirs) {
            std::string result, name;
            std::unordered_set<std::string> seen;
            for (auto names : {ours, theirs}) {
                std::istringstream input{std::string(names)};
                while (input >> name) {
                    if (!seen.insert(name).second) continue;
                    if (!result.empty()) result += ' ';
                    result += name;
                }
            }
            return result;
        }

        // Apply single-sided edits. When both branches rename one object, a second
        // active 'o' would replace the first, so keep the alternate as a comment.
        struct Declarations {
                std::string object, groups, alternate;
                std::array<std::string_view, 6> previous{};
                void emit(PolygonMesh& output, Section base, Section ours, Section theirs) {
                    // Only resolve names and split group lists at section changes.
                    const std::array current{base.object, base.groups,   ours.object,
                                             ours.groups, theirs.object, theirs.groups};
                    if (previous == current) return;
                    previous = current;
                    auto name = ours.object == base.object ? theirs.object : ours.object;
                    bool conflict =
                        ours.object != base.object && theirs.object != base.object && ours.object != theirs.object;
                    auto other = conflict ? theirs.object : std::string_view{};
                    if (object != name) {
                        object = name;
                        output.annotate(Kind::Object, object);
                        alternate.clear();
                    }
                    if (other != alternate) {
                        alternate = other;
                        if (!alternate.empty())
                            output.annotate(Kind::Comment, "# morf: alternate object (theirs): " + alternate);
                    }
                    auto membership = ours.groups == base.groups ? theirs.groups : ours.groups;
                    std::string combined;
                    if (ours.groups != base.groups && theirs.groups != base.groups && ours.groups != theirs.groups) {
                        combined = combineGroups(ours.groups, theirs.groups);
                        membership = combined;
                    }
                    if (groups != membership) {
                        groups = membership;
                        output.annotate(Kind::Groups, groups);
                    }
                }
        };

        // Keep comments near their original vertices or the next surviving face.
        // A repeated comment in one document may describe multiple different sections.
        struct Comments {
                std::vector<std::string_view> header;
                std::multimap<std::size_t, std::string_view> vertex, face;

                Comments(const Layout& base, const Layout& ours, const Layout& theirs,
                         const std::vector<Match>& matches, std::size_t vertexCount) {
                    auto same = [](const auto& a, const auto& b) {
                        return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                                          [](auto l, auto r) { return l->text == r->text; });
                    };
                    const bool shared = same(ours.comments, theirs.comments);
                    const bool takeTheirs = !shared && same(base.comments, ours.comments);
                    auto positions = [&](const Layout& source, std::size_t Match::* field) {
                        std::vector<std::size_t> result;
                        if (!source.comments.empty() && source.comments.back()->faceCount > 0) {
                            result.resize(source.faceCount + 1, missing);
                            result.back() = matches.size();
                            for (std::size_t i = 0; i < matches.size(); ++i) {
                                auto index = matches[i].*field;
                                if (index != missing) result[index] = i;
                            }
                        }
                        return result;
                    };
                    auto local = positions(ours, &Match::ours);
                    auto incoming = positions(theirs, &Match::theirs);
                    std::unordered_map<std::string_view, std::size_t> copies;
                    auto add = [&](const Layout& source, const FaceIndices& indices, bool supplement) {
                        std::size_t next = 0;
                        for (std::size_t i = 0; i < source.comments.size(); ++i) {
                            const auto& record = *source.comments[i];
                            if (supplement && copies[record.text] > 0) {
                                --copies[record.text];
                                continue;
                            }
                            if (!supplement) ++copies[record.text];
                            if (record.faceCount == 0) {
                                if (record.vertexCount == 0 && i < source.leadingObject)
                                    header.push_back(record.text);
                                else
                                    vertex.emplace(std::min(record.vertexCount, vertexCount), record.text);
                                continue;
                            }
                            auto anchor = indices[record.faceCount];
                            // A whole object may have been replaced. Prefer the other
                            // copy of a shared comment to skipping the entire section.
                            if (anchor == missing && shared && theirs.comments[i]->faceCount > 0)
                                anchor = incoming[theirs.comments[i]->faceCount];
                            if (anchor == missing) {
                                next = std::max(next, record.faceCount);
                                while (next < source.faceCount && indices[next] == missing) ++next;
                                anchor = indices[next];
                            }
                            face.emplace(anchor, record.text);
                        }
                    };
                    if (!takeTheirs) add(ours, local, false);
                    if (takeTheirs || (!shared && !same(base.comments, theirs.comments)))
                        add(theirs, incoming, !takeTheirs);
                }

                static void emit(PolygonMesh& output, const std::multimap<std::size_t, std::string_view>& records,
                                 std::size_t index) {
                    auto range = records.equal_range(index);
                    for (auto it = range.first; it != range.second; ++it)
                        output.annotate(Kind::Comment, std::string(it->second));
                }
        };
    } // namespace

    PolygonMesh ObjIO::merge(const ComparisonSession& session, const PolygonMesh& base, const PolygonMesh& ours,
                             const PolygonMesh& theirs, const std::array<const DeltaSources*, 2>& sources) {
        if (session.getMode() != "merge" || !session.isResolved())
            throw std::logic_error("Cannot save an unresolved OBJ merge.");
        if (static_cast<bool>(sources[0]) != static_cast<bool>(sources[1]))
            throw std::invalid_argument("Both merge sides must provide source correspondences together.");
        // A trivial three-way merge can retain the exact declaration sequence,
        // including empty objects and sections without any accepted faces.
        auto identical = [](const PolygonMesh& a, const PolygonMesh& b) {
            return a.getVertices() == b.getVertices() && a.getFaces() == b.getFaces() &&
                   a.getAnnotations() == b.getAnnotations();
        };
        if (identical(ours, theirs) || identical(base, theirs)) return ours;
        if (identical(base, ours) && ours.getVertices() == theirs.getVertices() && ours.getFaces() == theirs.getFaces())
            return theirs;

        const Layout original(base), left(ours), right(theirs);
        auto matches = matchFaces(session, base, ours, theirs, sources);

        const bool hasIncoming = !matches.empty() && matches.back().ours == missing;
        insertIncoming(matches, theirs.getFaces().size());

        Correspondence fromLeft, fromRight;
        const bool hasLocal =
            std::any_of(matches.begin(), matches.end(), [](const auto& m) { return m.theirs == missing; });
        if (hasIncoming || hasLocal) {
            for (const auto& match : matches) {
                if (match.base == missing || match.ours == missing || match.theirs == missing) continue;
                const auto before = original.at(match.base), a = left.at(match.ours), b = right.at(match.theirs);
                if (hasLocal) fromLeft.observe(a, before, b);
                if (hasIncoming) fromRight.observe(b, before, a);
            }
            if (hasLocal) inferWholeSections(fromLeft, base, theirs, original, left, right, sources[1]);
            if (hasIncoming) inferWholeSections(fromRight, base, ours, original, right, left, sources[0]);
        }

        // Retain local vertex order. Share existing positions with incoming faces.
        FaceIndices local(ours.getVertices().size(), missing), incoming(theirs.getVertices().size(), missing);
        for (const auto& match : matches) {
            if (match.ours != missing)
                for (auto i : ours.getFaces()[match.ours]) local[i] = 0;
            else
                for (auto i : theirs.getFaces()[match.theirs]) incoming[i] = 0;
        }
        std::vector<Point> vertices;
        std::map<Point, std::size_t> known;
        auto collect = [&](const PolygonMesh& mesh, FaceIndices& remap, bool share) {
            for (std::size_t i = 0; i < remap.size(); ++i) {
                if (remap[i] == missing) continue;
                const auto& point = mesh.getVertices()[i];
                if (hasIncoming) {
                    auto inserted = known.try_emplace(point, vertices.size());
                    if (share && !inserted.second) {
                        remap[i] = inserted.first->second;
                        continue;
                    }
                }
                remap[i] = vertices.size();
                vertices.push_back(point);
            }
        };
        collect(ours, local, false);
        collect(theirs, incoming, true);

        PolygonMesh output;
        Comments comments(original, left, right, matches, vertices.size());
        for (auto comment : comments.header) output.annotate(Kind::Comment, std::string(comment));
        Declarations declarations;
        auto declare = [&](const Match& match, bool objectOnly) {
            auto baseSection = original.at(match.base);
            auto a = left.at(match.ours), b = right.at(match.theirs);
            if (match.ours == missing) fromRight.infer(b, baseSection, a);
            if (match.theirs == missing) fromLeft.infer(a, baseSection, b);
            if (objectOnly) baseSection.groups = a.groups = b.groups = {};
            declarations.emit(output, baseSection, a, b);
        };
        if (!matches.empty()) {
            const auto& first = matches.front();
            if ((first.ours == 0 && left.leadingObject != missing) ||
                (first.theirs == 0 && right.leadingObject != missing))
                declare(first, true);
        }
        for (const auto& point : vertices) {
            Comments::emit(output, comments.vertex, output.getVertices().size());
            output.addVertex(point);
        }
        Comments::emit(output, comments.vertex, vertices.size());
        for (const auto& match : matches) {
            Comments::emit(output, comments.face, output.getFaces().size());
            const bool useOurs = match.ours != missing;
            declare(match, false);
            auto face = useOurs ? ours.getFaces()[match.ours] : theirs.getFaces()[match.theirs];
            for (auto& index : face) index = useOurs ? local[index] : incoming[index];
            output.addFace(std::move(face));
        }
        Comments::emit(output, comments.face, matches.size());
        return output;
    }
} // namespace Morf
