// The GPU's part: draws the captured characters over the depth of the finished scene. One pass gives the motion on the
// screen and which of them are in the picture. One for each encoding context, see SceneLayer.hpp and Character.metal.
#pragma once
#include "CharacterStage.hpp"
#include "log/log.hpp"
#include "thread.hpp"
#include "util_env.hpp"
#include <atomic>
#include <span>
#include <utility>

namespace dxmt::character {

class Pass {
  using State = WMT::Reference<WMT::RenderPipelineState>;
  State seen, moving, marking, painting;
  WMTPixelFormat paint = WMTPixelFormatInvalid;
  WMT::Reference<WMT::Texture> ids;
  dxmt::thread builder; // Metal's compiler takes 20 ms, which no frame should wait for. One job at a time.
  enum Step : int { None, Building, Ready, Failed };
  std::atomic<int> body{None}, motion{None}; // For which characters are in the picture, and for their motion too.

  static State build(WMT::Device device, WMT::Library library, const char *from, const char *to, std::initializer_list<WMTPixelFormat> formats, bool tint = false) {
    auto pool = WMT::MakeAutoreleasePool();
    auto vertex = library.newFunction(from), fragment = library.newFunction(to);
    WMTRenderPipelineInfo info;
    WMT::InitializeRenderPipelineInfo(info);
    info.vertex_function = vertex;
    info.fragment_function = fragment;
    unsigned i = 0;
    for (auto f : formats) info.colors[i++].pixel_format = f;
    if (tint) {
      info.colors[0].blending_enabled = true;
      info.colors[0].src_rgb_blend_factor = WMTBlendFactorSourceAlpha;
      info.colors[0].dst_rgb_blend_factor = WMTBlendFactorOneMinusSourceAlpha;
    }
    State out;
    WMT::Reference<WMT::Error> error;
    if (vertex && fragment) out = device.newRenderPipelineState(info, error);
    if (!out) Logger::warn(str::format("IDV Scene: pipeline unavailable: ", to));
    return out;
  }

public:
  const unsigned show = [] { const auto v = env::getEnvVar("DXMT_IDV_SCENE_SHOW"); return v == "mask" ? 1u : v == "motion" ? 2u : v == "tint" ? 3u : 0u; }();

  ~Pass() { if (builder.joinable()) builder.join(); }

  bool building() const { return body == Building || motion == Building; }
  bool moves() const { return motion == Ready; }
  // The features that can never work here, as bits of SceneSwitches: none without the first pipeline, no late camera without
  // the second.
  unsigned broken() const { return body == Failed ? ~0u : motion == Failed ? 2u : 0u; }

  // Whether the first pipeline is there. The first call has it built, and that for the motion follows when somebody needs it.
  // Until `moves` is true, or if it never is, the rest works without it.
  bool ready(WMT::Device device, WMT::Library library, bool withMotion) {
    if (!building()) {
      if (body == None) start(body, [this, device, library] { return !!(seen = build(device, library, "idv_character_point", "idv_character_seen", {})); });
      else if (withMotion && motion == None) start(motion, [this, device, library] {
        moving = build(device, library, "idv_character_point", "idv_character_motion", {WMTPixelFormatRG16Float});
        if (show) marking = build(device, library, "idv_character_point", "idv_character_marks", {WMTPixelFormatRG16Float, WMTPixelFormatR32Uint});
        return moving && (!show || marking);
      });
    }
    return body == Ready;
  }

private:
  template<class Job> void start(std::atomic<int> &state, Job job) {
    if (builder.joinable()) builder.join();
    state = Building;
    builder = dxmt::thread([&state, job] { state = job() ? Ready : Failed; });
  }

public:
  static bool image(WMT::Device device, WMT::Reference<WMT::Texture> &out, uint32_t w, uint32_t h, WMTPixelFormat format) {
    if (out && out.width() == w && out.height() == h) return true;
    WMTTextureInfo info{};
    info.type = WMTTextureType2D;
    info.pixel_format = format;
    info.usage = WMTTextureUsageShaderRead | WMTTextureUsageRenderTarget;
    info.options = WMTResourceStorageModePrivate;
    info.width = w, info.height = h;
    info.depth = info.mipmap_level_count = info.sample_count = info.array_length = 1;
    out = device.newTexture(info);
    return !!out;
  }

