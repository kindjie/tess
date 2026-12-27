#include <gtest/gtest.h>
#include <tess/tess.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <queue>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

// S5.2: movement classes threaded through the A* leaves and weighted cores.
// The Walker/Builder cases prove two classes over one world actually diverge
// where their predicates differ.
namespace {

namespace mv = tess::movement;

struct PassableTag {};
struct ConstructionTag {};
struct CostTag {};
using WeightedMovement =
    tess::movement::MovementClass<tess::movement::Field<PassableTag>,
                                  tess::movement::FieldCost<CostTag>>;
struct OccupancyTag {};
struct ReservationTag {};
struct StairTag {};

using Schema = tess::FieldSchema<
    tess::Field<PassableTag, bool>, tess::Field<ConstructionTag, std::uint8_t>,
    tess::Field<CostTag, std::uint32_t>, tess::Field<OccupancyTag, bool>,
    tess::Field<ReservationTag, bool>>;
using TopDown2D = tess::Shape<tess::Extent3{8, 8, 1}, tess::Extent3{4, 4, 1}>;
using World = tess::AlwaysResidentWorld<TopDown2D, Schema>;
using HexShape = tess::Shape<tess::Extent3{8, 8, 1}, tess::Extent3{4, 4, 1},
                             tess::lattice::HexAxial>;
using HexWorld = tess::AlwaysResidentWorld<HexShape, Schema>;

// Walker: passable terrain not under construction, plain terrain cost.
using Walker = mv::MovementClass<
    mv::AllOf<mv::Field<PassableTag>, mv::Not<mv::Field<ConstructionTag>>>,
    mv::FieldCost<CostTag>>;
// Builder: may also enter construction tiles at a fixed build price.
using Builder = mv::MovementClass<
    mv::AnyOf<mv::Field<PassableTag>, mv::Field<ConstructionTag>>,
    mv::SelectCost<ConstructionTag, mv::ConstantCost<3>,
                   mv::FieldCost<CostTag>>>;
using DefaultClass =
    mv::MovementClass<mv::Field<PassableTag>, mv::FieldCost<CostTag>>;
using Diagonal =
    mv::MovementClass<mv::Field<PassableTag>, mv::FieldCost<CostTag>,
                      mv::DiagonalSteps<mv::CornerRule::RequireBothClear>>;

// Deliberately overlaps a regular diagonal destination. The special edge is a
// bridge, so it remains legal when ordinary corner clearance is blocked.
struct DiagonalBridgeProvider {
  [[maybe_unused]] static constexpr std::uint32_t maximum_transition_cost = 1;

  template <typename WorldType, typename Sink>
  void for_each_forward(const WorldType&, tess::Coord3 from,
                        Sink&& sink) const {
    if (from == tess::Coord3{2, 2, 0}) {
      sink(tess::SpecialTransitionCandidate{
          .to = tess::Coord3{3, 3, 0},
      });
    }
  }

  template <typename WorldType, typename Sink>
  void for_each_reverse(const WorldType&, tess::Coord3 to, Sink&& sink) const {
    if (to == tess::Coord3{3, 3, 0}) {
      sink(tess::SpecialTransitionCandidate{
          .to = tess::Coord3{2, 2, 0},
      });
    }
  }
};

struct MissingDiagonalProvider {
  template <typename WorldType, typename Sink>
  void for_each_forward(const WorldType&, tess::Coord3 from,
                        Sink&& sink) const {
    if (from == tess::Coord3{2, 2, 0}) {
      sink(tess::SpecialTransitionCandidate{
          .to = tess::Coord3{3, 3, 0},
          .missing_topology = true,
      });
    }
  }

  template <typename WorldType, typename Sink>
  void for_each_reverse(const WorldType&, tess::Coord3 to, Sink&& sink) const {
    if (to == tess::Coord3{3, 3, 0}) {
      sink(tess::SpecialTransitionCandidate{
          .to = tess::Coord3{2, 2, 0},
          .missing_topology = true,
      });
    }
  }
};

struct ThrowingDiagonalProvider {
  template <typename WorldType, typename Sink>
  void for_each_forward(const WorldType&, tess::Coord3, Sink&&) const {
    throw std::runtime_error("provider hot path was entered");
  }

  template <typename WorldType, typename Sink>
  void for_each_reverse(const WorldType&, tess::Coord3, Sink&&) const {
    throw std::runtime_error("provider hot path was entered");
  }
};

// Offers the start a direct edge to the goal at a high cost, then fails while
// the reverse flood expands a tile on the cheaper regular route. The start
// therefore holds a tentative, non-optimal label when the build is abandoned.
struct InterruptingShortcutProvider {
  static constexpr auto start = tess::Coord3{3, 0, 0};
  static constexpr auto goal = tess::Coord3{0, 0, 0};
  [[maybe_unused]] static constexpr std::uint32_t maximum_transition_cost = 50;

  template <typename WorldType, typename Sink>
  void for_each_forward(const WorldType&, tess::Coord3 from,
                        Sink&& sink) const {
    if (from == start) {
      sink(tess::SpecialTransitionCandidate{.to = goal, .cost = 50});
    }
  }

  template <typename WorldType, typename Sink>
  void for_each_reverse(const WorldType&, tess::Coord3 to, Sink&& sink) const {
    if (to == goal) {
      sink(tess::SpecialTransitionCandidate{.to = start, .cost = 50});
    }
    if (to == tess::Coord3{1, 0, 0}) {
      throw std::runtime_error("provider failed during the flood");
    }
  }
};

struct RevisionRestartProvider {
  bool enabled = false;
  std::uint64_t revision = 0;

  [[nodiscard]] auto transition_revision() const noexcept -> std::uint64_t {
    return revision;
  }

  template <typename WorldType, typename Sink>
  void for_each_forward(const WorldType&, tess::Coord3 from,
                        Sink&& sink) const {
    if (enabled && from == tess::Coord3{0, 0, 0}) {
      sink(tess::SpecialTransitionCandidate{
          .to = tess::Coord3{7, 0, 0},
      });
    }
  }

  template <typename WorldType, typename Sink>
  void for_each_reverse(const WorldType&, tess::Coord3 to, Sink&& sink) const {
    if (enabled && to == tess::Coord3{7, 0, 0}) {
      sink(tess::SpecialTransitionCandidate{
          .to = tess::Coord3{0, 0, 0},
      });
    }
  }
};

void fill_open(World& world, std::uint32_t cost) {
  for (auto& page : world.chunks()) {
    auto passable = page.template field_span<PassableTag>();
    std::fill(passable.begin(), passable.end(), true);
    auto costs = page.template field_span<CostTag>();
    std::fill(costs.begin(), costs.end(), cost);
  }
}

void fill_hex_open(HexWorld& world) {
  for (auto& page : world.chunks()) {
    std::fill(page.field_span<PassableTag>().begin(),
              page.field_span<PassableTag>().end(), true);
    std::fill(page.field_span<CostTag>().begin(),
              page.field_span<CostTag>().end(), 1u);
  }
}

[[nodiscard]] auto axial_hex_bfs_cost(const HexWorld& world, tess::Coord3 start,
                                      tess::Coord3 goal) -> std::uint32_t {
  // Keep this oracle independent of the resolved transition model: repeating
  // the six axial directions and bounds lets the regression catch ordering or
  // enumeration mistakes in the production search rather than sharing them.
  constexpr auto unreachable = std::numeric_limits<std::uint32_t>::max();
  constexpr auto directions = std::array{
      tess::Coord3{1, 0, 0},  tess::Coord3{-1, 0, 0}, tess::Coord3{0, 1, 0},
      tess::Coord3{0, -1, 0}, tess::Coord3{1, -1, 0}, tess::Coord3{-1, 1, 0},
  };
  const auto index = [](tess::Coord3 coord) {
    return static_cast<std::size_t>(coord.y * 8 + coord.x);
  };
  const auto passable = [&](tess::Coord3 coord) {
    if (coord.x < 0 || coord.x >= 8 || coord.y < 0 || coord.y >= 8) {
      return false;
    }
    const auto* value = world.try_field<PassableTag>(coord);
    return value != nullptr && *value;
  };

  std::array<std::uint32_t, 64> distances{};
  distances.fill(unreachable);
  std::queue<tess::Coord3> frontier;
  distances[index(start)] = 0;
  frontier.push(start);
  while (!frontier.empty()) {
    const auto current = frontier.front();
    frontier.pop();
    const auto current_cost = distances[index(current)];
    if (current == goal) {
      return current_cost;
    }
    for (const auto direction : directions) {
      const auto next =
          tess::Coord3{current.x + direction.x, current.y + direction.y, 0};
      if (!passable(next) || distances[index(next)] != unreachable) {
        continue;
      }
      distances[index(next)] = current_cost + 1;
      frontier.push(next);
    }
  }
  return unreachable;
}

void expect_same_result(const tess::PathResult& lhs,
                        const tess::PathResult& rhs) {
  EXPECT_EQ(lhs.status, rhs.status);
  EXPECT_EQ(lhs.cost, rhs.cost);
  EXPECT_EQ(lhs.expanded_nodes, rhs.expanded_nodes);
  EXPECT_EQ(lhs.reached_nodes, rhs.reached_nodes);
  ASSERT_EQ(lhs.path.size(), rhs.path.size());
  for (std::size_t i = 0; i < lhs.path.size(); ++i) {
    EXPECT_EQ(lhs.path[i], rhs.path[i]) << "node " << i;
  }
}

// A serpentine wall pattern that defeats the straight-line fast paths, so the
// equivalence claims below cover the real heap loops.
void carve_serpentine(World& world) {
  for (std::int64_t y = 1; y < 8; y += 2) {
    const auto open_x = (y % 4 == 1) ? std::int64_t{7} : std::int64_t{0};
    for (std::int64_t x = 0; x < 8; ++x) {
      if (x != open_x) {
        world.field<PassableTag>(tess::Coord3{x, y, 0}) = false;
      }
    }
  }
}

TEST(TessPathMovementClass, IdentityClassMatchesRawTagUnitSearch) {
  World world;
  fill_open(world, 1);
  carve_serpentine(world);

  tess::PathScratch tag_scratch;
  tess::PathScratch class_scratch;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 6, 0}};

  const auto by_tag =
      tess::astar_path<World, PassableTag>(world, request, tag_scratch);
  const auto by_class =
      tess::astar_path<World, mv::UnitCostFieldMovement<PassableTag>>(
          world, request, class_scratch);

  ASSERT_EQ(by_tag.status, tess::PathStatus::Found);
  expect_same_result(by_tag, by_class);
}

