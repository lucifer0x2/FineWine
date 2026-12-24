// Reads the game's camera out of the constant buffers, proves it on depth and hands it to the external package that asks
// for it. Runs when there is such a package (DXMT_IDV_MATERIAL), or for the log alone with DXMT_IDV_CAMERA=v1. Only that
// variable turns the lines in the log on, "every" also logs the camera of every frame, for tests with a known camera.
// Nothing of an object is logged, neither its matrix nor its place.
#pragma once
#include "CameraPass.hpp"
#include "dxmt_dynamic.hpp"
#include "util_env.hpp"
#include <cstdlib>
#include <deque>
#include <unordered_map>

namespace dxmt {

class CameraTrace {
  using Finder = camera::Finder;
  const std::string setting = env::getEnvVar("DXMT_IDV_CAMERA");
  const bool log = !setting.empty(), asked = !env::getEnvVar("DXMT_IDV_MATERIAL").empty();
  const double metre = units(env::getEnvVar("DXMT_IDV_METRE"));
  struct Patch { uint64_t renames; std::vector<char> data; };
  struct Sent { int slot; uint64_t seq; unsigned search, chosen, known; bool end; };
  struct Past { std::array<Finder::Camera, Finder::choices> cameras; uint64_t frame = 0; };

  Finder finder;
  camera::Check check;
  std::shared_ptr<camera::Probe> probe;
  std::unordered_map<uint64_t, Patch> patches; // By serial: contents that only the GPU has, see patch().
  std::array<uint64_t, 4> scenes{}; // Depth textures that matched lately.
  std::deque<Sent> sent;
  std::array<Past, 2> past, kept;   // This frame and the one before. The same for the one whose depth the GPU still has.
  std::array<char, camera::Probe::slots> busy{};
  Rc<Texture> depth;
  SceneView sight;
  uint64_t frame = 0, seen = 0;     // `seen` is the last frame with a scene.
  unsigned index = 0, expected = 0, tries = 0, search = 0, sizeW = 0, sizeH = 0;
  double nextSearch = 0, nextLine = 0, nextFailure = 0;
  bool open = false, matched = false, partly = false;

  static double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

  static double units(const std::string &text) { // The game's units in one metre.
    const double v = std::strtod(text.c_str(), nullptr);
    return v >= 1e-3 && v <= 1e5 ? v : 10;
  }

  template<class Text>
  void say(Text &&text) const { if (log) Logger::info(text()); }

  template<class Buffer>
  const char *contents(Buffer &dynamic) {
    auto allocation = dynamic->immediateName();
    if (!allocation || !allocation->mappedMemory(0)) return nullptr;
    auto memory = static_cast<const char *>(dynamic->immediateMappedMemory());
    if (patches.empty()) return memory;
    // An address proves nothing: after a rename, or in a new buffer, the same one holds something else.
    auto i = patches.find(dynamic->serial);
    return i != patches.end() && i->second.renames == dynamic->renames() ? i->second.data.data() : memory;
  }

  void line(const Finder::Camera &c, double now) {
    if (!log || (setting != "every" && now < nextLine)) return;
    nextLine = now + .5;
    auto p = camera::pose(c.matrix, c.lens);
    Logger::info(std::format("IDV camera f={} eye {:.4f} {:.4f} {:.4f} forward {:.5f} {:.5f} {:.5f} up {:.5f} {:.5f} {:.5f} FOV {:.3f} near {:.4g} far {:.5g} jitter {:.2f} {:.2f} px, {} of {} draws{}",
        frame, p.eye[0], p.eye[1], p.eye[2], p.forward[0], p.forward[1], p.forward[2], p.up[0], p.up[1], p.up[2], c.lens.degrees(), c.lens.nearest(), c.lens.farthest(),
        c.lens.jitterX*sizeW/2, c.lens.jitterY*sizeH/2, c.votes, finder.draws(), check.settled() ? ", certain" : check.usable() ? ", usable" : ""));
  }

