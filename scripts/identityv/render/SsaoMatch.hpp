// Included inside DepthTrace. Only the opt-in build schedules a GPU operation.
private:
#if __has_include("MatchLog.hpp") // The first reason of a frame, only for the line that MatchLog.hpp writes.
#define IDV_MISS(name) unsigned(Miss::name)
  unsigned missed = 0;
  MatchLog matches;
  uint64_t miss(unsigned why) {
    if (MatchLog::active.load(std::memory_order_relaxed) && !missed) missed = why;
    return 0;
  }
  void countFrame() {
    if (!MatchLog::active.load(std::memory_order_relaxed) || !controls.contactRequest()) return;
    auto why = !missed && lists ? Miss::CommandLists : !missed && dropped ? Miss::TooManyPasses : !missed && !previousBuffer ? Miss::FirstFrame : Miss(missed);
    std::chrono::duration<double> now = std::chrono::steady_clock::now().time_since_epoch();
    auto line = matches.frame(now.count(), applied != 0, why);
    if (!line.empty()) Logger::info(line);
  }
#else
#define IDV_MISS(name) 0u
  uint64_t miss(unsigned) { return 0; }
#endif
  ComparisonControl controls;
  std::array<WMT::Reference<WMT::RenderPipelineState>, 8> pipelines;
  std::array<bool, 8> tried{};

  static bool full(const Event &e, unsigned w, unsigned h) {
    return e.targets == 1 && !e.omitted && e.viewports == 1 &&
        e.viewport == std::array<float, 6>{0, 0, float(w), float(h), 0, 1};
  }

  template<class Device>
  WMT::RenderPipelineState pipeline(Device &device, WMTPixelFormat format, bool neural) {
    unsigned index;
    switch (format) {
    case WMTPixelFormatRGBA8Unorm: index = 0; break;
    case WMTPixelFormatBGRA8Unorm: index = 1; break;
    case WMTPixelFormatRGBA8Unorm_sRGB: index = 2; break;
    case WMTPixelFormatBGRA8Unorm_sRGB: index = 3; break;
    default: return {};
    }
    if (neural) index += 4;
    if (!tried[index]) {
      tried[index] = true;
      auto pool = WMT::MakeAutoreleasePool();
      auto library = device.queue().cmd_library.getLibrary();
      auto vs = library.newFunction("vs_present_quad");
      auto fs = library.newFunction(neural ? "idv_nnao" : "idv_ssao");
      if (!vs || !fs) return {};
      WMTRenderPipelineInfo desc;
      WMT::InitializeRenderPipelineInfo(desc);
      desc.vertex_function = vs;
      desc.fragment_function = fs;
      auto &c = desc.colors[0];
      c.pixel_format = format;
      c.blending_enabled = true;
      c.src_rgb_blend_factor = WMTBlendFactorZero;
      c.dst_rgb_blend_factor = WMTBlendFactorSourceColor;
      c.write_mask = WMTColorWriteMaskRed | WMTColorWriteMaskGreen | WMTColorWriteMaskBlue;
      WMT::Reference<WMT::Error> error;
      pipelines[index] = device.device().newRenderPipelineState(desc, error);
      if (!pipelines[index]) Logger::warn("IDV SSAO pipeline unavailable");
    }
    return pipelines[index];
  }

  // Only the first backbuffer draw, with a single unambiguous pair of
  // declared inputs. Never take the last bound DSV or reuse an old frame.
  uint64_t pairedDepth(const Event &draw, unsigned w, unsigned h) {
    if (draw.compare || !full(draw, w, h) || groups[used-1].draws != 1) return miss(IDV_MISS(NotFirst));
    auto reads = [&](uint64_t id) {
      for (auto input : draw.reads) {
        if (!input) break;
        if (input == id) return true;
      }
      return false;
    };
    uint64_t z = 0, color = 0, view = 0;
    unsigned writes = 0;
    for (unsigned i = used-1; i-- > 0;) {
      const auto &e = groups[i].event;
      if (e.color == previousBuffer && groups[i].draws) return miss(IDV_MISS(DrawnBefore));
      if (!e.write || !reads(e.depth) || !reads(e.color)) continue;
      if (z && (z != e.depth || view != e.view || color != e.color)) return miss(IDV_MISS(TwoDepths));
      if (e.format != 45 || !e.srv || e.samples != 1 || e.layers > 1 ||
          (e.compare != 2 && e.compare != 4) || !full(e, e.width, e.height) ||
          e.width < w || e.height < h || e.width > 2*w || e.height > 2*h ||
          std::abs(double(e.width)*h - double(w)*e.height) > w+h) return miss(IDV_MISS(DepthKind));
      z = e.depth;
      view = e.view;
      color = e.color;
      writes += groups[i].draws;
    }
    if (writes < 2) return miss(IDV_MISS(NoDepth));
    bool cleared = false, written = false;
    for (unsigned i = 0; i+1 < used; ++i) {
      const auto &e = groups[i].event;
      if (e.operation && (e.color == z || (written && e.color == color))) return miss(IDV_MISS(Order));
      if (e.depth != z) continue;
      if (!groups[i].draws) {
        if (written || e.view != view || e.clear != 1) return miss(IDV_MISS(Order));
        cleared = true;
      } else if (e.write) {
        if (!cleared || e.color != color || e.view != view) return miss(IDV_MISS(Order));
        written = true;
      }
    }
    return written ? z : miss(IDV_MISS(Order));
  }

