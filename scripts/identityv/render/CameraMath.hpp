// Tells camera matrices from other numbers, by their shape alone. Points are columns: clip = M * point, and the
// rows of M are called x, y, z and w. No Windows, no Metal, so the tests can run it on made-up matrices.
#pragma once
#include "SceneView.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

namespace dxmt::camera {

using Vector = std::array<double, 3>;
struct Matrix { double m[4][4]; };

inline double dot(const double *a, const double *b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; }

inline Matrix operator*(const Matrix &a, const Matrix &b) {
  Matrix out{};
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c)
      for (int k = 0; k < 4; ++k) out.m[r][c] += a.m[r][k]*b.m[k][c];
  return out;
}

// Gauss with pivots. False if the matrix cannot be inverted.
inline bool invert(const Matrix &in, Matrix &out) {
  double a[4][8]{};
  for (int r = 0; r < 4; ++r) {
    std::copy(in.m[r], in.m[r]+4, a[r]);
    a[r][4+r] = 1;
  }
  for (int c = 0; c < 4; ++c) {
    int best = c;
    for (int r = c+1; r < 4; ++r) if (std::abs(a[r][c]) > std::abs(a[best][c])) best = r;
    if (!(std::abs(a[best][c]) > 1e-12)) return false;
    if (best != c) std::swap(a[best], a[c]);
    const double scale = 1/a[c][c];
    for (double &v : a[c]) v *= scale;
    for (int r = 0; r < 4; ++r) {
      const double f = a[r][c];
      if (r != c && f) for (int k = 0; k < 8; ++k) a[r][k] -= f*a[c][k];
    }
  }
  for (int r = 0; r < 4; ++r) std::copy(a[r]+4, a[r]+8, out.m[r]);
  return true;
}

// 16 floats as the CPU wrote them, or 12 with the last row left out. `columns` says that every register holds a
// column of M. False for anything that is no plain number of a sane size, or for a block that is mostly empty.
inline bool load(const float *in, bool columns, bool three, Matrix &out) {
  float v[16]{};
  std::memcpy(v, in, three ? 48 : 64);
  if (three) v[15] = 1;
  int some = 0;
  for (int i = 0; i < 16; ++i) {
    if (!(std::abs(v[i]) < 1e9f)) return false;
    some += v[i] != 0;
    out.m[columns ? i%4 : i/4][columns ? i/4 : i%4] = v[i];
  }
  return some >= 4;
}

// What a perspective camera's matrix consists of. Depth is a + b/distance.
struct Lens {
  double fx, fy, jitterX, jitterY, a, b, scale;
  double nearest() const { return b < 0 ? -b/a : b/(1-a); }
  double farthest() const { // 0 stands for no limit.
    const double d = b < 0 ? 1-a : -a;
    return std::abs(d) < 1e-7 ? 0 : b/d;
  }
  double degrees() const { return 2*std::atan(1/fy)*180/3.14159265358979; }
  double aspect() const { return fy/fx; }
};

// Rows x, y and w of projection * rigid motion are at right angles, and z runs along w. A shift of the picture by a
// share of a pixel tilts x and y towards w, which is taken out first. Orthographic matrices have no w and fail.
inline bool perspective(const Matrix &m, Lens &lens) {
  const double *x = m.m[0], *y = m.m[1], *z = m.m[2], *w = m.m[3], ww = dot(w, w);
  if (!(ww > 1e-6 && ww < 1e6)) return false;
  lens.scale = std::sqrt(ww);
  lens.jitterX = dot(x, w)/ww;
  lens.jitterY = dot(y, w)/ww;
  if (!(std::abs(lens.jitterX) < .05 && std::abs(lens.jitterY) < .05)) return false;
  double right[3], up[3], rest = 0;
  lens.a = dot(z, w)/ww;
  for (int i = 0; i < 3; ++i) {
    right[i] = x[i] - lens.jitterX*w[i];
    up[i] = y[i] - lens.jitterY*w[i];
    rest += std::pow(z[i] - lens.a*w[i], 2);
  }
  lens.fx = std::sqrt(dot(right, right)/ww);
  lens.fy = std::sqrt(dot(up, up)/ww);
  if (!(lens.fx > .2 && lens.fx < 30 && lens.fy > .2 && lens.fy < 30)) return false;
  if (std::abs(dot(right, up)) > 1e-3*lens.fx*lens.fy*ww || rest > 1e-8*ww) return false;
  lens.b = z[3] - lens.a*w[3];
  const double n = lens.nearest(), f = lens.farthest();
  return lens.a > -.5 && lens.a < 1.5 && n > 1e-4 && n < 1e4 && (f == 0 || (f > 2*n && f < 1e8));
}

