// CharacterWatch.hpp on stand-ins for the few things of Direct3D and DXMT that it asks, driven by check-identityv-characters.py.
#include <cstdint>
#include <cstring>
#include <vector>
struct D3D11_BLEND_DESC1 { int AlphaToCoverageEnable, IndependentBlendEnable; struct { int BlendEnable, LogicOpEnable, SrcBlend, DestBlend, BlendOp, SrcBlendAlpha, DestBlendAlpha, BlendOpAlpha, LogicOp; uint8_t RenderTargetWriteMask; } RenderTarget[8]; };
struct D3D11_DEPTH_STENCIL_DESC { int DepthEnable, DepthWriteMask, DepthFunc, StencilEnable; uint8_t StencilReadMask, StencilWriteMask; struct { int StencilFailOp, StencilDepthFailOp, StencilPassOp, StencilFunc; } FrontFace, BackFace; };
enum { D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST = 4, WMTCullModeNone = 0, WMTCullModeFront = 1, WMTCullModeBack = 2 };
struct wmtcmd_render_setrasterizerstate { int cull_mode; float depth_bias, scole_scale; };
namespace dxmt { enum class PipelineStage { Vertex, Pixel }; }
#include "CharacterWatch.hpp"
#include <chrono>
#include <cstdio>
#include <string>
using namespace dxmt;
using character::Refusal;

struct Managed { character::ShaderFacts facts; struct Reflection { uint32_t PSValidRenderTargets = 1; } seen; const Reflection &reflection() const { return seen; } };
struct Shader { Managed *managed; Managed *GetManagedShader() const { return managed; } };
struct Resource { uint64_t serial; };
struct Layout { uint32_t slots = 3; const Layout *GetManagedInputLayout() const { return this; } uint32_t input_slot_mask() const { return slots; } };
struct Blend { D3D11_BLEND_DESC1 d{}; Blend() { d.RenderTarget[0].RenderTargetWriteMask = 15; } void GetDesc1(D3D11_BLEND_DESC1 *o) { *o = d; } };
struct Stencil { D3D11_DEPTH_STENCIL_DESC d{}; void GetDesc(D3D11_DEPTH_STENCIL_DESC *o) { *o = d; } };
struct Raster { int cull = WMTCullModeBack; void SetupRasterizerState(wmtcmd_render_setrasterizerstate &c) { c = {cull, 0, 0}; } };
struct Context {
  struct Stages { struct Stage { Shader *Shader; } one, pixel; Stage &operator[](PipelineStage s) { return s == PipelineStage::Pixel ? pixel : one; } } ShaderStages;
  struct { int Topology = 4; Layout *InputLayout; struct Buffers { struct B { Resource *Buffer; uint32_t Stride, Offset; } b[2]; bool test_bound(unsigned) const { return true; } B &at(unsigned i) { return b[i]; } } VertexBuffers; Resource *IndexBuffer; uint32_t IndexBufferOffset = 0; } InputAssembler;
  struct { unsigned NumRTVs = 1; void *RTVs[1]; uint32_t SampleMask = ~0u; Blend *BlendState = nullptr; Stencil *DepthStencilState = nullptr; } OutputMerger;
};
struct Camera { // The bones of one figure are one upload.
  struct Constants { const char *data; unsigned bytes; std::array<uint64_t, 4> id; };
  float numbers[64]{};
  uint64_t upload = 1;
  template<class S> Constants constants(S &, unsigned slot) { return {reinterpret_cast<const char *>(numbers), 256, {slot, upload, 0, 0}}; }
};

struct World {
  Managed bones, rigid, paint;
  Shader withBones{&bones}, without{&rigid}, painter{&paint};
  Layout layout;
  Resource vertices{1}, each{2}, indices{3};
  Blend opaque, mix, masked;
  Stencil plain, tests;
  Raster raster;
  Camera camera;
  Context d3d;
  CharacterWatch watch;
  int target = 0;

