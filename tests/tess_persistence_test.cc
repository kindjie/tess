#include <gtest/gtest.h>
#include <tess/tess.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace {

struct TerrainTag {};
struct CostTag {};
struct TinyTag {};
struct ModeTag {};
struct EnabledTag {};
struct LaterByteTag {};

enum class ScopedMode : std::uint8_t {
  Known = 1,
};

enum LegacyMode : std::uint8_t {
  LegacyKnown = 1,
};

static_assert(tess::detail::archive_scalar_supported_v<ScopedMode>);
static_assert(!tess::detail::archive_scalar_supported_v<LegacyMode>);
static_assert(tess::detail::world_archive_format_version == 2);
static_assert(tess::detail::world_archive_chunk_prefix_size == 16);

using Shape = tess::Shape<tess::Extent3{8, 4, 1}, tess::Extent3{4, 2, 1}>;
using OtherShape = tess::Shape<tess::Extent3{16, 4, 1}, tess::Extent3{4, 2, 1}>;
using HexShape = tess::Shape<tess::Extent3{8, 4, 1}, tess::Extent3{4, 2, 1},
                             tess::lattice::HexAxial>;
using Fields = tess::FieldSchema<tess::Field<TerrainTag, std::uint16_t>,
                                 tess::Field<CostTag, float>>;
using Archive = tess::PersistenceSchema<
    0x746573742d776f72ULL, 3,
    tess::PersistedField<TerrainTag, 0x7465727261696eULL, 2>,
    tess::PersistedField<CostTag, 0x636f7374ULL, 1>>;
using ArchiveV4 = tess::PersistenceSchema<
    0x746573742d776f72ULL, 4,
    tess::PersistedField<TerrainTag, 0x7465727261696eULL, 2>,
    tess::PersistedField<CostTag, 0x636f7374ULL, 1>>;
using OtherArchive = tess::PersistenceSchema<
    0x6f746865722d776fULL, 3,
    tess::PersistedField<TerrainTag, 0x7465727261696eULL, 2>,
    tess::PersistedField<CostTag, 0x636f7374ULL, 1>>;
using ChangedFields = tess::PersistenceSchema<
    0x746573742d776f72ULL, 3,
    tess::PersistedField<TerrainTag, 0x7465727261696eULL, 3>,
    tess::PersistedField<CostTag, 0x636f7374ULL, 1>>;

using DenseWorld = tess::AlwaysResidentWorld<Shape, Fields>;
using SparseWorld = tess::SparseResidentWorld<Shape, Fields>;
using TinyShape = tess::Shape<tess::Extent3{1, 1, 1}, tess::Extent3{1, 1, 1}>;
using TinyFields = tess::FieldSchema<tess::Field<TinyTag, std::uint8_t>>;
using TinyArchive = tess::PersistenceSchema<
    0x0102030405060708ULL, 9,
    tess::PersistedField<TinyTag, 0x1112131415161718ULL, 3>>;
using TinyWorld = tess::AlwaysResidentWorld<TinyShape, TinyFields>;
using EnumFields = tess::FieldSchema<tess::Field<ModeTag, ScopedMode>,
                                     tess::Field<EnabledTag, bool>>;
using EnumArchive = tess::PersistenceSchema<
    0x2122232425262728ULL, 1,
    tess::PersistedField<ModeTag, 0x3132333435363738ULL>,
    tess::PersistedField<EnabledTag, 0x4142434445464748ULL>>;
using EnumWorld = tess::AlwaysResidentWorld<TinyShape, EnumFields>;
using ShortCircuitFields =
    tess::FieldSchema<tess::Field<EnabledTag, bool>,
                      tess::Field<LaterByteTag, std::uint8_t>>;
using ShortCircuitArchive = tess::PersistenceSchema<
    0x5152535455565758ULL, 1,
    tess::PersistedField<EnabledTag, 0x6162636465666768ULL>,
    tess::PersistedField<LaterByteTag, 0x7172737475767778ULL>>;
using ShortCircuitWorld =
    tess::AlwaysResidentWorld<TinyShape, ShortCircuitFields>;

constexpr auto kLoadDirty = tess::DirtyMask{1U << 6U};
constexpr std::size_t kBodySizeOffset = 12;
constexpr std::size_t kChecksumOffset = 20;
constexpr std::size_t kKeyLayoutOffset = 80;
constexpr std::size_t kSchemaIdOffset = 84;
constexpr std::size_t kResidencyOffset = 108;
constexpr std::size_t kFieldCountOffset = 109;
constexpr std::size_t kChunkCountOffset = 113;
constexpr std::size_t kHeaderSize = 121;
constexpr std::size_t kFieldDescriptorSize = 17;

template <typename UInt>
void write_unsigned_le(std::vector<std::byte>& bytes, std::size_t offset,
                       UInt value) {
  for (std::size_t i = 0; i < sizeof(UInt); ++i) {
    bytes[offset + i] =
        static_cast<std::byte>((value >> (i * 8U)) & static_cast<UInt>(0xff));
  }
}

