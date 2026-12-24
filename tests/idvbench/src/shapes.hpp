#pragma once
#include "math.hpp"
#include <cstdint>
#include <vector>

enum Material { Dirt, Brick, Wood, Metal, Cloth, Roof, Bark, Skin, MaterialCount };

struct Vertex {
    V3 p, n;
    float u, v, bone;
};
static_assert(sizeof(Vertex) == 36);

struct Part {
    unsigned first, count;
    Material material;
    V3 tint;
    float glow;
};

struct Model {
    std::vector<Part> parts;
    V3 lo{1e9f,1e9f,1e9f}, hi{-1e9f,-1e9f,-1e9f}; // bounds, used for culling
    V3 solidLo, solidHi;                         // light occluder, empty when equal
    float centerDistance = 0;
};

// Original procedural props. Every shape appends to one shared vertex and index buffer.
class Shapes {
public:
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;

    void begin();
    void part(Material material, V3 tint = {1,1,1}, float glow = 0);
    void bone(int index) { activeBone = float(index); }
    void box(V3 center, V3 half, float yaw = 0, float roll = 0);
    void tube(V3 a, V3 b, float ra, float rb, int sides = 10);
    void ball(V3 center, V3 radius, int sides = 16, int rings = 10);
    void plane(V3 center, float half, int cells);
    Model end();

private:
    Model model;
    float activeBone = 0;
    void triangle(uint32_t a, uint32_t b, uint32_t c);
    uint32_t add(V3 p, V3 n, float u, float v);
};
