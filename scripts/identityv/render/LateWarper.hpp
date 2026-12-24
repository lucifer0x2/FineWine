// Included by LateNative.cpp: the Metal side of the late camera. Objective-C++ with ARC. The kernels: Late.metal, LateShow.metal.
#pragma once
#import <Metal/Metal.h>
#include "LateMath.hpp"
#include "LateRing.hpp"

namespace dxmt::late {

struct WarpUniforms { // LateWarp in Late.metal.
  Map there, back;
  float size[2], scale[2], k, band;
  uint32_t tiles[2], blocks[2], moves, light, ease, unused[3];
};
static_assert(sizeof(WarpUniforms) == 160);

struct Kept { // What stays of a frame until the next ones have taken its place.
  id<MTLTexture> shown, mixed, clean, depth, blocks, motion;
  View now, before;
  id<MTLCommandBuffer> by; // That keeps the scene.
  double start = 0;
  uint32_t ease = 0;
  bool fits = false, light = false, moves = false;
};

class Warper {
  id<MTLDevice> device;
  id<MTLComputePipelineState> lamps, glow, depths, moves, blocks, clear, splat, seeds, field, share, show, fit;
  static constexpr MTLPixelFormat formats[] = {MTLPixelFormatRGBA8Unorm, MTLPixelFormatBGRA8Unorm, MTLPixelFormatRGBA8Unorm_sRGB, MTLPixelFormatBGRA8Unorm_sRGB};
  id<MTLRenderPipelineState> keep[4]; // By the back buffer's format.
  id<MTLTexture> scene, lampMap, glowMap, seedMap, fieldMap, none;
  id<MTLBuffer> near, far;

  static bool same(id<MTLTexture> t, NSUInteger w, NSUInteger h, MTLPixelFormat f) { return t && t.width == w && t.height == h && t.pixelFormat == f; }
  // False: there is no memory. All that a step needs is made before its first encoder, and without it the step is left out.
  bool make(id<MTLTexture> __strong &t, NSUInteger w, NSUInteger h, MTLPixelFormat f, MTLTextureUsage usage) {
    if (same(t, w, h, f)) return true;
    if (!w || !h) return false;
    auto d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:w height:h mipmapped:NO];
    d.usage = usage | MTLTextureUsageShaderRead;
    d.storageMode = MTLStorageModePrivate;
    t = [device newTextureWithDescriptor:d];
    t.label = @"late camera";
    return t != nil;
  }
  static void run(id<MTLComputeCommandEncoder> e, id<MTLComputePipelineState> p, NSUInteger w, NSUInteger h) {
    [e setComputePipelineState:p];
    [e dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:h == 1 ? MTLSizeMake(256, 1, 1) : MTLSizeMake(16, 16, 1)];
  }

public:
  // Compiles, so not on a thread that must go on. A copy made afterwards has the pipelines too, and textures of its own.
  bool open(id<MTLDevice> d, id<MTLLibrary> library) {
    device = d;
    bool good = true;
    auto kernel = [&](NSString *name) {
      id<MTLFunction> f = [library newFunctionWithName:name];
      id<MTLComputePipelineState> p = f ? [device newComputePipelineStateWithFunction:f error:nil] : nil;
      good &= p != nil;
      return p;
    };
    lamps = kernel(@"idv_late_lamps");
    glow = kernel(@"idv_late_glow");
    depths = kernel(@"idv_late_depth");
    moves = kernel(@"idv_late_moves");
    blocks = kernel(@"idv_late_blocks");
    clear = kernel(@"idv_late_clear");
    splat = kernel(@"idv_late_splat");
    seeds = kernel(@"idv_late_seeds");
    field = kernel(@"idv_late_field");
    share = kernel(@"idv_late_share");
    show = kernel(@"idv_late_show");
    fit = kernel(@"idv_late_fit");
    for (int i = 0; i < 4; ++i) {
      auto p = [MTLRenderPipelineDescriptor new];
      p.vertexFunction = [library newFunctionWithName:@"vs_present_quad"];
      p.fragmentFunction = [library newFunctionWithName:@"idv_late_keep"];
      p.colorAttachments[0].pixelFormat = p.colorAttachments[1].pixelFormat = formats[i];
      p.colorAttachments[0].writeMask = MTLColorWriteMaskAlpha;
      keep[i] = p.vertexFunction ? [device newRenderPipelineStateWithDescriptor:p error:nil] : nil;
    }
    return make(none, 1, 1, MTLPixelFormatRG16Float, MTLTextureUsageShaderWrite) && good && able(device);
  }
  static bool able(id<MTLDevice> d) { return [d supportsFamily:MTLGPUFamilyApple7]; }

