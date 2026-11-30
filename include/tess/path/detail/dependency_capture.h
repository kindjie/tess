#pragma once

#ifndef TESS_PATH_PATH_H_INCLUDED
#error "Include <tess/path/path.h> instead of this internal detail header."
#endif

// Dependency capture for route and portal products and cached portal
// segments, kept out of path.h for its token budget. Bare detail fragment:
// included by path.h from inside namespace tess, after
// ContentVersionDependencies, never directly.

namespace detail {

// Captures what replaying a found regular-step path depends on: every chunk
// the path enters, plus the chunks of the clearance tiles read by each
// diagonal step that crosses a chunk boundary (a diagonal inside one chunk
// reads both clearance tiles from that chunk). The clearance tiles come from
// the same candidate enumeration the search and the field-product collector
// use. Work is bounded by the path's chunk crossings times its distinct
// chunks; it never scales with the world.
template <typename World, typename Class>
void capture_path_dependencies(const World& world, std::span<const Coord3> path,
                               ContentVersionDependencies& dependencies) {
  using Shape = typename World::shape_type;
  using Steps = typename ResolvedTransitionModel<World, Class>::step_policy;
  const auto key_of = [](Coord3 coord) {
    return chunk_key<Shape>(chunk_coord<Shape>(coord));
  };
  [[maybe_unused]] auto from = Coord3{};
  auto from_key = ChunkKey{};
  auto first = true;
  for (const auto to : path) {
    const auto key = key_of(to);
    if (first || key != from_key) {
      dependencies.add_chunk(world, key);
      if constexpr (!std::is_same_v<Steps, movement::DefaultSteps>) {
        if (!first) {
          for_each_regular_candidate<Shape, Steps>(
              from, [&](RegularTransitionCandidate candidate) {
                if (candidate.to == to && candidate.clearance_count != 0) {
                  dependencies.add_chunk(world, key_of(candidate.clearance_a));
                  dependencies.add_chunk(world, key_of(candidate.clearance_b));
                }
              });
        }
      }
      from_key = key;
      first = false;
    }
    from = to;
  }
}

// Failure-dependency capture shared by the route/portal product builders.
// NoPath and CostOverflow depend on world content the search may never have
// touched (an
// opening edit lands on an impassable tile; fast-path early-outs sample
// barriers far from any expanded node), so precise capture is impractical:
// depend on every chunk, making any edit invalidate the replay instead of it
// repeating a stale failure forever. InvalidStart/InvalidGoal depend only on
// the offending tiles; an out-of-bounds tile contributes nothing (bounds are
// compile-time), which can leave the set empty -- the product is then
// permanently invalid and callers rebuild, paying only the cheap bounds
// rejection.
template <typename Shape, typename World>
void capture_failure_dependencies(const World& world, PathRequest request,
                                  PathStatus status,
                                  ContentVersionDependencies& dependencies) {
  if (status == PathStatus::NoPath || status == PathStatus::NoCandidate ||
      status == PathStatus::CostOverflow) {
    dependencies.capture_all(world);
    return;
  }
  if (contains<Shape>(request.start)) {
    dependencies.add_chunk(world,
                           chunk_key<Shape>(tile_key<Shape>(request.start)));
  }
  if (contains<Shape>(request.goal)) {
    dependencies.add_chunk(world,
                           chunk_key<Shape>(tile_key<Shape>(request.goal)));
  }
}

}  // namespace detail
