#pragma once

#include <tess/core/fail_fast.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace tess::detail {

/// SplitMix64 finalizer for non-adversarial integer keys.
constexpr auto mix64(std::uint64_t x) noexcept -> std::uint64_t {
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

/// Default hash for unsigned integer keys.
struct DenseHash {
  auto operator()(std::uint64_t x) const noexcept -> std::uint64_t {
    return mix64(x);
  }
};

/// Insertion-order iteration, independent of hash width and bucket count.
/// Erase fills the gap with the last entry. Growth and erase can invalidate
/// pointers. Keys require nonthrowing equality and a stateless, nonthrowing
/// hash. Erase requires nonthrowing move assignment.
template <class K, class V, class Hash = DenseHash>
class DenseMap {
  struct Slot {
    std::uint32_t index;
    std::uint16_t fragment;
    std::uint16_t generation;
  };

 public:
  [[nodiscard]] auto size() const noexcept { return values_.size(); }
  [[nodiscard]] auto empty() const noexcept { return values_.empty(); }
  [[nodiscard]] auto begin() const noexcept { return values_.begin(); }
  [[nodiscard]] auto end() const noexcept { return values_.end(); }
  [[nodiscard]] auto max_size() const noexcept -> std::size_t {
    return std::min({values_.max_size(), std::bit_floor(slots_.max_size()) / 2,
                     std::size_t{std::numeric_limits<std::uint32_t>::max()}});
  }

  /// Reserve both arrays. No growth or rehash through n live entries.
  void reserve(std::size_t n) {
    if (n > max_size()) fail_fast("DenseMap capacity exceeded");
    values_.reserve(n);
    if (n <= slots_.size() / 2) return;
    std::vector<Slot> fresh(std::bit_ceil(n * 2));
    slots_.swap(fresh);
    for (std::size_t i = 0; i < size(); ++i) {
      const auto& key = values_[i].first;
      const auto hash = Hash{}(key);
      slots_[probe(key, hash)] = slot(i, hash);
    }
  }

  void clear() noexcept {
    values_.clear();
    if (++generation_ == 0) {
      std::fill(slots_.begin(), slots_.end(), Slot{});
      generation_ = 1;
    }
  }

  [[nodiscard]] auto find(const K& key) const noexcept -> const V* {
    if (empty()) return nullptr;
    const auto s = slots_[probe(key, Hash{}(key))];
    return live(s) ? &values_[s.index].second : nullptr;
  }
  [[nodiscard]] auto find(const K& key) noexcept -> V* {
    return const_cast<V*>(std::as_const(*this).find(key));
  }

  auto try_emplace(K key, V value = {}) -> std::pair<V*, bool> {
    return insert(std::move(key), std::move(value), false);
  }

  auto insert_or_assign(K key, V value) -> std::pair<V*, bool> {
    return insert(std::move(key), std::move(value), true);
  }

  auto erase(const K& key) noexcept -> bool {
    if (empty()) return false;
    auto hole = probe(key, Hash{}(key));
    if (!live(slots_[hole])) return false;
    const auto index = slots_[hole].index;
    const auto mask = slots_.size() - 1;
    for (auto i = (hole + 1) & mask; live(slots_[i]); i = (i + 1) & mask) {
      const auto& other = values_[slots_[i].index].first;
      const auto home = static_cast<std::size_t>(Hash{}(other)) & mask;
      // Move only when the original probe path crossed the hole.
      if (((hole - home) & mask) < ((i - home) & mask)) {
        slots_[hole] = slots_[i];
        hole = i;
      }
    }
    slots_[hole] = {};
    if (index != size() - 1) {
      const auto& last = values_.back().first;
      slots_[probe(last, Hash{}(last))].index = index;
      values_[index] = std::move(values_.back());
    }
    values_.pop_back();
    return true;
  }

 private:
  auto insert(K&& key, V&& value, bool assign) -> std::pair<V*, bool> {
    const auto hash = Hash{}(key);
    auto pos = slots_.empty() ? 0 : probe(key, hash);
    if (!slots_.empty() && live(slots_[pos])) {
      auto& current = values_[slots_[pos].index].second;
      if (assign) current = std::move(value);
      return {&current, false};
    }
    if (size() == slots_.size() / 2) {
      if (size() == max_size()) fail_fast("DenseMap capacity exceeded");
      reserve(std::min(max_size(), std::max<std::size_t>(4, slots_.size())));
      pos = probe(key, hash);
    }
    values_.emplace_back(std::move(key), std::move(value));
    slots_[pos] = slot(size() - 1, hash);
    return {&values_.back().second, true};
  }

  auto live(Slot s) const noexcept -> bool {
    return s.generation == generation_;
  }
  auto slot(std::size_t i, std::uint64_t hash) const noexcept -> Slot {
    return {static_cast<std::uint32_t>(i),
            static_cast<std::uint16_t>(hash >> 48), generation_};
  }
  auto probe(const K& key, std::uint64_t hash) const noexcept -> std::size_t {
    const auto mask = slots_.size() - 1;
    auto i = static_cast<std::size_t>(hash) & mask;
    for (;;) {
      const auto s = slots_[i];
      if (!live(s) ||
          (s.fragment == hash >> 48 && values_[s.index].first == key))
        return i;
      i = (i + 1) & mask;
    }
  }

  std::vector<std::pair<K, V>> values_;
  std::vector<Slot> slots_;
  std::uint16_t generation_ = 1;
};

/// Presence only. The second component has no meaning.
template <class K, class Hash = DenseHash>
using DenseSet = DenseMap<K, bool, Hash>;
}  // namespace tess::detail
