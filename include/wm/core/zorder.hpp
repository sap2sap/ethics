#pragma once

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "wm/core/types.hpp"

namespace wm {

struct ZEntry {
    ViewId id;
    bool floating = false;

    constexpr bool operator==(const ZEntry&) const = default;
};

struct ZOrder {
    std::vector<ZEntry> entries;

    std::size_t size() const { return entries.size(); }
    bool empty() const { return entries.empty(); }
};

struct DenseZ {
    ViewId id;
    int z_order = 0;

    constexpr bool operator==(const DenseZ&) const = default;
};

inline std::size_t zorder_tiled_count(const ZOrder& order) {
    std::size_t count = 0;
    while (count < order.entries.size() && !order.entries[count].floating) {
        ++count;
    }
    return count;
}

inline std::size_t zorder_find_index(const ZOrder& order, ViewId id) {
    for (std::size_t i = 0; i < order.entries.size(); ++i) {
        if (order.entries[i].id == id) {
            return i;
        }
    }
    return order.entries.size();
}

inline bool zorder_contains(const ZOrder& order, ViewId id) {
    return zorder_find_index(order, id) < order.entries.size();
}

inline bool zorder_add(ZOrder& order, ViewId id, bool floating) {
    if (!id.valid() || zorder_contains(order, id)) {
        return false;
    }
    const std::size_t index = floating ? order.entries.size() : zorder_tiled_count(order);
    order.entries.insert(order.entries.begin() + static_cast<std::ptrdiff_t>(index),
                         ZEntry{id, floating});
    return true;
}

inline bool zorder_remove(ZOrder& order, ViewId id) {
    const std::size_t index = zorder_find_index(order, id);
    if (index >= order.entries.size()) {
        return false;
    }
    order.entries.erase(order.entries.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

inline void zorder_move_entry(ZOrder& order, std::size_t from, std::size_t to) {
    if (from == to) {
        return;
    }
    const ZEntry entry = order.entries[from];
    order.entries.erase(order.entries.begin() + static_cast<std::ptrdiff_t>(from));
    order.entries.insert(order.entries.begin() + static_cast<std::ptrdiff_t>(to), entry);
}

inline bool zorder_raise(ZOrder& order, ViewId id) {
    const std::size_t index = zorder_find_index(order, id);
    if (index >= order.entries.size()) {
        return false;
    }
    const bool floating = order.entries[index].floating;
    const std::size_t target =
        floating ? order.entries.size() - 1 : zorder_tiled_count(order) - 1;
    zorder_move_entry(order, index, target);
    return true;
}

inline bool zorder_lower(ZOrder& order, ViewId id) {
    const std::size_t index = zorder_find_index(order, id);
    if (index >= order.entries.size()) {
        return false;
    }
    const bool floating = order.entries[index].floating;
    const std::size_t target = floating ? zorder_tiled_count(order) : 0;
    zorder_move_entry(order, index, target);
    return true;
}

inline bool zorder_set_floating(ZOrder& order, ViewId id, bool floating) {
    const std::size_t index = zorder_find_index(order, id);
    if (index >= order.entries.size()) {
        return false;
    }
    if (order.entries[index].floating == floating) {
        return true;
    }
    order.entries[index].floating = floating;
    std::stable_partition(order.entries.begin(), order.entries.end(),
                          [](const ZEntry& e) { return !e.floating; });
    return true;
}

inline int zorder_index(const ZOrder& order, ViewId id) {
    const std::size_t index = zorder_find_index(order, id);
    return index < order.entries.size() ? static_cast<int>(index) : -1;
}

inline ViewId zorder_topmost(const ZOrder& order) {
    if (order.entries.empty()) {
        return ViewId{};
    }
    return order.entries.back().id;
}

inline std::vector<ViewId> zorder_ids(const ZOrder& order) {
    std::vector<ViewId> ids;
    ids.reserve(order.entries.size());
    for (const ZEntry& entry : order.entries) {
        ids.push_back(entry.id);
    }
    return ids;
}

inline std::vector<DenseZ> zorder_dense(const ZOrder& order) {
    std::vector<DenseZ> result;
    result.reserve(order.entries.size());
    for (std::size_t i = 0; i < order.entries.size(); ++i) {
        result.push_back(DenseZ{order.entries[i].id, static_cast<int>(i)});
    }
    return result;
}

} // namespace wm