  bool finished(Kept &f, NSUInteger w, NSUInteger h, MTLPixelFormat format) { // The picture as the display gets it.
    return make(f.shown, w, h, format, MTLTextureUsageRenderTarget | MTLTextureUsageShaderWrite);
  }

  // The distances and the motion of things, as the warp needs them.
  static NSUInteger step(const Kept &f, id<MTLTexture> depth) { return (depth.width > 2100 ? 2 : 1)*(f.ease ? 2 : 1); }
  bool room(Kept &f, id<MTLTexture> depth, id<MTLTexture> motion) {
    const NSUInteger w = depth.width/step(f, depth), h = depth.height/step(f, depth);
    f.moves = motion && motion.width == depth.width && motion.height == depth.height;
    return make(f.depth, w, h, MTLPixelFormatR16Float, MTLTextureUsageShaderWrite) &&
           make(lampMap, (w+7)/8, (h+7)/8, MTLPixelFormatR16Float, MTLTextureUsageShaderWrite) &&
           make(glowMap, (w+7)/8, (h+7)/8, MTLPixelFormatR16Float, MTLTextureUsageShaderWrite) &&
           make(f.blocks, (w+3)/4, (h+3)/4, MTLPixelFormatRGBA16Uint, MTLTextureUsageShaderWrite) &&
           (!f.moves || make(f.motion, w, h, MTLPixelFormatRG16Float, MTLTextureUsageShaderWrite));
  }
  void measure(id<MTLComputeCommandEncoder> e, const Kept &f, id<MTLTexture> depth, id<MTLTexture> motion, id<MTLTexture> color) {
    const NSUInteger step = Warper::step(f, depth), w = f.depth.width, h = f.depth.height;
    const float law[4] = {float(f.now.a), float(f.now.b), float(step), 0};
    [e setBytes:law length:sizeof law atIndex:0];
    [e setTexture:depth atIndex:0];
    [e setTexture:lampMap atIndex:1];
    [e setTexture:color atIndex:3];
    run(e, lamps, lampMap.width, lampMap.height);
    [e setTexture:lampMap atIndex:0];
    [e setTexture:glowMap atIndex:1];
    run(e, glow, glowMap.width, glowMap.height);
    [e setTexture:depth atIndex:0];
    [e setTexture:f.depth atIndex:1];
    [e setTexture:glowMap atIndex:2];
    run(e, depths, w, h);
    if (f.moves) {
      [e setTexture:motion atIndex:1];
      [e setTexture:f.motion atIndex:2];
      run(e, moves, w, h);
    }
    [e setTexture:f.depth atIndex:0];
    [e setTexture:f.blocks atIndex:1];
    run(e, blocks, (w+3)/4, (h+3)/4);
  }

