#include <cstddef>

#include "corridor_model.h"

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define TESS_CORRIDOR_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define TESS_CORRIDOR_EXPORT
#endif

namespace demo = tess::examples::web_corridor;
namespace {
std::unique_ptr<demo::Corridor> model;

auto agent(int index) -> demo::Agent {
  if (!model || index < 0 || index > 1) return {};
  return model->frame().agents[static_cast<std::size_t>(index)];
}
}  // namespace
extern "C" {
TESS_CORRIDOR_EXPORT void tess_corridor_reset(int pibt, int pocket,
                                              int policy) {
  if (policy < 0 || policy > 2) return;
  model = std::make_unique<demo::Corridor>(pibt != 0, pocket != 0,
                                           static_cast<demo::Policy>(policy));
}
TESS_CORRIDOR_EXPORT void tess_corridor_step() {
  if (model) model->step();
}
TESS_CORRIDOR_EXPORT int tess_corridor_tile(int index) {
  return agent(index).tile;
}
TESS_CORRIDOR_EXPORT int tess_corridor_goal(int index) {
  return agent(index).goal;
}
TESS_CORRIDOR_EXPORT int tess_corridor_wanted(int index) {
  return agent(index).wanted;
}
TESS_CORRIDOR_EXPORT int tess_corridor_waited(int index) {
  return agent(index).waited;
}
TESS_CORRIDOR_EXPORT int tess_corridor_tick() {
  return model ? model->frame().tick : 0;
}
TESS_CORRIDOR_EXPORT int tess_corridor_valid() {
  return model ? model->frame().valid : 0;
}
TESS_CORRIDOR_EXPORT int tess_corridor_exchanged() {
  return model ? model->frame().exchanged : 0;
}
TESS_CORRIDOR_EXPORT int tess_corridor_denied() {
  return model ? model->frame().denied : 0;
}
TESS_CORRIDOR_EXPORT int tess_corridor_arrived() {
  return model ? model->frame().arrived() : 0;
}
TESS_CORRIDOR_EXPORT int tess_corridor_finished() {
  return model ? model->frame().finished() : 0;
}
}  // extern "C"
