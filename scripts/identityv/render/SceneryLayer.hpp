// Hands the draws that SceneryWatch.hpp has picked to unix/scenery.c, on the thread that encodes. SceneLayer.hpp has captured
// their positions like those of characters. What the Mac side holds for it lives and dies here, whatever the lights do.
#pragma once
#include "Lighting.hpp"
#include "SceneryPlan.hpp"
#include <format>

namespace dxmt {

class SceneryLayer {
  std::unique_ptr<fw_scenery_frame> frame; // As long as the Mac side may hold something.
  std::vector<uint64_t> forget;            // Stays until the Mac side has confirmed it.
  uint32_t said = 0;
  unsigned idle = 0;
  scenery::Worth worth;
  bool wanted = true, told = false, refused = false;

  void release(SceneTracer &tracer) {
    if (!frame) return;
    if (tracer.handle()) WMTSceneTracer_scenery(tracer.handle(), 0, nullptr);
    frame = nullptr, forget = {}, worth = {};
    said = idle = 0;
    wanted = true, told = false;
  }

public:
  // Before the structures of this frame are made. `on` are the switches of now, which may be ahead of this frame's. When this
  // step does nothing, the tracer has no scenery either: it is given back at once, not only at the end of the frame.
  template<class Data, class Fences>
  void encode(WMT::CommandBuffer buffer, SceneTracer &tracer, Data &data, Fences &fences, unsigned on, const fw_queue &queue) {
    if (!data.scene) return; // Then nobody traces.
    if (refused || !data.scenery || !data.scene->settings.scenery() || !(on & SceneLighting::features)) return release(tracer);
    const SceneFacts &scene = *data.scene;
    const auto &picked = *data.scenery;
    forget.insert(forget.end(), picked.forget.begin(), picked.forget.end());
    if (!tracer.handle()) return; // It has never held anything. The list waits.
    idle = 0;
    if (!frame) frame = std::make_unique<fw_scenery_frame>();
    auto &f = *frame;
    f.draws = 0;
    f.forget_all = forget.size() > FW_SCENERY_FORGETS;
    f.forgets = f.forget_all ? 0 : uint32_t(forget.size());
    std::copy_n(forget.begin(), f.forgets, f.forget);
    f.queue = queue;
    f.generation = uint32_t(scene.generation);
    f.depth = data.depth.texture().handle;
    std::memcpy(f.camera, &scene.camera, sizeof(f.camera));
    if (!scene.camera.valid) f.camera[3] = 0; // No metre: only what must go counts.
    std::vector<scenery::Look> taken;
    std::vector<uint64_t> loose;
    if (fw_fences(data, fences, f.fences) && scene.camera.valid && data.scene->stage) for (auto &c : data.scene->captured) {
      const auto &d = c.draw;
      if (!d.scenery || d.part < 0 || size_t(d.part) >= picked.things.size()) continue;
      const auto &look = picked.things[d.part];
      if (!c.rigid) { loose.push_back(look.buffers); continue; }
      if (f.draws + d.instances > FW_SCENERY_DRAWS) continue;
      for (uint32_t i = 0; i < d.instances; ++i)
        f.draw[f.draws++] = {data.scene->stage->handle().handle, c.at + uint64_t(c.range.count)*16*i, d.indexBytes ? c.index->buffer().handle : 0, c.indexOffset, look.key, look.mesh, look.thing, d.count, d.indexBytes, d.indexBytes ? c.range.first : 0, c.range.count};
      taken.push_back(look);
    }
    const int done = WMTSceneTracer_scenery(tracer.handle(), buffer.handle, &f);
    if (done < 0) { // Its pipelines cannot be made on this device, and without it nothing of the three can work.
      refused = true;
      SceneSwitches::withdraw(SceneSwitches::Feature(SceneLighting::features));
      Logger::warn("IDV Scenery: the pipelines cannot be built");
      return release(tracer);
    }
    if (done) data.drawn = true;
    else taken.clear();
    if (f.forgotten) forget.clear();
    wanted = worth.step(f.agree > FW_SCENERY_LEAST, f.cleared);
    if (picked.to) picked.to->put(taken, loose, f.settled, f.settles, f.cleared);
    if (f.cleared && said) Logger::info("IDV Scenery: another place, everything is learned anew");
    const bool enough = f.agree > (told ? FW_SCENERY_LEAST : FW_SCENERY_LEAST+.05f); // Not back and forth.
    if (f.solid > said*5/4+8 || f.solid*2 < said || enough != told) {
      said = f.solid, told = enough;
      Logger::info(std::format("IDV Scenery: {} things, {} triangles, fits {:.0f}% of the picture, effects {}", f.solid, f.triangles, f.agree*100, enough ? "in" : "wait"));
    }
  }

  // The switches for the tracer and the lights in this frame: without those of the three effects when rays would lead to nothing.
  // With the shadows of characters on everything is traced anyway, and they look at the scenery in every frame alike.
  unsigned needed(unsigned on) const { return frame && !wanted && !(on & SceneSwitches::Shadows) ? on & ~SceneLighting::features : on; }

  // At the end of every frame.
  void present(SceneTracer &tracer, unsigned on) { if (!(on & SceneLighting::features) || ++idle > 120) release(tracer); }
};

} // namespace dxmt
