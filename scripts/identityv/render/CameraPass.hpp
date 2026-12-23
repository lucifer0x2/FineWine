// The GPU side of the camera check. The game's thread fills a job and reads results of earlier ones, the encoding
// thread makes the buffers and encodes. Nobody waits: a result is read once its command buffer is known to be done.
#pragma once
#include "CameraCheck.hpp"
#include "Metal.hpp"
#include "log/log.hpp"
#include <atomic>
#include <memory>
#include <utility>

namespace dxmt::camera {

struct Probe {
  static constexpr unsigned slots = 8;
  static constexpr uint64_t bytes = uint64_t(cases)*gridPoints*sizeof(Point);
  WMT::Reference<WMT::ComputePipelineState> keep, check;
  WMT::Reference<WMT::Buffer> kept;
  std::array<WMT::Reference<WMT::Buffer>, slots> results;
  std::array<std::atomic<const Point *>, slots> memory{}; // Set once the buffer exists.
  bool tried = false;

  static WMT::Reference<WMT::Buffer> buffer(WMT::Device device, uint64_t length, const Point **out) {
    WMTBufferInfo info{};
    info.length = length;
    info.options = out ? WMTResourceStorageModeShared : WMTResourceStorageModePrivate;
    auto made = device.newBuffer(info);
    if (out) *out = made ? static_cast<const Point *>(info.memory.get_accessible_or_null()) : nullptr;
    return made;
  }

  bool ready(WMT::Device device, WMT::Library library) {
    if (std::exchange(tried, true)) return !!check;
    auto pool = WMT::MakeAutoreleasePool();
    WMT::Reference<WMT::Error> error;
    auto a = library.newFunction("idv_camera_keep"), b = library.newFunction("idv_camera_check");
    if (a) keep = device.newComputePipelineState(a, error);
    kept = buffer(device, gridPoints*sizeof(float), nullptr);
    if (keep && kept && b) check = device.newComputePipelineState(b, error);
    if (!check) Logger::warn("IDV camera check unavailable");
    return !!check;
  }
};

struct Job {
  std::shared_ptr<Probe> probe;
  struct { // As in Camera.metal, matrices by columns.
    float move[cases][16], lens[cases][4];
    uint32_t size[2], grid[2];
  } frame{};
  int slot = -1;     // Where the results of a check go. Without one there is no check.
  bool keep = false; // Keeps the depth, for a check of the next frame.

  // Case `at` moves points from the camera `from` to the camera `to`.
  void fill(unsigned at, const Matrix &to, const Matrix &from, const Lens &lens) {
    Matrix back;
    if (!invert(from, back)) return;
    const auto move = to*back;
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) frame.move[at][c*4+r] = float(move.m[r][c]);
    frame.lens[at][0] = float(lens.a);
    frame.lens[at][1] = float(lens.b);
    frame.lens[at][2] = 1;
  }
};

// Always encodes, since later passes wait for these fences. `wait` and `update` get the encoder.
template<class Wait, class Update>
void encode(WMT::Device device, WMT::Library library, WMT::CommandBuffer buffer, WMT::Texture depth, Job &job, Wait &&wait, Update &&update) {
  auto pass = buffer.computeCommandEncoder(false);
  wait([&](auto &&fence) { pass.waitForFence(fence); });
  auto &p = *job.probe;
  if (p.ready(device, library)) {
    wmtcmd_compute_settexture texture{};
    texture.type = WMTComputeCommandSetTexture;
    texture.texture = depth;
    wmtcmd_compute_setbytes bytes{};
    bytes.type = WMTComputeCommandSetBytes;
    bytes.bytes.set(&job.frame);
    bytes.length = sizeof(job.frame);
    auto bind = [&](WMT::Buffer b, uint8_t index) {
      wmtcmd_compute_setbuffer c{};
      c.type = WMTComputeCommandSetBuffer;
      c.buffer = b;
      c.index = index;
      pass.encodeCommands(reinterpret_cast<const wmtcmd_compute_nop *>(&c));
    };
    auto run = [&](WMT::ComputePipelineState state, uint32_t depths) {
      wmtcmd_compute_setpso pso{};
      pso.type = WMTComputeCommandSetPSO;
      pso.pso = state;
      pso.threadgroup_size = {8, 6, 1};
      wmtcmd_compute_dispatch go{};
      go.type = WMTComputeCommandDispatch;
      go.size = {gridW/8, gridH/6, depths};
      pso.next.set(&go); // The size of a group holds for one list of commands.
      pass.encodeCommands(reinterpret_cast<const wmtcmd_compute_nop *>(&pso));
    };
    pass.encodeCommands(reinterpret_cast<const wmtcmd_compute_nop *>(&texture));
    pass.encodeCommands(reinterpret_cast<const wmtcmd_compute_nop *>(&bytes));
    bind(p.kept, 1);
    if (job.slot >= 0) {
      auto &result = p.results[job.slot];
      const Point *memory = nullptr;
      if (!result && (result = Probe::buffer(device, Probe::bytes, &memory))) p.memory[job.slot] = memory;
      if (result) {
        bind(result, 2);
        run(p.check, cases);
      }
    }
    if (job.keep) run(p.keep, 1);
  }
  update([&](auto &&fence) { pass.updateFence(fence); });
  pass.endEncoding();
}

} // namespace dxmt::camera
