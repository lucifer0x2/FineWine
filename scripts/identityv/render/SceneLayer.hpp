// Collects what a frame draws of its characters and hands it out as SceneFacts. One for each encoding context, only the
// thread that encodes touches it. The first draw makes it take memory, and half a second without a scene gives it back.
//
// Who waits for whom: a draw of the game that is captured writes into the stage of its frame in the vertex step of its pass.
// The stage remembers these passes, and the scene step waits for them, also for those of the frame before, see SsaoPass.hpp.
// The memory comes back into use only when the GPU is done with it.
#pragma once
#include "CharacterDraw.hpp"
#include "CharacterGroup.hpp"
#include "CharacterPass.hpp"
#include "CharacterRange.hpp"
#include "CharacterSteady.hpp"
#include "SceneCost.hpp"
#include "SceneSwitch.hpp"
#include <deque>
#include <format>
#include <optional>

namespace dxmt {

class SceneLayer {
public:
  struct Captured { // Its positions are in the stage of the frame, valid until the frame is let go.
    character::Draw draw;
    character::Range range;
    uint64_t at = 0; // Where the position of index `range.first` of the first instance is. Each has `range.count` of them.
    uint32_t id = 0; // The same for the same thing in every frame.
    bool rigid = false; // Nothing can have bent it: `draw.rigid`, and its vertex buffers have never changed.
    Rc<BufferAllocation> index; // The game's if nobody can ever change it, else the stage's with a copy. Null without any.
    uint64_t indexOffset = 0;
  };
  struct Frame : SceneFacts { // Owns what the facts point to.
    std::vector<SceneCharacter> list;
    std::vector<uint32_t> ids; // Of the list.
    std::shared_ptr<character::Stage> stage, stageBefore;
    std::vector<Captured> captured;
    std::vector<int> places; // Of each part of the game's thread in `captured`, or -1.
    bool drawn = false;      // The pass over the finished scene belongs to it.
  };
  // What a capture needs to know of the encoding context.
  struct Place {
    WMT::Device device;
    uint64_t seq, done; // This command buffer, and the last one that has ended.
    Buffer *index;
    uint64_t indexOffset;
    std::array<Buffer *, 32> streams;
  };
  struct Room { Buffer *memory; uint64_t address; uint32_t first, count; };

private:
  struct Look { std::shared_ptr<Frame> frame; uint64_t begun, seq; };
  std::shared_ptr<Frame> now, last;
  SceneFactsRef shown;
  character::Stages stages;
  character::Ranges ranges;
  character::Steady steady;
  character::Meshes meshes;
  character::Refusals refused;
  std::deque<Look> looks; // Frames whose results the CPU has not read yet.
  std::vector<uint32_t> visible; // The ids of all that were in the picture in the newest frame that is known, in order.
  std::shared_ptr<character::Verdicts> box; // That of the last scene.
  std::unique_ptr<character::Pass> pass;
  uint64_t indices = 0, frames = 0; // To run again in this frame, and all frames so far.
  uint32_t ids = 0, idle = 30; // Frames without a scene. Idle from the start.

  static std::array<float, 3> place(const SceneView &c, const float *p) { // From clip space to the world.
    std::array<float, 3> out;
    for (int i = 0; i < 3; ++i) out[i] = c.eye[i] + p[3]*c.forward[i] + p[0]*c.right[i] + p[1]*c.up[i];
    return out;
  }
  static void picture(character::Picture &out, const SceneView &a, const SceneView &b, uint32_t w, uint32_t h);
  void collect(uint64_t done, uint64_t failed, uint64_t generation);
  static bool same(const Captured &a, const character::Stage &in, const Captured &b, const character::Stage &before);
  void drop(Frame &f, uint64_t depth);
  void entries(Frame &f, const SceneMoment &moment);
  void rest();
  // Whether a command buffer that wrote into its stage has ended with an error.
  static bool broken(const Frame &f, uint64_t failed) { return failed && f.stage && failed >= f.stage->begun; }

public:
  static constexpr uint64_t mostIndices = 3'000'000; // Indices times instances in a frame. What is no certain character stops at half.