  // Results whose command buffer is done, in order.
  void collect(uint64_t done, double now) {
    const bool before = check.usable();
    while (!sent.empty() && sent.front().seq <= done) {
      auto s = sent.front();
      sent.pop_front();
      busy[s.slot] = 0;
      auto results = probe->memory[s.slot].load();
      if (!results || s.search != search) continue; // Of choices that are gone.
      check.add(results, s.chosen, s.known, s.end, s.chosen == finder.main());
      auto &m = check.medians();
      if (setting == "every") Logger::info(std::format("IDV camera checked, moves {:.2f} px, own {:.5f}% none {:.5f}% late {:.5f}% beside {:.5f}%{}", m.shift, 100*m.own, 100*m.none, 100*m.late, 100*m.beside, s.end ? ", end of a round" : ""));
      if (auto k = check.best(finder.main(), s.known); k != finder.main()) {
        say([&] { return std::format("IDV camera changed from choice {} to {}: {}", finder.main(), k, finder.describe(k)); });
        finder.prefer(k);
        check.restart();
      } else if (check.settled() && finder.known() > 1) {
        finder.settle();
        renumber();
      }
    }
    if (check.usable() != before) say([&] { return before ? "IDV camera in doubt" : "IDV camera usable: " + finder.describe(finder.main()); });
    if (log) for (auto &text : check.lines(now)) Logger::info("IDV camera check, " + text);
  }

  void renumber() { // The numbers of the choices have changed.
    ++search;
    past = kept = {};
  }

  // Reads the cameras of this frame once its scene is complete.
  void look(uint64_t done) {
    const double now = seconds();
    if (!probe) {
      probe = std::make_shared<camera::Probe>();
      say([&] { return std::string("IDV camera: reads the vertex stage's constant buffers of draws into the scene's depth, ") + (asked ? "logs the camera and hands it to a package" : "logs the camera only"); });
    }
    collect(done, now);
    // After a loading screen or a menu the same place in memory may mean something else.
    const bool other = std::exchange(seen, frame)+30 < frame;
    if (check.failed() || (other && !finder.searching())) {
      say([&] { return (other ? "IDV camera: another scene, searching again after " : "IDV camera does not fit the picture, searching again after ") + finder.describe(finder.main()); });
      renumber();
      check.restart();
      finder.restart();
      open = false;
      nextSearch = other ? 0 : now + 2;
    }
    std::rotate(past.begin(), past.end()-1, past.end());
    past[0] = {{}, frame};
    auto &cameras = past[0].cameras;
    if (open) {
      const bool searched = finder.searching();
      bool fresh = false;
      cameras = finder.end(fresh);
      if (fresh) {
        auto found = cameras;
        renumber();
        check.restart();
        past[0] = {found, frame};
        tries = 0;
        for (unsigned k = 0; k < finder.known(); ++k) say([&] { return std::format("IDV camera choice {}: ", k) + finder.describe(k); });
      } else if (searched && ++tries >= 3 && now > nextFailure) {
        nextFailure = now + 10;
        say([&] { return "IDV camera not found: " + finder.failure(); });
      } else if (!searched && finder.searching()) {
        check.restart();
        say([&] { return "IDV camera lost, searching again"; });
      }
    }
    sizeW = depth->width();
    sizeH = depth->height();
    auto &main = cameras[finder.main()];
    if (!main.valid) return;
    line(main, now);
    if (asked && check.usable()) sight = camera::sight(main.matrix, main.lens, metre);
  }

public:
  // A refused package needs no camera.
  bool on() const { return log || (asked && !SceneView::unwanted.load(std::memory_order_relaxed)); }

  // Part of a constant buffer was replaced by a copy on the GPU, so the memory of the CPU is behind from here on.
  template<class Buffer>
  void patch(Buffer &dynamic, unsigned length, unsigned offset, const void *data, unsigned bytes) {
    auto now = contents(dynamic);
    if (!now || length > 65536 || offset+bytes > length) return;
    if (!std::exchange(partly, true)) say([] { return "IDV camera: constant buffers are also changed in parts"; });
    Patch next{dynamic->renames(), {now, now+length}};
    std::memcpy(next.data.data()+offset, data, bytes);
    if (patches.size() > 256) patches.clear(); // Not earlier, `now` may lie in one of them.
    patches[dynamic->serial] = std::move(next);
  }

