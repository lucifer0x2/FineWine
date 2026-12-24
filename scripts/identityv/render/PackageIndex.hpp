// The flat index that package.py writes for an optional external occlusion, picture or material package, and
// the only place that reads files. Every number is checked before anyone uses it. The sums find damaged
// files. They are no protection against intent, package.py checks the real digests.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>

namespace dxmt {

struct PackageIndex {
  struct Slot { uint32_t slot, id; };
  struct Header {
    char magic[4];
    uint32_t format;
    char version[16];
    uint32_t kind; // 0 makes a factor for every pixel, 1 changes the picture in its last step, 2 too, with the camera.
    uint32_t passes, buffers, numbers;
    uint32_t code, weights; // File sizes in bytes.
    uint64_t codeSum, weightsSum;
    uint32_t cellNumerator, cellDenominator, multiple, minimum;
    float fade[2], glow[2];
    float halvings, light, color; // History of a cell for each second, default strengths.
    uint32_t drawBuffers;
    Slot drawBuffer[4]; // What the last step reads.
    uint32_t drawTextures;
    Slot drawTexture[2];
    uint32_t unused;
  };
  struct Buffer { // Either bytes, or one entry of stride bytes for each cell of the shifted grid.
    uint32_t bytes, scale, border, stride;
    uint64_t length(uint32_t columns, uint32_t rows) const {
      return bytes ? bytes : (uint64_t(columns >> scale)+2*border)*((rows >> scale)+2*border)*stride;
    }
  };
  struct Pass {
    char function[32];
    uint32_t size, scale, block[2], layers, threads[3]; // Size 0 is one, 1 the grid, 2 the picture.
    uint32_t constants;
    int32_t constant[8];
    uint32_t buffers;
    Slot buffer[6]; // An id equal to the number of buffers means the weights, one more the numbers.
    uint32_t textures;
    Slot texture[2]; // 0 is the depth, 1 the factor map, 2 the picture.
  };
  static_assert(sizeof(Header) == 168 && sizeof(Buffer) == 16 && sizeof(Pass) == 172);
  struct Grid {
    uint32_t columns = 0, rows = 0;
    int32_t left = 0, top = 0;
    float cell = 0;
  };

  Header header{};
  std::vector<Buffer> buffers;
  std::vector<Pass> passes;
  std::vector<float> numbers;
  std::wstring folder;

  // Paths come as macOS paths, since the prefix may have no drive that shows them.
  static std::wstring path(const wchar_t *variable) {
    std::wstring value(4096, 0);
    auto n = GetEnvironmentVariableW(variable, value.data(), DWORD(value.size()));
    if (!n || n >= value.size()) return {};
    value.resize(n);
    if (value[0] == L'/') value = L"\\\\?\\unix" + value;
    for (auto &c : value) if (c == L'/') c = L'\\';
    return value;
  }
  bool locate(const wchar_t *variable) {
    folder = path(variable);
    return !folder.empty();
  }

  static uint64_t sum(const char *data, size_t size) { // FNV-1a
    uint64_t h = 0xcbf29ce484222325;
    for (size_t i = 0; i < size; ++i) h = (h ^ uint8_t(data[i]))*0x100000001b3;
    return h;
  }

  static bool file(const std::wstring &name, size_t limit, std::vector<char> &out) {
    auto handle = CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    DWORD got = 0;
    bool ok = GetFileSizeEx(handle, &size) && size.QuadPart > 0 && uint64_t(size.QuadPart) <= limit;
    if (ok) {
      out.resize(size_t(size.QuadPart));
      ok = ReadFile(handle, out.data(), DWORD(out.size()), &got, nullptr) && got == out.size();
    }
    CloseHandle(handle);
    return ok;
  }

  static bool within(uint32_t v, uint32_t low, uint32_t high) { return v >= low && v <= high; }

  bool valid(const Buffer &b) const {
    return b.bytes ? b.bytes <= 1u << 20 && !b.scale && !b.border && !b.stride :
        b.scale <= 5 && b.border <= 16 && within(b.stride, 1, 1024);
  }
  bool known(uint32_t texture) const { return texture == 0 || texture == (header.kind ? 2u : 1u); }
  bool valid(const Pass &p) const {
    size_t n = strnlen(p.function, sizeof(p.function));
    if (!n || n == sizeof(p.function)) return false;
    if (p.size > 2 || p.scale > 5 || !within(p.layers, 1, 256) || p.constants > 8 || p.buffers > 6 || p.textures > 2) return false;
    for (auto b : p.block) if (!within(b, 1, 64)) return false;
    for (auto t : p.threads) if (!within(t, 1, 1024)) return false;
    if (uint64_t(p.threads[0])*p.threads[1]*p.threads[2] > 1024) return false;
    for (uint32_t i = 0; i < p.buffers; ++i) // Slot 0 has the frame, slot 1 the constants.
      if (!within(p.buffer[i].slot, p.constants ? 2 : 1, 30) || p.buffer[i].id > header.buffers+1) return false;
    for (uint32_t i = 0; i < p.textures; ++i)
      if (p.texture[i].slot > 30 || !known(p.texture[i].id)) return false;
    return true;
  }

