// Runner for an optional external occlusion package: depth goes in, a factor for every pixel comes
// out, a second step applies it to the picture. package.py stages the files and a flat index, which
// PackageIndex.hpp reads. Anything unexpected leaves the package out and the caller keeps NNAO.
#pragma once
#include "Metal.hpp"
#include "PackageIndex.hpp"
#include "log/log.hpp"
#include "thread.hpp"
#include "util_string.hpp"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <new>
#include <utility>

namespace dxmt {

class OcclusionPackage {
  using Clock = std::chrono::steady_clock;
  enum : int { Unused, Loading, Ready, Refused };
  struct Command { // Large enough for every compute command.
    alignas(8) unsigned char bytes[48];
  };
  struct Frame {
    int32_t back[2], grid[2], corner[2];
    float cell, blend, fade[2];
  };
  static_assert(sizeof(Frame) == 40);

  std::atomic_int stage{Unused};
  dxmt::thread loader;
  PackageIndex index;
  WMT::Reference<WMT::Library> library;
  std::vector<WMT::Reference<WMT::ComputePipelineState>> pipelines; // One for each pass.
  std::array<WMT::Reference<WMT::RenderPipelineState>, 4> apply;
  std::vector<WMT::Reference<WMT::Buffer>> buffers; // The last one holds the weights.
  WMT::Reference<WMT::Texture> factor;
  std::vector<Command> commands;
  std::vector<wmtcmd_compute_settexture *> depths;
  Frame frame{};
  Clock::time_point last{};
  bool announced = false;

  template<class T> T &add(WMTComputeCommandType type) {
    static_assert(sizeof(T) <= sizeof(Command) && std::is_trivially_copyable_v<T>);
    assert(commands.size() < commands.capacity()); // Later commands point at earlier ones.
    auto command = new (commands.emplace_back().bytes) T{};
    command->type = type;
    if (commands.size() > 1)
      reinterpret_cast<wmtcmd_compute_nop *>(commands[commands.size()-2].bytes)->next.set(command);
    return *command;
  }

  static WMT::Reference<WMT::Buffer> buffer(WMT::Device device, uint64_t length, const void *data = nullptr) {
    WMTBufferInfo info{};
    info.length = length;
    info.options = data ? WMTResourceStorageModeShared : WMTResourceStorageModePrivate;
    auto out = device.newBuffer(info);
    if (out && data) out.updateContents(0, data, length);
    return out;
  }

  static int format(WMTPixelFormat f) {
    return f == WMTPixelFormatRGBA8Unorm ? 0 : f == WMTPixelFormatBGRA8Unorm ? 1 :
        f == WMTPixelFormatRGBA8Unorm_sRGB ? 2 : f == WMTPixelFormatBGRA8Unorm_sRGB ? 3 : -1;
  }

  bool give(const char *reason) {
    Logger::warn(str::format("IDV occlusion package given up, NNAO stays: ", reason));
    stage = Refused;
    return false;
  }

  // Runs once on its own thread. Returns the reason for a refusal.
  std::string load(WMT::Device device) {
    auto pool = WMT::MakeAutoreleasePool();
    std::vector<char> code, weights;
    if (auto reason = index.read(code, weights); !reason.empty()) return reason;
    WMT::Reference<WMT::Error> error;
    library = device.newLibrary(code.data(), code.size(), error);
    if (!library) return "the library cannot be loaded";
    for (auto &pass : index.passes) {
      WMT::Reference<WMT::ComputePipelineState> state;
      for (size_t i = 0; i < pipelines.size() && !state; ++i)
        if (!std::strcmp(index.passes[i].function, pass.function)) state = pipelines[i];
      if (!state) {
        auto function = library.newFunction(pass.function);
        if (function) state = device.newComputePipelineState(function, error);
      }
      if (!state) return "a kernel is missing";
      pipelines.push_back(std::move(state));
    }
    auto vertex = library.newFunction("apply_vertex"), fragment = library.newFunction("apply");
    if (!vertex || !fragment) return "the last step is missing";
    for (auto f : {WMTPixelFormatRGBA8Unorm, WMTPixelFormatBGRA8Unorm, WMTPixelFormatRGBA8Unorm_sRGB, WMTPixelFormatBGRA8Unorm_sRGB}) {
      WMTRenderPipelineInfo info;
      WMT::InitializeRenderPipelineInfo(info);
      info.vertex_function = vertex;
      info.fragment_function = fragment;
      info.colors[0].pixel_format = f;
      info.colors[0].write_mask = WMTColorWriteMaskRed | WMTColorWriteMaskGreen | WMTColorWriteMaskBlue;
      auto &state = apply[format(f)];
      state = device.newRenderPipelineState(info, error);
      if (!state) return "the last step cannot be built";
    }
    buffers.resize(index.buffers.size()+1);
    buffers.back() = buffer(device, weights.size(), weights.data());
    return buffers.back() ? "" : "out of memory";
  }

