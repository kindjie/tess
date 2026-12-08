#include <gtest/gtest.h>
#include <tess/tess.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <new>
#include <span>
#include <string_view>
#include <vector>

#include "allocation_counter.h"

namespace {

struct PassableTag {};
struct CostTag {};
using WeightedMovement =
    tess::movement::MovementClass<tess::movement::Field<PassableTag>,
                                  tess::movement::FieldCost<CostTag>>;
struct OtherCostTag {};
using PortalClass = WeightedMovement;
using OtherPortalClass =
    tess::movement::MovementClass<tess::movement::Field<PassableTag>,
                                  tess::movement::FieldCost<OtherCostTag>>;

using Schema = tess::FieldSchema<tess::Field<PassableTag, bool>,
                                 tess::Field<CostTag, std::uint32_t>>;
using TopDown2D = tess::Shape<tess::Extent3{8, 8, 1}, tess::Extent3{4, 4, 1}>;
using Mid2D = tess::Shape<tess::Extent3{32, 32, 1}, tess::Extent3{8, 8, 1}>;

template <typename World>
void fill_passable(World& world, bool value) {
  for (auto& page : world.chunks()) {
    auto passable = page.template field_span<PassableTag>();
    for (auto& tile : passable) {
      tile = value;
    }
  }
}

template <typename World>
void fill_cost(World& world, std::uint32_t value) {
  for (auto& page : world.chunks()) {
    auto costs = page.template field_span<CostTag>();
    for (auto& tile : costs) {
      tile = value;
    }
  }
}

template <std::size_t Size>
auto found_path_result(const std::array<tess::Coord3, Size>& path)
    -> tess::PathResult {
  return tess::PathResult{
      tess::PathStatus::Found,
      static_cast<std::uint32_t>(Size - 1),
      0,
      0,
      tess::PathView{std::span<const tess::Coord3>{path}},
  };
}

void expect_portal_stats_eq(const tess::PortalSegmentCacheStats& actual,
                            const tess::PortalSegmentCacheStats& expected) {
  EXPECT_EQ(actual.entries, expected.entries);
  EXPECT_EQ(actual.path_nodes, expected.path_nodes);
  EXPECT_EQ(actual.sweeps, expected.sweeps);
  EXPECT_EQ(actual.evictions, expected.evictions);
  EXPECT_EQ(actual.stale_rejections, expected.stale_rejections);
  EXPECT_EQ(actual.class_rebinds, expected.class_rebinds);
}

template <typename CacheView, typename World, std::size_t Size>
void expect_segment(CacheView& cache, const World& world,
                    tess::PathRequest request,
                    const std::array<tess::Coord3, Size>& expected) {
  std::vector<tess::Coord3> out;
  const auto hit = cache.lookup_append(world, request, out);
  ASSERT_TRUE(hit.found);
  EXPECT_EQ(out.size(), expected.size());
  EXPECT_TRUE(
      std::equal(out.begin(), out.end(), expected.begin(), expected.end()));
}

// Repeatedly editing the world and rebuilding the same portal route must not
// grow the segment cache without bound: stale entries are swept out and the
// entry count stays within the configured budget.
TEST(TessPathCache, PortalSegmentCacheStaysWithinBudgetAcrossWorldEdits) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalSegmentCache cache;
  cache.set_segment_budget(8);
  tess::WeightedPortalRouteProduct product;
  product.reserve_waypoints(1);
  product.reserve_path_nodes(16);
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};
  const auto waypoints = std::array{tess::Coord3{3, 0, 0}};

  auto version = std::uint32_t{0};
  for (int i = 0; i < 50; ++i) {
    const auto built =
        tess::build_weighted_portal_route_product<decltype(world),
                                                  WeightedMovement>(
            world, request, waypoints, scratch, cache, product);
    ASSERT_EQ(built.status, tess::PathStatus::Found);
    world.mark_dirty(tess::ChunkKey{0}, tess::DirtyMask{++version},
                     tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{1, 1, 1}});
  }

  // Pre-fix red evidence: 100 entries after 50 edits (2 stale duplicates per
  // rebuild, growing linearly forever).
  const auto stats = cache.stats();
  EXPECT_LE(cache.size(), 8u);
  EXPECT_EQ(stats.entries, cache.size());
  // Path storage is compacted with the sweep: two live segments cover 9
  // nodes, so bounded entries must also bound the append arena.
  EXPECT_LE(stats.path_nodes, 96u);
  EXPECT_GT(stats.sweeps, 0u);
}

// Re-storing the same request after a world change must not accumulate a
// stale duplicate entry forever: the budget-triggered sweep removes the stale
// entry instead of keeping both.
TEST(TessPathCache, PortalSegmentCacheSweepRemovesStaleDuplicate) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalSegmentCache cache;
  cache.set_segment_budget(1);
  auto class_cache = cache.for_class<PortalClass>();
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};

  const auto first =
      tess::weighted_astar_path<decltype(world), WeightedMovement>(
          world, request, scratch);
  ASSERT_EQ(first.status, tess::PathStatus::Found);
  class_cache.store(world, request, first);
  ASSERT_EQ(cache.size(), 1u);

  world.template field<CostTag>(tess::Coord3{3, 0, 0}) = 9;
  world.mark_dirty(tess::ChunkKey{0}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{3, 0, 0}, tess::Extent3{1, 1, 1}});

  const auto second =
      tess::weighted_astar_path<decltype(world), WeightedMovement>(
          world, request, scratch);
  ASSERT_EQ(second.status, tess::PathStatus::Found);
  class_cache.store(world, request, second);

  // Pre-fix red evidence: two identical (start, goal) entries, one stale.
  EXPECT_EQ(cache.size(), 1u);
  EXPECT_EQ(cache.stats().sweeps, 1u);
  EXPECT_EQ(cache.stats().evictions, 0u);

  // The surviving entry is the fresh one.
  std::vector<tess::Coord3> out;
  const auto hit = class_cache.lookup_append(world, request, out);
  ASSERT_TRUE(hit.found);
  EXPECT_EQ(hit.cost, second.cost);
}

// At budget with all-live entries, the oldest entry is evicted in insertion
// order.
TEST(TessPathCache, PortalSegmentCacheEvictsOldestLiveEntryAtBudget) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalSegmentCache cache;
  cache.set_segment_budget(2);
  auto class_cache = cache.for_class<PortalClass>();

  const auto requests = std::array{
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{3, 0, 0}},
      tess::PathRequest{tess::Coord3{0, 1, 0}, tess::Coord3{3, 1, 0}},
      tess::PathRequest{tess::Coord3{0, 2, 0}, tess::Coord3{3, 2, 0}},
  };
  for (const auto request : requests) {
    const auto result =
        tess::weighted_astar_path<decltype(world), WeightedMovement>(
            world, request, scratch);
    ASSERT_EQ(result.status, tess::PathStatus::Found);
    class_cache.store(world, request, result);
  }

  const auto stats = cache.stats();
  EXPECT_EQ(stats.entries, 2u);
  EXPECT_EQ(stats.sweeps, 1u);
  EXPECT_EQ(stats.evictions, 1u);

  std::vector<tess::Coord3> out;
  EXPECT_FALSE(class_cache.lookup_append(world, requests[0], out).found);
  EXPECT_TRUE(class_cache.lookup_append(world, requests[1], out).found);
  out.clear();
  EXPECT_TRUE(class_cache.lookup_append(world, requests[2], out).found);
}

