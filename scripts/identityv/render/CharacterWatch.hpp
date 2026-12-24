// On the game's thread: which draws into the scene may be parts of characters, and which one was which in the last frame.
// DepthTrace.hpp owns one and says which draws belong to the scene. Nobody calls it while no feature is on.
#pragma once
#include "CharacterCast.hpp"
#include "CharacterDraw.hpp"
#include "CharacterTurns.hpp"
#include <bit>
#include <unordered_map>

namespace dxmt {

class CharacterWatch {
  using State = character::Movement::State;
  struct Known { State state; uint64_t used; };
  struct Same { size_t operator()(uint64_t key) const { return key; } }; // The keys are mixed already.
  character::Cast cast;
  std::shared_ptr<character::Verdicts> verdicts = std::make_shared<character::Verdicts>();
  std::unordered_map<uint64_t, Known, Same> known; // What was judged, by shape.
  std::unordered_map<uint64_t, void *> pipelines;  // Those that run the shaders again. They live as long as the device.
  character::Refusals refusals;
  character::Turns fresh{64}, away{64}, still{16, 32}; // Nobody knows yet, not at its place, at its place all the time.
  character::Window rigid{512};
  uint32_t built = 0, waiting = 0;
  uint64_t frame = 0;

  // States of the last draw, with what they say. They live as long as the device.
  const void *raster = nullptr, *blend = nullptr, *depth = nullptr;
  uint8_t hides = 0;
  float tolerance = 0;
  uint32_t samples = 0;
  character::Refusal byBlend{}, byDepth{};

public:
  static constexpr size_t mostKnown = 8192;

private:
  // What tells a shape from the others: the same in every pass, whatever shader and input layout draw it there.
  template<class Context>
  static uint64_t shape(Context &d3d, const character::Draw &d, uint32_t streams) {
    using character::mix;
    auto &ia = d3d.InputAssembler;
    uint64_t key = mix(uint64_t(d.count) << 32 | d.first, uint32_t(d.base));
    if (d.indexBytes) key = mix(key ^ ia.IndexBuffer->serial, uint64_t(d.indexBytes) << 32 | ia.IndexBufferOffset);
    const unsigned slot = std::countr_zero(streams);
    if (!streams || !ia.VertexBuffers.test_bound(slot)) return key;
    auto &b = ia.VertexBuffers.at(slot);
    return mix(key ^ b.Buffer->serial, uint64_t(b.Stride) << 32 | b.Offset);
  }
  template<class Context>
  static uint32_t streams(Context &d3d) { // The slots of the vertex buffers that are read.
    auto &layout = d3d.InputAssembler.InputLayout;
    return layout ? layout->GetManagedInputLayout()->input_slot_mask() : 0;
  }
  // The same with all vertex buffers and instances, which tells two groups of instances of one shape apart.
  template<class Context>
  static uint64_t mesh(Context &d3d, const character::Draw &d) {
    using character::mix;
    uint64_t key = mix(d.shape, uint64_t(d.instances) << 32 | d.firstInstance);
    for (uint32_t left = d.streams & (d.streams-1); left; left &= left-1) {
      const unsigned slot = std::countr_zero(left);
      if (!d3d.InputAssembler.VertexBuffers.test_bound(slot)) continue;
      auto &b = d3d.InputAssembler.VertexBuffers.at(slot);
      key = mix(key ^ b.Buffer->serial, uint64_t(b.Stride) << 32 | b.Offset);
    }
    return key;
  }

  // Why the output forbids this draw. The default states count where the game has set nothing.
  template<class Context, class Blend, class DepthStencil>
  character::Refusal output(Context &d3d, Blend *noBlend, DepthStencil *noDepth) {
    auto &om = d3d.OutputMerger;
    auto &ps = d3d.ShaderStages[PipelineStage::Pixel];
    if (const auto why = character::refuse(om.NumRTVs && om.RTVs[0], ps.Shader && (ps.Shader->GetManagedShader()->reflection().PSValidRenderTargets & 1)); why != character::Refusal::None) return why;
    auto b = om.BlendState ? om.BlendState : noBlend;
    if (b != blend || om.SampleMask != samples) {
      D3D11_BLEND_DESC1 desc{};
      b->GetDesc1(&desc);
      byBlend = character::refuse(desc, samples = om.SampleMask);
      blend = b;
    }
    auto z = om.DepthStencilState ? om.DepthStencilState : noDepth;
    if (z != depth) {
      D3D11_DEPTH_STENCIL_DESC desc{};
      z->GetDesc(&desc);
      byDepth = character::refuse(desc);
      depth = z;
    }
    return byBlend != character::Refusal::None ? byBlend : byDepth;
  }

