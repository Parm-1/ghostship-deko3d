# Switch texture streaming for 3.2

The target is 1080p with Reloaded HD, full draw distance, geometry LODs disabled, and the existing 30 Hz simulation interpolated to 60 displayed frames per second. A refresh takes 16.67 ms. Measure missed refreshes and their longest consecutive run alongside entry time, memory use, and when the correct HD texture first appears. Preserve the simulation, texture filtering, and the existing archive format.

## Ownership and lifetime

1. The resource manager resolves the exact winner before preparing work. An immutable result owns its bytes, dimensions, interpretation, and source generation. Archive handles managed by the live VFS cannot outlive a mapping change in a worker.
2. Move work that depends only on the pixels to preparation. The first implementation accepts a versioned mip trailer after the declared texture bytes. Extended archives remain readable by existing consumers. The renderer uses the prepared levels only when the live import sees the original image address and dimensions, with no palette conversion, mask, explicit N64 mip chain, or debug tint. Other draws keep the existing import path.
3. The renderer alone owns GPU allocation, staging, and descriptors. The pilot records row bands into a private image within a 128 KiB budget and the remaining staging capacity at frame end. A full ring defers work. The descriptor becomes usable at the next interpolation group after the final band is ordered on the render queue. Cancellation retires the image through a frame fence.
4. Schedule likely first-use textures before a course or room becomes visible. A request's identity includes the resource generation and the actual full-image interpretation. A path can also be drawn as a subregion, with different coverage, or through a palette. Scene changes cancel unused requests. Keep both interpolation slots on the same residency state and measure any visible transition.

The star pilot activates at startup under `gDeveloperTools.ExperimentalPreparedTextures=1`. Reloaded supplies a 1024 × 1024 star surface, but Fast3D imports it as a 1024 × 2048 image with zero padding. The optional star trailer contains mips for that padded image and retains the original archive pixels. Deko3D stages the base, padding, and mips before first use in at most 1 MiB of image bytes per recording frame. The interpreter checks the live dimensions, byte count, source offset, and mip mode before adopting it. An early draw uses the same padded pixels and prepared mips through the synchronous uploader. Other tile layouts keep the existing importer. Entry stalls without texture imports need separate attribution.

## Build and prepare the pack

Use the 3.1 renderer `5d84a21101872f348a4ca67efde8606410befffe` with `tools/switch/libultraship-deko3d-texture-residency.patch` applied. Point `GHOSTSHIP_SWITCH_LIBULTRASHIP_SOURCE_DIR` at that tree and build `Ghostship_nro`.

Run the cooker locally with Python 3 and NumPy. The input archive stays available for a control run. Use one copy of the pack at a time so archive priority cannot mask the comparison.

```sh
python3 tools/switch/cook-hd-texture-mips.py input.o2r prepared.o2r
```

To prepare only the padded Reloaded star, add `--match 'alt/actors/star/star_surface' --pad-star`.

For the two verified Reloaded tile reshapes, add `--reshape-reloaded-tiles`. Castle Grounds masonry uses a 512 × 64 tile and the King Bob-omb crown rim uses a 64 × 512 tile. Both imports read the original image bytes in order. The cooker preserves those bytes and stores mip levels for the live dimensions. Older archives still use the original import paths. For an isolated comparison, turn on `gDeveloperTools.ExperimentalPreparedTextureBatch` along with `ExperimentalPreparedTextures`. The additional images use spare image-heap space, share the 1 MiB per-frame budget, and expire after 1200 recording frames unless adopted first. The batch defaults off.


## Optional castle painting texture deferral

Place an empty `castle-deferred-painting-textures.on` beside the Switch executable
to test deferral with Reloaded HD and synchronous texture loading. Restart after
adding or removing the marker and after changing alternate assets while testing.
The supported test configuration keeps the same archives and alternate-asset
setting from launch through painting use.

The castle still creates and resets its painting objects on the game thread.
Recognized stock paintings resolve their ripple texture array when the mesh
first needs it. Normal painting display lists keep their existing texture
selection. The factory checks the exact stock painting and array bytes.
Modified arrays, metadata redirects, HMC, and DDD retain eager loading.
Remove the marker to restore eager loading for every painting.

## Validation

- Compare the same Switch binary, archive assets, settings, and route with prepared mipmaps absent and present. Compare original image bytes and generated mip bytes, and confirm the interpreter actually consumed prepared levels. Check cold entry, warm traversal, and a route held out from tuning.
- For bounded uploads, force a large texture to span several emulator frames. Verify sampling after the final ordered band and zero waits induced by the streaming path. Exercise exhaustion, cancellation, rapid replacement, archive remapping, disabling alternate assets, shutdown, and re-entry. Confirm stale or partial images are never bound.
- Time resource acquisition, conversion, staging, GPU waits, and presentation separately. Count missed refreshes from presentation intervals instead of average FPS. Use docked Ryujinx for iteration, then confirm stock-clock 1080p on a V1 Switch before making a display-cadence claim. Include a long normal-play route and known worst cases in Cool, Cool Mountain, Bob-omb Battlefield, and Bowser stages.
