// Included by LatePresenter.hpp: a thread's loop that ticks with the display a view is on. Objective-C++ with ARC.
#pragma once
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <mutex>
#include <pthread.h>

@interface FWLateTicker : NSObject
@property(copy) void (^onTick)(CADisplayLink *);
- (void)tick:(CADisplayLink *)link;
@end
@implementation FWLateTicker
- (void)tick:(CADisplayLink *)link { @autoreleasepool { self.onTick(link); } }
@end

namespace dxmt::late {

class Timer {
  std::mutex lock;               // Of these two.
  CFRunLoopRef loop = nullptr;
  bool ended = false;

  // Ask for the processor on time, as audio threads do.
  static void punctual() {
    mach_timebase_info_data_t base;
    mach_timebase_info(&base);
    const double k = double(base.denom)/base.numer*1e6; // Ticks in a millisecond.
    thread_time_constraint_policy p{uint32_t(8.333*k), uint32_t(2*k), uint32_t(5*k), 1};
    thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY, thread_policy_t(&p), THREAD_TIME_CONSTRAINT_POLICY_COUNT);
  }

public:
  static void until(double time) { // Of CACurrentMediaTime.
    static const double ticks = [] { mach_timebase_info_data_t b; mach_timebase_info(&b); return double(b.denom)/b.numer*1e9; }();
    if (time > CACurrentMediaTime()) mach_wait_until(uint64_t(time*ticks));
  }
  ~Timer() { if (loop) CFRelease(loop); }

  // Runs on the calling thread until end(). `owner` holds this object for as long as the main thread may use it. `begun`
  // hears once whether there is a timer. The view's own follows the window from display to display and rests while it is on
  // none.
  void run(CAMetalLayer *layer, std::shared_ptr<void> owner, void (^begun)(bool), void (^tick)(double began, double show)) {
    CADisplayLink *__block link = nil;
    @autoreleasepool {
      {
        std::lock_guard hold(lock);
        if (ended) return; // While the pipelines were made.
        loop = CFRunLoopRef(CFRetain(CFRunLoopGetCurrent()));
      }
      punctual();
      [NSRunLoop.currentRunLoop addPort:[NSPort port] forMode:NSDefaultRunLoopMode]; // Keeps it running without the timer.
      auto ticker = [FWLateTicker new];
      ticker.onTick = ^(CADisplayLink *l) { tick(l.timestamp, l.targetTimestamp); };
      dispatch_async(dispatch_get_main_queue(), ^{
        (void)owner;
        NSView *view = (NSView *)layer.delegate;
        CADisplayLink *made = [view isKindOfClass:NSView.class] ? [view displayLinkWithTarget:ticker selector:@selector(tick:)] : nil;
        made.preferredFrameRateRange = CAFrameRateRangeMake(60, 240, 240);
        CFRunLoopPerformBlock(this->loop, kCFRunLoopDefaultMode, ^{
          link = made;
          [link addToRunLoop:NSRunLoop.currentRunLoop forMode:NSDefaultRunLoopMode];
          begun(link != nil);
        });
        CFRunLoopWakeUp(this->loop);
      });
    }
    for (;;) @autoreleasepool {
      { std::lock_guard hold(lock); if (ended) break; }
      CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1, false);
    }
    [link invalidate];
    link = nil;
  }
  void end() { // From any thread.
    std::lock_guard hold(lock);
    ended = true;
    if (loop) CFRunLoopStop(loop);
  }
};

} // namespace dxmt::late