template <typename UInt>
auto read_unsigned_le(std::span<const std::byte> bytes, std::size_t offset)
    -> UInt {
  auto value = UInt{};
  for (std::size_t i = 0; i < sizeof(UInt); ++i) {
    value = static_cast<UInt>(
        value |
        (static_cast<UInt>(std::to_integer<unsigned int>(bytes[offset + i]))
         << (i * 8U)));
  }
  return value;
}

void update_test_crc32(std::uint32_t& crc, std::span<const std::byte> bytes) {
  for (const auto byte : bytes) {
    crc ^= std::to_integer<std::uint8_t>(byte);
    for (int bit = 0; bit < 8; ++bit) {
      const auto mask =
          static_cast<std::uint32_t>(-static_cast<std::int32_t>(crc & 1U));
      crc = (crc >> 1U) ^ (0xedb88320U & mask);
    }
  }
}

auto test_archive_crc32(std::span<const std::byte> bytes) -> std::uint32_t {
  auto crc = std::uint32_t{0xffffffffU};
  update_test_crc32(crc, bytes.first(kChecksumOffset));
  update_test_crc32(crc,
                    bytes.subspan(kChecksumOffset + sizeof(std::uint32_t)));
  return ~crc;
}

void refresh_archive_checksum(std::vector<std::byte>& bytes) {
  write_unsigned_le(bytes, kChecksumOffset, test_archive_crc32(bytes));
}

auto decode_hex(std::string_view hex) -> std::vector<std::byte> {
  const auto nibble = [](char value) {
    if (value >= '0' && value <= '9') {
      return static_cast<unsigned int>(value - '0');
    }
    return static_cast<unsigned int>(value - 'a' + 10);
  };
  auto bytes = std::vector<std::byte>{};
  bytes.reserve(hex.size() / 2);
  for (std::size_t i = 0; i < hex.size(); i += 2) {
    bytes.push_back(
        static_cast<std::byte>((nibble(hex[i]) << 4U) | nibble(hex[i + 1])));
  }
  return bytes;
}

void fill_chunk(auto& world, tess::ChunkKey key, std::uint16_t base) {
  auto terrain = world.template field_span<TerrainTag>(key);
  auto costs = world.template field_span<CostTag>(key);
  for (std::size_t i = 0; i < terrain.size(); ++i) {
    terrain[i] = static_cast<std::uint16_t>(base + i);
    costs[i] = static_cast<float>(base) + static_cast<float>(i) * 0.25F;
  }
}

void expect_chunk(const auto& world, tess::ChunkKey key, std::uint16_t base) {
  const auto terrain = world.template field_span<TerrainTag>(key);
  const auto costs = world.template field_span<CostTag>(key);
  for (std::size_t i = 0; i < terrain.size(); ++i) {
    EXPECT_EQ(terrain[i], static_cast<std::uint16_t>(base + i));
    EXPECT_FLOAT_EQ(costs[i],
                    static_cast<float>(base) + static_cast<float>(i) * 0.25F);
  }
}

// A custom lattice is a documented extension point, and `LatticeType` only
// requires `version` to be convertible to uint32 -- not to be uint32. The
// writer deduced its width from the constant, so a uint64 version emitted
// four extra bytes into a fixed-width header: a file that saved Ok and
// could never be loaded.
struct WideVersionLattice {
  static constexpr tess::lattice::Identity identity =
      tess::lattice::Identity::Orthogonal;
  static constexpr std::uint64_t version = 1;

  template <auto Size, auto Chunk>
  static constexpr bool valid_shape = true;
};
static_assert(tess::lattice::LatticeType<WideVersionLattice>);

using WideShape = tess::Shape<tess::Extent3{1, 1, 1}, tess::Extent3{1, 1, 1},
                              WideVersionLattice>;
using WideWorld = tess::AlwaysResidentWorld<WideShape, TinyFields>;
using WideArchive = tess::PersistenceSchema<
    0x0102030405060708ULL, 9,
    tess::PersistedField<TinyTag, 0x1112131415161718ULL, 3>>;

TEST(TessPersistence, WideLatticeVersionStillWritesAFixedWidthHeader) {
  WideWorld source;
  source.field<TinyTag>({0, 0, 0}) = 0x5a;

  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<WideArchive>(source, bytes).bytes_written,
            0U);

  // The header must stay the size the reader expects, whatever width the
  // lattice declared its version at.
  const auto inspected = tess::inspect_world_archive(bytes);
  EXPECT_EQ(inspected.status, tess::WorldArchiveStatus::Ok);

  // And the round trip must actually work, not merely report Ok on save.
  WideWorld restored;
  const auto loaded = tess::load_world_archive<WideArchive>(restored, bytes);
  EXPECT_EQ(loaded.status, tess::WorldArchiveStatus::Ok);
  EXPECT_EQ(restored.field<TinyTag>({0, 0, 0}), 0x5a);
}

