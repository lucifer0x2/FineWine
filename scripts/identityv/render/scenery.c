/* Learns the static scenery of the game, on the Mac side of DXMT's Metal bridge. Objective-C without ARC.
 *   Every frame DXMT brings the clip positions of some draws. The GPU turns them into places in the world with the box around
 *   each (scenery_place) and counts the pixels of the picture that show this very surface (scenery_seen). When it is done,
 *   scenery_store.c says which of them are new, which have stayed where they were, and which move. What has stayed and was
 *   seen there goes into a chunk (scenery_chunks.c). A few rays a frame are compared with the picture's depth, so that
 *   nothing stays that is no longer there. Results are read in the order of their frames, and only when it is known that no
 *   command buffer up to theirs has failed. One that has failed throws everything away. */
#import <Foundation/Foundation.h>
#include <stdatomic.h>
#include "../scenery.h"
#include "../scenery_chunks.h"

enum { RING = 4, RAYS_X = 40, RAYS_Y = 24, SLOT = 2 };
struct scenery_place { float eye[3], unit, forward[3], a, right[3], b, up[3], pad; }; /* SceneryFrame */
struct scenery_draw { uint64_t clip, index; uint32_t first, bytes, base, vertices; }; /* TraceCaster */
struct scenery_box { int32_t low[3], high[3]; uint32_t bad, pixels; };                /* SceneryBox */

struct look { /* the draws of one frame, until the GPU has finished them. seq 0: free */
  id<MTLBuffer> places, boxes;
  uint64_t seq;
  uint32_t draws, frame, world, first[FW_SCENERY_DRAWS], triangles[FW_SCENERY_DRAWS];
  uint64_t key[FW_SCENERY_DRAWS], mesh[FW_SCENERY_DRAWS], thing[FW_SCENERY_DRAWS];
  float eye[3];
};
struct check { id<MTLBuffer> rays; uint64_t seq; uint32_t epoch; };

@interface FWScenery : NSObject {
@public
  id<MTLDevice> device;
  id<MTLComputePipelineState> place, check;
  id<MTLRenderPipelineState> seen;
  struct look look[RING];   /* taken and read in turns, */
  struct check checks[RING]; /* and so are these */
  uint32_t looked, checked;
  struct fw_chunks chunks;
  struct fw_queue queue;
  uint32_t frame, turn, generation;
  uint32_t world, epoch; /* world: see fw_scenery_world. epoch: goes on when numbers of chunks or triangles get another meaning */
  int full, there;       /* something has found no place; this frame has a camera */
  float anchor[3], metre; /* in the game's units */
  struct fw_scenery_store store;
}
@end
@implementation FWScenery
- (void)dealloc {
  for (int i = 0; i < RING; i++) { [look[i].places release]; [look[i].boxes release]; [checks[i].rays release]; }
  fw_chunks_clear(&chunks);
  [place release]; [check release]; [seen release]; [device release];
  [super dealloc];
}
@end

static id make(id<MTLDevice> device, id<MTLLibrary> library) {
  FWScenery *t = [[FWScenery alloc] init];
  id<MTLFunction> f[4] = {[library newFunctionWithName:@"scenery_place"], [library newFunctionWithName:@"scenery_check"],
      [library newFunctionWithName:@"trace_mark"], [library newFunctionWithName:@"scenery_seen"]};
  int ok = 1;
  t->chunks.device = t->device = [device retain];
  for (int i = 0; i < RING; i++) {
    t->checks[i].rays = [device newBufferWithLength:RAYS_X*RAYS_Y*sizeof(struct fw_scenery_ray) options:MTLResourceStorageModeShared];
    t->look[i].boxes = [device newBufferWithLength:FW_SCENERY_DRAWS*sizeof(struct scenery_box) options:MTLResourceStorageModeShared];
    ok = ok && t->checks[i].rays && t->look[i].boxes;
  }
  if (ok && f[0] && f[1] && f[2] && f[3]) {
    MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
    d.vertexFunction = f[2];
    d.fragmentFunction = f[3];
    t->place = [device newComputePipelineStateWithFunction:f[0] error:NULL];
    t->check = [device newComputePipelineStateWithFunction:f[1] error:NULL];
    t->seen = [device newRenderPipelineStateWithDescriptor:d error:NULL];
    [d release];
  }
  for (int i = 0; i < 4; i++) [f[i] release];
  if (t->place && t->check && t->seen) return t;
  [t release];
  return nil;
}
static FWScenery *part(FWSceneTracer *tracer) { return (FWScenery *)fw_tracer_part(tracer, SLOT, make); }

