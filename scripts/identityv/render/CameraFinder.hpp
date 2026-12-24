// Finds the camera among the constant buffers of the vertex stage. Nothing about the game is written down here: any
// slot, any offset, rows or columns, one matrix or several. What most draws of the scene share is the camera, and what
// belongs to one object is not. Matrices of objects are compared inside a frame and forgotten with it, never logged.
#pragma once
#include "CameraMath.hpp"
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

namespace dxmt::camera {

struct Bound { unsigned slot, size; const float *data; }; // What a draw sees in one slot, size in bytes.

struct Place {
  uint32_t size = 0, offset = 0;
  uint8_t slot = 0;
  bool columns = false, inverse = false, three = false;
  bool operator==(const Place &) const = default;
};

// Combined: one matrix has it all. Separate: projection and view. Object: the matrix of an object with everything in
// it, and the object's own, which is taken out again.
enum class Kind : uint8_t { Combined, Separate, Object };

struct Recipe {
  Kind kind;
  Place first, second;
  bool operator==(const Recipe &) const = default;
};

struct Candidate {
  Matrix matrix;
  Lens lens;
  unsigned votes = 0, last = ~0u;
  std::vector<std::pair<Recipe, unsigned>> recipes; // Where it was found, and in how many draws.
};

class Finder {
public:
  static constexpr unsigned choices = 4, sampled = 96;
  struct Camera { bool valid = false; Matrix matrix{}; Lens lens{}; unsigned votes = 0; Kind kind = Kind::Combined; };

  bool searching() const { return hypotheses.empty(); }
  unsigned draws() const { return count; }
  unsigned main() const { return chosen; }
  size_t known() const { return hypotheses.size(); }
  void prefer(unsigned k) { chosen = k; }
  void settle() { // The others have lost. The draws of this frame may be counted already.
    hypotheses = {hypotheses[chosen]};
    if (chosen < tracks.size()) tracks = {tracks[chosen]};
    chosen = 0;
  }
  void restart() { hypotheses.clear(); chosen = lost = 0; }
  void forget() { // Nothing of an object outlives its frame.
    table.clear();
    seen.clear();
    tracks.clear();
    previous = {};
  }

  // `depth` is 1 if nearer things have a smaller depth, -1 if they have a larger one, 0 if nobody knows.
  void begin(double ratio, bool wide, int depth = 0) {
    aspect = ratio;
    sense = depth;
    reach = wide ? 65536 : 4096;
    count = objects = distinct = agree = 0;
    common = {};
    forget();
    sizes.clear();
    tracks.assign(hypotheses.size(), {});
  }

  void draw(std::span<const Bound> bound) {
    if (searching()) search(bound);
    else for (size_t k = 0; k < hypotheses.size(); ++k)
      for (auto &[recipe, _] : hypotheses[k].recipes) {
        Candidate c;
        if (!read(recipe, bound, c)) continue;
        vote(tracks[k], 16, c, recipe);
        break;
      }
    ++count;
  }

  // The cameras of this frame. Empty while nothing is known. Sets `fresh` when a search has just ended well.
  std::array<Camera, choices> end(bool &fresh) {
    std::array<Camera, choices> out;
    fresh = false;
    if (searching()) {
      std::stable_sort(table.begin(), table.end(), [](auto &a, auto &b) { return a.votes > b.votes; });
      for (auto &c : table) {
        if (hypotheses.size() == choices || c.votes < std::max(4u, count/4)) break;
        std::stable_sort(c.recipes.begin(), c.recipes.end(), [](auto &a, auto &b) { return a.second > b.second; });
        // A matrix that all share is not that of an object, whatever stands next to it.
        auto &top = c.recipes[0].first;
        const bool again = top.kind == Kind::Object && std::any_of(hypotheses.begin(), hypotheses.end(), [&](auto &h) {
          return std::any_of(h.recipes.begin(), h.recipes.end(), [&](auto &r) { return r.first.kind == Kind::Combined && r.first.first == top.first; });
        });
        if (!again) hypotheses.push_back(c);
      }
      fresh = !hypotheses.empty();
      best = table.empty() ? 0 : table[0].votes;
      asked = count;
      forget();
      for (auto &h : hypotheses) tracks.push_back({h});
    }
    for (size_t k = 0; k < hypotheses.size(); ++k) {
      const Candidate *most = nullptr;
      for (auto &c : tracks[k]) if (!most || c.votes > most->votes) most = &c;
      if (most && most->votes >= std::max(4u, count/8)) out[k] = {true, most->matrix, most->lens, most->votes, hypotheses[k].recipes[0].first.kind};
    }
    forget();
    if (!searching()) lost = out[chosen].valid ? 0 : lost+1;
    if (lost > 5) restart();
    return out;
  }

