// Included by LateNative.cpp: a thread that ticks with the display. At every refresh it shows the newest finished frame,
// moved to the camera of this moment. DXMT hands frames over and goes on. It waits in two cases, each time for one frame at
// most: when the program itself has asked to wait for the display, and when the layer goes back to it. No lock is held
// while Metal, Core Animation or an allocation is called. Objective-C++ with ARC. Nothing here runs Wine's code.
#pragma once
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include "LateAim.hpp"
#include "../LateCall.h"
#include "LateClock.hpp"
#include "LateHand.hpp"
#include "LateHandover.hpp"
#include "LateWarper.hpp"
#include "LateProbe.hpp"
#include "LateTimer.hpp"

namespace dxmt::late {

class Presenter : public std::enable_shared_from_this<Presenter> {
  CAMetalLayer *layer;
  id<MTLDevice> device;
  id<MTLLibrary> library;
  id<MTLCommandQueue> queue;
  std::shared_ptr<Handover> out = std::make_shared<Handover>();
  std::mutex lock;                 // Of the following until `filling`.
  std::condition_variable turn;    // A frame was shown or has become free.
  Ring ring;
  Clock clock;
  struct Seen { uint64_t number; View now, before; std::array<double, Mouse::cuts> cut; bool mouse; };
  std::deque<Seen> seen;           // The cameras of all frames in order, also of those that are never shown.
  bool direct = true;              // The layer is DXMT's.
  std::array<Kept, Ring::size> kept; // Each belongs to who holds it in the ring.
  int filling = -1;                // The encoding thread's own, like the next one.
  bool waited = false;             // In this Present.
  bool given = false;              // The layer was the thread's.
  std::atomic<int> ready{0};       // 1 yes, 2 never.
  std::atomic<double> tock{0};     // Seconds of a refresh.
  std::atomic<double> ticked{0};   // When the display was last heard of.
  Aim aim;                         // The thread's own, like all that follow.
  Hand hand;
  Rate rate;
  double looked = 0, handled = 0;
  bool moved = false, mouse = false;
  Warper warper, taker;            // `taker` fills on the program's queue, for the encoding thread.
  Probe probe;
  Timer timer;

  void run() {
    pthread_setname_np("late camera");
    if (!queue || !warper.open(device, library)) { ready = 2; return; }
    taker = warper; // The program's threads touch it only once `ready` says so.
    timer.run(layer, shared_from_this(), ^(bool good) { ready = good ? 1 : 2; }, ^(double began, double show) { tick(began, show); }); // Only this thread calls it.
  }

  // The hand is looked at once a refresh, at the refresh's own time: then the picture's steps are as even as the hand's.
  Aim::Shot shot(const Kept &f, double show, double &k) {
    const double goes = clock.goes(f.start, show), ahead = clock.ahead(f.start, show);
    k = goes*ahead;
    if (!f.fits || !f.now.valid || out->covered()) return {};
    return aim.at(ahead, mouse ? &hand.moved : nullptr, looked, goes);
  }
  // With the lock held: the frame for this refresh, and whether its picture differs from the one on the display. -1: none.
  int choose(double show, double refresh, bool &first) {
    const int i = ring.choose(show, refresh, first);
    while (i >= 0 && !seen.empty() && seen.front().number <= ring.number(i)) {
      const auto &c = seen.front();
      mouse = c.mouse && Hand::on();
      aim.frame(c.now, c.before, {mouse ? &hand.moved : nullptr, c.cut, clock.period()*1000});
      seen.pop_front();
    }
    return i;
  }

