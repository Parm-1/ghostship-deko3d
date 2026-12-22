# Ghostship deko3d for Nintendo Switch

A Nintendo Switch fork of [HarbourMasters' Ghostship](https://github.com/HarbourMasters/Ghostship) with a native deko3d renderer tuned for stock Switch clocks. The release defaults to **unlimited draw distance and disabled model LODs**, including when using the optional **SM64 Reloaded HD** texture pack.

[**Download the latest Switch release**](https://github.com/Parm-1/ghostship-deko3d/releases/latest) · [Build from source](https://github.com/Parm-1/ghostship-deko3d/blob/switch-deko3d-3.7.0/docs/switch-build.md)

## What’s new in 3.7.0

- **Game Over restores the latest save.** Previously, the star count could jump back to the number you had when you launched the game. Saving again could overwrite newer progress. Unsaved progress still rolls back.
- **Clearer HUD counters.** With alternate assets enabled, the lives, coin and star counters give each digit more space and clamp the texture edges. Timer spacing is unchanged.
- **Level repairs.** Fixed stretched textures on the volcano trap in Lethal Lava Land, the green path and stone platforms in Bowser in the Dark World, and platform rims in Rainbow Ride and Bowser in the Sky. Closed gaps in Dark World, Rainbow Ride and Tiny-Huge Island.
- **Castle lighting.** The Wing Cap beam now draws over the numbered door emblems.
- **Optional lava horizon.** Enable **Enhancements → Graphics → Extend Lava Horizon** to fade the outdoor lava into the distance in Lethal Lava Land. It defaults off. Collision and damage boundaries stay the same.

**Upgrading from 3.6.0** — Back up your saves and settings, then replace only `Ghostship.nro` in `switch/ghostship-deko3d/`. Keep your current configuration, game archive, saves and mods.

## Install on Switch

1. Download the Switch ZIP from Releases and extract it to the root of your SD card. The release installs into its own `switch/ghostship-deko3d/` directory.
2. Run [Ghostship 3.0.0 on a desktop](https://github.com/HarbourMasters/Ghostship/releases/tag/3.0.0) with your own supported US or Japanese Super Mario 64 dump to generate `sm64.o2r`. Copy `sm64.o2r` alongside `switch/ghostship-deko3d/Ghostship.nro`. If the Switch reports an outdated archive, regenerate it with the desktop version above.
3. Open `Ghostship.nro` from full-memory Homebrew Menu. If you use title takeover, hold **R** while launching an installed game to open Homebrew Menu.
4. To move an existing save, copy the `saves/` directory from a compatible Ghostship 3.0.0 install into the new folder before playing.

The 3.7.0 ZIP includes the Switch executable, its `ghostship.o2r` support archive, a 52-entry shader cache seed, and 53 embedded Deko3D shader programs. Existing compatible `sm64.o2r` game archives work with this release. The game holds a black screen while the renderer and game initialize. Version 3.6.0 includes render fixes in Whomp’s Fortress and nine other areas. The right edge of the Piranha Plant stairs overlaps the brick slope at both levels of detail, closing the gaps visible between treads. Both breakable walls retain a subtle diagonal line. Enable or disable Whomp King’s scaled shadow under **Enhancements → Fixes → Fix Whomp King Shadow**.

## Optional HD textures

Download the **Ghostship O2R HD** archive, `sm64-reloaded-v2.6.0-gs-o2r-hd.7z`, from [GhostlyDark's SM64 Reloaded v2.6.0 release](https://github.com/GhostlyDark/SM64-Reloaded/releases/tag/v2.6.0). Extract its `.o2r` into `switch/ghostship-deko3d/mods/`. Relaunch Ghostship, press **Minus**, and turn on **Enhancements → Graphics → Use Alternate Assets**.

The tested HD setup uses Reloaded textures with the original model geometry. Custom high-poly model packs add rendering work and can reduce performance.

## Controls and graphics

| Setting or control | Default or action |
| --- | --- |
| **Minus** | Open the in-game menu |
| **Press the right stick (R3)** | Change camera mode |
| **ZL or ZR** | Perform the original left-trigger action |
| **Enhancements → Graphics → Disable Draw Distance** | On, for unlimited object draw distance |
| **Enhancements → Graphics → Disable LoD** | On, to keep full-detail models at a distance |
| **Enhancements → Graphics → Extend Lava Horizon** | Off by default. Extends the appearance of outdoor lava in Lethal Lava Land |
| **Settings → Graphics → CRT Filter** | Subtle by default in the ZIP. Choose Off, Subtle, or Strong |
| **Stock Performance**, internal resolution, and VSync | Stock clocks, 1×, and VSync on |
| **Interpolation** | 60 FPS target with the original 30 Hz game simulation |

Version 3.1.0 fixes visible terrain cracks at the Whomp’s Fortress entrance and along the Thwomp stairs. The 3.1.0 release was exercised in Ryujinx. The previous 3.0.0 release was also played on a physical Switch with Reloaded HD and full visibility. [3.1.0 release notes](https://github.com/Parm-1/ghostship-deko3d/releases/tag/switch-deko3d-3.1.0)

## 3.6.0 benchmark versus 3.5.3

Fourteen Ryujinx 1.4.0 runs covered six courses and Castle Grounds at 1080p docked and 720p handheld, with stock and Reloaded HD textures. The table measures emulator presentation-path returns at a 60 FPS interpolation target. P99 is the 99th-percentile interval between returns. Both input packages were tested as shipped, with the disk shader cache cleared for the cold runs. CRT was off for the version comparisons.

| Route | 3.5.3 returns/s / P99 ms | 3.6.0 returns/s / P99 ms | 3.5.3 / 3.6.0 worst ms | Gaps over 50 ms |
| --- | ---: | ---: | ---: | ---: |
| 1080p · Reloaded HD · Bob-omb, Whomp’s Fortress, Cool Cool Mountain | 59.0 / 33.0 | 60.0 / 16.7 | 51.9 / 65.2 | 2 / 1 |
| 1080p · Reloaded HD · Snowman’s Land, Wet-Dry World, Tall Tall Mountain | 60.0 / 16.7 | 60.0 / 16.7 | 50.7 / 24.2 | 1 / 0 |
| 1080p · Stock textures · Bob-omb, Cool Cool Mountain, Snowman’s Land | 60.0 / 16.7 | 59.8 / 16.7 | 33.3 / 196.6 | 0 / 1 |
| 720p · Stock textures · Bob-omb, Whomp’s Fortress, Cool Cool Mountain | 60.0 / 16.8 | 60.0 / 16.7 | 33.7 / 17.1 | 0 / 0 |
| 1080p · Reloaded HD · Bob-omb, Whomp’s Fortress, Cool Cool Mountain · Shipped cache | 60.0 / 16.7 | 59.9 / 16.7 | 22.0 / 90.8 | 0 / 2 |
| 1080p · Stock textures · Normal File Select and Castle Grounds | 59.9 / 16.7 | 59.9 / 16.7 | 61.2 / 33.3 | 1 / 0 |

On the first cold HD route, 3.6.0 reduced P99 from **33.0 ms to 16.7 ms** and successful runtime shader stage compilations from **39 to 0**. With the shipped disk caches, that route had **16.7 ms P99 in both versions**. All three CRT presets rounded to **60.0 returns/s** on the same HD route in single trials. The longest 3.6.0 gameplay gap was **196.6 ms** during stock-texture Bob-omb movement at 1080p. Physical Switch timing remains unverified.

[Full benchmark report](https://github.com/Parm-1/ghostship-deko3d/releases/download/switch-deko3d-3.6.0/Benchmarks-3.6.0.md) · [Frame-time CSV](https://github.com/Parm-1/ghostship-deko3d/releases/download/switch-deko3d-3.6.0/Frame-times-3.6.0.csv)

## 3.5.0 performance versus original Switch OpenGL

At 1080p with Reloaded HD, the Bob-omb Battlefield wide view went from **22.6 to 60.0 returns/s** (2.66×).

| Workload | OpenGL returns/s | Deko3D returns/s | OpenGL P99 | Deko3D P99 |
| --- | ---: | ---: | ---: | ---: |
| 1080p docked, Reloaded HD · Bob-omb, Whomp’s Fortress, Cool Cool Mountain | 37.4 | 59.7 | 66.7 ms | 17.6 ms |
| 1080p docked, Reloaded HD · Snowman’s Land, Wet-Dry World, Tall Tall Mountain | 48.2 | 60.0 | 50.0 ms | 16.8 ms |
| 1080p docked, stock textures · Bob-omb, Cool Cool Mountain, Snowman’s Land | 39.1 | 59.9 | 51.0 ms | 16.9 ms |
| 720p handheld, stock textures · Bob-omb, Whomp’s Fortress, Cool Cool Mountain | 55.1 | 59.5 | 33.5 ms | 17.2 ms |
| 1080p docked, stock textures · castle grounds after File Select | 49.8 | 60.0 | 33.8 ms | 16.7 ms |
| 1080p docked, Reloaded HD · Bob-omb, Whomp’s Fortress, Cool Cool Mountain, shipped cache | 40.4 | 60.0 | 50.4 ms | 16.8 ms |

Ryujinx measured interpolated presentation-path returns at a 60 FPS target. Docked runs used unlimited draw distance and disabled LODs. Handheld used stock visibility. CRT was off. P99 is the 99th-percentile time between returns. Physical Switch timing remains unverified.

[Full benchmark and frame times](https://github.com/Parm-1/ghostship-deko3d/blob/release/switch-deko3d-3.5/docs/benchmarks-3.5.0.md)

## Development

- [Build the Switch fork from source](https://github.com/Parm-1/ghostship-deko3d/blob/switch-deko3d-3.7.0/docs/switch-build.md) for the pinned SDK and renderer instructions.
- Prepare the pinned Deko3D renderer and embedded shader bundle before building the Switch release. [Prepared Switch shaders](https://github.com/Parm-1/ghostship-deko3d/blob/switch-deko3d-3.7.0/docs/switch-prepared-shaders.md)
- [Visit HarbourMasters' Ghostship](https://github.com/HarbourMasters/Ghostship) for desktop releases and upstream documentation.

## Credits

This fork builds on [HarbourMasters' Ghostship](https://github.com/HarbourMasters/Ghostship) and lead developer [Lywx](https://github.com/kiritodv), [Kenix3's LibUltraShip](https://github.com/Kenix3/libultraship), and the [Shipwright-NX deko3d backend](https://github.com/MintCarasique/libultraship-nx). [GhostlyDark](https://github.com/GhostlyDark/SM64-Reloaded) maintains the optional HD texture pack. See the [project license](LICENSE.md) and [bundled font licenses](docs/font-licenses).
