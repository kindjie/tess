#include <gtest/gtest.h>
#include <tess/navigation/query.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "allocation_counter.h"

namespace {
using namespace tess;

TEST(Navigation, DirectGraphEdgeRejectsInvalidLookup) {
  NavigationGraph invalid(2, {{0, 1, 7, 1}, {0, 2, 8, 1}});
  ASSERT_FALSE(invalid.valid());
  // Fail deterministically on the invalid graph before probing absent storage.
  ASSERT_EQ(invalid.edge(0, 0, false).availability,
            NavigationAvailability::Invalid);
  NavigationGraph graph(2, {{0, 1, 7, 1}});
  for (const bool reverse : {false, true}) {
    EXPECT_EQ(graph.edge(2, 0, reverse).availability,
              NavigationAvailability::Invalid);
    EXPECT_EQ(graph.edge(0, 99, reverse).availability,
              NavigationAvailability::Invalid);
    EXPECT_EQ(graph.edge(1, 99, reverse).availability,
              NavigationAvailability::Invalid);
  }
  EXPECT_EQ(graph.edge(0, 0, false).id, 7u);
  EXPECT_EQ(graph.edge(1, 0, true).id, 7u);
  NavigationGraph empty(0, {});
  EXPECT_EQ(empty.edge(0, 0, false).availability,
            NavigationAvailability::Invalid);
}

TEST(Navigation, WholeJourneyAndParallelEdgeIdentity) {
  auto street = std::make_shared<NavigationGraph>(
      3, std::vector<NavigationLocalEdge>{{0, 1, 11, 10}, {0, 2, 12, 20}});
  auto room = std::make_shared<NavigationGraph>(
      3, std::vector<NavigationLocalEdge>{{0, 2, 21, 60}, {1, 2, 22, 10}});
  auto snapshot = std::make_shared<NavigationSnapshot>(
      std::vector<std::shared_ptr<const NavigationDomain>>{street, room},
      std::vector<NavigationConnection>{
          {street->location(1), room->location(0), 31, 0},
          {street->location(2), room->location(1), 32, 0},
          {street->location(2), room->location(1), 33, 50}});
  ASSERT_TRUE(snapshot->valid());
  NavigationQuery query(snapshot, street->location(0), room->location(2));
  while (query.state() == AsyncResultState::Pending) {
    auto step = query.advance({1});
    EXPECT_EQ(step.items_done, 1u);
  }
  ASSERT_EQ(query.state(), AsyncResultState::Ready);
  ASSERT_NE(query.result(), nullptr);
  EXPECT_EQ(query.result()->outcome, NavigationOutcome::Found);
  EXPECT_EQ(query.result()->cost, 30u);
  ASSERT_EQ(query.result()->route.size(), 3u);
  EXPECT_EQ(query.result()->route[1].id, 32u);
  EXPECT_TRUE(query.result()->route[1].connection);
  NavigationQuery guidance(snapshot, room->location(2));
  while (guidance.state() == AsyncResultState::Pending) guidance.advance({1});
  ASSERT_NE(guidance.result(), nullptr);
  auto value = guidance.result()->guidance_at(street->location(0));
  ASSERT_NE(value, nullptr);
  EXPECT_EQ(value->cost, 30u);
}

TEST(Navigation, ZeroCyclesAndRetainedSnapshot) {
  auto graph = std::make_shared<NavigationGraph>(
      3, std::vector<NavigationLocalEdge>{
             {0, 1, 1, 0}, {1, 0, 2, 0}, {1, 2, 3, 0}});
  auto snapshot = std::make_shared<NavigationSnapshot>(
      std::vector<std::shared_ptr<const NavigationDomain>>{graph});
  NavigationQuery query(snapshot, graph->location(0), graph->location(2));
  while (query.state() == AsyncResultState::Pending) query.advance({1});
  ASSERT_NE(query.result(), nullptr);
  EXPECT_EQ(query.result()->cost, 0u);
  EXPECT_EQ(query.result()->route.size(), 2u);
  auto replacement = std::make_shared<NavigationSnapshot>(
      std::vector<std::shared_ptr<const NavigationDomain>>{graph});
  EXPECT_FALSE(query.result()->current_for(replacement));
  EXPECT_TRUE(query.result()->current_for(snapshot));
}

TEST(Navigation, RefusalCancellationAndUnknownAreDistinct) {
  auto graph = std::make_shared<NavigationGraph>(
      3, std::vector<NavigationLocalEdge>{{0, 1, 1, 1}, {1, 2, 2, 1}});
  auto snapshot = std::make_shared<NavigationSnapshot>(
      std::vector<std::shared_ptr<const NavigationDomain>>{graph});
  NavigationQuery query(snapshot, graph->location(0), graph->location(2),
                        NavigationLimits{1, 4, 4});
  while (query.state() == AsyncResultState::Pending) query.advance({1});
  ASSERT_NE(query.result(), nullptr);
  EXPECT_EQ(query.result()->outcome, NavigationOutcome::CapacityExceeded);
  EXPECT_TRUE(query.result()->route.empty());
  NavigationQuery cancelled(snapshot, graph->location(0), graph->location(2));
  cancelled.cancel();
  EXPECT_EQ(cancelled.state(), AsyncResultState::Cancelled);
  EXPECT_EQ(cancelled.result(), nullptr);
}

TEST(Navigation, ChainSettlementsAndAllocationBound) {
  constexpr std::size_t length = 512;
  std::vector<NavigationLocalEdge> edges;
  for (std::uint64_t i = 0; i < length; ++i) edges.push_back({i, i + 1, i, 1});
  const auto graph = std::make_shared<NavigationGraph>(length + 1, edges);
  const auto snapshot = std::make_shared<NavigationSnapshot>(
      std::vector<std::shared_ptr<const NavigationDomain>>{graph});
  constexpr NavigationLimits limits{length + 1, 1, length};
  const auto run = [](NavigationQuery& query, std::size_t settlements,
                      std::size_t other_items, bool reverse) {
    ASSERT_EQ(query.advance({1}).items_done, 1u);
    // On this chain every reached label settles. A doubling can allocate
    // both dense arrays in one item. Reverse export gets one more such item.
    std::size_t doublings = 0;
    for (std::size_t capacity = 32; capacity < settlements; capacity *= 2)
      ++doublings;
    std::size_t allocating_items = 0;
    std::size_t peak = 0;
    while (query.state() == AsyncResultState::Pending) {
      tess_test::ScopedAllocationCounter counter;
      query.advance({1});
      if (counter.count() != 0) ++allocating_items;
      peak = std::max(peak, counter.count());
    }
    ASSERT_NE(query.result(), nullptr);
    ASSERT_EQ(query.result()->outcome, NavigationOutcome::Found);
    EXPECT_EQ(query.result()->work_items - other_items, settlements);
    EXPECT_LE(allocating_items, doublings + (reverse ? 1u : 0u));
#if defined(_MSC_VER) && defined(_ITERATOR_DEBUG_LEVEL) && \
    _ITERATOR_DEBUG_LEVEL != 0
    EXPECT_LE(peak, 3u);  // Checked iterators can allocate a vector proxy.
#else
    EXPECT_LE(peak, 2u);
#endif
  };
  for (const std::size_t n : {0u, 8u, 31u, 32u, 63u, 64u, 512u}) {
    NavigationQuery query(snapshot, graph->location(0), graph->location(n),
                          limits);
    // Init, seed + exit, n edges + exits, n appends, swaps, two exits, publish.
    run(query, n + 1, 6 + 3 * n + n / 2, false);
    ASSERT_NE(query.result(), nullptr);
    EXPECT_EQ(query.result()->route.size(), n);
  }
  NavigationQuery reverse(snapshot, graph->location(length), limits);
  // Init, seed + exit, edges, degree exits, empty pop, exports + exit, publish.
  run(reverse, length + 1, 6 + length + 2 * (length + 1), true);
  ASSERT_NE(reverse.result(), nullptr);
  EXPECT_EQ(reverse.result()->guidance.size(), length + 1);
}

TEST(Navigation, ShortSearchStorageIsIndependentOfGraphSize) {
  const auto init_bytes = [](NavigationQuery& query) {
    tess_test::ScopedAllocationCounter counter;
    query.advance({1});
    return counter.bytes();
  };
  for (const auto nodes : {17u, 65536u}) {
    std::vector<NavigationLocalEdge> edges;
    for (std::uint64_t i = 0; i < 16; ++i) edges.push_back({i, i + 1, i, 1});
    const auto graph =
        std::make_shared<NavigationGraph>(nodes, std::move(edges));
    const auto snapshot = std::make_shared<NavigationSnapshot>(
        std::vector<std::shared_ptr<const NavigationDomain>>{graph});
    const auto start = graph->location(0);
    const auto goal = graph->location(16);
    // Hold frontier and route reservations constant across both queries.
    NavigationQuery defaults(snapshot, start, goal);
    NavigationQuery fitted(snapshot, start, goal, {.max_nodes = 32});
    EXPECT_EQ(init_bytes(defaults), init_bytes(fitted));
    NavigationQuery reverse(snapshot, goal);
    init_bytes(reverse);
    std::size_t bytes = 0;
    {
      tess_test::ScopedAllocationCounter counter;
      while (reverse.state() == AsyncResultState::Pending) reverse.advance({1});
      bytes = counter.bytes();
    }
    ASSERT_NE(reverse.result(), nullptr);
    ASSERT_EQ(reverse.result()->guidance.size(), 17u);
    EXPECT_GE(bytes, reverse.result()->payload_bytes());
    EXPECT_LT(bytes, 4096u);
  }
}
}  // namespace
