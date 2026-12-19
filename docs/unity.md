# optima with Unity

The package `com.seedexr.optima` creates LODs and reduced meshes from any model in the editor. It runs the
`optima` executable, keeps normals, UVs, submeshes and materials, and never changes the original assets.
Tested with Unity 6000.4.8f1 on macOS; that is the only supported version. [Install optima](installation.md) first.

## Install the package

In **Window > Package Manager**, click **+**, then one of:

- **Add package from git URL**: `https://github.com/SeedeXR/optima-sdk.git?path=plugins/unity/com.seedexr.optima`.
  Add `#<tag>` at the end to pin a release.
- **Add package from disk**: choose `plugins/unity/com.seedexr.optima/package.json` in a copy of this repository.

## Use it

Select one or more objects with a `MeshFilter`, in the Hierarchy or as models in the Project window. Any model
that Unity imported works: FBX, OBJ, glTF or a mesh made by a script.

| Command | Result |
|---|---|
| **GameObject > optima > Create LODs** | A new object `<name>_LODs` with an `LODGroup`, saved as `<name>_LODs.prefab`. LOD0 is the original; each ratio adds a level |
| **GameObject > optima > Reduce** | A new object `<name>_reduced` next to the original, with reduced meshes |

The same commands are in **Assets > optima** and in the context menus of the Hierarchy and the Project window.

The new meshes go into one asset, `<name>_LODs.asset` or `<name>_reduced.asset`, next to the model. Meshes that
are not assets, for example from the default cube or a script, put their results in `Assets/Optima`. A prefab
can only refer to assets, so scene-only meshes and materials are copied into the asset too.

optima runs as a separate process. The editor keeps running, and a progress bar shows the elapsed time. **Cancel**
stops the process and creates nothing. The Console shows what optima reports for each mesh, for example:

```
optima: ball
.../0_lod0.obj: 1984 tris (0.02 s)
  changed: distance 0.023% of the size on average, largest found 0.10%; normals 0.0050 degrees; texture 0.040%; area 100%
```

From a build script, `await OptimaTools.CreateLodsAsync(gameObject)` and `await OptimaTools.ReduceAsync(gameObject)`
(namespace `Seedexr.Optima`) return the new object. They throw `OptimaException` with a message when something fails.

### What is kept

| Kept | Not kept |
|---|---|
| Positions, normals, the first UV set, submeshes and their materials, renderer settings, the hierarchy | Other UV sets (lightmap UVs), vertex colours, bone weights and blend shapes |
| Tangents, computed again when the original had them | Other components, such as colliders and scripts |

Only `MeshFilter` meshes are read. Skinned meshes are left out.

## Settings

**Edit > Project Settings > optima**, saved in `ProjectSettings/OptimaSettings.asset`.

| Setting | Default | Meaning |
|---|---|---|
| Executable | empty | Path of `optima` (Windows: `optima.exe`). The page shows which one is used |
| Lod Ratios | 0.5, 0.25, 0.1 | Share of the triangles in LOD1, LOD2, and so on. One level for each ratio |
| Screen Heights | 0.5, 0.25, 0.1, 0.02 | Screen height below which LOD0, LOD1, and so on give way to the next. The last one culls. One more than the ratios |
| Reduce Ratio | 0.5 | Share of the triangles that Reduce keeps |

The executable is looked up in this order:

1. The environment variable `OPTIMA`. It wins; use it on build machines.
2. The path in the settings.
3. `PATH`, then `/usr/local/bin`, `/opt/homebrew/bin`, `~/.local/bin`, `C:\optima\bin` and `Program Files\optima\bin`.

An editor started from the Hub does not see the `PATH` of your terminal. Leave the setting empty in shared projects
and set `OPTIMA` or install to one of the folders above, as a path in the settings is the same for everyone.

## Troubleshooting

| Message or problem | Cause and solution |
|---|---|
| `optima was not found on PATH or in ...` | Install optima, then set **Executable** in the settings or the `OPTIMA` variable |
| `The OPTIMA environment variable names ..., which does not exist` | Fix or remove `OPTIMA`. It wins over the settings |
| `optima lod failed with exit code ...` | The message holds what optima printed. Run the same command in a terminal to see more |
| `Cannot start ...` | The file is not an executable for this machine, or it is not executable. On macOS run `xattr -d com.apple.quarantine <path>/optima` and `chmod +x <path>/optima` |
| The menu items are grey | Nothing selected has a `MeshFilter` with a mesh, or a command is still running |
| `Submesh ... is not made of triangles` | Lines and points cannot be reduced |
| Normal maps look wrong on the new mesh | The material needs tangents: they are computed only when the original had them |

## Run the tests

The tests are EditMode tests inside the package (`Tests/Editor`). The runner makes a temporary project outside the
repository, installs the package from disk with a `file:` path, and runs them in batch mode:

```bash
plugins/unity/tests/run.sh
```

It takes about a minute and prints each test, then the totals:

```
Passed  CreateLodsKeepsNormalsUvsAndMaterials  (0.30 s)
...
total="9" passed="9" failed="0" skipped="0"
PASSED
```

`--window` opens the editor once with its window, runs **Create LODs** from the menu on a sphere, saves a picture of
the editor to `build-plugin/unity/screenshot.png`, and quits. `UNITY` sets the editor and `OPTIMA` the executable;
without `OPTIMA` the runner uses `PATH` or builds optima into `build-plugin/rel`. Results and logs are in
`build-plugin/unity`. The runner restores the editor's global preferences when it ends.

## Other formats and the C# binding

| Format | In Unity |
|---|---|
| OBJ | Built in. Use it for static meshes |
| glTF, GLB | Needs the package `com.unity.cloud.gltfast` (Package Manager, **Add package by name**) |
| FBX | Built in. Needs an optima [built with the FBX SDK](installation.md#fbx). Images are inside the file: select the model, **Materials > Extract Textures** |

To work on arrays inside the editor without the executable, use the C# binding: copy
`share/optima/bindings/Optima.cs` from a package anywhere under `Assets`, and the library (`liboptima_c.dylib`, `.so`
or `optima_c.dll`) to `Assets/Plugins`. See [Use it from Python, C# and C](installation.md#use-it-from-python-c-and-c).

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

If lighting looks inverted, the texture type of the map is not **Normal map**. If curved surfaces show facets, set
**Normals** to **Calculate** with a 60 degree angle in the model's import settings.

## Check an installation

[`examples/dcc/`](../examples/dcc/README.md) contains a headless import test that prints triangle counts, bounds and
texture sizes as Unity sees them.
