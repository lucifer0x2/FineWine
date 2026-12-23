// Decides when a camera may change the picture, from the median errors of checked frames. No Windows, no Metal.
//
// It has to be seen moving: any matrix that stays the same fits a picture that stands still. After sixteen frames in which
// it moved the picture and explained that four times better than no motion and than a pixel beside, it may be used.
//
// One impostor gets that far: the matrix of the frame before, which many games keep next to the right one. While the motion
// is steady both fit, and a pattern laid out with either sticks to the ground. They part when the motion changes. Then the
// right one fits as well as ever, and the other is off by half as much as its own motion one frame late, or more. A round
// of up to eight frames is compared with the same earlier one, so that even a slow change adds up, and every round has one
// vote. Four in favor and the camera is certain, the check rests and the other choices are dropped. Two against and it is
// out, until the rounds in favor outweigh them.
#pragma once
#include <algorithm>

namespace dxmt::camera {

class Trust {
public:
  static constexpr unsigned round = 8, resting = 16, moves = 16;
  static constexpr int sure = 4, out = -6;

  // `shift` is how far the camera moves the picture, in pixels. The errors are those of the camera and of its controls.
  // `end` says that this was the last frame of a round.
  void add(double shift, double own, double none, double late, double beside, bool end) {
    if (shift >= .5) {
      still = 0;
      moved = true;
      fits = own < .25*std::min(none, beside) ? fits+1 : fits - std::min(fits, 3u);
      if (late > .3*beside && own < .02) { // The motion has changed by a third of a pixel, and the picture is no other one.
        favor += own < .2*late;
        against += own > .4*std::max(late, beside);
      }
    } else ++still;
    if (!end) return;
    // Something moves that the camera does not know. For one round that may be a cut or a large thing close by.
    wrong = own > 2e-4 && own > .5*std::min(none, beside) ? wrong+1 : 0;
    if (wrong == 2) certain = false, fits = 0, score = 0;
    if (favor > 4*against) score = std::min(score+1, 2*sure);
    else if (against > favor) score = std::max(score-3, out);
    if (score == out) suspect = true, certain = false;
    if (score >= sure) suspect = false;
    if (score >= sure && fits >= moves) certain = true;
    strange = usable() || suspect ? 0 : strange+moved;
    favor = against = 0;
    moved = false;
  }

  void restart() { *this = {}; }
  bool usable() const { return certain || (fits >= moves && !suspect); }
  bool settled() const { return certain; }
  // It cannot be the camera, or not any more. A buffer that nobody fills looks like this after a while.
  bool failed() const { return wrong >= 15 || strange >= 40; }
  // Whether every frame of a round is worth a check, or only the last one. And after how many frames the next round
  // begins. A certain camera costs next to nothing, and the first doubt ends the rest.
  bool closely() const { return wrong || (still <= 30 && !rests()); }
  unsigned period() const { return rests() ? resting : round; }

private:
  unsigned fits = 0, wrong = 0, still = 0, strange = 0, favor = 0, against = 0;
  int score = 0;
  bool certain = false, suspect = false, moved = false;
  bool rests() const { return certain && !wrong && score >= sure; }
};

} // namespace dxmt::camera