  // Whether there is room for this draw, and where. Nothing if it is left out. What it costs is known before it is done.
  std::optional<Room> capture(const Place &p, const character::Draw &draw) {
    const uint64_t whole = uint64_t(draw.count)*draw.instances, size = draw.indexBytes;
    if (indices+whole > (draw.certain ? mostIndices : mostIndices/2)) return leave(draw);
    if (!now) {
      now = std::make_shared<Frame>();
      const size_t many = last ? last->captured.size()+8 : 32;
      now->captured.reserve(many), now->places.reserve(many);
    }
    if (now->captured.size() >= 4*character::Stage::most || (!now->stage && !(now->stage = stages.get(p.device, p.seq, p.done)))) return {};
    auto &stage = *now->stage;
    Captured c{draw};
    const char *from = nullptr;
    uint64_t copy = 0; // Bytes of indices.
    if (size) {
      auto &buffer = *p.index->current();
      const uint64_t offset = p.indexOffset + uint64_t(draw.first)*size;
      if (!(from = character::Ranges::memory(buffer, offset, draw.count, size, p.index->length(), p.done))) return {}; // Out of reach.
      const auto range = ranges.find(buffer, from, draw.count, size, frames, draw.certain);
      if (!range) return leave(draw);
      c.range = *range;
      c.index = &buffer, c.indexOffset = buffer.currentSuballocationOffset() + offset;
      if (!character::Ranges::fixed(buffer)) copy = uint64_t(draw.count)*size;
    } else {
      c.range = {0, draw.count};
      for (unsigned k = 0; k < 4; ++k) c.range.sample[k] = uint32_t(uint64_t(draw.count)*(2*k+1)/8);
    }
    // All it needs at once, and nothing is copied before there is room.
    const uint64_t positions = character::Room::positions(c.range.count, draw.instances);
    if (!positions || (copy && !ranges.spend(copy, draw.certain))) return leave(draw);
    const uint64_t at = stage.room.take(positions+copy, draw.certain);
    if (!at) return stages.missed(positions+copy, draw.certain), leave(draw);
    if (copy) {
      std::memcpy(stage.memory + at+positions, from, copy);
      c.index = stage.buffer->current(), c.indexOffset = at+positions;
    }
    c.at = at+16;
    c.rigid = draw.rigid;
    if (draw.scenery) for (uint32_t left = draw.streams; left; left &= left-1) {
      auto b = p.streams[std::countr_zero(left)];
      c.rigid &= b && steady.holds(*b, frames);
    }
    indices += whole;
    stage.seq = p.seq;
    if (!draw.scenery) {
      if (draw.part >= int(now->places.size())) now->places.resize(draw.part+1, -1);
      now->places[draw.part] = int(now->captured.size());
    }
    const Room out{stage.buffer.ptr(), stage.address + at, c.range.first, c.range.count};
    now->captured.push_back(std::move(c));
    return out;
  }