  World() {
    bones.facts.vertex = bones.facts.position = bones.facts.named = true, bones.facts.boneSlots = 4, bones.facts.size[2] = 16;
    rigid.facts.vertex = rigid.facts.position = true, rigid.facts.made = 0;
    d3d.ShaderStages.pixel.Shader = &painter;
    mix.d.RenderTarget[0].BlendEnable = 1, mix.d.RenderTarget[0].SrcBlend = 5, mix.d.RenderTarget[0].DestBlend = 6, mix.d.RenderTarget[0].BlendOp = 1;
    masked.d.RenderTarget[0].RenderTargetWriteMask = 8;
    tests.d.StencilEnable = 1, tests.d.FrontFace.StencilFunc = 3, tests.d.BackFace.StencilFunc = 8;
    d3d.ShaderStages.one.Shader = &withBones;
    d3d.InputAssembler.InputLayout = &layout, d3d.InputAssembler.IndexBuffer = &indices;
    d3d.InputAssembler.VertexBuffers.b[0] = {&vertices, 32, 0}, d3d.InputAssembler.VertexBuffers.b[1] = {&each, 8, 0};
    d3d.OutputMerger.RTVs[0] = &target;
  }
  character::Draw draw{};
  // 0 refused at the first look, 1 no character, 2 one.
  int go(unsigned first, bool scenery = false) {
    draw = {};
    draw.count = 30, draw.first = first, draw.indexBytes = 2;
    if (!watch.look(d3d, &raster, &opaque, &plain, scenery, draw)) return 0;
    return 1 + watch.draw(d3d, camera, draw);
  }
  SceneMoment end(bool other = false) { SceneMoment m; watch.finish(m, other); watch.next(true); return m; }
};

