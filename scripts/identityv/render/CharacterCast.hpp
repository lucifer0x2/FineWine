// Finds the draws of characters again in the next frame: by shader, buffers and ranges, and equal ones by the constants that
// changed least. No Windows, no Metal.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace dxmt::character {

inline uint64_t mix(uint64_t a, uint64_t b) {
  const auto wide = static_cast<unsigned __int128>(a ^ 0x9e3779b97f4a7c15) * (b ^ 0xe7037ed1a0b428db);
  return uint64_t(wide) ^ uint64_t(wide >> 64);
}

class Cast {
public:
  static constexpr unsigned most = 1024, floats = 96, crowd = 24; // Draws, numbers kept of each, equal draws that are compared.

private:
  struct Part { uint64_t key; int own; }; // `own`: where its numbers are, -1 without.
  struct Place { uint64_t key; int part; };
  struct Frame {
    std::vector<Part> parts;
    std::vector<Place> sorted; // By key, then in the order of the draws.
    std::vector<float> numbers;
    void clear() { parts.clear(), sorted.clear(), numbers.clear(); }
    std::pair<const Place *, const Place *> equals(uint64_t key) const {
      const auto less = [](auto &a, auto &b) { return a.key < b.key; };
      const auto [a, b] = std::equal_range(sorted.data(), sorted.data()+sorted.size(), Place{key, 0}, less);
      return {a, b};
    }
  };
  std::array<Frame, 2> frames;
  Frame *now = &frames[0], *before = &frames[1];
  std::vector<int> partners;
  unsigned filled = 0;

  static double distance(const float *a, const float *b) {
    float sum[4]{};
    for (unsigned i = 0; i < floats; ++i) {
      const float d = std::abs(a[i]-b[i]);
      sum[i%4] += d < 1e6f ? d : 1e6f; // Also for what is no number.
    }
    return double(sum[0])+sum[1]+sum[2]+sum[3];
  }

  // The closest pair first, then the closest of the rest.
  void pair(const Place *a, const Place *enda, const Place *b, const Place *endb) {
    const int n = int(enda-a), m = int(endb-b);
    const auto numbered = [](const Frame &f, const Place *p, int count) { return std::all_of(p, p+count, [&](auto &i) { return f.parts[i.part].own >= 0; }); };
    if ((n == 1 && m == 1) || n > int(crowd) || m > int(crowd) || !numbered(*now, a, n) || !numbered(*before, b, m)) {
      if (n == m) for (int i = 0; i < n; ++i) partners[a[i].part] = b[i].part; // With another number nobody knows who is who.
      return;
    }
    struct Edge { double cost; int a, b; };
    std::array<Edge, crowd*crowd> edges;
    unsigned count = 0;
    for (int i = 0; i < n; ++i) for (int k = 0; k < m; ++k)
      edges[count++] = {distance(&now->numbers[now->parts[a[i].part].own], &before->numbers[before->parts[b[k].part].own]), i, k};
    std::sort(edges.begin(), edges.begin()+count, [](auto &x, auto &y) { return x.cost != y.cost ? x.cost < y.cost : std::abs(x.a-x.b) != std::abs(y.a-y.b) ? std::abs(x.a-x.b) < std::abs(y.a-y.b) : x.a < y.a; });
    uint32_t usedA = 0, usedB = 0;
    for (unsigned i = 0; i < count; ++i) {
      auto &e = edges[i];
      if (usedA >> e.a & 1 || usedB >> e.b & 1) continue;
      usedA |= 1u << e.a, usedB |= 1u << e.b;
      partners[a[e.a].part] = b[e.b].part;
    }
  }

public:
  // Its place among the draws of this frame, or -1 if there are too many.
  int add(uint64_t key) {
    if (now->parts.size() == most) return -1;
    now->parts.push_back({key, -1});
    filled = 0;
    return int(now->parts.size()-1);
  }
  unsigned size() const { return unsigned(now->parts.size()); }

  // Whether the last draw needs its numbers: in the last frame there was more than one like it.
  bool twin() const {
    const auto [a, b] = before->equals(now->parts.back().key);
    return b-a > 1;
  }
  // Constants of the last draw, more than one call adds up to `floats`.
  void own(const void *data, unsigned bytes) {
    auto &p = now->parts.back();
    if (p.own < 0) {
      p.own = int(now->numbers.size());
      now->numbers.resize(now->numbers.size()+floats);
    }
    const unsigned count = std::min(bytes/4, floats-filled);
    std::memcpy(now->numbers.data()+p.own+filled, data, count*4);
    filled += count;
  }

  // The end of a scene: for each draw its partner in the frame before, or -1.
  const std::vector<int> &finish() {
    partners.assign(now->parts.size(), -1);
    now->sorted.clear();
    for (auto &p : now->parts) now->sorted.push_back({p.key, int(&p-now->parts.data())});
    std::sort(now->sorted.begin(), now->sorted.end(), [](auto &a, auto &b) { return a.key != b.key ? a.key < b.key : a.part < b.part; });
    const Place *end = now->sorted.data()+now->sorted.size();
    for (const Place *a = now->sorted.data(), *next; a < end; a = next) {
      for (next = a; next < end && next->key == a->key;) ++next;
      if (const auto [b, endb] = before->equals(a->key); b < endb) pair(a, next, b, endb);
    }
    return partners;
  }
  void clear() { // Gives the memory back.
    for (auto &f : frames) f = {};
    partners = {};
  }
  // The end of a frame. Without a scene the next one has no partners.
  void next(bool scene) {
    std::swap(now, before);
    if (!scene) before->clear();
    now->clear();
  }
};

} // namespace dxmt::character
