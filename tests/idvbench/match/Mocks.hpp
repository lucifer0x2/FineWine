#pragma once
// Just enough of D3D11 and DXMT for DepthTrace.hpp and SsaoMatch.hpp to compile
// unmodified on the host. Every value comes from a recorded frame.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

enum { D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT = 128, D3D11_BIND_SHADER_RESOURCE = 8,
       D3D11_DEPTH_WRITE_MASK_ALL = 1, D3D11_DSV_READ_ONLY_DEPTH = 1, DXGI_FORMAT_R24_UNORM_X8_TYPELESS = 46 };
struct D3D11_DEPTH_STENCIL_VIEW_DESC { unsigned Format; };
struct D3D11_SHADER_RESOURCE_VIEW_DESC { unsigned Format; };
struct D3D11_DEPTH_STENCIL_DESC { int DepthEnable, DepthWriteMask, DepthFunc; };
struct ID3D11DepthStencilState {
  D3D11_DEPTH_STENCIL_DESC desc;
  void GetDesc(D3D11_DEPTH_STENCIL_DESC *out) const { *out = desc; }
};

enum WMTPixelFormat { WMTPixelFormatInvalid, WMTPixelFormatRGBA8Unorm, WMTPixelFormatBGRA8Unorm,
  WMTPixelFormatRGBA8Unorm_sRGB, WMTPixelFormatBGRA8Unorm_sRGB, WMTPixelFormatDepth32Float_Stencil8 };
enum { WMTTextureType2D, WMTBlendFactorZero, WMTBlendFactorSourceColor,
       WMTColorWriteMaskRed = 1, WMTColorWriteMaskGreen = 2, WMTColorWriteMaskBlue = 4 };
namespace WMT {
struct Handle { explicit operator bool() const { return true; } };
struct Function : Handle {};
struct Error {};
struct RenderPipelineState : Handle {};
struct Library { Function newFunction(const char *) const { return {}; } };
template<class T> struct Reference : T {};
template<> struct Reference<RenderPipelineState> {
  bool set = false;
  Reference() = default;
  Reference(RenderPipelineState) : set(true) {}
  explicit operator bool() const { return set; }
  bool operator!() const { return !set; }
  operator RenderPipelineState() const { return {}; }
};
inline int MakeAutoreleasePool() { return 0; }
}
struct WMTRenderPipelineInfo {
  WMT::Function vertex_function, fragment_function;
  struct { WMTPixelFormat pixel_format; bool blending_enabled; int src_rgb_blend_factor, dst_rgb_blend_factor, write_mask; } colors[8];
};
namespace WMT { inline void InitializeRenderPipelineInfo(WMTRenderPipelineInfo &info) { info = {}; } }

struct Texture {
  uint64_t idvSerial;
  unsigned w, h, format, samples, mips, layers;
  bool srv;
  unsigned width() const { return w; }
  unsigned height() const { return h; }
  unsigned sampleCount() const { return samples; }
  unsigned arrayLength() const { return layers; }
  unsigned miplevelCount() const { return mips; }
  int textureType() const { return WMTTextureType2D; }
  WMTPixelFormat pixelFormat() const {
    // DXGI R24G8_TYPELESS becomes Depth32Float_Stencil8 in DXMT on Apple GPUs.
    return format == 44 ? WMTPixelFormatDepth32Float_Stencil8 : format == 28 ? WMTPixelFormatRGBA8Unorm : WMTPixelFormatInvalid;
  }
};
template<class T> struct Ref {
  T *value = nullptr;
  T *ptr() const { return value; }
  T *operator->() const { return value; }
  explicit operator bool() const { return value; }
  bool operator!() const { return !value; }
};
struct View {
  struct Description { unsigned Width, Height, SampleCount, RenderTargetArrayLength; };
  Texture *texture_ = nullptr;
  uint64_t id = 0;
  unsigned format = 0, flags = 0;
  void *renamable_ = nullptr;
  Description info{};
  const Description &description() {
    info = {texture_->w, texture_->h, texture_->samples, texture_->layers};
    return info;
  }
  uint64_t viewId() const { return id; }
  unsigned bindFlags() const { return texture_->srv ? D3D11_BIND_SHADER_RESOURCE : 0; }
  unsigned readonlyFlags() const { return flags; }
  Texture *texture() const { return texture_; }
  WMTPixelFormat pixelFormat() const { return texture_->pixelFormat(); }
  template<class D> void GetDesc(D *out) const { out->Format = format; }
};
struct State {
  struct {
    Ref<View> DSV, DSVLeftOut, RTVs[8];
    unsigned NumRTVs = 0;
    ID3D11DepthStencilState *DepthStencilState = nullptr;
  } OutputMerger;
  struct {
    unsigned NumViewports = 0, NumScissorRects = 0;
    struct { float TopLeftX, TopLeftY, Width, Height, MinDepth, MaxDepth; } viewports[1]{};
    struct { long left, top, right, bottom; } scissor_rects[1]{};
  } Rasterizer;
};
struct Shader {
  struct Reflection { uint64_t SRVSlotMaskLo, SRVSlotMaskHi; } info{};
  const Shader *GetManagedShader() const { return this; }
  const Reflection &reflection() const { return info; }
};
struct Stage {
  struct Entry { Ref<View> SRV; };
  Shader *Shader = nullptr;
  std::vector<std::pair<unsigned, Entry>> SRVs;
};
struct Queue { struct { WMT::Library getLibrary() const { return {}; } } cmd_library; };
struct MetalDevice {
  WMT::Reference<WMT::RenderPipelineState> newRenderPipelineState(WMTRenderPipelineInfo &, WMT::Reference<WMT::Error> &) const {
    return WMT::RenderPipelineState{};
  }
};
struct Device {
  Queue value;
  Queue &queue() { return value; }
  MetalDevice device() const { return {}; }
};
