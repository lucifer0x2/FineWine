// Boxes, coarse balls and rays against them, worked out on the CPU, for probe.mm. Everything in metres.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

struct V { float x, y, z; };
static V operator+(V a, V b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
static V operator-(V a, V b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
static V operator*(V a, float s) { return {a.x*s, a.y*s, a.z*s}; }
static float dot(V a, V b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static V cross(V a, V b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
static V unit(V a) { return a*(1/std::sqrt(dot(a, a))); }

struct Box { V lo, hi; };
struct Mesh { std::vector<V> corners; Box around; };

static float hit(const Box &b, V o, V d, bool behind = false) { // Distance along the ray, or infinity. `behind`: where it leaves.
  float near = 1e-4f, far = 1e9f;
  for (int k = 0; k < 3; ++k) {
    const float i = 1/(&d.x)[k], s = ((&b.lo.x)[k]-(&o.x)[k])*i, t = ((&b.hi.x)[k]-(&o.x)[k])*i;
    near = std::max(near, std::min(s, t)), far = std::min(far, std::max(s, t));
  }
  return near <= far ? behind ? far : near : INFINITY;
}
static float hit(const Mesh &m, V o, V d, bool behind = false, V *normal = nullptr) {
  float best = INFINITY, last = 0;
  if (hit(m.around, o, d, true) == INFINITY) return INFINITY;
  for (size_t i = 0; i < m.corners.size(); i += 3) {
    const V a = m.corners[i], e = m.corners[i+1]-a, f = m.corners[i+2]-a, p = cross(d, f), s = o-a, q = cross(s, e);
    const float det = dot(e, p), u = dot(s, p)/det, v = dot(d, q)/det, t = dot(f, q)/det;
    if (!(std::abs(det) > 1e-12f && u >= 0 && v >= 0 && u+v <= 1 && t > 1e-4f)) continue;
    if (t < best && normal) *normal = unit(cross(e, f));
    best = std::min(best, t), last = std::max(last, t);
  }
  return behind && last > 0 ? last : best;
}
static Mesh mesh(const Box &c) {
  Mesh m{{}, c};
  for (int k = 0; k < 6; ++k) for (int v : {0, 1, 2, 2, 1, 3}) {
    const int s = k%3, p = (s+1)%3, q = (s+2)%3;
    V at;
    (&at.x)[s] = k < 3 ? (&c.lo.x)[s] : (&c.hi.x)[s];
    (&at.x)[p] = v & 1 ? (&c.hi.x)[p] : (&c.lo.x)[p];
    (&at.x)[q] = v & 2 ? (&c.hi.x)[q] : (&c.lo.x)[q];
    m.corners.push_back(at);
  }
  return m;
}
static Mesh ball(V c, float r, int sides, int rings) { // Coarse, as the head of a figure in a game.
  Mesh m{{}, {c - V{r, r, r}, c + V{r, r, r}}};
  const auto at = [&](int i, int j) {
    const float a = 6.2831853f*i/sides, b = 3.1415927f*j/rings;
    return c + V{std::sin(b)*std::cos(a), std::cos(b), std::sin(b)*std::sin(a)}*r;
  };
  for (int j = 0; j < rings; ++j) for (int i = 0; i < sides; ++i) for (V v : {at(i, j), at(i+1, j), at(i, j+1), at(i+1, j), at(i+1, j+1), at(i, j+1)}) m.corners.push_back(v);
  return m;
}

// What stands on the ground, as the options of the probe say.
struct Stage {
  std::vector<Box> walls;
  std::vector<Mesh> figures; // Bodies, then the outlines around them.
  size_t one, bodies;        // Parts of the first figure, and parts of all.
  float x, z;                // Where the first one stands.
};
template<class Get> static Stage arrange(Get get, V sun) {
  Stage out;
  auto &[walls, figures, one, bodies, x, z] = out;
  x = get("x", .3f), z = get("z", 1.5f);
  const float lift = get("lift", 0);
  if (get("figure", 1)) figures = {mesh({{x-.2f, lift, z-.15f}, {x+.2f, lift+1.1f, z+.15f}}), mesh({{x-.15f, lift+1.05f, z-.15f}, {x+.15f, lift+1.7f, z+.15f}})};
  // Arms towards a second figure behind a thin wall, the gap being the way from each to the wall. The first one is in the picture,
  // the second is not. A figure's parts are the body, the head and the arm.
  const float gap = get("beside", 0);
  if (gap && get("arms", 1)) figures.push_back(mesh({{x-.05f, .9f, z}, {x+.05f, 1, z+gap-.012f}}));
  one = figures.size();
  if (gap && get("other", 1)) for (size_t i = 0; i < one; ++i) { // The same on the other side.
    const Box &c = figures[i].around;
    figures.push_back(mesh({{c.lo.x+.02f, c.lo.y, 2*(z+gap)-c.hi.z}, {c.hi.x+.02f, c.hi.y, 2*(z+gap)-c.lo.z}}));
  }
  if (gap) walls = {{{x-2, 0, z+gap-.01f}, {x+2, 2.4f, z+gap+.01f}}};
  const V head = {x, 1.2f, z-1};
  if (get("ball", 0)) figures = {ball(head, .4f, 16, 10)};
  if (get("arm", 0)) { // Between the sun and the ball or the figure, close to it.
    const V arm = get("ball", 0) ? head + sun*(.4f + get("arm", 0)) : V{x, .8f, z-.15f} + sun*get("arm", 0);
    figures.push_back(mesh({arm - V{.06f, .3f, .06f}, arm + V{.06f, .3f, .06f}}));
  }
  // A high wall that keeps the sun from the figure and its surroundings, drawn, and with 2 also known as scenery.
  if (get("block", 0)) walls = {{{x-1.6f, 0, z-3}, {x-1.5f, 4, z+3}}};
  if (get("wall", 0)) walls = {{{x-get("wall", 0), 0, z-.6f}, {x+get("wall", 0), get("height", 2.4f), z-.5f}}};

  // The dark line around a figure: the back faces of the same boxes, a little larger.
  bodies = figures.size();
  if (get("outline", 0)) for (size_t i = 0; i < bodies; ++i) {
    const float by = get("hull", .03f);
    const V more = {by, by, by};
    figures.push_back(mesh({figures[i].around.lo-more, figures[i].around.hi+more}));
  }

  if (const float close = get("sheet", 0)) walls = {{{x-1.5f, 0, z-.151f-close}, {x+1.5f, 2.4f, z-.15f-close}}}; // A thin one right in front of it.
  return out;
}
