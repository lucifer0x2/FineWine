// The late camera on the game's thread: from the composite of the scene to Present, every draw into the back buffer is
// interface. Its blend state is exchanged for one with another alpha (LateBlend.hpp), once it is proven that the program
// does not need that alpha (LateProof.hpp). When a draw does not fit, or its pipeline is still being made, the frame is
// shown as it is, without a late camera. Only the immediate context comes here.
#pragma once
#include "LateBlend.hpp"
#include "LateLink.hpp"
#include "LateProof.hpp"
#include "SceneSwitch.hpp"
#include <string>
#include <unordered_map>

namespace dxmt {

class LateInterface {
  // The device's cache owns every blend state for as long as the device lives, and this is a part of the device. So there
  // are no references here: a public one would keep the device alive for ever.
  struct State { ID3D11BlendState1 *other = nullptr; late::Share share; };
  std::unordered_map<ID3D11BlendState1 *, State> states;
  State *current = nullptr;           // Of the last draw, whose own state was `asked`.
  ID3D11BlendState1 *asked = nullptr;
  Rc<LateCamera> camera;
  const void *owner = nullptr;        // The swap chain it shows. Others of the same device go their own way.
  uint64_t own = 0;                   // Its back buffer.
  WMTLateStampData began{}, drawn{};
  late::Proof proof;
  uint64_t back = 0;                  // The back buffer once the interface has begun, else 0.
  bool exchange = false;              // The interface leaves the share of the scene in its alpha.
  bool fits = false;                  // Of every draw until now.
  int linear = -1;
  struct { bool scene = false, kept = false, fits = false; } done; // The frame that is complete.
  bool leaving = false;               // Switched off. The camera is forgotten once the layer is DXMT's again.
  unsigned resting = 0;               // Frames since the last one that a late camera could show.
  double interval = 1./60, spoke = -10;
  bool useful = true, offered = false;
  std::string reason, said;
  uint64_t moved = 0, still = 0;

  void miss(const char *why) { if (exchange && std::exchange(fits, false)) reason = why; }
  void broke(const char *why) { proof.broke(why), miss(why); }

  State &find(ID3D11BlendState1 *state) {
    if (current && asked == state) return *current;
    auto [i, fresh] = states.try_emplace(state);
    if (fresh) {
      D3D11_BLEND_DESC1 d;
      state->GetDesc1(&d);
      auto &t = d.RenderTarget[0];
      i->second.share = late::Share::of({bool(t.BlendEnable), bool(t.LogicOpEnable), bool(d.AlphaToCoverageEnable), int(t.SrcBlend), int(t.DestBlend), int(t.BlendOp), t.RenderTargetWriteMask});
    }
    asked = state;
    return *(current = &i->second); // An unordered_map does not move its elements.
  }
  template<class Device>
  static void make(Device *device, ID3D11BlendState1 *state, State &s) {
    using S = late::Share;
    if (s.other || s.share.kind == S::Colored || s.share.kind == S::ReadsAlpha || s.share.kind == S::OnlyAlpha) return;
    D3D11_BLEND_DESC1 d;
    state->GetDesc1(&d);
    auto &t = d.RenderTarget[0];
    if (s.share.kind != S::Untouched) {
      if (!t.BlendEnable) t.SrcBlend = D3D11_BLEND_ONE, t.DestBlend = D3D11_BLEND_ZERO, t.BlendOp = D3D11_BLEND_OP_ADD;
      t.BlendEnable = TRUE;
      t.SrcBlendAlpha = D3D11_BLEND_ZERO, t.DestBlendAlpha = D3D11_BLEND(s.share.scene), t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
      t.RenderTargetWriteMask |= D3D11_COLOR_WRITE_ENABLE_ALPHA;
    }
    device->CreateBlendState1(&d, &s.other);
    if (s.other) s.other->Release();
  }
  template<class Merger>
  bool into(const Merger &om) const { return om.NumRTVs && om.RTVs[0] && om.RTVs[0]->texture_ && om.RTVs[0]->texture_->idvSerial == back; }

public:
  bool active() const { return back != 0; }

  // The scene of this frame is recognised and lies in the back buffer. `certain`: with its camera. Null: nobody keeps it.
  Rc<LateCamera> begin(const SceneSettings &wanted, uint64_t buffer, WMTPixelFormat format, bool certain) {
    if (Forget_sRGB(format) != WMTPixelFormatRGBA8Unorm && Forget_sRGB(format) != WMTPixelFormatBGRA8Unorm) return nullptr; // The alpha has to be there.
    if (!wanted.late || !camera || leaving) return nullptr;
    if (buffer != own) return broke("another window"), nullptr;
    back = buffer, linear = -1;
    exchange = fits = proof.given() && certain && useful && camera->ready() == 1;
    if (!exchange) return reason = certain ? "not ready" : "no certain camera", nullptr;
    if (wanted.mouse) drawn = LateCamera::stamp(true);
    return camera;
  }

  // Before the pipeline of a draw is looked up. Returns true if it is another one now than the program asked for.
  template<class Device, class Desc, class Merger>
  bool pipeline(Device *device, Desc &desc, const Merger &om) {
    if (!back || !exchange || !fits || om.NumRTVs != 1 || !into(om)) return false;
    auto &s = find(desc.BlendState);
    make(device, desc.BlendState, s);
    if (!s.other) return false;
    desc.BlendState = static_cast<decltype(desc.BlendState)>(s.other);
    return true;
  }
  // The exchanged pipeline cannot be used in this frame: it is not there yet, or Metal could not make it.
  void unready(bool failed) { miss(failed ? "a pipeline cannot be made" : "a pipeline is being made"); }

