#include <gtest/gtest.h>
#include <tess/tess.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace {

struct PassableTag {};
struct CostTag {};
using WeightedMovement =
    tess::movement::MovementClass<tess::movement::Field<PassableTag>,
                                  tess::movement::FieldCost<CostTag>>;
struct StairTag {};

using Schema = tess::FieldSchema<tess::Field<PassableTag, bool>,
                                 tess::Field<CostTag, std::uint32_t>>;
using TopDown2D = tess::Shape<tess::Extent3{8, 8, 1}, tess::Extent3{4, 4, 1}>;

namespace mv = tess::movement;

using DefaultClass =
    mv::MovementClass<mv::Field<PassableTag>, mv::FieldCost<CostTag>>;
using DiagonalClass =
    mv::MovementClass<mv::Field<PassableTag>, mv::FieldCost<CostTag>,
                      mv::DiagonalSteps<mv::CornerRule::RequireBothClear>>;

struct RevisionProvider {
  std::uint64_t revision = 0;

  [[nodiscard]] auto transition_revision() const noexcept -> std::uint64_t {
    return revision;
  }

  template <typename World, typename Sink>
  void for_each_forward(const World&, tess::Coord3, Sink&&) const noexcept {}

  template <typename World, typename Sink>
  void for_each_reverse(const World&, tess::Coord3, Sink&&) const noexcept {}
};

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

// A product that has never captured dependencies must not replay as
// vacuously valid: an empty dependency set means "never validated", not
// "depends on nothing".
TEST(TessPathProduct, ProductsWithoutDependenciesAreInvalid) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);

  const tess::WeightedRouteProduct route;
  EXPECT_FALSE(route.is_valid(world));
  const tess::WeightedPortalRouteProduct portal_route;
  EXPECT_FALSE(portal_route.is_valid(world));
  const tess::DistanceFieldProduct field;
  EXPECT_FALSE(field.is_valid(world));
}

// A diagonal step under a corner rule reads its two side tiles. Across a
// chunk corner those tiles sit in chunks the path never enters, so an edit
// there must invalidate every product and cached segment holding the step.
TEST(TessPathProduct, DiagonalClearanceEditInvalidatesRoutesAndSegments) {
  using Shape = tess::Shape<tess::Extent3{12, 12, 1}, tess::Extent3{4, 4, 1}>;
  using World = tess::AlwaysResidentWorld<Shape, Schema>;
  World world;
  fill_passable(world, true);
  fill_cost(world, 1u);
  const tess::PathRequest request{{3, 3, 0}, {4, 4, 0}};
  tess::PathScratch scratch;
  tess::WeightedRouteProduct route;
  tess::WeightedPortalRouteProduct portal;
  tess::WeightedPortalRouteProduct cached_portal;
  tess::WeightedPortalSegmentCache cache;
  auto view = cache.for_class<DiagonalClass>();
  const auto built = tess::build_weighted_route_product<World, DiagonalClass>(
      world, request, scratch, route);
  ASSERT_EQ(built.status, tess::PathStatus::Found);
  ASSERT_EQ(built.path.size(), 2u);
  // Both endpoint chunks and both clearance chunks, nothing else.
  EXPECT_EQ(route.dependencies().size(), 4u);
  const auto stitched =
      tess::build_weighted_portal_route_product<World, DiagonalClass>(
          world, request, {}, scratch, portal);
  ASSERT_EQ(stitched.status, tess::PathStatus::Found);
  const auto cached =
      tess::build_weighted_portal_route_product<World, DiagonalClass>(
          world, request, {}, scratch, cache, cached_portal);
  ASSERT_EQ(cached.status, tess::PathStatus::Found);
  std::vector<tess::Coord3> path;
  ASSERT_TRUE(view.lookup_append(world, request, path).found);

  const auto block = [&](tess::Coord3 coord) {
    world.field<PassableTag>(coord) = false;
    world.mark_content_changed(
        tess::chunk_key<Shape>(tess::chunk_coord<Shape>(coord)));
  };
  // An edit in an unrelated chunk keeps everything replayable.
  block({8, 8, 0});
  EXPECT_TRUE(route.is_valid(world));
  EXPECT_TRUE(portal.is_valid(world));
  EXPECT_TRUE(cached_portal.is_valid(world));
  path.clear();
  EXPECT_TRUE(view.lookup_append(world, request, path).found);
  path.clear();

  // (4,3) is a clearance tile of the step, in a chunk the path never enters.
  block({4, 3, 0});
  EXPECT_EQ(tess::weighted_route_product_path(world, route).status,
            tess::PathStatus::NotComputed);
  EXPECT_EQ(tess::weighted_portal_route_product_path(world, portal).status,
            tess::PathStatus::NotComputed);
  EXPECT_EQ(
      tess::weighted_portal_route_product_path(world, cached_portal).status,
      tess::PathStatus::NotComputed);
  EXPECT_FALSE(view.lookup_append(world, request, path).found);
  EXPECT_TRUE(path.empty());

  const auto rebuilt =
      tess::build_weighted_portal_route_product<World, DiagonalClass>(
          world, request, {}, scratch, cache, cached_portal);
  ASSERT_EQ(rebuilt.status, tess::PathStatus::Found);
  EXPECT_EQ(rebuilt.path.size(), 3u);
}

