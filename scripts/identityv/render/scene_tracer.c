/* The scene of one frame for hardware rays, see scene_tracer.h. Objective-C without ARC. The object holds all memory and
 * pipelines of everything that traces. DXMT makes it when the first of these switches goes on and releases it when the last
 * goes off; command buffers keep what they still use. scene_bodies.c does the characters, this file the rest. */
#include "scene_tracer_private.h"

id<MTLCommandBuffer> (^fw_tracer_step)(const char *finished);

@implementation FWSceneTracer
- (void)dealloc {
  for (int i = 0; i < FW_TRACER_PARTS; i++) [part[i].object release];
  for (uint32_t i = 0; i < scenes; i++) [scenery[i].structure release];
  free(scenery);
  fw_bodies_free(&bodies);
  [top release]; [top_scratch release]; [library release]; [device release];
  [super dealloc];
}
@end

/* With the first rays of a process Metal reserves some 230 MB, and the GPU stands for 10 to 130 ms. So the first ones are a few on
 * a single triangle, on a queue of their own, where no picture waits for them. Nobody waits here either: the tracer is ready
 * when they are done, and lives until then. */
static void warm_up(FWSceneTracer *t) {
  static const float corners[9] = {0, 0, 1, 1, 0, 1, 0, 1, 1};
  MTLAccelerationStructureInstanceDescriptor place = {.options = MTLAccelerationStructureInstanceOptionOpaque, .mask = 255};
  for (int k = 0; k < 3; k++) place.transformationMatrix.columns[k].elements[k] = 1;
  id<MTLDevice> device = t->device;
  id<MTLFunction> f = [[t->library newFunctionWithName:@"trace_warm"] autorelease];
  id<MTLComputePipelineState> rays = f ? [[device newComputePipelineStateWithFunction:f error:NULL] autorelease] : nil;
  id<MTLCommandBuffer> commands = [[[device newCommandQueue] autorelease] commandBuffer];
  id<MTLBuffer> triangle = [[device newBufferWithBytes:corners length:sizeof(corners) options:0] autorelease];
  id<MTLBuffer> places = [[device newBufferWithBytes:&place length:sizeof(place) options:0] autorelease], out = [[device newBufferWithLength:256 options:0] autorelease];

  MTLAccelerationStructureTriangleGeometryDescriptor *g = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
  g.vertexBuffer = triangle, g.vertexStride = 12, g.triangleCount = 1;
  MTLPrimitiveAccelerationStructureDescriptor *one = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
  one.geometryDescriptors = @[ g ];
  MTLInstanceAccelerationStructureDescriptor *all = [MTLInstanceAccelerationStructureDescriptor descriptor];
  id<MTLAccelerationStructure> built[2] = {nil, nil};
  id<MTLBuffer> scratch[2] = {nil, nil};
  for (int k = 0; k < 2 && rays && commands && triangle && places && out; k++) {
    if (k) all.instancedAccelerationStructures = @[ built[0] ], all.instanceCount = 1, all.instanceDescriptorBuffer = places;
    MTLAccelerationStructureDescriptor *d = k ? all : one;
    const MTLAccelerationStructureSizes s = [device accelerationStructureSizesWithDescriptor:d];
    built[k] = [[device newAccelerationStructureWithSize:s.accelerationStructureSize] autorelease];
    scratch[k] = [[device newBufferWithLength:MAX(s.buildScratchBufferSize, 256) options:MTLResourceStorageModePrivate] autorelease];
    if (!built[k] || !scratch[k]) break;
    id<MTLAccelerationStructureCommandEncoder> build = [commands accelerationStructureCommandEncoder];
    if (k) [build useResource:built[0] usage:MTLResourceUsageRead];
    [build buildAccelerationStructure:built[k] descriptor:d scratchBuffer:scratch[k] scratchBufferOffset:0];
    [build endEncoding];
  }
  if (!built[1] || !scratch[1]) return atomic_store(&t->state, -1);
  id<MTLComputeCommandEncoder> trace = [commands computeCommandEncoder];
  [trace setComputePipelineState:rays];
  [trace setAccelerationStructure:built[0] atBufferIndex:0];
  [trace setAccelerationStructure:built[1] atBufferIndex:1];
  [trace setBuffer:out offset:0 atIndex:2];
  [trace useResource:built[0] usage:MTLResourceUsageRead];
  [trace dispatchThreads:MTLSizeMake(64, 1, 1) threadsPerThreadgroup:MTLSizeMake(32, 1, 1)];
  [trace endEncoding];
  [commands addCompletedHandler:^(id<MTLCommandBuffer> c) { atomic_store(&t->state, c.status == MTLCommandBufferStatusCompleted ? 1 : -1); }]; /* keeps t */
  [commands commit];
}

