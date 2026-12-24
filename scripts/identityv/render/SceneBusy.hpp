// The GPU's time for each frame, from the times of its command buffers once they are done. The finishing thread adds, the thread
// that encodes asks, and nobody waits for the GPU.
#pragma once
#include "SceneLoad.hpp"
#include "thread.hpp"
#include <atomic>
#include <mutex>

namespace dxmt {

class SceneBusy {
  dxmt::mutex guard;
  SceneLoad load;
  uint64_t frame = 0, end = 0, last = 0;
  double busy = 0;

public:
  std::atomic_bool on{false}; // While a feature asks.

  // One command buffer of a frame, in nanoseconds. What overlaps with the one before counts once.
  void add(uint64_t number, uint64_t from, uint64_t to) {
    if (to <= from) return;
    std::lock_guard<dxmt::mutex> lock(guard);
    if (number != frame) {
      if (number == frame+1 && last) load.frame(busy/1e6, (end-last)/1e6);
      last = end;
      frame = number;
      busy = 0;
    }
    from = std::max(from, end);
    if (to > from) busy += double(to-from), end = to;
  }
  struct Reading { double busy, interval; unsigned ease; };
  Reading read() {
    std::lock_guard<dxmt::mutex> lock(guard);
    return {load.busy(), load.interval(), load.ease()};
  }
};

} // namespace dxmt
