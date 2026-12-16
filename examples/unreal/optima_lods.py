"""optima for Unreal Engine: import a mesh as a static mesh with generated LODs.

In the editor (Tools > Execute Python Script, or the Python console):

    import sys; sys.path.append(r"<this directory>")
    import optima_lods
    optima_lods.import_with_lods(r"C:/art/statue.obj", "/Game/Optima", optima=r"C:/optima/bin/optima.exe")

Needs the "Python Editor Script Plugin". MIT license. Guide: docs/unreal.md
"""
import os
import subprocess
import tempfile
import uuid

import unreal


def import_mesh(path, destination, save):
    task = unreal.AssetImportTask()
    task.filename = path
    task.destination_path = destination
    task.automated = True
    task.replace_existing = True
    task.save = save  # with its materials and textures
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    assets = [unreal.load_asset(p) for p in task.imported_object_paths]
    meshes = [a for a in assets if isinstance(a, unreal.StaticMesh)]
    if len(meshes) != 1:  # optima merges all parts into one mesh, so the levels would not match
        raise RuntimeError(f"{path} gave {len(meshes)} static meshes, expected 1: join the parts before exporting")
    return meshes[0]


def slot_names(mesh):
    return [str(m.material_slot_name) for m in mesh.static_materials]


def import_with_lods(source, destination="/Game/Optima", ratios=(0.5, 0.25, 0.1), optima="optima"):
    """Imports `source` as LOD 0 and one optima reduction per ratio as the next LODs."""
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    mesh = import_mesh(source, destination, save=True)
    nanite = mesh.get_editor_property("nanite_settings")
    nanite.enabled = False  # Nanite replaces LODs; these are for targets without it
    editor.set_nanite_settings(mesh, nanite, apply_changes=True)

    materials = list(mesh.static_materials)
    names = slot_names(mesh)
    stem, extension = os.path.splitext(os.path.basename(source))
    levels = f"{destination}/optima_{uuid.uuid4().hex}"
    try:
        with tempfile.TemporaryDirectory(prefix="optima_") as work:
            prefix = os.path.join(work, stem)
            result = subprocess.run([optima, "lod", source, "--ratios", ",".join(map(str, ratios)),
                                     "--prefix", prefix, "--ext", extension], capture_output=True, text=True)
            if result.returncode != 0:
                raise RuntimeError(f"optima: {result.stderr.strip()}")
            for lod in range(1, len(ratios) + 1):
                level = import_mesh(f"{prefix}_lod{lod - 1}{extension}", levels, save=False)
                if editor.set_lod_from_static_mesh(mesh, lod, level, 0, True) < 0:
                    raise RuntimeError(f"could not set LOD {lod}")
                # The level came with its own copies of the materials: use the slots of LOD 0.
                level_names = slot_names(level)
                for section in range(level.get_num_sections(0)):
                    name = level_names[editor.get_lod_material_slot(level, 0, section)]
                    if name not in names:
                        raise RuntimeError(f"LOD {lod} uses the material {name}, LOD 0 has {names}")
                    editor.set_lod_material_slot(mesh, names.index(name), lod, section)
        mesh.set_editor_property("static_materials", materials)
    finally:
        unreal.EditorAssetLibrary.delete_directory(levels)
    unreal.EditorAssetLibrary.save_loaded_asset(mesh)
    return mesh
