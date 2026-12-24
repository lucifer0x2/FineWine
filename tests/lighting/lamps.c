/* A made-up yard for lamp_finder.c: spheres that shine, seen by a camera that walks. lamps CASE GLOW prints for each lamp in the
 * store: x y z size share red, and `lit N`. */
#include "lamp_finder.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 1663, H = 1043, TW = (W+15)/16, TH = (H+15)/16 };
struct ball { float place[3], size, color[3], depth; }; /* depth: 0 its own, else the picture has this distance there, as behind a spark */
static struct fw_lamp_tile tiles[TW*TH];

static void draw(const struct ball *b, int n, const struct fw_lamp_view *v, float dark) {
  for (int i = 0; i < TW*TH; i++) tiles[i] = (struct fw_lamp_tile){.nearest = 1e9f, .around = 64*dark, .dark = 64};
  for (int k = 0; k < n; k++) {
    float d[3], right = 0, up = 0, z = 0, rr = 0, uu = 0;
    for (int i = 0; i < 3; i++) {
      d[i] = b[k].place[i] - v->eye[i];
      z += d[i]*v->forward[i]; right += d[i]*v->right[i]; up += d[i]*v->up[i]; rr += v->right[i]*v->right[i]; uu += v->up[i]*v->up[i];
    }
    if (z < .3f) continue;
    const float cx = (right/rr/z*.5f + .5f)*W, cy = (.5f - up/uu/z*.5f)*H, r = b[k].size/z/sqrtf(uu)*.5f*H, seen = b[k].depth ? b[k].depth : z;
    for (int y = (int)(cy-r) & ~1; y <= cy+r; y += 2) for (int x = (int)(cx-r) & ~1; x <= cx+r; x += 2) {
      if (x < 0 || y < 0 || x >= W || y >= H || hypotf(x-cx, y-cy) > r) continue;
      struct fw_lamp_tile *t = &tiles[y/16*TW + x/16];
      const float nx = (x+.5f)/W*2 - 1, ny = 1 - (y+.5f)/H*2;
      for (int i = 0; i < 3; i++) t->place[i] += seen*(v->forward[i] + nx*v->right[i] + ny*v->up[i]);
      t->weight++; t->dark--; t->around -= dark;
      t->nearest = fminf(t->nearest, seen); t->farthest = fmaxf(t->farthest, seen);
      for (int i = 0; i < 3; i++) t->color[i] += b[k].color[i];
      t->tint++;
    }
  }
}

static struct fw_lamp_store store;

/* A walk past 40 lamps, so many metres apart: prints how many of them have shone while the camera was near, and how many are
 * known at the end, 7.5 times that distance behind the last. */
static int street(float apart) {
  int shone = 0;
  uint32_t order[FW_LAMPS];
  for (int f = 0; f < 40*120 + 900; f++) {
    const float z = f*apart/120;
    const struct fw_lamp_view v = {{0, 2, z}, {0, 0, 1}, {.83f, 0, 0}, {0, .52f, 0}, W, H, 100 + f/60., (uint32_t)f + 1};
    struct ball b[8];
    struct fw_lamp_check checks[FW_LAMPS];
    int n = 0;
    for (int i = 0; i < 40 && n < 8; i++) if (i*apart + 12 > z + 1) b[n++] = (struct ball){{3, 2.5f, i*apart + 12}, .15f, {1, .6f, .25f}, 0};
    draw(b, n, &v, .03f);
    for (int i = 0; i < FW_LAMPS; i++) {
      const float *p = store.lamp[i].place, there = p[2] - z;
      const int before = there > .5f && p[0]/there < .8f;
      checks[i] = (struct fw_lamp_check){before ? 25 : 0, before && there < 40 ? 25 : 0};
    }
    fw_lamps_learn(&store, &v, tiles, checks);
    fw_lamps_step(&store, &v, .5f, FW_LAMPS_LIT, order);
    if (f % 120 == 60 && f/120 < 40) for (int k = 0; k < FW_LAMPS; k++) {
      const struct fw_lamp *l = &store.lamp[k];
      if (l->alive && fabsf(l->place[2] - (f/120*apart + 12)) < .3f && l->share > .3f) { shone++; break; }
    }
  }
  int left = 0;
  for (int i = 0; i < FW_LAMPS; i++) left += store.lamp[i].alive;
  printf("%d %d\n", shone, left);
  return 0;
}

static void known(int i, float x, float y, float z, double seconds) { /* a lamp that has been believed for long */
  store.lamp[i] = (struct fw_lamp){.place = {x, y, z}, .home = {x, y, z}, .size = .15f, .color = {1, .7f, .4f}, .power = 1, .share = 1, .moved = 1, .first = seconds - 60, .last = seconds, .seen = seconds, .sightings = 100, .alive = 1};
}
/* 24 lamps 8 m apart, a camera that walks among them and looks round, for a minute; `glow` below 0: with a number that changes as
 * `ease` does. Prints how often another one is chosen, the largest change of a lamp's light from frame to frame in %, how many
 * shine at most, and how many beyond 45 m do so 0.3 s after they are there. */