TEST(TessPathMovementClass, ResultAggregateDefaultsToUnitCostScale) {
  const auto result = tess::PathResult{tess::PathStatus::Found, 4, 5, 6, {}};
  EXPECT_EQ(result.cost_scale, 1u);
}

TEST(TessPathMovementClass, DiagonalSearchReturnsFixedPointCostScale) {
  World world;
  fill_open(world, 1);
  tess::PathScratch scratch;

  const auto result = tess::weighted_astar_path<World, Diagonal>(
      world, tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{3, 3, 0}},
      scratch);

  ASSERT_EQ(result.status, tess::PathStatus::Found);
  EXPECT_EQ(result.cost, 3u * 181u);
  EXPECT_EQ(result.cost_scale, 128u);
  EXPECT_EQ(result.path.size(), 4u);
}

TEST(TessPathMovementClass, UnitDiagonalSearchIgnoresEntryCostExpression) {
  World world;
  fill_open(world, 99);
  tess::PathScratch scratch;

  const auto result = tess::astar_path<World, Diagonal>(
      world, tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{3, 3, 0}},
      scratch);

  ASSERT_EQ(result.status, tess::PathStatus::Found);
  EXPECT_EQ(result.cost, 3u * 181u);
  EXPECT_EQ(result.cost_scale, 128u);
}

TEST(TessPathMovementClass, DiagonalReverseFieldMatchesExactSearch) {
  World world;
  fill_open(world, 1);
  tess::PathScratch path_scratch;
  tess::DistanceFieldScratch field_scratch;
  constexpr auto start = tess::Coord3{0, 0, 0};
  constexpr auto goal = tess::Coord3{3, 3, 0};
  const auto exact = tess::weighted_astar_path<World, Diagonal>(
      world, tess::PathRequest{start, goal}, path_scratch);

  const auto built = tess::build_weighted_distance_field<World, Diagonal>(
      world, goal, field_scratch);
  ASSERT_EQ(built.status, tess::PathStatus::Found);
  const auto from_field = tess::weighted_distance_field_path<World, Diagonal>(
      world, {start, goal}, field_scratch);

  ASSERT_EQ(from_field.status, tess::PathStatus::Found);
  EXPECT_EQ(from_field.cost, exact.cost);
  EXPECT_EQ(from_field.cost_scale, 128u);
  ASSERT_EQ(from_field.path.size(), exact.path.size());
  for (std::size_t i = 0; i < exact.path.size(); ++i) {
    EXPECT_EQ(from_field.path[i], exact.path[i]);
  }
}

TEST(TessPathMovementClass, DistanceFieldRejectsAnotherResolvedModel) {
  World world;
  fill_open(world, 1);
  tess::DistanceFieldScratch scratch;
  constexpr auto goal = tess::Coord3{3, 3, 0};

  ASSERT_EQ((tess::build_weighted_distance_field<World, DefaultClass>(
                 world, goal, scratch)
                 .status),
            tess::PathStatus::Found);
  const auto mismatched = tess::weighted_distance_field_path<World, Diagonal>(
      world, {goal, goal}, scratch);

  EXPECT_EQ(mismatched.status, tess::PathStatus::NotComputed);
}

TEST(TessPathMovementClass, ChangedWorldCannotPublishInconsistentFieldPaths) {
  World world;
  fill_open(world, 1);
  constexpr auto start = tess::Coord3{0, 0, 0};
  constexpr auto goal = tess::Coord3{7, 0, 0};

  tess::DistanceFieldScratch unit_scratch;
  unit_scratch.reserve_nodes(64);
  ASSERT_EQ(
      (tess::build_distance_field<World, PassableTag>(world, goal, unit_scratch)
           .status),
      tess::PathStatus::Found);

  tess::DistanceFieldScratch weighted_scratch;
  weighted_scratch.reserve_nodes(64);
  ASSERT_EQ((tess::build_weighted_distance_field<World, WeightedMovement>(
                 world, goal, weighted_scratch)
                 .status),
            tess::PathStatus::Found);

  world.template field<PassableTag>(tess::Coord3{1, 0, 0}) = false;
  const auto unit = tess::distance_field_path<World, PassableTag>(
      world, {start, goal}, unit_scratch);
  const auto weighted =
      tess::weighted_distance_field_path<World, WeightedMovement>(
          world, {start, goal}, weighted_scratch);

  EXPECT_EQ(unit.status, tess::PathStatus::NotComputed);
  EXPECT_TRUE(unit.path.empty());
  EXPECT_EQ(weighted.status, tess::PathStatus::NotComputed);
  EXPECT_TRUE(weighted.path.empty());
}

// A dense field's node arrays are sized and indexed by the shape that built
// it. The first read of each pair stays inside the built arrays, so a reader
// that skips the shape check fails that assertion instead of indexing past
// them.
TEST(TessPathMovementClass, DenseFieldScratchRejectsAnotherShape) {
  using SmallShape =
      tess::Shape<tess::Extent3{2, 1, 1}, tess::Extent3{2, 1, 1}>;
  using LargeShape =
      tess::Shape<tess::Extent3{4, 1, 1}, tess::Extent3{4, 1, 1}>;
  using Small = tess::AlwaysResidentWorld<SmallShape, Schema>;
  using Large = tess::AlwaysResidentWorld<LargeShape, Schema>;
  Small small;
  Large large;
  const auto open = [](auto& world) {
    auto& page = world.chunk(tess::ChunkKey{0});
    std::ranges::fill(page.template field_span<PassableTag>(), true);
    std::ranges::fill(page.template field_span<CostTag>(), 1u);
  };
  open(small);
  open(large);
  constexpr auto goal = tess::Coord3{0, 0, 0};
  constexpr auto inside = tess::PathRequest{{1, 0, 0}, goal};
  constexpr auto beyond = tess::PathRequest{{3, 0, 0}, goal};
  tess::DistanceFieldScratch scratch;

  ASSERT_EQ(
      (tess::build_distance_field<Small, PassableTag>(small, goal, scratch))
          .status,
      tess::PathStatus::Found);
  ASSERT_EQ(
      (tess::distance_field_path<Large, PassableTag>(large, inside, scratch))
          .status,
      tess::PathStatus::NotComputed);
  EXPECT_EQ(
      (tess::distance_field_path<Large, PassableTag>(large, beyond, scratch))
          .status,
      tess::PathStatus::NotComputed);
  EXPECT_EQ(
      (tess::distance_field_path<Small, PassableTag>(small, inside, scratch))
          .status,
      tess::PathStatus::Found);

  ASSERT_EQ((tess::build_weighted_distance_field<Small, DefaultClass>(
                 small, goal, scratch))
                .status,
            tess::PathStatus::Found);
  ASSERT_EQ((tess::weighted_distance_field_path<Large, DefaultClass>(
                 large, inside, scratch))
                .status,
            tess::PathStatus::NotComputed);
  EXPECT_EQ((tess::weighted_distance_field_path<Large, DefaultClass>(
                 large, beyond, scratch))
                .status,
            tess::PathStatus::NotComputed);
  EXPECT_EQ((tess::weighted_distance_field_path<Small, DefaultClass>(
                 small, inside, scratch))
                .status,
            tess::PathStatus::Found);
}

template <typename SparseWorldType>
void load_open_chunk(SparseWorldType& world, tess::ChunkCoord3 chunk) {
  using Shape = typename SparseWorldType::shape_type;
  const auto key = tess::chunk_key<Shape>(chunk);
  ASSERT_TRUE(world.ensure_resident(key).generation.valid());
  auto& page = world.chunk(key);
  std::ranges::fill(page.template field_span<PassableTag>(), true);
  std::ranges::fill(page.template field_span<CostTag>(), 1u);
}

// A sparse build sizes the node arrays by residency capacity, not by the
// shape. A dense world of the same shape needs the whole tile count, so the
// readers must compare sizes before indexing. The first read of each pair
// names a tile whose dense index lies inside the one-page arrays, so a
// reader without the check fails that assertion instead of reading past
// them.
TEST(TessPathMovementClass, SparseBuiltFieldScratchRejectsDenseWorld) {
  using Shape = tess::Shape<tess::Extent3{16, 16, 1}, tess::Extent3{4, 4, 1}>;
  using Sparse = tess::SparseResidentWorld<Shape, Schema>;
  using Dense = tess::AlwaysResidentWorld<Shape, Schema>;
  Sparse sparse{tess::ResidencyConfig{Sparse::page_byte_size}};
  load_open_chunk(sparse, {0, 0, 0});
  Dense dense;
  for (auto& page : dense.chunks()) {
    std::ranges::fill(page.template field_span<PassableTag>(), true);
    std::ranges::fill(page.template field_span<CostTag>(), 1u);
  }
  constexpr auto goal = tess::Coord3{0, 0, 0};
  constexpr auto inside = tess::PathRequest{{3, 3, 0}, goal};
  constexpr auto beyond = tess::PathRequest{{15, 15, 0}, goal};
  constexpr auto policy = tess::MissingChunkPolicy::AssumeImpassable;
  tess::DistanceFieldScratch scratch;

  ASSERT_EQ((tess::build_distance_field<Sparse, PassableTag>(sparse, goal,
                                                             scratch, policy))
                .status,
            tess::PathStatus::Found);
  ASSERT_EQ(
      (tess::distance_field_path<Dense, PassableTag>(dense, inside, scratch))
          .status,
      tess::PathStatus::NotComputed);
  EXPECT_EQ(
      (tess::distance_field_path<Dense, PassableTag>(dense, beyond, scratch))
          .status,
      tess::PathStatus::NotComputed);
  EXPECT_EQ(
      (tess::distance_field_path<Sparse, PassableTag>(sparse, inside, scratch))
          .status,
      tess::PathStatus::Found);

  ASSERT_EQ((tess::build_weighted_distance_field<Sparse, DefaultClass>(
                 sparse, goal, scratch, policy))
                .status,
            tess::PathStatus::Found);
  ASSERT_EQ((tess::weighted_distance_field_path<Dense, DefaultClass>(
                 dense, inside, scratch))
                .status,
            tess::PathStatus::NotComputed);
  EXPECT_EQ((tess::weighted_distance_field_path<Dense, DefaultClass>(
                 dense, beyond, scratch))
                .status,
            tess::PathStatus::NotComputed);
  EXPECT_EQ((tess::weighted_distance_field_path<Sparse, DefaultClass>(
                 sparse, inside, scratch))
                .status,
            tess::PathStatus::Found);
}

