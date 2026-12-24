// The parts of the scene layer that need neither Windows nor Metal, driven by check-identityv-characters.py. Prints what they say.
#include "CharacterCast.hpp"
#include "CharacterGroup.hpp"
#include "CharacterReader.hpp"
#include "CharacterRefusal.hpp"
#include "CharacterRoom.hpp"
#include "CharacterTurns.hpp"
#include "CharacterVerdict.hpp"
#include "SceneChoice.hpp"
#include "SceneEpoch.hpp"
#include "SceneLoad.hpp"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
using namespace dxmt;
using character::Cast;
using character::Mesh;
using character::Movement;
using character::Points;

// The names come from DXMT's parser in truth: "NAME" and "NAME-" for inputs that are read and not read, "=N" for an output with
// the system value N, both with "@R" for the register if it is not 0. "uav" and "srv" for what is bound.
static int shader(int n, char **a) {
  std::ifstream in(a[0], std::ios::binary);
  std::vector<char> d((std::istreambuf_iterator<char>(in)), {});
  auto f = character::facts(d.data(), d.size());
  for (int i = 1; i < n; ++i) {
    std::string s = a[i];
    const auto at = s.find('@');
    const uint32_t place = at == s.npos ? 0 : std::stoul(s.substr(at+1));
    s = s.substr(0, at);
    if (s[0] == '=') f.output(std::stoul(s.substr(1)), place);
    else if (s == "uav") f.writes = true;
    else if (s == "srv") f.fetches = true;
    else if (s.back() == '-') f.input(s.substr(0, s.size()-1).c_str(), 0, place, false);
    else f.input(s.c_str(), 0, place, true);
  }
  printf("vertex=%d named=%d indexed=%d slots=%d position=%d candidate=%d size2=%d rigid=%d clips=%d refused=%d bones=%d picks=%d\n", f.vertex, f.named, f.indexed, f.boneSlots, f.position, f.candidate(), f.size[2], f.rigid(), f.clips, int(character::refuse(f)), f.bones(), f.picks);
  return 0;
}

// Draws of COUNTxINSTANCES, with an "o" behind for one that is no certain character, into a stage of a megabyte: for each where its
// room is, or 0. Then what the next stages are, frame by frame.
static int room(int n, char **a) {
  character::Room r(65536, character::smallestStage), quiet(65536, character::smallestStage);
  character::Demand demand;
  for (int i = 0; i < n; ++i) {
    unsigned long long count = 0, instances = 0;
    char other = 0;
    sscanf(a[i], "%llux%llu%c", &count, &instances, &other);
    const auto bytes = character::Room::positions(count, instances);
    const auto at = r.take(bytes, !other);
    if (!at && bytes) demand.missed(bytes, !other);
    printf("%llu ", (unsigned long long)at);
  }
  demand.frame(r);
  printf("| %llu", (unsigned long long)demand.size() >> 20);
  quiet.take(100000, true);
  for (int k = 0; k < 6; ++k) {
    for (int f = 0; f < 300; ++f) demand.frame(quiet);
    printf(" %llu", (unsigned long long)demand.size() >> 20);
  }
  puts("");
  return 0;
}

// Scenes as frame/depth/seconds/x/angle, in metres and degrees. Behind it "x" for a camera that is not certain, "f" for a command
// buffer that has failed since, "t" for a covered window before. Prints the generation of each, counted from the first, with "*" if it
// is another scene altogether.
static int epoch(int n, char **a) {
  SceneEpoch e;
  uint64_t first = 0, failed = 0;
  for (int i = 0; i < n; ++i) {
    unsigned frame, depth;
    float seconds = 0, x = 0, angle = 0;
    char more[8] = "";
    if (sscanf(a[i], "%u/%u/%f/%f/%f%7s", &frame, &depth, &seconds, &x, &angle, more) < 5) return 1;
    const std::string how = more;
    SceneView v;
    v.eye[0] = x*10, v.metre = 10, v.valid = how.find('x') == how.npos;
    v.forward[0] = std::sin(angle*3.14159f/180), v.forward[2] = std::cos(angle*3.14159f/180);
    if (how.find('t') != how.npos) e.tear();
    failed += how.find('f') != how.npos;
    const bool other = e.begin(frame, depth, seconds, failed);
    e.look(v);
    if (!first) first = e.number();
    printf("%d%s ", int(e.number()-first), other ? "*" : "");
  }
  puts("");
  return 0;
}

