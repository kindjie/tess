// Budget-bounded sparse residency: a large world where only touched chunks
// materialize, and a path query that reports Indeterminate until the missing
// chunk is streamed in. Self-checking: returns nonzero on any failed check.

#include <tess/core/config.h>
#include <tess/pathfinding.h>
#include <tess/sim/schedule.h>

#include <cstdint>
#include <exception>
#include <iostream>

namespace {

struct PassableTag {};

using Schema = tess::FieldSchema<tess::Field<PassableTag, std::uint8_t>>;

// Act 1: field storage. 1,024 chunks dense vs a 16-page budget.
using HugeShape = tess::Shape<tess::Extent3{1024, 1024}, tess::Extent3{32, 32}>;
using HugeSparse = tess::SparseResidentWorld<HugeShape, Schema>;
using HugeDense = tess::AlwaysResidentWorld<HugeShape, Schema>;

auto stay_within_budget() -> bool {
  // [sparse-budget]
  constexpr auto budget = 16 * HugeSparse::page_byte_size;
  HugeSparse world{tess::ResidencyConfig{budget}};  // Materializes no chunks.

  for (std::uint64_t key = 0; key < 64; ++key) {
    (void)world.ensure_resident(tess::ChunkKey{key});  // LRU-evicts at cap.
  }

  static_assert(HugeDense::storage_byte_size == 64 * budget);
  const auto ok = world.resident_byte_size() <= world.byte_budget();
  // [sparse-budget]

  std::cout << "dense bytes: " << HugeDense::storage_byte_size
            << ", resident bytes: " << world.resident_byte_size() << "\n";
  return ok && world.resident_count() == world.capacity();
}

// Act 2: streaming. Three chunks in a row; the bridge chunk is missing.
using StreamShape = tess::Shape<tess::Extent3{96, 32}, tess::Extent3{32, 32}>;
using StreamWorld = tess::SparseResidentWorld<StreamShape, Schema>;

void open_row(StreamWorld& world, std::int64_t from_x, std::int64_t to_x) {
  for (std::int64_t x = from_x; x <= to_x; ++x) {
    world.field<PassableTag>(tess::Coord2{x, 0}) = 1;
  }
}

auto stream_the_bridge() -> bool {
  StreamWorld world{tess::ResidencyConfig{3 * StreamWorld::page_byte_size}};
  (void)world.ensure_resident(tess::ChunkKey{0});
  (void)world.ensure_resident(tess::ChunkKey{2});
  open_row(world, 0, 31);
  open_row(world, 64, 95);
  const auto request =
      tess::PathRequest{tess::Coord2{0, 0}, tess::Coord2{95, 0}};

  // [sparse-indeterminate]
  tess::PathScratch scratch;
  const auto pending = tess::astar_path<StreamWorld, PassableTag>(
      world, request, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
  // pending.status == PathStatus::Indeterminate: a non-resident chunk was
  // skipped, so failure is not proven -- materialize the chunk and retry.

  (void)world.ensure_resident(tess::ChunkKey{1});
  open_row(world, 32, 63);
  const auto found = tess::astar_path<StreamWorld, PassableTag>(
      world, request, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
  // [sparse-indeterminate]

  return pending.status == tess::PathStatus::Indeterminate &&
         found.status == tess::PathStatus::Found && found.cost == 95;
}

// Act 3: edits during simulation. Queued operations are dense-only, so a
// sparse world writes directly, marks the edit, and reports its dirty bits to
// the schedule itself; the region graph is the sparse variant.
constexpr auto kTerrainDirty = tess::DirtyMask{1u << 0u};

struct WallTask {
  StreamWorld* world = nullptr;
  tess::ChunkKey* edited = nullptr;

  auto operator()(const tess::ScheduleTaskContext&)
      -> tess::ScheduleTaskResult {
    // [sparse-edit-task]
    const auto wall = tess::Coord3{40, 0, 0};
    const auto key =
        tess::chunk_key<StreamShape>(tess::chunk_coord<StreamShape>(wall));
    (void)world->ensure_resident(key);  // field() requires a resident chunk.
    world->field<PassableTag>(wall) = 0;
    world->mark_topology_dirty(key, kTerrainDirty,
                               tess::Box3{wall, tess::Extent3{1, 1, 1}});
    *edited = key;
    // World dirty bits do not wake the schedule; the task result does.
    return {.dirty_mask = kTerrainDirty};
    // [sparse-edit-task]
  }
};

struct SparseTopologyTask {
  const StreamWorld* world = nullptr;
  tess::SparseRegionGraph* graph = nullptr;
  const tess::ChunkKey* edited = nullptr;
  bool ok = false;

  auto operator()(const tess::ScheduleTaskContext&)
      -> tess::ScheduleTaskResult {
    // [sparse-edit-topology]
    tess::LocalTopologyScratch scratch;
    const tess::ChunkKey dirty[] = {*edited};
    const auto result = tess::update_region_graph<StreamWorld, PassableTag>(
        *world, scratch, *graph, dirty);
    // [sparse-edit-topology]
    ok = result.status == tess::TopologyStatus::Built;
    return {};
  }
};

auto edit_during_simulation() -> bool {
  StreamWorld world{tess::ResidencyConfig{3 * StreamWorld::page_byte_size}};
  for (std::uint64_t key = 0; key < 3; ++key) {
    (void)world.ensure_resident(tess::ChunkKey{key});
  }
  open_row(world, 0, 95);
  tess::LocalTopologyScratch scratch;
  tess::SparseRegionGraph graph;
  (void)tess::build_region_graph<StreamWorld, PassableTag>(world, scratch,
                                                           graph);

  tess::ChunkKey edited{};
  WallTask wall_task{&world, &edited};
  SparseTopologyTask topology_task{&world, &graph, &edited};
  tess::Schedule schedule;
  schedule.add_task(
      {"wall", tess::SimPhase::PreUpdate, tess::Cadence::every_tick()},
      wall_task);
  schedule.add_task({"topology", tess::SimPhase::Topology,
                     tess::Cadence::on_dirty(kTerrainDirty)},
                    topology_task);
  schedule.seal();
  tess::SimClock clock;
  tess::FixedStepAccumulator accumulator(20, 8);
  tess::run_schedule_frame(schedule, clock, accumulator, 1.0 / 20.0,
                           tess::SimTimeControl{tess::SimSpeed::Speed1x});

  const auto request =
      tess::PathRequest{tess::Coord2{0, 0}, tess::Coord2{95, 0}};
  tess::RegionGraphScratch precheck_scratch;
  const auto walled =
      tess::precheck_path<PassableTag>(graph, world, request, precheck_scratch);

  // [sparse-residency-change]
  // A residency change also stales the graph. update_region_graph detects it
  // and rebuilds from the resident set, so call it after streaming too.
  (void)world.evict(tess::ChunkKey{2});
  const auto stale = !tess::is_region_graph_fresh(world, graph);
  (void)tess::update_region_graph<StreamWorld, PassableTag>(world, scratch,
                                                            graph, {});
  // [sparse-residency-change]

  return topology_task.ok && walled == tess::PrecheckStatus::Unreachable &&
         stale && tess::is_region_graph_fresh(world, graph);
}

}  // namespace

int main() {
#if TESS_HAS_EXCEPTIONS
  try {
#endif
    if (!stay_within_budget() || !stream_the_bridge() ||
        !edit_during_simulation()) {
      std::cerr << "sparse_stream example failed\n";
      return 1;
    }
#if TESS_HAS_EXCEPTIONS
  } catch (const std::exception& error) {
    std::cerr << "sparse_stream example failed: " << error.what() << "\n";
    return 1;
  }
#endif
  return 0;
}
