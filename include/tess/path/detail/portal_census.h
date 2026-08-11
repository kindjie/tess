#ifndef TESS_PATH_DETAIL_PORTAL_CENSUS_H
#define TESS_PATH_DETAIL_PORTAL_CENSUS_H

// MEASUREMENT SCAFFOLD — never merged. Compiled only under
// -DTESS_PORTAL_CENSUS, on the throwaway probe/portal-census branch.
//
// Answers, without timing anything, whether best_chunk_portal calls
// repeat often enough for any cache to pay: it logs every call's exact
// semantic key plus the scan tiles that call cost, stamped with the
// route and tick it belongs to. Everything else is decided offline.

#ifdef TESS_PORTAL_CENSUS

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace tess::detail::census {

struct Record {
  std::uint64_t tick;
  std::uint64_t route;
  std::int64_t fx, fy, fz;  // from chunk
  std::int64_t tx, ty, tz;  // to chunk
  std::int64_t cx, cy, cz;  // current tile
  std::int64_t gx, gy, gz;  // goal tile
  std::uint64_t scan_tiles;
  std::uint32_t found;
};

// A hard cap keeps a runaway cell from exhausting memory; the dump
// reports whether it was hit, because a truncated census that looks
// complete would be worse than none.
inline constexpr std::size_t kMaxRecords = 4'000'000;

inline auto records() -> std::vector<Record>& {
  static std::vector<Record> value;
  return value;
}

inline auto tick_counter() -> std::uint64_t& {
  static std::uint64_t value = 0;
  return value;
}

inline auto route_counter() -> std::uint64_t& {
  static std::uint64_t value = 0;
  return value;
}

inline auto truncated() -> bool& {
  static bool value = false;
  return value;
}

inline void dump_to_env_path();

inline auto enabled() -> bool {
  // Driven by TESS_CENSUS_OUT so an instrumented binary behaves exactly
  // like an uninstrumented one unless a census is explicitly requested,
  // and so the dump path comes from the same switch that turns it on.
  static const bool value = [] {
    const auto* path = std::getenv("TESS_CENSUS_OUT");
    if (path == nullptr) {
      return false;
    }
    // Construct the record store BEFORE registering the handler. Exit
    // runs atexit handlers and static destructors in reverse order of
    // registration, so a store constructed afterwards would be destroyed
    // before the dump could read it — which silently reports an empty
    // census rather than failing, and would have read as "no duplicates".
    (void)records();
    std::atexit(&dump_to_env_path);
    return true;
  }();
  return value;
}

inline void record(std::int64_t fx, std::int64_t fy, std::int64_t fz,
                   std::int64_t tx, std::int64_t ty, std::int64_t tz,
                   std::int64_t cx, std::int64_t cy, std::int64_t cz,
                   std::int64_t gx, std::int64_t gy, std::int64_t gz,
                   std::uint64_t scan_tiles, bool found) {
  if (!enabled()) {
    return;
  }
  if (records().size() >= kMaxRecords) {
    truncated() = true;
    return;
  }
  records().push_back(Record{tick_counter(), route_counter(), fx, fy, fz, tx,
                             ty, tz, cx, cy, cz, gx, gy, gz, scan_tiles,
                             found ? 1u : 0u});
}

inline void dump(const char* path) {
  auto* out = std::fopen(path, "w");
  if (out == nullptr) {
    return;
  }
  std::fprintf(out, "# truncated=%d records=%zu ticks=%llu routes=%llu\n",
               truncated() ? 1 : 0, records().size(),
               static_cast<unsigned long long>(tick_counter()),
               static_cast<unsigned long long>(route_counter()));
  std::fprintf(out,
               "tick\troute\tfx\tfy\tfz\ttx\tty\ttz\tcx\tcy\tcz\tgx\tgy\tgz\tsc"
               "an\tfound\n");
  for (const auto& r : records()) {
    std::fprintf(out,
                 "%llu\t%llu\t%lld\t%lld\t%lld\t%lld\t%lld\t%lld\t%lld\t%lld"
                 "\t%lld\t%lld\t%lld\t%lld\t%llu\t%u\n",
                 static_cast<unsigned long long>(r.tick),
                 static_cast<unsigned long long>(r.route),
                 static_cast<long long>(r.fx), static_cast<long long>(r.fy),
                 static_cast<long long>(r.fz), static_cast<long long>(r.tx),
                 static_cast<long long>(r.ty), static_cast<long long>(r.tz),
                 static_cast<long long>(r.cx), static_cast<long long>(r.cy),
                 static_cast<long long>(r.cz), static_cast<long long>(r.gx),
                 static_cast<long long>(r.gy), static_cast<long long>(r.gz),
                 static_cast<unsigned long long>(r.scan_tiles), r.found);
  }
  std::fclose(out);
}

inline void dump_to_env_path() {
  const auto* path = std::getenv("TESS_CENSUS_OUT");
  if (path != nullptr) {
    dump(path);
  }
}

}  // namespace tess::detail::census

#define TESS_CENSUS_RECORD(fx, fy, fz, tx, ty, tz, cx, cy, cz, gx, gy, gz, \
                           scan, found)                                    \
  ::tess::detail::census::record((fx), (fy), (fz), (tx), (ty), (tz), (cx), \
                                 (cy), (cz), (gx), (gy), (gz), (scan),     \
                                 (found))
#define TESS_CENSUS_ROUTE() (++::tess::detail::census::route_counter())
#define TESS_CENSUS_TICK() (++::tess::detail::census::tick_counter())

#else

#define TESS_CENSUS_RECORD(fx, fy, fz, tx, ty, tz, cx, cy, cz, gx, gy, gz, \
                           scan, found)                                    \
  ((void)0)
#define TESS_CENSUS_ROUTE() ((void)0)
#define TESS_CENSUS_TICK() ((void)0)

#endif  // TESS_PORTAL_CENSUS

#endif  // TESS_PATH_DETAIL_PORTAL_CENSUS_H