// With every chunk resident the sparse and dense arrays have the same size,
// but a sparse field is indexed by resident slot and a dense one by tile
// key. Loading the chunks in reverse key order makes the two disagree, so a
// dense read of the sparse field would walk labels that belong to other
// tiles and stop short of the goal.
TEST(TessPathMovementClass, FieldScratchIsBoundToItsResidencyLayout) {
  using Shape = tess::Shape<tess::Extent3{8, 4, 1}, tess::Extent3{4, 4, 1}>;
  using Sparse = tess::SparseResidentWorld<Shape, Schema>;
  using Dense = tess::AlwaysResidentWorld<Shape, Schema>;
  Sparse sparse{tess::ResidencyConfig{2 * Sparse::page_byte_size}};
  load_open_chunk(sparse, {1, 0, 0});
  load_open_chunk(sparse, {0, 0, 0});
  Dense dense;
  for (auto& page : dense.chunks()) {
    std::ranges::fill(page.template field_span<PassableTag>(), true);
    std::ranges::fill(page.template field_span<CostTag>(), 1u);
  }
  constexpr auto request = tess::PathRequest{{7, 0, 0}, {0, 0, 0}};
  tess::DistanceFieldScratch scratch;

  ASSERT_EQ((tess::build_distance_field<Sparse, PassableTag>(
                 sparse, request.goal, scratch))
                .status,
            tess::PathStatus::Found);
  EXPECT_EQ(
      (tess::distance_field_path<Dense, PassableTag>(dense, request, scratch))
          .status,
      tess::PathStatus::NotComputed);
  ASSERT_EQ((tess::build_weighted_distance_field<Sparse, DefaultClass>(
                 sparse, request.goal, scratch))
                .status,
            tess::PathStatus::Found);
  EXPECT_EQ((tess::weighted_distance_field_path<Dense, DefaultClass>(
                 dense, request, scratch))
                .status,
            tess::PathStatus::NotComputed);

  // The opposite direction: a dense field read against the sparse world.
  ASSERT_EQ((tess::build_distance_field<Dense, PassableTag>(dense, request.goal,
                                                            scratch))
                .status,
            tess::PathStatus::Found);
  EXPECT_EQ(
      (tess::distance_field_path<Sparse, PassableTag>(sparse, request, scratch))
          .status,
      tess::PathStatus::NotComputed);
}

TEST(TessPathMovementClass,
     InterruptedProviderFieldCannotPublishAnAuthoritativeFailure) {
  World world;
  fill_open(world, 1);
  tess::DistanceFieldScratch scratch;
  constexpr auto start = tess::Coord3{0, 0, 0};
  constexpr auto goal = tess::Coord3{3, 3, 0};
  const auto provider = ThrowingDiagonalProvider{};

  EXPECT_THROW((static_cast<void>(
                   tess::build_weighted_distance_field<World, DefaultClass>(
                       world, goal, scratch,
                       tess::MissingChunkPolicy::AssumeImpassable, provider))),
               std::runtime_error);

  const auto result = tess::weighted_distance_field_path<World, DefaultClass>(
      world, {start, goal}, scratch, provider);
  EXPECT_EQ(result.status, tess::PathStatus::NotComputed);
  EXPECT_TRUE(result.path.empty());
}

TEST(TessPathMovementClass, InterruptedFieldBuildLeavesNoReadableLabels) {
  World world;
  fill_open(world, 1);
  const auto provider = InterruptingShortcutProvider{};
  constexpr auto request = tess::PathRequest{
      InterruptingShortcutProvider::start, InterruptingShortcutProvider::goal};
  constexpr auto policy = tess::MissingChunkPolicy::AssumeImpassable;
  tess::DistanceFieldScratch scratch;
  const auto expect_unreadable = [&] {
    const auto read = tess::weighted_distance_field_path<World, DefaultClass>(
        world, request, scratch, provider);
    EXPECT_EQ(read.status, tess::PathStatus::NotComputed);
    EXPECT_TRUE(read.path.empty());
  };

  EXPECT_THROW((static_cast<void>(
                   tess::build_weighted_distance_field<World, DefaultClass>(
                       world, request.goal, scratch, policy, provider))),
               std::runtime_error);
  expect_unreadable();

  constexpr auto whole_world =
      tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{8, 8, 1}};
  EXPECT_THROW(
      (static_cast<void>(
          tess::build_weighted_distance_field_in_box<World, DefaultClass>(
              world, request.goal, whole_world, scratch, policy, provider))),
      std::runtime_error);
  expect_unreadable();
}

TEST(TessPathMovementClass, AxialHexSearchUsesSixRegularNeighbors) {
  HexWorld world;
  fill_hex_open(world);
  tess::PathScratch scratch;

  const auto result = tess::weighted_astar_path<HexWorld, DefaultClass>(
      world, tess::PathRequest{tess::Coord3{1, 2, 0}, tess::Coord3{3, 0, 0}},
      scratch);

  ASSERT_EQ(result.status, tess::PathStatus::Found);
  EXPECT_EQ(result.cost, 2u);
  EXPECT_EQ(result.cost_scale, 1u);
  ASSERT_EQ(result.path.size(), 3u);
  EXPECT_EQ(result.path[1], (tess::Coord3{2, 1, 0}));

  tess::PathScratch unit_scratch;
  const auto unit = tess::astar_path<HexWorld, PassableTag>(
      world, tess::PathRequest{tess::Coord3{1, 2, 0}, tess::Coord3{3, 0, 0}},
      unit_scratch);
  ASSERT_EQ(unit.status, tess::PathStatus::Found);
  EXPECT_EQ(unit.cost, 2u);
  EXPECT_EQ(unit.path.size(), 3u);
}

TEST(TessPathMovementClass, ObstructedAxialHexUnitSearchMatchesBfsOracle) {
  HexWorld world;
  fill_hex_open(world);
  // Hex neighbors can preserve distance to the goal. This obstacle layout
  // exposes the resulting odd f-score band: the optimal route costs five,
  // while the old orthogonal-only two-list ordering returned a six-step path.
  for (const auto blocked : std::array{
           tess::Coord3{0, 1, 0}, tess::Coord3{1, 1, 0}, tess::Coord3{0, 2, 0},
           tess::Coord3{3, 3, 0}, tess::Coord3{1, 4, 0}}) {
    world.field<PassableTag>(blocked) = false;
  }

  constexpr auto start = tess::Coord3{4, 3, 0};
  constexpr auto goal = tess::Coord3{0, 3, 0};
  const auto oracle_cost = axial_hex_bfs_cost(world, start, goal);
  ASSERT_EQ(oracle_cost, 5u);

  tess::PathScratch scratch;
  const auto result = tess::astar_path<HexWorld, PassableTag>(
      world, tess::PathRequest{start, goal}, scratch);

  ASSERT_EQ(result.status, tess::PathStatus::Found);
  EXPECT_EQ(result.cost, oracle_cost);
  EXPECT_EQ(result.path.size(), static_cast<std::size_t>(oracle_cost + 1));
}

TEST(TessPathMovementClass, ReportsUnrepresentableExactCost) {
  World world;
  fill_open(world, 1);
  world.field<CostTag>(tess::Coord3{1, 0, 0}) =
      std::numeric_limits<std::uint32_t>::max();
  tess::PathScratch scratch;

  const auto result = tess::weighted_astar_path<World, DefaultClass>(
      world, tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{1, 0, 0}},
      scratch);

  EXPECT_EQ(result.status, tess::PathStatus::CostOverflow);
  EXPECT_EQ(result.cost_scale, 1u);
}

TEST(TessPathMovementClass, ProviderAwareSearchUsesCheaperStairEdge) {
  using StairSchema = tess::FieldSchema<tess::Field<PassableTag, bool>,
                                        tess::Field<CostTag, std::uint32_t>,
                                        tess::Field<StairTag, std::uint8_t>>;
  using StairShape =
      tess::Shape<tess::Extent3{4, 4, 2}, tess::Extent3{4, 4, 2}>;
  using StairWorld = tess::AlwaysResidentWorld<StairShape, StairSchema>;
  StairWorld world;
  for (auto& page : world.chunks()) {
    std::fill(page.field_span<PassableTag>().begin(),
              page.field_span<PassableTag>().end(), true);
    std::fill(page.field_span<CostTag>().begin(),
              page.field_span<CostTag>().end(), 1u);
  }
  constexpr auto foot = tess::Coord3{1, 1, 0};
  constexpr auto landing = tess::Coord3{2, 1, 1};
  world.field<StairTag>(foot) =
      static_cast<std::uint8_t>(tess::StairDirection::PositiveX);
  const auto provider = tess::StairTransitions<StairTag>{};
  const auto request = tess::PathRequest{foot, landing};
  tess::PathScratch regular_scratch;
  tess::PathScratch weighted_scratch;
  tess::PathScratch unit_scratch;

  const auto regular = tess::weighted_astar_path<StairWorld, DefaultClass>(
      world, request, regular_scratch);
  const auto weighted = tess::weighted_astar_path<StairWorld, DefaultClass>(
      world, request, weighted_scratch,
      tess::MissingChunkPolicy::AssumeImpassable, provider);
  const auto unit = tess::astar_path<StairWorld, PassableTag>(
      world, request, unit_scratch, tess::MissingChunkPolicy::AssumeImpassable,
      provider);

  ASSERT_EQ(regular.status, tess::PathStatus::Found);
  EXPECT_EQ(regular.cost, 2u);
  ASSERT_EQ(weighted.status, tess::PathStatus::Found);
  EXPECT_EQ(weighted.cost, 1u);
  ASSERT_EQ(weighted.path.size(), 2u);
  EXPECT_EQ(weighted.path.back(), landing);
  ASSERT_EQ(unit.status, tess::PathStatus::Found);
  EXPECT_EQ(unit.cost, 1u);
  EXPECT_EQ(unit.path.size(), 2u);
}

