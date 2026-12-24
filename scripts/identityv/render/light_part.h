/* Pipelines and memory of light_tracer.c, for that file alone. */
#ifndef FINEWINE_LIGHT_PART_H
#define FINEWINE_LIGHT_PART_H
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "lamp_finder.h"
#include "scene_tracer.h"

enum { L_BEGIN, L_BEHIND, L_CHAIN, L_SKY, L_SURFACE, L_REFLECT, L_SPREAD, L_FIND, L_CHECK, L_LAMP, L_FAINT, L_LAMP_SMOOTH, L_MARCH, L_MARCH_SMOOTH, L_KERNELS };
enum { T_CHAIN, T_PLACE, T_SURFACE, T_MIRROR, T_MIRROR2, T_BLUR, T_LAMP, T_LAMP2, T_SHAFT, T_SHAFT2, T_FAR, T_BEHIND, T_DEPTH, T_WHO, T_FAINT, L_TEXTURES };
enum { L_FORMATS = 4, L_RING = 4 };

struct light_constants { /* LightFrame in Lighting.metal */
  float eye[3], wet, up[3], glow, sunlight[3], haze, sun[3], trust, size[2];
  uint32_t lamps, split, ease;
  float beam, open;
  uint32_t fresh;
};
struct light_lit { float place[3], size, color[3], red; }; /* LampLit */

@interface FWLighting : NSObject {
@public
  id<MTLDevice> device;
  id<MTLComputePipelineState> compute[L_KERNELS];
  id<MTLRenderPipelineState> apply[L_FORMATS], apart; /* apart: see light_apart in Lighting.metal */
  id<MTLTexture> image[L_TEXTURES];
  id<MTLDepthStencilState> always;  /* writes every depth */
  id<MTLBuffer> sky, frame, used;  /* sky and frame: only the GPU knows what they hold */
  id<MTLBuffer> tiles[L_RING], checks[L_RING];
  struct fw_lamp_view view[L_RING]; /* the camera of the picture that a buffer of the ring describes */
  uint32_t born[L_RING];            /* its world, */
  uint64_t seq[L_RING];             /* and its command buffer. 0: free */
  unsigned next, pause;
  uint32_t world, number;           /* world: as fw_scenery_world */
  int fresh, runs;                  /* the sky has to be forgotten; enough of the picture is explained */
  struct fw_lamp_store lamps;
}
@end

FWLighting *light_part(FWSceneTracer *tracer);
/* Which pipeline fits this picture, or -1. */
int light_format(MTLPixelFormat format);
/* Textures of the effects that run, those of the others are released. 0 without enough memory, then nothing must be encoded that needs them. */
int light_room(FWLighting *t, NSUInteger width, NSUInteger height, id<MTLTexture> color, int mirror, int lamp, int shaft, int bodies);
/* The number of a free slot of the ring with its two buffers, or -1. */
int light_slot(FWLighting *t, NSUInteger tiles);
#endif
