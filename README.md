# Source2Unreal
*WORK IN PROGRESS*

**Turn a Counter-Strike 2 map into an Unreal Engine 5.7 level.** Pick a map, click Import, and fly around in it.

It reads two kinds of map file:

| File | What it is | Examples |
| --- | --- | --- |
| `.vmap` | The editable map from Hammer, CS2's map editor | Maps you made yourself, Valve's example maps |
| `.vpk` | The finished map the game loads | Mirage, Dust 2, Inferno, workshop maps |

You get the walls, models, textures, decals, lights and 3D skybox. You don't get a playable CS2 match: game rules, sounds and particles stay behind.

**Never used Unreal before?** That's fine. Follow the steps from top to bottom. Everything you need is free.

- [What you need](#what-you-need)
- [1. Install Unreal Engine 5.7](#1-install-unreal-engine-57)
- [2. Install Counter-Strike 2](#2-install-counter-strike-2)
- [3. Get Source 2 Viewer CLI](#3-get-source-2-viewer-cli)
- [4. Make a project and add the plugin](#4-make-a-project-and-add-the-plugin)
- [5. Import your first map](#5-import-your-first-map)
- [6. Look around](#6-look-around)
- [Where to find maps](#where-to-find-maps)
- [Fixing problems](#fixing-problems)
- [More details](#more-details)

## What you need

- **Windows 10 or 11.** 32 GB of memory and a graphics card with 8 GB or more are a good target. Less can work for small maps.
- **About 150 GB of free space**, ideally on an SSD. One big map can take more than 15 GB.
- **Unreal Engine 5.7.** Other versions, such as 5.6 or 5.8, won't work.
- **Counter-Strike 2** on Steam. The models and textures come from your own copy of the game.
- **Source 2 Viewer CLI 21.2.** A small free tool that unpacks the game files.
- **Visual Studio 2022**, but only if you build the plugin yourself. See step 4.

You don't need Python, and you don't need to write any code.

## 1. Install Unreal Engine 5.7

This is the biggest download, so start it first.

1. Download and install the **Epic Games Launcher** from [unrealengine.com/download](https://www.unrealengine.com/en-US/download).
2. Open it and sign in, or make a free account.
3. Click **Unreal Engine** on the left, then **Library** at the top.
4. Click the **+** next to **Engine Versions**.
5. On the new tile, click the version number and choose **5.7** (any 5.7.x is fine).
6. Click **Install**.

You can do steps 2 and 3 while it downloads.

## 2. Install Counter-Strike 2

1. Install **Counter-Strike 2** in Steam.
2. Want to practise on Valve's example maps, or make your own? Right-click CS2 in your library, choose **Properties > DLC** and tick **Counter-Strike 2 Workshop Tools**. If it isn't listed, restart Steam.

## 3. Get Source 2 Viewer CLI

1. Open the [21.2 download page](https://github.com/ValveResourceFormat/ValveResourceFormat/releases/tag/21.2) and scroll down to **Assets**.
2. Download **cli-windows-x64.zip**. The other files are different programs.
3. Right-click the zip, choose **Extract All** and extract it to `C:\Source2Viewer`.
4. Check that `C:\Source2Viewer\Source2Viewer-CLI.exe` is there.

Don't double-click the `.exe`, the plugin runs it for you. Stick to 21.2, because a newer version may write files the plugin can't read.

## 4. Make a project and add the plugin

A *project* is the folder where Unreal keeps your work. The plugin goes inside it.

### First, choose which download to use

Look under **Releases** on this GitHub page.

- **There is a ready-built zip:** use that one. You don't need Visual Studio.
- **There isn't one:** click the green **Code** button, then **Download ZIP**. Your PC then has to build the plugin once, which needs Visual Studio:
  1. Download [Visual Studio 2022 Community](https://aka.ms/vs/17/release/vs_community.exe) (free).
  2. In its installer, tick **Game development with C++** and click **Install**.

### Make the project

1. In the Epic Games Launcher, click **Launch** on the 5.7 tile. The first start can take several minutes.
2. Choose **Games**, then **Blank**.
3. On the right, choose **Blueprint** if you have the ready-built zip, or **C++** if you are building it yourself. Untick **Starter Content**.
4. Set the location to `C:\UE` and the name to `CS2Maps`. Avoid Desktop, Documents and OneDrive.
5. Click **Create** and wait until the editor opens.
6. Close Unreal again. If Visual Studio opened too, close that as well.

### Add the plugin

1. Open `C:\UE\CS2Maps` in File Explorer and make a new folder called `Plugins`.
2. Right-click the zip you downloaded and choose **Properties**. If there is an **Unblock** box, tick it and click **OK**.
3. Extract the zip into `Plugins`.
4. Rename the extracted folder to `Source2Unreal` if it's called something else, such as `Source2Unreal-main`.
5. Check that this file exists. If it does, everything is in the right place:

   ```
   C:\UE\CS2Maps\Plugins\Source2Unreal\Source2Unreal.uplugin
   ```

6. Double-click `CS2Maps.uproject` to open the project. If Unreal asks to rebuild missing modules, click **Yes** and wait a few minutes. (With the ready-built zip it shouldn't ask. If it does, see [Fixing problems](#fixing-problems).)
7. Open the **Tools** menu. If **Import CS2 Map (.vmap, .vpk)...** is there, the plugin works.

## 5. Import your first map

1. Click **Tools > Import CS2 Map (.vmap, .vpk)...**
2. Next to **Map File**, click **...** and pick a map. See [Where to find maps](#where-to-find-maps).
3. Under **Game Assets**, click **...** next to **Source 2 Viewer CLI** and pick `C:\Source2Viewer\Source2Viewer-CLI.exe`. You only do this once.
4. For a full-size map, tick **Lightweight**. It runs much faster.
5. Click **Import** and wait for the report. It lists what came in and what is missing.

> [!IMPORTANT]
> Unreal may look frozen or say **Not Responding** while it works. That's normal, so don't close it. A small map takes seconds to a few minutes. Big ones have taken 13 to 34 minutes on a PC with an RTX 4070. The first import of a map is the slowest.

## 6. Look around

The map opens by itself. It can look grey or blurry for the first few minutes while Unreal prepares the materials.

| To do this | Use |
| --- | --- |
| Look around | Hold the right mouse button and move the mouse |
| Fly | Hold the right mouse button and press W, A, S, D |
| Go up or down | Hold the right mouse button and press E or Q |
| Change speed | Hold the right mouse button and scroll |
| Jump to an object | Click it, then press F |
| Undo | Ctrl+Z |
| Save everything | Ctrl+Shift+S |

**To open the map again later:** open the project, press **Ctrl+Space**, go to **Content > CS2**, open the folder with the map's name and double-click the level.

## Where to find maps

These paths start in your CS2 folder. To open it, right-click CS2 in Steam and choose **Manage > Browse local files**.

| Map | Where |
| --- | --- |
| Small example map, good for a first try (needs the Workshop Tools) | `content\csgo_addons\addon_template\maps\content_examples\lighting_info.vmap` |
| Official maps | `game\csgo\maps\`, for example `de_mirage.vpk` |
| Maps you made in Hammer | `content\csgo_addons\<your map>\maps\` |
| Workshop maps you subscribed to | `steamapps\workshop\content\730\<number>\`, in your Steam library folder and not in the CS2 folder |

**Got both a `.vmap` and a `.vpk`? Pick the `.vmap`.** The `.vpk` is the finished version, so some information is already gone:

- Walls and models are cut up and merged, with odd names.
- Some hanging wires are missing.

**Did a friend send you their map?** Ask for both `content\csgo_addons\<map name>` and `game\csgo_addons\<map name>`, and put them in the same places in your CS2 folder. The second one holds the custom models and textures.

## Fixing problems

| Problem | Fix |
| --- | --- |
| Unreal says a module is **missing or built with a different engine version** | Check that you are using Unreal 5.7. If you are, install Visual Studio as described in step 4, open the project again and click **Yes** |
| The project **could not be compiled** | Visual Studio 2022 or its **Game development with C++** part is missing. Install it, restart the PC and try again |
| **Import CS2 Map** is not in the Tools menu | The plugin is probably one folder too deep. Compare with the path in step 4, close Unreal, move the folder and open the project again |
| The **Import** button is grey | No map is picked, or the file was moved |
| It says **there is no map** in the `.vpk` | You picked a file that only holds game assets, such as `pak01_dir.vpk`. Pick one from the table above |
| Walls are there, but no models or textures | Set **Source 2 Viewer CLI** (step 5) and import again |
| Some models or textures are missing | The report names them. Custom ones need the map's `game\csgo_addons\<map name>` folder |
| The plugin can't find the CS2 files | Set **Game Folder** in the import window to your `Counter-Strike Global Offensive` folder |
| Too bright or too dark | Open the view menu that says **Perspective**, find **Exposure**, untick **Game Settings** and drag **EV100** |
| Slow, crashing or out of memory | Close CS2 and your browser, then import again with **Lightweight** ticked |

Importing the same map again makes a new level next to the old one. The old one stays.

## More details

<details>
<summary><b>What Lightweight does</b></summary>

- Joins walls and floors into fewer, bigger pieces, and groups repeated models. You can no longer move single walls.
- Leaves out invisible clip and trigger brushes.
- Limits texture size (**Max Texture Size**).
- Lets only the strongest lights cast shadows (**Max Shadow Lights**), unless MegaLights is on in the project.
- Uses Nanite on almost every mesh.

</details>

<details>
<summary><b>What becomes what in Unreal</b></summary>

| In CS2 | In Unreal |
| --- | --- |
| Brushes and meshes | Static meshes with their texture mapping, tint and blend painting |
| Displacements | Real geometry |
| Prefabs and instances | Placed in full, also when nested |
| Overlays and decals | Meshes laid onto the surface behind them |
| Cables (from a `.vmap`) | Tube meshes |
| Props | Static mesh actors with their skin, tint and scale |
| Smart props (from a `.vmap`) | Rebuilt from their rules. Some parts can differ, and the report says when |
| Props that play an animation | Skeletal mesh actors with that animation |
| Materials | Material instances with colour, normal, roughness, metal, opacity and glow |
| Lights | Point, spot, rect and directional lights |
| Sky and fog | Unreal's sky atmosphere, sky light and height fog |
| 3D skybox | Enlarged and in place |
| Clip and trigger brushes (from a `.vmap`) | Invisible collision and overlap volumes |
| Spawn points | Player Starts |

</details>

<details>
<summary><b>What is left out</b></summary>

- Game logic, sounds, particles, post processing and baked lighting.
- The original sky picture.
- Special effects such as water and wind.
- Hammer's deformers. Those meshes come in undeformed.
- Physics on props, and collision on animated ones.

</details>

<details>
<summary><b>Animated props</b></summary>

They move while playing and in Sequencer. If one stands still in the editor after you reopen the level, select it and tick **Update Animation in Editor** on its skeletal mesh component.

A new import keeps the animated meshes it already made. To rebuild one, delete its `SKM_`, `SKEL_` and `AS_` assets first.

</details>

<details>
<summary><b>For developers</b></summary>

- `BuildPlugin.bat` makes a ready-built copy in `Source2Unreal-Built`, next to the plugin folder. Set your engine path at the top of the script first.
- Unpacked game files are kept in the project's `Saved\Source2Unreal` folder, so the next import is faster. It's safe to delete.
- Imports can be scripted with Unreal's built-in Python:

  ```python
  unreal.VmapImportLibrary.import_vmap(r"C:\path\to\de_example.vmap")
  ```

- Coming from the old **CS2 VMAP Importer**? Remove its `CS2VmapImporter` folder from `Plugins` first. The two can't be installed together.

</details>

## Credits and rights

Made by **.keano**. The game files are unpacked with [Source 2 Viewer](https://s2v.app).

This is a fan project. It is not made or approved by Valve or Epic Games, and it contains no game files. Maps, models and textures still belong to the people who made them, so ask before you share or publish someone else's work.
