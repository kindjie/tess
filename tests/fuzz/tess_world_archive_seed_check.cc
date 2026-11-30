// Requires at least one checked-in archive fuzz seed to inspect and load
// successfully through the fuzzer's own schema and decoder. A corpus whose
// only structured seed no longer matches the current archive format still
// lets mutations run, but a campaign started from it never begins at a
// successful typed load, so a green result would prove less than it reads.
//
// Usage: tess_world_archive_seed_check <corpus-directory>

#include <tess/persistence/archive.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

#include "world_archive_fuzz_input.h"

namespace {

[[nodiscard]] auto read_file(const std::filesystem::path& path,
                             std::vector<std::uint8_t>& contents) -> bool {
  std::ifstream input{path, std::ios::binary};
  if (!input) {
    return false;
  }
  contents.assign(std::istreambuf_iterator<char>{input},
                  std::istreambuf_iterator<char>{});
  return !input.bad();
}

}  // namespace

auto main(int argc, char** argv) -> int {
  if (argc != 2) {
    std::fprintf(stderr, "usage: %s <corpus-directory>\n", argv[0]);
    return 2;
  }
  const std::filesystem::path corpus{argv[1]};
  std::error_code error;
  if (!std::filesystem::is_directory(corpus, error)) {
    std::fprintf(stderr, "error: %s is not a directory\n", argv[1]);
    return 2;
  }

  std::vector<std::filesystem::path> seeds;
  for (const auto& entry : std::filesystem::directory_iterator{corpus, error}) {
    if (entry.is_regular_file()) {
      seeds.push_back(entry.path());
    }
  }
  if (error) {
    std::fprintf(stderr, "error: cannot list %s\n", argv[1]);
    return 2;
  }
  std::sort(seeds.begin(), seeds.end());

  std::size_t loaded = 0;
  std::vector<std::uint8_t> contents;
  std::vector<std::byte> decoded;
  for (const auto& seed : seeds) {
    const auto name = seed.filename().string();
    if (!read_file(seed, contents)) {
      std::fprintf(stderr, "error: cannot read seed %s\n", name.c_str());
      return 2;
    }
    if (contents.size() > tess_fuzz::kMaxInputBytes) {
      std::printf("%s: skipped, larger than the fuzzer's input cap\n",
                  name.c_str());
      continue;
    }
    const auto bytes =
        tess_fuzz::input_bytes(contents.data(), contents.size(), decoded);
    const auto inspected = tess::inspect_world_archive(bytes);
    tess_fuzz::World world;
    const auto load =
        tess::load_world_archive<tess_fuzz::Archive>(world, bytes);
    const auto ok = inspected.status == tess::WorldArchiveStatus::Ok &&
                    load.status == tess::WorldArchiveStatus::Ok;
    std::printf("%s: inspect=%u load=%u%s\n", name.c_str(),
                static_cast<unsigned>(inspected.status),
                static_cast<unsigned>(load.status), ok ? " (loads)" : "");
    loaded += ok ? 1U : 0U;
  }

  if (loaded == 0) {
    std::fprintf(stderr,
                 "error: none of the %zu seeds in %s loads successfully; "
                 "add a seed in the current archive format\n",
                 seeds.size(), argv[1]);
    return 1;
  }
  std::printf("%zu of %zu seeds load successfully\n", loaded, seeds.size());
  return 0;
}
