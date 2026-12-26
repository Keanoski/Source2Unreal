# Source2Unreal.keano

Turns a Counter-Strike 2 map into an Unreal Engine 5.7 level: a Hammer map (`.vmap`) or a compiled one (`.vpk`). Made by .keano. Formerly "CS2 VMAP Importer".

## Install

Needs Visual Studio 2022 with the "Game development with C++" workload, because this is source code.

Coming from the CS2 VMAP Importer? Remove its `CS2VmapImporter` folder from `Plugins` first; the two cannot be installed together. Your settings and extracted files are taken over.

1. Copy the `Source2Unreal` folder into your project's `Plugins` folder (create it if needed).
2. Open the project and answer **Yes** when Unreal offers to build the missing module.

If Unreal does not offer that, run `BuildPlugin.bat`. It writes a ready-built copy to `Source2Unreal-Built`; put that one in `Plugins` instead. The engine path is at the top of the script.

## Import a map

1. **File** or **Tools > Import CS2 Map (.vmap, .vpk)...**
2. **Map File**: pick the map, preferably where it lives in `content/csgo_addons/<addon>/maps`. Prefabs, models and materials are found from there. For a compiled map pick its `.vpk`, see below.
3. **Source 2 Viewer CLI**: pick `Source2Viewer-CLI.exe` (free, https://s2v.app). It gets props, materials and textures out of the game files. Without it you still get all geometry, but only assets that are already decompiled.
4. **Import**. A report lists anything that could not be brought in.

The first import of a map is the slow one, because of the extraction. Extracted files are kept in `Saved/Source2Unreal` of the project (`Saved/CS2VmapImporter` if that already exists).

Custom models are read from their compiled version in `game/csgo_addons/<addon>`. When the addon has none, for example because it is a copy under another name, the plugin looks through your other addons, the most similar name first.

## Compiled maps (.vpk)

Official maps are in `game/csgo/maps`, workshop maps in `steamapps/workshop/content/730/<number>`, your own builds in `game/csgo_addons/<addon>/maps`. Pick the `.vpk` as Map File; `Source2Viewer-CLI.exe` has to be set. The plugin decompiles the map first and keeps the result until the `.vpk` changes. The 3D skybox, which is a package of its own, is fetched as well.

If you have the `.vmap`, use that: compiling throws information away. From a `.vpk`,
- brushes and props are cut up and joined the way the compiler left them, with generated names,
- smart props are ordinary meshes, cables that are drawn as particles are missing,
- the separate collision shapes are left out, because the visible meshes collide themselves.

Only use maps you have the right to use. Valve's and other people's maps and assets remain theirs.

From Python: `unreal.VmapImportLibrary.import_vmap(r"C:\...\maps\de_example.vmap")`

## Big maps

Tick **Lightweight** in the import window. It
- joins world brushes into larger meshes and turns repeated props into instances, so there are far fewer actors,
- leaves out clip and trigger brushes,
- uses textures at up to *Max Texture Size* (also for textures that were imported earlier),
- lets only the strongest *Max Shadow Lights* lights cast shadows, unless MegaLights is on in the project,
- uses Nanite on meshes from 128 triangles.

Single brushes and repeated props can then no longer be picked as separate actors.

## What becomes what

| Hammer | Unreal |
| --- | --- |
| Meshes | Static meshes, one per Hammer mesh (or merged per grid cell, optional), with UVs, normals, tint and blend painting |
| Displacement / subdivision | Real geometry, stitched between detail levels |
| Prefabs, groups, instances | Resolved, also nested; instances share one mesh |
| Overlays, decals | Meshes laid exactly onto the brushes behind them, drawn slightly towards the camera so they do not flicker |
| Cables | Tube meshes |
| Props (any entity with a model) | Static mesh actors with skin, tint, scale and material override |
| Smart props | Rebuilt from their `.vsmart` file with the settings, sizes and choices stored in the map |
| Props that play an animation (`StartingAnim`, `DefaultAnim`, `IdleAnim`) | Skeletal mesh actors with that animation, looping if it loops in the map |
| Materials | Instances of two master materials (standard, two-layer blend): colour, normal, roughness, metal, AO, opacity, glow |
| `light_omni2`, `light_barn`, `light_rect`, `light_spot`, `light_environment` | Point, rect, rect, spot and directional lights in physical units |
| Sky, fog | Sky atmosphere, sky light, height fog |
| 3D skybox | Enlarged, in place, without collision |
| Clip and trigger brushes | Invisible collision and overlap volumes |
| Spawns, other entities | Player Starts, Target Points with their keys as actor tags |

## Not imported

- Parts of some smart props: pieces that follow a path are left out, bent pieces are placed straight, and pieces that Hammer drops onto a surface keep their own height. The report says when that happens. Purely random variation can differ from what Hammer shows.
- Entity logic, particles, sounds, post processing, baked lighting.
- The sky texture (a sky atmosphere is used), detail textures, and custom shader effects such as water or wind.
- Hammer's deformers: the affected meshes come in undeformed.
- Physics on props, and collision on animated ones.

Animated props always move while playing and in Sequencer. In the editor viewport they move right after an import (with *Realtime* on); after reloading the level, tick *Update Animation in Editor* on the skeletal mesh component. For an exact frame in a render, add the actor and its `AS_...` animation to the sequence.

Animated meshes are kept on a new import. To rebuild one, delete its `SKM_`, `SKEL_` and `AS_` assets first.

If the map looks too bright or dark, use *Light Intensity Scale* or the level's exposure settings; CS2 grades its image in ways a map file does not describe.
