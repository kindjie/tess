#include <tess/persistence/archive.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "world_archive_fuzz_input.h"

namespace {

using tess_fuzz::Archive;
using tess_fuzz::kMaxInputBytes;
using tess_fuzz::World;

template <typename UInt>
void write_unsigned_le(std::vector<std::byte>& bytes, std::size_t offset,
                       UInt value) {
  for (std::size_t i = 0; i < sizeof(UInt); ++i) {
    bytes[offset + i] =
        static_cast<std::byte>((value >> (i * 8U)) & UInt{0xff});
  }
}

[[nodiscard]] auto normalize_archive_envelope(std::vector<std::byte>& bytes)
    -> bool {
  if (bytes.size() < tess::detail::world_archive_header_size) {
    return false;
  }
  for (std::size_t i = 0; i < tess::detail::world_archive_magic.size(); ++i) {
    bytes[i] = tess::detail::world_archive_magic[i];
  }
  write_unsigned_le(bytes, tess::detail::world_archive_magic.size(),
                    tess::detail::world_archive_format_version);
  write_unsigned_le(
      bytes, tess::detail::world_archive_magic.size() + sizeof(std::uint32_t),
      static_cast<std::uint64_t>(bytes.size() -
                                 tess::detail::world_archive_header_size));
  const auto checksum = tess::detail::archive_crc32(bytes);
  write_unsigned_le(bytes, tess::detail::world_archive_checksum_offset,
                    checksum);
  return true;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size > kMaxInputBytes) {
    return 0;
  }
  std::vector<std::byte> decoded;
  const auto bytes = tess_fuzz::input_bytes(data, size, decoded);
  if (bytes.size() > kMaxInputBytes) {
    return 0;
  }
  static_cast<void>(tess::inspect_world_archive(bytes));
  World world;
  static_cast<void>(tess::load_world_archive<Archive>(world, bytes));

  // The raw path retains checksum and envelope rejection coverage. The
  // normalized path repairs only that outer barrier, allowing mutations in
  // descriptors, chunks, and scalars to reach the deep parser and typed load.
  auto normalized = std::vector<std::byte>{bytes.begin(), bytes.end()};
  if (normalize_archive_envelope(normalized)) {
    static_cast<void>(tess::inspect_world_archive(normalized));
    World normalized_world;
    static_cast<void>(
        tess::load_world_archive<Archive>(normalized_world, normalized));
  }
  return 0;
}