static int square(float glow) {
  uint32_t order[FW_LAMPS], most = 0, changes = 0, far = 0;
  float light[FW_LAMPS] = {0}, jump = 0;
  for (int i = 0; i < FW_LAMPS; i++) known(i, (i%6)*8.f, 2.5f, (i/6)*8.f, 100);
  for (int f = 0; f < 3600; f++) {
    const float t = f/60.f, a = 1.4f*sinf(t*.9f) + .4f*t;
    struct fw_lamp_view v = {{20 + 18*sinf(t*.21f), 2, 12 + 11*sinf(t*.17f)}, {sinf(a), 0, cosf(a)}, {.83f*cosf(a), 0, -.83f*sinf(a)}, {0, .52f, 0}, W, H, 100 + t, (uint32_t)f + 1};
    if (f >= 3540) v.eye[2] = 90; /* at the end far away from all of them */
    for (int i = 0; i < FW_LAMPS; i++) store.lamp[i].last = store.lamp[i].seen = v.seconds;
    const uint32_t n = fw_lamps_step(&store, &v, fabsf(glow), glow < 0 && f/90 % 2 ? 3 : FW_LAMPS_LIT, order);
    float now[FW_LAMPS] = {0};
    for (uint32_t k = 0; k < n; k++) now[order[k]] = store.lamp[order[k]].power*store.lamp[order[k]].share*store.lamp[order[k]].lit;
    for (int i = 0; i < FW_LAMPS; i++) {
      if (f) jump = fmaxf(jump, fabsf(now[i] - light[i])), changes += (now[i] > 0) != (light[i] > 0);
      light[i] = now[i];
      far += f >= 3560 && now[i] > 0;
    }
    if (n > most) most = n;
  }
  printf("%u %.0f %u %u\n", changes, jump*100, most, far);
  return 0;
}
/* All places are taken, the farthest lamp is 11 m away. One 12.8 m away, 10 along the view, must not push it out; one 9 m away does. */
static int places(void) {
  for (int turn = 0; turn < 2; turn++) {
    memset(&store, 0, sizeof store);
    for (int i = 0; i < FW_LAMPS; i++) known(i, i ? -1.f*i/4 : 0, 2, i ? -4 : -11, 100);
    const struct fw_lamp_view v = {{0, 2, 0}, {0, 0, 1}, {.83f, 0, 0}, {0, .52f, 0}, W, H, 100, 2};
    struct ball b = {{turn ? 2 : 7.9f, 2.5f, turn ? 8.7f : 10}, .15f, {1, .6f, .25f}, 0};
    struct fw_lamp_check checks[FW_LAMPS] = {{0}};
    draw(&b, 1, &v, .03f);
    fw_lamps_learn(&store, &v, tiles, checks);
    int there = 0, new = 0;
    for (int i = 0; i < FW_LAMPS; i++) there |= store.lamp[i].alive && store.lamp[i].place[2] == -11, new |= store.lamp[i].alive && store.lamp[i].place[2] > 5;
    printf("%d %d%c", there, new, turn ? '\n' : ' ');
  }
  return 0;
}

int main(int count, char **args) {
  const char *name = args[1];
  const float glow = count > 2 ? strtof(args[2], NULL) : .5f;
  struct ball b[2] = {{{1, 2.5f, 8}, .15f, {1, .6f, .25f}, 0}};
  int n = 1, frames = 90;
  float dark = .03f, walk = 1.5f;
  if (!strcmp(name, "spark")) b[0].depth = 20;      /* it hovers before a wall that is far away */
  if (!strcmp(name, "red")) b[0].color[1] = b[0].color[2] = .08f;
  if (!strcmp(name, "wall")) b[0].size = 2;         /* a large white thing */
  if (!strcmp(name, "day")) dark = .7f;             /* no contrast */
  if (!strcmp(name, "resting")) walk = 0;
  if (!strcmp(name, "brief")) frames = 5;
  if (!strcmp(name, "two")) b[1] = (struct ball){{-3, 1, 9}, .08f, {.9f, .9f, .9f}, 0}, n = 2;
  uint32_t order[FW_LAMPS], lit = 0;
  if (!strcmp(name, "street")) return street(20);
  if (!strcmp(name, "alley")) return street(1.6f);
  if (!strcmp(name, "square")) return square(glow);
  if (!strcmp(name, "places")) return places();
  for (int f = 0; f < frames; f++) {
    struct fw_lamp_view v = {{walk*f/60, 2, 0}, {0, 0, 1}, {.83f, 0, 0}, {0, .52f, 0}, W, H, 100 + f/60., (uint32_t)f + 1};
    struct fw_lamp_check checks[FW_LAMPS];
    const int off = !strcmp(name, "out") && f > 45, turned = !strcmp(name, "behind") && f > 45;
    if (turned) v.forward[2] = -1, v.right[0] = -.83f;
    draw(b, off || turned ? 0 : n, &v, dark);
    for (int i = 0; i < FW_LAMPS; i++) { /* what the picture shows at the place of each known one */
      const struct fw_lamp *l = &store.lamp[i];
      checks[i] = (struct fw_lamp_check){turned ? 0 : 25, 0};
      for (int k = 0; k < n && !off && !turned; k++) {
        const float zl = l->place[2]-v.eye[2], zb = b[k].place[2]-v.eye[2];
        const float dx = (l->place[0]-v.eye[0])/zl - (b[k].place[0]-v.eye[0])/zb, dy = (l->place[1]-v.eye[1])/zl - (b[k].place[1]-v.eye[1])/zb;
        if (hypotf(dx, dy) < b[k].size/zb) checks[i].bright = 25;
      }
    }
    fw_lamps_learn(&store, &v, tiles, checks);
    lit = fw_lamps_step(&store, &v, glow, FW_LAMPS_LIT, order);
  }
  for (int i = 0; i < FW_LAMPS; i++) if (store.lamp[i].alive)
    printf("%.3f %.3f %.3f %.3f %.3f %.3f\n", store.lamp[i].place[0], store.lamp[i].place[1], store.lamp[i].place[2], store.lamp[i].size, store.lamp[i].share, store.lamp[i].red);
  printf("lit %u\n", lit);
  return 0;
}
