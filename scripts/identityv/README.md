# Identity V ARM64 runtime

The Identity V launcher starts Wine directly. Its dedicated profile builds an isolated runtime candidate and leaves any installed application, prefixes and client data untouched. Treat this profile as experimental until the client and launcher pass live checks.

## Entry points

Run from the root of the local FineWine fork.

```sh
python3 -I -B tests/check-local-fork.py
python3 -I -B tests/check-identityv-build.py
python3 -I -B tests/check-identityv-render.py
python3 -I -B tests/check-identityv-package.py
python3 -I -B tests/check-identityv-timing.py
python3 -I -B tests/check-identityv-camera.py
python3 -I -B tests/check-identityv-pipelines.py
python3 -I -B tests/check-identityv-scene-lock.py
python3 -I -B tests/check-identityv-characters.py
python3 -I -B tests/check-identityv-shaders.py
python3 -I -B tests/check-identityv-shadows.py
python3 -I -B tests/check-identityv-sun.py
python3 -I -B tests/check-identityv-lighting.py
python3 -I -B tests/check-identityv-scenery.py
python3 -I -B tests/check-identityv-late.py
python3 -I -B tests/check-identityv-late-display.py
python3 -I -B tests/check-identityv-late-input.py
python3 -I -B tests/check-identityv-late-interface.py
python3 -I -B tests/check-identityv-late-mouse.py
/bin/bash scripts/build-finewine.sh identityv check
```

