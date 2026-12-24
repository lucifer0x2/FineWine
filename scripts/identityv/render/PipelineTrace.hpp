// DXMT_IDV_PIPELINES=trace: how long pipelines take from the first need to ready, and how long the encoding thread waits for
// them. Numbers and names of translated shaders only. Without the variable every call returns at once.
#pragma once
#include "PipelineTally.hpp"
#include "log/log.hpp"
#include "thread.hpp"
#include "util_env.hpp"
#include <chrono>
#include <initializer_list>
#include <mutex>

namespace dxmt {

class PipelineTrace {
  dxmt::mutex mutex;
  PipelineTally tally;

  static void say(const std::string &line) {
    if (!line.empty()) Logger::info("IDV pipelines: " + line);
  }

public:
  static bool on() {
    static const bool value = env::getEnvVar("DXMT_IDV_PIPELINES") == "trace";
    return value;
  }
  static PipelineTrace &get() {
    static PipelineTrace trace;
    return trace;
  }
  static double now() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
  }

  static void needShader(const void *id) {
    if (!on()) return;
    std::lock_guard<dxmt::mutex> lock(get().mutex);
    get().tally.needShader(id, now());
  }
  static void needPipeline(const void *id, const char *kind) {
    if (!on()) return;
    std::lock_guard<dxmt::mutex> lock(get().mutex);
    get().tally.needPipeline(id, kind, now());
  }
  // The workers' queue: a task goes in, a worker takes it.
  static void queued(const void *task) {
    if (!on()) return;
    std::lock_guard<dxmt::mutex> lock(get().mutex);
    get().tally.queued(task, now());
  }
  static void started(const void *task) {
    if (!on()) return;
    std::lock_guard<dxmt::mutex> lock(get().mutex);
    get().tally.started(task, now());
  }
  // Times the steps of one shader. The end of its scope files it.
  class Shader {
    const void *id;
    ShaderCost cost;
    double last = 0;

  public:
    Shader(const void *id, const std::string &name) : id(on() ? id : nullptr) {
      if (!this->id) return;
      cost.name = name.substr(0, name.find('_')+9);
      last = now();
    }
    void step(double ShaderCost::*part) {
      if (!id) return;
      const auto t = now();
      cost.*part += t-last;
      last = t;
    }
    void stored() { cost.stored = true; }
    ~Shader() {
      if (!id) return;
      std::lock_guard<dxmt::mutex> lock(get().mutex);
      get().tally.gotShader(id, std::move(cost));
    }
  };

  // Runs `build`, which makes the pipeline state and returns whether it worked.
  template<class F> static void state(const void *id, std::initializer_list<const void *> shaders, F build) {
    if (!on()) {
      build();
      return;
    }
    const auto begin = now();
    const bool fine = build();
    const auto end = now();
    std::vector<const void *> uses;
    for (auto s : shaders) if (s) uses.push_back(s);
    std::lock_guard<dxmt::mutex> lock(get().mutex);
    get().tally.gotPipeline(id, std::move(uses), end-begin, fine, end);
  }

  // The encoding thread, before a pipeline that may not be ready.
  template<class F> static void wait(const void *id, bool ready, F block) {
    if (ready || !on()) {
      block();
      return;
    }
    double begun;
    {
      std::lock_guard<dxmt::mutex> lock(get().mutex);
      get().tally.beginWait(begun = now());
    }
    block();
    std::lock_guard<dxmt::mutex> lock(get().mutex);
    say(get().tally.endWait(id, begun, now()));
  }

  static void frame() {
    if (!on()) return;
    std::lock_guard<dxmt::mutex> lock(get().mutex);
    const auto t = now();
    say(get().tally.frame(t));
    if (const auto line = get().tally.summary(t); !line.empty()) {
      say(line);
      say(get().tally.sum());
    }
  }
};

} // namespace dxmt
