# optima with Unreal Engine

The optima plugin adds an **optima** menu to Static Mesh assets in the Content Browser. It makes LODs
and reduced copies with the optima executable. It is written in Python, so it loads without compiling.
Tested with Unreal Engine 5.9 on macOS; on Windows and Linux only the paths differ (not verified).
[Install optima](installation.md) first.

Contents: [Install](#install) · [Use](#use) · [Settings](#settings) · [Nanite](#nanite)
· [Troubleshooting](#troubleshooting) · [Tests](#run-the-tests) · [Normal maps](#low-poly-model-with-a-normal-map)

## When to use it

Nanite creates its own levels of detail from the imported mesh. optima is useful when Nanite is off or
unavailable: mobile, VR, some translucent materials.

## Install

1. Copy the folder [`plugins/unreal/Optima`](../plugins/unreal/Optima) into the `Plugins` folder of
   your project, `<Project>/Plugins/Optima`. For all projects, copy it to
   `<Engine>/Engine/Plugins/Marketplace/Optima` instead.
2. Open the project. A plugin in the project folder is on by default. A plugin in the engine folder is
   off: turn on **optima** in **Edit > Plugins** and restart.

The plugin turns on what it needs: **Python Editor Script Plugin**, **Editor Scripting Utilities**,
**glTF Exporter** and **Interchange**. All of them come with the engine.

## Use

Right-click one or more Static Mesh assets in the Content Browser and open **optima**.

| Entry | What it does |
|---|---|
| **Generate LODs** | Makes LOD 1, 2 and 3 from LOD 0, with 50%, 25% and 10% of the triangles LOD 0 renders, and sets their screen sizes. LOD 0 stays as it is. LODs the mesh had before are replaced. |
| **Reduce into new asset** | Makes `<Name>_optima` next to the mesh: a copy with 25% of the triangles as its only LOD. The copy keeps the material slots, materials, collision, sockets, lightmap settings and Nanite setting. It has no source file, so **Reimport** does not apply to it. A Nanite hi-res source is left out of the copy, so Nanite builds from the reduced mesh; the dialog says so. The original is not changed. |
| **Settings** | Opens `Config/Optima.ini` of the project. The first time, it writes the file with the defaults. |

Both leave the asset unsaved: save it to keep the result, or close without saving to drop it.
**Edit > Undo** does not undo them. A progress window shows each step.

With several meshes selected, a mesh that fails is skipped and the next one goes on. **Cancel** stops:
the mesh being worked on stays as it was, and the ones after it are not touched. At the end one dialog
lists what was done, what failed and what was not changed, and why. The Output Log has the same lines,
starting with `optima:`.

Everything that can fail on optima's side (export, reduction, import) happens before the mesh changes.
If Unreal itself fails while it sets the LODs, the mesh can be left half changed. It is unsaved, so
close it without saving to get the old one back.

Only assets in the project's Content folder (`/Game`) can be changed. Engine assets and the content of
plugins, also of project plugins, are refused: copy the asset into the project's Content folder first.

How it works: the plugin exports the full source mesh as glTF, also when Nanite is on. Each material
slot becomes its own glTF material. optima reduces the file, and the plugin imports the result without
materials. Then it puts each section back in the slot it came from. Each LOD gets the build settings of
LOD 0, so normals, scale and lightmap UVs are made the same way; a new asset gets those of the
original. If LOD 0 has a **Percent Triangles** below 100%, the ratios count from what it renders.

What comes through: positions, normals, UV channels 0 and 1, and vertex colours (not tested in
Unreal). UV channels 2 and up are left out, and the dialog says so. Lightmap UVs that Unreal generates
are generated again for every LOD. Lightmap UVs made by hand in channel 2 or up, or generated from
channel 2 or up, cannot be kept, so the plugin refuses such a mesh: use channel 0 or 1.

Result for the test mesh of [`plugins/unreal/tests`](../plugins/unreal/tests), a bumpy ball of 9,024
triangles with two material slots, each section showing the other's slot: LODs of 9,024, 4,512, 2,256 and 902 triangles. In every LOD each
slot covers the same part of the surface as in LOD 0, with the same UV range. All normals point
outward, and all triangles face the way of their normals. In the editor the four LODs look the same
except for the density of their triangles.

From Python, for example in a script or the Output Log:

```python
import unreal, optima_unreal
mesh = unreal.load_asset("/Game/Props/Statue")
notes = optima_unreal.generate_lods(mesh, ratios=[0.5, 0.2], screen_sizes=[0.6, 0.3])
asset, notes = optima_unreal.reduce_to_new_asset(mesh, ratio=0.1)
unreal.EditorAssetLibrary.save_loaded_asset(asset)
```

This works in a commandlet too, so a build machine can run it:

```bash
UnrealEditor-Cmd Project.uproject -run=pythonscript -script=/path/to/job.py -nullrhi -unattended
```

The exit code of the commandlet does not show Python errors. Print a marker at the end of the job and
look for it in the log.

## Settings

Each project has its own settings file, `<Project>/Config/Optima.ini`:

```ini
[optima]
executable =
lod_ratios = 0.5, 0.25, 0.1
lod_screen_sizes = 0.7, 0.5, 0.3
reduce_ratio = 0.25
```

| Key | Meaning |
|---|---|
| `executable` | Path of the optima executable. Empty: found automatically, see below. |
| `lod_ratios` | Share of the triangles of LOD 0 in LOD 1, LOD 2 and so on. One LOD for each value. |
| `lod_screen_sizes` | Screen size at which each of those LODs takes over, one for each ratio. LOD 0 starts at 1.0. |
| `reduce_ratio` | Share of the triangles that **Reduce into new asset** keeps. |

The plugin looks for the executable in this order:

1. The `OPTIMA` environment variable. It wins over the file.
2. `executable` in `Optima.ini`.
3. `optima` on the `PATH`.
4. `/usr/local/bin`, `/opt/homebrew/bin`, `~/.local/bin`, `C:\optima\bin` and `C:\Program Files\optima\bin`.

The file belongs to the project, so a path in `executable` is committed with it and is the same for
everyone. For a path on one machine only, set the `OPTIMA` environment variable. On macOS an editor
started from the Dock or Finder has a short `PATH`: install optima in `/usr/local/bin`, as
[the installation guide](installation.md) does, or use `OPTIMA`. On Windows a path without `.exe` works
too.

The default screen sizes keep the triangles about as dense on screen as in LOD 0. The area on screen
goes with the square of the screen size, so a LOD with a quarter of the triangles fits half the size:
the square roots of 0.5, 0.25 and 0.1 are 0.71, 0.5 and 0.32.

## Nanite

Unreal turns on Nanite for imported meshes, and Nanite ignores LODs. **Generate LODs** therefore turns
Nanite off for that mesh. It says so in a dialog and in the log. To use Nanite again, open the mesh and
turn on **Enable Nanite Support** in its Nanite settings. The LODs stay in the asset, unused.

**Reduce into new asset** keeps the Nanite setting of the original.

## Troubleshooting

| Message or symptom | What to do |
|---|---|
| `optima not found on PATH or in ...` | Install optima, or set `executable` in `Optima.ini` or the `OPTIMA` environment variable. |
| `optima not found at <path>, the path given by ...` | That path is wrong. Fix it or remove it. |
| `optima lod failed: ...` | optima could not read or reduce the mesh. Run the command from the log by hand to see why. Both entries run `optima lod`. |
| `... is not in the Content folder of the project` | Engine and plugin assets are not changed. Copy the asset into the project. |
| `... has its lightmap UVs in UV channel 2` | optima keeps UV channels 0 and 1. Turn on **Generate Lightmap UVs** for LOD 0, or move the lightmap UVs to channel 1. |
| `... makes its lightmap UVs from UV channel 2` | Generate the lightmap UVs from channel 0 or 1. |
| No **optima** entry in the menu | Check **Edit > Plugins**: optima and Python Editor Script Plugin must be on. The Output Log shows `optima: could not add the menu` if the start failed. |
| The triangle count in the editor is lower than what optima wrote | Nanite is on, and the editor shows its fallback mesh. |
| glTF models are 100 times larger than OBJ models | glTF is in metres and Unreal in centimetres, so the glTF importer converts. The plugin exports and imports glTF, so its results keep the size. OBJ has no unit: scale it on import. |

## Run the tests

The tests run in the real editor. They need Unreal Engine 5.9 and an optima executable. `UE_ROOT` is
the folder of the engine, the one that holds `Engine/`:

```bash
export UE_ROOT=/path/to/UE_5.9 OPTIMA=/path/to/optima
plugins/unreal/tests/run.sh               # headless, then with the window
plugins/unreal/tests/run.sh --headless    # headless only
```

The script makes a project in `build-plugin/ue-test/OptimaTest` and copies the plugin into its
`Plugins` folder, as a user installs it. The editor runs with a derived data cache that only these tests
use, `-ddc=(ZenLocal(Sandbox=OptimaTests))`: a separate Zen instance with its data in the `Data_OptimaTests`
folder next to the usual one, kept between runs. Results then do not depend on what other projects
cached, and the tests add nothing to the user's cache. Its first run with the window compiles all
shaders again.

| Test | What it checks |
|---|---|
| `test_headless.py`, under `UnrealEditor-Cmd -run=pythonscript -nullrhi` | The plugin is loaded from the project and its menu is registered; each menu entry's own Python runs. Generate LODs: 4 LODs, fewer triangles in each, the ratios and screen sizes, the material slots, the build settings of LOD 0 in every LOD, and for every slot of every LOD its place on the surface, its UVs, its normals and the way its triangles face. A second run replaces the LODs. Ratios when LOD 0 renders 50%. A generated lightmap channel 2 is kept; one made by hand, or made from channel 2, is refused. Reduce into new asset: the triangles that render, with and without Nanite, the slots, materials, build settings, collision, socket and lightmap resolution, no source file, unsaved, the original unchanged, and a Nanite hi-res source left out so Nanite renders the reduction. Saved assets name no scratch file. A failure leaves the mesh as it was. Engine assets are refused. With several meshes, a failure goes on to the next and the dialog lists done, failed and not changed. Cancel stops optima and keeps what was done. Settings writes the defaults. Errors when the executable is missing, and `OPTIMA` winning over the file. |
| `test_editor.py`, with the editor window | The optima menu is registered under the Static Mesh menu of the Content Browser. Generate LODs, run as its menu entry runs it, on the asset selected in the Content Browser. Two screenshots of LOD 0 to 3 side by side, with their materials and as wireframe. |

The script prints each check and ends with `headless: OK` and `editor window: OK`. It exits with 1 if a
check fails. The Content Browser builds its menus only at the first right-click, and Python cannot
right-click, so the window test checks the optima menu under the name the Content Browser uses,
`ContentBrowser.AssetContextMenu.StaticMesh`. The logs and screenshots are in `build-plugin/ue-test`. The first start with the window
compiles shaders and can take long; `UE_TIMEOUT` sets the limit in seconds (default 3600). On macOS the
window needs the Metal Toolchain of Xcode: `xcodebuild -downloadComponent MetalToolchain`.

## Low-poly model with a normal map

```bash
optima simplify high.glb -o low.glb --ratio 0.1
optima atlas low.glb -o low_uv.glb --size 2048
optima bake high.glb low_uv.glb --size 2048 --normal normal.png --flip-green --ao ao.png
```

To keep the materials and textures of the original as well, add `-o low_textured.glb`: all of them are combined into one set of
textures for the new UVs, inside the file. Use that file instead of `low_uv.glb`; the importer makes the material and its textures.

1. Drag `low_uv.glb`, `normal.png` and `ao.png` into the Content Browser.
2. Open the normal map: **Compression Settings** must be **Normalmap** and **sRGB** off.
3. For the occlusion map use **Masks** and switch **sRGB** off.

`--flip-green` matters: Unreal expects green pointing down. For a map made without it, set **Flip Green
Channel** in the texture's settings.

For real relief, add `--displacement height.png --projection raycast`. The command prints the scale: the distance at full
white. Import the map with **Compression Settings** **Grayscale** or **Displacementmap** and **sRGB** off, and use
`(value - 0.5) * 2 * scale` as the displacement along the normal. With `--displacement height.exr` the map holds the
distances themselves, in centimetres if the model is in centimetres: Unreal imports it as HDR, and the value is the
displacement.
