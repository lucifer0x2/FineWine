/* Which static things of the scene are known, where they are and whether they are still there. Pure C, no Metal, so that a
 * host test can run it. scenery.c keeps their triangles. All lengths in metres from an anchor that never moves. */
#ifndef FINEWINE_SCENERY_STORE_H
#define FINEWINE_SCENERY_STORE_H
#include <stdint.h>

enum { FW_SCENERY_THINGS = 4096, FW_SCENERY_MOVERS = 256, FW_CHUNKS = 48 };
/* SEEN: known, but nothing is traced yet. SOLID: its triangles are kept. GONE: withdrawn, scenery.c still has to take its
 * triangles out and calls fw_scenery_free then. */
enum { FW_THING_FREE, FW_THING_SEEN, FW_THING_SOLID, FW_THING_GONE };

struct fw_thing {
  float low[3], high[3];
  uint32_t triangles, state;
  uint32_t chunk, first;      /* where its triangles are */
  uint32_t since, last;       /* number of the frame of the first and of the last sighting */
  float present, absent;      /* rays that agree with the picture, and rays that say it is gone */
};
struct fw_mover { uint64_t key; uint32_t until; }; /* a key, or a mesh that belongs to characters */
struct fw_scenery_store {
  uint64_t key[FW_SCENERY_THINGS]; /* of each thing: the mesh and everything else that tells it from others. Two crates share it, but not their place */
  uint64_t mesh[FW_SCENERY_THINGS]; /* its buffers and range alone, whatever shader draws them */
  struct fw_thing thing[FW_SCENERY_THINGS];
  uint32_t used;              /* no thing in use behind it */
  uint32_t order[FW_SCENERY_THINGS], placed; /* those with triangles, by chunk and first triangle */
  struct fw_mover mover[FW_SCENERY_MOVERS]; /* doors, wheels, carousels: left alone for a while. The oldest gives way */
  uint32_t movers, oldest;
  float agree;                /* 0 to 1: share of the picture that the stored scenery and the characters explain */
  uint32_t strange;           /* frames in a row in which almost nothing agrees */
};

struct fw_scenery_sight {     /* one draw, as the GPU has measured it */
  uint64_t key, mesh;
  float low[3], high[3], distance;
  uint32_t triangles, pixels; /* pixels: where the picture shows this very surface */
};
/* KNOWN: it is solid already. KEEP: it has just become solid, its triangles are wanted. FULL: there is no place for it */
enum { FW_LOOK_NOTHING, FW_LOOK_KNOWN, FW_LOOK_KEEP, FW_LOOK_FULL };
/* Sightings come in the order of their frames. One that is older than the last of its thing says nothing. */
int fw_scenery_look(struct fw_scenery_store *store, const struct fw_scenery_sight *sight, uint32_t frame, uint32_t *thing);
/* It is no scenery: everything made of this mesh goes, and nothing of it comes again. */
void fw_scenery_forget(struct fw_scenery_store *store, uint64_t mesh);
/* Its triangles are in this chunk from now on. Later changes of `first` must keep the order within the chunk. */
void fw_scenery_put(struct fw_scenery_store *store, uint32_t thing, uint32_t chunk, uint32_t first);
void fw_scenery_free(struct fw_scenery_store *store, uint32_t thing);
/* There is no place left: what is far from the eye and has not been seen for a while gives way, in the chunk that has the most
 * of it. Returns that chunk, or -1. */
int fw_scenery_yield(struct fw_scenery_store *store, uint32_t frame, const float eye[3]);
void fw_scenery_age(struct fw_scenery_store *store, uint32_t frame); /* now and then: what was never proven is forgotten */
/* The thing whose triangle a ray hit, or -1. */
int fw_scenery_find(const struct fw_scenery_store *store, uint32_t chunk, uint32_t triangle);

/* chunk ~0: nothing hit, ~1: a character. there: distance in the picture, 0 the sky, below 0 a character at that distance */
struct fw_scenery_ray { uint32_t chunk, triangle; float hit, there; };
/* Rays from the camera through the picture. Marks what must be gone. 0 if nothing fits any more: this is another place. */
int fw_scenery_judge(struct fw_scenery_store *store, const struct fw_scenery_ray *rays, uint32_t count);
#endif
