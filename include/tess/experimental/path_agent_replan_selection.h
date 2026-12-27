#pragma once

#include <tess/core/shape.h>
#include <tess/sim/path_agent.h>
#include <tess/sim/path_agent_tick.h>

#include <span>
#include <utility>

namespace tess::experimental {

/**
 * Requests replans for agents whose remaining retained route crosses a
 * tile the caller reports as newly more expensive.
 *
 * Use this selection when repricing preserves passability and positive
 * entry costs. Invalidate affected routes separately if traversal eligibility
 * changes. Nominate price increases only: replanning on decreases can make
 * routes oscillate, and agents find cheaper ground at their next replan.
 *
 * `cost_increased` is invoked as `bool(Coord3)`; it must be
 * deterministic and side-effect free, and must not mutate `agents`,
 * `routes`, or `queue`. It is consulted at most once per remaining
 * route step, in ascending agent index then ascending step order, and
 * consultation for an agent stops at its first crossing. Agents
 * without a goal or in `PathAgentPhase::Unreachable` are skipped (the
 * queue also refuses them); an agent whose route entry is missing,
 * empty, or fully consumed contributes nothing. Agents already in the queue
 * are skipped. The return value counts agents newly queued by this call.
 * Allocates only through the queue's own growth.
 *
 * The scan starts at the next step. Entry costs affect the remaining route
 * only for tiles the agent will enter, including a later visit to its
 * current tile.
 *
 * Experimental: the spelling may still change before any stable
 * promotion.
 */
template <typename CostIncreasedFn>
[[nodiscard]] auto request_replans_for_route_crossings(
    std::span<const PathAgentState> agents, const PathAgentRoutes& routes,
    CostIncreasedFn&& cost_increased, PathAgentReplanQueue& queue)
    -> std::size_t {
  std::size_t newly_queued = 0;
  for (std::size_t i = 0; i < agents.size(); ++i) {
    const auto& agent = agents[i];
    if (!agent.has_goal || agent.phase == PathAgentPhase::Unreachable ||
        i >= routes.routes.size()) {
      continue;
    }
    // An agent already waiting in the queue cannot be queued again --
    // `request` refuses it -- so scanning its route can only reach a
    // conclusion that is then discarded. Under a bounded planning
    // budget the backlog persists across repricings, so this is the
    // difference between rescanning the whole backlog every time and
    // scanning only what is new.
    if (queue.contains(i)) {
      continue;
    }
    const auto& route = routes.routes[i];
    if (!detail::has_next_step(agent.path_index, route.size())) {
      continue;
    }
    for (auto step = agent.path_index + 1; step < route.size(); ++step) {
      if (cost_increased(route[step])) {
        if (queue.request(i, agent)) {
          ++newly_queued;
        }
        break;
      }
    }
  }
  return newly_queued;
}

}  // namespace tess::experimental
