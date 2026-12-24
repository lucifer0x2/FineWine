#pragma once
#include "shapes.hpp"
#include <cstdint>
#include <vector>

// Tileable hand-painted look, generated locally. No game or third-party texture.
struct Painted {
    static constexpr int size = 512;
    std::vector<uint8_t> albedo, normal, surface; // sRGB color, tangent normal, rough/metal/occlusion
};
Painted paint(Material material);
