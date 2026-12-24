// Stands in for Windows, Metal and the log, so that SceneTracer.hpp, Shadows.hpp and SunTrace.hpp run in switch.cpp as they
// are. check-identityv-sun.py puts it in place of Metal.hpp, winemetal.h, SceneSwitch.hpp, log.hpp and util_env.hpp.
#pragma once
#include "SceneSettings.hpp"
#include "scene_tracer.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

typedef uint64_t obj_handle_t;
enum { WMTGPUFamilyApple9 };

namespace WMT {
struct Object { obj_handle_t handle = 0; explicit operator bool() const { return handle; } };
struct Buffer : Object {};
struct Texture : Object {};
struct Library : Object {};
struct CommandBuffer : Object {};
struct Device : Object { bool supportsFamily(int) const { return true; } };
template<class T> struct Reference : T {
  Reference() = default;
  explicit Reference(obj_handle_t h) { this->handle = h; }
};
} // namespace WMT

// What the Mac side was asked for.
struct Calls {
  int created = 0, begun = 0, shadows = 0, drawn = 1; // `drawn`: what both of them answer.
  std::vector<unsigned> dropped;
  fw_tracer_begin begin;
  fw_shadow_frame shadow;
};
inline Calls calls;
inline obj_handle_t WMTSceneTracer_create(obj_handle_t, obj_handle_t) { return ++calls.created; }
inline int WMTSceneTracer_begin(obj_handle_t, obj_handle_t, const fw_tracer_begin *f) { return ++calls.begun, calls.begin = *f, calls.drawn; }
inline int WMTSceneTracer_shadows(obj_handle_t, obj_handle_t, const fw_shadow_frame *f) { return ++calls.shadows, calls.shadow = *f, calls.drawn; }
inline void WMTSceneTracer_drop(obj_handle_t, uint32_t slot) { calls.dropped.push_back(slot); }

namespace dxmt {
struct Logger {
  static void info(const std::string &) {}
  static void warn(const std::string &) {}
};
namespace str { template<class... T> std::string format(T &&...v) { std::ostringstream out; ((out << v), ...); return out.str(); } }
namespace env { inline std::string getEnvVar(const char *) { return {}; } }
struct SceneSwitches {
  enum Feature : unsigned { Shadows = 1, Late = 2, Reflections = 4, Lamps = 8, Shafts = 16 };
  static inline unsigned able = 31;
  static void offer(Feature f) { able |= f; }
  static void withdraw(Feature f) { able &= ~f; }
};
} // namespace dxmt