/* Returns at once. Until everything is compiled and the first rays are traced, fw_tracer_encode does nothing. */
FWSceneTracer *fw_tracer_create(id<MTLDevice> device, id<MTLLibrary> library) {
  const char *word = getenv("DXMT_IDV_SCENE_UNSAFE"); /* the lock of SceneSwitch.hpp once more, for whoever comes another way */
  if (!word || strcmp(word, "freezes-the-mac")) return nil;
  if (![device supportsRaytracing] || ![device supportsFamily:MTLGPUFamilyApple6]) return nil;
  FWSceneTracer *t = [[FWSceneTracer alloc] init];
  t->device = [device retain];
  t->library = [library retain];
  t->lock = OS_UNFAIR_LOCK_INIT;
  [t retain];
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
    @autoreleasepool {
      if (fw_bodies_make(&t->bodies, t->device, t->library)) warm_up(t);
      else atomic_store(&t->state, -1);
    }
    [t release];
  });
  return t;
}

id fw_tracer_part(FWSceneTracer *t, unsigned slot, id (*make)(id<MTLDevice>, id<MTLLibrary>)) {
  if (slot >= FW_TRACER_PARTS) return nil;
  struct fw_part *p = &t->part[slot];
  os_unfair_lock_lock(&t->lock);
  id object = p->object;
  const int begin = !p->state;
  const uint32_t generation = p->generation;
  if (begin) p->state = 1;
  os_unfair_lock_unlock(&t->lock);
  if (!begin) return object;
  [t retain];
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
    @autoreleasepool {
      id made = make(t->device, t->library);
      os_unfair_lock_lock(&t->lock);
      if (p->generation == generation) p->object = made, p->state = 2, made = nil;
      os_unfair_lock_unlock(&t->lock);
      [made release]; /* dropped meanwhile */
    }
    [t release];
  });
  return nil;
}

int fw_tracer_failed(FWSceneTracer *t, unsigned slot) {
  if (slot >= FW_TRACER_PARTS) return 1;
  os_unfair_lock_lock(&t->lock);
  const int failed = t->part[slot].state == 2 && !t->part[slot].object;
  os_unfair_lock_unlock(&t->lock);
  return failed;
}

void fw_tracer_drop(FWSceneTracer *t, unsigned slot) {
  if (slot >= FW_TRACER_PARTS) return;
  os_unfair_lock_lock(&t->lock);
  id object = t->part[slot].object;
  t->part[slot] = (struct fw_part){nil, t->part[slot].generation + 1, 0};
  os_unfair_lock_unlock(&t->lock);
  [object release];
}

void fw_tracer_wait_compute(const struct fw_tracer_fences *f, id<MTLComputeCommandEncoder> encoder) {
  for (uint32_t i = 0; i < f->waits; i++) [encoder waitForFence:(id<MTLFence>)f->wait[i]];
}
void fw_tracer_wait_render(const struct fw_tracer_fences *f, id<MTLRenderCommandEncoder> encoder) {
  for (uint32_t i = 0; i < f->waits; i++) [encoder waitForFence:(id<MTLFence>)f->wait[i] beforeStages:MTLRenderStageVertex | MTLRenderStageFragment];
}
void fw_tracer_update_render(const struct fw_tracer_fences *f, id<MTLRenderCommandEncoder> encoder) {
  for (uint32_t i = 0; i < f->updates; i++) [encoder updateFence:(id<MTLFence>)f->update[i] afterStages:MTLRenderStageFragment];
}

