// Included by LatePresenter.hpp: the mouse as Wine receives it for this process (finewine_mouse.h in patches/runtime/0177,
// whose layouts these are). A Wine without it gives no movement, and the late camera then follows the game's own cameras.
// Looking keeps Wine noting. A second after the last look it ends by itself.
#pragma once
#include <atomic>
#include <cmath>
#include <dlfcn.h>
#include <mach/mach_time.h>
#include "LateMouse.hpp"

namespace dxmt::late {

class Hand {
  struct Noted { uint64_t came; uint32_t time; int32_t dx, dy, unused; };
  struct Look {
    uint64_t taken = 0, missing = 0;
    uint32_t since = 0, epoch = 0, lost = 0, message = 0, position = 0, unused = 0;
  } look;
  using Ask = unsigned(Look *, Noted *, unsigned);
  static Ask *ask() {
    static Ask *const found = reinterpret_cast<Ask *>(dlsym(RTLD_DEFAULT, "finewine_mouse_look"));
    return found;
  }

  static inline std::atomic<bool> wanted{false};

public:
  // Whether the switch for the mouse is on, said by the program's thread at every Present. Off, nobody looks.
  static void want(bool on) { wanted = on; }
  static bool on() { return wanted && ask(); }
  uint64_t taken() const { return look.taken; }
  // Wine's clock: milliseconds since the start of the machine, also those it slept.
  static double clock() {
    static const double tick = [] { mach_timebase_info_data_t b; mach_timebase_info(&b); return double(b.numer)/b.denom*1e-6; }();
    return mach_continuous_time()*tick;
  }
  static double whole(uint32_t time) { // Messages have 32 bits of it.
    const auto now = uint64_t(clock());
    return double(now) + int32_t(time - uint32_t(now));
  }
  static bool there() { return ask() != nullptr; }
  // Up to when the program has got the mouse: by message or raw input, by asking for the pointer.
  struct Marks { double message = 0, position = 0; };
  static Marks marks() {
    Look now;
    if (!there()) return {};
    ask()(&now, nullptr, 0);
    return {whole(now.message), whole(now.position)};
  }

  Movements moved;
  void take() {
    if (!on()) {
      if (look.epoch) look = {}, moved = {};
      return;
    }
    Noted some[64];
    const double now = clock();
    while (const unsigned n = ask()(&look, some, 64)) {
      for (unsigned i = 0; i < n; ++i)
        if (const double came = some[i].came*1e-4; std::fabs(came - now) < 1000) moved.add({came, double(some[i].dx), double(some[i].dy), whole(some[i].time)});
      if (n < 64) break;
    }
  }
};

} // namespace dxmt::late
