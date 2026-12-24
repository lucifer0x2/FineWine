// Included by LatePresenter.hpp: what the tests look at. Does nothing without DXMT_IDV_LATE_LOG, the path of a table with one
// line per picture, or DXMT_IDV_LATE_DUMP, a folder that gets the pictures of a frame the program stands still on.
#pragma once
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <unistd.h>
#include "LateAim.hpp"
#include "LateWarper.hpp"

namespace dxmt::late {

class Probe {
  struct File {
    std::mutex lock;
    FILE *out;
    ~File() { if (out) fclose(out); }
  };
  std::shared_ptr<File> table;
  std::string folder;
  double seen = 0;
  uint64_t done = 0, drawn = 0;

  static std::string path(const char *name) { auto v = getenv(name); return v ? v : ""; }
  void save(id<MTLTexture> t, id<MTLCommandQueue> queue, const std::string &name) const {
    const NSUInteger row = t.width*4;
    id<MTLBuffer> data = [queue.device newBufferWithLength:row*t.height options:MTLResourceStorageModeShared];
    auto b = [queue commandBuffer];
    auto e = [b blitCommandEncoder];
    [e copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(t.width, t.height, 1)
              toBuffer:data destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:row*t.height];
    [e endEncoding];
    [b commit];
    [b waitUntilCompleted];
    if (FILE *f = fopen((folder + "/" + name).c_str(), "wb")) {
      const uint32_t head[4] = {uint32_t(t.width), uint32_t(t.height), t.pixelFormat == MTLPixelFormatBGRA8Unorm, 0};
      fwrite(head, sizeof head, 1, f);
      fwrite(data.contents, 1, data.length, f);
      fclose(f);
    }
  }

public:
  bool watches() const { return !folder.empty(); }
  // For the tests of what happens between the last look and the handing over: every 20th picture takes so many milliseconds.
  void slow() {
    static const int long_time = atoi(path("DXMT_IDV_LATE_SLOW").c_str());
    if (long_time && ++drawn % 20 == 0) usleep(long_time*1000);
  }
  // The layer is DXMT's: a line with frame 0. No picture that was handed over before may be seen later.
  void free() const {
    if (!table) return;
    std::lock_guard hold(table->lock);
    fprintf(table->out, "0,%.6f,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n", CACurrentMediaTime());
    fflush(table->out);
  }
  Probe() : folder(path("DXMT_IDV_LATE_DUMP")) {
    if (auto name = path("DXMT_IDV_LATE_LOG"); !name.empty()) {
      table = std::make_shared<File>();
      table->out = fopen(name.c_str(), "a");
      if (table->out) fprintf(table->out, "frame,show,ahead,turned,start,presented,gpu_ms,encoded,looked,x,y,z,grip,way,gain,keep,timed,queued,began,noted\n");
      else table = nullptr;
    }
  }
  void picture(id<MTLCommandBuffer> b, id<CAMetalDrawable> d, uint64_t number, double show, double k, double turned, double start, const View &camera, double looked, const Aim &aim, bool timed, int queued, double began, uint64_t noted) const {
    if (!table) return;
    struct Row { double presented = -1, gpu = -1; };
    auto row = std::make_shared<Row>();
    auto out = table;
    const double encoded = CACurrentMediaTime();
    const double grip = aim.holds(), gain = aim.hand().gain(), keep = aim.hand().keeps();
    const int way = aim.hand().way();
    const V3 forward = camera.forward; // 0 if the mouse had no part in it.
    auto write = ^{ // Under the lock. Once both have come.
      if (row->presented < 0 || row->gpu < 0) return;
      fprintf(out->out, "%llu,%.6f,%.4f,%.4f,%.6f,%.6f,%.3f,%.6f,%.3f,%.6f,%.6f,%.6f,%.2f,%d,%.7f,%.3f,%d,%d,%.6f,%llu\n", (unsigned long long)number, show, k, turned, start, row->presented, row->gpu*1e3, encoded, looked, forward.x, forward.y, forward.z, grip, way, gain, keep, timed, queued, began, (unsigned long long)noted);
      fflush(out->out);
    };
    [d addPresentedHandler:^(id<MTLDrawable> shown) { std::lock_guard hold(out->lock); row->presented = shown.presentedTime; write(); }];
    [b addCompletedHandler:^(id<MTLCommandBuffer> c) { std::lock_guard hold(out->lock); row->gpu = c.GPUEndTime - c.GPUStartTime; write(); }];
  }
  // The program rests on a frame: its picture, the ones half a frame and a frame later, and what they cost.
  template<class Warp>
  void still(bool first, Warp &&warp, const Kept &kept, id<MTLCommandQueue> queue, uint64_t number) {
    if (folder.empty()) return;
    const double now = CACurrentMediaTime();
    if (first) seen = now;
    if (done == number || now - seen < .25) return;
    done = number;
    const std::string name = std::to_string(number);
    id<MTLTexture> shown = kept.shown;
    save(shown, queue, name + "-shown");
    if (!kept.fits) return;
    save(kept.mixed, queue, name + "-share"); // In its alpha.
    if (kept.moves) save(kept.motion, queue, name + "-motion");
    if (FILE *f = fopen((folder + "/" + name + "-views").c_str(), "wb")) { fwrite(&kept.now, sizeof kept.now, 1, f), fwrite(&kept.before, sizeof kept.before, 1, f), fclose(f); }
    auto d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:shown.pixelFormat width:shown.width height:shown.height mipmapped:NO];
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    d.storageMode = MTLStorageModePrivate;
    id<MTLTexture> out = [queue.device newTextureWithDescriptor:d];
    for (int half = 1; half <= 2; ++half) {
      double least = 1;
      for (int i = 0; i < 40; ++i) {
        auto b = [queue commandBuffer];
        warp(b, out, half*.5);
        [b commit];
        [b waitUntilCompleted];
        least = std::min(least, b.GPUEndTime - b.GPUStartTime);
      }
      save(out, queue, name + (half == 1 ? "-half" : "-whole"));
      if (FILE *f = fopen((folder + "/times.txt").c_str(), "a")) { fprintf(f, "%s %d %.3f ms\n", name.c_str(), half, least*1e3); fclose(f); }
    }
  }
};

} // namespace dxmt::late
