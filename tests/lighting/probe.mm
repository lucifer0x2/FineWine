// Draws reflections, lamp light and light shafts of a made-up yard offscreen, with the tracer and the shaders of the renderer:
// a floor, a wall, a lamp beside it, a figure before the wall, perhaps one hidden behind it. probe SHADERS NAME=VALUE...
// Prints numbers that tests/check-identityv-lighting.py judges. No window, no Wine.
#include "proxy.h"
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
extern "C" {
#include "light_tracer.h"
#include "scenery.h"
}
struct V { float x, y, z; };
static V operator+(V a, V b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
static V operator-(V a, V b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
static V operator*(V a, float s) { return {a.x*s, a.y*s, a.z*s}; }
static float dot(V a, V b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static V cross(V a, V b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
static V unit(V a) { return a*(1/std::sqrt(dot(a, a))); }
enum Kind { Floor, Wall, Lamp, Figure, Hidden, Kinds };
struct Box { V lo, hi; Kind kind; uint8_t color[3]; };
static float hit(const Box &b, V o, V d) { // Distance along the ray, or infinity.
  float near = 1e-4f, far = 1e9f;
  for (int k = 0; k < 3; ++k) {
    const float i = 1/(&d.x)[k], s = ((&b.lo.x)[k]-(&o.x)[k])*i, t = ((&b.hi.x)[k]-(&o.x)[k])*i;
    near = std::max(near, std::min(s, t)), far = std::min(far, std::max(s, t));
  }
  return near <= far ? near : INFINITY;
}

// The clip positions of a box, or of a strip of the floor in 64x64 squares.
static std::vector<V> corners(const Box &box, bool fine) {
  std::vector<V> out;
  if (fine) for (int j = 0; j < 64; ++j) for (int i = 0; i < 64; ++i) for (int v : {0, 1, 2, 2, 1, 3})
    out.push_back({box.lo.x + (box.hi.x-box.lo.x)*(i + (v & 1))/64, box.hi.y, box.lo.z + (box.hi.z-box.lo.z)*(j + (v >> 1))/64});
  else for (int k = 0; k < 6; ++k) for (int v : {0, 1, 2, 2, 1, 3}) {
    const int s = k%3, p = (s+1)%3, q = (s+2)%3;
    V at;
    (&at.x)[s] = k < 3 ? (&box.lo.x)[s] : (&box.hi.x)[s], (&at.x)[p] = v & 1 ? (&box.hi.x)[p] : (&box.lo.x)[p], (&at.x)[q] = v & 2 ? (&box.hi.x)[q] : (&box.lo.x)[q];
    out.push_back(at);
  }
  return out;
}

int main(int count, char **args) { @autoreleasepool {
  std::map<std::string, float> o;
  for (int i = 2; i < count; ++i) { std::string s = args[i]; o[s.substr(0, s.find('='))] = std::strtof(s.c_str()+s.find('=')+1, nullptr); }
  const auto get = [&](const char *name, float other) { return o.count(name) ? o[name] : other; };
  const float away = get("away", 0), shift = away ? away - 6 : 0; // How far the figure is, with lamp and wall. Then all is as large as in the game.
  const int small = int(get("small", 0)); // 1: everything is, 2: only the picture, so that the tracer has something to trace.
  const int W = away ? 1663 : small == 1 ? 96 : 660, H = away ? 1043 : small == 1 ? 54 : 440, w = away ? 1512 : small == 1 ? 88 : small ? 96 : 600, h = away ? 949 : small == 1 ? 50 : small ? 54 : 400; // The scene is larger than the picture, as in the game.
  const float metre = 10, near = .1f*metre, far = 400*metre, fx = 1.1f, fy = fx*H/W, a = far/(far-near), b = -near*a;
  const V eye{0, 1.9f, -5}, forward = unit({0, -.22f, 1}), right = unit(cross({0, 1, 0}, forward)), up = cross(forward, right);
  id<MTLDevice> gpu = MTLCreateSystemDefaultDevice(), device = between([FailingDevice class], gpu);
  NSError *error = nil;
  NSString *source = [NSString stringWithContentsOfFile:@(args[1]) encoding:NSUTF8StringEncoding error:&error];
  if (get("nofunc", 0)) source = [source stringByReplacingOccurrencesOfString:@"void scenery_check(" withString:@"void nothing("]; // The scenery's pipelines cannot be made.
  id<MTLLibrary> library = source ? [gpu newLibraryWithSource:[@"#include <metal_stdlib>\nusing namespace metal;\n" stringByAppendingString:source] options:nil error:&error] : nil;
  if (!library) return fprintf(stderr, "%s\n", error.localizedDescription.UTF8String), 1;
  if (![gpu supportsFamily:MTLGPUFamilyApple9]) return puts("no rays"), 0;

  std::vector<Box> boxes = {{{-12, -.2f, -8}, {12, 0, away ? 80.f : 20.f}, Floor, {70, 60, 55}}, {{-1.5f, 0, 3 + shift}, {2, 2.6f, 3.3f + shift}, Wall, {100, 80, 80}}};
  // `back`: the lamp shines from behind the wall over it, onto the floor beside it, past the hidden figure.
  const V lamp = get("back", 0) ? V{0, 3.2f, 5} : V{away ? 1.6f : 2.75f, 1.75f, (away ? 1.2f : 1.75f) + shift}, half = away > 12 ? V{.25f, .25f, .25f} : V{.15f, .15f, .15f};
  if (get("lamp", 1)) boxes.push_back({lamp - half, lamp + half, Lamp, {255, uint8_t(get("red", 0) ? 40 : 225), uint8_t(get("red", 0) ? 30 : 140)}});
  if (get("fence", 0)) boxes.push_back({{1.2f, 0, -1}, {1.3f, 2.2f, 2.8f}, Wall, {100, 80, 80}}); // between the lamp and most of the floor
  const Box post = {{.9f, 0, 1.2f}, {1.5f, 1.7f, 1.6f}, Wall, {90, 90, 70}}; // Between the lamp and the floor.
  if (get("tiles", 0)) boxes.push_back(post);
  if (get("figure", 1)) boxes.push_back({{-.3f, 0, 1 + shift}, {.3f, 1.7f, 1.4f + shift}, Figure, {60, 90, 200}});
  const float aside = get("peek", 0) ? .4f : 0; // `peek`: a third of it looks out beside the wall.
  const float gap = get("behind", 0); // So many metres behind the front of the wall, a flat face behind a flat one.
  const Box other = gap ? Box{{.6f, .2f, 3 + gap}, {1.6f, 1.7f, 3.25f}, Hidden, {60, 200, 90}} : Box{{-1.5f - aside, 0, 4.2f}, {-.9f - aside, 1.7f, 4.8f}, Hidden, {60, 200, 90}};
  if (get("hidden", 0)) boxes.push_back(other);
  // The picture, its depth, and what each pixel shows. The sky is bright, so that floors have something to show.
  std::vector<uint8_t> picture(4*w*h), shows(w*h, 255);
  const float fog = get("fog", 0); // How much of the figure's color gives way to what is behind it. 1: nobody sees it.
  const auto look = [&](float u, float v, float &z, bool all = true) {
    const V d = forward + right*((2*u-1)*fx) + up*((1-2*v)*fy);
    int best = -1;
    z = INFINITY;
    for (size_t i = 0; i < boxes.size(); ++i) if (const float t = !all && boxes[i].kind == Figure ? INFINITY : hit(boxes[i], eye, d); t < z) z = t, best = int(i);
    return best;
  };
  float z;
  for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
    const int i = look((x+.5f)/w, (y+.5f)/h, z);
    const uint8_t sky[3] = {150, 120, 110}, *c = i < 0 ? sky : boxes[i].color;
    const int behind = i >= 0 && boxes[i].kind == Figure ? look((x+.5f)/w, (y+.5f)/h, z, false) : i;
    const uint8_t *veil = behind < 0 ? sky : boxes[behind].color;
    for (int k = 0; k < 3; ++k) picture[4*(y*w+x)+k] = uint8_t(std::lround(c[k] + (veil[k] - c[k])*(behind == i ? 0 : fog)));
    picture[4*(y*w+x)+3] = 77;
    if (i >= 0) shows[y*w+x] = boxes[i].kind;
  }

  id<MTLCommandQueue> queue = [gpu newCommandQueue];
  MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:get("srgb", 0) ? MTLPixelFormatRGBA8Unorm_sRGB : MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:NO];
  d.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
  id<MTLTexture> color = [gpu newTextureWithDescriptor:d];
  d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:W height:H mipmapped:NO];
  d.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
  d.storageMode = MTLStorageModePrivate;
  id<MTLTexture> target = [gpu newTextureWithDescriptor:d];
  // What DXMT would hand over: clip positions of figures in every frame, and those of the scenery.
  static struct fw_tracer_begin begin;
  static struct fw_scenery_frame scenery;
  static struct fw_light_frame light;
  const float camera[16] = {eye.x*metre, eye.y*metre, eye.z*metre, metre, forward.x, forward.y, forward.z, a, right.x*fx, right.y*fx, right.z*fx, b, up.x*fy, up.y*fy, up.z*fy, 1};
  memcpy(begin.camera, camera, sizeof camera);
  memcpy(scenery.camera, camera, sizeof camera);
  begin.color = (uint64_t)color, begin.depth = scenery.depth = (uint64_t)target, begin.top = 1, begin.up = 1, begin.rise = 1/18.f;
  const V sun = unit({get("sunx", .3f), get("suny", .35f), 1});
  memcpy(begin.sun, &sun, 12), memcpy(light.sun, &sun, 12);
  const auto buffer = [&](const Box &box, bool fine, bool nothing, uint32_t &indices) {
    std::vector<float> clip;
    for (V at : corners(box, fine)) {
      const V r = (at-eye)*metre;
      const float wc = nothing ? NAN : dot(r, forward);
      clip.insert(clip.end(), {dot(r, right)/fx, dot(r, up)/fy, a*wc + b, wc});
    }
    indices = uint32_t(clip.size()/4);
    return (uint64_t)[gpu newBufferWithBytes:clip.data() length:clip.size()*4 options:0];
  };
  { // The depth, drawn from the very same positions, as in the game.
    MTLRenderPipelineDescriptor *r = [MTLRenderPipelineDescriptor new];
    r.vertexFunction = [library newFunctionWithName:@"trace_mark"], r.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    MTLDepthStencilDescriptor *nearer = [MTLDepthStencilDescriptor new];
    nearer.depthCompareFunction = MTLCompareFunctionLess, nearer.depthWriteEnabled = YES;
    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.depthAttachment.texture = target, pass.depthAttachment.loadAction = MTLLoadActionClear, pass.depthAttachment.clearDepth = 1, pass.depthAttachment.storeAction = MTLStoreActionStore;
    id<MTLCommandBuffer> drawing = [queue commandBuffer];
    id<MTLRenderCommandEncoder> e = [drawing renderCommandEncoderWithDescriptor:pass];
    [e setRenderPipelineState:[gpu newRenderPipelineStateWithDescriptor:r error:&error]];
    [e setDepthStencilState:[gpu newDepthStencilStateWithDescriptor:nearer]];
    for (auto &box : boxes) for (int i = 0; i < (box.kind == Floor && get("tiles", 0) ? 11 : 1); ++i) {
      Box part = box;
      const bool strips = box.kind == Floor && get("tiles", 0);
      if (strips) part.lo.x = -12 + i*24/11.f, part.hi.x = part.lo.x + 24/11.f;
      uint32_t n;
      id<MTLBuffer> positions = (id<MTLBuffer>)buffer(part, strips, false, n);
      const struct { uint64_t clip, index; uint32_t first, bytes, base, vertices; } caster = {positions.gpuAddress, 0, 0, 0, 0, n}; // TraceCaster
      [e useResource:positions usage:MTLResourceUsageRead stages:MTLRenderStageVertex];
      [e setVertexBytes:&caster length:sizeof caster atIndex:0];
      [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:n];
    }
    [e endEncoding]; [drawing commit]; [drawing waitUntilCompleted];
  }
  std::vector<struct fw_scenery_draw> draws, late; // `late`: from frame 60 on.
  const auto thing = [&](std::vector<struct fw_scenery_draw> &to, const Box &box, uint64_t key, bool fine = false, bool nothing = false) {
    struct fw_scenery_draw s{};
    s.positions = buffer(box, fine, nothing, s.indices), s.key = s.thing = s.mesh = key, s.vertices = s.indices;
    to.push_back(s);
  };
  for (auto &box : boxes) {
    const uint64_t key = box.kind+1 + 8*(&box - &boxes[0]);
    if (box.kind == Figure || (box.kind == Hidden && !get("unknown", 0))) {
      auto &c = begin.caster[begin.casters++];
      c.positions = buffer(box, false, false, c.indices);
      c.vertices = c.indices;
      c.id = begin.casters;
    } else if (box.kind == Floor && get("tiles", 0)) for (int i = 0; i < 11; ++i) { // Eight in two full chunks, then the post and three more in the third.
      Box strip = box;
      strip.lo.x = -12 + i*24/11.f, strip.hi.x = strip.lo.x + 24/11.f;
      thing(i < 8 ? draws : late, strip, 1000+i, true);
    } else if (box.lo.x == post.lo.x) thing(late, box, 777), std::swap(late[0], late.back());
    else if (!(get("blind", 0) && box.kind == Wall) && !get("nothing", 0)) thing(draws, box, key, false, false);
  }
  if (get("nan", 0)) thing(draws, post, 500, false, true);
  if (get("index", 0)) { // Since the capture the game has written another number into its index buffer.
    std::vector<uint32_t> index(36);
    for (uint32_t i = 0; i < 36; ++i) index[i] = i + 7;
    draws[0].first = 7;
    if (get("index", 0) > 1) index[20] = get("index", 0) > 2 ? 3 : 5'000'000;
    draws[0].index = (uint64_t)[gpu newBufferWithBytes:index.data() length:144 options:0], draws[0].index_bytes = 4;
  }
  light.wet = get("wet", 0), light.glow = get("glow", 0), light.haze = get("haze", 0), light.metre = metre, light.up = 1, light.sunshine = get("sunshine", 1), light.ease = uint32_t(get("ease", 0));
  memcpy(light.eye, camera, 12);
  const size_t before = gpu.currentAllocatedSize;
  FWSceneTracer *tracer = fw_tracer_create(device, library);
  std::vector<uint8_t> out[2] = {picture, picture};
  int structures = 0, refused = 0, last_encoders = 0;
  int done = 0, failed = 0, open = 0, left = 0, most_encoders = 0, cut_changed = 0, solid = 0, least = 1 << 30, warm = 0;
  float agree = 0;
  double shade[2]{}; // Light on the floor behind the post, in the last two frames.
  const bool wanted = light.wet + light.glow + light.haze > 0;
  const uint64_t lag = uint64_t(get("lag", 0)); // Command buffers that DXMT does not know yet to have ended.
  const int gone = int(get("drop", 0)), blind = int(get("nocamera", 0));
  static struct fw_shadow_frame shadow;
  shadow.strength = shadow.contact = shadow.self = get("shadow", 0), shadow.rays = 4;
  uint64_t seq = 1000, bad = 0;
  const int frames = int(get("frames", 260)), cut = int(get("cut", 0)), broken = int(get("broken", 0)), forget = int(get("forget", 0));
  counted.fail = int(get("fail", 0)), counted.last = counted.fail + int(get("fails", 1)) - 1;
  // The pipelines are made in the background. The frames count from the first one that has them.
  for (int f = 0, wait = 0; f < frames; f += !wanted || warm || ++wait > (small ? 600 : 1500)) { @autoreleasepool {
    if (get("dark", 0) && cut && f == cut) // Another place, where the same thing is no lamp.
      for (int i = 0; i < w*h; ++i) if (shows[i] == Lamp) for (int k = 0; k < 3; ++k) picture[4*i+k] = 40;
    [color replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:picture.data() bytesPerRow:4*w];
    id<MTLCommandBuffer> real = [queue commandBuffer], commands = between([CountedBuffer class], real);
    light.seconds = 10 + (f+wait)/60.;
    scenery.generation = 1 + (cut && f >= cut);
    light.queue = scenery.queue = {++seq, seq-1-lag, bad};
    if (broken && f == broken) bad = seq; // Known from the next frame on.
    scenery.camera[3] = blind && f == blind ? 0 : metre;
    scenery.draws = 0;
    for (auto &s : draws) scenery.draw[scenery.draws++] = s;
    if (f >= 60) for (auto &s : late) if (scenery.draws < FW_SCENERY_DRAWS) scenery.draw[scenery.draws++] = s;
    scenery.forgets = 0;
    if (forget && f == forget) for (uint64_t key : {1000, 1004, 777}) scenery.forget[scenery.forgets++] = key;
    light.fences.updates = scenery.fences.updates = shadow.fences.updates = 0;
    // Each call either does nothing at all, or ends with the fences of the frame.
    const auto counts = [&](auto call) {
      counted.encoders = counted.updates = 0, counted.counting = true;
      const int result = call();
      counted.counting = false;
      return result;
    };
    refused |= counts([&] { return fw_scenery_encode(tracer, commands, gone && f >= gone ? nullptr : &scenery); }) < 0;
    agree = scenery.agree, solid = int(scenery.solid);
    if (broken && f > broken) least = std::min(least, solid);
    done = 0;
    if (fw_tracer_encode(tracer, commands, &begin) == 1) {
      static id<MTLFence> fence = [gpu newFence];
      structures = int(fw_tracer_frame(tracer)->constants.scenery);
      if (shadow.strength > 0) fw_shadow_encode(tracer, commands, &shadow);
      light.fences.updates = 1, light.fences.update[0] = (uint64_t)fence;
      done = counts([&] { return fw_light_encode(tracer, commands, &light); });
      open += done > 0 ? counted.updates != 1 : counted.encoders != 0;
      most_encoders = std::max(most_encoders, counted.encoders), last_encoders = counted.encoders;
    }
    warm |= done != 0;
    [real commit]; [real waitUntilCompleted];
    failed += real.error != nil;
    if (wanted && !warm) usleep(10000);
    out[0].swap(out[1]);
    [color getBytes:out[1].data() bytesPerRow:4*w fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
    if (cut && f == cut) for (int i = 0; i < 4*w*h; ++i) cut_changed += out[1][i] != picture[i];
    if ((forget && f == forget) || (gone && f == gone) || (blind && f == blind)) break;
  } }
  if (const char *path = getenv("PROBE_PICTURE")) { FILE *file = fopen(path, "wb"); fwrite(out[1].data(), 1, out[1].size(), file); fclose(file); }
  // What has changed, by what the pixel shows, and whether light has gone where the wall stands between.
  int changed[Kinds]{}, restless = 0, alpha = 0, leaks = 0, dark = 0, shaded = 0, halos = 0;
  double sum[Kinds]{}, near_lamp = 0, halo = 0; int nears = 0;
  uint32_t checksum = 2166136261u;
  const V seen = lamp-eye;
  const float lx = (dot(seen, right)/fx/dot(seen, forward)*.5f+.5f)*w, ly = (.5f-dot(seen, up)/fy/dot(seen, forward)*.5f)*h;
  for (int i = 0; i < w*h; ++i) {
    int most = 0, gain = 0, gain_before = 0;
    for (int k = 0; k < 3; ++k) most = std::max(most, std::abs(out[1][4*i+k]-picture[4*i+k])), gain += out[1][4*i+k]-picture[4*i+k], gain_before += out[0][4*i+k]-picture[4*i+k], restless += out[0][4*i+k] != out[1][4*i+k];
    alpha += out[1][4*i+3] != picture[4*i+3];
    for (int k = 0; k < 4; ++k) checksum = (checksum ^ out[1][4*i+k])*16777619u;
    if (shows[i] < Kinds) changed[shows[i]] += most > 1, sum[shows[i]] += gain/3.;
    if (shows[i] != Lamp && std::hypot(i%w - lx, i/w - ly) < 45) halo += gain/3., ++halos;
    if (shows[i] != Floor) continue;
    const float u = (i%w+.5f)/w, v = (i/w+.5f)/h;
    if (look(u, v, z) < 0) continue;
    const V p = eye + (forward + right*((2*u-1)*fx) + up*((1-2*v)*fy))*z, to = lamp-p;
    if (light.glow <= 0 || dot(to, to) > 30) continue;
    const auto blocks = [&](Box core) { // Whether a box that is a little smaller still stands in the way. The lamp is no point.
      core.hi.y -= .3f;
      for (float V::*k : {&V::x, &V::z}) if (core.hi.*k - core.lo.*k > .7f) core.lo.*k += .3f, core.hi.*k -= .3f;
      return hit(core, p, to) < 1;
    };
    bool stands = false;
    for (auto &box : boxes) stands |= box.kind == Wall && blocks(box);
    if (get("tiles", 0) && blocks(post) && dot(to, to) < 12) shade[0] += gain_before/3., shade[1] += gain/3., ++shaded;
    if (get("peek", 0) && !stands && blocks(other)) shade[1] += gain/3., ++shaded;
    if (stands) dark += 1, leaks += gain > 3;
    else if (dot(to, to) < 6) near_lamp += gain/3., ++nears;
  }
  // The last switch goes off: everything is given back, except for the tracer's own. 2: the shadows are off as well.
  if (get("off", 0)) {
    left = int(gpu.currentAllocatedSize >> 10);
    fw_light_encode(tracer, nil, nullptr);
    fw_scenery_encode(tracer, nil, nullptr);
    usleep(50000);
    left -= int(gpu.currentAllocatedSize >> 10);
    if (get("off", 0) > 1) [tracer release], usleep(50000);
  }
  printf("done=%d error=%d alpha=%d restless=%d agree=%.3f floor=%d wall=%d lamp=%d figure=%d floormean=%.2f figuremean=%.2f near=%.2f dark=%d leaks=%d halo=%.3f "
      "open=%d encoders=%d cut=%d solid=%d least=%d shaded=%d shade0=%.2f shade1=%.2f structures=%d refused=%d now=%d gave=%d allocations=%d held=%d sum=%u\n", done, failed, alpha, restless, agree, changed[0], changed[1], changed[2], changed[3],
      sum[0]/(w*h), sum[3]/(w*h), nears ? near_lamp/nears : 0, dark, leaks, halos ? halo/halos : 0, open, most_encoders, cut_changed, solid, least, shaded, shaded ? shade[0]/shaded : 0, shaded ? shade[1]/shaded : 0,
      structures, refused, last_encoders, left, counted.allocations, int((gpu.currentAllocatedSize - before) >> 10), checksum);
} }