TEST(TessPersistence, ChecksumMatchesBitwiseReferenceAtEveryLength) {
  // The library folds eight bytes per step, so cover every tail length and
  // both sides of the checksum slot, and start at an unaligned address too.
  auto bytes = std::vector<std::byte>(kChecksumOffset + 4 + 41);
  auto value = std::uint32_t{0x9e3779b9U};
  for (auto& byte : bytes) {
    value = value * 1664525U + 1013904223U;
    byte = static_cast<std::byte>(value >> 24U);
  }
  for (std::size_t start = 0; start < 2; ++start) {
    for (auto size = kChecksumOffset + 4; size <= bytes.size() - start;
         ++size) {
      const auto archive =
          std::span<const std::byte>{bytes}.subspan(start, size);
      ASSERT_EQ(tess::detail::archive_crc32(archive),
                test_archive_crc32(archive))
          << "start " << start << ", size " << size;
    }
  }
}

TEST(TessPersistence, CanonicalFormatMatchesGoldenBytes) {
  TinyWorld source;
  source.field<TinyTag>({0, 0, 0}) = 0xab;
  source.mark_active(tess::ChunkKey{0}, tess::ActiveMask{0x01020304U});
  source.meta(tess::ChunkKey{0}).entity_count = 0x05060708U;

  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<TinyArchive>(source, bytes).bytes_written,
            0U);
  // This literal is intentionally independent of the archive writer: it locks
  // the complete v2 envelope, metadata, scalar encoding, and CRC byte order.
  const auto golden = decode_hex(
      "54455353574c4400020000002200000000000000c58682250100000000000000"
      "0100000000000000010000000000000001000000000000000100000000000000"
      "01000000000000004854524f0100000001000000080706050403020109000000"
      "0100000002000000010000000101000000010000000000000018171615141312"
      "1103000000010100000000000000000000000403020108070605ab");
  EXPECT_EQ(bytes, golden);

  TinyWorld restored;
  ASSERT_EQ(tess::load_world_archive<TinyArchive>(restored, golden).status,
            tess::WorldArchiveStatus::Ok);
  EXPECT_EQ(restored.field<TinyTag>({0, 0, 0}), 0xab);
  EXPECT_EQ(restored.active_mask(tess::ChunkKey{0}),
            tess::ActiveMask{0x01020304U});
  EXPECT_EQ(restored.meta(tess::ChunkKey{0}).entity_count, 0x05060708U);
}

TEST(TessPersistence, DenseArchiveRoundTripsAuthoritativeFieldsAndMetadata) {
  DenseWorld source;
  for (std::uint64_t key = 0; key < DenseWorld::chunk_count; ++key) {
    fill_chunk(source, tess::ChunkKey{key},
               static_cast<std::uint16_t>(key * 20));
  }
  source.mark_active(tess::ChunkKey{2}, tess::ActiveMask{0x5U});
  source.meta(tess::ChunkKey{2}).entity_count = 7;

  std::vector<std::byte> bytes;
  const auto saved = tess::save_world_archive<Archive>(source, bytes);
  ASSERT_GT(saved.bytes_written, 0U);
  EXPECT_EQ(saved.info.schema_id, Archive::id);
  EXPECT_EQ(saved.info.schema_version, Archive::version);
  EXPECT_EQ(saved.info.chunk_count, DenseWorld::chunk_count);
  EXPECT_EQ(saved.bytes_written, bytes.size());

  const auto inspected = tess::inspect_world_archive(bytes);
  ASSERT_EQ(inspected.status, tess::WorldArchiveStatus::Ok);
  EXPECT_EQ(inspected.info.size, Shape::size);
  EXPECT_EQ(inspected.info.chunk, Shape::chunk);
  EXPECT_EQ(inspected.info.lattice_identity,
            tess::lattice::Identity::Orthogonal);

  DenseWorld restored;
  restored.field<TerrainTag>({0, 0, 0}) = 999;
  const auto loaded =
      tess::load_world_archive<Archive>(restored, bytes, kLoadDirty);
  ASSERT_EQ(loaded.status, tess::WorldArchiveStatus::Ok);
  for (std::uint64_t key = 0; key < DenseWorld::chunk_count; ++key) {
    expect_chunk(restored, tess::ChunkKey{key},
                 static_cast<std::uint16_t>(key * 20));
    EXPECT_EQ(restored.dirty_mask(tess::ChunkKey{key}), kLoadDirty);
    EXPECT_EQ(restored.dirty_bounds(tess::ChunkKey{key}),
              (tess::Box3{tess::coord<Shape>(
                              tess::chunk_coord<Shape>(tess::ChunkKey{key}),
                              tess::LocalTileId{}),
                          Shape::chunk}));
  }
  EXPECT_EQ(restored.active_mask(tess::ChunkKey{2}), tess::ActiveMask{0x5U});
  EXPECT_EQ(restored.meta(tess::ChunkKey{2}).entity_count, 7U);
  EXPECT_EQ(restored.meta(tess::ChunkKey{2}).topology_version,
            tess::TopologyVersion{1U});
}

