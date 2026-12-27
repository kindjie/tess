#include "corridor_model.h"

#include <tess/tess.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace tess::examples::web_corridor {
namespace {
struct Floor {};
struct Cost {};
struct Occupied {};
struct Reserved {};
using Shape = tess::Shape<tess::Extent3{8, 2}, tess::Extent3{8, 2}>;
using Schema =
    tess::FieldSchema<tess::Field<Floor, bool>, tess::Field<Cost, std::uint8_t>,
                      tess::Field<Occupied, bool>, tess::Field<Reserved, bool>>;
using World = tess::AlwaysResidentWorld<Shape, Schema>;
using Walker =
    movement::MovementClass<movement::Field<Floor>, movement::FieldCost<Cost>>;
constexpr Coord3 kPocket{4, 0, 0};
constexpr Coord3 kGoals[] = {{7, 1, 0}, {0, 1, 0}};
constexpr SwapPolicy kPolicies[] = {
    SwapPolicy::Forbid, SwapPolicy::PermitOnDeadlock, SwapPolicy::Permit};

auto tile(Coord3 c) -> int {
  return c == kPocket ? pocket_tile : static_cast<int>(c.x);
}
}  // namespace

auto Frame::arrived() const -> bool {
  return agents[0].tile == agents[0].goal && agents[1].tile == agents[1].goal;
}
auto Frame::finished() const -> bool {
  return !valid || arrived() || tick == limit;
}

struct Corridor::Impl {
  World world;
  std::array<PathAgentState, 2> agents{};
  PathAgentTickState state;
  PathRequestRuntime runtime;
  PathScratch search;
  JointMoveScratch moves;
  PibtPriorities priorities;
  bool pibt;
  JointMoveOptions options;
  Frame current;

  Impl(bool use_pibt, bool pocket, Policy policy)
      : pibt(use_pibt),
        options{kPolicies[static_cast<std::size_t>(policy)], 4} {
    for (int y = 0; y < 2; ++y) {
      for (int x = 0; x < 8; ++x) {
        const Coord3 c{x, y, 0};
        world.field<Floor>(c) = y == 1 || (pocket && c == kPocket);
        world.field<Cost>(c) = 1;
        world.field<Occupied>(c) = false;
        world.field<Reserved>(c) = false;
      }
    }
    for (std::size_t i = 0; i < agents.size(); ++i) {
      agents[i].position = kGoals[1 - i];
      world.field<Occupied>(agents[i].position) = true;
      set_path_agent_goal(agents[i], kGoals[i]);
    }
    observe();
  }

  void observe() {
    // Check the actual occupancy field, including empty and impassable tiles.
    if (agents[0].position == agents[1].position) current.valid = false;
    for (int y = 0; y < 2; ++y) {
      for (int x = 0; x < 8; ++x) {
        const Coord3 c{x, y, 0};
        const bool occupied =
            agents[0].position == c || agents[1].position == c;
        if (world.field<Occupied>(c) != occupied) current.valid = false;
      }
    }
    for (std::size_t i = 0; i < agents.size(); ++i) {
      const auto& agent = agents[i];
      auto& shown = current.agents[i];
      shown.waited = current.tick > 0 && agent.has_goal &&
                     shown.tile == tile(agent.position);
      shown.tile = tile(agent.position);
      shown.goal = tile(kGoals[i]);
      shown.wanted = shown.tile;
      if (!world.field<Floor>(agent.position) ||
          agent.has_goal != (agent.position != kGoals[i]))
        current.valid = false;
      if (!agent.has_goal) continue;

      // Show the terrain-only preference even when PIBT just left the
      // retained route. There is only one simple path to each goal.
      const auto path = astar_path<World, Floor>(
          world, PathRequest{agent.position, kGoals[i]}, search);
      if (path.status != PathStatus::Found || path.path.size() < 2) {
        current.valid = false;
        continue;
      }
      shown.wanted = tile(path.path[1]);
    }
  }

  void step() {
    if (current.finished()) return;
    JointMoveStats stats;
    if (pibt) {
      // Manhattan distance is exact on this map. When retreating and
      // stepping aside cost the same, prefer the pocket.
      const auto rank = [](std::size_t i, Coord3 c) -> std::uint32_t {
        const auto goal = kGoals[i];
        const auto distance = std::abs(c.x - goal.x) + std::abs(c.y - goal.y);
        return static_cast<std::uint32_t>(2 * distance +
                                          (c == kPocket ? 0 : 1));
      };
      (void)tick_weighted_path_agents_with_pibt<World, Walker, 1, Occupied,
                                                Reserved>(
          state, world, agents, runtime, priorities, moves, rank, {}, options,
          nullptr, &stats);
    } else {
      (void)tick_weighted_path_agents_with_joint_movement<World, Walker, 1,
                                                          Occupied, Reserved>(
          state, world, agents, runtime, moves, {}, options, nullptr, &stats);
    }
    ++current.tick;
    current.exchanged = stats.swaps != 0;
    current.denied = stats.swaps_denied != 0;
    observe();
  }
};

Corridor::Corridor(bool pibt, bool pocket, Policy policy)
    : impl_(std::make_unique<Impl>(pibt, pocket, policy)) {}
Corridor::~Corridor() = default;
auto Corridor::frame() const -> const Frame& { return impl_->current; }
void Corridor::step() { impl_->step(); }
}  // namespace tess::examples::web_corridor