TEST(TessPathCache, PortalSegmentCacheAppliesLowerBudgetImmediately) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalSegmentCache cache;
  cache.set_segment_budget(4);
  auto class_cache = cache.for_class<PortalClass>();
  const auto requests = std::array{
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{3, 0, 0}},
      tess::PathRequest{tess::Coord3{0, 1, 0}, tess::Coord3{3, 1, 0}},
      tess::PathRequest{tess::Coord3{0, 2, 0}, tess::Coord3{3, 2, 0}},
  };
  for (const auto request : requests) {
    const auto result =
        tess::weighted_astar_path<decltype(world), WeightedMovement>(
            world, request, scratch);
    ASSERT_EQ(result.status, tess::PathStatus::Found);
    class_cache.store(world, request, result);
  }
  ASSERT_EQ(cache.size(), 3u);

  cache.set_segment_budget(2);
  EXPECT_EQ(cache.size(), 2u);
  EXPECT_EQ(cache.stats().evictions, 1u);
  std::vector<tess::Coord3> out;
  EXPECT_FALSE(class_cache.lookup_append(world, requests[0], out).found);
  EXPECT_TRUE(class_cache.lookup_append(world, requests[1], out).found);

  cache.set_segment_budget(0);
  EXPECT_EQ(cache.size(), 0u);
  EXPECT_EQ(cache.stats().path_nodes, 0u);
  EXPECT_EQ(cache.stats().evictions, 3u);
  out.clear();
  EXPECT_FALSE(class_cache.lookup_append(world, requests[2], out).found);
}

TEST(TessPathCache, PortalSegmentCacheRebindDropsOtherMovementClass) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalSegmentCache cache;
  auto class_cache = cache.for_class<PortalClass>();
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{3, 0, 0}};
  const auto result =
      tess::weighted_astar_path<decltype(world), WeightedMovement>(
          world, request, scratch);
  ASSERT_EQ(result.status, tess::PathStatus::Found);
  class_cache.store(world, request, result);
  ASSERT_EQ(cache.size(), 1u);

  auto other_class_cache = cache.for_class<OtherPortalClass>();
  EXPECT_EQ(cache.size(), 0u);
  EXPECT_EQ(cache.stats().class_rebinds, 1u);
  std::vector<tess::Coord3> out;
  EXPECT_FALSE(other_class_cache.lookup_append(world, request, out).found);

  // Even a view retained across another class's bind cannot alias its entry.
  other_class_cache.store(world, request, result);
  ASSERT_EQ(cache.size(), 1u);
  EXPECT_FALSE(class_cache.lookup_append(world, request, out).found);
  EXPECT_EQ(cache.size(), 0u);
  EXPECT_EQ(cache.stats().class_rebinds, 2u);
}

TEST(TessPathCache, PortalSegmentCacheStoreHasStrongAllocationGuarantee) {
  if (!tess_test::allocation_failure_injection_supported()) {
    GTEST_SKIP() << "allocation failure injection is unavailable with this "
                    "allocator/runtime configuration";
  }

  constexpr auto first_path = std::array{
      tess::Coord3{0, 0, 0},
      tess::Coord3{1, 0, 0},
      tess::Coord3{2, 0, 0},
      tess::Coord3{3, 0, 0},
  };
  constexpr auto second_path = std::array{
      tess::Coord3{4, 0, 0},
      tess::Coord3{5, 0, 0},
      tess::Coord3{6, 0, 0},
      tess::Coord3{7, 0, 0},
  };
  constexpr auto candidate_path = std::array{
      tess::Coord3{0, 4, 0},
      tess::Coord3{1, 4, 0},
      tess::Coord3{2, 4, 0},
      tess::Coord3{3, 4, 0},
  };
  constexpr auto first_request =
      tess::PathRequest{first_path.front(), first_path.back()};
  constexpr auto second_request =
      tess::PathRequest{second_path.front(), second_path.back()};
  constexpr auto candidate_request =
      tess::PathRequest{candidate_path.front(), candidate_path.back()};

  auto saw_failure = false;
  auto reached_success = false;
  for (std::size_t failure_index = 0; failure_index < 16; ++failure_index) {
    tess::AlwaysResidentWorld<TopDown2D, Schema> world;
    tess::WeightedPortalSegmentCache cache;
    cache.set_segment_budget(2);
    cache.reserve_segments(3);
    cache.reserve_path_nodes(12);
    auto class_cache = cache.for_class<PortalClass>();
    class_cache.store(world, first_request, found_path_result(first_path));
    class_cache.store(world, second_request, found_path_result(second_path));
    const auto before = cache.stats();

    auto threw = false;
    {
      tess_test::ScopedAllocationFailure failure{failure_index};
      try {
        class_cache.store(world, candidate_request,
                          found_path_result(candidate_path));
      } catch (const std::bad_alloc&) {
        threw = true;
      }
    }

    if (!threw) {
      reached_success = true;
      EXPECT_EQ(cache.size(), 2u);
      EXPECT_EQ(cache.stats().sweeps, 1u);
      EXPECT_EQ(cache.stats().evictions, 1u);
      std::vector<tess::Coord3> out;
      EXPECT_FALSE(class_cache.lookup_append(world, first_request, out).found);
      expect_segment(class_cache, world, second_request, second_path);
      expect_segment(class_cache, world, candidate_request, candidate_path);
      break;
    }

    saw_failure = true;
    expect_portal_stats_eq(cache.stats(), before);
    expect_segment(class_cache, world, first_request, first_path);
    expect_segment(class_cache, world, second_request, second_path);
    std::vector<tess::Coord3> out;
    EXPECT_FALSE(
        class_cache.lookup_append(world, candidate_request, out).found);
    EXPECT_TRUE(out.empty());
  }

  EXPECT_TRUE(saw_failure);
  EXPECT_TRUE(reached_success);
}

TEST(TessPathCache, PortalSegmentCacheCheckedReservesRejectCapacity) {
  tess::WeightedPortalSegmentCache cache;
  ASSERT_EQ(cache.reserve_segments_checked(8), tess::ReserveStatus::Reserved);
  ASSERT_EQ(cache.reserve_path_nodes_checked(32),
            tess::ReserveStatus::Reserved);
  const auto before = cache.stats();

  EXPECT_EQ(
      cache.reserve_segments_checked(std::numeric_limits<std::size_t>::max()),
      tess::ReserveStatus::CapacityExceeded);
  EXPECT_EQ(
      cache.reserve_path_nodes_checked(std::numeric_limits<std::size_t>::max()),
      tess::ReserveStatus::CapacityExceeded);
  expect_portal_stats_eq(cache.stats(), before);
}

TEST(TessPathCache, PortalSegmentCacheLegacyReservesPreserveLengthError) {
  tess::WeightedPortalSegmentCache cache;
  const auto before = cache.stats();

  EXPECT_THROW(cache.reserve_segments(std::numeric_limits<std::size_t>::max()),
               std::length_error);
  EXPECT_THROW(
      cache.reserve_path_nodes(std::numeric_limits<std::size_t>::max()),
      std::length_error);
  expect_portal_stats_eq(cache.stats(), before);
}

TEST(TessPathCache, PortalSegmentCacheCheckedStoreCompletesNormalAndNoStore) {
  constexpr auto nodes = std::array{
      tess::Coord3{0, 0, 0},
      tess::Coord3{1, 0, 0},
  };
  constexpr auto request = tess::PathRequest{nodes.front(), nodes.back()};
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  tess::WeightedPortalSegmentCache cache;
  auto class_cache = cache.for_class<PortalClass>();

  EXPECT_EQ(class_cache.store_checked(world, request, found_path_result(nodes)),
            tess::PortalSegmentStoreStatus::Completed);
  EXPECT_EQ(cache.size(), 1u);

  cache.set_segment_budget(0);
  EXPECT_EQ(class_cache.store_checked(world, request, found_path_result(nodes)),
            tess::PortalSegmentStoreStatus::Completed);
  EXPECT_EQ(cache.size(), 0u);
}

