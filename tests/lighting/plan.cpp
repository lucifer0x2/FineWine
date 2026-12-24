// SceneryPlan.hpp without a game, partly together with scenery_store.c: plan CASE
#include "SceneryPlan.hpp"
extern "C" {
#include "scenery_store.h"
}
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <string>
using namespace dxmt;

// Somebody stands still for some seconds and then walks for two minutes through 300x300 m with 3,000 things made of 150 meshes,
// looking round. In every frame `moving` draws more come from a buffer that is filled anew each time, and `ranges` from one that
// stays but with another range. What was taken comes back after two frames, as in DXMT. Prints how much of what is drawn is known
// while walking (%), the longest time below a quarter (tenths of a second), how many looks a frame go to those others, and how
// many meshes are remembered.
static void walk(int stand, int moving, int ranges) {
  struct Thing { float x, z; uint64_t mesh; };
  struct Seen { int frame; std::vector<std::pair<scenery::Look, int>> looks; };
  static fw_scenery_store store;
  scenery::Plan plan;
  scenery::Taken taken;
  std::vector<Thing> all;
  std::deque<Seen> way;
  uint32_t random = 7;
  const auto next = [&] { random = random*1664525u + 1013904223u; return (random >> 8)/16777216.f; };
  for (int i = 0; i < 3000; ++i) all.push_back({next()*300, next()*300, 1000 + uint64_t(i % 150)});
  double known = 0, shown = 0;
  long wasted = 0;
  int below = 0, worst = 0;
  const int frames = (stand + 120)*60;
  for (int f = 1; f <= frames; ++f) {
    const float t = std::max(0.f, f/60.f - stand), way_x = 30 + 1.8f*t, way_z = 40 + 100*std::sin(t*.02f) + 60, a = .6f + 1.2f*std::sin(t*.35f);
    Seen now{f, {}};
    int in_view = 0, solid = 0;
    const auto draw = [&](uint64_t mesh, uint64_t buffers, int thing) {
      scenery::Look look{0, mesh, mesh, buffers};
      if (taken.rests(buffers) || !(look.thing = plan.look(mesh, 1, 200))) return;
      now.looks.push_back({look, thing}), wasted += thing < 0;
    };
    for (int i = 0; i < moving; ++i) draw(1'000'000 + f*100ull + i, 50 + i % 3, -1);
    for (int i = 0; i < ranges; ++i) draw(900'000'000 + f*100ull + i, 60, -2);
    for (int i = 0; i < int(all.size()); ++i) {
      const float x = all[i].x - way_x, z = all[i].z - way_z, along = x*std::cos(a) + z*std::sin(a), across = std::abs(z*std::cos(a) - x*std::sin(a));
      if (along < 1 || along > 60 || across > along) continue;
      ++in_view;
      for (uint32_t k = 0; k < store.used; ++k) if (store.thing[k].state == FW_THING_SOLID && store.thing[k].low[0] == all[i].x && store.thing[k].low[2] == all[i].z) { ++solid; break; }
      draw(all[i].mesh, all[i].mesh % 40, i);
    }
    if (t > 0) known += solid, shown += in_view, below = solid*4 < in_view ? below+1 : 0, worst = std::max(worst, below);
    way.push_back(std::move(now));
    plan.next(), taken.next();
    if (way.front().frame+2 > f) continue;
    for (auto &[look, thing] : way.front().looks) {
      if (thing == -1) { taken.rest(look.buffers); continue; }
      plan.taken(look.thing), taken.add(look.mesh);
      fw_scenery_sight s{look.key, look.mesh, {}, {}, 10, 200, 100};
      const float x = thing < 0 ? float(f) : all[thing].x, z = thing < 0 ? 900.f : all[thing].z;
      s.low[0] = x, s.low[2] = z, s.high[0] = x+2, s.high[1] = 2, s.high[2] = z+2;
      uint32_t which;
      if (const int what = fw_scenery_look(&store, &s, uint32_t(way.front().frame), &which); what == FW_LOOK_KEEP || what == FW_LOOK_KNOWN) plan.settled(look.thing);
    }
    if (f % 64 == 0) fw_scenery_age(&store, uint32_t(f));
    way.pop_front();
  }
  std::printf("%.0f %d %.1f %zu\n", 100*known/shown, worst/6, double(wasted)/frames, taken.size());
}

