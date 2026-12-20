#include <gtest/gtest.h>
#include <tess/core/detail/dense_map.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include "allocation_counter.h"

namespace {
using Key = std::uint64_t;
struct Collide {
  static inline std::size_t calls = 0;
  auto operator()(Key) const noexcept -> Key {
    ++calls;
    return std::numeric_limits<Key>::max();
  }
};
using Map = tess::detail::DenseMap<Key, Key, Collide>;

TEST(TessDenseMap, ReserveCoversBothFillsDespiteCollisions) {
  Map map;
  constexpr Key limit = 513;
  map.reserve(limit);
  Collide::calls = 0;
  bool ok = true;
  std::size_t allocations = 0;
  {
    tess_test::ScopedAllocationCounter counter;
    for (Key pass = 0; pass < 2; ++pass) {
      map.clear();
      for (Key i = 0; i < limit; ++i) {
        const auto key = (i << 32) + pass;
        ok &= map.try_emplace(key, i).second;
      }
    }
    allocations = counter.count();
  }
  EXPECT_TRUE(ok);
  EXPECT_EQ(allocations, 0u);
  EXPECT_EQ(Collide::calls, 2 * limit);
  EXPECT_EQ(map.find(0), nullptr);
  Key i = 0;
  for (const auto& [key, value] : map) {
    EXPECT_EQ(key, (i << 32) + 1);
    EXPECT_EQ(value, i++);
  }
  EXPECT_EQ(i, limit);
}

TEST(TessDenseMap, MatchesSwapLastOracleThroughGrowthAndErase) {
  Map map;
  std::vector<std::pair<Key, Key>> oracle;
  for (Key i = 0; i < 3000; ++i) {
    const Key key = tess::detail::mix64(i) % 97;
    const auto it = std::find_if(oracle.begin(), oracle.end(),
                                 [key](auto e) { return e.first == key; });
    const bool missing = it == oracle.end();
    const auto* value = std::as_const(map).find(key);
    ASSERT_EQ(value == nullptr, missing);
    if (!missing) {
      ASSERT_EQ(*value, it->second);
    }
    if (i % 3 == 0) {
      EXPECT_EQ(map.erase(key), !missing);
      if (!missing) {
        *it = oracle.back();
        oracle.pop_back();
      }
    } else {
      const bool assign = i % 3 == 1;
      const auto result =
          assign ? map.insert_or_assign(key, i) : map.try_emplace(key, i);
      EXPECT_EQ(result.second, missing);
      if (missing)
        oracle.emplace_back(key, i);
      else if (assign)
        it->second = i;
      EXPECT_EQ(*result.first, missing ? i : it->second);
    }
    ASSERT_TRUE(
        std::equal(map.begin(), map.end(), oracle.begin(), oracle.end()));
  }
}

TEST(TessDenseMap, IterationIndependentOfBucketLayout) {
  tess::detail::DenseSet<Key> set;
  for (Key i = 1; i <= 257; ++i) {
    EXPECT_TRUE(set.try_emplace(i << 32).second);
    EXPECT_FALSE(set.try_emplace(i << 32).second);
  }
  set.reserve(2000);
  Key next = 1;
  for (const auto& entry : set) EXPECT_EQ(entry.first, next++ << 32);
  for (Key i = 1; i <= 257; ++i) ASSERT_NE(set.find(i << 32), nullptr);
}

TEST(TessDenseMap, GenerationWrapDoesNotReviveOldSlots) {
  Map map;
  map.reserve(1);
  map.try_emplace(1, 2);
  // The next live generation after wrap aliases the first one.
  for (unsigned i = 0; i < 65535; ++i) map.clear();
  EXPECT_TRUE(map.try_emplace(1, 3).second);
  ASSERT_NE(map.find(1), nullptr);
  EXPECT_EQ(*map.find(1), 3u);
}

TEST(TessDenseMap, BackShiftPreservesMixedProbeChains) {
  tess::detail::DenseSet<Key> set;
  for (Key i = 0; i < 1024; ++i) set.try_emplace(i);
  for (Key i = 0; i < 1024; i += 3) ASSERT_TRUE(set.erase(i));
  for (Key i = 0; i < 1024; ++i) EXPECT_EQ(set.find(i) != nullptr, i % 3 != 0);
}
}  // namespace
