// Included by LatePresenter.hpp: from a finished picture to the display. The system calls back when a picture is there, on
// a thread of its own and perhaps while it is handed the next one. So this has a lock of its own, and nobody holds it, or
// the presenter's, during a call to Metal or Core Animation that may wait. Objective-C++ with ARC.
#pragma once
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <vector>
#include "LateClock.hpp"

namespace dxmt::late {

class Handover : public std::enable_shared_from_this<Handover> {
  struct Told { uint64_t id; double at; };
  std::mutex lock;
  std::condition_variable less;
  Way way;
  Stairs stairs;
  Lead start;
  std::vector<Told> away;   // Pictures that were told a time and are not on the display yet.
  uint64_t ids = 0;
  int drawing = 0;          // Pictures that the GPU works on.
  bool busy = false;        // The thread uses the layer.
  uint64_t generation = 0;  // Every time the layer goes back to DXMT.
  std::atomic<int> unseen{0};
  std::atomic<uint64_t> lost{0};

public:
  struct Picture { uint64_t frame, id; bool timed; double show, refresh; };

  // Pictures in a row that did not reach the display: the window is covered.
  bool covered() const { return unseen >= 12; }
  // The last picture of this frame was dropped by the display or not finished by the GPU: it has to come again.
  bool again(uint64_t frame) const { return lost == frame && !covered(); }
  int queued() { std::lock_guard hold(lock); return int(away.size()); }

  // The thread uses the layer from here to leave(), for a picture of this generation.
  uint64_t enter() { std::lock_guard hold(lock); busy = true; return generation; }
  void leave() { std::lock_guard hold(lock); busy = false; less.notify_all(); }
  // The last moment before a picture is handed over. False: the layer has been called back, and it must not be. After a
  // claim, empty() waits for it.
  bool claim(uint64_t mine, Picture &p) {
    const double now = CACurrentMediaTime();
    std::lock_guard hold(lock);
    if (mine != generation) return false;
    ++drawing, p.id = ++ids;
    if (p.timed) away.push_back({p.id, now});
    lost = 0;
    return true;
  }
  void recall() { std::lock_guard hold(lock); ++generation; }
  // Whether nobody uses the layer and nothing is under way that could come after the program's next picture. Waits for it.
  // A picture of which the system has said nothing for half a second will not come any more.
  bool empty(double seconds) {
    std::unique_lock hold(lock);
    return less.wait_for(hold, std::chrono::duration<double>(seconds), [&] {
      std::erase_if(away, [old = CACurrentMediaTime() - .5](auto &t) { return t.at < old; });
      return !busy && !drawing && away.empty();
    });
  }

  void anotherDisplay() { std::lock_guard hold(lock); way.anew(), stairs = {}, start = {}; }
  // How the next picture goes: with a time or without.
  bool timed(double width, double height) {
    std::lock_guard hold(lock);
    way.covers(width, height);
    return way.timed();
  }
  // Whether this refresh gets no new picture, so that the queue is short again.
  bool leaveOut(double time, bool calm) {
    std::lock_guard hold(lock);
    if (!stairs.leaveOut(time, calm)) return false;
    start.slipped(time);
    return true;
  }
  // How long before a refresh the work for it begins. 0: when the one before begins, that is at once.
  double lead(double time) { std::lock_guard hold(lock); return start.at(time); }

  // A claimed picture, for the refresh that ends at `show`. `done` hears when the GPU has finished it.
  void hand(id<MTLCommandBuffer> b, id<CAMetalDrawable> drawable, Picture p, void (^done)()) {
    auto self = shared_from_this();
    auto finished = std::make_shared<std::atomic<double>>(0);
    [b addCompletedHandler:^(id<MTLCommandBuffer> c) {
      if (c.status == MTLCommandBufferStatusCompleted) *finished = c.GPUEndTime; else self->lost = p.frame;
      done();
      std::lock_guard hold(self->lock);
      if (!--self->drawing) self->less.notify_all();
    }];
    [drawable addPresentedHandler:^(id<MTLDrawable> d) {
      const double at = d.presentedTime;
      self->unseen = at > 0 ? 0 : self->unseen + 1;
      if (at <= 0) self->lost = p.frame;
      std::lock_guard hold(self->lock);
      if (std::erase_if(self->away, [&](auto &t) { return t.id == p.id; })) self->less.notify_all();
      if (at <= 0) return;
      self->stairs.seen((at - p.show)/p.refresh);
      if (!p.timed && *finished > 0) self->way.appeared(at - *finished, p.refresh);
    }];
    if (p.timed) [b presentDrawable:drawable atTime:p.show - p.refresh]; else [b presentDrawable:drawable];
    [b commit];
  }
};

} // namespace dxmt::late
