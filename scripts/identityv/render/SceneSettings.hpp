// The switches of the effects for the scene (SceneFacts.hpp), only in a build with --scene. They stand in the settings file that
// EffectControl.hpp reads for the packages, and count without a package too. A missing file means off:
//   shadows, late, late_mouse, reflections, lamps, shafts = on | off
//   shadow, wet, glow, haze = 0 to 100       how strong shadows, reflections, lamps and shafts are
//   sun = auto | AZIMUTH ELEVATION           in degrees, 0 to 360 and 1 to 90
#pragma once
#include <iterator>
#include <string>
#include <string_view>

namespace dxmt {

namespace control { // Reads as EffectSettings::parse does.
inline std::string_view trim(std::string_view v) {
  auto space = " \t\r";
  auto first = v.find_first_not_of(space);
  return first == v.npos ? std::string_view{} : v.substr(first, v.find_last_not_of(space)-first+1);
}
// Calls `take` with name and value of every line that has both.
template<class Take> void lines(std::string_view text, Take take) {
  while (!text.empty()) {
    auto end = text.find('\n');
    auto line = text.substr(0, end);
    text = end == text.npos ? std::string_view{} : text.substr(end+1);
    line = line.substr(0, line.find('#'));
    auto equals = line.find('=');
    if (equals != line.npos) take(trim(line.substr(0, equals)), trim(line.substr(equals+1)));
  }
}
inline void either(std::string_view value, bool &field, std::string_view yes, std::string_view no) {
  if (value == yes || value == no) field = value == yes;
}
inline bool number(std::string_view value, int &field, int most) {
  if (value.empty() || value.size() > 3 || value.find_first_not_of("0123456789") != value.npos) return false;
  int v = 0;
  for (char c : value) v = v*10 + c-'0';
  if (v > most) return false;
  field = v;
  return true;
}
} // namespace control

// The features for the scene of a game. SceneSettings::table lists them for the file, the menu and the log.
struct SceneSettings {
  bool shadows = false, late = false, reflections = false, lamps = false, shafts = false;
  bool mouse = false;                              // The late camera also uses the mouse.
  int shadow = 70, wet = 50, glow = 50, haze = 50; // Percent.
  int azimuth = -1, elevation = -1;                // Of the sun in degrees, below 0 if DXMT has to find it.
  bool operator==(const SceneSettings &) const = default;

  // In the order of the bits in SceneChoice.hpp and of the menu in Wine's cocoa_app.m. New ones go to the end.
  struct Feature { const char *name; bool SceneSettings::*on; const char *amount; int SceneSettings::*strength; };
  static const Feature table[5];

  bool characters() const; // Whether anybody needs the scene at all.
  bool motion() const { return late; }
  bool scenery() const { return reflections || lamps || shafts; } // Whether anybody needs the things that stand still.

  static SceneSettings parse(std::string_view text) {
    SceneSettings out;
    control::lines(text, [&](auto name, auto value) {
      for (auto &f : table) {
        if (name == f.name) control::either(value, out.*f.on, "on", "off");
        if (f.amount && name == f.amount) control::number(value, out.*f.strength, 100);
      }
      if (name == "late_mouse") control::either(value, out.mouse, "on", "off");
      if (name != "sun") return;
      int a = 0, e = 0;
      const auto gap = value.find_first_of(" \t");
      if (value == "auto") out.azimuth = out.elevation = -1;
      else if (gap != value.npos && control::number(value.substr(0, gap), a, 360) && control::number(control::trim(value.substr(gap)), e, 90) && e)
        out.azimuth = a, out.elevation = e;
    });
    return out;
  }
  std::string describe() const {
    std::string out;
    for (auto &f : table) out += std::string(f.name) + "=" + (this->*f.on ? "on" : "off") + (f.amount ? " " + std::to_string(this->*f.strength) + "%" : "") + " ";
    return out + "late_mouse=" + (mouse ? "on" : "off") + " sun=" + (elevation < 0 ? std::string("auto") : std::to_string(azimuth) + "/" + std::to_string(elevation));
  }
};
inline const SceneSettings::Feature SceneSettings::table[5] = {
    {"shadows", &SceneSettings::shadows, "shadow", &SceneSettings::shadow},
    {"late", &SceneSettings::late, nullptr, nullptr},
    {"reflections", &SceneSettings::reflections, "wet", &SceneSettings::wet},
    {"lamps", &SceneSettings::lamps, "glow", &SceneSettings::glow},
    {"shafts", &SceneSettings::shafts, "haze", &SceneSettings::haze},
};
inline bool SceneSettings::characters() const {
  for (auto &f : table) if (this->*f.on) return true;
  return false;
}

} // namespace dxmt
