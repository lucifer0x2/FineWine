// Switches and strengths of reflections, lamp light and light shafts. The work is done on the Mac side, unix/light_tracer.c,
// with the structures of SceneTracer.hpp and the scenery of SceneryLayer.hpp.
#pragma once
#include "EffectTime.hpp"
#include "SceneTracer.hpp"

namespace dxmt {

class SceneLighting {
  std::unique_ptr<fw_light_frame> frame;
  std::array<EffectTime, 4> time; // The last one is that of the sun.
  bool asked = false, said = false, refused = false;
  unsigned idle = 0;

  // Gives back everything that the three effects hold, also while the shadows of characters go on.
  void release(SceneTracer &tracer) {
    if (!frame) return;
    if (tracer.handle()) WMTSceneTracer_lights(tracer.handle(), 0, nullptr);
    frame = nullptr;
    said = false;
    for (auto &t : time) t.rest();
    Logger::info("IDV Lighting: off");
  }

  // Where the sun stands in the sky, and how sure that is. When it jumps, its beams come in anew.
  float sun(const SceneFacts &scene, float *out) {
    std::array<float, 3> towards{scene.light[0], scene.light[1], scene.light[2]};
    if (const auto &s = scene.settings; s.elevation >= 0) {
      const float a = s.azimuth*.0174533f, e = s.elevation*.0174533f, flat[2] = {std::sin(a)*std::cos(e), std::cos(a)*std::cos(e)};
      towards[scene.up] = std::sin(e), towards[scene.up == 0] = flat[0], towards[scene.up == 2 ? 1 : 2] = flat[1];
    } else if (!scene.lightKnown) return time[3].rest(), 0.f;
    if (out[0]*towards[0] + out[1]*towards[1] + out[2]*towards[2] < .9995f) time[3].rest();
    std::copy(towards.begin(), towards.end(), out);
    return time[3].step(scene.seconds, 0).share;
  }

public:
  static constexpr unsigned features = SceneSwitches::Reflections | SceneSwitches::Lamps | SceneSwitches::Shafts;

  // After shadows and occlusion, before the picture package. `on` are the switches of the newest frame, which may be ahead of
  // this one: what goes is not made again.
  template<class Data, class Fences>
  void draw(WMT::CommandBuffer buffer, SceneTracer &tracer, Data &data, Fences &fences, unsigned on, const fw_queue &queue) {
    if (!data.scene || !(on & features) || !data.scene->settings.scenery()) return;
    const SceneFacts &scene = *data.scene;
    const auto &s = scene.settings;
    idle = 0;
    if (refused || !tracer.ready()) return;
    if (!frame) frame = std::make_unique<fw_light_frame>();
    auto &f = *frame;
    if (!fw_fences(data, fences, f.fences)) return;
    const auto strength = [&](unsigned i, bool frame, unsigned now, int percent) { // Each comes in softly.
      if (frame && now && percent) return percent*.01f*std::max(time[i].step(scene.seconds, 0).share, .01f);
      time[i].rest();
      return 0.f;
    };
    f.wet = strength(0, s.reflections, on & SceneSwitches::Reflections, s.wet);
    f.glow = strength(1, s.lamps, on & SceneSwitches::Lamps, s.glow);
    f.haze = strength(2, s.shafts, on & SceneSwitches::Shafts, s.haze);
    f.metre = scene.camera.metre;
    std::copy_n(scene.camera.eye, 3, f.eye);
    f.up = scene.up;
    f.sunshine = sun(scene, f.sun);
    f.seconds = scene.seconds;
    f.queue = queue;
    f.ease = scene.ease; // Fewer rays while frames come late.
    f.split = data.effects && data.settings[1];
    const int done = WMTSceneTracer_lights(tracer.handle(), buffer.handle, &f);
    if (done < 0) { // Its pipelines cannot be made on this device.
      refused = true;
      SceneSwitches::withdraw(SceneSwitches::Feature(features));
      Logger::warn("IDV Lighting: the pipelines cannot be built");
      return release(tracer);
    }
    if (!done) return;
    data.drawn = true;
    if (!std::exchange(said, true)) Logger::info("IDV Lighting: on");
  }

  // At the end of every frame, before the tracer's. The first one tells the switches what this Mac can do, as in SceneTracer.hpp.
  void present(WMT::Device device, SceneTracer &tracer, unsigned on) {
    if (frame && (!(on & features) || ++idle > 120)) release(tracer);
    if (std::exchange(asked, true) || !device.supportsFamily(WMTGPUFamilyApple9)) return;
    SceneSwitches::offer(SceneSwitches::Feature(features));
  }
};

} // namespace dxmt
