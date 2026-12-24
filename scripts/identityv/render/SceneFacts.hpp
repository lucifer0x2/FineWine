// What DXMT knows about the game's scene in one frame, for the features that use it (shadows of characters, the late
// camera). SceneLayer.hpp makes it, on the thread that encodes. Whoever keeps a frame longer than its call keeps the
// shared pointer: it holds every buffer and texture named here.
#pragma once
#include "SceneSettings.hpp"
#include "Metal.hpp"
#include "SceneView.hpp"
#include <memory>
#include <span>

namespace dxmt {

// One instance of one draw of a character. A character mostly has several draws, a draw with instances has one entry for
// each. Triangle lists only.
struct SceneCharacter {
  // packed_float4 clip positions of this and of the last frame, from the offset on. The position of index i is the one with
  // the number i - first, base vertex and instance are taken into account. Whoever reads an index compares: only if
  // i - first < vertices (unsigned) there is a position. The game may have changed its index buffer meanwhile.
  WMT::Buffer now, before;
  uint64_t nowOffset = 0, beforeOffset = 0; // In bytes.
  uint32_t first = 0, vertices = 0;         // The smallest index, and the number of positions.
  uint32_t indices = 0;                     // How many to read.
  WMT::Buffer index;                        // Null if the vertices are drawn in their order.
  uint64_t indexOffset = 0;                 // In bytes, with the first index of the draw.
  uint8_t indexBytes = 0;                   // 2 or 4, or 0 without an index buffer.
  bool outline = false; // Drawn with its back faces only, as games do for a dark line around a figure. It has the same shape as
                        // another entry, a little larger: needed for motion, not for shadows.
  bool moves = false;   // Was seen moving by itself. Else it has bones by name, and may as well be a gate or a tree.
  uint32_t figure = 0;  // The same for draws with the very same upload of bones in this frame. 0 if unknown. The parts of a figure
                        // may have different ones, and nothing proves that two people never share one: compare places too.
  uint64_t shape = 0;   // Index buffer, range and first vertex buffer: the same in every pass, see CharacterWatch::who.
  bool matched = false; // `before` belongs to the same thing. Else it is null.
  bool visible = false; // One of its pixels was in the picture, in the newest frame whose result is known. See `seen`.
};

struct SceneFacts {
  SceneSettings settings;            // The switches of this frame. They do not change within it.
  SceneView camera, previous;        // Of this and of the last frame. Use neither unless its `valid` is 1.
  std::span<const SceneCharacter> characters;
  WMT::Buffer seen;                  // A uint32 for each character, in their order: not 0 if one of its pixels is in this
  uint64_t seenOffset = 0;           // very picture. The GPU writes it before anything that gets these facts runs.
  WMT::Texture motion;               // RG16F, the size of the scene: how far a character has moved by itself since the last
                                     // frame, in pixels, x to the right and y down: where this spot of it is, minus where it
                                     // would be on this picture if only the camera had moved. 0 elsewhere, and everywhere if a
                                     // camera is not valid. Null if nobody asked.
  uint32_t width = 0, height = 0;    // Of the scene and its depth.
  float light[3]{};                  // Towards the sun, in the game's world.
  bool lightKnown = false;
  uint64_t frame = 0;                // Counts the frames that were shown.
  uint64_t generation = 0;           // Another number after a cut, a pause, a new depth texture or work of the GPU that failed:
                                     // then nothing of the last frames belongs to this one. See SceneEpoch.hpp.
  float gpuMs = 0, frameMs = 0;      // What the GPU worked on a frame and the time between frames, medians of the last ones.
  unsigned ease = 0;                 // 0: do your best. 1 to 3: frames come late because of the GPU, so take fewer rays or a
                                     // lower resolution, more so with a higher number. See SceneLoad.hpp why gpuMs cannot tell.
  double seconds = 0;                // When the game had drawn the scene, steady clock.
};

using SceneFactsRef = std::shared_ptr<const SceneFacts>;

} // namespace dxmt
