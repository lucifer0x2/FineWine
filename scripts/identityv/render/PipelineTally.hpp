// What pipelines cost while a game runs: one line in the log every ten seconds, one for every long wait of the encoding
// thread and one for every long frame. Takes times in milliseconds from outside, so it can be tested without a clock.
#pragma once
#include <algorithm>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace dxmt {

// One shader on its way from the database, or from the translation, to a Metal function.
struct ShaderCost {
  std::string name;
  double needed = 0, read = 0, translate = 0, library = 0, function = 0;
  bool stored = false, done = false;
};

struct PipelineCost {
  const char *kind = "";
  double needed = 0, state = 0;
  bool again = false; // Metal compiled it although the database knew every shader, so its own cache had lost them.
  std::vector<const void *> shaders;
};

class PipelineTally {
  std::unordered_map<const void *, ShaderCost> shaders;
  std::unordered_map<const void *, PipelineCost> pipelines;
  struct Queued { double since = 0, time = 0; };
  std::unordered_map<const void *, Queued> queue; // Shaders and pipelines, until a worker takes them.
  struct Window {
    unsigned built = 0, failed = 0, shaders = 0, stored = 0, waits = 0, slow = 0, frames = 0, late = 0, compiled = 0, again = 0, tasks = 0;
    double read = 0, translate = 0, library = 0, function = 0, state = 0, waited = 0, longest = 0, delay = 0, slowest = 0, lateTime = 0, lateWait = 0, againWait = 0, queued = 0, longestQueued = 0;
  } window, total;
  unsigned waiting = 0; // Every device has an encoding thread of its own, so several can wait at once.
  double begin = -1, waitBegin = 0, waitedAll = 0, lastFrame = -1, lastWaited = 0; // Time in which any of them waited, counted once.

  template<class... A> static std::string line(const char *format, A... a) {
    char out[640];
    std::snprintf(out, sizeof(out), format, a...);
    return out;
  }
  template<class F> void both(F f) { f(window); f(total); }
  static std::string text(const Window &w) {
    return line("%u built, %u failed, need to ready %.1f ms on average, %.1f at most; %u waits, %.1f ms, longest %.1f, %u over %.0f ms; "
                "%u shaders, %u from the database, read %.1f, translate %.1f, library %.1f, function %.1f ms; states %.1f ms, %u compiled by Metal, %u of them with known shaders, waits for those %.1f ms; %u of %u frames over 50 ms, %.0f ms, waits in them %.0f; "
                "%u tasks, in the queue %.1f ms, longest %.1f",
        w.built, w.failed, w.built ? w.delay/w.built : 0., w.slowest, w.waits, w.waited, w.longest, w.slow, longWait, w.shaders, w.stored,
        w.read, w.translate, w.library, w.function, w.state, w.compiled, w.again, w.againWait, w.late, w.frames, w.lateTime, w.lateWait,
        w.tasks, w.queued, w.longestQueued);
  }

public:
  static constexpr double period = 10000, longWait = 4, longFrame = 50, compiles = 5; // Metal answers from its cache in about 2 ms at most.

  // Both are called once for each object. Another one can have had its address before, so nothing of that may stay.
  void needShader(const void *id, double now) { shaders[id] = {.needed = now}; queue.erase(id); }
  void needPipeline(const void *id, const char *kind, double now) { pipelines[id] = {kind, now}; queue.erase(id); }
  // A task goes into the queue once, and again when what it needs is ready.
  void queued(const void *id, double now) { queue[id].since = now; }
  void started(const void *id, double now) {
    auto &q = queue[id];
    const double time = now-q.since;
    q.time += time;
    both([&](Window &w) {
      ++w.tasks;
      w.queued += time;
      w.longestQueued = std::max(w.longestQueued, time);
    });
  }
  void gotShader(const void *id, ShaderCost cost) {
    cost.needed = shaders[id].needed;
    cost.done = true;
    both([&](Window &w) {
      ++w.shaders;
      w.stored += cost.stored;
      w.read += cost.read;
      w.translate += cost.translate;
      w.library += cost.library;
      w.function += cost.function;
    });
    shaders[id] = std::move(cost);
  }
  void gotPipeline(const void *id, std::vector<const void *> uses, double state, bool fine, double now) {
    auto &p = pipelines[id];
    p.state = state;
    p.shaders = std::move(uses);
    const bool compiled = state > compiles;
    p.again = compiled && std::all_of(p.shaders.begin(), p.shaders.end(), [&](auto s) { return shaders[s].stored; });
    both([&](Window &w) {
      ++w.built;
      w.failed += !fine;
      w.state += state;
      w.compiled += compiled;
      w.again += p.again;
      w.delay += now-p.needed;
      w.slowest = std::max(w.slowest, now-p.needed);
    });
  }
  void beginWait(double now) { if (!waiting++) waitBegin = now; }
  // `begun` is what this caller gave to beginWait(). Returns a line for a long wait.
  std::string endWait(const void *id, double begun, double now) {
    const double time = now-begun;
    if (!--waiting) waitedAll += now-waitBegin;
    const auto &p = pipelines[id];
    both([&](Window &w) {
      if (p.again) w.againWait += time;
      ++w.waits;
      w.waited += time;
      w.longest = std::max(w.longest, time);
      w.slow += time > longWait;
    });
    if (time <= longWait) return {};
    std::string names;
    ShaderCost sum;
    double inQueue = 0;
    unsigned fresh = 0, stored = 0;
    for (auto shader : p.shaders) {
      const auto &s = shaders[shader];
      names += (names.empty() ? "" : "+") + s.name;
      if (!s.done || s.needed < p.needed-1) continue; // An earlier pipeline had it built.
      ++fresh;
      stored += s.stored;
      sum.read += s.read;
      sum.translate += s.translate;
      sum.library += s.library;
      sum.function += s.function;
      inQueue += queue[shader].time;
    }
    return line("waited %.1f ms for %s %s, needed %.1f ms before: %u new shaders, %u from the database, read %.1f, translate %.1f, library %.1f, function %.1f, state %.1f, in the queue %.1f for shaders, %.1f for the pipeline",
        time, p.kind, names.c_str(), begun-p.needed, fresh, stored, sum.read, sum.translate, sum.library, sum.function, p.state, inQueue, queue[id].time);
  }

  // One presented frame. Returns a line for a long one in which the encoding thread waited.
  std::string frame(double now) {
    const double waited = waitedAll+(waiting ? now-waitBegin : 0), time = now-lastFrame, part = waited-lastWaited;
    const bool first = lastFrame < 0;
    lastFrame = now;
    lastWaited = waited;
    if (first) return {};
    const bool late = time > longFrame;
    both([&](Window &w) {
      ++w.frames;
      if (!late) return;
      ++w.late;
      w.lateTime += time;
      w.lateWait += part;
    });
    return late && part > 1 ? line("frame of %.0f ms, waits in it %.0f", time, part) : std::string();
  }

  // Every ten seconds, and only if something was built, waited for or taken from the queue.
  std::string summary(double now) {
    if (begin < 0) begin = now;
    if (now-begin < period) return {};
    const auto seconds = (now-begin)/1000;
    const bool any = window.built || window.shaders || window.waits || window.late || window.tasks;
    std::string out;
    if (any) out = line("in %.1f s ", seconds) + text(window);
    window = {};
    begin = now;
    return out;
  }
  std::string sum() const { return "since the start " + text(total); }
};

} // namespace dxmt