void fw_tracer_scenery(FWSceneTracer *t, const struct fw_tracer_scenery *list, uint32_t count) {
  struct fw_tracer_scenery *copy = count ? malloc(count*sizeof(*list)) : NULL;
  if (count && !copy) count = 0;
  for (uint32_t i = 0; i < count; i++) [(copy[i] = list[i]).structure retain];
  for (uint32_t i = 0; i < t->scenes; i++) [t->scenery[i].structure release];
  free(t->scenery);
  t->scenery = copy;
  t->scenes = count;
}

const struct fw_traced *fw_tracer_frame(FWSceneTracer *t) { return t->traced ? &t->frame : NULL; }

void fw_tracer_use(FWSceneTracer *t, id<MTLComputeCommandEncoder> encoder) {
  if (t->frame.bodies) [encoder useResource:t->frame.bodies usage:MTLResourceUsageRead];
  for (uint32_t i = 0; i < t->scenes; i++) [encoder useResource:t->scenery[i].structure usage:MTLResourceUsageRead];
}

/* The bodies and the scenery, moved so that the camera is the origin, in metres. */
static MTLInstanceAccelerationStructureDescriptor *describe_top(FWSceneTracer *t, const struct fw_tracer_begin *f) {
  const uint32_t first = t->frame.bodies != nil, count = first + t->scenes;
  const float unit = t->frame.constants.unit;
  NSMutableArray *structures = [NSMutableArray arrayWithCapacity:count];
  id<MTLBuffer> list = [[t->device newBufferWithLength:MAX(count, 1)*sizeof(MTLAccelerationStructureUserIDInstanceDescriptor) options:MTLResourceStorageModeShared] autorelease];
  if (!list) return nil;
  MTLAccelerationStructureUserIDInstanceDescriptor *out = list.contents;
  if (first) {
    out[0] = (MTLAccelerationStructureUserIDInstanceDescriptor){.options = MTLAccelerationStructureInstanceOptionOpaque, .mask = FW_TRACER_BODIES};
    for (int k = 0; k < 3; k++) out[0].transformationMatrix.columns[k].elements[k] = 1;
    [structures addObject:t->frame.bodies];
  }
  for (uint32_t i = 0; i < t->scenes; i++) {
    const struct fw_tracer_scenery *s = &t->scenery[i];
    MTLAccelerationStructureUserIDInstanceDescriptor d = {.options = MTLAccelerationStructureInstanceOptionOpaque, .mask = FW_TRACER_SCENERY,
        .accelerationStructureIndex = first + i, .userID = s->user};
    for (int c = 0; c < 4; c++)
      for (int k = 0; k < 3; k++) d.transformationMatrix.columns[c].elements[k] = (s->world[3*c+k] - (c == 3 ? f->camera[k] : 0))*unit;
    out[first + i] = d;
    [structures addObject:s->structure];
  }
  MTLInstanceAccelerationStructureDescriptor *d = [MTLInstanceAccelerationStructureDescriptor descriptor];
  d.instancedAccelerationStructures = structures;
  d.instanceCount = count;
  d.instanceDescriptorType = MTLAccelerationStructureInstanceDescriptorTypeUserID;
  d.instanceDescriptorStride = sizeof(*out);
  d.instanceDescriptorBuffer = list;
  return d;
}

