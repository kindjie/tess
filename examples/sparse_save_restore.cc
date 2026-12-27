// An archive carries resident chunks. The host still owns missing data.
#include <tess/tess.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {
struct Passable {};
using Shape = tess::Shape<tess::Extent3{16, 2}, tess::Extent3{4, 2}>;
using Schema = tess::FieldSchema<tess::Field<Passable, std::uint8_t>>;
using World = tess::SparseResidentWorld<Shape, Schema>;
using Field = tess::PersistedField<Passable, 1>;
using Archive = tess::PersistenceSchema<42, 1, Field>;
using OtherArchive = tess::PersistenceSchema<43, 1, Field>;
using Status = tess::WorldArchiveStatus;
using Tiles = std::array<std::uint8_t, 8>;
constexpr tess::ChunkKey kWest{0}, kBridge{1}, kEast{2}, kDistant{3};
constexpr Tiles kWestBank{1, 1, 1, 1, 1, 0, 0, 0};
constexpr Tiles kEastBank{1, 1, 1, 1, 0, 0, 0, 1};

void write_chunk(World& world, tess::ChunkKey key, const Tiles& tiles) {
  (void)world.ensure_resident(key);
  std::ranges::copy(tiles, world.field_span<Passable>(key).begin());
  world.mark_content_changed(key);
}

auto matches(const World& world, tess::ChunkKey key, const Tiles& tiles)
    -> bool {
  return world.is_resident(key) &&
         std::ranges::equal(world.field_span<Passable>(key), tiles);
}

auto round_trip() -> bool {
  const tess::ResidencyConfig budget{3 * World::page_byte_size};
  World source{budget};
  write_chunk(source, kEast, kEastBank);
  write_chunk(source, kWest, kWestBank);

  std::vector<std::byte> bytes;
  if (tess::save_world_archive<Archive>(source, bytes).bytes_written == 0)
    return false;
  const auto inspected = tess::inspect_world_archive(bytes);
  if (inspected.status != Status::Ok || inspected.info.chunk_count != 2 ||
      inspected.info.schema_id != Archive::id ||
      inspected.info.schema_version != Archive::version)
    return false;
  std::cout << "archive: " << inspected.info.chunk_count << " resident chunks, "
            << bytes.size() << " bytes\n";

  // Replace a different resident set. First prove a schema mismatch
  // leaves the original page in place, with the same data and generation.
  World target{budget};
  constexpr Tiles sentinel{0, 1, 0, 1, 0, 1, 0, 1};
  write_chunk(target, kDistant, sentinel);
  const auto generation = target.residency_generation(kDistant);
  if (tess::load_world_archive<OtherArchive>(target, bytes).status !=
          Status::SchemaMismatch ||
      target.resident_count() != 1 || !matches(target, kDistant, sentinel) ||
      target.residency_generation(kDistant) != generation)
    return false;

  if (tess::load_world_archive<Archive>(target, bytes).status != Status::Ok ||
      target.resident_count() != 2 || !matches(target, kWest, kWestBank) ||
      !matches(target, kEast, kEastBank) || target.is_resident(kBridge) ||
      target.is_resident(kDistant))
    return false;

  tess::PathScratch scratch;
  const auto search = [&] {
    return tess::astar_path<World, Passable>(
        target, tess::PathRequest{tess::Coord2{0, 0}, tess::Coord2{11, 0}},
        scratch, tess::MissingChunkPolicy::ReportIndeterminate);
  };
  if (search().status != tess::PathStatus::Indeterminate ||
      target.is_resident(kBridge))
    return false;
  // The application keeps this chunk separately. Materializing a page
  // alone would leave its tiles impassable.
  constexpr Tiles bridge_store{1, 1, 1, 1, 0, 0, 0, 0};
  write_chunk(target, kBridge, bridge_store);
  const auto route = search();
  return route.status == tess::PathStatus::Found && route.cost == 11 &&
         matches(target, kBridge, bridge_store) &&
         matches(target, kWest, kWestBank) &&
         matches(target, kEast, kEastBank) && !target.is_resident(kDistant);
}
}  // namespace

int main() {
  if (!round_trip()) {
    std::cerr << "sparse save/restore failed\n";
    return 1;
  }
  std::cout << "Indeterminate -> load bridge -> Found\n";
}
