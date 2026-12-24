// The switch and the strength of the shadows of characters. SceneTracer.hpp has turned them into triangles before.
#pragma once
#include "EffectTime.hpp"
#include "SceneTracer.hpp"

namespace dxmt {

class CharacterShadows {
  std::unique_ptr<fw_shadow_frame> frame;
  EffectTime time;
  bool said = false;

public:
  template<class Data, class Fences>
  void draw(WMT::CommandBuffer buffer, SceneTracer &tracer, Data &data, Fences &fences, unsigned on) {
    if (!data.scene) return;
    const SceneFacts &scene = *data.scene;
    if (!(scene.settings.active() & on & SceneSwitches::Shadows)) return; // Also of a frame that waited while they went off.
    // They come in softly after the switch, whoever is there. Each figure that comes into sight does so by itself, in the tracer:
    // a start with the first figure would tell of somebody hidden.
    const float in = time.step(scene.seconds, 0).share;
    if (!tracer.ready()) return;
    if (!frame) frame = std::make_unique<fw_shadow_frame>();
    auto &f = *frame;
    if (!fw_fences(data, fences, f.fences)) return;
    // NNAO follows and darkens the ground at the feet almost as much, so the contact leaves it to that.
    const auto &sun = tracer.sunlight();
    const float share = scene.settings.shadow*.01f*in;
    f.strength = .52f*share*sun.share;
    f.self = .42f*share*sun.share;
    f.contact = (.65f - (data.shadow ? .45f*data.settings[0]*.01f : 0))*share;
    f.rays = 4u >> std::min(scene.ease, 2u); // Fewer while frames come late.
    f.split = data.effects && data.settings[1];
    const int done = WMTSceneTracer_shadows(tracer.handle(), buffer.handle, &f);
    if (done < 0) {
      Logger::warn("IDV Shadows: the pipelines cannot be built");
      SceneSwitches::withdraw(SceneSwitches::Shadows);
    }
    if (done <= 0) return;
    data.drawn = true;
    if (!std::exchange(said, true)) Logger::info(str::format("IDV Shadows: on, light ", sun.towards[0], " ", sun.towards[1], " ", sun.towards[2], scene.settings.elevation >= 0 ? " of the settings" : scene.lightKnown ? " of the game" : " from above"));
  }

  // At the end of every frame, before the tracer's, with the switches of the newest one: off gives everything back, also when
  // something else goes on tracing.
  void present(SceneTracer &tracer, unsigned on) {
    if (!frame || on & SceneSwitches::Shadows) return;
    tracer.drop(0);
    frame = nullptr;
    said = false;
    time.rest();
    Logger::info("IDV Shadows: off");
  }
};

} // namespace dxmt
