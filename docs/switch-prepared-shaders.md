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
Built-in cache lookup uses the existing runtime compilation fallback
for variants absent from the table. Custom shader programs stay outside
the built-in table.

The first validation regenerated identical output from two existing
Bob-omb Battlefield Star pickup runs. Automated capture and cold
verification still need to cover stock courses, subdivided areas, boss
and secret stages, and ordinary entry and exit transitions.