  // A draw that writes depth. Only the textures that turned out to be the scene count.
  template<class Stage>
  void draw(uint64_t z, unsigned w, unsigned h, Stage &vs) {
    if (std::find(scenes.begin(), scenes.end(), z) == scenes.end()) return;
    const unsigned stride = std::max(1u, expected/Finder::sampled);
    if (!open) {
      const double now = seconds();
      if (finder.searching() && now < nextSearch) return;
      if (finder.searching()) nextSearch = now + .5;
      finder.begin(double(w)/h, tries % 3 == 2, 1); // SsaoMatch.hpp only takes a scene cleared to 1 and drawn with less.
      open = true;
    }
    if (index++ % stride || finder.draws() >= 2*Finder::sampled) return;
    std::array<camera::Bound, 14> bound;
    std::array<Rc<DynamicBuffer>, 14> hold;
    unsigned n = 0;
    for (unsigned slot = 0; slot < bound.size(); ++slot) {
      if (!vs.ConstantBuffers.test_bound(slot)) continue;
      auto &entry = vs.ConstantBuffers.at(slot);
      UINT length = 0, flags = 0;
      auto dynamic = entry.Buffer ? entry.Buffer->dynamicBuffer(&length, &flags) : nullptr;
      const char *data = dynamic ? contents(dynamic) : nullptr;
      const uint64_t from = uint64_t(entry.FirstConstant)*16;
      if (!data || from >= length) continue;
      const unsigned bytes = unsigned(std::min<uint64_t>(length-from, uint64_t(entry.NumConstants)*16));
      bound[n] = {slot, bytes, reinterpret_cast<const float *>(data+from)};
      hold[n++] = std::move(dynamic);
    }
    if (n) finder.draw({bound.data(), n});
  }

  // The depth of this frame has been found, so the scene is complete. `done` is the last command buffer that has ended.
  void match(uint64_t z, const Rc<Texture> &texture, uint64_t done) {
    if (matched) return;
    if (std::find(scenes.begin(), scenes.end(), z) == scenes.end()) {
      std::rotate(scenes.begin(), scenes.end()-1, scenes.end());
      scenes[0] = z;
      return;
    }
    matched = true;
    depth = texture;
    look(done);
  }
  bool waiting() const { return on() && !matched; }
  bool found() const { return !!depth; }
  // The camera of this frame for a package. Not valid unless CameraTrust.hpp allows it.
  const SceneView &view() const { return sight; }

  // Once a frame, after the match. Hands out the work for the GPU, or nothing. Most frames need none.
  Rc<Texture> take(camera::Job &job, uint64_t seq) {
    auto texture = std::move(depth);
    depth = nullptr;
    const unsigned main = finder.main();
    const auto &now = past[0], &before = past[1];
    if (!texture || !now.cameras[main].valid || !before.cameras[main].valid || before.frame+1 != frame) return nullptr;
    using camera::Trust;
    const uint64_t age = kept[0].cameras[main].valid && kept[1].cameras[main].valid ? frame-kept[0].frame : ~0ull; // Since the round began.
    const bool closely = check.closely();
    job.probe = probe;
    job.frame.size[0] = sizeW, job.frame.size[1] = sizeH;
    job.frame.grid[0] = camera::gridW, job.frame.grid[1] = camera::gridH;
    job.keep = age >= (closely ? Trust::round : check.period());
    auto slot = std::find(busy.begin(), busy.end(), 0);
    if ((closely ? age <= Trust::round : age == Trust::round) && slot != busy.end()) {
      for (unsigned k = 0; k < finder.known(); ++k)
        if (now.cameras[k].valid && kept[0].cameras[k].valid) job.fill(k, now.cameras[k].matrix, kept[0].cameras[k].matrix, now.cameras[k].lens);
      const auto &c = now.cameras[main];
      job.fill(Finder::choices, c.matrix, c.matrix, c.lens);
      job.fill(Finder::choices+1, before.cameras[main].matrix, kept[1].cameras[main].matrix, c.lens);
      auto beside = c.matrix;
      for (int i = 0; i < 4; ++i) {
        beside.m[0][i] += std::sqrt(2.)/sizeW*beside.m[3][i];
        beside.m[1][i] += std::sqrt(2.)/sizeH*beside.m[3][i];
      }
      job.fill(Finder::choices+2, beside, kept[0].cameras[main].matrix, c.lens);
      *slot = 1;
      job.slot = int(slot-busy.begin());
      sent.push_back({job.slot, seq, search, main, unsigned(finder.known()), age == Trust::round});
    }
    if (job.keep) kept = past;
    return job.keep || job.slot >= 0 ? texture : nullptr;
  }

  // At the end of a frame, and when the frame is given up.
  void next() {
    ++frame;
    expected = index;
    index = 0;
    finder.forget();
    open = matched = false;
    depth = nullptr;
    sight = {};
  }
};

} // namespace dxmt