// Clearance capture adds chunks only where a diagonal crosses a chunk
// boundary: the dependency set follows the path, not its neighborhood.
TEST(TessPathProduct, DiagonalRouteDependenciesFollowThePath) {
  using Shape = tess::Shape<tess::Extent3{12, 12, 1}, tess::Extent3{4, 4, 1}>;
  using World = tess::AlwaysResidentWorld<Shape, Schema>;
  World world;
  fill_passable(world, true);
  fill_cost(world, 1u);
  tess::PathScratch scratch;
  tess::WeightedRouteProduct route;

  // Three diagonal steps inside one chunk.
  ASSERT_EQ((tess::build_weighted_route_product<World, DiagonalClass>(
                 world, {{0, 0, 0}, {3, 3, 0}}, scratch, route))
                .status,
            tess::PathStatus::Found);
  EXPECT_EQ(route.dependencies().size(), 1u);

  // A straight run along a chunk border enters three chunks and reads no
  // clearance, so the bordering row of chunks stays out of the set.
  ASSERT_EQ((tess::build_weighted_route_product<World, DiagonalClass>(
                 world, {{0, 3, 0}, {11, 3, 0}}, scratch, route))
                .status,
            tess::PathStatus::Found);
  EXPECT_EQ(route.dependencies().size(), 3u);
}

// Validation runs before the readers' own shape checks, so it must reject a
// dependency key the queried world does not contain without reading it.
TEST(TessPathProduct, DenseProductsRejectSmallerWorld) {
  using Two = tess::Shape<tess::Extent3{2, 1, 1}, tess::Extent3{1, 1, 1}>;
  using One = tess::Shape<tess::Extent3{1, 1, 1}, tess::Extent3{1, 1, 1}>;
  using Source = tess::AlwaysResidentWorld<Two, Schema>;
  using Other = tess::AlwaysResidentWorld<One, Schema>;
  Source source;
  Other other;
  fill_passable(source, true);
  fill_cost(source, 1u);
  fill_passable(other, true);
  fill_cost(other, 1u);
  tess::GoalSet goals;
  goals.add({0, 0, 0});
  tess::DistanceFieldProduct product;
  tess::DistanceFieldScratch field_scratch;
  ASSERT_EQ((tess::build_distance_field_product<Source, PassableTag>(
                 source, goals, product, field_scratch))
                .status,
            tess::PathStatus::Found);
  EXPECT_FALSE(product.is_valid(other));
  EXPECT_EQ((tess::distance_field_product_path<Other, PassableTag>(
                 other, {0, 0, 0}, product, field_scratch))
                .status,
            tess::PathStatus::NotComputed);

  tess::PathScratch scratch;
  tess::WeightedRouteProduct route;
  ASSERT_EQ((tess::build_weighted_route_product<Source, DefaultClass>(
                 source, {{0, 0, 0}, {1, 0, 0}}, scratch, route))
                .status,
            tess::PathStatus::Found);
  EXPECT_TRUE(route.is_valid(source));
  EXPECT_FALSE(route.is_valid(other));
  EXPECT_EQ(tess::weighted_route_product_path(other, route).status,
            tess::PathStatus::NotComputed);
}

// Chunk keys and content versions do not identify a shape: two untouched
// worlds agree on every version, and a small world's keys also exist in a
// larger one, where they name other chunks. A route product therefore
// replays only against the shape it was built for.
TEST(TessPathProduct, RouteProductsRejectAnotherShape) {
  using LargeShape =
      tess::Shape<tess::Extent3{64, 64, 1}, tess::Extent3{4, 4, 1}>;
  using Small = tess::AlwaysResidentWorld<TopDown2D, Schema>;
  using Large = tess::AlwaysResidentWorld<LargeShape, Schema>;
  Small small;
  Large large;
  fill_passable(small, true);
  fill_cost(small, 1u);
  fill_passable(large, true);
  fill_cost(large, 1u);
  const tess::PathRequest request{{0, 0, 0}, {7, 7, 0}};
  tess::PathScratch scratch;

  tess::WeightedRouteProduct route;
  ASSERT_EQ((tess::build_weighted_route_product<Small, DefaultClass>(
                 small, request, scratch, route))
                .status,
            tess::PathStatus::Found);
  EXPECT_TRUE(route.is_valid(small));
  EXPECT_FALSE(route.is_valid(large));
  EXPECT_EQ(tess::weighted_route_product_path(large, route).status,
            tess::PathStatus::NotComputed);
  EXPECT_EQ(tess::weighted_route_product_path(small, route).status,
            tess::PathStatus::Found);

  tess::WeightedPortalRouteProduct portal;
  tess::WeightedPortalSegmentCache cache;
  const auto expect_bound = [&](const tess::PathResult& built) {
    ASSERT_EQ(built.status, tess::PathStatus::Found);
    EXPECT_TRUE(portal.is_valid(small));
    EXPECT_FALSE(portal.is_valid(large));
    EXPECT_EQ(tess::weighted_portal_route_product_path(large, portal).status,
              tess::PathStatus::NotComputed);
    EXPECT_EQ(tess::weighted_portal_route_product_path(small, portal).status,
              tess::PathStatus::Found);
  };
  expect_bound(tess::build_weighted_portal_route_product<Small, DefaultClass>(
      small, request, {}, scratch, portal));
  expect_bound(tess::build_weighted_portal_route_product<Small, DefaultClass>(
      small, request, {}, scratch, cache, portal));
  expect_bound(
      tess::build_weighted_chunk_portal_route_product<Small, DefaultClass>(
          small, request, scratch, portal));
}

