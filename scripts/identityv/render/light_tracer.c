/* Reflections, lamp light and light shafts by hardware rays, on the Mac side of DXMT's Metal bridge. Objective-C without ARC.
 * The kernels are in Lighting.metal, LampLight.metal and LightShafts.metal, memory and pipelines in light_part.c. All memory
 * is asked for before the first command: when some is missing the picture stays as it is, and no fence is left open. */
#include <math.h>
#include "../light_part.h"
#include "../light_tracer.h"
#include "../scenery.h"

#define PASS(e, k) [e setComputePipelineState:t->compute[k]]
#define RUN(e, w, h) [e dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)]
#define TEX(e, i, x) [e setTexture:(x) atIndex:i]

struct job { /* what the steps below share */
  FWSceneTracer *tracer;
  const struct fw_traced *scene;
  const struct fw_light_frame *f;
  struct light_constants c;
  struct light_lit chosen[FW_LAMPS];
  id<MTLTexture> depth, who; /* of the scene, or T_DEPTH and T_WHO: without the figures that the picture hardly shows */
  NSUInteger w, h, a, b;     /* size of the depth, and half of it */
};

/* A compute encoder with what all kernels want in the first two places. */
static id<MTLComputeCommandEncoder> begin(FWLighting *t, id<MTLCommandBuffer> cmdbuf, const struct job *j, int traces) {
  id<MTLComputeCommandEncoder> e = [cmdbuf computeCommandEncoder];
  fw_tracer_wait_compute(&j->f->fences, e);
  [e setBytes:&j->scene->constants length:sizeof(j->scene->constants) atIndex:0];
  [e setBuffer:t->frame offset:0 atIndex:1];
  if (!traces) return e;
  [e setAccelerationStructure:j->scene->top atBufferIndex:2];
  fw_tracer_use(j->tracer, e);
  [e setBytes:j->chosen length:sizeof(j->chosen) atIndex:3];
  [e setBuffer:j->scene->share offset:0 atIndex:5];
  return e;
}

/* What the GPU has found since the last frame goes into the store; the lamps that matter now come out. */
static uint32_t lamps(FWLighting *t, struct job *j, const struct fw_lamp_view *now, struct light_lit all[FW_LAMPS]) {
  static const uint32_t most[] = {FW_LAMPS_LIT, 6, 4, 3}; /* the strongest come first */
  uint32_t order[FW_LAMPS];
  for (unsigned k = 0; k < L_RING; k++) { /* the oldest first */
    const unsigned i = (t->next + k)%L_RING;
    if (!t->seq[i] || t->seq[i] > j->f->queue.done) continue;
    if (t->born[i] == t->world && t->view[i].width == now->width && t->view[i].height == now->height)
      fw_lamps_learn(&t->lamps, &t->view[i], t->tiles[i].contents, t->checks[i].contents);
    t->seq[i] = 0;
  }
  const uint32_t n = fw_lamps_step(&t->lamps, now, fmaxf(j->f->glow, j->f->haze), most[j->c.ease], order);
  for (int i = 0; i < FW_LAMPS; i++) {
    const struct fw_lamp *l = t->lamps.lamp + i;
    const float power = l->power*l->share*l->lit;
    all[i] = (struct light_lit){{l->place[0] - now->eye[0], l->place[1] - now->eye[1], l->place[2] - now->eye[2]}, l->alive ? l->size : 0,
        {l->color[0]*power, l->color[1]*power, l->color[2]*power}, l->red};
  }
  for (uint32_t i = 0; i < n; i++) j->chosen[i] = all[order[i]];
  return n;
}

