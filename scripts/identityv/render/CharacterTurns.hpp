// Who is looked at in which frame, when there are too many for one. Everybody has a turn, wherever in the frame the draw stands.
// No Windows, no Metal.
#pragma once
#include <algorithm>
#include <cstdint>
#include <utility>

namespace dxmt::character {

// By shape, so that all draws of one thing are looked at in the same frame. As many groups as the budget asks for take turns, and
// their number changes only when all of them have had theirs.
class Turns {
  const uint32_t budget, least;
  uint32_t groups = std::max(least, 16u), turn = 0, count = 0, most = 0;

public:
  // `budget`: draws in a frame. `least`: the smallest number of groups.
  Turns(uint32_t budget, uint32_t least = 1) : budget(budget), least(least) {}
  bool mine(uint64_t shape) { return ++count, shape % groups == turn; }
  void next() {
    most = std::max(most, std::exchange(count, 0));
    if (++turn < groups) return;
    turn = 0, groups = std::max(least, (std::exchange(most, 0)+budget-1)/budget);
  }
};

// By place in the frame: a window that moves on until it has passed over all of them.
class Window {
  const uint32_t size;
  uint32_t start = 0, count = 0;

public:
  explicit Window(uint32_t size) : size(size) {}
  bool open() { return count++ - start < size; }
  void next() {
    start = start+size < count ? start+size : 0;
    count = 0;
  }
};

} // namespace dxmt::character