template <typename World>
void load_open_chunk(World& world, tess::Coord3 coord) {
  using Shape = typename World::shape_type;
  const auto key = tess::chunk_key<Shape>(tess::chunk_coord<Shape>(coord));
  ASSERT_TRUE(world.ensure_resident(key).generation.valid());
  auto& page = world.chunk(key);
  std::ranges::fill(page.template field_span<PassableTag>(), true);
  std::ranges::fill(page.template field_span<CostTag>(), 1u);
}

// The segment cache accepts sparse worlds. A segment must miss, not read
// missing metadata, once a chunk it depends on is evicted, and must keep
// missing after that chunk is rematerialized with a restarted content
// version. Segments that do not depend on the chunk stay served.
TEST(TessPathProduct, SparseSegmentMissesAfterEvictionAndReload) {
  using Shape = tess::Shape<tess::Extent3{12, 4, 1}, tess::Extent3{4, 4, 1}>;
  using World = tess::SparseResidentWorld<Shape, Schema>;
  World world{tess::ResidencyConfig{2 * World::page_byte_size}};
  load_open_chunk(world, {0, 0, 0});
  load_open_chunk(world, {4, 0, 0});
  const tess::PathRequest crossing{{0, 0, 0}, {5, 0, 0}};
  const tess::PathRequest local{{0, 1, 0}, {3, 1, 0}};
  tess::PathScratch scratch;
  tess::WeightedPortalSegmentCache cache;
  auto view = cache.for_class<DefaultClass>();
  for (const auto request : {crossing, local}) {
    const auto result =
        tess::weighted_astar_path<World, DefaultClass>(world, request, scratch);
    ASSERT_EQ(result.status, tess::PathStatus::Found);
    view.store(world, request, result);
  }
  std::vector<tess::Coord3> path;
  ASSERT_TRUE(view.lookup_append(world, crossing, path).found);
  ASSERT_TRUE(view.lookup_append(world, local, path).found);

  path.clear();
  const auto evicted = tess::chunk_key<Shape>(tess::ChunkCoord3{1, 0, 0});
  ASSERT_TRUE(world.evict(evicted));
  EXPECT_FALSE(view.lookup_append(world, crossing, path).found);
  EXPECT_TRUE(path.empty());
  EXPECT_TRUE(view.lookup_append(world, local, path).found);

  // The reloaded page has the content version the evicted page had.
  path.clear();
  load_open_chunk(world, {4, 0, 0});
  EXPECT_FALSE(view.lookup_append(world, crossing, path).found);
  EXPECT_TRUE(path.empty());
  cache.sweep_stale(world);
  EXPECT_EQ(cache.size(), 1u);
  EXPECT_TRUE(view.lookup_append(world, local, path).found);
}

// RequireOneClear lets a diagonal pass beside a non-resident chunk. The
// cached step then depends on that chunk staying absent.
TEST(TessPathProduct, SparseSegmentTracksAbsentClearanceChunk) {
  using OneClearClass =
      mv::MovementClass<mv::Field<PassableTag>, mv::FieldCost<CostTag>,
                        mv::DiagonalSteps<mv::CornerRule::RequireOneClear>>;
  using Shape = tess::Shape<tess::Extent3{8, 8, 1}, tess::Extent3{4, 4, 1}>;
  using World = tess::SparseResidentWorld<Shape, Schema>;
  World world{tess::ResidencyConfig{4 * World::page_byte_size}};
  load_open_chunk(world, {0, 0, 0});
  load_open_chunk(world, {4, 4, 0});
  load_open_chunk(world, {4, 0, 0});
  const tess::PathRequest request{{3, 3, 0}, {4, 4, 0}};
  tess::PathScratch scratch;
  const auto result =
      tess::weighted_astar_path<World, OneClearClass>(world, request, scratch);
  ASSERT_EQ(result.status, tess::PathStatus::Found);
  ASSERT_EQ(result.path.size(), 2u);
  tess::WeightedPortalSegmentCache cache;
  auto view = cache.for_class<OneClearClass>();
  view.store(world, request, result);
  std::vector<tess::Coord3> path;
  ASSERT_TRUE(view.lookup_append(world, request, path).found);

  path.clear();
  load_open_chunk(world, {0, 4, 0});
  EXPECT_FALSE(view.lookup_append(world, request, path).found);
  EXPECT_TRUE(path.empty());
}