  // Whether a draw that may be a character is handed over in this frame. Those that are known always are.
  bool turn(character::Draw &d) {
    if (const auto i = known.find(d.shape); i != known.end()) i->second.used = frame, d.state = i->second.state;
    d.certain |= d.state == State::Moves;
    if (d.certain) return true;
    return (d.state == State::Still ? still : d.state == State::Away ? away : fresh).mine(d.shape);
  }

public:
  // The first look at a draw into the scene: whether anybody wants its positions now, and what tells it from others. `scenery`
  // is whether those of rigid things are wanted too. What is refused takes nobody's turn.
  template<class Context, class Rasterizer, class Blend, class DepthStencil>
  bool look(Context &d3d, Rasterizer *how, Blend *noBlend, DepthStencil *noDepth, bool scenery, character::Draw &d) {
    auto &vs = d3d.ShaderStages[PipelineStage::Vertex];
    if (!vs.Shader || d3d.InputAssembler.Topology != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST || d.count < 3 || !d.instances) return false;
    const character::ShaderFacts &facts = vs.Shader->GetManagedShader()->facts;
    const bool may = facts.candidate();
    if (!may && !scenery) return false;
    d.rigid = facts.rigid();
    auto why = character::refuse(facts);
    if (why == character::Refusal::None) why = output(d3d, noBlend, noDepth);
    if (why == character::Refusal::None && !may && !d.rigid) return refusals.add(character::Refusal::Bends), false;
    if (why != character::Refusal::None) {
      if (may) refusals.add(why);
      return false;
    }
    if (!may && !rigid.open()) return false;
    d.streams = streams(d3d);
    d.shape = shape(d3d, d, d.streams);
    d.certain = facts.named;
    if (may && !turn(d)) return false;
    if (std::exchange(raster, how) != how) {
      wmtcmd_render_setrasterizerstate cmd{};
      how->SetupRasterizerState(cmd);
      hides = cmd.cull_mode == WMTCullModeNone ? 0 : cmd.cull_mode == WMTCullModeFront ? 1 : 2;
      tolerance = cmd.depth_bias || cmd.scole_scale ? 1e-4f : 1.2e-7f; // Two steps of the depth: the same shader draws the same place.
    }
    d.hides = hides, d.tolerance = tolerance;
    d.mesh = mesh(d3d, d);
    return true;
  }

  // Fills in the rest. False if it is no character.
  template<class Context, class Camera>
  bool draw(Context &d3d, Camera &camera, character::Draw &d) {
    auto &vs = d3d.ShaderStages[PipelineStage::Vertex];
    const auto managed = vs.Shader->GetManagedShader();
    const character::ShaderFacts &facts = managed->facts;
    if (!facts.candidate() || (d.part = cast.add(character::mix(d.mesh ^ d.hides, uint64_t(managed)))) < 0) return false;
    if (!d.certain) return true;
    if (const int slot = facts.bones(); slot >= 0)
      if (const auto c = camera.constants(vs, slot); c.data)
        d.figure = uint32_t(character::mix(character::mix(c.id[0], c.id[1]), character::mix(c.id[2], c.id[3]))) | 1;
    if (cast.twin())
      for (unsigned slot = 0; slot < facts.size.size(); ++slot)
        if (facts.size[slot]) if (const auto c = camera.constants(vs, slot); c.data) cast.own(c.data, std::min({c.bytes, facts.size[slot]*16u, 128u}));
    return true;
  }

  // The shape of a draw outside of the scene, such as one into a shadow map, if it is one of a character. Else 0.
  template<class Context>
  uint64_t who(Context &d3d, const character::Draw &d) const {
    auto &vs = d3d.ShaderStages[PipelineStage::Vertex];
    if (!vs.Shader) return 0;
    const character::ShaderFacts &facts = vs.Shader->GetManagedShader()->facts;
    if (!facts.candidate()) return 0;
    const uint64_t key = shape(d3d, d, streams(d3d));
    if (facts.named) return key;
    const auto i = known.find(key);
    return i != known.end() && i->second.state == State::Moves ? key : 0;
  }

  // The pipeline that runs a shader again, by what it was made for. Null if there is none yet: then `mayBuild` says whether
  // now is a good time, at most two a frame, and none while the game waits for its own.
  void *&pipeline(uint64_t key) { return pipelines[key]; }
  bool mayBuild() {
    if (waiting || built >= 2) return false;
    ++built;
    return true;
  }
  void wait() { waiting = 30; } // A pipeline of the game is not ready.

  // The end of a scene, for the thread that encodes. `other`: it is another one than before, see SceneEpoch.hpp.
  void finish(SceneMoment &moment, bool other) {
    if (other) known.clear(), verdicts = std::make_shared<character::Verdicts>();
    moment.partners = cast.finish();
    moment.verdicts = verdicts;
    moment.refused = std::exchange(refusals, {});
  }
  // The end of a frame.
  void next(bool scene) {
    ++frame;
    cast.next(scene);
    fresh.next(), away.next(), still.next(), rigid.next();
    built = 0;
    waiting -= waiting > 0;
    verdicts->read([&](auto &n) { known[n.shape] = {n.state, frame}; });
    // Shapes that are gone. The buffers of a map come with new numbers.
    if (known.size() > mostKnown) known.clear();
    else if (frame % 512 == 0) std::erase_if(known, [&](auto &e) { return e.second.used+3600 < frame; });
  }
  // The last switch is off: gives everything back.
  void rest() {
    cast.clear();
    verdicts = std::make_shared<character::Verdicts>();
    known = {}, pipelines = {}, refusals = {};
    raster = blend = depth = nullptr;
  }
  size_t size() const { return known.size(); }
};

} // namespace dxmt
