// Pictures of the late camera against the true ones, as LateProbe.hpp writes them (DXMT_IDV_LATE_DUMP).
//   compare png RAW OUT.png [x y w h scale]
//   compare rms TRUTH A [DEPTH DEPTH_WITHOUT_FIGURES]     root mean square error 0..255: all, background, characters
//   compare sharp TRUTH A...                               fine contrast in the lower middle of the picture
//   compare fixed SHOWN A SHARE                            pixels where the interface hides the scene: how many differ
//   compare diff A B OUT.png                               difference times 8
#import <ImageIO/ImageIO.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
struct Image { uint32_t w = 0, h = 0; std::vector<uint8_t> p; }; // RGBA
static Image load(const char *path, bool alpha = false) {
  Image i; FILE *f = fopen(path, "rb"); if (!f) { fprintf(stderr, "no %s\n", path); exit(1); }
  uint32_t head[4]; fread(head, sizeof head, 1, f); i.w = head[0]; i.h = head[1]; i.p.resize(size_t(i.w)*i.h*4); fread(i.p.data(), 1, i.p.size(), f); fclose(f);
  if (head[2]) for (size_t k = 0; k < i.p.size(); k += 4) std::swap(i.p[k], i.p[k+2]);
  if (!alpha) for (size_t k = 3; k < i.p.size(); k += 4) i.p[k] = 255;
  return i;
}
static void save(const Image &i, const char *path) {
  auto space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); auto c = CGBitmapContextCreate((void *)i.p.data(), i.w, i.h, 8, i.w*4, space, kCGImageAlphaNoneSkipLast);
  auto image = CGBitmapContextCreateImage(c); auto d = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(path)], CFSTR("public.png"), 1, nullptr);
  CGImageDestinationAddImage(d, image, nullptr); CGImageDestinationFinalize(d);
}
static std::vector<float> floats(const char *path, unsigned w, unsigned h) { std::vector<float> v(size_t(w)*h); FILE *f = fopen(path, "rb"); if (!f || fread(v.data(), 4, v.size(), f) != v.size()) { fprintf(stderr, "bad %s\n", path); exit(1); } fclose(f); return v; }
int main(int n, char **a) {
  @autoreleasepool {
  std::string what = n > 1 ? a[1] : "";
  if (what == "png") {
    auto i = load(a[2]); if (n < 8) { save(i, a[3]); return 0; }
    unsigned x = atoi(a[4]), y = atoi(a[5]), w = atoi(a[6]), h = atoi(a[7]), s = n > 8 ? atoi(a[8]) : 1; Image o; o.w = w*s; o.h = h*s; o.p.resize(size_t(o.w)*o.h*4);
    for (unsigned v = 0; v < o.h; ++v) for (unsigned u = 0; u < o.w; ++u) memcpy(&o.p[(size_t(v)*o.w+u)*4], &i.p[(size_t(y+v/s)*i.w+x+u/s)*4], 4);
    save(o, a[3]); return 0;
  }
  if (what == "diff") { auto x = load(a[2]), y = load(a[3]); Image o = x; for (size_t k = 0; k < o.p.size(); ++k) o.p[k] = k%4 == 3 ? 255 : std::min(255, 8*std::abs(int(x.p[k])-int(y.p[k]))); save(o, a[4]); return 0; }
  if (what == "rms") {
    auto t = load(a[2]), x = load(a[3]); const bool masks = n > 5; const unsigned dw = t.w/2*11/10, dh = t.h/2*11/10; std::vector<float> z, bare; if (masks) z = floats(a[4], dw, dh), bare = floats(a[5], dw, dh);
    double sum[2]{}; size_t count[2]{}, equal = 0, far = 0;
    for (unsigned v = 0; v < t.h; ++v) for (unsigned u = 0; u < t.w; ++u) {
      size_t k = (size_t(v)*t.w+u)*4; int figure = 0; if (masks) { size_t d = size_t(v*dh/t.h)*dw + u*dw/t.w; figure = std::fabs(z[d]-bare[d]) > .01f*bare[d]; }
      int worst = 0; for (int c = 0; c < 3; ++c) { int e = int(t.p[k+c])-int(x.p[k+c]); sum[figure] += e*e; worst = std::max(worst, std::abs(e)); } count[figure] += 3; equal += !worst; far += worst > 32;
    }
    double all = std::sqrt((sum[0]+sum[1])/(count[0]+count[1]));
    printf("%-60s all %6.2f  background %6.2f", a[3], all, std::sqrt(sum[0]/std::max<size_t>(1,count[0]))); if (masks) printf("  character %6.2f (%.1f%% of the picture)", std::sqrt(sum[1]/std::max<size_t>(1,count[1])), 100.*count[1]/(count[0]+count[1]));
    printf("  equal %.2f%%  more than 32 off %.2f%%\n", 100.*equal/(size_t(t.w)*t.h), 100.*far/(size_t(t.w)*t.h)); return 0;
  }
  if (what == "fixed") {
    auto a0 = load(a[2]), a1 = load(a[3]), share = load(a[4], true); size_t hidden = 0, other = 0;
    for (unsigned v = 0; v < a0.h; ++v) for (unsigned u = 0; u < a0.w; ++u) {
      bool all = true; // The four small pixels around this one.
      for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) { int x = std::clamp(int((u+.5)*share.w/a0.w-.5)+i, 0, int(share.w)-1), y = std::clamp(int((v+.5)*share.h/a0.h-.5)+j, 0, int(share.h)-1); all &= share.p[(size_t(y)*share.w+x)*4+3] == 0; }
      if (!all) continue;
      ++hidden; other += memcmp(&a0.p[(size_t(v)*a0.w+u)*4], &a1.p[(size_t(v)*a1.w+u)*4], 3) != 0;
    }
    printf("hidden %zu different %zu\n", hidden, other); return 0; }
  if (what == "sharp") { // Fine contrast: mean difference of a pixel to the mean of its four neighbours, against the truth's. Where the truth has detail and no interface lies.
    auto t = load(a[2]); auto light = [](const Image &i, unsigned x, unsigned y) { auto p = &i.p[(size_t(y)*i.w+x)*4]; return .2126*p[0]+.7152*p[1]+.0722*p[2]; };
    auto fine = [&](const Image &i, unsigned x, unsigned y, unsigned r) { return std::fabs(light(i,x,y) - .25*(light(i,x-r,y)+light(i,x+r,y)+light(i,x,y-r)+light(i,x,y+r))); };
    for (int k = 3; k < n; ++k) { auto x = load(a[k]); double sum[3]{}, want[3]{}; for (unsigned v = t.h/2; v < t.h*3/4; ++v) for (unsigned u = t.w/6; u < t.w*5/6; ++u) for (int r = 0; r < 3; ++r) { sum[r] += fine(x,u,v,1u<<r); want[r] += fine(t,u,v,1u<<r); }
      printf("%s: contrast at 1, 2, 4 pixels %.0f, %.0f, %.0f%% of the true picture\n", a[k], 100*sum[0]/want[0], 100*sum[1]/want[1], 100*sum[2]/want[2]); } return 0; }
  fprintf(stderr, "usage: see the head of compare.mm\n"); return 2;
  }
}
