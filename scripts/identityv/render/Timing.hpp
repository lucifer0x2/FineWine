#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <format>

namespace dxmt {

// Diagnostic build only. Keep each presenting thread separate. Discard partial
// windows on mode changes, occlusion, test calls and swap chain switches.
struct PresentationTiming {
  using Clock = std::chrono::steady_clock;
  using Time = Clock::time_point;
  struct Mode {
    const void *chain;
    unsigned sync, width, height;
    double hz, minimum;
    bool operator==(const Mode &) const = default;
  };

  Mode mode{};
  Time last{};
  std::array<double, 120> intervals{};
  unsigned count = 0;
  double elapsed = 0, inside = 0, boundary = 0;

  static double ms(Time from, Time to) {
    return std::chrono::duration<double, std::milli>(to - from).count();
  }

  void reset() {
    last = {};
    count = 0;
    elapsed = inside = boundary = 0;
  }

  void record(Mode current, Time entry, Time beforeBoundary) {
    const auto end = Clock::now();
    if (current != mode || last == Time{}) {
      reset();
      mode = current;
      last = end;
      return;
    }
    const auto interval = ms(last, end);
    last = end;
    intervals[count++] = interval;
    elapsed += interval;
    inside += ms(entry, end);
    boundary += ms(beforeBoundary, end);
    if (count != intervals.size()) return;

    std::sort(intervals.begin(), intervals.end());
    Logger::info(std::format(
        "IDV Timing {}x{} sync={} hz={:.2f} min_ms={:.3f} n={} calls_s={:.2f} "
        "median_ms={:.3f} p99_ms={:.3f} outside_ms={:.3f} present_ms={:.3f} boundary_ms={:.3f}",
        mode.width, mode.height, mode.sync, mode.hz < 10000 ? mode.hz : 0.,
        mode.minimum * 1000., count, count * 1000. / elapsed,
        (intervals[59] + intervals[60]) / 2., intervals[118],
        (elapsed - inside) / count, inside / count, boundary / count));
    count = 0;
    elapsed = inside = boundary = 0;
  }
};

} // namespace dxmt