// Diagonal models price steps in fixed-point ticks. Every result a weighted
// product returns, built or replayed, reports that model's scale.
TEST(TessPathProduct, WeightedRoutesPreserveResolvedCostScale) {
  using World = tess::AlwaysResidentWorld<TopDown2D, Schema>;
  World world;
  fill_passable(world, true);
  fill_cost(world, 1u);
  const tess::PathRequest request{{0, 0, 0}, {3, 3, 0}};
  tess::PathScratch scratch;
  const auto exact =
      tess::weighted_astar_path<World, DiagonalClass>(world, request, scratch);
  ASSERT_EQ(exact.status, tess::PathStatus::Found);
  ASSERT_EQ(exact.cost_scale, 128u);
  const auto exact_cost = exact.cost;
  const auto expect_scaled = [&](const tess::PathResult& result) {
    EXPECT_EQ(result.status, tess::PathStatus::Found);
    EXPECT_EQ(result.cost, exact_cost);
    EXPECT_EQ(result.cost_scale, 128u);
  };
  tess::WeightedRouteProduct route;
  expect_scaled(tess::build_weighted_route_product<World, DiagonalClass>(
      world, request, scratch, route));
  expect_scaled(tess::weighted_route_product_path(world, route));

  tess::WeightedPortalRouteProduct portal;
  tess::WeightedPortalSegmentCache cache;
  expect_scaled(tess::build_weighted_portal_route_product<World, DiagonalClass>(
      world, request, {}, scratch, portal));
  expect_scaled(tess::weighted_portal_route_product_path(world, portal));
  for (int build = 0; build < 2; ++build) {
    expect_scaled(
        tess::build_weighted_portal_route_product<World, DiagonalClass>(
            world, request, {}, scratch, cache, portal));
    expect_scaled(tess::weighted_portal_route_product_path(world, portal));
  }
  expect_scaled(
      tess::build_weighted_chunk_portal_route_product<World, DiagonalClass>(
          world, request, scratch, portal));
  expect_scaled(tess::weighted_portal_route_product_path(world, portal));
  expect_scaled(tess::build_weighted_chunk_portal_route_product_cached<
                World, DiagonalClass>(world, request, scratch, cache, portal));

  // Failure results and their replays carry the scale too.
  const tess::PathRequest invalid{{0, 0, 0}, {8, 8, 0}};
  const auto rejected =
      tess::build_weighted_chunk_portal_route_product<World, DiagonalClass>(
          world, invalid, scratch, portal);
  EXPECT_EQ(rejected.status, tess::PathStatus::InvalidGoal);
  EXPECT_EQ(rejected.cost_scale, 128u);
  world.field<PassableTag>({3, 3, 0}) = false;
  const auto blocked = tess::build_weighted_route_product<World, DiagonalClass>(
      world, request, scratch, route);
  EXPECT_EQ(blocked.status, tess::PathStatus::InvalidGoal);
  EXPECT_EQ(blocked.cost_scale, 128u);
  const auto replayed = tess::weighted_route_product_path(world, route);
  EXPECT_EQ(replayed.status, tess::PathStatus::InvalidGoal);
  EXPECT_EQ(replayed.cost_scale, 128u);
}

// Waypoints taken from an earlier search result view the scratch that the
// builder's own segment searches reuse. The builders stitch from the
// product's copy, so the route matches one built from independent storage.
TEST(TessPathProduct, PortalStitchingAcceptsWaypointsBorrowedFromScratch) {
  using Shape = tess::Shape<tess::Extent3{16, 16, 1}, tess::Extent3{8, 8, 1}>;
  using World = tess::AlwaysResidentWorld<Shape, Schema>;
  World world;
  fill_passable(world, true);
  fill_cost(world, 1u);
  const tess::PathRequest request{{0, 0, 0}, {15, 15, 0}};
  tess::PathScratch scratch;
  tess::PathScratch reference_scratch;
  tess::WeightedPortalRouteProduct reference_product;
  for (const bool use_cache : {false, true}) {
    SCOPED_TRACE(use_cache);
    const auto seed = tess::weighted_astar_path<World, DefaultClass>(
        world, {request.goal, request.start}, scratch);
    ASSERT_EQ(seed.status, tess::PathStatus::Found);
    ASSERT_GE(seed.path.size(), 3u);
    const auto waypoints = seed.path.span().subspan(1, 2);
    const std::array copied{waypoints[0], waypoints[1]};
    const auto expected =
        tess::build_weighted_portal_route_product<World, DefaultClass>(
            world, request, copied, reference_scratch, reference_product);
    ASSERT_EQ(expected.status, tess::PathStatus::Found);

    tess::WeightedPortalRouteProduct product;
    tess::WeightedPortalSegmentCache cache;
    const auto result =
        use_cache
            ? tess::build_weighted_portal_route_product<World, DefaultClass>(
                  world, request, waypoints, scratch, cache, product)
            : tess::build_weighted_portal_route_product<World, DefaultClass>(
                  world, request, waypoints, scratch, product);
    EXPECT_EQ(result.status, expected.status);
    EXPECT_EQ(result.cost, expected.cost);
    EXPECT_TRUE(std::ranges::equal(result.path, expected.path));
    EXPECT_TRUE(std::ranges::equal(product.waypoints(), copied));
  }
}