TEST(TessPathMovementClass, ProviderSearchRetainsFiveArgumentFunctionType) {
  using Provider = tess::AdjacentTransitions;
  using PathFunction =
      tess::PathResult (*)(const World&, tess::PathRequest, tess::PathScratch&,
                           tess::MissingChunkPolicy, const Provider&);
  const PathFunction path_function =
      &tess::weighted_astar_path<World, DefaultClass, Provider>;

  World world;
  fill_open(world, 1);
  tess::PathScratch scratch;
  const auto result =
      path_function(world, {{0, 0, 0}, {3, 0, 0}}, scratch,
                    tess::MissingChunkPolicy::AssumeImpassable, Provider{});

  EXPECT_EQ(result.status, tess::PathStatus::Found);
}

TEST(TessPathMovementClass, ProviderAwareFieldUsesAndStampsStairEdge) {
  using StairSchema = tess::FieldSchema<tess::Field<PassableTag, bool>,
                                        tess::Field<CostTag, std::uint32_t>,
                                        tess::Field<StairTag, std::uint8_t>>;
  using StairShape =
      tess::Shape<tess::Extent3{4, 4, 2}, tess::Extent3{4, 4, 2}>;
  using StairWorld = tess::AlwaysResidentWorld<StairShape, StairSchema>;
  StairWorld world;
  for (auto& page : world.chunks()) {
    std::fill(page.field_span<PassableTag>().begin(),
              page.field_span<PassableTag>().end(), true);
    std::fill(page.field_span<CostTag>().begin(),
              page.field_span<CostTag>().end(), 1u);
  }
  constexpr auto foot = tess::Coord3{1, 1, 0};
  constexpr auto landing = tess::Coord3{2, 1, 1};
  world.field<StairTag>(foot) =
      static_cast<std::uint8_t>(tess::StairDirection::PositiveX);
  const auto provider = tess::StairTransitions<StairTag>{};
  tess::DistanceFieldScratch scratch;

  const auto built =
      tess::build_weighted_distance_field<StairWorld, DefaultClass>(
          world, landing, scratch, tess::MissingChunkPolicy::AssumeImpassable,
          provider);
  ASSERT_EQ(built.status, tess::PathStatus::Found);
  const auto result =
      tess::weighted_distance_field_path<StairWorld, DefaultClass>(
          world, {foot, landing}, scratch, provider);
  ASSERT_EQ(result.status, tess::PathStatus::Found);
  EXPECT_EQ(result.cost, 1u);
  EXPECT_EQ(result.path.size(), 2u);

  const auto mismatched =
      tess::weighted_distance_field_path<StairWorld, DefaultClass>(
          world, {foot, landing}, scratch);
  EXPECT_EQ(mismatched.status, tess::PathStatus::NotComputed);

  const auto boxed =
      tess::build_weighted_distance_field_in_box<StairWorld, DefaultClass>(
          world, landing,
          tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{4, 4, 2}}, scratch,
          tess::MissingChunkPolicy::AssumeImpassable, provider);
  ASSERT_EQ(boxed.status, tess::PathStatus::Found);
  EXPECT_EQ((tess::weighted_distance_field_path<StairWorld, DefaultClass>(
                 world, {foot, landing}, scratch, provider))
                .cost,
            1u);

  const auto bounded =
      tess::build_bounded_weighted_distance_field<StairWorld, DefaultClass, 4>(
          world, landing, scratch, tess::MissingChunkPolicy::AssumeImpassable,
          provider);
  ASSERT_EQ(bounded.status, tess::PathStatus::Found);
  EXPECT_EQ((tess::weighted_distance_field_path<StairWorld, DefaultClass>(
                 world, {foot, landing}, scratch, provider))
                .cost,
            1u);
}

TEST(TessPathMovementClass, SparseProviderFieldReportsMissingFootTopology) {
  using StairSchema = tess::FieldSchema<tess::Field<PassableTag, bool>,
                                        tess::Field<CostTag, std::uint32_t>,
                                        tess::Field<StairTag, std::uint8_t>>;
  using StairShape =
      tess::Shape<tess::Extent3{4, 4, 4}, tess::Extent3{4, 4, 2}>;
  using StairWorld = tess::SparseResidentWorld<StairShape, StairSchema>;
  StairWorld world{tess::ResidencyConfig{StairWorld::page_byte_size}};
  world.ensure_resident(tess::ChunkKey{1});
  auto& page = world.chunk(tess::ChunkKey{1});
  std::fill(page.field_span<PassableTag>().begin(),
            page.field_span<PassableTag>().end(), true);
  std::fill(page.field_span<CostTag>().begin(),
            page.field_span<CostTag>().end(), 1u);
  const auto provider = tess::StairTransitions<StairTag>{};
  tess::DistanceFieldScratch scratch;

  const auto result =
      tess::build_weighted_distance_field<StairWorld, DefaultClass>(
          world, tess::Coord3{2, 1, 2}, scratch,
          tess::MissingChunkPolicy::ReportIndeterminate, provider);

  EXPECT_EQ(result.status, tess::PathStatus::Indeterminate);
}

TEST(TessPathMovementClass, ProviderAwareCommitAcceptsPlannedStairEdge) {
  using StairSchema = tess::FieldSchema<
      tess::Field<PassableTag, bool>, tess::Field<CostTag, std::uint32_t>,
      tess::Field<OccupancyTag, bool>, tess::Field<ReservationTag, bool>,
      tess::Field<StairTag, std::uint8_t>>;
  using StairShape =
      tess::Shape<tess::Extent3{4, 4, 2}, tess::Extent3{4, 4, 2}>;
  using StairWorld = tess::AlwaysResidentWorld<StairShape, StairSchema>;
  StairWorld world;
  for (auto& page : world.chunks()) {
    std::fill(page.field_span<PassableTag>().begin(),
              page.field_span<PassableTag>().end(), true);
    std::fill(page.field_span<CostTag>().begin(),
              page.field_span<CostTag>().end(), 1u);
  }
  constexpr auto foot = tess::Coord3{1, 1, 0};
  constexpr auto landing = tess::Coord3{2, 1, 1};
  world.field<StairTag>(foot) =
      static_cast<std::uint8_t>(tess::StairDirection::PositiveX);
  world.field<OccupancyTag>(foot) = true;
  const auto intent = tess::MovementIntent{.from = foot, .to = landing};
  const auto provider = tess::StairTransitions<StairTag>{};

  const auto without =
      tess::validate_movement_intent<StairWorld, DefaultClass, OccupancyTag,
                                     ReservationTag>(world, intent);
  EXPECT_EQ(without.status, tess::MovementStatus::NotAdjacent);

  const auto moved = tess::commit_movement_intent<StairWorld, DefaultClass,
                                                  OccupancyTag, ReservationTag>(
      world, intent, tess::DirtyMask{}, provider);
  EXPECT_EQ(moved.status, tess::MovementStatus::Moved);
  EXPECT_FALSE(world.field<OccupancyTag>(foot));
  EXPECT_TRUE(world.field<OccupancyTag>(landing));
}

TEST(TessPathMovementClass, DiagonalRouteCachePreservesScaleAndExactCost) {
  World world;
  fill_open(world, 1);
  tess::UnitRouteCache cache;
  tess::PathScratch scratch;
  constexpr auto goal = tess::Coord3{3, 3, 0};

  const auto first = tess::cached_astar_path<World, Diagonal>(
      world, tess::PathRequest{tess::Coord3{0, 0, 0}, goal}, scratch, cache);
  const auto hit = tess::cached_astar_path<World, Diagonal>(
      world, tess::PathRequest{tess::Coord3{0, 0, 0}, goal}, scratch, cache);
  const auto suffix = tess::cached_astar_path<World, Diagonal>(
      world, tess::PathRequest{tess::Coord3{1, 1, 0}, goal}, scratch, cache);

  EXPECT_EQ(first.cost, 3u * 181u);
  EXPECT_EQ(first.cost_scale, 128u);
  EXPECT_EQ(hit.cost, first.cost);
  EXPECT_EQ(hit.cost_scale, 128u);
  EXPECT_EQ(suffix.cost, 2u * 181u);
  EXPECT_EQ(suffix.cost_scale, 128u);
  EXPECT_EQ(cache.stats().hits, 1u);
  EXPECT_EQ(cache.stats().suffix_hits, 0u);
}

