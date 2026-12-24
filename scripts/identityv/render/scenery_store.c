/* A thing becomes solid when the same mesh is at the very same place some frames later and the picture shows it there. So
 * what is hidden never becomes solid, and what moves does not either. A solid thing leaves when the picture shows through
 * it: a pallet that was thrown over, a door, another scene. */
#include "../scenery_store.h"
#include <math.h>
#include <string.h>

/* Frames between the two sightings; how long a mover is left alone; pixels that prove a thing; frames until something that is
 * not proven is forgotten, and until something solid may give way: as long as it is drawn it is looked at every 300. */
enum { APART = 12, REST = 1800, PIXELS = 24, OLD = 1200, UNSEEN = 900, WAITS = 60 };
static const float FAR = 30; /* metres, from where on it may give way. No lamp reaches farther than 6.5 */
static const float SMALLEST = .5f; /* hats, weapons, bottles: too small to keep much light away, and characters carry such things */

static float off(const struct fw_thing *t, const float low[3], const float high[3]) { /* largest difference of the boxes */
  float most = 0;
  for (int k = 0; k < 3; k++) most = fmaxf(most, fmaxf(fabsf(t->low[k] - low[k]), fabsf(t->high[k] - high[k])));
  return most;
}
static float turned(const struct fw_thing *t, const float low[3], const float high[3]) { /* how far its middle has gone */
  float sum = 0;
  for (int k = 0; k < 3; k++) { const float d = (t->low[k] + t->high[k] - low[k] - high[k])*.5f; sum += d*d; }
  return sqrtf(sum);
}

/* How many of the placed ones begin at or before this triangle. */
static uint32_t until(const struct fw_scenery_store *s, uint32_t chunk, uint32_t triangle) {
  uint32_t low = 0, high = s->placed;
  while (low < high) {
    const uint32_t middle = (low + high)/2;
    const struct fw_thing *t = &s->thing[s->order[middle]];
    if (t->chunk < chunk || (t->chunk == chunk && t->first <= triangle)) low = middle + 1; else high = middle;
  }
  return low;
}
void fw_scenery_put(struct fw_scenery_store *s, uint32_t thing, uint32_t chunk, uint32_t first) {
  const uint32_t at = until(s, chunk, first);
  memmove(s->order + at + 1, s->order + at, (s->placed++ - at)*sizeof *s->order);
  s->order[at] = thing;
  s->thing[thing].chunk = chunk;
  s->thing[thing].first = first;
}

void fw_scenery_free(struct fw_scenery_store *s, uint32_t i) {
  const uint32_t at = until(s, s->thing[i].chunk, s->thing[i].first);
  if (at && s->order[at-1] == i) memmove(s->order + at - 1, s->order + at, (s->placed-- - at)*sizeof *s->order);
  s->key[i] = s->mesh[i] = 0;
  s->thing[i].state = FW_THING_FREE;
  while (s->used && s->thing[s->used-1].state == FW_THING_FREE) s->used--;
}
static void rest(struct fw_scenery_store *s, uint64_t key, uint32_t until) {
  if (s->movers < FW_SCENERY_MOVERS) s->mover[s->movers++] = (struct fw_mover){key, until};
  else s->mover[s->oldest++%FW_SCENERY_MOVERS] = (struct fw_mover){key, until};
}
/* A place for something new. When all are taken, what is not proven and is the longest ago gives way, unless it still waits for
 * its next look. For something solid see fw_scenery_yield. */
static int place(struct fw_scenery_store *s, int free, uint32_t frame) {
  int old = -1;
  if (free >= 0) return free;
  if (s->used < FW_SCENERY_THINGS) return (int)s->used++;
  for (uint32_t i = 0; i < s->used; i++) {
    const struct fw_thing *t = &s->thing[i];
    if (t->state == FW_THING_SEEN && (int32_t)(frame - t->last) > WAITS && (old < 0 || frame - t->last > frame - s->thing[old].last)) old = (int)i;
  }
  return old;
}

int fw_scenery_look(struct fw_scenery_store *s, const struct fw_scenery_sight *l, uint32_t frame, uint32_t *thing) {
  const float tolerance = .008f + .0006f*l->distance;
  int near = -1, free = -1;
  float size = 0;
  for (int k = 0; k < 3; k++) size = fmaxf(size, l->high[k] - l->low[k]);
  if (!(size >= SMALLEST && size < 2000) || !l->key) return FW_LOOK_NOTHING; /* a sky dome, or no numbers at all */
  for (uint32_t i = 0; i < s->movers; i++) if (s->mover[i].key == l->key || s->mover[i].key == l->mesh) {
    if ((int32_t)(frame - s->mover[i].until) < 0) return FW_LOOK_NOTHING;
    s->mover[i--] = s->mover[--s->movers];
  }
  for (uint32_t i = 0; i < s->used; i++) {
    struct fw_thing *t = &s->thing[i];
    if (!s->key[i]) { if (free < 0) free = (int)i; continue; }
    if (s->key[i] != l->key || t->triangles != l->triangles || t->state == FW_THING_GONE) continue;
    if (off(t, l->low, l->high) <= tolerance) {
      if ((int32_t)(frame - t->last) < 0) return FW_LOOK_NOTHING;
      t->last = frame;
      *thing = i;
      if (t->state == FW_THING_SOLID) return FW_LOOK_KNOWN;
      if (frame - t->since < APART || l->pixels < PIXELS) return FW_LOOK_NOTHING;
      t->state = FW_THING_SOLID;
      t->present = t->absent = 0;
      return FW_LOOK_KEEP;
    }
    if (t->state == FW_THING_SEEN && t->last != frame && turned(t, l->low, l->high) < .6f) near = (int)i;
  }
  if (near >= 0) { /* It was a little beside at the last look, so it moves. */
    fw_scenery_free(s, (uint32_t)near);
    rest(s, l->key, frame + REST);
    return FW_LOOK_NOTHING;
  }
  const int i = place(s, free, frame);
  if (i < 0) return FW_LOOK_FULL;
  struct fw_thing *t = &s->thing[i];
  memset(t, 0, sizeof *t);
  s->key[i] = l->key;
  s->mesh[i] = l->mesh;
  memcpy(t->low, l->low, sizeof t->low);
  memcpy(t->high, l->high, sizeof t->high);
  t->triangles = l->triangles;
  t->state = FW_THING_SEEN;
  t->since = t->last = frame;
  return FW_LOOK_NOTHING;
}

