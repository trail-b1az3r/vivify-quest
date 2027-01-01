# Vivify Quest Standalone

Cryzio and trail-b1az3r maintain this build of the Vivify Standalone 2.2 runtime for Beat Saber 1.40.8 on Quest. Vendrix's Quest work inspired the rendering and map-controlled Bloom choices in this build.

## Rendering and map settings

Native Android bundles load directly. The runtime can translate a local PC bundle for Quest, adapting supported shader stages, materials, and stereo blits. Geometry programs use the supported native and translated paths. Results depend on the shader and headset driver.

Settings Setter shows the proposed changes before playing and restores the previous settings afterward. Vivify Bloom runs when a Vivify map requests it and the player accepts. The mod leaves the game's Bloom preference alone.

Map-authored note and saber replacements remain part of map playback. The separate model library for bringing assets from one map into another is disabled. Vivify play does not submit scores in this build.

## Build

Use QPM 1.5.11 and Android NDK r27d. From this directory, run:

    qpm restore
    qpm s build
    python scripts/package_qmod.py

The package is written to release/Vivify-Standalone-2.2-Cryzio-Trail.qmod.

## Credits

Original Vivify by Aeroluna. This modified build is based on Standalone 2.2 by Liam Sitbon, Vendrix, trail-b1az3r, and Quest port contributors. Upstream source and notices are available in [Vivify Quest](https://github.com/trail-b1az3r/vivify-quest). See [LICENSE](LICENSE), [the repository license](licenses/Rayla-TBRL.txt), and [third-party notices](licenses/THIRD-PARTY-NOTICES.md).