TEST(TessPathMovementClass, RouteCacheInvalidatesWhenProviderChanges) {
  using StairSchema = tess::FieldSchema<tess::Field<PassableTag, bool>,
                                        tess::Field<CostTag, std::uint32_t>,
                                        tess::Field<StairTag, std::uint8_t>>;
  using StairShape =
      tess::Shape<tess::Extent3{4, 4, 2}, tess::Extent3{4, 4, 2}>;
  using StairWorld = tess::AlwaysResidentWorld<StairShape, StairSchema>;
  StairWorld world;
  for (auto& page : world.chunks()) {
    std::fill(page.field_span<PassableTag>().begin(),
              page.field_span<PassableTag>().end(), true);
    std::fill(page.field_span<CostTag>().begin(),
              page.field_span<CostTag>().end(), 1u);
  }
  constexpr auto foot = tess::Coord3{1, 1, 0};
  constexpr auto landing = tess::Coord3{2, 1, 1};
  world.field<StairTag>(foot) =
      static_cast<std::uint8_t>(tess::StairDirection::PositiveX);
  const auto provider = tess::StairTransitions<StairTag>{};
  const auto request = tess::PathRequest{foot, landing};
  tess::UnitRouteCache cache;
  tess::PathScratch scratch;

  const auto special = tess::cached_astar_path<StairWorld, PassableTag>(
      world, request, scratch, cache, provider);
  const auto special_hit = tess::cached_astar_path<StairWorld, PassableTag>(
      world, request, scratch, cache, provider);
  const auto regular = tess::cached_astar_path<StairWorld, PassableTag>(
      world, request, scratch, cache);

  EXPECT_EQ(special.cost, 1u);
  EXPECT_EQ(special_hit.cost, 1u);
  EXPECT_EQ(regular.cost, 2u);
  EXPECT_EQ(cache.stats().provider_rebinds, 1u);
}

TEST(TessPathMovementClass,
     RouteCacheSeparatesProviderInstancesWithEqualRevisions) {
  World world;
  fill_open(world, 1);
  const auto shortcut = RevisionRestartProvider{.enabled = true, .revision = 0};
  const auto regular = RevisionRestartProvider{.enabled = false, .revision = 0};
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};
  tess::UnitRouteCache cache;
  tess::PathScratch scratch;

  const auto first = tess::cached_astar_path<World, PassableTag>(
      world, request, scratch, cache, shortcut);
  const auto rebound = tess::cached_astar_path<World, PassableTag>(
      world, request, scratch, cache, regular);

  EXPECT_EQ(first.cost, 1u);
  EXPECT_EQ(rebound.cost, 7u);
  EXPECT_EQ(cache.stats().hits, 0u);
  EXPECT_EQ(cache.stats().misses, 2u);
  EXPECT_EQ(cache.stats().provider_rebinds, 1u);
}

TEST(TessPathMovementClass,
     DistanceFieldSeparatesProviderInstancesWithEqualRevisions) {
  World world;
  fill_open(world, 1);
  const auto shortcut = RevisionRestartProvider{.enabled = true, .revision = 0};
  const auto regular = RevisionRestartProvider{.enabled = false, .revision = 0};
  constexpr auto start = tess::Coord3{0, 0, 0};
  constexpr auto goal = tess::Coord3{7, 0, 0};
  tess::DistanceFieldScratch scratch;

  ASSERT_EQ((tess::build_weighted_distance_field<World, DefaultClass>(
                 world, goal, scratch,
                 tess::MissingChunkPolicy::AssumeImpassable, shortcut))
                .status,
            tess::PathStatus::Found);
  const auto rebound = tess::weighted_distance_field_path<World, DefaultClass>(
      world, {start, goal}, scratch, regular);

  EXPECT_EQ(rebound.status, tess::PathStatus::NotComputed);
  EXPECT_EQ(rebound.reached_nodes, 0u);
}

TEST(TessPathMovementClass, BatchPreservesDiagonalAndProviderModels) {
  World diagonal_world;
  fill_open(diagonal_world, 1);
  const auto diagonal_requests = std::array{
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{3, 3, 0}},
      tess::PathRequest{tess::Coord3{1, 1, 0}, tess::Coord3{3, 3, 0}},
  };
  tess::WeightedPathBatchScratch diagonal_scratch;
  const auto diagonal = tess::weighted_path_batch<World, Diagonal, 4>(
      diagonal_world, diagonal_requests, diagonal_scratch);
  ASSERT_EQ(diagonal.size(), 2u);
  EXPECT_EQ(diagonal[0].cost, 3u * 181u);
  EXPECT_EQ(diagonal[0].cost_scale, 128u);
  EXPECT_EQ(diagonal[1].cost, 2u * 181u);
  EXPECT_EQ(diagonal[1].cost_scale, 128u);

  using StairSchema = tess::FieldSchema<tess::Field<PassableTag, bool>,
                                        tess::Field<CostTag, std::uint32_t>,
                                        tess::Field<StairTag, std::uint8_t>>;
  using StairShape =
      tess::Shape<tess::Extent3{4, 4, 2}, tess::Extent3{4, 4, 2}>;
  using StairWorld = tess::AlwaysResidentWorld<StairShape, StairSchema>;
  StairWorld stair_world;
  for (auto& page : stair_world.chunks()) {
    std::fill(page.field_span<PassableTag>().begin(),
              page.field_span<PassableTag>().end(), true);
    std::fill(page.field_span<CostTag>().begin(),
              page.field_span<CostTag>().end(), 1u);
  }
  constexpr auto foot = tess::Coord3{1, 1, 0};
  constexpr auto landing = tess::Coord3{2, 1, 1};
  stair_world.field<StairTag>(foot) =
      static_cast<std::uint8_t>(tess::StairDirection::PositiveX);
  const auto stair_requests = std::array{
      tess::PathRequest{foot, landing},
      tess::PathRequest{tess::Coord3{0, 1, 0}, landing},
  };
  const auto provider = tess::StairTransitions<StairTag>{};
  tess::WeightedPathBatchScratch stair_scratch;
  const auto stair = tess::weighted_path_batch<StairWorld, DefaultClass, 4>(
      stair_world, stair_requests, stair_scratch,
      tess::MissingChunkPolicy::ReportIndeterminate, provider);
  ASSERT_EQ(stair.size(), 2u);
  EXPECT_EQ(stair[0].cost, 1u);
  EXPECT_EQ(stair[0].path.size(), 2u);
  EXPECT_EQ(stair[1].cost, 2u);
}

TEST(TessPathMovementClass, RuntimeProcessesProviderAwareUnitAndWeightedPaths) {
  using StairSchema = tess::FieldSchema<tess::Field<PassableTag, bool>,
                                        tess::Field<CostTag, std::uint32_t>,
                                        tess::Field<StairTag, std::uint8_t>>;
  using StairShape =
      tess::Shape<tess::Extent3{4, 4, 2}, tess::Extent3{4, 4, 2}>;
  using StairWorld = tess::AlwaysResidentWorld<StairShape, StairSchema>;
  StairWorld world;
  for (auto& page : world.chunks()) {
    std::fill(page.field_span<PassableTag>().begin(),
              page.field_span<PassableTag>().end(), true);
    std::fill(page.field_span<CostTag>().begin(),
              page.field_span<CostTag>().end(), 1u);
  }
  constexpr auto foot = tess::Coord3{1, 1, 0};
  constexpr auto landing = tess::Coord3{2, 1, 1};
  world.field<StairTag>(foot) =
      static_cast<std::uint8_t>(tess::StairDirection::PositiveX);
  const auto provider = tess::StairTransitions<StairTag>{};
  tess::PathRequestRuntime runtime;
  [[maybe_unused]] const auto ticket =
      runtime.submit(tess::PathRequest{foot, landing});

  const auto unit = runtime.process_unit_cached<StairWorld, PassableTag>(
      world, tess::PathRuntimeCachePolicy{}, nullptr, provider);
  ASSERT_EQ(unit.size(), 1u);
  EXPECT_EQ(unit[0].cost, 1u);

  const auto weighted =
      runtime.process_weighted_batch<StairWorld, DefaultClass, 4>(
          world, tess::PathRuntimeCachePolicy{}, nullptr, provider);
  ASSERT_EQ(weighted.size(), 1u);
  EXPECT_EQ(weighted[0].cost, 1u);
}

TEST(TessPathMovementClass, ProviderAwareAgentPlansAndCommitsSameStair) {
  using StairSchema = tess::FieldSchema<
      tess::Field<PassableTag, bool>, tess::Field<CostTag, std::uint32_t>,
      tess::Field<OccupancyTag, bool>, tess::Field<ReservationTag, bool>,
      tess::Field<StairTag, std::uint8_t>>;
  using StairShape =
      tess::Shape<tess::Extent3{4, 4, 2}, tess::Extent3{4, 4, 2}>;
  using StairWorld = tess::AlwaysResidentWorld<StairShape, StairSchema>;
  StairWorld world;
  for (auto& page : world.chunks()) {
    std::fill(page.field_span<PassableTag>().begin(),
              page.field_span<PassableTag>().end(), true);
    std::fill(page.field_span<CostTag>().begin(),
              page.field_span<CostTag>().end(), 1u);
  }
  constexpr auto foot = tess::Coord3{1, 1, 0};
  constexpr auto landing = tess::Coord3{2, 1, 1};
  world.field<StairTag>(foot) =
      static_cast<std::uint8_t>(tess::StairDirection::PositiveX);
  world.field<OccupancyTag>(foot) = true;
  const auto provider = tess::StairTransitions<StairTag>{};
  tess::PathAgentState agent;
  agent.position = foot;
  tess::set_path_agent_goal(agent, landing);
  auto agents = std::span<tess::PathAgentState>{&agent, 1};
  tess::PathAgentTickState state;
  tess::PathRequestRuntime runtime;

  const auto tick =
      tess::tick_unit_path_agents_with_movement<StairWorld, DefaultClass,
                                                OccupancyTag, ReservationTag>(
          state, world, agents, runtime, tess::PathAgentTickOptions{}, nullptr,
          provider);
  EXPECT_TRUE(tick.processed_paths);
  EXPECT_EQ(tick.pathing.found, 1u);
  EXPECT_EQ(tick.movement.advanced, 1u);
  EXPECT_EQ(tick.movement.arrived, 1u);
  EXPECT_EQ(agent.position, landing);
  EXPECT_FALSE(world.field<OccupancyTag>(foot));
  EXPECT_TRUE(world.field<OccupancyTag>(landing));
}

