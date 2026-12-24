// Takes the place of SceneTracer.hpp for layer.cpp: a tracer that only writes down what it is asked for. No Windows, no Metal.
#pragma once
#include "SceneSettings.hpp"
#include "SceneView.hpp"
#include "light_tracer.h"
#include "scenery.h"
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using obj_handle_t = uint64_t;
enum { WMTGPUFamilyApple9 };
namespace WMT {
struct CommandBuffer { obj_handle_t handle; };
struct Device { bool supportsFamily(int) { return true; } };
} // namespace WMT

inline std::string calls;                // "s" with a frame of scenery, "S" without, "l" and "L" for the lights.
inline int answer = 0, forgotten = 1;    // What the scenery says.
inline fw_scenery_frame last_scenery;
inline fw_light_frame last_lights;
inline int WMTSceneTracer_scenery(obj_handle_t, obj_handle_t, fw_scenery_frame *f) {
  calls += f ? 's' : 'S';
  if (!f) return 0;
  f->forgotten = uint32_t(forgotten), f->solid = 100, f->agree = .9f, f->cleared = f->settles = 0;
  last_scenery = *f;
  return answer;
}
inline int WMTSceneTracer_lights(obj_handle_t, obj_handle_t, const fw_light_frame *f) {
  calls += f ? 'l' : 'L';
  if (f) last_lights = *f;
  return 1;
}

namespace dxmt {
struct Logger { static void info(const std::string &) {} static void warn(const std::string &) {} };
struct SceneSwitches {
  enum Feature : unsigned { Shadows = 1, Late = 2, Reflections = 4, Lamps = 8, Shafts = 16 };
  static inline unsigned withdrawn = 0;
  static void offer(Feature) {}
  static void withdraw(Feature f) { withdrawn |= f; }
};
struct SceneFacts {
  SceneSettings settings;
  SceneView camera;
  float light[3]{0, 1, 0};
  bool lightKnown = false;
  uint64_t generation = 1;
  unsigned ease = 0;
  double seconds = 0;
  int up = 1;
};
struct SceneTracer {
  obj_handle_t tracer = 1;
  bool holds = false;
  obj_handle_t handle() const { return tracer; }
  bool ready() const { return holds; }
};
template<class Data, class Fences> bool fw_fences(Data &, Fences &, fw_tracer_fences &) { return true; }
} // namespace dxmt
