// One cache per DXMT encoding context. Only the encoding thread touches it.
// Metal tracks hazards on these private intermediates. The external textures
// use DXMT's own fences. Command buffers retain resources through completion.
class LiveGraphics {
  using State = WMT::Reference<WMT::RenderPipelineState>;
  using Image = WMT::Reference<WMT::Texture>;
  State convolution, geometry, occlusion, rgba, bgra;
  Image featureA, featureB, normals, map;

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

  template<class Data, class Fences>
  void shade(WMT::Device device, WMT::Library lib, WMT::CommandBuffer buffer, Data &data, Fences &fences) {
    auto w = data.settings[2], h = data.settings[3];
    bool ready = state(device, lib, geometry, "idv_geometry", WMTPixelFormatRGBA16Float) &&
        state(device, lib, occlusion, "idv_occlusion", WMTPixelFormatR16Float) &&
        target(device, normals, w, h, WMTPixelFormatRGBA16Float) &&
        target(device, map, w, h, WMTPixelFormatR16Float);
    if (ready) {
      auto pass = begin(buffer, normals);
      data.fence_wait.forEach([&](auto id) { pass.waitForFence(fences[id], WMTRenderStageFragment); });
      draw(pass, geometry, data.depth.texture());
      pass.endEncoding();
      pass = begin(buffer, map);
      draw(pass, occlusion, normals);
      pass.endEncoding();
    }
    auto pass = begin(buffer, data.color.texture(), true);
    data.fence_wait.forEach([&](auto id) { pass.waitForFence(fences[id], WMTRenderStageFragment); });
    if (ready) {
      pass.setFragmentBytes(data.settings, sizeof(data.settings), 0);
      pass.setFragmentTexture(map, 1);
      draw(pass, data.pipeline, normals);
      encoded |= 1u << 20;
    }
    data.fence_update.forEach([&](auto id) { pass.updateFence(fences[id], WMTRenderStageFragment); });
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
