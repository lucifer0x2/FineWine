/* scenery_store.c on made-up boxes. things CASE prints what it says. */
#include "scenery_store.h"
#include <stdio.h>
#include <string.h>

static struct fw_scenery_store s;
static uint32_t thing = 99;
static int look(uint64_t key, float x, uint32_t frame, uint32_t pixels) {
  const struct fw_scenery_sight l = {key, key + 500000, {x, 0, 5}, {x+1, 1, 6}, 5, 12, pixels}; /* the mesh has another number than the key */
  return fw_scenery_look(&s, &l, frame, &thing);
}
static int judge(uint32_t chunk, float hit, float there, int frames) { /* until something is withdrawn */
  struct fw_scenery_ray rays[128];
  for (int i = 0; i < 128; i++) rays[i] = (struct fw_scenery_ray){i < 40 ? chunk : ~0u, 3, hit, i < 40 ? there : 0};
  int same = 1;
  for (int f = 0; f < frames && same; f++) same = fw_scenery_judge(&s, rays, 128);
  return same;
}
static int count(uint32_t state) { int n = 0; for (uint32_t i = 0; i < s.used; i++) n += s.thing[i].state == state; return n; }

int main(int n, char **args) {
  const char *name = n > 1 ? args[1] : "";
  if (!strcmp(name, "stays")) { const int a = look(7, 1, 0, 100), b = look(7, 1, 5, 100), c = look(7, 1, 20, 100), d = look(7, 1, 40, 0); printf("%d %d %d %d\n", a, b, c, d); }
  if (!strcmp(name, "twins")) { const int a = look(7, 1, 0, 100), b = look(7, 4, 0, 100), c = look(7, 4, 20, 100), d = look(7, 1, 20, 100); printf("%d %d %d %d\n", a, b, c, d); }
  if (!strcmp(name, "hidden")) { /* it stands still for ten minutes, but the picture never shows it; then it does */
    int kept = 0;
    for (uint32_t f = 0; f < 36000; f += 40) kept += look(7, 1, f, f % 400 ? 0 : 20) != FW_LOOK_NOTHING;
    printf("%d %d\n", kept, look(7, 1, 36040, 100));
  }
  if (!strcmp(name, "small")) { const struct fw_scenery_sight hat = {7, 8, {1, 0, 5}, {1.4f, .3f, 5.4f}, 5, 12, 100}; fw_scenery_look(&s, &hat, 0, &thing); printf("%d\n", fw_scenery_look(&s, &hat, 20, &thing)); }
  if (!strcmp(name, "moves")) { int kept = 0; for (uint32_t f = 0; f < 200; f += 10) kept += look(7, 1 + f*.005f, f, 100); printf("%d\n", kept); }
  if (!strcmp(name, "rests")) { look(7, 1, 0, 100); look(7, 1.1f, 10, 100); const int soon = look(7, 1.1f, 40, 100) + look(7, 1.1f, 60, 100); look(7, 1.1f, 2000, 100); printf("%d %d\n", soon, look(7, 1.1f, 2020, 100)); }
  if (!strcmp(name, "forget")) { /* a character that stood still at first, in 100 places */
    for (int i = 0; i < 100; i++) look(7, 3*i, 0, 100), look(7, 3*i, 20, 100);
    look(8, 1, 0, 100), look(8, 1, 20, 100);
    fw_scenery_forget(&s, 500007);
    printf("%d %d %d\n", count(FW_THING_GONE), count(FW_THING_SOLID), look(7, 1, 30, 100) + look(7, 1, 5000, 100) + look(7, 1, 5020, 100));
  }
  if (!strcmp(name, "find")) { /* 300 things in 3 chunks with holes, some leave; every triangle against a look through all of them */
    int wrong = 0;
    for (uint32_t i = 0; i < 300; i++) { look(1000 + i, 3.f*i, 0, 100); look(1000 + i, 3.f*i, 20, 100); fw_scenery_put(&s, thing, (i*7)%3, i*13 + (i%5 == 0)); }
    for (uint32_t i = 0; i < 300; i += 4) fw_scenery_free(&s, i);
    for (uint32_t c = 0; c < 4; c++) for (uint32_t t = 0; t < 4000; t++) {
      int plain = -1;
      for (uint32_t i = 0; i < s.used; i++) if (s.thing[i].state == FW_THING_SOLID && s.thing[i].chunk == c && t - s.thing[i].first < s.thing[i].triangles) plain = (int)i;
      wrong += plain != fw_scenery_find(&s, c, t);
    }
    printf("%d %u\n", wrong, s.placed);
  }
  if (!strcmp(name, "full")) { /* ten minutes of things that are seen once: carried, thrown, passed by. Then a wall */
    int first = -1;
    for (uint32_t f = 0; f < 36000; f += 2) { look(100 + f, f*.01f, f, 100); if (first < 0 && s.used == FW_SCENERY_THINGS) first = (int)f; }
    const int full = (int)s.used;
    look(7, 1, 36000, 100);
    const int wall = look(7, 1, 36020, 100);
    fw_scenery_age(&s, 40000);
    printf("%d %d %d %u\n", first >= 0, full, wall, s.used);
  }
  if (!strcmp(name, "late")) { /* the sighting of frame 82 is read before that of 81, and one of frame 60 after both */
    const int a = look(7, 1, 82, 100), b = look(7, 1, 81, 100), c = look(7, 1, 60, 100), d = look(7, 1, 93, 100), e = look(7, 1, 94, 100);
    printf("%d %d %d %d %d\n", a, b, c, d, e);
  }
  if (!strcmp(name, "solid")) { /* a walk past 9,000 solid things, 10 cm apart along the way, each seen while it is within 20 m */
    enum { ALL = 9000 };
    int late = 0, near = 0;
    uint32_t chunk = 0, in_it = 0;
    for (uint32_t f = 0; f < ALL*2 + 800; f++) { /* the eye is at f*.05 m, so every second frame a new one comes, with 85 a chunk */
      const float eye[3] = {f*.05f, 1, 5};
      int full = 0;
      for (int again = 0; again < 2; again++) { /* it is looked at when it comes and 20 frames later, then every 300 */
        const int i = (int)(f/2) - 10*again;
        if (f % 2 || i < 0 || i >= ALL) continue;
        const int what = look(100 + (uint64_t)i, i*.1f + 10, f, 100);
        if (what == FW_LOOK_KEEP) { if (in_it++ == 85) in_it = 0, chunk = (chunk + 1) % FW_CHUNKS; fw_scenery_put(&s, thing, chunk, f*12); }
        full |= what == FW_LOOK_FULL;
        if (again && f > 12000) late += what != FW_LOOK_KEEP;
      }
      if (full) fw_scenery_yield(&s, f, eye);
      for (uint32_t i = s.used; i--;) if (s.thing[i].state == FW_THING_GONE) { near += eye[0] - s.thing[i].high[0] < 30; fw_scenery_free(&s, i); }
    }
    printf("%d %d %d\n", late, near, count(FW_THING_SOLID) > 2000);
  }
  if (!strcmp(name, "near")) { /* 200 solid things that nobody has seen for a minute: which part gives way with the eye beside them, and 60 m away */
    for (int i = 0; i < 200; i++) { look(100 + (uint64_t)i, i*.1f, 0, 100); look(100 + (uint64_t)i, i*.1f, 20, 100); fw_scenery_put(&s, thing, (uint32_t)i/100, (uint32_t)i*12); }
    const float here[3] = {10, 1, 5}, there[3] = {80, 1, 5};
    const int a = fw_scenery_yield(&s, 3600, here), none = count(FW_THING_GONE), early = fw_scenery_yield(&s, 600, there), b = fw_scenery_yield(&s, 3600, there);
    printf("%d %d %d %d %d\n", a, none, early, b >= 0, count(FW_THING_GONE));
  }
  if (!strcmp(name, "gone") || !strcmp(name, "there") || !strcmp(name, "covered") || !strcmp(name, "skin") || !strcmp(name, "elsewhere")) {
    look(7, 1, 0, 100);
    look(7, 1, 20, 100);
    fw_scenery_put(&s, thing, 2, 0);
    const float there = !strcmp(name, "there") ? 5.01f : !strcmp(name, "covered") ? 3 : !strcmp(name, "skin") ? -5.01f : 9;
    if (!strcmp(name, "elsewhere")) printf("%d\n", judge(9, 5, 9, 40)); /* nothing fits: more frames than one thing needs */
    else { judge(2, 5, there, 3); printf("%d %d\n", count(FW_THING_GONE), fw_scenery_find(&s, 2, 3)); }
  }
  return 0;
}