// A turn and a shift, with one size for all directions. `size` is 1 for a view.
inline bool rigid(const Matrix &m, double &size) {
  if (std::abs(m.m[3][0]) + std::abs(m.m[3][1]) + std::abs(m.m[3][2]) + std::abs(m.m[3][3]-1) > 1e-6) return false;
  size = std::sqrt(dot(m.m[0], m.m[0]));
  if (!(size > 1e-3 && size < 1e3)) return false;
  for (int r = 0; r < 3; ++r)
    for (int k = r; k < 3; ++k)
      if (std::abs(dot(m.m[r], m.m[k])/(size*size) - (r == k)) > 2e-3) return false;
  const bool shifted = m.m[0][3] || m.m[1][3] || m.m[2][3];
  const bool turned = std::abs(m.m[0][0]-size) + std::abs(m.m[1][1]-size) + std::abs(m.m[2][2]-size) > 1e-6*size;
  return shifted || turned;
}

// Where the camera is and where it looks, in the units of the world matrix it came from.
struct Pose { Vector eye, forward, up; };

inline Pose pose(const Matrix &m, const Lens &lens) {
  Pose p{};
  const double *w = m.m[3], s = lens.scale;
  const double tx = (m.m[0][3] - lens.jitterX*w[3])/(lens.fx*s), ty = (m.m[1][3] - lens.jitterY*w[3])/(lens.fy*s);
  for (int i = 0; i < 3; ++i) {
    const double right = (m.m[0][i] - lens.jitterX*w[i])/(lens.fx*s);
    p.up[i] = (m.m[1][i] - lens.jitterY*w[i])/(lens.fy*s);
    p.forward[i] = w[i]/s;
    p.eye[i] = -(right*tx + p.up[i]*ty + p.forward[i]*w[3]/s)/s;
  }
  return p;
}

// The same for a package. Taking the jitter out of x and y is a shift of forward.
inline SceneView sight(const Matrix &m, const Lens &lens, double metre) {
  const auto p = pose(m, lens);
  const double *w = m.m[3], s = lens.scale;
  SceneView v;
  for (int i = 0; i < 3; ++i) {
    const double right = (m.m[0][i] - lens.jitterX*w[i])/(lens.fx*lens.fx*s), up = p.up[i]/lens.fy;
    v.eye[i] = float(p.eye[i]);
    v.right[i] = float(right);
    v.up[i] = float(up);
    v.forward[i] = float(p.forward[i] - lens.jitterX*right - lens.jitterY*up);
  }
  v.metre = float(metre);
  v.a = float(lens.a);
  v.b = float(lens.b/s);
  v.valid = 1;
  return v;
}

// The same camera up to the last digits. Shifts may differ a little more, because they lose digits far from the origin.
inline bool same(const Matrix &a, const Matrix &b) {
  for (int r = 0; r < 4; ++r) {
    const double size = std::sqrt(std::max(dot(a.m[r], a.m[r]), 1e-12));
    for (int c = 0; c < 3; ++c) if (std::abs(a.m[r][c]-b.m[r][c]) > 2e-5*size) return false;
    if (std::abs(a.m[r][3]-b.m[r][3]) > 2e-4*size + 2e-6*std::abs(a.m[r][3])) return false;
  }
  return true;
}

} // namespace dxmt::camera
