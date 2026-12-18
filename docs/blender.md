# optima with Blender

Tested with Blender 5.3 on macOS. The add-on uses only Blender's Python interface and the `optima`
executable, so the steps are the same on Windows and Linux; only the path of the executable differs.
[Install optima](installation.md) first.

## Add-on

1. **Edit > Preferences > Add-ons**, the arrow menu at the top right, **Install from Disk**. Choose
   [`examples/blender/optima_addon.py`](../examples/blender/optima_addon.py) and enable **optima**.
2. Expand the add-on and set **optima executable**. Leave it empty if `optima` is on the `PATH` that
   Blender sees.

| Platform | Typical path |
|---|---|
| Windows | `C:\optima\bin\optima.exe` |
| macOS | `/usr/local/bin/optima` |
| Linux | `/usr/local/bin/optima` |

On macOS, Blender started from the Finder does not see your shell's `PATH`: set the path.

3. Select a mesh in Object Mode and choose **Object > Reduce with optima**.

| Setting | Meaning |
|---|---|
| Triangle ratio | Fraction of the triangles to keep |
| New UVs and normal map | Unwrap the result and bake the original's detail into a normal map |
| Texture size | Size of that map |

The result is a new object named `<name>_optima`; the original is untouched. Modifiers are applied to
the copy. Without baking, the original materials and UVs are kept. With baking, the UVs are new, so the
result gets a new material that holds the normal map; textures made for the old UVs do not fit it.

## Without the add-on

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
| `optima executable not found` | Set the path in the add-on preferences |
| Bumps look like dents | The map's colour space is sRGB: set **Non-Color** |
| `stopped at ... above the target` in the console | Remaining edges cannot be removed safely: use a higher ratio, or `optima remesh` |
| Object origin moved to the world origin | optima writes world coordinates: **Object > Set Origin** |