  // Slot, offset and so on of a hypothesis, the place with the most draws first.
  std::string describe(unsigned k) const {
    auto &h = hypotheses[k];
    static const char *const kinds[] = {"combined", "projection and view", "object and world"};
    std::string out = kinds[int(h.recipes[0].first.kind)];
    for (size_t i = 0; i < h.recipes.size() && i < 3; ++i) {
      auto &r = h.recipes[i].first;
      out += (i ? ", also " : " at ") + place(r.first) + (r.kind == Kind::Combined ? "" : " with " + place(r.second));
    }
    char text[160];
    std::snprintf(text, sizeof(text), ", in %u of %u draws, near %.4g far %.4g, FOV %.2f, aspect %.3f", h.votes, asked, h.lens.nearest(), h.lens.farthest(), h.lens.degrees(), h.lens.aspect());
    return out + text;
  }

  // Why a search found nothing, in numbers.
  std::string failure() const {
    char text[256];
    std::snprintf(text, sizeof(text), "%u draws, best share %u, perspective matrices in %u draws, %u different, %u of them with near %.4g far %.4g FOV %.2f; buffers", count, best, objects,
                  distinct, agree, agree ? common.nearest() : 0, agree ? common.farthest() : 0, agree ? common.degrees() : 0);
    std::string out = text;
    for (auto &[slot, size, n] : sizes) out += " " + std::to_string(slot) + ":" + std::to_string(size) + "x" + std::to_string(n);
    return out;
  }

private:
  struct Found { Place place; Matrix matrix; Lens lens; double size; enum { Perspective, Projection, Rigid } shape; };
  struct Scan { const float *data; unsigned size; std::vector<Found> found; };
  struct Size { unsigned slot, size, draws; };
  std::vector<Candidate> hypotheses, table;
  std::vector<std::vector<Candidate>> tracks;
  std::vector<Scan> seen; // Buffers already read in this frame.
  std::vector<Size> sizes;
  double aspect = 1;
  int sense = 0;
  unsigned reach = 4096, count = 0, asked = 0, chosen = 0, lost = 0, best = 0, objects = 0, distinct = 0, agree = 0;
  Lens common{};
  Matrix previous{};

  static std::string place(const Place &p) {
    return "b" + std::to_string(p.slot) + "+" + std::to_string(p.offset) + " of " + std::to_string(p.size) + (p.columns ? " columns" : " rows") +
        (p.three ? " 3x4" : "") + (p.inverse ? " inverse" : "");
  }

  static bool projection(const Matrix &m) { // Nothing turned and nothing moved.
    return std::abs(m.m[3][0]) + std::abs(m.m[3][1]) + std::abs(m.m[3][3]) + std::abs(m.m[0][1]) + std::abs(m.m[1][0]) + std::abs(m.m[0][3]) + std::abs(m.m[1][3]) < 1e-5;
  }

  // The picture's own width to height. Cube maps, mirrors and matrices read the wrong way round have another. And depth
  // that runs the way the depth test of the scene needs it, which a matrix read at a wrong offset often gets wrong.
  bool shaped(const Lens &lens) const { return std::abs(lens.aspect()/aspect - 1) < .06 && (!sense || (lens.b < 0) == (sense > 0)); }

  // A projection alone is no camera. In another scene it may stand where the camera was.
  bool fits(const Matrix &m, Lens &lens) const { return perspective(m, lens) && std::abs(lens.scale-1) < 2e-3 && shaped(lens) && !projection(m); }

  static bool combine(Kind kind, const Matrix &first, const Matrix &second, Matrix &out) {
    if (kind == Kind::Combined) return out = first, true;
    if (kind == Kind::Separate) return out = first*second, true;
    Matrix back;
    return invert(second, back) && (out = first*back, true);
  }

  static bool fetch(const Place &p, std::span<const Bound> bound, Matrix &out) {
    for (auto &b : bound) {
      if (b.slot != p.slot || b.size != p.size) continue;
      Matrix raw;
      if (!load(b.data + p.offset/4, p.columns, p.three, raw)) return false;
      return p.inverse ? invert(raw, out) : (out = raw, true);
    }
    return false;
  }

  bool read(const Recipe &r, std::span<const Bound> bound, Candidate &c) const {
    Matrix first, second{};
    if (!fetch(r.first, bound, first) || (r.kind != Kind::Combined && !fetch(r.second, bound, second))) return false;
    return combine(r.kind, first, second, c.matrix) && fits(c.matrix, c.lens);
  }

  void vote(std::vector<Candidate> &to, size_t limit, const Candidate &c, const Recipe &recipe) {
    for (auto &t : to) {
      if (!same(t.matrix, c.matrix)) continue;
      if (t.last != count) ++t.votes;
      t.last = count;
      for (auto &[r, n] : t.recipes) if (r == recipe) return void(++n);
      if (t.recipes.size() < 12) t.recipes.push_back({recipe, 1});
      return;
    }
    if (to.size() >= limit) return;
    to.push_back(c);
    to.back().votes = 1;
    to.back().last = count;
    to.back().recipes = {{recipe, 1}};
  }

