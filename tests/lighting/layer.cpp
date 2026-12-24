// SceneryLayer.hpp and Lighting.hpp as DXMT calls them, with stub.hpp in the place of the tracer: layer CASE
#include "SceneryLayer.hpp"
#include <cstdio>
using namespace dxmt;

struct Handle { obj_handle_t handle = 5; };
struct Memory { Handle buffer() { return {}; } };
struct Captured { character::Draw draw; struct { uint32_t first, count; } range; uint64_t at; bool rigid; Memory *index; uint64_t indexOffset; };
struct Stage { Handle handle() { return {}; } };
struct Frame : SceneFacts { std::vector<Captured> captured; Stage *stage = nullptr; };
struct Data {
  std::shared_ptr<Frame> scene = std::make_shared<Frame>();
  std::shared_ptr<scenery::Picked> scenery = std::make_shared<scenery::Picked>();
  struct { Handle texture() { return {}; } } depth;
  bool drawn = false, effects = false;
  uint32_t settings[4]{};
};

int main(int count, char **args) {
  const std::string name = count > 1 ? args[1] : "";
  constexpr unsigned shadows = SceneSwitches::Shadows, lamps = SceneSwitches::Lamps, wet = SceneSwitches::Reflections;
  SceneryLayer layer;
  SceneLighting lights;
  SceneTracer tracer;
  int fences = 0;
  const auto data = [&](std::vector<uint64_t> forget = {}) {
    Data d;
    d.scene->settings.shadows = d.scene->settings.reflections = d.scene->settings.lamps = d.scene->settings.shafts = true;
    d.scene->camera.valid = 1, d.scene->camera.metre = 1;
    d.scenery->forget = std::move(forget);
    return d;
  };
  const auto frame = [&](Data d, unsigned on, bool present = true) { // The scene step, then Present. "b": the tracer makes its structures.
    layer.encode({1}, tracer, d, fences, on, {3, 2, 0}), calls += 'b';
    lights.draw({1}, tracer, d, fences, layer.needed(on), {3, 2, 0});
    if (present) layer.present(tracer, on), lights.present({}, tracer, on);
    calls += ' ';
  };
  if (name == "off") { // The three go off while the shadows stay, before the lights ever had a frame, and with something to forget:
    frame(data(), shadows | lamps); // the scenery is given back before anything is traced. Then on again: nothing old comes back.
    frame(data({7}), shadows);
    frame(data(), shadows | lamps);
    std::printf("%s%u\n", calls.c_str(), last_scenery.forgets);
  }
  if (name == "older") { // The switches of the frame are off already, those of now are on again.
    frame(data(), shadows | lamps);
    auto d = data();
    d.scene->settings.reflections = d.scene->settings.lamps = d.scene->settings.shafts = false;
    d.scenery = nullptr;
    frame(d, shadows | lamps);
    std::printf("%s\n", calls.c_str());
  }
  if (name == "forget") { // The list waits for the tracer and until it was carried out, and too long a list takes everything away.
    tracer.tracer = 0;
    frame(data({7}), lamps);
    tracer.tracer = 1, forgotten = 0;
    frame(data({8}), lamps);
    const unsigned first = last_scenery.forgets;
    forgotten = 1;
    frame(data(), lamps);
    const unsigned again = last_scenery.forgets, names = unsigned(last_scenery.forget[0]*10 + last_scenery.forget[1]);
    frame(data(), lamps);
    const unsigned then = last_scenery.forgets;
    frame(data(std::vector<uint64_t>(40, 9)), lamps);
    std::printf("%s%u %u %u %u %u %u\n", calls.c_str(), first, again, names, then, last_scenery.forgets, last_scenery.forget_all);
  }
  if (name == "camera") { // Without a certain camera only what must go is handed over.
    auto d = data({7});
    d.scene->camera.valid = 0;
    frame(d, lamps);
    std::printf("%s%u %.0f\n", calls.c_str(), last_scenery.forgets, last_scenery.camera[3]);
  }
  if (name == "fails") { // Its pipelines cannot be made: said once, given back, and never asked again.
    answer = -1;
    for (int i = 0; i < 3; ++i) frame(data(), shadows | lamps);
    std::printf("%s%u\n", calls.c_str(), SceneSwitches::withdrawn);
  }
  if (name == "one") { // All three are on in the frame, only one of them is on now.
    tracer.holds = true;
    frame(data(), wet);
    std::printf("%s%d %d %d\n", calls.c_str(), last_lights.wet > 0, last_lights.glow > 0, last_lights.haze > 0);
  }
  if (name == "loose") { // Two draws were captured, the buffers of one of them have changed.
    Stage stage;
    auto d = data();
    d.scene->stage = &stage;
    const auto news = d.scenery->to = std::make_shared<scenery::News>();
    d.scenery->things = {{1, 11, 12, 13}, {2, 21, 22, 23}};
    for (int i = 0; i < 2; ++i) { Captured c{{}, {0, 36}, 16, i == 0, nullptr, 0}; c.draw.scenery = true, c.draw.part = i, c.draw.count = 36; d.scene->captured.push_back(c); }
    answer = 1;
    frame(d, lamps);
    unsigned taken = 0, rests = 0;
    news->read([] {}, [&](auto &look) { taken = taken*100 + unsigned(look.mesh); }, [&](uint64_t b) { rests = rests*100 + unsigned(b); }, [](uint64_t) {});
    std::printf("%u %llu %llu %u %u\n", last_scenery.draws, last_scenery.draw[0].key, last_scenery.draw[0].mesh, taken, rests);
  }
}
