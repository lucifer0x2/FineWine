/* Memory and structures of the static scenery. Objective-C without ARC. Something new can wait some frames until its chunk is
 * built again, something withdrawn cannot: a structure that still holds it is not handed out at all, so it is gone in the
 * very frame that withdraws it, whatever the limit of triangles says. */
#import <Foundation/Foundation.h>
#include "../scenery_chunks.h"

enum { ROOM = 32768, MOST = 1000000, BUILD = 60000, CORNERS = 36 };

static MTLPrimitiveAccelerationStructureDescriptor *describe(id<MTLBuffer> places, uint32_t triangles) {
  MTLAccelerationStructureTriangleGeometryDescriptor *g = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
  g.vertexBuffer = places;
  g.vertexStride = 12;
  g.vertexFormat = MTLAttributeFormatFloat3;
  g.triangleCount = triangles;
  g.opaque = YES;
  MTLPrimitiveAccelerationStructureDescriptor *d = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
  d.geometryDescriptors = @[ g ];
  return d;
}

/* Everything new is made first and only taken when all of it is there. */
static int add_chunk(struct fw_chunks *c, struct fw_chunk *to, uint32_t triangles) {
  struct fw_chunk n = {.room = MAX(triangles, ROOM)};
  id<MTLBuffer> scratch = nil;
  if (!(n.places = [c->device newBufferWithLength:n.room*(NSUInteger)CORNERS options:MTLResourceStorageModePrivate])) return 0;
  const MTLAccelerationStructureSizes s = [c->device accelerationStructureSizesWithDescriptor:describe(n.places, n.room)];
  n.scratch = MAX(s.buildScratchBufferSize, 256);
  n.structure = [c->device newAccelerationStructureWithSize:s.accelerationStructureSize];
  const int larger = c->scratch.length < n.scratch;
  if (larger) scratch = [c->device newBufferWithLength:n.scratch options:MTLResourceStorageModePrivate];
  if (!n.structure || (larger && !scratch)) {
    [n.places release]; [n.structure release]; [scratch release];
    return 0;
  }
  if (larger) { [c->scratch release]; c->scratch = scratch; }
  *to = n;
  return 1;
}

static void end(struct fw_chunks *c, struct fw_chunk *k) {
  c->total -= k->used;
  [k->places release]; [k->structure release];
  memset(k, 0, sizeof *k);
}

int fw_chunks_room(struct fw_chunks *c, uint32_t triangles) {
  int empty = -1;
  if (!triangles || c->total + triangles > MOST) return -1;
  for (uint32_t i = 0; i < c->count; i++) {
    if (c->chunk[i].places && c->chunk[i].room - c->chunk[i].used >= triangles) return (int)i;
    if (!c->chunk[i].places && empty < 0) empty = (int)i;
  }
  if (empty < 0 && c->count == FW_CHUNKS) return -1;
  if (empty < 0) empty = (int)c->count;
  if (!add_chunk(c, &c->chunk[empty], triangles)) return -1;
  c->count = MAX(c->count, (uint32_t)empty + 1);
  return empty;
}

void fw_chunks_add(struct fw_chunks *c, id<MTLBlitCommandEncoder> blit, int chunk, id<MTLBuffer> from, NSUInteger offset, struct fw_scenery_store *store, uint32_t thing) {
  struct fw_chunk *k = &c->chunk[chunk];
  const struct fw_thing *t = &store->thing[thing];
  [blit copyFromBuffer:from sourceOffset:offset toBuffer:k->places destinationOffset:k->used*(NSUInteger)CORNERS size:t->triangles*(NSUInteger)CORNERS];
  fw_scenery_put(store, thing, (uint32_t)chunk, k->used);
  k->used += t->triangles;
  k->live += t->triangles;
  c->total += t->triangles;
  k->dirty = 1;
}

void fw_chunks_drop(struct fw_chunks *c, id<MTLBlitCommandEncoder> blit, const struct fw_thing *t) {
  struct fw_chunk *k = &c->chunk[t->chunk]; /* three equal corners are never hit */
  [blit fillBuffer:k->places range:NSMakeRange(t->first*(NSUInteger)CORNERS, t->triangles*(NSUInteger)CORNERS) value:0];
  k->live -= t->triangles;
  k->dirty = k->stale = 1;
}

void fw_chunks_compact(struct fw_chunks *c, id<MTLBlitCommandEncoder> blit, struct fw_scenery_store *store, int anew) {
  for (uint32_t i = 0; i < c->count; i++) {
    struct fw_chunk *k = &c->chunk[i];
    if (!k->places || k->live == k->used || ((int)i != anew && k->live > k->used - k->used/4)) continue;
    if (!k->live) { end(c, k); continue; }
    id<MTLBuffer> places = [c->device newBufferWithLength:k->room*(NSUInteger)CORNERS options:MTLResourceStorageModePrivate];
    if (!places) continue; /* It stays as it is, with holes. */
    uint32_t used = 0;
    for (uint32_t n = 0; n < store->placed; n++) { /* in the order of their triangles, which stays */
      struct fw_thing *t = &store->thing[store->order[n]];
      if (t->state != FW_THING_SOLID || t->chunk != i) continue;
      [blit copyFromBuffer:k->places sourceOffset:t->first*(NSUInteger)CORNERS toBuffer:places destinationOffset:used*(NSUInteger)CORNERS size:t->triangles*(NSUInteger)CORNERS];
      t->first = used;
      used += t->triangles;
    }
    [k->places release];
    k->places = places;
    c->total -= k->used - used;
    k->used = k->live = used;
    k->dirty = k->stale = 1; /* The numbers of its triangles have changed as well. */
  }
}

void fw_chunks_build(struct fw_chunks *c, id<MTLCommandBuffer> cmdbuf, uint32_t frame) {
  id<MTLAccelerationStructureCommandEncoder> e = nil;
  uint32_t triangles = 0;
  for (int round = 0; round < 2; round++) for (uint32_t i = 0; i < c->count; i++) {
    struct fw_chunk *k = &c->chunk[i];
    if (!k->dirty || (!round && !k->stale) || k->scratch > c->scratch.length || (triangles && triangles + k->used > BUILD)) continue;
    if (!k->stale && k->built && k->used < k->room*3/4 && frame % 8) continue;
    if (e) [e endEncoding]; /* they share the scratch memory */
    e = [cmdbuf accelerationStructureCommandEncoder];
    [e buildAccelerationStructure:k->structure descriptor:describe(k->places, k->used) scratchBuffer:c->scratch scratchBufferOffset:0];
    k->built = k->used;
    k->dirty = k->stale = 0;
    triangles += k->used;
  }
  [e endEncoding];
}

void fw_chunks_publish(const struct fw_chunks *c, FWSceneTracer *tracer, float metre, const float anchor[3]) {
  struct fw_tracer_scenery list[FW_CHUNKS];
  uint32_t n = 0;
  for (uint32_t i = 0; i < c->count; i++) if (c->chunk[i].built && !c->chunk[i].stale)
    list[n++] = (struct fw_tracer_scenery){.structure = c->chunk[i].structure, .world = {metre, 0, 0, 0, metre, 0, 0, 0, metre, anchor[0], anchor[1], anchor[2]}, .user = i};
  fw_tracer_scenery(tracer, list, n);
}

void fw_chunks_clear(struct fw_chunks *c) {
  for (uint32_t i = 0; i < c->count; i++) end(c, &c->chunk[i]);
  [c->scratch release];
  c->scratch = nil;
  c->count = c->total = 0;
}