// A search result never leaves the shape, so only a hand-built path gets
// here. The first path's last tile is one past the 8x8 world on x and
// computes a chunk key a real chunk also has, so before the refusal it was
// stored without any fault. The far tile computes a key no chunk has, which
// a dense world's metadata accessor bounds checks only in assert-enabled
// builds.
TEST(TessPathCache, PortalSegmentCacheRefusesPathOutsideTheWorldShape) {
  constexpr auto valid_nodes = std::array{
      tess::Coord3{0, 0, 0},
      tess::Coord3{1, 0, 0},
  };
  constexpr auto valid_request =
      tess::PathRequest{valid_nodes.front(), valid_nodes.back()};
  constexpr auto outside_paths = std::array{
      std::array{tess::Coord3{6, 0, 0}, tess::Coord3{7, 0, 0},
                 tess::Coord3{8, 0, 0}},
      std::array{tess::Coord3{0, 1, 0}, tess::Coord3{-1, 1, 0},
                 tess::Coord3{0, 2, 0}},
      std::array{tess::Coord3{1000000, 3, 0}, tess::Coord3{1, 3, 0},
                 tess::Coord3{2, 3, 0}},
  };
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  tess::WeightedPortalSegmentCache cache;
  auto class_cache = cache.for_class<PortalClass>();
  ASSERT_EQ(class_cache.store_checked(world, valid_request,
                                      found_path_result(valid_nodes)),
            tess::PortalSegmentStoreStatus::Completed);
  const auto before = cache.stats();

  for (const auto& nodes : outside_paths) {
    const auto request = tess::PathRequest{nodes.front(), nodes.back()};
    EXPECT_EQ(
        class_cache.store_checked(world, request, found_path_result(nodes)),
        tess::PortalSegmentStoreStatus::Completed);
    class_cache.store(world, request, found_path_result(nodes));
    expect_portal_stats_eq(cache.stats(), before);
    std::vector<tess::Coord3> out;
    EXPECT_FALSE(class_cache.lookup_append(world, request, out).found);
    EXPECT_TRUE(out.empty());
  }

  expect_segment(class_cache, world, valid_request, valid_nodes);
}

TEST(TessPathCache, PortalSegmentCacheCheckedStorePreservesStateAtCapacity) {
  constexpr auto original_nodes = std::array{
      tess::Coord3{0, 0, 0},
      tess::Coord3{1, 0, 0},
  };
  constexpr auto rejected_nodes = std::array{
      tess::Coord3{0, 1, 0},
      tess::Coord3{1, 1, 0},
  };
  constexpr auto original_request =
      tess::PathRequest{original_nodes.front(), original_nodes.back()};
  constexpr auto rejected_request =
      tess::PathRequest{rejected_nodes.front(), rejected_nodes.back()};
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  tess::WeightedPortalSegmentCache cache;
  cache.set_segment_budget(8);
  auto class_cache = cache.for_class<PortalClass>();
  ASSERT_EQ(class_cache.store_checked(world, original_request,
                                      found_path_result(original_nodes)),
            tess::PortalSegmentStoreStatus::Completed);
  const auto before = cache.stats();

  {
    const tess::detail::ScopedCapacityLimitForTesting capacity_limit{3};
    EXPECT_EQ(class_cache.store_checked(world, rejected_request,
                                        found_path_result(rejected_nodes)),
              tess::PortalSegmentStoreStatus::CapacityExceeded);
  }

  expect_portal_stats_eq(cache.stats(), before);
  std::vector<tess::Coord3> out;
  EXPECT_TRUE(class_cache.lookup_append(world, original_request, out).found);
  const std::vector<tess::Coord3> expected_original(original_nodes.begin(),
                                                    original_nodes.end());
  EXPECT_EQ(out, expected_original);
  out.clear();
  EXPECT_FALSE(class_cache.lookup_append(world, rejected_request, out).found);
  EXPECT_TRUE(out.empty());
}

// The at-budget store path validates capacity through the transactional
// compaction rather than a separate pre-pass. Rejection must still happen
// before any live-state mutation: entries, path storage, and every counter
// (including the sweep counter) stay exactly as they were.
TEST(TessPathCache, PortalSegmentCacheCheckedStorePreservesStateAtBudget) {
  constexpr auto first_nodes = std::array{
      tess::Coord3{0, 0, 0},
      tess::Coord3{1, 0, 0},
  };
  constexpr auto second_nodes = std::array{
      tess::Coord3{0, 1, 0},
      tess::Coord3{1, 1, 0},
  };
  constexpr auto rejected_nodes = std::array{
      tess::Coord3{0, 2, 0},
      tess::Coord3{1, 2, 0},
  };
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  tess::WeightedPortalSegmentCache cache;
  cache.set_segment_budget(2);
  auto class_cache = cache.for_class<PortalClass>();

  ASSERT_EQ(
      class_cache.store_checked(
          world, tess::PathRequest{first_nodes.front(), first_nodes.back()},
          found_path_result(first_nodes)),
      tess::PortalSegmentStoreStatus::Completed);
  ASSERT_EQ(
      class_cache.store_checked(
          world, tess::PathRequest{second_nodes.front(), second_nodes.back()},
          found_path_result(second_nodes)),
      tess::PortalSegmentStoreStatus::Completed);
  // Sitting exactly at budget is what routes the next store through the
  // compaction branch instead of the plain append branch.
  ASSERT_EQ(cache.size(), 2u);
  const auto before = cache.stats();

  {
    // Two live entries hold four path nodes; a five-node ceiling leaves room
    // for one more, so appending this two-node path must be refused.
    const tess::detail::ScopedCapacityLimitForTesting capacity_limit{5};
    EXPECT_EQ(
        class_cache.store_checked(
            world,
            tess::PathRequest{rejected_nodes.front(), rejected_nodes.back()},
            found_path_result(rejected_nodes)),
        tess::PortalSegmentStoreStatus::CapacityExceeded);
  }

  expect_portal_stats_eq(cache.stats(), before);
  expect_segment(class_cache, world,
                 tess::PathRequest{first_nodes.front(), first_nodes.back()},
                 first_nodes);
  expect_segment(class_cache, world,
                 tess::PathRequest{second_nodes.front(), second_nodes.back()},
                 second_nodes);
  std::vector<tess::Coord3> out;
  EXPECT_FALSE(class_cache
                   .lookup_append(world,
                                  tess::PathRequest{rejected_nodes.front(),
                                                    rejected_nodes.back()},
                                  out)
                   .found);
  EXPECT_TRUE(out.empty());
}

// A store that cannot fit must report CapacityExceeded without allocating on
// the way there. Capturing the entry's content-version dependencies allocates,
// so the constant-time capacity rejection has to run first.
TEST(TessPathCache, PortalSegmentCacheCheckedStoreRejectsBeforeAllocating) {
  constexpr auto original_nodes = std::array{
      tess::Coord3{0, 0, 0},
      tess::Coord3{1, 0, 0},
  };
  constexpr auto rejected_nodes = std::array{
      tess::Coord3{0, 1, 0},
      tess::Coord3{1, 1, 0},
  };
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  tess::WeightedPortalSegmentCache cache;
  cache.set_segment_budget(8);
  auto class_cache = cache.for_class<PortalClass>();
  ASSERT_EQ(class_cache.store_checked(world,
                                      tess::PathRequest{original_nodes.front(),
                                                        original_nodes.back()},
                                      found_path_result(original_nodes)),
            tess::PortalSegmentStoreStatus::Completed);

  auto status = tess::PortalSegmentStoreStatus::Completed;
  std::size_t allocations = 0;
  {
    const tess::detail::ScopedCapacityLimitForTesting capacity_limit{3};
    const tess_test::ScopedAllocationCounter counter;
    status = class_cache.store_checked(
        world, tess::PathRequest{rejected_nodes.front(), rejected_nodes.back()},
        found_path_result(rejected_nodes));
    allocations = counter.count();
  }

  EXPECT_EQ(status, tess::PortalSegmentStoreStatus::CapacityExceeded);
  EXPECT_EQ(allocations, 0u);
}

