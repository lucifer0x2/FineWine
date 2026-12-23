#pragma once
#include "Native.hpp"

namespace dxmt {

// Aligned little-endian words. The host owns request, DXMT reports the
// state it sent to Metal and refreshes the timestamp while encoding.
class ComparisonControl {
  struct Shared {
    uint32_t request;
    uint32_t seconds;
    uint64_t report;
  };
  static_assert(sizeof(Shared) == 16);
  Shared *view = nullptr;
  NativeControl legacy;
  uint64_t last = ~uint64_t(0);
  unsigned frames = 0;
  const bool v3 = env::getEnvVar("IDV_NATIVE_RENDER") == "v3";
  const bool external = GetEnvironmentVariableW(L"DXMT_IDV_PICTURE", nullptr, 0) || GetEnvironmentVariableW(L"DXMT_IDV_MATERIAL", nullptr, 0);

#if __has_include("Live.hpp")
  const bool v4 = env::getEnvVar("IDV_NATIVE_RENDER") == "v4";
#else
  static constexpr bool v4 = false;
#endif

public:
  ComparisonControl() {
    if (!v4 && !v3 && env::getEnvVar("IDV_NATIVE_RENDER") != "v2") return;
    HANDLE file = CreateFileW(v4 ? L"C:\\idv-render-v4.bin" : v3 ? L"C:\\idv-render-v3.bin" : L"C:\\idv-render-v2.bin", GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
      LARGE_INTEGER bytes;
      if (GetFileSizeEx(file, &bytes) && bytes.QuadPart == sizeof(Shared)) {
        HANDLE map = CreateFileMappingW(file, nullptr, PAGE_READWRITE, 0, 0, nullptr);
        if (map) {
          view = static_cast<Shared *>(MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, sizeof(Shared)));
          CloseHandle(map);
        }
      }
      CloseHandle(file);
    }
    if (!view) Logger::warn("IDV Comparison: OFF (control unavailable)");
  }

  ~ComparisonControl() {
    if (view) UnmapViewOfFile(view);
  }

  static bool validGraphics(uint32_t flags) {
    // Bit 7 selects the original SSAO shader when shadows are enabled.
    return (flags & 0x3f) <= 11 && (!(flags & 128) || (flags & 2));
  }

  uint32_t graphicsRequest() const {
    if (!v4 || !view) return 0;
    auto r = __atomic_load_n(&view->request, __ATOMIC_ACQUIRE);
    auto amount = (r >> 8) & 255;
    // Flag 6 selects Detail. Bits 4 and 5 are reserved for encoder feedback.
    return (r & 0xff0000ffu) == 0x04000002u && amount && amount <= 100 && validGraphics(r >> 16) ? r : 0;
  }

  uint32_t contactRequest() const {
    if (v4) { // External packages that change the picture use the same place, also without a shadow method.
      auto r = graphicsRequest();
      return r & (2u << 16) || external ? r : 0;
    }
    if (!v3 || !view) return 0;
    auto r = __atomic_load_n(&view->request, __ATOMIC_ACQUIRE);
    auto amount = (r >> 8) & 255;
    return (r & 0xfffe00ffu) == 0x03020002u && amount && amount <= 100 ? r : 0;
  }

  uint32_t level(uint32_t surface, bool matched, bool sdr, uint32_t width, uint32_t height) {
    uint32_t spatial = surface & 128;
    uint32_t reason = surface & 127;
    if (!reason) reason = !matched ? 3 : !sdr ? 4 : 0;
    if (!view) return legacy.level(!reason, width, height);

    // A contact draw already encoded for this frame fixes its strength and split.
    bool snapshot = v4 && (surface >> 24) == 4;
    bool applied = (v3 && (surface >> 24) == 3) || (snapshot && (surface & (1u << 20)));
    const uint32_t request = snapshot ? (surface & 0xffcfff00u) | 2u : applied ? (surface & ~255u) | 2u :
        __atomic_load_n(&view->request, __ATOMIC_ACQUIRE);
    uint32_t mode = request & 255;
    uint32_t strength = (request >> 8) & 255;
    uint32_t flags = (request >> 16) & 255, split = flags & 1;
    if ((request >> 24) != (v4 ? 4 : v3 ? 3 : 2) || mode > 2 || strength > 100 ||
        (v4 ? !validGraphics(flags) : flags > (v3 ? 3 : 1))) {
      reason = 5;
      strength = split = 0;
    } else if (!reason && mode && !strength) {
      reason = 6;
    }
    if (reason) mode = 0;
    unsigned contact = applied ? 2 : mode == 2 && (flags & 2) ? 4 : 0;
    if (v4 && contact) contact |= flags & 128;
    unsigned anime = v4 && mode == 2 && (flags & 12) ?
        (snapshot && (surface & (1u << 21)) ? ((flags & 12) << 1) : 32u) : 0;
    unsigned detail = v4 && mode == 2 ? flags & 64 : 0;
    uint64_t report = (uint64_t(height) << 48) | (uint64_t(width) << 32) |
        ((reason | spatial) << 24) | ((split | contact | anime | detail) << 16) | (strength << 8) | mode;
    if (report != last || ++frames >= 16) {
      if (report != last) {
        const char *levels[] = {"OFF", "ON", "SUPER"};
        const char *reasons[] = {"ok", "HDR", "MSAA", "size", "format", "control", "zero"};
        Logger::info(str::format("IDV Comparison: ", levels[mode], " ", strength, "% split=", split,
            " ", width, "x", height, anime == 8 || anime == 16 ? " 2x" : spatial ? " MetalFX" : " direct", " reason=", reasons[reason],
            v4 ? (anime == 8 ? " Anime4K=3d" : anime == 16 ? " Anime4K=aa" :
                  anime ? " Anime4K=fallback" : " Anime4K=off") : "",
            v4 && !(contact & 128) ? (applied ? " NNAO=active" : contact ? " NNAO=no-match" : " NNAO=off") : "",
            v4 ? (detail ? " Detail=active" : " Detail=off") : "",
            v3 || (contact & 128) ? (applied ? " SSAO=active" : contact ? " SSAO=no-match" : " SSAO=off") : ""));
        last = report;
      }
      frames = 0;
      FILETIME ft;
      GetSystemTimeAsFileTime(&ft);
      const uint64_t ticks = (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
      __atomic_store_n(&view->report, report, __ATOMIC_RELEASE);
      __atomic_store_n(&view->seconds, uint32_t(ticks / 10000000 - 11644473600ULL), __ATOMIC_RELEASE);
    }
    unsigned filter = detail ? (spatial ? 6u : 4u) : 0u;
    return mode ? 0x02000000u | ((split | filter) << 16) | (strength << 8) | mode : 0;
  }
};

} // namespace dxmt
