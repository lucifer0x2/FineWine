// Which camera a picture is moved to: the one of the newest frame, carried on by the motion of the last two frames as far
// as that motion has been steady lately, and turned by the mouse movement the frame does not know yet. No Metal, no Wine.
#pragma once
#include "LateArm.hpp"
#include "LateMouse.hpp"
#include <utility>

namespace dxmt::late {

class Aim {
public:
  static constexpr double limit = 5; // Degrees. No picture is turned farther than this away from its frame.

private:
  struct Step { V3 turn, shift; }; // One frame's motion: radians, and metres seen from four metres away.
  View now;
  Motion motion;
  Step last;
  double along = 0, whole = 0, usual = 0, share = 0;
  bool pair = false, known = false;
  Arm arm;
  Mouse mouse;
  Angles turn;           // The newest frame's.
  double grip = 0;       // How much of the mouse is used: comes in over some frames, goes at once.
  int stopped = 0;
  double top = 9, bottom = -9; // Where the camera stopped while the mouse went on: the end of its way up and down.

  static double product(const Step &a, const Step &b) { return dot(a.turn, b.turn) + dot(a.shift, b.shift); }

  void restart(const View &camera) { // The motion ends here. What is known about the mouse and the arm stays.
    along = whole = usual = share = grip = 0;
    pair = known = false;
    now = camera;
  }

public:
  struct Shot { View camera; double turned = 0; bool moved = false, late = false; };
  struct Hand { // The mouse, for the camera of this moment. Times in milliseconds of Wine's clock.
    const Movements *moved = nullptr;
    std::array<double, Mouse::cuts> cut{}; // What this frame may know of it.
    double period = 1000./60;
  };

  // Once per frame, in order. `before` is the camera of the frame right before this one, not valid if there is none.
  void frame(const View &camera, const View &before) { frame(camera, before, Hand{}); }
  void frame(const View &camera, const View &before, const Hand &hand) {
    motionOf(camera, before);
    if (!hand.moved) { arm = {}, mouse.reset(), grip = 0, top = 9, bottom = -9; return; }
    if (now.valid) arm.frame(now, pair);
    if (pair) {
      const Angles a = angles(now, arm.up()), b = angles(before, arm.up());
      turn = {wrapped(a.yaw-b.yaw), a.pitch-b.pitch, a.roll};
    } else turn = {};
    mouse.frame(turn.yaw, turn.pitch, pair, hand.cut, hand.period, *hand.moved);
    if (pair) ends(angles(now, arm.up()).pitch, turn.pitch, mouse.pitchDue());
    const auto t = mouse.ahead(hand.cut[0], *hand.moved);
    const bool good = pair && std::fabs(turn.roll) < .02 && arm.trusted() && (t.yawKnown || t.pitchKnown);
    grip = good ? std::min(grip+.25, 1.) : 0;
  }

private:
  void ends(double pitch, double turned, double due) {
    if (pitch > top + 1e-4) top = 9; // It was something else: a menu.
    if (pitch < bottom - 1e-4) bottom = -9;
    // It stands, exactly, for two frames. One alone may be a hand that turns round.
    const int way = std::fabs(due) < 5e-4 || std::fabs(turned) > .02*std::fabs(due) ? 0 : due > 0 ? 1 : -1;
    if (way && way == std::exchange(stopped, way)) (way > 0 ? top : bottom) = pitch;
    stopped = way;
  }
  void motionOf(const View &camera, const View &before) {
    const bool had = pair;
    now = camera;
    pair = camera.valid && before.valid;
    if (!pair) return restart(camera);
    motion = Motion::between(before, now);
    const double turn = degrees(length(motion.turn)), way = length(now.eye - before.eye)/now.metre;
    const double lens = length(now.right)/length(before.right);
    if (turn > 20 || way > 1 + .11*turn || std::fabs(lens-1) > .02) return restart(camera); // Another shot, or a zoom.
    const Step step{motion.turn, (now.eye - before.eye)*(.25/now.metre)};
    const double size = std::sqrt(product(step, step));
    // How much of the last motion goes on, by least squares over the last frames.
    if (had && known) {
      along = .7*along + product(step, last);
      whole = .7*whole + product(last, last);
    }
    share = whole > 1e-12 ? std::clamp(along/whole, 0., 1.) : 0;
    if (share < .3 || size > .05 + 10*usual) share = 0;
    usual = .8*usual + .2*size;
    last = step;
    known = true;
  }

public:
  bool certain() const { return now.valid; }
  double steady() const { return share; }
  double holds() const { return grip; }
  const Mouse &hand() const { return mouse; }
  const Arm &hangs() const { return arm; }

  // The camera k frames after the newest one, turned to where the hand is at `time`. `goes`: so much of all this, 0 is the
  // newest frame as it is.
  Shot at(double k, const Movements *moved = nullptr, double time = 0, double goes = 1) const {
    Shot s{now};
    if (!pair || !now.valid || goes <= 0) return s;
    k *= goes;
    if (moved && grip > 0) {
      const auto t = mouse.ahead(time, *moved);
      double yaw = share*k*turn.yaw, pitch = share*k*turn.pitch;
      if (t.yawKnown) yaw += grip*(goes*t.yaw - yaw);
      if (t.pitchKnown) pitch += grip*(goes*t.pitch - pitch);
      const double held = angles(now, arm.up()).pitch;
      pitch = std::clamp(pitch, std::min(bottom - held, 0.), std::max(top - held, 0.));
      const double angle = degrees(std::hypot(yaw, pitch)), part = angle > limit ? limit/angle : 1;
      const V3 way = arm.way()*(k*arm.steady());
      s.turned = angle*part, s.late = true;
      s.moved = s.turned > 2e-3 || length(way) > 1e-4*now.metre;
      if (s.moved) s.camera = late::turned(now, arm.point(), way, arm.up(), yaw*part, pitch*part);
      return s;
    }
    const double angle = degrees(length(motion.turn));
    k *= share;
    if (std::fabs(k)*angle > limit) k = std::copysign(limit/angle, k);
    s.turned = std::fabs(k)*angle;
    s.moved = std::fabs(k) > 1e-3 && (s.turned > 2e-3 || std::fabs(k)*length(motion.shift) > 1e-4*now.metre);
    if (s.moved) s.camera = motion.carry(now, k);
    return s;
  }
};

} // namespace dxmt::late