TEST(TessPersistence, FloatingScalarBitPatternsRoundTripExactly) {
  DenseWorld source;
  constexpr auto nan_bits = std::uint32_t{0x7fc12345U};
  constexpr auto negative_zero_bits = std::uint32_t{0x80000000U};
  auto costs = source.field_span<CostTag>(tess::ChunkKey{0});
  costs[0] = std::bit_cast<float>(nan_bits);
  costs[1] = std::bit_cast<float>(negative_zero_bits);

  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(source, bytes).bytes_written, 0U);
  DenseWorld restored;
  ASSERT_EQ(tess::load_world_archive<Archive>(restored, bytes).status,
            tess::WorldArchiveStatus::Ok);

  const auto restored_costs = restored.field_span<CostTag>(tess::ChunkKey{0});
  EXPECT_EQ(std::bit_cast<std::uint32_t>(restored_costs[0]), nan_bits);
  EXPECT_EQ(std::bit_cast<std::uint32_t>(restored_costs[1]),
            negative_zero_bits);
}

TEST(TessPersistence,
     ScopedEnumUnknownValuesLoadOnlyAfterCompleteScalarPreflight) {
  EnumWorld source;
  source.field<ModeTag>({0, 0, 0}) = ScopedMode::Known;
  source.field<EnabledTag>({0, 0, 0}) = true;
  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<EnumArchive>(source, bytes).bytes_written,
            0U);

  constexpr auto kFirstFieldOffset =
      kHeaderSize + EnumArchive::field_count * kFieldDescriptorSize +
      sizeof(std::uint64_t) + sizeof(std::uint32_t) * 2;
  bytes[kFirstFieldOffset] = std::byte{0xfe};
  bytes[kFirstFieldOffset + 1] = std::byte{2};
  refresh_archive_checksum(bytes);
  // Inspection is schema-independent and structural. The typed load preflight
  // is the layer that knows this byte is an invalid bool representation.
  EXPECT_EQ(tess::inspect_world_archive(bytes).status,
            tess::WorldArchiveStatus::Ok);

  EnumWorld target;
  target.field<ModeTag>({0, 0, 0}) = ScopedMode::Known;
  target.field<EnabledTag>({0, 0, 0}) = false;
  EXPECT_EQ(tess::load_world_archive<EnumArchive>(target, bytes).status,
            tess::WorldArchiveStatus::Corrupt);
  EXPECT_EQ(target.field<ModeTag>({0, 0, 0}), ScopedMode::Known);
  EXPECT_FALSE(target.field<EnabledTag>({0, 0, 0}));

  bytes[kFirstFieldOffset + 1] = std::byte{1};
  refresh_archive_checksum(bytes);
  ASSERT_EQ(tess::load_world_archive<EnumArchive>(target, bytes).status,
            tess::WorldArchiveStatus::Ok);
  EXPECT_EQ(static_cast<std::uint8_t>(target.field<ModeTag>({0, 0, 0})), 0xfe);
  EXPECT_TRUE(target.field<EnabledTag>({0, 0, 0}));
}

TEST(TessPersistence, DenseLoadInvalidatesWarmDerivedProducts) {
  DenseWorld target;
  for (std::uint64_t key = 0; key < DenseWorld::chunk_count; ++key) {
    auto terrain = target.template field_span<TerrainTag>(tess::ChunkKey{key});
    std::fill(terrain.begin(), terrain.end(), 1);
    target.mark_dirty(
        tess::ChunkKey{key}, tess::DirtyMask{1U},
        {tess::coord<Shape>(tess::chunk_coord<Shape>(tess::ChunkKey{key}),
                            tess::LocalTileId{}),
         Shape::chunk});
  }
  tess::GoalSet goals;
  goals.add({7, 3, 0});
  tess::DistanceFieldScratch scratch;
  tess::DistanceFieldProduct product;
  ASSERT_EQ((tess::build_distance_field_product<DenseWorld, TerrainTag>(
                 target, goals, product, scratch))
                .status,
            tess::PathStatus::Found);
  ASSERT_TRUE(product.is_valid(target));

  DenseWorld source;
  for (std::uint64_t key = 0; key < DenseWorld::chunk_count; ++key) {
    auto terrain = source.template field_span<TerrainTag>(tess::ChunkKey{key});
    std::fill(terrain.begin(), terrain.end(),
              static_cast<std::uint16_t>(key + 2));
  }
  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(source, bytes).bytes_written, 0U);
  ASSERT_EQ(tess::load_world_archive<Archive>(target, bytes, kLoadDirty).status,
            tess::WorldArchiveStatus::Ok);

  EXPECT_FALSE(product.is_valid(target));
}

