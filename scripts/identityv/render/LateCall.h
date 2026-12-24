/* FineWine: the calls between DXMT and the late camera on the native side of winemetal (LateNative.cpp). One entry in
 * winemetal's call table serves them all. Only whole numbers, floats and handles, so that the layout is the same
 * everywhere. */
#pragma once
#include <stdint.h>

enum { WMT_LATE_CALL = 160, WMT_LATE_FENCES = 64 };

enum WMTLateOp {
  WMTLateOpen = 1, /* layer, device, library: makes the presenter, `presenter` returns. It needs a moment, see Ready. */
  WMTLateReady,    /* `result` 1: pipelines and the timer of the display are there. 2: this machine cannot do it. `after`: seconds a refresh, now */
  WMTLateClose,    /* shows nothing any more once this returns, and ends the thread and frees the memory by itself */
  WMTLateCapture,  /* the picture without the interface, with its depth. `result` 1 if a frame was free. */
  WMTLateFinish,   /* the picture with the interface, before it is enlarged */
  WMTLateTarget,   /* where the finished picture goes in place of a drawable: `texture` returns, 0 if there is no room */
  WMTLateSubmit,   /* the command buffer is complete: show the frame once the GPU is done */
  WMTLateDirect,   /* the next frame goes to the display the old way. `result` 1: no late picture can follow it. 0: one still may, ask again a frame later */
  WMTLateAble,     /* `result` 1 if `device` and this macOS can do it at all */
  WMTLateStamp,    /* `stamp` returns: the time, and with WMTLateMouse in `flags` how much of the mouse the program has read */
};

struct WMTLateView { /* SceneView.hpp */
  float eye[3], metre, forward[3], a, right[3], b, up[3], valid;
};

struct WMTLateStampData {
  double now;         /* seconds, mach_absolute_time */
  double clock;       /* the same moment in milliseconds of Wine's clock */
  double read, asked; /* up to when the program has got the mouse: by message or raw input, by asking for the pointer */
};

struct WMTLateCallData {
  uint32_t op, result;
  uint64_t presenter;
  uint64_t layer, device, library;
  uint64_t commands, color, depth, motion, texture;
  uint32_t width, height, format; /* of the finished picture */
  uint32_t flags;                 /* WMTLateFlag */
  uint32_t ease, unused;          /* SceneFacts::ease, 0 to 2: how much the GPU has to be spared */
  double after;                   /* the program asked for at least this many seconds between two frames */
  struct WMTLateView camera, previous;
  struct WMTLateStampData stamp, drawn; /* when the frame began, when its scene was complete */
  uint32_t waits, updates;        /* fences: what the pass waits for, what it hands on */
  uint64_t wait[WMT_LATE_FENCES], update[WMT_LATE_FENCES];
};

enum WMTLateFlag {
  WMTLateFits = 1,    /* the share of the scene in every pixel is known */
  WMTLateLinear = 2,  /* the interface was blended in linear light */
  WMTLateMouse = 4,   /* the newest mouse movement may be used */
};

#ifdef WINEMETAL_API /* DXMT's side. The native one has _WMTLate in LateNative.cpp. */
WINEMETAL_API int WMTLate(struct WMTLateCallData *call);
#endif
