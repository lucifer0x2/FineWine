// The late camera's geometry: a camera, how it moved, where that motion goes on, and where a pixel lands. No Metal, no Wine.
#pragma once
#include <algorithm>
#include <cmath>

namespace dxmt::late {

struct V3 {
  double x = 0, y = 0, z = 0;
  V3 operator+(V3 o) const { return {x+o.x, y+o.y, z+o.z}; }
  V3 operator-(V3 o) const { return {x-o.x, y-o.y, z-o.z}; }
  V3 operator*(double s) const { return {x*s, y*s, z*s}; }
};
inline double dot(V3 a, V3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
inline double length(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 unit(V3 a) { const double l = length(a); return l > 0 ? a*(1/l) : a; }

struct M3 { // Columns.
  V3 x{1,0,0}, y{0,1,0}, z{0,0,1};
  V3 operator*(V3 v) const { return x*v.x + y*v.y + z*v.z; }
  M3 operator*(const M3 &o) const { return {*this*o.x, *this*o.y, *this*o.z}; }
  M3 turned() const { return {{x.x,y.x,z.x}, {x.y,y.y,z.y}, {x.z,y.z,z.z}}; }
  double determinant() const { return dot(x, cross(y, z)); }
  M3 inverse() const {
    const double d = 1/determinant();
    return M3{cross(y, z)*d, cross(z, x)*d, cross(x, y)*d}.turned();
  }
};

// A rotation as its axis times its angle, and back.
inline M3 rotation(V3 w) {
  const double angle = length(w);
  if (angle < 1e-12) return {};
  const V3 n = w*(1/angle);
  const double s = std::sin(angle), c = std::cos(angle);
  auto turn = [&](V3 v) { return v*c + cross(n, v)*s + n*(dot(n, v)*(1-c)); };
  return {turn({1,0,0}), turn({0,1,0}), turn({0,0,1})};
}
inline V3 axisAngle(const M3 &r) {
  const V3 v = V3{r.y.z-r.z.y, r.z.x-r.x.z, r.x.y-r.y.x}*.5;
  const double s = length(v), c = (r.x.x+r.y.y+r.z.z-1)*.5, angle = std::atan2(s, c);
  return s > 1e-12 ? v*(angle/s) : V3{};
}

// SceneView.hpp in double precision: place = eye + distance*(forward + x*right + y*up), distance = b/(z-a).
struct View {
  V3 eye, forward, right, up;
  double a = 0, b = 0, metre = 1;
  bool valid = false;
  template<class Scene> static View from(const Scene &s) {
    auto v = [](const float *p) { return V3{p[0], p[1], p[2]}; };
    return {v(s.eye), v(s.forward), v(s.right), v(s.up), s.a, s.b, s.metre > 0 ? s.metre : 1, s.valid > 0 && s.b != 0};
  }
  M3 axes() const { // Without the lens and the jitter: right, up, backward or forward, whichever is right-handed.
    const V3 r = unit(right), u = unit(up - r*dot(up, r));
    return {r, u, cross(r, u)};
  }
  View moved(const M3 &turn, V3 about, V3 shift) const { // Turned about a point, then shifted.
    View v = *this;
    v.eye = turn*(eye-about) + about + shift;
    v.forward = turn*forward;
    v.right = turn*right;
    v.up = turn*up;
    return v;
  }
};

inline V3 turnBetween(const View &a, const View &b) { return axisAngle(b.axes()*a.axes().turned()); }
inline double degrees(double radians) { return radians*(180/3.14159265358979323846); }

// The motion from one camera to the next as a screw, and a part or a multiple of it. A steady turn about a character that
// stands stays exactly that, however far it is carried.
struct Motion {
  V3 turn, shift; // Axis times angle, and where the point 0 (of `about`) goes along the screw.
  V3 about;       // The first eye: the sums stay small there.
  static Motion between(const View &from, const View &to) {
    Motion m;
    m.about = from.eye;
    m.turn = turnBetween(from, to);
    const V3 t = to.eye - from.eye;
    // The inverse of the screw's left Jacobian.
    const double q = length(m.turn), h = q*q;
    const double k = q < 1e-4 ? 1./12 + h/720 : (1 - q*std::sin(q)/(2*(1-std::cos(q))))/h;
    m.shift = t - cross(m.turn, t)*.5 + cross(m.turn, cross(m.turn, t))*k;
    return m;
  }
  View carry(const View &v, double k) const {
    const V3 w = turn*k, s = shift*k;
    const double q = length(w), h = q*q;
    const double f = q < 1e-4 ? .5 - h/24 : (1-std::cos(q))/h, g = q < 1e-4 ? 1./6 - h/120 : (q-std::sin(q))/(h*q);
    const V3 moved = s + cross(w, s)*f + cross(w, cross(w, s))*g;
    return v.moved(rotation(w), about, moved);
  }
};

// Where a pixel of the picture lands: (x, y, 1) of the source, in pixels, and its inverse distance i give the target's
// (x, y, 1) times how much farther away it is there.
struct Map {
  float m[3][4]{};
  static Map between(const View &from, const View &to, double width, double height) {
    // Pixels to the lens of `from`, over the world, to the lens of `to`, to pixels. Forward may be tilted by the jitter.
    const M3 lens = M3{to.right, to.up, to.forward}.inverse(), source{from.right, from.up, from.forward};
    const M3 h = lens*source;
    const V3 t = lens*(from.eye - to.eye);
    const M3 in{{2/width, 0, 0}, {0, -2/height, 0}, {-1, 1, 1}};            // pixel -> x, y, 1
    const M3 out{{width/2, 0, 0}, {0, -height/2, 0}, {width/2, height/2, 1}}; // x, y, 1 -> pixel
    const M3 p = out*h*in;
    const V3 s = out*t;
    Map r;
    const V3 c[4] = {p.x, p.y, p.z, s};
    for (int i = 0; i < 4; ++i) r.m[0][i] = float(c[i].x), r.m[1][i] = float(c[i].y), r.m[2][i] = float(c[i].z);
    return r;
  }
  V3 land(double x, double y, double inverse) const { // Pixel on the target and its inverse distance there.
    auto row = [&](int k) { return m[k][0]*x + m[k][1]*y + m[k][2] + m[k][3]*inverse; };
    const double w = row(2);
    return {row(0)/w, row(1)/w, inverse/w};
  }
};

} // namespace dxmt::late
