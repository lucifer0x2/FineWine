// Tells draws that move by themselves from scenery that shares their shader. A draw is looked at through four of its
// vertices, in the world. Scenery comes back to the place where it was, a character does not. No Windows, no Metal.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dxmt::character {

using Points = std::array<std::array<float, 3>, 4>;

class Movement { // Of all draws of one mesh that hide the same faces.
  struct Spot { Points at; uint32_t seen; };
  std::vector<Spot> spots;
  uint32_t looks = 0, since = 0; // `since`: the look at which something was last found in a new place.
  float evidence = 0;

  static float apart(const Points &a, const Points &b) {
    float most = 0;
    for (unsigned i = 0; i < a.size(); ++i) {
      const float x = a[i][0]-b[i][0], y = a[i][1]-b[i][1], z = a[i][2]-b[i][2];
      most = std::max(most, x*x + y*y + z*z);
    }
    return std::sqrt(most);
  }

public:
  // Away: something is not where it was. Only looks in every frame can tell now whether it runs.
  enum State : uint8_t { Unknown, Still, Away, Moves };
  static constexpr unsigned most = 64, enough = 40;

  // Every such draw in one frame. `metre` is that in units of the game.
  State look(const std::vector<Points> &draws, float metre) {
    ++looks;
    std::vector<const Points *> away;
    unsigned back = 0; // How many are where something was before, but not at the last look.
    for (auto &p : draws) {
      auto known = std::find_if(spots.begin(), spots.end(), [&](auto &s) { return apart(s.at, p) <= .001f*metre; });
      if (known != spots.end()) back += std::exchange(known->seen, looks)+1 < looks;
      else away.push_back(&p);
    }
    bool moved = false, crowd = false; // More equal things than there are spots to remember: nobody can tell who was where.
    for (auto p : away) {
      // From a place that was taken at the last look and is empty now, not further than a character moves in a few frames.
      moved |= std::any_of(spots.begin(), spots.end(), [&](auto &s) { return s.seen+1 == looks && apart(s.at, *p) < .5f*metre; });
      if (spots.size() < most) {
        spots.push_back({*p, looks});
        continue;
      }
      auto &oldest = *std::min_element(spots.begin(), spots.end(), [](auto &a, auto &b) { return a.seen < b.seen; });
      crowd |= oldest.seen+enough > looks;
      oldest = {*p, looks};
    }
    if (crowd) return evidence = 0, Still;
    // Equal things that come into view and leave it in turn look like one that jumps, but they come back to their places.
    evidence = std::max(0.f, evidence + (moved ? 1 : -1/16.f) - 2*std::min(back, 2u));
    if (evidence >= 8) return Moves;
    if (!away.empty()) since = looks;
    return evidence < 1 && looks-since >= enough-1 ? Still : since > 1 ? Away : Unknown;
  }
};

// All draws of one mesh. A dark outline is a hull that gets thicker with the distance from the camera, so it moves around
// things that stand still. It is drawn with the other faces, and a mesh moves only if it moves whichever faces are drawn.
class Mesh {
  std::array<Movement, 3> kinds;
  std::array<bool, 3> drawn{};
  std::array<Movement::State, 3> states{};

public:
  void look(const std::array<std::vector<Points>, 3> &draws, float metre) {
    for (unsigned i = 0; i < 3; ++i) if (!draws[i].empty() && states[i] != Movement::Moves) drawn[i] = true, states[i] = kinds[i].look(draws[i], metre);
  }
  // Whoever is away needs looks in every frame, whatever the others do. And all of them have to move.
  Movement::State state() const {
    for (auto state : {Movement::Away, Movement::Still, Movement::Unknown})
      for (unsigned i = 0; i < 3; ++i) if (drawn[i] && states[i] == state) return state;
    return drawn[0] || drawn[1] || drawn[2] ? Movement::Moves : Movement::Unknown;
  }
};

// The meshes that are being looked at, for the thread that encodes. Buffers come and go, so what was not drawn for a minute
// is forgotten, and there is an end to their number.
class Meshes {
  struct Entry { Mesh mesh; uint64_t used = 0; };
  std::unordered_map<uint64_t, Entry> all;

public:
  static constexpr size_t most = 4096;
  static constexpr uint64_t age = 3600;

  // Null if there are too many.
  Mesh *find(uint64_t key, uint64_t now) {
    if (all.size() >= most && !all.contains(key)) return nullptr;
    auto &e = all[key];
    e.used = now;
    return &e.mesh;
  }
  void tidy(uint64_t now) { std::erase_if(all, [&](auto &e) { return e.second.used+age < now; }); }
  void clear() { all = {}; }
  size_t size() const { return all.size(); }
};

// Tells the game's thread, which asks at every draw, what the thread that encodes has found out. Only what is new. Every other
// scene gets a new one, and nobody reads what still comes into the old one.
class Verdicts {
public:
  struct News { uint64_t shape; Movement::State state; };

  void set(uint64_t shape, Movement::State state) {
    std::lock_guard lock(guard);
    news.push_back({shape, state});
    fresh.store(true, std::memory_order_release);
  }
  template<class Take> void read(Take take) {
    if (!fresh.load(std::memory_order_acquire)) return;
    std::vector<News> mine;
    {
      std::lock_guard lock(guard);
      mine.swap(news);
      fresh.store(false, std::memory_order_relaxed);
    }
    for (auto &n : mine) take(n);
  }

private:
  std::mutex guard;
  std::vector<News> news;
  std::atomic<bool> fresh{false};
};

} // namespace dxmt::character