TEST(TessPathCache, PortalSegmentCacheFailedStoreDefersStaleStats) {
  if (!tess_test::allocation_failure_injection_supported()) {
    GTEST_SKIP() << "allocation failure injection is unavailable with this "
                    "allocator/runtime configuration";
  }

  constexpr auto original_path = std::array{
      tess::Coord3{0, 0, 0},
      tess::Coord3{1, 0, 0},
      tess::Coord3{2, 0, 0},
      tess::Coord3{3, 0, 0},
  };
  constexpr auto replacement_path = std::array{
      tess::Coord3{0, 0, 0}, tess::Coord3{0, 1, 0}, tess::Coord3{0, 2, 0},
      tess::Coord3{0, 3, 0}, tess::Coord3{0, 4, 0}, tess::Coord3{1, 4, 0},
      tess::Coord3{2, 4, 0}, tess::Coord3{3, 4, 0}, tess::Coord3{3, 3, 0},
      tess::Coord3{3, 2, 0}, tess::Coord3{3, 1, 0}, tess::Coord3{3, 0, 0},
  };
  constexpr auto request =
      tess::PathRequest{original_path.front(), original_path.back()};

  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  tess::WeightedPortalSegmentCache cache;
  auto class_cache = cache.for_class<PortalClass>();
  class_cache.store(world, request, found_path_result(original_path));
  world.mark_dirty(tess::ChunkKey{0}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{1, 1, 1}});
  const auto before = cache.stats();

  auto threw = false;
  {
    tess_test::ScopedAllocationFailure failure{0};
    try {
      class_cache.store(world, request, found_path_result(replacement_path));
    } catch (const std::bad_alloc&) {
      threw = true;
    }
  }

  EXPECT_TRUE(threw);
  expect_portal_stats_eq(cache.stats(), before);
  EXPECT_EQ(cache.size(), 1u);

  class_cache.store(world, request, found_path_result(replacement_path));
  EXPECT_EQ(cache.size(), 2u);
  EXPECT_EQ(cache.stats().stale_rejections, 1u);
  expect_segment(class_cache, world, request, replacement_path);
}

TEST(TessPathCache, PortalSegmentCacheSweepHasStrongAllocationGuarantee) {
  if (!tess_test::allocation_failure_injection_supported()) {
    GTEST_SKIP() << "allocation failure injection is unavailable with this "
                    "allocator/runtime configuration";
  }

  constexpr auto stale_path = std::array{
      tess::Coord3{0, 0, 0},
      tess::Coord3{1, 0, 0},
      tess::Coord3{2, 0, 0},
      tess::Coord3{3, 0, 0},
  };
  constexpr auto live_path = std::array{
      tess::Coord3{4, 0, 0},
      tess::Coord3{5, 0, 0},
      tess::Coord3{6, 0, 0},
      tess::Coord3{7, 0, 0},
  };
  constexpr auto stale_request =
      tess::PathRequest{stale_path.front(), stale_path.back()};
  constexpr auto live_request =
      tess::PathRequest{live_path.front(), live_path.back()};

  auto saw_failure = false;
  auto reached_success = false;
  for (std::size_t failure_index = 0; failure_index < 16; ++failure_index) {
    tess::AlwaysResidentWorld<TopDown2D, Schema> world;
    tess::WeightedPortalSegmentCache cache;
    cache.reserve_segments(2);
    cache.reserve_path_nodes(8);
    auto class_cache = cache.for_class<PortalClass>();
    class_cache.store(world, stale_request, found_path_result(stale_path));
    class_cache.store(world, live_request, found_path_result(live_path));
    world.mark_dirty(tess::ChunkKey{0}, tess::DirtyMask{1u},
                     tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{1, 1, 1}});
    const auto before = cache.stats();

    auto threw = false;
    {
      tess_test::ScopedAllocationFailure failure{failure_index};
      try {
        cache.sweep_stale(world);
      } catch (const std::bad_alloc&) {
        threw = true;
      }
    }

    if (!threw) {
      reached_success = true;
      EXPECT_EQ(cache.size(), 1u);
      EXPECT_EQ(cache.stats().sweeps, 1u);
      expect_segment(class_cache, world, live_request, live_path);
      std::vector<tess::Coord3> out;
      EXPECT_FALSE(class_cache.lookup_append(world, stale_request, out).found);
      break;
    }

    saw_failure = true;
    expect_portal_stats_eq(cache.stats(), before);
    expect_segment(class_cache, world, live_request, live_path);

    // Retrying after a failed compaction must still read the original source
    // offsets and dependencies, then commit the same result as a fresh sweep.
    cache.sweep_stale(world);
    EXPECT_EQ(cache.size(), 1u);
    expect_segment(class_cache, world, live_request, live_path);
    std::vector<tess::Coord3> out;
    EXPECT_FALSE(class_cache.lookup_append(world, stale_request, out).found);
  }

  EXPECT_TRUE(saw_failure);
  EXPECT_TRUE(reached_success);
}

// A lookup that matches (start, goal) but fails content-version validation
// counts a stale rejection.
TEST(TessPathCache, PortalSegmentCacheCountsStaleRejections) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalSegmentCache cache;
  auto class_cache = cache.for_class<PortalClass>();
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{3, 0, 0}};

  const auto result =
      tess::weighted_astar_path<decltype(world), WeightedMovement>(
          world, request, scratch);
  ASSERT_EQ(result.status, tess::PathStatus::Found);
  class_cache.store(world, request, result);
  ASSERT_EQ(cache.stats().stale_rejections, 0u);

  world.mark_dirty(tess::ChunkKey{0}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{1, 1, 1}});

  std::vector<tess::Coord3> out;
  EXPECT_FALSE(class_cache.lookup_append(world, request, out).found);
  EXPECT_TRUE(out.empty());
  EXPECT_EQ(cache.stats().stale_rejections, 1u);

  cache.reset_stats();
  EXPECT_EQ(cache.stats().stale_rejections, 0u);
}

// Two cached entries can both contain the queried suffix node when a stale
// world edit is not reported to the cache. The earliest stored entry must win
// deterministically: this pins the pre-index linear-scan semantics.
TEST(TessPathCache, CachedAStarSuffixFirstStoredEntryWins) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  // Wall along y=1 with a single gap at x=3 funnels all row-0 starts
  // through (3,1) and up column x=3.
  for (std::int64_t x = 0; x < 8; ++x) {
    if (x != 3) {
      world.template field<PassableTag>(tess::Coord3{x, 1, 0}) = false;
    }
  }

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::UnitRouteCache cache;
  cache.reserve_routes(4);
  cache.reserve_path_nodes(64);

  // First entry: straight column x=3 from (3,0) to (3,7).
  const auto first = tess::cached_astar_path<decltype(world), PassableTag>(
      world, tess::PathRequest{tess::Coord3{3, 0, 0}, tess::Coord3{3, 7, 0}},
      scratch, cache);
  ASSERT_EQ(first.status, tess::PathStatus::Found);
  ASSERT_EQ(first.path.size(), 8u);
  for (std::int64_t y = 0; y < 8; ++y) {
    ASSERT_EQ(first.path[static_cast<std::size_t>(y)], (tess::Coord3{3, y, 0}));
  }

  // Stale edit the cache is deliberately not told about: block (3,5).
  world.template field<PassableTag>(tess::Coord3{3, 5, 0}) = false;

  // Second entry: from (0,0) the only forward step after the (3,1) gap is
  // (3,2), so this path shares (3,2) with the first entry but detours
  // around the new blocker afterward.
  const auto second = tess::cached_astar_path<decltype(world), PassableTag>(
      world, tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{3, 7, 0}},
      scratch, cache);
  ASSERT_EQ(second.status, tess::PathStatus::Found);
  ASSERT_EQ(cache.stats().entries, 2u);

  // Suffix query at the shared node: the first stored entry must win, so the
  // returned route is the straight (now stale) column suffix, not the newer
  // detour.
  const auto suffix = tess::cached_astar_path<decltype(world), PassableTag>(
      world, tess::PathRequest{tess::Coord3{3, 2, 0}, tess::Coord3{3, 7, 0}},
      scratch, cache);
  ASSERT_EQ(suffix.status, tess::PathStatus::Found);
  ASSERT_EQ(suffix.path.size(), 6u);
  EXPECT_EQ(suffix.cost, 5u);
  for (std::int64_t y = 2; y < 8; ++y) {
    EXPECT_EQ(suffix.path[static_cast<std::size_t>(y - 2)],
              (tess::Coord3{3, y, 0}));
  }
  EXPECT_EQ(cache.stats().suffix_hits, 1u);
}

