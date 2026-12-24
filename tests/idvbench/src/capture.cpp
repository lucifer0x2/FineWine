#include "report.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

static std::vector<uint8_t> readback(Gpu &gpu, const Image &image) {
    D3D11_TEXTURE2D_DESC d;
    image.tex->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = d.MiscFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *staging;
    CHECK(gpu.dev->CreateTexture2D(&d, nullptr, &staging));
    gpu.copy(staging, image);
    D3D11_MAPPED_SUBRESOURCE map;
    CHECK(gpu.ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map));
    std::vector<uint8_t> data(size_t(image.w)*image.h*4);
    for (UINT y = 0; y < image.h; ++y)
        memcpy(&data[size_t(y)*image.w*4], (uint8_t *)map.pData + size_t(y)*map.RowPitch, image.w*4);
    gpu.ctx->Unmap(staging, 0);
    staging->Release();
    return data;
}

static void write(const char *path, const void *head, size_t bytes, const std::vector<uint8_t> &data) {
    FILE *out = fopen(path, "wb");
    if (!out || (bytes && fwrite(head, 1, bytes, out) != bytes) || fwrite(data.data(), 1, data.size(), out) != data.size())
        fail("Cannot write %s", path);
    fclose(out);
}

void saveBitmap(Gpu &gpu, const Image &image, const char *path) {
    auto data = readback(gpu, image);
    int low = 255, high = 0;
    for (size_t i = 0; i < data.size(); i += 4) {
        low = std::min<int>(low, data[i+1]);
        high = std::max<int>(high, data[i+1]);
        std::swap(data[i], data[i+2]);
        data[i+3] = 255;
    }
    if (high-low < 40) fail("Flat picture in %s (%d to %d)", path, low, high);
#pragma pack(push, 1)
    struct { BITMAPFILEHEADER file; BITMAPINFOHEADER info; } head{};
#pragma pack(pop)
    head.file.bfType = 0x4d42;
    head.file.bfOffBits = sizeof head;
    head.file.bfSize = DWORD(sizeof head + data.size());
    head.info = {sizeof(BITMAPINFOHEADER), LONG(image.w), -LONG(image.h), 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    write(path, &head, sizeof head, data);
}

void saveFloats(Gpu &gpu, const Image &image, const char *path) {
    write(path, nullptr, 0, readback(gpu, image));
}