// Draws as SHAPE:FIGURE:HIDES. Prints for each whether it is an outline, and its name.
static int group(int n, char **a) {
  std::vector<character::Part> parts;
  for (int i = 0; i < n; ++i) {
    unsigned shape, figure, hides;
    if (sscanf(a[i], "%u:%u:%u", &shape, &figure, &hides) != 3) return 1;
    parts.push_back({shape, figure, uint8_t(hides)});
  }
  character::group(parts);
  for (auto &p : parts) printf("%s%u ", p.outline ? "o" : "", p.figure);
  puts("");
  return 0;
}

// Two frames of draws, each "key" or "key:x" with constants around x. Prints the partner of each draw of the second.
static int cast(int n, char **a) {
  Cast c;
  std::vector<int> out;
  for (int i = 0; i < n; ++i) {
    const std::string s = a[i];
    if (s == "/" || s == "gap") { c.finish(); c.next(s == "/"); continue; }
    const auto colon = s.find(':');
    c.add(std::stoull(s));
    if (colon == s.npos || !c.twin()) continue;
    std::vector<float> v(Cast::floats, 1);
    v[3] = std::stof(s.substr(colon+1));
    c.own(v.data(), 64*4), c.own(v.data()+64, 4096);
  }
  for (int p : c.finish()) printf("%d ", p);
  puts("");
  return 0;
}

static Points thing(double x, double y = 0, double z = 0) { return {{{float(x), float(y), float(z)}, {float(x+1), float(y), float(z)}, {float(x), float(y+1), float(z)}, {float(x), float(y), float(z+1)}}}; }
static const char *word(Movement::State s) { return s == Movement::Moves ? "moves" : s == Movement::Still ? "still" : s == Movement::Away ? "away" : "unknown"; }

// What a mesh is called after `frames` looks. Units are metres.
static int verdict(const std::string &kind, int frames) {
  Mesh mesh;
  std::mt19937 dice(3);
  int first = -1;
  for (int f = 0; f < frames; ++f) {
    std::array<std::vector<Points>, 3> draws;
    const double t = f/60., eye = 2+4*t;
    auto &body = draws[2], &hull = draws[1];
    if (kind == "runs") body = {thing(4*t)};
    if (kind == "breathes") body = {thing(5, .012*std::sin(2.1*t))};
    if (kind == "stands") body = {thing(5), thing(9)};
    if (kind == "noise") body = {thing(5 + 1e-4*(dice() % 100)/100.)};
    if (kind == "culled") for (int i = 0; i < 20; ++i) if (dice() % 3) body.push_back(thing(i*.3)); // Close together, seen in turn.
    if (kind == "fence") for (int i = 0; i < 200; ++i) if (dice() % 3) body.push_back(thing(i*.3)); // More of them than there are spots to remember.
    if (kind == "far-fence") for (int i = 0; i < 200; ++i) if (!(dice() % 5)) body.push_back(thing(i*.3)); // The same, but fewer in view.
    if (kind == "hedge") for (int i = 0; i < 60; ++i) if (!(dice() % 4)) body.push_back(thing(i*.3)); // Few enough, and seen in turn.
    if (kind == "forest") for (int i = 0; i < 200; ++i) body.push_back(thing(i*.3));
    if (kind == "team") for (int i = 0; i < 5; ++i) body.push_back(thing(3*i + 4*t));
    if (kind == "outlined") body = {thing(5)}, hull = {thing(5+.0022*eye)};
    if (kind == "tour") body = {f % 2 ? thing(100+10*f) : thing(.15*f)}; // Two rows of equal things, seen in turn, each once.
    if (kind == "hull-first") body = {thing(5)}, hull = {thing(5+.05*f)};
    if (kind == "outlined-runs") body = {thing(4*t)}, hull = {thing(4*t+.0022*eye)};
    if (kind == "starts") body = {thing(5 + (f > frames/2 ? 3*(t-frames/120.) : 0))};
    mesh.look(draws, 1);
    if (mesh.state() == Movement::Moves && first < 0) first = f;
  }
  printf("%s %d\n", word(mesh.state()), first);
  return 0;
}

