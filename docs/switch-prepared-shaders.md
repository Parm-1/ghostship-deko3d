# Switch prepared shaders for 3.3

Capture built-in shader programs from gameplay routes and combine their
stage binaries into a deterministic table. Shader variants belong to the
renderer and can appear in many levels. Keep route coverage separate
from the number of unique programs and from the binary payload size.

To build with the checked-in bundle, run
`tools/switch/prepare-libultraship.sh "$PWD/build-switch-deko3d-lus" deko3d prepared`
and use that source directory in the [Switch build](switch-build.md). This
recreates the renderer, embedded loader, bundle and shader input pins.

`tools/switch/generate-prepared-shaders.py` accepts a format 1 JSON
manifest with a `renderer_contract_sha256` and a nonempty `captures` array.
Each capture records a unique `route`, its `renderer_contract_sha256`,
the `trace` path and its `sha256`, a `cache` directory, and a `stages`
mapping from DKSH filename to SHA-256. Paths are relative to the manifest.
The renderer contract digest must come from the same pinned renderer,
shader templates, Prism and UAM inputs used during capture. The generator
checks the declared digest across captures. The capture runner is
responsible for establishing that identity from the built executable.

Pass `--include` and `--report` to select output paths. The generator
validates captured built-in program mappings and stage bytes, rejects
conflicts, and emits a sorted program table and per-route coverage.
Use `git apply --unidiff-zero` to apply the 3.3 embedded-shader-load patch
to Switch LibUltraShip revision `0b87041860689dccfa97e03131005e2ef5519375`.
Reproduce its source from [the 3.1 renderer](https://github.com/Parm-1/libultraship/tree/5d84a21101872f348a4ca67efde8606410befffe)
by first applying `tools/switch/libultraship-deko3d-texture-residency.patch`.
For a capture made with this loader revision, pass its CMake inputs as
`--capture-contract` and the build's `deko3d_builtin_ready_inputs.cmake`
as `--cmake-inputs`. Point `--include` at
`deko3d_builtin_ready_data.inc` in that same directory. The generator
checks the build against the capture's pins and refreshes the backend
and generated include hashes. The Switch build should report
`deko3d prepared shader inputs verified`.

For a prepared package, include the `render96-builtin-shader-ready.on`
marker beside the NRO. Discovery runs omit this marker and clear their
isolated disk shader cache before launch.

With the prepared lookup enabled, matching built-in programs use the
embedded bytes without first opening the disk cache. Programs absent
from the table and custom shaders continue through the normal renderer
lookup and compilation path. The witness uses flag 128 alongside the
existing prepared flag to distinguish embedded bytes from a historical
disk cache hit verified against the bundle.

For a completed isolated Ryujinx replay, run
`tools/switch/record-shader-capture.py` with the output manifest, replay
directory, route name, expected executable SHA-256, and pinned contract file.
The recorder refuses unsuccessful runs, leftover capture resources and an
unexpected installed executable. Capture from an empty disk shader cache
with the embedded lookup disabled to collect newly compiled stage files.
Keep the matching game and asset inputs in the run receipt.

For an alternate-area replay, repeat `--area LEVEL:AREA` in visit order with
numeric game IDs. This checks `shader-area-receipt.tsv` from the capture app
against successful renderer slots in its phase witness. An area receipt is
a tab-separated level ID, area ID and render push number emitted after
geometry traversal. The recorder pins both witness files in the manifest.

For bundle validation, start a fresh profile with the disk shader cache
empty and embedded lookup enabled. Use
`tools/switch/verify-prepared-shaders.py` with the witness, bundle report
and route name. It reports missing expected programs, unexpected programs,
runtime compilation and built-in stages that did not use prepared bytes.
If the bundle report specifies a rendered area sequence for that route, the
verifier also requires the sequence in the prepared replay's area and phase
witnesses. Other routes rely on the runner to confirm where it went.

ImGui uses a reserved program ID in the same table. Current captures include
its startup witness, which is sufficient to associate the two stage files
with ImGui. When using a capture
from before its startup receipt was available, add an optional `imgui`
record containing the renderer `backend` path and its `sha256` to a
capture with the two resulting disk stages. The generator derives the
keys from the exact backend cache tag and GLSL sources and checks the
stage binaries against the same DKSH rules as Fast3D. The new backend
retains the ImGui receipt if its shaders load before tracing starts.
The verifier checks only the Fast3D program creations covered by the
current witness and the separately identified ImGui startup receipt. CRT uses
its existing built-in shader.

Run `list-stock-shader-routes.py` on the application source for the
stock level and area inventory. Scene Selection provides level entry
points. Visiting the starting area alone does not cover later areas,
different acts, menus, or ordinary level transitions.
