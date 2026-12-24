/* A lamp is a compact, very bright thing in dark surroundings that keeps its place in the world while the camera moves. That
 * last rule throws out what has no depth of its own: sparks, flames in front of the sky, a glint. They wander over what is
 * behind them. The interface is never seen here, because the picture is taken before it, and characters are masked out. */
#include "../lamp_finder.h"
#include <math.h>
#include <string.h>

enum { TILES_MOST = 256*160, CLUSTER_MOST = 200 };
static float dot3(const float *a, const float *b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; }
static float gap3(const float *a, const float *b) { const float d[3] = {a[0]-b[0], a[1]-b[1], a[2]-b[2]}; return sqrtf(dot3(d, d)); }
static float unit(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

struct cluster { float place[3], weight, color[3], tint, around, dark, nearest, farthest; int tiles, cut; };

/* Tiles that touch and lie at about the same distance. What shines behind them is their glow on the wall: 3, no lamp. */
static int gather(const struct fw_lamp_tile *tiles, uint8_t *done, int w, int h, int at, struct cluster *c) {
  static _Thread_local int stack[TILES_MOST]; /* each tile gets there once */
  int n = 0;
  memset(c, 0, sizeof *c);
  c->nearest = 1e9f;
  stack[n++] = at;
  done[at] = 1;
  while (n) {
    const int i = stack[--n], x = i%w, y = i/w;
    const struct fw_lamp_tile *t = tiles + i;
    for (int k = 0; k < 3; k++) c->place[k] += t->place[k];
    c->weight += t->weight;
    c->nearest = fminf(c->nearest, t->nearest);
    c->farthest = fmaxf(c->farthest, t->farthest);
    c->cut |= !x || !y || x == w-1 || y == h-1;
    c->tiles++;
    for (int v = y-1; v <= y+1; v++) for (int u = x-1; u <= x+1; u++) {
      if (u < 0 || v < 0 || u >= w || v >= h) continue;
      const int j = v*w + u;
      const struct fw_lamp_tile *m = tiles + j;
      for (int k = 0; k < 3; k++) c->color[k] += m->color[k]; /* the glow around it gives the color, the dark around it the contrast */
      c->tint += m->tint;
      c->around += m->around;
      c->dark += m->dark;
      if ((done[j] && done[j] != 3) || m->weight < 1) continue;
      if (fabsf(m->nearest - t->nearest) < .5f + .05f*t->nearest) done[j] = 1, stack[n++] = j;
      else if (m->nearest > t->nearest) done[j] = 3;
    }
  }
  return c->tiles <= CLUSTER_MOST;
}

void fw_lamps_learn(struct fw_lamp_store *s, const struct fw_lamp_view *v, const struct fw_lamp_tile *tiles, const struct fw_lamp_check *checks) {
  static _Thread_local uint8_t done[TILES_MOST];
  const int w = (v->width + FW_LAMP_TILE-1)/FW_LAMP_TILE, h = (v->height + FW_LAMP_TILE-1)/FW_LAMP_TILE;
  const float pixel = 2*sqrtf(dot3(v->up, v->up))/v->height; /* metres at one metre */
  int clusters = 0;
  if (w*h > TILES_MOST) return;
  for (int i = 0; i < FW_LAMPS; i++) { /* known ones */
    struct fw_lamp *l = s->lamp + i;
    if (l->alive != 1 || (int32_t)(v->number - l->born) <= 0) continue;
    if (checks[i].open && checks[i].bright*4 >= checks[i].open) {
      l->last = l->seen = v->seconds;
      l->sightings++;
      l->moved = fmaxf(l->moved, gap3(l->wander, v->eye));
    } else if (!checks[i].open) l->last += fmaxf(0, (float)(v->seconds - s->seconds)); /* hidden or outside: no news */
  }
  s->seconds = v->seconds;
  memset(done, 0, w*h);
  for (;;) { /* the nearest first */
    int i = -1;
    for (int k = 0; k < w*h; k++) if (!done[k] && tiles[k].weight >= 1 && (i < 0 || tiles[k].nearest < tiles[i].nearest)) i = k;
    if (i < 0 || ++clusters > 200) break;
    struct cluster c;
    if (!gather(tiles, done, w, h, i, &c) || c.weight < 3) continue;
    float place[3], size, bright, most, least;
    for (int k = 0; k < 3; k++) place[k] = c.place[k]/c.weight + v->eye[k];
    const float distance = (c.nearest + c.farthest)*.5f;
    size = sqrtf(c.weight*4/3.14159f)*pixel*distance; /* radius of a disk of that area */
    if (size < .02f || size > .9f || c.farthest - c.nearest > .6f + 2*size || gap3(place, v->eye) > 40) continue;
    if (c.dark < 8 || c.around/c.dark > .45f) continue; /* a white wall, a bright sky behind leaves */
    int known = -1, room = -1;
    float worst = gap3(place, v->eye); /* When all places are taken, the farthest or the longest unseen that does not shine gives way to a nearer one. */
    for (int k = 0; k < FW_LAMPS; k++) {
      const struct fw_lamp *l = s->lamp + k;
      const float rank = !l->alive ? 1e9f : l->lit > 0 ? 0 : gap3(l->place, v->eye) + 4*(float)(v->seconds - l->seen);
      if (l->alive == 1 && gap3(l->place, place) < .25f + size + l->size + .02f*distance) known = k;
      if (rank > worst) worst = rank, room = k;
    }
    if (known < 0 && room < 0) continue;
    float color[3];
    for (int k = 0; k < 3; k++) color[k] = c.tint > .5f ? c.color[k]/c.tint : 1;
    most = fmaxf(color[0], fmaxf(color[1], color[2]));
    if (!(most > 0)) continue;
    least = fminf(color[0], fminf(color[1], color[2]))/most;
    bright = unit((.75f - least)*4); /* how sure its color is. A white one counts as warm */
    const float warm[3] = {1, .74f, .44f};
    for (int k = 0; k < 3; k++) color[k] = warm[k] + (color[k]/most - warm[k])*bright;
    struct fw_lamp *l = s->lamp + (known < 0 ? room : known);
    if (known < 0) {
      memset(l, 0, sizeof *l);
      memcpy(l->place, place, sizeof place);
      memcpy(l->home, place, sizeof place);
      memcpy(l->color, color, sizeof color);
      memcpy(l->wander, v->eye, sizeof l->wander);
      l->size = size;
      l->first = l->last = l->seen = v->seconds;
      l->alive = 1;
      l->born = s->number;
    }
    if (c.cut && known >= 0) continue; /* only a part of it is in the picture */
    if ((l->drift = gap3(l->home, place)) > .15f + .5f*l->size + .02f*distance) { /* it wanders over what is behind it: a spark */
      l->alive = 2;
      continue;
    }
    /* The mean of the first sightings, later only a trace of each new one. The size only grows, because a part may be hidden. */
    const float step = 1.f/(2 + (l->sightings < 60 ? l->sightings : 60));
    for (int k = 0; k < 3; k++) {
      l->place[k] += (place[k] - l->place[k])*step;
      l->color[k] += (color[k] - l->color[k])*step;
    }
    l->size += (size - l->size)*(size > l->size ? step : step*.05f);
  }
  for (int i = 0; i < FW_LAMPS; i++) {
    struct fw_lamp *l = s->lamp + i;
    const float other = fmaxf(l->color[1], l->color[2]);
    l->red = unit((l->color[0] - 1.7f*other)*2.5f);
    l->power = fminf(1.8f, .25f + .75f*l->size/.15f);
  }
}

uint32_t fw_lamps_step(struct fw_lamp_store *s, const struct fw_lamp_view *v, float strength, uint32_t most, uint32_t order[FW_LAMPS]) {
  const float dt = (float)fmin(fmax(v->seconds - s->stepped, 0), .1);
  float worth[FW_LAMPS_LIT];
  uint32_t chosen[FW_LAMPS_LIT], n = 0, shine = 0;
  if (most > FW_LAMPS_LIT) most = FW_LAMPS_LIT;
  s->stepped = v->seconds;
  s->number = v->number;
  for (uint32_t i = 0; i < FW_LAMPS; i++) {
    struct fw_lamp *l = s->lamp + i;
    if (!l->alive) continue;
    const float away = gap3(l->place, v->eye);
    /* Seen often enough, and it kept its place while the camera moved. A spark goes about as far as the camera does. */
    const int sure = l->alive == 1 && l->sightings >= 6 && l->last - l->first > .15 && (l->moved > .3f || l->last - l->first > 1) && l->drift < .05f + .01f*away + .25f*l->moved;
    const float wanted = sure && v->seconds - l->last < .6 ? unit((45 - away)/7) : 0; /* dark before it is too far */
    l->share += (wanted - l->share)*(1 - expf(-dt/.3f));
    if (v->seconds - l->last > 3 || (!sure && v->seconds - l->last > .3) || (away > 45 && l->share < .01f)) l->alive = 2;
    if (l->alive == 2 && (l->share < .01f || l->lit <= 0)) { l->alive = 0; continue; }
    if (away > 45 || l->alive == 2 || l->share < .01f) continue;
    /* Near ones first, and those before the camera. One that shines already stays for a little less, so that two do not take turns. */
    const float to[3] = {l->place[0]-v->eye[0], l->place[1]-v->eye[1], l->place[2]-v->eye[2]}, before = unit((dot3(to, v->forward) + 6)/4);
    const float value = l->share*l->power/(3 + away)*(.2f + .8f*before)*(1 - l->red*unit((.9f - strength)*5))*(l->lit > 0 ? 1.25f : 1);
    if (value <= 0 || !most || (n == most && value <= worth[n-1])) continue;
    uint32_t k = n < most ? n++ : n-1;
    for (; k && worth[k-1] < value; k--) worth[k] = worth[k-1], chosen[k] = chosen[k-1];
    worth[k] = value;
    chosen[k] = i;
  }
  for (uint32_t i = 0; i < FW_LAMPS; i++) {
    struct fw_lamp *l = s->lamp + i;
    int among = 0;
    for (uint32_t k = 0; k < n; k++) among |= chosen[k] == i;
    l->lit = l->alive ? unit(l->lit + (among ? dt : -dt)/.3f) : 0;
    if (l->lit > 0) order[shine++] = i;
  }
  return shine;
}
