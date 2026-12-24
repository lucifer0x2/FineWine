// The rules of SunFinder.hpp, OwnShadows.hpp and CasterPick.hpp on made-up frames. sun KIND: prints what
// check-identityv-sun.py judges.
#include "CasterPick.hpp"
#include "OwnShadows.hpp"
#include "SunFinder.hpp"
#include <cstdio>
#include <string>
using namespace dxmt::sun;

static Vector turned(const Vector &v, float degrees) { // About the vertical axis.
  const float a = degrees/57.29578f, c = std::cos(a), s = std::sin(a);
  return {c*v[0] + s*v[2], v[1], c*v[2] - s*v[0]};
}

int main(int, char **args) {
  const std::string kind = args[1];
  const auto is = [&](const char *name) { return kind == name; };
  if (is("choose")) {
    const auto say = [](Light l) { std::printf("%.3f %.3f %.3f %.3f\n", l.towards[0], l.towards[1], l.towards[2], l.softness); };
    const float low[3] = {.98f, .199f, 0}, high[3] = {0, .8f, .6f};
    say(choose(-1, -1, nullptr)), say(choose(90, 45, nullptr)), say(choose(0, 5, nullptr)), say(choose(-1, -1, low)), say(choose(-1, -1, high)), say(choose(180, 90, high));
    return 0;
  }
  if (is("follow")) {
    Follower f;
    const Light from = choose(0, 60, nullptr), to = choose(-1, -1, nullptr);
    double now = 10;
    const auto run = [&](Light l, int frames, bool sure = true) { for (int i = 0; i < frames; ++i) f.step(l, now += .016, sure); };
    run(from, 1);
    const float begin = f.now.share, stands = degrees(f.now.towards, from.towards);
    run(from, 60);
    std::printf("%.2f %.2f %.2f ", begin, stands, f.now.share);
    run(to, 1);
    std::printf("%.2f ", degrees(f.now.towards, from.towards)); // Another one comes in softly.
    run(to, 90);
    std::printf("%.3f ", degrees(f.now.towards, to.towards));
    f.restart(); // Another scene: nothing until its sun is known, and then where it stands.
    run(from, 8, false);
    const float dark = f.now.share;
    run(from, 1);
    const float there = degrees(f.now.towards, from.towards);
    f.restart(); // One without a sun.
    run(to, 9, false);
    const float still = f.now.share;
    run(to, 60, false);
    std::printf("%.2f %.2f %.2f %.2f\n", dark, there, still, f.now.share);
    return 0;
  }
  if (is("map")) { // Another sun after ten full turns, the same one after a cut, another one after a cut.
    Finder f;
    const Vector one = unit({-.48f, .72f, .5f}), two = unit({.5f, .8f, .3f});
    float angle = 0;
    const auto run = [&](const Vector &v, int frames, float turn) { // How many frames it takes, or -1.
      for (int i = 0; i < frames; ++i) {
        const Vector look = turned({0, -.2f, 1}, angle += turn);
        for (int k = 0; k < 8; ++k) f.add(v.data());
        f.frame(look.data());
        if (f.known() && degrees(f.towards(), v) < .1f) return i;
      }
      return -1;
    };
    const auto stay = [&](const Vector &v, int frames) { for (int i = 0; i < frames; ++i) { const Vector look = turned({0, -.2f, 1}, angle += 5); for (int k = 0; k < 8; ++k) f.add(v.data()); f.frame(look.data()); } };
    const int first = run(one, 100, 1);
    stay(one, 720);
    for (int k = 0; k < 8; ++k) f.add(two.data());
    const Vector same = turned({0, -.2f, 1}, angle);
    f.frame(same.data());
    const bool kept = f.known();
    const int resting = run(two, 100, 0), other = run(two, 100, 1);
    f.restart();
    const int again = run(two, 100, 0);
    f.restart();
    const int back = run(one, 100, 0);
    f.forget();
    const int fresh = run(two, 100, 0);
    std::printf("%d %d %d %d %d %d %d\n", first, kept, resting, other, again, back, fresh);
    return 0;
  }
  if (is("up")) { // Right and up of a camera in worlds with another axis up.
    for (int axis : {1, 2, 0}) {
      Up up;
      int now = 1;
      for (int i = 0; i < 300; ++i) {
        const float a = i*.05f;
        float right[3]{}, above[3]{};
        right[(axis+1)%3] = std::cos(a), right[(axis+2)%3] = std::sin(a), above[axis] = .9f, above[(axis+1)%3] = -.3f*std::sin(a), above[(axis+2)%3] = .3f*std::cos(a);
        now = up.step(right, above);
      }
      const auto l = choose(90, 5, nullptr, now);
      const auto c = choose(-1, -1, nullptr, now);
      std::printf("%d %.3f %.3f\n", now, l.towards[now], c.towards[now]);
    }
    return 0;
  }
  // Draws into depths without a color, then what the scene reads. Prints which shapes have a shadow of the game.
  if (is("own") || is("many")) {
    struct Draw { uint64_t depth, shape; };
    unsigned most = 0;
    const auto frame = [&](OwnShadows &o, const std::vector<Draw> &draws, std::array<uint64_t, 4> reads) {
      unsigned looks = 0;
      for (auto &d : draws) if (o.look(d.depth)) if (++looks; d.shape) o.part(d.depth, d.shape);
      most = std::max(most, looks);
      o.read(reads);
      const auto out = o.finish();
      o.next();
      return out;
    };
    const auto say = [](const std::vector<uint64_t> &shapes) { for (auto i : shapes) std::printf("%llu ", static_cast<unsigned long long>(i)); std::puts(""); };
    if (is("own")) {
      const std::vector<Draw> near = {{7, 1}, {7, 2}, {7, 3}, {7, 0}}, one = {{7, 1}};
      OwnShadows a, b, c, d, e;
      say(frame(a, near, {3, 7}));                                   // These three, and nobody else.
      say(frame(b, near, {3, 4}));                                   // Nobody reads it: a pass for the depth alone.
      frame(c, near, {3, 4}), say(frame(c, {{8, 0}}, {7}));          // Read when it was not drawn.
      for (int i = 0; i < 9; ++i) frame(d, one, {7});                // One part in each of many frames.
      say(frame(d, one, {7}));
      frame(e, near, {7}), frame(e, {}, {});                         // Only in every second frame.
      say(frame(e, {}, {}));
      int after = 0;
      while (!frame(a, {}, {}).empty() && after < 99) ++after;
      frame(a, near, {7}), a.restart();                              // Another scene.
      std::printf("%d %zu\n", after, frame(a, {}, {}).size());
      return 0;
    }
    std::vector<Draw> all(20000, {7, 0}); // Twenty thousand draws, and those of the character are the last.
    all[19997].shape = 1, all[19998].shape = 2, all[19999].shape = 3;
    OwnShadows o;
    int first = -1, missing = 0;
    for (int i = 0; i < 300; ++i) {
      const bool all3 = frame(o, all, {7}).size() == 3;
      if (all3 && first < 0) first = i;
      missing += first >= 0 && !all3;
    }
    std::printf("%d %d %u\n", first, missing, most);
    return 0;
  }
  if (is("pick")) { // Prints the places that were taken, for each list of parts.
    struct Part { uint32_t indices; bool outline, visible, biased = false; };
    const auto say = [](const std::vector<Part> &parts, dxmt::CasterLimits limits) {
      for (auto i : dxmt::pickCasters(std::span<const Part>(parts), limits)) std::printf("%d ", i);
      std::puts("");
    };
    say({{30, false, false}, {30, true, true}, {30, false, true}, {2, false, true}, {30, true, false}}, {4, 100, 1000, 300}); // What was seen, then the rest.
    std::vector<Part> crowd(200, {300, false, false});
    crowd.push_back({300, false, true}), crowd.push_back({300, true, true});
    say(crowd, {3, 100000, 1000000, 300000});                                               // Somebody visible behind two hundred hidden ones.
    say({{3000, false, true}, {30, false, true}, {30, false, true}}, {8, 100, 10000, 300}); // One that is too large.
    say({{30, false, true}, {3000, true, true}, {30, true, true}}, {8, 100, 100, 300});     // An outline that is too large.
    say({{30, false, true}, {303, true, true}}, {8, 100, 1000, 300});                       // One that is too large for itself.
    say({{30, false, true, true}, {30, false, true}}, {8, 100, 1000, 300});                 // One with a depth bias.
    return 0;
  }
  if (is("instances")) { // Ten in one draw, 14,000 triangles each. The picture shows the last one only. Prints who is taken in each frame.
    struct Part { uint32_t indices, id; bool outline, visible, biased; };
    std::vector<uint32_t> seen;
    for (uint32_t frame = 0; frame < 3; ++frame) {
      std::vector<Part> parts;
      for (uint32_t i = 0; i < 10; ++i) {
        const uint32_t id = dxmt::casterId(1000*frame + i, 77, 10, i); // Its number is a new one in every frame.
        parts.push_back({42000, id, false, std::find(seen.begin(), seen.end(), id) != seen.end(), false});
      }
      for (auto i : dxmt::pickCasters(std::span<const Part>(parts), {127, 120000, 720000, 360000})) std::printf("%d ", i);
      std::puts("");
      seen = {parts[9].id};
    }
    std::printf("%d %d\n", dxmt::casterId(5, 77, 1, 0) == dxmt::casterId(5, 78, 1, 0), dxmt::casterId(5, 77, 2, 0) == dxmt::casterId(5, 78, 2, 0));
    return 0;
  }
  Finder finder;
  const Vector sun = unit({-.48f, .72f, .5f});
  int since = -1, lost = -1;
  float angle = 0;
  for (int frame = 0; frame < 1500; ++frame) {
    if (!is("resting") && frame < 1400) angle += 1;
    const Vector look = turned({0, -.2f, 1}, angle);
    for (int draw = 0; draw < 40 && finder.open(); ++draw) {
      Vector v = is("upside") ? Vector{-sun[0], -sun[1], -sun[2]} : is("view") ? turned(sun, -angle) : is("long") ? Vector{2*sun[0], 2*sun[1], 2*sun[2]} : sun;
      if (is("split") && draw % 2) v = {0, 1, 0};
      if (is("some") && draw % 8 == 0) v = {1, 0, 0};
      if (is("few") && draw > 2) break;
      if (is("numbers") && draw % 2) v = {.3f*draw, 7, float(frame)};
      if (is("stops") && frame > 300) break;
      if (is("other") && frame > 300) v = unit({.6f, .7f, 0});
      finder.add(v.data());
    }
    finder.frame(is("blind") ? nullptr : look.data());
    if (finder.known() && since < 0) since = frame;
    if (!finder.known() && since >= 0 && lost < 0) lost = frame;
  }
  const Vector v = finder.towards();
  std::printf("known=%d since=%d lost=%d %.3f %.3f %.3f\n", finder.known(), since, lost, v[0], v[1], v[2]);
}
