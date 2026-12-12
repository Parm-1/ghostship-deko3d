# Switch prepared shaders for 3.3

Capture built-in shader programs from gameplay routes and combine their
stage binaries into a deterministic table. Shader variants belong to the
renderer and can appear in many levels. Keep route coverage separate
from the number of unique programs and from the binary payload size.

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
Use `git apply --unidiff-zero` to apply the 3.3 embedded-shader-load patch after preparing the release
LibUltraShip renderer. Install the generated include as
`src/fast/backends/deko3d_builtin_ready_data.inc` and refresh that file's
and the patched backend's hashes in the prepared-shader CMake inputs.
Keep the template, Prism and other dependency pins. The Switch build
should report that prepared shader inputs verified.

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

For bundle validation, start a fresh profile with the disk shader cache
empty and embedded lookup enabled. Use
`tools/switch/verify-prepared-shaders.py` with the witness, bundle report
and route name. It reports missing expected programs, unexpected programs,
runtime compilation and built-in stages that did not use prepared bytes.
The recorder assumes the runner independently confirmed the route.
The verifier checks only the Fast3D program creations covered by the
current witness. Fixed backend shaders outside draw slots need their own
observations before making all-startup compilation claims.

Run `list-stock-shader-routes.py` on the application source for the
stock level and area inventory. Scene Selection provides level entry
points. Visiting the starting area alone does not cover later areas,
different acts, menus, or ordinary level transitions.