TEST(TessPersistence, CanonicalBytesDoNotDependOnMutationOrder) {
  DenseWorld first;
  DenseWorld second;
  for (std::uint64_t key = 0; key < DenseWorld::chunk_count; ++key) {
    fill_chunk(first, tess::ChunkKey{key},
               static_cast<std::uint16_t>(key * 10));
  }
  for (std::uint64_t key = DenseWorld::chunk_count; key-- > 0;) {
    fill_chunk(second, tess::ChunkKey{key},
               static_cast<std::uint16_t>(key * 10));
  }
  first.mark_dirty(tess::ChunkKey{0}, tess::DirtyMask{1U},
                   {{0, 0, 0}, {1, 1, 1}});
  second.mark_dirty(tess::ChunkKey{3}, tess::DirtyMask{2U},
                    {{6, 2, 0}, {1, 1, 1}});

  std::vector<std::byte> first_bytes;
  std::vector<std::byte> second_bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(first, first_bytes).bytes_written,
            0U);
  ASSERT_GT(
      tess::save_world_archive<Archive>(second, second_bytes).bytes_written,
      0U);
  EXPECT_EQ(first_bytes, second_bytes);

  constexpr auto kChunkRecordSize =
      sizeof(std::uint64_t) + sizeof(std::uint32_t) * 2 +
      DenseWorld::local_tile_count * (sizeof(std::uint16_t) + sizeof(float));
  constexpr auto kFirstChunkOffset =
      kHeaderSize + Archive::field_count * kFieldDescriptorSize;
  for (std::uint64_t key = 0; key < DenseWorld::chunk_count; ++key) {
    EXPECT_EQ(read_unsigned_le<std::uint64_t>(
                  first_bytes, kFirstChunkOffset + key * kChunkRecordSize),
              key);
  }
}

TEST(TessPersistence, RejectsDamageWithoutMutatingTarget) {
  DenseWorld source;
  fill_chunk(source, tess::ChunkKey{0}, 20);
  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(source, bytes).bytes_written, 0U);

  DenseWorld target;
  target.field<TerrainTag>({0, 0, 0}) = 777;
  auto corrupt = bytes;
  corrupt.back() ^= std::byte{0x40};
  EXPECT_EQ(tess::load_world_archive<Archive>(target, corrupt).status,
            tess::WorldArchiveStatus::Corrupt);
  EXPECT_EQ(target.field<TerrainTag>({0, 0, 0}), 777);

  const auto truncated =
      std::span<const std::byte>{bytes}.first(bytes.size() - 1);
  EXPECT_EQ(tess::load_world_archive<Archive>(target, truncated).status,
            tess::WorldArchiveStatus::Truncated);
  EXPECT_EQ(target.field<TerrainTag>({0, 0, 0}), 777);
}

TEST(TessPersistence, DistinguishesShortAndMalformedEnvelopeLengths) {
  DenseWorld source;
  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(source, bytes).bytes_written, 0U);

  EXPECT_EQ(tess::inspect_world_archive(
                std::span<const std::byte>{bytes}.first(kHeaderSize - 1))
                .status,
            tess::WorldArchiveStatus::Truncated);

  auto changed = bytes;
  const auto body_size =
      read_unsigned_le<std::uint64_t>(changed, kBodySizeOffset);
  write_unsigned_le(changed, kBodySizeOffset, body_size + 1);
  refresh_archive_checksum(changed);
  EXPECT_EQ(tess::inspect_world_archive(changed).status,
            tess::WorldArchiveStatus::Truncated);

  changed = bytes;
  write_unsigned_le(changed, kBodySizeOffset, body_size - 1);
  refresh_archive_checksum(changed);
  EXPECT_EQ(tess::inspect_world_archive(changed).status,
            tess::WorldArchiveStatus::Corrupt);
}

TEST(TessPersistence, RejectsMetadataDamageWithoutMutatingTarget) {
  DenseWorld source;
  fill_chunk(source, tess::ChunkKey{0}, 20);
  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(source, bytes).bytes_written, 0U);

  DenseWorld target;
  target.field<TerrainTag>({0, 0, 0}) = 777;
  write_unsigned_le(bytes, kSchemaIdOffset, Archive::id ^ 1U);
  EXPECT_EQ(tess::inspect_world_archive(bytes).status,
            tess::WorldArchiveStatus::Corrupt);
  EXPECT_EQ(tess::load_world_archive<Archive>(target, bytes).status,
            tess::WorldArchiveStatus::Corrupt);
  EXPECT_EQ(target.field<TerrainTag>({0, 0, 0}), 777);
}

TEST(TessPersistence, ChunkFieldDecodeStopsAtFirstInvalidScalar) {
  ShortCircuitWorld target;
  target.field<LaterByteTag>({0, 0, 0}) = 0x55;
  const std::array bytes{std::byte{2}, std::byte{0xab}};
  tess::detail::ArchiveCursor cursor(bytes);

  EXPECT_FALSE((tess::detail::read_chunk_fields<ShortCircuitArchive>(
      target, tess::ChunkKey{0}, cursor)));
  EXPECT_EQ(cursor.position(), 1U);
  EXPECT_EQ(target.field<LaterByteTag>({0, 0, 0}), 0x55);
}