static void clear(FWScenery *t) {
  static _Atomic uint32_t worlds; /* no number comes twice, also after everything was given back in between */
  fw_chunks_clear(&t->chunks);
  memset(&t->store, 0, sizeof t->store);
  t->world = atomic_fetch_add(&worlds, 1) + 1;
  t->epoch++;
}

/* The sightings that the GPU has finished. What has just become solid is copied into a chunk. */
static void harvest(FWScenery *t, id<MTLCommandBuffer> cmdbuf, id<MTLBlitCommandEncoder> *blit, struct fw_scenery_frame *f) {
  for (uint32_t k = 0; k < RING; k++) {
    struct check *c = &t->checks[(t->checked + k)%RING]; /* the oldest first */
    if (!c->seq || c->seq > f->queue.done) continue;
    c->seq = 0;
    if (c->epoch == t->epoch && !fw_scenery_judge(&t->store, c->rays.contents, RAYS_X*RAYS_Y)) { clear(t); f->cleared = 1; }
  }
  for (uint32_t k = 0; k < RING; k++) {
    struct look *l = &t->look[(t->looked + k)%RING];
    if (!l->seq || l->seq > f->queue.done) continue;
    l->seq = 0; /* The copies are encoded before anything new is written into it. */
    for (uint32_t d = 0; d < l->draws && l->world == t->world; d++) {
      const struct scenery_box *box = (const struct scenery_box *)l->boxes.contents + d;
      struct fw_scenery_sight s = {.key = l->key[d], .mesh = l->mesh[d], .triangles = l->triangles[d], .pixels = box->pixels};
      uint32_t thing;
      if (box->bad) continue;
      for (int i = 0; i < 3; i++) {
        s.low[i] = box->low[i]*1e-3f; s.high[i] = box->high[i]*1e-3f;
        s.distance = MAX(s.distance, MAX(s.low[i] - l->eye[i], l->eye[i] - s.high[i]));
      }
      const int what = fw_scenery_look(&t->store, &s, l->frame, &thing);
      if (what == FW_LOOK_FULL) t->full = 1;
      if (what == FW_LOOK_NOTHING || what == FW_LOOK_FULL) continue;
      if (what == FW_LOOK_KEEP) {
        const int c = fw_chunks_room(&t->chunks, l->triangles[d]);
        if (c < 0) { fw_scenery_free(&t->store, thing); t->full = 1; continue; }
        if (!*blit) *blit = [cmdbuf blitCommandEncoder];
        fw_chunks_add(&t->chunks, *blit, c, l->places, l->first[d]*12ul, &t->store, thing);
      }
      if (f->settles < FW_SCENERY_DRAWS) f->settled[f->settles++] = l->thing[d];
    }
  }
}

/* Takes the triangles of everything out that was withdrawn, now and by the harvest, or that gives way to something new. */
static void withdraw(FWScenery *t, id<MTLCommandBuffer> cmdbuf, id<MTLBlitCommandEncoder> *blit, const struct fw_scenery_frame *f) {
  float eye[3];
  int any = 0;
  for (int i = 0; i < 3; i++) eye[i] = (f->camera[i] - t->anchor[i])/t->metre;
  const int anew = t->full ? fw_scenery_yield(&t->store, t->frame, eye) : -1;
  t->full = 0;
  for (uint32_t i = t->store.used; i--;) {
    if (t->store.thing[i].state != FW_THING_GONE) continue;
    if (!*blit) *blit = [cmdbuf blitCommandEncoder];
    fw_chunks_drop(&t->chunks, *blit, &t->store.thing[i]);
    fw_scenery_free(&t->store, i);
    any = 1;
  }
  if (!any) return;
  fw_chunks_compact(&t->chunks, *blit, &t->store, anew);
  t->epoch++; /* The triangles may have other numbers now, so rays on their way say nothing. */
}

