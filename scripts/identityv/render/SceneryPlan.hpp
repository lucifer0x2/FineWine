// When which draw is looked at for the static scenery, and what the two threads tell each other about it. See SceneryWatch.hpp
// and SceneryLayer.hpp. No Windows, no Metal, except for what a draw is.
#pragma once
#include "CharacterCast.hpp"
#include "CharacterDraw.hpp"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dxmt {

namespace scenery {

// A pixel shader that leaves out pixels: leaves, grass, fences. Its triangles are larger than what is seen.
inline bool cuts(const void *code, size_t bytes) {
  const auto data = static_cast<const char *>(code);
  const auto word = [&](size_t at) { uint32_t v = 0; if (at+4 <= bytes) std::memcpy(&v, data+at, 4); return v; };
  if (bytes < 32 || std::memcmp(data, "DXBC", 4)) return false;
  for (uint32_t i = 0; i < word(28) && i < 64; ++i) {
    const size_t at = word(32+4*i), end = at+8+word(at+4);
    if (at+16 > bytes || end > bytes || (std::memcmp(data+at, "SHDR", 4) && std::memcmp(data+at, "SHEX", 4))) continue;
    for (size_t p = at+16; p+4 <= end;) {
      const uint32_t token = word(p), op = token & 2047, length = op == 53 ? word(p+4) : token >> 24 & 127; // 53 is a table of numbers.
      if (op == 13) return true;
      if (!length) break;
      p += size_t(length)*4;
    }
  }
  return false;
}

// A draw that was picked. `thing`: for Plan. `mesh`: its buffers and range. `key`: the mesh with its shader and faces, which is
// what the Mac side tells things by. `buffers`: its vertex buffers alone.
struct Look { uint64_t thing = 0, mesh = 0, key = 0, buffers = 0; };

// What the thread that encodes tells the game's thread: whose positions were taken, whose buffers turned out to change, what is
// solid and needs no more looks for a while, and that everything was thrown away.
class News {
  std::mutex guard;
  std::vector<Look> taken;
  std::vector<uint64_t> loose, settled;
  bool cleared = false;
  std::atomic_bool any{false};
  static constexpr size_t most = 65536; // Nobody may be reading any more.

public:
  void put(const std::vector<Look> &taken_, const std::vector<uint64_t> &loose_, const uint64_t *settled_, size_t count, bool clear) {
    if (taken_.empty() && loose_.empty() && !count && !clear) return;
    std::lock_guard lock(guard);
    if (clear) taken.clear(), settled.clear();
    if (taken.size() < most) taken.insert(taken.end(), taken_.begin(), taken_.end());
    if (loose.size() < most) loose.insert(loose.end(), loose_.begin(), loose_.end());
    if (settled.size() < most) settled.insert(settled.end(), settled_, settled_+count);
    cleared |= clear;
    any = true;
  }
  template<class Clear, class Take, class Loose, class Settle> void read(Clear clear, Take take, Loose rest, Settle settle) {
    if (!any.exchange(false)) return;
    std::lock_guard lock(guard);
    if (std::exchange(cleared, false)) clear();
    for (auto &look : taken) take(look);
    for (auto buffers : loose) rest(buffers);
    for (auto thing : settled) settle(thing);
    taken.clear(), loose.clear(), settled.clear();
  }
};

// The meshes whose positions the Mac side has, in case one of them turns out to be a character, and the vertex buffers that the
// game changes: nothing in them can become scenery, so they rest for a while. A buffer that is filled anew in every frame gives a
// new mesh each time, so only what was really taken is remembered, and when there is too much the older half goes.
class Taken {
  std::unordered_map<uint64_t, uint64_t> meshes, resting; // When it was taken the last time, and until when it rests.
  uint64_t frame = 1;

public:
  static constexpr size_t most = 8192;
  static constexpr uint64_t pause = 1800;

