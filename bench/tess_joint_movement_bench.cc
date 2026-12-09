#include <benchmark/benchmark.h>
#include <tess/tess.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <span>
#include <vector>

// `lab/` family: exploratory measurements with no threshold targets and no
// baseline collection (the threshold jobs filter by family prefix). These
// answer the screening study's open cost question — what joint admission
// costs at colony scale — without joining the calibrated gate set.

namespace {

struct PassableTag {};
struct CostTag {};
struct OccupancyTag {};
struct ReservationTag {};

using Colony2D =
    tess::Shape<tess::Extent3{128, 128, 1}, tess::Extent3{16, 16, 1}>;
using Schema = tess::FieldSchema<
    tess::Field<PassableTag, bool>, tess::Field<CostTag, std::uint32_t>,
    tess::Field<OccupancyTag, bool>, tess::Field<ReservationTag, bool>>;
using World = tess::AlwaysResidentWorld<Colony2D, Schema>;

template <typename WorldT>
void fill_world(WorldT& world) {
  for (auto& page : world.chunks()) {
    auto passable = page.template field_span<PassableTag>();
    auto cost = page.template field_span<CostTag>();
    for (std::size_t i = 0; i < passable.size(); ++i) {
      passable[i] = true;
      cost[i] = 1u;
    }
  }
}

template <typename WorldT>
void add_agent(WorldT& world, std::vector<tess::PathAgentState>& agents,
               tess::PathAgentRoutes& routes, std::vector<tess::Coord3> route) {
  tess::PathAgentState agent;
  agent.position = route.front();
  agent.goal = route.back();
  agent.has_goal = true;
  agent.last_result = tess::PathStatus::Found;
  agent.phase = tess::PathAgentPhase::Following;
  world.template field<OccupancyTag>(agent.position) = true;
  agents.push_back(agent);
  routes.routes.push_back(std::move(route));
}

// Steady state: head-on pairs under Forbid re-run the whole admission
// pipeline every call (validation, occupant index, chain fixpoint, cycle
// walk, policy denial) without changing world or agent state — occupancy
// failures retain the Found route, so every agent stays eligible.
void BM_joint_headon_denied(benchmark::State& state) {
  const auto pair_count = static_cast<std::size_t>(state.range(0));
  World world;
  fill_world(world);
  std::vector<tess::PathAgentState> agents;
  tess::PathAgentRoutes routes;
  for (std::size_t pair = 0; pair < pair_count; ++pair) {
    const auto x = static_cast<std::int64_t>(2 * (pair % 60) + 2);
    const auto y = static_cast<std::int64_t>(pair / 60 + 1);
    add_agent(world, agents, routes, {{x, y, 0}, {x + 1, y, 0}});
    add_agent(world, agents, routes, {{x + 1, y, 0}, {x, y, 0}});
  }
  tess::JointMoveScratch scratch;
  scratch.reserve(agents.size());
  tess::JointMoveStats stats;
  for (auto _ : state) {
    stats = tess::advance_path_agents_with_joint_movement<
        World, PassableTag, OccupancyTag, ReservationTag>(
        world, std::span<tess::PathAgentState>(agents), routes, scratch);
    // Use a copy for the read/write barrier and keep the checked value.
    benchmark::DoNotOptimize(std::size_t{stats.swaps_denied});
    benchmark::ClobberMemory();
  }
  if (stats.swaps_denied != pair_count) {
    state.SkipWithError("expected every pair to be denied");
  }
  state.counters["agents"] = static_cast<double>(agents.size());
}

// Chains admitted end to end. Movement changes state, so each iteration
// rebuilds agent positions and occupancy before advancing; the reset is O(n)
// writes and is included in the measured time, which this lab entry accepts
// in exchange for exercising the apply path.
void BM_joint_chain_reset(benchmark::State& state) {
  const auto agent_count = static_cast<std::size_t>(state.range(0));
  const auto per_row = std::size_t{100};
  World world;
  fill_world(world);
  std::vector<tess::PathAgentState> agents;
  tess::PathAgentRoutes routes;
  for (std::size_t i = 0; i < agent_count; ++i) {
    const auto x = static_cast<std::int64_t>(i % per_row + 1);
    const auto y = static_cast<std::int64_t>(i / per_row + 1);
    add_agent(world, agents, routes, {{x, y, 0}, {x + 1, y, 0}, {x + 2, y, 0}});
  }
  tess::JointMoveScratch scratch;
  scratch.reserve(agents.size());
  tess::JointMoveStats stats;
  for (auto _ : state) {
    for (std::size_t i = 0; i < agents.size(); ++i) {
      auto& agent = agents[i];
      world.field<OccupancyTag>(agent.position) = false;
      agent.position = routes.routes[i].front();
      agent.path_index = 0;
      agent.last_result = tess::PathStatus::Found;
      agent.phase = tess::PathAgentPhase::Following;
      agent.has_goal = true;
      world.field<OccupancyTag>(agent.position) = true;
    }
    stats = tess::advance_path_agents_with_joint_movement<
        World, PassableTag, OccupancyTag, ReservationTag>(
        world, std::span<tess::PathAgentState>(agents), routes, scratch);
    benchmark::DoNotOptimize(std::size_t{stats.frame.advanced});
    benchmark::ClobberMemory();
  }
  if (stats.frame.advanced != agent_count) {
    state.SkipWithError("expected every agent to advance");
  }
  state.counters["agents"] = static_cast<double>(agent_count);
}

void bench_check(bool condition, const char* message) {
  if (!condition) {
    std::fprintf(stderr, "joint movement scaling check failed: %s\n", message);
    std::abort();
  }
}

template <typename Shape>
void run_joint_scaling(benchmark::State& state,
                       std::span<const tess::Coord3> sources,
                       std::size_t expected_chained) {
  using WorldT = tess::AlwaysResidentWorld<Shape, Schema>;
  auto world = std::make_unique<WorldT>();
  fill_world(*world);
  std::vector<tess::PathAgentState> agents;
  tess::PathAgentRoutes routes;
  for (const auto p : sources) {
    add_agent(*world, agents, routes, {p, {p.x + 1, p.y, p.z}});
  }
  const auto initial = agents;
  tess::JointMoveScratch scratch;
  scratch.reserve(agents.size());
  tess::JointMoveStats stats;
  for (auto _ : state) {
    state.PauseTiming();
    for (const auto& agent : agents) {
      world->template field<OccupancyTag>(agent.position) = false;
    }
    agents = initial;
    for (const auto& agent : agents) {
      world->template field<OccupancyTag>(agent.position) = true;
    }
    state.ResumeTiming();
    stats = tess::advance_path_agents_with_joint_movement<
        WorldT, PassableTag, OccupancyTag, ReservationTag>(
        *world, std::span<tess::PathAgentState>(agents), routes, scratch);
    benchmark::DoNotOptimize(std::size_t{stats.frame.advanced});
    benchmark::ClobberMemory();
  }
  bench_check(stats.frame.advanced == sources.size(), "agents did not advance");
  bench_check(stats.chained == expected_chained, "unexpected chain admissions");
  for (std::size_t i = 0; i < agents.size(); ++i) {
    const auto dest = routes.routes[i].back();
    bench_check(
        agents[i].position == dest && world->template field<OccupancyTag>(dest),
        "destination was not occupied");
  }
  state.counters["agents"] = static_cast<double>(agents.size());
}

void BM_joint_scattered_shuffled(benchmark::State& state) {
  using Shape =
      tess::Shape<tess::Extent3{1024, 1024, 1}, tess::Extent3{32, 32, 1}>;
  const auto count = static_cast<std::int64_t>(state.range(0));
  const auto width = count == 4096 ? 64 : 128;
  std::vector<tess::Coord3> sources;
  std::mt19937 random(7351);
  // One source per 4x4 cell, with its own free destination. Shuffle the
  // span independently of the key order to exercise sorting and claims.
  for (std::int64_t i = 0; i < count; ++i) {
    const auto x = 4 * (i % width) + static_cast<std::int64_t>(random() % 3);
    const auto y = 4 * (i / width) + static_cast<std::int64_t>(random() % 4);
    sources.push_back({x, y, 0});
  }
  std::shuffle(sources.begin(), sources.end(), random);
  run_joint_scaling<Shape>(state, sources, 0);
}

void BM_joint_single_file_tail_first(benchmark::State& state) {
  using Shape =
      tess::Shape<tess::Extent3{32768, 8, 1}, tess::Extent3{1024, 8, 1}>;
  const auto count = static_cast<std::int64_t>(state.range(0));
  std::vector<tess::Coord3> sources;
  for (std::int64_t i = 0; i < count; ++i) {
    sources.push_back({i, 0, 0});
  }
  run_joint_scaling<Shape>(state, sources, sources.size() - 1);
}

BENCHMARK(BM_joint_headon_denied)
    ->Name("lab/joint_headon_denied_128x128")
    ->Arg(64)
    ->Arg(256)
    ->Arg(512);
BENCHMARK(BM_joint_chain_reset)
    ->Name("lab/joint_chain_reset_128x128")
    ->Arg(128)
    ->Arg(512)
    ->Arg(1024);
BENCHMARK(BM_joint_scattered_shuffled)
    ->Name("lab/joint_scattered_shuffled_1024x1024")
    ->Arg(4096)
    ->Arg(16384);
BENCHMARK(BM_joint_single_file_tail_first)
    ->Name("lab/joint_single_file_tail_first_32768x8")
    ->Arg(4096)
    ->Arg(16384);

}  // namespace
