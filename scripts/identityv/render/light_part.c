/* What reflections, lamp light and light shafts hold: one object that lives as long as DXMT wants one of the three. */
#include "../light_part.h"

enum { SLOT = 1 };
static NSString *const names[L_KERNELS] = {@"light_begin", @"light_behind", @"light_chain", @"light_sky", @"light_surface", @"light_reflect", @"light_spread", @"lamp_find", @"lamp_check",
    @"lamp_light", @"lamp_faint", @"lamp_smooth", @"shaft_march", @"shaft_smooth"};
static const MTLPixelFormat formats[L_FORMATS] = {MTLPixelFormatRGBA8Unorm, MTLPixelFormatBGRA8Unorm, MTLPixelFormatRGBA8Unorm_sRGB, MTLPixelFormatBGRA8Unorm_sRGB};

@implementation FWLighting
- (void)dealloc {
  for (int i = 0; i < L_KERNELS; i++) [compute[i] release];
  for (int i = 0; i < L_FORMATS; i++) [apply[i] release];
  for (int i = 0; i < L_TEXTURES; i++) [image[i] release];
  for (int i = 0; i < L_RING; i++) { [tiles[i] release]; [checks[i] release]; }
  [apart release]; [always release]; [sky release]; [frame release]; [used release]; [device release];
  [super dealloc];
}
@end

static id make(id<MTLDevice> device, id<MTLLibrary> library) {
  FWLighting *t = [[FWLighting alloc] init];
  int ok = 1;
  t->device = [device retain];
  t->fresh = 1;
  for (int i = 0; i < L_KERNELS && ok; i++) {
    id<MTLFunction> f = [library newFunctionWithName:names[i]];
    ok = f && (t->compute[i] = [device newComputePipelineStateWithFunction:f error:NULL]);
    [f release];
  }
  id<MTLFunction> v = [library newFunctionWithName:@"light_quad"], f = [library newFunctionWithName:@"light_apply"];
  for (int i = 0; i < L_FORMATS && ok; i++) {
    MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
    d.vertexFunction = v;
    d.fragmentFunction = f;
    d.colorAttachments[0].pixelFormat = formats[i];
    d.colorAttachments[0].writeMask = MTLColorWriteMaskAll & ~MTLColorWriteMaskAlpha; /* the late camera keeps something there */
    ok = v && f && (t->apply[i] = [device newRenderPipelineStateWithDescriptor:d error:NULL]);
    [d release];
  }
  [f release];
  if (ok) {
    MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
    d.vertexFunction = v;
    d.fragmentFunction = f = [library newFunctionWithName:@"light_apart"];
    d.colorAttachments[0].pixelFormat = MTLPixelFormatR8Uint;
    d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    ok = f && (t->apart = [device newRenderPipelineStateWithDescriptor:d error:NULL]);
    [f release]; [d release];
    MTLDepthStencilDescriptor *z = [[MTLDepthStencilDescriptor alloc] init];
    z.depthCompareFunction = MTLCompareFunctionAlways;
    z.depthWriteEnabled = YES;
    ok = ok && (t->always = [device newDepthStencilStateWithDescriptor:z]);
    [z release];
  }
  [v release];
  if (ok) {
    t->sky = [device newBufferWithLength:16 options:MTLResourceStorageModePrivate];
    t->frame = [device newBufferWithLength:sizeof(struct light_constants) options:MTLResourceStorageModePrivate];
  }
  if (t->sky && t->frame) return t;
  [t release];
  return nil;
}
FWLighting *light_part(FWSceneTracer *tracer) { return (FWLighting *)fw_tracer_part(tracer, SLOT, make); }

int light_format(MTLPixelFormat format) {
  for (int i = 0; i < L_FORMATS; i++) if (format == formats[i]) return i;
  return -1;
}

static int image(FWLighting *t, int which, int wanted, MTLPixelFormat format, NSUInteger w, NSUInteger h, NSUInteger levels) {
  id<MTLTexture> have = t->image[which];
  if (wanted && have.width == w && have.height == h) return 1;
  if (wanted) {
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h mipmapped:NO];
    while (levels > 1 && !(MAX(w, h) >> (levels - 1))) levels--;
    d.mipmapLevelCount = levels;
    d.storageMode = MTLStorageModePrivate;
    d.usage = MTLTextureUsageShaderRead | (which == T_DEPTH || which == T_WHO ? MTLTextureUsageRenderTarget : MTLTextureUsageShaderWrite);
    id<MTLTexture> made = [t->device newTextureWithDescriptor:d];
    if (!made) return 0;
    t->image[which] = made;
  } else t->image[which] = nil;
  [have release];
  return 1;
}
static int buffer(FWLighting *t, id<MTLBuffer> *have, NSUInteger length, MTLResourceOptions mode) {
  if ((*have).length == length) return 1;
  id<MTLBuffer> made = [t->device newBufferWithLength:length options:mode];
  if (!made) return 0;
  [*have release];
  *have = made;
  return 1;
}

int light_room(FWLighting *t, NSUInteger w, NSUInteger h, id<MTLTexture> color, int mirror, int lamp, int shaft, int bodies) {
  const NSUInteger a = (w + 1)/2, b = (h + 1)/2, c = (w + 3)/4, d = (h + 3)/4;
  const MTLPixelFormat rgba = MTLPixelFormatRGBA16Float, r32 = MTLPixelFormatR32Float, rg = MTLPixelFormatRG16Float;
  const int any = mirror || lamp || shaft, apart = any && (bodies || t->image[T_WHO]); /* once there, they stay as long as the others */
  return image(t, T_CHAIN, mirror, rgba, (color.width + 1)/2, (color.height + 1)/2, 7) && image(t, T_PLACE, any, r32, a, b, 1) && image(t, T_SURFACE, any, rgba, a, b, 1) &&
         image(t, T_MIRROR, mirror, rgba, a, b, 1) && image(t, T_MIRROR2, mirror, rgba, a, b, 1) && image(t, T_BLUR, mirror, rg, a, b, 1) &&
         image(t, T_LAMP, lamp, rgba, a, b, 1) && image(t, T_LAMP2, lamp, rgba, a, b, 1) &&
         image(t, T_SHAFT, shaft, rgba, c, d, 1) && image(t, T_SHAFT2, shaft, rgba, c, d, 6) && image(t, T_FAR, shaft, rg, c, d, 6) &&
         image(t, T_BEHIND, apart, r32, w, h, 1) && image(t, T_DEPTH, apart, MTLPixelFormatDepth32Float, w, h, 1) && image(t, T_WHO, apart, MTLPixelFormatR8Uint, w, h, 1) && image(t, T_FAINT, apart && lamp, rgba, a, b, 1) &&
         (!lamp || buffer(t, &t->used, ((a + 7)/8 + 1)*((b + 7)/8)*4, MTLResourceStorageModePrivate));
}

int light_slot(FWLighting *t, NSUInteger tiles) {
  const unsigned i = t->next;
  if (t->seq[i] || !buffer(t, &t->tiles[i], tiles*sizeof(struct fw_lamp_tile), MTLResourceStorageModeShared) ||
      !buffer(t, &t->checks[i], FW_LAMPS*sizeof(struct fw_lamp_check), MTLResourceStorageModeShared)) return -1;
  t->next = (i + 1)%L_RING;
  return (int)i;
}
