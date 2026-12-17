# DCC / Game-Engine Round-Trip Verification

Scripts that import `optima`'s outputs into the authoring tools installed on a test
machine and check what each tool actually loaded. Every script runs headlessly and
reports one `OPTIMA_<TOOL> OK` line per asset; any failure exits non-zero (Maya, Unity)
or prints `OPTIMA_UE FAILED` (Unreal, whose commandlet exit code does not reflect
script errors).

| Tool | Script | What it checks |
|---|---|---|
| Blender | [`../blender_roundtrip.py`](../blender_roundtrip.py) | Creates the test asset, runs the `optima` CLI through every stage and re-imports each output. |
| Maya | `verify_maya.py` | OBJ import: vertex, face and triangle counts plus the world bounding box. |
| Unity | `OptimaVerify.cs` | `AssetDatabase` import of an OBJ mesh and two PNG textures: counts, UVs, bounds, texture sizes. |
| Unreal Engine | `verify_unreal.py`, `unreal/OptimaVerify.uproject` | `AssetTools` import of four meshes (OBJ and glTF) and two PNG textures. |

## Procedure

```bash
WORK=/tmp/optima_dcc_work
BLENDER=/path/to/blender
OPTIMA=/path/to/optima/build/optima            # any optima build (native or Lean-linked)

# 1. Generate the test assets (a 15,744-triangle mesh) and all optima outputs.
$BLENDER --background --python examples/blender_roundtrip.py -- $OPTIMA $WORK

# 2. OBJ reduction used by the Maya and Unity checks (15,744 -> 3,935 triangles).
$OPTIMA simplify $WORK/suzanne_high.obj -o $WORK/suzanne_25.obj --ratio 0.25

# 3. Maya (Maya's bundled Python interpreter).
/path/to/mayapy examples/dcc/verify_maya.py $WORK

# 4. Unity (any project; `-quit` makes the editor exit after creating an empty one):
/path/to/Unity -batchmode -nographics -createProject /tmp/optima_unity_project -quit -logFile unity_create.log
#    then copy OptimaVerify.cs to <project>/Assets/Editor/ and suzanne_25.obj,
#    suzanne_normal.png, suzanne_ao.png, suzanne_height.png to <project>/Assets/Optima/, and run:
/path/to/Unity -batchmode -nographics -projectPath /tmp/optima_unity_project \
    -executeMethod OptimaVerify.Run -logFile unity.log

# 5. Unreal: copy examples/dcc/unreal/ to a writable scratch directory (the editor
#    writes Intermediate/, Saved/ and DerivedDataCache/ next to the .uproject) and match
#    "EngineAssociation" to the installed engine, then:
cp -r examples/dcc/unreal /tmp/optima_ue_project
OPTIMA_DCC_WORK=$WORK /path/to/UnrealEditor-Cmd /tmp/optima_ue_project/OptimaVerify.uproject \
    -run=pythonscript -script=$PWD/examples/dcc/verify_unreal.py \
    -nullrhi -unattended -nop4 -nosplash -nosound -stdout -FullStdOutLogOutput -NoCompile
```

## Source Geometry of the Verified Assets

| Asset | Triangles | Notes |
|---|---:|---|
| `suzanne_high.obj` / `suzanne_high.glb` | 15,744 | Input mesh, exported by the Blender script. |
| `suzanne_25.obj` | 3,935 | `simplify --ratio 0.25` of the OBJ export. |
| `suzanne_lod0/1/2.glb` | 7,871 / 3,935 / 1,574 | `lod --ratios 0.5,0.25,0.1` of the glTF export. |
| `suzanne_remesh.glb` | 1,234 | Solid voxel remesh, `--on-screen-size 64 --hole-filling medium`. |
| `suzanne_lod1_atlas.glb` | 3,935 | Regenerated UV atlas (104 charts, 38.2% fill, maximum stretch 0.28, 512 x 512). |
| `suzanne_normal.png` | 512 x 512 RGBA | Tangent-space normal map. |
| `suzanne_ao.png`, `suzanne_height.png` | 512 x 512, grey with 8 and 16 bits | 32-ray ambient occlusion, displacement. |

Two importer behaviours are worth knowing when reading the tool-side numbers:

- **Unreal Engine enables Nanite on imported static meshes.** `StaticMesh.get_num_triangles(0)`
  then reports the triangle count of the automatically generated fallback mesh rather than
  of the source geometry, so it is lower than the table above.
- **Unreal Engine scales glTF imports by 100** (metres to centimetres), while OBJ imports
  keep the original units.
