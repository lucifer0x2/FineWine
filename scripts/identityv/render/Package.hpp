// Runner for optional external packages. An occlusion package turns depth into a factor for every pixel
// and applies it in a second step. A picture package reads color and depth and changes the picture in its
// last step, and a material package does the same with the camera of the frame. package.py stages the
// files and a flat index, which PackageIndex.hpp reads. Anything unexpected leaves the package out.
#pragma once
#include "EffectTime.hpp"
#include "MatchLog.hpp"
#include "Metal.hpp"
#include "PackageIndex.hpp"
#include "SceneView.hpp"
#include "log/log.hpp"
#include "util_string.hpp"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <new>
#include <utility>

namespace dxmt {

class ExternalPackage {
  using Clock = std::chrono::steady_clock;
  enum : int { Unused, Loading, Ready, Refused };
  struct Command { // Large enough for every compute command.
    alignas(8) unsigned char bytes[48];
  };
  struct Frame {
    int32_t back[2], grid[2], corner[2];
    float cell, blend, fade[2];
    float hold, light, color; // From here on for packages that change the picture.
    uint32_t linear, left, unused;
    SceneView camera; // Only a material package gets this part.
  };
  static_assert(sizeof(Frame) == 128 && offsetof(Frame, camera) == 64);

  const wchar_t *const variable;
  const std::string name;
  const uint32_t kind;
  std::atomic_int stage{Unused};
  PackageIndex index;
  WMT::Reference<WMT::Library> library;
  std::vector<WMT::Reference<WMT::ComputePipelineState>> pipelines; // One for each pass.
  std::array<WMT::Reference<WMT::RenderPipelineState>, 4> apply;
  std::vector<WMT::Reference<WMT::Buffer>> buffers; // The last two hold the weights and the numbers.
  WMT::Reference<WMT::Texture> factor;
  uint32_t width = 0, height = 0;
  bool dirty = false; // The package needs zeros, which Metal's header does not promise.
  std::vector<Command> commands;
  std::vector<wmtcmd_compute_settexture *> depths, pictures;
  Frame frame{};
  EffectTime time;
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

  static WMT::Reference<WMT::Texture> map(WMT::Device device, uint32_t w, uint32_t h) {
    WMTTextureInfo info{};
    info.type = WMTTextureType2D;
    info.pixel_format = WMTPixelFormatR16Float;
    info.usage = WMTTextureUsage(WMTTextureUsageShaderRead | WMTTextureUsageShaderWrite);
    info.options = WMTResourceStorageModePrivate;
    info.width = w;
    info.height = h;
    info.depth = info.mipmap_level_count = info.sample_count = info.array_length = 1;
    return device.newTexture(info);
  }

  static int format(WMTPixelFormat f) {
    return f == WMTPixelFormatRGBA8Unorm ? 0 : f == WMTPixelFormatBGRA8Unorm ? 1 :
        f == WMTPixelFormatRGBA8Unorm_sRGB ? 2 : f == WMTPixelFormatBGRA8Unorm_sRGB ? 3 : -1;
  }

  bool give(const char *reason) {
    Logger::warn(str::format("IDV ", name, " package given up: ", reason));
    stage = Refused;
    return false;
  }

  uint32_t length() const { return kind == 2 ? sizeof(Frame) : offsetof(Frame, camera); }

  // Returns the reason for a refusal.
  std::string read(WMT::Device device) {
    auto pool = WMT::MakeAutoreleasePool();
    std::vector<char> code, weights;
    if (auto reason = index.read(kind, code, weights); !reason.empty()) return reason;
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
    buffers.resize(index.buffers.size()+2);
    const float none = 0;
    auto &numbers = index.numbers;
    buffers[index.buffers.size()] = buffer(device, weights.size(), weights.data());
    buffers.back() = buffer(device, numbers.empty() ? sizeof(none) : numbers.size()*sizeof(float), numbers.empty() ? &none : numbers.data());
    return buffers.back() && buffers[index.buffers.size()] ? "" : "out of memory";
  }

  // Buffers, the factor map and the list of commands belong to one back buffer size.
  bool resize(WMT::Device device, uint32_t w, uint32_t h) {
    if (width == w && height == h) return true;
    width = height = 0;
    auto grid = index.layout(w, h);
    if (!grid.columns) return false;
    frame = {{int32_t(w), int32_t(h)}, {int32_t(grid.columns), int32_t(grid.rows)}, {grid.left, grid.top}, grid.cell, 1, {index.header.fade[0], index.header.fade[1]}, 0, 0, 0, 0, 0, 0, {}};
    time = {};
    dirty = true;
    for (size_t i = 0; i < index.buffers.size(); ++i)
      if (!(buffers[i] = buffer(device, index.buffers[i].length(grid.columns, grid.rows)))) return give("no memory for its buffers");
    factor = nullptr;
    if (!kind && !(factor = map(device, w, h))) return give("no memory for its factor map");

    size_t count = 1;
    for (auto &pass : index.passes) count += 3 + pass.buffers + pass.textures;
    commands.clear();
    commands.reserve(count);
    depths.clear();
    pictures.clear();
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
    bytes(&frame, length(), 0);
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
        if (pass.texture[k].id == 1) c.texture = factor;
        else (pass.texture[k].id ? pictures : depths).push_back(&c);
      }
      auto &c = add<wmtcmd_compute_dispatch>(WMTComputeCommandDispatch);
      auto size = pass.size == 0 ? std::array{1u, 1u} : pass.size == 1 ?
          std::array{grid.columns >> pass.scale, grid.rows >> pass.scale} : std::array{w, h};
      c.size = {(size[0]+pass.block[0]-1)/pass.block[0], (size[1]+pass.block[1]-1)/pass.block[1], pass.layers};
    }
    width = w;
    height = h;
    return true;
  }

