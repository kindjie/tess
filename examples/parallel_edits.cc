// Plan once per world. Only the phase executor changes between runs.
#include <tess/tess.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <thread>
#include <vector>

namespace {
struct Height {};
struct Visits {};
using Schema =
    tess::FieldSchema<tess::Field<Height, int>, tess::Field<Visits, int>>;
using Shape = tess::Shape<tess::Extent3{32, 4}, tess::Extent3{4, 4}>;
using World = tess::AlwaysResidentWorld<Shape, Schema>;
constexpr tess::DirtyMask kEdited{3};

// Each operation owns two chunks. The second wave overlaps the first,
// but no two operations in a wave share a chunk.
using Pair = std::array<tess::ChunkKey, 2>;
constexpr Pair kEdits[] = {{{{0}, {1}}}, {{{2}, {3}}}, {{{4}, {5}}},
                           {{{6}, {7}}}, {{{1}, {2}}}, {{{3}, {4}}},
                           {{{5}, {6}}}, {{{7}, {0}}}};

struct Result {
  World world;
  std::vector<tess::OpHandle> order;
};

struct Receipt {
  int chunks = 0;
  bool off_caller = false;
};

auto run(auto& executor, Result& result, bool expect_worker) -> bool {
  auto& world = result.world;
  tess::OperationBatch batch;
  // Same-field hazards would reject the batch. Separate fields let
  // planning succeed, but chunk ownership still requires two phases.
  for (const auto& pair : kEdits) {
    const auto mask = batch.size() < 4 ? 1u : 2u;
    (void)batch.update_field(
        tess::DomainDesc::explicit_chunks(pair),
        tess::FieldAccessDesc{0, mask, tess::DirtyMask{mask}},
        tess::WritePolicy::UniquePerChunk);
  }
  const auto report = tess::plan_operations(world, batch);
  if (!report.ok()) return false;
  const auto& plan = report.plan();
  const auto phases = tess::plan_parallel_execution_phases(plan);
  if (!phases.ok() || phases.phases().size() != 2) return false;

  tess::PlannedPhaseExecutionScratch scratch;
  tess::ResultChannel<Receipt> channel;
  const auto caller = std::this_thread::get_id();
  for (const auto phase : phases.phases()) {
    if (phase.operation_count() != 4) return false;
    const bool terrain = phase.first_operation() == 0;
    std::cout << (terrain ? "  height phase:" : "  visits phase:");
    std::array<bool, World::chunk_count> claimed{};
    for (const auto& op : plan.operations().subspan(phase.first_operation(),
                                                    phase.operation_count())) {
      std::cout << " op " << op.handle.value << " writes";
      for (const auto key : op.chunks()) {
        std::cout << ' ' << key.value;
        auto& taken = claimed[static_cast<std::size_t>(key.value)];
        if (taken) return false;
        taken = true;
      }
    }
    std::cout << '\n';

    // Each worker touches only its chunk views, private dirty records
    // and operation's result slot. Merge on the caller after the barrier.
    const auto executed = tess::execute_phase_partitioned_dirty_with_results<
        tess::WritePolicy::UniquePerChunk>(
        executor, world, plan, phase, scratch, channel,
        [caller, terrain](auto view, Receipt& receipt) noexcept {
          if (terrain) {
            auto height = view.template field_span<Height>();
            for (std::size_t i = 0; i < height.size(); ++i) {
              height[i] = static_cast<int>(view.key().value + i + 1);
            }
          } else {
            std::ranges::fill(view.template field_span<Visits>(), 1);
          }
          ++receipt.chunks;
          receipt.off_caller = std::this_thread::get_id() != caller;
        });
    if (executed.status != tess::PlannedExecutionStatus::Executed) return false;
    (void)tess::merge_planned_dirty(world, scratch);
  }

  bool valid = true;
  std::cout << "  drained:";
  const auto receive = [&](tess::OpHandle handle,
                           const tess::OpCompletion& done,
                           const Receipt* receipt) {
    std::cout << ' ' << handle.value;
    valid = valid && done.ok() && done.chunk_count == 2 && receipt &&
            receipt->chunks == 2 && receipt->off_caller == expect_worker &&
            handle.value == result.order.size();
    result.order.push_back(handle);
  };
  const auto count = channel.drain_results(receive);
  std::cout << '\n';
  return valid && count == batch.size() && channel.drain_results(receive) == 0;
}

auto matches(const Result& serial, const Result& parallel) -> bool {
  const auto& a = serial.world;
  const auto& b = parallel.world;
  for (std::uint64_t i = 0; i < World::chunk_count; ++i) {
    const tess::ChunkKey key{i};
    const auto& left = a.chunk(key);
    const auto& right = b.chunk(key);
    if (!std::ranges::equal(left.field_span<Height>(),
                            right.field_span<Height>()) ||
        !std::ranges::equal(left.field_span<Visits>(),
                            right.field_span<Visits>()) ||
        !std::ranges::all_of(left.field_span<Visits>(),
                             [](int n) { return n == 1; }) ||
        a.dirty_mask(key) != kEdited ||
        a.dirty_mask(key) != b.dirty_mask(key) ||
        a.dirty_bounds(key) != b.dirty_bounds(key) ||
        a.meta(key).content_version != b.meta(key).content_version)
      return false;
  }
  return serial.order == parallel.order;
}
}  // namespace

int main() {
  std::cout << "serial\n";
  tess::SerialPhaseExecutor executor;
  Result serial;
  if (!run(executor, serial, false)) return 1;
  for (const auto workers : {1U, 2U, 4U}) {
    std::cout << workers << " worker(s)\n";
    tess::WorkerPoolPhaseExecutor pool{workers};
    Result parallel;
    if (!run(pool, parallel, true) || !matches(serial, parallel)) {
      std::cerr << "parallel edit check failed\n";
      return 1;
    }
  }
  std::cout << "parallel edits: ok\n";
}
