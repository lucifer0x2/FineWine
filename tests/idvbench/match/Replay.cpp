// Feeds a recorded benchmark frame through DXMT's own depth matcher.
#include "Mocks.hpp"
#include "DepthTrace.hpp"
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>

using Fields = std::map<std::string, std::string>;

static Fields split(const std::string &line, std::string &kind) {
  std::istringstream in(line);
  in >> kind;
  Fields f;
  for (std::string item; in >> item;) {
    auto at = item.find('=');
    if (at != std::string::npos) f[item.substr(0, at)] = item.substr(at+1);
  }
  return f;
}

struct Replay {
  std::map<int, Texture> textures;
  dxmt::DepthTrace trace;
  Device device;
  unsigned draws = 0, matches = 0, depthId = 0, afterMatch = 0;
  std::string pair;

  View depth(Fields &f) {
    return {&textures.at(stoi(f["z"])), stoull(f["view"]), unsigned(stoi(f["zformat"])), unsigned(stoi(f["readonly"]))};
  }

  void draw(Fields &f) {
    State state;
    Stage stage;
    Shader shader;
    View dsv, rtv;
    std::vector<View> views;
    if (f["z"] != "0") dsv = depth(f), state.OutputMerger.DSV.value = &dsv;
    if (f["rt"] != "0") rtv.texture_ = &textures.at(stoi(f["rt"])), rtv.id = 1, state.OutputMerger.RTVs[0].value = &rtv;
    state.OutputMerger.NumRTVs = stoi(f["targets"]);
    ID3D11DepthStencilState ds{{stoi(f["enable"]), stoi(f["mask"]), stoi(f["func"])}};
    state.OutputMerger.DepthStencilState = &ds;
    state.Rasterizer.NumViewports = stoi(f["ports"]);
    auto &v = state.Rasterizer.viewports[0];
    sscanf(f["vp"].c_str(), "%f,%f,%f,%f,%f,%f", &v.TopLeftX, &v.TopLeftY, &v.Width, &v.Height, &v.MinDepth, &v.MaxDepth);
    std::istringstream reads(f["reads"]);
    views.reserve(16);
    for (std::string item; std::getline(reads, item, ',');) {
      unsigned slot, id, format;
      if (sscanf(item.c_str(), "%u:%u:%u", &slot, &id, &format) != 3) continue;
      views.push_back({&textures.at(int(id)), 0, format});
      stage.SRVs.push_back({slot, {{&views.back()}}});
      shader.info.SRVSlotMaskLo |= 1ull << slot;
    }
    stage.Shader = &shader;
    for (int n = stoi(f["n"]); n > 0; --n) {
      ++draws;
      afterMatch += matches > 0;
      trace.draw(state, &ds, stage);
      trace.afterDraw(device, state, stage, f["scissor"] == "1", [&](Texture *color, uint64_t, Texture *z, auto, uint32_t) {
        ++matches;
        depthId = unsigned(z->idvSerial);
        pair = std::to_string(z->w) + "x" + std::to_string(z->h) + " depth to " + std::to_string(color->w) + "x" + std::to_string(color->h);
      });
    }
  }

  void frame(const std::vector<std::string> &lines) {
    for (auto &line : lines) {
      std::string kind;
      auto f = split(line, kind);
      if (kind == "texture") {
        int id = stoi(f["id"]);
        textures[id] = {uint64_t(id), unsigned(stoi(f["w"])), unsigned(stoi(f["h"])), unsigned(stoi(f["format"])),
                        unsigned(stoi(f["samples"])), unsigned(stoi(f["mips"])), unsigned(stoi(f["layers"])), f["srv"] == "1"};
      } else if (kind == "clear") {
        auto view = depth(f);
        trace.clear(&view, stof(f["value"]));
      } else if (kind == "op") {
        trace.transfer(f["name"].c_str(), &textures.at(stoi(f["rt"])), stoull(f["src"]));
      } else if (kind == "draw") {
        draw(f);
      } else if (kind == "present") {
        auto &back = textures.at(stoi(f["rt"]));
        trace.present(back.idvSerial, back.w, back.h, back.w*2, back.h*2, true);
      }
    }
  }
};

int main(int argc, char **argv) {
  std::ifstream in(argc > 1 ? argv[1] : "");
  std::vector<std::string> lines;
  for (std::string line; std::getline(in, line);) lines.push_back(line);
  if (lines.empty() || lines.back().rfind("present", 0)) return puts("Incomplete trace"), 1;
  // The first pass teaches the matcher which texture is the back buffer.
  Replay replay;
  replay.frame(lines);
  if (replay.matches) return puts("Matched before the back buffer was known"), 1;
  replay.draws = 0;
  replay.frame(lines);
  if (replay.matches != 1) return printf("Depth matcher: NO MATCH (%u draws)\n", replay.draws), 1;
  printf("Depth matcher: matched %s, %u draws, %u HUD draws after it\n", replay.pair.c_str(), replay.draws, replay.afterMatch);
  return 0;
}
