#include <cstddef>
#include <cstdio>
#include <string_view>

#include "corridor_model.h"

namespace demo = tess::examples::web_corridor;
namespace {
using demo::Policy;

// One pair of tiles per tick from the first conflict (tick 4).
// 8 is the pocket. A blocked pair repeats the last pair through tick 20.
struct Case {
  std::string_view trace;
  int exchange_tick;
  bool pibt;
  bool pocket;
  Policy policy;
  bool blocked = false;
};

constexpr auto kImmediate = "43 52 61 70";
constexpr auto kDelayed = "34 34 34 34 43 52 61 70";
constexpr auto kYield = "48 54 63 72 71 70";
constexpr Case kCases[] = {
    {"34", 0, false, false, Policy::Forbid, true},
    {kDelayed, 8, false, false, Policy::PermitOnDeadlock},
    {kImmediate, 4, false, false, Policy::Permit},
    {"34", 0, false, true, Policy::Forbid, true},
    {kDelayed, 8, false, true, Policy::PermitOnDeadlock},
    {kImmediate, 4, false, true, Policy::Permit},
    {"45 56 67", 0, true, false, Policy::Forbid, true},
    {"45 56 67 67 67 67 67 76 75 74 73 72 71 70", 11, true, false,
     Policy::PermitOnDeadlock},
    {kImmediate, 4, true, false, Policy::Permit},
    {kYield, 0, true, true, Policy::Forbid},
    {kYield, 0, true, true, Policy::PermitOnDeadlock},
    {kImmediate, 4, true, true, Policy::Permit},
};

auto check(Case test) -> bool {
  demo::Corridor first(test.pibt, test.pocket, test.policy);
  demo::Corridor replay(test.pibt, test.pocket, test.policy);
  const auto& frame = first.frame();
  auto trace = test.trace;
  auto approach = std::string_view{"07 16 25 34"};
  constexpr const char* policies[] = {"Forbid", "PermitOnDeadlock", "Permit"};
  std::printf("%s pocket=%s %s ", test.pibt ? "PIBT" : "Joint",
              test.pocket ? "yes" : "no",
              policies[static_cast<std::size_t>(test.policy)]);
  auto previous = frame;
  for (int tick = 0; tick <= demo::limit; ++tick) {
    const auto& [a, b] = frame.agents;
    auto& expected = tick < 4 ? approach : trace;
    if (!frame.valid || frame != replay.frame() || frame.tick != tick ||
        expected.size() < 2 || a.tile != expected[0] - '0' ||
        b.tile != expected[1] - '0' || a.goal != 7 || b.goal != 0 ||
        frame.exchanged != (tick != 0 && tick == test.exchange_tick))
      return false;
    // The only exit from the pocket is tile 4. Elsewhere each
    // terrain-only path takes a single step towards its endpoint.
    const auto next_a = a.tile == 7 ? 7 : a.tile + 1;
    const auto next_b = b.tile == demo::pocket_tile ? 4
                        : b.tile == 0               ? 0
                                                    : b.tile - 1;
    const bool waiting = tick > 0 && a.tile == previous.agents[0].tile &&
                         b.tile == previous.agents[1].tile;
    if (a.wanted != next_a || b.wanted != next_b || a.waited != waiting ||
        b.waited != waiting)
      return false;
    if (waiting) {
      if (!frame.denied || a.wanted != b.tile || b.wanted != a.tile)
        return false;
    }
    if (frame.finished()) {
      std::printf("%s at tick %d\n", frame.arrived() ? "arrived" : "waiting",
                  tick);
      return test.blocked ? tick == 20 && a.waited && b.waited
                          : frame.arrived() && trace.size() == 2;
    }
    if (expected.size() > 2) {
      expected.remove_prefix(3);
    } else if (tick >= 4 && !test.blocked) {
      return false;
    }
    previous = frame;
    first.step();
    replay.step();
  }
  return false;
}
}  // namespace

int main() {
  for (const auto& test : kCases) {
    if (!check(test)) {
      std::puts("corridor model: failed");
      return 1;
    }
  }
  std::puts("corridor model: ok");
}