int main(int count, char **args) {
  const std::string name = count > 1 ? args[1] : "";
  scenery::Plan plan;
  if (name == "walk") walk(std::atoi(args[2]), std::atoi(args[3]), std::atoi(args[4])); // seconds of standing, draws with a new range from a new and from an old buffer
  if (name == "quiet" || name == "hidden") { // 100 crates of one mesh. "hidden": they never get solid. Looks in the first 60
    int looks[3]{};                          // frames, up to 300, and in the 300 after that.
    for (int f = 0; f < 600; ++f) {
      std::vector<uint64_t> asked;
      for (int i = 0; i < 100; ++i) if (auto key = plan.look(5, 1, 12)) asked.push_back(key);
      looks[f < 60 ? 0 : f < 300 ? 1 : 2] += int(asked.size());
      plan.next();
      for (auto key : asked) { plan.taken(key); if (f > 30 && name != "hidden") plan.settled(key); }
    }
    std::printf("%d %d %d %zu\n", looks[0], looks[1], looks[2], plan.size());
  }
  if (name == "another") { // One of six crates goes, and 30 frames later another one comes: how soon it is looked at.
    int since = -1;
    for (int f = 0; f < 400; ++f) {
      std::vector<uint64_t> asked;
      for (int i = 0; i < (f >= 300 && f < 330 ? 5 : 6); ++i) if (auto key = plan.look(5, 1, 12)) { asked.push_back(key); if (f >= 330 && since < 0 && i == 0) since = f-330; }
      plan.next();
      for (auto key : asked) plan.taken(key), plan.settled(key);
    }
    std::printf("%d\n", since);
  }
  if (name == "budget") { // Many large ones at once.
    int most = 0, draws = 0;
    for (int f = 0; f < 50; ++f) {
      int triangles = 0;
      for (int i = 0; i < 200; ++i) if (auto key = plan.look(i, 1, 9000)) triangles += 9000, plan.taken(key), draws += f == 0;
      most = std::max(most, triangles);
      plan.next();
    }
    std::printf("%d %d %d\n", most, draws, plan.look(9999, 1, 100001) != 0);
  }
  if (name == "lost") { // Its positions could not be taken: it is asked for again.
    int asked = 0;
    for (int f = 0; f < 32; ++f) asked += plan.look(5, 1, 12) != 0, plan.next();
    std::printf("%d\n", asked);
  }
  if (name == "many") { // 512 draws a frame, as many as CharacterWatch.hpp hands over, all different and never the same twice, as while a
    double best = 1e9;  // map is loaded: how long the worst frame takes (the best of five runs, in us), and whether what is kept has an end.
    for (int run = 0; run < 5; ++run) {
      double worst = 0;
      for (int f = 0; f < 400; ++f) {
        const auto from = std::chrono::steady_clock::now();
        for (int i = 0; i < 512; ++i) if (auto key = plan.look((run*400ull + f)*512 + i + 1, 1, 200)) plan.taken(key);
        plan.next();
        worst = std::max(worst, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count());
      }
      best = std::min(best, worst);
    }
    std::printf("%.0f %d\n", best, plan.size() <= scenery::Plan::mostThings);
  }
  if (name == "taken") { // Meshes that come once: those of the last frames are remembered, and there is an end. A buffer that changes rests.
    scenery::Taken all;
    for (int f = 0; f < 5000; ++f, all.next()) for (int i = 0; i < 10; ++i) all.add(f*10+i);
    const size_t size = all.size();
    const bool last = all.remove(49'999), again = all.remove(49'999), first = all.remove(3);
    all.rest(4);
    const bool rests = all.rests(4), other = all.rests(5);
    for (int f = 0; f < 2000; ++f) all.next();
    std::printf("%d %d %d %d %d %d %d\n", size <= scenery::Taken::most, last, again, first, rests, other, all.rests(4));
  }
  if (name == "worth") { // Frames with rays: 800 in which nothing fits, the first 100 of them, 100 after a cut, and 100 in which it fits.
    scenery::Worth worth;
    int first = 0, all = 0, cut = 0, fits = 0;
    for (int f = 0; f < 800; ++f) { const bool on = worth.step(false, f == 0); all += on, first += on && f < 100; }
    for (int f = 0; f < 100; ++f) cut += worth.step(false, f == 0);
    for (int f = 0; f < 100; ++f) fits += worth.step(true, false);
    std::printf("%d %d %d %d\n", first, all, cut, fits);
  }
  if (name == "news") { // Nobody reads for a long time.
    scenery::News news;
    size_t taken = 0, settled = 0, cleared = 0, loose = 0;
    const uint64_t some[3] = {4, 5, 6};
    news.put({{1}, {2}}, {}, some, 3, false), news.put({{3}}, {8}, some, 1, true), news.put({}, {}, some, 0, false);
    news.read([&] { ++cleared; }, [&](auto &look) { taken = taken*10 + look.thing; }, [&](uint64_t key) { loose = loose*10 + key; }, [&](uint64_t key) { settled = settled*10 + key; });
    for (int f = 0; f < 100'000; ++f) news.put({{1}, {2}}, {7}, some, 3, false);
    size_t many = 0;
    news.read([] {}, [&](auto &) { ++many; }, [&](uint64_t) { ++many; }, [&](uint64_t) { ++many; });
    std::printf("%zu %zu %zu %zu %d\n", cleared, taken, loose, settled, many < 200'000);
  }
  if (name == "cuts") {
    const auto shader = [](std::vector<uint32_t> code) {
      std::vector<uint32_t> out(9);
      std::memcpy(out.data(), "DXBC", 4);
      out[7] = 1, out[8] = 36;
      out.push_back(0), std::memcpy(&out[9], "SHEX", 4);
      out.push_back(uint32_t(code.size()+2)*4), out.push_back(0x50), out.push_back(uint32_t(code.size()+2));
      out.insert(out.end(), code.begin(), code.end());
      return scenery::cuts(out.data(), out.size()*4);
    };
    const uint32_t add = 5u << 24, discard = 3u << 24 | 13, table = 53, end = 1u << 24 | 62;
    std::printf("%d %d %d %d\n", shader({add, 1, 2, 3, 13, end}), shader({add, 1, 2, 3, 13, discard, 0, 0, end}), shader({table, 4, 13, discard, end}), scenery::cuts("DXBC", 4));
  }
}
