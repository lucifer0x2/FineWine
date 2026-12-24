// The switches and the clock of the shadows: the real SceneTracer.hpp, Shadows.hpp, SunTrace.hpp and SceneEpoch.hpp, with an
// invented clock and a Mac side that only notes what it is asked for (stand.hpp). switch KIND: prints what
// check-identityv-sun.py judges.
#include "SceneEpoch.hpp"
#include "Shadows.hpp"
#include "SunTrace.hpp"
#include <cstdio>
using namespace dxmt;
enum : unsigned { S = SceneSwitches::Shadows, L = SceneSwitches::Lamps };

struct Fence { uint64_t handle; };
struct Fences { Fence list[2]{{1}, {2}}; Fence &operator[](int i) { return list[i]; } };
struct Set { template<class F> void forEach(F f) const { f(1); } };
struct Image { WMT::Texture held; WMT::Texture texture() const { return held; } };
struct Data { // Of one step, as DXMT has it.
  std::shared_ptr<SceneFacts> scene = std::make_shared<SceneFacts>();
  Image color, depth;
  Set fence_wait, fence_update;
  bool drawn = false, shadow = false, effects = false;
  int settings[2]{};
};
static Data picture(unsigned on, uint64_t generation, double seconds) { // A frame with the switches of its own time.
  Data d;
  auto &f = *d.scene;
  f.settings.shadows = on & S, f.settings.lamps = on & L;
  f.settings.elevation = 60, f.settings.azimuth = 0;
  f.camera.valid = 1, f.generation = generation, f.seconds = seconds;
  return d;
}

int main(int, char **args) {
  const std::string kind = args[1];
  const auto is = [&](const char *name) { return kind == name; };
  SceneTracer tracer;
  CharacterShadows shadows;
  Fences fences;
  const auto step = [&](Data d, unsigned on) { // `on`: the switches of now.
    calls.begun = calls.shadows = 0;
    tracer.begin({}, {}, {}, d, fences, on);
    shadows.draw({}, tracer, d, fences, on);
  };
  const auto present = [&](unsigned on) { shadows.present(tracer, on), tracer.present({}, on); };

  if (is("waiting")) { // Prints for each step whether the tracer was asked, for which scenery, and whether the shadows were.
    const auto say = [] { std::printf("%d%d%d ", calls.begun, calls.begun ? calls.begin.top != 0 : 0, calls.shadows); };
    double t = 1;
    for (int i = 0; i < 3; ++i) step(picture(S | L, 5, t += .016), S | L), present(S | L);
    say();
    present(L);                                     // The shadows go off, the lamps stay.
    std::printf("%zu ", calls.dropped.size());
    step(picture(S | L, 5, t += .016), L), say();   // A frame that waited wants both,
    step(picture(S, 5, t += .016), L), say();       // and one only the shadows.
    step(picture(S | L, 5, t += .016), S), say();   // The other way round: no scenery for shadows.
    present(0);
    step(picture(S | L, 5, t += .016), 0), say();
    std::printf("%d\n", calls.created);             // Nothing has made another one.
    return 0;
  }
  if (is("rise")) { // How much may come into sight in each frame, and whether what was kept counts. Another scene in the middle.
    for (int i = 0; i < 6; ++i) {
      step(picture(S, i < 3 ? 5 : 6, 1 + i*.03), S);
      std::printf(calls.begun ? "%.1f/%d " : "- ", calls.begin.rise, int(calls.begin.fresh));
    }
    std::puts("");
    return 0;
  }
  if (is("start")) { // The strength while they come in, with and without hidden people in the frames before anybody is seen.
    for (int hidden : {0, 1}) {
      SceneTracer other;
      CharacterShadows mine;
      double t = 1;
      for (int i = 0; i < 40; ++i) {
        auto d = picture(S, 5, t += .016);
        calls.drawn = i >= 30 || hidden; // Without anybody there is nothing to trace.
        other.begin({}, {}, {}, d, fences, S);
        mine.draw({}, other, d, fences, S);
      }
      std::printf("%.4f ", calls.shadow.strength);
    }
    std::puts("");
    return 0;
  }
  // The sun, the light and the game's own shadows over a pause of one second without a single frame (clock), or when the
  // picture is made of another depth than the one that the draws of this frame went into (depth).
  if (is("clock") || is("depth")) {
    SunTrace sun;
    SceneEpoch epoch;
    struct Moment { uint64_t generation = 0; float light[3]{}; bool lightKnown = false; int up = 1; std::vector<uint64_t> drawn; };
    struct Facts { bool named = true; bool candidate() const { return true; } };
    struct Shader { Facts facts; } shader;
    static const float towards[3] = {-.48f, .72f, .501199f};
    struct Reflection { unsigned ConstantBufferSlotMask = 4; };
    struct Managed { Reflection r; const Reflection &reflection() const { return r; } };
    struct Pixel { struct P { Managed m; const Managed *GetManagedShader() const { return &m; } } p; const P *Shader = &p; } pixel;
    struct Camera { struct C { const char *data; unsigned bytes; }; C constants(Pixel &, unsigned) const { static char all[92]; std::memcpy(all+80, towards, 12); return {all, 92}; } } eyes;
    double t = 100;
    uint64_t number = 0, depth = 9;
    float angle = 0;
    const auto frame = [&](bool map, bool vector) {
      ++number, t += .016, angle += .02f;
      SceneView v;
      v.metre = 10, v.valid = 1, v.forward[0] = std::sin(angle), v.forward[2] = std::cos(angle), v.right[0] = std::cos(angle), v.right[2] = -std::sin(angle), v.up[1] = 1;
      if (map) for (uint64_t shape : {1, 2, 3}) sun.cast(shader, 7, [&] { return shape; });
      for (int k = 0; k < 8; ++k) if (vector) sun.draw(pixel, eyes, std::array<uint64_t, 2>{map ? 7u : 0u, 0});
      Moment m;
      epoch.begin(number, depth, t, 0), epoch.look(v);
      m.generation = epoch.number();
      sun.finish(v, m);
      sun.next(true);
      auto d = picture(S, m.generation, t);
      d.scene->settings.elevation = -1, d.scene->lightKnown = m.lightKnown;
      std::copy_n(m.light, 3, d.scene->light);
      step(d, S);
      return m;
    };
    for (int i = 0; i < 100; ++i) frame(true, true);
    const auto before = frame(true, true);
    const float strong = calls.shadow.strength;
    if (is("clock")) t += 1; // No frame is missing.
    else depth = 10;
    const auto after = frame(is("depth"), is("depth"));
    const int traced = calls.begun;
    frame(false, false);
    const float weak = calls.shadow.strength;
    std::printf("%d %zu %.2f %d %zu %d %.2f\n", before.lightKnown, before.drawn.size(), strong, after.lightKnown, after.drawn.size(), traced, weak);
    return 0;
  }
}
