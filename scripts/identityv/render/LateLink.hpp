// DXMT's end of the late camera (LateNative.cpp is the other): hands over the frames of one swap chain. Opened by the game's
// thread, used by the one that encodes. The frame of the GPU's work is DXMT's, so the fences of each step go along.
#pragma once
#include "Metal.hpp"
#include "LateCall.h"
#include "SceneFacts.hpp"
#include "log/log.hpp"
#include "rc/util_rc.hpp"
#include "rc/util_rc_ptr.hpp"
#include <atomic>

namespace dxmt {

class LateCamera : public RcObject {
  uint64_t presenter = 0;
  double refresh = 0;
  bool held = false;
  std::atomic<bool> over{false}; // The layer is DXMT's again, for good.

  static WMTLateView view(const SceneView &v) {
    WMTLateView out;
    static_assert(sizeof out == sizeof v);
    memcpy(&out, &v, sizeof out);
    return out;
  }
  template<class Fences>
  WMTLateCallData step(WMTLateOp op, WMT::CommandBuffer buffer, Fences &&fences) const {
    WMTLateCallData c{};
    c.op = op;
    c.presenter = presenter;
    c.commands = buffer.handle;
    fences([&](WMT::Fence f) { if (c.waits < WMT_LATE_FENCES) c.wait[c.waits++] = f.handle; },
           [&](WMT::Fence f) { if (c.updates < WMT_LATE_FENCES) c.update[c.updates++] = f.handle; });
    return c;
  }
  uint32_t call(WMTLateOp op) const {
    WMTLateCallData c{};
    c.op = op;
    c.presenter = presenter;
    if (presenter) WMTLate(&c);
    return c.result;
  }

public:
  LateCamera(WMT::MetalLayer layer, WMT::Device device, WMT::Library library) {
    WMTLateCallData c{};
    c.op = WMTLateOpen;
    c.layer = layer.handle, c.device = device.handle, c.library = library.handle;
    if (!WMTLate(&c)) presenter = c.presenter;
  }
  ~LateCamera() { if (!over) call(WMTLateClose); }
  LateCamera(const LateCamera &) = delete;

  // 0 not yet, 1 yes, 2 never. The game's thread only.
  int ready() {
    if (!presenter) return 2;
    WMTLateCallData c{};
    c.op = WMTLateReady;
    c.presenter = presenter;
    WMTLate(&c);
    refresh = c.after; // Each time: the window may be on another display now.
    return c.result;
  }
  // A program about as fast as the display has nothing to fill in.
  bool useful(double interval, bool was) const { return refresh <= 0 || interval > (was ? 1.2 : 1.4)*refresh; }
  // The scene before the interface. The back buffer's alpha is 1 afterwards. If there was no room or no memory, nothing is
  // changed, and the native side shows the frame as it is.
  template<class Fences>
  void keep(WMT::CommandBuffer buffer, WMT::Texture color, WMT::Texture depth, const SceneFacts &facts, Fences &&fences) const {
    auto c = step(WMTLateCapture, buffer, fences);
    c.color = color.handle, c.depth = depth.handle, c.motion = facts.motion.handle, c.ease = facts.ease;
    c.camera = view(facts.camera), c.previous = view(facts.previous);
    if (presenter) WMTLate(&c);
  }
  // The back buffer with the interface.
  template<class Fences>
  void share(WMT::CommandBuffer buffer, WMT::Texture back, uint32_t flags, Fences &&fences) const {
    auto c = step(WMTLateFinish, buffer, fences);
    c.color = back.handle, c.flags = flags;
    if (presenter) WMTLate(&c);
  }
  WMT::Texture target(uint32_t width, uint32_t height, uint32_t format, double after) const {
    WMTLateCallData c{};
    c.op = WMTLateTarget;
    c.presenter = presenter;
    c.width = width, c.height = height, c.format = format, c.after = after;
    if (presenter) WMTLate(&c);
    return WMT::Texture{c.texture};
  }
  void submit(WMT::CommandBuffer buffer, uint32_t flags, const WMTLateStampData &began, const WMTLateStampData &drawn, double after) const {
    WMTLateCallData c{};
    c.op = WMTLateSubmit;
    c.presenter = presenter;
    c.commands = buffer.handle, c.flags = flags, c.stamp = began, c.drawn = drawn, c.after = after;
    if (presenter) WMTLate(&c);
  }
  // The next frame goes DXMT's own way, `forGood`: and all after it. The encoding thread only, or nobody else any more.
  // True: the layer is DXMT's again and no late picture can follow. False: not yet. This frame must not come in between,
  // and the next one has to ask again.
  bool leave(bool forGood) {
    if (over) return true;
    if (presenter && !call(WMTLateDirect)) {
      if (!std::exchange(held, true)) Logger::info("IDV Late: a frame is left out, a late picture is still on its way");
      return false;
    }
    held = false;
    if (forGood) call(WMTLateClose), presenter = 0, over = true;
    return true;
  }
  bool ended() const { return over; }
  // The swap chain goes. A thread that waits for a drawable has it, or none, within a second.
  void close() { for (int i = 0; i < 20 && !leave(true); ++i) Sleep(50); }

  static bool able(WMT::Device device) {
    WMTLateCallData c{};
    c.op = WMTLateAble;
    c.device = device.handle;
    return !WMTLate(&c) && c.result;
  }
  static WMTLateStampData stamp(bool mouse) {
    WMTLateCallData c{};
    c.flags = mouse ? WMTLateMouse : 0;
    c.op = WMTLateStamp;
    WMTLate(&c);
    return c.stamp;
  }
};

// What the game's thread says about a frame at its Present.
struct LateFrame {
  Rc<LateCamera> camera; // Null: there is no late camera and there was none.
  bool show = false, close = false;
  uint32_t flags = 0;
  uint32_t width = 0, height = 0, format = 0; // Of the picture for the display, as they were at this Present.
  WMTLateStampData began{}, drawn{};
};

} // namespace dxmt