  // Reads one place as rows, columns or three rows. Inverses only count where nothing fits directly.
  bool look(const Bound &b, unsigned at, int layout, bool inverse, Found &f) const {
    f = {{b.size, at, uint8_t(b.slot), layout == 1, inverse, layout == 2}, {}, {}, 1, Found::Rigid};
    if ((layout < 2 && at+64 > b.size) || !load(b.data+at/4, layout == 1, layout == 2, f.matrix)) return false;
    if (inverse) {
      const double *last = f.matrix.m[3]; // Of an inverse camera it is 0, 0 and two numbers.
      const Matrix raw = f.matrix;
      if (!last[2] || std::abs(last[0]) + std::abs(last[1]) > 1e-3*std::abs(last[2]) || !invert(raw, f.matrix)) return false;
    } else if (rigid(f.matrix, f.size)) return true;
    if (layout == 2 || !perspective(f.matrix, f.lens) || !shaped(f.lens)) return false;
    f.shape = projection(f.matrix) ? Found::Projection : Found::Perspective;
    return f.shape == Found::Perspective || std::abs(f.lens.scale-1) < 1e-3; // Else rows were taken for columns.
  }

  // Every matrix of a useful shape in one buffer.
  void scan(const Bound &b, std::vector<Found> &out) const {
    unsigned rigids = 0;
    for (unsigned at = 0; at+48 <= std::min(b.size, reach) && out.size() < 32; at += 16) {
      Found f;
      const bool any = look(b, at, 0, false, f) || look(b, at, 1, false, f) || look(b, at, 2, false, f) || look(b, at, 0, true, f) || look(b, at, 1, true, f);
      if (any && (f.shape != Found::Rigid || rigids++ < 12)) out.push_back(f);
    }
    // Two matrices cannot share memory, and a plain projection is no accident. What overlaps one was read at a wrong offset.
    std::vector<unsigned> plain;
    for (auto &f : out) if (f.shape == Found::Projection) plain.push_back(f.place.offset);
    std::erase_if(out, [&](const Found &f) {
      return f.shape == Found::Perspective && std::any_of(plain.begin(), plain.end(), [&](unsigned at) { return at < f.place.offset+64 && f.place.offset < at+64; });
    });
  }

  void search(std::span<const Bound> bound) {
    std::vector<const Found *> cameras, projections, rigids;
    seen.reserve(4096); // Pointers into it have to stay.
    for (auto &b : bound) {
      auto s = std::find_if(sizes.begin(), sizes.end(), [&](auto &v) { return v.slot == b.slot && v.size == b.size; });
      if (s != sizes.end()) ++s->draws;
      else if (sizes.size() < 16) sizes.push_back({b.slot, b.size, 1});
      auto i = std::find_if(seen.begin(), seen.end(), [&](auto &v) { return v.data == b.data && v.size == b.size; });
      if (i == seen.end()) {
        if (seen.size() == seen.capacity()) continue;
        i = seen.insert(seen.end(), {b.data, b.size, {}});
        scan(b, i->found);
      }
      for (auto &f : i->found) {
        const_cast<Found &>(f).place.slot = uint8_t(b.slot);
        (f.shape == Found::Rigid ? rigids : f.shape == Found::Projection ? projections : cameras).push_back(&f);
      }
    }
    auto add = [&](Kind kind, const Found &first, const Found *second, bool inverse) {
      Recipe r{kind, first.place, second ? second->place : Place{}};
      Candidate c;
      Matrix other = second ? second->matrix : Matrix{};
      if (inverse) {
        r.second.inverse = true;
        if (!invert(second->matrix, other)) return;
      }
      if (combine(kind, first.matrix, other, c.matrix) && fits(c.matrix, c.lens)) vote(table, 256, c, r);
    };
    for (auto f : cameras) add(Kind::Combined, *f, nullptr, false);
    for (auto p : projections)
      for (auto v : rigids)
        if (std::abs(v->size-1) < 2e-3) add(Kind::Separate, *p, v, false), add(Kind::Separate, *p, v, true);
    for (auto f : cameras) for (auto w : rigids) add(Kind::Object, *f, w, false);
    // Only for the line that says why nothing was found.
    if (cameras.empty()) return;
    auto &one = *cameras[0];
    if (!objects++) common = one.lens;
    if (objects == 1 || !same(previous, one.matrix)) ++distinct;
    previous = one.matrix;
    if (std::abs(one.lens.fy/common.fy-1) < 1e-3 && std::abs(one.lens.b/common.b-1) < 1e-2) ++agree;
  }
};

} // namespace dxmt::camera