public:
  ExternalPackage(const wchar_t *variable, const char *name, uint32_t kind) : variable(variable), name(name), kind(kind) {}

  bool ready() const { return stage == Ready; }

  // The package is left out of this frame. The next one with it starts from nothing.
  void rest() { time.rest(); }

  // Called on the thread that also watches the settings, so no frame waits for it.
  void load(WMT::Device device) {
    if (stage != Unused || !index.locate(variable)) return;
    stage = Loading;
    auto reason = read(device);
    if (!reason.empty()) Logger::warn(str::format("IDV ", name, " package refused, the picture stays as without it: ", reason));
    stage = reason.empty() ? Ready : Refused;
    if (reason.empty()) MatchLog::active = true;
  }

  struct Settings {
    float strength = 1;            // Of the factor.
    float light = -1, color = -1;  // Of a changed picture. Below 0 the package decides.
    bool split = false;            // The left half stays as it is.
    SceneView camera{};
  };

  // Returns false if the package cannot serve this target. `wait` and `update` get each encoder.
  template<class Wait, class Update>
  bool run(WMT::Device device, WMT::CommandBuffer buffer, WMT::Texture depth, WMT::Texture target, uint32_t w, uint32_t h,
           const Settings &settings, Wait &&wait, Update &&update) {
    if (stage != Ready) return false;
    auto pixels = format(target.pixelFormat());
    if (pixels < 0 || !resize(device, w, h)) {
      if (stage == Ready && !std::exchange(announced, true)) Logger::warn(str::format("IDV ", name, " package skips ", w, "x", h));
      return false;
    }
    if (!std::exchange(announced, true)) Logger::info(str::format("IDV ", name, " package ", index.header.version, " active at ", w, "x", h));

    // What is kept inside follows the time, not the number of frames.
    auto step = time.step(std::chrono::duration<double>(Clock::now().time_since_epoch()).count(), index.header.halvings);
    frame.blend = step.blend;
    frame.hold = step.hold;
    frame.light = step.share*settings.strength*(settings.light < 0 ? index.header.light : settings.light);
    frame.color = step.share*settings.strength*(settings.color < 0 ? index.header.color : settings.color);
    frame.linear = pixels > 1;
    frame.left = settings.split ? w/2 : 0;
    frame.camera = settings.camera;

    if (std::exchange(dirty, false)) {
      auto pass = buffer.blitCommandEncoder();
      for (size_t i = 0; i < index.buffers.size(); ++i) {
        wmtcmd_blit_fillbuffer fill{};
        fill.type = WMTBlitCommandFillBuffer;
        fill.buffer = buffers[i];
        fill.length = index.buffers[i].length(frame.grid[0], frame.grid[1]);
        pass.encodeCommands(reinterpret_cast<const wmtcmd_blit_nop *>(&fill));
      }
      pass.endEncoding();
    }
    for (auto c : depths) c->texture = depth;
    for (auto c : pictures) c->texture = target;
    auto compute = buffer.computeCommandEncoder(false);
    wait([&](auto &&fence) { compute.waitForFence(fence); });
    compute.encodeCommands(reinterpret_cast<const wmtcmd_compute_nop *>(commands.front().bytes));
    compute.endEncoding();

    WMTRenderPassInfo info;
    WMT::InitializeRenderPassInfo(info);
    info.colors[0].texture = target;
    info.colors[0].load_action = WMTLoadActionLoad;
    info.colors[0].store_action = WMTStoreActionStore;
    auto pass = buffer.renderCommandEncoder(info);
    wait([&](auto &&fence) { pass.waitForFence(fence, WMTRenderStageFragment); });
    pass.setViewport({0, 0, double(w), double(h), 0, 1});
    pass.setRenderPipelineState(apply[pixels]);
    auto &header = index.header;
    if (kind) pass.setFragmentBytes(&frame, length(), 0);
    else {
      struct { float strength; uint32_t linear; float glow[2]; uint32_t left, unused; } factors{
          settings.strength, frame.linear, {header.glow[0], header.glow[1]}, frame.left, 0};
      pass.setFragmentBytes(&factors, sizeof(factors), 0);
    }
    for (uint32_t i = 0; i < header.drawBuffers; ++i) pass.setFragmentBuffer(buffers[header.drawBuffer[i].id], 0, uint8_t(header.drawBuffer[i].slot));
    for (uint32_t i = 0; i < header.drawTextures; ++i)
      pass.setFragmentTexture(header.drawTexture[i].id ? WMT::Texture(factor) : depth, uint8_t(header.drawTexture[i].slot));
    pass.drawPrimitives(WMTPrimitiveTypeTriangle, 0, 3);
    update([&](auto &&fence) { pass.updateFence(fence, WMTRenderStageFragment); });
    pass.endEncoding();
    return true;
  }
};

} // namespace dxmt
