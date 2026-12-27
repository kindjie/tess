#pragma once

#include <array>
#include <cstdint>
#include <memory>

namespace tess::examples::web_corridor {

inline constexpr int limit = 20;
inline constexpr int pocket_tile = 8;
enum class Policy : std::uint8_t { Forbid, PermitOnDeadlock, Permit };

struct Agent {
  int tile = 0;
  int goal = 0;
  int wanted = 0;
  bool waited = false;

  bool operator==(const Agent&) const = default;
};

struct Frame {
  std::array<Agent, 2> agents{};
  int tick = 0;
  bool exchanged = false;
  bool denied = false;
  bool valid = true;

  [[nodiscard]] auto arrived() const -> bool;
  [[nodiscard]] auto finished() const -> bool;
  bool operator==(const Frame&) const = default;
};

class Corridor {
 public:
  Corridor(bool pibt, bool pocket, Policy policy);
  ~Corridor();
  [[nodiscard]] auto frame() const -> const Frame&;
  void step();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace tess::examples::web_corridor
