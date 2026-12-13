# Ghostship 3.5.0 versus original Switch OpenGL

This compares the published 3.5.0 Deko3D build with the OpenGL control used in the 3.1.0 release benchmark. Both ran on isolated Ryujinx profiles on a Ryzen 5 3600 and RTX 2060, with Vulkan Auto threading and the same emulator, controller inputs, game settings, ROM archive and texture archive within each pair. The OpenGL build uses its own port archive.

Both targeted 60 FPS interpolation with VSync and 1× internal resolution. Docked and handheld modes were matched in Ryujinx, and the Deko3D log confirmed 1920×1080 and 1280×720 swapchains. Docked arms used full geometry visibility, stock handheld used normal draw distance and LODs, and CRT and MSAA were disabled. The primary arms used empty guest disk shader caches. The embedded Deko3D bundle is part of the executable. The shipped-cache comparison retains the Deko3D package’s disk seed.

Rates count emulator presentation-path returns, including interpolated output. They describe these routes and this emulator host. Equal inputs do not force identical character motion when frame rates differ. The timing boundary precedes physical scanout. No physical Switch timings were collected.

- OpenGL NRO SHA-256 `f84cfa997b388791c4cf027f5c27247be735c4f6e68500400eef592d61f83c74`, app commit `cd2b4e7a1565ab9ea2980b80445b64611389ae1c`.
- Deko3D NRO SHA-256 `5b181cf4129c906de09fc78eed60bec023cb03226e8530619258b491e2599149`, app commit `be3ebdc61af4d34b7247b84f019fe3f5aa3b4537`.
- Ryujinx SHA-256 `c83f89d09f4b0efa0c8f32d77ce882fc7ad89768b0fa22a2bedd80e2963964c7`.

## Gameplay

Combined idle, wide-view and motion windows. Counts include complete intervals inside the sampled windows. The number of intervals varies with each build’s throughput.

| Configuration | OpenGL / Deko3D returns/s | P95, ms | P99, ms | Worst, ms | Gaps over 50 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1080p HD, courses A | 37.4 / 59.7 | 50.0 / 16.7 | 66.7 / 17.6 | 133.2 / 206.2 | 200 / 3 |
| 1080p stock | 39.1 / 59.9 | 50.0 / 16.7 | 51.0 / 16.9 | 116.7 / 79.2 | 141 / 1 |
| 720p stock | 55.1 / 59.5 | 33.3 / 16.7 | 33.5 / 17.2 | 164.4 / 381.7 | 2 / 1 |
| 1080p HD, courses B | 48.2 / 60.0 | 33.4 / 16.7 | 50.0 / 16.8 | 223.3 / 37.3 | 35 / 0 |
| 1080p stock, normal file | 49.8 / 60.0 | 33.4 / 16.7 | 33.8 / 16.7 | 50.0 / 17.8 | 0 / 0 |
| 1080p HD, shipped | 40.4 / 60.0 | 50.0 / 16.7 | 50.4 / 16.8 | 150.0 / 25.5 | 104 / 0 |

Across the six matched pairs, Deko3D improved P99 in every gameplay sweep. The single largest gameplay gap was worse in the first HD sweep and the handheld sweep. Shipping the disk shader seed was a separate run with shorter matched windows, so its result does not isolate the effect of the seed.

## Course views and entry

Rates refer to the steady camera window. Entry is the largest measured return gap during the scripted input, fade and initial gameplay window. These are frame gaps within entry, not total load times.

| Configuration | Course | OpenGL / Deko3D wide returns/s | Wide P99, ms | Largest entry gap, ms |
| --- | --- | ---: | ---: | ---: |
| 1080p HD, courses A | Bob-omb Battlefield | 22.6 / 60.0 | 67.2 / 18.2 | 1853 / 1257 |
| 1080p HD, courses A | Whomp’s Fortress | 57.2 / 60.0 | 33.4 / 17.2 | 750 / 434 |
| 1080p HD, courses A | Cool Cool Mountain | 41.4 / 60.0 | 34.0 / 17.1 | 1283 / 378 |
| 1080p stock | Bob-omb Battlefield | 24.6 / 60.0 | 66.9 / 16.7 | 1317 / 562 |
| 1080p stock | Cool Cool Mountain | 44.8 / 60.0 | 33.8 / 16.7 | 367 / 120 |
| 1080p stock | Snowman’s Land | 45.3 / 60.0 | 33.8 / 17.0 | 183 / 50 |
| 720p stock | Bob-omb Battlefield | 49.3 / 59.8 | 33.8 / 18.0 | 1234 / 630 |
| 720p stock | Whomp’s Fortress | 59.2 / 60.0 | 31.3 / 17.5 | 200 / 150 |
| 720p stock | Cool Cool Mountain | 54.8 / 60.0 | 33.5 / 16.8 | 372 / 167 |
| 1080p HD, courses B | Snowman’s Land | 41.3 / 60.0 | 35.0 / 16.7 | 1967 / 889 |
| 1080p HD, courses B | Wet-Dry World | 57.6 / 60.0 | 33.3 / 16.8 | 634 / 405 |
| 1080p HD, courses B | Tall Tall Mountain | 59.2 / 60.0 | 31.2 / 16.7 | 617 / 341 |
| 1080p HD, shipped | Bob-omb Battlefield | 25.1 / 60.0 | 66.7 / 16.7 | 1700 / 1000 |
| 1080p HD, shipped | Whomp’s Fortress | 59.8 / 60.0 | 17.1 / 17.5 | 500 / 379 |
| 1080p HD, shipped | Cool Cool Mountain | 43.9 / 60.0 | 33.6 / 16.7 | 550 / 362 |

## Startup and menus

Time to Mario’s face is host time from emulator launch to screenshot recognition. It includes emulator startup. The release’s black startup is a visual change.

| Configuration | OpenGL / Deko3D launch to title | Settled title returns/s | First menu’s largest gap |
| --- | ---: | ---: | ---: |
| 1080p HD, courses A | 29.2 / 29.6 s | 59.6 / 60.0 | 301 / 62 ms |
| 1080p stock | 29.5 / 27.0 s | 59.7 / 60.0 | 267 / 165 ms |
| 720p stock | 30.3 / 31.1 s | 57.8 / 60.0 | 300 / 124 ms |
| 1080p HD, courses B | 30.9 / 26.9 s | 58.4 / 60.0 | 300 / 45 ms |
| 1080p stock, normal file | 34.0 / 28.5 s | 59.1 / 60.0 | 300 / 90 ms |
| 1080p HD, shipped | 31.3 / 27.6 s | 58.6 / 60.0 | 250 / 104 ms |

[Window-level timing CSV](benchmarks-3.5.0-frame-times.csv)
