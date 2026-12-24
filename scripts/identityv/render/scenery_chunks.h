/* The triangles of the static scenery in chunks, each with a structure for rays of its own. For scenery.c alone. */
#ifndef FINEWINE_SCENERY_CHUNKS_H
#define FINEWINE_SCENERY_CHUNKS_H
#import <Metal/Metal.h>
#include "scene_tracer.h"
#include "scenery_store.h"

struct fw_chunk {
  id<MTLBuffer> places;                   /* three packed_float3 for each triangle, metres from the anchor */
  id<MTLAccelerationStructure> structure;
  NSUInteger scratch;                     /* bytes that a build needs */
  uint32_t room, used, live;              /* triangles: that fit, that are taken, and that are still wanted */
  uint32_t built;                         /* the structure is that of so many triangles */
  int dirty, stale;                       /* has to be built again; its structure holds something withdrawn */
};
struct fw_chunks {
  id<MTLDevice> device;
  id<MTLBuffer> scratch;
  struct fw_chunk chunk[FW_CHUNKS];
  uint32_t count, total;                  /* total: triangles that are taken */
};

/* The chunk that takes so many triangles more, or -1. When memory runs out everything stays as it was. */
int fw_chunks_room(struct fw_chunks *chunks, uint32_t triangles);
void fw_chunks_add(struct fw_chunks *chunks, id<MTLBlitCommandEncoder> blit, int chunk, id<MTLBuffer> from, NSUInteger offset, struct fw_scenery_store *store, uint32_t thing);
/* From now on the structure of its chunk is not handed out until it is built again. */
void fw_chunks_drop(struct fw_chunks *chunks, id<MTLBlitCommandEncoder> blit, const struct fw_thing *thing);
/* Chunks of which a quarter is not wanted any more are written anew without it, and `anew` (or -1) whatever it has lost. */
void fw_chunks_compact(struct fw_chunks *chunks, id<MTLBlitCommandEncoder> blit, struct fw_scenery_store *store, int anew);
/* What has changed is built, what holds something withdrawn first, within a limit of triangles. Then the list goes to the tracer. */
void fw_chunks_build(struct fw_chunks *chunks, id<MTLCommandBuffer> cmdbuf, uint32_t frame);
void fw_chunks_publish(const struct fw_chunks *chunks, FWSceneTracer *tracer, float metre, const float anchor[3]);
void fw_chunks_clear(struct fw_chunks *chunks); /* releases everything; command buffers keep what they still use */
#endif