TEST(TessPersistence, ClassifiesCompatibilityBeforeMutation) {
  DenseWorld source;
  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(source, bytes).bytes_written, 0U);

  tess::AlwaysResidentWorld<OtherShape, Fields> other_shape;
  EXPECT_EQ(tess::load_world_archive<Archive>(other_shape, bytes).status,
            tess::WorldArchiveStatus::ShapeMismatch);
  EXPECT_EQ(tess::load_world_archive<OtherArchive>(other_shape, bytes).status,
            tess::WorldArchiveStatus::ShapeMismatch);

  tess::AlwaysResidentWorld<HexShape, Fields> other_lattice;
  EXPECT_EQ(tess::load_world_archive<Archive>(other_lattice, bytes).status,
            tess::WorldArchiveStatus::LatticeMismatch);
  EXPECT_EQ(tess::load_world_archive<OtherArchive>(other_lattice, bytes).status,
            tess::WorldArchiveStatus::LatticeMismatch);

  DenseWorld target;
  EXPECT_EQ(tess::load_world_archive<ArchiveV4>(target, bytes).status,
            tess::WorldArchiveStatus::MigrationRequired);
  EXPECT_EQ(tess::load_world_archive<OtherArchive>(target, bytes).status,
            tess::WorldArchiveStatus::SchemaMismatch);
  EXPECT_EQ(tess::load_world_archive<ChangedFields>(target, bytes).status,
            tess::WorldArchiveStatus::FieldMismatch);
}

TEST(TessPersistence, ClassifiesEnvelopeAndChunkCompatibilityStatuses) {
  DenseWorld source;
  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(source, bytes).bytes_written, 0U);
  DenseWorld target;

  auto changed = bytes;
  changed[0] ^= std::byte{1};
  EXPECT_EQ(tess::inspect_world_archive(changed).status,
            tess::WorldArchiveStatus::InvalidMagic);

  changed = bytes;
  write_unsigned_le(changed, 8, std::uint32_t{1});
  refresh_archive_checksum(changed);
  EXPECT_EQ(tess::inspect_world_archive(changed).status,
            tess::WorldArchiveStatus::UnsupportedFormat);

  changed = bytes;
  write_unsigned_le(changed, kKeyLayoutOffset, std::uint32_t{2});
  refresh_archive_checksum(changed);
  EXPECT_EQ(tess::load_world_archive<Archive>(target, changed).status,
            tess::WorldArchiveStatus::KeyLayoutMismatch);

  changed = bytes;
  changed[kResidencyOffset] =
      static_cast<std::byte>(tess::WorldArchiveResidency::SparseResident);
  refresh_archive_checksum(changed);
  EXPECT_EQ(tess::load_world_archive<Archive>(target, changed).status,
            tess::WorldArchiveStatus::ResidencyMismatch);

  changed = bytes;
  const auto first_chunk_key =
      kHeaderSize + Archive::field_count * kFieldDescriptorSize;
  write_unsigned_le(changed, first_chunk_key,
                    std::uint64_t{DenseWorld::chunk_count});
  refresh_archive_checksum(changed);
  EXPECT_EQ(tess::inspect_world_archive(changed).status,
            tess::WorldArchiveStatus::InvalidChunk);
}

TEST(TessPersistence, ClassifiesMagicBeforeVersionSpecificEnvelopeLength) {
  auto short_non_archive =
      std::vector<std::byte>(tess::detail::world_archive_magic.size());
  EXPECT_EQ(tess::inspect_world_archive(short_non_archive).status,
            tess::WorldArchiveStatus::InvalidMagic);

  auto future =
      std::vector<std::byte>(tess::detail::world_archive_magic.begin(),
                             tess::detail::world_archive_magic.end());
  future.resize(future.size() + sizeof(std::uint32_t));
  write_unsigned_le(future, tess::detail::world_archive_magic.size(),
                    std::uint32_t{3});
  EXPECT_EQ(tess::inspect_world_archive(future).status,
            tess::WorldArchiveStatus::UnsupportedFormat);
}

TEST(TessPersistence, DuplicateFieldIdsAreCorruptDuringInspection) {
  DenseWorld source;
  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(source, bytes).bytes_written, 0U);
  static_assert(Archive::field_count >= 2);

  const auto first_id = read_unsigned_le<std::uint64_t>(bytes, kHeaderSize);
  write_unsigned_le(bytes, kHeaderSize + kFieldDescriptorSize, first_id);
  refresh_archive_checksum(bytes);
  EXPECT_EQ(tess::inspect_world_archive(bytes).status,
            tess::WorldArchiveStatus::Corrupt);
}

TEST(TessPersistence, CompleteEnvelopeWithImpossibleFieldTableIsCorrupt) {
  DenseWorld source;
  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(source, bytes).bytes_written, 0U);

  const auto descriptor_bytes = Archive::field_count * kFieldDescriptorSize;
  bytes.resize(kHeaderSize + descriptor_bytes);
  write_unsigned_le(bytes, kBodySizeOffset,
                    static_cast<std::uint64_t>(descriptor_bytes));
  write_unsigned_le(bytes, kFieldCountOffset, std::uint32_t{3});
  write_unsigned_le(bytes, kChunkCountOffset, std::uint64_t{0});
  refresh_archive_checksum(bytes);
  EXPECT_EQ(tess::inspect_world_archive(bytes).status,
            tess::WorldArchiveStatus::Corrupt);
}

