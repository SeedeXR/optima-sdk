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
that Unity imported works: FBX, OBJ, glTF or a mesh made by a script. When a parent and its child are both
selected, the parent is processed with everything under it, once.

| Command | Result |
|---|---|
| **GameObject > optima > Create LODs** | A new object `<name>_LODs` with an `LODGroup`, saved as `<name>_LODs.prefab`. LOD0 is the original; each ratio adds a level |
| **GameObject > optima > Reduce** | A new object `<name>_reduced` next to the original, with reduced meshes |

The same commands are in **Assets > optima** and in the context menus of the Hierarchy and the Project window.

The new meshes go into one asset, `<name>_LODs.asset` or `<name>_reduced.asset`, next to the model. They keep
their names, such as `statue_LOD1`. Meshes that are not assets, for example from the default cube or a script, put
their results in `Assets/Optima`. A prefab can only refer to assets, so scene-only meshes and materials are copied
into the asset too. Characters that file names cannot hold, such as `/` and `:`, become `_` in the file names.

optima runs as a separate process. The editor keeps running, and a progress bar shows the elapsed time. **Cancel**
stops the process. Objects that were finished before, when several are selected, are kept; the one in progress
leaves nothing. Script changes are applied when the run ends. Quitting the editor stops the run. The Console shows
what optima reports for each mesh, for example:

```
optima: ball
.../0_lod0.obj: 1984 tris (0.02 s)
  changed: distance 0.023% of the size on average, largest found 0.10%; normals 0.0050 degrees; texture 0.040%; area 100%
```

From a build script, `await OptimaTools.CreateLodsAsync(gameObject)` and `await OptimaTools.ReduceAsync(gameObject)`
(namespace `Seedexr.Optima`) return the new object. Call them from the main thread, as menu items and editor
callbacks run. They throw `OptimaException` with a message when something fails, and `OperationCanceledException`
when canceled.

### What is kept

| Kept | Not kept |
|---|---|
| Positions, normals, the first UV set, submeshes and their materials, renderer settings, the hierarchy | Other UV sets (lightmap UVs), vertex colours, bone weights and blend shapes |
| Active state, tag, layer and static flags of every object | Other components, such as colliders and scripts |
| Tangents, computed again when the original had them | |

Only `MeshFilter` meshes are read. Skinned meshes are left out. Inactive objects stay inactive and are part of their
level: they draw nothing, and if turned on later they switch with the level instead of showing at every distance.

## Settings

**Edit > Project Settings > optima**.

| Setting | Default | Saved in | Meaning |
|---|---|---|---|
| Executable | empty | `UserSettings/OptimaSettings.asset` | Path of `optima` (Windows: `optima.exe`) on this machine. The page shows which one is used |
| Lod Ratios | 0.5, 0.25, 0.1 | `ProjectSettings/OptimaSettings.asset` | Share of the triangles in LOD1, LOD2, and so on: more than 0, at most 1, decreasing. One level for each ratio |
| Screen Heights | 0.5, 0.25, 0.1, 0.02 | `ProjectSettings/OptimaSettings.asset` | Screen height below which LOD0, LOD1, and so on give way to the next. The last one culls. One more than the ratios, decreasing |
| Reduce Ratio | 0.5 | `ProjectSettings/OptimaSettings.asset` | Share of the triangles that Reduce keeps |

The levels are shared with everyone who uses the project. The executable is per user: the usual Unity `.gitignore` keeps `UserSettings`
out of version control. Each command checks only its own settings, so wrong screen heights do not stop Reduce.

The executable is looked up in this order:

1. The environment variable `OPTIMA`. It wins; use it on build machines.
2. The path in the settings.
3. `PATH`, then `/usr/local/bin`, `/opt/homebrew/bin`, `~/.local/bin` and `C:\optima\bin`.

An editor started from the Hub does not see the `PATH` of your terminal: set the path, `OPTIMA`, or install to
one of the folders above.

## Troubleshooting

| Message or problem | Cause and solution |
|---|---|
| `optima was not found on PATH or in ...` | Install optima, then set **Executable** in the settings or the `OPTIMA` variable |
| `The OPTIMA environment variable names ..., which does not exist` | Fix or remove `OPTIMA`. It wins over the settings |
| `optima lod failed with exit code ...` | The message holds what optima printed. Run the same command in a terminal to see more |
| `optima wrote no result for ...` | The executable is not optima, or a wrapper script lost its output. The message holds what it printed |
| `Cannot start ...` | The file is not an executable for this machine, or it is not executable. On macOS run `xattr -d com.apple.quarantine <path>/optima` and `chmod +x <path>/optima` |
| `... was deleted while optima ran` | The selected object was deleted during the run. Run the command again |
| `Project Settings > optima: ...` | A setting is out of range. The settings page shows the same message |
| The menu items are grey | Nothing selected has a `MeshFilter` with a mesh, or a command is still running |
| `Submesh ... is not made of triangles` | Lines and points cannot be reduced |
| Normal maps look wrong on the new mesh | The material needs tangents: they are computed only when the original had them |

## Run the tests

The tests are EditMode tests inside the package (`Tests/Editor`). They need `OPTIMA` set to the executable. They
delete only what they created, so results in `Assets/Optima` stay. The runner makes a temporary project outside the
repository, installs the package from disk with a `file:` path, and runs them in batch mode:

```bash
OPTIMA=<path>/optima plugins/unity/tests/run.sh
```

Without `OPTIMA` it uses the `optima` on `PATH`. It takes about 15 seconds on the test machine (macOS), and
prints each test, then the totals:

```
Passed  CreateLodsKeepsNormalsUvsAndMaterials  (0.26 s)
...
total="16" passed="16" failed="0" skipped="0"
PASSED
```

`--window` opens the editor once with its window. It copies `plugins/unity/tests/Screenshot.cs` into the project,
runs **Create LODs** from the menu on a sphere, saves a picture of the editor to `build-plugin/unity/screenshot.png`,
and quits. It needs an unlocked screen: with the screen locked the editor cannot read its window and crashes, so
the runner refuses. `UNITY` sets the editor, `PACKAGE` where the manifest gets the package (for example a
`git+file://` URL), and `TIMEOUT` the seconds the editor may take (600); after that the editor is killed. Results and
logs are in `build-plugin/unity`.

The editor saves global preferences and layouts, so the runner keeps a copy in `build-plugin/unity/prefs-backup` and
puts it back when it ends, also after Ctrl-C or a timeout, then deletes the copy. It also removes the files the editor
made for the temporary project. Only one run goes at a time (the lock is `~/Library/Caches/optima-unity-test.lock`),
and none starts while any Unity editor runs, as putting the copy back would undo what that editor saved. If the copy
cannot be put back, it stays, and the next run prints the commands to restore it.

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
