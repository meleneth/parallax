# Parallax

**A reusable native Vulkan renderer for games that own their simulation.**

Parallax supplies a GPU-driven 3D presentation layer for original games, including
2.5D games with orthographic cameras. It is a rendering library and a standalone
renderer gallery in a single repository, not a game engine.

The first consumers are [Vectorburn](https://github.com/meleneth/vectorburn)
(orthographic side-scrolling combat),
[Null Velocity](https://github.com/meleneth/null_velocity) (perspective racing),
and [Hyperverse](https://github.com/meleneth/hyperverse) (overhead mining and escort).

## Architecture

- `parallax_renderer`: reusable C++ rendering library. The consumer-facing
  CMake alias is `parallax::renderer`.
- `parallax`: standalone executable for interactive fixtures, material studies,
  performance experiments and visual regression scenes. SDL3 owns the window
  and input here; the library accepts an explicitly supplied Vulkan surface
  and does not own the application loop.
- [Manyfold](https://github.com/meleneth/manyfold): cooked asset data, mesh
  and material identities, textures, model hierarchy and named attachment sockets.
- [Fryer](https://github.com/meleneth/fryer): authored and sampled presentation
  effects and reusable shader functions. Parallax renders their submissions;
  Fryer does not own the graphics device.
- [Feral](https://github.com/meleneth/feral) and Cast: scaffold generation and
  structural CMake editing. Native CMake targets remain authoritative.

The host submits cameras, persistent mesh/material handles, instance transforms,
lights and effect batches. Parallax owns GPU resources, pipelines, synchronization,
render passes and frame submission. It does not own ECS entities, simulation clocks,
collision, pathfinding, input mapping, gameplay state or game-specific asset names.
Game integration belongs in the consumer or an optional adapter, not the core renderer.

Support orthographic and perspective cameras from the same scene contract.
The core must not depend on SDL3, EnTT, a physics engine or an application-specific
render snapshot. The initial backend is Vulkan 1.2; do not introduce an artificial
multi-backend abstraction before there is a second backend to support.

## Delivery milestones

1. **Depth-buffered mesh pipeline:** persistent vertex/index buffers, world transforms,
   orthographic and perspective cameras, depth attachments and correct occlusion,
   texture sampling and explicit resource lifetimes. Demonstrate overlapping textured
   rotating meshes and a deterministic inspection fixture in the gallery.
2. **First Vectorburn integration:** replace CPU-projected spacecraft faces with
   Parallax mesh submissions. Preserve the existing simulation, collision planes,
   targeting, HUD, Fryer cues and gameplay balance. Compare against the baseline.
3. **Materials and lighting:** linear-light rendering, directional and point lights,
   normal maps, metallic/roughness materials, emissive surfaces, HDR targets and
   controlled bloom/tone mapping. Asset ingestion is a Manyfold adapter, not a
   second asset cooker.
4. **Articulation and instancing:** independent transforms for authored model parts,
   reusable shared geometry, socket attachments, damage-driven component visibility
   and detachable parts. The host retains authority over state and timing.
5. **Null Velocity integration:** validate perspective cameras, track meshes,
   moving vehicles and high-speed effects. Follow with Hyperverse to validate
   overhead views, mixed sprite/mesh rendering and wrapped-world composition.
6. **Refinement:** shadows, batched/instanced draws, GPU profiling, frame-resource
   budgets, shader compatibility checks and render-fixture regression coverage.

Every major rendering milestone should be demonstrated in a runnable fixture
and integrated into a real consumer as soon as the corresponding API is stable
enough. Do not build a speculative scene editor, scene graph framework or shader
DSL before the rendering contract is established.

## Engineering contract

- Linux-first; Debian Trixie, C++20 or newer (align the implementation with
  consumer toolchains), CMake, CPM, SDL3 and Vulkan 1.2.
- Strict warnings as errors, Catch2/CTest, sanitizers, coverage, clang-format,
  clang-tidy and optional Tracy instrumentation.
- Compile shaders offline to SPIR-V; no runtime shader compiler requirement.
- Explicit GPU resource ownership and bounded frames in flight. Avoid per-object
  GPU allocations during frame submission.
- Deterministic CPU fixtures and reproducible authored assets. Do not promise
  cross-vendor pixel-identical GPU rendering.
- Prefer pinned dependencies and consistent versions across consumer repositories.
- GitLab CI only; no GitHub Actions.

## Bootstrap

This repository initially contains only this README and `bootstrap.sh`. From a
clean checkout of `main`, with Feral installed using its native gem installer:

```bash
bash bootstrap.sh
feral build
feral test
feral run
```

The script generates a native project in a temporary directory, installs the
renderer library and gallery scaffold, and merges the generated histories into the
checkout without replacing this design document. Feral records its capabilities
and commits each logical operation. Nothing is pushed automatically.

The scaffold is intentionally not a working Vulkan renderer yet. Feral's Vulkan
module provisions Vulkan 1.2 discovery, offline shader compilation and matching
Debian build-container/CI packages. For a checkout bootstrapped before the Vulkan
module existed, upgrade Feral and run `feral use vulkan --target parallax_renderer`.
This is a generator-owned migration, not a manual CMake/Docker/CI patch.
The first native renderer and gallery are implemented; see the inspection fixture below.
The sample asset pipeline is a gallery fixture, not a required runtime dependency
for renderer consumers.

Ordinary builds use native CMake and do not require Feral.

## Native depth-buffered gallery

```bash
feral build
feral test
feral run
```

The gallery renders six intersecting, independently transformed textured parts
with a real depth attachment and indexed draws. It submits them without sorting.
**R** reverses submission order; **P** switches orthographic/perspective cameras;
**Space** freezes the inspection pose; **Esc** exits. The window is resizable
and uses drawable pixel dimensions. The title identifies the active mode and GPU.

For a deterministic pose or bounded presentation smoke test, run the built
executable directly (use `feral explain run` to find the active build path):

```bash
./build/desktop/desktop/parallax --inspect --reverse --perspective --frames 8
./build/desktop/desktop/parallax --hdr --inspect --reverse --frames 8
```

The core owns a native Vulkan device, command pool, graphics pipeline, render
pass, swapchain, depth attachment, texture descriptors and persistent device-local
indexed mesh buffers. It borrows a host-created instance and surface. Static
mesh and RGBA8 texture uploads use staging buffers, and release is synchronous.
The renderer currently uses one frame in flight and a per-swapchain-image
presentation semaphore; it recreates drawable resources on resize/out-of-date
results and defers while minimized. Meshes and textures survive swapchain changes.

The internal Vulkan backend is composed of non-copyable resource owners:

| Implementation | Responsibility |
| --- | --- |
| `parallax_renderer.cpp` | Public API facade and dependency-ordered initialization/shutdown |
| `device.cpp` | Device selection, queues, command pool, memory and transfer primitives |
| `resources.cpp` | Persistent meshes, textures, descriptor ownership and staging |
| `pipeline.cpp` | Shader modules, pipeline layout and graphics pipeline creation |
| `swapchain.cpp` | Presentation images, depth attachment, render pass, framebuffers and resize |
| `frame.cpp` | Frame acquisition, draw recording, submission and synchronization |
| `hdr.cpp` | HDR scene, bloom targets, tone mapping and postprocess pipelines |
| `batch.cpp` | Streamed 2D batches, custom shader pipelines and procedural quads |
| `math.cpp` | CPU-only transforms, cameras and input validation |

Private declarations live in `backend.hpp`; Vulkan result and initialization
helpers live in `vulkan_util.hpp`. The facade waits for GPU idle before
destroying owners in reverse dependency order, including on partial initialization
failure. Swapchain recreation never destroys the persistent resource store.
No backend types appear in the public API.

## Consumer integration

Add Parallax as a pinned CMake subproject and link `parallax::renderer`. The
subproject path builds only the renderer library (no SDL, Manyfold, gallery, or
Catch2). Supply the standard offline mesh shaders and optionally the three
postprocess shaders from `shaders/`. With postprocessing enabled Parallax owns
the RGBA16F scene, depth attachment, quarter-resolution bloom, tone mapping,
swapchain and synchronization. The direct path remains available for fixtures.

`FrameLayers` is an optional ordered composition contract: prepare after the
previous frame's fence, background before opaque meshes, foreground after
opaque meshes, and overlay after tonemapping. Custom shader batches can borrow
the native device and compatible render passes during prepare. The renderer
owns all frame scheduling; callbacks must not submit, acquire, present, or end
render passes. Destroy custom resources before destroying the renderer, and
call `wait_idle()` before shutdown. Incremented target generation identifies
resize/recreation. The standard HDR mesh shader interprets RGBA8 alpha as an emissive mask for opaque materials and supports orthographic and perspective views using the frame lighting contract.

The `parallax/batch_layer.hpp` API owns streamed XY vertices, shader pipelines, material storage, additive effects and procedural quad pushes for mixed 2D/3D clients. Games supply shader binaries and CPU batches; no game needs to own a device or submit Vulkan commands.

The public header is `parallax/renderer.hpp`. The host supplies precompiled
SPIR-V for the documented mesh shader ABI (position/normal/UV, 128-byte
model/MVP push constants and one combined image sampler). Feral's shader
function compiles the standard shaders offline for the gallery. The renderer
applies linear-light directional shading with sRGB sampling/presentation.
Current scope: opaque textured geometry, single sample, direct or HDR presentation,
and ordered streamed 2D effects. Full PBR, shadows and instancing are subsequent milestones. The gallery uses original
procedural inspection geometry and texture fixtures; no asset cooker is
implemented in the renderer.

CPU regressions cover camera and transform contracts, input validation and
invalid host handles. GPU presentation requires a Vulkan-capable display and
driver; the bounded executable mode is intended for a real display smoke test.

## Development

CMake 3.24+, C++20 compiler, Git.

Run from the project root:

~~~sh
feral configure
feral build
feral test
feral run
~~~

Feral actions require a clean Git working tree. Generators commit each logical change; status and explain are read-only exceptions.

## Installed capabilities

<!-- feral:capabilities:start -->
<!-- feral:entry:6c6962726172793a706172616c6c61785f72656e6465726572 -->
- Static library `parallax_renderer`; implementation in `src/parallax_renderer/`. Link with `feral link TARGET parallax_renderer`.
<!-- feral:entry:6c696e6b3a706172616c6c61783a706172616c6c61785f72656e6465726572 -->
- `parallax` privately links `parallax_renderer`.
<!-- feral:entry:7573653a73646c333a706172616c6c6178 -->
- Recipe `sdl3` (`release-3.4.0`) links `SDL3::SDL3` to `parallax`.
<!-- feral:entry:636174636832 -->
- Catch2 v3.5.2; run `feral test` or CTest. Tests live in `tests/`.
<!-- feral:entry:7573653a6d616e79666f6c64 -->
- Recipe `manyfold` (`c1ead808f74c7180ff69e959b85bfe284a98d231`) provides build-time functions.
<!-- feral:entry:6173736574733a66697874757265733a706172616c6c6178 -->
- Manyfold cooks `assets/fixtures/` and embeds the bundle in `parallax`. Native Linux/Android only.
<!-- feral:entry:74726163793a706172616c6c61785f72656e6465726572 -->
- Tracy v0.13.1 for `parallax_renderer`; include `feral/profile.hpp`, activate `desktop-tracy`, then run and attach the profiler.
<!-- feral:entry:74726163793a706172616c6c6178 -->
- Tracy v0.13.1 for `parallax`; include `feral/profile.hpp`, activate `desktop-tracy`, then run and attach the profiler.
<!-- feral:entry:7175616c697479 -->
- Strict compiler warnings, clang-tidy and isolated sanitizer profiles (`desktop-asan`, `desktop-ubsan`, `desktop-tsan`, `desktop-lint`).
<!-- feral:entry:6d6f64756c653a636f766572616765 -->
- Run `feral coverage` for native GCC/gcovr HTML and Cobertura reports in the desktop-coverage build.
<!-- feral:entry:6d6f64756c653a636c616e672d666f726d6174 -->
- Run `feral format` to rewrite first-party sources or `feral format-check` to verify them.
<!-- feral:entry:6d6f64756c653a636c616e672d74696479 -->
- Run `feral lint` for compilation-database-based first-party analysis.
<!-- feral:entry:646f636b6572 -->
- Build and test in Docker with `docker build -t project .`.
<!-- feral:entry:6769746c6162 -->
- GitLab CI runs debug, release, sanitizer and clang-tidy jobs. No GitHub Actions.
<!-- feral:entry:76756c6b616e3a706172616c6c61785f72656e6465726572 -->
- Vulkan 1.2 SDK and offline GLSL compilation for `parallax_renderer`; Debian build policy includes the loader, shader compiler and software driver.
<!-- feral:capabilities:end -->


## Materials and lighting

`Renderer::upload_material` accepts an sRGB base-color/emission RGBA8 map,
a linear RGB surface map (roughness, metallic, ambient occlusion) and a linear
tangent-space normal map. Missing surface and normal maps receive neutral
defaults; `upload_texture` remains compatible with original shaders. The HDR mesh
shader uses GGX microfacet distribution, Schlick Fresnel, Smith-style visibility,
energy-aware diffuse shading, derivative tangent frames and bounded emission.
A procedural studio reflection environment gives metal visible broad and narrow
highlights without a cubemap dependency. It is an analytic approximation, not
true image-based lighting; the AO map is not screen-space ambient occlusion.

`derive_material_maps` is an explicit deterministic fallback for color-only
legacy assets; it derives conservative relief, roughness variation and cavity
attenuation from luminance. It is not a replacement for authored normal or
material maps. Consumers choose roughness, metallic and relief strength.

`Frame::lighting` carries world-space key and ambient illumination, perspective
eye or orthographic view direction, and up to 16 bounded-radius colored point
lights. A single uniform buffer is updated after the frame fence, with no
per-light allocations. Consumers select lights from their render snapshots;
Parallax neither owns gameplay events nor advances simulation time.

The gallery's `--hdr` mode demonstrates painted, rough and polished materials
alongside a moving point light. `--inspect` freezes the light and models,
`--perspective` switches camera type, and `--reverse` checks depth ordering.
The direct path remains a baseline. Shadows, measured HDRI/cubemap lighting,
mipmapped material textures and screen-space AO are future work.

## Dynamic geometry and flat layers

`create_stream_mesh` allocates a bounded persistent vertex/index buffer pair.
Submit `Frame::updates` to replace their contents after the previous frame's
fence; empty updates clear the draw. Static assets still use `upload_mesh`.
Vertex tint defaults to white and preserves existing mesh behavior, while
linear RGB and emission multiplier allow procedural geometry to share material maps.

`Canvas` builds solid rectangles, lines and pixel-font text in pixel coordinates.
Use `flat.vert` / `flat.frag` with `BatchLayer` for backgrounds and post-HDR HUDs.
The effect, trail, glow and quad shader pairs are optional unless submitted.
The library does not own a window, input, gameplay or track tessellation.
