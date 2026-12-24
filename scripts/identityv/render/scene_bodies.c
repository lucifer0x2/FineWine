/* The characters of a frame as triangles for rays: who is in the picture, how much of them, and the structure.
 * Objective-C without ARC. Tracer.metal explains the steps. */
#include "scene_tracer_private.h"

struct tracer_caster { uint64_t positions, index; uint32_t first, bytes, base, vertices; }; /* TraceCaster */
struct tracer_some { uint32_t figure, last, drawn, name; };                                 /* TraceSome */
enum { COUNT = 0, KEPT = 128*52, HALF = 128*12, SMALL = KEPT + 2*HALF }; /* places in `small`: TraceCount and twice TraceKept, 128 of each */

static id<MTLRenderPipelineState> marks(id<MTLDevice> device, id<MTLLibrary> library, NSString *fragment, MTLPixelFormat format) {
  MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
  id<MTLFunction> v = [library newFunctionWithName:@"trace_mark"], f = [library newFunctionWithName:fragment];
  d.vertexFunction = v;
  d.fragmentFunction = f;
  d.colorAttachments[0].pixelFormat = format;
  id<MTLRenderPipelineState> state = v && f ? [device newRenderPipelineStateWithDescriptor:d error:NULL] : nil;
  [v release]; [f release]; [d release];
  return state;
}
static id<MTLComputePipelineState> kernel(id<MTLDevice> device, id<MTLLibrary> library, NSString *name) {
  id<MTLFunction> f = [library newFunctionWithName:name];
  id<MTLComputePipelineState> state = f ? [device newComputePipelineStateWithFunction:f error:NULL] : nil;
  [f release];
  return state;
}

int fw_bodies_make(struct fw_bodies *b, id<MTLDevice> device, id<MTLLibrary> library) {
  return (b->seen = marks(device, library, @"trace_seen", MTLPixelFormatR8Uint)) && (b->unseen = marks(device, library, @"trace_unseen", MTLPixelFormatInvalid)) &&
      (b->edges = kernel(device, library, @"trace_edges")) && (b->middle = kernel(device, library, @"trace_middle")) &&
      (b->share_of = kernel(device, library, @"trace_share")) && (b->place = kernel(device, library, @"trace_place"));
}
void fw_bodies_free(struct fw_bodies *b) {
  [b->seen release]; [b->unseen release]; [b->edges release]; [b->middle release]; [b->share_of release]; [b->place release];
  [b->small release]; [b->shown release]; [b->places release]; [b->share release]; [b->sun release]; [b->scratch release]; [b->who release]; [b->structure release];
}

/* How many corners of a caster are used. None of one that is too large, or whose indices nobody can read. */
static uint32_t corners_of(const struct fw_tracer_caster *k) {
  return k->indices > FW_TRACER_CORNERS || (k->index && k->index_bytes != 2 && k->index_bytes != 4) ? 0 : k->indices/3*3;
}

int fw_bodies_count(const struct fw_tracer_begin *f) {
  uint32_t triangles = 0;
  if (f->casters > FW_TRACER_CASTERS) return -1;
  for (uint32_t i = 0; i < f->casters; i++) {
    if (!f->caster[i].outline) triangles += corners_of(&f->caster[i])/3;
    if (triangles > FW_TRACER_TRIANGLES) return -1;
  }
  return triangles;
}

static MTLPrimitiveAccelerationStructureDescriptor *describe(struct fw_bodies *b, uint32_t triangles) {
  MTLAccelerationStructureTriangleGeometryDescriptor *g = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
  g.vertexBuffer = b->places;
  g.vertexStride = 12;
  g.vertexFormat = MTLAttributeFormatFloat3;
  g.triangleCount = triangles;
  g.opaque = YES;
  MTLPrimitiveAccelerationStructureDescriptor *d = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
  d.geometryDescriptors = @[ g ];
  return d;
}

