// What the features for the scene can do on one device, and the GPU's work for it. The queue of the device owns it, and three
// threads look at it: the game's, the one that encodes and the one that waits for the GPU.
#pragma once
#include "SceneBusy.hpp"
#include <atomic>
#include <cstdint>

namespace dxmt {

struct SceneAbility {
  std::atomic<unsigned> able{0};     // What has been offered, bits of SceneSwitches::Feature.
  std::atomic<unsigned> broken{0};   // What the scene layer has found impossible.
  std::atomic<unsigned> on{0};       // What is switched on and there, the same bits, as of the last frame the game has shown.
  std::atomic<uint64_t> failed{0};   // The last command buffer that ended with an error.
  SceneBusy busy;

  unsigned now() const { return able.load(std::memory_order_relaxed) & ~broken.load(std::memory_order_relaxed); }
};

} // namespace dxmt
