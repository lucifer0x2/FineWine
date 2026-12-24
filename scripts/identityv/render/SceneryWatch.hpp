// On the game's thread: which draws of the scene are looked at once more for the static scenery, for the rays of
// reflections, lamp light and light shafts. Only draws whose vertex shader moves everything alike come into question
// (Draw::rigid, CharacterShader.hpp). A thing is looked at when it is new, a little later to see that it has stayed, and then
// now and then. What is static in truth is decided on the Mac side, unix/scenery.c. Without one of these three features this
// holds nothing but an empty pointer.
#pragma once
#include "CharacterShader.hpp"
#include "SceneryPlan.hpp"
#include <bit>

namespace dxmt {

class SceneryWatch {
  struct State {
    scenery::Plan plan;
    scenery::Taken taken;
    bool sure = false;
    std::vector<scenery::Look> things; // What was picked in this frame,
    std::vector<uint64_t> forget;      // and which meshes must go.
    std::shared_ptr<scenery::News> news = std::make_shared<scenery::News>();
  };
  std::unique_ptr<State> state;

public:
  // The last draw is a part of a character. Should its mesh have passed for scenery, it is taken back.
  void character(uint64_t mesh) { if (state && state->taken.remove(mesh)) state->forget.push_back(mesh); }

  // Whether the last draw into the scene is looked at. Its mesh and the faces that it hides are filled in already.
  template<class Context>
  bool draw(Context &d3d, character::Draw &d) {
    if (!state) state = std::make_unique<State>();
    auto &s = *state;
    if (!s.sure || !d.rigid || d.count < 3 || !d.instances || d.instances > 24) return false;
    auto &vs = d3d.ShaderStages[PipelineStage::Vertex], &ps = d3d.ShaderStages[PipelineStage::Pixel];
    if (!vs.Shader || !ps.Shader || ps.Shader->GetManagedShader()->cuts) return false;
    scenery::Look look{0, d.mesh, character::mix(d.mesh ^ d.hides, uint64_t(vs.Shader->GetManagedShader())), 0};
    for (uint32_t left = d.streams; left; left &= left-1)
      if (const unsigned slot = std::countr_zero(left); d3d.InputAssembler.VertexBuffers.test_bound(slot))
        look.buffers = character::mix(look.buffers, d3d.InputAssembler.VertexBuffers.at(slot).Buffer->serial);
    if (s.taken.rests(look.buffers) || !(look.thing = s.plan.look(look.key, d.instances, d.count/3*d.instances))) return false;
    d.scenery = true;
    d.part = int(s.things.size());
    s.things.push_back(look);
    return true;
  }
  // The end of a scene. Without a camera that is certain, places are worth nothing.
  std::shared_ptr<scenery::Picked> finish(bool certain) {
    if (!state) state = std::make_unique<State>();
    auto &s = *state;
    s.sure = certain;
    return std::make_shared<scenery::Picked>(std::exchange(s.things, {}), std::exchange(s.forget, {}), s.news);
  }
  // The end of a frame. What was picked in a frame without a match is asked for again, what must go stays on the list.
  void next() {
    if (!state) return;
    auto &s = *state;
    s.things.clear();
    s.plan.next();
    s.taken.next();
    s.news->read([&] { s.plan.clear(); }, [&](const scenery::Look &look) { s.plan.taken(look.thing), s.taken.add(look.mesh); },
        [&](uint64_t buffers) { s.taken.rest(buffers); }, [&](uint64_t thing) { s.plan.settled(thing); });
  }
  void off() { state = nullptr; }
};

} // namespace dxmt