  // Buffers, the factor map and the list of commands belong to one back buffer size.
  bool resize(WMT::Device device, uint32_t w, uint32_t h) {
    if (factor && frame.back[0] == int32_t(w) && frame.back[1] == int32_t(h)) return true;
    factor = nullptr;
    auto grid = index.layout(w, h);
    if (!grid.columns) return false;
    frame = {{int32_t(w), int32_t(h)}, {int32_t(grid.columns), int32_t(grid.rows)}, {grid.left, grid.top}, grid.cell, 1, {index.header.fade[0], index.header.fade[1]}};
    last = {};
    for (size_t i = 0; i < index.buffers.size(); ++i) // New buffers are zero, which the package needs.
      if (!(buffers[i] = buffer(device, index.buffers[i].length(grid.columns, grid.rows)))) return give("no memory for its buffers");
    WMTTextureInfo info{};
    info.type = WMTTextureType2D;
    info.pixel_format = WMTPixelFormatR16Float;
    info.usage = WMTTextureUsage(WMTTextureUsageShaderRead | WMTTextureUsageShaderWrite);
    info.options = WMTResourceStorageModePrivate;
    info.width = w;
    info.height = h;
    info.depth = info.mipmap_level_count = info.sample_count = info.array_length = 1;
    auto map = device.newTexture(info);
    if (!map) return give("no memory for its factor map");

    size_t count = 1;
    for (auto &pass : index.passes) count += 3 + pass.buffers + pass.textures;
    commands.clear();
    commands.reserve(count);
    depths.clear();
    auto bytes = [&](const void *data, uint64_t length, uint8_t slot) {
      auto &c = add<wmtcmd_compute_setbytes>(WMTComputeCommandSetBytes);
      c.bytes.set(const_cast<void *>(data));
      c.length = length;
      c.index = slot;
    };
    // What is bound stays bound, so only changes are recorded.
    std::array<uint32_t, 31> bound, seen;
    bound.fill(~0u);
    seen.fill(~0u);
    bytes(&frame, sizeof(frame), 0);
    for (size_t i = 0; i < index.passes.size(); ++i) {
      auto &pass = index.passes[i];
      if (!i || pipelines[i] != pipelines[i-1] || !std::equal(pass.threads, pass.threads+3, index.passes[i-1].threads)) {
        auto &state = add<wmtcmd_compute_setpso>(WMTComputeCommandSetPSO);
        state.pso = pipelines[i];
        state.threadgroup_size = {pass.threads[0], pass.threads[1], pass.threads[2]};
      }
      if (pass.constants) {
        bytes(pass.constant, pass.constants*sizeof(int32_t), 1);
        bound[1] = ~0u;
      }
      for (uint32_t k = 0; k < pass.buffers; ++k) {
        if (std::exchange(bound[pass.buffer[k].slot], pass.buffer[k].id) == pass.buffer[k].id) continue;
        auto &c = add<wmtcmd_compute_setbuffer>(WMTComputeCommandSetBuffer);
        c.buffer = buffers[pass.buffer[k].id];
        c.index = uint8_t(pass.buffer[k].slot);
      }
      for (uint32_t k = 0; k < pass.textures; ++k) {
        if (std::exchange(seen[pass.texture[k].slot], pass.texture[k].id) == pass.texture[k].id) continue;
        auto &c = add<wmtcmd_compute_settexture>(WMTComputeCommandSetTexture);
        c.index = uint8_t(pass.texture[k].slot);
        if (pass.texture[k].id) c.texture = map;
        else depths.push_back(&c);
      }
      auto &c = add<wmtcmd_compute_dispatch>(WMTComputeCommandDispatch);
      auto size = pass.size == 0 ? std::array{1u, 1u} : pass.size == 1 ?
          std::array{grid.columns >> pass.scale, grid.rows >> pass.scale} : std::array{w, h};
      c.size = {(size[0]+pass.block[0]-1)/pass.block[0], (size[1]+pass.block[1]-1)/pass.block[1], pass.layers};
    }
    factor = std::move(map);
    return true;
  }

public:
  ~OcclusionPackage() {
    if (loader.joinable()) loader.join();
  }