// A NoPath product must not replay after a world edit that could open the
// route: failure results capture every chunk content version, so any edit
// invalidates them.
TEST(TessPathProduct, WeightedRouteProductNoPathInvalidatesAfterOpeningEdit) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);
  for (std::int64_t y = 0; y < 8; ++y) {
    world.template field<PassableTag>(tess::Coord3{4, y, 0}) = false;
  }

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedRouteProduct product;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};

  const auto built =
      tess::build_weighted_route_product<decltype(world), WeightedMovement>(
          world, request, scratch, product);
  ASSERT_EQ(built.status, tess::PathStatus::NoPath);
  EXPECT_EQ(product.dependencies().size(), decltype(world)::chunk_count);
  EXPECT_TRUE(product.is_valid(world));

  world.template field<PassableTag>(tess::Coord3{4, 0, 0}) = true;
  world.mark_dirty(tess::ChunkKey{1}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{4, 0, 0}, tess::Extent3{1, 1, 1}});
  EXPECT_FALSE(product.is_valid(world));

  const auto rebuilt =
      tess::build_weighted_route_product<decltype(world), WeightedMovement>(
          world, request, scratch, product);
  EXPECT_EQ(rebuilt.status, tess::PathStatus::Found);
}

TEST(TessPathProduct,
     WeightedPortalRouteProductFailureInvalidatesAfterOpeningEdit) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);
  for (std::int64_t y = 0; y < 8; ++y) {
    world.template field<PassableTag>(tess::Coord3{4, y, 0}) = false;
  }

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalRouteProduct product;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};
  const auto waypoints = std::array{tess::Coord3{2, 2, 0}};

  const auto built =
      tess::build_weighted_portal_route_product<decltype(world),
                                                WeightedMovement>(
          world, request, waypoints, scratch, product);
  ASSERT_EQ(built.status, tess::PathStatus::NoPath);
  EXPECT_EQ(product.dependencies().size(), decltype(world)::chunk_count);

  world.template field<PassableTag>(tess::Coord3{4, 0, 0}) = true;
  world.mark_dirty(tess::ChunkKey{1}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{4, 0, 0}, tess::Extent3{1, 1, 1}});
  EXPECT_FALSE(product.is_valid(world));

  const auto rebuilt =
      tess::build_weighted_portal_route_product<decltype(world),
                                                WeightedMovement>(
          world, request, waypoints, scratch, product);
  EXPECT_EQ(rebuilt.status, tess::PathStatus::Found);
}

// Rebuilding a product from its own waypoints() span must not read the
// cleared vector it points into.
TEST(TessPathProduct, WeightedPortalRouteProductRebuildsFromOwnWaypoints) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalRouteProduct product;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 7, 0}};
  const auto waypoints = std::array{tess::Coord3{4, 3, 0}};

  const auto built =
      tess::build_weighted_portal_route_product<decltype(world),
                                                WeightedMovement>(
          world, request, waypoints, scratch, product);
  ASSERT_EQ(built.status, tess::PathStatus::Found);
  const auto first_cost = built.cost;
  const auto first_size = built.path.size();

  const auto rebuilt =
      tess::build_weighted_portal_route_product<decltype(world),
                                                WeightedMovement>(
          world, request, product.waypoints(), scratch, product);
  ASSERT_EQ(rebuilt.status, tess::PathStatus::Found);
  EXPECT_EQ(rebuilt.cost, first_cost);
  EXPECT_EQ(rebuilt.path.size(), first_size);
  ASSERT_EQ(product.waypoints().size(), 1u);
  EXPECT_EQ(product.waypoints().front(), (tess::Coord3{4, 3, 0}));
}

// The segment-cache overload must uphold the same failure-dependency
// contract as the direct builder.
TEST(TessPathProduct, SegmentCacheOverloadFailureInvalidatesAfterOpeningEdit) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);
  for (std::int64_t y = 0; y < 8; ++y) {
    world.template field<PassableTag>(tess::Coord3{4, y, 0}) = false;
  }

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalSegmentCache cache;
  tess::WeightedPortalRouteProduct product;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 0, 0}};
  const auto waypoints = std::array{tess::Coord3{2, 2, 0}};

  const auto built =
      tess::build_weighted_portal_route_product<decltype(world),
                                                WeightedMovement>(
          world, request, waypoints, scratch, cache, product);
  ASSERT_EQ(built.status, tess::PathStatus::NoPath);
  EXPECT_EQ(product.dependencies().size(), decltype(world)::chunk_count);

  world.template field<PassableTag>(tess::Coord3{4, 0, 0}) = true;
  world.mark_dirty(tess::ChunkKey{1}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{4, 0, 0}, tess::Extent3{1, 1, 1}});
  EXPECT_FALSE(product.is_valid(world));

  const auto rebuilt =
      tess::build_weighted_portal_route_product<decltype(world),
                                                WeightedMovement>(
          world, request, waypoints, scratch, cache, product);
  EXPECT_EQ(rebuilt.status, tess::PathStatus::Found);
}