/* The scene without the figures that the picture hardly shows. The next steps see this one. */
static void apart(FWLighting *t, id<MTLCommandBuffer> cmdbuf, struct job *j) {
  id<MTLComputeCommandEncoder> e = [cmdbuf computeCommandEncoder];
  fw_tracer_wait_compute(&j->f->fences, e);
  PASS(e, L_BEHIND);
  [e setBytes:&j->scene->constants length:sizeof(j->scene->constants) atIndex:0];
  [e setAccelerationStructure:j->scene->top atBufferIndex:2];
  fw_tracer_use(j->tracer, e);
  [e setBuffer:j->scene->shown offset:0 atIndex:6];
  TEX(e, 0, j->scene->depth); TEX(e, 1, j->scene->who); TEX(e, 2, t->image[T_BEHIND]);
  RUN(e, j->w, j->h);
  [e endEncoding];
  MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
  pass.colorAttachments[0].texture = t->image[T_WHO];
  pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
  pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  pass.depthAttachment.texture = t->image[T_DEPTH];
  pass.depthAttachment.loadAction = MTLLoadActionClear;
  pass.depthAttachment.storeAction = MTLStoreActionStore;
  id<MTLRenderCommandEncoder> draw = [cmdbuf renderCommandEncoderWithDescriptor:pass];
  fw_tracer_wait_render(&j->f->fences, draw);
  [draw setRenderPipelineState:t->apart];
  [draw setDepthStencilState:t->always];
  [draw setFragmentBuffer:j->scene->shown offset:0 atIndex:6];
  [draw setFragmentTexture:j->scene->depth atIndex:0];
  [draw setFragmentTexture:j->scene->who atIndex:1];
  [draw setFragmentTexture:t->image[T_BEHIND] atIndex:2];
  [draw drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
  [draw endEncoding];
  j->depth = t->image[T_DEPTH];
  j->who = t->image[T_WHO];
}

/* The search for lamps in this picture, for the frames to come. */
static void find(FWLighting *t, id<MTLComputeCommandEncoder> e, const struct job *j, int slot, const struct fw_lamp_view *view, const struct light_lit all[FW_LAMPS]) {
  [e setBytes:all length:FW_LAMPS*sizeof(*all) atIndex:2];
  [e setBuffer:t->checks[slot] offset:0 atIndex:3];
  TEX(e, 0, j->depth); TEX(e, 1, j->who); TEX(e, 2, j->scene->color);
  PASS(e, L_CHECK);
  [e dispatchThreads:MTLSizeMake(FW_LAMPS, 1, 1) threadsPerThreadgroup:MTLSizeMake(FW_LAMPS, 1, 1)];
  [e setBuffer:t->tiles[slot] offset:0 atIndex:2];
  PASS(e, L_FIND);
  RUN(e, (j->w + FW_LAMP_TILE-1)/FW_LAMP_TILE, (j->h + FW_LAMP_TILE-1)/FW_LAMP_TILE);
  t->view[slot] = *view;
  t->born[slot] = t->world;
  t->seq[slot] = j->f->queue.seq;
}

static void reflections(FWLighting *t, id<MTLCommandBuffer> cmdbuf, const struct job *j) {
  id<MTLTexture> *x = t->image;
  id<MTLBlitCommandEncoder> mips = [cmdbuf blitCommandEncoder];
  [mips generateMipmapsForTexture:x[T_CHAIN]];
  [mips endEncoding];
  id<MTLComputeCommandEncoder> e = begin(t, cmdbuf, j, 1);
  PASS(e, L_REFLECT);
  [e setBuffer:t->sky offset:0 atIndex:3];
  TEX(e, 0, j->depth); TEX(e, 1, x[T_SURFACE]); TEX(e, 2, x[T_CHAIN]); TEX(e, 3, x[T_MIRROR]); TEX(e, 4, x[T_BLUR]);
  RUN(e, j->a, (j->b + j->c.ease)/(j->c.ease + 1));
  PASS(e, L_SPREAD);
  for (int i = 0; i < 2; i++) {
    const uint32_t way[2] = {i, !i};
    [e setBytes:way length:8 atIndex:0];
    TEX(e, 0, x[i ? T_MIRROR2 : T_MIRROR]); TEX(e, 1, x[T_BLUR]); TEX(e, 2, x[i ? T_MIRROR : T_MIRROR2]);
    RUN(e, j->a, j->b);
  }
  [e endEncoding];
}

static void lamp_light(FWLighting *t, id<MTLCommandBuffer> cmdbuf, const struct job *j) {
  id<MTLTexture> *x = t->image;
  const NSUInteger across = j->c.ease > 2 ? 2 : 1, down = j->c.ease > 1 ? 2 : 1; /* lampStride */
  id<MTLBlitCommandEncoder> clear = [cmdbuf blitCommandEncoder];
  [clear fillBuffer:t->used range:NSMakeRange(0, t->used.length) value:0];
  [clear endEncoding];
  id<MTLComputeCommandEncoder> e = begin(t, cmdbuf, j, 1);
  [e setBuffer:t->used offset:0 atIndex:4];
  PASS(e, L_LAMP);
  TEX(e, 0, j->depth); TEX(e, 1, x[T_SURFACE]); TEX(e, 2, x[T_PLACE]); TEX(e, 3, x[T_LAMP2]);
  RUN(e, (j->a + across-1)/across, (j->b + down-1)/down);
  if (x[T_FAINT]) {
    PASS(e, L_FAINT);
    [e setBuffer:j->scene->shown offset:0 atIndex:6];
    TEX(e, 0, j->scene->depth); TEX(e, 1, j->scene->who); TEX(e, 3, x[T_FAINT]);
    RUN(e, j->a, j->b);
    TEX(e, 1, x[T_SURFACE]);
  }
  PASS(e, L_LAMP_SMOOTH);
  TEX(e, 0, x[T_LAMP2]); TEX(e, 3, x[T_LAMP]);
  RUN(e, j->a, j->b);
  [e endEncoding];
}

static void shafts(FWLighting *t, id<MTLCommandBuffer> cmdbuf, const struct job *j) {
  id<MTLTexture> *x = t->image;
  id<MTLComputeCommandEncoder> e = begin(t, cmdbuf, j, 1);
  PASS(e, L_MARCH);
  TEX(e, 0, x[T_PLACE]); TEX(e, 1, x[T_SHAFT2]); TEX(e, 2, x[T_FAR]); TEX(e, 3, j->scene->depth); TEX(e, 4, j->scene->who);
  [e setBuffer:j->scene->shown offset:0 atIndex:6];
  RUN(e, x[T_SHAFT].width, x[T_SHAFT].height);
  [e endEncoding];
  id<MTLBlitCommandEncoder> mips = [cmdbuf blitCommandEncoder];
  [mips generateMipmapsForTexture:x[T_SHAFT2]];
  [mips generateMipmapsForTexture:x[T_FAR]];
  [mips endEncoding];
  e = begin(t, cmdbuf, j, 0);
  PASS(e, L_MARCH_SMOOTH);
  TEX(e, 0, x[T_SHAFT2]); TEX(e, 1, x[T_FAR]); TEX(e, 2, x[T_SHAFT]);
  RUN(e, x[T_SHAFT].width, x[T_SHAFT].height);
  [e endEncoding];
}

/* Everything onto the picture. */
static void apply(FWLighting *t, id<MTLCommandBuffer> cmdbuf, const struct job *j, int format) {
  id<MTLTexture> *x = t->image;
  MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
  pass.colorAttachments[0].texture = j->scene->color;
  pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
  pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  id<MTLRenderCommandEncoder> draw = [cmdbuf renderCommandEncoderWithDescriptor:pass];
  fw_tracer_wait_render(&j->f->fences, draw);
  [draw setRenderPipelineState:t->apply[format]];
  [draw setFragmentBytes:&j->scene->constants length:sizeof(j->scene->constants) atIndex:0];
  [draw setFragmentBuffer:t->frame offset:0 atIndex:1];
  [draw setFragmentBuffer:j->scene->shown offset:0 atIndex:6];
  id<MTLTexture> last[] = {j->depth, j->who, x[T_PLACE], x[T_SURFACE], x[T_MIRROR], x[T_LAMP], x[T_SHAFT], x[T_FAR], x[T_CHAIN], j->scene->depth, j->scene->who, x[T_FAINT]};
  for (int i = 0; i < 12; i++) [draw setFragmentTexture:last[i] atIndex:i];
  [draw drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
  fw_tracer_update_render(&j->f->fences, draw);
  [draw endEncoding];
}

int fw_light_encode(FWSceneTracer *tracer, id<MTLCommandBuffer> cmdbuf, const struct fw_light_frame *f) {
  const struct fw_traced *scene = fw_tracer_frame(tracer);
  FWLighting *t = f ? light_part(tracer) : nil;
  if (!f) { /* Nobody wants any of the three. What is still on its way keeps what it uses. */
    fw_tracer_drop(tracer, 1);
    return 0;
  }
  if (!t) return fw_tracer_failed(tracer, 1) ? -1 : 0;
  if (!scene || !scene->top) return 0;
  const uint32_t world = fw_scenery_world(tracer);
  if (t->world != world) { /* Pictures on their way still describe the old place, `born` says so. */
    t->world = world;
    memset(&t->lamps, 0, sizeof t->lamps);
    t->fresh = 1;
    return 0;
  }
  id<MTLTexture> color = scene->color, *x = t->image;
  const int format = light_format(color.pixelFormat);
  struct job j = {.tracer = tracer, .scene = scene, .f = f, .w = scene->depth.width, .h = scene->depth.height};
  j.a = (j.w + 1)/2; j.b = (j.h + 1)/2;
  if (format < 0 || !(f->wet > 0 || f->glow > 0 || f->haze > 0) || MIN(j.w, color.width) < FW_TRACER_LEAST_WIDTH || MIN(j.h, color.height) < FW_TRACER_LEAST_HEIGHT) return 0;

  /* What the structures do not explain cannot keep light away, so with little of the scenery known there is little light. */
  const float agree = fw_scenery_agree(tracer), x01 = fminf(1, fmaxf(0, (agree - FW_SCENERY_LEAST)/(FW_SCENERY_FULL - FW_SCENERY_LEAST))), trust = x01*x01*(3 - 2*x01);
  const int mirror = f->wet > 0, lamp = f->glow > 0, shaft = f->haze > 0;
  struct light_constants *c = &j.c;
  *c = (struct light_constants){.wet = f->wet, .glow = f->glow, .haze = f->haze, .trust = trust, .beam = 1.5f*f->haze*f->sunshine, .size = {j.w, j.h},
      .sunlight = {1, .62f, .34f}, .split = f->split, .ease = MIN(f->ease, 3), .fresh = t->fresh};
  struct fw_lamp_view view = {.width = (int)j.w, .height = (int)j.h, .seconds = f->seconds, .number = ++t->number};
  const struct fw_tracer_constants *k = &scene->constants;
  for (int i = 0; i < 3; i++) {
    view.eye[i] = f->eye[i]/f->metre;
    view.forward[i] = k->forward[i]; view.right[i] = k->right[i]; view.up[i] = k->up[i];
    c->eye[i] = fmodf(view.eye[i], 4096);
    c->up[i] = i == (int)f->up;
    c->sun[i] = f->sun[i];
  }
  struct light_lit all[FW_LAMPS];
  int slot = -1;
  if (lamp || shaft) {
    c->lamps = lamps(t, &j, &view, all);
    t->pause = t->pause ? t->pause - 1 : c->ease ? 5 : 2; /* lamps stand still, so a look now and then will do */
    if (!c->lamps) c->glow = 0;
    if (!t->pause) slot = light_slot(t, (j.w + FW_LAMP_TILE-1)/FW_LAMP_TILE*((j.h + FW_LAMP_TILE-1)/FW_LAMP_TILE));
  }
  /* The textures stay until clearly less is explained, so that they do not come and go at the limit. */
  t->runs = agree > FW_SCENERY_LEAST - (t->runs ? .05f : 0);
  const int bodies = k->casters > 0, room = light_room(t, j.w, j.h, color, t->runs && mirror, t->runs && lamp, t->runs && shaft, bodies);
  const int run = trust > 0 && room; /* The last thing that can fail. */
  j.depth = scene->depth;
  j.who = scene->who;
  if (run && bodies) { apart(t, cmdbuf, &j); FW_TRACER_STEP("apart"); }

  id<MTLComputeCommandEncoder> e = [cmdbuf computeCommandEncoder];
  fw_tracer_wait_compute(&f->fences, e);
  fw_scenery_check(tracer, e);
  [e setBytes:k length:sizeof(*k) atIndex:0];
  [e setBytes:c length:sizeof(*c) atIndex:2];
  [e setBuffer:t->frame offset:0 atIndex:1];
  [e setBuffer:t->sky offset:0 atIndex:3];
  PASS(e, L_BEGIN);
  [e dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
  t->fresh = 0;
  if (slot >= 0) find(t, e, &j, slot, &view, all);
  if (run) {
    PASS(e, L_SURFACE);
    TEX(e, 0, j.depth); TEX(e, 1, j.who); TEX(e, 2, x[T_PLACE]); TEX(e, 3, x[T_SURFACE]);
    RUN(e, j.a, j.b);
    TEX(e, 1, color); TEX(e, 2, x[T_CHAIN]);
    if (mirror) { PASS(e, L_CHAIN); RUN(e, x[T_CHAIN].width, x[T_CHAIN].height); }
    if (mirror || shaft) {
      PASS(e, L_SKY);
      [e setBuffer:t->sky offset:0 atIndex:3];
      [e setThreadgroupMemoryLength:32*16*16 atIndex:0];
      [e dispatchThreads:MTLSizeMake(32, 16, 1) threadsPerThreadgroup:MTLSizeMake(32, 16, 1)];
    }
  } else for (uint32_t i = 0; i < f->fences.updates; i++) [e updateFence:(id<MTLFence>)f->fences.update[i]];
  [e endEncoding];
  FW_TRACER_STEP("surface");
  if (!run) return 1;
  if (mirror) { reflections(t, cmdbuf, &j); FW_TRACER_STEP("reflections"); }
  if (c->glow > 0) { lamp_light(t, cmdbuf, &j); FW_TRACER_STEP("lamps"); }
  if (shaft) { shafts(t, cmdbuf, &j); FW_TRACER_STEP("shafts"); }
  apply(t, cmdbuf, &j, format);
  FW_TRACER_STEP("apply");
  return 1;
}
