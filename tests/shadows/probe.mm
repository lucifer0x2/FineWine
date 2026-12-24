// Draws the shadows of a made-up figure offscreen, with the tracer and the shaders of the renderer, and compares them with
// the same scene worked out on the CPU: a ground, sometimes a wall in front, boxes for figures. probe SHADERS NAME=VALUE...
// Prints numbers that tests/check-identityv-shadows.py judges. No window, no Wine.
#import <Metal/Metal.h>
#include "scene.hpp"
#include <cstdio>
#include <map>
#include <string>
extern "C" {
#include "scene_tracer.h"
}
// The scene itself is drawn as a game would. Then: counts the normals that are no numbers, and those that are 0, wherever something stands.
static const char *normals = R"(
struct ProbePlace { float4 clip [[position]]; };
vertex ProbePlace probe_scene(uint id [[vertex_id]], const device packed_float4 *clip [[buffer(0)]]) { return {float4(clip[id])}; }
fragment void probe_leave_out(ProbePlace in [[stage_in]], constant uint2 &c [[buffer(0)]]) { // `c`: percent that stay, and the width.
  const uint i = uint(in.clip.y)*c.y + uint(in.clip.x);
  if ((i*2654435761u >> 16)%100 >= c.x) discard_fragment();
}
kernel void probe_normals(uint2 at [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], device atomic_uint *count [[buffer(1)]], depth2d<float, access::read> depth [[texture(0)]]) {
  const float2 size(depth.get_width(), depth.get_height());
  if (!(depth.read(at) < 1)) return;
  const float3 n = traceNormal(depth, f, int2(at), size, traceRead(depth, f, int2(at), size));
  const uint3 bits = as_type<uint3>(n) & 0x7fffffffu;
  atomic_fetch_add_explicit(count + (any(bits >= 0x7f800000u) ? 0 : all(bits == 0) ? 1 : 2), 1, memory_order_relaxed);
})";
int main(int count, char **args) { @autoreleasepool {
  std::map<std::string, float> o;
  for (int i = 2; i < count; ++i) { std::string s = args[i]; o[s.substr(0, s.find('='))] = std::strtof(s.c_str()+s.find('=')+1, nullptr); }
  const auto get = [&](const char *name, float other) { return o.count(name) ? o[name] : other; };
  const int W = int(get("width", 660)), H = W*2/3, w = W*10/11, h = H*10/11; // The scene is larger than the picture, as in the game.
  const bool usual = W == 660;                                             // Other sizes only show whether anything is done.
  const float metre = get("metre", 10), near = get("near", .1f)*metre, far = 400*metre, fx = 1.2f, fy = fx*W/H;
  const V eye = {0, 2, -5}, forward = unit({0, -.25f, 1}), right = unit(cross({0, 1, 0}, forward)), up = cross(forward, right), sun = unit({get("sunx", -.6f), .7f, get("sunz", .2f)});
  const float a = get("endless", 0) ? 1 : far/(far-near), b = -near*a;

  // Everything is in metres here. The tracer gets the game's units.
  const Stage stage = arrange(get, sun);
  const auto &[walls, figures, one, bodies, x, z] = stage;

  std::vector<float> depth(W*H);
  std::vector<int> kind(W*H), part(W*H); // 0 sky, 1 ground, 2 wall, 3 figure, and which part of it.
  std::vector<V> place(W*H);
  for (int i = 0; usual && i < W*H; ++i) {
    const V d = forward + right*(((i%W+.5f)/W*2-1)/fx) + up*((1-(i/W+.5f)/H*2)/fy);
    float t = d.y < 0 ? -eye.y/d.y : INFINITY;
    kind[i] = d.y < 0;
    for (auto &c : walls) if (float s = hit(c, eye, d); s < t) t = s, kind[i] = 2;
    for (size_t k = 0; k < figures.size(); ++k) if (float s = hit(figures[k], eye, d, k >= bodies); s < t) t = s, kind[i] = 3, part[i] = int(k%3);
    if (get("dissolve", 0) && kind[i] == 3 && (i*2654435761u >> 16)%100 >= get("dissolve", 0)) { // Pixels that are left out.
      t = -eye.y/d.y, kind[i] = d.y < 0;
      if (!kind[i]) t = INFINITY;
    }
    if (t > far/metre) kind[i] = 0;
    depth[i] = kind[i] ? a + b/(t*metre) : 1;
    place[i] = eye + d*t;
  }

  id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
  id<MTLCommandQueue> queue = [dev newCommandQueue];
  NSError *error = nil;
  NSString *source = [@"#include <metal_stdlib>\nusing namespace metal;\n" stringByAppendingString:[NSString stringWithContentsOfFile:@(args[1]) encoding:NSUTF8StringEncoding error:nil]];
  id<MTLLibrary> library = [dev newLibraryWithSource:[source stringByAppendingString:@(normals)] options:nil error:&error];
  if (!library) { fprintf(stderr, "%s\n", error.localizedDescription.UTF8String); return 1; }
  FWSceneTracer *tracer = fw_tracer_create(dev, library);
  if (!tracer) { puts("no rays"); return 0; }

  const auto texture = [&](MTLPixelFormat format, int tw, int th) {
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:tw height:th mipmapped:NO];
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    d.storageMode = MTLStorageModePrivate;
    return [dev newTextureWithDescriptor:d];
  };
  id<MTLTexture> z32 = texture(MTLPixelFormatDepth32Float, W, H), color = texture(MTLPixelFormatRGBA8Unorm, w, h);
  id<MTLBuffer> picture = [dev newBufferWithLength:w*h*4 options:0];
  const auto clips = [&](const std::vector<V> &corners, std::vector<float> &clip) { // As the game's vertex shader leaves them.
    for (V at : corners) {
      const V e = (at-eye)*metre;
      const float t = dot(e, forward);
      for (float v : {dot(e, right)*fx, dot(e, up)*fy, a*t + b, t}) clip.push_back(v);
    }
  };
  auto *pixel = static_cast<uint8_t *>(picture.contents);
  const auto within = [&](int i) { return int((i/w+.5f)*H/h)*W + int((i%w+.5f)*W/w); }; // The pixel of the scene that this one shows.
  // The scene is of one color and the figures are darker, each part another. `fog`: how much of all that comes through, `glow`: a lamp in the fog
  // beside the head, `smoke`: a disk of it, that many metres wide, right in front of the figure. Neither is in the depth.
  const auto paint = [&](float fog, float smoke) {
    const V middle = V{x, .85f, z} - eye;
    const float t = dot(middle, forward), cx = dot(middle, right)/t*fx, cy = dot(middle, up)/t*fy, wide = smoke/t*fx;
    for (int i = 0; i < w*h; ++i) {
      const bool body = kind[within(i)] == 3;
      const float u = (i%w+.5f)/w*2-1, v = 1-(i/w+.5f)/h*2, light = 200*get("glow", 0)*std::exp(-20*std::hypot(u-cx-.05f, (v-cy-.2f)*h/w));
      for (int k = 0; k < 3; ++k) {
        float c = o.count("red") ? (k ? 20 : 200) : get("bright", 128);
        if (body) c = std::max(0.f, c - get("darker", 50) - 15*part[within(i)]);
        c = fog*c + (1-fog)*150 + light;
        if (kind[within(i)] == 2 && o.count("post")) c = 40; // A wall in front of the fog.
        if (smoke > 0) c = c + (150-c)*std::clamp(3*(1 - std::hypot(u-cx, (v-cy)*h/w)/wide), 0.f, 1.f);
        c += get("grain", 0)*(((i*2654435761u ^ i*7919u) >> 12)%1000/500.f - 1); // Of a film, up to so many levels.
        pixel[4*i+k] = uint8_t(std::clamp(c, 0.f, 255.f) + .5f);
      }
      pixel[4*i+3] = 77;
    }
  };
  id<MTLBuffer> earlier = [dev newBufferWithLength:w*h*4 options:0]; // What the frames before show: neither fog nor smoke.
  paint(1, 0);
  memcpy(earlier.contents, pixel, w*h*4);
  paint(get("fog", 1), get("smoke", 0));
  const std::vector<uint8_t> before(pixel, pixel + w*h*4);

  static struct fw_tracer_begin f;
  static struct fw_shadow_frame g;
  f.color = (uint64_t)color, f.depth = (uint64_t)z32;
  const V r = right*(1/fx), u = up*(1/fy);
  const float camera[16] = {eye.x*metre, eye.y*metre, eye.z*metre, metre, forward.x, forward.y, forward.z, a, r.x, r.y, r.z, b, u.x, u.y, u.z, 1};
  std::copy(camera, camera+16, f.camera);
  f.sun[0] = sun.x, f.sun[1] = sun.y, f.sun[2] = sun.z;
  f.softness = .02f;
  f.up = 1, f.rise = get("rise", 1);
  g.strength = get("strength", .5f), g.contact = get("contact", 0), g.self = get("own", 0), g.split = get("split", 0), g.rays = get("rays", 4);
  const bool small = get("short", 0), plain = get("plain", 0);
  for (size_t n = 0; n < figures.size(); ++n) {
    if (n >= bodies && get("outline", 0) < 2) break; // 1: nobody says that there is one
    auto &c = figures[n];
    std::vector<uint32_t> index;
    std::vector<float> clip(3*4, 7); // The draw's positions begin later in the buffer.
    const uint32_t least = plain ? 0 : 40; // The smallest index.
    for (size_t k = 0; k < c.corners.size(); ++k) index.push_back(least + uint32_t(k));
    clips(c.corners, clip);
    const uint32_t vertices = uint32_t(index.size());
    // Behind the positions lie those of something else: a large sheet over the figure. An index that the game has changed
    // since its draw leads there (1), or in front of them (2). 3: the same corner three times, which is no triangle either way.
    clips({V{-3, 2.5f, -1}, V{3, 2.5f, -1}, V{0, 2.5f, 5}}, clip);
    if (const int bad = int(get("bad", 0)); bad && !n) for (uint32_t k = 0; k < 3; ++k) index[index.size()-3+k] = bad == 1 ? least+vertices+k : bad == 2 ? least-1-k : least;
    std::vector<uint16_t> narrow(index.begin(), index.end());
    id<MTLBuffer> positions = [dev newBufferWithBytes:clip.data() length:clip.size()*4 options:0];
    id<MTLBuffer> indices = small ? [dev newBufferWithBytes:narrow.data() length:narrow.size()*2 options:0] : [dev newBufferWithBytes:index.data() length:index.size()*4 options:0];
    f.caster[f.casters++] = {(uint64_t)positions, 48, plain ? 0 : (uint64_t)indices, 0, uint32_t(index.size()), least, vertices, get("named", 0) ? get("named", 0) > 1 ? 9 : 1 + uint32_t(n >= one) : 0, uint32_t(n+1), uint16_t(small ? 2 : 4), n >= bodies, n < get("drawn", 0)};
  }
  if (const int more = int(get("large", 0))) { // An outline of that many corners more than one caster may have.
    std::vector<uint32_t> index(FW_TRACER_CORNERS + more, 40);
    f.caster[f.casters] = f.caster[0];
    f.caster[f.casters].index = (uint64_t)[dev newBufferWithBytes:index.data() length:index.size()*4 options:0], f.caster[f.casters].index_bytes = 4;
    f.caster[f.casters].indices = uint32_t(index.size()), f.caster[f.casters].id = 99, f.caster[f.casters++].outline = 1;
  }

  if (get("block", 0) > 1) { // In a space of its own: half the size, somewhere else.
    std::vector<float> corners;
    for (V at : mesh(walls[0]).corners) for (float v : {at.x*metre/2 - 5, at.y*metre/2 + 3, at.z*metre/2}) corners.push_back(v);
    MTLAccelerationStructureTriangleGeometryDescriptor *g = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
    g.vertexBuffer = [dev newBufferWithBytes:corners.data() length:corners.size()*4 options:0];
    g.vertexStride = 12, g.vertexFormat = MTLAttributeFormatFloat3, g.triangleCount = corners.size()/9;
    MTLPrimitiveAccelerationStructureDescriptor *d = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
    d.geometryDescriptors = @[ g ];
    const MTLAccelerationStructureSizes sizes = [dev accelerationStructureSizesWithDescriptor:d];
    struct fw_tracer_scenery s = {[dev newAccelerationStructureWithSize:sizes.accelerationStructureSize], {2, 0, 0, 0, 2, 0, 0, 0, 2, 10, -6, 0}, 7};
    id<MTLCommandBuffer> c = [queue commandBuffer];
    id<MTLAccelerationStructureCommandEncoder> e = [c accelerationStructureCommandEncoder];
    [e buildAccelerationStructure:s.structure descriptor:d scratchBuffer:[dev newBufferWithLength:sizes.buildScratchBufferSize options:MTLResourceStorageModePrivate] scratchBufferOffset:0];
    [e endEncoding];
    [c commit];
    fw_tracer_scenery(tracer, &s, 1);
    f.top = 1;
  }

  const auto drawScene = [&](id<MTLCommandBuffer> c) {
    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.depthAttachment.texture = z32;
    pass.depthAttachment.loadAction = MTLLoadActionClear;
    pass.depthAttachment.storeAction = MTLStoreActionStore;
    MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
    d.vertexFunction = [library newFunctionWithName:@"probe_scene"];
    d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    id<MTLRenderPipelineState> whole = [dev newRenderPipelineStateWithDescriptor:d error:nil];
    d.fragmentFunction = [library newFunctionWithName:@"probe_leave_out"];
    id<MTLRenderPipelineState> parts = [dev newRenderPipelineStateWithDescriptor:d error:nil];
    MTLDepthStencilDescriptor *test = [[MTLDepthStencilDescriptor alloc] init];
    test.depthCompareFunction = MTLCompareFunctionLessEqual, test.depthWriteEnabled = YES;
    id<MTLRenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:pass];
    [e setDepthStencilState:[dev newDepthStencilStateWithDescriptor:test]];
    const uint32_t stay[2] = {uint32_t(get("dissolve", 100)), uint32_t(W)};
    [e setFragmentBytes:stay length:8 atIndex:0];
    std::vector<Mesh> all = {mesh({{-300, -1, -300}, {300, 0, 300}})};
    for (auto &c : walls) all.push_back(mesh(c));
    const size_t still = all.size();
    all.insert(all.end(), figures.begin(), figures.end());
    for (size_t k = 0; k < all.size(); ++k) {
      std::vector<float> clip;
      clips(all[k].corners, clip);
      [e setRenderPipelineState:k < still || stay[0] == 100 ? whole : parts];
      [e setCullMode:MTLCullModeNone];
      if (k >= still + bodies) { // A hull shows its back faces only.
        std::vector<float> back;
        for (size_t t = 0; t < all[k].corners.size(); t += 3) {
          const V *q = &all[k].corners[t], middle = (all[k].around.lo + all[k].around.hi)*.5f;
          V n = cross(q[1]-q[0], q[2]-q[0]);
          if (dot(n, q[0]-middle) < 0) n = n*-1;
          if (dot(n, q[0]-eye) > 0) back.insert(back.end(), clip.begin()+4*t, clip.begin()+4*t+12);
        }
        clip = back;
      }
      if (clip.empty()) continue;
      [e setVertexBuffer:[dev newBufferWithBytes:clip.data() length:clip.size()*4 options:0] offset:0 atIndex:0];
      [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:clip.size()/4];
    }
    [e endEncoding];
  };

  // While the pipelines compile, nothing may happen to the picture.
  int state = 0, waits = 0;
  for (; !state && waits < (usual ? 5000 : 300); ++waits) {
    @autoreleasepool {
      id<MTLCommandBuffer> early = [queue commandBuffer];
      state = fw_tracer_encode(tracer, early, &f);
      if (state > 0) state = fw_shadow_encode(tracer, early, &g);
      if (!f.casters) break;
      usleep(1000);
    }
  }
  id<MTLCommandBuffer> commands = nil;
  id<MTLBlitCommandEncoder> blit = nil;
  const int steps = int(get("steps", 0)); // So many frames before it.
  for (int k = 0; k <= steps; ++k) {
    commands = [queue commandBuffer];
    blit = [commands blitCommandEncoder];
    [blit copyFromBuffer:k < steps ? earlier : picture sourceOffset:0 sourceBytesPerRow:w*4 sourceBytesPerImage:w*h*4 sourceSize:MTLSizeMake(w, h, 1) toTexture:color destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit endEncoding];
    drawScene(commands);
    f.fresh = k == 0;
    if (k == steps) break;
    fw_tracer_encode(tracer, commands, &f);
    [commands commit];
  }
  const int done = fw_tracer_encode(tracer, commands, &f) && fw_shadow_encode(tracer, commands, &g);
  blit = [commands blitCommandEncoder];
  [blit copyFromTexture:color sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1) toBuffer:picture destinationOffset:0 destinationBytesPerRow:w*4 destinationBytesPerImage:w*h*4];
  [blit endEncoding];
  [commands commit];
  [commands waitUntilCompleted];

  if (!usual) return printf("done=%d alpha=0 error=0\n", done), 0;

  // The same scene with posts one pixel wide in front of the sky, and a picture one pixel wide, for the normals alone.
  unsigned poor = 0, none = 0;
  if (const auto *traced = fw_tracer_frame(tracer)) {
    for (int i = 0; i < W*H; ++i) if (i%W%50 == 7 && !kind[i]) depth[i] = a + b/(6*metre);
    id<MTLBuffer> counts = [dev newBufferWithLength:12 options:0];
    id<MTLTexture> line = texture(MTLPixelFormatDepth32Float, 1, H), posts = texture(MTLPixelFormatDepth32Float, W, H);
    id<MTLBuffer> lines = [dev newBufferWithBytes:depth.data() length:W*H*4 options:0];
    id<MTLCommandBuffer> c = [queue commandBuffer];
    blit = [c blitCommandEncoder];
    [blit copyFromBuffer:lines sourceOffset:0 sourceBytesPerRow:W*4 sourceBytesPerImage:W*H*4 sourceSize:MTLSizeMake(W, H, 1) toTexture:posts destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit copyFromBuffer:lines sourceOffset:0 sourceBytesPerRow:W*4 sourceBytesPerImage:W*H*4 sourceSize:MTLSizeMake(1, H, 1) toTexture:line destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit endEncoding];
    id<MTLComputeCommandEncoder> e = [c computeCommandEncoder];
    [e setComputePipelineState:[dev newComputePipelineStateWithFunction:[library newFunctionWithName:@"probe_normals"] error:nil]];
    [e setBytes:&traced->constants length:sizeof(traced->constants) atIndex:0];
    [e setBuffer:counts offset:0 atIndex:1];
    for (id<MTLTexture> image in @[ posts, line ]) {
      [e setTexture:image atIndex:0];
      [e dispatchThreads:MTLSizeMake(image.width, image.height, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
    }
    [e endEncoding];
    [c commit];
    [c waitUntilCompleted];
    poor = static_cast<unsigned *>(counts.contents)[0], none = static_cast<unsigned *>(counts.contents)[1];
  }

  // The shadows are switched off while others go on, and on again.
  const auto held = dev.currentAllocatedSize;
  fw_tracer_drop(tracer, 0);
  const double freed = (double(held) - double(dev.currentAllocatedSize))/1048576;
  int again = 0;
  for (int i = 0; done > 0 && !again && i < 5000; ++i) {
    @autoreleasepool {
      id<MTLCommandBuffer> c = [queue commandBuffer];
      again = fw_tracer_encode(tracer, c, &f) > 0 && fw_shadow_encode(tracer, c, &g) > 0;
      [c commit];
      [c waitUntilCompleted];
      usleep(1000);
    }
  }

  // Nobody asks for the structure with the scenery any more.
  const bool top = [tracer valueForKey:@"top"] != nil;
  f.top = 0;
  for (int i = 0; top && i < 31; ++i) { @autoreleasepool { id<MTLCommandBuffer> c = [queue commandBuffer]; fw_tracer_encode(tracer, c, &f); [c commit]; [c waitUntilCompleted]; } }
  const bool kept = [tracer valueForKey:@"top"] != nil;

  uint64_t sum = 1469598103934665603u;
  for (int i = 0; i < w*h*4; ++i) sum = (sum ^ pixel[i])*1099511628211u;

  // The truth for every pixel of the picture whose place is plain ground: is the middle of the sun behind a figure?
  int most = 0, changed = 0, alpha = 0, wrong = 0, shaded = 0, lit = 0, figure = 0, leftHalf = 0;
  int bright = 0, selfShaded = 0, selfWrong = 0;
  double dark = 0, feet = 0, selfDark = 0;
  int atFeet = 0;
  for (int i = 0; i < w*h; ++i) {
    const bool differs = memcmp(pixel+4*i, before.data()+4*i, 3);
    for (int k = 0; k < 3; ++k) most = std::max(most, std::abs(pixel[4*i+k] - before[4*i+k]));
    changed += differs, alpha += pixel[4*i+3] != 77, leftHalf += differs && i%w < w/2;
    const int s = within(i);
    if (kind[s] == 3) {
      figure += std::abs(pixel[4*i]-before[4*i]) > 3;
      const V d = unit(place[s]-eye);
      V n = {0, 1, 0}, one;
      float t = INFINITY;
      for (size_t k = 0; k < bodies; ++k) if (float q = hit(figures[k], eye, d, false, &one); q < t) t = q, n = one;
      if (dot(n, d) > 0) n = n*-1;
      if (dot(n, sun) < .55f) continue; // What turns away from the sun is dark by itself.
      bool behind = false, edge = false;
      for (size_t k = 0; k < bodies; ++k) {
        const V side = unit(cross(sun, {0, 1, 0}))*.02f, high = {0, .02f, 0}, from = place[s] + n*.001f;
        const auto blocked = [&](V p) { const float q = hit(figures[k], p, sun); return q > .1f && q < 1e8f; };
        const bool here = blocked(from);
        const float close = hit(figures[k], from, sun); // Between 3 and 10 centimetres a shadow comes in slowly.
        edge |= close > .02f && close < .12f;
        behind |= here, edge |= blocked(from+side) != here || blocked(from-side) != here || blocked(from+high) != here || blocked(from-high) != here;
      }
      if (edge) continue; // Soft there.
      const double share = 1 - double(pixel[4*i])/before[4*i];
      ++bright, selfShaded += behind, selfWrong += behind != (share > .2*get("own", 0));
      if (behind) selfDark += share;
    }
    if (kind[s] != 1) continue;
    bool behind = false;
    for (size_t k = size_t(get("drawn", 0)); k < bodies; ++k) behind |= hit(figures[k], place[s], sun) < 1e8f;
    const double share = 1 - double(pixel[4*i])/before[4*i];
    const V away = {place[s].x-x, 0, place[s].z-z};
    if (const float d = std::sqrt(dot(away, away)); d < .35f && !behind) feet += share, ++atFeet;
    if (std::sqrt(dot(place[s]-eye, place[s]-eye)) > 9) continue;
    if (behind) ++shaded, dark += share;
    else ++lit;
    wrong += behind != (share > .5*get("strength", .5f)*.8f);
  }
  printf("state=%d waits=%d done=%d most=%d changed=%d alpha=%d left=%d figure=%d shaded=%d lit=%d wrong=%.5f dark=%.4f feet=%.4f bright=%d selfshaded=%d selfwrong=%.5f selfdark=%.4f poor=%u none=%u freed=%.2f again=%d top=%d kept=%d sum=%016llx error=%d\n", state, waits, done, most, changed, alpha, leftHalf, figure,
      shaded, lit, double(wrong)/std::max(1, shaded+lit), shaded ? dark/shaded : 0, atFeet ? feet/atFeet : 0, bright, selfShaded, double(selfWrong)/std::max(1, bright), selfShaded ? selfDark/selfShaded : 0, poor, none, freed, again, top, kept, sum, commands.error != nil);
} }