  // Returns false if the package is not there (yet) or cannot serve this target. The first call
  // starts loading in the background, so no frame waits for it.
  template<class Data, class Fences>
  bool shade(WMT::Device device, WMT::CommandBuffer buffer, Data &data, Fences &fences) {
    if (stage == Unused) {
      stage = Refused;
      if (index.locate()) {
        stage = Loading;
        loader = dxmt::thread([this, device] {
          auto reason = load(device);
          if (!reason.empty()) Logger::warn(str::format("IDV occlusion package refused, NNAO stays: ", reason));
          stage = reason.empty() ? Ready : Refused;
        });
      }
    }
    if (stage != Ready) return false;
    uint32_t w = data.settings[2], h = data.settings[3];
    auto target = data.color.texture();
    auto kind = format(target.pixelFormat());
    if (kind < 0 || !resize(device, w, h)) {
      if (stage == Ready && !std::exchange(announced, true)) Logger::warn(str::format("IDV occlusion package skips ", w, "x", h, ", NNAO stays"));
      return false;
    }
    if (!std::exchange(announced, true)) Logger::info(str::format("IDV occlusion package ", index.header.version, " active at ", w, "x", h));

    // The state inside follows the picture with a time constant of half a second.
    auto now = Clock::now();
    float seconds = std::chrono::duration<float>(now - last).count();
    frame.blend = last == Clock::time_point{} || seconds > .5f ? 1.f : 1.f - std::exp(-2.f*seconds);
    last = now;
    for (auto c : depths) c->texture = data.depth.texture();
    auto compute = buffer.computeCommandEncoder(false);
    data.fence_wait.forEach([&](auto id) { compute.waitForFence(fences[id]); });
    compute.encodeCommands(reinterpret_cast<const wmtcmd_compute_nop *>(commands.front().bytes));
    compute.endEncoding();

    struct { float strength; uint32_t linear; float glow[2]; uint32_t left, unused; } settings{
        data.settings[0]*.01f, kind > 1, {index.header.glow[0], index.header.glow[1]}, data.settings[1] ? w/2 : 0, 0};
    WMTRenderPassInfo info;
    WMT::InitializeRenderPassInfo(info);
    info.colors[0].texture = target;
    info.colors[0].load_action = WMTLoadActionLoad;
    info.colors[0].store_action = WMTStoreActionStore;
    auto pass = buffer.renderCommandEncoder(info);
    data.fence_wait.forEach([&](auto id) { pass.waitForFence(fences[id], WMTRenderStageFragment); });
    pass.setViewport({0, 0, double(w), double(h), 0, 1});
    pass.setRenderPipelineState(apply[kind]);
    pass.setFragmentTexture(factor, 0);
    pass.setFragmentBytes(&settings, sizeof(settings), 0);
    pass.drawPrimitives(WMTPrimitiveTypeTriangle, 0, 3);
    data.fence_update.forEach([&](auto id) { pass.updateFence(fences[id], WMTRenderStageFragment); });
    pass.endEncoding();
    return true;
  }
};

} // namespace dxmt
