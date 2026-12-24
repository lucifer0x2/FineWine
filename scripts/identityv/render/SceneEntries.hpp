// Included at the end of SceneLayer.hpp: what the GPU has found out about older frames, which draws of this one may be handed
// out, the pairs with those of the last frame, and what the GPU needs to draw them.
#pragma once

namespace dxmt {

// Reads what the GPU has finished: which characters were in the picture, and which draws move. What comes from a command
// buffer that failed is worth nothing, and what comes from before a cut belongs to nobody any more.
inline void SceneLayer::collect(uint64_t done, uint64_t failed, uint64_t generation) {
  for (; !looks.empty() && looks.front().seq <= done; looks.pop_front()) {
    auto &f = *looks.front().frame;
    visible.clear();
    if (broken(f, failed) || f.generation != generation) continue;
    for (size_t i = 0; i < f.ids.size(); ++i) if (f.stage->seen()[i]) visible.push_back(f.ids[i]);
    std::sort(visible.begin(), visible.end());
    if (!f.camera.valid) continue;
    std::unordered_map<uint64_t, std::array<std::vector<character::Points>, 3>> draws; // By shape, and by the faces they hide.
    std::unordered_map<uint64_t, character::Movement::State> told; // What the game's thread knew when it drew them.
    for (auto &c : f.captured) if (c.draw.state != character::Movement::Moves && !c.draw.scenery) {
      told[c.draw.shape] = c.draw.state;
      auto &points = draws[c.draw.shape][c.draw.hides].emplace_back();
      for (unsigned k = 0; k < points.size(); ++k) {
        float clip[4];
        std::memcpy(clip, f.stage->memory + c.at + uint64_t(c.range.sample[k]-c.range.first)*16, sizeof(clip));
        points[k] = place(f.camera, clip);
      }
    }
    for (auto &[key, points] : draws) {
      auto mesh = meshes.find(key, frames);
      if (!mesh) continue;
      mesh->look(points, f.camera.metre);
      // Not only when it changes: the game's thread forgets on its own, for example when there are too many.
      if (const auto state = mesh->state(); state != told[key] && box) box->set(key, state);
    }
  }
}

// Takes out what belongs to another scene. Without a depth that is everything.
inline void SceneLayer::drop(Frame &f, uint64_t depth) {
  std::vector<int> moved(f.captured.size(), -1);
  size_t kept = 0;
  for (size_t i = 0; i < f.captured.size(); ++i) {
    if (!depth || f.captured[i].draw.depth != depth) continue;
    moved[i] = int(kept);
    if (kept != i) f.captured[kept] = std::move(f.captured[i]);
    ++kept;
  }
  if (kept == f.captured.size()) return;
  f.captured.resize(kept);
  for (int &p : f.places) if (p >= 0) p = moved[p];
}

// Whether two draws read the same vertices in the same order. Only then does a place of the last frame belong to one of this.
inline bool SceneLayer::same(const Captured &a, const character::Stage &in, const Captured &b, const character::Stage &before) {
  if (a.range.first != b.range.first || a.range.count != b.range.count || a.draw.count != b.draw.count || a.draw.indexBytes != b.draw.indexBytes) return false;
  if (!a.draw.indexBytes) return true;
  if (a.index.ptr() == b.index.ptr()) return a.indexOffset == b.indexOffset; // The game's, which never changes.
  return a.index.ptr() == in.buffer->current() && b.index.ptr() == before.buffer->current() &&
      !std::memcmp(in.memory + a.indexOffset, before.memory + b.indexOffset, size_t(a.draw.count)*a.draw.indexBytes);
}

// Both cameras, and the way from clip space of the last frame to that of this one, without the depth.
inline void SceneLayer::picture(character::Picture &out, const SceneView &a, const SceneView &b, uint32_t w, uint32_t h) {
  out = {};
  out.size[0] = float(w), out.size[1] = float(h);
  out.metre = a.metre;
  if (!a.valid || !b.valid) return;
  const float *rows[2][4] = {{a.eye, a.forward, a.right, a.up}, {b.eye, b.forward, b.right, b.up}};
  for (int r = 0; r < 4; ++r) for (int i = 0; i < 3; ++i) out.now[r][i] = rows[0][r][i], out.before[r][i] = rows[1][r][i];
  // The inverse of the matrix with the columns forward, right, up of this camera.
  const float *f = a.forward, *r = a.right, *u = a.up;
  const auto cross = [](const float *x, const float *y, double *z) { for (int i = 0; i < 3; ++i) z[i] = double(x[(i+1)%3])*y[(i+2)%3] - double(x[(i+2)%3])*y[(i+1)%3]; };
  double inverse[3][3];
  cross(r, u, inverse[0]), cross(u, f, inverse[1]), cross(f, r, inverse[2]);
  const double size = f[0]*inverse[0][0] + f[1]*inverse[0][1] + f[2]*inverse[0][2];
  if (std::abs(size) < 1e-12) return;
  for (int k = 0; k < 3; ++k) for (int c = 0; c < 4; ++c) {
    double sum = 0;
    for (int i = 0; i < 3; ++i) sum += inverse[k][i]*(c < 3 ? double(rows[1][c+1][i]) : double(b.eye[i])-a.eye[i]);
    out.move[k][c] = float(sum/size);
  }
  out.valid = 1;
}

inline void SceneLayer::entries(Frame &f, const SceneMoment &moment) {
  auto &stage = *f.stage;
  if (last && last->stage) f.stageBefore = last->stage;
  picture(*reinterpret_cast<character::Picture *>(stage.memory + character::Stage::picture), f.camera, f.previous, f.width, f.height);
  auto entry = reinterpret_cast<character::Entry *>(stage.memory + character::Stage::entries);
  f.list.reserve(f.captured.size()), f.ids.reserve(f.captured.size());
  std::vector<character::Part> parts;
  for (auto &c : f.captured) if (c.draw.certain && !c.draw.scenery) parts.push_back({c.draw.shape, c.draw.figure, c.draw.hides});
  character::group(parts);
  size_t next = 0;
  for (auto &c : f.captured) {
    if (c.draw.scenery) continue;
    const Captured *old = nullptr;
    const int place = c.draw.part < int(moment.partners.size()) ? moment.partners[c.draw.part] : -1;
    if (f.stageBefore && place >= 0 && place < int(last->places.size()) && last->places[place] >= 0) old = &last->captured[last->places[place]];
    // Instances may have changed places, and nothing here can tell.
    if (old && (c.draw.instances != 1 || old->draw.instances != 1 || !same(c, stage, *old, *f.stageBefore))) old = nullptr;
    c.id = old ? old->id : ids += c.draw.instances;
    if (!c.draw.certain) continue;
    const auto &part = parts[next++];
    for (uint32_t i = 0; i < c.draw.instances && f.list.size() < character::Stage::most; ++i) {
      const uint64_t shift = uint64_t(i)*c.range.count*16;
      auto &out = f.list.emplace_back();
      out.now = stage.handle();
      out.nowOffset = c.at + shift;
      if (old) out.before = f.stageBefore->handle(), out.beforeOffset = old->at + shift;
      out.first = c.range.first, out.vertices = c.range.count;
      out.indices = c.draw.count;
      if (c.index) out.index = c.index->buffer(), out.indexOffset = c.indexOffset, out.indexBytes = c.draw.indexBytes;
      out.outline = part.outline;
      out.moves = c.draw.state == character::Movement::Moves;
      out.figure = c.draw.instances == 1 ? part.figure : 0;
      out.shape = c.draw.shape;
      out.matched = !!old;
      out.visible = std::binary_search(visible.begin(), visible.end(), c.id - i);
      f.ids.push_back(c.id - i);
      stage.seen()[f.list.size()-1] = 0;
      *entry++ = {stage.address + out.nowOffset, old ? f.stageBefore->address + out.beforeOffset : 0, uint32_t(!!old), c.draw.tolerance, out.first, out.vertices};
    }
  }
}

// Gives the memory back. What was learned about the meshes stays while a switch is on.
inline void SceneLayer::rest() {
  last = nullptr;
  looks.clear(), stages.clear(), ranges.clear();
  visible = {};
  refused = {};
}

inline std::string SceneLayer::describe() const {
  if (!last) return "nothing";
  unsigned draws = 0, outlines = 0, matched = 0, seen = 0, triangles = 0, looked = 0, still = 0;
  std::vector<uint32_t> figures;
  for (auto &c : last->captured) looked += !c.draw.certain && !c.draw.scenery;
  for (auto &c : last->list) {
    ++(c.outline ? outlines : draws);
    matched += c.matched, seen += c.visible, still += !c.moves;
    if (c.outline) continue;
    triangles += c.indices/3;
    if (c.figure && std::find(figures.begin(), figures.end(), c.figure) == figures.end()) figures.push_back(c.figure);
  }
  return std::format("characters draws={} outlines={} triangles={} figures={} still={} matched={} visible={} looked={} camera={} generation={} motion={} memory={} MB in {} gpu={:.2f} of {:.2f} ms ease={}",
      draws, outlines, triangles, figures.size(), still, matched, seen, looked, last->camera.valid ? "yes" : "no", last->generation, last->motion ? "yes" : "no", (stages.bytes() + 524288) >> 20, stages.size(), last->gpuMs, last->frameMs, last->ease);
}

} // namespace dxmt
