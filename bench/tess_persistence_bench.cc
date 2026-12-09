#include <benchmark/benchmark.h>
#include <tess/tess.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

struct TerrainTag {};
struct CostTag {};

using Shape = tess::Shape<tess::Extent3{512, 512, 1}, tess::Extent3{64, 64, 1}>;
using Fields = tess::FieldSchema<tess::Field<TerrainTag, std::uint8_t>,
                                 tess::Field<CostTag, std::uint32_t>>;
using World = tess::AlwaysResidentWorld<Shape, Fields>;
using Archive = tess::PersistenceSchema<
    0x62656e63682d776fULL, 1,
    tess::PersistedField<TerrainTag, 0x7465727261696eULL>,
    tess::PersistedField<CostTag, 0x636f7374ULL>>;

void persistence_bench_check(bool condition, const char* message) {
  if (!condition) {
    std::fprintf(stderr, "tess_bench correctness check failed: %s\n", message);
    std::abort();
  }
}

// Lower bound on a complete archive: every tile of both fields' payloads.
constexpr std::size_t kPayloadBytes =
    World::chunk_count * World::local_tile_count *
    (sizeof(std::uint8_t) + sizeof(std::uint32_t));

void populate(World& world) {
  for (std::uint64_t key = 0; key < World::chunk_count; ++key) {
    auto terrain = world.field_span<TerrainTag>(tess::ChunkKey{key});
    auto costs = world.field_span<CostTag>(tess::ChunkKey{key});
    for (std::size_t i = 0; i < terrain.size(); ++i) {
      terrain[i] = static_cast<std::uint8_t>((key + i) % 5);
      costs[i] = static_cast<std::uint32_t>(1 + (key * 17 + i) % 100);
    }
  }
}

bool same_fields(const World& a, const World& b) {
  for (std::uint64_t key = 0; key < World::chunk_count; ++key) {
    const auto a_terrain = a.field_span<TerrainTag>(tess::ChunkKey{key});
    const auto b_terrain = b.field_span<TerrainTag>(tess::ChunkKey{key});
    const auto a_costs = a.field_span<CostTag>(tess::ChunkKey{key});
    const auto b_costs = b.field_span<CostTag>(tess::ChunkKey{key});
    for (std::size_t i = 0; i < a_terrain.size(); ++i) {
      if (a_terrain[i] != b_terrain[i] || a_costs[i] != b_costs[i]) {
        return false;
      }
    }
  }
  return true;
}

// Every check below runs after the timed loop, so the measured work is
// exactly the save or load call and no result is retained per iteration.
// What the checks can claim about the timed iterations is stated at each.

void BM_persistence_save_dense_512x512(benchmark::State& state) {
  World world;
  populate(world);
  std::vector<std::byte> bytes;
  for (auto _ : state) {
    auto result = tess::save_world_archive<Archive>(world, bytes);
    benchmark::DoNotOptimize(std::size_t{result.bytes_written});
    benchmark::ClobberMemory();
  }
  // `bytes` still holds the final timed save's output: check it before
  // anything writes the buffer again.
  persistence_bench_check(bytes.size() > kPayloadBytes,
                          "timed save wrote less than both fields' payloads");
  World restored;
  const auto loaded =
      tess::load_world_archive<Archive>(restored, bytes, tess::DirtyMask{1u});
  persistence_bench_check(loaded.status == tess::WorldArchiveStatus::Ok &&
                              loaded.bytes_processed == bytes.size(),
                          "timed save's archive does not load completely");
  persistence_bench_check(same_fields(world, restored),
                          "timed save's archive does not round-trip");
  // Save reads only the unchanged world, so every timed iteration wrote
  // these same bytes; an untimed repeat into a second buffer must
  // reproduce them exactly and report their size.
  std::vector<std::byte> repeat;
  const auto verified = tess::save_world_archive<Archive>(world, repeat);
  persistence_bench_check(repeat == bytes,
                          "an untimed save did not reproduce the timed bytes");
  persistence_bench_check(verified.bytes_written == repeat.size(),
                          "save reported a different size than it wrote");
  state.SetBytesProcessed(static_cast<std::int64_t>(state.iterations()) *
                          static_cast<std::int64_t>(verified.bytes_written));
}

void BM_persistence_load_dense_512x512(benchmark::State& state) {
  World source;
  populate(source);
  std::vector<std::byte> bytes;
  // This checked saved.status against Ok, which save could not return
  // anything but. bytes_written is the condition that can actually fail.
  const auto saved = tess::save_world_archive<Archive>(source, bytes);
  if (saved.bytes_written == 0) {
    state.SkipWithError("failed to prepare persistence archive");
    return;
  }

  World target;
  for (auto _ : state) {
    auto result =
        tess::load_world_archive<Archive>(target, bytes, tess::DirtyMask{1u});
    benchmark::DoNotOptimize(std::size_t{result.bytes_processed});
    benchmark::ClobberMemory();
  }
  // A load that fails before deserializing leaves the default-initialized
  // target in place (every source cost is nonzero), so this catches a
  // first timed load that exited early. For this dense world, every
  // failure path in load_world_archive depends only on the archive bytes
  // and the world's types, never on the target's contents, so each timed
  // load of these unchanged bytes returned what the untimed repeat below
  // returns.
  persistence_bench_check(same_fields(source, target),
                          "timed loads did not restore the source fields");
  const auto verified =
      tess::load_world_archive<Archive>(target, bytes, tess::DirtyMask{1u});
  persistence_bench_check(verified.status == tess::WorldArchiveStatus::Ok,
                          "load did not succeed");
  persistence_bench_check(verified.bytes_processed == bytes.size(),
                          "load did not consume the whole archive");
  persistence_bench_check(same_fields(source, target),
                          "load did not restore the source fields");
  state.SetBytesProcessed(static_cast<std::int64_t>(state.iterations()) *
                          static_cast<std::int64_t>(verified.bytes_processed));
}

BENCHMARK(BM_persistence_save_dense_512x512)
    ->Name("persistence/save_dense_512x512_2_fields");
BENCHMARK(BM_persistence_load_dense_512x512)
    ->Name("persistence/load_dense_512x512_2_fields");

}  // namespace