TEST(TessPersistence, InspectionRejectsInvalidDescriptorDomains) {
  DenseWorld source;
  std::vector<std::byte> canonical;
  ASSERT_GT(tess::save_world_archive<Archive>(source, canonical).bytes_written,
            0U);
  constexpr auto kKindOffset = std::size_t{12};
  constexpr auto kWidthOffset = std::size_t{13};

  auto invalid_width = canonical;
  write_unsigned_le(invalid_width, kHeaderSize + kWidthOffset,
                    std::uint32_t{3});
  refresh_archive_checksum(invalid_width);
  EXPECT_EQ(tess::inspect_world_archive(invalid_width).status,
            tess::WorldArchiveStatus::Corrupt);

  auto invalid_kind = canonical;
  invalid_kind[kHeaderSize + kKindOffset] = std::byte{0xff};
  refresh_archive_checksum(invalid_kind);
  EXPECT_EQ(tess::inspect_world_archive(invalid_kind).status,
            tess::WorldArchiveStatus::Corrupt);

  auto invalid_float = canonical;
  write_unsigned_le(invalid_float,
                    kHeaderSize + kFieldDescriptorSize + kWidthOffset,
                    std::uint32_t{2});
  refresh_archive_checksum(invalid_float);
  EXPECT_EQ(tess::inspect_world_archive(invalid_float).status,
            tess::WorldArchiveStatus::Corrupt);

  EnumWorld enum_source;
  std::vector<std::byte> enum_bytes;
  ASSERT_GT(tess::save_world_archive<EnumArchive>(enum_source, enum_bytes)
                .bytes_written,
            0U);
  write_unsigned_le(enum_bytes,
                    kHeaderSize + kFieldDescriptorSize + kWidthOffset,
                    std::uint32_t{2});
  refresh_archive_checksum(enum_bytes);
  EXPECT_EQ(tess::inspect_world_archive(enum_bytes).status,
            tess::WorldArchiveStatus::Corrupt);
}

TEST(TessPersistence, InspectionRejectsExcessFieldsAndOutOfRangeChunkKey) {
  DenseWorld source;
  std::vector<std::byte> canonical;
  ASSERT_GT(tess::save_world_archive<Archive>(source, canonical).bytes_written,
            0U);

  auto excess_fields = canonical;
  write_unsigned_le(
      excess_fields, kFieldCountOffset,
      static_cast<std::uint32_t>(tess::detail::world_archive_max_fields + 1));
  refresh_archive_checksum(excess_fields);
  EXPECT_EQ(tess::inspect_world_archive(excess_fields).status,
            tess::WorldArchiveStatus::Corrupt);

  auto out_of_range_key = canonical;
  constexpr auto kFirstChunkOffset =
      kHeaderSize + Archive::field_count * kFieldDescriptorSize;
  write_unsigned_le(out_of_range_key, kFirstChunkOffset,
                    DenseWorld::chunk_count);
  refresh_archive_checksum(out_of_range_key);
  EXPECT_EQ(tess::inspect_world_archive(out_of_range_key).status,
            tess::WorldArchiveStatus::InvalidChunk);
}

TEST(TessPersistence, DenseInspectionRequiresEveryLogicalChunk) {
  DenseWorld source;
  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(source, bytes).bytes_written, 0U);

  constexpr auto kChunkRecordSize =
      sizeof(std::uint64_t) + sizeof(std::uint32_t) * 2 +
      DenseWorld::local_tile_count * (sizeof(std::uint16_t) + sizeof(float));
  static_assert(DenseWorld::chunk_count > 1);
  bytes.resize(bytes.size() - kChunkRecordSize);
  write_unsigned_le(bytes, kBodySizeOffset,
                    static_cast<std::uint64_t>(bytes.size() - kHeaderSize));
  write_unsigned_le(bytes, kChunkCountOffset, DenseWorld::chunk_count - 1);
  refresh_archive_checksum(bytes);

  EXPECT_EQ(tess::inspect_world_archive(bytes).status,
            tess::WorldArchiveStatus::InvalidChunk);
}

