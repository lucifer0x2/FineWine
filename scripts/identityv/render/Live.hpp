// One cache per DXMT encoding context. Only the encoding thread touches it.
// Metal tracks hazards on these private intermediates. The external textures
// use DXMT's own fences. Command buffers retain resources through completion.
class LiveGraphics {
  using State = WMT::Reference<WMT::RenderPipelineState>;
  using Image = WMT::Reference<WMT::Texture>;
  State convolution, reference, geometry, occlusion, rgba, bgra;
  Image featureA, featureB, foreground, surface, packed;
  ExternalEffects external;

  static bool target(WMT::Device device, Image &image, unsigned w, unsigned h, WMTPixelFormat format) {
    if (image && image.width() == w && image.height() == h) return true;
    WMTTextureInfo desc{};
    desc.type = WMTTextureType2D;
    desc.pixel_format = format;
    desc.usage = WMTTextureUsageShaderRead | WMTTextureUsageRenderTarget;
    desc.options = WMTResourceStorageModePrivate;
    desc.width = w;
    desc.height = h;
    desc.depth = desc.mipmap_level_count = desc.sample_count = desc.array_length = 1;
    image = device.newTexture(desc);
    return !!image;
  }

  static bool state(WMT::Device device, WMT::Library lib, State &out, const char *name, WMTPixelFormat format) {
    if (out) return true;
    auto pool = WMT::MakeAutoreleasePool();
    auto vs = lib.newFunction("vs_present_quad");
    auto fs = lib.newFunction(name);
    if (!vs || !fs) return false;
    WMTRenderPipelineInfo desc;
    WMT::InitializeRenderPipelineInfo(desc);
    desc.vertex_function = vs;
    desc.fragment_function = fs;
    desc.colors[0].pixel_format = format;
    WMT::Reference<WMT::Error> error;
    out = device.newRenderPipelineState(desc, error);
    if (!out) Logger::warn(str::format("IDV pipeline unavailable: ", name));
    return !!out;
  }

  static WMT::RenderCommandEncoder begin(WMT::CommandBuffer buffer, WMT::Texture dst, bool load = false) {
    WMTRenderPassInfo info;
    WMT::InitializeRenderPassInfo(info);
    info.colors[0].texture = dst;
    info.colors[0].load_action = load ? WMTLoadActionLoad : WMTLoadActionDontCare;
    info.colors[0].store_action = WMTStoreActionStore;
    auto pass = buffer.renderCommandEncoder(info);
    pass.setViewport({0, 0, double(dst.width()), double(dst.height()), 0, 1});
    return pass;
  }

  static void draw(WMT::RenderCommandEncoder pass, State &pso, WMT::Texture src) {
    pass.setRenderPipelineState(pso);
    pass.setFragmentTexture(src, 0);
    pass.drawPrimitives(WMTPrimitiveTypeTriangle, 0, 3);
  }

public:
  uint32_t encoded = 0;

  // An external material package, before the shadows and everything else.
  template<class Data, class Fences>
  void material(WMT::Device device, WMT::CommandBuffer buffer, Data &data, Fences &fences) {
    external.material(device, buffer, data, fences);
  }

  // An external picture package, see Effects.hpp. Later passes wait for the fences of this step and rely on it
  // for everything before. If nothing ran in it, an empty encoder has to hand them on.
  template<class Data, class Fences>
  void change(WMT::Device device, WMT::CommandBuffer buffer, Data &data, Fences &fences) {
    if (external.change(device, buffer, data, fences) || data.drawn) return;
    auto pass = buffer.blitCommandEncoder();
    data.wait(fences, [&](auto &fence) { pass.waitForFence(fence); });
    data.update(fences, [&](auto &fence) { pass.updateFence(fence); });
    pass.endEncoding();
  }