  // Only once it is ready, and with a motion texture only if `moves`. `before` holds the positions of the last frame, or is null. `wait` and `update` get the encoder.
  template<class Wait, class Update>
  void encode(WMT::Device device, WMT::CommandBuffer buffer, WMT::Texture depth, Stage &stage, const Stage *before,
              std::span<const SceneCharacter> characters, uint32_t w, uint32_t h, Wait &&wait, Update &&update) {
    const bool moved = !!stage.motion, marks = moved && show && image(device, ids, w, h, WMTPixelFormatR32Uint);
    WMTRenderPassInfo info;
    WMT::InitializeRenderPassInfo(info);
    info.render_target_width = w, info.render_target_height = h;
    info.default_raster_sample_count = 1;
    const auto attach = [&](unsigned i, WMT::Texture texture) {
      info.colors[i].texture = texture;
      info.colors[i].load_action = WMTLoadActionClear;
      info.colors[i].store_action = WMTStoreActionStore;
      info.colors[i].clear_color = {0, 0, 0, 0};
    };
    if (moved) attach(0, stage.motion);
    if (marks) attach(1, ids);
    auto pass = buffer.renderCommandEncoder(info);
    wait([&](auto &fence) { pass.waitForFence(fence, WMTRenderStagePreRaster); });
    pass.setViewport({0, 0, double(w), double(h), 0, 1});
    if (!characters.empty()) {
      const auto memory = stage.handle();
      pass.setRenderPipelineState(marks ? marking : moved ? moving : seen);
      pass.setVertexBuffer(memory, Stage::picture, 0);
      pass.setVertexBuffer(memory, Stage::entries, 1);
      pass.setFragmentBuffer(memory, Stage::picture, 0);
      pass.setFragmentBuffer(memory, Stage::entries, 1);
      pass.setFragmentBuffer(memory, 0, 2);
      pass.setFragmentTexture(depth, 0);
      if (before) pass.useResource(before->handle(), WMTResourceUsageRead, WMTRenderStageVertex);
      draw(pass, characters);
    }
    update([&](auto &fence) { pass.updateFence(fence, WMTRenderStageFragment); });
    pass.endEncoding();
  }

  // One list for all draws. The base instance says which character it is.
  static void draw(WMT::RenderCommandEncoder pass, std::span<const SceneCharacter> characters) {
    static thread_local std::vector<wmtcmd_render_draw_indexed> indexed;
    static thread_local std::vector<wmtcmd_render_draw> plain;
    indexed.clear(), plain.clear();
    indexed.reserve(characters.size()), plain.reserve(characters.size());
    for (uint32_t i = 0; i < characters.size(); ++i) {
      auto &c = characters[i];
      if (c.indexBytes) {
        auto &d = indexed.emplace_back();
        d.type = WMTRenderCommandDrawIndexed;
        d.primitive_type = WMTPrimitiveTypeTriangle;
        d.index_type = c.indexBytes == 4 ? WMTIndexTypeUInt32 : WMTIndexTypeUInt16;
        d.index_count = c.indices;
        d.index_buffer = c.index;
        d.index_buffer_offset = c.indexOffset;
        d.instance_count = 1, d.base_vertex = 0, d.base_instance = i;
      } else {
        auto &d = plain.emplace_back();
        d.type = WMTRenderCommandDraw;
        d.primitive_type = WMTPrimitiveTypeTriangle;
        d.vertex_start = 0, d.vertex_count = c.indices;
        d.instance_count = 1, d.base_instance = i;
      }
    }
    const auto run = [&](auto &list) {
      for (size_t i = 0; i < list.size(); ++i) list[i].next.set(i+1 < list.size() ? &list[i+1] : nullptr);
      if (!list.empty()) pass.encodeCommands(reinterpret_cast<const wmtcmd_render_nop *>(list.data()));
    };
    run(indexed), run(plain);
  }

  // For DXMT_IDV_SCENE_SHOW, on the picture itself.
  template<class Wait, class Update>
  void paintOver(WMT::Device device, WMT::Library library, WMT::CommandBuffer buffer, WMT::Texture picture, const Stage &stage, uint32_t w, uint32_t h, Wait &&wait, Update &&update) {
    if (!stage.motion || !ids) return;
    if (std::exchange(paint, picture.pixelFormat()) != picture.pixelFormat()) painting = build(device, library, "vs_present_quad", "idv_character_show", {paint}, true);
    if (!painting) return;
    WMTRenderPassInfo info;
    WMT::InitializeRenderPassInfo(info);
    info.colors[0].texture = picture;
    info.colors[0].load_action = WMTLoadActionLoad;
    info.colors[0].store_action = WMTStoreActionStore;
    auto pass = buffer.renderCommandEncoder(info);
    wait([&](auto &fence) { pass.waitForFence(fence, WMTRenderStageFragment); });
    pass.setViewport({0, 0, double(picture.width()), double(picture.height()), 0, 1});
    pass.setRenderPipelineState(painting);
    pass.setFragmentTexture(stage.motion, 0);
    pass.setFragmentTexture(ids, 1);
    const uint32_t how[4] = {show, w, h, 0};
    pass.setFragmentBytes(how, sizeof(how), 0);
    pass.drawPrimitives(WMTPrimitiveTypeTriangle, 0, 3);
    update([&](auto &fence) { pass.updateFence(fence, WMTRenderStageFragment); });
    pass.endEncoding();
  }
};

} // namespace dxmt::character
