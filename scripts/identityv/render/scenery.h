/* Static scenery as triangles for hardware rays: what the Windows side of DXMT hands to scenery.c once a frame, before the
 * frame's structures are made (scene_tracer.h). */
#ifndef FINEWINE_SCENERY_H
#define FINEWINE_SCENERY_H
#include <stdint.h>
#include "scene_tracer.h"

/* Share of the picture. As long as less of it is explained no effect runs, from FW_SCENERY_FULL on they have their whole strength.
 * Close together, so that nobody pays for effects that are too faint to be seen. */
#define FW_SCENERY_LEAST .25f
#define FW_SCENERY_FULL .45f
enum { FW_SCENERY_DRAWS = 48, FW_SCENERY_FORGETS = 32, FW_SCENERY_TRIANGLES = 100000 }; /* looked at in one frame */

struct fw_scenery_draw {         /* a triangle list */
  uint64_t positions, positions_offset; /* packed_float4 clip positions. The one there belongs to index `first` */
  uint64_t index, index_offset;  /* index is 0 when the vertices are used in their order */
  uint64_t key, mesh;            /* the mesh with its shader, the same in every frame, and the mesh alone */
  uint64_t thing;                /* DXMT's own name for it, comes back in `settled` */
  uint32_t indices, index_bytes;
  uint32_t first, vertices;      /* the captured range. Whatever index lies outside, the whole draw is not taken */
};
/* DXMT counts its command buffers. What this frame writes is read when `done` has come to its `seq`, and only then it is known
 * whether something has failed. So `done` has to be asked for before `failed`. */
struct fw_queue { uint64_t seq, done, failed; }; /* this one, the last that has ended, the last that has ended with an error (0: none) */
struct fw_scenery_frame {
  uint64_t depth;                /* of the scene, 0 near and 1 far */
  float camera[16];              /* SceneView, of this very frame. With metre = 0 there is none: then only `forget` counts, and nothing is there to be traced */
  struct fw_queue queue;
  uint32_t generation;           /* another number: another place or time, everything is thrown away */
  uint32_t draws, forgets;
  uint32_t forget_all;           /* throw everything away, because DXMT has lost count of what it wants to take back */
  uint64_t forget[FW_SCENERY_FORGETS]; /* meshes that are no scenery after all, but parts of characters */
  /* Back to DXMT. `forgotten`: whether `forget` and `forget_all` were carried out, for good. */
  uint32_t forgotten, cleared, solid, triangles, settles;
  float agree;                   /* share of the picture that the structures explain */
  uint64_t settled[FW_SCENERY_DRAWS]; /* things that are solid now and need no more looks for a while */
  struct fw_scenery_draw draw[FW_SCENERY_DRAWS];
  struct fw_tracer_fences fences;
};

#ifdef __OBJC__
/* Call it before fw_tracer_encode, in every frame in which that may trace: 1 when the draws were taken and the fences updated, 0
 * when not, below 0 when it never will. Whatever it returns, the tracer has the scenery of this very call and nothing older.
 * Without a frame it gives back everything, and the tracer has none. */
int fw_scenery_encode(FWSceneTracer *tracer, id<MTLCommandBuffer> cmdbuf, struct fw_scenery_frame *frame);
/* After fw_tracer_encode, in an encoder that has waited for the fences: compares the structures with the picture. What
 * comes out counts in the frames to come: fw_scenery_agree, 0 to 1. */
void fw_scenery_check(FWSceneTracer *tracer, id<MTLComputeCommandEncoder> encoder);
float fw_scenery_agree(FWSceneTracer *tracer);
/* Another number after each time everything was thrown away, 0 without scenery. What was seen before belongs to another place. */
uint32_t fw_scenery_world(FWSceneTracer *tracer);
#endif
#endif
