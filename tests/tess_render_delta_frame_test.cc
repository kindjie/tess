#include <gtest/gtest.h>
#include <tess/tess.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include "allocation_counter.h"
#include "render_delta_replay.h"

namespace {

struct TerrainTag {};
struct DecorTag {};

using Shape = tess::Shape<tess::Extent3{32, 32, 1}, tess::Extent3{8, 8, 1}>;
using Schema = tess::FieldSchema<tess::Field<TerrainTag, std::uint8_t>,
                                 tess::Field<DecorTag, std::uint8_t>>;
using World = tess::AlwaysResidentWorld<Shape, Schema>;

constexpr auto kTerrainBit = tess::DirtyMask{1U << 0U};
constexpr auto kDecorBit = tess::DirtyMask{1U << 1U};

void mark_box(World& world, tess::Coord3 origin, tess::Extent3 extent,
              tess::DirtyMask dirty_mask) {
  world.mark_dirty(tess::chunk_key<Shape>(tess::tile_key<Shape>(origin)),
                   dirty_mask, tess::Box3{origin, extent});
}

auto make_collector(std::uint32_t threshold = 64, bool coalesce = true)
    -> tess::DeltaCollector {
  tess::DeltaCollector collector(
      tess::DeltaCollectorOptions{threshold, coalesce});
  collector.reserve(64, 4096, 32);
  return collector;
}

using TileList = std::vector<std::pair<std::int64_t, std::int64_t>>;

void sort_unique(TileList& tiles) {
  std::ranges::sort(tiles);
  tiles.erase(std::unique(tiles.begin(), tiles.end()), tiles.end());
}

auto frame_tile_set(const tess::DeltaFrame& frame) -> TileList {
  TileList tiles;
  for (const auto& chunk : frame.chunks()) {
    if (chunk.tile_count != 0) {
      for (std::uint32_t i = 0; i < chunk.tile_count; ++i) {
        const auto& tile = frame.tiles()[chunk.first_tile + i];
        tiles.emplace_back(tile.coord.x, tile.coord.y);
      }
    } else {
      const auto end_x = chunk.bounds.origin.x +
                         static_cast<std::int64_t>(chunk.bounds.extent.x);
      const auto end_y = chunk.bounds.origin.y +
                         static_cast<std::int64_t>(chunk.bounds.extent.y);
      for (auto y = chunk.bounds.origin.y; y < end_y; ++y) {
        for (auto x = chunk.bounds.origin.x; x < end_x; ++x) {
          tiles.emplace_back(x, y);
        }
      }
    }
  }
  sort_unique(tiles);
  return tiles;
}

TEST(TessDeltaFrame, EmptyPublishDoesNotBumpTheVersion) {
  auto collector = make_collector();
  EXPECT_EQ(collector.version().value, 1u);

  const auto frame = collector.publish();
  EXPECT_TRUE(frame.empty());
  EXPECT_EQ(frame.header.from_version.value, 1u);
  EXPECT_EQ(frame.header.to_version.value, 1u);
  EXPECT_FALSE(frame.header.baseline);
  EXPECT_FALSE(frame.header.truncated);
  EXPECT_EQ(collector.version().value, 1u);
}

TEST(TessDeltaFrame, StateCarryingPublishBumpsTheVersionByOne) {
  World world;
  auto collector = make_collector();
  mark_box(world, tess::Coord3{2, 3, 0}, tess::Extent3{2, 2, 1}, kTerrainBit);
  tess::collect_tile_deltas(collector, world, kTerrainBit);

  const auto frame = collector.publish();
  EXPECT_FALSE(frame.empty());
  EXPECT_EQ(frame.header.from_version.value, 1u);
  EXPECT_EQ(frame.header.to_version.value, 2u);
  EXPECT_EQ(frame.header.dirty_mask, kTerrainBit);
  EXPECT_EQ(collector.version().value, 2u);
}

TEST(TessDeltaFrame, ApplicabilityTruthTable) {
  auto header = tess::DeltaFrameHeader{};
  header.from_version = tess::RenderVersion{3};
  header.to_version = tess::RenderVersion{4};

  // Exact chain match applies; anything else does not.
  EXPECT_TRUE(tess::delta_frame_applicable(header, tess::RenderVersion{3}));
  EXPECT_FALSE(tess::delta_frame_applicable(header, tess::RenderVersion{2}));
  EXPECT_FALSE(tess::delta_frame_applicable(header, tess::RenderVersion{4}));

  // A fresh consumer ({0}) never applies a non-baseline frame, even
  // against a hypothetical from_version 0 (collectors start at 1).
  auto fresh = header;
  fresh.from_version = tess::RenderVersion{0};
  EXPECT_FALSE(tess::delta_frame_applicable(fresh, tess::RenderVersion{0}));

  // Baselines always apply, including to fresh consumers.
  auto baseline = header;
  baseline.baseline = true;
  EXPECT_TRUE(tess::delta_frame_applicable(baseline, tess::RenderVersion{0}));
  EXPECT_TRUE(tess::delta_frame_applicable(baseline, tess::RenderVersion{99}));

  // Truncation is a structural gap -- even for baselines: a baseline
  // that overflowed chunk storage covers only part of the world.
  auto truncated = header;
  truncated.truncated = true;
  EXPECT_FALSE(tess::delta_frame_applicable(truncated, tess::RenderVersion{3}));
  truncated.baseline = true;
  EXPECT_FALSE(tess::delta_frame_applicable(truncated, tess::RenderVersion{3}));
}

TEST(TessDeltaFrame, SmallDirtyBoxesEmitPerTileRecordsMatchingLegacy) {
  World world;
  auto collector = make_collector();
  mark_box(world, tess::Coord3{1, 1, 0}, tess::Extent3{3, 2, 1}, kTerrainBit);
  mark_box(world, tess::Coord3{9, 9, 0}, tess::Extent3{1, 4, 1}, kTerrainBit);

  // Legacy comparison set captured BEFORE the new collector clears the
  // dirty metadata.
  const auto legacy = tess::render_tile_deltas(world, kTerrainBit);
  TileList legacy_tiles;
  for (const auto& delta : legacy) {
    legacy_tiles.emplace_back(delta.coord.x, delta.coord.y);
  }
  sort_unique(legacy_tiles);

  tess::collect_tile_deltas(collector, world, kTerrainBit);
  const auto frame = collector.publish();

  EXPECT_EQ(frame.chunks().size(), 2u);
  for (const auto& chunk : frame.chunks()) {
    EXPECT_NE(chunk.tile_count, 0u);
    EXPECT_EQ(chunk.dirty_mask, kTerrainBit);
  }
  EXPECT_EQ(frame_tile_set(frame), legacy_tiles);
}

TEST(TessDeltaFrame, LargeDirtyBoxesEmitOneClippedBoxRecord) {
  World world;
  auto collector = make_collector(/*threshold=*/16);
  // A dirty box spanning a whole 8x8 chunk (64 tiles > threshold 16).
  mark_box(world, tess::Coord3{8, 8, 0}, tess::Extent3{8, 8, 1}, kTerrainBit);

  tess::collect_tile_deltas(collector, world, kTerrainBit);
  const auto frame = collector.publish();

  ASSERT_EQ(frame.chunks().size(), 1u);
  EXPECT_EQ(frame.chunks()[0].tile_count, 0u);
  EXPECT_EQ(frame.chunks()[0].bounds.origin, (tess::Coord3{8, 8, 0}));
  EXPECT_EQ(frame.chunks()[0].bounds.extent.x, 8u);
  EXPECT_EQ(frame.chunks()[0].bounds.extent.y, 8u);
  EXPECT_TRUE(frame.tiles().empty());
}

TEST(TessDeltaFrame, ThresholdZeroIsAlwaysBoxGranular) {
  World world;
  auto collector = make_collector(/*threshold=*/0);
  mark_box(world, tess::Coord3{4, 4, 0}, tess::Extent3{1, 1, 1}, kTerrainBit);

  tess::collect_tile_deltas(collector, world, kTerrainBit);
  const auto frame = collector.publish();

  ASSERT_EQ(frame.chunks().size(), 1u);
  EXPECT_EQ(frame.chunks()[0].tile_count, 0u);
  EXPECT_EQ(frame.chunks()[0].bounds.extent.x, 1u);
  EXPECT_TRUE(frame.tiles().empty());
}

TEST(TessDeltaFrame, CollectionClearsOnlyTheCollectedMask) {
  World world;
  auto collector = make_collector();
  const auto key =
      tess::chunk_key<Shape>(tess::tile_key<Shape>(tess::Coord3{2, 2, 0}));
  mark_box(world, tess::Coord3{2, 2, 0}, tess::Extent3{2, 2, 1},
           kTerrainBit | kDecorBit);

  tess::collect_tile_deltas(collector, world, kTerrainBit);
  (void)collector.publish();

  // The terrain bit is consumed; the decor bit (another owner) remains.
  EXPECT_EQ(world.observe_dirty(key, kTerrainBit).mask, tess::DirtyMask{});
  EXPECT_EQ(world.observe_dirty(key, kDecorBit).mask, kDecorBit);

  // Re-collecting under the mask emits nothing new.
  tess::collect_tile_deltas(collector, world, kTerrainBit);
  const auto quiet = collector.publish();
  EXPECT_TRUE(quiet.empty());
}

TEST(TessDeltaFrame, RacingMarkBetweenObserveAndClearIsNeverLost) {
  World world;
  const auto key =
      tess::chunk_key<Shape>(tess::tile_key<Shape>(tess::Coord3{0, 0, 0}));
  mark_box(world, tess::Coord3{0, 0, 0}, tess::Extent3{1, 1, 1}, kTerrainBit);

  const auto observed = world.observe_dirty(key, kTerrainBit);
  // A mark lands between observe and clear: the observed-generation
  // clear refuses, leaving the union for the next collection.
  mark_box(world, tess::Coord3{3, 3, 0}, tess::Extent3{1, 1, 1}, kTerrainBit);
  EXPECT_FALSE(world.clear_dirty_observed(key, observed));
  EXPECT_EQ(world.observe_dirty(key, kTerrainBit).mask, kTerrainBit);
}

TEST(TessDeltaFrame, MovesCoalesceLastWriterWinsWithinAFrame) {
  auto collector = make_collector();
  const auto pawn = tess::EntityHandle{7};
  collector.begin_tick(10);
  collector.record_move(pawn, tess::Coord3{0, 0, 0}, tess::Coord3{1, 0, 0});
  collector.begin_tick(11);
  collector.record_move(pawn, tess::Coord3{1, 0, 0}, tess::Coord3{2, 0, 0});
  collector.begin_tick(12);
  collector.record_move(pawn, tess::Coord3{2, 0, 0}, tess::Coord3{2, 1, 0});

  const auto frame = collector.publish();
  ASSERT_EQ(frame.entities().size(), 1u);
  EXPECT_EQ(frame.entities()[0].kind, tess::EntityDeltaKind::Moved);
  EXPECT_EQ(frame.entities()[0].from, (tess::Coord3{0, 0, 0}));
  EXPECT_EQ(frame.entities()[0].to, (tess::Coord3{2, 1, 0}));
  EXPECT_EQ(frame.entities()[0].last_tick, 12u);
  EXPECT_EQ(frame.header.first_tick, 10u);
  EXPECT_EQ(frame.header.last_tick, 12u);
  EXPECT_EQ(frame.header.ticks, 3u);
  EXPECT_EQ(collector.stats().moves_coalesced, 2u);

  // The coalescing window closes at publish: the next frame's move is a
  // fresh record, never folded into published state.
  collector.begin_tick(13);
  collector.record_move(pawn, tess::Coord3{2, 1, 0}, tess::Coord3{3, 1, 0});
  const auto next = collector.publish();
  ASSERT_EQ(next.entities().size(), 1u);
  EXPECT_EQ(next.entities()[0].from, (tess::Coord3{2, 1, 0}));
}

TEST(TessDeltaFrame, BarriersSplitCoalescing) {
  auto collector = make_collector();
  const auto pawn = tess::EntityHandle{9};
  collector.begin_tick(1);
  collector.record_move(pawn, tess::Coord3{0, 0, 0}, tess::Coord3{1, 0, 0});
  collector.record_teleport(pawn, tess::Coord3{1, 0, 0}, tess::Coord3{8, 8, 0});
  collector.record_move(pawn, tess::Coord3{8, 8, 0}, tess::Coord3{8, 9, 0});
  collector.record_move(pawn, tess::Coord3{8, 9, 0}, tess::Coord3{8, 10, 0});

  const auto frame = collector.publish();
  ASSERT_EQ(frame.entities().size(), 3u);
  EXPECT_EQ(frame.entities()[0].kind, tess::EntityDeltaKind::Moved);
  EXPECT_EQ(frame.entities()[1].kind, tess::EntityDeltaKind::Teleported);
  EXPECT_EQ(frame.entities()[2].kind, tess::EntityDeltaKind::Moved);
  EXPECT_EQ(frame.entities()[2].from, (tess::Coord3{8, 8, 0}));
  EXPECT_EQ(frame.entities()[2].to, (tess::Coord3{8, 10, 0}));
}

TEST(TessDeltaFrame, CoalescingDisabledKeepsEveryStep) {
  auto collector = make_collector(64, /*coalesce=*/false);
  const auto pawn = tess::EntityHandle{3};
  collector.begin_tick(1);
  collector.record_move(pawn, tess::Coord3{0, 0, 0}, tess::Coord3{1, 0, 0});
  collector.begin_tick(2);
  collector.record_move(pawn, tess::Coord3{1, 0, 0}, tess::Coord3{2, 0, 0});

  const auto frame = collector.publish();
  ASSERT_EQ(frame.entities().size(), 2u);
  EXPECT_EQ(frame.entities()[0].to, (tess::Coord3{1, 0, 0}));
  EXPECT_EQ(frame.entities()[1].from, (tess::Coord3{1, 0, 0}));
  EXPECT_EQ(collector.stats().moves_coalesced, 0u);
}

TEST(TessDeltaFrame, EntityCapacityOverflowTruncatesTheFrame) {
  tess::DeltaCollector collector;
  collector.reserve(4, 16, 2);
  collector.begin_tick(1);
  collector.record_spawn(tess::EntityHandle{1}, tess::Coord3{0, 0, 0});
  collector.record_spawn(tess::EntityHandle{2}, tess::Coord3{1, 0, 0});
  collector.record_spawn(tess::EntityHandle{3}, tess::Coord3{2, 0, 0});

  const auto frame = collector.publish();
  EXPECT_EQ(frame.entities().size(), 2u);
  EXPECT_TRUE(frame.header.truncated);
  EXPECT_FALSE(
      tess::delta_frame_applicable(frame.header, frame.header.from_version));
  EXPECT_EQ(collector.stats().truncations, 1u);

  // The next in-capacity frame chains normally again.
  collector.begin_tick(2);
  collector.record_spawn(tess::EntityHandle{4}, tess::Coord3{3, 0, 0});
  const auto next = collector.publish();
  EXPECT_FALSE(next.header.truncated);
}

TEST(TessDeltaFrame, TileOverflowDegradesToABoxRecordWithoutTruncation) {
  World world;
  tess::DeltaCollector collector(tess::DeltaCollectorOptions{64, true});
  collector.reserve(8, 4, 4);  // room for only 4 tile records
  mark_box(world, tess::Coord3{0, 0, 0}, tess::Extent3{3, 3, 1}, kTerrainBit);

  tess::collect_tile_deltas(collector, world, kTerrainBit);
  const auto frame = collector.publish();

  ASSERT_EQ(frame.chunks().size(), 1u);
  EXPECT_EQ(frame.chunks()[0].tile_count, 0u);  // box fallback
  EXPECT_EQ(frame.chunks()[0].bounds.extent.x, 3u);
  EXPECT_FALSE(frame.header.truncated);
}

TEST(TessDeltaFrame, ClearPoisonsTheStreamUntilABaseline) {
  World world;
  auto collector = make_collector();

  // Records lost to a hard reset are unrecoverable: the stream is
  // poisoned and the next delta publish must not be applied.
  collector.begin_tick(1);
  collector.record_spawn(tess::EntityHandle{1}, tess::Coord3{0, 0, 0});
  collector.clear();

  mark_box(world, tess::Coord3{5, 5, 0}, tess::Extent3{1, 1, 1}, kTerrainBit);
  tess::collect_tile_deltas(collector, world, kTerrainBit);
  const auto poisoned = collector.publish();
  EXPECT_TRUE(poisoned.header.truncated);
  EXPECT_FALSE(tess::delta_frame_applicable(poisoned.header,
                                            poisoned.header.from_version));

  // A baseline heals the stream (full baseline collection lands in the
  // S9.3 slice; the pending flag is the seam under test here).
  collector.mark_baseline_pending();
  const auto baseline = collector.publish();
  EXPECT_TRUE(baseline.header.baseline);
  EXPECT_FALSE(baseline.header.truncated);

  mark_box(world, tess::Coord3{6, 6, 0}, tess::Extent3{1, 1, 1}, kTerrainBit);
  tess::collect_tile_deltas(collector, world, kTerrainBit);
  const auto healed = collector.publish();
  EXPECT_FALSE(healed.header.truncated);
}

TEST(TessDeltaFrame, BaselinePublishDropsPendingEntityRecords) {
  auto collector = make_collector();
  collector.begin_tick(1);
  collector.record_spawn(tess::EntityHandle{1}, tess::Coord3{0, 0, 0});
  collector.record_move(tess::EntityHandle{1}, tess::Coord3{0, 0, 0},
                        tess::Coord3{1, 0, 0});
  collector.mark_baseline_pending();

  // The consumer re-snapshots its entity presentation on every baseline
  // apply, so carrying entity records would double-apply them.
  const auto frame = collector.publish();
  EXPECT_TRUE(frame.header.baseline);
  EXPECT_TRUE(frame.entities().empty());
}

TEST(TessDeltaFrame, BaselineAfterTruncationRecoversInOnePublish) {
  // A pending truncation is superseded by a full baseline: dropped tile
  // records are covered by the repaint, dropped entity records by the
  // consumer's baseline re-snapshot. The recovering baseline must be
  // usable immediately, not truncated by the earlier overflow.
  World world;
  tess::DeltaCollector collector;
  collector.reserve(World::chunk_count, 256, 1);
  collector.begin_tick(1);
  collector.record_spawn(tess::EntityHandle{1}, tess::Coord3{0, 0, 0});
  collector.record_spawn(tess::EntityHandle{2}, tess::Coord3{1, 0, 0});
  ASSERT_EQ(collector.stats().truncations, 1u);

  tess::collect_baseline(collector, world, kTerrainBit);
  const auto frame = collector.publish();
  EXPECT_TRUE(frame.header.baseline);
  EXPECT_FALSE(frame.header.truncated);
  EXPECT_TRUE(
      tess::delta_frame_applicable(frame.header, tess::RenderVersion{0}));
}

TEST(TessDeltaFrame, TruncatedHeaderOnlyPublishBumpsAndIsNotEmpty) {
  // clear() drops records unrecoverably; the resulting gap frame must
  // advance the version chain (a lossy consumer that misses it must not
  // be able to apply the next delta as if nothing was dropped) and must
  // not read as an ignorable empty frame.
  auto collector = make_collector();
  collector.begin_tick(1);
  collector.record_spawn(tess::EntityHandle{1}, tess::Coord3{0, 0, 0});
  collector.clear();

  const auto gap = collector.publish();
  EXPECT_TRUE(gap.header.truncated);
  EXPECT_FALSE(gap.empty());
  EXPECT_EQ(gap.header.to_version.value, gap.header.from_version.value + 1);
}

TEST(TessDeltaFrame, OversizedDirtyExtentsClipSafely) {
  // Dirty-bound unions may carry extents at or above 2^63; the clip
  // must saturate instead of wrapping and still cover the chunk.
  World world;
  auto collector = make_collector(/*threshold=*/4);
  world.mark_dirty(
      tess::chunk_key<Shape>(tess::tile_key<Shape>(tess::Coord3{2, 2, 0})),
      kTerrainBit,
      tess::Box3{
          tess::Coord3{2, 2, 0},
          tess::Extent3{std::uint64_t{1} << 63U, std::uint64_t{1} << 63U, 1}});

  tess::collect_tile_deltas(collector, world, kTerrainBit);
  const auto frame = collector.publish();
  ASSERT_EQ(frame.chunks().size(), 1u);
  EXPECT_EQ(frame.chunks()[0].tile_count, 0u);
  // Clipped to the chunk: origin at the mark, ending at the chunk edge.
  EXPECT_EQ(frame.chunks()[0].bounds.origin, (tess::Coord3{2, 2, 0}));
  EXPECT_EQ(frame.chunks()[0].bounds.extent.x, 6u);
  EXPECT_EQ(frame.chunks()[0].bounds.extent.y, 6u);
}

TEST(TessDeltaFrame, FullBaselineCoversEveryChunkAndHealsTheStream) {
  World world;
  tess::DeltaCollector collector;
  collector.reserve(World::chunk_count, 256, 8);

  // Pending dirty records are superseded by the baseline; the dirty
  // bits under the mask are consumed.
  mark_box(world, tess::Coord3{3, 3, 0}, tess::Extent3{2, 2, 1}, kTerrainBit);
  tess::collect_tile_deltas(collector, world, kTerrainBit);
  mark_box(world, tess::Coord3{20, 20, 0}, tess::Extent3{1, 1, 1}, kTerrainBit);
  tess::collect_baseline(collector, world, kTerrainBit);

  const auto frame = collector.publish();
  EXPECT_TRUE(frame.header.baseline);
  EXPECT_FALSE(frame.header.truncated);
  ASSERT_EQ(frame.chunks().size(), World::chunk_count);
  for (const auto& chunk : frame.chunks()) {
    EXPECT_EQ(chunk.tile_count, 0u);
    EXPECT_EQ(chunk.dirty_mask, kTerrainBit);
    EXPECT_EQ(chunk.bounds.extent.x, 8u);
    EXPECT_EQ(chunk.bounds.extent.y, 8u);
  }
  // A fresh consumer can adopt it.
  EXPECT_TRUE(
      tess::delta_frame_applicable(frame.header, tess::RenderVersion{0}));

  // Everything under the mask was consumed.
  tess::collect_tile_deltas(collector, world, kTerrainBit);
  EXPECT_TRUE(collector.publish().empty());
}

TEST(TessDeltaFrame, NarrowerBaselineCoversPreviouslyCollectedMask) {
  World world;
  tess::DeltaCollector collector;
  collector.reserve(World::chunk_count, 256, 8);

  mark_box(world, tess::Coord3{3, 3, 0}, tess::Extent3{1, 1, 1}, kTerrainBit);
  tess::collect_tile_deltas(collector, world, kTerrainBit);
  ASSERT_EQ(collector.pending_tile_count(), 1u);
  tess::collect_baseline(collector, world, kDecorBit);

  const auto frame = collector.publish();
  ASSERT_TRUE(frame.header.baseline);
  EXPECT_FALSE(frame.header.truncated);
  EXPECT_EQ(frame.header.dirty_mask, kTerrainBit | kDecorBit);
  ASSERT_EQ(frame.chunks().size(), World::chunk_count);
  for (const auto& chunk : frame.chunks()) {
    EXPECT_EQ(chunk.dirty_mask, frame.header.dirty_mask);
    EXPECT_EQ(chunk.tile_count, 0u);
  }
  EXPECT_TRUE(frame.tiles().empty());
}

TEST(TessDeltaFrame, OverflowingBaselineIsTruncatedAndNeverApplicable) {
  World world;
  tess::DeltaCollector collector;
  collector.reserve(4, 16, 4);  // world has 16 chunks; only 4 fit

  tess::collect_baseline(collector, world, kTerrainBit);
  const auto frame = collector.publish();
  EXPECT_TRUE(frame.header.baseline);
  EXPECT_TRUE(frame.header.truncated);
  EXPECT_FALSE(
      tess::delta_frame_applicable(frame.header, tess::RenderVersion{0}));
}

TEST(TessDeltaFrame, OverlaysStageCopiesAndReplaceEveryFrame) {
  tess::DeltaCollector collector;
  collector.reserve(4, 16, 4, 4, 32);

  std::vector<tess::Coord3> route{{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
  {
    const auto view = tess::PathView{route};
    collector.stage_path_overlay(tess::EntityHandle{5}, tess::PathTicket{},
                                 view.suffix(1));
  }
  // Mutate the source after staging: the frame must carry the copy.
  route.assign({{9, 9, 0}, {9, 9, 0}, {9, 9, 0}});

  const auto frame = collector.publish();
  ASSERT_EQ(frame.overlays().size(), 1u);
  EXPECT_EQ(frame.overlays()[0].entity, (tess::EntityHandle{5}));
  ASSERT_EQ(frame.overlays()[0].node_count, 2u);
  EXPECT_EQ(frame.overlay_nodes()[frame.overlays()[0].first_node],
            (tess::Coord3{1, 0, 0}));
  EXPECT_EQ(frame.overlay_nodes()[frame.overlays()[0].first_node + 1],
            (tess::Coord3{2, 0, 0}));

  // Overlays never affect versioning or emptiness: full replacement,
  // and the next frame without staging carries none.
  EXPECT_TRUE(frame.empty());
  EXPECT_EQ(frame.header.from_version, frame.header.to_version);
  const auto next = collector.publish();
  EXPECT_TRUE(next.overlays().empty());
}

TEST(TessDeltaFrame, OverlayOverflowDropsTheOverlayNotTheFrame) {
  tess::DeltaCollector collector;
  collector.reserve(4, 16, 4, 1, 4);

  std::vector<tess::Coord3> long_route(8, tess::Coord3{1, 1, 0});
  const auto view = tess::PathView{long_route};
  collector.stage_path_overlay(tess::EntityHandle{1}, tess::PathTicket{}, view);
  EXPECT_EQ(collector.stats().overlay_truncations, 1u);

  std::vector<tess::Coord3> short_route(3, tess::Coord3{2, 2, 0});
  const auto short_view = tess::PathView{short_route};
  collector.stage_path_overlay(tess::EntityHandle{2}, tess::PathTicket{},
                               short_view);

  const auto frame = collector.publish();
  ASSERT_EQ(frame.overlays().size(), 1u);
  EXPECT_EQ(frame.overlays()[0].entity, (tess::EntityHandle{2}));
  EXPECT_FALSE(frame.header.truncated);
}

TEST(TessDeltaFrame, RetainedOverlaysSurviveNeedsOnlyTicketInvalidation) {
  tess::DeltaCollector collector;
  collector.reserve(4, 16, 4, 2, 16);

  std::array<tess::PathAgentState, 2> agents{};
  std::array<tess::EntityHandle, 2> handles{tess::EntityHandle{10},
                                            tess::EntityHandle{11}};
  tess::PathAgentRoutes routes;
  routes.routes = {
      {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}},
      {{0, 1, 0}, {1, 1, 0}, {2, 1, 0}},
  };

  tess::PathRequestRuntime runtime;
  for (std::size_t i = 0; i < agents.size(); ++i) {
    agents[i].has_goal = true;
    agents[i].last_result = tess::PathStatus::Found;
    agents[i].phase = tess::PathAgentPhase::Following;
    agents[i].ticket = runtime.submit(
        tess::PathRequest{routes.routes[i].front(), routes.routes[i].back()});
  }
  agents[0].path_index = 1;
  const auto old_ticket = agents[0].ticket;

  const auto stats = tess::submit_path_agents(agents, runtime,
                                              tess::PathSubmitScope::NeedsOnly);
  EXPECT_EQ(stats.submitted, 0u);
  const auto current = runtime.submit(
      tess::PathRequest{tess::Coord3{4, 4, 0}, tess::Coord3{5, 4, 0}});
  ASSERT_NE(current.generation, old_ticket.generation);

  tess::collect_path_overlays(collector, agents, routes, handles);
  const auto frame = collector.publish();
  ASSERT_EQ(frame.overlays().size(), 2u);
  EXPECT_EQ(frame.overlays()[0].entity, handles[0]);
  EXPECT_EQ(frame.overlays()[0].ticket.value, old_ticket.value);
  EXPECT_EQ(frame.overlays()[0].ticket.generation, old_ticket.generation);
  EXPECT_NE(frame.overlays()[0].ticket.generation, current.generation);
  EXPECT_EQ(frame.overlays()[0].node_count, 2u);
  EXPECT_EQ(frame.overlay_nodes()[frame.overlays()[0].first_node],
            (tess::Coord3{1, 0, 0}));
  EXPECT_EQ(frame.overlays()[1].entity, handles[1]);
  EXPECT_EQ(frame.overlays()[1].node_count, 3u);
}

TEST(TessDeltaFrame, RetainedOverlaySelectionSupportsQueueProducedRoutes) {
  World world;
  for (auto& page : world.chunks()) {
    std::fill(page.field_span<TerrainTag>().begin(),
              page.field_span<TerrainTag>().end(), 1u);
  }

  std::array<tess::PathAgentState, 3> agents{};
  tess::set_path_agent_goal(agents[0], tess::Coord3{1, 0, 0});
  agents[0].last_result = tess::PathStatus::Found;
  tess::set_path_agent_goal(agents[1], tess::Coord3{3, 1, 0});
  tess::set_path_agent_goal(agents[2], tess::Coord3{3, 2, 0});
  agents[2].last_result = tess::PathStatus::NoPath;
  agents[2].phase = tess::PathAgentPhase::Blocked;

  tess::PathAgentRoutes routes;
  routes.ensure_size(agents.size());
  routes.routes[2] = {{0, 2, 0}, {1, 2, 0}};
  tess::PathAgentReplanQueue queue;
  ASSERT_TRUE(queue.request(1, agents[1]));
  tess::PathScratch scratch;
  const auto stats = tess::process_unit_path_agent_replans<World, TerrainTag>(
      world, agents, routes, queue, scratch);
  ASSERT_EQ(stats.found, 1u);
  ASSERT_EQ(agents[1].ticket.generation, 0u);

  tess::DeltaCollector collector;
  collector.reserve(4, 16, 4, 3, 32);
  const std::array handles{tess::EntityHandle{20}, tess::EntityHandle{21},
                           tess::EntityHandle{22}};
  const std::array<std::size_t, 3> selection{2, 1, 0};
  tess::collect_path_overlays(collector, agents, routes, handles, selection);
  const auto frame = collector.publish();

  ASSERT_EQ(frame.overlays().size(), 1u);
  EXPECT_EQ(frame.overlays()[0].entity, handles[1]);
  EXPECT_EQ(frame.overlays()[0].ticket.generation, 0u);
  EXPECT_EQ(frame.overlay_nodes()[frame.overlays()[0].first_node],
            agents[1].position);
  EXPECT_EQ(frame.overlay_nodes()[frame.overlays()[0].first_node +
                                  frame.overlays()[0].node_count - 1],
            agents[1].goal);
}

TEST(TessDeltaFrame, RetainedOverlayOverflowRemainsBestEffort) {
  std::array<tess::PathAgentState, 2> agents{};
  for (auto& agent : agents) {
    agent.has_goal = true;
    agent.last_result = tess::PathStatus::Found;
    agent.phase = tess::PathAgentPhase::Following;
  }
  tess::PathAgentRoutes routes;
  routes.routes = {
      {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}},
      {{0, 1, 0}, {1, 1, 0}, {2, 1, 0}},
  };
  const std::array handles{tess::EntityHandle{30}, tess::EntityHandle{31}};
  tess::DeltaCollector collector;
  collector.reserve(4, 16, 4, 1, 3);

  tess::collect_path_overlays(collector, agents, routes, handles);
  const auto frame = collector.publish();
  ASSERT_EQ(frame.overlays().size(), 1u);
  EXPECT_EQ(frame.overlays()[0].entity, handles[0]);
  EXPECT_EQ(collector.stats().overlay_truncations, 1u);
  EXPECT_FALSE(frame.header.truncated);
}

#if TESS_ENABLE_ASSERTS
TEST(TessDeltaFrameDeathTest, RetainedOverlaysRejectMismatchedPairing) {
  tess::DeltaCollector collector;
  std::array<tess::PathAgentState, 1> agents{};
  tess::PathAgentRoutes routes;
  routes.ensure_size(agents.size());
  const std::array<tess::EntityHandle, 0> handles{};
  EXPECT_DEATH(tess::collect_path_overlays(collector, agents, routes, handles),
               "tess assertion failed");
}

TEST(TessDeltaFrameDeathTest, RetainedOverlaysRejectMissingRoute) {
  tess::DeltaCollector collector;
  std::array<tess::PathAgentState, 1> agents{};
  tess::PathAgentRoutes routes;
  const std::array handles{tess::EntityHandle{40}};
  EXPECT_DEATH(tess::collect_path_overlays(collector, agents, routes, handles),
               "tess assertion failed");
}

TEST(TessDeltaFrameDeathTest, RetainedSelectionRejectsInvalidIndex) {
  tess::DeltaCollector collector;
  std::array<tess::PathAgentState, 1> agents{};
  tess::PathAgentRoutes routes;
  routes.ensure_size(agents.size());
  const std::array handles{tess::EntityHandle{41}};
  const std::array<std::size_t, 1> selection{1};
  EXPECT_DEATH(tess::collect_path_overlays(collector, agents, routes, handles,
                                           selection),
               "tess assertion failed");
}

TEST(TessDeltaFrameDeathTest, RuntimeSelectionRejectsInvalidIndex) {
  tess::DeltaCollector collector;
  tess::PathRequestRuntime runtime;
  std::array<tess::PathAgentState, 1> agents{};
  const std::array handles{tess::EntityHandle{42}};
  const std::array<std::size_t, 1> selection{1};
  EXPECT_DEATH(tess::collect_path_overlays(collector, runtime, agents, handles,
                                           selection),
               "tess assertion failed");
}
#endif

// ---- section-8 acceptance: randomized replay == projected state ----

struct ScriptRng {
  std::uint32_t state = 0x2545F491U;
  auto next() -> std::uint32_t {
    state ^= state << 13U;
    state ^= state >> 17U;
    state ^= state << 5U;
    return state;
  }
};

// One scripted mutation step: a handful of field writes with dirty
// marks, plus synthetic entity motion mirrored into a ground-truth map.
template <typename WorldT>
void script_tick(WorldT& world, tess::DeltaCollector& collector,
                 std::uint64_t tick, ScriptRng& rng,
                 std::unordered_map<std::uint64_t, tess::Coord3>& truth,
                 std::int64_t max_x, std::int64_t max_y) {
  collector.begin_tick(tick);
  const auto writes = 1 + rng.next() % 4;
  for (std::uint32_t i = 0; i < writes; ++i) {
    const auto x = static_cast<std::int64_t>(rng.next() % max_x);
    const auto y = static_cast<std::int64_t>(rng.next() % max_y);
    const auto coord = tess::Coord3{x, y, 0};
    world.template field<TerrainTag>(coord) =
        static_cast<std::uint8_t>(rng.next() % 255U);
    const auto wide = rng.next() % 8 == 0;
    const auto extent = wide ? tess::Extent3{5, 5, 1} : tess::Extent3{1, 1, 1};
    world.mark_dirty(tess::chunk_key<typename WorldT::shape_type>(
                         tess::tile_key<typename WorldT::shape_type>(coord)),
                     kTerrainBit, tess::Box3{coord, extent});
  }

  // Entity churn: spawn up to 8 entities, move/teleport/park them.
  const auto handle_value = 1 + rng.next() % 8;
  const auto entity = tess::EntityHandle{handle_value};
  const auto it = truth.find(handle_value);
  if (it == truth.end()) {
    const auto at =
        tess::Coord3{static_cast<std::int64_t>(rng.next() % max_x),
                     static_cast<std::int64_t>(rng.next() % max_y), 0};
    collector.record_spawn(entity, at);
    truth[handle_value] = at;
  } else {
    const auto roll = rng.next() % 8;
    if (roll < 5) {
      const auto from = it->second;
      auto to = from;
      to.x = std::min<std::int64_t>(
          max_x - 1,
          std::max<std::int64_t>(0, to.x + (roll % 2 != 0 ? 1 : -1)));
      collector.record_move(entity, from, to);
      it->second = to;
    } else if (roll < 7) {
      const auto to =
          tess::Coord3{static_cast<std::int64_t>(rng.next() % max_x),
                       static_cast<std::int64_t>(rng.next() % max_y), 0};
      collector.record_teleport(entity, it->second, to);
      it->second = to;
    } else {
      collector.record_park(entity, it->second);
      truth.erase(it);
    }
  }
}

template <typename WorldT>
void expect_entities_match(
    const tess_test::RenderReplayGrid<WorldT, TerrainTag, DecorTag>& grid,
    const std::unordered_map<std::uint64_t, tess::Coord3>& truth) {
  ASSERT_EQ(grid.entity_count(), truth.size());
  for (const auto& [value, coord] : truth) {
    const auto tile = grid.entity_tile(tess::EntityHandle{value});
    if (!tile.has_value()) {
      ADD_FAILURE() << "entity " << value << " missing from the shadow map";
      continue;
    }
    EXPECT_EQ(*tile, coord);
  }
}

TEST(TessDeltaFrame, RandomizedPerTickReplayMatchesProjection) {
  World world;
  tess::DeltaCollector collector;
  collector.reserve(World::chunk_count, 4096, 32);
  tess_test::RenderReplayGrid<World, TerrainTag, DecorTag> grid;
  std::unordered_map<std::uint64_t, tess::Coord3> truth;
  ScriptRng rng{1234};

  // Late join: the fresh grid rejects the first delta frame and enters
  // through a baseline.
  mark_box(world, tess::Coord3{1, 1, 0}, tess::Extent3{1, 1, 1}, kTerrainBit);
  tess::collect_tile_deltas(collector, world, kTerrainBit);
  ASSERT_EQ(grid.apply(collector.publish(), world),
            tess_test::ReplayApplyStatus::NeedsBaseline);
  tess::collect_baseline(collector, world, kTerrainBit);
  ASSERT_EQ(grid.apply(collector.publish(), world),
            tess_test::ReplayApplyStatus::Applied);
  ASSERT_TRUE(grid.matches_world(world));

  for (std::uint64_t tick = 1; tick <= 64; ++tick) {
    script_tick(world, collector, tick, rng, truth, 32, 32);
    tess::collect_tile_deltas(collector, world, kTerrainBit);
    ASSERT_EQ(grid.apply(collector.publish(), world),
              tess_test::ReplayApplyStatus::Applied);
    if (tick % 4 == 0) {
      ASSERT_TRUE(grid.matches_world(world));
      expect_entities_match(grid, truth);
    }
  }
}

TEST(TessDeltaFrame, CoalescedEightTickFramesReplayIdentically) {
  World world;
  tess::DeltaCollector collector;
  collector.reserve(World::chunk_count, 4096, 32);
  tess_test::RenderReplayGrid<World, TerrainTag, DecorTag> grid;
  std::unordered_map<std::uint64_t, tess::Coord3> truth;
  ScriptRng rng{777};

  tess::collect_baseline(collector, world, kTerrainBit);
  ASSERT_EQ(grid.apply(collector.publish(), world),
            tess_test::ReplayApplyStatus::Applied);

  // Eight sim ticks fold into one published frame (the Speed4x/backlog
  // shape); replay must still converge to the projection at every
  // publish, and coalesced entity records must land on final tiles.
  for (std::uint64_t frame = 0; frame < 12; ++frame) {
    for (std::uint64_t step = 0; step < 8; ++step) {
      const auto tick = frame * 8 + step + 1;
      script_tick(world, collector, tick, rng, truth, 32, 32);
    }
    tess::collect_tile_deltas(collector, world, kTerrainBit);
    const auto published = collector.publish();
    EXPECT_EQ(published.header.ticks, 8u);
    ASSERT_EQ(grid.apply(published, world),
              tess_test::ReplayApplyStatus::Applied);
    ASSERT_TRUE(grid.matches_world(world));
    expect_entities_match(grid, truth);
  }
}

TEST(TessDeltaFrame, LossyConsumerReconvergesThroughABaseline) {
  World world;
  tess::DeltaCollector collector;
  collector.reserve(World::chunk_count, 4096, 32);
  tess_test::RenderReplayGrid<World, TerrainTag, DecorTag> grid;
  std::unordered_map<std::uint64_t, tess::Coord3> truth;
  ScriptRng rng{424242};

  tess::collect_baseline(collector, world, kTerrainBit);
  ASSERT_EQ(grid.apply(collector.publish(), world),
            tess_test::ReplayApplyStatus::Applied);

  for (std::uint64_t tick = 1; tick <= 48; ++tick) {
    script_tick(world, collector, tick, rng, truth, 32, 32);
    tess::collect_tile_deltas(collector, world, kTerrainBit);
    const auto frame = collector.publish();
    if (tick % 5 == 0) {
      // Drop the frame: the consumer missed a state-carrying publish
      // and must detect the gap on the next one.
      continue;
    }
    const auto status = grid.apply(frame, world);
    if (status == tess_test::ReplayApplyStatus::NeedsBaseline) {
      tess::collect_baseline(collector, world, kTerrainBit);
      ASSERT_EQ(grid.apply(collector.publish(), world),
                tess_test::ReplayApplyStatus::Applied);
      // Model the consumer's entity re-snapshot from ground truth.
      for (const auto& [value, coord] : truth) {
        grid.snapshot_entity(tess::EntityHandle{value}, coord);
      }
      ASSERT_TRUE(grid.matches_world(world));
      expect_entities_match(grid, truth);
    }
  }
  // Final convergence: one clean frame after the last drop.
  tess::collect_tile_deltas(collector, world, kTerrainBit);
  const auto final_frame = collector.publish();
  if (grid.apply(final_frame, world) ==
      tess_test::ReplayApplyStatus::NeedsBaseline) {
    tess::collect_baseline(collector, world, kTerrainBit);
    ASSERT_EQ(grid.apply(collector.publish(), world),
              tess_test::ReplayApplyStatus::Applied);
    for (const auto& [value, coord] : truth) {
      grid.snapshot_entity(tess::EntityHandle{value}, coord);
    }
  }
  ASSERT_TRUE(grid.matches_world(world));
  expect_entities_match(grid, truth);
}

TEST(TessDeltaFrame, SparseResidentReplayMatchesResidentProjection) {
  using SparseWorld = tess::SparseResidentWorld<Shape, Schema>;
  SparseWorld world{tess::ResidencyConfig{1U << 20U}};
  const auto chunk_a =
      tess::chunk_key<Shape>(tess::tile_key<Shape>(tess::Coord3{0, 0, 0}));
  const auto chunk_b =
      tess::chunk_key<Shape>(tess::tile_key<Shape>(tess::Coord3{16, 16, 0}));
  (void)world.ensure_resident(chunk_a);
  (void)world.ensure_resident(chunk_b);

  tess::DeltaCollector collector;
  collector.reserve(16, 1024, 8);
  tess_test::RenderReplayGrid<SparseWorld, TerrainTag, DecorTag> grid;

  tess::collect_baseline(collector, world, kTerrainBit);
  ASSERT_EQ(grid.apply(collector.publish(), world),
            tess_test::ReplayApplyStatus::Applied);
  ASSERT_TRUE(grid.matches_world(world));

  ScriptRng rng{99};
  for (std::uint64_t tick = 1; tick <= 24; ++tick) {
    collector.begin_tick(tick);
    // Edits confined to the two resident chunks (no eviction in this
    // script: residency change records are deferred until a sparse
    // render consumer exists).
    const auto base =
        tick % 2 == 0 ? tess::Coord3{0, 0, 0} : tess::Coord3{16, 16, 0};
    const auto coord =
        tess::Coord3{base.x + static_cast<std::int64_t>(rng.next() % 8),
                     base.y + static_cast<std::int64_t>(rng.next() % 8), 0};
    world.template field<TerrainTag>(coord) =
        static_cast<std::uint8_t>(rng.next() % 255U);
    world.mark_dirty(tess::chunk_key<Shape>(tess::tile_key<Shape>(coord)),
                     kTerrainBit, tess::Box3{coord, tess::Extent3{1, 1, 1}});
    tess::collect_tile_deltas(collector, world, kTerrainBit);
    ASSERT_EQ(grid.apply(collector.publish(), world),
              tess_test::ReplayApplyStatus::Applied);
    ASSERT_TRUE(grid.matches_world(world));
  }
}

TEST(TessDeltaFrame, SteadyStateCollectionIsAllocationFree) {
  World world;
  auto collector = make_collector();

  // Warm one full cycle.
  mark_box(world, tess::Coord3{1, 1, 0}, tess::Extent3{2, 2, 1}, kTerrainBit);
  collector.begin_tick(1);
  collector.record_move(tess::EntityHandle{1}, tess::Coord3{0, 0, 0},
                        tess::Coord3{1, 0, 0});
  tess::collect_tile_deltas(collector, world, kTerrainBit);
  (void)collector.publish();

  tess_test::ScopedAllocationCounter counter;
  for (std::uint64_t tick = 2; tick < 34; ++tick) {
    mark_box(world, tess::Coord3{1, 1, 0}, tess::Extent3{2, 2, 1}, kTerrainBit);
    collector.begin_tick(tick);
    collector.record_move(tess::EntityHandle{1}, tess::Coord3{0, 0, 0},
                          tess::Coord3{1, 0, 0});
    tess::collect_tile_deltas(collector, world, kTerrainBit);
    const auto frame = collector.publish();
    ASSERT_FALSE(frame.empty());
  }
  EXPECT_EQ(counter.count(), 0u);
}

}  // namespace
