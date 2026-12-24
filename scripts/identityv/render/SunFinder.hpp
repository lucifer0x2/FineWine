// Where the light for the shadows of characters comes from: a vector that the game's pixel shaders share, two angles from the
// settings file, or a wide cone from above. No Windows, no Metal, so tests/check-identityv-sun.py can run it.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace dxmt::sun {

using Vector = std::array<float, 3>;
inline float dot(const Vector &a, const Vector &b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; }
inline float length(const Vector &v) { return std::sqrt(dot(v, v)); }
inline Vector unit(const Vector &v) {
  const float n = std::max(length(v), 1e-9f);
  return {v[0]/n, v[1]/n, v[2]/n};
}
inline float degrees(const Vector &a, const Vector &b) { // Between two directions.
  const Vector c = {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
  return std::atan2(length(c), dot(a, b))*57.29578f;
}

// Watches one place in the constants of the scene's pixel shaders. It holds the sun if most draws agree on a vector of
// length 1 there, and if that stays where it is while the camera turns.
class Finder {
  struct Kind { Vector v; unsigned draws; };
  std::array<Kind, 8> kinds{};
  unsigned used = 0, draws = 0;
  Vector anchor{}, now{}, forward{}, trusted{}; // `trusted` is the last one that was proven.
  float turned = 0;
  unsigned frames = 0, silent = 0;
  bool looking = false, proven = false;

public:
  static constexpr unsigned enough = 32;                // Draws to look at in one frame.
  static constexpr float turn = 8;                      // Degrees that the camera has to turn for a proof.
  static constexpr float step = .25f, most = 2;         // Degrees that it may differ from the last frame, and from the first at most.
  static constexpr unsigned patience = 600, least = 30; // Frames.
  static constexpr unsigned again = 5;                  // Frames until the same vector as before a cut is taken again.

  bool open() const { return draws < enough; }
  void add(const float *p) {
    ++draws;
    const Vector v = {p[0], p[1], p[2]};
    if (!(std::abs(length(v)-1) < .01f)) return;
    for (unsigned i = 0; i < used; ++i) if (kinds[i].v == v) return void(++kinds[i].draws);
    if (used < kinds.size()) kinds[used++] = {v, 1};
  }

  // The scene of a frame is complete. `camera` is where it looks, null if that is not certain. True if the answer changed.
  bool frame(const float *camera) {
    const bool before = proven;
    const auto best = std::max_element(kinds.begin(), kinds.begin()+used, [](auto &a, auto &b) { return a.draws < b.draws; });
    unsigned all = 0;
    for (unsigned i = 0; i < used; ++i) all += kinds[i].draws;
    const bool agree = used && best->draws >= 4 && best->draws*4 >= all*3;
    if (agree) {
      const Vector look = camera ? unit({camera[0], camera[1], camera[2]}) : Vector{};
      if (looking && (degrees(now, best->v) > step || degrees(anchor, best->v) > std::min(1 + .05f*turned, most))) restart();
      if (!looking) {
        looking = true;
        anchor = best->v;
      } else if (camera && forward != Vector{}) turned += degrees(forward, look);
      now = best->v;
      forward = look;
      silent = 0;
      ++frames;
      if ((frames >= least && turned >= turn) || (frames >= again && trusted != Vector{} && degrees(trusted, now) < .05f)) proven = true, trusted = now;
    } else if (++silent > patience) restart();
    used = draws = 0;
    return before != proven;
  }
  // Another scene: the proof begins anew. The very vector that was proven before needs only a few frames.
  void restart() {
    looking = proven = false;
    used = draws = 0;
    turned = 0, frames = silent = 0;
    forward = {};
  }
  void forget() { *this = {}; } // Switched off.
  bool known() const { return proven; }
  // Towards the sun. The game keeps the way the light travels, others the way to it, and it always comes from above.
  Vector towards(int up = 1) const { return now[up] < 0 ? Vector{-now[0], -now[1], -now[2]} : now; }
};

// Which axis of the game's world points up, for everything that needs one. The camera never leans to the side, so its right
// is level.
class Up {
  Vector lean{.5f, 0, .5f};
  int axis = 1;

public:
  int step(const float *right, const float *up) {
    const float size = length({right[0], right[1], right[2]});
    if (!(size > 0)) return axis;
    for (int i = 0; i < 3; ++i) {
      lean[i] += (std::abs(right[i])/size - lean[i])*.02f;
      if (lean[i]+.1f < lean[axis] && up[i] > 0) axis = i;
    }
    return axis;
  }
  int now() const { return axis; }
};

struct Light {
  Vector towards{0, 1, 0};
  float softness = .5f; // Tangent of half the angle of the light. This one is a wide cone.
  float share = 1;      // Of its strength.
};

// `azimuth` and `elevation` in degrees, below 0 for automatic. `up` is the axis that points up. Never lower than 35 degrees:
// evening shadows are too long.
inline Light choose(int azimuth, int elevation, const float *found, int up = 1) {
  constexpr float sun = .035f, lowest = .5735764f, across = .8191520f;
  const int side = up == 0 ? 1 : 0, ahead = 3 - up - side; // The other two axes.
  Vector v{};
  if (elevation >= 0) {
    const float a = azimuth/57.29578f, e = elevation/57.29578f;
    v[side] = std::sin(a)*std::cos(e), v[up] = std::sin(e), v[ahead] = std::cos(a)*std::cos(e);
  } else if (found) v = unit({found[0], found[1], found[2]});
  else return v[up] = 1, Light{v, .5f};
  if (v[up] < lowest) {
    const float flat = std::max(std::hypot(v[side], v[ahead]), 1e-6f);
    v[side] *= across/flat, v[up] = lowest, v[ahead] *= across/flat;
  }
  return {v, sun};
}

// Another light comes in within half a second, so that no shadow jumps. In another scene the last light is worth nothing, and
// the proof of the sun begins anew: until it is there, or for ten frames, no light throws a shadow. The first one then comes in
// where it stands, so nobody sees one swing.
class Follower {
  double last = 0;
  unsigned unsure = 0;
  bool fresh = true;

public:
  static constexpr unsigned patience = 10; // Frames.
  Light now{{0, 1, 0}, .5f, 0};
  void restart() { *this = {}; }
  const Light &step(Light wanted, double seconds, bool sure = true) {
    unsure = sure ? 0 : unsure+1;
    const float t = fresh ? 0 : float(1 - std::exp(-6*std::max(seconds-last, 0.)));
    last = seconds;
    if (!sure && unsure <= patience) {
      if (fresh) return now;
      wanted.towards = now.towards, wanted.softness = now.softness;
    }
    if (std::exchange(fresh, false)) return now = {wanted.towards, wanted.softness, 0};
    Vector v;
    for (int i = 0; i < 3; ++i) v[i] = now.towards[i] + t*(wanted.towards[i]-now.towards[i]);
    now = {length(v) > .1f ? unit(v) : wanted.towards, now.softness + t*(wanted.softness-now.softness), now.share + t*(wanted.share-now.share)};
    if (degrees(now.towards, wanted.towards) < .02f && std::abs(now.softness-wanted.softness) + std::abs(now.share-wanted.share) < 1e-3f) now = wanted;
    return now;
  }
};

} // namespace dxmt::sun
