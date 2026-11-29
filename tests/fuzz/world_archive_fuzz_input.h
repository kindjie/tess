#pragma once

// Shared by the archive fuzzer and its seed check: the fixed one-tile schema
// every corpus input is loaded into, and the optional textual seed encoding.
// The seed check must load seeds exactly as the fuzzer would, so both
// programs take the schema and the decoder from here.

#include <tess/persistence/archive.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace tess_fuzz {

struct TerrainTag {};

using Shape = tess::Shape<tess::Extent3{1, 1, 1}, tess::Extent3{1, 1, 1}>;
using Fields = tess::FieldSchema<tess::Field<TerrainTag, std::uint8_t>>;
using World = tess::AlwaysResidentWorld<Shape, Fields>;
using Archive = tess::PersistenceSchema<
    0x0102030405060708ULL, 9,
    tess::PersistedField<TerrainTag, 0x1112131415161718ULL, 3>>;

inline constexpr std::size_t kMaxInputBytes = 1U << 20U;

[[nodiscard]] inline auto hex_nibble(std::uint8_t value) noexcept -> int {
  if (value >= '0' && value <= '9') {
    return value - '0';
  }
  if (value >= 'a' && value <= 'f') {
    return value - 'a' + 10;
  }
  if (value >= 'A' && value <= 'F') {
    return value - 'A' + 10;
  }
  return -1;
}

/// Length of the `HEX` marker line at the start of `data`, ending in either
/// `\n` or `\r\n` (a checkout may convert text seeds), or 0 if absent.
[[nodiscard]] inline auto hex_marker_size(const std::uint8_t* data,
                                          std::size_t size) noexcept
    -> std::size_t {
  if (size < 4 || data[0] != 'H' || data[1] != 'E' || data[2] != 'X') {
    return 0;
  }
  if (data[3] == '\n') {
    return 4;
  }
  return size >= 5 && data[3] == '\r' && data[4] == '\n' ? 5 : 0;
}

/// Returns the archive bytes an input denotes. An input starting with the
/// line `HEX` is a textual seed whose hex digits are decoded into `decoded`
/// (other characters, including line endings, are ignored); anything else
/// is used verbatim.
[[nodiscard]] inline auto input_bytes(const std::uint8_t* data,
                                      std::size_t size,
                                      std::vector<std::byte>& decoded)
    -> std::span<const std::byte> {
  const auto marker = hex_marker_size(data, size);
  if (marker == 0) {
    return {reinterpret_cast<const std::byte*>(data), size};
  }
  decoded.clear();
  decoded.reserve((size - marker) / 2);
  auto high = -1;
  for (std::size_t i = marker; i < size; ++i) {
    const auto nibble = hex_nibble(data[i]);
    if (nibble < 0) {
      continue;
    }
    if (high < 0) {
      high = nibble;
      continue;
    }
    decoded.push_back(static_cast<std::byte>((high << 4) | nibble));
    high = -1;
  }
  return decoded;
}

}  // namespace tess_fuzz