TEST(TessPathMovementClass, ExplicitWeightedClassBuildsDistanceField) {
  World world;
  fill_open(world, 2);
  carve_serpentine(world);
  world.field<CostTag>(tess::Coord3{2, 4, 0}) = 7;

  const auto goal = tess::Coord3{7, 6, 0};
  tess::DistanceFieldScratch scratch;

  const auto field =
      tess::build_weighted_distance_field<World, WeightedMovement>(world, goal,
                                                                   scratch);
  ASSERT_EQ(field.status, tess::PathStatus::Found);
  EXPECT_GT(field.expanded_nodes, 0u);
  EXPECT_GT(field.reached_nodes, 0u);

  const auto start = tess::Coord3{0, 0, 0};
  const auto path = tess::weighted_distance_field_path<World, WeightedMovement>(
      world, {start, goal}, scratch);
  ASSERT_EQ(path.status, tess::PathStatus::Found);
  EXPECT_EQ(path.path.front(), start);
  EXPECT_EQ(path.path.back(), goal);
}

TEST(TessPathMovementClass, WalkerRoutesAroundConstructionBuilderThroughIt) {
  World world;
  fill_open(world, 1);
  // A full construction wall across x=3 except a passable gap at y=7: the
  // Builder cuts straight through the wall, the Walker detours to the gap.
  for (std::int64_t y = 0; y < 7; ++y) {
    world.field<PassableTag>(tess::Coord3{3, y, 0}) = false;
    world.field<ConstructionTag>(tess::Coord3{3, y, 0}) = 1;
  }

  tess::PathScratch scratch;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};

  const auto walker =
      tess::weighted_astar_path<World, Walker>(world, request, scratch);
  ASSERT_EQ(walker.status, tess::PathStatus::Found);
  const auto walker_through_wall =
      std::any_of(walker.path.begin(), walker.path.end(),
                  [](tess::Coord3 c) { return c.x == 3 && c.y < 7; });
  EXPECT_FALSE(walker_through_wall);
  EXPECT_EQ(walker.cost, 21u);  // detour via y=7: 7 across + 14 vertical

  tess::PathScratch builder_scratch;
  const auto builder = tess::weighted_astar_path<World, Builder>(
      world, request, builder_scratch);
  ASSERT_EQ(builder.status, tess::PathStatus::Found);
  const auto builder_through_wall =
      std::any_of(builder.path.begin(), builder.path.end(),
                  [](tess::Coord3 c) { return c.x == 3 && c.y < 7; });
  EXPECT_TRUE(builder_through_wall);
  EXPECT_EQ(builder.cost, 9u);  // 6 unit steps + the build price 3
}

TEST(TessPathMovementClass, UnitSearchAcceptsClassesForPassabilityOnly) {
  World world;
  fill_open(world, 1);
  world.field<PassableTag>(tess::Coord3{3, 0, 0}) = false;
  world.field<ConstructionTag>(tess::Coord3{3, 0, 0}) = 1;
  for (std::int64_t y = 1; y < 8; ++y) {
    world.field<PassableTag>(tess::Coord3{3, y, 0}) = false;
  }

  tess::PathScratch scratch;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};

  // The wall is only breachable through the construction tile: unit A* over
  // the Builder class finds it, over the Walker class there is no route.
  const auto builder =
      tess::astar_path<World, Builder>(world, request, scratch);
  EXPECT_EQ(builder.status, tess::PathStatus::Found);
  const auto walker = tess::astar_path<World, Walker>(world, request, scratch);
  EXPECT_EQ(walker.status, tess::PathStatus::NoPath);
}

TEST(TessPathMovementClass, ClassSearchHonorsMissingChunksOnSparseWorlds) {
  using TwoChunk =
      tess::Shape<tess::Extent3{64, 32, 1}, tess::Extent3{32, 32, 1}>;
  using Sparse = tess::SparseResidentWorld<TwoChunk, Schema>;
  Sparse world{tess::ResidencyConfig{2 * Sparse::page_byte_size}};

  world.ensure_resident(tess::ChunkKey{0});
  auto& page = world.chunk(tess::ChunkKey{0});
  for (std::uint64_t i = 0; i < Sparse::local_tile_count; ++i) {
    const auto tile = tess::LocalTileId{i};
    page.template field<PassableTag>(tile) = true;
    page.template field<CostTag>(tile) = 1u;
  }

  tess::PathScratch scratch;
  // Goal in the non-resident chunk is indeterminate by default. Callers may
  // explicitly choose to treat missing chunks as impassable.
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{40, 0, 0}};
  const auto indeterminate =
      tess::weighted_astar_path<Sparse, WeightedMovement>(world, request,
                                                          scratch);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
  const auto impassable = tess::weighted_astar_path<Sparse, WeightedMovement>(
      world, request, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(impassable.status, tess::PathStatus::InvalidGoal);
}

// S5.5: plan == commit. Every step weighted A* accepts for a class passes
// validate_movement_intent for that SAME class, and the block statuses are
// per class on both endpoints.
TEST(TessPathMovementClass, CommitValidationAgreesWithThePlannedClass) {
  World world;
  fill_open(world, 1);
  for (std::int64_t y = 0; y < 7; ++y) {
    world.field<PassableTag>(tess::Coord3{3, y, 0}) = false;
    world.field<ConstructionTag>(tess::Coord3{3, y, 0}) = 1;
  }

  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};
  const auto validate_every_step = [&](const tess::PathResult& result,
                                       auto class_probe) {
    using Class = decltype(class_probe);
    ASSERT_EQ(result.status, tess::PathStatus::Found);
    for (std::size_t i = 1; i < result.path.size(); ++i) {
      const auto step =
          tess::validate_movement_intent<World, Class, OccupancyTag,
                                         ReservationTag>(
              world, tess::MovementIntent{result.path[i - 1], result.path[i]});
      EXPECT_EQ(step.status, tess::MovementStatus::Moved)
          << "step " << i << " (" << result.path[i].x << "," << result.path[i].y
          << ")";
    }
  };

  tess::PathScratch walker_scratch;
  const auto walker_path =
      tess::weighted_astar_path<World, Walker>(world, request, walker_scratch);
  validate_every_step(walker_path, Walker{});

  tess::PathScratch builder_scratch;
  const auto builder_path = tess::weighted_astar_path<World, Builder>(
      world, request, builder_scratch);
  validate_every_step(builder_path, Builder{});

  // Block statuses are per class on both endpoints: the Walker may neither
  // enter nor leave a construction site, the Builder may do both.
  const auto site = tess::Coord3{3, 0, 0};
  const auto open = tess::Coord3{4, 0, 0};
  const auto into_site = tess::MovementIntent{open, site};
  const auto out_of_site = tess::MovementIntent{site, open};
  const auto walker_in =
      tess::validate_movement_intent<World, Walker, OccupancyTag,
                                     ReservationTag>(world, into_site);
  EXPECT_EQ(walker_in.status, tess::MovementStatus::ImpassableTo);
  const auto walker_out =
      tess::validate_movement_intent<World, Walker, OccupancyTag,
                                     ReservationTag>(world, out_of_site);
  EXPECT_EQ(walker_out.status, tess::MovementStatus::ImpassableFrom);
  const auto builder_in =
      tess::validate_movement_intent<World, Builder, OccupancyTag,
                                     ReservationTag>(world, into_site);
  EXPECT_EQ(builder_in.status, tess::MovementStatus::Moved);
  const auto builder_out =
      tess::validate_movement_intent<World, Builder, OccupancyTag,
                                     ReservationTag>(world, out_of_site);
  EXPECT_EQ(builder_out.status, tess::MovementStatus::Moved);
}

TEST(TessPathMovementClass, CommitRejectsRegularZeroCostDestination) {
  World world;
  fill_open(world, 1);
  const auto from = tess::Coord3{0, 0, 0};
  const auto to = tess::Coord3{1, 0, 0};
  world.field<CostTag>(to) = 0;

  const auto result =
      tess::validate_movement_intent<World, Walker, OccupancyTag,
                                     ReservationTag>(
          world, tess::MovementIntent{from, to});

  EXPECT_EQ(result.status, tess::MovementStatus::ImpassableTo);
}

TEST(TessPathMovementClass, DiagonalCommitUsesResolvedClearance) {
  World world;
  fill_open(world, 1);
  constexpr auto from = tess::Coord3{2, 2, 0};
  constexpr auto to = tess::Coord3{3, 3, 0};
  world.field<OccupancyTag>(from) = true;
  world.field<PassableTag>(tess::Coord3{3, 2, 0}) = false;

  const auto blocked =
      tess::validate_movement_intent<World, Diagonal, OccupancyTag,
                                     ReservationTag>(
          world, tess::MovementIntent{.from = from, .to = to});
  EXPECT_EQ(blocked.status, tess::MovementStatus::Blocked);

  world.field<PassableTag>(tess::Coord3{3, 2, 0}) = true;
  const auto moved = tess::commit_movement_intent<World, Diagonal, OccupancyTag,
                                                  ReservationTag>(
      world, tess::MovementIntent{.from = from, .to = to});
  EXPECT_EQ(moved.status, tess::MovementStatus::Moved);
  EXPECT_FALSE(world.field<OccupancyTag>(from));
  EXPECT_TRUE(world.field<OccupancyTag>(to));
}

TEST(TessPathMovementClass, CommitAcceptsParallelProviderTransition) {
  World world;
  fill_open(world, 1);
  constexpr auto from = tess::Coord3{2, 2, 0};
  constexpr auto to = tess::Coord3{3, 3, 0};
  world.field<OccupancyTag>(from) = true;
  world.field<PassableTag>(tess::Coord3{3, 2, 0}) = false;
  const auto provider = DiagonalBridgeProvider{};

  tess::PathScratch scratch;
  const auto path = tess::weighted_astar_path<World, Diagonal>(
      world, tess::PathRequest{from, to}, scratch,
      tess::MissingChunkPolicy::AssumeImpassable, provider);
  ASSERT_EQ(path.status, tess::PathStatus::Found);
  ASSERT_EQ(path.path.size(), 2u);
  EXPECT_EQ(path.path.back(), to);

  const auto moved = tess::commit_movement_intent<World, Diagonal, OccupancyTag,
                                                  ReservationTag>(
      world, tess::MovementIntent{.from = from, .to = to}, tess::DirtyMask{},
      provider);
  EXPECT_EQ(moved.status, tess::MovementStatus::Moved);
  EXPECT_FALSE(world.field<OccupancyTag>(from));
  EXPECT_TRUE(world.field<OccupancyTag>(to));
}

