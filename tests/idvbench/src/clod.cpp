#include "clod.hpp"
#include <cstdio>
#include <cstring>

void Clod::load(Gpu &gpu, const char *path, bool full) {
    FILE *in = fopen(path, "rb");
    if (!in) fail("Missing %s", path);
    auto read = [&](void *to, size_t bytes) { if (fread(to, 1, bytes, in) != bytes) fail("Truncated %s", path); };
    char magic[4];
    uint32_t levels;
    read(magic, 4);
    read(&levels, 4);
    if (memcmp(magic, "IDVB", 4) || levels != 2) fail("Unknown pack format");
    for (int level = 0; level <= int(full); ++level) {
        uint32_t n[3];
        read(n, sizeof n);
        if (!n[0] || n[0] > 1000000 || !n[1] || n[1] > 6000000 || n[1]%3 || !n[2] || n[2] > 64) fail("Bad pack counts");
        std::vector<uint8_t> v(size_t(n[0])*48);
        std::vector<uint32_t> i(n[1]);
        chunks.resize(n[2]);
        read(v.data(), v.size());
        read(i.data(), i.size()*4);
        read(chunks.data(), chunks.size()*sizeof(Chunk));
        if (level != int(full)) continue;
        for (auto index : i) if (index >= n[0]) fail("Bad pack index");
        for (auto &c : chunks) if (c.first > n[1] || c.count > n[1]-c.first) fail("Bad pack chunk");
        vertices = gpu.buffer(v.data(), UINT(v.size()), D3D11_BIND_VERTEX_BUFFER);
        indices = gpu.buffer(i.data(), UINT(i.size()*4), D3D11_BIND_INDEX_BUFFER);
        triangles = n[1]/3;
    }
    fclose(in);
}
