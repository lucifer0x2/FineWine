// Hands out the room of a stage, and says how large the stages have to be. What is certain to be a character may take all of
// it, everything else half: when room is short, scenery goes without first. No Windows, no Metal.
#pragma once
#include <algorithm>
#include <cstdint>
#include <utility>

namespace dxmt::character {

constexpr uint64_t smallestStage = 1 << 20, largestStage = 64 << 20;

class Room {
  uint64_t begin, end, used, half = 0; // `half`: taken by everything else.

public:
  Room(uint64_t begin, uint64_t end) : begin(begin), end(end), used(begin) {}
  uint64_t size() const { return end; }
  uint64_t taken() const { return used-begin; }
  uint64_t others() const { return half; }
  void clear() { used = begin, half = 0; }

  // Bytes for the positions of `instances` times `count` vertices, and one place more in front of them for whatever lies
  // outside of the range. 0 if no draw may have that much.
  static uint64_t positions(uint64_t count, uint64_t instances) {
    constexpr uint64_t most = largestStage/4/16; // Of 16 bytes, for one draw.
    return !count || !instances || count >= most || instances > (most-1)/count ? 0 : (count*instances+1)*16;
  }
  // Where the room is, or 0 if it does not fit. Then nothing is taken, so that a smaller draw still has its place.
  uint64_t take(uint64_t bytes, bool certain) {
    bytes = (bytes+15) & ~uint64_t(15);
    if (!bytes || bytes > end-used || (!certain && half+bytes > (end-begin)/2)) return 0;
    if (!certain) half += bytes;
    return std::exchange(used, used+bytes);
  }
};

// Grows as soon as something did not fit, and goes down after some seconds in which half was enough.
class Demand {
  uint64_t wanted = smallestStage, lost = 0, lostOthers = 0, most = 0;
  unsigned frames = 0;

public:
  uint64_t size() const { return wanted; }
  void missed(uint64_t bytes, bool certain) { lost += bytes, lostOthers += certain ? 0 : bytes; } // All that a draw needs.
  void frame(const Room &room) {
    const uint64_t need = std::max(room.taken()+lost, 2*(room.others()+lostOthers)) + 65536;
    if (lost) while (wanted < need && wanted < largestStage) wanted *= 2;
    lost = lostOthers = 0;
    most = std::max(most, need);
    if (++frames < 300) return;
    if (most <= wanted/3 && wanted > smallestStage) wanted /= 2;
    frames = 0, most = 0;
  }
};

} // namespace dxmt::character
