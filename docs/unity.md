# optima with Unity

Tested with Unity 6000.4 on macOS. The editor script has no platform-specific code; on Windows and
Linux only the path of the executable differs. [Install optima](installation.md) first.

| Format | In Unity |
|---|---|
| OBJ | Built in. Use it for static meshes |
| glTF, GLB | Needs the package `com.unity.cloud.gltfast` (Package Manager, **Add package by name**) |
| FBX | Built in. Needs an optima [built with the FBX SDK](installation.md#fbx). Images are inside the file: select the model, **Materials > Extract Textures** |

Inside the editor, without files, use the C# binding instead: copy `share/optima/bindings/Optima.cs` from a
package anywhere under `Assets` and the library (`liboptima_c.dylib`, `.so` or `optima_c.dll`) to `Assets/Plugins`.
`new Optima.Mesh(positions, indices)`, `Run(stages)` and `Positions()`, `Indices()`, `Attribute("uv")` work on the
arrays of a `Mesh`; see [Use it from Python, C# and C](installation.md#use-it-from-python-c-and-c).

## LOD prefab from the editor

1. Copy [`examples/unity/OptimaLods.cs`](../examples/unity/OptimaLods.cs) into an `Editor` folder of the
   project, for example `Assets/Editor/`.
2. Select any asset, then **Assets > Optima > Set Executable...** and choose `optima` (Windows:
   `optima.exe`). Alternatively set the environment variable `OPTIMA`, which wins; use it on build
   machines.
3. Select an `.obj` model in the Project window, then **Assets > Optima > Create LOD Prefab**.

This writes next to `statue.obj`:

| File | Content |
|---|---|
| `statue_lod0.obj`, `statue_lod1.obj`, `statue_lod2.obj` | 50, 25 and 10 percent of the triangles |
| `statue_LODs.prefab` | A prefab with an `LODGroup`: the original, then the three reductions |

Change `Ratios` and `ScreenHeights` at the top of the script to change the levels. From a build script
call `OptimaLods.CreateLodPrefab("Assets/Models/statue.obj")`; it throws if optima fails.

## Low-poly model with a normal map

```bash
optima simplify statue.obj -o low.obj --ratio 0.1
optima atlas low.obj -o low_uv.obj --size 2048
optima bake statue.obj low_uv.obj --size 2048 --normal normal.png --ao ao.png
```

1. Put `low_uv.obj`, `normal.png` and `ao.png` in `Assets`.
2. Select `normal.png`, set **Texture Type** to **Normal map**, and apply.
3. Select `ao.png`, clear **sRGB (Color Texture)**, and apply.
4. Assign them to **Normal Map** and **Occlusion Map** of a Lit material.

Unity expects green pointing up, which is the default. Do not use `--flip-green`.

For real relief, add `--displacement height.png --projection raycast`. The command prints the scale: the distance at full
white. Import the map with **sRGB** cleared and a 16-bit format (**R 16 bit**). In a Lit material with vertex or pixel
displacement, the height of a texel is `(value - 0.5) * 2 * scale`: use an amplitude of twice the scale and a base of 0.5.
With `--displacement height.exr` the map holds the distances themselves, in the units of the model: an amplitude of 1 and
a base of 0. Unity imports it as an HDR texture.

## Check an installation

[`examples/dcc/`](../examples/dcc/README.md) contains a headless import test that prints triangle
counts, bounds and texture sizes as Unity sees them.

## Troubleshooting

| Problem | Cause and solution |
|---|---|
| `Win32Exception` or `cannot find the file` | The executable path is wrong: **Set Executable...** again |
| The menu item is grey | The selection contains no `.obj` asset |
| Lighting looks inverted | The texture type of the map is not **Normal map** |
| Facets on curved surfaces | Set **Normals** to **Calculate** with a 60 degree angle in the model's import settings |
