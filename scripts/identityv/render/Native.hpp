#pragma once
#include <windows.h>
#include "log/log.hpp"
#include "util_env.hpp"

namespace dxmt {

// One shared byte in the disposable prefix. Map once per presenter. Reading
// the requested level requires no file I/O or launcher callback per frame.
class NativeControl {
  const volatile unsigned char *view = nullptr;
  uint32_t previous = 99;

public:
  NativeControl() {
    if (env::getEnvVar("IDV_NATIVE_RENDER") != "v1") return;
    HANDLE file = CreateFileW(L"C:\\idv-render-v1.bin", GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
      Logger::warn("IDV Native: cannot open control");
      return;
    }
    LARGE_INTEGER bytes;
    if (GetFileSizeEx(file, &bytes) && bytes.QuadPart == 1) {
      HANDLE map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
      if (map) {
        view = static_cast<const unsigned char *>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, 1));
        CloseHandle(map);
      }
    }
    CloseHandle(file);
    if (!view) Logger::warn("IDV Native: invalid control or mapping failed");
  }
  NativeControl(const NativeControl &) = delete;
  NativeControl &operator=(const NativeControl &) = delete;
  ~NativeControl() {
    if (view) UnmapViewOfFile(const_cast<const unsigned char *>(view));
  }

  uint32_t level(bool supported, uint32_t width, uint32_t height) {
    if (!view) return 0;
    const unsigned char requested = *view;
    const uint32_t mode = supported && requested >= '0' && requested <= '2' ? requested - '0' : 0;
    const uint32_t state = supported ? mode : 3;
    if (previous != state) {
      previous = state;
      const char *levels[] = {"OFF", "ON", "SUPER", "BYPASS"};
      Logger::info(str::format("IDV Native: ", levels[state], " ", width, "x", height));
    }
    return mode;
  }
};

} // namespace dxmt