// The segment-cache overload must also survive rebuild-from-own-waypoints.
TEST(TessPathProduct, SegmentCacheOverloadRebuildsFromOwnWaypoints) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalSegmentCache cache;
  tess::WeightedPortalRouteProduct product;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 7, 0}};
  const auto waypoints = std::array{tess::Coord3{4, 3, 0}};

  const auto built =
      tess::build_weighted_portal_route_product<decltype(world),
                                                WeightedMovement>(
          world, request, waypoints, scratch, cache, product);
  ASSERT_EQ(built.status, tess::PathStatus::Found);
  const auto first_cost = built.cost;
  const auto first_size = built.path.size();

  const auto rebuilt =
      tess::build_weighted_portal_route_product<decltype(world),
                                                WeightedMovement>(
          world, request, product.waypoints(), scratch, cache, product);
  ASSERT_EQ(rebuilt.status, tess::PathStatus::Found);
  EXPECT_EQ(rebuilt.cost, first_cost);
  EXPECT_EQ(rebuilt.path.size(), first_size);
  ASSERT_EQ(product.waypoints().size(), 1u);
  EXPECT_EQ(product.waypoints().front(), (tess::Coord3{4, 3, 0}));
}

// A span into product.path_ (a previously returned PathResult.path) is also
// product-owned storage; rebuilding through it must not read cleared or
// freshly overwritten path nodes.
TEST(TessPathProduct, WeightedPortalRouteProductRebuildsFromOwnPathSpan) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalRouteProduct product;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 7, 0}};
  const auto waypoints = std::array{tess::Coord3{4, 3, 0}};

  const auto built =
      tess::build_weighted_portal_route_product<decltype(world),
                                                WeightedMovement>(
          world, request, waypoints, scratch, product);
  ASSERT_EQ(built.status, tess::PathStatus::Found);
  const auto replay = tess::weighted_portal_route_product_path(world, product);
  ASSERT_EQ(replay.status, tess::PathStatus::Found);
  const auto node_count = replay.path.size();

  const auto rebuilt =
      tess::build_weighted_portal_route_product<decltype(world),
                                                WeightedMovement>(
          world, request, replay.path, scratch, product);
  ASSERT_EQ(rebuilt.status, tess::PathStatus::Found);
  EXPECT_EQ(product.waypoints().size(), node_count);
}

// Trivially invalid requests must not depend on every chunk: an InvalidGoal
// product depends only on the offending tile's chunk, so unrelated edits
// keep the replay valid.
TEST(TessPathProduct, InvalidGoalProductDependsOnlyOnOffendingChunk) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);
  world.template field<PassableTag>(tess::Coord3{7, 7, 0}) = false;

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedRouteProduct product;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 7, 0}};

  const auto built =
      tess::build_weighted_route_product<decltype(world), WeightedMovement>(
          world, request, scratch, product);
  ASSERT_EQ(built.status, tess::PathStatus::InvalidGoal);
  EXPECT_LT(product.dependencies().size(), decltype(world)::chunk_count);

  world.mark_dirty(tess::ChunkKey{1}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{4, 0, 0}, tess::Extent3{1, 1, 1}});
  EXPECT_TRUE(product.is_valid(world));
  EXPECT_EQ(tess::weighted_route_product_path(world, product).status,
            tess::PathStatus::InvalidGoal);

  world.template field<PassableTag>(tess::Coord3{7, 7, 0}) = true;
  world.mark_dirty(tess::ChunkKey{3}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{7, 7, 0}, tess::Extent3{1, 1, 1}});
  EXPECT_FALSE(product.is_valid(world));

  const auto rebuilt =
      tess::build_weighted_route_product<decltype(world), WeightedMovement>(
          world, request, scratch, product);
  EXPECT_EQ(rebuilt.status, tess::PathStatus::Found);
}

TEST(TessPathProduct, AutomaticPortalInvalidEndpointTracksOnlyEndpointChunks) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);
  world.template field<PassableTag>(tess::Coord3{0, 0, 0}) = false;

  tess::PathScratch scratch;
  scratch.reserve_nodes(64);
  tess::WeightedPortalRouteProduct product;
  const auto request =
      tess::PathRequest{tess::Coord3{0, 0, 0}, tess::Coord3{7, 7, 0}};

  const auto built =
      tess::build_weighted_chunk_portal_route_product<decltype(world),
                                                      WeightedMovement>(
          world, request, scratch, product);
  ASSERT_EQ(built.status, tess::PathStatus::InvalidStart);
  EXPECT_FALSE(product.dependencies().empty());

  world.mark_dirty(tess::ChunkKey{1}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{4, 0, 0}, tess::Extent3{1, 1, 1}});
  EXPECT_TRUE(product.is_valid(world));
  EXPECT_EQ(tess::weighted_portal_route_product_path(world, product).status,
            tess::PathStatus::InvalidStart);

  world.template field<PassableTag>(tess::Coord3{0, 0, 0}) = true;
  world.mark_dirty(tess::ChunkKey{0}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{1, 1, 1}});
  EXPECT_FALSE(product.is_valid(world));
  EXPECT_EQ(tess::weighted_portal_route_product_path(world, product).status,
            tess::PathStatus::NotComputed);
}