/* In steps, so that a character more does not ask for new memory. */
int fw_bodies_room(struct fw_bodies *b, id<MTLDevice> device, uint32_t triangles, NSUInteger w, NSUInteger h) {
  const NSUInteger mode = MTLResourceStorageModePrivate;
  if (!b->small) b->small = [device newBufferWithLength:SMALL options:mode], b->count = 0;
  if (!b->shown) b->shown = [device newBufferWithLength:256*4 options:mode];
  if (!b->who || b->who.width != w || b->who.height != h) {
    [b->who release];
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Uint width:w height:h mipmapped:NO];
    d.storageMode = MTLStorageModePrivate;
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    b->who = [device newTextureWithDescriptor:d];
  }
  if (MAX(triangles, 1) > b->triangles) {
    [b->places release]; [b->share release]; [b->sun release]; [b->scratch release]; [b->structure release];
    b->triangles = (triangles + triangles/4 + 8191) & ~8191u;
    b->triangles = MAX(b->triangles, 8192);
    b->places = [device newBufferWithLength:b->triangles*36ul options:mode];
    b->share = [device newBufferWithLength:b->triangles*4ul options:mode];
    b->sun = [device newBufferWithLength:b->triangles*4ul options:mode];
    b->structure = nil, b->scratch = nil;
    if (b->places) {
      const MTLAccelerationStructureSizes s = [device accelerationStructureSizesWithDescriptor:describe(b, b->triangles)];
      b->structure = [device newAccelerationStructureWithSize:s.accelerationStructureSize];
      b->scratch = [device newBufferWithLength:MAX(s.buildScratchBufferSize, 256) options:mode];
    }
  }
  if (b->small && b->shown && b->who && b->places && b->share && b->sun && b->structure && b->scratch) return 1;
  b->triangles = 0; /* everything anew the next time */
  return 0;
}

/* Every caster of one kind, drawn from its own positions. */
static void draw(id<MTLRenderCommandEncoder> pass, const struct fw_tracer_begin *f, const struct tracer_caster *casters, const struct tracer_some *some, int outlines) {
  for (uint32_t i = 0; i < f->casters; i++) {
    const struct fw_tracer_caster *k = &f->caster[i];
    const uint32_t corners = corners_of(k);
    if (!corners || !!k->outline != outlines) continue;
    [pass useResource:(id<MTLBuffer>)k->positions usage:MTLResourceUsageRead stages:MTLRenderStageVertex];
    if (k->index) [pass useResource:(id<MTLBuffer>)k->index usage:MTLResourceUsageRead stages:MTLRenderStageVertex];
    [pass setVertexBytes:&casters[i] length:sizeof(casters[i]) atIndex:0];
    [pass setFragmentBytes:&some[i].name length:4 atIndex:0];
    [pass drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:corners];
  }
}

/* What the kernels need to know of each caster. Returns whether two of them have one name, so that it matters where they are. */
static int describe_all(struct fw_bodies *b, const struct fw_tracer_begin *f, struct tracer_caster *casters, struct tracer_some *some) {
  uint32_t corners = 0, ids[FW_TRACER_CASTERS];
  int shared = 0;
  if (f->fresh) b->count = 0;
  for (uint32_t i = 0; i < f->casters; i++) {
    const struct fw_tracer_caster *k = &f->caster[i];
    casters[i] = (struct tracer_caster){[(id<MTLBuffer>)k->positions gpuAddress] + k->positions_offset,
        k->index ? [(id<MTLBuffer>)k->index gpuAddress] + k->index_offset : 0, corners, k->index ? k->index_bytes : 0, k->first, k->vertices};
    some[i] = (struct tracer_some){k->outline ? 0 : k->figure, 128, k->drawn, i + (k->outline ? 129 : 1)};
    for (uint32_t j = 0; j < i && !shared; j++) shared = some[i].figure && some[j].figure == some[i].figure;
    for (uint32_t j = 0; j < b->count && k->id && some[i].last == 128; j++) if (b->ids[j] == k->id) some[i].last = j;
    ids[i] = k->id;
    if (!k->outline) corners += corners_of(k);
  }
  memcpy(b->ids, ids, f->casters*sizeof(ids[0]));
  b->count = f->casters;
  b->half ^= 1;
  return shared;
}

