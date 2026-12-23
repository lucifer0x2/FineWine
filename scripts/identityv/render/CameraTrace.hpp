// Reads the game's camera out of the constant buffers and proves it, for the log only. DXMT_IDV_CAMERA=v1 turns it on,
// "every" also logs the camera of every frame, for tests with a known camera. The picture stays as it is.
// Nothing of an object is logged, neither its matrix nor its place.
#pragma once
#include "CameraPass.hpp"
#include "dxmt_dynamic.hpp"
#include "util_env.hpp"
#include <deque>
#include <unordered_map>

namespace dxmt {

class CameraTrace {
  using Finder = camera::Finder;
  const std::string setting = env::getEnvVar("DXMT_IDV_CAMERA");
  struct Patch { const void *memory; std::vector<char> data; };
  struct Sent { int slot; uint64_t seq; unsigned search, chosen, known; };
  struct Past { std::array<Finder::Camera, Finder::choices> cameras; uint64_t frame = 0; };

  Finder finder;
  camera::Check check;
  std::shared_ptr<camera::Probe> probe;
  std::unordered_map<const void *, Patch> patches; // Contents that only the GPU has, see patch().
  std::array<uint64_t, 4> scenes{}; // Depth textures that matched lately.
  std::deque<Sent> sent;
  std::array<Past, 2> past;         // The frame before and the one before that.
  std::array<char, camera::Probe::slots> busy{};
  Rc<Texture> depth;
  uint64_t frame = 0;
  unsigned index = 0, expected = 0, tries = 0, search = 0, sizeW = 0, sizeH = 0;
  double nextSearch = 0, nextLine = 0, nextFailure = 0;
  bool open = false, matched = false, partly = false;

  static double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

  template<class Buffer>
  const char *contents(Buffer &dynamic) {
    auto allocation = dynamic->immediateName();
    if (!allocation || !allocation->mappedMemory(0)) return nullptr;
    auto memory = static_cast<const char *>(dynamic->immediateMappedMemory());
    if (patches.empty()) return memory;
    auto i = patches.find(dynamic.ptr());
    return i != patches.end() && i->second.memory == memory ? i->second.data.data() : memory;
  }

  void line(const Finder::Camera &c, double now) {
    if (setting != "every" && now < nextLine) return;
    nextLine = now + .5;
    auto p = camera::pose(c.matrix, c.lens);
    Logger::info(std::format("IDV camera f={} eye {:.4f} {:.4f} {:.4f} forward {:.5f} {:.5f} {:.5f} up {:.5f} {:.5f} {:.5f} FOV {:.3f} near {:.4g} far {:.5g} jitter {:.2f} {:.2f} px, {} of {} draws",
        frame, p.eye[0], p.eye[1], p.eye[2], p.forward[0], p.forward[1], p.forward[2], p.up[0], p.up[1], p.up[2], c.lens.degrees(), c.lens.nearest(), c.lens.farthest(),
        c.lens.jitterX*sizeW/2, c.lens.jitterY*sizeH/2, c.votes, finder.draws()));
  }

  // Results whose command buffer is done, in order.
  void collect(uint64_t done, double now) {
    while (!sent.empty() && sent.front().seq <= done) {
      auto s = sent.front();
      sent.pop_front();
      busy[s.slot] = 0;
      auto results = probe->memory[s.slot].load();
      if (!results || s.search != search) continue; // Of choices that are gone.
      check.add(results, s.chosen, s.known);
      if (auto k = check.best(finder.main(), s.known); k != finder.main()) {
        Logger::info(std::format("IDV camera changed from choice {} to {}, median error {:.4f}% to {:.4f}%: {}", finder.main(), k, 100*check.error(finder.main()), 100*check.error(k), finder.describe(k)));
        finder.prefer(k);
      } else if (check.settled() && finder.known() > 1) {
        Logger::info("IDV camera settled: " + finder.describe(k));
        finder.settle();
        renew();
      }
    }
    for (auto &text : check.lines(now)) Logger::info("IDV camera check, " + text);
  }

  void renew() { // The numbers of the choices have changed.
    ++search;
    check.restart();
    past = {};
  }

  void fill(camera::Job &job, unsigned at, const camera::Matrix &to, const camera::Matrix &from, const camera::Lens &lens) {
    camera::Matrix back;
    if (!camera::invert(from, back)) return;
    const auto move = to*back;
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) job.frame.move[at][c*4+r] = float(move.m[r][c]);
    job.frame.lens[at][0] = float(lens.a);
    job.frame.lens[at][1] = float(lens.b);
    job.frame.lens[at][2] = 1;
  }

public:
  const bool on = !setting.empty();