// A fully-blocked chunk is never touched by the flood, but its chunks must
// still invalidate the product: an edit that opens it changes reachability.
TEST(TessPathProduct, DistanceFieldProductInvalidatesAfterUnreachedChunkEdit) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);
  for (std::int64_t y = 0; y < 4; ++y) {
    for (std::int64_t x = 4; x < 8; ++x) {
      world.template field<PassableTag>(tess::Coord3{x, y, 0}) = false;
    }
  }

  tess::DistanceFieldScratch scratch;
  scratch.reserve_nodes(64);
  tess::GoalSet goals;
  goals.add(tess::Coord3{0, 0, 0});
  tess::DistanceFieldProduct product;

  ASSERT_EQ((tess::build_distance_field_product<decltype(world), PassableTag>(
                 world, goals, product, scratch))
                .status,
            tess::PathStatus::Found);
  ASSERT_EQ((tess::distance_field_product_path<decltype(world), PassableTag>(
                 world, tess::Coord3{0, 7, 0}, product, scratch))
                .status,
            tess::PathStatus::Found);

  world.template field<PassableTag>(tess::Coord3{4, 0, 0}) = true;
  world.mark_dirty(tess::ChunkKey{1}, tess::DirtyMask{1u},
                   tess::Box3{tess::Coord3{4, 0, 0}, tess::Extent3{1, 1, 1}});
  EXPECT_FALSE(product.is_valid(world));

  ASSERT_EQ((tess::build_distance_field_product<decltype(world), PassableTag>(
                 world, goals, product, scratch))
                .status,
            tess::PathStatus::Found);
  EXPECT_EQ((tess::distance_field_product_path<decltype(world), PassableTag>(
                 world, tess::Coord3{4, 0, 0}, product, scratch))
                .status,
            tess::PathStatus::Found);
}

TEST(TessPathProduct, DiagonalProductMatchesResolvedUnitSearch) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 7);
  tess::DistanceFieldScratch scratch;
  tess::GoalSet goals;
  goals.add(tess::Coord3{3, 3, 0});
  tess::DistanceFieldProduct product;

  ASSERT_EQ((tess::build_distance_field_product<decltype(world), DiagonalClass>(
                 world, goals, product, scratch))
                .status,
            tess::PathStatus::Found);
  const auto result =
      tess::distance_field_product_path<decltype(world), DiagonalClass>(
          world, tess::Coord3{0, 0, 0}, product, scratch);

  ASSERT_EQ(result.status, tess::PathStatus::Found);
  EXPECT_EQ(result.cost, 3u * 181u);
  EXPECT_EQ(result.cost_scale, 128u);
  ASSERT_EQ(result.path.size(), 4u);
  EXPECT_EQ(result.path[1], (tess::Coord3{1, 1, 0}));
}

TEST(TessPathProduct, AxialHexProductUsesSixRegularNeighbors) {
  using HexShape = tess::Shape<tess::Extent3{8, 8, 1}, tess::Extent3{4, 4, 1},
                               tess::lattice::HexAxial>;
  using HexWorld = tess::AlwaysResidentWorld<HexShape, Schema>;
  HexWorld world;
  fill_passable(world, true);
  fill_cost(world, 1);
  tess::DistanceFieldScratch scratch;
  tess::GoalSet goals;
  goals.add(tess::Coord3{3, 0, 0});
  tess::DistanceFieldProduct product;

  ASSERT_EQ((tess::build_distance_field_product<HexWorld, DefaultClass>(
                 world, goals, product, scratch))
                .status,
            tess::PathStatus::Found);
  const auto result = tess::distance_field_product_path<HexWorld, DefaultClass>(
      world, tess::Coord3{1, 2, 0}, product, scratch);

  ASSERT_EQ(result.status, tess::PathStatus::Found);
  EXPECT_EQ(result.cost, 2u);
  EXPECT_EQ(result.cost_scale, 1u);
  ASSERT_EQ(result.path.size(), 3u);
  EXPECT_EQ(result.path[1], (tess::Coord3{2, 1, 0}));
}

TEST(TessPathProduct, ProductRejectsAnotherResolvedModel) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);
  tess::DistanceFieldScratch scratch;
  tess::GoalSet goals;
  goals.add(tess::Coord3{3, 3, 0});
  tess::DistanceFieldProduct product;

  ASSERT_EQ((tess::build_distance_field_product<decltype(world), DefaultClass>(
                 world, goals, product, scratch))
                .status,
            tess::PathStatus::Found);
  const auto result =
      tess::distance_field_product_path<decltype(world), DiagonalClass>(
          world, tess::Coord3{0, 0, 0}, product, scratch);

  EXPECT_EQ(result.status, tess::PathStatus::NotComputed);
}

TEST(TessPathProduct, CacheNormalizesRawTagAndIdentityClass) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);
  tess::DistanceFieldScratch scratch;
  tess::GoalSet goals;
  goals.add(tess::Coord3{3, 3, 0});
  tess::DistanceFieldProduct product;
  tess::FieldProductCache cache;

  ASSERT_EQ((tess::build_distance_field_product<decltype(world), PassableTag>(
                 world, goals, product, scratch))
                .status,
            tess::PathStatus::Found);
  ASSERT_TRUE((cache.store<decltype(world), PassableTag>(std::move(product))));

  EXPECT_NE(
      (cache.lookup<decltype(world), mv::UnitCostFieldMovement<PassableTag>>(
          world, goals)),
      nullptr);
}