// What a suffix hit promises. It serves the tail of a route stored for a
// different start, and the tail of an optimal unit-cost route is optimal,
// so the served route costs exactly what a fresh search costs and every
// step of it is legal. It is not the route a fresh search would return:
// between two tiles there are usually several routes of that cost, the
// stored one was chosen by a search from another start, and A* picks among
// ties by its own expansion order. Routes therefore depend on what the
// cache has seen. The last assertion exists to say so: it does not pin
// which requests differ, only that identity is not part of the contract.
// The map needs obstacles; on an open grid the two agree.
TEST(TessPathCache, CachedAStarSuffixHitMatchesFreshCostNotTileSequence) {
  constexpr auto map = std::array<std::string_view, 8>{
      "........", ".##..#..", "....#...", ".#......",
      "...##.#.", ".#......", "....#.#.", "........",
  };
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  std::vector<tess::Coord3> open;
  for (std::int64_t y = 0; y < 8; ++y) {
    for (std::int64_t x = 0; x < 8; ++x) {
      const auto passable =
          map[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] == '.';
      world.template field<PassableTag>(tess::Coord3{x, y, 0}) = passable;
      if (passable) {
        open.push_back(tess::Coord3{x, y, 0});
      }
    }
  }
  const auto legal_step = [&](tess::Coord3 from, tess::Coord3 to) {
    const auto dx = from.x > to.x ? from.x - to.x : to.x - from.x;
    const auto dy = from.y > to.y ? from.y - to.y : to.y - from.y;
    return from.z == to.z && dx + dy == 1 && tess::contains<TopDown2D>(to) &&
           static_cast<bool>(world.template field<PassableTag>(to));
  };

  tess::PathScratch cached_scratch;
  tess::PathScratch fresh_scratch;
  std::vector<tess::Coord3> stored;
  std::vector<tess::Coord3> served;
  std::size_t suffix_hits = 0;
  std::size_t different_sequences = 0;
  for (const auto goal : open) {
    for (const auto start : open) {
      // A default cache: WholeWorldExact staleness, one stored route.
      tess::UnitRouteCache cache;
      const auto first = tess::cached_astar_path<decltype(world), PassableTag>(
          world, tess::PathRequest{start, goal}, cached_scratch, cache);
      if (first.status != tess::PathStatus::Found) {
        continue;
      }
      stored.assign(first.path.begin(), first.path.end());
      // Every interior tile of the stored route is a new start whose
      // request the cache answers from that route's tail.
      for (std::size_t i = 1; i + 1 < stored.size(); ++i) {
        const auto request = tess::PathRequest{stored[i], goal};
        const auto before = cache.stats();
        const auto hit = tess::cached_astar_path<decltype(world), PassableTag>(
            world, request, cached_scratch, cache);
        ASSERT_EQ(cache.stats().suffix_hits, before.suffix_hits + 1);
        ASSERT_EQ(cache.stats().misses, before.misses);
        served.assign(hit.path.begin(), hit.path.end());
        const auto fresh = tess::astar_path<decltype(world), PassableTag>(
            world, request, fresh_scratch);

        ASSERT_EQ(hit.status, tess::PathStatus::Found);
        ASSERT_EQ(hit.status, fresh.status);
        ASSERT_EQ(hit.cost, fresh.cost);
        ASSERT_EQ(served.size(), static_cast<std::size_t>(hit.cost) + 1);
        ASSERT_EQ(served.front(), request.start);
        ASSERT_EQ(served.back(), goal);
        for (std::size_t step = 1; step < served.size(); ++step) {
          ASSERT_TRUE(legal_step(served[step - 1], served[step]));
        }
        ++suffix_hits;
        if (!std::equal(served.begin(), served.end(), fresh.path.begin(),
                        fresh.path.end())) {
          ++different_sequences;
        }
      }
    }
  }
  EXPECT_GT(suffix_hits, 0u);
  EXPECT_GT(different_sequences, 0u);
}

// What WholeWorldExactKeyOnly promises: a served route is the route a
// search returns for that request, tile for tile, whatever the cache has
// already seen. Each goal gets one cache that sees every start in turn, so
// most requests start on a route stored for an earlier start: the default
// mode answers those from a stored tail, and the first pass shows that
// some of those answers are not the route a search returns. That pass is
// the control. Without it, a map on which the two always agree would let
// the key-only assertions pass with the mode doing nothing.
TEST(TessPathCache, ExactKeyOnlyServesTheRouteASearchReturns) {
  constexpr auto map = std::array<std::string_view, 8>{
      "........", ".##..#..", "....#...", ".#......",
      "...##.#.", ".#......", "....#.#.", "........",
  };
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  std::vector<tess::Coord3> open;
  for (std::int64_t y = 0; y < 8; ++y) {
    for (std::int64_t x = 0; x < 8; ++x) {
      const auto passable =
          map[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] == '.';
      world.template field<PassableTag>(tess::Coord3{x, y, 0}) = passable;
      if (passable) {
        open.push_back(tess::Coord3{x, y, 0});
      }
    }
  }

  struct Tally {
    std::size_t requests = 0;
    std::size_t different = 0;
    tess::UnitRouteCacheStats stats{};
  };
  tess::PathScratch cached_scratch;
  tess::PathScratch fresh_scratch;
  std::vector<tess::Coord3> served;
  const auto run = [&](tess::UnitRouteStaleness staleness) {
    auto tally = Tally{};
    for (const auto goal : open) {
      tess::UnitRouteCache cache;
      cache.set_staleness(staleness);
      // Two passes: the second repeats every request, so each one is also
      // answered from a cache that holds a route for its own key.
      for (auto pass = 0; pass < 2; ++pass) {
        for (const auto start : open) {
          const auto request = tess::PathRequest{start, goal};
          const auto hit =
              tess::cached_astar_path<decltype(world), PassableTag>(
                  world, request, cached_scratch, cache);
          served.assign(hit.path.begin(), hit.path.end());
          const auto fresh = tess::astar_path<decltype(world), PassableTag>(
              world, request, fresh_scratch);
          EXPECT_EQ(hit.status, fresh.status);
          EXPECT_EQ(hit.cost, fresh.cost);
          ++tally.requests;
          if (!std::equal(served.begin(), served.end(), fresh.path.begin(),
                          fresh.path.end())) {
            ++tally.different;
          }
        }
      }
      const auto stats = cache.stats();
      tally.stats.hits += stats.hits;
      tally.stats.suffix_hits += stats.suffix_hits;
      tally.stats.misses += stats.misses;
    }
    return tally;
  };

  const auto with_suffixes = run(tess::UnitRouteStaleness::WholeWorldExact);
  EXPECT_GT(with_suffixes.stats.suffix_hits, 0u);
  EXPECT_GT(with_suffixes.different, 0u);

  const auto key_only = run(tess::UnitRouteStaleness::WholeWorldExactKeyOnly);
  EXPECT_EQ(key_only.requests, with_suffixes.requests);
  EXPECT_EQ(key_only.different, 0u);
  EXPECT_EQ(key_only.stats.suffix_hits, 0u);
  // Every first-pass request searched and every second-pass request was an
  // exact hit: the mode keeps the cache, it does not turn it off.
  EXPECT_EQ(key_only.stats.misses, key_only.requests / 2);
  EXPECT_EQ(key_only.stats.hits, key_only.requests / 2);
}

