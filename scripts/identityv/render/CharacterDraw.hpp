// A draw that may be a part of a character, as the game's thread hands it to the thread that encodes.
#pragma once
#include "CharacterRefusal.hpp"
#include "CharacterVerdict.hpp"
#include "SceneSettings.hpp"
#include <cstdint>
#include <memory>
#include <vector>

namespace dxmt {

namespace character {
struct Draw {
  uint64_t mesh = 0;                          // Its buffers, ranges and instances, whatever shader draws them.
  uint64_t shape = 0;                         // The index buffer, the range and the first vertex buffer: the same in every pass.
  uint64_t depth = 0;                         // The depth texture it is drawn into.
  uint8_t hides = 0;                          // Faces that are left out: 0 none, 1 front, 2 back.
  int part = -1;                              // Its place among these draws in this frame, see CharacterCast.hpp.
  uint32_t count = 0, first = 0;              // Indices or vertices of an instance, and the first of them.
  uint32_t instances = 1, firstInstance = 0;
  int32_t base = 0;
  uint8_t indexBytes = 0;                     // 0 without an index buffer.
  bool certain = false;                       // Known as a character. Else it is only looked at, or `scenery`.
  Movement::State state = Movement::Unknown;  // What the game's thread knew of its shape.
  bool rigid = false;                         // Its shader cannot bend it, see ShaderFacts::rigid.
  bool scenery = false;                       // Somebody else wants its positions, see SceneLayer::Captured. `part` is not used.
  uint32_t figure = 0;                        // The same for draws with the same upload of bones, 0 if unknown. See CharacterGroup.hpp.
  uint32_t streams = 0;                       // The slots of its vertex buffers.
  float tolerance = 2e-6f;                    // Of its depth.
  uint64_t table = 0;                         // Room in the argument buffer of its pass, 16 bytes.
};
} // namespace character

// What the game's thread says about the frame at the end of its scene.
struct SceneMoment {
  SceneSettings settings;
  uint64_t frame = 0;
  double seconds = 0;
  uint64_t depth = 0;             // The depth texture that the composite reads. Draws into others belong to another scene.
  uint64_t generation = 0;        // See SceneEpoch.hpp.
  std::vector<int> partners;      // For each part its place in the last frame, or -1.
  std::shared_ptr<character::Verdicts> verdicts; // Another one means that what was learned belongs to another scene.
  character::Refusals refused;    // Since the last scene.
  float light[3]{};               // Towards the sun, for SceneFacts. character-shadows.patch fills it in.
  bool lightKnown = false;
};

} // namespace dxmt
