// The smallest and the largest index of a draw, and four vertices to look at. The CPU can read index buffers, except those that
// shaders may write, which are left out. A range of a buffer that only the GPU changes is read once for each content, one that
// the game writes into is read at every draw.
#pragma once
#include "dxmt_buffer.hpp"
#include "CharacterCast.hpp"
#include <algorithm>
#include <array>
#include <optional>
#include <unordered_map>

namespace dxmt::character {

struct Range {
  uint32_t first = 0, count = 0; // The smallest index, and how many vertices from there on.
  std::array<uint32_t, 4> sample{};
};

template<class Index>
Range measure(const Index *index, uint32_t count) {
  Index least = Index(~0u), most = 0;
  for (uint32_t i = 0; i < count; ++i) least = std::min(least, index[i]), most = std::max(most, index[i]);
  Range out{least, uint32_t(most)-least+1};
  for (unsigned k = 0; k < 4; ++k) out.sample[k] = index[uint64_t(count)*(2*k+1)/8];
  return out;
}

class Ranges {
  struct Entry { Range range; uint64_t used; };
  std::unordered_map<uint64_t, Entry> known;
  uint64_t bytes = 0; // Read and copied in this frame.

public:
  static constexpr uint64_t most = 4 << 20; // Bytes in a frame. What is no certain character stops at half of it.
  static constexpr size_t kept = 8192;

  // Whether nobody can ever change it. Only then may it be read later. All others can hold something else by then: DXMT hands
  // their memory out again by the number of a command buffer, not by who still reads it.
  static bool fixed(const BufferAllocation &buffer) { return buffer.flags().test(BufferAllocationFlag::GpuReadonly); }
  // The indices as the CPU sees them. Null if they are out of its reach or on their way. `done` is the last command buffer
  // that has ended.
  static const char *memory(BufferAllocation &buffer, uint64_t offset, uint32_t count, unsigned size, uint64_t length, uint64_t done) {
    if (buffer.flags().test(BufferAllocationFlag::GpuPrivate) || buffer.written.load(std::memory_order_relaxed) > done) return nullptr;
    const auto base = static_cast<const char *>(buffer.mappedMemory(0));
    if (!base || offset % size || offset > length || (length-offset)/size < count) return nullptr;
    return base + buffer.currentSuballocationOffset() + offset;
  }

  // Asked before anything is read or copied.
  bool spend(uint64_t more, bool certain) {
    if (bytes+more > (certain ? most : most/2)) return false;
    return bytes += more, true;
  }
  // Nothing if there was enough to read in this frame. `now` counts frames.
  std::optional<Range> find(BufferAllocation &buffer, const char *at, uint32_t count, unsigned size, uint64_t now, bool certain) {
    const auto read = [&]() -> std::optional<Range> {
      if (!spend(uint64_t(count)*size, certain)) return {};
      return size == 4 ? measure(reinterpret_cast<const uint32_t *>(at), count) : measure(reinterpret_cast<const uint16_t *>(at), count);
    };
    if (!buffer.flags().test(BufferAllocationFlag::GpuManaged)) return read();
    const uint64_t key = mix(mix(buffer.serial, buffer.changes.load(std::memory_order_relaxed)), mix(uint64_t(at), uint64_t(count) << 8 | size));
    if (const auto i = known.find(key); i != known.end()) {
      i->second.used = now;
      return i->second.range;
    }
    const auto out = read();
    if (out && known.size() < kept) known[key] = {*out, now};
    return out;
  }
  // At the end of every frame.
  void next(uint64_t now) {
    bytes = 0;
    if (now % 256 == 0) std::erase_if(known, [&](auto &e) { return e.second.used+256 < now; });
  }
  void clear() { known = {}; }
};

} // namespace dxmt::character