TEST(TessPersistence, SparseArchiveIsCanonicalAndCapacityChecked) {
  const tess::ResidencyConfig two_chunks{SparseWorld::page_byte_size * 2};
  SparseWorld first(two_chunks);
  SparseWorld second(two_chunks);
  for (const auto key : {tess::ChunkKey{3}, tess::ChunkKey{1}}) {
    first.ensure_resident(key);
    fill_chunk(first, key, static_cast<std::uint16_t>(key.value * 10));
  }
  for (const auto key : {tess::ChunkKey{1}, tess::ChunkKey{3}}) {
    second.ensure_resident(key);
    fill_chunk(second, key, static_cast<std::uint16_t>(key.value * 10));
  }

  std::vector<std::byte> first_bytes;
  std::vector<std::byte> second_bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(first, first_bytes).bytes_written,
            0U);
  ASSERT_GT(
      tess::save_world_archive<Archive>(second, second_bytes).bytes_written,
      0U);
  EXPECT_EQ(first_bytes, second_bytes);

  constexpr auto kChunkRecordSize =
      sizeof(std::uint64_t) + sizeof(std::uint32_t) * 2 +
      SparseWorld::local_tile_count * (sizeof(std::uint16_t) + sizeof(float));
  constexpr auto kFirstChunkOffset =
      kHeaderSize + Archive::field_count * kFieldDescriptorSize;
  EXPECT_EQ(read_unsigned_le<std::uint64_t>(first_bytes, kFirstChunkOffset),
            1U);
  EXPECT_EQ(read_unsigned_le<std::uint64_t>(
                first_bytes, kFirstChunkOffset + kChunkRecordSize),
            3U);

  auto noncanonical = first_bytes;
  write_unsigned_le(noncanonical, kFirstChunkOffset + kChunkRecordSize,
                    std::uint64_t{1});
  refresh_archive_checksum(noncanonical);
  EXPECT_EQ(tess::inspect_world_archive(noncanonical).status,
            tess::WorldArchiveStatus::InvalidChunk);

  write_unsigned_le(noncanonical, kFirstChunkOffset, std::uint64_t{3});
  refresh_archive_checksum(noncanonical);
  EXPECT_EQ(tess::inspect_world_archive(noncanonical).status,
            tess::WorldArchiveStatus::InvalidChunk);

  SparseWorld too_small({SparseWorld::page_byte_size});
  too_small.ensure_resident(tess::ChunkKey{0});
  too_small.field<TerrainTag>({0, 0, 0}) = 888;
  EXPECT_EQ(tess::load_world_archive<Archive>(too_small, first_bytes).status,
            tess::WorldArchiveStatus::ResidencyCapacityExceeded);
  EXPECT_TRUE(too_small.is_resident(tess::ChunkKey{0}));
  EXPECT_EQ(too_small.field<TerrainTag>({0, 0, 0}), 888);

  SparseWorld restored(two_chunks);
  restored.ensure_resident(tess::ChunkKey{0});
  ASSERT_EQ(tess::load_world_archive<Archive>(restored, first_bytes, kLoadDirty)
                .status,
            tess::WorldArchiveStatus::Ok);
  EXPECT_FALSE(restored.is_resident(tess::ChunkKey{0}));
  EXPECT_TRUE(restored.is_resident(tess::ChunkKey{1}));
  EXPECT_TRUE(restored.is_resident(tess::ChunkKey{3}));
  expect_chunk(restored, tess::ChunkKey{1}, 10);
  expect_chunk(restored, tess::ChunkKey{3}, 30);
}

TEST(TessPersistence, SparseLoadRematerializesPagesWithNewGenerations) {
  const tess::ResidencyConfig two_chunks{SparseWorld::page_byte_size * 2};
  SparseWorld source(two_chunks);
  SparseWorld target(two_chunks);
  for (const auto key : {tess::ChunkKey{1}, tess::ChunkKey{3}}) {
    source.ensure_resident(key);
    target.ensure_resident(key);
    fill_chunk(source, key, static_cast<std::uint16_t>(key.value * 10));
    fill_chunk(target, key, static_cast<std::uint16_t>(key.value * 20));
    target.mark_topology_dirty(
        key, tess::DirtyMask{1U},
        {tess::coord<Shape>(tess::chunk_coord<Shape>(key), tess::LocalTileId{}),
         Shape::chunk});
  }
  const auto old_handle = target.ensure_resident(tess::ChunkKey{1});
  const auto old_generation = target.residency_generation(tess::ChunkKey{1});
  tess::LocalTopologyScratch topology_scratch;
  tess::SparseRegionGraph graph;
  tess::build_region_graph<SparseWorld, TerrainTag>(target, topology_scratch,
                                                    graph);
  ASSERT_TRUE(tess::is_region_graph_fresh(target, graph));

  std::vector<std::byte> bytes;
  ASSERT_GT(tess::save_world_archive<Archive>(source, bytes).bytes_written, 0U);
  ASSERT_EQ(tess::load_world_archive<Archive>(target, bytes, kLoadDirty).status,
            tess::WorldArchiveStatus::Ok);

  EXPECT_FALSE(target.valid(old_handle));
  EXPECT_GT(target.residency_generation(tess::ChunkKey{1}).value,
            old_generation.value);
  EXPECT_EQ(target.meta(tess::ChunkKey{1}).content_version,
            tess::ContentVersion{1U});
  EXPECT_EQ(target.meta(tess::ChunkKey{1}).topology_version,
            tess::TopologyVersion{1U});
  EXPECT_FALSE(tess::is_region_graph_fresh(target, graph));
}

}  // namespace
