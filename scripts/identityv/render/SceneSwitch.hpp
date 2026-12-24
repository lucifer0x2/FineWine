// The switches of the features that know the scene: the settings file DXMT_IDV_CONTROL, read every second by a thread that
// runs only if that variable names one, and the View menu of the game window. The game's thread asks once a frame. That and
// the look at new shaders (CharacterShader.hpp) also happen while everything is off, so that a switch works in a running game.
//
// What is wanted belongs to the process, what can be done to each device.
//
// LOCKED: these effects have frozen a whole Mac, see ../README.md, "Locked". locked() is asked by everything here that another
// file calls, and by the one place that works for the effects before a switch is thrown (scene-base.patch: the look at new
// shaders).
#pragma once
#include "PackageIndex.hpp"
#include "SceneAbility.hpp"
#include "SceneChoice.hpp"
#include "log/log.hpp"
#include "thread.hpp"
#include "util_env.hpp"
#include "winemetal.h"
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace dxmt {

class SceneSwitches {
  // The thread that reads the file. It ends with the last device.
  class Watcher {
    HANDLE stop = nullptr;
    dxmt::thread thread;

    void watch(const std::wstring &path) {
      do {
        std::vector<char> text;
        const bool found = PackageIndex::file(path, 4096, text);
        const auto next = found ? SceneSettings::parse({text.data(), text.size()}) : SceneSettings{};
        std::lock_guard lock(guard);
        choice.read(next, found ? PackageIndex::sum(text.data(), text.size()) | 1 : 2);
      } while (WaitForSingleObject(stop, 1000) == WAIT_TIMEOUT);
    }

  public:
    Watcher() {
      if (auto path = PackageIndex::path(L"DXMT_IDV_CONTROL"); !path.empty() && (stop = CreateEventW(nullptr, TRUE, FALSE, nullptr)))
        thread = dxmt::thread([this, path] { watch(path); });
    }
    ~Watcher() {
      if (stop) SetEvent(stop);
      if (thread.joinable()) thread.join();
      if (stop) CloseHandle(stop);
    }
  };
  // Which thread works for which device. A feature may offer itself before its thread has said so.
  struct Seat { DWORD thread; std::weak_ptr<SceneAbility> device; unsigned offered, withdrawn; };

  static inline std::mutex guard, birth;
  static inline SceneChoice choice;
  static inline std::vector<Seat> seats;
  static inline std::vector<std::weak_ptr<SceneAbility>> devices;
  static inline std::weak_ptr<Watcher> alive;
  std::shared_ptr<Watcher> watcher;

  static Seat &seat() { // With the lock held.
    const DWORD thread = GetCurrentThreadId();
    auto i = std::find_if(seats.begin(), seats.end(), [&](auto &s) { return s.thread == thread; });
    if (i != seats.end()) return *i;
    std::erase_if(seats, [](auto &s) { return s.device.expired() && !s.offered; });
    return seats.emplace_back(Seat{thread, {}, 0, 0});
  }
  static void change(unsigned on, unsigned off) {
    if (locked()) return;
    std::lock_guard lock(guard);
    auto &s = seat();
    if (auto device = s.device.lock()) device->able = (device->able | on) & ~off;
    else s.offered = (s.offered | on) & ~off, s.withdrawn = (s.withdrawn | off) & ~on;
  }

  // Says once in a process that somebody has asked for something that is locked. The file is read this once.
  static void refuse() {
    static std::atomic_flag said;
    if (said.test_and_set()) return;
    std::vector<char> text;
    const auto path = PackageIndex::path(L"DXMT_IDV_CONTROL");
    const bool file = !path.empty() && PackageIndex::file(path, 4096, text) && SceneSettings::parse({text.data(), text.size()}).characters();
    if (file || !env::getEnvVar("DXMT_IDV_SCENE_OFFER").empty())
      Logger::info("IDV Scene: locked, these effects can freeze the Mac (see scripts/identityv/README.md)");
  }

public:
  // For whoever looks for the fault, on a Mac that may freeze.
  static bool locked() {
    static const bool out = env::getEnvVar("DXMT_IDV_SCENE_UNSAFE") != "freezes-the-mac";
    return out;
  }

  enum Feature : unsigned { Shadows = 1, Late = 2, Reflections = 4, Lamps = 8, Shafts = 16 }; // Bits in the order of SceneSettings::table.
  static constexpr unsigned all = (1u << SceneChoice::features)-1;
  // A feature says that it is there and works on this machine, for the device whose thread calls: the one that encodes, or the
  // game's while it presents. Until then the feature stays off, and the menu does not show it.
  static void offer(Feature f) { change(f, 0); }
  static void withdraw(Feature f) { change(0, f); }
  // The calling thread works for this device from here on.
  static void attach(const std::shared_ptr<SceneAbility> &device) {
    if (locked()) return;
    std::lock_guard lock(guard);
    auto &s = seat();
    if (s.device.lock() != device) s.device = device;
    if (s.offered || s.withdrawn) device->able = (device->able | s.offered) & ~s.withdrawn, s.offered = s.withdrawn = 0;
  }

  SceneSettings now; // Of this frame. Only the game's thread touches it.
  std::shared_ptr<SceneAbility> device;

  // At the end of a frame, for the next one.
  void next() {
    if (!device) return;
    if (locked()) return refuse(); // `now` stays as it is made: everything off.
    if (!watcher) begin();
    SceneSettings next;
    {
      // One lock for all of it: another device that has asked the menu later must not be answered before this one.
      std::lock_guard lock(guard);
      unsigned any = 0;
      for (auto &d : devices) if (auto other = d.lock()) any |= other->now();
      if (!any && now == SceneSettings{}) return;
      choice.hear(WMTSceneSwitch(choice.state(any)));
      next = choice.now(device->now());
    }
    device->on.store(SceneChoice::bits(next), std::memory_order_relaxed);
    if (next == now) return;
    now = next;
    Logger::info("IDV Scene: " + now.describe());
  }

private:
  void begin() {
    if (const auto test = env::getEnvVar("DXMT_IDV_SCENE_OFFER"); !test.empty()) device->able |= std::strtoul(test.c_str(), nullptr, 10) & all; // For tests without the features.
    {
      std::lock_guard lock(guard);
      std::erase_if(devices, [](auto &d) { return d.expired(); });
      devices.push_back(device);
    }
    std::lock_guard lock(birth);
    if (!(watcher = alive.lock())) alive = watcher = std::make_shared<Watcher>();
  }
};

} // namespace dxmt
