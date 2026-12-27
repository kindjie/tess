#include <gtest/gtest.h>
#include <tess/tess.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <tuple>
#include <utility>
#include <vector>

#include "allocation_counter.h"

namespace {

using tess::LocalMoveDecisionStatus;

auto always_enter(const tess::LocalMoveRequest&, const tess::LocalMoveOption&)
    -> bool {
  return true;
}

TEST(TessLocalCoordination, PriorityClaimsContestedDestination) {
  const std::array requests{
      tess::LocalMoveRequest{.agent = 10,
                             .from = {0, 0, 0},
                             .priority = 1,
                             .option_offset = 0,
                             .option_count = 1},
      tess::LocalMoveRequest{.agent = 20,
                             .from = {2, 0, 0},
                             .priority = 2,
                             .option_offset = 1,
                             .option_count = 1},
  };
  const std::array options{
      tess::LocalMoveOption{.to = {1, 0, 0}},
      tess::LocalMoveOption{.to = {1, 0, 0}},
  };
  tess::LocalCoordinationScratch scratch;

  const auto result =
      tess::resolve_local_moves(requests, options, always_enter, scratch);

  EXPECT_EQ(result.status, tess::LocalCoordinationStatus::Partial);
  EXPECT_EQ(result.reserved_count, 1u);
  EXPECT_EQ(result.decisions[0].status, LocalMoveDecisionStatus::Wait);
  EXPECT_EQ(result.decisions[1].status, LocalMoveDecisionStatus::Reserved);
  ASSERT_EQ(result.congestion.size(), 1u);
  EXPECT_EQ(result.congestion[0].demand, 2u);
  EXPECT_EQ(result.congestion[0].reserved, 1u);
}

TEST(TessLocalCoordination, RankedAlternativeSpreadsContention) {
  const std::array requests{
      tess::LocalMoveRequest{.agent = 10,
                             .from = {0, 0, 0},
                             .priority = 1,
                             .option_offset = 0,
                             .option_count = 2},
      tess::LocalMoveRequest{.agent = 20,
                             .from = {2, 0, 0},
                             .priority = 1,
                             .option_offset = 2,
                             .option_count = 2},
  };
  const std::array options{
      tess::LocalMoveOption{.to = {1, 0, 0}, .preference = 0},
      tess::LocalMoveOption{.to = {0, 1, 0}, .preference = 5},
      tess::LocalMoveOption{.to = {1, 0, 0}, .preference = 0},
      tess::LocalMoveOption{.to = {2, 1, 0}, .preference = 5},
  };
  tess::LocalCoordinationScratch scratch;

  const auto result =
      tess::resolve_local_moves(requests, options, always_enter, scratch);

  EXPECT_EQ(result.status, tess::LocalCoordinationStatus::Complete);
  EXPECT_EQ(result.decisions[0].to, (tess::Coord3{1, 0, 0}));
  EXPECT_EQ(result.decisions[1].to, (tess::Coord3{2, 1, 0}));
}

TEST(TessLocalCoordination, CallerRejectsOccupiedOrIllegalOptions) {
  const std::array requests{
      tess::LocalMoveRequest{
          .agent = 7, .from = {0, 0, 0}, .option_offset = 0, .option_count = 2},
  };
  const std::array options{
      tess::LocalMoveOption{.to = {1, 0, 0}, .preference = 0},
      tess::LocalMoveOption{.to = {0, 1, 0}, .preference = 1},
  };
  tess::LocalCoordinationScratch scratch;

  const auto result = tess::resolve_local_moves(
      requests, options,
      [](const auto&, const auto& option) {
        return option.to != tess::Coord3{1, 0, 0};
      },
      scratch);

  EXPECT_EQ(result.status, tess::LocalCoordinationStatus::Complete);
  EXPECT_EQ(result.decisions[0].to, (tess::Coord3{0, 1, 0}));
  ASSERT_EQ(result.congestion.size(), 1u);
  EXPECT_EQ(result.congestion[0].coord, (tess::Coord3{0, 1, 0}));
}

TEST(TessLocalCoordination, DuplicateOptionsCountOneDemandPerRequest) {
  const std::array requests{
      tess::LocalMoveRequest{
          .agent = 7, .from = {0, 0, 0}, .option_offset = 0, .option_count = 2},
  };
  const std::array options{
      tess::LocalMoveOption{.to = {1, 0, 0}, .preference = 2},
      tess::LocalMoveOption{.to = {1, 0, 0}, .preference = 1},
  };
  tess::LocalCoordinationScratch scratch;

  const auto result =
      tess::resolve_local_moves(requests, options, always_enter, scratch);

  ASSERT_EQ(result.congestion.size(), 1u);
  EXPECT_EQ(result.congestion[0].coord, (tess::Coord3{1, 0, 0}));
  EXPECT_EQ(result.congestion[0].demand, 1u);
  EXPECT_EQ(result.congestion[0].reserved, 1u);
  EXPECT_EQ(result.decisions[0].preference, 1);
}

TEST(TessLocalCoordination, StableIdsMakeChoicesInputOrderInvariant) {
  const std::array ordered_requests{
      tess::LocalMoveRequest{
          .agent = 10, .option_offset = 0, .option_count = 1},
      tess::LocalMoveRequest{
          .agent = 20, .option_offset = 1, .option_count = 1},
  };
  const std::array reversed_requests{
      tess::LocalMoveRequest{
          .agent = 20, .option_offset = 1, .option_count = 1},
      tess::LocalMoveRequest{
          .agent = 10, .option_offset = 0, .option_count = 1},
  };
  const std::array options{
      tess::LocalMoveOption{.to = {1, 0, 0}},
      tess::LocalMoveOption{.to = {1, 0, 0}},
  };
  tess::LocalCoordinationScratch first_scratch;
  tess::LocalCoordinationScratch second_scratch;

  const auto first = tess::resolve_local_moves(ordered_requests, options,
                                               always_enter, first_scratch);
  const auto second = tess::resolve_local_moves(reversed_requests, options,
                                                always_enter, second_scratch);

  const auto first_winner =
      std::ranges::find_if(first.decisions, [](const auto& decision) {
        return decision.status == LocalMoveDecisionStatus::Reserved;
      });
  const auto second_winner =
      std::ranges::find_if(second.decisions, [](const auto& decision) {
        return decision.status == LocalMoveDecisionStatus::Reserved;
      });
  ASSERT_NE(first_winner, first.decisions.end());
  ASSERT_NE(second_winner, second.decisions.end());
  EXPECT_EQ(first_winner->agent, 10u);
  EXPECT_EQ(second_winner->agent, 10u);
}

TEST(TessLocalCoordination, RejectsInvalidRangesAndDuplicateIds) {
  const std::array options{tess::LocalMoveOption{.to = {1, 0, 0}}};
  const std::array invalid_range{
      tess::LocalMoveRequest{.agent = 1, .option_offset = 1, .option_count = 1},
  };
  const std::array duplicate_ids{
      tess::LocalMoveRequest{.agent = 1, .option_offset = 0, .option_count = 1},
      tess::LocalMoveRequest{.agent = 1, .option_offset = 0, .option_count = 1},
  };
  const std::array overlapping_ranges{
      tess::LocalMoveRequest{.agent = 1, .option_offset = 0, .option_count = 1},
      tess::LocalMoveRequest{.agent = 2, .option_offset = 0, .option_count = 1},
  };
  tess::LocalCoordinationScratch scratch;

  EXPECT_EQ(
      tess::resolve_local_moves(invalid_range, options, always_enter, scratch)
          .status,
      tess::LocalCoordinationStatus::InvalidInput);
  EXPECT_EQ(
      tess::resolve_local_moves(duplicate_ids, options, always_enter, scratch)
          .status,
      tess::LocalCoordinationStatus::InvalidInput);
  EXPECT_EQ(tess::resolve_local_moves(overlapping_ranges, options, always_enter,
                                      scratch)
                .status,
            tess::LocalCoordinationStatus::InvalidInput);
}

TEST(TessLocalCoordination, WarmResolutionDoesNotAllocate) {
  const std::array requests{
      tess::LocalMoveRequest{.agent = 1, .option_offset = 0, .option_count = 2},
      tess::LocalMoveRequest{.agent = 2, .option_offset = 2, .option_count = 2},
      tess::LocalMoveRequest{.agent = 3, .option_offset = 4, .option_count = 2},
  };
  const std::array options{
      tess::LocalMoveOption{.to = {1, 0, 0}},
      tess::LocalMoveOption{.to = {0, 1, 0}, .preference = 1},
      tess::LocalMoveOption{.to = {2, 0, 0}},
      tess::LocalMoveOption{.to = {2, 1, 0}, .preference = 1},
      tess::LocalMoveOption{.to = {3, 0, 0}},
      tess::LocalMoveOption{.to = {3, 1, 0}, .preference = 1},
  };
  tess::LocalCoordinationScratch scratch;
  scratch.reserve(requests.size(), options.size());
  (void)tess::resolve_local_moves(requests, options, always_enter, scratch);

  tess_test::ScopedAllocationCounter counter;
  for (int i = 0; i < 100; ++i) {
    const auto result =
        tess::resolve_local_moves(requests, options, always_enter, scratch);
    EXPECT_EQ(result.status, tess::LocalCoordinationStatus::Complete);
  }
  EXPECT_EQ(counter.count(), 0u);
}

// Reference resolver without any index: scan the granted moves for a claim and
// the requests for demand.
TEST(TessLocalCoordination, MatchesExhaustiveClaimScan) {
  auto state = std::uint32_t{1};
  const auto next = [&](std::uint32_t bound) {
    state = state * 1664525U + 1013904223U;
    return (state >> 16U) % bound;
  };
  const auto can_enter = [](const auto& request, const auto& option) {
    return (request.agent + static_cast<std::uint64_t>(option.to.x)) % 5 != 0;
  };
  tess::LocalCoordinationScratch scratch;
  for (int round = 0; round < 200; ++round) {
    auto requests = std::vector<tess::LocalMoveRequest>{};
    auto options = std::vector<tess::LocalMoveOption>{};
    const auto count = 1 + next(24);
    for (std::uint32_t i = 0; i < count; ++i) {
      const auto option_count = next(5);
      requests.push_back({.agent = (i * 7U) % 97U,
                          .from = {static_cast<std::int64_t>(i), 9, 0},
                          .priority = next(3),
                          .option_offset = options.size(),
                          .option_count = option_count});
      for (std::uint32_t j = 0; j < option_count; ++j) {
        options.push_back({.to = {next(4), next(3), next(2)},
                           .preference = static_cast<std::int32_t>(next(3))});
      }
    }
    const auto result =
        tess::resolve_local_moves(requests, options, can_enter, scratch);

    auto order = std::vector<std::size_t>(requests.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&](auto lhs, auto rhs) {
      return std::pair{~requests[lhs].priority, requests[lhs].agent} <
             std::pair{~requests[rhs].priority, requests[rhs].agent};
    });
    auto granted = std::vector<tess::Coord3>{};
    for (const auto index : order) {
      const auto& request = requests[index];
      const tess::LocalMoveOption* best = nullptr;
      for (std::size_t j = 0; j < request.option_count; ++j) {
        const auto& option = options[request.option_offset + j];
        const auto rank = [](const tess::LocalMoveOption& value) {
          return std::tuple{value.preference, value.to.x, value.to.y,
                            value.to.z};
        };
        if (can_enter(request, option) &&
            std::find(granted.begin(), granted.end(), option.to) ==
                granted.end() &&
            (best == nullptr || rank(option) < rank(*best))) {
          best = &option;
        }
      }
      const auto& decision = result.decisions[index];
      if (best == nullptr) {
        ASSERT_EQ(decision.status, LocalMoveDecisionStatus::Wait);
        continue;
      }
      ASSERT_EQ(decision.status, LocalMoveDecisionStatus::Reserved);
      ASSERT_EQ(decision.to, best->to);
      granted.push_back(best->to);
    }
    ASSERT_EQ(result.reserved_count, granted.size());
    for (const auto& entry : result.congestion) {
      const auto demand = std::count_if(
          requests.begin(), requests.end(), [&](const auto& request) {
            const auto first = options.begin() + static_cast<std::ptrdiff_t>(
                                                     request.option_offset);
            return std::any_of(
                first,
                first + static_cast<std::ptrdiff_t>(request.option_count),
                [&](const auto& option) {
                  return option.to == entry.coord && can_enter(request, option);
                });
          });
      ASSERT_EQ(entry.demand, static_cast<std::uint32_t>(demand));
      ASSERT_EQ(entry.reserved,
                std::count(granted.begin(), granted.end(), entry.coord));
    }
  }
}

}  // namespace