These commands work offline. The host check requires [Xcode 26.6](https://developer.apple.com/documentation/xcode-release-notes/xcode-26_6-release-notes) build 17F113, macOS SDK 26.5 build 25F70 and the Apple Metal Toolchain component 17F109. Install the component through Xcode settings. The check looks for the mounted system asset 17.6.109.0 and runs both Metal and AIR-LLD to require version 32023.883. A private xcrun adapter routes DXMT's two Metal commands to those binaries. It leaves the system developer directory unchanged.

Homebrew must have the active arm64_tahoe kegs from [host.lock](host.lock) and matching cached bottles. The check verifies the bottle digests and keg paths. It cannot attest to every file after Homebrew relocates it.

Review the sources in [inputs.py](inputs.py) before granting approval. Only after approval, stage the archives and wheels and use the first command below to cache the Git objects. The second command builds exclusively from local inputs.

```sh
/bin/bash scripts/build-finewine.sh identityv cache-git --approved
/bin/bash scripts/build-finewine.sh identityv build
```

The general-purpose `all` and `runtime` targets use a different dependency set. Keep them separate from Identity V.

## Optional DXMT renderer for Identity V

The [render build](render/build.sh) uses this fork alone. The standard runtime build and the FineWine application stay independent of this profile. Set `base` to a completed, trusted `build/idv.XXXXXXXX` directory with its compile log, DXMT source, private tools and verified runtime. The script copies DXMT to a fresh `build/idv-render.XXXXXXXX` directory, applies the local patches and compiles offline. It replaces the ARM64X D3D11 DLL in a private copy, and for `--scene` both halves of the Metal bridge (`winemetal`), updates the manifest and checks the resulting runtime.

For `--graphics`, `--timing` and `--scene`, place the two reviewed Anime4K GLSL files and `nnao_extras.zip` under `build/identityv-graphics/`. The [importer](render/prepare.py) lists the exact filenames and SHA-256 pins. Only an explicit `--prepare` on the importer can acquire missing inputs. Review sources and obtain approval before acquisition. The runtime builder never downloads inputs. It imports numbers from verified data and embeds them in the Metal library. The Anime4K MIT notice is in `Runtime/share/finewine/Anime4K.txt`. The NNAO extras have no confirmed redistribution license. Keep weights, private builds and the packaged app local.

```sh
bash scripts/identityv/render/build.sh "$base" --graphics
# Set runtime to the printed absolute path. Stage a first build without overwriting another one.
staged=build/identityv-graphics/Runtime
test ! -e "$staged" && test ! -L "$staged" && cp -cR "${runtime:?Set the printed Runtime path}" "$staged"
```

The IdentityV launcher packages this staged copy or an explicit `IDV_GRAPHICS_RUNTIME`. It selects `IDV_NATIVE_RENDER=v4` and owns the request in the 16-byte `C:\idv-render-v4.bin` file. [ComparisonControl](render/Comparison.hpp) reads it and reports the effective settings. A missing control leaves the effects off. SUPER and Detail operate on the finished picture. Anime4K requires compatible 2× spatial scaling. SSAO and NNAO share [game-specific depth matching](render/SsaoMatch.hpp) and skip unmatched frames. Test new games separately.

### Optional external packages

A `--graphics` runtime can take three packages from outside this repository. An occlusion package replaces NNAO: depth goes in, a factor for every pixel comes out, and a last step applies it. A picture package reads color and depth and changes the picture after the shadows and before the interface. A material package does the same before the shadows, and gets the camera of the frame too. Each is a folder with a compiled Metal library, a file of 16-bit numbers and a `manifest.json` that lists buffers and passes. They are data. Nothing in this fork contains, builds or downloads one.

```sh
python3 -I -B scripts/identityv/render/package.py /path/to/package "$runtime"          # stage or replace
python3 -I -B scripts/identityv/render/package.py --remove "$runtime" [occlusion|picture|material]
```

[package.py](render/package.py) checks the format, the macOS version, both SHA-256 values and the range of every number. It copies the files into `share/finewine/idv-occlusion`, `idv-picture` or `idv-material` of that private runtime together with a flat index, and names them in `runtime.json`, which the launcher passes on. It refuses applications, other profiles, packages for private use without `--private`, and a runtime in which the way to that folder is a link, because it may lead into the runtime this one was copied from. [PackageIndex.hpp](render/PackageIndex.hpp) checks sizes, ranges and a sum of every file again inside the renderer. [Effects.hpp](render/Effects.hpp) loads in the background and [Package.hpp](render/Package.hpp) runs the passes.

The NNAO switch and its strength control the occlusion package. The other two run whenever SUPER is on and the depth matches, also without a shadow method. Strength scales them too, and the split view leaves the left half alone. The order in a frame is material, occlusion or NNAO, picture, SUPER, and any of them may be missing. Without a package, while it loads, or after any refusal the frame looks as before, and the log receives one line with the reason. The status in the launcher knows only NNAO.

A picture package needs the depth of every frame. After a gap of more than half a second it rises over 0.3 s, after a shorter one it goes on at full strength. While a package runs, the log counts the frames, at most every ten seconds and only when frames were missed or that changed:

```
IDV match: 600 frames in 10.0 s, 596 with depth, longest gap 3, first reason: two depth buffers
```

The reason is that of the first missed frame. Menus and loading screens have no depth. Gaps during play would show as flashes. [MatchLog.hpp](render/MatchLog.hpp) has all reasons.

More settings lie in `idv-effects.txt` on the prefix's C: drive. The effects for the scene read the same file, once they are no longer [locked](#locked). The renderer reads it again every second while the game runs. Without the file, or for a missing or odd value, the defaults hold:

```
picture = on          # or off
light = 80            # 0 to 100, change of brightness
color = 50            # 0 to 100, change of color
split = off           # on leaves the left half alone
occlusion = package   # or nnao, to compare them
material = on         # or off
relief = 70           # 0 to 100, change of light by the shape of a surface
tone = 60             # 0 to 100, change of its tones
```

The file is not in the runtime on purpose. The launcher verifies the signature of the application before it starts Wine, and a file that changes inside would break it. Keep a runtime with a package private.

### Material packages and the camera

A material package lays its pattern out in the world, so it needs the camera of the very frame it changes. The game's camera is found in the constant buffers and proven on depth, as described below. The package gets it after the 64 bytes that a picture package gets, in the layout of [SceneView.hpp](render/SceneView.hpp). `DXMT_IDV_METRE` in the runtime's `environment` says how many units of the game are one metre, 10 without it.

On a frame without a camera that may be used, the package is left out, and it comes in again over 0.3 s. A cut is no such frame. Without `DXMT_IDV_MATERIAL`, `DXMT_IDV_CAMERA` and an [effect for the scene](#effects-for-the-scene-of-a-game) that is switched on, nothing of the camera code runs. A refused package ends it too.

[CameraFinder.hpp](render/CameraFinder.hpp) looks at the constant buffers that the vertex stage sees in the draws that write the scene's depth, as the CPU wrote them. Where the game replaces a part of one, [CameraTrace.hpp](render/CameraTrace.hpp) keeps a copy with that part, until the buffer gets new contents. It knows matrices by their numbers: rows or columns, one matrix or projection and view, their inverses, or the matrix of an object together with its world matrix. The one that most draws share is the camera. It remembers where that was, reads it again every frame and searches anew when it is gone. Matrices of objects are compared within one frame and then forgotten. What cannot be the scene's camera is not considered:

- another width to height than the picture,
- depth that runs against the depth test of the scene,
- a matrix that shares memory with a plain projection, which means that it was read at a wrong offset.

[CameraCheck.hpp](render/CameraCheck.hpp) then keeps the depth of 96x54 points, moves them by the camera to each of the next eight frames and compares their distance with the depth there. Three controls get the same treatment: no motion, the motion of one frame earlier, and a pixel beside. The result comes back some frames later, no frame waits for it. [CameraTrust.hpp](render/CameraTrust.hpp) has the rule:

- **Usable** after sixteen checked frames in which the camera moved the picture and was four times better than no motion and than a pixel beside. A camera that has not moved since the search is never used, because any constant matrix fits a picture that stands still.
- **Certain** after four rounds of eight frames in favor. Only rounds in which the motion changed have a vote. They tell the camera from the matrix of the frame before, which fits as long as the motion is steady. Two rounds against, and it is out until the rounds in favor outweigh them.
- Another choice that is right on six frames where the present one is off takes its place and starts from nothing.
- Two rounds in a row that end no better than the controls end the trust, fifteen start a new search. So do thirty frames without a scene, because after a loading screen the same place in memory may mean something else.

Every frame is checked until the camera is certain, one in eight while nothing moves, then one in sixteen until the first doubt.

### Camera log

`DXMT_IDV_CAMERA=v1` in the runtime's `environment` writes what the search and the check find into the log, with or without a package. Without a package the picture stays the same. It logs the camera and never the matrix or the place of an object.

```
IDV camera choice 0: combined at b3+320 of 432 columns, in 192 of 192 draws, near 0.1 far 500, FOV 45.00, aspect 1.778
IDV camera usable: combined at b3+320 of 432 columns, in 192 of 192 draws, ...
IDV camera f=1234 eye 40.1 2.2 -70.3 forward 0.1 -0.2 -0.97 up ... FOV 45.000 near 0.1 far 500 jitter 0.00 0.00 px, 127 of 127 draws, certain
IDV camera check, moving, 270 frames, points move 13.4 px, at most 40.0. Median error and share within 1%: found 0.004% 98.8%, no motion 0.53% 74.5%, one frame late 0.056% 96.9%, a pixel off 0.079% 98.4%. Hidden ...
```

- The place reads as slot, offset in bytes, size of the buffer and layout. Several choices mean that several matrices look like the camera. The check picks one and says so.
- Read only the lines with `moving`. A right camera has a far smaller error than all three controls. A camera that is only as good as `one frame late` is that of the frame before.
- `Hidden` is the share of points behind something nearer, for the first three cases. They count in no error.
- `not found` lists the buffers, and how many draws had a perspective matrix of their own. If all are different, there is no shared camera to read.
- Not seen: buffers filled by the GPU or by a copy from another buffer, matrices in other resources than constant buffers, and deferred contexts.
- `DXMT_IDV_CAMERA=every` logs the camera of every frame and every check, for tests with a known camera.

### Effects for the scene of a game

**Locked: none of these effects can be switched on.** They have frozen a whole Mac. A `--graphics` build contains nothing of them. They are only in a build made with `render/build.sh BASE --scene`, and there they are locked. The section "Locked" says what is known, and the rest of this chapter describes them as they are built and were measured before.

#### Locked

**What happened.** The effects ran in Identity V for the first time on 2026-12-25, on an M3 Pro with 18 GB. The Mac froze twice, and the second time it ended in a kernel panic, because the window server no longer answered.

**What is known.** Both times one command buffer of the game never ended, and no error or restart of the GPU was reported. With all effects off the game ran for 52 minutes without trouble. Both freezes came one to two minutes after the shadows and more effects were switched on in the running game. Before the first one they had run from the start for almost ten minutes, and Light Shafts alone for some minutes more. Neither a busy GPU nor a scene change is needed for it. Two cases are few, and which pass hangs is not proven.

**The suspects**, from reading the code:

1. The acceleration structure of the characters. It is built anew in every frame and holds triangles without an area for everybody who is hidden. Above 16,384 triangles Metal builds it in another way and was seen to lose hits in such a structure. The benchmark has 9,824 triangles, the game had up to 146,000.
2. The structures of the scenery, in which things that were taken out leave triangles without an area until a quarter of a chunk is empty.
3. Captured positions that are numbers but far too large, and as a weaker one the number of rays for one pixel.

**Before the lock may go:** the freeze is reproduced offscreen, under a guard that ends the program when a command buffer does not end, and it is fixed there. The test scene has more than 16,384 triangles of characters. Then an hour of play without trouble.

**How it is locked.** The builds that people use leave the code out: only `--scene` applies the four patches. In such a build [SceneSwitch.hpp](render/SceneSwitch.hpp) offers no effect and hears neither the settings file, the menu nor the test variables, so nothing is captured, traced or shown by them, and the menu View > Picture Effects does not appear. The late camera is locked as well: the capture ran in both freezes, and in the game this camera never had a frame. If somebody asks for an effect, the log says so once: `IDV Scene: locked`. A launcher shows switches only for a runtime whose `runtime.json` has `graphics.dxmt.sceneEffects` = `v1`, and no script writes that entry. The native side asks for the same word again before it makes anything that traces, or a late camera. Whoever looks for the fault finds the variable that opens the lock in SceneSwitch.hpp, and no test sets it. `d3d11-characters.c` and `late.py` end at once without it, `check-identityv-shadows.py` and `check-identityv-lighting.py` then only compile their programs. With it all four can freeze the Mac.

Some points of the last review are open as well: in rare cases a character covered by fog, smoke or something close in front can still be told apart.

#### What the effects do

[scene-base.patch](render/scene-base.patch) finds out what the game draws: the camera, the characters with the positions of all their vertices, and what stands still. Each effect has its own switch, which works while the game runs, and is off by default. All but the late camera trace rays, so they need a GPU of the family Apple9 (M3 and later). On an older one, and in a game whose scene DXMT cannot follow, the picture stays as the game drew it.

| View > Picture Effects | In the settings file | Strength, without a line | What it adds |
| --- | --- | --- | --- |
| Character Shadows, Control-Command-K | `shadows = on` | `shadow`, 70 | Characters cast a soft shadow away from the sun, on the ground, on each other and on themselves, and a dark contact under their feet |
| Late Camera, Control-Command-L | `late = on` | none | On a display with 120 Hz the second refresh of a frame shows it as the camera would see it half a frame later. With `late_mouse = on`, only in the file, both refreshes are turned to where the mouse is now. See [Late camera](#late-camera) |
| Reflections | `reflections = on` | `wet`, 50 | Puddles on floors and ground show people, lamps, walls and the sky. A higher number makes more of them |
| Lamp Light | `lamps = on` | `glow`, 50 | Lamps, fires and lit screens throw their light on what stands near them, as far as nothing stands between. It ends between 15 and 20 m from the camera |
| Light Shafts | `shafts = on` | `haze`, 50 | Light of the sun and of lamps in the haze, interrupted by people and scenery |

**Switches**, once the lock is gone. The menu is in the game's window (runtime patch `0176`) and shows only what this runtime and this Mac can do. The settings file is `idv-effects.txt` on the prefix's C: drive, as described above. It is read every second, with or without a package. [package.py](render/package.py) names it together with a package. A runtime without one has to name it itself, as `DXMT_IDV_CONTROL` in the `environment` of `runtime.json`.

```
shadows = on           # or off. Without a line, or without the file, everything is off
shadow = 70            # strength, 0 to 100. 0 is off
late_mouse = on        # the late camera also uses the mouse. Only here, not in the menu
sun = auto             # or azimuth and elevation in degrees, for example 316 46. Only here, not in the menu
```

The menu wins until the file changes.

**When the picture stays as the game drew it, with an effect on:** without a proven camera (see above) or the scene's depth, as in menus and loading screens; in the first frame after a cut; below 320x180 and above 3840x2400 pixels. After a cut no sun throws a shadow for up to ten frames. Reflections, lamp light and light shafts wait until a quarter of the picture is recognised as scenery, about half a second after a cut, another map or a pause. When frames come late because of the GPU, those that trace take fewer rays or a lower resolution, and more again when there is room.

**What it cost** in idvbench on an M3 Pro, scene of 1663x1043, 9,824 triangles of characters:

| | GPU for a frame | CPU for a frame | Memory while on |
| --- | --- | --- | --- |
| Knowing the scene, part of every line below | 0.1 ms | about 0.1 ms | 3 to 6 MB |
| Character Shadows | 2.8 ms | not measured alone | 30 to 40 MB |
| Reflections, Lamp Light and Light Shafts, all three | 3.7 ms | not measured alone | about 70 MB, and up to 130 MB for the scenery of a large map |
| All four that trace | 5.4 ms | about 0.5 ms | the sum |
| Late Camera | 1.3 ms, and 1.5 to 1.6 ms for each refresh | not measured | not measured |

The processor's time is an estimate from the number of instructions, for all threads on fast cores at full clock. When macOS puts them on the slow cores, as it does now and then when there is little to do, the same work takes two to three times as long. With the first rays of a process Metal reserves some 230 MB, and the GPU stands still meanwhile. These rays are traced on a queue of their own before an effect begins.

#### What stays when everything is off

The picture is that of a runtime without these patches, byte for byte, and nothing of them runs on the GPU. That holds while they are locked, too. What the lock leaves in a `--scene` build is a few comparisons in each frame and each draw, and one look at the settings file if a runtime names one. A `--graphics` build has not even that.

Without the lock four small things stay, or no switch would work in a running game: once a frame the game's thread asks for the menu's choice and Present looks at the switches, the code of each new vertex and pixel shader is read once, and a thread reads the settings file every second. After the last switch went off, or while the window is covered, what an effect holds goes with the next frame, and what is known of the scene thirty frames later. The camera has to prove itself again after that. Two things stay longer: what Metal has reserved for rays, until the game pauses or ends, and the pipelines that ran the game's vertex shaders a second time or blended another alpha, until the device goes.

#### Fairness

Nobody who cannot be seen should be told of by an effect. What the picture shows is measured for each part of a character (one draw), and the part counts in shadows, lamp light, haze and reflections by that measure. The late camera shows nothing that the game's own picture does not hold. A part of which nothing can be seen gives the rays no triangles. Three things count:

- **Its pixels.** One counts if its depth is that of the picture but for one step of a depth buffer with 24 bits. That is 0.1 mm at 14 metres with a near plane at 10 cm, and 1.2 mm with one at 1 cm. Pixels that scenery hides, or that the figure leaves out while it dissolves, lower the share. A mirror shows a character only where the picture shows that very place.
- **Its colors.** Fog and smoke are in the color only, never in the depth. So the color has to jump at the edges of the part, beyond the gradient on both sides and the grain that lies over the whole picture. With less than 2 of 255 levels on average it counts as covered, from 6 on as seen, and between them in part. For lamp light, haze and reflections a covered figure is taken out of the scene, so that there is neither light on it nor a hole in its shape.
- **Its own.** Nothing is lent to other parts because they are near. Only parts with one upload of bones, which nobody else may have twice, and whose middles are within a metre of each other seen from above, are one figure and share their pixels.

What is seen falls at once and rises within 0.3 seconds. The tests show it offscreen, for a figure behind a wall, 4 mm behind a sheet, 0.35 metres behind a wall with a visible one on its other side, two metres behind one that shares its bones, in full fog at 5 to 40 metres and in smoke: the shadows leave the picture as it is without the figure, and with all four that trace at most one level of 255 is left of a figure in full fog. Something that nobody has recognised as a character becomes scenery only with pixels of its own, also after ten minutes behind a wall.

**What is left over:**

- A flat face that lies behind another one by less than that one step of the depth counts as seen, if it also has another color than its surroundings.
- A figure whose edges can be seen in one place only, for example a foot below the smoke, throws a part of the shadow of that whole draw.
- The shadow of somebody visible that falls on somebody covered by fog or smoke follows their shape, not that of the ground behind them.
- A figure that nobody has recognised gets the light of scenery, so nearer than 20 m to the camera fog does not hide it from a lamp's light.
- Where the scenery behind a figure in the fog is not known, the pixels at both sides stand in for it, which is right for one plane only.
- Two people under one name who stand within a metre of each other share their pixels, and two of the same shape count as one for the game's own shadow map.
- A stiff thing of more than half a metre that a figure carries, and that stood still in plain sight, counts as scenery at that place until the picture shows that it is gone.

#### Left out on purpose

- Scenery casts no shadow in the light of the sun, because its shadows are in the game's textures already. Where a wall keeps the sun away, the shadow of a character would darken a second time. It does not once the scenery is known, which is so while Reflections, Lamp Light or Light Shafts is on.
- Lamps add little to scenery and more to characters, and of the sun's light in the haze only the difference to its surroundings is added, for the same reason.
- Whom the game gives a shadow itself gets only the contact from us. A depth texture into which the game draws three parts of characters, and which the scene's shaders read in the same frame, is its shadow map, and the shapes that are drawn into it have their shadow.
- Red lamps count only above 70 percent of each effect, because red is a warning in Identity V.
- The sun never stands lower than 35 degrees, or the shadows would be longer than the place.
- When in doubt a draw is no character: with blending, without a pixel shader that writes the color or with a color masked out, behind a stencil test that can reject, with clip distances, with anything that the vertex shader writes itself, with triangle strips, tessellation or geometry shaders. So a figure that the game fades out has no effect. A part with a depth bias casts no shadow.
- A part that is hidden completely casts nothing while the rest of the same figure is seen, unless its bones tell that they belong together. Legs behind a crate have no shadow then. The same goes for a part with the colors of its background, such as a black coat in front of a black wall.
- Leaves and other draws that leave out pixels, things under half a metre, and whatever its vertex shader may bend are no scenery.

#### What the game has shown, and what is not known

Almost all tests ran in [idvbench](../../tests/idvbench/README.md) and offscreen. The two sessions in Identity V, with `DXMT_IDV_SCENE_LOG=v1` in the runtime's `environment`, answered a part:

| Question | Line in the log | Seen |
| --- | --- | --- |
| Are the characters found? By name (BLENDINDICES) at once, by an index from the vertex within a second, bones in a texture not at all | `IDV Scene f=`: draws and visible | Yes, up to 80 draws in a frame |
| Are they refused, because the game draws them with a stencil test, blending or a depth pass of its own? | `IDV Scene refused blend=.. stencil=.. color=..` | Some for blending and for a color masked out, none for the others |
| Is the sun where it was in the recorded frames, in slot 2 at byte 80? Else shadows come from a wide cone above. `DXMT_IDV_LIGHT=slot:byte` names another place | `IDV Shadows: the sun is at` | Yes |
| Is there a late camera? Only if the game does not need the alpha of its back buffer | `IDV Late:` | No: `refused for good: a shader may read the back buffer`, without a single frame |
| Can enough of the scenery be proven rigid? Below 25% of the picture reflections, lamp light and shafts wait | `IDV Scenery: .. fits P% .., effects in` or `wait`, and `bends=` | No such line at all, so nothing was recognised, and many draws counted as `bends` |
| Do the figures stand out from the game's fog as much as in the tests? Else their shadows are weak or missing | the picture | Not known |
| Does the game draw shadows of its characters in a way that is not recognised, for example blurred before the scene reads them? Then both are there | the picture | Not known |

Not tried either: a click in the menu of a real game window, two devices at once, a window that changes its size with effects on.

#### How it works

**Order in a frame:** character shadows, material package, occlusion or NNAO, lamp light with reflections and light shafts, picture package, the copy for the late camera, then the interface of the game. SUPER, Anime4K and Detail work on the finished picture.

**One scene.** Only draws into the depth texture count that the last composite has read. What the game draws into another one, for a mirror or a portrait, has no say in the camera, the sun or the characters. [SceneFacts](render/SceneFacts.hpp) hands the scene to the effects, and its `generation` is another number after a cut, half a second without a scene, a covered window, another depth texture or work of the GPU that failed. Then nothing of the last frames is used any more. The camera is searched anew only after another depth texture, 30 frames or five seconds without a scene, see [SceneEpoch](render/SceneEpoch.hpp). An effect announces itself with `SceneSwitches::offer`, for the device whose thread calls. Until then its switch does nothing.

**Characters** are draws whose vertex shader reads an input called BLENDINDICES or BLENDWEIGHT. A shader that reads constants through an index from the vertex may serve scenery too, so its draws are first looked at: four vertices in the world, until the thing has moved by itself. Then the draw is run a second time with a variant of the shader that writes the clip positions into a buffer. Every draw waits until its pipeline is built, at most two new ones a frame and none while the game waits for its own. Indices are copied when they are measured, unless the game has declared their buffer immutable. A thing with bones by name that never moves, such as a gate, is a character with `moves` off, and more than 64 equal things without such names are scenery.

**Limits.** Characters that are known are handed over in every frame, up to 1,024. Of the draws that nobody knows yet some 64 a frame are looked at, of those that might be scenery 512, and all of them have a turn. 3 million indices run again and 4 MB of indices are read or copied in a frame, and one draw may have a million positions. Whatever is no known character stops at half of that. What lies beyond is counted as `budget`.

**The sun.** `auto` takes the direction that the scene's pixel shaders share at one place of their constants, if it stays where it is while the camera turns by eight degrees. After a cut, a pause or on another map the proof begins anew, only the very same direction is taken again within five frames. In a game without it the light is a wide cone from above. [SunFinder.hpp](render/SunFinder.hpp) has the rules, [OwnShadows.hpp](render/OwnShadows.hpp) those for the shadows that the game draws itself.

**The tracer.** [SceneTracer.hpp](render/SceneTracer.hpp), [scene_tracer.c](render/scene_tracer.c) and [scene_bodies.c](render/scene_bodies.c) make the triangles and structures for everything that traces, [scene_tracer.h](render/scene_tracer.h) is the interface. At most 127 parts of characters and 120,000 triangles, those that were seen in the last known frame first. A crowd that comes into view at once can be incomplete for two or three frames. The shadows are [Shadows.metal](render/Shadows.metal) and [shadow_tracer.c](render/shadow_tracer.c), the other three effects [light_tracer.c](render/light_tracer.c), [Lighting.metal](render/Lighting.metal), [LampLight.metal](render/LampLight.metal) and [LightShafts.metal](render/LightShafts.metal). All rays are traced in kernels: the first one in a fragment shader makes Metal reserve 500 MB more.

**Scenery.** The game never says what stands still. [SceneryWatch.hpp](render/SceneryWatch.hpp) picks at most 40 draws with 100,000 triangles a frame, and only those whose vertex shader does nothing but move everything alike and whose vertex buffers never change. A single branch by a vertex or data for each instance is enough to be left out. Their positions are captured like those of characters. [scenery_store.c](render/scenery_store.c) keeps what is at the same place some frames later and has at least 24 pixels of its own in the picture there, and drops what the picture shows through. It has room for 4,096 things with a million triangles. When that is full, what is farther than 30 m and was not seen for 15 seconds gives way. After a cut, another map or a pause everything is learned anew. If too little is recognised after two seconds, the search goes on in one frame of eight only, unless Character Shadows is on.

**Lamps.** The GPU looks for compact, very bright spots in dark surroundings. [lamp_finder.c](render/lamp_finder.c) believes those that keep their place while the camera moves. Pixels of characters never count. 24 are known, the farthest and longest unseen gives way, and the eight that matter most shine.

**Logs and tests.** `DXMT_IDV_SCENE_LOG=v1` writes a line every 120 frames, `every` one for each frame: draws, outlines, triangles, how many were found again and are in the picture, memory, the GPU's time and the microseconds that the game's thread, the encoding thread and the camera search took. Lines that begin with `IDV Tracer`, `IDV Shadows`, `IDV Lighting` and `IDV Scenery` say when something goes on, off or waits. `DXMT_IDV_SCENE_SHOW` paints into the picture: `tint` for a look at a new game, `mask` and `motion` for tests. `DXMT_IDV_SCENE_OFFER=31` pretends that all features are there. `DXMT_IDV_METRE` says how many units of the game are one metre, as for material packages.

### Late camera

**Locked** like the other effects for the scene, and in Identity V it never had a frame: the game makes a view of its back buffer for shaders. What follows was measured in the benchmark.

The game draws 60 pictures a second, the display shows 120. With `late = on` the second refresh of each frame does not repeat the picture: it shows the frame as the camera would see it half a frame later. With `late_mouse = on` both refreshes are turned to where the mouse is now, which the game shows only one or two frames later.

**The frame.** When the scene is complete and before the interface begins, the back buffer and the depth are kept. The interface stands still, and the picture is `finished frame + share * (late scene - scene)`. The share is how much of the scene shines through a pixel. The interface's draws get another alpha blend that multiplies it up in the back buffer's alpha, with the color untouched ([LateBlend.hpp](render/LateBlend.hpp)). That covers ordinary, premultiplied and added transparency and opaque draws. A draw that needs a share for each color, has a depth of its own (a second scene) or a pipeline that is still being made makes this one frame stand still, and the log says why. No shader changes.

**The alpha belongs to the game.** So it is not touched before 60 frames with a scene, one after the other, have shown that the game does not need it ([LateProof.hpp](render/LateProof.hpp)): no draw that blends with it or writes it alone, no copy out of the back buffer, no clear or write that is not followed, no command list, no second window, and a swap chain that discards its buffer. A frame that breaks this later ends it at once, the log says `refused` with the reason, and it takes 600 frames then. The second time it is over until the switch is thrown (`refused for good`), and so it is at once when the game makes a view of its back buffer for shaders, which could read it at any time. What is left is one frame: of a new kind of draw that needs the alpha, the first one has a wrong color.

**What shines through.** An interface that only adds light leaves the share as it is, so the colors have to be those of the scene too before the finished picture is taken for it. Where such light has filled a color, the pixel stands still. Not seen are light on a scene that is white already, and light that a later draw has darkened again: such a pixel is off for one refresh. Beside the edge of an opaque panel a turn shows what the game's next frame shows there: the scene behind it, at most 5 degrees of it.

**Sharpness.** MetalFX enlarges the finished picture once a frame, as without the late camera, and the late picture is taken from the enlarged one with a filter that keeps fine detail. Only beside and behind the interface, where the enlarged picture is not the bare scene, it comes from the small one.

**The display.** A thread on the native side of winemetal owns the drawables ([LatePresenter.hpp](render/LatePresenter.hpp)). It ticks with the window's display, takes the newest frame that the GPU has finished, looks at the camera, moves the picture by compute on a queue of its own and shows it. When the display says nothing for two refreshes, frames go DXMT's own way, where a drawable may take up to a second to come, as without the late camera. When the game stops showing frames, the picture goes back to its last one within a few refreshes, and nothing more is drawn. In a window it hands each picture over at once. Over the whole display the system may show pictures straight, which is quick but as uneven as the GPU: there it tells each one a time, which is even ([LateHandover.hpp](render/LateHandover.hpp)).

A picture has its turn at a refresh if the GPU is done with it about 3 ms after the refresh before has begun. If not, it and all after it wait one refresh more, for good, until one refresh passes without a new picture. So two things keep this queue short. When pictures are seen later than they could be, one refresh is left out, best one whose picture would hardly differ ([LateClock.hpp](render/LateClock.hpp), `Stairs`). And after each such slip the work begins 0.8 ms earlier, 5 ms at most, and slowly later again while all is well (`Lead`). In idvbench 0.8 to 1.6 ms were enough.

The game waits in two cases, one frame at most each: when it has asked to wait for the display, and when the layer goes back to DXMT.

What this costs and gains, in idvbench at 60 frames on a 120 Hz display, from the moment the mouse was read to the display (each frame is seen for two refreshes, so its second one is 8 ms older):

| | Switch off | The game's own frame with the late camera | `late_mouse`: the camera |
| --- | --- | --- | --- |
| Window | 17 to 19 ms, then 25 to 27 | 27 to 28 ms | 21 ms in every refresh |
| Whole display | 8 to 9 ms, then 16 to 17 | 24 to 31 ms | 22 ms in every refresh |

So everything but the camera's turn is seen 9 to 23 ms later than without, and in a program as light as idvbench (1 ms of processor between mouse and Present) the camera is not newer either, only smoother. Whatever a program computes between reading the mouse and Present is added to the first two columns and not to the last. Tried and dropped: the layer's display sync, a minimum time from picture to picture, a hand-over at a fixed moment, and frames that the GPU has not finished yet; each was older or uneven in at least one run.

A game that waits for the display (`SyncInterval` above 0) is held at two frames ahead, as the drawables did.

**The camera.** [LateAim.hpp](render/LateAim.hpp) carries the motion of the last two frames on as a screw, as far as such motion has been steady lately. For the mouse, Wine keeps the movement that this process receives and up to where the game has read it, while somebody asks (patch `0177`). A tool that turns a gamepad into a mouse is another process: its movement is not known early, and the late camera follows the game's own cameras then. [LateMouse.hpp](render/LateMouse.hpp) learns gain, smoothing and delay from the last seconds and is used only while it predicts the real cameras with a fifth of the error of no prediction. In a menu it is let go within two frames, also after a rest, and also when the game does not read the mouse there at all. With `late_mouse` off nobody looks, so Wine notes nothing. It does not go beyond the pitch at which the camera last stopped while the mouse went on. [LateArm.hpp](render/LateArm.hpp) finds the point behind which the camera hangs, so the own character stays where it is.

As the game drew it, without a late camera: no proven camera, a cut, a zoom, a menu, a cut scene, a window that is covered or being resized, a second window, HDR, a gamma ramp, a game as fast as the display. Nothing is moved by more than 5 degrees.

What cannot be right: names and marks that the interface pins to the world stand still for one refresh; mist, sparks and glass move with what is behind them, only the glow close around something as bright as a picture can be goes with that; shadows of characters stay at 60; what a turn uncovers is made up from the background beside it.

`DXMT_IDV_LATE_LOG=/path/table.csv` writes a line for each picture (when it was looked at, encoded and seen, how far it was moved, GPU time), `DXMT_IDV_LATE_DUMP=/folder` the pictures of a frame on which the program rests for a quarter of a second. Both are for tests.

### Patches of the renderer

[build.sh](render/build.sh) applies them in this order. The effects and logs are described in the sections of this file. The others are corrections and savings that do not depend on a game, and each one explains itself in its head. The division patch of the shaders is `0022` in [patches/dxmt](../../patches/README.md) and comes with the base build. Their tests are in [tests/runtime](../../tests/runtime), draw offscreen and print `ok` or `FAILED`.

| Patch | Purpose | Test |
| --- | --- | --- |
| `presenter` | Sharpening of the finished picture | `check-identityv-render.py` |
| `depth`, `flow` | Finds the depth of the scene for the effects, and its log. Not with `--super` | |
| `comparison` | SUPER, and the picture split for comparison. Not with `--depth` | |
| `ssao` | SSAO and NNAO on the depth that was found. From here on only `--ssao`, `--graphics`, `--timing` and `--scene` | |
| `live` | Anime4K, Detail and packages, switched while the game runs. From here on only `--graphics`, `--timing` and `--scene` | `check-identityv-package.py` |
| `camera` | Finds the camera of the game for material packages, and its log | `check-identityv-camera.py` |
| `pipelines` | Pipeline log | `check-identityv-pipelines.py` |
| `cached-dynamic` | Dynamic buffers and textures without write-combined memory, which is slow for the ordered stores of FEX | `tests/perf`, `draws` |
| `index-key` | An ordinary pipeline is not built again for another index format | |
| `worker-growth` | More threads build pipelines when many wait | `d3d11-pipelines.c` |
| `worker-exit` | The end of these threads cannot miss one | |
| `index-draws` | An indexed draw does not use a geometry or tessellation pipeline made without indices | `d3d11-pipeline-cases.c` |
| `output-key` | Two stream output layouts no longer share a pipeline | `d3d11-pipeline-cases.c` |
| `release-order` | A device that goes away waits for the GPU and for the threads that build its pipelines, but never on a thread of a queue or while the process ends | `d3d11-pipeline-cases.c`, `d3d11-last-reference.c` |
| `failed-pipelines` | A draw or dispatch whose pipeline Metal refused is left out, instead of running with the pipeline of another | `d3d11-pipeline-cases.c` |
| `depth-readers` | A shader or copy that reads a depth buffer sees a clear before it, and none after it | `d3d11-depth-passes.c` |
| `pass-merge` | Passes join across a depth clear and a read-only depth view, unless a shader samples the depth buffer | `d3d11-passes.c` |
| `typeless-compression` | Typeless render targets keep Metal's lossless compression until a view needs another format | `d3d11-typeless-views.c` |
| `resolve-order` | A resolve does not overtake a copy into its target | `d3d11-pass-order.c` |
| `uav-order` | The next draw sees what a shader wrote through a UAV or by stream output, and no earlier one does | `d3d11-pass-order.c` |
| `initializer-retry` | The content of new textures is not lost when many are made at once | `d3d11-texture-init.c` |
| `pipeline-inputs` | Depth switched on without a pixel shader, and the sample count of draws without targets, make a new pipeline | `d3d11-pipeline-cases.c`, `d3d11-no-targets.c` |
| `pass-size` | Draws without targets reach to the end of their viewport | `d3d11-no-targets.c` |
| `scene-base` | Only with `--scene`, as the next three. What DXMT knows about the scene, and the switches of the effects for it with their lock, see above | `check-identityv-scene-lock.py`, `check-identityv-characters.py`, `check-identityv-shaders.py`, `d3d11-characters.c` |
| `character-shadows` | Shadows of characters, and the rays for all effects. After `scene-base` | `check-identityv-shadows.py`, `check-identityv-sun.py` |
| `realistic-lighting` | Reflections, lamp light and light shafts, and the scenery for them. After `character-shadows` | `check-identityv-lighting.py`, `check-identityv-scenery.py` |
| `late-camera` | Between two frames the display gets the newest one again, seen from the newest camera. Last, after all other effects | `check-identityv-late.py`, `-late-display`, `-late-interface`, `-late-mouse`, `-late-input`, `tests/idvbench/late` |
| `timing` | Frame times in the log, only with `--timing` | `check-identityv-timing.py` |

Known weaknesses that are older and still there:

- If Metal has no memory left for an upload, the initializer keeps the empty block and the resource stays without its content.
- An indirect draw with a geometry or tessellation shader whose pipeline Metal refused is left out, but its arguments are still converted.
- A program that releases its last reference to a device in the `DllMain` of a library that `FreeLibrary` unloads can hang, because the threads of the device need the loader to end.
- Draws that depend on each other through a UAV that stays bound are ordered within a tile only.

### Pipeline log

`DXMT_IDV_PIPELINES=trace` in the runtime's `environment` says what it costs when something is drawn for the first time. Without it nothing changes. It logs times and the first digits of shader sums. [PipelineTally.hpp](render/PipelineTally.hpp) has the rules.

```
IDV pipelines: waited 38.9 ms for tessellation vshs_c2e7146b+ds_d0568075+ps_7fa0f695, needed 0.1 ms before: 2 new shaders, 0 from the database, ..., state 34.6
IDV pipelines: frame of 64 ms, waits in it 10
IDV pipelines: in 10.0 s 97 built, ... 82 waits, 1290.1 ms, longest 72.0, 58 over 4 ms; 194 shaders, 0 from the database, ...; states 2190.3 ms, 97 compiled by Metal, 0 of them with known shaders, waits for those 0.0 ms; ...
```

- A wait is an encoding thread standing still for a pipeline. Every device has one, and each wait counts with its own length. The waits in a frame are the time in which any of them stood still, counted once. Waits over 4 ms and frames over 50 ms with a wait in them get a line, everything else is in the sums every ten seconds.
- `in the queue` is the time before a worker took a task. A pipeline can queue twice, the second time when its shaders are ready.
- `from the database` are shaders translated in an earlier session. `compiled by Metal` are pipeline states that took over 5 ms. From Metal's own cache one takes 2 ms at most.
- `with known shaders` are those that Metal compiled although every shader was in the database: a known shader in a new state, or a function that Metal's cache has lost. That happens after an update of macOS, and when two processes of one name run at once. The second one writes `functions1.*` beside `functions.*`, and a later start does not read it.

[d3d11-pipelines.c](../../tests/runtime/d3d11-pipelines.c) makes up to 1600 distinct pipelines for such measurements.

Omit the option for the original v1 presenter. The `--depth`, `--super`, `--flow`, `--ssao` and `--timing` builds are separate diagnostic or comparison profiles, and `--scene` is for work on the locked effects. Only `--graphics` produces the graphics-detail-v2 runtime for the main launcher. Test with the launcher's disposable graphics guest before deploying a new candidate.

## Input and build boundaries

- [finewine-sources.lock](../../finewine-sources.lock) is checked against the reviewed digest in [sources-lock.sh](../lib/sources-lock.sh). Conflicting environment pins, shortened commits, alternate lock paths, warning-only mode and external Wine trees fail. Tool installation is separate. No automatic dependency upgrade is performed.
- Each build starts in a fresh private directory under `build/idv.XXXXXXXX`. Stage seven archives and four wheels under `build/identityv-inputs`. The build rechecks each SHA-256 before and after copying.
- [cache-git.py](cache-git.py) stages eight Git trees and seven exact gitlinks over HTTPS. FEX uses fmtlib/fmt, ericniebler/range-v3, FEX-Emu/rpmalloc, martinus/unordered_dense, Cyan4973/xxHash and Sonicadvance1/cpp-optparse. DXMT uses misyltoad/mingw-directx-headers. It never follows nested submodules or branches. The offline phase recreates indexes from the local packs, runs strict Git object checks, verifies the selected commits and checks for modified files.
- [mesa-requirements.txt](mesa-requirements.txt) fixes CPython 3.15 ARM64 wheels and pure Python wheels by version and SHA-256. The installer accepts no source distributions or dependency resolution. Staging and offline installation use the same hashed requirements.
- The separate [sandbox profile](build.sb) denies network access during compilation and restricts writes to the private build tree and device sinks. It limits reads from home and mounted volumes outside the checkout. The OS, local build tools and checkout remain trusted. This is a process sandbox with shared host services, not a virtual machine.
- The output includes the source, host and Python lock files under `finewine-runtime/share/finewine`. Keep `inputs.log` and `compile.log` with the build. Local changes to patches or scripts also affect the output. Pin changes require reviewing the source, updating affected inventories and their hashes, refreshing both lock digests in the shell loader and license catalog, then rerunning tests. Never refresh a digest solely to silence a check.

## What to verify before switching

The target retains ARM64 Wine, both FEX translators, both DXMT DLL sets, the Metal bridge, KosmicKrisp, SDL2, FreeType, GnuTLS, libtasn1, GMP and Nettle. It uses direct library archives. Steam integration, GLDirect, mtld3d, DXVK, vkd3d-proton, MoltenVK fallback, Wine Mono payload, NVIDIA shims, GStreamer and host FFmpeg libraries are omitted. Wine's own Windows-side FFmpeg code remains pinned by the Wine commit. The profile is for the launcher that sets `FINEWINE_VULKAN_DRIVER=kosmickrisp`.

Verify [candidate layout](verify.py), selected signatures, x86 and x64 execution and D3D11 using disposable prefixes before changing the live selection. Check Loading Bay login, video, audio, controller input, training and restart on a separate working copy. Wine's built-in D3D9, OpenGL and Media Foundation modules must be present. Their presence cannot establish codec or game compatibility. Keep the previous runtime available for rollback and leave the app-only build separate until the runtime passes.
