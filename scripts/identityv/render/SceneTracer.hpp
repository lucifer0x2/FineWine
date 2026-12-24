// The scene of a frame as triangles for hardware rays, for everything that traces: shadows of characters, reflections, lamp
// light, light shafts. One for each encoding context, only the thread that encodes touches it. Its memory and pipelines come
// with the first frame that wants rays. They go with the first Present after the last such switch was turned off, or when
// there was no scene for 120 of them, as in a menu. What stays is this object and one look at the switches for each Present.
// The work is done on the Mac side, in unix/scene_tracer.c, and scene_tracer.h describes what others find there.
#pragma once
#include "CasterPick.hpp"
#include "EffectTime.hpp"
#include "SceneFacts.hpp"
#include "SceneSwitch.hpp"
#include "SunFinder.hpp"
#include "log/log.hpp"
#include "winemetal.h"

namespace dxmt {

// The fences of this step for one call of a tracer. False if there are too many. Set data.drawn after a call that did something.
template<class Data, class Fences>
bool fw_fences(Data &data, Fences &fences, fw_tracer_fences &out) {
  out.waits = out.updates = 0;
  bool fits = true;
  const auto put = [&](uint64_t *list, uint32_t &n, uint32_t most, auto &fence) {
    if (n < most) list[n++] = fence.handle;
    else fits = false;
  };
  data.fence_wait.forEach([&](auto id) { put(out.wait, out.waits, std::size(out.wait), fences[id]); });
  if (data.drawn) data.fence_update.forEach([&](auto id) { put(out.wait, out.waits, std::size(out.wait), fences[id]); });
  data.fence_update.forEach([&](auto id) { put(out.update, out.updates, std::size(out.update), fences[id]); });
  return fits;
}

class SceneTracer {
  static constexpr unsigned features = SceneSwitches::Shadows | SceneSwitches::Reflections | SceneSwitches::Lamps | SceneSwitches::Shafts;
  WMT::Reference<WMT::Object> tracer;
  std::unique_ptr<fw_tracer_begin> frame;
  sun::Follower light;
  uint64_t generation = 0;
  double last = 0; // Seconds.
  unsigned idle = 0;
  bool refused = false, holds = false, asked = false, fresh = true, told = false;

public:
  // On the bare picture of the scene. Without a camera that is certain, and in the first frame after a cut, there is nothing
  // to trace. `on` are the switches of now, which may be ahead of this frame: only what is on in both is made.
  template<class Data, class Fences>
  void begin(WMT::Device device, WMT::Library library, WMT::CommandBuffer buffer, Data &data, Fences &fences, unsigned on) {
    holds = false;
    if (!data.scene) return;
    const SceneFacts &scene = *data.scene;
    const unsigned both = scene.settings.active() & on & features;
    if (!both) return;
    idle = 0;
    if (std::exchange(generation, scene.generation) != scene.generation) return light.restart(), void(fresh = true);
    if (refused || !scene.camera.valid) return;
    if (!tracer) {
      tracer = WMT::Reference<WMT::Object>(WMTSceneTracer_create(device.handle, library.handle));
      Logger::info(tracer ? "IDV Tracer: on" : "IDV Tracer: this GPU cannot trace rays");
      if (!tracer) return refuse();
      frame = std::make_unique<fw_tracer_begin>();
    }
    auto &f = *frame;
    if (!fw_fences(data, fences, f.fences)) return;
    f.color = data.color.texture().handle;
    f.depth = data.depth.texture().handle;
    static_assert(sizeof(f.camera) == sizeof(scene.camera));
    std::memcpy(f.camera, &scene.camera, sizeof(f.camera));
    const bool sure = scene.lightKnown || scene.settings.elevation >= 0;
    const auto &now = light.step(sun::choose(scene.settings.azimuth, scene.settings.elevation, scene.lightKnown ? scene.light : nullptr, scene.up), scene.seconds, sure);
    std::copy(now.towards.begin(), now.towards.end(), f.sun);
    f.softness = now.softness;
    f.top = both & ~SceneSwitches::Shadows; // Somebody needs the scenery too.
    f.up = scene.up;
    if (fresh) last = scene.seconds; // Everybody comes in from nothing.
    f.rise = float(std::clamp((scene.seconds-std::exchange(last, scene.seconds))/EffectTime::rise, 0., 1.));
    f.casters = 0;
    for (auto i : pickCasters(scene.characters, {FW_TRACER_CASTERS, FW_TRACER_TRIANGLES, 2*FW_TRACER_CORNERS, FW_TRACER_CORNERS})) {
      auto &c = scene.characters[i];
      f.caster[f.casters++] = {c.now.handle, c.nowOffset, c.indexBytes ? c.index.handle : 0, c.indexOffset, c.indices, c.first, c.vertices, c.moves ? c.figure : 0, c.id, c.indexBytes, c.outline, c.drawn};
    }
    f.fresh = fresh;
    if (!told && std::any_of(scene.characters.begin(), scene.characters.end(), [](auto &c) { return c.biased; })) {
      told = true;
      Logger::info("IDV Tracer: some parts of characters are drawn with a depth bias, those are left out");
    }
    const int done = WMTSceneTracer_begin(tracer.handle, buffer.handle, &f);
    if (done < 0) {
      Logger::warn("IDV Tracer: the pipelines cannot be built");
      return refuse();
    }
    if (!done) return;
    fresh = false;
    data.drawn = holds = true;
  }

  bool ready() const { return holds; }                  // This frame has been turned into structures.
  obj_handle_t handle() const { return tracer.handle; }
  const sun::Light &sunlight() const { return light.now; }
  // Gives back what fw_tracer_part has made for a feature that was switched off, while others stay on.
  void drop(unsigned slot) { if (tracer) WMTSceneTracer_drop(tracer.handle, slot); }

  // At the end of every frame, with the switches of the newest one. The first one tells them what this Mac can do: Apple9 has
  // the hardware for rays, and on an older one they would take the time of the game.
  void present(WMT::Device device, unsigned on) {
    holds = false;
    if (!std::exchange(asked, true) && device.supportsFamily(WMTGPUFamilyApple9)) SceneSwitches::offer(SceneSwitches::Shadows);
    if (tracer && (!(on & features) || ++idle > 120)) release();
  }

private:
  void refuse() { // Nothing that needs it can work on this device.
    refused = true;
    SceneSwitches::withdraw(SceneSwitches::Feature(features));
    release();
  }
  void release() {
    if (tracer) Logger::info("IDV Tracer: off");
    tracer = {};
    frame = nullptr;
    light.restart();
    fresh = true;
  }
};

} // namespace dxmt