  // The display's word that the refresh from `began` to `show` has begun: the time to work for the picture after it, or, with
  // a lead, to wait until so long before the next one and to work for that.
  void tick(double began, double show) {
    const double refresh = show - began;
    if (refresh <= 0 || show < handled + .5*refresh) return; // One that came while the last one was held up.
    handled = show;
    ticked = CACurrentMediaTime();
    if (rate.tick(refresh)) { out->anotherDisplay(); std::lock_guard hold(lock); clock.again(); }
    tock = rate.refresh();
    if (const double lead = out->lead(ticked); lead > 0 && lead < .8*refresh) Timer::until(began = show - lead), show += refresh;
    auto look = [&] { hand.take(), looked = Hand::clock() - (CACurrentMediaTime() - began)*1000; };
    look();
    int i;
    bool first, rests = false;
    double k;
    uint64_t mine = 0;
    {
      std::lock_guard hold(lock);
      if (direct || (i = choose(show, refresh, first)) < 0) return;
      const auto s = shot(kept[i], show, k);
      const bool again = out->again(ring.number(i));
      if ((!first && !moved && !s.moved && !again) || (!first && out->leaveOut(ticked, s.turned < .05))) {
        if (!probe.watches()) return ring.release(i);
        rests = true;
      } else mine = out->enter();
    }
    if (rests) return watch(i, false);
    id<CAMetalDrawable> drawable = [layer nextDrawable]; // May wait.
    ticked = CACurrentMediaTime(); // It was not the display that said nothing.
    if (const double late = std::floor((ticked - began)/refresh); late > 0) began += late*refresh, show += late*refresh, handled += late*refresh; // It did.
    look();
    Aim::Shot s;
    uint64_t number;
    {
      std::lock_guard hold(lock);
      ring.release(i);
      if (!drawable || direct || (i = choose(show, refresh, first)) < 0) return out->leave(); // The frame has its turn at the next refresh.
      s = shot(kept[i], show, k);
      number = ring.number(i);
    }
    draw(drawable, i, first, s, k, {number, 0, false, show, refresh}, mine, began);
    out->leave();
  }

  void draw(id<CAMetalDrawable> drawable, int i, bool first, Aim::Shot &s, double k, Handover::Picture picture, uint64_t mine, double began) {
    auto &f = kept[i];
    id<MTLTexture> to = drawable.texture;
    if (to.width != f.shown.width || to.height != f.shown.height || to.pixelFormat != f.shown.pixelFormat) s.moved = false; // Resized since.
    const CGSize size = layer.bounds.size;
    picture.timed = out->timed(size.width*to.width, size.height*to.height);
    auto self = shared_from_this();
    auto done = ^{ std::lock_guard hold(self->lock); self->ring.release(i); self->turn.notify_all(); };
    auto b = [queue commandBuffer];
    if (!b) return done();
    s.moved = s.moved && warper.warp(b, f, s.camera, k, to);
    if (!s.moved) warper.plain(b, f, to);
    probe.picture(b, drawable, picture.frame, picture.show, k, s.turned, f.start, s.late ? s.camera : View{}, looked, aim, picture.timed, out->queued(), began, hand.taken());
    probe.slow();
    if (!out->claim(mine, picture)) { // Not shown. A buffer that is never committed would take a place in the queue.
      [b addCompletedHandler:^(id<MTLCommandBuffer>) { done(); }];
      return [b commit];
    }
    {
      std::lock_guard hold(lock);
      if (first) clock.shown(f.start, picture.show);
      ring.shown(i, picture.show);
      turn.notify_all();
      if (probe.watches()) ring.hold(i);
    }
    moved = s.moved;
    out->hand(b, drawable, picture, done);
    if (probe.watches()) watch(i, first);
  }
  // For the tests, see LateProbe.hpp. Gives the frame back.
  void watch(int i, bool first) {
    auto &f = kept[i];
    probe.still(first, [&](id<MTLCommandBuffer> c, id<MTLTexture> t, double ahead) { warper.warp(c, f, aim.at(ahead).camera, ahead*aim.steady(), t); }, f, queue, ring.number(i));
    std::lock_guard hold(lock);
    ring.release(i);
    turn.notify_all();
  }

  // The display has said nothing for two refreshes: the window is on none, or the display sleeps.
  bool silent() const { return CACurrentMediaTime() - ticked > 2*tock; }
  // A place for the program's next frame, on the encoding thread. Waits once in a Present, for one frame at most: all of them
  // taken means that the GPU is that far behind. `after`: the program waits for the display. At most two frames lie ahead of
  // it then, as when the drawables held it up. False: not even after the wait.
  bool place(double after = 0) {
    std::unique_lock hold(lock);
    auto good = [&] { return (filling >= 0 || (filling = ring.take()) >= 0) && (after <= 0 || direct || ring.waiting() < 2); };
    if (good()) return true;
    return !std::exchange(waited, true) && !silent() && turn.wait_for(hold, std::chrono::duration<double>(std::clamp(after, 1./60, .05)), good);
  }

public:
  Presenter(CAMetalLayer *l, id<MTLDevice> d, id<MTLLibrary> code) : layer(l), device(d), library(code) {
    queue = [device newCommandQueue];
    queue.label = @"late camera";
  }

