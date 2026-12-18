# optima with Unreal Engine

Tested with Unreal Engine 5.9 on macOS. The script uses Unreal's Python interface only; on Windows and
Linux just the paths differ. [Install optima](installation.md) first.

## When to use it

Nanite creates its own levels of detail from the imported mesh. optima is useful when Nanite is off or
unavailable (mobile, VR, some translucent materials), when the source mesh is too heavy for the
repository, or when you need collision and distance proxies.

## Static mesh with LODs

1. **Edit > Plugins**: enable **Python Editor Script Plugin** and restart the editor.
2. Open **Window > Output Log**, switch the input from `Cmd` to `Python`, and run:

```python
import sys; sys.path.append(r"C:\optima-sdk\examples\unreal")
import optima_lods
optima_lods.import_with_lods(r"C:\art\statue.glb", "/Game/Statues", optima=r"C:\optima\bin\optima.exe")
```

On macOS and Linux:

```python
import sys; sys.path.append("/home/me/optima-sdk/examples/unreal")
import optima_lods
optima_lods.import_with_lods("/home/me/art/statue.glb", "/Game/Statues", optima="/usr/local/bin/optima")
```

The script imports the original as LOD 0, makes one reduction per ratio, sets them as LOD 1 to 3,
switches Nanite off for this mesh and saves it. Pass `ratios=(0.3, 0.1)` for other levels. OBJ and GLB
are supported. The file must contain one mesh: join separate parts before exporting, because optima
merges them. Materials are matched by name. Measured result for a 15,744-triangle mesh: LODs of 15,744, 7,871, 3,935 and 1,574
triangles.

On a build machine:

```bash
UnrealEditor-Cmd Project.uproject -ExecutePythonScript="/path/to/job.py" -nullrhi -unattended
```

End the job with `unreal.SystemLibrary.quit_editor()`. `-run=pythonscript` does not work here: that mode
has no editor subsystems.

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

## Good to know

| Observation | Explanation |
|---|---|
| glTF models are 100 times larger than OBJ models | glTF is in metres and Unreal in centimetres, so the glTF importer converts. OBJ has no unit: scale it on import |
| The triangle count in the editor is lower than what optima wrote | Nanite is on and the editor shows its fallback mesh |
| `'NoneType' object has no attribute 'set_nanite_settings'` | The script ran with `-run=pythonscript`; see above |
| `No module named optima_lods` | The path in `sys.path.append` must be the folder that contains the script |
