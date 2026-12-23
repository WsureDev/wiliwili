#pragma once

#include <algorithm>
#include <cstdint>
#include <unordered_set>

namespace wiliwili::filter {

inline bool showRecommendation(bool filterAds, bool promoted, uint64_t author,
                               const std::unordered_set<uint64_t>& blockedAuthors) {
    return !(filterAds && promoted) && !blockedAuthors.count(author);
}

// Persist only one representation of a fully blocked area. Unchecking a child
// expands the parent to its known siblings. A parent also covers future children.
struct LiveAreas {
    std::unordered_set<int> parents;
    std::unordered_set<int> children;

    bool blocked(int parent, int child = 0) const {
        return (parent > 0 && parents.count(parent)) || (child > 0 && children.count(child));
    }

    // Child ID zero represents the whole area. The catalog can change during a refresh.
    template <typename Catalog>
    void set(int parent, const Catalog& siblings, int child, bool block) {
        if (parent <= 0) return;
        if (child != 0) {
            if (child < 0 || std::none_of(siblings.begin(), siblings.end(),
                    [child](const auto& area) { return area.id == child; })) return;
            if (parents.erase(parent)) {
                for (const auto& area : siblings)
                    if (area.id > 0) children.insert(area.id);
            }
            if (block) children.insert(child);
            else children.erase(child);
            if (!block || !std::all_of(siblings.begin(), siblings.end(), [this](const auto& area) {
                    return area.id <= 0 || children.count(area.id);
                })) return;
        }
        if (block) parents.insert(parent);
        else parents.erase(parent);
        for (const auto& area : siblings) children.erase(area.id);
    }
};

}  // namespace wiliwili::filter