  // The back buffer without the interface, and the depth. Both are the program's: `wait` and `update` are DXMT's fences.
  template<class Wait, class Update>
  bool capture(id<MTLCommandBuffer> b, Kept &f, id<MTLTexture> color, id<MTLTexture> depth, id<MTLTexture> motion, Wait &&wait, Update &&update) {
    const auto format = std::find(std::begin(formats), std::end(formats), color.pixelFormat);
    if (format == std::end(formats) || !keep[format-formats] || f.now.b == 0) return false;
    if (!room(f, depth, motion) || !make(scene, color.width, color.height, color.pixelFormat, MTLTextureUsageRenderTarget) || !shareRoom(f, color)) return false;
    auto e = [b computeCommandEncoder];
    e.label = @"late camera: depth";
    wait(e);
    measure(e, f, depth, motion, color);
    update(e); // Nothing of the next pass depends on this one, so it has to say itself when the depth has been read.
    [e endEncoding];
    auto p = [MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture = color;
    p.colorAttachments[0].loadAction = MTLLoadActionLoad;
    p.colorAttachments[0].storeAction = MTLStoreActionStore;
    p.colorAttachments[1].texture = scene;
    p.colorAttachments[1].loadAction = MTLLoadActionDontCare;
    p.colorAttachments[1].storeAction = MTLStoreActionStore;
    auto r = [b renderCommandEncoderWithDescriptor:p];
    r.label = @"late camera: scene without interface";
    wait(r);
    [r setRenderPipelineState:keep[format-formats]];
    [r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    update(r);
    [r endEncoding];
    return true;
  }

  // DXMT has counted on a step that is left out: its fences go on all the same.
  template<class Wait, class Update>
  static void pass(id<MTLCommandBuffer> b, Wait &&wait, Update &&update) {
    auto e = [b computeCommandEncoder];
    wait(e);
    update(e);
    [e endEncoding];
  }

  template<class Wait, class Update>
  bool finish(id<MTLCommandBuffer> b, Kept &f, id<MTLTexture> back, Wait &&wait, Update &&update) {
    if (!shareRoom(f, back) || scene.width != back.width || scene.height != back.height) return pass(b, wait, update), false;
    auto e = [b computeCommandEncoder];
    e.label = @"late camera: share of the scene";
    wait(e);
    mix(e, f, scene, back);
    update(e);
    [e endEncoding];
    return true;
  }

  bool shareRoom(Kept &f, id<MTLTexture> back) {
    return make(f.mixed, back.width, back.height, MTLPixelFormatRGBA8Unorm, MTLTextureUsageShaderWrite) &&
           make(f.clean, back.width, back.height, MTLPixelFormatR8Unorm, MTLTextureUsageShaderWrite);
  }
  void mix(id<MTLComputeCommandEncoder> e, const Kept &f, id<MTLTexture> bare, id<MTLTexture> back) {
    auto linear = [](id<MTLTexture> t) { return uint32_t(t.pixelFormat == MTLPixelFormatRGBA8Unorm_sRGB || t.pixelFormat == MTLPixelFormatBGRA8Unorm_sRGB); }; // It reads as linear light then.
    const uint32_t light = linear(bare) | linear(back) << 1;
    [e setBytes:&light length:sizeof light atIndex:0];
    [e setTexture:bare atIndex:0];
    [e setTexture:back atIndex:1];
    [e setTexture:f.mixed atIndex:2];
    [e setTexture:f.clean atIndex:3];
    run(e, share, back.width, back.height);
  }

  void plain(id<MTLCommandBuffer> b, const Kept &f, id<MTLTexture> out) {
    if (same(f.shown, out.width, out.height, out.pixelFormat)) {
      auto e = [b blitCommandEncoder];
      [e copyFromTexture:f.shown toTexture:out];
      [e endEncoding];
      return;
    }
    auto e = [b computeCommandEncoder];
    [e setTexture:f.shown atIndex:0];
    [e setTexture:out atIndex:1];
    run(e, fit, out.width, out.height);
    [e endEncoding];
  }

  // The frame seen from another camera, `k` frames later for what moves by itself. False: no memory, nothing is drawn.
  bool warp(id<MTLCommandBuffer> b, const Kept &f, const View &camera, double k, id<MTLTexture> out) {
    const NSUInteger w = f.depth.width, h = f.depth.height, tw = (w+7)/8, th = (h+7)/8, bw = f.blocks.width, bh = f.blocks.height;
    for (id<MTLBuffer> __strong *t : {&near, &far}) if (!*t || (*t).length < tw*th*4) *t = [device newBufferWithLength:tw*th*4 options:MTLResourceStorageModePrivate];
    if (!near || !far || !make(seedMap, tw, th, MTLPixelFormatRGBA16Float, MTLTextureUsageShaderWrite) ||
        !make(fieldMap, w, h, MTLPixelFormatRGBA16Float, MTLTextureUsageShaderWrite)) return false;
    WarpUniforms u{Map::between(f.now, camera, w, h), Map::between(camera, f.now, w, h), {float(w), float(h)}, {float(out.width)/w, float(out.height)/h},
                   float(k), 3, {uint32_t(tw), uint32_t(th)}, {uint32_t(bw), uint32_t(bh)}, f.moves, f.light, f.ease, {}};
    auto e = [b computeCommandEncoder];
    e.label = @"late camera";
    [e setBytes:&u length:sizeof u atIndex:0];
    [e setBuffer:near offset:0 atIndex:1];
    [e setBuffer:far offset:0 atIndex:2];
    [e setTexture:f.depth atIndex:0];
    [e setTexture:f.moves ? f.motion : none atIndex:1];
    [e setTexture:f.blocks atIndex:2];
    [e setTexture:seedMap atIndex:3];
    run(e, clear, tw*th, 1);
    run(e, splat, bw, bh);
    run(e, seeds, tw, th);
    [e setTexture:fieldMap atIndex:4];
    run(e, field, w, h);
    [e setTexture:f.shown atIndex:0];
    [e setTexture:f.mixed atIndex:1];
    [e setTexture:f.clean atIndex:2];
    [e setTexture:f.depth atIndex:3];
    [e setTexture:fieldMap atIndex:4];
    [e setTexture:out atIndex:5];
    run(e, show, out.width, out.height);
    [e endEncoding];
    return true;
  }
};

} // namespace dxmt::late
