// Which of the few kept frames the program fills and which one the display shows. The program never waits for the display:
// what is older than the newest finished frame and is not being read is free. The caller holds a lock. No Metal, no Wine.
#pragma once
#include <array>
#include <cstdint>

namespace dxmt::late {

class Ring {
public:
  static constexpr int size = 4;
  enum State : uint8_t { Free, Filling, Drawing, Ready };

private:
  struct Slot { State state = Free; int readers = 0; uint64_t number = 0; double after = 0; };
  std::array<Slot, size> slots;
  uint64_t count = 0;
  int current = -1;        // On the display.
  double since = 0;

  bool unseen(int i) const { return slots[i].state == Ready && (current < 0 || slots[i].number > slots[current].number); }
  void clean() { // Everything behind the frame on the display.
    if (current < 0) return;
    for (auto &s : slots) if (s.state == Ready && !s.readers && s.number < slots[current].number) s = {};
  }

public:
  int take() {
    clean();
    for (int i = 0; i < size; ++i) if (slots[i].state == Free && !slots[i].readers) { slots[i].state = Filling; return i; }
    // Two finished frames of a program that does not wait for the display: the older one was never seen and will not be.
    int old = -1;
    for (int i = 0; i < size; ++i)
      if (i != current && slots[i].state == Ready && !slots[i].readers && slots[i].after <= 0 && newer(i) && (old < 0 || slots[i].number < slots[old].number)) old = i;
    if (old >= 0) slots[old] = {Filling};
    return old;
  }
  void drop(int i) { slots[i].state = Free; }
  void draw(int i, double after) { slots[i] = {Drawing, slots[i].readers, ++count, after}; }
  // The GPU is done. One that ended with an error has no picture.
  void finish(int i, bool good = true) { if (slots[i].state == Drawing) slots[i].state = good && slots[i].after >= 0 ? Ready : Free; }

  // The frame for a refresh, to be given back by release(). `first`: it has not been on the display yet. Nothing changes
  // until shown() says that it was handed over: without a drawable the same frame has its turn at the next refresh. A
  // program that asked to wait for the display gets each of its frames shown for that long.
  int choose(double show, double refresh, bool &first) {
    int best = -1;
    for (int i = 0; i < size; ++i) {
      if (!unseen(i)) continue;
      const bool waits = slots[i].after > 0;
      if (best < 0 || (waits ? slots[i].number < slots[best].number : slots[i].number > slots[best].number)) best = i;
    }
    if (best >= 0 && slots[best].after > 0 && current >= 0 && show - since < slots[best].after - .5*refresh) best = -1;
    first = best >= 0;
    if (!first) best = current;
    if (best >= 0) ++slots[best].readers;
    return best;
  }
  void shown(int i, double show) {
    if (i == current || slots[i].state != Ready) return;
    current = i, since = show;
    clean();
  }
  void hold(int i) { ++slots[i].readers; }
  void release(int i) { --slots[i].readers; }
  // Frames that wait for their turn: finished or not, but not yet shown.
  int waiting() const {
    int n = 0;
    for (int i = 0; i < size; ++i) n += slots[i].state == Drawing || unseen(i);
    return n;
  }
  bool newer(int i) const { // Is there a finished frame behind this one?
    for (auto &s : slots) if (s.state == Ready && s.number > slots[i].number) return true;
    return false;
  }
  uint64_t number(int i) const { return slots[i].number; }
  int showing() const { return current; }
  // Nothing of what is there may be shown any more. What is being filled, drawn or read ends by itself.
  void forget() {
    current = -1;
    for (auto &s : slots) {
      if (s.state == Ready) s.state = Free;
      if (s.state == Drawing) s.after = -1; // finish() frees it.
    }
  }
};

} // namespace dxmt::late