public:
  template<class Device, class State, class Stage, class Submit>
  void afterDraw(Device &device, State &state, Stage &ps, bool scissor, Submit submit) {
    if (!contact || !flow || applied || lists || dropped || !used || !previousBuffer) return;
    auto &draw = groups[used-1].event;
    if (draw.color != previousBuffer || !draw.reads[0]) return;
    auto request = controls.contactRequest();
#if __has_include("CameraTrace.hpp")
    if (!request && !camera.waiting()) return;
#else
    if (!request) return;
#endif
    auto &rt = state.OutputMerger.RTVs[0];
    if (!rt || rt->texture_->sampleCount() != 1 || rt->texture_->arrayLength() != 1) return void(miss(IDV_MISS(Target)));
    auto w = rt->texture_->width(), h = rt->texture_->height();
    if (scissor) {
      auto &rs = state.Rasterizer;
      auto &r = rs.scissor_rects[0];
      if (!rs.NumScissorRects || r.left > 0 || r.top > 0 || r.right < int(w) || r.bottom < int(h)) return void(miss(IDV_MISS(Scissor)));
    }
    auto z = pairedDepth(draw, w, h);
    if (!z) return;
    for (const auto &[slot, entry] : ps.SRVs) {
      auto texture = entry.SRV->texture_;
      if (!texture || texture->idvSerial != z) continue;
      if (texture->textureType() != WMTTextureType2D || texture->sampleCount() != 1 ||
          texture->miplevelCount() != 1 || texture->arrayLength() != 1 ||
          texture->pixelFormat() != WMTPixelFormatDepth32Float_Stencil8) return void(miss(IDV_MISS(View)));
      D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
      entry.SRV->GetDesc(&desc);
      if (desc.Format != DXGI_FORMAT_R24_UNORM_X8_TYPELESS) return void(miss(IDV_MISS(View)));
#if __has_include("CameraTrace.hpp")
      if (camera.on()) camera.match(z, entry.SRV->texture(), device.queue().CoherentSeqId());
      if (!request) return;
#endif
      auto pso = pipeline(device, rt->pixelFormat(), (request >> 24) == 4 && !(request & (1u << 23)));
      if (!pso) return void(miss(IDV_MISS(Format)));
      submit(rt->texture(), rt->viewId(), entry.SRV->texture(), pso, request);
      applied = request;
      return;
    }
  }