static int take(FWScenery *t, id<MTLCommandBuffer> cmdbuf, const struct fw_scenery_frame *f) {
  id<MTLTexture> depth = (id<MTLTexture>)f->depth;
  struct look *l = &t->look[t->looked%RING];
  struct scenery_draw k[FW_SCENERY_DRAWS];
  uint32_t corners = 0, n = 0;
  if (l->seq) return 0; /* The GPU is still at it. */
  for (; n < f->draws && n < FW_SCENERY_DRAWS && corners/3 + f->draw[n].indices/3 <= FW_SCENERY_TRIANGLES; n++) corners += f->draw[n].indices/3*3;
  if (!corners) return 0;
  if (l->places.length < corners*12ul) {
    id<MTLBuffer> larger = [t->device newBufferWithLength:(corners*12ul + corners*3ul + 262143) & ~262143ul options:MTLResourceStorageModePrivate];
    if (!larger) return 0;
    [l->places release];
    l->places = larger;
  }
  struct scenery_place c = {.unit = 1/t->metre, .a = f->camera[7], .b = f->camera[11]/t->metre};
  for (int i = 0; i < 3; i++) {
    c.eye[i] = l->eye[i] = (f->camera[i] - t->anchor[i])*c.unit;
    c.forward[i] = f->camera[4+i]; c.right[i] = f->camera[8+i]; c.up[i] = f->camera[12+i];
  }
  struct scenery_box *box = l->boxes.contents;
  l->seq = f->queue.seq;
  l->draws = n;
  l->frame = t->frame;
  l->world = t->world;
  t->looked++;
  id<MTLComputeCommandEncoder> e = [cmdbuf computeCommandEncoderWithDispatchType:MTLDispatchTypeConcurrent];
  fw_tracer_wait_compute(&f->fences, e);
  [e setComputePipelineState:t->place];
  [e setBytes:&c length:sizeof c atIndex:0];
  [e setBuffer:l->places offset:0 atIndex:2];
  for (uint32_t i = 0, first = 0; i < n; i++) {
    const struct fw_scenery_draw *d = &f->draw[i];
    k[i] = (struct scenery_draw){[(id<MTLBuffer>)d->positions gpuAddress] + d->positions_offset, d->index ? [(id<MTLBuffer>)d->index gpuAddress] + d->index_offset : 0,
        first, d->index ? d->index_bytes : 0, d->first, d->vertices};
    box[i] = (struct scenery_box){{INT32_MAX, INT32_MAX, INT32_MAX}, {INT32_MIN, INT32_MIN, INT32_MIN}, 0, 0};
    l->first[i] = first;
    l->triangles[i] = d->indices/3;
    l->key[i] = d->key;
    l->mesh[i] = d->mesh;
    l->thing[i] = d->thing;
    [e useResource:(id<MTLBuffer>)d->positions usage:MTLResourceUsageRead];
    if (d->index) [e useResource:(id<MTLBuffer>)d->index usage:MTLResourceUsageRead];
    [e setBytes:&k[i] length:sizeof *k atIndex:1];
    [e setBuffer:l->boxes offset:i*sizeof *box atIndex:3];
    if (d->indices >= 3) [e dispatchThreads:MTLSizeMake(d->indices/3*3, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
    first += d->indices/3*3;
  }
  [e endEncoding];
  /* The same draws as the game's, with its own positions. Not one pixel is written, only counted. */
  MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
  pass.renderTargetWidth = depth.width;
  pass.renderTargetHeight = depth.height;
  pass.defaultRasterSampleCount = 1;
  id<MTLRenderCommandEncoder> r = [cmdbuf renderCommandEncoderWithDescriptor:pass];
  fw_tracer_wait_render(&f->fences, r);
  [r setRenderPipelineState:t->seen];
  [r setFragmentTexture:depth atIndex:0];
  for (uint32_t i = 0; i < n; i++) {
    const struct fw_scenery_draw *d = &f->draw[i];
    if (!l->triangles[i]) continue;
    [r useResource:(id<MTLBuffer>)d->positions usage:MTLResourceUsageRead stages:MTLRenderStageVertex];
    if (d->index) [r useResource:(id<MTLBuffer>)d->index usage:MTLResourceUsageRead stages:MTLRenderStageVertex];
    [r setVertexBytes:&k[i] length:sizeof *k atIndex:0];
    [r setFragmentBuffer:l->boxes offset:i*sizeof *box atIndex:0];
    [r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:l->triangles[i]*3];
  }
  fw_tracer_update_render(&f->fences, r); /* It needs what the first encoder has written, so it ends after both. */
  [r endEncoding];
  return 1;
}

int fw_scenery_encode(FWSceneTracer *tracer, id<MTLCommandBuffer> cmdbuf, struct fw_scenery_frame *f) {
  id<MTLBlitCommandEncoder> blit = nil;
  fw_tracer_scenery(tracer, NULL, 0); /* Whatever follows, nothing older is traced. */
  if (!f) {
    fw_tracer_drop(tracer, SLOT);
    return 0;
  }
  FWScenery *t = part(tracer);
  f->cleared = f->solid = f->triangles = f->settles = f->forgotten = 0;
  f->agree = 0;
  if (!t) return fw_tracer_failed(tracer, SLOT) ? -1 : 0;
  t->frame++;
  const int there = t->there = f->camera[3] > 0, anew = there && (t->generation != f->generation || t->metre != f->camera[3]);
  if (anew || f->forget_all || t->queue.failed != f->queue.failed) {
    clear(t);
    f->cleared = 1;
  }
  t->queue = f->queue;
  for (uint32_t i = 0; i < f->forgets && i < FW_SCENERY_FORGETS; i++) fw_scenery_forget(&t->store, f->forget[i]);
  f->forgotten = 1;
  if (!there) return 0; /* What is withdrawn is marked, and taken out before the next time that something is handed over. */
  if (anew) {
    t->generation = f->generation;
    t->metre = f->camera[3];
    memcpy(t->anchor, f->camera, sizeof t->anchor);
  }
  harvest(t, cmdbuf, &blit, f);
  withdraw(t, cmdbuf, &blit, f);
  if (t->frame % 64 == 0) fw_scenery_age(&t->store, t->frame);
  [blit endEncoding];
  fw_chunks_build(&t->chunks, cmdbuf, t->frame);
  fw_chunks_publish(&t->chunks, tracer, t->metre, t->anchor);
  for (uint32_t i = 0; i < t->store.used; i++) f->solid += t->store.thing[i].state == FW_THING_SOLID;
  f->triangles = t->chunks.total;
  f->agree = t->store.agree;
  const int taken = anew ? 0 : take(t, cmdbuf, f);
  FW_TRACER_STEP("scenery");
  return taken;
}

float fw_scenery_agree(FWSceneTracer *tracer) {
  FWScenery *t = part(tracer);
  return t && t->there ? t->store.agree : 0;
}
uint32_t fw_scenery_world(FWSceneTracer *tracer) {
  FWScenery *t = part(tracer);
  return t ? t->world : 0;
}
void fw_scenery_check(FWSceneTracer *tracer, id<MTLComputeCommandEncoder> e) {
  const struct fw_traced *scene = fw_tracer_frame(tracer);
  FWScenery *t = part(tracer);
  if (!t || !scene || !scene->top) return;
  struct check *c = &t->checks[t->checked%RING];
  if (c->seq) return;
  const uint32_t turn = t->turn++ & 1023;
  c->seq = t->queue.seq;
  c->epoch = t->epoch;
  t->checked++;
  [e setComputePipelineState:t->check];
  [e setBytes:&scene->constants length:sizeof(scene->constants) atIndex:0];
  [e setBytes:&turn length:4 atIndex:1];
  [e setAccelerationStructure:scene->top atBufferIndex:2];
  fw_tracer_use(tracer, e);
  [e setBuffer:c->rays offset:0 atIndex:3];
  [e setTexture:scene->depth atIndex:0];
  [e setTexture:scene->who atIndex:1];
  [e dispatchThreads:MTLSizeMake(RAYS_X, RAYS_Y, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
}
