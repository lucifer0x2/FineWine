/* The scene of one frame for hardware rays, on the Mac side of DXMT's Metal bridge. scene_tracer.c makes it, once a frame
 * and once for all: the characters as triangles of this very frame, and scenery that another file has built and keeps.
 * The first half is for both sides of the bridge, the second half (Objective-C) for the files in unix/ that trace.
 *
 * Space of all rays: metres, in the directions of the game's world, seen from the camera: (place - eye)/metre. */
#ifndef FINEWINE_SCENE_TRACER_H
#define FINEWINE_SCENE_TRACER_H
#include <stdint.h>

/* `corners`: the most that one caster may have. A larger one is left out alone. */
enum { FW_TRACER_CASTERS = 127, FW_TRACER_TRIANGLES = 120000, FW_TRACER_CORNERS = 3*FW_TRACER_TRIANGLES, FW_TRACER_FENCES = 256 };

/* DXMT's textures and buffers are not tracked by Metal. Every encoder that touches one waits for `wait`, and the last one
 * of a call updates `update`. fw_fences() in SceneTracer.hpp fills this in for each call anew. */
struct fw_tracer_fences {
  uint32_t waits, updates;
  uint64_t wait[2*FW_TRACER_FENCES], update[FW_TRACER_FENCES];
};

/* A triangle list. `positions` are packed_float4 clip positions of this frame for the indices `first` to `first + vertices - 1`,
 * the one at the offset belongs to `first`. The game may have changed its index buffer since: a triangle with any other index
 * is left out. */
struct fw_tracer_caster {
  uint64_t positions, positions_offset;
  uint64_t index, index_offset;  /* index is 0 when the vertices are used in their order */
  uint32_t indices, first, vertices;
  uint32_t figure;               /* the same for all parts of one figure, 0 if nobody knows */
  uint32_t id;                   /* the same for the same thing in the next frame, 0 if nobody knows */
  uint16_t index_bytes;          /* 2 or 4 */
  uint8_t outline;               /* only the dark line around a figure: marked in `who`, but not in the structure */
  uint8_t drawn;                 /* the game draws the shadow that the sun makes of it */
};
/* Smaller pictures are no scene, and larger ones would take too much memory: then there is nothing to trace. */
enum { FW_TRACER_LEAST_WIDTH = 320, FW_TRACER_LEAST_HEIGHT = 180, FW_TRACER_MOST_PIXELS = 3840*2400 };

struct fw_tracer_begin {
  uint64_t color, depth;         /* the finished picture, and the depth of its scene, 0 near and 1 far */
  float camera[16];              /* SceneView */
  float sun[3], softness;        /* towards the light, unit length; tangent of half the angle under which it is seen */
  uint32_t casters, top;         /* top: somebody needs the structure with everything */
  uint32_t up;                   /* the axis of the world that points up, 0 to 2 */
  float rise;                    /* how much of a caster may come into sight in this frame, 0 to 1 */
  uint32_t fresh;                /* another scene, so nothing that was kept of the casters belongs to them */
  struct fw_tracer_caster caster[FW_TRACER_CASTERS];
  struct fw_tracer_fences fences;
};

struct fw_shadow_frame {
  float strength, contact, self; /* 0 to 1, share of the picture's light that a full shadow takes away */
  uint32_t rays, split;          /* rays: 1 to 4 for each pixel; split leaves the left half of the picture alone */
  struct fw_tracer_fences fences;
};

#ifdef __OBJC__
#import <Metal/Metal.h>
@class FWSceneTracer;

enum { FW_TRACER_BODIES = 1, FW_TRACER_SCENERY = 2 }; /* masks of the instances in `top` */

struct fw_tracer_constants { /* TraceFrame in Tracer.metal, for buffer(0) of every kernel */
  float right[3], a, up[3], b, forward[3], unit, sun[3], softness;
  uint32_t casters, triangles, scenery, linear;
};

