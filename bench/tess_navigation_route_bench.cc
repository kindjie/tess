#include <benchmark/benchmark.h>

#include <cstddef>
#include <cstdlib>
#include <memory>

#include "../tests/navigation_route_fixture.h"

namespace {

void BM_navigation_grid_route(benchmark::State& state, bool barriers) {
  tess_test::NavigationRouteFixture fixture(barriers);
  const auto expected = fixture.astar();
  std::shared_ptr<const tess::NavigationResult> result;
  for (auto _ : state) {
    result = fixture.route();
    benchmark::DoNotOptimize(result.get());
  }
  if (!result || result->outcome != tess::NavigationOutcome::Found ||
      result->proof != tess::NavigationProof::ExactSnapshot ||
      expected.status != tess::PathStatus::Found ||
      result->cost != (barriers ? 366u : 226u) ||
      result->route.size() + 1 != expected.path.size() ||
      result->route.size() != result->cost)
    std::abort();
  auto at = fixture.start;
  for (const auto& step : result->route) {
    if (step.from != at || step.connection || step.cost != 1 ||
        step.availability != tess::NavigationAvailability::Legal)
      std::abort();
    at = step.to;
  }
  if (at != fixture.goal) std::abort();
  state.counters["work_items"] = static_cast<double>(result->work_items);
}

BENCHMARK_CAPTURE(BM_navigation_grid_route, barriers, true)
    ->Name("lab/navigation/grid_route_striped_maze_256x96");
BENCHMARK_CAPTURE(BM_navigation_grid_route, open, false)
    ->Name("lab/navigation/grid_route_open_256x96");
}  // namespace
