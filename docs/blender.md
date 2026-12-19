# optima with Blender

The optima extension adds **Reduce**, **LODs** and **Remesh** to Blender. It runs the `optima` executable
in the background and adds the results as new objects. It is tested with Blender 5.3 on macOS and needs
Blender 5.3. It uses only Blender's Python interface and the executable, so the steps are the same on
Windows and Linux. [Install optima](installation.md) first.

## Install

Build the extension package from the repository root:

```bash
blender --command extension build --source-dir plugins/blender/optima --output-dir .
# created: "./optima-0.3.0.zip"
```

In Blender, open **Edit > Preferences > Get Extensions**, the arrow menu at the top right, **Install from
Disk**, and choose `optima-0.3.0.zip`. Or install it from the command line:

```bash
blender --command extension install-file -r user_default -e optima-0.3.0.zip
```

The extension finds `optima` on the `PATH` and in the usual install locations: `/usr/local/bin`,
`/opt/homebrew/bin`, `~/.local/bin` and `C:\optima\bin`. If it is somewhere else, open **Edit >
Preferences > Add-ons > optima** and set **optima executable**. The preferences show which executable is
used.

On macOS, Blender started from the Finder does not see your shell's `PATH`. Set the path if `optima` is
not in one of the locations above.

## Use

1. Select one or more meshes in Object Mode.
2. Open the sidebar of the 3D View (**N**) and its **optima** tab.
3. Choose the settings and click **Reduce**, **Make LODs** or **Remesh**.

The same commands are in **Object > optima**. They use the settings of the sidebar tab.

Each command works on every selected mesh. It uses the mesh with its modifiers, as you see it. It never
changes the selected objects: it adds new ones with the same transform.

| Command | Adds | Keeps |
|---|---|---|
| Reduce | `<name>_reduced` | Materials, UVs, smooth shading |
| Make LODs | `<name>_LOD0`, `<name>_LOD1`, ... | Materials, UVs, smooth shading |
| Remesh | `<name>_remeshed` | Materials, smooth shading. A remesh has no UVs unless you bake |

While optima runs, Blender keeps working. The status bar shows the step, for example
`optima: Suzanne: reduce (step 1 of 1). Esc to cancel`. Press **Esc** to stop the run. Nothing is added
until every step has finished, so a cancelled or failed run leaves the scene as it was. The temporary
files are removed in every case. The output of optima goes to the system console.

From a Python script the commands wait for the result:

```python
bpy.context.scene.optima.ratio = 0.1
bpy.ops.object.optima_reduce()  # also optima_lods, optima_remesh
```

## Settings

| Setting | Meaning |
|---|---|
| Target | Reduce to a **Ratio** of the triangles, or to a number of **Triangles** for each object |
| Bake Normal Map | Unwrap the result, then bake the source's detail into a normal map |
| Texture Size | Size of the baked textures, 512 to 4096 pixels |
| Levels | Number of LOD objects. `LOD0` is the full mesh |
| Step | Each LOD keeps this share of the triangles of the one before. 0.5 gives 100%, 50%, 25%, ... |
| Screen Size | Remesh: height in pixels at which the result must look the same as the source |

**Bake Normal Map** gives the result new UVs. The textures of the source do not fit them, so all its
materials become one new material named after the result. It holds the baked textures and the normal map,
packed into the `.blend` file. Only what Blender's glTF exporter writes is baked, so procedural shader
nodes are not. A mesh without materials gets a new material with only the normal map.

## Test the extension

```bash
plugins/blender/tests/run.sh               # headless, then with the window open
plugins/blender/tests/run.sh --headless    # without a display
```

The script builds and validates the package and installs it into a temporary Blender user folder in
`build-plugin/tests/`. Your own Blender settings are not read or changed. Set `BLENDER` and `OPTIMA` to
choose the executables. The headless test runs every command on generated meshes, one with a modifier and
two materials, and checks triangle counts, materials, UVs, smooth normals, names, transforms and the
untouched sources. It also checks a cancelled run, a missing executable and a failing command, and that
disabling the extension removes it. The window test starts Reduce as a click would, cancels one run with
Esc, finishes another and saves screenshots to `build-plugin/tests/`.

## Without the extension

1. **File > Export > glTF 2.0**, format **glTF Binary (.glb)**, with **Selected Objects**.
2. Run optima:

```bash
optima simplify high.glb -o low.glb --ratio 0.1
optima atlas low.glb -o low_uv.glb --size 2048
optima bake high.glb low_uv.glb --size 2048 --normal normal.png --ao ao.png
```

To keep the materials and textures of the original as well, add `-o low_textured.glb`: all of them are combined into one set of
textures for the new UVs, inside the file. Use that file instead of `low_uv.glb`, and skip step 4.

3. **File > Import > glTF 2.0**, `low_uv.glb`.
4. In the shader editor add an **Image Texture** with `normal.png`, set its **Color Space** to
   **Non-Color**, and connect it through a **Normal Map** node to the **Normal** input.

OBJ works too. Blender's and optima's normal maps both have green pointing up, so do not use
`--flip-green`.

## Displacement instead of a normal map

A displacement map moves real geometry, so silhouettes and close-ups keep the relief.

```bash
optima bake high.glb low_uv.glb --size 2048 --displacement height.png --projection raycast
# displacement: scale=0.0275219 (black -0.0275219, white 0.0275219)
```

Subdivide the low mesh (**Subdivision Surface**, **Simple**), add a **Displace** modifier with `height.png` as an image
texture in **Non-Color**, coordinates **UV**, **Midlevel** 0.5 and **Strength** twice the printed scale. On a head of
251,904 triangles reduced to 3%, this brought the mean distance to the original from 0.00088 to 0.00004.

With `--displacement height.exr` the map holds the distances themselves: **Midlevel** 0 and **Strength** 1, no scale.

## Batch processing

```bash
blender --background --python examples/blender_roundtrip.py -- /path/to/optima /tmp/optima_work
```

[`blender_roundtrip.py`](../examples/blender_roundtrip.py) makes a mesh, runs every optima command on
it and checks each result. Use it to confirm an installation or as a start for your own script.

## Troubleshooting

| Problem | Cause and solution |
|---|---|
| `optima executable not found ...` | Install optima, or set its path in **Preferences > Add-ons > optima** |
| `optima failed at <object>: <step>: ...` | The last line of optima's output. The system console has all of it |
| Reduce, LODs and Remesh are greyed out | Select a mesh and switch to Object Mode |
| A long run | Watch the status bar. **Esc** cancels it and leaves the scene as it was |
| Bumps look like dents | The map's colour space is sRGB: set **Non-Color** |
| `stopped at ... above the target` in the console | Remaining edges cannot be removed safely: use a higher ratio, or Remesh |
| Without the extension, the object origin moved to the world origin | optima writes world coordinates: **Object > Set Origin**. The extension moves the result back itself |