// The key-only mode keeps the whole-world lifecycle: a reported edit drops
// every entry, and so does a switch to or from the mode, because entries
// stored under it were never added to the suffix index.
TEST(TessPathCache, ExactKeyOnlyKeepsWholeWorldLifecycle) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  tess::PathScratch scratch;
  tess::UnitRouteCache cache;
  EXPECT_EQ(cache.staleness(), tess::UnitRouteStaleness::WholeWorldExact);
  cache.set_staleness(tess::UnitRouteStaleness::WholeWorldExactKeyOnly);
  EXPECT_EQ(cache.staleness(),
            tess::UnitRouteStaleness::WholeWorldExactKeyOnly);
  ASSERT_FALSE(cache.refresh_if_world_changed(world));

  const auto column =
      tess::PathRequest{tess::Coord3{3, 0, 0}, tess::Coord3{3, 7, 0}};
  const auto on_column =
      tess::PathRequest{tess::Coord3{3, 2, 0}, tess::Coord3{3, 7, 0}};
  const auto search = [&](tess::PathRequest request) {
    return tess::cached_astar_path<decltype(world), PassableTag>(
        world, request, scratch, cache);
  };
  ASSERT_EQ(search(column).status, tess::PathStatus::Found);
  ASSERT_EQ(search(on_column).status, tess::PathStatus::Found);
  EXPECT_EQ(cache.stats().entries, 2u);
  EXPECT_EQ(cache.stats().misses, 2u);
  EXPECT_EQ(cache.stats().suffix_hits, 0u);

  world.template field<PassableTag>(tess::Coord3{3, 5, 0}) = false;
  world.mark_dirty(tess::ChunkKey{2}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{3, 5, 0}, tess::Extent3{1, 1, 1}});
  EXPECT_TRUE(cache.refresh_if_world_changed(world));
  EXPECT_EQ(cache.stats().entries, 0u);
  const auto detour = search(column);
  ASSERT_EQ(detour.status, tess::PathStatus::Found);
  EXPECT_EQ(detour.cost, 9u);
  EXPECT_EQ(cache.stats().entries, 1u);

  // Leaving the mode drops the entry it stored. The route stored next is
  // indexed, so the request on it is a suffix hit again.
  cache.set_staleness(tess::UnitRouteStaleness::WholeWorldExact);
  EXPECT_EQ(cache.stats().entries, 0u);
  world.template field<PassableTag>(tess::Coord3{3, 5, 0}) = true;
  ASSERT_EQ(search(column).status, tess::PathStatus::Found);
  ASSERT_EQ(search(on_column).status, tess::PathStatus::Found);
  EXPECT_EQ(cache.stats().entries, 1u);
  EXPECT_EQ(cache.stats().suffix_hits, 1u);

  cache.set_staleness(tess::UnitRouteStaleness::WholeWorldExactKeyOnly);
  EXPECT_EQ(cache.stats().entries, 0u);
}

// Many entries whose coordinates share low bits (stride-8 lattice) must all
// stay individually retrievable as exact hits.
TEST(TessPathCache, CachedAStarFindsAllEntriesUnderAliasedCoordinates) {
  tess::AlwaysResidentWorld<Mid2D, Schema> world;
  fill_passable(world, true);

  tess::PathScratch scratch;
  scratch.reserve_nodes(2048);
  tess::UnitRouteCache cache;
  cache.reserve_routes(64);
  cache.reserve_path_nodes(4096);

  // Distinct goals everywhere: suffix reuse requires a shared goal, so every
  // request below exercises the exact-match path.
  std::vector<tess::PathRequest> requests;
  for (std::int64_t sy = 0; sy < 32; sy += 8) {
    for (std::int64_t sx = 0; sx < 32; sx += 8) {
      requests.push_back(tess::PathRequest{tess::Coord3{sx, sy, 0},
                                           tess::Coord3{31 - sx, 31 - sy, 0}});
    }
  }
  ASSERT_EQ(requests.size(), 16u);

  std::vector<std::uint32_t> costs;
  for (const auto request : requests) {
    const auto result = tess::cached_astar_path<decltype(world), PassableTag>(
        world, request, scratch, cache);
    ASSERT_EQ(result.status, tess::PathStatus::Found);
    costs.push_back(result.cost);
  }
  ASSERT_EQ(cache.stats().entries, requests.size());

  for (std::size_t i = 0; i < requests.size(); ++i) {
    const auto result = tess::cached_astar_path<decltype(world), PassableTag>(
        world, requests[i], scratch, cache);
    ASSERT_EQ(result.status, tess::PathStatus::Found);
    EXPECT_EQ(result.cost, costs[i]);
    EXPECT_EQ(result.expanded_nodes, 0u);
    EXPECT_EQ(result.path.front(), requests[i].start);
    EXPECT_EQ(result.path.back(), requests[i].goal);
  }
  EXPECT_EQ(cache.stats().hits, requests.size());
  EXPECT_EQ(cache.stats().misses, requests.size());
}

// Exceeding the entry cap on insert invalidates the whole cache (the same
// lifecycle as a world-change invalidation) and then stores the new route.
TEST(TessPathCache, RouteCacheEntryCapInvalidatesWholeCache) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::UnitRouteCache cache;
  cache.set_caps(tess::UnitRouteCacheLimits{
      4, tess::UnitRouteCache::default_max_path_nodes});

  // Distinct goals so every request is a fresh miss.
  std::vector<tess::PathRequest> requests;
  requests.reserve(6);
  for (std::int64_t y = 0; y < 6; ++y) {
    requests.push_back(
        tess::PathRequest{tess::Coord3{0, y, 0}, tess::Coord3{7, y, 0}});
  }
  for (const auto request : requests) {
    const auto result = tess::cached_astar_path<decltype(world), PassableTag>(
        world, request, scratch, cache);
    ASSERT_EQ(result.status, tess::PathStatus::Found);
  }

  const auto stats = cache.stats();
  EXPECT_EQ(stats.cap_invalidations, 1u);
  EXPECT_EQ(stats.entries, 2u);
  EXPECT_EQ(stats.misses, requests.size());

  // Entries stored before the cap-triggered invalidation are gone.
  const auto recomputed = tess::cached_astar_path<decltype(world), PassableTag>(
      world, requests[0], scratch, cache);
  ASSERT_EQ(recomputed.status, tess::PathStatus::Found);
  EXPECT_GT(recomputed.expanded_nodes, 0u);
  // Entries stored after it are served from the cache.
  const auto cached = tess::cached_astar_path<decltype(world), PassableTag>(
      world, requests[5], scratch, cache);
  ASSERT_EQ(cached.status, tess::PathStatus::Found);
  EXPECT_EQ(cached.expanded_nodes, 0u);
}