void fw_bodies_encode(FWSceneTracer *t, id<MTLCommandBuffer> cmdbuf, const struct fw_tracer_begin *f, uint32_t triangles) {
  struct fw_bodies *b = &t->bodies;
  struct tracer_caster casters[FW_TRACER_CASTERS];
  struct tracer_some some[FW_TRACER_CASTERS];
  id<MTLTexture> depth = t->frame.depth;
  const int shared = describe_all(b, f, casters, some);
  const MTLSize screen = MTLSizeMake(depth.width, depth.height, 1), all = MTLSizeMake(triangles, 1, 1), group = MTLSizeMake(64, 1, 1);

  id<MTLBlitCommandEncoder> clear = [cmdbuf blitCommandEncoder];
  [clear fillBuffer:b->small range:NSMakeRange(COUNT, KEPT) value:0];
  [clear fillBuffer:b->shown range:NSMakeRange(0, b->shown.length) value:0];
  [clear endEncoding];

  MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
  pass.colorAttachments[0].texture = b->who;
  pass.colorAttachments[0].loadAction = MTLLoadActionClear;
  pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  id<MTLRenderCommandEncoder> mark = [cmdbuf renderCommandEncoderWithDescriptor:pass];
  fw_tracer_wait_render(&f->fences, mark);
  [mark setRenderPipelineState:b->seen];
  [mark setFragmentTexture:depth atIndex:0];
  [mark setFragmentBuffer:b->small offset:COUNT atIndex:1];
  draw(mark, f, casters, some, 1); /* outlines first: they lie close around the bodies, which win */
  draw(mark, f, casters, some, 0);
  if (!triangles) fw_tracer_update_render(&f->fences, mark);
  [mark endEncoding];
  FW_TRACER_STEP("seen");
  if (!triangles) return (void)(b->count = 0); /* nothing is kept of it */

  pass = [MTLRenderPassDescriptor renderPassDescriptor]; /* no picture, it only counts */
  pass.renderTargetWidth = depth.width;
  pass.renderTargetHeight = depth.height;
  pass.defaultRasterSampleCount = 1;
  mark = [cmdbuf renderCommandEncoderWithDescriptor:pass];
  fw_tracer_wait_render(&f->fences, mark);
  [mark setRenderPipelineState:b->unseen];
  [mark setFragmentTexture:depth atIndex:0];
  [mark setFragmentTexture:b->who atIndex:1];
  [mark setFragmentBuffer:b->small offset:COUNT atIndex:1];
  draw(mark, f, casters, some, 0);
  [mark endEncoding];
  FW_TRACER_STEP("unseen");

  id<MTLComputeCommandEncoder> place = [cmdbuf computeCommandEncoderWithDispatchType:MTLDispatchTypeConcurrent];
  fw_tracer_wait_compute(&f->fences, place);
  for (uint32_t i = 0; i < f->casters; i++) {
    [place useResource:(id<MTLBuffer>)f->caster[i].positions usage:MTLResourceUsageRead];
    if (f->caster[i].index) [place useResource:(id<MTLBuffer>)f->caster[i].index usage:MTLResourceUsageRead];
  }
  [place setBytes:&t->frame.constants length:sizeof(t->frame.constants) atIndex:0];
  [place setBytes:casters length:f->casters*sizeof(casters[0]) atIndex:1];
  [place setBuffer:b->small offset:COUNT atIndex:2];
  [place setBytes:some length:f->casters*sizeof(some[0]) atIndex:3];
  [place setTexture:depth atIndex:0];
  [place setTexture:b->who atIndex:1];
  [place setTexture:t->frame.color atIndex:2];
  [place setComputePipelineState:b->edges];
  [place dispatchThreads:screen threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
  if (shared) {
    [place setBytes:&f->up length:4 atIndex:7];
    [place setComputePipelineState:b->middle];
    [place dispatchThreads:all threadsPerThreadgroup:group];
  }
  [place memoryBarrierWithScope:MTLBarrierScopeBuffers];
  [place setBuffer:b->small offset:KEPT + b->half*HALF atIndex:4];
  [place setBuffer:b->small offset:KEPT + (b->half ^ 1)*HALF atIndex:5];
  [place setBuffer:b->shown offset:0 atIndex:6];
  [place setBytes:&f->rise length:4 atIndex:7];
  [place setComputePipelineState:b->share_of];
  [place dispatchThreads:MTLSizeMake(f->casters, 1, 1) threadsPerThreadgroup:MTLSizeMake(32, 1, 1)];
  [place memoryBarrierWithScope:MTLBarrierScopeBuffers];
  [place setBuffer:b->places offset:0 atIndex:5];
  [place setBuffer:b->share offset:0 atIndex:6];
  [place setBuffer:b->sun offset:0 atIndex:7];
  [place setComputePipelineState:b->place];
  [place dispatchThreads:all threadsPerThreadgroup:group];
  /* The last encoder that reads the game's own things. It runs behind the marks, because it needs their pixels. */
  for (uint32_t i = 0; i < f->fences.updates; i++) [place updateFence:(id<MTLFence>)f->fences.update[i]];
  [place endEncoding];
  FW_TRACER_STEP("place");

  id<MTLAccelerationStructureCommandEncoder> build = [cmdbuf accelerationStructureCommandEncoder];
  [build buildAccelerationStructure:b->structure descriptor:describe(b, triangles) scratchBuffer:b->scratch scratchBufferOffset:0];
  [build endEncoding];
  FW_TRACER_STEP("build");
}