int main(int, char **a) {
  const std::string what = a[1];
  World w;
  if (what == "refused") { // Each state after an ordinary draw, and an ordinary one after it.
    int good = 0;
    const auto both = [&] { good += w.go(0) == 2; };
    both(), w.d3d.OutputMerger.BlendState = &w.mix, w.go(0), w.d3d.OutputMerger.BlendState = nullptr;
    both(), w.d3d.OutputMerger.BlendState = &w.masked, w.go(0), w.d3d.OutputMerger.BlendState = nullptr;
    both(), w.d3d.OutputMerger.DepthStencilState = &w.tests, w.go(0), w.d3d.OutputMerger.DepthStencilState = nullptr;
    both(), w.d3d.ShaderStages.pixel.Shader = nullptr, w.go(0), w.d3d.ShaderStages.pixel.Shader = &w.painter;
    both(), w.paint.seen.PSValidRenderTargets = 2, w.go(0), w.paint.seen.PSValidRenderTargets = 1;
    both(), w.d3d.OutputMerger.RTVs[0] = nullptr, w.go(0), w.d3d.OutputMerger.RTVs[0] = &w.target;
    both(), w.d3d.OutputMerger.SampleMask = 0, w.go(0), w.d3d.OutputMerger.SampleMask = ~0u;
    both(), w.bones.facts.clips = true, w.go(0), w.bones.facts.clips = false;
    both(), w.bones.facts.writes = true, w.go(0), w.bones.facts.writes = false;
    both();
    printf("%d %s\n", good, w.end().refused.describe().c_str());
  }
  if (what == "budget") { // A frame with many draws, of which every `a[3]`th has bones, by name or not: how many were looked at closely, and how long it took.
    const int draws = atoi(a[2]), every = atoi(a[3]);
    const bool scenery = strchr(a[4], 's');
    w.bones.facts.named = strchr(a[4], 'n'), w.bones.facts.indexed = 1;
    int taken = 0;
    using Clock = std::chrono::steady_clock;
    double best = 1e9;
    for (int frame = 0; frame < 40; ++frame) { // The groups settle after the first round.
      taken = 0;
      const auto begin = Clock::now();
      for (int i = 0; i < draws; ++i) {
        w.d3d.ShaderStages.one.Shader = i % every ? &w.without : &w.withBones;
        taken += w.go(i*30, scenery) > 0;
      }
      w.end();
      best = std::min(best, std::chrono::duration<double, std::milli>(Clock::now()-begin).count());
    }
    printf("%d %.3f\n", taken, best);
  }
  if (what == "last") { // 20,000 draws, and the one that matters is the last. In front of it are such as `a[2]` says. Its frames until it was looked at, and the most between two looks.
    const bool rigid = strchr(a[2], 'r'), refused = strchr(a[2], 'b'), moves = strchr(a[2], 'm');
    w.bones.facts.named = false, w.bones.facts.indexed = 1;
    w.d3d.ShaderStages.one.Shader = rigid ? &w.without : &w.withBones;
    int first = -1, before = 0, most = 0;
    const int frames = 2500;
    for (int frame = 0; frame < frames; ++frame) {
      w.d3d.OutputMerger.BlendState = refused ? &w.mix : nullptr;
      for (int i = 0; i < 19999; ++i) w.go(i*30, rigid);
      w.d3d.OutputMerger.BlendState = nullptr;
      const bool seen = w.go(19999*30, rigid) > 0;
      const bool begins = seen && first < 0;
      if (begins) first = before = frame;
      if (seen) most = std::max(most, frame-before), before = frame;
      const auto shape = w.draw.shape;
      const auto m = w.end();
      if (moves && begins) m.verdicts->set(shape, character::Movement::Moves);
    }
    printf("%d %d\n", first, std::max(most, frames-1-before));
  }
  if (what == "pipelines") { // How many may be built in each of four frames, the last two while the game waits.
    for (int frame = 0; frame < 4; ++frame) {
      int n = 0;
      if (frame == 2) w.watch.wait();
      for (int i = 0; i < 10; ++i) n += w.watch.mayBuild();
      printf("%d ", n);
      w.end();
    }
    puts("");
  }
  if (what == "figures") { // Two uploads with two draws each. Then no bones in constants, a second table that is read by an index, and a texture.
    w.go(0); const auto one = w.draw.figure; w.go(30); const auto same = w.draw.figure;
    ++w.camera.upload; w.go(60); const auto other = w.draw.figure;
    printf("%d %d %d", one != 0, one == same, one != other);
    w.bones.facts.boneSlots = 0; w.go(90); printf(" %d", w.draw.figure == 0);
    w.bones.facts.boneSlots = 9; w.go(120); printf(" %d", w.draw.figure == 0);
    w.bones.facts.boneSlots = 8, w.bones.facts.fetches = true; w.go(150); printf(" %d\n", w.draw.figure == 0);
  }
  if (what == "who") { // The same draw in a shadow map: another input layout, no color. By name, unknown, and once it was seen moving.
    w.go(0);
    const auto shape = w.draw.shape, mesh = w.draw.mesh;
    Layout less{1};
    w.d3d.InputAssembler.InputLayout = &less, w.d3d.OutputMerger.RTVs[0] = nullptr;
    printf("%d", w.watch.who(w.d3d, w.draw) == shape && shape && shape != mesh);
    w.bones.facts.named = false, w.bones.facts.indexed = 1;
    printf(" %d", w.watch.who(w.d3d, w.draw) == 0);
    SceneMoment m;
    w.watch.finish(m, false), m.verdicts->set(shape, character::Movement::Moves), w.watch.next(true);
    printf(" %d", w.watch.who(w.d3d, w.draw) == shape);
    w.d3d.ShaderStages.one.Shader = &w.without;
    printf(" %d\n", w.watch.who(w.d3d, w.draw) == 0);
  }
  if (what == "other") { // Another scene: what was known is forgotten, and news of the old one do not come in any more.
    w.bones.facts.named = false, w.bones.facts.indexed = 1;
    w.go(0);
    const auto shape = w.draw.shape;
    const auto old = w.end().verdicts;
    old->set(shape, character::Movement::Moves);
    w.end(), w.go(0); printf("%d", w.draw.certain);
    const auto fresh = w.end(true).verdicts;
    w.go(0); printf(" %d %d", w.draw.certain, fresh != old);
    old->set(shape, character::Movement::Moves);
    w.end(), w.go(0); printf(" %d\n", w.draw.certain);
  }
  if (what == "bends") { // Scenery whose shader can bend it: nobody gets it, and it is counted.
    w.d3d.ShaderStages.one.Shader = &w.without, w.rigid.facts.picks = true;
    printf("%d%d ", w.go(0, true), w.go(0, false));
    printf("%s\n", w.end().refused.describe().c_str());
  }
  if (what == "scenery") printf("%d%d %d", w.go(0, false), (w.d3d.ShaderStages.one.Shader = &w.without, w.go(0, false)), w.go(0, true)), printf(" %d%d\n", w.draw.rigid, w.draw.mesh != 0);
  if (what == "forgets") { // Meshes come and go, each found to move.
    size_t most = 0;
    w.bones.facts.named = false, w.bones.facts.indexed = 1;
    for (int frame = 0; frame < 9000; ++frame) { // Four new ones in each frame: too many before the first is a minute old.
      std::vector<uint64_t> shapes;
      for (int i = 0; i < 4; ++i) w.go((frame*4+i)*30), shapes.push_back(w.draw.shape);
      SceneMoment m;
      w.watch.finish(m, false);
      for (auto shape : shapes) m.verdicts->set(shape, character::Movement::Moves);
      w.watch.next(true);
      most = std::max(most, w.watch.size());
    }
    const bool last = w.go(35999*30) == 2 && w.draw.certain && w.draw.state == character::Movement::Moves;
    w.watch.rest();
    printf("%d %d %zu\n", most <= CharacterWatch::mostKnown, last, w.watch.size());
  }
}