/* What fw_tracer_begin has encoded. Good until the next one, in the same command buffer. Everything here except color and
 * depth is tracked by Metal, so no fence is needed for it. */
struct fw_traced {
  struct fw_tracer_constants constants;
  id<MTLTexture> color, depth;
  id<MTLTexture> who;                    /* R8Uint, size of depth: whose depth the picture has. 0 no character, 1 to 127 a body, 129 to 255
                                          * an outline. Fog or smoke may cover it all the same: ask `shown`. */
  id<MTLBuffer> shown;                   /* 256 floats, 0 to 1, for each value of `who`: how far this caster stands out in the color. 0 for 0. */
  id<MTLAccelerationStructure> bodies;   /* primitive structure of the characters; nil without one in this frame */
  id<MTLAccelerationStructure> top;      /* instance structure: bodies are instance 0 with mask 1 (left out when nil), then the
                                          * scenery in its order with mask 2 and its `user` as user_instance_id; nil if not asked for */
  id<MTLBuffer> places, share, sun;      /* of the bodies, by primitive_id: 3 packed_float3, and a float, 0 to 1, how much of its caster can
                                          * be seen: the share of its pixels, or of those of all parts of its figure within a metre,
                                          * that have the depth of the picture, times how far it stands out in the color. What has 0
                                          * has no triangles. `sun`: the same, but 0 where the game draws the sun's shadow of it. */
};

/* Scenery that another file has built. `world` takes the structure's space to the game's world, in the game's units: four
 * columns of three numbers. The tracer retains the structures. The list holds until the next call, from the next begin on. */
struct fw_tracer_scenery {
  id<MTLAccelerationStructure> structure;
  float world[12];
  uint32_t user;
};

FWSceneTracer *fw_tracer_create(id<MTLDevice> device, id<MTLLibrary> library); /* nil without hardware for rays, and while locked */
int fw_tracer_encode(FWSceneTracer *tracer, id<MTLCommandBuffer> cmdbuf, const struct fw_tracer_begin *frame);
const struct fw_traced *fw_tracer_frame(FWSceneTracer *tracer);                /* NULL if this frame has nothing to trace */
void fw_tracer_scenery(FWSceneTracer *tracer, const struct fw_tracer_scenery *list, uint32_t count);
void fw_tracer_use(FWSceneTracer *tracer, id<MTLComputeCommandEncoder> encoder); /* before a dispatch that traces `top` */

/* Something of a file that lives as long as the tracer, such as its pipelines and textures: made once by `make`, which gets
 * device and library, on a background thread. nil until it is ready, or if it returned nil. `slot` is 0 to 7, 0 is taken. */
id fw_tracer_part(FWSceneTracer *tracer, unsigned slot, id (*make)(id<MTLDevice> device, id<MTLLibrary> library));
int fw_tracer_failed(FWSceneTracer *tracer, unsigned slot); /* `make` has returned nil, so it stays nil until the next drop */
void fw_tracer_drop(FWSceneTracer *tracer, unsigned slot);  /* releases it, also when it is still being made. The next part makes it anew */

void fw_tracer_wait_compute(const struct fw_tracer_fences *fences, id<MTLComputeCommandEncoder> encoder);
void fw_tracer_wait_render(const struct fw_tracer_fences *fences, id<MTLRenderCommandEncoder> encoder);
void fw_tracer_update_render(const struct fw_tracer_fences *fences, id<MTLRenderCommandEncoder> encoder);
/* For measurements only: commits, and returns a new command buffer after each step. Without a name it returns the current one. */
extern id<MTLCommandBuffer> (^fw_tracer_step)(const char *finished);
#define FW_TRACER_STEP(name) if (fw_tracer_step) cmdbuf = fw_tracer_step(name)

int fw_shadow_encode(FWSceneTracer *tracer, id<MTLCommandBuffer> cmdbuf, const struct fw_shadow_frame *frame);
#endif
#endif
