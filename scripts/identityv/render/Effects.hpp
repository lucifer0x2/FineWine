// The external packages of one encoding context, and the thread that loads them and reads the settings file
// again every second. Without a package there is no thread and nothing changes.
#pragma once
#include "EffectControl.hpp"
#include "Package.hpp"
#include "thread.hpp"
#include <mutex>

namespace dxmt {

class ExternalEffects {
  ExternalPackage occlusion{L"DXMT_IDV_OCCLUSION", "occlusion"}, picture{L"DXMT_IDV_PICTURE", "picture"};
  const std::wstring control = PackageIndex::path(L"DXMT_IDV_CONTROL");
  dxmt::thread watcher;
  HANDLE stop = nullptr;
  bool started = false;
  std::mutex guard;
  EffectSettings settings;

  void watch(WMT::Device device) {
    occlusion.load(device);
    picture.load(device);
    if (control.empty() || (!occlusion.ready() && !picture.ready())) return;
    do {
      std::vector<char> text;
      auto next = PackageIndex::file(control, 4096, text) ? EffectSettings::parse({text.data(), text.size()}) : EffectSettings{};
      bool changed;
      {
        std::lock_guard lock(guard);
        changed = !(settings == next);
        settings = next;
      }
      if (changed) Logger::info(str::format("IDV effects: ", next.describe()));
    } while (WaitForSingleObject(stop, 1000) == WAIT_TIMEOUT);
  }

  EffectSettings current(WMT::Device device) {
    if (!std::exchange(started, true) && (GetEnvironmentVariableW(L"DXMT_IDV_OCCLUSION", nullptr, 0) || GetEnvironmentVariableW(L"DXMT_IDV_PICTURE", nullptr, 0))) {
      stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
      if (stop) watcher = dxmt::thread([this, device] { watch(device); });
    }
    std::lock_guard lock(guard);
    return settings;
  }

public:
  ~ExternalEffects() {
    if (stop) SetEvent(stop);
    if (watcher.joinable()) watcher.join();
    if (stop) CloseHandle(stop);
  }

  // The factor in place of NNAO. Returns false if NNAO has to do it.
  template<class Data, class Fences>
  bool shade(WMT::Device device, WMT::CommandBuffer buffer, Data &data, Fences &fences) {
    if (current(device).nnao || !occlusion.ready()) return false;
    auto wait = [&](auto &&encoder) { data.fence_wait.forEach([&](auto id) { encoder(fences[id]); }); };
    auto update = [&](auto &&encoder) { data.fence_update.forEach([&](auto id) { encoder(fences[id]); }); };
    return occlusion.run(device, buffer, data.depth.texture(), data.color.texture(), data.settings[2], data.settings[3],
                         {data.settings[0]*.01f, -1, -1, bool(data.settings[1])}, wait, update);
  }

  // Changes the picture after the shadows and before the interface. `shaded` says that shadows were drawn in
  // this pass, whose fences this one then has to wait for. Returns false if nothing was encoded.
  template<class Data, class Fences>
  bool change(WMT::Device device, WMT::CommandBuffer buffer, Data &data, Fences &fences, bool shaded) {
    auto now = current(device);
    if (!now.picture || !picture.ready()) return false;
    auto update = [&](auto &&encoder) { data.fence_update.forEach([&](auto id) { encoder(fences[id]); }); };
    auto wait = [&](auto &&encoder) {
      data.fence_wait.forEach([&](auto id) { encoder(fences[id]); });
      if (shaded) update(encoder);
    };
    auto share = [](int percent) { return percent < 0 ? -1.f : percent*.01f; };
    return picture.run(device, buffer, data.depth.texture(), data.color.texture(), data.settings[2], data.settings[3],
                       {data.settings[0]*.01f, share(now.light), share(now.color), now.split || data.settings[1]}, wait, update);
  }
};

} // namespace dxmt
