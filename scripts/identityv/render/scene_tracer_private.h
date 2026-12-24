/* What scene_tracer.c and scene_bodies.c share. Nobody else includes it, scene_tracer.h is for the others. */
#ifndef FINEWINE_SCENE_TRACER_PRIVATE_H
#define FINEWINE_SCENE_TRACER_PRIVATE_H
#import <Foundation/Foundation.h>
#include <os/lock.h>
#include <stdatomic.h>
#include "../scene_tracer.h"

enum { FW_TRACER_PARTS = 8 };

struct fw_bodies { /* scene_bodies.c: the characters of a frame as triangles */
  id<MTLRenderPipelineState> seen, unseen;
  id<MTLComputePipelineState> edges, middle, share_of, place;
  id<MTLBuffer> small, shown, places, share, sun, scratch; /* small: what is counted for each caster, and what is kept of it */
  id<MTLTexture> who;
  id<MTLAccelerationStructure> structure;
  uint32_t triangles;                          /* room for so many */
  uint32_t ids[FW_TRACER_CASTERS], count, half; /* whom the last frame had, and which half of the kept numbers is its */
};

struct fw_part { /* something of another file, see fw_tracer_part */
  id object;
  uint32_t generation; /* new with every drop, so that what was being made for an older one is thrown away */
  int state;           /* 0 nobody asked, 1 it is being made, 2 done */
};

@interface FWSceneTracer : NSObject {
@public
  id<MTLDevice> device;
  id<MTLLibrary> library;
  _Atomic int state; /* 0 while the pipelines compile and the first rays are traced, 1 ready, -1 not possible here */
  struct fw_bodies bodies;
  id<MTLAccelerationStructure> top;
  id<MTLBuffer> top_scratch;
  uint32_t instances; /* room for so many in `top` */
  uint32_t without;   /* frames since somebody asked for it */
  struct fw_tracer_scenery *scenery;
  uint32_t scenes;
  struct fw_traced frame;
  int traced; /* `frame` holds */
  os_unfair_lock lock; /* of `part` */
  struct fw_part part[FW_TRACER_PARTS];
}
@end

int fw_bodies_make(struct fw_bodies *b, id<MTLDevice> device, id<MTLLibrary> library); /* the pipelines */
void fw_bodies_free(struct fw_bodies *b);
/* Counts the triangles that will be in the structure. Below 0 if this frame cannot be traced. */
int fw_bodies_count(const struct fw_tracer_begin *f);
/* Memory for this frame. 0 if there is none. */
int fw_bodies_room(struct fw_bodies *b, id<MTLDevice> device, uint32_t triangles, NSUInteger w, NSUInteger h);
/* Marks the characters and makes the triangles, in t->bodies.places. The last encoder that reads the game's own things
 * updates the fences. Then the structure, if there are triangles. */
void fw_bodies_encode(FWSceneTracer *t, id<MTLCommandBuffer> cmdbuf, const struct fw_tracer_begin *f, uint32_t triangles);

#endif
