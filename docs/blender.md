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

The same commands are at the end of the **Object** menu, as **Reduce with optima**, **Make LODs with
optima** and **Remesh with optima**. They use the settings of the sidebar tab.

Each command works on every selected mesh. It uses the mesh with its modifiers, as you see it. Meshes
without faces are skipped, and the message names them. A command never changes the selected objects. It
adds new ones where the sources are now, with the same parent, parent bone and transform. It goes into the
source's collections, or into the scene's collection if those are linked from a library.

A result has no constraints or modifiers, so it does not follow what a constraint does to its source
later. An Armature parent becomes a plain parent: the result already has the posed shape, which the
armature must not deform again.

| Command | Adds |
|---|---|
| Reduce | `<name>_reduced` |
| Make LODs | `<name>_LOD0`, `<name>_LOD1`, ... |
| Remesh | `<name>_remeshed`. A remesh has no UVs unless you bake |

A new object keeps from its source:

- the material slots, in their order, empty slots included. A material in two slots keeps both slots, but
  the faces of both go to the first;
- the normals and smooth shading;
- the first two UV maps, with their names, and which one is active. optima keeps two UV maps. If the
  active map is a third one, it is dropped and the first map becomes active;
- the colour attribute used for rendering, with its name. optima keeps one colour attribute.

While optima runs, Blender keeps working. The status bar shows the step, for example
`optima: Suzanne: reduce (step 1 of 1). Esc to cancel`. Press **Esc** to stop the run that is going and
every run that waits. Nothing is added until every step has finished, so a cancelled or failed run leaves
the scene as it was. If another object
is in Edit Mode when the run finishes, the results wait until you return to Object Mode. The temporary
files are removed when the run ends, also when it is cancelled or fails, or when the extension is disabled
during the run. The output of optima goes to the system console.

**Repeat Last** (**Shift R**) and scripts in Blender's window also run in the background. The call exports
the selected meshes with the settings of that moment, then returns `{'CANCELLED'}` at once; the results
arrive later, each under its own undo step. Errors such as a missing executable are reported by the call
itself. Runs go one after another: a script that calls Reduce for many objects queues one run per call,
and the status bar shows how many runs wait. Disabling the extension or opening a file cancels the runs
that have not finished. In `blender --background` the commands wait for the result:

```python
bpy.context.scene.optima.ratio = 0.1
bpy.ops.object.optima_reduce()  # also optima_lods, optima_remesh
```

## Settings

| Setting | Meaning |
|---|---|
| Target | Reduce to a **Ratio** of the triangles, or to a number of **Triangles** for each object |
| Bake Normal Map | Reduce and Remesh: unwrap the result, then bake the source's detail into a normal map |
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
choose the executables.

The headless test runs every command on generated meshes, one with a modifier and two materials. It checks
triangle counts, names, transforms, parents (a sheared one, a bone, an Armature parent, a constrained
child, a parent deleted during the run), collections (a linked one too),
material slots (a linked and a local material of the same name too), UV maps, colours and the untouched
sources. It compares the normals of each result with the source's, also under a non-uniform and a mirroring
scale, and times the normals step on 3 million face corners. It checks that queued runs start one optima at
a time, and that rounding is not taken for a shear. It also checks a cancelled run, a run stopped
by disabling the extension, a mesh without faces, a missing executable, a failing command, and that
disabling the extension removes it.

The window test checks that the panel draws without errors and starts Reduce as its button would. It
cancels one run with Esc, then one running and two waiting runs with a single Esc. It finishes a run,
repeats it with Repeat Last, and checks that a result waits while another object is in Edit Mode. It calls
Reduce from a script twice, with a different selection and ratio each time, and once before switching to
Edit Mode. It disables or reloads the extension, or opens a file, between a script call and the start of
its run. It saves screenshots to `build-plugin/tests/` and checks that the result shows in one. Any Python
error in either log fails the script.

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
| A long run | Watch the status bar. **Esc** stops the running and all waiting runs and leaves the scene as it was |
| Bumps look like dents | The map's colour space is sRGB: set **Non-Color** |
| `stopped at ... above the target` in the console | Remaining edges cannot be removed safely: use a higher ratio, or Remesh |
| Without the extension, the object origin moved to the world origin | optima writes world coordinates: **Object > Set Origin**. The extension moves the result back itself |