TEST(TessPathProduct, CacheRejectsStoringAProductUnderAnotherShape) {
  // A transposed shape has the same tile, chunk and local-tile counts, so
  // only the shape and chunk extents tell the two keys apart. Every reader
  // rejects such a product; the store must too, rather than count it a hit.
  using Wide = tess::Shape<tess::Extent3{16, 8, 1}, tess::Extent3{4, 4, 1}>;
  using Tall = tess::Shape<tess::Extent3{8, 16, 1}, tess::Extent3{4, 4, 1}>;
  using WideWorld = tess::AlwaysResidentWorld<Wide, Schema>;
  using TallWorld = tess::AlwaysResidentWorld<Tall, Schema>;
  static_assert(WideWorld::chunk_count == TallWorld::chunk_count);
  static_assert(WideWorld::local_tile_count == TallWorld::local_tile_count);
  WideWorld wide;
  fill_passable(wide, true);
  tess::DistanceFieldScratch scratch;
  tess::GoalSet goals;
  goals.add(tess::Coord3{1, 1, 0});
  tess::FieldProductCache cache;

  const auto build = [&](tess::DistanceFieldProduct& product) {
    ASSERT_EQ((tess::build_distance_field_product<WideWorld, PassableTag>(
                   wide, goals, product, scratch))
                  .status,
              tess::PathStatus::Found);
  };
  tess::DistanceFieldProduct product;
  build(product);
  EXPECT_FALSE((cache.store<TallWorld, PassableTag>(std::move(product))));
  tess::DistanceFieldProduct reusing;
  build(reusing);
  EXPECT_EQ((cache.store_reusing<TallWorld, PassableTag>(reusing)), nullptr);
  EXPECT_EQ(cache.stats().entries, 0u);

  tess::DistanceFieldProduct matching;
  build(matching);
  EXPECT_TRUE((cache.store<WideWorld, PassableTag>(std::move(matching))));
}

TEST(TessPathProduct, ProviderProductAndCacheStampStairModel) {
  using StairSchema = tess::FieldSchema<tess::Field<PassableTag, bool>,
                                        tess::Field<CostTag, std::uint32_t>,
                                        tess::Field<StairTag, std::uint8_t>>;
  using StairShape =
      tess::Shape<tess::Extent3{4, 4, 2}, tess::Extent3{4, 4, 2}>;
  using StairWorld = tess::AlwaysResidentWorld<StairShape, StairSchema>;
  StairWorld world;
  fill_passable(world, true);
  fill_cost(world, 1);
  constexpr auto foot = tess::Coord3{1, 1, 0};
  constexpr auto landing = tess::Coord3{2, 1, 1};
  world.field<StairTag>(foot) =
      static_cast<std::uint8_t>(tess::StairDirection::PositiveX);
  const auto provider = tess::StairTransitions<StairTag>{};
  tess::DistanceFieldScratch scratch;
  tess::GoalSet goals;
  goals.add(landing);
  tess::DistanceFieldProduct product;

  ASSERT_EQ((tess::build_distance_field_product<StairWorld, DefaultClass>(
                 world, goals, product, scratch, provider))
                .status,
            tess::PathStatus::Found);
  const auto result =
      tess::distance_field_product_path<StairWorld, DefaultClass>(
          world, foot, product, scratch, provider);
  ASSERT_EQ(result.status, tess::PathStatus::Found);
  EXPECT_EQ(result.cost, 1u);
  EXPECT_EQ(result.path.size(), 2u);
  EXPECT_EQ((tess::distance_field_product_path<StairWorld, DefaultClass>(
                 world, foot, product, scratch))
                .status,
            tess::PathStatus::NotComputed);

  tess::FieldProductCache cache;
  EXPECT_FALSE((cache.store<StairWorld, DefaultClass>(std::move(product))));
  ASSERT_EQ((tess::build_distance_field_product<StairWorld, DefaultClass>(
                 world, goals, product, scratch, provider))
                .status,
            tess::PathStatus::Found);
  ASSERT_TRUE(
      (cache.store<StairWorld, DefaultClass>(std::move(product), provider)));
  EXPECT_NE((cache.lookup<StairWorld, DefaultClass>(world, goals, provider)),
            nullptr);
  EXPECT_EQ((cache.lookup<StairWorld, DefaultClass>(world, goals)), nullptr);
}

TEST(TessPathProduct, ProductRejectsChangedProviderRevision) {
  tess::AlwaysResidentWorld<TopDown2D, Schema> world;
  fill_passable(world, true);
  fill_cost(world, 1);
  tess::DistanceFieldScratch scratch;
  tess::GoalSet goals;
  goals.add(tess::Coord3{3, 3, 0});
  tess::DistanceFieldProduct product;
  auto provider = RevisionProvider{7};

  ASSERT_EQ((tess::build_distance_field_product<decltype(world), DefaultClass>(
                 world, goals, product, scratch, provider))
                .status,
            tess::PathStatus::Found);
  tess::FieldProductCache cache;
  ASSERT_TRUE((cache.store<decltype(world), DefaultClass>(std::move(product),
                                                          provider)));

  ++provider.revision;
  EXPECT_EQ(
      (cache.lookup<decltype(world), DefaultClass>(world, goals, provider)),
      nullptr);
}

}  // namespace
