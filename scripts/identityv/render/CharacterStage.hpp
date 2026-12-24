// The memory of one frame of characters: which ones are in the picture, what the GPU draws them with, and their positions.
// The CPU can read it once the GPU is done. A pool uses it again when nobody holds it any more.
#pragma once
#include "CharacterRoom.hpp"
#include "SceneFacts.hpp"
#include "dxmt_buffer.hpp"
#include <vector>

namespace dxmt::character {

struct Entry { uint64_t now, before; uint32_t matched; float tolerance; uint32_t first, vertices; }; // As in Character.metal.
struct Picture {                                                                                       // The same.
  float now[4][4], before[4][4]; // Eye, forward, right, up of both cameras.
  float move[3][4];              // From the last frame's (W, X, Y, 1) to this camera's W, X and Y.
  float size[2], metre, valid;
};

class Stage {
public:
  static constexpr unsigned most = 1024; // Characters in a frame.
  static constexpr uint64_t entries = 4096, picture = entries + most*sizeof(Entry), positions = 65536;
  static_assert(picture + sizeof(Picture) <= positions);

  Rc<Buffer> buffer;
  char *memory = nullptr;
  uint64_t address = 0;
  Room room;
  uint64_t begun = 0, seq = 0;    // The first and the last command buffer that use it.
  std::vector<uint64_t> writers;  // The vertex steps of the passes that write into it, see SsaoPass.hpp.
  WMT::Reference<WMT::Texture> motion;

  Stage(WMT::Device device, uint64_t bytes) : buffer(new Buffer(bytes, device)), room(positions, bytes) {
    auto _ = buffer->rename(buffer->allocate({})); // Shared, without tracking: SceneLayer.hpp says who waits for whom.
    if (auto a = buffer->current()) memory = static_cast<char *>(a->mappedMemory(0)), address = a->gpuAddress();
  }
  WMT::Buffer handle() const { return buffer->current()->buffer(); }
  volatile uint32_t *seen() const { return reinterpret_cast<volatile uint32_t *>(memory); }
};

class Stages {
  std::vector<std::shared_ptr<Stage>> all;
  Demand demand;

public:
  // For a draw that did not fit, and at the end of a frame with characters.
  void missed(uint64_t bytes, bool certain) { demand.missed(bytes, certain); }
  void frame(const Room &room) { demand.frame(room); }

  // `done` is the last command buffer that has ended.
  std::shared_ptr<Stage> get(WMT::Device device, uint64_t seq, uint64_t done) {
    const uint64_t wanted = demand.size();
    std::erase_if(all, [&](auto &s) { return s.use_count() == 1 && s->seq <= done && s->room.size() != wanted; });
    for (auto &s : all) if (s.use_count() == 1 && s->seq <= done) {
      s->room.clear(), s->writers.clear(), s->begun = seq;
      return s;
    }
    if (all.size() >= 12) return nullptr; // Somebody does not let go.
    auto made = std::make_shared<Stage>(device, wanted);
    if (!made->memory) return nullptr;
    made->begun = seq;
    all.push_back(made);
    return made;
  }
  void clear() { all = {}, demand = {}; }
  size_t size() const { return all.size(); }
  bool empty() const { return all.empty(); }
  uint64_t bytes() const { uint64_t sum = 0; for (auto &s : all) sum += s->room.size(); return sum; }
};

} // namespace dxmt::character
