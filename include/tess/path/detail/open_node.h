#pragma once

#ifndef TESS_PATH_PATH_H_INCLUDED
#error "Include <tess/path/path.h> instead of this internal detail header."
#endif

// The packed open-list node shared by the search scratch types, kept out of
// path.h for its token budget. Bare detail fragment: included by path.h from
// inside namespace tess, never directly.

namespace detail {

// Packed open-list node: the sort key concatenates the ordering's two
// lexicographic fields so one compare decides whenever (f, g) differ.
// Order-isomorphic to open_node_less over (f asc, g desc, index asc) by
// default. Seeded searches store a reversible permutation of the index as the
// tertiary key, preserving this 16-byte representation. UINT32_MAX - g is
// defined and invertible for every g, so the key mapping is injective over the
// full field range. f is retained in the high word solely for the unit
// search's two-bucket dial test.
struct PackedOpenNode {
  std::uint64_t key = 0;
  std::uint64_t index = 0;

  [[nodiscard]] static constexpr auto mix_tie(std::uint64_t value) noexcept
      -> std::uint64_t {
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
  }

  [[nodiscard]] static constexpr auto unmix_tie(std::uint64_t value) noexcept
      -> std::uint64_t {
    value ^= value >> 31U;
    value ^= value >> 62U;
    value *= 0x319642b2d24d8ec3ULL;
    value ^= value >> 27U;
    value ^= value >> 54U;
    value *= 0x96de1b173f119089ULL;
    value ^= value >> 30U;
    return value ^ (value >> 60U);
  }

  [[nodiscard]] static constexpr auto make(std::uint64_t index, std::uint32_t g,
                                           std::uint32_t f,
                                           PathTieBreak tie_break = {}) noexcept
      -> PackedOpenNode {
    return PackedOpenNode{
        (static_cast<std::uint64_t>(f) << 32u) |
            (std::numeric_limits<std::uint32_t>::max() - g),
        tie_break.seed == 0 ? index : mix_tie(index ^ tie_break.seed)};
  }

  [[nodiscard]] constexpr auto node_index(
      PathTieBreak tie_break = {}) const noexcept -> std::uint64_t {
    return tie_break.seed == 0 ? index : unmix_tie(index) ^ tie_break.seed;
  }

  [[nodiscard]] constexpr auto g() const noexcept -> std::uint32_t {
    return std::numeric_limits<std::uint32_t>::max() -
           static_cast<std::uint32_t>(key);
  }

  [[nodiscard]] constexpr auto f() const noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(key >> 32u);
  }
};

[[nodiscard]] constexpr bool packed_open_node_less(
    PackedOpenNode lhs, PackedOpenNode rhs) noexcept {
  if (lhs.key != rhs.key) {
    return lhs.key > rhs.key;
  }
  return lhs.index > rhs.index;
}

static_assert(PackedOpenNode::unmix_tie(PackedOpenNode::mix_tie(0)) == 0);
static_assert(PackedOpenNode::unmix_tie(PackedOpenNode::mix_tie(1)) == 1);
static_assert(PackedOpenNode::unmix_tie(PackedOpenNode::mix_tie(
                  std::numeric_limits<std::uint64_t>::max())) ==
              std::numeric_limits<std::uint64_t>::max());
static_assert(sizeof(PackedOpenNode) == 2 * sizeof(std::uint64_t));

}  // namespace detail
