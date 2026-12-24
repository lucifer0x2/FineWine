// What the game's thread finds out for everything that traces: the direction to the sun, in the constants that the scene's
// pixel shaders get, the axis that points up, and of which characters the game draws the shadow itself. Identity V keeps the
// sun in slot 2 from byte 80 on; DXMT_IDV_LIGHT=slot:byte names another place. Runs while one of the switches that trace is on.
#pragma once
#include "OwnShadows.hpp"
#include "SceneView.hpp"
#include "SunFinder.hpp"
#include "log/log.hpp"
#include "util_env.hpp"
#include <cstdio>
#include <format>

namespace dxmt {

class SunTrace {
  sun::Finder finder;
  sun::Up up;
  sun::OwnShadows own;
  uint64_t generation = 0;
  unsigned slot = 2, offset = 80;
  bool on = false;

public:
  SunTrace() {
    unsigned s = 0, o = 0;
    if (std::sscanf(env::getEnvVar("DXMT_IDV_LIGHT").c_str(), "%u:%u", &s, &o) == 2 && s < 14 && o % 4 == 0 && o < 65520) slot = s, offset = o;
  }

  // A draw into the scene that writes depth, and what it reads.
  template<class Stage, class Camera, class Ids>
  void draw(Stage &pixel, Camera &camera, const Ids &reads) {
    own.read(reads);
    if (!finder.open() || !pixel.Shader || !(pixel.Shader->GetManagedShader()->reflection().ConstantBufferSlotMask >> slot & 1)) return;
    const auto c = camera.constants(pixel, slot);
    if (c.data && c.bytes >= offset+12) finder.add(reinterpret_cast<const float *>(c.data+offset));
  }

  // A draw into a depth without a color, before the scene is complete. `who` says which character it is, 0 for none, and is
  // asked only if the shader may be that of one, and no more often than OwnShadows allows.
  template<class Shader, class Who>
  void cast(const Shader &vertex, uint64_t depth, Who &&who) {
    if (vertex.facts.candidate() && own.look(depth)) if (const uint64_t shape = who()) own.part(depth, shape);
  }

  // The scene of this frame is complete. What was counted in another one is worth nothing, and so is the first frame of a new
  // one, because its draws may have been those of another picture.
  template<class Moment>
  void finish(const SceneView &view, Moment &out) {
    if (std::exchange(generation, out.generation) != out.generation) finder.restart(), own.restart();
    out.up = view.valid ? up.step(view.right, view.up) : up.now();
    const bool changed = finder.frame(view.valid ? view.forward : nullptr);
    const auto v = finder.towards(out.up);
    if (changed) Logger::info(finder.known() ? std::format("IDV Shadows: the sun is at b{}+{}, towards {:.3f} {:.3f} {:.3f}", slot, offset, v[0], v[1], v[2]) : "IDV Shadows: the sun is not certain any more");
    std::copy(v.begin(), v.end(), out.light);
    out.lightKnown = finder.known();
    out.drawn = own.finish();
  }

  // The end of every frame, also of one without a scene. `traces`: one of the switches is on.
  void next(bool traces) {
    own.next();
    if (!traces && on) finder.forget(), own.restart();
    on = traces;
  }
};

} // namespace dxmt
