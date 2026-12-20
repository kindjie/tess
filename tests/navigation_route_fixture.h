#pragma once

#include <tess/navigation/grid.h>
#include <tess/navigation/query.h>
#include <tess/path/path.h>
#include <tess/storage/world.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace tess_test {

// The five alternating gaps force a frontier search even with the stable
// grid solver's direct and plane-gap shortcuts. Keep setup outside both rows.
struct NavigationRouteFixture {
  struct Walk {};
  using Shape =
      tess::Shape<tess::Extent3{256, 96, 1}, tess::Extent3{16, 16, 1}>;
  using World = tess::AlwaysResidentWorld<
      Shape, tess::FieldSchema<tess::Field<Walk, std::uint8_t>>>;
  using Grid =
      tess::NavigationGrid<World, tess::movement::UnitCostFieldMovement<Walk>>;

  explicit NavigationRouteFixture(bool barriers) {
    auto input = std::make_shared<World>();
    input->fill_field<Walk>(0);
    for (int y = 1; y <= 95; ++y) {
      for (int x = 1; x <= 255; ++x) {
        bool open = true;
        if (barriers) {
          for (int wall = 40; wall <= 200; wall += 40)
            if (x > wall - 3 && x < wall + 3)
              open = wall % 80 != 0 ? y >= 62 : y <= 34;
        }
        input->field<Walk>({x, y, 0}) = static_cast<std::uint8_t>(open);
      }
    }
    world = input;
    grid = std::make_shared<Grid>(world, 1);
    snapshot = std::make_shared<tess::NavigationSnapshot>(
        std::vector<std::shared_ptr<const tess::NavigationDomain>>{grid});
    start = grid->coordinate_location(request.start);
    goal = grid->coordinate_location(request.goal);
    scratch.reserve_nodes(256 * 96);
  }
  auto route() const { return tess::navigation_route(snapshot, start, goal); }
  auto astar() {
    return tess::astar_path<World, Walk>(*world, request, scratch);
  }

  tess::PathRequest request{{15, 48, 0}, {241, 48, 0}};
  std::shared_ptr<const World> world;
  std::shared_ptr<const Grid> grid;
  std::shared_ptr<const tess::NavigationSnapshot> snapshot;
  tess::NavigationLocation start, goal;
  tess::PathScratch scratch;
};
}  // namespace tess_test
