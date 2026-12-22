#pragma once
#include "gpu.hpp"
#include <vector>

// The terrain demo's clod, loaded from clod.pack (tests/terrain/GamePack.swift).
struct Clod {
    ID3D11Buffer *vertices = nullptr, *indices = nullptr;
    struct Chunk { uint32_t first, count; };
    std::vector<Chunk> chunks;
    uint32_t triangles = 0;
    void load(Gpu &gpu, const char *path, bool full);
};
