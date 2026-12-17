// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace optima {

/// A hash map in one array (linear probing), for tables that change all the time: std::unordered_map asks
/// for memory at every insertion. It has no iteration on purpose: nothing may depend on its order.
/// `empty` is a key that never occurs. Pointers are valid until the next change.
template <class Key, class Value, class Hash>
class FlatMap {
public:
    FlatMap(size_t expected, Key empty) : empty_(empty) { resize(expected); }

    Value* find(const Key& key) {
        const size_t i = slotOf(key);
        return slots_[i].first == key ? &slots_[i].second : nullptr;
    }
    const Value* find(const Key& key) const { return const_cast<FlatMap*>(this)->find(key); }

    /// The value of `key`, and whether it was inserted just now.
    std::pair<Value*, bool> insert(const Key& key, const Value& value) {
        if ((size_ + 1) * 2 > slots_.size()) {
            std::vector<std::pair<Key, Value>> old = std::move(slots_);
            resize(old.size());
            for (auto& s : old) {
                if (!(s.first == empty_)) slots_[slotOf(s.first)] = s;
            }
        }
        const size_t i = slotOf(key);
        if (slots_[i].first == key) return {&slots_[i].second, false};
        slots_[i] = {key, value};
        ++size_;
        return {&slots_[i].second, true};
    }

    void erase(const Key& key) {
        size_t hole = slotOf(key);
        if (!(slots_[hole].first == key)) return;
        --size_;
        // Close the gap: move up what would no longer be found behind it.
        for (size_t i = (hole + 1) & mask_; !(slots_[i].first == empty_); i = (i + 1) & mask_) {
            if (((i - home(slots_[i].first)) & mask_) < ((i - hole) & mask_)) continue;
            slots_[hole] = slots_[i];
            hole = i;
        }
        slots_[hole].first = empty_;
    }

private:
    Key empty_;
    std::vector<std::pair<Key, Value>> slots_;
    size_t size_ = 0, mask_ = 0;

    void resize(size_t expected) {
        size_t n = 16;
        while (n < expected * 2) n *= 2;
        slots_.assign(n, {empty_, Value{}});
        mask_ = n - 1;
    }
    size_t home(const Key& key) const { return size_t(Hash{}(key)) & mask_; }
    size_t slotOf(const Key& key) const {
        size_t i = home(key);
        while (!(slots_[i].first == key) && !(slots_[i].first == empty_)) i = (i + 1) & mask_;
        return i;
    }
};

}  // namespace optima