static int build_top(FWSceneTracer *t, id<MTLAccelerationStructureCommandEncoder> encoder, const struct fw_tracer_begin *f) {
  const uint32_t count = (t->frame.bodies != nil) + t->scenes;
  if (!count) return 0;
  MTLInstanceAccelerationStructureDescriptor *d = describe_top(t, f);
  if (!d) return 0;
  if (count > t->instances || !t->top) {
    [t->top release]; [t->top_scratch release];
    d.instanceCount = t->instances = count + count/2 + 8; /* only for the size */
    const MTLAccelerationStructureSizes s = [t->device accelerationStructureSizesWithDescriptor:d];
    d.instanceCount = count;
    t->top = [t->device newAccelerationStructureWithSize:s.accelerationStructureSize];
    t->top_scratch = [t->device newBufferWithLength:MAX(s.buildScratchBufferSize, 256) options:MTLResourceStorageModePrivate];
    if (!t->top || !t->top_scratch) return t->instances = 0;
  }
  for (uint32_t i = 0; i < t->scenes; i++) [encoder useResource:t->scenery[i].structure usage:MTLResourceUsageRead];
  [encoder buildAccelerationStructure:t->top descriptor:d scratchBuffer:t->top_scratch scratchBufferOffset:0];
  return 1;
}

/* Once a frame, before anything traces. Returns 1 when there is something to trace, 0 when there is not (nothing is encoded
 * and the fences are untouched), and below 0 when there never will be. */
int fw_tracer_encode(FWSceneTracer *t, id<MTLCommandBuffer> cmdbuf, const struct fw_tracer_begin *f) {
  id<MTLTexture> color = (id<MTLTexture>)f->color, depth = (id<MTLTexture>)f->depth;
  const NSUInteger w = depth.width, h = depth.height;

  t->traced = 0;
  t->without = f->top ? 0 : t->without + 1;
  if (t->without == 30) { /* not at once: who has no scenery yet looks only now and then */
    [t->top release]; [t->top_scratch release];
    t->top = nil, t->top_scratch = nil, t->instances = 0;
  }
  if (atomic_load(&t->state) < 0) return -1;
  if (!atomic_load(&t->state) || f->fences.waits > 2*FW_TRACER_FENCES || f->fences.updates > FW_TRACER_FENCES) return 0;
  if (color.usage && !(color.usage & MTLTextureUsageShaderRead)) return 0; /* nobody could tell who can be seen */
  if (w < FW_TRACER_LEAST_WIDTH || h < FW_TRACER_LEAST_HEIGHT || w*h > FW_TRACER_MOST_PIXELS) return 0;
  const int triangles = fw_bodies_count(f), top = f->top && (triangles > 0 || t->scenes);
  if (triangles < 0 || (!triangles && !top) || !fw_bodies_room(&t->bodies, t->device, triangles, w, h)) return 0;

  struct fw_tracer_constants c = {.b = f->camera[11]/f->camera[3], .a = f->camera[7], .softness = f->softness, .unit = 1/f->camera[3],
      .casters = f->casters, .triangles = triangles, .scenery = top ? t->scenes : 0};
  for (int i = 0; i < 3; i++) {
    c.forward[i] = f->camera[4+i];
    c.right[i] = f->camera[8+i];
    c.up[i] = f->camera[12+i];
    c.sun[i] = f->sun[i];
  }
  c.linear = color.pixelFormat == MTLPixelFormatRGBA8Unorm_sRGB || color.pixelFormat == MTLPixelFormatBGRA8Unorm_sRGB;
  t->frame = (struct fw_traced){.constants = c, .color = color, .depth = depth, .who = t->bodies.who, .shown = t->bodies.shown,
      .places = t->bodies.places, .share = t->bodies.share, .sun = t->bodies.sun, .bodies = triangles ? t->bodies.structure : nil};

  fw_bodies_encode(t, cmdbuf, f, triangles);
  if (top) {
    if (fw_tracer_step) cmdbuf = fw_tracer_step(NULL); /* the current one */
    id<MTLAccelerationStructureCommandEncoder> build = [cmdbuf accelerationStructureCommandEncoder]; /* reads that of the bodies */
    if (build_top(t, build, f)) t->frame.top = t->top;
    else t->frame.constants.scenery = 0;
    [build endEncoding];
    FW_TRACER_STEP("top");
  }
  return t->traced = 1;
}