// Somebody who waits for `rest` frames and then walks at `speed` metres a second. The game's thread looks at him when it is his turn,
// and hears what comes of it two frames later. `others` have shapes that nobody knows and take turns with him. Prints after how many
// frames of walking he is known, or -1.
static int walk(int rest, double speed, int others) {
  Mesh mesh;
  character::Turns fresh{64}, away{64}, still{16, 32};
  std::array<Movement::State, 3> heard{};
  for (int f = 0; f < rest+1200; ++f) {
    const auto state = heard[f%3];
    if (state == Movement::Moves) return printf("%d\n", f-rest), 0;
    if ((state == Movement::Still ? still : state == Movement::Away ? away : fresh).mine(12345)) mesh.look({{{}, {}, {thing(std::max(0, f-rest)/60.*speed)}}}, 1);
    for (int i = 0; i < others; ++i) fresh.mine(i*7919);
    heard[(f+2)%3] = mesh.state();
    fresh.next(), away.next(), still.next();
  }
  return puts("-1"), 0;
}

// Steps: file=TEXT (\n as ;), menu=NUMBER, able=NUMBER. Prints after each what is on, the strength of shadows, and what the menu is told.
static int choice(int n, char **a) {
  SceneChoice c;
  unsigned able = 31;
  for (int i = 0; i < n; ++i) {
    std::string s = a[i], v = s.substr(s.find('=')+1);
    std::replace(v.begin(), v.end(), ';', '\n');
    if (s[0] == 'f') c.read(SceneSettings::parse(v), std::hash<std::string>{}(v) | 1);
    if (s[0] == 'm') c.hear(std::stoull(v, nullptr, 0));
    if (s[0] == 'a') able = std::stoul(v);
    const auto now = c.now(able);
    for (auto &f : SceneSettings::table) printf("%d", now.*f.on);
    printf(":%d:%llx ", now.shadow, (unsigned long long)c.state(able));
  }
  puts("");
  return 0;
}

// Groups of frames, COUNTxBUSY/INTERVAL. Prints the step after each group, then the median times.
static int load(int n, char **a) {
  SceneLoad l;
  for (int i = 0; i < n; ++i) {
    int count = 0;
    double busy = 0, interval = 0;
    if (sscanf(a[i], "%dx%lf/%lf", &count, &busy, &interval) != 3) return 1;
    while (count--) l.frame(busy, interval);
    printf("%u ", l.ease());
  }
  printf("| %.1f %.1f\n", l.busy(), l.interval());
  return 0;
}

int main(int count, char **a) {
  const std::string what = a[1];
  if (what == "shader") return shader(count-2, a+2);
  if (what == "room") return room(count-2, a+2);
  if (what == "epoch") return epoch(count-2, a+2);
  if (what == "group") return group(count-2, a+2);
  if (what == "walk") return walk(std::stoi(a[2]), std::stod(a[3]), count > 4 ? std::stoi(a[4]) : 0);
  if (what == "cast") return cast(count-2, a+2);
  if (what == "verdict") return verdict(a[2], atoi(a[3]));
  if (what == "choice") return choice(count-2, a+2);
  if (what == "load") return load(count-2, a+2);
  if (what == "settings") return puts(SceneSettings::parse(a[2]).describe().c_str()), 0;
  return 1;
}
