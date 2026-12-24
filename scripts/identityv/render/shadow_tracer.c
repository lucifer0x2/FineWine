/* Shadows of the characters on themselves, on each other and on the scenery, with the structures of scene_tracer.c.
 * Objective-C without ARC. Shadows.metal explains the steps. */
#import <Foundation/Foundation.h>
#include "../scene_tracer.h"

enum { APPLIES = 4 };
static const MTLPixelFormat apply_formats[APPLIES] = {MTLPixelFormatRGBA8Unorm, MTLPixelFormatBGRA8Unorm, MTLPixelFormatRGBA8Unorm_sRGB, MTLPixelFormatBGRA8Unorm_sRGB};

struct shadow_constants { float strength, contact, self; uint32_t rays, split; }; /* ShadowFrame */

@interface FWShadowPart : NSObject {
@public
  id<MTLComputePipelineState> trace, filter;
  id<MTLRenderPipelineState> apply[APPLIES];
  id<MTLTexture> traced, dark;
  id<MTLBuffer> tiles;
}
@end

@implementation FWShadowPart
- (void)dealloc {
  for (int i = 0; i < APPLIES; i++) [apply[i] release];
  [trace release]; [filter release]; [traced release]; [dark release]; [tiles release];
  [super dealloc];
}
@end

static id<MTLComputePipelineState> kernel(id<MTLDevice> device, id<MTLLibrary> library, NSString *name) {
  id<MTLFunction> f = [library newFunctionWithName:name];
  id<MTLComputePipelineState> state = f ? [device newComputePipelineStateWithFunction:f error:NULL] : nil;
  [f release];
  return state;
}

static id make_part(id<MTLDevice> device, id<MTLLibrary> library) {
  FWShadowPart *p = [[FWShadowPart alloc] init];
  int ok = (p->trace = kernel(device, library, @"shadow_trace")) && (p->filter = kernel(device, library, @"shadow_filter"));
  for (int i = 0; i < APPLIES && ok; i++) {
    MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
    id<MTLFunction> v = [library newFunctionWithName:@"shadow_quad"], f = [library newFunctionWithName:@"shadow_apply"];
    d.vertexFunction = v;
    d.fragmentFunction = f;
    d.colorAttachments[0].pixelFormat = apply_formats[i];
    d.colorAttachments[0].writeMask = MTLColorWriteMaskAll & ~MTLColorWriteMaskAlpha; /* the late camera keeps something there */
    ok = v && f && (p->apply[i] = [device newRenderPipelineStateWithDescriptor:d error:NULL]);
    [v release]; [f release]; [d release];
  }
  if (ok) return p;
  [p release];
  return nil;
}

static id<MTLTexture> image(id<MTLDevice> device, id<MTLTexture> *have, MTLPixelFormat format, NSUInteger w, NSUInteger h) {
  if (*have && (*have).width == w && (*have).height == h) return *have;
  [*have release];
  MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h mipmapped:NO];
  d.storageMode = MTLStorageModePrivate;
  d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
  return *have = [device newTextureWithDescriptor:d];
}

/* Darkens the picture of this frame. Returns 0 when nothing was encoded, then the fences are untouched as well, and below 0
 * when it never will be. */
int fw_shadow_encode(FWSceneTracer *tracer, id<MTLCommandBuffer> cmdbuf, const struct fw_shadow_frame *f) {
  FWShadowPart *p = fw_tracer_part(tracer, 0, make_part);
  const struct fw_traced *t = fw_tracer_frame(tracer);
  int apply = APPLIES;

  if (!p) return fw_tracer_failed(tracer, 0) ? -1 : 0;
  if (!t || !t->bodies || f->fences.waits > 2*FW_TRACER_FENCES || f->fences.updates > FW_TRACER_FENCES) return 0;
  id<MTLDevice> device = cmdbuf.device;
  const NSUInteger w = t->depth.width, h = t->depth.height, tiles = (w + 7)/8*((h + 7)/8)*4;
  for (int i = 0; i < APPLIES; i++) if (t->color.pixelFormat == apply_formats[i]) apply = i;
  if (apply == APPLIES || !image(device, &p->traced, MTLPixelFormatRGBA16Float, w, h) || !image(device, &p->dark, MTLPixelFormatRG8Unorm, w, h)) return 0;
  if (p->tiles.length != tiles) {
    [p->tiles release];
    if (!(p->tiles = [device newBufferWithLength:tiles options:MTLResourceStorageModePrivate])) return 0;
  }
  const struct shadow_constants c = {f->strength, f->contact, f->self, MIN(MAX(f->rays, 1), 4), f->split};
  if (fw_tracer_step) cmdbuf = fw_tracer_step(NULL);

  id<MTLBlitCommandEncoder> clear = [cmdbuf blitCommandEncoder];
  [clear fillBuffer:p->tiles range:NSMakeRange(0, tiles) value:0];
  [clear endEncoding];

  id<MTLComputeCommandEncoder> trace = [cmdbuf computeCommandEncoder];
  fw_tracer_wait_compute(&f->fences, trace);
  [trace setBytes:&t->constants length:sizeof(t->constants) atIndex:0];
  [trace setBytes:&c length:sizeof(c) atIndex:1];
  [trace setBuffer:t->share offset:0 atIndex:2];
  [trace setBuffer:p->tiles offset:0 atIndex:3];
  [trace setAccelerationStructure:t->bodies atBufferIndex:4];
  [trace setBuffer:t->sun offset:0 atIndex:6];
  if (t->constants.scenery) {
    [trace setAccelerationStructure:t->top atBufferIndex:5];
    fw_tracer_use(tracer, trace);
  }
  [trace setComputePipelineState:p->trace];
  [trace setTexture:t->depth atIndex:0];
  [trace setTexture:t->who atIndex:1];
  [trace setTexture:p->traced atIndex:2];
  [trace dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
  [trace endEncoding];
  FW_TRACER_STEP("trace");

  id<MTLComputeCommandEncoder> filter = [cmdbuf computeCommandEncoder];
  [filter setBytes:&t->constants length:sizeof(t->constants) atIndex:0];
  [filter setBuffer:p->tiles offset:0 atIndex:3];
  [filter setComputePipelineState:p->filter];
  [filter setTexture:p->traced atIndex:0];
  [filter setTexture:p->dark atIndex:1];
  [filter dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
  [filter endEncoding];
  FW_TRACER_STEP("filter");

  MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
  pass.colorAttachments[0].texture = t->color;
  pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
  pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  id<MTLRenderCommandEncoder> draw = [cmdbuf renderCommandEncoderWithDescriptor:pass];
  fw_tracer_wait_render(&f->fences, draw);
  [draw setRenderPipelineState:p->apply[apply]];
  [draw setFragmentTexture:p->dark atIndex:0];
  [draw setFragmentBytes:&t->constants length:sizeof(t->constants) atIndex:0];
  [draw setFragmentBytes:&c length:sizeof(c) atIndex:1];
  [draw drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
  fw_tracer_update_render(&f->fences, draw);
  [draw endEncoding];
  FW_TRACER_STEP("apply");
  return 1;
}
