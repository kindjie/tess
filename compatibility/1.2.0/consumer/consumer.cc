// Immutable 1.2.0 compatibility consumer for the installed tess::tess target.
// Carries forward the core and supplementary ECS/simulation coverage of 1.1.0.
// Uses stable headers only and returns nonzero on a failed contract.
#include <tess/core/shape.h>
#include <tess/diagnostics/diagnostics.h>
#include <tess/ecs/adapter.h>
#include <tess/ecs/entity_handle.h>
#include <tess/path/path.h>
#include <tess/path/path_runtime.h>
#include <tess/path/request.h>
#include <tess/sim/delta_frame.h>
#include <tess/sim/event_stream.h>
#include <tess/sim/movement.h>
#include <tess/sim/path_agent.h>
#include <tess/sim/path_agent_tick.h>
#include <tess/sim/schedule.h>
#include <tess/sim/time.h>
#include <tess/storage/chunk_page.h>
#include <tess/storage/metadata_types.h>
#include <tess/storage/sparse_world.h>
#include <tess/storage/world.h>
#include <tess/tess.h>
#include <tess/topology/movement_class.h>
#include <tess/topology/transition_provider.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
namespace core {

int failures = 0;
#define CHECK(cond, msg)                                \
  do {                                                  \
    if (!(cond)) {                                      \
      ++failures;                                       \
      std::printf("FAIL line %d: %s\n", __LINE__, msg); \
    }                                                   \
  } while (0)

struct PassableTag {};
struct CostTag {};
using Schema = tess::FieldSchema<tess::Field<PassableTag, bool>,
                                 tess::Field<CostTag, std::uint8_t>>;
using Shape = tess::Shape<tess::Extent3{32, 32, 1}, tess::Extent3{16, 16, 1}>;
using World = tess::AlwaysResidentWorld<Shape, Schema>;
using Traveler =
    tess::movement::MovementClass<tess::movement::Field<PassableTag>,
                                  tess::movement::FieldCost<CostTag>>;

// The snapshot's name inventory records the bare spelling `OverlayCost`
// and nothing else, so it cannot tell a compatible change from an
// incompatible one that keeps the name. These declarations pin the
// namespace, the template arity, and the operand order; the checks in
// main() pin the semantics.
struct TerrainTag {};
struct SurchargeTag {};
using PricedSchema = tess::FieldSchema<tess::Field<PassableTag, bool>,
                                       tess::Field<TerrainTag, std::uint8_t>,
                                       tess::Field<SurchargeTag, std::uint8_t>>;
using PricedWorld = tess::AlwaysResidentWorld<Shape, PricedSchema>;
using PricedCost =
    tess::movement::OverlayCost<tess::movement::FieldCost<TerrainTag>,
                                tess::movement::FieldCost<SurchargeTag>>;
using Priced = tess::movement::MovementClass<
    tess::movement::AllOf<tess::movement::Field<PassableTag>,
                          tess::movement::NotZero<TerrainTag>>,
    PricedCost>;
using SaturatedCost =
    tess::movement::OverlayCost<tess::movement::ConstantCost<0xFFFFFF00U>,
                                tess::movement::ConstantCost<0x00000400U>>;
// Deliberately omits the NotZero<TerrainTag> term that `Priced` carries,
// so absorption is the only thing that can close a zero-terrain tile.
// This is a probe for observing that, not a recipe: without the term,
// region labelling would disagree with the weighted search.
using AbsorbOnly =
    tess::movement::MovementClass<tess::movement::Field<PassableTag>,
                                  PricedCost>;

void check_exact_key_routes(World& world) {
  tess::UnitRouteCache cache;
  CHECK(cache.staleness() == tess::UnitRouteStaleness::WholeWorldExact,
        "whole-world exact remains the default");
  cache.set_staleness(tess::UnitRouteStaleness::WholeWorldExactKeyOnly);
  CHECK(cache.staleness() == tess::UnitRouteStaleness::WholeWorldExactKeyOnly,
        "exact-key-only mode can be selected");
  (void)cache.refresh_if_world_changed(world);
  tess::PathScratch scratch;
  const tess::PathRequest seed{{2, 2, 0}, {10, 2, 0}};
  const tess::PathRequest suffix{{4, 2, 0}, {10, 2, 0}};
  const auto search = [&](tess::PathRequest request) {
    return tess::cached_astar_path<World, PassableTag>(world, request, scratch,
                                                       cache);
  };
  const auto seeded = search(seed);
  CHECK(seeded.status == tess::PathStatus::Found &&
            std::find(seeded.path.begin(), seeded.path.end(), suffix.start) !=
                seeded.path.end(),
        "the first route contains the second request's start");
  const auto before = cache.stats();
  const auto served = search(suffix);
  tess::PathScratch fresh_scratch;
  const auto fresh =
      tess::astar_path<World, PassableTag>(world, suffix, fresh_scratch);
  CHECK(served.status == tess::PathStatus::Found &&
            served.status == fresh.status && served.cost == fresh.cost &&
            std::equal(served.path.begin(), served.path.end(),
                       fresh.path.begin(), fresh.path.end()),
        "the exact-key-only route matches a fresh search");
  const auto after = cache.stats();
  CHECK(after.suffix_hits == before.suffix_hits &&
            after.misses == before.misses + 1,
        "a different start with the same goal misses the cache");
  CHECK(search(suffix).status == tess::PathStatus::Found &&
            cache.stats().hits == after.hits + 1,
        "repeating the same request hits the cache");
}

void run() {
  World world;
  for (auto& page : world.chunks()) {
    auto open = page.template field_span<PassableTag>();
    auto cost = page.template field_span<CostTag>();
    for (std::size_t i = 0; i < open.size(); ++i) {
      open[i] = true;
      cost[i] = 1;
    }
  }
  check_exact_key_routes(world);

  // Versioned edit + plain A* through the stable entry point.
  world.field<PassableTag>(tess::Coord3{16, 10, 0}) = false;
  world.mark_content_changed(
      tess::chunk_key<Shape>(tess::chunk_coord<Shape>({16, 10, 0})));
  tess::PathScratch scratch;
  const auto direct = tess::astar_path<World, PassableTag>(
      world, tess::PathRequest{{2, 10, 0}, {30, 10, 0}}, scratch,
      tess::MissingChunkPolicy::ReportIndeterminate);
  CHECK(direct.status == tess::PathStatus::Found, "stable astar_path");

  // Weighted movement class over the cost field.
  const auto weighted = tess::astar_path<World, Traveler>(
      world, tess::PathRequest{{2, 2, 0}, {30, 30, 0}}, scratch,
      tess::MissingChunkPolicy::ReportIndeterminate);
  CHECK(weighted.status == tess::PathStatus::Found, "movement-class path");

  // Distance-field product + stamped read.
  tess::GoalSet goals;
  goals.add(tess::Coord3{5, 5, 0});
  tess::DistanceFieldScratch field_scratch;
  tess::DistanceFieldProduct product;
  const auto built = tess::build_distance_field_product<World, PassableTag>(
      world, goals, product, field_scratch);
  CHECK(built.status == tess::PathStatus::Found, "field product builds");
  CHECK(product.is_valid(world), "product validates");
  CHECK(product.distance_at<World>(tess::Coord3{5, 8, 0}) == 3,
        "product distance");

  // Route cache under the documented baseline-then-edit contract:
  // baseline refresh, seed an entry, version-mark an edit that closes
  // a tile on the returned route, refresh, and require the served
  // route to reflect the edit -- the direct-adopter contract the RC-1
  // evaluation surfaced (F2/F7).
  tess::UnitRouteCache cache;
  (void)cache.refresh_if_world_changed(world);
  const tess::PathRequest cached_request{{2, 20, 0}, {30, 20, 0}};
  const auto cached = tess::cached_astar_path<World, PassableTag>(
      world, cached_request, scratch, cache,
      tess::MissingChunkPolicy::ReportIndeterminate);
  CHECK(cached.status == tess::PathStatus::Found, "cached path seeds");
  CHECK(cached.path.size() > 2, "seeded route long enough to cut");
  const auto cut = cached.path[cached.path.size() / 2];
  world.field<PassableTag>(cut) = false;
  world.mark_content_changed(
      tess::chunk_key<Shape>(tess::chunk_coord<Shape>(cut)));
  CHECK(cache.refresh_if_world_changed(world),
        "refresh detects the version-marked edit");
  const auto rerouted = tess::cached_astar_path<World, PassableTag>(
      world, cached_request, scratch, cache,
      tess::MissingChunkPolicy::ReportIndeterminate);
  CHECK(rerouted.status == tess::PathStatus::Found, "reroute exists");
  bool avoids_cut = true;
  for (const auto step : rerouted.path) {
    if (step.x == cut.x && step.y == cut.y) avoids_cut = false;
  }
  CHECK(avoids_cut, "served route reflects the post-edit world");

  // OverlayCost: additive, saturating, and absorbing on a zero base.
  // The absorbing leg is the one that matters -- an overlay must never
  // make impassable ground enterable -- so it is checked twice: once on
  // the expression, and once through a search whose passability term is
  // satisfied on the tile, where only absorption can reject it.
  PricedWorld priced;
  for (auto& page : priced.chunks()) {
    auto open = page.template field_span<PassableTag>();
    auto terrain = page.template field_span<TerrainTag>();
    auto surcharge = page.template field_span<SurchargeTag>();
    for (std::size_t i = 0; i < open.size(); ++i) {
      open[i] = true;
      terrain[i] = 1;
      surcharge[i] = 0;
    }
  }
  const tess::Coord3 wall{16, 4, 0};
  // Off the corridor the traversal check below searches, deliberately.
  // A priced tile on that corridor gives the search a second reason to
  // leave the straight route, and the wall-crossing and wall-avoiding
  // detours can then cost the same -- letting a tie-break decide a
  // check that is supposed to be deciding absorption.
  const tess::Coord3 tolled{20, 20, 0};
  priced.field<TerrainTag>(wall) = 0;
  // Deliberately 1, not a large toll: the wall sits on the straight
  // route, so without absorption its entry cost would equal its
  // neighbours' and the search would prefer it. A larger surcharge
  // would make the detour cheaper on price alone and the traversal
  // check below would pass whether or not absorption survives.
  priced.field<SurchargeTag>(wall) = 1;
  priced.field<TerrainTag>(tolled) = 3;
  priced.field<SurchargeTag>(tolled) = 4;
  priced.mark_content_changed(
      tess::chunk_key<Shape>(tess::chunk_coord<Shape>(wall)));
  priced.mark_content_changed(
      tess::chunk_key<Shape>(tess::chunk_coord<Shape>(tolled)));

  // The two tiles are deliberately in different chunks, so each is
  // evaluated against its own page rather than a shared one.
  const auto& wall_page =
      priced.chunk(tess::chunk_key<Shape>(tess::chunk_coord<Shape>(wall)));
  const auto& tolled_page =
      priced.chunk(tess::chunk_key<Shape>(tess::chunk_coord<Shape>(tolled)));
  const auto local_of = [](tess::Coord3 coord) {
    return tess::local_tile_id<Shape>(tess::local_coord<Shape>(coord));
  };
  CHECK(PricedCost::eval(tolled_page, local_of(tolled)) == 7,
        "OverlayCost adds terrain and surcharge");
  CHECK(PricedCost::eval(wall_page, local_of(wall)) == 0,
        "OverlayCost absorbs a zero base");
  CHECK(SaturatedCost::eval(tolled_page, local_of(tolled)) == 0xFFFFFFFFU,
        "OverlayCost saturates at the 32-bit maximum");

  // Absorption must reach traversal, not just eval. The wall's boolean
  // passable field is true and AbsorbOnly's predicate reads nothing
  // else, so under the weighted entry point a search that crosses the
  // wall is the observable failure a non-absorbing OverlayCost gives.
  // The minimum-step entry points deliberately do not see this: they
  // substitute UnitCost for the class's cost expression, which is why
  // the passability term carries the terrain in `Priced` below.
  const tess::PathRequest across{{16, 2, 0}, {16, 8, 0}};
  const auto absorbed = tess::weighted_astar_path<PricedWorld, AbsorbOnly>(
      priced, across, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
  CHECK(absorbed.status == tess::PathStatus::Found,
        "a route around the wall exists");
  bool crosses_wall = false;
  for (const auto step : absorbed.path) {
    if (step.x == wall.x && step.y == wall.y) crosses_wall = true;
  }
  CHECK(!crosses_wall, "a surcharge never opens impassable ground");

  // The shape callers should copy keeps the terrain in the predicate as
  // well, so the minimum-step entry points agree with the weighted one.
  const auto safe = tess::astar_path<PricedWorld, Priced>(
      priced, across, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
  CHECK(safe.status == tess::PathStatus::Found, "priced class plans a route");
  bool safe_crosses_wall = false;
  for (const auto step : safe.path) {
    if (step.x == wall.x && step.y == wall.y) safe_crosses_wall = true;
  }
  CHECK(!safe_crosses_wall, "the terrain term closes the wall unweighted");

  // Persistence round trip through the stable archive surface.
  using Archive = tess::PersistenceSchema<
      0x736e617073686f74ULL, 1,
      tess::PersistedField<PassableTag, 0x70617373ULL, 1>,
      tess::PersistedField<CostTag, 0x636f7374ULL, 1>>;
  std::vector<std::byte> bytes;
  CHECK(tess::save_world_archive<Archive>(world, bytes).bytes_written > 0,
        "archive saves");
  World loaded;
  CHECK(tess::load_world_archive<Archive>(loaded, bytes).status ==
            tess::WorldArchiveStatus::Ok,
        "archive loads");
  CHECK(loaded.field<PassableTag>(tess::Coord3{16, 10, 0}) == false,
        "edit survives the round trip");
}

#undef CHECK

}  // namespace core

namespace ecs_sim {

int failures = 0;

void check(bool ok, const char* what) {
  if (!ok) {
    ++failures;
    std::printf("FAIL: %s\n", what);
  }
}

// Binds values that are read but deliberately not compared.
template <typename... T>
void read_only(const T&... /*values*/) {}

struct PassableTag {};
struct CostTag {};
struct OccupancyTag {};
struct ReservationTag {};

using Shape = tess::Shape<tess::Extent3{16, 16, 1}, tess::Extent3{8, 8, 1}>;
using Schema = tess::FieldSchema<
    tess::Field<PassableTag, bool>, tess::Field<CostTag, std::uint8_t>,
    tess::Field<OccupancyTag, bool>, tess::Field<ReservationTag, bool>>;
using World = tess::AlwaysResidentWorld<Shape, Schema>;
using Walker =
    tess::movement::MovementClass<tess::movement::Field<PassableTag>,
                                  tess::movement::FieldCost<CostTag>>;
constexpr std::uint32_t kMaxCost = 4;
constexpr tess::DirtyMask kMoveDirty{1U};
constexpr tess::DirtyMask kTerrainDirty{2U};

void fill_world(World& world) {
  for (auto& page : world.chunks()) {
    auto open = page.template field_span<PassableTag>();
    auto cost = page.template field_span<CostTag>();
    auto occupied = page.template field_span<OccupancyTag>();
    auto reserved = page.template field_span<ReservationTag>();
    for (std::size_t i = 0; i < open.size(); ++i) {
      open[i] = true;
      cost[i] = 1;
      occupied[i] = false;
      reserved[i] = false;
    }
  }
}

auto key_of(tess::Coord3 coord) -> tess::ChunkKey {
  return tess::chunk_key<Shape>(tess::chunk_coord<Shape>(coord));
}

// ---- enumerators: every 1.1.0 name, plus default for appended ones ----

auto phase_name(tess::PathAgentPhase phase) -> std::string_view {
  switch (phase) {
    case tess::PathAgentPhase::Idle:
      return "idle";
    case tess::PathAgentPhase::NeedsPath:
      return "needs-path";
    case tess::PathAgentPhase::Following:
      return "following";
    case tess::PathAgentPhase::Blocked:
      return "blocked";
    case tess::PathAgentPhase::Unreachable:
      return "unreachable";
    default:
      return "later";
  }
}

auto scope_name(tess::PathSubmitScope scope) -> std::string_view {
  switch (scope) {
    case tess::PathSubmitScope::All:
      return "all";
    case tess::PathSubmitScope::NeedsOnly:
      return "needs-only";
    default:
      return "later";
  }
}

auto movement_name(tess::MovementStatus status) -> std::string_view {
  switch (status) {
    case tess::MovementStatus::Moved:
      return "moved";
    case tess::MovementStatus::InvalidFrom:
      return "invalid-from";
    case tess::MovementStatus::InvalidTo:
      return "invalid-to";
    case tess::MovementStatus::NotAdjacent:
      return "not-adjacent";
    case tess::MovementStatus::ImpassableFrom:
      return "impassable-from";
    case tess::MovementStatus::ImpassableTo:
      return "impassable-to";
    case tess::MovementStatus::Blocked:
      return "blocked";
    case tess::MovementStatus::Occupied:
      return "occupied";
    case tess::MovementStatus::Reserved:
      return "reserved";
    case tess::MovementStatus::StaleContent:
      return "stale-content";
    case tess::MovementStatus::StaleTopology:
      return "stale-topology";
    default:
      return "later";
  }
}

auto exhaustion_name(tess::BlockedAgentExhaustionPolicy policy)
    -> std::string_view {
  switch (policy) {
    case tess::BlockedAgentExhaustionPolicy::RemainBlocked:
      return "remain-blocked";
    case tess::BlockedAgentExhaustionPolicy::MarkUnreachable:
      return "mark-unreachable";
    default:
      return "later";
  }
}

auto speed_name(tess::SimSpeed speed) -> std::string_view {
  switch (speed) {
    case tess::SimSpeed::Paused:
      return "paused";
    case tess::SimSpeed::Speed1x:
      return "1x";
    case tess::SimSpeed::Speed2x:
      return "2x";
    case tess::SimSpeed::Speed4x:
      return "4x";
    default:
      return "later";
  }
}

auto cadence_name(tess::CadenceKind kind) -> std::string_view {
  switch (kind) {
    case tess::CadenceKind::EveryTick:
      return "every-tick";
    case tess::CadenceKind::EveryN:
      return "every-n";
    case tess::CadenceKind::OnDirty:
      return "on-dirty";
    case tess::CadenceKind::OnEvent:
      return "on-event";
    case tess::CadenceKind::Background:
      return "background";
    case tess::CadenceKind::Manual:
      return "manual";
    default:
      return "later";
  }
}

auto sim_phase_name(tess::SimPhase phase) -> std::string_view {
  switch (phase) {
    case tess::SimPhase::Input:
      return "input";
    case tess::SimPhase::PreUpdate:
      return "pre-update";
    case tess::SimPhase::AI:
      return "ai";
    case tess::SimPhase::Pathing:
      return "pathing";
    case tess::SimPhase::Movement:
      return "movement";
    case tess::SimPhase::Commit:
      return "commit";
    case tess::SimPhase::Topology:
      return "topology";
    case tess::SimPhase::Fields:
      return "fields";
    case tess::SimPhase::Background:
      return "background";
    case tess::SimPhase::RenderDelta:
      return "render-delta";
    case tess::SimPhase::Diagnostics:
      return "diagnostics";
    case tess::SimPhase::Count:
      return "count";
    default:
      return "later";
  }
}

auto entity_delta_name(tess::EntityDeltaKind kind) -> std::string_view {
  switch (kind) {
    case tess::EntityDeltaKind::Moved:
      return "moved";
    case tess::EntityDeltaKind::Teleported:
      return "teleported";
    case tess::EntityDeltaKind::Spawned:
      return "spawned";
    case tess::EntityDeltaKind::Despawned:
      return "despawned";
    case tess::EntityDeltaKind::Parked:
      return "parked";
    case tess::EntityDeltaKind::Placed:
      return "placed";
    default:
      return "later";
  }
}

void check_enumerators() {
  check(phase_name(tess::PathAgentPhase::Unreachable) == "unreachable",
        "PathAgentPhase names");
  check(scope_name(tess::PathSubmitScope::NeedsOnly) == "needs-only",
        "PathSubmitScope names");
  check(movement_name(tess::MovementStatus::StaleTopology) == "stale-topology",
        "MovementStatus names");
  check(
      exhaustion_name(tess::BlockedAgentExhaustionPolicy{}) == "remain-blocked",
      "BlockedAgentExhaustionPolicy value zero is RemainBlocked");
  check(speed_name(tess::SimTimeControl{}.speed) == "1x",
        "SimTimeControl defaults to 1x");
  check(cadence_name(tess::Cadence{}.kind) == "every-tick",
        "Cadence defaults to every tick");
  check(sim_phase_name(tess::ScheduleTaskDesc{}.phase) == "pre-update",
        "ScheduleTaskDesc defaults to PreUpdate");
  check(entity_delta_name(tess::EntityDelta{}.kind) == "moved",
        "EntityDelta defaults to Moved");
}

// ---- time ----

static_assert(tess::sim_speed_multiplier(tess::SimSpeed::Speed4x) == 4);
static_assert(tess::effective_tps(30, tess::SimSpeed::Speed2x) == 60);
static_assert(tess::effective_tps(0xFFFFFFFFU, tess::SimSpeed::Speed2x) ==
              0xFFFFFFFFU);
constexpr tess::FixedStepAccumulator kProbeAccumulator{60, 4};
static_assert(kProbeAccumulator.base_tps() == 60);
static_assert(kProbeAccumulator.max_ticks_per_frame() == 4);

void check_time() {
  tess::SimClock clock{.tick = 41};
  check(tess::advance_sim_tick(clock) == 42 && clock.tick == 42,
        "advance_sim_tick returns the new tick");

  // A power-of-two tick rate keeps every step exact in binary floating
  // point, so the grants below are not at the mercy of rounding.
  tess::FixedStepAccumulator accumulator(4, 3);
  const auto [ticks, alpha, dropped] =
      accumulator.consume(0.5, tess::SimTimeControl{tess::SimSpeed::Speed1x});
  check(ticks == 2 && dropped == 0.0 && alpha >= 0.0 && alpha <= 1.0,
        "two whole fixed steps at 1x, under the cap, drop nothing");
  // 0.75 s at 2x is six steps of backlog against a cap of three.
  const tess::FixedStepFrame fast =
      accumulator.consume(0.75, {.speed = tess::SimSpeed::Speed2x});
  check(fast.ticks == 3, "the per-frame tick cap holds");
  check(fast.dropped_seconds > 0.0,
        "backlog beyond one step at the cap is dropped");
  check(fast.alpha >= 0.0 && fast.alpha <= 1.0, "alpha is clamped");
  const auto paused = accumulator.consume(10.0, {tess::SimSpeed::Paused});
  check(paused.ticks == 0, "paused grants no ticks");
  read_only(accumulator.accumulated_seconds());
  accumulator.reset();
  read_only(accumulator.accumulated_seconds());
}

// ---- event streams ----

struct Footstep {
  tess::EntityHandle who{};
  tess::Coord3 at{};
};

static_assert(std::is_same_v<tess::EventStream<Footstep>::event_type,
                             tess::TickStampedEvent<Footstep>>);

void check_event_stream() {
  tess::EventStream<Footstep> stream;
  stream.reserve_events(2);
  const Footstep first{tess::EntityHandle{1}, tess::Coord3{1, 2, 0}};
  check(stream.publish(7, first), "lvalue publish");
  check(stream.publish(7, Footstep{.who = tess::EntityHandle{2},
                                   .at = tess::Coord3{3, 4, 0}}),
        "rvalue publish");
  check(!stream.publish(8, first), "a full stream rejects");
  check(stream.size() == 2 && !stream.empty(),
        "overflow is rejected, not stored or overwritten");
  read_only(stream.rejected_events());
  const std::span<const tess::TickStampedEvent<Footstep>> events =
      stream.events();
  const auto& [tick, sequence, value] = events[1];
  check(tick == 7 && sequence > events[0].sequence &&
            value.who == tess::EntityHandle{2} &&
            value.at == tess::Coord3{3, 4, 0},
        "events carry tick, monotonic sequence, and value");
  const auto last_sequence = sequence;
  stream.clear();
  check(stream.empty(), "clear starts a new batch");
  check(stream.publish(9, first), "publish after clear");
  check(stream.events()[0].sequence > last_sequence,
        "sequence numbers are not reset across batches");
  stream.consume_all();

  tess::diagnostics::FlowAccounting accounting;
  stream.set_flow_accounting(&accounting);
  stream.observe_flow_tick(10);
  check(stream.publish(10, first), "accounted publish");
  stream.observe_flow_tick(12);
  const auto dropped_before = accounting.counters.dropped_after_admission;
  const auto discarded = stream.size();
  stream.discard_all();
  check(
      accounting.counters.dropped_after_admission == dropped_before + discarded,
      "discard_all counts every event dropped");
  check(stream.publish(12, first), "accounted publish after discard");
  const auto completed_before = accounting.counters.completed;
  const auto consumed = stream.size();
  stream.consume_all();
  check(accounting.counters.completed == completed_before + consumed,
        "consume_all counts every event completed");
  const auto& [offered, admitted, rejected, coalesced_into_pending, completed,
               cancelled, superseded, stale, failed, dropped_after_admission,
               offered_work_units, consumed_work_units, outstanding_current,
               outstanding_high_water, inventory_tick_weighted,
               residence_ticks_accumulated, oldest_outstanding_age_ticks] =
      accounting.counters;
  read_only(offered, admitted, rejected, coalesced_into_pending, completed,
            cancelled, superseded, stale, failed, dropped_after_admission,
            offered_work_units, consumed_work_units, outstanding_current,
            outstanding_high_water, inventory_tick_weighted,
            residence_ticks_accumulated, oldest_outstanding_age_ticks);
  stream.set_flow_accounting(nullptr);
}

// ---- schedule ----

struct ScheduleProbe {
  int input_runs = 0;
  int field_runs = 0;
  int periodic_runs = 0;
  int event_runs = 0;
  tess::DirtyMask fields_saw{};
  std::uint32_t events_saw = 0;
};

auto run_input(void* ctx, const tess::ScheduleTaskContext& context)
    -> tess::ScheduleTaskResult {
  auto& probe = *static_cast<ScheduleProbe*>(ctx);
  ++probe.input_runs;
  // Terrain changes on the second tick only.
  return tess::ScheduleTaskResult{
      .dirty_mask = context.clock.tick == 2 ? kTerrainDirty : tess::DirtyMask{},
      .items_done = 0,
      .more_work = false,
      .event_mask = 0,
  };
}

auto run_fields(void* ctx, const tess::ScheduleTaskContext& context) noexcept
    -> tess::ScheduleTaskResult {
  auto& probe = *static_cast<ScheduleProbe*>(ctx);
  ++probe.field_runs;
  probe.fields_saw = context.pending_dirty;
  return {};
}

auto run_periodic(void* ctx, const tess::ScheduleTaskContext& /*context*/)
    -> tess::ScheduleTaskResult {
  ++static_cast<ScheduleProbe*>(ctx)->periodic_runs;
  return {tess::DirtyMask{}, 0, false, 0};
}

struct Backlog {
  std::uint32_t remaining = 5;
  std::uint32_t offered = 0;

  auto operator()(const tess::ScheduleTaskContext& context)
      -> tess::ScheduleTaskResult {
    offered = context.budget_items;
    const auto done = std::min(remaining, context.budget_items);
    remaining -= done;
    return {tess::DirtyMask{}, done, remaining != 0, 0};
  }
};

void check_schedule() {
  ScheduleProbe probe;
  Backlog backlog;
  auto on_event = [&probe](const tess::ScheduleTaskContext& context) {
    ++probe.event_runs;
    probe.events_saw = context.pending_events;
    return tess::ScheduleTaskResult{};
  };

  const tess::ScheduleTaskFn input_fn = &run_input;
  const tess::ScheduleNoThrowTaskFn fields_fn = &run_fields;

  tess::Schedule schedule;
  schedule.reserve_tasks(6);
  const tess::Schedule::TaskId input = schedule.add_task(
      tess::ScheduleTaskDesc{.name = "input",
                             .phase = tess::SimPhase::Input,
                             .cadence = tess::Cadence::every_tick()},
      &probe, input_fn);
  const auto fields =
      schedule.add_task({"fields", tess::SimPhase::Fields,
                         tess::Cadence::on_dirty(kTerrainDirty)},
                        &probe, &run_fields);
  const auto background = schedule.add_task(
      {"backlog", tess::SimPhase::Background,
       tess::Cadence::background(tess::BackgroundBudget{.max_items = 3})},
      backlog);
  const auto events = schedule.add_task(
      {"events", tess::SimPhase::AI, tess::Cadence::on_event(4U)}, on_event);
  const auto periodic =
      schedule.add_task({"periodic", tess::SimPhase::Movement,
                         tess::Cadence{.kind = tess::CadenceKind::EveryN,
                                       .every_n = 2,
                                       .dirty_mask = {},
                                       .budget = {},
                                       .event_mask = 0}},
                        &probe, &run_periodic);
  const auto manual = schedule.add_task(
      {"manual", tess::SimPhase::Commit, tess::Cadence::manual()}, &probe,
      &run_periodic);
  check(fields_fn == &run_fields, "noexcept task signature");
  check(schedule.task_count() == 6 && !schedule.sealed(), "registration");
  schedule.seal();
  check(schedule.sealed(), "sealed");
  schedule.request_run(background);
  schedule.set_enabled(manual, false);
  schedule.request_run(manual);

  tess::SimClock clock;
  const auto first = schedule.run_tick(clock);
  const auto& [tick, due, run, skipped, items, dirty, produced_events] = first;
  check(tick == clock.tick && clock.tick == 1, "run_tick advances the clock");
  read_only(due, run, skipped, items, dirty, produced_events);
  check(probe.field_runs == 0 && backlog.offered == 3,
        "no dirt yet; the requested backlog is offered its item budget");

  const auto second = schedule.run_tick(clock);
  check(second.tick == clock.tick &&
            (second.dirty_mask_produced & kTerrainDirty) == kTerrainDirty,
        "produced dirt is reported");
  read_only(second.tasks_due, second.tasks_run, second.tasks_skipped,
            second.background_items, second.event_mask_produced);
  check(probe.field_runs == 1 && probe.fields_saw == kTerrainDirty,
        "a later phase sees dirt produced earlier in the same tick");
  check(backlog.remaining == 0,
        "the backlog continues the next tick and drains within its budget");

  tess::EventStream<Footstep> stream;
  stream.reserve_events(1);
  check(schedule.publish_event(4U, stream, clock.tick, Footstep{}),
        "publish_event stores the payload");
  check(stream.size() == 1, "the payload is stored");
  const tess::ScheduleTickStats third = schedule.run_tick(clock);
  check(probe.event_runs == 1 && probe.events_saw == 4U,
        "an event wakes its subscriber on the next tick");
  read_only(third);

  schedule.set_enabled(manual, true);
  const auto fourth = schedule.run_tick(clock);
  read_only(fourth);
  const int fields_before = probe.field_runs;
  const int events_before = probe.event_runs;
  schedule.notify_dirty(kTerrainDirty);
  schedule.notify_events(4U);
  const auto fifth = schedule.run_tick(clock);
  check(probe.field_runs == fields_before + 1 &&
            probe.event_runs == events_before + 1,
        "external dirt and events wake their subscribers");
  read_only(fifth);

  const auto [runs, task_skipped, background_items, last_run_tick] =
      schedule.task_stats(manual);
  read_only(runs, task_skipped, background_items, last_run_tick);
  read_only(schedule.task_stats(background), schedule.task_stats(input),
            schedule.task_stats(fields), schedule.task_stats(periodic),
            schedule.task_stats(events), probe.input_runs, probe.periodic_runs);

  tess::FixedStepAccumulator accumulator{4, 3};
  const auto before_frame = clock.tick;
  const tess::ScheduleFrameSummary frame = tess::run_schedule_frame(
      schedule, clock, accumulator, 0.5,
      tess::SimTimeControl{.speed = tess::SimSpeed::Speed1x});
  const auto& [frame_ticks, frame_alpha, frame_dropped, last_tick] = frame;
  check(frame_ticks == 2 && clock.tick == before_frame + frame_ticks &&
            last_tick.tick == clock.tick,
        "run_schedule_frame runs once per granted tick");
  read_only(frame_alpha, frame_dropped);
}

// ---- movement intents ----

void check_movement() {
  World world;
  fill_world(world);
  const tess::Coord3 start{1, 1, 0};
  world.field<OccupancyTag>(start) = true;
  world.field<OccupancyTag>(tess::Coord3{2, 2, 0}) = true;
  world.field<ReservationTag>(tess::Coord3{3, 2, 0}) = true;
  world.field<PassableTag>(tess::Coord3{5, 5, 0}) = false;

  const auto validate = [&world](tess::MovementIntent intent) {
    return tess::validate_movement_intent<World, PassableTag, OccupancyTag,
                                          ReservationTag>(world, intent);
  };
  const auto ok = validate(tess::MovementIntent{
      .from = start, .to = tess::Coord3{2, 1, 0}, .versions = {}});
  const auto [status, from, to] = ok;
  check(status == tess::MovementStatus::Moved && from == start &&
            to == tess::Coord3{2, 1, 0},
        "a legal step validates");
  check(validate({start, tess::Coord3{3, 1, 0}, {}}).status ==
            tess::MovementStatus::NotAdjacent,
        "NotAdjacent");
  check(validate({tess::Coord3{-1, 1, 0}, tess::Coord3{0, 1, 0}, {}}).status ==
            tess::MovementStatus::InvalidFrom,
        "InvalidFrom");
  check(validate({tess::Coord3{1, 0, 0}, tess::Coord3{1, -1, 0}, {}}).status ==
            tess::MovementStatus::InvalidTo,
        "InvalidTo");
  check(validate({tess::Coord3{5, 5, 0}, tess::Coord3{6, 5, 0}, {}}).status ==
            tess::MovementStatus::ImpassableFrom,
        "ImpassableFrom");
  check(validate({tess::Coord3{5, 6, 0}, tess::Coord3{5, 5, 0}, {}}).status ==
            tess::MovementStatus::ImpassableTo,
        "ImpassableTo");
  check(validate({tess::Coord3{2, 1, 0}, tess::Coord3{2, 2, 0}, {}}).status ==
            tess::MovementStatus::Occupied,
        "Occupied");
  check(validate({tess::Coord3{3, 1, 0}, tess::Coord3{3, 2, 0}, {}}).status ==
            tess::MovementStatus::Reserved,
        "Reserved");

  const auto& meta = world.meta(key_of(start));
  const tess::MovementVersionCheck current{
      .from_content_version = meta.content_version,
      .to_content_version = meta.content_version,
      .from_topology_version = meta.topology_version,
      .to_topology_version = meta.topology_version,
  };
  const tess::MovementVersionCheck stale_content{
      tess::ContentVersion{meta.content_version.value + 1}, std::nullopt,
      std::nullopt, std::nullopt};
  const tess::MovementVersionCheck stale_topology{
      std::nullopt, std::nullopt, std::nullopt,
      tess::TopologyVersion{meta.topology_version.value + 1}};
  const tess::Coord3 east{2, 1, 0};
  check(tess::movement_versions_match(
            world, tess::MovementIntent{start, east, current}) ==
            tess::MovementStatus::Moved,
        "current versions match");
  check(validate({start, east, stale_content}).status ==
            tess::MovementStatus::StaleContent,
        "StaleContent");
  check(validate({start, east, stale_topology}).status ==
            tess::MovementStatus::StaleTopology,
        "StaleTopology");
  check(tess::validate_movement_intent<World, Walker, OccupancyTag,
                                       ReservationTag>(
            world, {start, east, current}, tess::AdjacentTransitions{})
                .status == tess::MovementStatus::Moved,
        "provider validation with a movement class");

  const auto moved = tess::commit_movement_intent<World, PassableTag,
                                                  OccupancyTag, ReservationTag>(
      world, {start, east, current}, kMoveDirty);
  check(moved.status == tess::MovementStatus::Moved &&
            !world.field<OccupancyTag>(start) &&
            world.field<OccupancyTag>(east),
        "a commit moves occupancy");
  const tess::Coord3 next{3, 1, 0};
  check(
      tess::commit_movement_intent<World, Walker, OccupancyTag, ReservationTag>(
          world, {east, next, {}}, tess::DirtyMask{},
          tess::AdjacentTransitions{})
              .status == tess::MovementStatus::Moved,
      "a provider commit");
  const auto refused =
      tess::commit_movement_intent<World, PassableTag, OccupancyTag,
                                   ReservationTag>(
          world, {next, tess::Coord3{3, 2, 0}, {}});
  check(refused.status == tess::MovementStatus::Reserved &&
            world.field<OccupancyTag>(next) &&
            world.field<ReservationTag>(tess::Coord3{3, 2, 0}),
        "a refused commit changes nothing");

  // One status into a fresh count at a time. Only categories whose name
  // matches the status are asserted; NotAdjacent's category is undocumented
  // and only read.
  const auto counted = [](tess::MovementStatus outcome) {
    tess::MovementFailureCounts counts;
    tess::record_movement_failure(counts, outcome);
    return counts;
  };
  const auto total = [](const tess::MovementFailureCounts& counts) {
    const auto& [invalid, impassable, blocked, occupied, reserved,
                 content_stale, topology_stale] = counts;
    return invalid + impassable + blocked + occupied + reserved +
           content_stale + topology_stale;
  };
  check(total(counted(tess::MovementStatus::Moved)) == 0,
        "success records no failure");
  check(counted(tess::MovementStatus::InvalidFrom).invalid == 1 &&
            counted(tess::MovementStatus::InvalidTo).invalid == 1 &&
            counted(tess::MovementStatus::ImpassableFrom).impassable == 1 &&
            counted(tess::MovementStatus::ImpassableTo).impassable == 1 &&
            counted(tess::MovementStatus::Blocked).blocked == 1 &&
            counted(tess::MovementStatus::Occupied).occupied == 1 &&
            counted(tess::MovementStatus::Reserved).reserved == 1 &&
            counted(tess::MovementStatus::StaleContent).stale_content == 1 &&
            counted(tess::MovementStatus::StaleTopology).stale_topology == 1,
        "each failure increments its own category");
  for (const auto every : {
           tess::MovementStatus::InvalidFrom,
           tess::MovementStatus::InvalidTo,
           tess::MovementStatus::ImpassableFrom,
           tess::MovementStatus::ImpassableTo,
           tess::MovementStatus::Blocked,
           tess::MovementStatus::Occupied,
           tess::MovementStatus::Reserved,
           tess::MovementStatus::StaleContent,
           tess::MovementStatus::StaleTopology,
       }) {
    check(total(counted(every)) == 1, "one failure, one increment");
  }
  read_only(counted(tess::MovementStatus::NotAdjacent));
  static_assert(
      tess::is_transient_movement_failure(tess::MovementStatus::Occupied));
  static_assert(
      !tess::is_transient_movement_failure(tess::MovementStatus::NotAdjacent));
}

// ---- path agents ----

void read_failures(const tess::MovementFailureCounts& counts) {
  const auto [invalid, impassable, blocked, occupied, reserved, content_stale,
              topology_stale] = counts;
  read_only(invalid, impassable, blocked, occupied, reserved, content_stale,
            topology_stale);
}

void read_stats(const tess::PathAgentFrameStats& stats) {
  const auto& [submitted, completed, found, invalid_start, invalid_goal,
               no_path, not_computed, no_candidate, indeterminate,
               cost_overflow, precheck_ruled_out, expanded_nodes, advanced,
               arrived, blocked_waits, movement_failures] = stats;
  read_only(submitted, completed, found, invalid_start, invalid_goal, no_path,
            not_computed, no_candidate, indeterminate, cost_overflow,
            precheck_ruled_out, expanded_nodes, advanced, arrived,
            blocked_waits);
  read_failures(movement_failures);
}

auto at_goal(const tess::PathAgentState& agent, tess::Coord3 goal) -> bool {
  return agent.position == goal && !agent.has_goal &&
         agent.phase == tess::PathAgentPhase::Idle;
}

void check_path_agents() {
  World world;
  fill_world(world);
  tess::PathRequestRuntime runtime;
  tess::diagnostics::FlowAccounting accounting;

  std::array<tess::PathAgentState, 3> agents{
      tess::PathAgentState{.position = tess::Coord3{0, 6, 0},
                           .goal = {},
                           .ticket = {},
                           .path_index = 0,
                           .last_result = std::nullopt,
                           .phase = tess::PathAgentPhase::Idle,
                           .has_goal = false,
                           .blocked_retries = 0,
                           .armed_tick = 0},
      tess::PathAgentState{tess::Coord3{0, 8, 0},
                           tess::Coord3{},
                           {},
                           0,
                           std::nullopt,
                           tess::PathAgentPhase::Idle,
                           false,
                           0,
                           0},
      tess::PathAgentState{},
  };
  agents[2].position = tess::Coord3{0, 10, 0};
  tess::set_path_agent_goal(agents[0], tess::Coord3{3, 6, 0});
  tess::set_path_agent_goal(agents[1], agents[1].position);
  check(agents[0].phase == tess::PathAgentPhase::NeedsPath &&
            agents[0].has_goal && agents[0].goal == tess::Coord3{3, 6, 0},
        "an armed goal needs a path");
  read_only(tess::path_agent_goal_outstanding(agents[0]));

  const auto planned = tess::process_unit_path_agents<World, PassableTag>(
      world, agents, runtime);
  read_stats(planned);
  check(agents[0].phase == tess::PathAgentPhase::Following &&
            agents[0].last_result == tess::PathStatus::Found,
        "a found route is followed");
  check(at_goal(agents[1], tess::Coord3{0, 8, 0}),
        "an agent already on its goal arrives and idles");

  read_stats(tess::advance_path_agents(agents, runtime));
  read_stats(tess::advance_path_agents(agents, runtime, 8, &accounting));
  check(at_goal(agents[0], tess::Coord3{3, 6, 0}),
        "unvalidated advance reaches the goal");

  // Validated movement through every advance overload.
  tess::PathAgentRoutes routes;
  world.field<OccupancyTag>(agents[0].position) = true;
  tess::set_path_agent_goal(agents[0], tess::Coord3{9, 6, 0});
  read_stats(tess::process_unit_path_agents<World, PassableTag>(
      world, agents, runtime, tess::PathRuntimeCachePolicy{}, nullptr,
      tess::PathSubmitScope::All, &routes, &accounting));
  check(agents[0].phase == tess::PathAgentPhase::Following,
        "processing with retained routes follows the route");

  // The observer runs once per successful commit, after the position
  // update; a single-step advance commits agent 0 at most once.
  std::vector<std::pair<tess::Coord3, tess::Coord3>> commits;
  auto observe = [&commits](std::size_t index, tess::Coord3 step_from,
                            tess::Coord3 step_to) {
    if (index == 0) {
      commits.emplace_back(step_from, step_to);
    }
  };
  const auto observed_step = [&commits, &agents](tess::Coord3 before) {
    const tess::Coord3 after = agents[0].position;
    const bool moved = after != before;
    check(commits.size() == (moved ? 1U : 0U) &&
              (!moved ||
               (commits[0].first == before && commits[0].second == after)),
          "commit observers see each step");
    commits.clear();
  };
  const tess::PathAgentAdvanceOptions one_step{
      .max_steps = 1, .movement_dirty_mask = kMoveDirty};
  const tess::Coord3 walk_start = agents[0].position;
  tess::Coord3 before = agents[0].position;
  read_stats(
      tess::advance_path_agents_with_movement<World, PassableTag, OccupancyTag,
                                              ReservationTag>(
          world, agents, runtime, one_step, observe, &accounting));
  observed_step(before);
  read_stats(
      tess::advance_path_agents_with_movement<World, PassableTag, OccupancyTag,
                                              ReservationTag>(world, agents,
                                                              runtime));
  before = agents[0].position;
  read_stats(
      tess::advance_path_agents_with_movement<World, PassableTag, OccupancyTag,
                                              ReservationTag>(
          world, agents, routes, one_step, observe));
  observed_step(before);
  read_stats(
      tess::advance_path_agents_with_movement<World, PassableTag, OccupancyTag,
                                              ReservationTag>(
          world, agents, routes, tess::PathAgentAdvanceOptions{1, kMoveDirty},
          tess::AdjacentTransitions{}, &accounting));
  read_stats(
      tess::advance_path_agents_with_movement<World, PassableTag, OccupancyTag,
                                              ReservationTag>(world, agents,
                                                              routes));
  check(agents[0].position != walk_start &&
            world.field<OccupancyTag>(agents[0].position) &&
            !world.field<OccupancyTag>(walk_start),
        "validated steps keep occupancy with the agent");
  read_stats(tess::advance_path_agents(agents, routes, 1));
  read_stats(tess::advance_path_agents(agents, routes, 8));
  check(at_goal(agents[0], tess::Coord3{9, 6, 0}),
        "the retained-route advance finishes the walk");

  // The explicit submit/process/apply pair, both apply forms.
  tess::set_path_agent_goal(agents[2], tess::Coord3{2, 10, 0});
  read_stats(tess::submit_path_agents(agents, runtime,
                                      tess::PathSubmitScope::All, &accounting));
  (void)runtime.process_unit_cached<World, PassableTag>(world);
  read_stats(tess::apply_path_agent_results(agents, runtime));
  check(agents[2].phase == tess::PathAgentPhase::Following &&
            agents[2].last_result == tess::PathStatus::Found,
        "submit and apply");
  read_stats(tess::advance_path_agents(agents, runtime, 2));
  read_stats(tess::advance_path_agents(agents, runtime, 8));
  check(at_goal(agents[2], tess::Coord3{2, 10, 0}),
        "the applied route is walked");
  tess::set_path_agent_goal(agents[2], tess::Coord3{4, 10, 0});
  read_stats(tess::submit_path_agents(agents, runtime,
                                      tess::PathSubmitScope::NeedsOnly));
  (void)runtime.process_unit_cached<World, PassableTag>(world);
  read_stats(tess::apply_path_agent_results(
      agents, runtime, tess::PathSubmitScope::NeedsOnly, &routes));
  check(agents[2].phase == tess::PathAgentPhase::Following &&
            agents[2].last_result == tess::PathStatus::Found,
        "NeedsOnly submits and applies the waiting agent");
  read_stats(tess::advance_path_agents(agents, routes, 2));
  read_stats(tess::advance_path_agents(agents, routes, 8));
  check(at_goal(agents[2], tess::Coord3{4, 10, 0}),
        "the scoped route is walked");

  // Weighted and provider-composed processing.
  const auto routed = [&agents](const char* what) {
    check(agents[2].phase == tess::PathAgentPhase::Following &&
              agents[2].last_result == tess::PathStatus::Found,
          what);
  };
  tess::set_path_agent_goal(agents[2], tess::Coord3{4, 12, 0});
  read_stats(tess::process_weighted_path_agents<World, Walker, kMaxCost>(
      world, agents, runtime));
  routed("weighted processing");
  tess::set_path_agent_goal(agents[2], tess::Coord3{4, 12, 0});
  read_stats(tess::process_unit_path_agents<World, PassableTag>(
      world, agents, runtime, tess::PathRuntimeCachePolicy{}, nullptr,
      tess::PathSubmitScope::All, &routes, tess::AdjacentTransitions{},
      &accounting));
  routed("provider-composed unit processing");
  tess::set_path_agent_goal(agents[2], tess::Coord3{4, 12, 0});
  read_stats(tess::process_weighted_path_agents<World, Walker, kMaxCost>(
      world, agents, runtime, {}, nullptr, tess::PathSubmitScope::All, nullptr,
      tess::AdjacentTransitions{}));
  routed("provider-composed weighted processing");

  // A goal on impassable ground is a planner failure, not a crash.
  const tess::Coord3 wall{8, 12, 0};
  world.field<PassableTag>(wall) = false;
  world.mark_content_changed(key_of(wall));
  tess::set_path_agent_goal(agents[2], wall);
  const auto refused = tess::process_unit_path_agents<World, PassableTag>(
      world, agents, runtime);
  read_stats(refused);
  check(agents[2].phase == tess::PathAgentPhase::Blocked &&
            agents[2].last_result == tess::PathStatus::InvalidGoal,
        "an invalid goal blocks the agent");

  // record_path_agent_status increments the counter for its status, and
  // add_path_agent_stats adds every counter.
  tess::PathAgentFrameStats total{};
  tess::record_path_agent_status(total, tess::PathStatus::NoPath);
  check(total.no_path == 1, "a status increments its counter");
  tess::add_path_agent_stats(total, refused);
  check(total.no_path == 1 + refused.no_path &&
            total.invalid_goal == refused.invalid_goal &&
            total.submitted == refused.submitted &&
            total.arrived == refused.arrived,
        "statistics accumulate");

  const auto failed_before = accounting.counters.failed;
  tess::fail_path_agent_flow(agents[2], &accounting);
  check(accounting.counters.failed == failed_before + 1,
        "fail_path_agent_flow accounts a failure");
  const auto completed_before = accounting.counters.completed;
  tess::arrive_path_agent(agents[2], &accounting);
  check(accounting.counters.completed == completed_before + 1 &&
            agents[2].phase == tess::PathAgentPhase::Idle,
        "arrive_path_agent completes and idles");
  tess::set_path_agent_goal(agents[2], tess::Coord3{0, 0, 0});
  tess::clear_path_agent_goal(agents[2]);
  check(!agents[2].has_goal && !tess::path_agent_goal_outstanding(agents[2]),
        "clear_path_agent_goal idles");
}

// ---- tick drivers ----

void check_tick_drivers() {
  World world;
  fill_world(world);
  tess::PathRequestRuntime runtime;
  tess::diagnostics::FlowAccounting accounting;
  tess::PathAgentTickState state;
  check(state.pathing_dirty && state.clock.tick == 0,
        "a fresh tick state plans everyone");
  state.flow_accounting = &accounting;
  const tess::PathAgentTickState copied = state;
  check(copied.flow_accounting == nullptr, "copies start unattached");

  std::vector<tess::PathAgentState> agents(2);
  agents[0].position = tess::Coord3{0, 0, 0};
  agents[1].position = tess::Coord3{0, 3, 0};
  tess::observe_path_agent_flow_tick(state, agents, 1);
  tess::set_path_agent_goal(state, agents[0], tess::Coord3{3, 0, 0});

  const tess::PathAgentTickOptions options{
      .max_steps = 1,
      .movement_dirty_mask = kMoveDirty,
      .cache_policy = {},
      .max_blocked_retries = 2,
      .blocked_exhaustion_policy =
          tess::BlockedAgentExhaustionPolicy::RemainBlocked,
  };
  const auto first = tess::tick_unit_path_agents<World, PassableTag>(
      state, world, agents, runtime, options);
  const auto& [tick, processed_paths, pathing, movement, repaths_requested,
               repath_exhausted] = first;
  check(tick == state.clock.tick && tick == 1 && processed_paths,
        "the first tick advances the clock and plans");
  read_stats(pathing);
  read_stats(movement);
  read_only(repaths_requested, repath_exhausted);
  const auto second = tess::tick_unit_path_agents<World, PassableTag>(
      state, world, agents, runtime);
  check(second.tick == state.clock.tick && !second.processed_paths &&
            agents[0].phase == tess::PathAgentPhase::Following,
        "a following agent keeps its retained route");
  read_stats(second.movement);
  tess::mark_pathing_dirty(state);
  const auto third = tess::tick_unit_path_agents<World, PassableTag>(
      state, world, agents, runtime, options, nullptr,
      tess::AdjacentTransitions{});
  check(third.processed_paths, "world dirt replans everyone");
  read_stats(third.movement);
  for (int i = 0; i < 8; ++i) {
    (void)tess::tick_unit_path_agents<World, PassableTag>(state, world, agents,
                                                          runtime, options);
  }
  check(at_goal(agents[0], tess::Coord3{3, 0, 0}),
        "the unit tick driver arrives");

  // Validated movement, an occupancy block, and the recovery schedule.
  world.field<OccupancyTag>(agents[0].position) = true;
  world.field<OccupancyTag>(agents[1].position) = true;
  const tess::Coord3 blocker{1, 3, 0};
  world.field<OccupancyTag>(blocker) = true;
  tess::set_path_agent_goal(state, agents[1], tess::Coord3{3, 3, 0});
  const auto stuck =
      tess::tick_unit_path_agents_with_movement<World, PassableTag,
                                                OccupancyTag, ReservationTag>(
          state, world, agents, runtime, options);
  check(stuck.processed_paths &&
            agents[1].phase == tess::PathAgentPhase::Blocked &&
            agents[1].last_result == tess::PathStatus::Found &&
            agents[1].position == tess::Coord3{0, 3, 0},
        "an occupied step blocks, stays put, and keeps the route");
  read_stats(stuck.movement);

  const tess::BlockedAgentRecoveryOptions recovery{
      .initial_delay_ticks = 2,
      .max_delay_ticks = 8,
      .max_probes_per_tick = 1,
      .jitter_seed = 3,
  };
  tess::BlockedAgentRecoverySchedule schedule;
  schedule.reserve(agents.size());
  const auto now = state.clock.tick;
  // Equal jitter keeps the first delay within [initial / 2, initial].
  const auto [blocked, due, selected, deferred] =
      schedule.collect_due(agents, now, recovery);
  read_only(blocked, due, selected, deferred);
  check(schedule.due_agent_indices().empty(), "a new block is not due at once");
  const tess::BlockedAgentRecoveryStats later = schedule.collect_due(
      agents, now + recovery.initial_delay_ticks, recovery);
  read_only(later);
  check(schedule.due_agent_indices().size() == 1 &&
            schedule.due_agent_indices()[0] == 1,
        "the block falls due within its first delay");
  schedule.record_attempt(1, now + recovery.initial_delay_ticks, recovery);
  read_only(schedule.collect_due(agents, now + recovery.initial_delay_ticks,
                                 recovery));
  check(schedule.due_agent_indices().empty(),
        "an acknowledged attempt is not due again at once");
  schedule.clear();

  world.field<OccupancyTag>(blocker) = false;
  const auto resumed =
      tess::tick_unit_path_agents_with_movement<World, PassableTag,
                                                OccupancyTag, ReservationTag>(
          state, world, agents, runtime, options, nullptr,
          tess::AdjacentTransitions{});
  check(!resumed.processed_paths &&
            agents[1].phase == tess::PathAgentPhase::Following &&
            agents[1].position != tess::Coord3{0, 3, 0},
        "the retained step is retried without a search");
  read_stats(resumed.movement);
  read_only(agents[1].blocked_retries);
  (void)tess::tick_weighted_path_agents_with_movement<
      World, Walker, kMaxCost, OccupancyTag, ReservationTag>(
      state, world, agents, runtime, options);
  for (int i = 0; i < 8; ++i) {
    read_stats(tess::tick_weighted_path_agents_with_movement<
                   World, Walker, kMaxCost, OccupancyTag, ReservationTag>(
                   state, world, agents, runtime, options, nullptr,
                   tess::AdjacentTransitions{})
                   .movement);
  }
  check(at_goal(agents[1], tess::Coord3{3, 3, 0}) &&
            world.field<OccupancyTag>(tess::Coord3{3, 3, 0}) &&
            !world.field<OccupancyTag>(tess::Coord3{0, 3, 0}),
        "weighted validated movement arrives with its occupancy");

  tess::set_path_agent_goal(state, agents[0], tess::Coord3{5, 0, 0});
  (void)tess::tick_weighted_path_agents<World, Walker, kMaxCost>(
      state, world, agents, runtime);
  for (int i = 0; i < 8; ++i) {
    read_stats(tess::tick_weighted_path_agents<World, Walker, kMaxCost>(
                   state, world, agents, runtime, options, nullptr,
                   tess::AdjacentTransitions{})
                   .movement);
  }
  check(at_goal(agents[0], tess::Coord3{5, 0, 0}),
        "weighted unvalidated ticks arrive");

  // Replacing an outstanding goal supersedes it; clearing one cancels it.
  const auto& flow = accounting.counters;
  tess::set_path_agent_goal(state, agents[1], tess::Coord3{3, 5, 0});
  const auto superseded_before = flow.superseded;
  tess::set_path_agent_goal(state, agents[1], tess::Coord3{3, 6, 0});
  check(flow.superseded == superseded_before + 1,
        "re-arming an outstanding goal supersedes it");
  const auto cancelled_before = flow.cancelled;
  tess::clear_path_agent_goal(state, agents[1]);
  check(flow.cancelled == cancelled_before + 1 && !agents[1].has_goal &&
            agents[1].phase == tess::PathAgentPhase::Idle,
        "the tick-state clear cancels and idles");
  read_only(flow.offered, flow.completed, flow.superseded, flow.cancelled,
            flow.outstanding_current);
  state.flow_accounting = nullptr;

  // Retry bookkeeping without a world.
  std::array<tess::PathAgentState, 1> waiting{tess::PathAgentState{
      .position = tess::Coord3{0, 0, 0},
      .goal = tess::Coord3{4, 0, 0},
      .ticket = tess::PathTicket{.value = 0, .generation = 0},
      .path_index = 0,
      .last_result = tess::PathStatus::NoPath,
      .phase = tess::PathAgentPhase::Blocked,
      .has_goal = true,
      .blocked_retries = 0,
      .armed_tick = 0,
  }};
  tess::PathAgentTickStats counted;
  check(tess::prepare_path_agent_processing(waiting, options, counted) &&
            waiting[0].blocked_retries == 1,
        "a blocked search retry is charged and requested");
  read_only(counted.repaths_requested);
  auto exhausting = options;
  exhausting.max_blocked_retries = 1;
  exhausting.blocked_exhaustion_policy =
      tess::BlockedAgentExhaustionPolicy::MarkUnreachable;
  check(!tess::prepare_path_agent_processing(waiting, exhausting, counted,
                                             nullptr) &&
            waiting[0].phase == tess::PathAgentPhase::Unreachable &&
            !waiting[0].last_result.has_value(),
        "MarkUnreachable terminalizes an exhausted agent");
  read_only(counted.repath_exhausted);
}

// ---- bounded replans ----

void check_replans() {
  World world;
  fill_world(world);
  tess::PathScratch scratch;
  tess::PathAgentRoutes routes;
  std::vector<tess::PathAgentState> agents(3);
  for (std::size_t i = 0; i < agents.size(); ++i) {
    agents[i].position = tess::Coord3{0, static_cast<std::int64_t>(i), 0};
    tess::set_path_agent_goal(agents[i],
                              tess::Coord3{4, static_cast<std::int64_t>(i), 0});
  }

  tess::PathAgentReplanQueue queue;
  queue.reserve(agents.size());
  check(queue.empty() && !queue.front().has_value(), "an empty queue");
  check(queue.request(1, agents[1]), "request queues an agent");
  check(
      !queue.request(1, agents[1]) && queue.contains(1) && queue.pending() == 1,
      "requests are deduplicated");
  queue.request_all(agents);
  check(queue.front() == std::optional<std::size_t>{1} && queue.contains(0) &&
            queue.contains(2),
        "request_all queues the rest behind the FIFO front");
  read_only(queue.pending());

  const tess::PathAgentReplanOptions exact{
      .max_requests = 1,
      .missing_chunk_policy = tess::MissingChunkPolicy::ReportIndeterminate,
      .equal_cost_tie_seed = 0,
  };
  auto pending = queue.pending();
  const auto unit = tess::process_unit_path_agent_replans<World, PassableTag>(
      world, agents, routes, queue, scratch, exact);
  read_stats(unit);
  check(!queue.contains(1) && queue.pending() + 1 == pending &&
            agents[1].phase == tess::PathAgentPhase::Following,
        "one bounded unit replan of the front");
  pending = queue.pending();
  const auto weighted =
      tess::process_weighted_path_agent_replans<World, Walker>(
          world, agents, routes, queue, scratch,
          {1, tess::MissingChunkPolicy::ReportIndeterminate, 7});
  read_stats(weighted);
  check(queue.pending() + 1 >= pending, "at most one seeded weighted replan");
  std::size_t searched = agents.size();
  const auto custom = tess::process_path_agent_replans(
      agents, routes, queue, 4,
      [&](std::size_t index, tess::PathRequest request) {
        searched = index;
        return tess::astar_path<World, PassableTag>(world, request, scratch);
      },
      nullptr);
  read_stats(custom);
  check(searched < agents.size() && queue.empty(),
        "a caller-supplied search drains the queue");
  read_stats(tess::advance_path_agents(agents, routes, 8));
  check(at_goal(agents[0], tess::Coord3{4, 0, 0}) &&
            at_goal(agents[1], tess::Coord3{4, 1, 0}) &&
            at_goal(agents[2], tess::Coord3{4, 2, 0}),
        "replanned routes are walked");

  check(queue.request(0, agents[0]) == false, "an idle agent is not queued");
  tess::set_path_agent_goal(agents[0], tess::Coord3{0, 5, 0});
  check(queue.request(0, agents[0]), "a re-armed agent is queued");
  queue.pop_front();
  check(queue.empty() && !queue.contains(0), "pop_front ends membership");
  check(queue.request(0, agents[0]), "queued again");
  queue.clear();
  check(queue.empty() && !queue.contains(0), "clear ends membership");
  tess::set_path_agent_goal(agents[0], tess::Coord3{0, 5, 0});
  read_stats(tess::process_unit_path_agent_replans<World, PassableTag>(
      world, agents, routes, queue, scratch));
  check(agents[0].phase == tess::PathAgentPhase::NeedsPath,
        "an empty queue replans nothing");
}

// ---- ECS integration ----

struct NativeEntity {
  std::uint32_t id = 0;  // 0 is this engine's null entity
};

struct NativeHandles {
  using entity_type = NativeEntity;

  [[nodiscard]] auto to_handle(const NativeEntity& entity) const noexcept
      -> tess::EntityHandle {
    return entity.id == 0 ? tess::kNullEntityHandle
                          : tess::EntityHandle{entity.id};
  }

  [[nodiscard]] auto to_entity(tess::EntityHandle handle) const noexcept
      -> NativeEntity {
    return handle.is_null()
               ? NativeEntity{}
               : NativeEntity{static_cast<std::uint32_t>(handle.value)};
  }
};

// A game-side agent store that reuses the shared components. Entries are
// appended in spawn order and never reordered, so collection order is
// deterministic by AgentId.
class AgentStore {
 public:
  struct Entry {
    tess::AgentId id{};
    NativeEntity entity{};
    tess::TilePosition tile{};
    std::optional<tess::PathGoal> requested{};
    tess::PathState path{};
    std::optional<tess::OffBoard> off_board{};
  };

  auto spawn(std::uint32_t native_id, tess::Coord3 at) -> Entry& {
    Entry entry{
        .id = tess::AgentId{.value = next_id_++},
        .entity = NativeEntity{native_id},
        .tile = tess::TilePosition{.coord = at},
        .requested = std::nullopt,
        .path = tess::PathState{.agent = tess::PathAgentState{}},
        .off_board = std::nullopt,
    };
    entry.path.agent.position = at;
    entries_.push_back(entry);
    return entries_.back();
  }

  auto collect(tess::PathAgentBatch& batch) -> tess::PathAgentCollectInfo {
    batch.clear();
    bool dirty = false;
    std::size_t count = 0;
    for (auto& entry : entries_) {
      if (entry.off_board.has_value()) {
        continue;
      }
      if (entry.requested.has_value()) {
        tess::set_path_agent_goal(entry.path.agent, entry.requested->coord);
        entry.requested.reset();
        dirty = true;
      }
      batch.push(handles_.to_handle(entry.entity), entry.path.agent);
      ++count;
    }
    return tess::PathAgentCollectInfo{.count = count, .pathing_dirty = dirty};
  }

  void apply(const tess::PathAgentBatch& batch) {
    const std::span<const tess::EntityHandle> handles = batch.handles();
    const std::span<const tess::PathAgentState> agents = batch.agents();
    for (std::size_t i = 0; i < batch.size(); ++i) {
      auto& entry = find(handles_.to_entity(handles[i]));
      entry.path.agent = agents[i];
      set_position(entry.entity, agents[i].position);
    }
  }

  [[nodiscard]] auto position(const NativeEntity& entity) const
      -> tess::Coord3 {
    for (const auto& entry : entries_) {
      if (entry.entity.id == entity.id) {
        return entry.tile.coord;
      }
    }
    return tess::Coord3{};
  }

  void set_position(const NativeEntity& entity, tess::Coord3 coord) {
    find(entity).tile = tess::TilePosition{coord};
  }

  auto find(const NativeEntity& entity) -> Entry& {
    for (auto& entry : entries_) {
      if (entry.entity.id == entity.id) {
        return entry;
      }
    }
    return entries_.front();
  }

 private:
  NativeHandles handles_{};
  std::vector<Entry> entries_;
  std::uint64_t next_id_ = 1;
};

static_assert(tess::EntityHandleAdapter<NativeHandles>);
static_assert(tess::PositionAdapter<AgentStore, NativeEntity>);
static_assert(tess::PathAgentSource<AgentStore>);
static_assert(tess::PathAgentSink<AgentStore>);

void check_entity_handles() {
  const tess::EntityHandle null_handle;
  check(null_handle.is_null() && null_handle == tess::kNullEntityHandle,
        "the default handle is null");
  constexpr tess::EntityHandle live{.value = 42};
  static_assert(!live.is_null());
  const NativeHandles handles;
  check(handles.to_handle(NativeEntity{}) == tess::kNullEntityHandle &&
            handles.to_entity(tess::kNullEntityHandle).id == 0 &&
            handles.to_entity(live).id == 42,
        "the adapter maps null both ways");

  tess::TileOccupancyIndex index;
  index.reserve(4);
  const tess::Coord3 tile{1, 2, 0};
  check(index.insert(tile, live), "insert maps a free tile");
  read_only(index.insert(tile, live));
  check(!index.insert(tile, tess::EntityHandle{7}) &&
            index.entity_at(tile) == live,
        "a tile mapped to another entity is refused unchanged");
  check(!index.insert(tess::Coord3{5, 5, 0}, tess::kNullEntityHandle) &&
            index.entity_at(tess::Coord3{5, 5, 0}).is_null() &&
            index.size() == 1,
        "a null entity is refused");
  index.move(tile, tess::Coord3{2, 2, 0}, live);
  check(index.entity_at(tile).is_null() &&
            index.entity_at(tess::Coord3{2, 2, 0}) == live,
        "move remaps the entity");
  check(index.erase(tess::Coord3{2, 2, 0}) == live &&
            index.entity_at(tess::Coord3{2, 2, 0}).is_null(),
        "erase returns the mapped entity and unmaps it");
  read_only(index.erase(tess::Coord3{2, 2, 0}));
  check(index.size() == 0, "the index is empty again");
  check(index.insert(tile, live), "reinsert");
  index.clear();
  check(index.size() == 0 && index.entity_at(tile).is_null(), "clear");

  tess::PathAgentBatch batch;
  batch.reserve(2);
  batch.push(live, tess::PathAgentState{});
  check(batch.size() == 1 && batch.handles()[0] == live &&
            std::as_const(batch).agents().size() == 1,
        "a batch pairs handles with agents");
  batch.clear();
  check(batch.size() == 0 && batch.agents().empty(), "batch clear");
}

auto record_count(std::span<const tess::EntityDelta> records,
                  tess::EntityHandle entity) -> std::size_t {
  return static_cast<std::size_t>(
      std::count_if(records.begin(), records.end(),
                    [entity](const tess::EntityDelta& record) {
                      return record.entity == entity;
                    }));
}

auto find_record(std::span<const tess::EntityDelta> records,
                 tess::EntityHandle entity, tess::EntityDeltaKind kind)
    -> const tess::EntityDelta* {
  for (const auto& record : records) {
    if (record.entity == entity && record.kind == kind) {
      return &record;
    }
  }
  return nullptr;
}

// The render side of the delta stream: the last version it applied.
struct RenderTrace {
  tess::RenderVersion version{};
};

void place(World& world, tess::TileOccupancyIndex& index,
           AgentStore::Entry& entry) {
  world.field<OccupancyTag>(entry.tile.coord) = true;
  check(index.insert(entry.tile.coord, tess::EntityHandle{entry.entity.id}),
        "placement maps the tile");
}

void check_ecs_unit_tick() {
  World world;
  fill_world(world);
  AgentStore store;
  tess::TileOccupancyIndex index;
  index.reserve(4);
  auto& west = store.spawn(10, tess::Coord3{0, 0, 0});
  place(world, index, west);
  west.requested = tess::PathGoal{.coord = tess::Coord3{4, 0, 0}};
  auto& south = store.spawn(11, tess::Coord3{0, 2, 0});
  place(world, index, south);
  south.requested = tess::PathGoal{tess::Coord3{4, 2, 0}};

  tess::PathAgentBatch batch;
  batch.reserve(2);
  tess::PathRequestRuntime runtime;
  tess::PathAgentTickState state;
  tess::DeltaCollector deltas{tess::DeltaCollectorOptions{
      .sparse_tile_threshold = 64, .coalesce_moves = true}};
  deltas.reserve(static_cast<std::size_t>(World::chunk_count), 64, 8, 8, 64);
  const tess::PathAgentTickOptions options{
      1, kMoveDirty, {}, 8, tess::BlockedAgentExhaustionPolicy::RemainBlocked};

  // Two ticks, then publish a frame with tiles, entities, and overlays.
  tess::Coord3 west_at = store.position(NativeEntity{10});
  std::uint64_t west_moved_tick = 0;
  for (int i = 0; i < 2; ++i) {
    const auto stats =
        tess::tick_ecs_unit_path_agents<World, PassableTag, OccupancyTag,
                                        ReservationTag>(
            state, world, store, store, batch, runtime, index, options, nullptr,
            &deltas);
    check(stats.processed_paths == (i == 0),
          "the first tick plans; following agents keep their routes");
    read_stats(stats.pathing);
    read_stats(stats.movement);
    if (store.position(NativeEntity{10}) != west_at) {
      west_at = store.position(NativeEntity{10});
      west_moved_tick = state.clock.tick;
    }
  }
  tess::collect_tile_deltas(deltas, world, kMoveDirty);
  tess::collect_path_overlays(deltas, runtime, std::as_const(batch).agents(),
                              batch.handles());
  RenderTrace trace;
  {
    const tess::DeltaFrame frame = deltas.publish();
    const auto& [from_version, to_version, first_tick, last_tick, ticks,
                 dirty_mask, baseline, truncated] = frame.header;
    check(!baseline && !truncated,
          "a delta within capacity is neither a baseline nor truncated");
    read_only(first_tick, last_tick, ticks, dirty_mask, frame.empty());
    check(!tess::delta_frame_applicable(frame.header, tess::RenderVersion{}),
          "a fresh consumer needs a baseline");
    check(tess::delta_frame_applicable(frame.header, from_version),
          "a consumer on the chain applies the frame");
    for (const auto& [chunk_key, chunk_mask, content_version, bounds,
                      first_tile, tile_count] : frame.chunks()) {
      read_only(chunk_mask, content_version, bounds);
      check(std::size_t{first_tile} + tile_count <= frame.tiles().size(),
            "a chunk's tile slice lies inside the frame");
      for (std::uint32_t t = first_tile;
           t < first_tile + tile_count && t < frame.tiles().size(); ++t) {
        const auto& [tile_coord, local_tile, tile_mask] = frame.tiles()[t];
        read_only(tile_mask);
        check(key_of(tile_coord) == chunk_key &&
                  local_tile == tess::local_tile_id<Shape>(
                                    tess::local_coord<Shape>(tile_coord)),
              "tile records belong to their chunk");
      }
    }
    check(record_count(frame.entities(), tess::EntityHandle{10}) == 1 &&
              record_count(frame.entities(), tess::EntityHandle{11}) == 1,
          "moves coalesce into one record per entity");
    const tess::EntityDelta* west_record = find_record(
        frame.entities(), tess::EntityHandle{10}, tess::EntityDeltaKind::Moved);
    check(west_record != nullptr, "the coalesced move is recorded");
    if (west_record != nullptr) {
      const auto& [entity, kind, from, to, entity_tick] = *west_record;
      read_only(entity, kind);
      check(from == tess::Coord3{0, 0, 0} && to == west_at &&
                entity_tick == west_moved_tick,
            "a coalesced move runs from its first origin to its last "
            "destination, stamped with the last commit");
    }
    for (const auto& [overlay_entity, ticket, first_node, node_count] :
         frame.overlays()) {
      read_only(overlay_entity, ticket);
      check(
          std::size_t{first_node} + node_count <= frame.overlay_nodes().size(),
          "an overlay's node range lies inside the frame");
    }
    trace.version = to_version;
  }

  for (int i = 0; i < 4; ++i) {
    read_stats(tess::tick_ecs_unit_path_agents<World, PassableTag, OccupancyTag,
                                               ReservationTag>(
                   state, world, store, store, batch, runtime, index, options,
                   nullptr, &deltas)
                   .movement);
  }
  {
    const auto frame = deltas.publish();
    check(tess::delta_frame_applicable(frame.header, trace.version),
          "the next frame continues the chain");
    const tess::EntityDelta* south_record = find_record(
        frame.entities(), tess::EntityHandle{11}, tess::EntityDeltaKind::Moved);
    check(south_record != nullptr &&
              south_record->to == store.position(NativeEntity{11}),
          "the move record ends where the agent stands");
    read_only(frame.entities().size(), frame.overlays().size());
    trace.version = frame.header.to_version;
  }
  check(store.position(NativeEntity{10}) == tess::Coord3{4, 0, 0} &&
            store.position(NativeEntity{11}) == tess::Coord3{4, 2, 0},
        "the sink mirrors positions at the goals");
  check(index.entity_at(tess::Coord3{4, 0, 0}) == tess::EntityHandle{10} &&
            index.entity_at(tess::Coord3{4, 2, 0}) == tess::EntityHandle{11} &&
            index.entity_at(tess::Coord3{0, 0, 0}).is_null() &&
            world.field<OccupancyTag>(tess::Coord3{4, 2, 0}) &&
            !world.field<OccupancyTag>(tess::Coord3{0, 2, 0}),
        "index and occupancy follow the agents");
  check(at_goal(store.find(NativeEntity{10}).path.agent, tess::Coord3{4, 0, 0}),
        "arrived agents idle");

  // A blocked indexed advance changes neither world nor index.
  store.find(NativeEntity{11}).requested =
      tess::PathGoal{tess::Coord3{6, 2, 0}};
  (void)store.collect(batch);
  read_stats(tess::process_unit_path_agents<World, PassableTag>(
      world, batch.agents(), runtime));
  world.field<OccupancyTag>(tess::Coord3{5, 2, 0}) = true;
  const auto held =
      tess::advance_path_agents_with_index<World, PassableTag, OccupancyTag,
                                           ReservationTag>(world, batch,
                                                           runtime, index);
  read_stats(held);
  check(index.entity_at(tess::Coord3{4, 2, 0}) == tess::EntityHandle{11} &&
            index.entity_at(tess::Coord3{5, 2, 0}).is_null() &&
            world.field<OccupancyTag>(tess::Coord3{4, 2, 0}) &&
            std::as_const(batch).agents()[1].position == tess::Coord3{4, 2, 0},
        "a blocked indexed step leaves world and index alone");
  world.field<OccupancyTag>(tess::Coord3{5, 2, 0}) = false;
  read_stats(tess::process_unit_path_agents<World, PassableTag>(
      world, batch.agents(), runtime));
  const auto stepped =
      tess::advance_path_agents_with_index<World, PassableTag, OccupancyTag,
                                           ReservationTag>(
          world, batch, runtime, index,
          tess::PathAgentAdvanceOptions{.max_steps = 4,
                                        .movement_dirty_mask = kMoveDirty},
          &deltas);
  read_stats(stepped);
  store.apply(batch);
  check(index.entity_at(tess::Coord3{6, 2, 0}) == tess::EntityHandle{11} &&
            index.entity_at(tess::Coord3{4, 2, 0}).is_null() &&
            store.position(NativeEntity{11}) == tess::Coord3{6, 2, 0},
        "the indexed advance arrives and keeps the index in sync");

  // Entity lifecycle records and stream resynchronization.
  deltas.begin_tick(state.clock.tick + 1);
  deltas.record_teleport(tess::EntityHandle{10}, tess::Coord3{4, 0, 0},
                         tess::Coord3{9, 9, 0});
  deltas.record_spawn(tess::EntityHandle{12}, tess::Coord3{1, 1, 0});
  deltas.record_park(tess::EntityHandle{12}, tess::Coord3{1, 1, 0});
  deltas.record_place(tess::EntityHandle{12}, tess::Coord3{1, 2, 0});
  deltas.record_despawn(tess::EntityHandle{12}, tess::Coord3{1, 2, 0});
  {
    const auto frame = deltas.publish();
    check(tess::delta_frame_applicable(frame.header, trace.version),
          "the lifecycle frame continues the chain");
    read_only(frame.entities().size());
    const auto entities = frame.entities();
    const tess::EntityDelta* teleported = find_record(
        entities, tess::EntityHandle{10}, tess::EntityDeltaKind::Teleported);
    check(teleported != nullptr && teleported->from == tess::Coord3{4, 0, 0} &&
              teleported->to == tess::Coord3{9, 9, 0},
          "a teleport record carries its endpoints");
    const tess::EntityDelta* spawned = find_record(
        entities, tess::EntityHandle{12}, tess::EntityDeltaKind::Spawned);
    const tess::EntityDelta* placed = find_record(
        entities, tess::EntityHandle{12}, tess::EntityDeltaKind::Placed);
    check(spawned != nullptr && spawned->from == spawned->to &&
              placed != nullptr && placed->from == placed->to,
          "spawn and place records have from == to");
    check(find_record(entities, tess::EntityHandle{12},
                      tess::EntityDeltaKind::Parked) != nullptr &&
              find_record(entities, tess::EntityHandle{12},
                          tess::EntityDeltaKind::Despawned) != nullptr,
          "lifecycle records are barriers, not coalesced away");
    trace.version = frame.header.to_version;
  }
  deltas.clear();
  {
    const auto frame = deltas.publish();
    check(frame.header.truncated &&
              !tess::delta_frame_applicable(frame.header, trace.version),
          "a hard clear forces a resync");
  }
  tess::collect_baseline(deltas, world, kTerrainDirty);
  {
    const auto frame = deltas.publish();
    check(frame.header.baseline && !frame.header.truncated &&
              frame.chunks().size() ==
                  static_cast<std::size_t>(World::chunk_count) &&
              tess::delta_frame_applicable(frame.header, tess::RenderVersion{}),
          "a dense baseline resynchronizes any consumer");
    trace.version = frame.header.to_version;
  }
  read_only(deltas.version(), deltas.options().coalesce_moves,
            deltas.options().sparse_tile_threshold);
  const auto& [frames_published, baselines_published, chunk_records,
               tile_records, box_records, entity_records, moves_coalesced,
               overlay_records, overlay_nodes_copied, overlay_truncations,
               truncations] = deltas.stats();
  read_only(frames_published, baselines_published, chunk_records, tile_records,
            box_records, entity_records, moves_coalesced, overlay_records,
            overlay_nodes_copied, overlay_truncations, truncations);
}

struct WeightedStore {
  AgentStore store;
  auto collect(tess::PathAgentBatch& batch) -> tess::PathAgentCollectInfo {
    return store.collect(batch);
  }
  void apply(const tess::PathAgentBatch& batch) { store.apply(batch); }
};

void check_ecs_weighted_tick() {
  World world;
  fill_world(world);
  WeightedStore source;
  tess::TileOccupancyIndex index;
  index.reserve(2);
  auto& walker = source.store.spawn(20, tess::Coord3{0, 4, 0});
  place(world, index, walker);
  walker.requested = tess::PathGoal{tess::Coord3{3, 4, 0}};
  // An off-board agent is excluded from collection.
  auto& parked = source.store.spawn(21, tess::Coord3{0, 9, 0});
  parked.off_board = tess::OffBoard{};
  parked.requested = tess::PathGoal{tess::Coord3{3, 9, 0}};

  tess::PathAgentBatch batch;
  tess::PathRequestRuntime runtime;
  tess::PathAgentTickState state;
  for (int i = 0; i < 8; ++i) {
    const auto stats = tess::tick_ecs_path_agents<World, Walker, kMaxCost,
                                                  OccupancyTag, ReservationTag>(
        state, world, source, source, batch, runtime, index);
    read_stats(stats.movement);
    check(batch.size() == 1, "off-board agents are not collected");
  }
  check(at_goal(source.store.find(NativeEntity{20}).path.agent,
                tess::Coord3{3, 4, 0}) &&
            index.entity_at(tess::Coord3{3, 4, 0}) == tess::EntityHandle{20} &&
            index.entity_at(tess::Coord3{0, 4, 0}).is_null() &&
            source.store.position(NativeEntity{20}) == tess::Coord3{3, 4, 0},
        "the weighted ECS tick arrives");
  check(source.store.position(NativeEntity{21}) == tess::Coord3{0, 9, 0} &&
            source.store.find(NativeEntity{21}).requested.has_value(),
        "the off-board agent is untouched");
}

void check_restore_occupancy() {
  using SparseWorld = tess::SparseResidentWorld<Shape, Schema>;
  const tess::ChunkKey home{0};
  const tess::ChunkKey other{1};
  const tess::Coord3 tile{2, 3, 0};
  const tess::EntityHandle agent{7};
  SparseWorld world{tess::ResidencyConfig{SparseWorld::page_byte_size}};
  (void)world.ensure_resident(home);
  world.field<OccupancyTag>(tile) = true;
  tess::TileOccupancyIndex index;
  check(index.insert(tile, agent), "the occupancy index holds the agent");

  (void)world.ensure_resident(other);
  check((tess::restore_occupancy_from_index<SparseWorld, OccupancyTag>(
             world, index) == 0) &&
            !world.is_resident(home),
        "occupancy restore skips an evicted page");
  (void)world.ensure_resident(home);
  check(!world.field<OccupancyTag>(tile),
        "the rematerialized page starts unoccupied");
  check((tess::restore_occupancy_from_index<SparseWorld, OccupancyTag>(
             world, index, kMoveDirty) == 1) &&
            world.field<OccupancyTag>(tile) &&
            world.dirty_mask(home) == kMoveDirty &&
            index.entity_at(tile) == agent,
        "restore marks the indexed tile occupied and dirty");
  check(tess::restore_occupancy_from_index<SparseWorld, OccupancyTag>(
            world, index) == 0,
        "restoring an occupied tile writes nothing");
}

void run() {
  check_enumerators();
  check_time();
  check_event_stream();
  check_schedule();
  check_movement();
  check_path_agents();
  check_tick_drivers();
  check_replans();
  check_entity_handles();
  check_ecs_unit_tick();
  check_ecs_weighted_tick();
  check_restore_occupancy();
}

}  // namespace ecs_sim
}  // namespace

int main() {
  try {
    core::run();
    ecs_sim::run();
  } catch (const std::exception& error) {
    std::printf("FAIL: unexpected exception: %s\n", error.what());
    return 1;
  } catch (...) {
    std::printf("FAIL: unexpected non-standard exception\n");
    return 1;
  }
  const int failures = core::failures + ecs_sim::failures;
  std::printf("snapshot consumer: %s (%d)\n",
              failures == 0 ? "ALL CONTRACTS HELD" : "FAILURES", failures);
  return failures == 0 ? 0 : 1;
}
