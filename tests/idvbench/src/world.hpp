#pragma once
#include "shapes.hpp"
#include <vector>

enum Kind { Ground, Wall, Ruin, Crate, Barrel, Chair, Lamp, Decoder, Tree, Grave, Shack, Gate, Survivor, Hunter, KindCount };

struct Instance {
    Kind kind;
    Mat world;
    V3 center, tint;
    float radius;
    V3 lo, hi; // world occluder
};

// Static layout of the yard, built once. The clod itself is separate and sits at the origin.
class World {
public:
    static constexpr float extent = 24;  // half size covered by the lightmap
    static constexpr float clodScale = 2.6f;
    static constexpr int lightSize = 256;

    Shapes shapes;
    Model models[KindCount];
    std::vector<Instance> instances;
    std::vector<V3> lamps;
    V3 decoder;                          // the one the scripted survivor works on
    float decoderYaw = 0;

    void build();
    std::vector<uint8_t> bake() const;   // RGBA8, sqrt(irradiance / 4)

private:
    void buildProps();
    void place(Kind kind, V3 position, float yaw, float size = 1, V3 tint = {1,1,1});
};