  // The scene of this frame is complete, and the interface comes next. The result is null if nobody asked. `failed` is the
  // last command buffer that ended with an error.
  std::shared_ptr<Frame> finish(WMT::Device device, WMT::Library library, const SceneMoment &moment, const SceneView &camera, uint32_t w, uint32_t h, uint64_t seq, uint64_t done, uint64_t failed) {
    if (!moment.settings.characters()) return nullptr;
    if (std::exchange(box, moment.verdicts) != moment.verdicts) meshes.clear(); // Another scene.
    collect(done, failed, moment.generation);
    refused.add(moment.refused);
    auto f = now ? std::move(now) : std::make_shared<Frame>();
    now = nullptr;
    f->settings = moment.settings;
    f->camera = camera;
    std::copy_n(moment.light, 3, f->light);
    f->lightKnown = moment.lightKnown;
    f->width = w, f->height = h;
    f->frame = moment.frame, f->seconds = moment.seconds;
    f->generation = moment.generation;
    if (last && (last->frame+1 != f->frame || last->generation != f->generation || broken(*last, failed))) last = nullptr;
    if (last) f->previous = last->camera;
    if (!pass) pass = std::make_unique<character::Pass>();
    const bool motion = moment.settings.motion() || pass->show, ready = pass->ready(device, library, motion);
    drop(*f, broken(*f, failed) ? 0 : moment.depth);
    if (!f->stage) f->stage = stages.get(device, seq, done);
    if (f->stage) {
      auto &stage = *f->stage;
      stage.seq = seq;
      if (!ready || !motion || !pass->moves() || !character::Pass::image(device, stage.motion, w, h, WMTPixelFormatRG16Float)) stage.motion = {};
      entries(*f, moment);
      if (!ready) f->list.clear(), f->ids.clear(); // Nobody could say what is in the picture.
      f->drawn = ready;
      if (f->stageBefore) f->stageBefore->seq = seq;
      f->seen = stage.handle();
      f->motion = stage.motion;
      looks.push_back({f, stage.begun, seq});
    }
    f->characters = f->list;
    last = f;
    shown = f;
    return f;
  }

  template<class Wait, class Update>
  void draw(WMT::Device device, WMT::Library library, WMT::CommandBuffer buffer, Frame &f, WMT::Texture depth, WMT::Texture color, Wait &&wait, Update &&update) {
    if (!f.drawn || !pass) return;
    pass->encode(device, buffer, depth, *f.stage, f.stageBefore.get(), f.list, f.width, f.height, wait, update);
    if (pass->show) pass->paintOver(device, library, buffer, color, *f.stage, f.width, f.height, wait, update);
  }

  // For the presenter, once a frame. Null if the scene of this frame was not recognised: then show today's picture. `wanted`
  // is whether a feature is switched on.
  SceneFactsRef present(bool wanted, uint64_t done) {
    ++frames;
    if (now) {
      if (now->stage) stages.frame(now->stage->room);
      now = nullptr;
    } else if (shown && last && last->stage) stages.frame(last->stage->room);
    indices = 0;
    ranges.next(frames), steady.next(frames);
    if (frames % 512 == 0) meshes.tidy(frames);
    idle = shown ? 0 : idle+1;
    if (idle >= 30 && idle % 30 == 0) rest(); // Switched off, or a menu for a while.
    if (idle >= 30 && !wanted && pass && !pass->building()) {
      pass = nullptr, meshes.clear(), steady.clear();
      Logger::info("IDV Scene: off, gives everything back");
    }
    return std::exchange(shown, nullptr);
  }
  bool active() const { return idle < 30; }                  // For the clock of the GPU's work.
  unsigned never() const { return pass ? pass->broken() : 0; } // The features that cannot work here, bits of SceneSwitches.

  void wrote(uint64_t encoder) { // The vertex step of the pass that the last capture went into.
    auto &w = now->stage->writers;
    if (w.empty() || w.back() != encoder) w.push_back(encoder);
  }
  std::string describe() const; // One line for the log.
  // Every two seconds with DXMT_IDV_SCENE_LOG=v1, every frame with "every".
  void log(uint64_t frame) {
    auto &how = SceneCost::log();
    if (how.empty() || stages.empty() || (how != "every" && frame % 120)) return;
    Logger::info(std::format("IDV Scene f={} ", frame) + describe() + " " + SceneCost::describe(how == "every" ? 1 : 120));
    if (refused.any()) Logger::info("IDV Scene " + std::exchange(refused, {}).describe());
  }

private:
  std::nullopt_t leave(const character::Draw &draw) {
    if (!draw.scenery) refused.add(character::Refusal::Budget);
    return std::nullopt;
  }
};

} // namespace dxmt
#include "SceneEntries.hpp"
