/* Which lamps, fires and lit screens stand in the scene: found in the finished picture by the GPU (lamp_find in
 * LampLight.metal), judged and remembered here. Pure C, no Metal, so that a host test can run it. */
#ifndef FINEWINE_LAMP_FINDER_H
#define FINEWINE_LAMP_FINDER_H
#include <stdint.h>

enum { FW_LAMP_TILE = 16, FW_LAMPS = 24, FW_LAMPS_LIT = 8 };

struct fw_lamp_tile {      /* LampTile: 16x16 pixels of the scene, from every second pixel of every second row */
  float place[3], weight;  /* sum over its bright pixels: where they are, seen from the camera, and how many */
  float color[3], around;  /* linear light of the pixels that glow without being white, and mean light of the dark ones */
  float nearest, farthest, tint, dark; /* distance of the bright ones; weight of `color`; how many dark ones */
};
struct fw_lamp_check { uint32_t open, bright; }; /* of a known lamp: pixels where nothing stands before it, and how many of them still shine */

struct fw_lamp {
  float place[3], size;    /* in the game's world */
  float home[3], drift;    /* where it was seen first, and how far from there lately */
  float color[3], power;   /* brightest channel 1; power 1 is a street lamp of 15 cm */
  float share, red;        /* 0 to 1, comes in and goes out softly: how sure it is; red: how much it looks like a warning light */
  float lit;               /* 0 to 1, in 0.3 s: whether it is among those that are traced */
  float wander[3], moved;  /* how far the camera has gone since it was found: proves that its place is right */
  double first, last;      /* last: goes along while nobody can look, seen does not */
  double seen;
  uint32_t sightings, alive; /* alive 2: it goes out, and its place is free when it is dark */
  uint32_t born;           /* pictures up to this number were drawn before it was known */
};
struct fw_lamp_view { float eye[3], forward[3], right[3], up[3]; int32_t width, height; double seconds; uint32_t number; }; /* metres, as SceneView; number: goes on with every frame */
struct fw_lamp_store { struct fw_lamp lamp[FW_LAMPS]; double seconds, stepped; uint32_t number; }; /* the newest picture learned from, the newest frame */

/* A finished picture: its tiles, the checks of the lamps that were in the store when it was drawn, and its camera. */
void fw_lamps_learn(struct fw_lamp_store *store, const struct fw_lamp_view *view, const struct fw_lamp_tile *tiles, const struct fw_lamp_check *checks);
/* Every frame: fades, forgets, and chooses the `most` that matter for this camera, at most FW_LAMPS_LIT, none beyond 45 m.
 * Returns how many shine, their numbers in `order`: those, and the ones that were chosen lately and still go out. The light of
 * one is power*share*lit. `strength`: 0 to 1, the larger one of the effects. A red light is chosen only if it is near 1. */
uint32_t fw_lamps_step(struct fw_lamp_store *store, const struct fw_lamp_view *view, float strength, uint32_t most, uint32_t order[FW_LAMPS]);
#endif
