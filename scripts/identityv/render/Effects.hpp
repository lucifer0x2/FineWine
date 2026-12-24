// The external packages of one encoding context, and the thread that loads them and reads the settings file
// again every second. Without a package there is no thread and nothing changes. The order within a frame is
// material, occlusion or NNAO, picture. Live.hpp calls them, and each works without the others.
#pragma once
#include "EffectControl.hpp"
#include "Package.hpp"
#include "thread.hpp"
#include <mutex>

namespace dxmt {

class ExternalEffects {
  static constexpr const wchar_t *names[] = {L"DXMT_IDV_OCCLUSION", L"DXMT_IDV_PICTURE", L"DXMT_IDV_MATERIAL"}; // By kind.
  ExternalPackage occlusion{names[0], "occlusion", 0}, picture{names[1], "picture", 1}, surface{names[2], "material", 2};
  const std::wstring control = PackageIndex::path(L"DXMT_IDV_CONTROL");
  dxmt::thread watcher;
  HANDLE stop = nullptr;
  bool started = false;
  std::mutex guard;
  EffectSettings settings;

  void watch(WMT::Device device) {
    occlusion.load(device);
    surface.load(device);
    if (!surface.ready()) SceneView::unwanted = true;
    picture.load(device);
    if (control.empty() || (!occlusion.ready() && !picture.ready() && !surface.ready())) return;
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
    if (!std::exchange(started, true) && std::any_of(std::begin(names), std::end(names), [](auto n) { return GetEnvironmentVariableW(n, nullptr, 0) != 0; })) {
      stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
      if (stop) watcher = dxmt::thread([this, device] { watch(device); });
    }
    std::lock_guard lock(guard);
    return settings;
  }

  template<class Data, class Fences>
  static bool run(ExternalPackage &package, WMT::Device device, WMT::CommandBuffer buffer, Data &data, Fences &fences, const ExternalPackage::Settings &how) {
    return package.run(device, buffer, data.depth.texture(), data.color.texture(), data.settings[2], data.settings[3], how,
        [&](auto &&encoder) { data.wait(fences, encoder); }, [&](auto &&encoder) { data.update(fences, encoder); });
  }

  static float share(int percent) { return percent < 0 ? -1.f : percent*.01f; }

public:
  ~ExternalEffects() {
    if (stop) SetEvent(stop);
    if (watcher.joinable()) watcher.join();
    if (stop) CloseHandle(stop);
  }

  // Changes the surfaces of the scene, which needs the camera of this very frame. Without one the package is left out
  // and comes in again softly. Its pattern lies in the world and has no history, so a cut needs no care.
  template<class Data, class Fences>
  void material(WMT::Device device, WMT::CommandBuffer buffer, Data &data, Fences &fences) {
    auto now = current(device);
    if (!surface.ready()) return;
    if (!now.material || !data.camera.valid) return surface.rest();
    run(surface, device, buffer, data, fences, {data.settings[0]*.01f, share(now.relief), share(now.tone), now.split || data.settings[1], data.camera});
  }

  // The factor in place of NNAO. Returns false if NNAO has to do it.
  template<class Data, class Fences>
  bool shade(WMT::Device device, WMT::CommandBuffer buffer, Data &data, Fences &fences) {
    if (current(device).nnao || !occlusion.ready()) return false;
    return run(occlusion, device, buffer, data, fences, {data.settings[0]*.01f, -1, -1, bool(data.settings[1])});
  }

  // Changes the picture after the shadows and before the interface. Returns false if nothing was encoded.
  template<class Data, class Fences>
  bool change(WMT::Device device, WMT::CommandBuffer buffer, Data &data, Fences &fences) {
    auto now = current(device);
    if (!now.picture || !picture.ready()) return false;
    return run(picture, device, buffer, data, fences, {data.settings[0]*.01f, share(now.light), share(now.color), now.split || data.settings[1]});
  }
};

} // namespace dxmt