  // Fills the index and both files. Returns the reason for a refusal, or nothing.
  std::string read(uint32_t kind, std::vector<char> &code, std::vector<char> &weights) {
    std::vector<char> raw;
    if (!file(folder + L"\\index.bin", 1 << 16, raw)) return "no index";
    if (raw.size() < sizeof(Header)+8) return "the index is cut short";
    uint64_t total;
    std::memcpy(&total, raw.data()+raw.size()-8, 8);
    std::memcpy(&header, raw.data(), sizeof(Header));
    if (std::memcmp(header.magic, "IDVO", 4) || header.format != 2 || header.kind > 2) return "unknown format";
    if (header.kind != kind) return "it is a package of another kind";
    if (!within(header.passes, 1, 64) || !within(header.buffers, 1, 32) || header.numbers > 64 || raw.size() !=
        sizeof(Header) + header.buffers*sizeof(Buffer) + header.passes*sizeof(Pass) + header.numbers*sizeof(float) + 8) return "the index has a wrong size";
    if (total != sum(raw.data(), raw.size()-8)) return "the index is damaged";
    buffers.resize(header.buffers);
    passes.resize(header.passes);
    std::memcpy(buffers.data(), raw.data()+sizeof(Header), buffers.size()*sizeof(Buffer));
    std::memcpy(passes.data(), raw.data()+sizeof(Header)+buffers.size()*sizeof(Buffer), passes.size()*sizeof(Pass));
    numbers.resize(header.numbers);
    if (!numbers.empty()) std::memcpy(numbers.data(), raw.data()+raw.size()-8-numbers.size()*sizeof(float), numbers.size()*sizeof(float));
    auto &h = header;
    auto rising = [](const float *f, float top) { return std::isfinite(f[0]) && std::isfinite(f[1]) && f[0] >= 0 && f[0] < f[1] && f[1] <= top; };
    if (strnlen(h.version, sizeof(h.version)) == sizeof(h.version) || !within(h.cellNumerator, 1, 1 << 16) || !within(h.cellDenominator, 1, 1 << 16) ||
        !within(h.multiple, 1, 64) || !within(h.minimum, 32, 4096) || !rising(h.fade, 1e6f) || !rising(h.glow, 1.f)) return "a number is out of range";
    auto share = [](float v) { return v >= 0 && v <= 1; };
    if (h.drawBuffers > 4 || h.drawTextures > 2 || !share(h.light) || !share(h.color) || !(h.halvings >= 0 && h.halvings <= 1e4f)) return "the last step is out of range";
    for (uint32_t i = 0; i < h.drawBuffers; ++i) if (!within(h.drawBuffer[i].slot, 1, 30) || h.drawBuffer[i].id > h.buffers+1) return "the last step is out of range";
    for (uint32_t i = 0; i < h.drawTextures; ++i) if (h.drawTexture[i].slot > 30 || h.drawTexture[i].id > (h.kind ? 0u : 1u)) return "the last step is out of range";
    for (float v : numbers) if (!(std::fabs(v) <= 1e6f)) return "a number is out of range";
    for (auto &b : buffers) if (!valid(b)) return "a buffer is out of range";
    for (auto &p : passes) if (!valid(p)) return "a pass is out of range";
    if (!file(folder + L"\\passes.metallib", 1 << 24, code) || code.size() != h.code || sum(code.data(), code.size()) != h.codeSum) return "the library is missing or damaged";
    if (!file(folder + L"\\weights.bin", 1 << 26, weights) || weights.size() != h.weights || sum(weights.data(), weights.size()) != h.weightsSum) return "the weights are missing or damaged";
    return {};
  }

  // The grid for a picture of w x h pixels. No columns means that it does not fit. The smallest
  // grid still has one entry at the largest scale.
  Grid layout(uint32_t w, uint32_t h) const {
    if (!within(w, 1, 16384) || !within(h, 1, 16384)) return {};
    Grid g;
    g.cell = float(uint64_t(h)*header.cellNumerator)/float(header.cellDenominator);
    if (!(g.cell >= .5f && g.cell <= 64.f)) return {};
    g.columns = uint32_t(float(w)/g.cell)/header.multiple*header.multiple;
    g.rows = uint32_t(float(h)/g.cell)/header.multiple*header.multiple;
    if (!within(g.columns, header.minimum, 4096) || !within(g.rows, header.minimum, 4096)) return {};
    g.left = int32_t((float(w)-float(g.columns)*g.cell)/2);
    g.top = int32_t((float(h)-float(g.rows)*g.cell)/2);
    for (auto &b : buffers) if (b.length(g.columns, g.rows) > 1u << 28) return {};
    return g;
  }
};

} // namespace dxmt