  // Every draw. `depth`: it is tested against a depth of its own, or writes one. After a miss the rest of the frame is
  // watched all the same, for the proof.
  template<class Merger>
  void draw(const Merger &om, ID3D11BlendState1 *fallback, bool ordinary, bool depth) {
    if (!back) return;
    for (unsigned i = 1; i < om.NumRTVs; ++i)
      if (om.RTVs[i] && om.RTVs[i]->texture_ && om.RTVs[i]->texture_->idvSerial == back) return broke("one of several pictures that are drawn into at once");
    if (!into(om)) return;
    if (om.NumRTVs > 1) return broke("draws into two pictures at once");
    using S = late::Share;
    const auto &share = find(om.BlendState ? static_cast<ID3D11BlendState1 *>(om.BlendState) : fallback).share;
    if (share.kind == S::ReadsAlpha || share.kind == S::OnlyAlpha) return broke(share.why);
    if (!exchange || !fits || share.kind == S::Untouched) return;
    if (!ordinary) return miss("geometry or tessellation shader");
    if (depth) return miss("a second scene");
    if (share.kind == S::Colored || (share.kind == S::Even && !S::even(om.BlendFactor))) return miss(share.why);
    const int light = Is_sRGBVariant(om.RTVs[0]->pixelFormat());
    if (linear >= 0 && light != linear) return miss("blends in two color spaces");
    linear = light;
  }
  // Something else than a draw reads or writes a texture, or a shader may.
  void other(uint64_t texture, const char *why) { if (back && texture == back) broke(why); }
  void deferred() { if (back) broke("command list"); }
  void abandon() { back = 0; } // The frame is given up.

  // At Present, before the switches for the next frame are read. `viewed`: the program has made a view of this back buffer
  // through which a shader could read it at any time, also by bindings that nobody sees.
  void complete(const void *chain, uint64_t buffer, bool viewed) {
    if (camera && chain != owner) return broke("another window");
    own = buffer;
    if (viewed) proof.bar("a shader may read the back buffer");
    done = {back == buffer && back, back == buffer && back && exchange, back == buffer && back && exchange && fits};
    if (proof.frame(done.scene)) reason = proof.why();
    back = 0;
  }
  // And after they are. `possible`: the picture goes to the display in 8 bits without a gamma ramp, and nobody sees the
  // back buffer again.
  template<class Open>
  LateFrame present(const void *chain, const SceneSettings &wanted, WMT::Device device, bool possible, Open &&open) {
    LateFrame f;
    if (camera && chain != owner) return f;
    if (camera && camera->ended()) forget();
    if (possible && !std::exchange(offered, true) && LateCamera::able(device)) SceneSwitches::offer(SceneSwitches::Late);
    const bool want = wanted.late && possible;
    if (want && !camera) camera = open(), owner = chain, resting = 1000, proof.reset();
    f.camera = camera;
    f.close = leaving |= camera && !want;
    if (leaving) say("off", true);
    else if (camera) {
      const int ready = camera->ready();
      if (ready == 2) SceneSwitches::withdraw(SceneSwitches::Late);
      resting = done.kept ? 0 : resting+1;
      // For a while a frame without a scene takes the same way as those around it, then the old one.
      f.show = ready == 1 && proof.given() && resting < 30;
      f.flags = (f.show && done.fits ? WMTLateFits : 0u) | (linear == 1 ? WMTLateLinear : 0u) | (wanted.mouse ? WMTLateMouse : 0u);
      f.began = began, f.drawn = drawn;
      ++(f.flags & WMTLateFits ? moved : still);
      say(ready != 1 ? "opening" : !proof.given() ? (proof.why() ? std::string(proof.over() ? "refused for good: " : "refused: ") + proof.why() : "looking first whether the program needs the back buffer's alpha") :
          !useful ? "the program is as fast as the display" : !f.show ? "no scene" : f.flags & WMTLateFits ? "on" : done.scene ? "still: " + reason : said, false);
    }
    done = {};
    if (wanted.late) { // The next frame begins.
      const double last = std::exchange(began, LateCamera::stamp(wanted.mouse)).now;
      interval += .05*(std::clamp(began.now - last, .001, .1) - interval);
      useful = !camera || leaving || wanted.mouse || camera->useful(interval, useful);
    }
    return f;
  }
  // A Present that shows nothing, in a window that nobody sees. Returns the camera that has to end there.
  Rc<LateCamera> hidden(const void *chain, const SceneSettings &wanted) {
    if (camera && chain == owner && camera->ended()) forget();
    if (!camera || chain != owner || (wanted.late && !leaving)) return nullptr;
    leaving = true;
    say("off", true);
    return camera;
  }
  // The swap chain goes. Under the device's lock: the state is gone at once. What is returned is closed without the lock.
  Rc<LateCamera> take(const void *chain) {
    if (!camera || chain != owner) return nullptr;
    auto last = camera;
    forget();
    return last;
  }

private:
  void say(const std::string &now, bool at_once) {
    if (now == said || (!at_once && began.now - spoke <= 1)) return;
    Logger::info("IDV Late: " + (said = now) + str::format(", frames with a late camera ", moved, ", without ", still));
    spoke = began.now;
  }
  void forget() {
    camera = nullptr;
    owner = nullptr;
    states.clear();
    current = nullptr, asked = nullptr;
    back = own = 0;
    exchange = fits = leaving = false;
    done = {};
  }
};

} // namespace dxmt
