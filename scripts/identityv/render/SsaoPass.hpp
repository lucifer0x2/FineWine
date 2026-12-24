// Included in dxmt_context.cpp inside namespace dxmt.
struct SsaoData : EncoderData {
  TextureViewRef color, depth;
  WMT::Reference<WMT::RenderPipelineState> pipeline;
  uint32_t settings[4];
  bool shadow, classic; // Without shadow only external packages that change the picture may run.
  bool drawn = false;   // Something in this step has updated its fences, so what follows waits for them too.
  SceneView camera;

  // The parts of this step run one after the other on the same picture. Each waits for what came before the step and
  // for the parts before it. `use` gets every fence.
  template<class Fences, class Use>
  void wait(Fences &fences, Use &&use) {
    fence_wait.forEach([&](auto id) { use(fences[id]); });
    if (drawn) fence_update.forEach([&](auto id) { use(fences[id]); });
  }
  template<class Fences, class Use>
  void update(Fences &fences, Use &&use) {
    fence_update.forEach([&](auto id) { use(fences[id]); });
    drawn = true;
  }
};

void ArgumentEncodingContext::ssao(Rc<Texture> &target, uint64_t view, Rc<Texture> &depth,
                                   WMT::RenderPipelineState pipeline, uint32_t request, const SceneView &camera) {
  assert(!encoder_current);
  auto data = allocate<SsaoData>();
  data->type = EncoderType::Ssao;
  data->id = nextEncoderId();
  data->fence_wait = {};
  data->fence_update = {data->id};
  encoder_current = data;
  // Resolve allocations on the encoding thread, before subsequent renames.
  data->color = access(target, view, ResourceAccess::ReadWrite);
  data->depth = access(depth, depth->fullView, ResourceAccess::Read);
  data->pipeline = pipeline;
  data->camera = camera;
  data->shadow = request & (2u << 16);
  data->classic = request & (1u << 23);
  data->settings[0] = (request >> 8) & 255;
  data->settings[1] = (request >> 16) & 1;
  data->settings[2] = target->width();
  data->settings[3] = target->height();
  endPass();
}

template<class Fences>
static void encodeSsao(WMT::CommandBuffer buffer, SsaoData &data, Fences &fences) {
  WMTRenderPassInfo info;
  WMT::InitializeRenderPassInfo(info);
  info.colors[0].texture = data.color.texture();
  info.colors[0].load_action = WMTLoadActionLoad;
  info.colors[0].store_action = WMTStoreActionStore;
  auto encoder = buffer.renderCommandEncoder(info);
  data.wait(fences, [&](auto &fence) { encoder.waitForFence(fence, WMTRenderStageFragment); });
  encoder.setRenderPipelineState(data.pipeline);
  encoder.setFragmentTexture(data.depth.texture(), 0);
  encoder.setFragmentBytes(data.settings, sizeof(data.settings), 0);
  encoder.setViewport({0, 0, double(data.settings[2]), double(data.settings[3]), 0, 1});
  encoder.drawPrimitives(WMTPrimitiveTypeTriangle, 0, 3);
  data.update(fences, [&](auto &fence) { encoder.updateFence(fence, WMTRenderStageFragment); });
  encoder.endEncoding();
}