// Exceeding the path-node cap on insert also invalidates the whole cache.
TEST(TessPathCache, RouteCachePathNodeCapInvalidatesWholeCache) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::UnitRouteCache cache;
  cache.set_caps(tess::UnitRouteCacheLimits{
      tess::UnitRouteCache::default_max_entries, 20});

  // Straight 8-node routes: the third insert would reach 24 stored nodes.
  for (std::int64_t y = 0; y < 3; ++y) {
    const auto result = tess::cached_astar_path<decltype(world), PassableTag>(
        world, tess::PathRequest{tess::Coord3{0, y, 0}, tess::Coord3{7, y, 0}},
        scratch, cache);
    ASSERT_EQ(result.status, tess::PathStatus::Found);
    ASSERT_EQ(result.path.size(), 8u);
  }

  const auto stats = cache.stats();
  EXPECT_EQ(stats.cap_invalidations, 1u);
  EXPECT_EQ(stats.entries, 1u);
  EXPECT_EQ(stats.path_nodes, 8u);
}

TEST(TessPathCache, RouteCacheAppliesLowerCapsImmediately) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::UnitRouteCache cache;
  const auto first =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};
  const auto second =
      tess::PathRequest{tess::Coord3{0, 1, 0}, tess::Coord3{7, 1, 0}};
  ASSERT_EQ((tess::cached_astar_path<decltype(world), PassableTag>(
                 world, first, scratch, cache))
                .status,
            tess::PathStatus::Found);
  ASSERT_EQ((tess::cached_astar_path<decltype(world), PassableTag>(
                 world, second, scratch, cache))
                .status,
            tess::PathStatus::Found);
  ASSERT_EQ(cache.stats().entries, 2u);

  cache.set_caps(tess::UnitRouteCacheLimits{
      1, tess::UnitRouteCache::default_max_path_nodes});
  EXPECT_EQ(cache.stats().entries, 0u);
  EXPECT_EQ(cache.stats().path_nodes, 0u);
  EXPECT_EQ(cache.stats().cap_invalidations, 1u);

  const auto recomputed = tess::cached_astar_path<decltype(world), PassableTag>(
      world, first, scratch, cache);
  EXPECT_EQ(recomputed.status, tess::PathStatus::Found);
  EXPECT_GT(recomputed.expanded_nodes, 0u);

  cache.set_caps(tess::UnitRouteCacheLimits{0, 0});
  EXPECT_EQ(cache.stats().entries, 0u);
  EXPECT_EQ(cache.stats().cap_invalidations, 2u);
  const auto disabled = tess::cached_astar_path<decltype(world), PassableTag>(
      world, first, scratch, cache);
  EXPECT_EQ(disabled.status, tess::PathStatus::Found);
  EXPECT_GT(disabled.expanded_nodes, 0u);
}

// A single route larger than the node cap can never fit, so it is skipped
// outright instead of invalidating resident entries and then violating the
// cap anyway.
TEST(TessPathCache, RouteCacheSkipsRouteLargerThanPathNodeCap) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::UnitRouteCache cache;
  cache.set_caps(
      tess::UnitRouteCacheLimits{tess::UnitRouteCache::default_max_entries, 4});

  const auto small =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{3, 0, 0}};
  ASSERT_EQ((tess::cached_astar_path<decltype(world), PassableTag>(
                 world, small, scratch, cache))
                .status,
            tess::PathStatus::Found);
  ASSERT_EQ(cache.stats().entries, 1u);

  const auto oversized =
      tess::PathRequest{tess::Coord3{0, 1, 0}, tess::Coord3{7, 1, 0}};
  const auto computed = tess::cached_astar_path<decltype(world), PassableTag>(
      world, oversized, scratch, cache);
  ASSERT_EQ(computed.status, tess::PathStatus::Found);
  ASSERT_EQ(computed.path.size(), 8u);

  const auto stats = cache.stats();
  EXPECT_EQ(stats.entries, 1u);
  EXPECT_EQ(stats.path_nodes, 4u);
  EXPECT_EQ(stats.cap_invalidations, 0u);
  EXPECT_EQ(stats.oversized_skips, 1u);

  const auto hit = tess::cached_astar_path<decltype(world), PassableTag>(
      world, small, scratch, cache);
  ASSERT_EQ(hit.status, tess::PathStatus::Found);
  EXPECT_EQ(hit.expanded_nodes, 0u);
}

// A search grows four parallel node arrays on first use. Whichever
// allocation fails, the scratch must come back unready so a retry sizes all
// four again instead of indexing an array that never grew.
TEST(TessPathCache, SearchScratchGrowthFailureLeavesScratchRetryable) {
  if (!tess_test::allocation_failure_injection_supported()) {
    GTEST_SKIP() << "allocation failure injection is unavailable with this "
                    "allocator/runtime configuration";
  }

  using World = tess::AlwaysResidentWorld<TopDown2D, Schema>;
  World world;
  fill_passable(world, true);
  fill_cost(world, 1);
  // One gap at the far edge defeats the straight-line fast paths, so the
  // query reaches the general search and its node arrays.
  for (std::int64_t y = 0; y < 7; ++y) {
    world.field<PassableTag>(tess::Coord3{3, y, 0}) = false;
  }
  constexpr auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};

  const auto expect_retryable = [&](auto&& search) {
    tess::PathScratch reference_scratch;
    const auto reference = search(reference_scratch);
    ASSERT_EQ(reference.status, tess::PathStatus::Found);
    const std::vector<tess::Coord3> expected{reference.path.begin(),
                                             reference.path.end()};
    auto saw_failure = false;
    auto reached_success = false;
    for (std::size_t failure_index = 0; failure_index < 32; ++failure_index) {
      tess::PathScratch scratch;
      auto threw = false;
      {
        tess_test::ScopedAllocationFailure failure{failure_index};
        try {
          static_cast<void>(search(scratch));
        } catch (const std::bad_alloc&) {
          threw = true;
        }
      }
      if (!threw) {
        reached_success = true;
        break;
      }
      saw_failure = true;
      const auto retry = search(scratch);
      ASSERT_EQ(retry.status, tess::PathStatus::Found);
      EXPECT_EQ(retry.cost, reference.cost);
      EXPECT_TRUE(std::ranges::equal(retry.path, expected));
    }
    EXPECT_TRUE(saw_failure);
    EXPECT_TRUE(reached_success);
  };

  expect_retryable([&](tess::PathScratch& scratch) {
    return tess::astar_path<World, PassableTag>(world, request, scratch);
  });
  expect_retryable([&](tess::PathScratch& scratch) {
    return tess::weighted_astar_path<World, WeightedMovement>(world, request,
                                                              scratch);
  });
}

