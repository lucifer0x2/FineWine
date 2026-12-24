// How a program's camera hangs behind its character: the point it turns about, seen from the camera, and which way is up
// in the world. A camera at the character's eyes has an arm of length 0. No Metal, no Wine.
#pragma once
#include "LateMath.hpp"

namespace dxmt::late {

class Arm {
  V3 eyes[3];
  M3 axes[3];
  int known = 0;
  double normal[3][3]{}, right[3]{};  // Least squares over the last seconds.
  V3 arm;                             // In the camera's axes.
  double error = 0, asked = 0;        // What the arm does not explain, squared, and by how many frames.
  V3 last;                            // The point's last way, and how much of it goes on, by least squares.
  double along = 0, ways = 0, metre = 1;
  V3 votes;                           // For the world's up.

public:
  void frame(const View &v, bool goesOn) {
    if (!goesOn) known = 0, along = ways = 0;
    metre = v.metre;
    eyes[2] = eyes[1], eyes[1] = eyes[0], eyes[0] = v.eye;
    axes[2] = axes[1], axes[1] = axes[0], axes[0] = v.axes();
    const V3 u = axes[0].y;
    votes = votes*.98 + V3{std::copysign(u.x*u.x, u.x), std::copysign(u.y*u.y, u.y), std::copysign(u.z*u.z, u.z)}*.02;
    known = std::min(known+1, 3);
    if (known > 1) {
      const V3 w = way();
      if (known > 2) along = .7*along + dot(w, last), ways = .7*ways + dot(last, last);
      last = w;
    }
    if (known < 3) return;
    // The point is place + axes*arm, and over three frames it goes on evenly: the bends of the eye's way come from turning.
    const V3 bend = eyes[0] - eyes[1]*2 + eyes[2];
    const V3 c[3] = {axes[0].x - axes[1].x*2 + axes[2].x, axes[0].y - axes[1].y*2 + axes[2].y, axes[0].z - axes[1].z*2 + axes[2].z};
    const double size = dot(c[0], c[0]) + dot(c[1], c[1]) + dot(c[2], c[2]);
    if (size < 1e-9) return; // No turn, or one so even that it says nothing.
    for (int i = 0; i < 3; ++i) {
      for (int j = 0; j < 3; ++j) normal[i][j] = .98*normal[i][j] + dot(c[i], c[j]);
      right[i] = .98*right[i] - dot(c[i], bend);
    }
    // A little pull to 0 for the directions that no turn has shown.
    M3 n{{normal[0][0], normal[0][1], normal[0][2]}, {normal[1][0], normal[1][1], normal[1][2]}, {normal[2][0], normal[2][1], normal[2][2]}};
    const double pull = 1e-4*(n.x.x + n.y.y + n.z.z);
    n.x.x += pull, n.y.y += pull, n.z.z += pull;
    arm = n.inverse()*V3{right[0], right[1], right[2]};
    const V3 rest = bend + c[0]*arm.x + c[1]*arm.y + c[2]*arm.z;
    error = .98*error + std::min(dot(rest, rest), v.metre*v.metre), asked = .98*asked + 1;
  }
  // The arm is known to a fourth of a metre: a turn of 5 degrees then moves the character by 2 centimetres. And the point
  // goes its way evenly, to 3 centimetres: one that is thrown about says nothing about an arm.
  bool trusted() const {
    const double told = std::min(normal[0][0], normal[2][2]), rest = error/(3*asked)/(metre*metre);
    return known == 3 && asked > 8 && rest < .06*told && rest < .0009;
  }
  double steady() const { const double s = ways > 0 ? std::clamp(along/ways, 0., 1.) : 0; return s < .3 ? 0 : s; }
  V3 point() const { return eyes[0] + axes[0]*arm; }
  V3 way() const { return point() - (eyes[1] + axes[1]*arm); } // Of the point, in the last frame.
  V3 inCamera() const { return arm; }
  // The axis of the world that is up, or down where a program counts so.
  V3 up() const {
    const double x = std::fabs(votes.x), y = std::fabs(votes.y), z = std::fabs(votes.z);
    return y >= x && y >= z ? V3{0, std::copysign(1, votes.y), 0} : z >= x ? V3{0, 0, std::copysign(1, votes.z)} : V3{std::copysign(1, votes.x), 0, 0};
  }
};

// Yaw about `up` and pitch, in radians, so that  turned(v, about, yaw, pitch)  brings one camera's direction to the other's.
struct Angles { double yaw = 0, pitch = 0, roll = 0; };
inline Angles angles(const View &v, V3 up) {
  const V3 e = std::fabs(up.x) < .5 ? V3{1,0,0} : V3{0,1,0}, a = unit(e - up*dot(e, up)), b = cross(up, a);
  const M3 m = v.axes();
  const V3 f = m.z*(dot(m.z, v.forward) < 0 ? -1. : 1.);
  return {std::atan2(dot(f, b), dot(f, a)), std::asin(std::clamp(dot(f, up), -1., 1.)), dot(m.x, up)};
}
inline View turned(const View &v, V3 about, V3 shift, V3 up, double yaw, double pitch) {
  const M3 m = v.axes();
  const V3 f = m.z*(dot(m.z, v.forward) < 0 ? -1. : 1.), side = unit(cross(f, up)); // Turning about `side` raises f towards up.
  return v.moved(rotation(up*yaw)*rotation(side*pitch), about, shift);
}
inline double wrapped(double a) { return std::remainder(a, 2*3.14159265358979323846); }

} // namespace dxmt::late