// Collects every regular probe of one tile and compares it with a direct
// reading of the world: geometry order, residency, passability, then the entry
// cost of the edge's forward destination. Covers same-chunk steps, chunk
// boundaries and the world edge from each tile.
template <typename ProbeWorld, typename Class>
void expect_face_probes_match_world(const ProbeWorld& world) {
  using Shape = typename ProbeWorld::shape_type;
  using Model = tess::ResolvedTransitionModel<ProbeWorld, Class>;
  constexpr auto size = tess::ShapeTraits<Shape>::size;
  const auto page_of = [&](tess::Coord3 coord) {
    return world.try_chunk(world.resolve(coord).chunk_key);
  };
  const auto expect_tile = [&](tess::Coord3 origin, bool reverse) {
    auto expected = std::vector<tess::TransitionProbe<>>{};
    const auto* origin_page = page_of(origin);
    const auto origin_enterable =
        origin_page != nullptr &&
        Class::passable(*origin_page, world.resolve(origin).local_tile_id);
    for (const auto step : {tess::Coord3{1, 0, 0}, tess::Coord3{-1, 0, 0},
                            tess::Coord3{0, 1, 0}, tess::Coord3{0, -1, 0},
                            tess::Coord3{0, 0, 1}, tess::Coord3{0, 0, -1}}) {
      const auto to =
          tess::Coord3{origin.x + step.x, origin.y + step.y, origin.z + step.z};
      if (!tess::contains<Shape>(to) || (reverse && !origin_enterable)) {
        continue;
      }
      auto probe = tess::TransitionProbe<>{
          .to = to,
          .to_index =
              static_cast<std::uint64_t>(tess::tile_key<Shape>(to).value)};
      const auto* page = page_of(to);
      if (page == nullptr) {
        probe.availability = tess::TransitionAvailability::MissingTopology;
        expected.push_back(probe);
        continue;
      }
      const auto priced = reverse ? origin : to;
      const std::uint64_t cost = Class::entry_cost(
          *page_of(priced), world.resolve(priced).local_tile_id);
      if (!Class::passable(*page, world.resolve(to).local_tile_id) ||
          cost == 0) {
        continue;
      }
      constexpr std::uint64_t infinite =
          std::numeric_limits<std::uint32_t>::max();
      probe.cost = static_cast<std::uint32_t>(std::min(cost, infinite));
      probe.availability = tess::TransitionAvailability::Legal;
      probe.cost_overflow = cost >= infinite;
      expected.push_back(probe);
    }

    auto actual = std::vector<tess::TransitionProbe<>>{};
    const auto collect = [&](tess::TransitionProbe<> probe) {
      actual.push_back(probe);
    };
    const auto index =
        static_cast<std::uint64_t>(tess::tile_key<Shape>(origin).value);
    if (reverse) {
      Model{}.for_each_reverse(world, origin, index, collect);
    } else {
      Model{}.for_each_forward(world, origin, index, collect);
    }
    ASSERT_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
      ASSERT_EQ(actual[i].to, expected[i].to);
      ASSERT_EQ(actual[i].to_index, expected[i].to_index);
      ASSERT_EQ(actual[i].cost, expected[i].cost);
      ASSERT_EQ(actual[i].kind, tess::TransitionKind::Regular);
      ASSERT_EQ(actual[i].availability, expected[i].availability);
      ASSERT_EQ(actual[i].cost_overflow, expected[i].cost_overflow);
    }
  };
  for (std::int64_t z = 0; z < static_cast<std::int64_t>(size.z); ++z) {
    for (std::int64_t y = 0; y < static_cast<std::int64_t>(size.y); ++y) {
      for (std::int64_t x = 0; x < static_cast<std::int64_t>(size.x); ++x) {
        SCOPED_TRACE(testing::Message() << x << "," << y << "," << z);
        expect_tile(tess::Coord3{x, y, z}, false);
        expect_tile(tess::Coord3{x, y, z}, true);
      }
    }
  }
}

template <typename ProbeWorld>
void fill_probe_chunk(ProbeWorld& world, tess::ChunkKey key) {
  auto passable = world.template field_span<PassableTag>(key);
  auto costs = world.template field_span<CostTag>(key);
  for (std::size_t i = 0; i < passable.size(); ++i) {
    const auto mixed = (i + 13 * key.value) * 2654435761U;
    passable[i] = (mixed >> 7U) % 4 != 0;
    costs[i] = (mixed >> 11U) % 6 == 0
                   ? 0
                   : static_cast<std::uint32_t>(1 + i + 100 * key.value);
  }
  costs[1] = std::numeric_limits<std::uint32_t>::max();
}

// Costs wider than 32 bits are allowed and must saturate, not wrap.
struct WideCost : mv::movement_class_tag {
  static auto passable(const auto& page, tess::LocalTileId id) -> bool {
    return DefaultClass::passable(page, id);
  }
  static auto entry_cost(const auto& page, tess::LocalTileId id)
      -> std::uint64_t {
    const std::uint64_t cost = DefaultClass::entry_cost(page, id);
    return cost % 3 == 0 ? cost << 32U : cost;
  }
};

// Counts pricing calls. The model passes const tile ids, so the other
// overloads must not be selected.
struct CountingCost : mv::movement_class_tag {
  static inline int calls = 0;
  static auto passable(const auto& page, const tess::LocalTileId& id) -> bool {
    return DefaultClass::passable(page, id);
  }
  static auto passable(const auto&, tess::LocalTileId&) -> bool {
    return false;
  }
  static auto entry_cost(const auto&, const tess::LocalTileId&)
      -> std::uint32_t {
    ++calls;
    return 1;
  }
  static auto entry_cost(const auto&, tess::LocalTileId&) -> std::uint32_t {
    return 2;
  }
};

TEST(TessPathMovementClass, FaceProbesPriceOnlyPassableNeighbors) {
  World world;
  constexpr auto center = tess::Coord3{1, 1, 0};
  world.field<PassableTag>(center) = true;
  constexpr auto index =
      static_cast<std::uint64_t>(tess::tile_key<TopDown2D>(center).value);
  const auto expect_unit = [](tess::TransitionProbe<> probe) {
    EXPECT_EQ(probe.cost, 1u);
  };
  using Model = tess::ResolvedTransitionModel<World, CountingCost>;
  const auto count_reverse = [&] {
    CountingCost::calls = 0;
    Model{}.for_each_reverse(world, center, index, expect_unit);
    return CountingCost::calls;
  };
  const auto count_forward = [&] {
    CountingCost::calls = 0;
    Model{}.for_each_forward(world, center, index, expect_unit);
    return CountingCost::calls;
  };
  EXPECT_EQ(count_reverse(), 0);
  EXPECT_EQ(count_forward(), 0);
  world.field<PassableTag>(tess::Coord3{2, 1, 0}) = true;
  world.field<PassableTag>(tess::Coord3{1, 0, 0}) = true;
  EXPECT_EQ(count_reverse(), 2);
  EXPECT_EQ(count_forward(), 2);
}

TEST(TessPathMovementClass, FaceProbesMatchWorldAcrossShapes) {
  const auto check_dense = [](auto shape) {
    using ProbeWorld = tess::AlwaysResidentWorld<decltype(shape), Schema>;
    ProbeWorld world;
    for (std::uint64_t key = 0; key < ProbeWorld::chunk_count; ++key) {
      fill_probe_chunk(world, tess::ChunkKey{key});
    }
    expect_face_probes_match_world<ProbeWorld, DefaultClass>(world);
    expect_face_probes_match_world<ProbeWorld, Walker>(world);
    expect_face_probes_match_world<ProbeWorld, WideCost>(world);
  };
  check_dense(TopDown2D{});
  check_dense(tess::Shape<tess::Extent3{8, 4, 6}, tess::Extent3{4, 2, 2}>{});
  check_dense(tess::Shape<tess::Extent3{12, 1, 8}, tess::Extent3{4, 1, 4}>{});
  check_dense(tess::Shape<tess::Extent3{3, 6, 2}, tess::Extent3{1, 2, 1}>{});
  check_dense(tess::Shape<tess::Extent3{4, 4, 2}, tess::Extent3{4, 4, 2}>{});
}

TEST(TessPathMovementClass, FaceProbesReportMissingChunksOnSparseWorlds) {
  using Sparse = tess::SparseResidentWorld<TopDown2D, Schema>;
  Sparse world{tess::ResidencyConfig{2 * Sparse::page_byte_size}};
  for (const auto key : {tess::ChunkKey{0}, tess::ChunkKey{3}}) {
    ASSERT_TRUE(world.ensure_resident(key).generation.valid());
    fill_probe_chunk(world, key);
  }
  expect_face_probes_match_world<Sparse, DefaultClass>(world);
}

TEST(TessPathMovementClass, SpecialEdgeRejectsZeroCostDestinationAtPlanTime) {
  using Class = WeightedMovement;
  World world;
  fill_open(world, 1);
  constexpr auto from = tess::Coord3{2, 2, 0};
  constexpr auto to = tess::Coord3{3, 3, 0};
  world.field<CostTag>(to) = 0;
  const auto provider = DiagonalBridgeProvider{};

  using Model =
      tess::ResolvedTransitionModel<World, Class, DiagonalBridgeProvider>;
  auto emitted_special = false;
  Model{provider}.for_each_forward(
      world, from,
      static_cast<std::uint64_t>(tess::tile_key<TopDown2D>(from).value),
      [&](tess::TransitionProbe<> probe) {
        emitted_special |=
            probe.kind == tess::TransitionKind::Special && probe.to == to &&
            probe.availability == tess::TransitionAvailability::Legal;
      });
  EXPECT_FALSE(emitted_special);

  tess::PathScratch scratch;
  const auto path = tess::weighted_astar_path<World, Class>(
      world, tess::PathRequest{from, to}, scratch,
      tess::MissingChunkPolicy::AssumeImpassable, provider);

  EXPECT_EQ(path.status, tess::PathStatus::InvalidGoal);
}