  // Part of a constant buffer was replaced by a copy on the GPU, so the memory of the CPU is behind from here on.
  template<class Buffer>
  void patch(Buffer &dynamic, unsigned length, unsigned offset, const void *data, unsigned bytes) {
    auto now = contents(dynamic);
    if (!now || length > 65536 || offset+bytes > length) return;
    if (!std::exchange(partly, true)) Logger::info("IDV camera: constant buffers are also changed in parts");
    if (patches.size() > 256) patches.clear();
    Patch next{dynamic->immediateMappedMemory(), {now, now+length}};
    std::memcpy(next.data.data()+offset, data, bytes);
    patches[dynamic.ptr()] = std::move(next);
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
      finder.begin(double(w)/h, tries % 3 == 2);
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

  // The depth of this frame has been found, so the scene is complete.
  void match(uint64_t z, const Rc<Texture> &texture) {
    if (std::find(scenes.begin(), scenes.end(), z) == scenes.end()) {
      std::rotate(scenes.begin(), scenes.end()-1, scenes.end());
      scenes[0] = z;
      return;
    }
    matched = true;
    depth = texture;
  }
  bool waiting() const { return on && !matched; }
  bool found() const { return !!depth; }

  // Once a frame, right after the match. Hands out the work for the GPU, or nothing.
  Rc<Texture> take(camera::Job &job, uint64_t seq, uint64_t done) {
    auto texture = std::move(depth);
    depth = nullptr;
    if (!texture) return texture;
    const double now = seconds();
    if (!probe) {
      probe = std::make_shared<camera::Probe>();
      Logger::info("IDV camera: reads the vertex stage's constant buffers of draws into the scene's depth, logs the camera only");
    }
    collect(done, now);
    if (check.failed()) {
      Logger::info("IDV camera does not fit the picture, searching again: " + finder.describe(finder.main()));
      renew();
      finder.restart();
      open = false;
      nextSearch = now + 2;
    }
    std::array<Finder::Camera, Finder::choices> cameras;
    bool fresh = false;
    if (open) {
      const bool searched = finder.searching();
      cameras = finder.end(fresh);
      if (fresh) {
        renew();
        tries = 0;
        for (unsigned k = 0; k < finder.known(); ++k) Logger::info(std::format("IDV camera choice {}: ", k) + finder.describe(k));
      } else if (searched && ++tries >= 3 && now > nextFailure) {
        nextFailure = now + 10;
        Logger::info("IDV camera not found: " + finder.failure());
      } else if (!searched && finder.searching()) Logger::info("IDV camera lost, searching again");
    }
    const unsigned main = finder.main();
    if (cameras[main].valid) line(cameras[main], now);
    sizeW = texture->width();
    sizeH = texture->height();
    job.probe = probe;
    job.frame.size[0] = sizeW, job.frame.size[1] = sizeH;
    job.frame.grid[0] = camera::gridW, job.frame.grid[1] = camera::gridH;
    const auto &before = past[0], &earlier = past[1];
    // Every second frame is checked against the one before it. That is plenty and costs half.
    if (frame%2 == 0 && cameras[main].valid && before.frame+1 == frame && before.cameras[main].valid && earlier.frame+2 == frame && earlier.cameras[main].valid) {
      for (unsigned k = 0; k < finder.known(); ++k)
        if (cameras[k].valid && before.cameras[k].valid) fill(job, k, cameras[k].matrix, before.cameras[k].matrix, cameras[k].lens);
      const auto &lens = cameras[main].lens;
      fill(job, Finder::choices, cameras[main].matrix, cameras[main].matrix, lens);
      fill(job, Finder::choices+1, before.cameras[main].matrix, earlier.cameras[main].matrix, lens);
      auto beside = cameras[main].matrix;
      for (int c = 0; c < 4; ++c) {
        beside.m[0][c] += std::sqrt(2.)/sizeW*beside.m[3][c];
        beside.m[1][c] += std::sqrt(2.)/sizeH*beside.m[3][c];
      }
      fill(job, Finder::choices+2, beside, before.cameras[main].matrix, lens);
      auto slot = std::find(busy.begin(), busy.end(), 0);
      if (slot != busy.end()) {
        *slot = 1;
        job.slot = int(slot-busy.begin());
        sent.push_back({job.slot, seq, search, main, unsigned(finder.known())});
      }
    }
    past = {Past{cameras, frame}, past[0]};
    return texture;
  }

  // At the end of a frame, and when the frame is given up.
  void next() {
    ++frame;
    expected = index;
    index = 0;
    finder.forget();
    open = matched = false;
    depth = nullptr;
  }
};

} // namespace dxmt
