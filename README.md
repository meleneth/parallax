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

- `parallax_renderer`: reusable C++ rendering library. The intended consumer-facing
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
clean checkout of `main`, with Feral installed or `FERAL_HOME` pointing to its
source checkout:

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

The scaffold is intentionally not a working Vulkan renderer yet. Vulkan SDK
discovery, offline shader compilation, a real SDL3 gallery loop and the renderer
API will be implemented in the first rendering milestone; those are not invented
Feral modules. The sample asset pipeline is a gallery fixture, not a required
runtime dependency for renderer consumers.

Ordinary builds use native CMake and do not require Feral.
