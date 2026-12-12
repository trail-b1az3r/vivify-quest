# Geometry CPU Patch V4

Status: work in progress. This document defines the V4 acceptance contract; it does
not claim that the generalized CPU lowering described below is already implemented.

## Goals

V4 is a hybrid geometry path, not an attempt to pretend every Direct3D geometry
shader can be executed as an ordinary vertex shader.

1. Preserve the V3 CPU-lowered triangle path for shaders it already handles.
2. Extend CPU lowering only for geometry programs whose primitive and emission
   structure can be represented by a static Unity mesh.
3. Route translated programs with dynamic or unsupported emission behavior to
   the existing per-eye renderer when a compatible PC shader donor is available.
4. Retain a deterministic flat-mesh fallback when neither path is safe.
5. Keep the geometry low-FPS watchdog and add explicit mesh-expansion budgets.

## Routing order

For each shader variant, choose the first route whose preconditions are proven:

1. **Native geometry**: use the native multiview path only when the target runtime
   and shader variant support it. Do not infer support from successful GLSL
   compilation alone.
2. **CPU lowering**: use the V4 lowering path only when the analyzer can prove
   the source topology, output topology, emission layout, interface variables,
   and resource behavior are in the supported subset.
3. **Separate-eye rendering**: preserve the translated geometry stage and render
   the scene once per eye when the PC donor and shader translation are available.
   This is the preferred route for dynamic emission patterns that cannot be
   represented by a static mesh.
4. **Flat fallback**: link the vertex and fragment stages without the geometry
   stage. Preserve an eligible uniform-only early-return gate and explicitly
   initialize fragment varyings that were previously written only by the
   geometry stage.
5. **Stand-in/refusal**: if the vertex stage cannot be projected safely or the
   shader cannot be translated, retain the existing stand-in/refusal behavior.
   Never emit a partially translated shader.

## CPU-lowering subset targeted by V4

The initial generalized CPU path should remain deliberately conservative:

- Input primitives: points, lines, and triangles, each expanded per primitive.
- Output primitives: points, line strips, and triangle strips.
- A finite, statically declared output ceiling, initially capped at 16 vertices
  per input primitive (the cap must be checked against the device's GLES limit).
- A statically knowable sequence of `EmitVertex` and `EndPrimitive` operations.
- Structured branches are allowed only when every branch has the same output
  topology and emission-slot layout. Branches may change positions and varyings.
- Constant-bounded loops may be unrolled only after proving their bound and
  resulting emission count. Dynamic or data-dependent loops are not CPU-lowered.
- All geometry inputs and outputs must have understood types and interfaces.
  Preserve interpolation qualifiers and every emitted varying.
- The initial subset does not include geometry invocations, multiple output
  streams, transform feedback, append/consume buffers, atomics, image writes,
  barriers, unknown system values, or other externally visible side effects.

The analyzer must reject a program by a named reason when any precondition is
unknown. A rejection is not a conversion failure: it advances to separate-eye
rendering or the flat fallback.

## Mesh representation

The CPU mesh builder expands each source primitive into isolated input vertices
and stores the complete primitive input in reserved UV channels, plus a stable
primitive/corner identifier. It also creates output slots for the proven
emission layout. For line-strip and triangle-strip outputs, it converts the
static strip sequence into ordinary line/triangle indices, respecting each
`EndPrimitive` boundary and triangle-strip winding alternation.

The output-slot count, index count, and byte size must be calculated with
checked 64-bit arithmetic before allocating Unity arrays. Refuse expansion when
any configured per-mesh vertex, index, or byte budget would be exceeded. Never
silently truncate geometry. Cache prepared meshes by source mesh identity and
V4 layout signature; restore original meshes when the map unloads.

Preserve source submeshes, bounds, normals, tangents, UV0-UV3, colours, and
other supported vertex streams. If a required stream cannot be copied safely,
reject preparation for that renderer and use the next rendering route.

## Separate-eye path

A translated geometry program outside the static CPU subset should not be
flattened merely because CPU lowering rejected it. If a PC donor exists, prepare
the existing per-eye shader donor and use the Separate-Eye Renderer. Dynamic
emission and data-dependent output counts belong here because the GPU geometry
stage can decide the output topology at draw time.

Do not automatically force separate-eye rendering for every map. Keep native
multiview as the fast path, and use the per-eye route only for maps/variants
whose metadata proves they need it. Retain the current low-FPS suspension path.

## Flat fallback and flat-output protection

The flat fallback is an intentional compatibility mode: it draws the source
mesh with the pass's vertex/fragment shading when the geometry effect cannot be
reproduced. It must never leave a fragment input that only the removed geometry
stage wrote as an undefined GLES varying.

The V4 groundwork in this branch changes the dropped-geometry linker to:
- declare missing fragment varyings on the vertex stage;
- wrap the original vertex `main` and write zero to those missing varyings after
  it returns;
- leave native geometry pipelines untouched;
- retain the existing `WithProjectedPosition` path for vertex programs that
  delegate projection to the geometry stage; and
- retain the existing uniform-only opening-return gate for effects intended
  only for a special camera.

The separate **Flat Screen Guard** is not the geometry fallback. It detects
post-processing blits that collapse the rendered image to a single colour.
Keep its existing 16x16 before/after probes and its opt-out setting; do not
remove or conflate it with the geometry fallback.

## Safety and performance requirements

- Keep the existing low-FPS watchdog (approximately 15 FPS sustained for one
  second) and its renderer suspension / orderly exit behavior.
- Add a V4 mesh-expansion budget and log source mesh, shader, input topology,
  output topology, emitted vertex count, expanded vertex count, and rejection
  reason once per shader/mesh pair.
- Do not disable the watchdog based on successful shader compilation.
- If the watchdog trips, disable the V4, V3, and legacy geometry toggles for
  the current session/map and restore original renderer state on map exit.
- Do not mutate shared source meshes. Prepared meshes are owned by Vivify and
  must be released with the map/bundle lifecycle.

## Required validation before enabling V4 by default

1. Host tests for every accepted/rejected geometry construct and all emission
   boundary cases.
2. Golden GLSL tests plus glslang compilation for every lowered fixture.
3. CPU mesh-builder tests for point, line, triangle, strip winding, submeshes,
   empty output, maximum output, overflow, and budget rejection.
4. Fuzz the GLSL analyzer and geometry metadata parser under ASan/UBSan.
5. Validate shader interfaces and output varyings against reference GPU output.
6. On-headset tests on Quest 2, Quest 3/3S, both eye images, and sustained frame
   time / memory measurements.
7. Keep V4 opt-in until the complete matrix passes; V3 remains the stable
   fallback during the experiment.

## Work completed in this branch

- The CPU triangle lowerer now safely unrolls canonical integer `for` loops
  starting at zero with a compile-time bound of one to three and a unit
  increment. It accepts the result only when the fully expanded source still
  contains exactly three `EmitVertex` operations. The host fixture includes a
  three-iteration loop that is lowered and linked with glslang.
- Dynamic/data-dependent loops, nested loops, `break`/`continue`, output
  counts other than three, and other input/output topologies are still refused
  by the CPU lowerer. They must use the retained GPU geometry path or flat
  fallback.

- Added deterministic zero initialization for fragment varyings that become
  unprovided when the geometry stage is dropped. This removes undefined
  flat-fallback output without changing native geometry pipelines.
- When the CPU patch is forced but a geometry program is outside the current
  CPU-lowering subset, Vivify now keeps the complete translated geometry stage
  if the DXBC-to-GLSL translator supports it. The runtime can then use the
  existing native geometry routing or automatically prepared Separate-Eye
  donor. This preserves the shader's GPU-side control flow and emission
  behavior instead of immediately flattening it.
- If the geometry stage itself cannot be translated, the deterministic flat
  fallback remains the final compatibility path.

This is **partial arbitrary-GS support**, not universal geometry shader
emulation: it is bounded by the DXBC translator's supported instruction and
resource subset, and by the Quest runtime's native/per-eye geometry support.

## Not yet implemented

- Generalized primitive/topology analyzer and CPU GLSL lowering for output
  counts other than three, other input topologies, structured branches, and
  multiple output primitives.
- Per-primitive V4 mesh expansion and strip-index generation.
- A dedicated route-selection report/counter for native, CPU-lowered,
  separate-eye, and flat paths.
- V4 mesh memory budgets and a V4-specific settings migration.
- Host and headset validation of the new preserved-geometry route and
  deterministic varying initialization.