  // An external package replaces NNAO when there is one.
  // NNAO in four passes, see Live.metal. The first three read the depth and the last touches the
  // color, so each waits for the fences. Only the last updates them.
  template<class Data, class Fences>
  void shade(WMT::Device device, WMT::Library lib, WMT::CommandBuffer buffer, Data &data, Fences &fences) {
    if (external.shade(device, buffer, data, fences)) {
      encoded |= 1u << 20;
      return;
    }
    auto w = data.settings[2], h = data.settings[3];
    bool ready = state(device, lib, reference, "idv_fast_reference", WMTPixelFormatR32Float) &&
        state(device, lib, geometry, "idv_fast_geometry", WMTPixelFormatRGBA16Float) &&
        state(device, lib, occlusion, "idv_fast_occlusion", WMTPixelFormatRGBA16Float) &&
        target(device, foreground, 1, 1, WMTPixelFormatR32Float) &&
        target(device, surface, (w+1)/2, (h+1)/2, WMTPixelFormatRGBA16Float) &&
        target(device, packed, w, h, WMTPixelFormatRGBA16Float);
    auto wait = [&](WMT::RenderCommandEncoder &pass) {
      data.wait(fences, [&](auto &fence) { pass.waitForFence(fence, WMTRenderStageFragment); });
    };
    if (ready) {
      auto depth = data.depth.texture();
      auto pass = begin(buffer, foreground);
      wait(pass);
      draw(pass, reference, depth);
      pass.endEncoding();
      pass = begin(buffer, surface);
      wait(pass);
      pass.setFragmentTexture(foreground, 1);
      draw(pass, geometry, depth);
      pass.endEncoding();
      pass = begin(buffer, packed);
      wait(pass);
      pass.setFragmentBytes(data.settings, sizeof(data.settings), 0);
      pass.setFragmentTexture(foreground, 1);
      pass.setFragmentTexture(surface, 2);
      draw(pass, occlusion, depth);
      pass.endEncoding();
    }
    auto pass = begin(buffer, data.color.texture(), true);
    wait(pass);
    if (ready) {
      pass.setFragmentBytes(data.settings, sizeof(data.settings), 0);
      draw(pass, data.pipeline, packed);
      encoded |= 1u << 20;
    }
    data.update(fences, [&](auto &fence) { pass.updateFence(fence, WMTRenderStageFragment); });
    pass.endEncoding();
  }

  template<class Data>
  void spatial(WMT::Device device, WMT::Library lib, WMT::CommandBuffer buffer, Data &data) {
    auto fence = data.scaler->fence();
    auto original = [&] {
      buffer.encodeSpatialScale(data.scaler->scaler(), data.backbuffer, data.upscaled, fence);
    };
    auto flags = (data.graphics >> 16) & 15;
    if (!(flags & 12) || (data.graphics >> 24) != 4) return original();
    auto w = data.backbuffer.width(), h = data.backbuffer.height();
    auto fmt = data.upscaled.pixelFormat();
    auto &resolve = fmt == WMTPixelFormatBGRA8Unorm ? bgra : rgba;
    if ((fmt != WMTPixelFormatRGBA8Unorm && fmt != WMTPixelFormatBGRA8Unorm) ||
        fmt != data.backbuffer.pixelFormat() || data.upscaled.width() != w*2 || data.upscaled.height() != h*2 ||
        !state(device, lib, convolution, "idv_anime", WMTPixelFormatRGBA16Float) ||
        !state(device, lib, resolve, "idv_resolve", fmt) ||
        !target(device, featureA, w, h, WMTPixelFormatRGBA16Float) ||
        !target(device, featureB, w, h, WMTPixelFormatRGBA16Float)) return original();

    // Split uses the original spatial pass on the left. Both scalers read
    // the same original backbuffer, never one another's upscaled output.
    bool split = flags & 1;
    if (split) original();
    uint32_t params[4] = {0, (flags >> 3) & 1, flags & 1, 0};
    for (unsigned layer = 0; layer < 3; ++layer) {
      auto pass = begin(buffer, layer == 1 ? featureB : featureA);
      if (!layer) pass.waitForFence(fence, WMTRenderStageFragment);
      params[0] = layer;
      pass.setFragmentBytes(params, sizeof(params), 0);
      draw(pass, convolution, layer == 0 ? data.backbuffer : layer == 1 ? featureA : featureB);
      pass.endEncoding();
    }
    auto pass = begin(buffer, data.upscaled, split);
    pass.waitForFence(fence, WMTRenderStageFragment);
    pass.setFragmentTexture(featureA, 1);
    pass.setFragmentBytes(params, sizeof(params), 0);
    draw(pass, resolve, data.backbuffer);
    pass.updateFence(fence, WMTRenderStageFragment);
    pass.endEncoding();
    encoded |= 1u << 21;
  }
};
