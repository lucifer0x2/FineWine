// Counts on how many frames the external packages found their depth, for one line in the log at most every ten
// seconds. Without a package nothing is counted. Takes the time in seconds, so it can be tested without a clock.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <iterator>
#include <string>

namespace dxmt {

// Why a frame had no matching depth. The first draw into the back buffer decides, since the packages belong there.
enum class Miss : unsigned {
  None, NoDraw, FirstFrame, CommandLists, TooManyPasses, Target, Scissor, NotFirst, DrawnBefore, TwoDepths, DepthKind, NoDepth, Order, View, Format, Count
};

struct MatchLog {
  static inline std::atomic_bool active{false}; // Set once a package is ready.
  static constexpr double window = 10;

  unsigned frames = 0, matched = 0, run = 0, longest = 0;
  Miss first = Miss::None;
  double begin = -1;
  bool known = false, clean = false; // What the last line or window said.

  static const char *text(Miss m) {
    static const char *const names[] = {"none", "nothing drawn into the back buffer with inputs", "back buffer not known yet", "deferred command lists",
        "too many passes", "back buffer with samples or layers", "scissor smaller than the picture", "not a single full draw", "back buffer drawn before",
        "two depth buffers", "depth of another kind or size", "no pass with that depth", "depth not cleared first or written later", "another view of the depth", "back buffer format"};
    static_assert(std::size(names) == size_t(Miss::Count));
    return names[size_t(m)];
  }

  // One presented frame. Returns a line, or nothing.
  std::string frame(double now, bool match, Miss why) {
    if (begin < 0) begin = now;
    ++frames;
    if (match) {
      ++matched;
      run = 0;
    } else {
      longest = std::max(longest, ++run);
      if (first == Miss::None) first = why == Miss::None ? Miss::NoDraw : why;
    }
    if (now - begin < window) return {};
    const bool all = matched == frames;
    std::string line;
    if (!all || !known || !clean) { // A clean window is worth a line only after another kind.
      char out[256];
      std::snprintf(out, sizeof(out), "IDV match: %u frames in %.1f s, %u with depth, longest gap %u", frames, now - begin, matched, longest);
      line = out;
      if (!all) line += std::string(", first reason: ") + text(first);
    }
    known = true;
    clean = all;
    frames = matched = longest = 0; // A gap goes on counting into the next window.
    first = Miss::None;
    begin = now;
    return line;
  }
};

} // namespace dxmt
