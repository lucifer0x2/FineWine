// Whose word counts, the settings file's or the menu's: the menu wins until the file changes. Also how both sides of the menu
// talk, see WMTSceneSwitch in winemetal.h and cocoa_app.m in Wine's Mac driver. No Windows, no Metal.
//
// Both send everything they know, so nothing is lost when only the last word arrives. 64 bits, i counts the features:
//   bit i           DXMT: the feature is there. The menu: 0
//   bit 6+i         it is wanted, whether it is there or not
//   bits 12+7*i ..  its strength in percent, 127 for none
//   bits 54 ..      the number of the menu's last choice, 1 to 1023, 0 before the first. DXMT gives back the last one it heard
// The menu starts from what DXMT has said last, or from its own last word as long as that has not come back.
#pragma once
#include "SceneSettings.hpp"
#include <algorithm>
#include <cstdint>
#include <iterator>

namespace dxmt {

class SceneChoice {
public:
  static constexpr unsigned features = std::size(SceneSettings::table);
  static_assert(features <= 6);

private:
  SceneSettings wanted; // What counts now, whoever said it.
  uint64_t text = 0, number = 0; // Of the file's content, and of the last choice that was heard.

public:
  // The file as it is now, with a sum of its content that is not 0. As long as it stays the same it says nothing new.
  void read(const SceneSettings &settings, uint64_t sum) {
    if (text != sum) wanted = settings;
    text = sum;
  }
  void hear(uint64_t menu) {
    if (menu >> 54 == number) return;
    number = menu >> 54;
    if (!number) return;
    for (unsigned i = 0; i < features; ++i) {
      auto &f = SceneSettings::table[i];
      wanted.*f.on = menu >> (6+i) & 1;
      if (const int strength = menu >> (12+7*i) & 127; f.strength && strength <= 100) wanted.*f.strength = strength;
    }
  }
  // Only what is there (`able`, a bit for each feature) is ever on.
  SceneSettings now(unsigned able) const {
    SceneSettings out = wanted;
    for (unsigned i = 0; i < features; ++i) out.*SceneSettings::table[i].on &= able >> i & 1;
    return out;
  }
  static unsigned bits(const SceneSettings &settings) {
    unsigned out = 0;
    for (unsigned i = 0; i < features; ++i) out |= unsigned(settings.*SceneSettings::table[i].on) << i;
    return out;
  }
  // For the menu.
  uint64_t state(unsigned able) const {
    uint64_t out = (able & 63) | number << 54;
    for (unsigned i = 0; i < features; ++i) {
      auto &f = SceneSettings::table[i];
      out |= uint64_t(wanted.*f.on) << (6+i) | uint64_t(f.strength ? wanted.*f.strength : 127) << (12+7*i);
    }
    return out;
  }
};

} // namespace dxmt
