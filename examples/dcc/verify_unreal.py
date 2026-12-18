"""Headless Unreal Engine import verification for optima outputs.

Copy examples/dcc/unreal/ to a writable scratch directory first (the editor creates
Intermediate/, Saved/ and DerivedDataCache/ next to the .uproject), then run:

    OPTIMA_DCC_WORK=<work_dir> UnrealEditor-Cmd <scratch>/OptimaVerify.uproject \\
        -run=pythonscript -script=<absolute path to this file> -nullrhi -unattended \\
        -nop4 -nosplash -nosound -stdout -FullStdOutLogOutput -NoCompile

Every successful asset produces an `OPTIMA_UE OK` line (also written to
<scratch>/Saved/Logs/OptimaVerify.log); failures produce `OPTIMA_UE FAIL` lines and a
final `OPTIMA_UE FAILED` marker. Static meshes imported with Nanite enabled report the
triangle count of the automatically generated fallback mesh through
`get_num_triangles(0)`, not the count of the source geometry; the source counts are
listed in examples/dcc/README.md. glTF assets are scaled by 100 on import (metres to
centimetres).
"""
import os

import unreal

WORK = os.environ.get("OPTIMA_DCC_WORK", os.getcwd())
MESHES = ["suzanne_25.obj", "suzanne_lod1.glb", "suzanne_remesh.glb", "suzanne_lod1_atlas.glb"]
TEXTURES = ["suzanne_normal.png", "suzanne_ao.png", "suzanne_height.png", "suzanne_height.exr"]


def import_first(tools, path):
    task = unreal.AssetImportTask()
    task.filename = path
    task.destination_path = "/Game/Optima"
    task.destination_name = os.path.basename(path).replace(".", "_")  # a.png and a.exr are two assets
    task.automated = True
    task.replace_existing = True
    task.save = False
    tools.import_asset_tasks([task])
    imported = list(task.imported_object_paths)
    if not imported:
        raise RuntimeError("no objects imported")
    assets = [unreal.load_asset(p) for p in imported]
    meshes = [a for a in assets if isinstance(a, unreal.StaticMesh)]  # a glTF file brings its materials and textures too
    return meshes[0] if meshes else assets[0]


def main():
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    failures = 0
    for name in MESHES:
        try:
            obj = import_first(tools, os.path.join(WORK, name))
            if not isinstance(obj, unreal.StaticMesh):
                raise RuntimeError(f"expected a StaticMesh, got {type(obj).__name__}")
            bb = obj.get_bounding_box()
            nanite = bool(obj.get_editor_property("nanite_settings").enabled)
            unreal.log(f"OPTIMA_UE OK mesh {name}: fallbackTris={obj.get_num_triangles(0)} "
                       f"fallbackVerts={obj.get_num_vertices(0)} nanite={nanite} "
                       f"min=({bb.min.x:.2f},{bb.min.y:.2f},{bb.min.z:.2f}) "
                       f"max=({bb.max.x:.2f},{bb.max.y:.2f},{bb.max.z:.2f})")
        except Exception as e:  # report every asset, do not stop at the first failure
            failures += 1
            unreal.log_error(f"OPTIMA_UE FAIL mesh {name}: {type(e).__name__}: {e}")
    for name in TEXTURES:
        try:
            obj = import_first(tools, os.path.join(WORK, name))
            if not isinstance(obj, unreal.Texture2D):
                raise RuntimeError(f"expected a Texture2D, got {type(obj).__name__}")
            if name.endswith(".exr"):  # distances in the units of the model, inward and outward
                low, high = obj.compute_texture_source_channel_min_max()
                if not low.r < 0 < high.r:
                    raise RuntimeError(f"expected distances of both signs, got {low.r} to {high.r}")
            unreal.log(f"OPTIMA_UE OK texture {name}: "
                       f"{obj.blueprint_get_size_x()}x{obj.blueprint_get_size_y()} "
                       f"{obj.get_editor_property('compression_settings')}")
        except Exception as e:
            failures += 1
            unreal.log_error(f"OPTIMA_UE FAIL texture {name}: {type(e).__name__}: {e}")
    if failures:
        unreal.log_error(f"OPTIMA_UE FAILED {failures} asset(s)")
    else:
        unreal.log(f"OPTIMA_UE PASSED {len(MESHES) + len(TEXTURES)} assets")


main()
