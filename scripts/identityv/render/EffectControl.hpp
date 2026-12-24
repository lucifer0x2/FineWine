// Settings for the external packages while the game runs, from a small text file. A missing file, line or
// value means the default. Lines look like `light = 80`, everything after # is a comment.
//   picture = on | off          light, color = 0 to 100      split = on | off
//   occlusion = package | nnao
//   material = on | off         relief, tone = 0 to 100
#pragma once
#include <string>
#include <string_view>

namespace dxmt {

struct EffectSettings {
  bool picture = true, split = false, nnao = false, material = true;
  int light = -1, color = -1, relief = -1, tone = -1; // Percent. Below 0 the package decides.
  bool operator==(const EffectSettings &) const = default;

  static EffectSettings parse(std::string_view text) {
    EffectSettings out;
    auto trim = [](std::string_view v) {
      auto space = " \t\r";
      auto first = v.find_first_not_of(space);
      return first == v.npos ? std::string_view{} : v.substr(first, v.find_last_not_of(space)-first+1);
    };
    while (!text.empty()) {
      auto end = text.find('\n');
      auto line = text.substr(0, end);
      text = end == text.npos ? std::string_view{} : text.substr(end+1);
      line = line.substr(0, line.find('#'));
      auto equals = line.find('=');
      if (equals == line.npos) continue;
      auto name = trim(line.substr(0, equals)), value = trim(line.substr(equals+1));
      auto either = [&](const char *key, bool &field, std::string_view yes, std::string_view no) {
        if (name == key && (value == yes || value == no)) field = value == yes;
      };
      auto percent = [&](const char *key, int &field) {
        if (name != key || value.empty() || value.size() > 3 || value.find_first_not_of("0123456789") != value.npos) return;
        int v = 0;
        for (char c : value) v = v*10 + c-'0';
        if (v <= 100) field = v;
      };
      either("picture", out.picture, "on", "off");
      either("split", out.split, "on", "off");
      either("occlusion", out.nnao, "nnao", "package");
      either("material", out.material, "on", "off");
      percent("relief", out.relief);
      percent("tone", out.tone);
      percent("light", out.light);
      percent("color", out.color);
    }
    return out;
  }
  std::string describe() const {
    auto share = [](int v) { return v < 0 ? std::string("default") : std::to_string(v)+"%"; };
    return std::string("picture=") + (picture ? "on" : "off") + " light=" + share(light) + " color=" + share(color) +
        " split=" + (split ? "on" : "off") + " occlusion=" + (nnao ? "nnao" : "package") +
        " material=" + (material ? "on" : "off") + " relief=" + share(relief) + " tone=" + share(tone);
  }
};

} // namespace dxmt
