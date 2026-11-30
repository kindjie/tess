#include <gtest/gtest.h>
#include <tess/tess.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include "allocation_counter.h"

namespace {

struct TerrainTag {};
struct CostTag {};
struct ExtentTag {};

constexpr auto DirtyTerrain = tess::DirtyMask{1u << 0u};
constexpr auto DirtyCost = tess::DirtyMask{1u << 1u};
constexpr auto ActiveFire = tess::ActiveMask{1u << 0u};

using TerrainField = tess::Field<TerrainTag, std::uint16_t>;
using CostField = tess::Field<CostTag, float>;
using Schema = tess::FieldSchema<TerrainField, CostField>;

// A bounded world far too large to ever materialize densely: 1,000,000 x
// 1,000,000 x 256 tiles in 32 x 32 x 8 chunks is ~3e10 chunks. An
// AlwaysResident world of this shape cannot be constructed; a sparse one
// with a small byte budget constructs instantly. Its footprint is the fixed
// slot pool (capacity pages sized to the budget), allocated once up front —
// resident_byte_size() reports occupancy of that pool, not lazy growth.
using HugeSparse = tess::Shape<tess::Extent3{1'000'000, 1'000'000, 256},
                               tess::Extent3{32, 32, 8}>;
using Small = tess::Shape<tess::Extent3{128, 128, 1}, tess::Extent3{32, 32, 1}>;

template <typename Shape>
using Sparse = tess::SparseResidentWorld<Shape, Schema>;

template <typename Shape>
[[nodiscard]] auto page_bytes() -> std::size_t {
  return Sparse<Shape>::page_byte_size;
}

template <typename Shape>
[[nodiscard]] auto sorted_resident(const Sparse<Shape>& world)
    -> std::vector<std::uint64_t> {
  std::vector<std::uint64_t> keys;
  for (const auto key : world.resident_chunk_keys()) {
    keys.push_back(key.value);
  }
  std::sort(keys.begin(), keys.end());
  return keys;
}

TEST(TessChunkDirectory, FullKeySpaceSupportsLookupEraseAndSlotReuse) {
  tess::detail::ChunkDirectory directory;
  directory.reset(4, 4);

  directory.insert(tess::ChunkKey{3}, 1);
  directory.insert(tess::ChunkKey{0}, 3);
  EXPECT_EQ(directory.find(tess::ChunkKey{3}), 1u);
  EXPECT_EQ(directory.find(tess::ChunkKey{0}), 3u);
  EXPECT_EQ(directory.find(tess::ChunkKey{2}),
            tess::detail::ChunkDirectory::npos);
  EXPECT_EQ(directory.find(tess::ChunkKey{4}),
            tess::detail::ChunkDirectory::npos);

  EXPECT_TRUE(directory.erase(tess::ChunkKey{3}));
  EXPECT_FALSE(directory.erase(tess::ChunkKey{3}));
  directory.insert(tess::ChunkKey{3}, 2);
  EXPECT_EQ(directory.find(tess::ChunkKey{3}), 2u);
}

TEST(TessChunkDirectory, BoundedCapacitySupportsSparseLargeKeys) {
  tess::detail::ChunkDirectory directory;
  directory.reset(2, 1'000'000'000ull);

  directory.insert(tess::ChunkKey{999'999'999ull}, 0);
  directory.insert(tess::ChunkKey{123'456'789ull}, 1);
  EXPECT_EQ(directory.find(tess::ChunkKey{999'999'999ull}), 0u);
  EXPECT_EQ(directory.find(tess::ChunkKey{123'456'789ull}), 1u);
  EXPECT_TRUE(directory.erase(tess::ChunkKey{999'999'999ull}));
  EXPECT_EQ(directory.find(tess::ChunkKey{999'999'999ull}),
            tess::detail::ChunkDirectory::npos);
  EXPECT_EQ(directory.find(tess::ChunkKey{123'456'789ull}), 1u);
}

TEST(TessResidency, HugeSparseWorldConstructsAndStaysEmptyUntilResident) {
  Sparse<HugeSparse> world{tess::ResidencyConfig{4 * page_bytes<HugeSparse>()}};

  static_assert(Sparse<HugeSparse>::chunk_count > 1'000'000'000ull,
                "HugeSparse must be far too large to materialize densely.");

  EXPECT_EQ(world.capacity(), 4u);
  EXPECT_EQ(world.resident_count(), 0u);
  EXPECT_EQ(world.resident_byte_size(), 0u);
  EXPECT_EQ(world.byte_budget(), 4 * page_bytes<HugeSparse>());
  EXPECT_TRUE(world.resident_chunk_keys().empty());

  // In-bounds vs out-of-bounds is distinct from residency.
  EXPECT_TRUE(world.contains(tess::ChunkKey{0}));
  EXPECT_TRUE(
      world.contains(tess::ChunkKey{Sparse<HugeSparse>::chunk_count - 1}));
  EXPECT_FALSE(world.contains(tess::ChunkKey{Sparse<HugeSparse>::chunk_count}));
  EXPECT_FALSE(world.is_resident(tess::ChunkKey{0}));
}

TEST(TessResidency, TinyBudgetClampsCapacityToOneWithoutUb) {
  // A budget smaller than one page must still yield a usable world (capacity
  // 1), never a zero-capacity world that would evict from an empty slot set.
  // This path is unguarded in release (asserts compile out), so it must be a
  // runtime clamp.
  Sparse<Small> world{tess::ResidencyConfig{page_bytes<Small>() / 2}};
  EXPECT_EQ(world.capacity(), 1u);

  world.ensure_resident(tess::ChunkKey{0});
  world.ensure_resident(tess::ChunkKey{1});  // evicts 0
  EXPECT_EQ(world.resident_count(), 1u);
  EXPECT_TRUE(world.is_resident(tess::ChunkKey{1}));
  EXPECT_FALSE(world.is_resident(tess::ChunkKey{0}));
}

TEST(TessResidency, OversizedBudgetClampsCapacityToChunkCount) {
  for (const auto budget :
       {20 * page_bytes<Small>(), std::numeric_limits<std::size_t>::max()}) {
    Sparse<Small> world{tess::ResidencyConfig{budget}};
    ASSERT_EQ(world.capacity(), Sparse<Small>::chunk_count);
    EXPECT_EQ(world.byte_budget(), budget);
    EXPECT_EQ(world.resident_count(), 0u);

    for (std::uint64_t chunk = 0; chunk < Sparse<Small>::chunk_count; ++chunk) {
      world.ensure_resident(tess::ChunkKey{chunk});
    }
    EXPECT_EQ(world.resident_count(), Sparse<Small>::chunk_count);
  }
}

TEST(TessResidency, EnsureResidentValueInitializesChunkAndReportsResidency) {
  Sparse<Small> world{tess::ResidencyConfig{8 * page_bytes<Small>()}};
  constexpr auto key = tess::ChunkKey{5};

  EXPECT_FALSE(world.is_resident(key));
  EXPECT_EQ(world.try_chunk(key), nullptr);
  EXPECT_EQ(world.try_meta(key), nullptr);

  const auto handle = world.ensure_resident(key);
  EXPECT_EQ(handle.key, key);
  EXPECT_TRUE(world.is_resident(key));
  EXPECT_TRUE(world.valid(handle));
  EXPECT_EQ(world.resident_count(), 1u);
  EXPECT_EQ(world.resident_byte_size(), page_bytes<Small>());

  auto* page = world.try_chunk(key);
  ASSERT_NE(page, nullptr);
  EXPECT_EQ(page->chunk_key(), key);
  EXPECT_EQ(page->chunk_coord(), tess::chunk_coord<Small>(key));

  // This scalar field's value-initialized state is zero.
  for (const auto value : page->field_span<TerrainTag>()) {
    EXPECT_EQ(value, 0u);
  }
  page->field<TerrainTag>(tess::LocalTileId{3}) = 42;
  EXPECT_EQ(world.chunk(key).field<TerrainTag>(tess::LocalTileId{3}), 42);
}

TEST(TessResidency, RematerializationValueInitializesNonzeroDefaultFields) {
  using ExtentSchema = tess::FieldSchema<tess::Field<ExtentTag, tess::Extent3>>;
  using ExtentWorld = tess::SparseResidentWorld<Small, ExtentSchema>;
  ExtentWorld world{tess::ResidencyConfig{ExtentWorld::page_byte_size}};
  constexpr auto first = tess::ChunkKey{0};
  constexpr auto second = tess::ChunkKey{1};

  world.ensure_resident(first);
  for (const auto value : world.chunk(first).field_span<ExtentTag>()) {
    EXPECT_EQ(value, tess::Extent3{});
    EXPECT_EQ(value.z, 1u);
  }
  world.chunk(first).field<ExtentTag>(tess::LocalTileId{3}) = {4, 5, 6};

  world.ensure_resident(second);
  ASSERT_FALSE(world.is_resident(first));
  world.ensure_resident(first);
  for (const auto value : world.chunk(first).field_span<ExtentTag>()) {
    EXPECT_EQ(value, tess::Extent3{});
    EXPECT_EQ(value.z, 1u);
  }
}

TEST(TessResidency, CoordinateAccessorsResolveThroughResidentChunks) {
  Sparse<Small> world{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  constexpr auto coord = tess::Coord3{40, 20, 0};
  const auto resolved = world.resolve(coord);

  // try_field is residency-tolerant: null before the chunk is resident, even
  // though the coordinate is in bounds.
  EXPECT_EQ(world.try_field<TerrainTag>(coord), nullptr);
  EXPECT_FALSE(world.is_resident(resolved.chunk_key));

  world.ensure_resident(resolved.chunk_key);
  world.field<TerrainTag>(coord) = 55;
  world.field<CostTag>(coord) = 2.25F;

  auto* terrain = world.try_field<TerrainTag>(coord);
  ASSERT_NE(terrain, nullptr);
  EXPECT_EQ(*terrain, 55);
  EXPECT_FLOAT_EQ(world.field<CostTag>(coord), 2.25F);
  EXPECT_EQ(world.field_span<TerrainTag>(
                resolved.chunk_key)[resolved.local_tile_id.value],
            55);

  // Out-of-bounds coordinates resolve to nullptr/nullopt regardless.
  EXPECT_FALSE(world.try_resolve(tess::Coord3{-1, 0, 0}).has_value());
  EXPECT_EQ(world.try_field<TerrainTag>(tess::Coord3{128, 0, 0}), nullptr);
}

TEST(TessResidency, ResidentMetadataProtocolMatchesDenseSemantics) {
  Sparse<Small> world{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  constexpr auto key = tess::ChunkKey{2};
  const auto bounds =
      tess::Box3{tess::Coord3{64, 32, 0}, tess::Extent3{2, 2, 1}};
  world.ensure_resident(key);

  world.mark_topology_dirty(key, DirtyTerrain, bounds);
  EXPECT_EQ(world.dirty_mask(key), DirtyTerrain);
  EXPECT_EQ(world.meta(key).topology_version, tess::TopologyVersion{1});

  const auto observed = world.observe_dirty(key, DirtyTerrain);
  EXPECT_EQ(observed.mask, DirtyTerrain);
  world.mark_dirty(key, DirtyCost, bounds);  // advances generation
  EXPECT_FALSE(world.clear_dirty_observed(key, observed));
  EXPECT_EQ(world.dirty_mask(key), DirtyTerrain | DirtyCost);

  const auto refreshed = world.observe_dirty(key, DirtyTerrain | DirtyCost);
  EXPECT_TRUE(world.clear_dirty_observed(key, refreshed));
  EXPECT_EQ(world.dirty_mask(key), tess::DirtyMask{});

  world.mark_active(key, ActiveFire);
  EXPECT_EQ(world.chunk_activity(key), tess::ChunkActivity::Active);
}

TEST(TessResidency, MarkContentChangedPreservesResidentMetadataAndLruState) {
  Sparse<Small> world{tess::ResidencyConfig{2 * page_bytes<Small>()}};
  constexpr auto key = tess::ChunkKey{2};
  constexpr auto newer = tess::ChunkKey{3};
  constexpr auto incoming = tess::ChunkKey{4};
  const auto bounds =
      tess::Box3{tess::Coord3{64, 32, 0}, tess::Extent3{2, 2, 1}};
  const auto handle = world.ensure_resident(key);
  world.ensure_resident(newer);
  world.mark_dirty(key, DirtyTerrain, bounds);
  world.mark_topology_rebuilt(key);
  world.mark_active(key, ActiveFire);
  const auto observed = world.observe_dirty(key, DirtyTerrain);
  const auto before = world.meta(key);
  const auto dirty_mask_snapshot = world.dirty_mask(key);
  const auto dirty_bounds = world.dirty_bounds(key);
  const auto active_mask_snapshot = world.active_mask(key);
  const auto generation = world.residency_generation(key);

  static_assert(noexcept(world.mark_content_changed(key)));
  {
    tess_test::ScopedAllocationCounter counter;
    world.mark_content_changed(key);
    EXPECT_EQ(counter.count(), 0u);
    EXPECT_EQ(counter.bytes(), 0u);
  }

  EXPECT_TRUE(world.valid(handle));
  EXPECT_EQ(world.residency_generation(key), generation);
  EXPECT_EQ(world.meta(key).content_version,
            tess::ContentVersion{before.content_version.value + 1});
  EXPECT_EQ(world.meta(key).topology_version, before.topology_version);
  EXPECT_EQ(world.chunk_activity(key), tess::ChunkActivity::Active);
  EXPECT_EQ(world.active_category_count(key), 1u);
  EXPECT_EQ(world.meta(key).entity_count, before.entity_count);
  EXPECT_EQ(world.dirty_mask(key), dirty_mask_snapshot);
  EXPECT_EQ(world.dirty_bounds(key), dirty_bounds);
  EXPECT_EQ(world.active_mask(key), active_mask_snapshot);
  EXPECT_FALSE(world.clear_dirty_observed(key, observed));
  EXPECT_EQ(world.dirty_mask(key), DirtyTerrain);

  // Content notification is not residency access: the older key remains the
  // LRU victim when a third chunk arrives.
  world.ensure_resident(incoming);
  EXPECT_FALSE(world.is_resident(key));
  EXPECT_TRUE(world.is_resident(newer));
  EXPECT_TRUE(world.is_resident(incoming));
}

TEST(TessResidency, OutOfBoundsKeysAreNeverResidentAndYieldNullptr) {
  Sparse<Small> world{tess::ResidencyConfig{2 * page_bytes<Small>()}};
  const auto oob = tess::ChunkKey{Sparse<Small>::chunk_count};

  EXPECT_FALSE(world.contains(oob));
  EXPECT_FALSE(world.is_resident(oob));
  EXPECT_EQ(world.try_chunk(oob), nullptr);
  EXPECT_EQ(world.try_meta(oob), nullptr);
  EXPECT_EQ(world.residency_generation(oob), tess::ResidencyGeneration{});
}

// ensure_resident is the only residency entry point with no checked
// counterpart. The read paths above already refuse an out-of-range key;
// the load path used to accept one and, in the directory's direct-slot
// mode, index its slot table by the key itself -- a write past the end
// in any build with assertions compiled out.
TEST(TessResidency, EnsureResidentRefusesOutOfBoundsKeysWithoutWriting) {
  // A budget equal to the chunk count selects direct-slot mode, where the
  // key indexes the slot table directly.
  Sparse<Small> world{
      tess::ResidencyConfig{Sparse<Small>::chunk_count * page_bytes<Small>()}};
  const auto oob = tess::ChunkKey{Sparse<Small>::chunk_count};
  const auto valid_key = tess::ChunkKey{3};

  world.ensure_resident(valid_key);
  const auto before = world.resident_count();

  const auto handle = world.ensure_resident(oob);

  EXPECT_FALSE(world.valid(handle));
  EXPECT_EQ(handle.generation, tess::ResidencyGeneration{});
  EXPECT_FALSE(world.is_resident(oob));
  EXPECT_EQ(world.resident_count(), before);
  // The in-bounds neighbour is untouched.
  EXPECT_TRUE(world.is_resident(valid_key));
}

TEST(TessResidency, EnsureResidentIsIdempotentAndPreservesData) {
  Sparse<Small> world{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  constexpr auto key = tess::ChunkKey{2};

  const auto first = world.ensure_resident(key);
  world.chunk(key).field<CostTag>(tess::LocalTileId{7}) = 3.5F;

  const auto second = world.ensure_resident(key);
  EXPECT_EQ(first.generation, second.generation);
  EXPECT_EQ(world.resident_count(), 1u);
  EXPECT_FLOAT_EQ(world.chunk(key).field<CostTag>(tess::LocalTileId{7}), 3.5F);
}

TEST(TessResidency, ByteBudgetCapsResidentBytesUnderLruEviction) {
  Sparse<Small> world{tess::ResidencyConfig{2 * page_bytes<Small>()}};
  ASSERT_EQ(world.capacity(), 2u);

  world.ensure_resident(tess::ChunkKey{0});
  world.ensure_resident(tess::ChunkKey{1});
  EXPECT_EQ(world.resident_count(), 2u);
  EXPECT_LE(world.resident_byte_size(), world.byte_budget());

  // Touch 0 so 1 is the least-recently-used victim.
  EXPECT_TRUE(world.touch(tess::ChunkKey{0}));
  world.ensure_resident(tess::ChunkKey{2});

  EXPECT_EQ(world.resident_count(), 2u);
  EXPECT_LE(world.resident_byte_size(), world.byte_budget());
  EXPECT_TRUE(world.is_resident(tess::ChunkKey{0}));
  EXPECT_FALSE(world.is_resident(tess::ChunkKey{1}));
  EXPECT_TRUE(world.is_resident(tess::ChunkKey{2}));
}

// Pins the intrusive list's remaining unlink branch -- removing the MRU
// tail while it has a live predecessor (explicit evict of the newest
// chunk) -- and that multi-victim pressure eviction still walks the
// surviving list in true LRU order afterwards.
TEST(TessResidency, ExplicitMruEvictionKeepsLruOrderForLaterVictims) {
  Sparse<Small> world{tess::ResidencyConfig{3 * page_bytes<Small>()}};
  ASSERT_EQ(world.capacity(), 3u);

  // Oldest -> newest: 0, 1, 2; chunk 2 is the MRU tail.
  world.ensure_resident(tess::ChunkKey{0});
  world.ensure_resident(tess::ChunkKey{1});
  world.ensure_resident(tess::ChunkKey{2});

  // Tail unlink with a live predecessor (1 becomes the new tail).
  EXPECT_TRUE(world.evict(tess::ChunkKey{2}));
  EXPECT_EQ(world.resident_count(), 2u);

  world.ensure_resident(tess::ChunkKey{3});  // reuses the freed slot
  world.ensure_resident(tess::ChunkKey{4});  // pressure-evicts 0
  EXPECT_FALSE(world.is_resident(tess::ChunkKey{0}));
  EXPECT_TRUE(world.is_resident(tess::ChunkKey{1}));
  world.ensure_resident(tess::ChunkKey{5});  // pressure-evicts 1
  EXPECT_FALSE(world.is_resident(tess::ChunkKey{1}));
  EXPECT_TRUE(world.is_resident(tess::ChunkKey{3}));
  EXPECT_TRUE(world.is_resident(tess::ChunkKey{4}));
  EXPECT_TRUE(world.is_resident(tess::ChunkKey{5}));
}

TEST(TessResidency, RematerializedChunkHasFreshGenerationAndData) {
  Sparse<Small> world{tess::ResidencyConfig{1 * page_bytes<Small>()}};
  ASSERT_EQ(world.capacity(), 1u);
  constexpr auto key = tess::ChunkKey{4};

  const auto original = world.ensure_resident(key);
  world.chunk(key).field<TerrainTag>(tess::LocalTileId{1}) = 99;

  // Force eviction of `key` by making a different chunk resident.
  world.ensure_resident(tess::ChunkKey{5});
  EXPECT_FALSE(world.is_resident(key));
  EXPECT_FALSE(world.valid(original));
  EXPECT_EQ(world.residency_generation(key), tess::ResidencyGeneration{});

  const auto rematerialized = world.ensure_resident(tess::ChunkKey{4});
  EXPECT_GT(rematerialized.generation.value, original.generation.value);
  EXPECT_FALSE(world.valid(original));
  EXPECT_TRUE(world.valid(rematerialized));
  // The rematerialized chunk is a fresh, value-initialized page; the old write
  // is gone.
  EXPECT_EQ(world.chunk(key).field<TerrainTag>(tess::LocalTileId{1}), 0u);
}

// A DirtyObservation is only safe to honor while it describes the same
// residency interval it was taken in. Rematerializing a chunk used to restart
// its version at zero, so an observation taken before an eviction could
// compare equal to a mark made after rematerialization and clear work it never
// saw -- exactly what the ChunkMeta contract promises cannot happen.
TEST(TessResidency,
     DirtyObservationDoesNotSurviveEvictionAndRematerialization) {
  Sparse<Small> world{tess::ResidencyConfig{1 * page_bytes<Small>()}};
  ASSERT_EQ(world.capacity(), 1u);
  constexpr auto key = tess::ChunkKey{4};
  constexpr auto other = tess::ChunkKey{5};
  const auto bounds = tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{2, 2, 1}};

  world.ensure_resident(key);
  world.mark_dirty(key, DirtyTerrain, bounds);
  const auto observed = world.observe_dirty(key, DirtyTerrain);
  ASSERT_EQ(observed.mask, DirtyTerrain);

  // Evict and rematerialize. The rebuild the observation belonged to is gone.
  world.ensure_resident(other);
  ASSERT_FALSE(world.is_resident(key));
  world.ensure_resident(key);

  // New residency interval, new work, marked dirty again.
  world.mark_dirty(key, DirtyTerrain, bounds);
  ASSERT_EQ(world.dirty_mask(key), DirtyTerrain);

  // The stale observation must be refused, and the new mark must stand.
  EXPECT_FALSE(world.clear_dirty_observed(key, observed));
  EXPECT_EQ(world.dirty_mask(key), DirtyTerrain);

  // An observation taken in the current interval still works.
  const auto fresh = world.observe_dirty(key, DirtyTerrain);
  EXPECT_TRUE(world.clear_dirty_observed(key, fresh));
  EXPECT_EQ(world.dirty_mask(key), tess::DirtyMask{});
}

// The same hazard one step removed: a slot reused by a *different* key
// and then handed back must not make an old observation honorable.
TEST(TessResidency, DirtyObservationDoesNotSurviveSlotReuseByAnotherChunk) {
  Sparse<Small> world{tess::ResidencyConfig{1 * page_bytes<Small>()}};
  constexpr auto key = tess::ChunkKey{6};
  constexpr auto other = tess::ChunkKey{7};
  const auto bounds = tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{1, 1, 1}};

  world.ensure_resident(key);
  world.mark_dirty(key, DirtyTerrain, bounds);
  const auto observed = world.observe_dirty(key, DirtyTerrain);

  // The other chunk takes the slot and dirties it, then gives it back.
  world.ensure_resident(other);
  world.mark_dirty(other, DirtyTerrain, bounds);
  world.ensure_resident(key);
  world.mark_dirty(key, DirtyCost, bounds);

  EXPECT_FALSE(world.clear_dirty_observed(key, observed));
  EXPECT_EQ(world.dirty_mask(key), DirtyCost);
}

// Block iteration is documented as deterministic when the domain comes
// from a provided builder. A sparse world enumerates matches in residency
// order, which depends on load and eviction history rather than content,
// so two histories reaching the same resident set used to yield different
// visit orders -- and a non-commutative kernel a different result.
TEST(TessResidency, DirtyChunkDomainIsOrderedRegardlessOfResidencyHistory) {
  const auto bounds = tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{1, 1, 1}};
  const auto keys = std::vector<tess::ChunkKey>{
      tess::ChunkKey{1}, tess::ChunkKey{2}, tess::ChunkKey{3}};

  const auto domain_after = [&](std::span<const tess::ChunkKey> load_order) {
    Sparse<Small> world{tess::ResidencyConfig{3 * page_bytes<Small>()}};
    for (const auto key : load_order) {
      world.ensure_resident(key);
    }
    for (const auto key : keys) {
      world.ensure_resident(key);
      world.mark_dirty(key, DirtyTerrain, bounds);
    }
    const auto domain = tess::dirty_chunk_domain(world, DirtyTerrain);
    return std::vector<tess::ChunkKey>{domain.keys().begin(),
                                       domain.keys().end()};
  };

  // Second history churns the slots so residency order differs.
  const auto churn = std::vector<tess::ChunkKey>{
      tess::ChunkKey{3}, tess::ChunkKey{9}, tess::ChunkKey{1},
      tess::ChunkKey{8}, tess::ChunkKey{2}};

  const auto plain = domain_after(std::span{keys});
  const auto churned = domain_after(std::span{churn});

  ASSERT_EQ(plain.size(), keys.size());
  EXPECT_TRUE(std::is_sorted(
      plain.begin(), plain.end(),
      [](tess::ChunkKey a, tess::ChunkKey b) { return a.value < b.value; }));
  std::vector<std::uint64_t> plain_values;
  std::vector<std::uint64_t> churned_values;
  plain_values.reserve(plain.size());
  churned_values.reserve(churned.size());
  for (const auto key : plain) {
    plain_values.push_back(key.value);
  }
  for (const auto key : churned) {
    churned_values.push_back(key.value);
  }
  EXPECT_EQ(plain_values, churned_values);
}

TEST(TessResidency, ExplicitEvictReleasesResidencyAndBytes) {
  Sparse<Small> world{tess::ResidencyConfig{4 * page_bytes<Small>()}};

  world.ensure_resident(tess::ChunkKey{1});
  world.ensure_resident(tess::ChunkKey{3});
  EXPECT_EQ(world.resident_count(), 2u);

  EXPECT_TRUE(world.evict(tess::ChunkKey{1}));
  EXPECT_FALSE(world.evict(tess::ChunkKey{1}));  // already gone
  EXPECT_FALSE(world.is_resident(tess::ChunkKey{1}));
  EXPECT_TRUE(world.is_resident(tess::ChunkKey{3}));
  EXPECT_EQ(world.resident_count(), 1u);
  EXPECT_EQ(world.resident_byte_size(), page_bytes<Small>());
}

TEST(TessResidency, ResidentChunkKeysEnumerateExactlyTheResidentSet) {
  Sparse<Small> world{tess::ResidencyConfig{4 * page_bytes<Small>()}};

  world.ensure_resident(tess::ChunkKey{7});
  world.ensure_resident(tess::ChunkKey{2});
  world.ensure_resident(tess::ChunkKey{9});
  world.evict(tess::ChunkKey{2});
  world.ensure_resident(tess::ChunkKey{5});

  EXPECT_EQ(sorted_resident(world), (std::vector<std::uint64_t>{5, 7, 9}));
}

TEST(TessResidency, DirtyEnumerationVisitsOnlyResidentChunks) {
  Sparse<Small> world{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  const auto one = tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{1, 1, 1}};

  world.ensure_resident(tess::ChunkKey{1});
  world.ensure_resident(tess::ChunkKey{6});
  world.ensure_resident(tess::ChunkKey{3});

  world.mark_dirty(tess::ChunkKey{6}, DirtyTerrain, one);
  world.mark_dirty(tess::ChunkKey{1}, DirtyTerrain | DirtyCost, one);

  auto dirty = world.dirty_chunks(DirtyTerrain);
  std::sort(dirty.begin(), dirty.end(), [](tess::ChunkKey a, tess::ChunkKey b) {
    return a.value < b.value;
  });
  EXPECT_EQ(dirty, (std::vector<tess::ChunkKey>{tess::ChunkKey{1},
                                                tess::ChunkKey{6}}));

  world.mark_active(tess::ChunkKey{3}, ActiveFire);
  EXPECT_EQ(world.active_chunks(ActiveFire),
            (std::vector<tess::ChunkKey>{tess::ChunkKey{3}}));
  EXPECT_EQ(world.chunk_activity(tess::ChunkKey{3}),
            tess::ChunkActivity::Active);
}

TEST(TessResidency, ResidencySurvivesProbeChainDeletionUnderKeyCollisions) {
  // Exercise the directory's backward-shift deletion by churning many keys
  // through a small residency window; every surviving key must remain
  // findable and every evicted key must report non-resident.
  Sparse<Small> world{tess::ResidencyConfig{3 * page_bytes<Small>()}};
  ASSERT_EQ(world.capacity(), 3u);

  for (std::uint64_t round = 0; round < 64; ++round) {
    const auto key = tess::ChunkKey{round % Sparse<Small>::chunk_count};
    world.ensure_resident(key);
    ASSERT_TRUE(world.is_resident(key));
    ASSERT_LE(world.resident_count(), world.capacity());
    for (const auto resident : world.resident_chunk_keys()) {
      ASSERT_NE(world.try_chunk(resident), nullptr);
      ASSERT_TRUE(world.is_resident(resident));
    }
  }
}

TEST(TessResidency, WarmResidentSetAccessDoesNotAllocate) {
  Sparse<Small> world{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  const std::vector<tess::ChunkKey> warm = {
      tess::ChunkKey{0}, tess::ChunkKey{1}, tess::ChunkKey{2},
      tess::ChunkKey{3}};

  // Warm up: materialize the full resident window once (allocations allowed).
  for (const auto key : warm) {
    world.ensure_resident(key);
  }

  std::uint64_t observed = 0;
  {
    tess_test::ScopedAllocationCounter counter;
    for (std::uint64_t i = 0; i < 1024; ++i) {
      const auto key = warm[i % warm.size()];
      const auto handle = world.ensure_resident(key);
      EXPECT_TRUE(world.valid(handle));
      world.touch(key);
      auto& page = world.chunk(key);
      page.field<TerrainTag>(tess::LocalTileId{0}) =
          static_cast<std::uint16_t>(i);
      observed += page.field<TerrainTag>(tess::LocalTileId{0});
    }
    EXPECT_EQ(counter.count(), 0u);
  }
  EXPECT_GT(observed, 0u);
}

TEST(TessResidency, EvictionReusingSlotsStaysWithinCapacityAllocations) {
  // After the slot pool is warm, eviction/rematerialization churn must not
  // allocate:
  // slots and the directory are fixed-capacity.
  Sparse<Small> world{tess::ResidencyConfig{2 * page_bytes<Small>()}};

  world.ensure_resident(tess::ChunkKey{0});
  world.ensure_resident(tess::ChunkKey{1});

  {
    tess_test::ScopedAllocationCounter counter;
    for (std::uint64_t i = 0; i < 512; ++i) {
      world.ensure_resident(tess::ChunkKey{i % Sparse<Small>::chunk_count});
    }
    EXPECT_EQ(counter.count(), 0u);
  }
  EXPECT_LE(world.resident_count(), world.capacity());
}

using DenseSmall = tess::AlwaysResidentWorld<Small, Schema>;
using SparseSmall = Sparse<Small>;

TEST(TessNodeIndexSpace, DenseSpaceIsIdentityOverTheWholeTileCount) {
  DenseSmall world;
  const tess::detail::NodeIndexSpace<DenseSmall> space{world};

  static_assert(tess::detail::NodeIndexSpace<DenseSmall>::is_dense,
                "AlwaysResident node index space must be dense.");
  EXPECT_EQ(space.capacity_hint(),
            DenseSmall::chunk_count * DenseSmall::local_tile_count);

  // Every tile is resident and maps to itself, so dense A* indexes node
  // arrays exactly as it did before the trait existed.
  for (const std::uint64_t index : {0ull, 1ull, 1023ull, 5000ull}) {
    EXPECT_TRUE(space.is_resident_index(index));
    EXPECT_EQ(space.offset(index), index);
  }
}

TEST(TessNodeIndexSpace, SparseSpaceMapsResidentTilesIntoBudgetedOffsets) {
  SparseSmall world{tess::ResidencyConfig{2 * page_bytes<Small>()}};
  const tess::detail::NodeIndexSpace<SparseSmall> space{world};

  static_assert(!tess::detail::NodeIndexSpace<SparseSmall>::is_dense,
                "SparseResident node index space must not be dense.");
  EXPECT_EQ(space.capacity_hint(),
            world.capacity() * SparseSmall::local_tile_count);

  // Chunk (0,0,0) is key 0; chunk (1,0,0) is key 1 for this 4-wide shape.
  const auto index0 = tess::tile_key<Small>(tess::Coord3{0, 0, 0}).value;
  const auto index1 = tess::tile_key<Small>(tess::Coord3{32, 0, 0}).value;

  // Nothing is resident yet, so neither tile has a node-array offset.
  EXPECT_FALSE(space.is_resident_index(index0));
  EXPECT_FALSE(space.is_resident_index(index1));

  world.ensure_resident(tess::ChunkKey{0});
  EXPECT_TRUE(space.is_resident_index(index0));
  EXPECT_FALSE(space.is_resident_index(index1));

  const auto slot0 = world.resident_slot(tess::ChunkKey{0});
  EXPECT_EQ(space.offset(index0), slot0 * SparseSmall::local_tile_count);
  EXPECT_LT(space.offset(index0), space.capacity_hint());

  // A second resident chunk occupies a disjoint offset block bounded by the
  // per-chunk tile count, so node arrays never alias across resident chunks.
  world.ensure_resident(tess::ChunkKey{1});
  const auto slot1 = world.resident_slot(tess::ChunkKey{1});
  EXPECT_NE(slot0, slot1);
  EXPECT_EQ(space.offset(index1), slot1 * SparseSmall::local_tile_count);
  EXPECT_LT(space.offset(index1), space.capacity_hint());

  const auto lo0 = slot0 * SparseSmall::local_tile_count;
  const auto lo1 = slot1 * SparseSmall::local_tile_count;
  EXPECT_TRUE(lo0 + SparseSmall::local_tile_count <= lo1 ||
              lo1 + SparseSmall::local_tile_count <= lo0);
}

TEST(TessNodeIndexSpace, OffsetUsesResidentSlotNotChunkKey) {
  // Materialize chunks out of key order so a chunk's resident slot differs from
  // its key. An offset() that indexed by chunk key instead of slot would stay
  // in bounds on this tiny world and silently corrupt; assert the slot mapping.
  SparseSmall world{tess::ResidencyConfig{2 * page_bytes<Small>()}};
  world.ensure_resident(tess::ChunkKey{1});  // takes the first slot
  world.ensure_resident(tess::ChunkKey{0});  // takes the second slot
  const tess::detail::NodeIndexSpace<SparseSmall> space{world};

  const auto slot_of_key0 = world.resident_slot(tess::ChunkKey{0});
  ASSERT_NE(slot_of_key0, static_cast<std::size_t>(0));  // slot != key value 0
  const auto index0 = tess::tile_key<Small>(tess::Coord3{0, 0, 0}).value;
  EXPECT_EQ(space.offset(index0), slot_of_key0 * SparseSmall::local_tile_count);
}

// Materializes `key` and marks every tile in it passable (a freshly resident
// page's scalar terrain field is value-initialized to zero, so the search
// needs tiles turned on).
void make_chunk_passable(SparseSmall& world, tess::ChunkKey key) {
  world.ensure_resident(key);
  auto& page = world.chunk(key);
  for (std::uint64_t i = 0; i < SparseSmall::local_tile_count; ++i) {
    page.field<TerrainTag>(tess::LocalTileId{i}) = 1;
  }
}

[[nodiscard]] auto sparse_astar(const SparseSmall& world, tess::Coord3 start,
                                tess::Coord3 goal, tess::PathScratch& scratch,
                                tess::MissingChunkPolicy policy) {
  return tess::astar_path<SparseSmall, TerrainTag>(
      world, tess::PathRequest{start, goal}, scratch, policy);
}

TEST(TessSparseAstar, FindsRouteWithinAndAcrossResidentChunks) {
  SparseSmall world{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  make_chunk_passable(world, tess::ChunkKey{0});  // x in [0, 32)
  make_chunk_passable(world, tess::ChunkKey{1});  // x in [32, 64)
  tess::PathScratch scratch;

  const auto within = sparse_astar(world, {0, 0, 0}, {10, 0, 0}, scratch,
                                   tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(within.status, tess::PathStatus::Found);
  EXPECT_EQ(within.cost, 10u);

  // Crossing the chunk-0/chunk-1 boundary succeeds because both are resident.
  const auto across = sparse_astar(world, {0, 0, 0}, {40, 0, 0}, scratch,
                                   tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(across.status, tess::PathStatus::Found);
  EXPECT_EQ(across.cost, 40u);
}

TEST(TessSparseAstar, MissingChunkOnRouteIsBlockedOrIndeterminateByPolicy) {
  // Start in chunk 0 and goal in chunk 2, with chunk 1 (the only bridge)
  // deliberately not resident. Both endpoints are resident so the search runs.
  SparseSmall world{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  make_chunk_passable(world, tess::ChunkKey{0});  // x in [0, 32)
  make_chunk_passable(world, tess::ChunkKey{2});  // x in [64, 96)
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::PathScratch scratch;

  const auto blocked = sparse_astar(world, {0, 0, 0}, {64, 0, 0}, scratch,
                                    tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::NoPath);

  const auto indeterminate =
      sparse_astar(world, {0, 0, 0}, {64, 0, 0}, scratch,
                   tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
}

TEST(TessSparseAstar, RealWallStaysNoPathEvenUnderIndeterminate) {
  // A single-chunk world has no neighboring chunks, so the reachable region is
  // bounded only by the world edges and a real wall. The search never touches a
  // non-resident neighbor, so Indeterminate must not fire for a genuine wall.
  using Solo = tess::Shape<tess::Extent3{32, 32, 1}, tess::Extent3{32, 32, 1}>;
  using SparseSolo = tess::SparseResidentWorld<Solo, Schema>;
  static_assert(SparseSolo::chunk_count == 1);

  SparseSolo world{tess::ResidencyConfig{page_bytes<Solo>()}};
  world.ensure_resident(tess::ChunkKey{0});
  auto& page = world.chunk(tess::ChunkKey{0});
  for (std::uint64_t i = 0; i < SparseSolo::local_tile_count; ++i) {
    page.field<TerrainTag>(tess::LocalTileId{i}) = 1;
  }
  for (std::int32_t y = 0; y < 32; ++y) {
    world.field<TerrainTag>(tess::Coord3{5, y, 0}) = 0;  // full-height wall
  }
  tess::PathScratch scratch;

  const auto result = tess::astar_path<SparseSolo, TerrainTag>(
      world, tess::PathRequest{{0, 0, 0}, {10, 0, 0}}, scratch,
      tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(result.status, tess::PathStatus::NoPath);
}

TEST(TessSparseAstar, NonResidentEndpointsRespectPolicy) {
  SparseSmall world{tess::ResidencyConfig{2 * page_bytes<Small>()}};
  make_chunk_passable(world, tess::ChunkKey{0});
  // Goal (40,0,0) lives in chunk 1, which is not resident.
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::PathScratch scratch;

  const auto blocked = sparse_astar(world, {0, 0, 0}, {40, 0, 0}, scratch,
                                    tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::InvalidGoal);

  const auto indeterminate =
      sparse_astar(world, {0, 0, 0}, {40, 0, 0}, scratch,
                   tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);

  // A non-resident start is symmetric: chunk 3 holds (100,0,0).
  const auto bad_start =
      sparse_astar(world, {100, 0, 0}, {0, 0, 0}, scratch,
                   tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(bad_start.status, tess::PathStatus::Indeterminate);

  const auto bad_start_blocked =
      sparse_astar(world, {100, 0, 0}, {0, 0, 0}, scratch,
                   tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(bad_start_blocked.status, tess::PathStatus::InvalidStart);
}

TEST(TessSparseAstar, FindsRouteWhenResidentSlotsDifferFromChunkKeys) {
  // Resident slots assigned out of key order, so the search must route through
  // the resident-slot mapping, not the chunk keys.
  SparseSmall world{tess::ResidencyConfig{2 * page_bytes<Small>()}};
  make_chunk_passable(world, tess::ChunkKey{1});  // slot 0
  make_chunk_passable(world, tess::ChunkKey{0});  // slot 1
  ASSERT_NE(world.resident_slot(tess::ChunkKey{0}),
            static_cast<std::size_t>(0));
  tess::PathScratch scratch;

  const auto across = sparse_astar(world, {0, 0, 0}, {40, 0, 0}, scratch,
                                   tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(across.status, tess::PathStatus::Found);
  EXPECT_EQ(across.cost, 40u);
}

// weighted_astar_path shares astar_path's sparse machinery (dense-only scan,
// resident-slot node arrays, missing-chunk policy) but needs an integral entry
// cost, so it gets its own schema and helper. The scenarios mirror the
// unweighted sparse tests one-to-one to prove the ported search behaves
// identically at every non-resident boundary.
struct WeightCostTag {};
using WeightedMovement =
    tess::movement::MovementClass<tess::movement::Field<TerrainTag>,
                                  tess::movement::FieldCost<WeightCostTag>>;
using WeightedSchema =
    tess::FieldSchema<TerrainField, tess::Field<WeightCostTag, std::uint32_t>>;
using SparseWeighted = tess::SparseResidentWorld<Small, WeightedSchema>;

// Freshly resident scalar fields are value-initialized to zero (impassable,
// zero entry cost). Weighted A* needs both a passable terrain tile and a
// positive integral entry cost.
void make_chunk_weighted_passable(SparseWeighted& world, tess::ChunkKey key) {
  world.ensure_resident(key);
  auto& page = world.chunk(key);
  for (std::uint64_t i = 0; i < SparseWeighted::local_tile_count; ++i) {
    page.field<TerrainTag>(tess::LocalTileId{i}) = 1;
    page.field<WeightCostTag>(tess::LocalTileId{i}) = 1;
  }
}

[[nodiscard]] auto sparse_weighted(const SparseWeighted& world,
                                   tess::Coord3 start, tess::Coord3 goal,
                                   tess::PathScratch& scratch,
                                   tess::MissingChunkPolicy policy) {
  return tess::weighted_astar_path<SparseWeighted, WeightedMovement>(
      world, tess::PathRequest{start, goal}, scratch, policy);
}

TEST(TessSparseWeightedAstar, FindsRouteWithinAndAcrossResidentChunks) {
  SparseWeighted world{
      tess::ResidencyConfig{4 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});  // x in [0, 32)
  make_chunk_weighted_passable(world, tess::ChunkKey{1});  // x in [32, 64)
  tess::PathScratch scratch;

  // Sparse worlds skip the dense-only fast-path scan, so both of these route
  // through the full weighted A* over resident-slot node arrays.
  const auto within =
      sparse_weighted(world, {0, 0, 0}, {10, 0, 0}, scratch,
                      tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(within.status, tess::PathStatus::Found);
  EXPECT_EQ(within.cost, 10u);

  const auto across =
      sparse_weighted(world, {0, 0, 0}, {40, 0, 0}, scratch,
                      tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(across.status, tess::PathStatus::Found);
  EXPECT_EQ(across.cost, 40u);
}

TEST(TessSparseWeightedAstar,
     MissingChunkOnRouteIsBlockedOrIndeterminateByPolicy) {
  SparseWeighted world{
      tess::ResidencyConfig{4 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});  // x in [0, 32)
  make_chunk_weighted_passable(world, tess::ChunkKey{2});  // x in [64, 96)
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::PathScratch scratch;

  const auto blocked =
      sparse_weighted(world, {0, 0, 0}, {64, 0, 0}, scratch,
                      tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::NoPath);

  const auto indeterminate =
      sparse_weighted(world, {0, 0, 0}, {64, 0, 0}, scratch,
                      tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
}

TEST(TessSparseWeightedAstar, RealWallStaysNoPathEvenUnderIndeterminate) {
  using Solo = tess::Shape<tess::Extent3{32, 32, 1}, tess::Extent3{32, 32, 1}>;
  using SparseWeightedSolo = tess::SparseResidentWorld<Solo, WeightedSchema>;
  static_assert(SparseWeightedSolo::chunk_count == 1);

  SparseWeightedSolo world{
      tess::ResidencyConfig{SparseWeightedSolo::page_byte_size}};
  world.ensure_resident(tess::ChunkKey{0});
  auto& page = world.chunk(tess::ChunkKey{0});
  for (std::uint64_t i = 0; i < SparseWeightedSolo::local_tile_count; ++i) {
    page.field<TerrainTag>(tess::LocalTileId{i}) = 1;
    page.field<WeightCostTag>(tess::LocalTileId{i}) = 1;
  }
  for (std::int32_t y = 0; y < 32; ++y) {
    world.field<TerrainTag>(tess::Coord3{5, y, 0}) = 0;  // full-height wall
  }
  tess::PathScratch scratch;

  const auto result =
      tess::weighted_astar_path<SparseWeightedSolo, WeightedMovement>(
          world, tess::PathRequest{{0, 0, 0}, {10, 0, 0}}, scratch,
          tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(result.status, tess::PathStatus::NoPath);
}

TEST(TessSparseWeightedAstar, NonResidentEndpointsRespectPolicy) {
  SparseWeighted world{
      tess::ResidencyConfig{2 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));  // goal (40,0,0)'s chunk
  tess::PathScratch scratch;

  const auto blocked =
      sparse_weighted(world, {0, 0, 0}, {40, 0, 0}, scratch,
                      tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::InvalidGoal);

  const auto indeterminate =
      sparse_weighted(world, {0, 0, 0}, {40, 0, 0}, scratch,
                      tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);

  const auto bad_start =
      sparse_weighted(world, {100, 0, 0}, {0, 0, 0}, scratch,
                      tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(bad_start.status, tess::PathStatus::Indeterminate);

  const auto bad_start_blocked =
      sparse_weighted(world, {100, 0, 0}, {0, 0, 0}, scratch,
                      tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(bad_start_blocked.status, tess::PathStatus::InvalidStart);
}

TEST(TessSparseWeightedAstar, FindsRouteWhenResidentSlotsDifferFromChunkKeys) {
  SparseWeighted world{
      tess::ResidencyConfig{2 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{1});  // slot 0
  make_chunk_weighted_passable(world, tess::ChunkKey{0});  // slot 1
  ASSERT_NE(world.resident_slot(tess::ChunkKey{0}),
            static_cast<std::size_t>(0));
  tess::PathScratch scratch;

  const auto across =
      sparse_weighted(world, {0, 0, 0}, {40, 0, 0}, scratch,
                      tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(across.status, tess::PathStatus::Found);
  EXPECT_EQ(across.cost, 40u);
}

// The unweighted distance-field pair reuses the astar passability harness
// (build_distance_field floods over is_passable<TerrainTag>; distance_field_
// path is a pure gradient reader). build_distance_field mirrors astar_path's
// missing-chunk policy; distance_field_path only needs offset safety.
[[nodiscard]] auto sparse_build_field(const SparseSmall& world,
                                      tess::Coord3 goal,
                                      tess::DistanceFieldScratch& scratch,
                                      tess::MissingChunkPolicy policy) {
  return tess::build_distance_field<SparseSmall, TerrainTag>(world, goal,
                                                             scratch, policy);
}

[[nodiscard]] auto sparse_field_path(const SparseSmall& world,
                                     tess::Coord3 start, tess::Coord3 goal,
                                     tess::DistanceFieldScratch& scratch) {
  return tess::distance_field_path<SparseSmall, TerrainTag>(
      world, {start, goal}, scratch);
}

TEST(TessSparseDistanceField, BuildsFieldAndExtractsPathAcrossResidentChunks) {
  SparseSmall world{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  make_chunk_passable(world, tess::ChunkKey{0});  // x in [0, 32)
  make_chunk_passable(world, tess::ChunkKey{1});  // x in [32, 64)
  tess::DistanceFieldScratch scratch;

  const auto field = sparse_build_field(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(field.status, tess::PathStatus::Found);

  const auto within = sparse_field_path(world, {10, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(within.status, tess::PathStatus::Found);
  EXPECT_EQ(within.cost, 10u);

  // The flood covers both resident chunks, so a start in chunk 1 descends home.
  const auto across = sparse_field_path(world, {40, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(across.status, tess::PathStatus::Found);
  EXPECT_EQ(across.cost, 40u);
}

TEST(TessSparseDistanceField,
     ResidencyChangeBetweenBuildAndReadRefusesStaleField) {
  // The build/read split indexes the field by resident-slot offset. If the
  // resident set changes between build_distance_field and distance_field_path
  // -- eviction/rematerialization can rebind a slot to another chunk -- the
  // reader must NOT descend the now-stale field and return a wrong Found; it
  // returns
  // NoPath so the caller rebuilds. Budget 4 keeps both flooded chunks (and the
  // start) resident while a third load bumps the world's residency epoch, so
  // this isolates the residency-epoch guard from the non-resident-start guard.
  SparseSmall world{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  make_chunk_passable(world, tess::ChunkKey{0});  // x in [0, 32)
  make_chunk_passable(world, tess::ChunkKey{1});  // x in [32, 64)
  tess::DistanceFieldScratch scratch;

  const auto field = sparse_build_field(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  ASSERT_EQ(field.status, tess::PathStatus::Found);
  ASSERT_EQ(sparse_field_path(world, {10, 0, 0}, {0, 0, 0}, scratch).status,
            tess::PathStatus::Found);

  make_chunk_passable(world, tess::ChunkKey{2});  // changes residency
  ASSERT_TRUE(world.is_resident(tess::ChunkKey{0}));
  EXPECT_EQ(sparse_field_path(world, {10, 0, 0}, {0, 0, 0}, scratch).status,
            tess::PathStatus::NotComputed);

  // Rebuilding against the new residency restores service.
  ASSERT_EQ(sparse_build_field(world, {0, 0, 0}, scratch,
                               tess::MissingChunkPolicy::AssumeImpassable)
                .status,
            tess::PathStatus::Found);
  EXPECT_EQ(sparse_field_path(world, {10, 0, 0}, {0, 0, 0}, scratch).status,
            tess::PathStatus::Found);
}

TEST(TessSparseDistanceField,
     ExplicitEvictBetweenBuildAndReadRefusesStaleField) {
  // An explicit world.evict() changes residency just like ensure_resident and
  // must change the residency fingerprint, so a field built before it is
  // refused on
  // read even when the start's own chunk is still resident. Regression guard:
  // evict() must not be the one residency operation omitted from freshness.
  SparseSmall world{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  make_chunk_passable(world, tess::ChunkKey{0});  // x in [0, 32)
  make_chunk_passable(world, tess::ChunkKey{1});  // x in [32, 64)
  tess::DistanceFieldScratch scratch;

  ASSERT_EQ(sparse_build_field(world, {0, 0, 0}, scratch,
                               tess::MissingChunkPolicy::AssumeImpassable)
                .status,
            tess::PathStatus::Found);
  ASSERT_EQ(sparse_field_path(world, {10, 0, 0}, {0, 0, 0}, scratch).status,
            tess::PathStatus::Found);

  ASSERT_TRUE(world.evict(tess::ChunkKey{1}));  // residency change only
  ASSERT_TRUE(world.is_resident(tess::ChunkKey{0}));
  EXPECT_EQ(sparse_field_path(world, {10, 0, 0}, {0, 0, 0}, scratch).status,
            tess::PathStatus::NotComputed);
}

TEST(TessSparseDistanceField, FieldReadAgainstDifferentWorldRefusesStale) {
  // The residency fingerprint represents the resident set, not a
  // per-world counter, so a scratch built against one world is refused when
  // read against a DIFFERENT world (a copy/swap, or a plain wrong-world bug)
  // even though both worlds performed the same number of residency ops -- a
  // bare per-world epoch would alias and serve a stale Found. Regression from
  // an earlier regression.
  SparseSmall world_a{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  make_chunk_passable(world_a, tess::ChunkKey{0});  // x in [0, 32)
  make_chunk_passable(world_a, tess::ChunkKey{1});  // x in [32, 64)
  tess::DistanceFieldScratch scratch;
  ASSERT_EQ(sparse_build_field(world_a, {0, 0, 0}, scratch,
                               tess::MissingChunkPolicy::AssumeImpassable)
                .status,
            tess::PathStatus::Found);
  ASSERT_EQ(sparse_field_path(world_a, {40, 0, 0}, {0, 0, 0}, scratch).status,
            tess::PathStatus::Found);

  // A distinct world, same residency-op count, different resident set (chunks
  // 1,2). Chunk 1 (the read start) is resident in both, so the refusal comes
  // from the fingerprint mismatch, not a non-resident start.
  SparseSmall world_b{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  make_chunk_passable(world_b, tess::ChunkKey{1});  // x in [32, 64)
  make_chunk_passable(world_b, tess::ChunkKey{2});  // x in [64, 96)
  ASSERT_TRUE(world_b.is_resident(tess::ChunkKey{1}));
  EXPECT_NE(world_a.residency_fingerprint(), world_b.residency_fingerprint());
  EXPECT_EQ(sparse_field_path(world_b, {40, 0, 0}, {0, 0, 0}, scratch).status,
            tess::PathStatus::NotComputed);
}

TEST(TessSparseDistanceField, SlotPermutedWorldsGetDistinctFingerprints) {
  // Two capacity-2 worlds reach the SAME resident set {0,1} with identical
  // per-chunk (residency generation, content version) but the key-to-slot
  // binding permuted, by
  // evicting chunk 2 at different points (LIFO slot reuse lands chunks 0 and 1
  // in opposite slots). A distance field is indexed by resident slot, so a
  // fingerprint over only key, generation, and content version would match
  // while the two
  // worlds index the field oppositely -- a scratch built on one, read on the
  // other, would return a stale Found. Folding resident_slot makes the
  // fingerprints differ.
  const auto budget = tess::ResidencyConfig{2 * page_bytes<Small>()};

  SparseSmall world_a{budget};
  make_chunk_passable(world_a, tess::ChunkKey{2});
  ASSERT_TRUE(world_a.evict(tess::ChunkKey{2}));
  make_chunk_passable(world_a, tess::ChunkKey{0});
  make_chunk_passable(world_a, tess::ChunkKey{1});

  SparseSmall world_b{budget};
  make_chunk_passable(world_b, tess::ChunkKey{2});
  make_chunk_passable(world_b, tess::ChunkKey{0});
  ASSERT_TRUE(world_b.evict(tess::ChunkKey{2}));
  make_chunk_passable(world_b, tess::ChunkKey{1});

  // Same resident set, generations and versions -- but permuted slots.
  ASSERT_EQ(world_a.residency_generation(tess::ChunkKey{0}),
            world_b.residency_generation(tess::ChunkKey{0}));
  ASSERT_EQ(world_a.residency_generation(tess::ChunkKey{1}),
            world_b.residency_generation(tess::ChunkKey{1}));
  ASSERT_NE(world_a.resident_slot(tess::ChunkKey{0}),
            world_b.resident_slot(tess::ChunkKey{0}));

  EXPECT_NE(world_a.residency_fingerprint(), world_b.residency_fingerprint());

  // Behavioral: a field built on A is refused when read on B.
  tess::DistanceFieldScratch scratch;
  ASSERT_EQ(sparse_build_field(world_a, {0, 0, 0}, scratch,
                               tess::MissingChunkPolicy::AssumeImpassable)
                .status,
            tess::PathStatus::Found);
  EXPECT_EQ(sparse_field_path(world_b, {32, 0, 0}, {0, 0, 0}, scratch).status,
            tess::PathStatus::NotComputed);
}

TEST(TessSparseDistanceField,
     MissingChunkTruncatesFieldBlockedOrIndeterminateByPolicy) {
  SparseSmall world{tess::ResidencyConfig{4 * page_bytes<Small>()}};
  make_chunk_passable(world, tess::ChunkKey{0});  // x in [0, 32)
  make_chunk_passable(world, tess::ChunkKey{2});  // x in [64, 96)
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::DistanceFieldScratch scratch;

  const auto blocked = sparse_build_field(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::Found);

  // The field stops at chunk 0's edge; chunk 2 is disconnected by the missing
  // chunk 1, so a start there is unreached and yields no path.
  const auto unreached =
      sparse_field_path(world, {64, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(unreached.status, tess::PathStatus::NoPath);

  const auto indeterminate = sparse_build_field(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
  EXPECT_EQ(sparse_field_path(world, {64, 0, 0}, {0, 0, 0}, scratch).status,
            tess::PathStatus::Indeterminate);
  EXPECT_EQ(sparse_field_path(world, {40, 0, 0}, {0, 0, 0}, scratch).status,
            tess::PathStatus::Indeterminate);
}

TEST(TessSparseDistanceField,
     RealWallTruncatesFieldButStaysFoundUnderIndeterminate) {
  using Solo = tess::Shape<tess::Extent3{32, 32, 1}, tess::Extent3{32, 32, 1}>;
  using SparseSolo = tess::SparseResidentWorld<Solo, Schema>;
  static_assert(SparseSolo::chunk_count == 1);

  SparseSolo world{tess::ResidencyConfig{page_bytes<Solo>()}};
  world.ensure_resident(tess::ChunkKey{0});
  auto& page = world.chunk(tess::ChunkKey{0});
  for (std::uint64_t i = 0; i < SparseSolo::local_tile_count; ++i) {
    page.field<TerrainTag>(tess::LocalTileId{i}) = 1;
  }
  for (std::int32_t y = 0; y < 32; ++y) {
    world.field<TerrainTag>(tess::Coord3{5, y, 0}) = 0;  // full-height wall
  }
  tess::DistanceFieldScratch scratch;

  // No neighboring chunks exist, so the flood never skips a missing chunk; a
  // genuine wall must not raise Indeterminate.
  const auto field = tess::build_distance_field<SparseSolo, TerrainTag>(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(field.status, tess::PathStatus::Found);

  // The wall genuinely blocks the far side, so no path can be extracted there.
  const auto blocked = tess::distance_field_path<SparseSolo, TerrainTag>(
      world, {{10, 0, 0}, {0, 0, 0}}, scratch);
  EXPECT_EQ(blocked.status, tess::PathStatus::NoPath);
}

TEST(TessSparseDistanceField, NonResidentGoalRespectsPolicy) {
  SparseSmall world{tess::ResidencyConfig{2 * page_bytes<Small>()}};
  make_chunk_passable(world, tess::ChunkKey{0});
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));  // (40,0,0)'s chunk
  tess::DistanceFieldScratch scratch;

  const auto blocked = sparse_build_field(
      world, {40, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::InvalidGoal);

  const auto indeterminate =
      sparse_build_field(world, {40, 0, 0}, scratch,
                         tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
}

TEST(TessSparseDistanceField, NonResidentStartPathIsInvalidStart) {
  SparseSmall world{tess::ResidencyConfig{2 * page_bytes<Small>()}};
  make_chunk_passable(world, tess::ChunkKey{0});
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::DistanceFieldScratch scratch;

  const auto field = sparse_build_field(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  ASSERT_EQ(field.status, tess::PathStatus::Found);

  // (40,0,0) lives in the non-resident chunk 1; it is not in the field.
  const auto path = sparse_field_path(world, {40, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(path.status, tess::PathStatus::InvalidStart);
}

TEST(TessSparseDistanceField, FieldWorksWhenResidentSlotsDifferFromChunkKeys) {
  SparseSmall world{tess::ResidencyConfig{2 * page_bytes<Small>()}};
  make_chunk_passable(world, tess::ChunkKey{1});  // slot 0
  make_chunk_passable(world, tess::ChunkKey{0});  // slot 1
  ASSERT_NE(world.resident_slot(tess::ChunkKey{0}),
            static_cast<std::size_t>(0));
  tess::DistanceFieldScratch scratch;

  const auto field = sparse_build_field(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  ASSERT_EQ(field.status, tess::PathStatus::Found);

  const auto across = sparse_field_path(world, {40, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(across.status, tess::PathStatus::Found);
  EXPECT_EQ(across.cost, 40u);
}

// The weighted single-shot distance field mirrors the unweighted one with an
// integral entry cost, so it uses the weighted schema/harness. Unit costs keep
// distances equal to the unweighted case while still exercising the weighted
// heap, entry-cost reads, and offset mapping over the resident set.
[[nodiscard]] auto sparse_build_weighted_field(
    const SparseWeighted& world, tess::Coord3 goal,
    tess::DistanceFieldScratch& scratch, tess::MissingChunkPolicy policy) {
  return tess::build_weighted_distance_field<SparseWeighted, WeightedMovement>(
      world, goal, scratch, policy);
}

[[nodiscard]] auto sparse_weighted_field_path(
    const SparseWeighted& world, tess::Coord3 start, tess::Coord3 goal,
    tess::DistanceFieldScratch& scratch) {
  return tess::weighted_distance_field_path<SparseWeighted, WeightedMovement>(
      world, tess::PathRequest{start, goal}, scratch);
}

TEST(TessSparseWeightedDistanceField,
     BuildsFieldAndExtractsPathAcrossResidentChunks) {
  SparseWeighted world{
      tess::ResidencyConfig{4 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});
  make_chunk_weighted_passable(world, tess::ChunkKey{1});
  tess::DistanceFieldScratch scratch;

  const auto field = sparse_build_weighted_field(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(field.status, tess::PathStatus::Found);

  const auto across =
      sparse_weighted_field_path(world, {40, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(across.status, tess::PathStatus::Found);
  EXPECT_EQ(across.cost, 40u);
}

TEST(TessSparseWeightedDistanceField,
     MissingChunkTruncatesFieldBlockedOrIndeterminateByPolicy) {
  SparseWeighted world{
      tess::ResidencyConfig{4 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});
  make_chunk_weighted_passable(world, tess::ChunkKey{2});
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::DistanceFieldScratch scratch;

  const auto blocked = sparse_build_weighted_field(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::Found);
  const auto unreached =
      sparse_weighted_field_path(world, {64, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(unreached.status, tess::PathStatus::NoPath);

  const auto indeterminate = sparse_build_weighted_field(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
  EXPECT_EQ(
      sparse_weighted_field_path(world, {64, 0, 0}, {0, 0, 0}, scratch).status,
      tess::PathStatus::Indeterminate);
  EXPECT_EQ(
      sparse_weighted_field_path(world, {40, 0, 0}, {0, 0, 0}, scratch).status,
      tess::PathStatus::Indeterminate);
}

TEST(TessSparseWeightedDistanceField, RealWallStaysFoundUnderIndeterminate) {
  using Solo = tess::Shape<tess::Extent3{32, 32, 1}, tess::Extent3{32, 32, 1}>;
  using SparseWeightedSolo = tess::SparseResidentWorld<Solo, WeightedSchema>;
  static_assert(SparseWeightedSolo::chunk_count == 1);

  SparseWeightedSolo world{
      tess::ResidencyConfig{SparseWeightedSolo::page_byte_size}};
  world.ensure_resident(tess::ChunkKey{0});
  auto& page = world.chunk(tess::ChunkKey{0});
  for (std::uint64_t i = 0; i < SparseWeightedSolo::local_tile_count; ++i) {
    page.field<TerrainTag>(tess::LocalTileId{i}) = 1;
    page.field<WeightCostTag>(tess::LocalTileId{i}) = 1;
  }
  for (std::int32_t y = 0; y < 32; ++y) {
    world.field<TerrainTag>(tess::Coord3{5, y, 0}) = 0;  // full-height wall
  }
  tess::DistanceFieldScratch scratch;

  const auto field =
      tess::build_weighted_distance_field<SparseWeightedSolo, WeightedMovement>(
          world, {0, 0, 0}, scratch,
          tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(field.status, tess::PathStatus::Found);

  const auto blocked =
      tess::weighted_distance_field_path<SparseWeightedSolo, WeightedMovement>(
          world, {{10, 0, 0}, {0, 0, 0}}, scratch);
  EXPECT_EQ(blocked.status, tess::PathStatus::NoPath);
}

TEST(TessSparseWeightedDistanceField, NonResidentGoalRespectsPolicy) {
  SparseWeighted world{
      tess::ResidencyConfig{2 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::DistanceFieldScratch scratch;

  const auto blocked = sparse_build_weighted_field(
      world, {40, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::InvalidGoal);

  const auto indeterminate = sparse_build_weighted_field(
      world, {40, 0, 0}, scratch,
      tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
}

TEST(TessSparseWeightedDistanceField, NonResidentStartPathIsInvalidStart) {
  SparseWeighted world{
      tess::ResidencyConfig{2 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::DistanceFieldScratch scratch;

  const auto field = sparse_build_weighted_field(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  ASSERT_EQ(field.status, tess::PathStatus::Found);

  const auto path =
      sparse_weighted_field_path(world, {40, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(path.status, tess::PathStatus::InvalidStart);
}

TEST(TessSparseWeightedDistanceField,
     FieldWorksWhenResidentSlotsDifferFromChunkKeys) {
  SparseWeighted world{
      tess::ResidencyConfig{2 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{1});  // slot 0
  make_chunk_weighted_passable(world, tess::ChunkKey{0});  // slot 1
  ASSERT_NE(world.resident_slot(tess::ChunkKey{0}),
            static_cast<std::size_t>(0));
  tess::DistanceFieldScratch scratch;

  const auto field = sparse_build_weighted_field(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  ASSERT_EQ(field.status, tess::PathStatus::Found);

  const auto across =
      sparse_weighted_field_path(world, {40, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(across.status, tess::PathStatus::Found);
  EXPECT_EQ(across.cost, 40u);
}

// The domain-bounded weighted field limits the flood to a box; a start outside
// the box is never reached even when its chunk is resident.
[[nodiscard]] auto sparse_build_weighted_field_in_box(
    const SparseWeighted& world, tess::Coord3 goal, tess::Box3 domain,
    tess::DistanceFieldScratch& scratch, tess::MissingChunkPolicy policy) {
  return tess::build_weighted_distance_field_in_box<SparseWeighted,
                                                    WeightedMovement>(
      world, goal, domain, scratch, policy);
}

TEST(TessSparseWeightedFieldInBox,
     BuildsWithinDomainAndRejectsOutsideDomainStart) {
  SparseWeighted world{
      tess::ResidencyConfig{4 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});  // x in [0, 32)
  make_chunk_weighted_passable(world, tess::ChunkKey{1});  // x in [32, 64)
  tess::DistanceFieldScratch scratch;
  const auto domain =
      tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{40, 128, 1}};

  const auto field = sparse_build_weighted_field_in_box(
      world, {0, 0, 0}, domain, scratch,
      tess::MissingChunkPolicy::AssumeImpassable);
  ASSERT_EQ(field.status, tess::PathStatus::Found);

  const auto inside =
      sparse_weighted_field_path(world, {35, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(inside.status, tess::PathStatus::Found);
  EXPECT_EQ(inside.cost, 35u);

  // x=50 is resident (chunk 1) but outside the x<40 domain, so it was never
  // flooded: NoPath, not a wrong answer.
  const auto outside =
      sparse_weighted_field_path(world, {50, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(outside.status, tess::PathStatus::NoPath);
}

TEST(TessSparseWeightedFieldInBox, MissingChunkInDomainTruncatesByPolicy) {
  SparseWeighted world{
      tess::ResidencyConfig{4 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});  // x in [0, 32)
  make_chunk_weighted_passable(world, tess::ChunkKey{2});  // x in [64, 96)
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::DistanceFieldScratch scratch;
  const auto domain =
      tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{96, 128, 1}};

  const auto blocked = sparse_build_weighted_field_in_box(
      world, {0, 0, 0}, domain, scratch,
      tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::Found);
  const auto unreached =
      sparse_weighted_field_path(world, {70, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(unreached.status, tess::PathStatus::NoPath);

  const auto indeterminate = sparse_build_weighted_field_in_box(
      world, {0, 0, 0}, domain, scratch,
      tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
  EXPECT_EQ(
      sparse_weighted_field_path(world, {70, 0, 0}, {0, 0, 0}, scratch).status,
      tess::PathStatus::Indeterminate);
  EXPECT_EQ(
      sparse_weighted_field_path(world, {40, 0, 0}, {0, 0, 0}, scratch).status,
      tess::PathStatus::Indeterminate);
}

TEST(TessSparseWeightedFieldInBox, NonResidentGoalRespectsPolicy) {
  SparseWeighted world{
      tess::ResidencyConfig{2 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::DistanceFieldScratch scratch;
  const auto domain =
      tess::Box3{tess::Coord3{0, 0, 0}, tess::Extent3{64, 128, 1}};

  const auto blocked = sparse_build_weighted_field_in_box(
      world, {40, 0, 0}, domain, scratch,
      tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::InvalidGoal);

  const auto indeterminate = sparse_build_weighted_field_in_box(
      world, {40, 0, 0}, domain, scratch,
      tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
}

// The bounded bucket-queue field; unit costs stay within any MaxCost >= 1, and
// a tile whose entry cost exceeds MaxCost falls back to the unbounded weighted
// field -- the fallback must forward the missing-chunk policy.
template <std::uint32_t MaxCost>
[[nodiscard]] auto sparse_build_bounded_weighted_field(
    const SparseWeighted& world, tess::Coord3 goal,
    tess::DistanceFieldScratch& scratch, tess::MissingChunkPolicy policy) {
  return tess::build_bounded_weighted_distance_field<SparseWeighted,
                                                     WeightedMovement, MaxCost>(
      world, goal, scratch, policy);
}

TEST(TessSparseBoundedWeightedField, BuildsBucketFieldAndExtractsPath) {
  SparseWeighted world{
      tess::ResidencyConfig{4 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});
  make_chunk_weighted_passable(world, tess::ChunkKey{1});
  tess::DistanceFieldScratch scratch;

  const auto field = sparse_build_bounded_weighted_field<8>(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  ASSERT_EQ(field.status, tess::PathStatus::Found);

  const auto across =
      sparse_weighted_field_path(world, {40, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(across.status, tess::PathStatus::Found);
  EXPECT_EQ(across.cost, 40u);
}

TEST(TessSparseBoundedWeightedField, MissingChunkTruncatesBucketFieldByPolicy) {
  SparseWeighted world{
      tess::ResidencyConfig{4 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});
  make_chunk_weighted_passable(world, tess::ChunkKey{2});
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::DistanceFieldScratch scratch;

  const auto blocked = sparse_build_bounded_weighted_field<8>(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::Found);
  const auto unreached =
      sparse_weighted_field_path(world, {70, 0, 0}, {0, 0, 0}, scratch);
  EXPECT_EQ(unreached.status, tess::PathStatus::NoPath);

  const auto indeterminate = sparse_build_bounded_weighted_field<8>(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
  EXPECT_EQ(
      sparse_weighted_field_path(world, {70, 0, 0}, {0, 0, 0}, scratch).status,
      tess::PathStatus::Indeterminate);
  EXPECT_EQ(
      sparse_weighted_field_path(world, {40, 0, 0}, {0, 0, 0}, scratch).status,
      tess::PathStatus::Indeterminate);
}

TEST(TessSparseBoundedWeightedField,
     MissingTopologyTakesPrecedenceOverCostOverflow) {
  SparseWeighted world{
      tess::ResidencyConfig{2 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  const auto goal = tess::Coord3{31, 0, 0};
  world.field<WeightCostTag>(goal) = std::numeric_limits<std::uint32_t>::max();
  tess::DistanceFieldScratch scratch;

  const auto blocked = sparse_build_bounded_weighted_field<8>(
      world, goal, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::CostOverflow);

  const auto indeterminate = sparse_build_bounded_weighted_field<8>(
      world, goal, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
}

TEST(TessSparseBoundedWeightedField, NonResidentGoalRespectsPolicy) {
  SparseWeighted world{
      tess::ResidencyConfig{2 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  tess::DistanceFieldScratch scratch;

  const auto blocked = sparse_build_bounded_weighted_field<8>(
      world, {40, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::InvalidGoal);

  const auto indeterminate = sparse_build_bounded_weighted_field<8>(
      world, {40, 0, 0}, scratch,
      tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
}

TEST(TessSparseBoundedWeightedField, OverBudgetTileFallsBackForwardingPolicy) {
  SparseWeighted world{
      tess::ResidencyConfig{4 * SparseWeighted::page_byte_size}};
  make_chunk_weighted_passable(world, tess::ChunkKey{0});
  make_chunk_weighted_passable(world, tess::ChunkKey{2});
  ASSERT_FALSE(world.is_resident(tess::ChunkKey{1}));
  // A tile whose entry cost exceeds MaxCost=2 forces the bucket build to hand
  // off to the unbounded weighted field mid-flood; that fallback must carry the
  // Indeterminate policy so the missing chunk 1 still degrades correctly.
  world.field<WeightCostTag>(tess::Coord3{5, 0, 0}) = 5;
  tess::DistanceFieldScratch scratch;

  const auto blocked = sparse_build_bounded_weighted_field<2>(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::AssumeImpassable);
  EXPECT_EQ(blocked.status, tess::PathStatus::Found);

  const auto indeterminate = sparse_build_bounded_weighted_field<2>(
      world, {0, 0, 0}, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
  EXPECT_EQ(indeterminate.status, tess::PathStatus::Indeterminate);
}

}  // namespace