  void add(uint64_t mesh) {
    meshes[mesh] = frame;
    if (meshes.size() <= most) return;
    std::vector<uint64_t> when;
    for (auto &m : meshes) when.push_back(m.second);
    std::nth_element(when.begin(), when.begin()+when.size()/2, when.end());
    std::erase_if(meshes, [&, limit = when[when.size()/2]](auto &m) { return m.second <= limit && m.second != frame; });
  }
  bool remove(uint64_t mesh) { return !meshes.empty() && meshes.erase(mesh); }
  void rest(uint64_t buffers) { resting[buffers] = frame+pause; }
  bool rests(uint64_t buffers) const { const auto i = resting.find(buffers); return i != resting.end() && i->second > frame; }
  void next() { if (++frame % 256 == 0) std::erase_if(resting, [&](auto &r) { return r.second <= frame; }); }
  size_t size() const { return meshes.size(); }
};

// Which draws are looked at, within a limit for each frame. CharacterWatch.hpp hands over a part of them that moves on. A thing
// is the how-manieth draw of its mesh, because nothing in its constants can be trusted to stay: often the camera is in there.
// Which crate it is does not matter, the Mac side tells them by their place. When the number of draws of a mesh changes, one has
// come into view or gone, and all of that mesh have their turn soon.
class Plan {
  struct Thing { uint32_t looks = 0; uint64_t next = 0, last = 0, seen = 0; };
  struct Mesh { uint32_t now = 0, before = 0; uint64_t seen = 0, changed = 0; };
  std::unordered_map<uint64_t, Thing> things;
  std::unordered_map<uint64_t, Mesh> meshes;
  uint64_t frame = 1;
  uint32_t draws = 0, triangles = 0, fresh = 0;

public:
  static constexpr uint32_t mostDraws = 40, mostFresh = 30, mostTriangles = 60'000, largest = 100'000, mostThings = 20'000, soon = 14;

  // Returns the thing to look at now, or 0. New ones leave some room for the second look of others.
  uint64_t look(uint64_t mesh, uint32_t instances, uint32_t of) {
    if (meshes.size() >= mostThings && !meshes.contains(mesh)) return 0;
    auto &m = meshes[mesh];
    if (m.seen != frame) {
      if (m.seen+1 != frame || m.now != m.before) m.changed = frame;
      m.before = m.now, m.now = 0, m.seen = frame;
    }
    const uint64_t key = character::mix(mesh, ++m.now);
    if (draws+instances > mostDraws || of > largest || (triangles && triangles+of > mostTriangles)) return 0;
    auto i = things.find(key);
    if (i == things.end()) {
      if (fresh+instances > mostFresh || things.size() >= mostThings) return 0;
      fresh += instances;
      i = things.try_emplace(key).first;
    }
    auto &t = i->second;
    t.seen = frame;
    if (t.next > frame && !(m.changed > t.last && t.last && frame >= t.last+soon)) return 0;
    t.next = frame+8; // Unless its positions are taken it is asked for again.
    draws += instances, triangles += of;
    return key;
  }
  // Its positions were taken: once more soon, then now and then until it is solid. It may be hidden all the time.
  void taken(uint64_t key) {
    if (const auto i = things.find(key); i != things.end()) i->second.last = frame, i->second.next = frame + (++i->second.looks < 2 ? soon : 40) + (key >> 40) % 8;
  }
  void settled(uint64_t key) {
    if (const auto i = things.find(key); i != things.end()) i->second.next = frame + 240 + (key >> 40) % 64;
  }
  void clear() { things.clear(), meshes.clear(); }
  void next() {
    ++frame;
    draws = triangles = fresh = 0;
    if (frame % 256) return;
    std::erase_if(things, [&](auto &t) { return t.second.seen+1200 < frame; });
    std::erase_if(meshes, [&](auto &m) { return m.second.seen+1200 < frame; });
  }
  size_t size() const { return things.size(); }
};

// Whether rays can lead to anything in this frame. As long as too little of the picture is explained nobody sees an effect, and
// what traces would only find that out again: the characters drawn once more, their structure, the comparison. For two seconds
// after a start or a cut that is worth it, because the lamps are learned meanwhile. When the scenery still does not fit then,
// one frame in eight is enough to notice that it does.
class Worth {
  uint32_t barren = 0, turn = 0;

public:
  static constexpr uint32_t patience = 120, pause = 8;

  bool step(bool enough, bool cleared) {
    if (enough || cleared) barren = 0;
    else if (barren < patience) ++barren;
    if (barren < patience) return turn = 0, true;
    return turn++ % pause == 0;
  }
};

// Goes with a frame to the thread that encodes: the draws that were picked (character::Draw::part counts them), the meshes that
// turned out to be characters, and where to say what came of it.
struct Picked { std::vector<Look> things; std::vector<uint64_t> forget; std::shared_ptr<News> to; };

} // namespace scenery

} // namespace dxmt