// A distance-field build regrows the scratch's node arrays when the world's
// node count differs from the previous build's. Whichever allocation fails
// while growing for a larger world, a rebuild for the world the scratch was
// already sized for must regrow every array, not write through one the
// failed growth emptied. Every builder that sizes those arrays is covered.
TEST(TessPathCache, FieldScratchGrowthFailureLeavesScratchRetryable) {
  if (!tess_test::allocation_failure_injection_supported()) {
    GTEST_SKIP() << "allocation failure injection is unavailable with this "
                    "allocator/runtime configuration";
  }

  using Small = tess::AlwaysResidentWorld<TopDown2D, Schema>;
  using Large = tess::AlwaysResidentWorld<Mid2D, Schema>;
  Small small;
  Large large;
  fill_passable(small, true);
  fill_cost(small, 1);
  fill_passable(large, true);
  fill_cost(large, 1);
  constexpr auto policy = tess::MissingChunkPolicy::AssumeImpassable;
  constexpr auto goal = tess::Coord3{1, 1, 0};
  tess::GoalSet goals;
  goals.add(goal);

  const auto expect_retryable = [&](auto&& build) {
    tess::DistanceFieldScratch reference_scratch;
    const auto reference = build(small, reference_scratch);
    ASSERT_EQ(reference.status, tess::PathStatus::Found);
    auto saw_failure = false;
    auto reached_success = false;
    for (std::size_t failure_index = 0; failure_index < 64; ++failure_index) {
      tess::DistanceFieldScratch scratch;
      ASSERT_EQ(build(small, scratch).status, tess::PathStatus::Found);
      auto threw = false;
      {
        tess_test::ScopedAllocationFailure failure{failure_index};
        try {
          static_cast<void>(build(large, scratch));
        } catch (const std::bad_alloc&) {
          threw = true;
        }
      }
      if (!threw) {
        reached_success = true;
        break;
      }
      saw_failure = true;
      const auto retry = build(small, scratch);
      EXPECT_EQ(retry.status, reference.status);
      EXPECT_EQ(retry.reached_nodes, reference.reached_nodes);
    }
    EXPECT_TRUE(saw_failure);
    EXPECT_TRUE(reached_success);
  };

  expect_retryable([&](const auto& world, tess::DistanceFieldScratch& s) {
    using W = std::remove_cvref_t<decltype(world)>;
    return tess::build_distance_field<W, PassableTag>(world, goal, s, policy);
  });
  expect_retryable([&](const auto& world, tess::DistanceFieldScratch& s) {
    using W = std::remove_cvref_t<decltype(world)>;
    return tess::build_weighted_distance_field<W, WeightedMovement>(world, goal,
                                                                    s, policy);
  });
  expect_retryable([&](const auto& world, tess::DistanceFieldScratch& s) {
    using W = std::remove_cvref_t<decltype(world)>;
    return tess::build_bounded_weighted_distance_field<W, WeightedMovement, 4u>(
        world, goal, s, policy);
  });
  expect_retryable([&](const auto& world, tess::DistanceFieldScratch& s) {
    using W = std::remove_cvref_t<decltype(world)>;
    const auto box = tess::Box3{
        tess::Coord3{0, 0, 0},
        tess::ShapeTraits<typename W::shape_type>::size,
    };
    return tess::build_weighted_distance_field_in_box<W, WeightedMovement>(
        world, goal, box, s, policy, tess::AdjacentTransitions{});
  });
  expect_retryable([&](const auto& world, tess::DistanceFieldScratch& s) {
    using W = std::remove_cvref_t<decltype(world)>;
    tess::DistanceFieldProduct product;
    return tess::build_distance_field_product<W, PassableTag>(world, goals,
                                                              product, s);
  });
  expect_retryable([&](const auto& world, tess::DistanceFieldScratch& s) {
    using W = std::remove_cvref_t<decltype(world)>;
    tess::DistanceFieldProduct product;
    return tess::build_weighted_distance_field_product<W, WeightedMovement>(
        world, goals, product, s);
  });
}

// A sparse capture records each chunk's residency generation beside its
// content version, so `reserve` must cover both arrays for a reserved
// capture to stay allocation-free.
TEST(TessPathCache, ReservedDependenciesCaptureSparseChunksWithoutAllocating) {
  using World = tess::SparseResidentWorld<TopDown2D, Schema>;
  World world{tess::ResidencyConfig{World::page_byte_size * 4}};
  for (std::uint64_t key = 0; key < World::chunk_count; ++key) {
    static_cast<void>(world.ensure_resident(tess::ChunkKey{key}));
  }
  tess::ContentVersionDependencies dependencies;
  dependencies.reserve(World::chunk_count);
  {
    tess_test::ScopedAllocationCounter counter;
    for (std::uint64_t key = 0; key < World::chunk_count; ++key) {
      dependencies.add_chunk(world, tess::ChunkKey{key});
    }
    EXPECT_EQ(counter.count(), 0u);
  }
  EXPECT_EQ(dependencies.size(), World::chunk_count);
  EXPECT_TRUE(dependencies.is_valid(world));
}

// A product becomes replayable only once its whole dependency set is
// captured. Whichever allocation fails during a build, the abandoned product
// must not replay: a partial set would keep serving the route after an edit
// in a chunk that was never recorded.
TEST(TessPathCache, InterruptedProductBuildIsNotReplayable) {
  if (!tess_test::allocation_failure_injection_supported()) {
    GTEST_SKIP() << "allocation failure injection is unavailable with this "
                    "allocator/runtime configuration";
  }

  using World = tess::AlwaysResidentWorld<Mid2D, Schema>;
  World world;
  fill_passable(world, true);
  fill_cost(world, 1);
  // Crosses four chunks, so dependency storage grows more than once.
  constexpr auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{31, 0, 0}};
  constexpr auto waypoints = std::array{tess::Coord3{16, 0, 0}};

  const auto expect_unreplayable = [&](auto&& build, auto&& replay,
                                       auto make_product) {
    auto saw_failure = false;
    auto reached_success = false;
    for (std::size_t failure_index = 0; failure_index < 64; ++failure_index) {
      SCOPED_TRACE(failure_index);
      tess::PathScratch scratch;
      scratch.reserve_nodes(World::chunk_count * World::local_tile_count);
      auto product = make_product();
      auto threw = false;
      {
        tess_test::ScopedAllocationFailure failure{failure_index};
        try {
          static_cast<void>(build(scratch, product));
        } catch (const std::bad_alloc&) {
          threw = true;
        }
      }
      if (!threw) {
        reached_success = true;
        EXPECT_EQ(replay(product).status, tess::PathStatus::Found);
        break;
      }
      saw_failure = true;
      EXPECT_EQ(replay(product).status, tess::PathStatus::NotComputed);
    }
    EXPECT_TRUE(saw_failure);
    EXPECT_TRUE(reached_success);
  };

  expect_unreplayable(
      [&](tess::PathScratch& scratch, tess::WeightedRouteProduct& product) {
        return tess::build_weighted_route_product<World, WeightedMovement>(
            world, request, scratch, product);
      },
      [&](const tess::WeightedRouteProduct& product) {
        return tess::weighted_route_product_path(world, product);
      },
      [] { return tess::WeightedRouteProduct{}; });

  const auto replay_portal = [&](const tess::WeightedPortalRouteProduct& p) {
    return tess::weighted_portal_route_product_path(world, p);
  };
  const auto make_portal = [] { return tess::WeightedPortalRouteProduct{}; };
  using Portal = tess::WeightedPortalRouteProduct;
  expect_unreplayable(
      [&](tess::PathScratch& scratch, Portal& product) {
        return tess::build_weighted_portal_route_product<World,
                                                         WeightedMovement>(
            world, request, waypoints, scratch, product);
      },
      replay_portal, make_portal);
  expect_unreplayable(
      [&](tess::PathScratch& scratch, Portal& product) {
        tess::WeightedPortalSegmentCache cache;
        return tess::build_weighted_portal_route_product<World,
                                                         WeightedMovement>(
            world, request, waypoints, scratch, cache, product);
      },
      replay_portal, make_portal);
  expect_unreplayable(
      [&](tess::PathScratch& scratch, Portal& product) {
        return tess::build_weighted_chunk_portal_route_product<
            World, WeightedMovement>(world, request, scratch, product);
      },
      replay_portal, make_portal);
}

// Cap value 0 disables storage, matching the portal segment cache's budget
// semantics; it does not mean "unlimited".
TEST(TessPathCache, RouteCacheZeroCapsDisableStorage) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::UnitRouteCache cache;
  cache.set_caps(tess::UnitRouteCacheLimits{0, 0});

  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};
  for (int i = 0; i < 2; ++i) {
    const auto result = tess::cached_astar_path<decltype(world), PassableTag>(
        world, request, scratch, cache);
    ASSERT_EQ(result.status, tess::PathStatus::Found);
    EXPECT_GT(result.expanded_nodes, 0u);
  }

  const auto stats = cache.stats();
  EXPECT_EQ(stats.entries, 0u);
  EXPECT_EQ(stats.hits, 0u);
  EXPECT_EQ(stats.misses, 2u);
}

}  // namespace