  void start() {
    auto self = new std::shared_ptr<Presenter>(shared_from_this());
    pthread_t thread;
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    auto body = [](void *p) -> void * {
      std::unique_ptr<std::shared_ptr<Presenter>> self(static_cast<std::shared_ptr<Presenter> *>(p));
      (*self)->run();
      return nullptr;
    };
    if (pthread_create(&thread, &attributes, body, self)) { delete self; ready = 2; }
    pthread_attr_destroy(&attributes);
  }
  int state() const { return ready; }
  double refresh() const { return tock; }

  // From here on nothing late is handed over. True once what was is through: then the layer is DXMT's. False: not yet, and
  // nothing may come in between. Waits for it, a few milliseconds, once.
  bool stop(bool forGood) {
    bool begins;
    {
      std::lock_guard hold(lock);
      if (filling >= 0) ring.drop(std::exchange(filling, -1));
      waited = false;
      if ((begins = !std::exchange(direct, true))) {
        out->recall();
        ring.forget();
        clock.reset();
        seen.clear();
        turn.notify_all();
      }
    }
    if (forGood) timer.end();
    const bool free = out->empty(begins || forGood ? .05 : 0);
    if (free && std::exchange(given, false)) probe.free();
    return free;
  }

  template<class Wait, class Update>
  bool capture(id<MTLCommandBuffer> b, const Kept &facts, id<MTLTexture> color, id<MTLTexture> depth, id<MTLTexture> motion, Wait &&wait, Update &&update) {
    if (!place()) return false;
    auto &f = kept[filling];
    f.now = facts.now;
    f.before = facts.before;
    f.ease = facts.ease;
    f.by = b;
    return f.fits = taker.capture(b, f, color, depth, motion, wait, update);
  }
  template<class Wait, class Update>
  void finish(id<MTLCommandBuffer> b, bool light, id<MTLTexture> back, Wait &&wait, Update &&update) {
    if (filling < 0 || !kept[filling].fits) return taker.pass(b, wait, update); // DXMT counts on the fences.
    kept[filling].light = light;
    kept[filling].fits = taker.finish(b, kept[filling], back, wait, update);
  }
  id<MTLTexture> target(NSUInteger w, NSUInteger h, MTLPixelFormat format, double after) {
    const bool captured = filling >= 0;
    const bool room = !silent() && w && h && place(after);
    waited = false;
    if (!room) return nil;
    auto &f = kept[filling];
    if (!captured) f.fits = false, f.now = f.before = {}, f.by = nil;
    return taker.finished(f, w, h, format) ? f.shown : nil;
  }
  void submit(id<MTLCommandBuffer> b, bool fits, bool mouse, const WMTLateStampData &began, const WMTLateStampData &drawn, double after) {
    if (filling < 0) return;
    const int i = std::exchange(filling, -1);
    auto self = shared_from_this();
    [b addCompletedHandler:^(id<MTLCommandBuffer> done) {
      const bool good = done.status == MTLCommandBufferStatusCompleted;
      auto &f = self->kept[i]; // Nobody else's until finish(). The scene may have been kept in a buffer of its own, before this one.
      if (auto by = std::exchange(f.by, nil); by && by.status != MTLCommandBufferStatusCompleted) f.fits = false;
      std::lock_guard hold(self->lock);
      self->ring.finish(i, good);
      self->turn.notify_all();
    }];
    std::lock_guard hold(lock);
    auto &f = kept[i];
    f.fits &= fits;
    f.start = clock.frame(began.now);
    direct = false;
    given = true;
    ring.draw(i, after);
    if (seen.size() > 32) seen.pop_front();
    seen.push_back({ring.number(i), f.now, f.before, {drawn.read, drawn.asked, began.clock, drawn.clock}, mouse});
  }
};

} // namespace dxmt::late
