// Proves that vertex buffers stay as they are, for whoever keeps the shape of a thing: none that the game can write into
// directly, and none that changed after the first frame in which it was looked at.
#pragma once
#include "dxmt_buffer.hpp"
#include <unordered_map>

namespace dxmt::character {

class Steady {
  struct Entry { uint64_t allocation, changes, first, used; bool changed; };
  std::unordered_map<uint64_t, Entry> all; // By the number of the buffer.

public:
  static constexpr size_t most = 16384;

  bool holds(Buffer &buffer, uint64_t now) {
    auto &memory = *buffer.current();
    if (!memory.flags().test(BufferAllocationFlag::GpuManaged) || memory.flags().test(BufferAllocationFlag::GpuPrivate)) return false;
    const uint64_t changes = memory.changes.load(std::memory_order_relaxed);
    auto i = all.find(buffer.serial);
    if (i == all.end()) return all.size() < most && all.emplace(buffer.serial, Entry{memory.serial, changes, now, now, false}).second;
    auto &e = i->second;
    e.used = now;
    if (e.first == now) e.allocation = memory.serial, e.changes = changes;
    e.changed |= e.allocation != memory.serial || e.changes != changes;
    return !e.changed;
  }
  void next(uint64_t now) { if (now % 512 == 0) std::erase_if(all, [&](auto &e) { return e.second.used+3600 < now; }); }
  void clear() { all = {}; }
};

} // namespace dxmt::character
