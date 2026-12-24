// The late camera on the native side of winemetal. Built as Objective-C++ with ARC. LateCall.h says what the calls do.
#include <atomic>
#include <array>
#include <cstdlib>
#include <cstring>
#include <utility>
#include "../LateCall.h"
#include "LatePresenter.hpp"

using dxmt::late::Presenter;

template<class T> static T object(uint64_t handle) { return (__bridge T)(void *)handle; }

// DXMT's resources are not tracked by Metal. Its fences say what a pass has to wait for and what it hands on.
struct Waits {
  const WMTLateCallData &c;
  void operator()(id<MTLRenderCommandEncoder> e) const { for (uint32_t i = 0; i < c.waits; ++i) [e waitForFence:object<id<MTLFence>>(c.wait[i]) beforeStages:MTLRenderStageFragment]; }
  void operator()(id<MTLComputeCommandEncoder> e) const { for (uint32_t i = 0; i < c.waits; ++i) [e waitForFence:object<id<MTLFence>>(c.wait[i])]; }
};
struct Updates {
  const WMTLateCallData &c;
  void operator()(id<MTLRenderCommandEncoder> e) const { for (uint32_t i = 0; i < c.updates; ++i) [e updateFence:object<id<MTLFence>>(c.update[i]) afterStages:MTLRenderStageFragment]; }
  void operator()(id<MTLComputeCommandEncoder> e) const { for (uint32_t i = 0; i < c.updates; ++i) [e updateFence:object<id<MTLFence>>(c.update[i])]; }
};

static dxmt::late::View view(const WMTLateView &v) { return dxmt::late::View::from(v); }

extern "C" __attribute__((visibility("hidden"))) int
_WMTLate(void *arguments) {
  @autoreleasepool {
    static const char *word = getenv("DXMT_IDV_SCENE_UNSAFE"); // The lock of SceneSwitch.hpp once more, for whoever comes another way.
    if (!word || strcmp(word, "freezes-the-mac")) return 0xc00000bb; // STATUS_NOT_SUPPORTED
    auto &c = *static_cast<WMTLateCallData *>(arguments);
    auto held = reinterpret_cast<std::shared_ptr<Presenter> *>(c.presenter);
    c.result = 0;
    Waits waits{c};
    Updates updates{c};
    switch (c.op) {
    case WMTLateOpen: {
      auto p = std::make_shared<Presenter>(object<CAMetalLayer *>(c.layer), object<id<MTLDevice>>(c.device), object<id<MTLLibrary>>(c.library));
      p->start();
      c.presenter = reinterpret_cast<uint64_t>(new std::shared_ptr<Presenter>(std::move(p)));
      break;
    }
    case WMTLateReady: c.result = (*held)->state(), c.after = (*held)->refresh(); break;
    case WMTLateClose:
      (*held)->stop(true);
      delete held;
      break;
    case WMTLateCapture: {
      dxmt::late::Kept facts;
      facts.now = view(c.camera);
      facts.before = view(c.previous);
      facts.ease = c.ease;
      c.result = (*held)->capture(object<id<MTLCommandBuffer>>(c.commands), facts, object<id<MTLTexture>>(c.color), object<id<MTLTexture>>(c.depth),
                                  object<id<MTLTexture>>(c.motion), waits, updates);
      break;
    }
    case WMTLateFinish:
      (*held)->finish(object<id<MTLCommandBuffer>>(c.commands), c.flags & WMTLateLinear, object<id<MTLTexture>>(c.color), waits, updates);
      break;
    case WMTLateTarget:
      c.texture = (uint64_t)(__bridge void *)(*held)->target(c.width, c.height, MTLPixelFormat(c.format), c.after);
      break;
    case WMTLateSubmit:
      (*held)->submit(object<id<MTLCommandBuffer>>(c.commands), c.flags & WMTLateFits, c.flags & WMTLateMouse, c.stamp, c.drawn, c.after);
      break;
    case WMTLateDirect: c.result = (*held)->stop(false); break;
    case WMTLateAble: c.result = dxmt::late::Warper::able(object<id<MTLDevice>>(c.device)); break;
    case WMTLateStamp:
      c.stamp = {CACurrentMediaTime(), dxmt::late::Hand::clock(), 0, 0};
      dxmt::late::Hand::want(c.flags & WMTLateMouse);
      if (c.flags & WMTLateMouse) {
        const auto marks = dxmt::late::Hand::marks();
        c.stamp.read = marks.message, c.stamp.asked = marks.position;
      }
      break;
    default: return 0xc0000002; // STATUS_NOT_IMPLEMENTED
    }
  }
  return 0;
}
