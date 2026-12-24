// The first rays of a process are traced on a queue of their own, and until they are done the tracer does nothing. Here that
// queue is held up by an event, as if Metal took long. warm SHADERS: prints what check-identityv-shadows.py judges.
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <algorithm>
#include <cstdio>
#include <unistd.h>
extern "C" {
#include "scene_tracer.h"
}
static id<MTLSharedEvent> gate; // The warm-up runs when this is 1.
static IMP plain;
static int queues = 0, gone = 0;
static id held(id device, SEL name) { // In place of newCommandQueue: something that waits goes first.
  id<MTLCommandQueue> queue = reinterpret_cast<id (*)(id, SEL)>(plain)(device, name);
  id<MTLCommandBuffer> first = [queue commandBuffer];
  [first encodeWaitForEvent:gate value:1];
  [first commit];
  ++queues;
  return queue;
}
@interface Farewell : NSObject // Goes with the tracer that it belongs to.
@end
@implementation Farewell
- (void)dealloc { ++gone; [super dealloc]; }
@end

int main(int, char **args) { @autoreleasepool {
  id<MTLDevice> device = MTLCreateSystemDefaultDevice();
  id<MTLCommandQueue> queue = [device newCommandQueue]; // That of the game.
  NSError *error = nil;
  NSString *source = [@"#include <metal_stdlib>\nusing namespace metal;\n" stringByAppendingString:[NSString stringWithContentsOfFile:@(args[1]) encoding:NSUTF8StringEncoding error:nil]];
  id<MTLLibrary> library = [device newLibraryWithSource:source options:nil error:&error];
  if (!library) return fprintf(stderr, "%s\n", error.localizedDescription.UTF8String), 1;
  gate = [device newSharedEvent];
  Method method = class_getInstanceMethod([device class], @selector(newCommandQueue));
  plain = method_setImplementation(method, IMP(held));
  FWSceneTracer *tracer = fw_tracer_create(device, library), *left = fw_tracer_create(device, library);
  if (!tracer) return puts("no rays"), 0;
  static char key;
  Farewell *last = [[Farewell alloc] init];
  objc_setAssociatedObject(left, &key, last, OBJC_ASSOCIATION_RETAIN);
  [last release];

  static struct fw_tracer_begin f; // One triangle in front of the camera.
  MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:640 height:360 mipmapped:NO];
  d.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget, d.storageMode = MTLStorageModePrivate;
  f.depth = uint64_t([device newTextureWithDescriptor:d]);
  d.pixelFormat = MTLPixelFormatRGBA8Unorm;
  f.color = uint64_t([device newTextureWithDescriptor:d]);
  const float camera[16] = {0, 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, -.1f, 0, 1, 0, 1}, corners[12] = {-1, -1, 1.9f, 2, 1, -1, 1.9f, 2, 0, 1, 1.9f, 2};
  std::copy(camera, camera+16, f.camera);
  f.sun[1] = 1, f.up = 1, f.rise = 1;
  f.caster[f.casters++] = {.positions = uint64_t([device newBufferWithBytes:corners length:48 options:0]), .indices = 3, .vertices = 3};
  const auto encode = [&] { @autoreleasepool {
    id<MTLCommandBuffer> c = [queue commandBuffer];
    const int done = fw_tracer_encode(tracer, c, &f);
    [c commit];
    [c waitUntilCompleted];
    return done || fw_tracer_frame(tracer);
  } };
  int early = 0, waits = 0;
  for (int i = 0; i < 5000 && queues < 2; ++i) usleep(1000); // Both have come to their first rays.
  [left release];                                            // One is let go before they are done.
  for (int i = 0; i < 100; ++i) early += encode(), usleep(2000);
  const int alive = !gone;
  gate.signaledValue = 1;
  for (; waits < 5000 && !encode(); ++waits) usleep(1000);
  for (int i = 0; i < 1000 && !gone; ++i) usleep(1000);
  printf("%d %d %d %d %d\n", queues, early, alive, waits < 5000, gone);
} }
