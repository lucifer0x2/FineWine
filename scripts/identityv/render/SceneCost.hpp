// What the scene layer costs the CPU, for its log line only (DXMT_IDV_SCENE_LOG). Without it nothing is measured.
#pragma once
#include "util_env.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <format>
#include <string>

namespace dxmt {

class SceneCost {
  static inline std::array<std::atomic<uint64_t>, 3> spent{};
  static uint64_t ticks() {
#if defined(__aarch64__) || defined(__arm64ec__)
    uint64_t t;
    asm volatile("mrs %0, cntvct_el0" : "=r"(t));
    return t;
#else
    return 0;
#endif
  }
  static double rate() {
#if defined(__aarch64__) || defined(__arm64ec__)
    uint64_t hertz;
    asm("mrs %0, cntfrq_el0" : "=r"(hertz));
    return double(hertz);
#else
    return 1;
#endif
  }

public:
  enum Part { Game, Encode, Camera }; // The game's thread, the thread that encodes, and the search for the camera.
  static const std::string &log() {
    static const auto how = env::getEnvVar("DXMT_IDV_SCENE_LOG");
    return how;
  }

  class Timer { // Adds the time in its scope.
    const Part part;
    const uint64_t begin;

  public:
    explicit Timer(Part part) : part(part), begin(log().empty() ? 0 : ticks()) {}
    ~Timer() { if (begin) spent[part].fetch_add(ticks()-begin, std::memory_order_relaxed); }
  };

  // Microseconds a frame since the last call.
  static std::string describe(unsigned frames) {
    const auto take = [&](Part p) { return double(spent[p].exchange(0))*1e6/rate()/(frames ? frames : 1); };
    const double game = take(Game), encode = take(Encode), camera = take(Camera);
    return std::format("us game={:.1f} encode={:.1f} camera={:.1f}", game, encode, camera);
  }
};

} // namespace dxmt