TEST(TessPathMovementClass, MissingProviderTopologyOutranksBlockedRegularEdge) {
  World world;
  fill_open(world, 1);
  constexpr auto from = tess::Coord3{2, 2, 0};
  constexpr auto to = tess::Coord3{3, 3, 0};
  world.field<OccupancyTag>(from) = true;
  world.field<PassableTag>(tess::Coord3{3, 2, 0}) = false;

  const auto result =
      tess::validate_movement_intent<World, Diagonal, OccupancyTag,
                                     ReservationTag>(
          world, tess::MovementIntent{.from = from, .to = to},
          MissingDiagonalProvider{});

  EXPECT_EQ(result.status, tess::MovementStatus::StaleTopology);
}

TEST(TessPathMovementClass, LegalRegularEdgeSkipsProviderHotPath) {
  World world;
  fill_open(world, 1);
  constexpr auto from = tess::Coord3{2, 2, 0};
  constexpr auto to = tess::Coord3{3, 3, 0};
  world.field<OccupancyTag>(from) = true;

  // A legal regular edge is already the strongest possible answer. Provider
  // enumeration is intentionally skipped here, both to preserve the common
  // movement hot path and because no provider result can outrank Legal.
  const auto commit = [&] {
    return tess::commit_movement_intent<World, Diagonal, OccupancyTag,
                                        ReservationTag>(
        world, tess::MovementIntent{.from = from, .to = to}, tess::DirtyMask{},
        ThrowingDiagonalProvider{});
  };
  auto result = tess::MovementResult{};
  EXPECT_NO_THROW(result = commit());
  EXPECT_EQ(result.status, tess::MovementStatus::Moved);
  EXPECT_FALSE(world.field<OccupancyTag>(from));
  EXPECT_TRUE(world.field<OccupancyTag>(to));
}

// S5.6: the unit route cache keys on (start, goal) only, so a runtime reused
// across classes must clear rather than serve another class's cached route.
TEST(TessPathMovementClass, RuntimeReboundToAnotherClassNeverServesStaleRoute) {
  World world;
  fill_open(world, 1);
  for (std::int64_t y = 0; y < 7; ++y) {
    world.field<PassableTag>(tess::Coord3{3, y, 0}) = false;
    world.field<ConstructionTag>(tess::Coord3{3, y, 0}) = 1;
  }

  tess::PathRequestRuntime runtime;
  runtime.reserve_requests(1);
  runtime.reserve_search_nodes(64);
  runtime.reserve_path_nodes(64);
  runtime.reserve_unit_routes(2);
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};

  // Walker detours through the y=7 gap: 21 unit steps.
  (void)runtime.submit(request);
  auto results = runtime.process_unit_cached<World, Walker>(world);
  ASSERT_EQ(results.size(), 1u);
  ASSERT_EQ(results[0].status, tess::PathStatus::Found);
  EXPECT_EQ(results[0].cost, 21u);
  EXPECT_EQ(runtime.stats().class_cache_invalidations, 0u);

  // Same (start, goal), same content versions, different class: the rebind
  // clears the unit caches and the Builder gets ITS 7-step route, not the
  // Walker's cached 21-step detour.
  runtime.clear_requests();
  (void)runtime.submit(request);
  results = runtime.process_unit_cached<World, Builder>(world);
  ASSERT_EQ(results.size(), 1u);
  ASSERT_EQ(results[0].status, tess::PathStatus::Found);
  EXPECT_EQ(results[0].cost, 7u);
  EXPECT_EQ(runtime.stats().class_cache_invalidations, 1u);

  // Rebinding back also invalidates; staying on one class does not.
  runtime.clear_requests();
  (void)runtime.submit(request);
  results = runtime.process_unit_cached<World, Builder>(world);
  EXPECT_EQ(runtime.stats().class_cache_invalidations, 1u);
  EXPECT_EQ(results[0].cost, 7u);
}

// S5.6: one movement class drives the whole tick -- pathing, precheck, and
// commit -- so two classes over one world route and move differently.
TEST(TessPathMovementClass, WeightedClassTicksRouteAndCommitPerClass) {
  // Each class gets its own world: an arrived agent's occupancy stays on its
  // goal tile, which would (correctly) block a second run sharing the world.
  const auto run_to_goal =
      [](auto class_probe) -> std::pair<std::size_t, std::size_t> {
    using Class = decltype(class_probe);
    World world;
    fill_open(world, 1);
    for (std::int64_t y = 0; y < 7; ++y) {
      world.field<PassableTag>(tess::Coord3{3, y, 0}) = false;
      world.field<ConstructionTag>(tess::Coord3{3, y, 0}) = 1;
    }
    tess::PathAgentTickState state;
    tess::PathRequestRuntime runtime;
    runtime.reserve_requests(1);
    runtime.reserve_search_nodes(64);
    runtime.reserve_path_nodes(64);
    runtime.reserve_unit_routes(1);
    tess::PathAgentState agent;
    agent.position = tess::Coord3{0, 0, 0};
    tess::set_path_agent_goal(state, agent, tess::Coord3{7, 0, 0});
    auto agents = std::span<tess::PathAgentState>{&agent, 1};

    std::size_t ticks = 0;
    std::size_t blocked = 0;
    while (agent.has_goal && ticks < 64) {
      const auto stats = tess::tick_weighted_path_agents_with_movement<
          World, Class, 64, OccupancyTag, ReservationTag>(state, world, agents,
                                                          runtime, {});
      blocked += stats.movement.movement_failures.impassable;
      ++ticks;
    }
    EXPECT_FALSE(agent.has_goal) << "agent never arrived";
    EXPECT_EQ(agent.position, (tess::Coord3{7, 0, 0}));
    return {ticks, blocked};
  };

  // Builder crosses the wall (7 steps); Walker detours (21 steps). Neither
  // ever has a movement step rejected: the commit validates with the SAME
  // class the plan used.
  const auto [builder_ticks, builder_blocked] = run_to_goal(Builder{});
  const auto [walker_ticks, walker_blocked] = run_to_goal(Walker{});
  EXPECT_EQ(builder_blocked, 0u);
  EXPECT_EQ(walker_blocked, 0u);
  EXPECT_LT(builder_ticks, walker_ticks);
}

// Regression (pre-merge review): a policy-triggered cache clear inside a
// process call zeroes the class binding; binding must happen AFTER that
// clear, or the call would refill the caches under an unbound identity a
// later class could silently reuse.
TEST(TessPathMovementClass, PolicyClearNeverUnbindsTheClassGuard) {
  World world;
  fill_open(world, 1);
  for (std::int64_t y = 0; y < 7; ++y) {
    world.field<PassableTag>(tess::Coord3{3, y, 0}) = false;
    world.field<ConstructionTag>(tess::Coord3{3, y, 0}) = 1;
  }

  tess::PathRequestRuntime runtime;
  runtime.reserve_requests(1);
  const auto policy = tess::PathRuntimeCachePolicy{
      .clear_every_world_change = 1,
  };
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};

  (void)runtime.submit(request);
  (void)runtime.process_unit_cached<World, Walker>(world, policy);

  // A world edit arms the policy clear inside the NEXT process call.
  world.mark_dirty(tess::ChunkKey{0}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{1, 1, 1}});
  runtime.clear_requests();
  (void)runtime.submit(request);
  auto results = runtime.process_unit_cached<World, Walker>(world, policy);
  ASSERT_EQ(results[0].status, tess::PathStatus::Found);
  EXPECT_EQ(results[0].cost, 21u);  // the Walker detour, freshly cached

  // Same (start, goal), other class: the Builder must get ITS route, never
  // the Walker's just-cached detour.
  runtime.clear_requests();
  (void)runtime.submit(request);
  results = runtime.process_unit_cached<World, Builder>(world, policy);
  ASSERT_EQ(results[0].status, tess::PathStatus::Found);
  EXPECT_EQ(results[0].cost, 7u);
  EXPECT_GE(runtime.stats().class_cache_invalidations, 1u);
}

// Codex review: DIRECT cached_astar_path callers get the same class guard
// the runtime has -- the route cache binds itself to the call's class and a
// rebind drops the entries instead of serving another class's route.
TEST(TessPathMovementClass, DirectRouteCacheNeverServesAnotherClass) {
  World world;
  fill_open(world, 1);
  for (std::int64_t y = 0; y < 7; ++y) {
    world.field<PassableTag>(tess::Coord3{3, y, 0}) = false;
    world.field<ConstructionTag>(tess::Coord3{3, y, 0}) = 1;
  }

  tess::PathScratch scratch;
  tess::UnitRouteCache cache;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};

  const auto walker =
      tess::cached_astar_path<World, Walker>(world, request, scratch, cache);
  ASSERT_EQ(walker.status, tess::PathStatus::Found);
  EXPECT_EQ(walker.cost, 21u);
  EXPECT_EQ(cache.stats().class_rebinds, 0u);

  const auto builder =
      tess::cached_astar_path<World, Builder>(world, request, scratch, cache);
  ASSERT_EQ(builder.status, tess::PathStatus::Found);
  EXPECT_EQ(builder.cost, 7u);
  EXPECT_EQ(cache.stats().class_rebinds, 1u);

  // Staying on one class serves the cache normally.
  const auto again =
      tess::cached_astar_path<World, Builder>(world, request, scratch, cache);
  EXPECT_EQ(again.cost, 7u);
  EXPECT_EQ(cache.stats().class_rebinds, 1u);
  EXPECT_GE(cache.stats().hits, 1u);
}

}  // namespace
