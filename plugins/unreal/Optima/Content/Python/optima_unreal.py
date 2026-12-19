# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""optima in the Unreal Editor: LODs and reduced copies of static meshes, made by the optima executable.

Content Browser: right-click a Static Mesh > optima. From Python:

    import optima_unreal
    optima_unreal.generate_lods(unreal.load_asset("/Game/Props/Statue"))
    optima_unreal.reduce_to_new_asset(unreal.load_asset("/Game/Props/Statue"), ratio=0.25)

Settings: <Project>/Config/Optima.ini (Content Browser > optima > Settings). Guide: docs/unreal.md.

The mesh goes out as glTF (the full source mesh, also under Nanite) and comes back as glTF. Each material slot
travels as a glTF material named optima_slot_<index>, so every reduced triangle lands in the slot it came from.
"""
import configparser
import json
import os
import shutil
import subprocess
import tempfile
import uuid
import warnings

import unreal

MENU = "ContentBrowser.AssetContextMenu.StaticMesh"
SLOT = "optima_slot_"
SETTINGS_TEXT = """\
; optima for Unreal Engine: the defaults. Guide: docs/unreal.md in the optima repository.
[optima]
; Path of the optima executable. Empty: the OPTIMA environment variable, then PATH, then the usual
; install folders. The OPTIMA environment variable wins over this line.
executable =
; Generate LODs: share of the triangles of LOD 0 kept in LOD 1, LOD 2, ...
lod_ratios = 0.5, 0.25, 0.1
; Screen size at which each of those LODs takes over, one per ratio. LOD 0 is used from 1.0 down.
lod_screen_sizes = 0.7, 0.5, 0.3
; Reduce into new asset: share of the triangles kept.
reduce_ratio = 0.25
"""
USUAL_PLACES = ["/usr/local/bin/optima", "/opt/homebrew/bin/optima", "~/.local/bin/optima",
                "C:/optima/bin/optima.exe", "C:/Program Files/optima/bin/optima.exe"]


class OptimaError(RuntimeError):
    """A failure with a message for the user."""


def _editor():
    # Under -run=pythonscript there are no editor subsystems (and a warning says so); the class works without one.
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        return unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem) or unreal.StaticMeshEditorSubsystem()


def settings_path():
    return os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_config_dir()), "Optima.ini")


def load_settings():
    """The settings of Optima.ini over the defaults: executable, lod_ratios, lod_screen_sizes, reduce_ratio."""
    parser = configparser.ConfigParser(inline_comment_prefixes=(";", "#"))
    try:
        parser.read_string(SETTINGS_TEXT)
        parser.read(settings_path())
        section = parser["optima"]
        numbers = lambda key: [float(x) for x in section[key].replace(",", " ").split()]
        result = {"executable": section["executable"].strip(), "lod_ratios": numbers("lod_ratios"),
                  "lod_screen_sizes": numbers("lod_screen_sizes"), "reduce_ratio": float(section["reduce_ratio"])}
    except (configparser.Error, ValueError) as e:
        raise OptimaError(f"{settings_path()}: {e}")
    ratios, sizes = result["lod_ratios"], result["lod_screen_sizes"]
    if not ratios or len(sizes) != len(ratios):
        raise OptimaError(f"{settings_path()}: give one lod_screen_sizes value for each of the lod_ratios")
    if not all(0 < r < 1 for r in ratios + [result["reduce_ratio"]]):
        raise OptimaError(f"{settings_path()}: ratios must lie between 0 and 1")
    return result


def find_optima(configured=""):
    """Path of the optima executable: $OPTIMA, else the setting, else PATH, else the usual install folders."""
    for source, path in (("the OPTIMA environment variable", os.environ.get("OPTIMA", "")), (settings_path(), configured)):
        if path:
            path = os.path.expanduser(path)
            if os.path.isfile(path) and os.access(path, os.X_OK):
                return path
            raise OptimaError(f"optima not found at {path}, the path given by {source}. Fix or remove that path.")
    found = shutil.which("optima") or next(
        (p for p in map(os.path.expanduser, USUAL_PLACES) if os.path.isfile(p) and os.access(p, os.X_OK)), None)
    if not found:
        raise OptimaError("optima not found on PATH or in " + ", ".join(USUAL_PLACES) + ". Install it, or set "
                          f"'executable' in {settings_path()} or the OPTIMA environment variable to its path.")
    return found


def _run(args, task):
    """Runs optima; the Cancel button of the progress dialog stops it."""
    unreal.log("optima: " + " ".join(f'"{a}"' if " " in a else a for a in args))
    process = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                               creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    while True:
        try:
            out, err = process.communicate(timeout=0.1)
            break
        except subprocess.TimeoutExpired:
            task.tick_progress()  # keeps the dialog and its Cancel button alive
            if task.should_cancel():
                process.kill()
                process.communicate()
                raise OptimaError("cancelled")
    for line in out.splitlines():
        unreal.log("optima: " + line)
    if process.returncode != 0:
        raise OptimaError(f"optima {args[1]} failed: {(err or out).strip() or f'exit code {process.returncode}'}")


def _export(mesh, folder):
    """Writes the source mesh of LOD 0 as glTF, its materials named after the slots their sections use."""
    path = os.path.join(folder, "source.gltf")
    task = unreal.AssetExportTask()
    task.object, task.filename = mesh, path
    task.automated, task.prompt, task.replace_identical = True, False, True
    options = unreal.GLTFExportOptions()
    options.export_source_model = True  # the full mesh; the render data is only the fallback under Nanite
    options.bake_material_inputs = unreal.GLTFMaterialBakeMode.DISABLED  # only the slots matter
    options.export_vertex_colors = True
    task.options = options
    if not unreal.Exporter.run_asset_export_task(task) or not os.path.isfile(path):
        raise OptimaError(f"could not export {mesh.get_name()} as glTF: {'; '.join(task.errors) or 'no file'}")
    with open(path) as f:
        gltf = json.load(f)
    # One primitive per polygon group, in the order of the sections; a section's slot is what LOD 0 renders.
    primitives = [p for m in gltf.get("meshes", []) for p in m["primitives"]]
    if len(primitives) != mesh.get_num_sections(0):
        raise OptimaError(f"{mesh.get_name()}: {len(primitives)} parts exported for {mesh.get_num_sections(0)} "
                          "sections, so they cannot be matched to the material slots")
    editor, names = _editor(), []
    for section, primitive in enumerate(primitives):
        name = f"{SLOT}{editor.get_lod_material_slot(mesh, 0, section)}"
        if name not in names:
            names.append(name)
        primitive["material"] = names.index(name)
    gltf["materials"] = [{"name": n} for n in names]
    for key in ("textures", "images", "samplers"):
        gltf.pop(key, None)
    with open(path, "w") as f:
        json.dump(gltf, f)
    return path


def _import(path, folder):
    """Imports a mesh written by optima into a scratch folder, without materials, textures or Nanite."""
    task = unreal.AssetImportTask()
    task.filename, task.destination_path = path, folder
    task.automated, task.replace_existing, task.save = True, True, False
    pipeline = unreal.InterchangeGenericAssetsPipeline()
    pipeline.material_pipeline.import_materials = False
    pipeline.mesh_pipeline.build_nanite = False
    stack = unreal.InterchangePipelineStackOverride()  # a bare pipeline in options is ignored
    stack.add_pipeline(pipeline)
    task.options = stack
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    meshes = [a for a in map(unreal.load_asset, task.imported_object_paths) if isinstance(a, unreal.StaticMesh)]
    if len(meshes) != 1:
        raise OptimaError(f"importing {os.path.basename(path)} gave {len(meshes)} static meshes, expected 1")
    return meshes[0]


def _source_slots(mesh):
    """For each section of an imported optima mesh, the slot of the original, from slot names optima_slot_<index>."""
    editor, result = _editor(), []
    for section in range(mesh.get_num_sections(0)):
        name = str(mesh.static_materials[editor.get_lod_material_slot(mesh, 0, section)].material_slot_name)
        if not name.startswith(SLOT):
            raise OptimaError(f"unexpected material slot {name} in the mesh from optima")
        result.append(int(name[len(SLOT):]))
    return result


class _Work:
    """A scratch folder on disk and one in the project, both removed at the end."""

    def __enter__(self):
        self.disk = tempfile.mkdtemp(prefix="optima_")
        self.assets = f"/Game/__optima_scratch_{uuid.uuid4().hex[:8]}"
        return self

    def __exit__(self, *exc):
        if unreal.EditorAssetLibrary.does_directory_exist(self.assets):
            unreal.EditorAssetLibrary.delete_directory(self.assets)
        shutil.rmtree(self.disk, ignore_errors=True)


def generate_lods(mesh, ratios=None, screen_sizes=None, optima=None):
    """Replaces LOD 1 and up of `mesh` with optima reductions of LOD 0, which stays as it is.

    Nanite ignores LODs, so it is switched off for this mesh; the log says so. Returns the messages for the user.
    """
    config = load_settings()
    ratios = list(ratios or config["lod_ratios"])
    screen_sizes = list(screen_sizes or config["lod_screen_sizes"])
    optima = optima or find_optima(config["executable"])
    if len(screen_sizes) != len(ratios):
        raise OptimaError("give one screen size for each ratio")
    editor, notes = _editor(), []
    with unreal.ScopedSlowTask(len(ratios) + 3, f"optima: LODs for {mesh.get_name()}") as task, _Work() as work:
        task.make_dialog(True)
        task.enter_progress_frame(1, "Exporting the mesh")
        source = _export(mesh, work.disk)
        task.enter_progress_frame(1, f"Reducing to {', '.join(map(str, ratios))}")
        prefix = os.path.join(work.disk, "level")
        _run([optima, "lod", source, "--ratios", ",".join(map(str, ratios)), "--prefix", prefix, "--ext", ".glb"], task)
        levels = []
        for i in range(len(ratios)):
            task.enter_progress_frame(1, f"Importing LOD {i + 1}")
            if task.should_cancel():
                raise OptimaError("cancelled")
            levels.append(_import(f"{prefix}_lod{i}.glb", work.assets))
        task.enter_progress_frame(1, "Setting the LODs")
        # Nothing has changed until here, so an error or Cancel leaves the mesh as it was. Undo does not cover what
        # follows (tried: the engine restores nothing), so the asset is left unsaved; the saved file is the old mesh.
        nanite = editor.get_nanite_settings(mesh)
        if nanite.enabled:
            nanite.enabled = False
            editor.set_nanite_settings(mesh, nanite, apply_changes=False)
            notes.append(f"Nanite was on for {mesh.get_name()}. Nanite ignores LODs, so optima switched it off "
                         "for this mesh. Switch it on again in the Static Mesh editor to use Nanite instead.")
        if editor.get_lod_count(mesh) > 1:
            notes.append(f"The {editor.get_lod_count(mesh) - 1} LODs {mesh.get_name()} had before were replaced.")
            editor.remove_lods(mesh)
        materials, build = list(mesh.static_materials), editor.get_lod_build_settings(mesh, 0)
        for lod, level in enumerate(levels, 1):
            if editor.set_lod_from_static_mesh(mesh, lod, level, 0, True) != lod:
                raise OptimaError(f"could not set LOD {lod} of {mesh.get_name()}")
            editor.set_lod_build_settings(mesh, lod, build)  # built like LOD 0: normals, scale, lightmap UVs
            for section, slot in enumerate(_source_slots(level)):
                editor.set_lod_material_slot(mesh, slot, lod, section)
        mesh.set_editor_property("static_materials", materials)  # drop the slots the levels brought
        editor.set_lod_screen_sizes(mesh, [1.0] + screen_sizes)
    counts = ", ".join(str(mesh.get_num_triangles(i)) for i in range(editor.get_lod_count(mesh)))
    notes.insert(0, f"{mesh.get_name()}: {editor.get_lod_count(mesh)} LODs, triangles {counts}. Save the asset to keep them.")
    for note in notes:
        unreal.log("optima: " + note)
    return notes


def reduce_to_new_asset(mesh, ratio=None, optima=None):
    """Writes an optima reduction of LOD 0 of `mesh` as a new asset next to it, with the same materials."""
    config = load_settings()
    ratio = ratio or config["reduce_ratio"]
    optima = optima or find_optima(config["executable"])
    folder = mesh.get_path_name().rsplit("/", 1)[0]
    with unreal.ScopedSlowTask(3, f"optima: reducing {mesh.get_name()}") as task, _Work() as work:
        task.make_dialog(True)
        task.enter_progress_frame(1, "Exporting the mesh")
        source = _export(mesh, work.disk)
        task.enter_progress_frame(1, f"Reducing to {ratio}")
        reduced = os.path.join(work.disk, "reduced.glb")
        _run([optima, "simplify", source, "-o", reduced, "--ratio", str(ratio)], task)
        task.enter_progress_frame(1, "Importing")
        result = _import(reduced, work.assets)
        editor, slots = _editor(), _source_slots(result)
        result.set_editor_property("static_materials", list(mesh.static_materials))  # the same slots, in order
        for section, slot in enumerate(slots):
            editor.set_lod_material_slot(result, slot, 0, section)
        editor.set_lod_build_settings(result, 0, editor.get_lod_build_settings(mesh, 0))  # built like the original
        nanite = editor.get_nanite_settings(result)
        nanite.enabled = editor.get_nanite_settings(mesh).enabled
        editor.set_nanite_settings(result, nanite, apply_changes=True)
        tools = unreal.AssetToolsHelpers.get_asset_tools()
        path, _ = tools.create_unique_asset_name(f"{folder}/{mesh.get_name()}_optima", "")
        if not unreal.EditorAssetLibrary.rename_asset(result.get_path_name(), path):
            raise OptimaError(f"could not create {path}")
    result = unreal.load_asset(path)
    unreal.log(f"optima: created {path}")
    return result


def _selected_meshes():
    return [a for a in unreal.EditorUtilityLibrary.get_selected_assets() if isinstance(a, unreal.StaticMesh)]


def _report(error):
    if str(error) == "cancelled":
        unreal.log_warning("optima: cancelled")
        return
    unreal.log_error(f"optima: {error}")
    unreal.EditorDialog.show_message("optima", str(error), unreal.AppMsgType.OK)


def menu_generate_lods():
    try:
        notes = [generate_lods(mesh) for mesh in _selected_meshes()]
        if any(len(n) > 1 for n in notes):  # Nanite switched off, or LODs replaced: say it, not only in the log
            unreal.EditorDialog.show_message("optima", "\n\n".join(sum(notes, [])), unreal.AppMsgType.OK)
    except Exception as e:  # every failure reaches the user, not only the log
        _report(e)


def menu_reduce():
    try:
        created = [reduce_to_new_asset(mesh).get_path_name() for mesh in _selected_meshes()]
        unreal.EditorAssetLibrary.sync_browser_to_objects(created)
    except Exception as e:
        _report(e)


def menu_settings():
    path = settings_path()
    if not os.path.isfile(path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(SETTINGS_TEXT)
    unreal.log(f"optima: settings in {path}")
    unreal.SystemLibrary.launch_url("file://" + path.replace("\\", "/"))


def register_menus():
    """Adds Content Browser > right-click a Static Mesh > optima."""
    menus = unreal.ToolMenus.get()
    menu = menus.extend_menu(MENU)
    sub = menu.add_sub_menu("optima", "GetAssetActions", "optima", "optima", "Reduce with the optima executable")
    for name, label, tip, command in (
            ("GenerateLODs", "Generate LODs", "Replace LOD 1 and up with optima reductions of LOD 0", "menu_generate_lods()"),
            ("Reduce", "Reduce into new asset", "Write a reduced copy next to this mesh", "menu_reduce()"),
            ("Settings", "Settings", "Open Config/Optima.ini: executable, ratios, screen sizes", "menu_settings()")):
        entry = unreal.ToolMenuEntry(name=name, type=unreal.MultiBlockType.MENU_ENTRY)
        entry.set_label(label)
        entry.set_tool_tip(tip)
        entry.set_string_command(unreal.ToolMenuStringCommandType.PYTHON, "", f"import optima_unreal; optima_unreal.{command}")
        sub.add_menu_entry("optima", entry)
    menus.refresh_all_widgets()
