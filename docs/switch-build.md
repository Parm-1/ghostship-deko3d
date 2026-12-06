# Building Ghostship for Nintendo Switch

The public Switch preview uses the standard non-traced deko3d build, an optional curved CRT filter, and the existing 60 FPS interpolation. The game simulation remains at 30 Hz. The release download contains the homebrew and support files. Obtain the game archive from a compatible Ghostship 3.0.0 desktop build and download any optional texture pack from its author.

Use an x86-64 Linux host with Git and Podman. Run these commands from a standalone
checkout of the port. The SDK image is pinned by digest, and the build recipe
verifies the CMake installer before using it.

```bash
podman build -t localhost/ghostship-switch-sdk:cmake-3.28.3 -f tools/switch/Containerfile tools/switch
```

Choose `deko3d` for the native renderer or `opengl` for the reference build.
Each renderer gets its own LibUltraShip source and CMake build directory.
Both use Ghostship's LibUltraShip revision `37daaa66e55c9f66a95727b6717f8c5af952c5fa`
with the Switch platform patch. The deko3d overlay uses Shipwright-NX's pinned
LibUltraShip renderer at `90af8e5d52e0999048d5a24256c2d242e5a3a4bc`.
[Switch platform source](https://github.com/Net64DD/libultraship/commit/151ede25831a82e25ff8a8532326646836acb80c) · [deko3d donor](https://github.com/MintCarasique/libultraship-nx/tree/90af8e5d52e0999048d5a24256c2d242e5a3a4bc)

Both renderers apply the shared combiner-key repair. The non-traced deko3d
recipe applies the release overlay on top of the measured warm-resource and
directional lighting paths. Its prepared LibUltraShip tree is
`80401ebe8fa1a09bdb8aa5b54d2d4b17396e811c`. The existing OpenGL and trace
recipes continue to prepare their own renderer trees.

```bash
renderer=deko3d
binary_dir=build-switch-$renderer
lus_dir=$binary_dir-lus
deko3d=OFF
if [ "$renderer" = deko3d ]; then
    deko3d=ON
fi

tools/switch/prepare-libultraship.sh "$PWD/$lus_dir" "$renderer"
mkdir -p "$binary_dir"
podman run --rm -v "$PWD:/src" -v "$PWD/$binary_dir:/build" \
    -v "$PWD/$lus_dir:/lus" -w /src \
    -e SOURCE_DATE_EPOCH="$(git show -s --format=%ct HEAD)" \
    localhost/ghostship-switch-sdk:cmake-3.28.3 bash -euc '
        git config --global --add safe.directory /src
        cmake -S /src -B /build -GNinja \
            -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake \
            -DCMAKE_BUILD_TYPE=Release \
            -DGHOSTSHIP_SWITCH_LIBULTRASHIP_SOURCE_DIR=/lus \
            -DGHOSTSHIP_SWITCH_DEKO3D="$1"
        cmake --build /build --parallel 6
    ' bash "$deko3d"
```

When comparing NRO hashes, start with a fresh build directory, check out the
recorded source commit on the recorded branch, reproduce the build-time tag
state, and use the same three container mount paths. The executable embeds the
Git branch, short commit, and exact matching tag if present. Create the final
release tag before building a tagged release. The command above sets
`SOURCE_DATE_EPOCH` from the checked-out commit for compiler timestamps.

Use a writable source checkout for configuration. CMake generates
`src/port/build.c` and `properties.h` there. To configure offline, populate a
fresh build directory with the pinned dependency sources and both LibUltraShip
ImGui patches first. Include `_deps/stb/stb_image.h` with the SHA-256 declared in
LibUltraShip's `cmake/dependencies/common.cmake`. Then set
`-DFETCHCONTENT_FULLY_DISCONNECTED=ON` and use Podman's `--network=none`.

The target produces `Ghostship.nro` and an ELF with symbols in the build
directory. The Switch release retains the C compiler's `-fno-strict-aliasing`
workaround. The deko3d build uses its embedded native shader template and defaults
to 60 FPS interpolation on a fresh configuration. It uses single-sample
rendering. Custom shader packs need a native deko3d template and separate testing.

## Application assets

Build Torch on the Linux host with a native C++20 toolchain, CMake, Ninja and zlib
development headers. The `port` directory supplies the application assets.

```bash
git submodule update --init Torch
cmake -S Torch -B build-torch -GNinja -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_SM64=ON -DBUILD_NAUDIO=ON -DBUILD_MK64=OFF -DBUILD_SF64=OFF \
    -DBUILD_FZERO=OFF -DBUILD_MARIO_ARTIST=OFF -DBUILD_PM64=OFF \
    -DBUILD_BK64=OFF -DBUILD_OOT=OFF
cmake --build build-torch --parallel 6 --target torch
version=$(sed -n 's/^project(Ghostship VERSION \([^ ]*\) .*/\1/p' CMakeLists.txt)
build-torch/torch pack port "$binary_dir/ghostship.o2r" o2r -u "$version"
```

Put the NRO, `ghostship.o2r` and the `sm64.o2r` generated from your own supported
game dump in a dedicated directory on the SD card. Use a separate directory for
each renderer so that each has its own configuration, saves and shader cache.
Launch in full-memory Homebrew Menu mode.

For the hardware comparison, use the same game archive and settings on both
builds. Select 60 FPS, enable VSync and use 1× internal resolution with low
resolution mode off and MSAA at 1×. Keep full render distance for the
acceptance runs. The existing Disable Draw Distance option can exercise
the stress workload while the presentation-only path still needs work.
Leave Use Alternate Assets off in the standard-texture runs. For the
separate docked HD workload, enable Alternate Assets and Disable LoD.
In Settings under General and Hardware, select Stock Performance explicitly,
even if the menu already displays it. Disable external clock overrides.
Verify the clocks, resolutions and frame cadence on the console.

### Optional deko3d startup shader cache

Seeded packages include precompiled shaders under `cache/dksh` next to the
NRO. Keep this path when copying the package. `DKSH-SEED.txt` lists the
shaders in each package.
Use `tools/switch/pack-shader-cache.py --help` to reproduce the ZIP from the
original release, a complete cold-start trace, and the verified DKSH files.
Repeat `--additional-trace CSV SHA256` to include successful shader compiles
from other complete runs using the same shader cache namespace. The verified
cache directory and seed manifest must cover the combined set.
The packager checks the input hashes and records the trace, NRO and shader
inventory hashes in `DKSH-SEED.txt`. Regenerate and revalidate the seed when
changing the shader generator, cache namespace or compiler.

The 38-shader package for source `984ba93c` includes keys from the title,
Bob-omb Battlefield, Bowser in the Dark World, and Castle Grounds replays.
In a fresh Ryujinx profile, the Castle Grounds route had 46 cache hits and
zero shader compiles. The same route with the 37-shader package had one
miss and a 1.51-second compiler wait. This measures shader compilation on
the emulator. Measure console first-visit stalls separately.

With two fresh 720p Ryujinx profiles per arm, the median resolution time for
the slowest cold title shader fell from 1,025 ms to 3.51 ms. The empty-cache
runs compiled 19 shaders each. The seeded runs compiled zero. This result
covers title startup inside Ryujinx. Stock-clock Switch timings and gameplay
frame pacing remain open.

## Stock-clock comparison protocol

Build the capture variants in separate binary and LibUltraShip directories.
Add `trace` after the renderer argument to `prepare-libultraship.sh` and pass
`-DGHOSTSHIP_SWITCH_TRACE=ON` to CMake. Put an empty `switch-trace.on` next to
the NRO for a startup run, or put `600` in the file to arm 600 seconds after
launch. Keep playing until the planned gameplay warm-up is complete. The
launch timer can include startup time. The marker appears when recording
starts. Exit Ghostship normally to write
`switch-trace.csv`. For a capture that writes itself at a game-loop boundary,
put two space-separated numbers in the file. For example, `0 45` starts
immediately and writes after 45 seconds of recording. The optional duration
accepts 1–600 seconds. Move the CSV to your evidence folder before launching
the next run so an earlier result cannot be overwritten.

Keep the application and game archive hashes, save, controller input route,
configuration and firmware fixed between renderers. Use the same internal and
physical output size for each pair, 1280×720 in handheld mode and 1920×1080
docked. Disable external clock overrides and record the stock CPU, GPU and EMC
profiles for the console and mode before inspecting candidate results.

Use these routes in both modes. For steady-state scoring, repeat each
route twice per renderer with warm caches after ten minutes of continuous
play. Keep the same save and repeat the same controller input sequence for
each pair. Each window begins at the route's cue and lasts 30 seconds of
display refresh intervals. Keep Ghostship's overlay menu closed so the gameplay
viewport covers the native output. Preserve the cue and full window in the raw
capture.

| Route | Start cue and action |
| --- | --- |
| Title and file select | Start at the first fully visible title screen. Press Start at five seconds and leave the file menu visible. |
| Castle grounds | Start at the first controllable frame outside the castle on a loaded save. Take the path from the spawn point to the front door, turn before entering, and return to the spawn point. |
| Bob-omb Battlefield | Start at the first controllable frame after course entry. Cross the first bridge along the ground route, then return toward the spawn point. |
| Wide Bob-omb Battlefield view | Use the same save and manual-camera preset. At the spawn point, tilt the camera up to the elevated view and start once it settles. Hold the camera and Mario still for the 30-second window. |
| Bowser in the Dark World | Start at the first controllable frame after entering. Advance to the first flame and moving-platform section and keep the route and camera sequence consistent. |

Run the same routes once with fresh test directories to measure startup, shader
misses, and first-visit stalls. Keep cold runs distinct from the steady-state
windows. Keep records of crashes, incomplete runs and invalid captures. Check the
title, file select, gameplay, menu, game speed, and audio on both builds. Check
dock/undock and suspend/resume separately, retaining capture before and after
each transition.

### Bottleneck improvement target

The target is a fresh frame on every 60 Hz refresh on a stock-clock V1
Switch at native 1280×720 handheld and 1920×1080 docked with Disable Draw
Distance enabled. Also qualify the same cadence at native docked 1080p
with the pinned HD pack and Disable LOD enabled. Keep 30 Hz game logic
with 60 FPS interpolation. Verify stock clocks, normal game speed and
audio, and measure cold pack and shader stalls separately from warmed
cadence. Anti-aliasing experiments and custom visual shaders follow
performance qualification.

Treat 1:1 gameplay as an acceptance requirement. Rendering at 60 FPS
must leave the original 30 Hz simulation intact. Compare matched inputs
and initial saves across logic ticks, including movement, collision,
interactions and timing-sensitive events. Check elapsed game speed and
audio separately from the display cadence. Matching draw counts alone
cannot establish gameplay equivalence.

The existing Disable Draw Distance enhancement overrides object range
events that also control spawning and behavior. Use it as a stress
setting for the historical renderer profiles below. To meet the
gameplay criterion, keep stock spawn, update, collision and interaction
rules and extend distance only for presentation. An entity that has
yet to spawn has no live pose to draw.

Disable LOD refers to distance-based geometry changes. Keep texture
mip filtering to control sparkle in distant HD surfaces. Use the wide
Bob-omb Battlefield view, castle grounds and a demanding effects or area
transition for paired runs. Pin the pack alongside the build, compare the
same camera and scene work, and verify no geometry LOD swaps for the HD
workload and zero missed refreshes in all declared warmed windows.
Isolated Ryujinx runs guide development.

Use SM64 Reloaded v2.6.0 HD for the initial quality baseline. The
tested local archive has SHA-256
`ff6c64789aeed4076b547b5b1a6216d1babec3460f51c16de60325daabdb5fa7`.
Enable Use Alternate Assets. Keep deko3d's existing single-sample
rendering for the performance comparison.

A native 1080p Ryujinx reference with the pinned HD pack, Disable Draw
Distance and Disable LOD reached the elevated course view before adding
anti-aliasing. The pack mounted, and the renderer logged imports from
`alt/` and displayed replacement HUD and terrain textures. In the 120
frames starting at the captured marker, Fast3D dispatch p95 was 18.58 ms
and normal frame-slot wait p95 was 48.12 ms. Guest present-return gap
p95 was 69.80 ms. The window had zero shader-cache misses. These are
single-run producer timings for the HD reference.

Two HD resource-cache pairs rejected exact draw-flush agreement. Across
193 and 188 frames with the same scene, command, draw and triangle
counts, 48 draws shifted from a combiner flush to a dirty-texture flush
in every frame with the resource change enabled. The linked AArch64
code wrote two fields of the combiner cache key and compared a third
uninitialized field. Shader identifiers already occupy bits in the
options field. The shared Switch patch removes the unused field and
initializes the two actual key inputs at construction.

The repaired trace build matched 127 and 126 native docked HD frames in
opposite orders, including exact draw-flush reasons. Each frame used
16,796 commands, 6,168 triangles and 519 draws. The direct warm-resource
path bypassed 1,257 ready futures per frame. Dispatch p95 fell from
25.06 to 20.14 ms and from 24.20 to 18.48 ms. Guest present-return gap
p95 fell from 74.26 to 69.84 ms and from 68.13 to 67.71 ms. The shared
patch prepared OpenGL and deko3d release and trace trees offline.
These results cover the visual and timing comparison in Ryujinx.
Gameplay equivalence and stock-clock cadence remain open.

The directional lighting cache skips rebuilding a 1,728-byte uniform
block and comparing it twice when the latched state is still valid.
On two opposite-order native 1080p HD comparisons, it reused lighting
on 5,078 triangles per frame. Each pair matched 519 draws, 6,168
triangles, and exact flush reasons. The renderer rebuilt directional
lighting 168 times and used the existing path for 100 point-light
or texture-generation cases per frame.

| Native 1080p HD | Matched frames | Dispatch p95, off → on | Guest present-return gap p95, off → on |
| --- | ---: | ---: | ---: |
| Control first | 117 | 21.71 → 15.59 ms | 68.12 → 65.21 ms |
| Candidate first | 102 | 18.53 → 15.41 ms | 76.70 → 67.33 ms |

The warm-resource optimization was enabled in both arms. Normal
frame-slot waits still dominate the tail in this emulator workload.

A follow-up cached the latched texture-coordinate transform and clamp
values. Review found that deko3d can report an active texture slot
whose dimensions Fast3D did not resolve for a two-cycle combiner.
The revised diagnostic bypassed reuse in that case and cleared its
cache key. The existing calculation remains a separate concern.

In two matched, opposite-order native 1080p HD comparisons, the cache
reused calculations on 4,985 of 6,168 triangles per frame. Both runs
preserved 519 draws and exact flush reasons, with unchanged lighting
work. Dispatch p95 moved from 15.22 to 15.34 ms and from 15.20 to
15.38 ms. Guest present-return p95 moved from 68.23 to 69.69 ms and
from 69.03 to 69.58 ms. Keep the UV cache experimental. Reuse in this
form did not improve frame time.

The combined untraced release candidate uses app revision `94561491`
and prepared LibUltraShip tree `b168be622d698c79e174cc3d07f32ed2a2d7e3ba`.
It includes the combiner key fix, direct warm-resource returns and
directional lighting reuse. The pinned offline rebuild reproduced the
NRO and ELF byte for byte in a fresh 803-step build. The package NRO
has SHA-256
`1f5934ee74e0aedf1ec9ced4c75f850358ec2f940f9837823ae48c1d85be8c69`.
The untraced build reached the wide view and opened and closed the
settings menu at native 720p with stock textures and 1080p with Reloaded
HD in Ryujinx. Stock-clock 60 FPS remains unverified.

The canonical deko3d and OpenGL Release pair was built offline from
`cd2b4e7a` with identical application sources and dependency inputs.
Both builds retain `-fno-strict-aliasing` on all 111 game C units. The
canonical deko3d NRO matches the tested combined candidate after
replacing its embedded source revision and the two build ID copies.
Both packaged binaries reached title, selector, the wide Bob-omb
Battlefield view and the Minus menu at native 720p in isolated Ryujinx.
A second fresh offline OpenGL build reproduced the NRO, ELF and compile
commands byte for byte. The two runtime checks establish launch and
renderer compatibility on that route.

The first fixed 2× Ryujinx baseline covered 120 consecutive producer
frames per mode with matching scene counts, 7,364 display-list commands
per frame, and zero shader misses. Dispatch-loop p95 was 10.68 ms at
720p and 11.70 ms at 1080p. Normal slot-wait p95 was 23.96 and 59.72 ms,
respectively. The slot-wait values describe the emulator's producer
timing. In both modes, a draw attribution probe counted 227 draws
and 3,199 triangles per frame. A dirty texture triggered 157 of those
draw submissions. The count includes necessary changes in texture
state and bounds the opportunity for merging. Preserve draw order and
verify the live binding and later state changes before skipping a split.

With Disable Draw Distance on, the same elevated view produced 519–520
draws at 720p and 518–531 at 1080p. Dirty textures triggered about 368
and 372 draws per frame, respectively. Dispatch-loop p95 was 22.60 ms
in both emulator runs. Keep the full-visibility workload in the paired
optimization, and match frame work before comparing time.

The first guarded batching candidate preserved 6,168 triangles and
16,796 display-list commands per matched frame in two 720p Ryujinx
comparisons with the full distance cutoff disabled. It reduced
interpreter draw submissions from 519 to 354–355. Dispatch p95 rose
from 19.13 to 21.15 ms and from 19.12 to 21.08 ms. Guest present-return
p95 rose from 39.40 to 42.92 ms and from 40.69 to 42.89 ms. Keep this
implementation experimental. Future batching changes need a cheaper
way to establish compatible state before carrying a batch forward.

The dispatch regression appears in both key and midpoint frames, with
the normal slot fence excluded. A follow-up kept all 519 draws and
6,168 triangles, executed the same eligibility checks, and disabled
merging. The guard-only dispatch p95 moved from 24.90 to 20.04 ms in
the first order and from 19.45 to 20.71 ms in reverse. That comparison
does not isolate a repeatable guard cost. Profile work inside the
larger draw submissions before deciding whether to cache the guards.

A backend draw probe with the full cutoff disabled matched 79 and 85
frames in opposite run orders. Batching reduced recorded backend draws
from 519 to 356–357 and uniform-buffer binds from about 639 to 490.
Both arms copied 695,832 vertex bytes per frame and never reset the
upload ring. The measured backend draw subtotal p95 rose from 1.22 to
1.48 ms in the first order and fell from 1.27 to 0.64 ms in reverse.
Fast3D dispatch p95 still rose in both orders. Prioritize command
translation and triangle assembly outside the timed backend calls
before assuming fewer submissions will improve frame time.

A Fast3D render-mode cache keyed by the four raw mode inputs hit on
6,058 of 6,168 triangles per frame in two opposite-order 720p Ryujinx
pairs at full draw distance. The pairs matched 116 and 103 frames,
each with 16,796 commands and 519 draws. The screenshot landmarks and
draw-flush counts matched, with zero shader misses. Dispatch p95 moved
from 21.40 to 20.54 ms and from 19.48 to 19.44 ms. Fast3D p95 outside
the normal frame-slot wait moved from 21.54 to 20.64 ms and from 19.59
to 19.52 ms. Guest present-return p95 moved from 38.10 to 39.05 ms
and from 38.62 to 38.79 ms. Keep the cache experimental. The handheld
test showed a small reduction in interpreter time and no improvement
in frame delivery at p95.

A rotating one-in-sixteen opcode sample at native 720p attributed
about 9.0–10.0 ms per frame to the F3D triangle handler, using empty
clock pairs to estimate timer cost. Hashed display-list, texture,
move-memory and vertex handlers together accounted for 6.2–6.7 ms.
Both matched wide-view workloads used F3D, with 519 and 518 draws
respectively, and ranked the same command families highest. The
519-draw reverse-order retry had disjoint matching windows. The
sampled timings include work performed and waits inside each handler.
Sampling changed guest present-return timing, so use this diagnostic
to prioritize work within the interpreter.

A trace candidate returns clean synchronous resource-cache hits directly
inside the Fast3D command loop. It uses the existing cache selection and
worker load on misses. The original AArch64 path makes three allocations
totaling 152 requested bytes to return a ready future. The candidate bypassed
1,257 hits per frame at 720p and 1,253 at 1080p, with zero queued misses
in the selected windows. Both run orders matched commands, draws,
triangles and screenshot landmarks and had zero shader misses.

| Native mode | Matched frames | Dispatch p95, off → on | Guest present-return gap p95, off → on |
| --- | ---: | ---: | ---: |
| 720p, control first | 64 | 27.72 → 16.11 ms | 55.37 → 35.08 ms |
| 720p, candidate first | 73 | 27.37 → 20.96 ms | 61.12 → 51.25 ms |
| 1080p, control first | 86 | 33.31 → 25.18 ms | 92.32 → 88.41 ms |
| 1080p, candidate first | 98 | 43.12 → 24.14 ms | 116.98 → 157.28 ms |

In the final 1080p pair, p95 for the normal frame-slot wait rose from
53.92 to 136.34 ms. Treat the CPU-side improvement as a candidate for
stock-clock qualification. Guest queue timing at native 1080p still
needs investigation, and frame delivery on the physical Switch is
unmeasured for this candidate.

In the slower 1080p candidate run, the normal frame-slot wait occupied
83% of elapsed time across the five longest consecutive presentation
gaps. The 157.28 ms gap contained 137.26 ms at the normal reuse fence.
Both endpoints identified the slot previously used two rendered frames
earlier. The median time from the previous same-slot flush return to
the current wait entry was 76.51 ms in the control and 76.18 ms in
the candidate. The fence is signaled after queueing presentation, so this
measurement includes any prior draw work, queue dependencies and
emulator scheduling that delayed retirement.

The untraced warm-resource candidate uses app revision `94561491` and
prepared LibUltraShip tree `0fe687112e74e513a8c90bdf8cd79dee2a3b3323`.
The release-mode smoke reached the title, selector, wide course view and
Minus menu at native 720p and 1080p with stock textures and full draw
distance. Both pairs used the same 47 shader seeds and added none.
A fresh 803-step offline build reproduced the candidate NRO and ELF
byte for byte and matched the NRO inside the candidate ZIP. The
untraced smoke establishes compatibility for the tested route.

Record the route, measurement window, workload, timing source and
aggregation before changing the candidate. Separate cold stalls from
steady-state frame work and account for overlapping intervals. Measure
the same work on the candidate and report absolute times, the reduction
in the targeted cost, and the change in whole-frame timing. Compare
visible stalls and missed refreshes during physical qualification.

Keep OpenGL as the pinned reference. For an individual deko3d optimization,
use the same deko3d build without that change as the control.

Use `tools/switch/score-trace.py switch-trace.csv --trace-only` for an initial
profile, including emulator runs. It reports producer timing distributions,
shader cache events and observed settings. Use `--first-ns` and `--last-ns` to
select a window from a longer trace. The intervals can overlap. Physical
refresh cadence and calibrated GPU execution need separate evidence.

The `texture_import_work` row records the number of import attempts after
texture-cache misses, their total CPU elapsed nanoseconds and the slowest
import in a Fast3D frame. This includes synchronous waits inside the import path.
Texture archive lookup and decoding before import, and asynchronous GPU
execution, fall outside this timer. The scorer reports complete Fast3D
frames in the requested window, including frames with zero imports.
Older traces report this field as unavailable.

The raw `geo_work` row records one active scene traversal. Its three
arguments count object view tests, tests that passed and display lists
appended to the scene's render layers. These counts describe scene
construction before Fast3D and GPU clipping. Match the rows to the game
logic tick when comparing a wide view with Disable Draw Distance on and off.
The trace also times each object update in `object_update` and each active
scene root in `geo_build`. Object updates include behavior and collision
processing. Scene construction includes interpolation recording and
display-list construction. Compare these as parts of the enclosing logic
tick.

For the supplemental unpaused Bob-omb Battlefield diagnostic, use Better
Level Select and start Big Bob-omb on the Summit with the configured N64 A
action. Confirm the displayed act and gameplay HUD. In the Ryujinx keyboard
profile used here, X reaches N64 A through Switch B and SDL A. Use Manual
camera, Vertical Analog Camera on, camera speed 64, and 750 for both camera
distances. Capture the starting view twelve seconds after confirmation.
Wait seven seconds, hold the right stick up for three seconds, and wait
six seconds. Score 120 consecutive producer frames from
the elevated-view marker. Keep the same camera geometry, 1× object distance,
archives and settings between runs and toggle only Disable Draw Distance.
The elevated view exercises the reported slowdown with most of the level
visible. Verify the starting and elevated views from the captures before
comparing frame times or scene work.

In the matched 720p Ryujinx shadow profile, full draw-distance disable
increased successful shadow generations from 20 to 86 per tick. Shadow
generation p95 rose from 0.74 to 2.97 ms. Hoisting the shared trigonometry
out of the vertex loops reduced the measured shadow p95 by about 0.05 ms
against the matching control. The fresh control's scene counts changed
during the window, so that run was excluded from the matched comparison.

A separate native-1080p Ryujinx diagnostic matched 37 ticks of the elevated
view with full draw-distance disable. Each tick generated 86 shadows.
The 81 duplicate center-floor searches for ordinary four-vertex shadows
took 0.049 ms at p95 including probe overhead. The median per-tick share of
shadow generation was 1.54%. This puts an upper bound on the measured
opportunity in those search intervals. Keep per-vertex floor tests, which
can change shadow opacity at a ledge.

An instrumented native-1080p Ryujinx replay of the same wide view measured
3,207 effective frame-rate lookups per game tick during interpolation
recording. Across 41 matched ticks, these calls took 9.93 ms at p50 and
11.85 ms at p95, including timer overhead. Their median share of the
corresponding scene-build interval was 65.4%. The lookup resolves feature
rules, console settings and the SDL display rate when VSync is enabled.
Keep settings changes, interpolation cadence and dock transitions in the
validation whenever changing this lookup path.

A scene-rate snapshot experiment sampled the effective recording rate once
per active scene in the Switch build with scripting disabled. Two matched
native-1080p Ryujinx comparisons cut scene-build p95 from 18.31 to 6.95 ms
and from 18.20 to 5.93 ms. The matching guest present-return gaps at p95
changed from 72.13 to 82.51 ms and from 78.47 to 69.07 ms. The selected
ticks preserved native dimensions, scene counts and midpoint/key cadence.
The first comparison exceeded the declared 5% pacing regression threshold,
so the snapshot remains experimental. In an exploratory split of the same
windows, variation in key-frame slot waits tracked the opposite changes
in submission spacing. Qualify physical queue timing before attributing
the variation to GPU work or changing the fence placement.

The same builds were compared at native 720p in Ryujinx in both orders.
Scene-build p95 changed from 15.80 to 5.46 ms and from 16.01 to 6.08 ms.
Guest present-return gaps at p95 grew from 39.74 to 48.11 ms and from
41.29 to 50.47 ms. Both comparisons matched the elevated view and scene
work. In the same windows, normal frame-slot waits increased for both
midpoint and key frames. The scene-rate snapshot remains experimental.
The stock-clock comparison kit pairs its exact NRO with the matching
deko3d control and an independent OpenGL reference in separate test folders.

A separate diagnostic applied 30 FPS, enabled and disabled Match Refresh
Rate, then restored 60 FPS through the settings API after rendering. Each
change affected the next scene. The trace showed one key frame per tick
at 30 FPS and one midpoint/key pair at 60 FPS for twelve successive
ticks after each change.
The optimization remains experimental. Profile the shape and cost of
the wide-view workload on hardware before prioritizing this change.

On the same elevated route at native 720p in Ryujinx, the Fast3D probe
matched 48 game ticks and 96 render frames. Each frame executed 16,796
commands and made 15,407 temporary interpreter acquisitions. The timed
acquisitions took 1.38 ms at p95, including a clock pair per call. The
median empty clock-pair time, scaled by the call count, was 0.78 ms.
Guest present-return p95 rose from 39.83 to 42.35 ms with the probe
enabled.

The lower-overhead diagnostic timed the whole command loop once per
frame. It used the same NRO in both orders and pinned the registered
interpreter once at loop entry. Across the two matched Ryujinx pairs,
dispatch median fell by 0.71 and 0.72 ms. Guest present-return p95 went
from 61.32 to 39.89 ms in the first order and from 37.25 to 38.54 ms in
the reverse order. This measures the command loop and guest timing.
The stock-clock comparison needs independent display cadence on the V1.
The Fast3D diagnostic ZIP includes the paired profiles and the capture
scorer. Add `--fast3d-dispatch-mode weak` for the control or
`--fast3d-dispatch-mode lease` for the candidate. The option also works
with `--trace-only`. It requires a dispatch record for each complete
Fast3D span in the selected producer window, checks the actual mode,
and reports loop time and Fast3D wall time outside the normal slot
wait. Review the matched camera view and command counts across arms
before comparing the results.

The separate release-mode candidate uses the same scoped acquisition
without trace instrumentation. A fresh, network-disabled build from
the pinned 94561491 app source, LibUltraShip overlay and dependency
sources reproduced its NRO and ELF byte for byte. The rebuilt NRO
also matched the candidate ZIP. The packaged build reached the elevated
Bob-omb view and returned from Settings in both Ryujinx display modes.
In a matched 720p Ryujinx audio smoke, the candidate and release control
produced stereo 48 kHz audio at the title and in Bob-omb Battlefield.
The candidate had no full-scale samples in those windows and no more
than 60 ms of quiet audio at the test threshold. Game speed and physical
audio still need a stock-clock V1 run.

### Display evidence

Capture the physical output with a refresh-resolved method. For direct HDMI
capture, use a native unscaled stream that preserves repeated refreshes and
document the capture device's timestamp and drop reporting. Handheld capture
requires independently resolved panel refresh times and a clear view of the
frame marker. An optical recording with unreadable refresh boundaries or a
capture path that duplicates frames to fill missing packets leaves the cadence
result inconclusive. Qualify the capture path with known repeats and skips
before the comparison.

The marker is in the upper-left corner of the final composite. The device trace
binds each identity to a game tick and interpolation phase. Use the original
unscaled direct capture file with `tools/switch/decode-display.py` to produce
`refresh,ns,frame` rows. Preserve source timestamps and every repeated frame.
The decoder verifies marker sync and CRC. It cannot certify the capture
device's frame delivery or infer physical refreshes from an optical recording.

```bash
tools/switch/decode-display.py capture.mkv --size 1920x1080 \
    --first "$first_refresh" --last "$last_refresh" > display.csv
tools/switch/score-trace.py device.csv display.csv --size 1920x1080 \
    --first-refresh "$first_refresh" --last-refresh "$last_refresh" \
    --refresh-hz "$measured_refresh_hz" --stock-clocks "$stock_cpu_hz,$stock_gpu_hz,$stock_emc_hz"
```

Use one `--stock-clocks` argument for each independently confirmed stock
profile expected in the window. The device clock rows show Horizon service
rates. Corroborate effective clocks with an independent read-only measurement.
Keep the raw video, device CSV, display CSV
and scorer output together with the source, NRO and configuration hashes.
Display rows provide the cadence evidence. Device timings identify CPU
intervals, including nested work and waits, and can overlap. A GPU duration
needs validated GPU timestamps. Successful presentation calls provide frame
identity correlation with the capture. The scorer allows up to 100 ms of
elapsed-time disagreement between the captured and device endpoint pairs
to account for a change in queue latency during the window.

The hardware capture ZIP contains separate deko3d and OpenGL trace installs,
both scoring tools and the full capture procedure. From a fresh extraction,
generated native 720p and 1080p videos passed the consecutive-frame checks
and correctly reported a repeated refresh and a skipped identity in the
negative controls. Qualify the physical recording path separately.

For a docked resolution diagnostic, deko3d presents the offscreen game
image using its framebuffer's row orientation. In isolated Ryujinx runs,
the selector and Bob-omb Battlefield HUD appeared upright at both native
1080p and 960×540 internal rendering into a 1920×1080 output. This checks
presentation and resolution. Use 1× internal resolution for the native
performance target.

### Frame-slot waits

The deko3d frame-slot fence governs reuse of command memory, upload
memory, deferred images and texture IDs. The compositor has its own
swapchain acquire and present dependencies. Time waiting for a slot can
include progress on any queued work ahead of its fence. The scorer checks
that both endpoints of a fence interval agree on the slot and retirement
reason. In Ryujinx, adding a third slot or moving the slot fence ahead of
presentation increased p95 present-return spacing in the tested
wide-view runs.

Before changing the slot layout or fence placement, qualify GPU timestamps
on the V1 Switch with the standalone 0, 2 and 8 ms GPU wait calibration.
Then compare diagnostic off and on with the same queue commands, stock
clocks, resolution and route. Check that the probe leaves producer
timing and display cadence comparable. To attribute a normal slot
wait, join it to the previous frame on that slot. With two slots and
an uninterrupted render sequence that is frame `i` retiring at `i+2`.
Check clock alignment and exclude immediate readbacks and incomplete
records. A bottom-of-pipeline timestamp that precedes a slow CPU wait
by more than the alignment error rules out still-running bracketed
draw work as the cause of that wait.

The GPU wait diagnostic kit provides instrumented deko3d builds for the
control and the scene-rate experiment. Its default-off probe reads the
device counter before a sampled normal slot wait. Use
`tools/switch/score-gpu-waits.py` to join the clock read, prior renderer
index, frame markers and fence. Keep the raw device counter ordering with
the sampled wait duration.

The standalone clock app adds a device sample after a successful fence.
Its scorer verifies the controlled wait response and ordered brackets
from release through CROP to the post-fence sample. For a physical
exclusion claim, justify a stationary counter offset and require the
raw lead over the CROP report to exceed the conservative post-fence
bound plus remaining clock uncertainty. The CROP report covers the
bracketed draw commands. Cache flushes, the slot fence and the display
path have separate timing.

In the isolated 720p Ryujinx smoke, probe-off emitted zero samples and
probe-on produced 52 marked raw observations, one unmarked startup
observation and one unfinished tail. The standalone app wrote all nine
rows, but the reported intervals stayed near 3–4 ns through the
controlled 0/2/8 ms wait sequence. The emulator results establish
wiring and report handling. Qualify counter timing and observer cost
on the V1 before interpreting physical waits.

## Public Switch release

The release target is Ghostship deko3d with the handheld, docked and
docked HD cadence criteria above. Keep the build pins and play routes.
Compare against both the
pinned OpenGL control and the newest Harbour Masters release that provides
a Switch binary. Record the public archive and NRO hashes alongside the
comparison. As of December 1, 2026, the official 2.0.0 release provides a
Switch ZIP. The 3.0.0 release provides builds for other platforms.
[2.0.0 release](https://github.com/HarbourMasters/Ghostship/releases/tag/2.0.0) ·
[3.0.0 release](https://github.com/HarbourMasters/Ghostship/releases/tag/3.0.0)

Use the same supported ROM dump to generate a matching `sm64.o2r` for each
release with its desktop extractor. Official Switch 2.0.0 checks that the
game archive also uses version 2.0. Keep each release's `ghostship.o2r` with
its own binary. Record the ROM identity and each generated archive hash so
the public build and candidate can be compared with equivalent stock assets.

The official 2.0.0 Switch ZIP hashes to
`8bc5d5959ea368f0a627c1bfd53959ac017294bc30c19b54fc02741b36a7498a`.
Its NRO hashes to
`2ef8b4929988bfa9ead9f1b10bca998a2675032254c3c1362c263375aca9f06f`.
With its matching archive, it reached Bob-omb Battlefield in Ryujinx 1.4.0.
Better Level Select showed solid green blocks in place of text in that run.
The default selection still entered the course, matching the stock-asset
starting view of the packaged deko3d build. Regenerating the candidate game
archive from the same US dump reproduced the bytes of all 17,440 archive
members. This establishes a playable emulator reference for the stock-asset
comparison. The public build still needs a paired hardware timing run.

In a handheld-mode Ryujinx 1.4.0 pilot at the same Bob-omb Battlefield
starting view, deko3d had higher guest buffer submission rates in both
pairs. The two run medians were 27.28 and 27.80 submissions per second
for deko3d and 24.70 and 26.22 for official 2.0.0. The emulator counter
tracked 315 traced present intervals to within 1.1% in a separate
qualification run. In that run, the same-frame submission-slot fence
wait had a 21.23 ms median. The counter includes buffers replaced before
display, and the fence measures CPU time waiting. Use these results to
prioritize profiling. Physical cadence and effective clocks need console
measurements.

For the `1a1d4ac9` docked Ryujinx comparison against the matching OpenGL
release, deko3d submitted 27.91 and 26.82 guest buffers per second in the
two Bob-omb Battlefield runs. OpenGL submitted 25.83 and 25.74. The
median of run medians was 6.1% higher for deko3d. Both trace counterparts
confirmed 1920×1080 throughout their matched windows, and the release
deko3d log also confirmed a 1920×1080 swapchain. The counter includes
buffers replaced before display. This comparison establishes emulator
throughput on the tested stationary view.

The same 1080p trace windows had one midpoint and one key frame per
complete game tick. The observed logic rates in Ryujinx were 13.72 Hz
for deko3d and 13.34 Hz for OpenGL. Keep the interpolation sequence and
the observed speed as separate checks. The physical acceptance rate is
still 30 Hz game logic with 60 displayed updates per second.

At 720p in Ryujinx, the matched deko3d and OpenGL trace and release
builds produced stereo 48 kHz PCM in all title and course test windows,
with zero full-scale samples and longest quiet runs of 40–80 ms. The
traced title and course windows advanced game logic at 14.55–15.79 Hz
on the host while preserving the expected midpoint and key sequence.
The audio buffer fix limits volume scaling to the synthesized payload.
The rebuilt deko3d release replay had zero full-scale samples and closely
matched the pre-fix title and course spectra. Measure normal game speed
and physical audio on the V1 Switch.

Before the hardware comparison, explicitly select Stock Performance in the
official build's Switch performance mode menu. Its menu defaults to Maximum.
With the shared emulator test configuration, the official build requested
1,785 MHz and the deko3d build requested 1,020 MHz. Ryujinx stubbed both
requests. Read back the clocks on the console for both binaries before each
timing window.

Reproduce the reported custom texture problem with the intended pack. Record
its version and hash and check image correctness, first-use stalls and warmed
frame timings with the pack enabled. Keep the stock-asset comparison and
record the cost of longer object draw distances separately. Preserve the
existing install and saves when deploying a test build.

The packaged deko3d build at `984ba93c` rendered the SM64 Reloaded v2.6.0 HD
title and Bob-omb Battlefield replacements in Ryujinx. The tested pack
hashes to `ff6c64789aeed4076b547b5b1a6216d1babec3460f51c16de60325daabdb5fa7`.
The stock run used the same release NRO and shader seed. The test verifies
the visible replacements on this route. Pack memory use and timing on the
V1 Switch remain open.

Two reversed-order stock/HD Ryujinx pairs used the same 38-shader seed.
With the pack, Bob-omb Battlefield appeared 0.82–0.85 seconds later after
course confirmation, and the longest producer frame grew by about 240 ms in
both pairs. The trace recorded zero shader compiler waits. In the warmed
windows, Fast3D p95 after subtracting each frame's slot-fence wait grew by
0.12 and 1.39 ms. The emulator process's resident set grew by 201–208 MiB.
These values describe this host and route. The texture pack still needs
a physical Switch memory and timing test.

The texture-import trace captured 68 import attempts taking 120.70 ms
inside the slowest producer frame of a separate HD course-entry replay.
That frame lasted 404.27 ms. The 120 warmed frames in that replay had no
texture-cache miss imports. The elapsed time outside import still needs
attribution before changing how the pack is loaded.

With Reloaded HD installed, two reversed-order Ryujinx pairs compared
`Settings → Graphics → Async Texture Loading` off and on. Switching it on
reduced the longest first-course producer frame from 435 to 308 ms and
from 380 to 294 ms. Peak per-frame texture import work fell from 120 to
35 ms and from 116 to 36 ms. The HD HUD, sky and water were already visible
at the first sampled course view in every run. Whole-frame warmed p95
moved in opposite directions across pairs. Use async loading as a
candidate setting for V1 first-use testing with the same pack and route.

The Switch platform overlay takes the existing resource-cache mutex
when a file lookup records a miss. It releases any displaced resource
after unlocking. The patched deko3d trace build replayed the HD route
with async loading enabled. A separate no-pack run logged a missing
alternate title texture and showed the stock fallback. Live toggling
and concurrent cache unloads still need separate validation.

Publish the pinned source, install and ROM extraction instructions, release
ZIP, checksums, and measured results. Attribute Ghostship, LibUltraShip and
the Shipwright-NX renderer, and ship only redistributable project files. Keep
game dumps, generated game archives, third-party texture packs and keys out
of the release.

SwitchPorts already lists HarbourMasters/Ghostship under Nintendo 64. After
the release is live, use the catalog pull request template to propose
Ghostship deko3d as a distinct Switch variant alongside the existing entry.
Follow its row format and leave the section totals alone. The listing is
complete when the merged Nintendo 64 section links to the published port.
[Current Nintendo 64 entries](https://github.com/robzilla10001/SwitchPorts#nintendo-64) ·
[Pull request template](https://github.com/robzilla10001/SwitchPorts/blob/main/.github/pull_request_template.md)