void fw_scenery_forget(struct fw_scenery_store *s, uint64_t mesh) {
  for (uint32_t i = s->used; i--;) {
    if (s->mesh[i] != mesh) continue;
    if (s->thing[i].state == FW_THING_SOLID) s->thing[i].state = FW_THING_GONE;
    else if (s->thing[i].state == FW_THING_SEEN) fw_scenery_free(s, i);
  }
  for (uint32_t i = 0; i < s->movers; i++) if (s->mover[i].key == mesh) { s->mover[i].until = 0x7fffffff; return; }
  rest(s, mesh, 0x7fffffff);
}

int fw_scenery_yield(struct fw_scenery_store *s, uint32_t frame, const float eye[3]) {
  uint32_t spare[FW_CHUNKS] = {0};
  int most = -1;
  for (int turn = 0; turn < 2; turn++) for (uint32_t k = 0; k < s->placed; k++) {
    struct fw_thing *t = &s->thing[s->order[k]];
    float away = 0;
    for (int a = 0; a < 3; a++) away = fmaxf(away, fmaxf(t->low[a] - eye[a], eye[a] - t->high[a]));
    if (t->state != FW_THING_SOLID || t->chunk >= FW_CHUNKS || away < FAR || (int32_t)(frame - t->last) < UNSEEN) continue;
    if (turn) { if ((int)t->chunk == most) t->state = FW_THING_GONE; }
    else if ((spare[t->chunk] += t->triangles) && (most < 0 || spare[t->chunk] > spare[most])) most = (int)t->chunk;
  }
  return most;
}

void fw_scenery_age(struct fw_scenery_store *s, uint32_t frame) {
  for (uint32_t i = s->used; i--;) if (s->thing[i].state == FW_THING_SEEN && frame - s->thing[i].last > OLD) fw_scenery_free(s, i);
}

int fw_scenery_find(const struct fw_scenery_store *s, uint32_t chunk, uint32_t triangle) {
  const uint32_t at = until(s, chunk, triangle);
  if (!at) return -1;
  const struct fw_thing *t = &s->thing[s->order[at-1]];
  return t->state == FW_THING_SOLID && t->chunk == chunk && triangle - t->first < t->triangles ? (int)s->order[at-1] : -1;
}

static void doubt(struct fw_thing *t) {
  if (t->absent >= 5 && t->absent > 1.5f*t->present) t->state = FW_THING_GONE;
}

int fw_scenery_judge(struct fw_scenery_store *s, const struct fw_scenery_ray *rays, uint32_t count) {
  uint32_t fits = 0, all = 0, through = 0;
  for (uint32_t i = 0; i < count; i++) {
    const struct fw_scenery_ray *r = &rays[i];
    if (r->there < 0) { /* No scenery lies on the skin of a character. What does is a copy of the character itself. */
      const int k = r->chunk < ~1u && fabsf(r->there + r->hit) < .02f + .002f*r->hit ? fw_scenery_find(s, r->chunk, r->triangle) : -1;
      if (k >= 0) s->thing[k].absent += 2, doubt(&s->thing[k]);
      continue;
    }
    const float there = r->there > 0 ? r->there : 1e6f;
    if (r->chunk == ~0u) { /* The sky behind nothing says nothing. Something that no ray meets: leaves, movers, not captured yet. */
      if (r->there > 0 && r->there < 60) all++;
      continue;
    }
    if (r->hit > 60) continue;
    all++;
    const float slack = .06f + .012f*r->hit;
    const int same = fabsf(there - r->hit) < slack;
    fits += same;
    if (r->chunk == ~1u) continue;
    const int absent = there > r->hit + .15f + .03f*r->hit;
    through += absent;
    if (!same && !absent) continue; /* something stands before it */
    const int k = fw_scenery_find(s, r->chunk, r->triangle);
    if (k < 0) continue;
    if (absent) s->thing[k].absent++; else s->thing[k].present++;
    doubt(&s->thing[k]);
  }
  for (uint32_t i = 0; i < s->used; i++) s->thing[i].present *= .97f, s->thing[i].absent *= .97f;
  if (all >= count/16) {
    const float now = (float)fits/all;
    s->agree += (now - s->agree)*(now < s->agree ? .15f : .08f);
    s->strange = through > all/2 ? s->strange + 1 : 0;
  }
  return s->strange < 12;
}
