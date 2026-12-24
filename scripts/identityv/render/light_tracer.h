/* Reflections, lamp light and light shafts: what the Windows side of DXMT hands to light_tracer.c, once a frame, after
 * scene_tracer.c has made the frame's structures. Lengths are in metres unless a comment says otherwise. */
#ifndef FINEWINE_LIGHT_TRACER_H
#define FINEWINE_LIGHT_TRACER_H
#include <stdint.h>
#include "scene_tracer.h"
#include "scenery.h"

struct fw_light_frame {
  float wet, glow, haze;  /* strength of the three effects, 0 to 1. 0: that effect does not run and holds no texture */
  float metre;            /* the game's units in one metre */
  float eye[3];           /* the camera in the game's units */
  uint32_t up;            /* which axis of the game's world points up: 0, 1 or 2 */
  float sun[3], sunshine; /* towards the sun as it stands in the sky, not raised like the tracer's; 0 to 1, how sure it is */
  double seconds;         /* steady clock */
  struct fw_queue queue;
  uint32_t ease;          /* 0 to 3, SceneFacts: how much less than their best the effects have to do while frames come late */
  uint32_t split;         /* leaves the left half of the picture alone */
  struct fw_tracer_fences fences;
};

#ifdef __OBJC__
/* 1 when something was encoded and the fences updated, 0 when nothing was, below 0 when it never will be. After fw_scenery_encode
 * and fw_tracer_encode of the same frame. As long as the structures explain too little of the picture only the search for lamps
 * and the comparison run. When the scenery was thrown away, lamps and sky start anew as well, and that frame is left alone.
 * Without a frame it gives back everything that reflections, lamp light and shafts hold. */
int fw_light_encode(FWSceneTracer *tracer, id<MTLCommandBuffer> cmdbuf, const struct fw_light_frame *frame);
#endif
#endif
