# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""optima in the Unreal Editor: LODs and reduced copies of static meshes, made by the optima executable.

Content Browser: right-click a Static Mesh > optima. From Python:

    import optima_unreal
    notes = optima_unreal.generate_lods(unreal.load_asset("/Game/Props/Statue"))
    asset, notes = optima_unreal.reduce_to_new_asset(unreal.load_asset("/Game/Props/Statue"), ratio=0.25)

Settings: <Project>/Config/Optima.ini (Content Browser > optima > Settings). Guide: docs/unreal.md.

The mesh goes out as glTF (the full source mesh, also under Nanite) and comes back as glTF. Each material slot
travels as a glTF material named optima_slot_<index>, so every reduced triangle lands in the slot it came from.
Ratios count from what LOD 0 renders, so a Percent Triangles of LOD 0 applies too.
"""
import configparser
import contextlib
import json
import os
import pathlib
import shutil
import subprocess
import tempfile

import unreal

MENU = "ContentBrowser.AssetContextMenu.StaticMesh"
SLOT = "optima_slot_"
LIGHTMAP = "light_map_coordinate_index"
SETTINGS_TEXT = """\
; optima for Unreal Engine: the defaults. Guide: docs/unreal.md in the optima repository.
; This file belongs to the project. For a path on your machine only, set the OPTIMA environment variable.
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
                "C:/optima/bin/optima", "C:/Program Files/optima/bin/optima"]
ENTRIES = (  # name, label, tool tip, the Python the entry runs
    ("GenerateLODs", "Generate LODs", "Replace LOD 1 and up with optima reductions of LOD 0",
     "import optima_unreal; optima_unreal.menu_generate_lods()"),
    ("Reduce", "Reduce into new asset", "Make a reduced copy next to this mesh",
     "import optima_unreal; optima_unreal.menu_reduce()"),
    ("Settings", "Settings", "Open Config/Optima.ini: executable, ratios, screen sizes",
     "import optima_unreal; optima_unreal.menu_settings()"),
)


class OptimaError(RuntimeError):
    """A failure with a message for the user."""


def _editor():
    return unreal.StaticMeshEditorSubsystem()  # keeps no state; also works in a commandlet, which has no subsystems


def settings_path():
    return os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_config_dir()), "Optima.ini")


def load_settings():
    """The settings of Optima.ini over the defaults: executable, lod_ratios, lod_screen_sizes, reduce_ratio."""
    parser = configparser.ConfigParser(inline_comment_prefixes=(";", "#"), interpolation=None)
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


def _runnable(path):
    """`path`, or on Windows `path`.exe, if it is a file that can run."""
    path = os.path.expanduser(path)
    for p in (path, path + ".exe") if os.name == "nt" else (path,):
        if os.path.isfile(p) and os.access(p, os.X_OK):
            return p
    return None


def find_optima(configured=""):
    """Path of the optima executable: $OPTIMA, else the setting, else PATH, else the usual install folders."""
    for source, path in (("the OPTIMA environment variable", os.environ.get("OPTIMA", "")), (settings_path(), configured)):
        if path:
            found = _runnable(path)
            if not found:
                raise OptimaError(f"optima not found at {path}, the path given by {source}. Fix or remove that path.")
            return found
    found = shutil.which("optima") or next(filter(None, map(_runnable, USUAL_PLACES)), None)
    if not found:
        raise OptimaError("optima not found on PATH or in " + ", ".join(USUAL_PLACES) + ". Install it, or set "
                          f"'executable' in {settings_path()} or the OPTIMA environment variable to its path.")
    return found


def _run(args, task):
    """Runs optima; the Cancel button of the progress dialog stops it."""
    unreal.log("optima: " + subprocess.list2cmdline(args))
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


@contextlib.contextmanager
def _scratch():
    """A scratch folder on disk and one in the project, both removed at the end."""
    with tempfile.TemporaryDirectory(prefix="optima_") as disk:
        assets = "/Game/__" + os.path.basename(disk)
        try:
            yield disk, assets
        finally:
            if unreal.EditorAssetLibrary.does_directory_exist(assets):
                unreal.EditorAssetLibrary.delete_directory(assets)


def _check(mesh, editor):
    """Refuses what optima cannot do without a silent loss. Returns notes on what the result leaves out."""
    if not mesh.get_path_name().startswith("/Game/"):
        raise OptimaError(f"{mesh.get_path_name()} is not in the Content folder of the project, and optima changes "
                          "only project assets. Copy it into the project first.")
    build, lightmap = editor.get_lod_build_settings(mesh, 0), mesh.get_editor_property(LIGHTMAP)
    if lightmap >= 2 and not (build.generate_lightmap_u_vs and build.dst_lightmap_index == lightmap):
        raise OptimaError(f"{mesh.get_name()} has its lightmap UVs in UV channel {lightmap}, and optima keeps only "
                          "channels 0 and 1. Turn on Generate Lightmap UVs for LOD 0, or use channel 1.")
    if build.generate_lightmap_u_vs and build.src_lightmap_index >= 2:
        raise OptimaError(f"{mesh.get_name()} makes its lightmap UVs from UV channel {build.src_lightmap_index}, and "
                          "optima keeps only channels 0 and 1. Make them from channel 0 or 1.")
    if editor.get_num_uv_channels(mesh, 0) > 2:
        return [f"{mesh.get_name()}: UV channels 2 and up are left out; optima keeps channels 0 and 1."]
    return []


def _levels(mesh, ratios, optima, task, disk, assets):
    """optima reductions of LOD 0, imported into the scratch folder, each with the source slot of its sections.

    The ratios count from what LOD 0 renders. Nothing outside the scratch folders changes here.
    """
    ratios = [r * _editor().get_lod_reduction_settings(mesh, 0).percent_triangles for r in ratios]
    task.enter_progress_frame(1, "Exporting the mesh")
    source = _export(mesh, disk)
    task.enter_progress_frame(1, f"Reducing to {', '.join(f'{r:g}' for r in ratios)}")
    prefix = os.path.join(disk, "level")
    _run([optima, "lod", source, "--ratios", ",".join(map(str, ratios)), "--prefix", prefix, "--ext", ".glb"], task)
    levels = []
    for i in range(len(ratios)):
        task.enter_progress_frame(1, f"Importing level {i + 1}")
        if task.should_cancel():
            raise OptimaError("cancelled")
        level = _import(f"{prefix}_lod{i}.glb", assets)
        levels.append((level, _source_slots(level)))
    return levels


def _put(editor, mesh, lod, level, slots, build):
    """Makes `level` the LOD `lod` of `mesh`, built like LOD 0 was (normals, scale, lightmap UVs), slot by slot."""
    if editor.set_lod_from_static_mesh(mesh, lod, level, 0, True) != lod:
        raise OptimaError(f"could not set LOD {lod} of {mesh.get_name()}")
    editor.set_lod_build_settings(mesh, lod, build)
    for section, slot in enumerate(slots):
        editor.set_lod_material_slot(mesh, slot, lod, section)


def generate_lods(mesh, ratios=None, screen_sizes=None, optima=None):
    """Replaces LOD 1 and up of `mesh` with optima reductions of LOD 0, which stays as it is. Returns the messages.

    Nanite ignores LODs, so it is switched off for this mesh, and the messages say so. The asset is left unsaved.
    """
    config = load_settings()
    ratios = list(ratios or config["lod_ratios"])
    screen_sizes = list(screen_sizes or config["lod_screen_sizes"])
    optima = optima or find_optima(config["executable"])
    if len(screen_sizes) != len(ratios):
        raise OptimaError("give one screen size for each ratio")
    editor = _editor()
    notes = _check(mesh, editor)
    with unreal.ScopedSlowTask(len(ratios) + 3, f"optima: LODs for {mesh.get_name()}") as task, _scratch() as work:
        task.make_dialog(True)
        levels = _levels(mesh, ratios, optima, task, *work)
        task.enter_progress_frame(1, "Setting the LODs")
        # The mesh changes only from here, so an error or Cancel before leaves it as it was. Undo does not cover what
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
        materials, build, lightmap = list(mesh.static_materials), editor.get_lod_build_settings(mesh, 0), \
            mesh.get_editor_property(LIGHTMAP)
        for lod, (level, slots) in enumerate(levels, 1):
            _put(editor, mesh, lod, level, slots, build)
        mesh.set_editor_property("static_materials", materials)  # drop the slots the levels brought
        mesh.set_editor_property(LIGHTMAP, lightmap)  # the engine lowers it to the fewest UV channels of any LOD
        editor.set_lod_screen_sizes(mesh, [1.0] + screen_sizes)
    counts = ", ".join(str(mesh.get_num_triangles(i)) for i in range(editor.get_lod_count(mesh)))
    notes.insert(0, f"{mesh.get_name()}: {editor.get_lod_count(mesh)} LODs, triangles {counts}. "
                    "Save the asset to keep them.")
    for note in notes:
        unreal.log("optima: " + note)
    return notes


def reduce_to_new_asset(mesh, ratio=None, optima=None):
    """Makes `<name>_optima` next to `mesh`: a copy with an optima reduction of LOD 0 as its only LOD.

    The copy keeps the materials, collision, sockets, lightmap and Nanite settings; the original does not change.
    A Nanite hi-res source is left out, so Nanite builds from the reduced LOD 0. Returns the new asset, unsaved, and
    the messages.
    """
    config = load_settings()
    ratio = ratio or config["reduce_ratio"]
    optima = optima or find_optima(config["executable"])
    editor = _editor()
    notes = _check(mesh, editor)
    with unreal.ScopedSlowTask(4, f"optima: reducing {mesh.get_name()}") as task, _scratch() as work:
        task.make_dialog(True)
        [(level, slots)] = _levels(mesh, [ratio], optima, task, *work)
        task.enter_progress_frame(1, "Making the new asset")
        folder = mesh.get_path_name().rsplit("/", 1)[0]
        path, _ = unreal.AssetToolsHelpers.get_asset_tools().create_unique_asset_name(
            f"{folder}/{mesh.get_name()}_optima", "")
        result = unreal.EditorAssetLibrary.duplicate_asset(mesh.get_path_name(), path)
        if not result:
            raise OptimaError(f"could not create {path}")
        try:
            editor.remove_lods(result)
            editor.set_lod_reduction_settings(result, 0, unreal.MeshReductionSettings())  # optima did the reduction
            _put(editor, result, 0, level, slots, editor.get_lod_build_settings(mesh, 0))
            result.set_editor_property("static_materials", list(mesh.static_materials))
            result.set_editor_property(LIGHTMAP, mesh.get_editor_property(LIGHTMAP))
            result.set_editor_property("asset_import_data", None)  # it named the original's file; reimport would undo
            if editor.get_nanite_source_filename(result):  # else Nanite would still build from the full hi-res mesh
                editor.update_nanite_source_filename(result, "")  # an empty name removes it
                notes.append(f"{mesh.get_name()} has a Nanite hi-res source. The copy leaves it out, so Nanite builds "
                             "from the reduced LOD 0.")
        except Exception:
            unreal.EditorAssetLibrary.delete_asset(path)
            raise
    nanite = editor.get_nanite_settings(result).enabled
    tris = result.get_num_nanite_triangles() if nanite else result.get_num_triangles(0)
    notes.insert(0, f"Made {path}: {tris} triangles{' under Nanite' if nanite else ''}. Save it to keep it.")
    for note in notes:
        unreal.log("optima: " + note)
    return result, notes


def _selected_meshes():
    return [a for a in unreal.EditorUtilityLibrary.get_selected_assets() if isinstance(a, unreal.StaticMesh)]


def _show(text, assets=()):
    """What a menu entry ends with: the Content Browser on the new assets, and a dialog."""
    if assets:
        unreal.EditorAssetLibrary.sync_browser_to_objects(list(assets))
    unreal.EditorDialog.show_message("optima", text, unreal.AppMsgType.OK)


def _menu(action, made=()):
    """Runs `action` on each selected mesh: a failure moves on to the next, Cancel stops. One dialog at the end says
    what was done, what failed and what was not changed."""
    notes, meshes = [], []
    try:
        find_optima(load_settings()["executable"])  # once, not once for each mesh
        for mesh in _selected_meshes():
            try:
                _check(mesh, _editor())
                meshes.append(mesh)
            except OptimaError as e:
                unreal.log_warning(f"optima: {e}")
                notes.append(f"Not changed: {e}")
    except OptimaError as e:
        unreal.log_error(f"optima: {e}")
        notes, meshes = [f"Error: {e}"], []
    for i, mesh in enumerate(meshes):
        try:
            notes += action(mesh)
        except Exception as e:  # every failure reaches the user, not only the log
            if str(e) == "cancelled":
                unreal.log_warning("optima: cancelled")
                notes.append("Cancelled. Not changed: " + ", ".join(m.get_name() for m in meshes[i:]))
                break
            unreal.log_error(f"optima: {mesh.get_name()}: {e}")
            notes.append(f"Failed: {mesh.get_name()}: {e}")
    if notes:
        _show("\n\n".join(notes), made)


def menu_generate_lods():
    _menu(generate_lods)


def menu_reduce():
    made = []

    def reduce(mesh):
        asset, notes = reduce_to_new_asset(mesh)
        made.append(asset.get_path_name())
        return notes

    _menu(reduce, made)


def _open(uri):
    unreal.SystemLibrary.launch_url(uri)


def menu_settings():
    path = settings_path()
    if not os.path.isfile(path):
        with open(path, "w") as f:
            f.write(SETTINGS_TEXT)
    unreal.log(f"optima: settings in {path}")
    _open(pathlib.Path(path).as_uri())


def register_menus():
    """Adds Content Browser > right-click a Static Mesh > optima."""
    menus = unreal.ToolMenus.get()
    sub = menus.extend_menu(MENU).add_sub_menu("optima", "GetAssetActions", "optima", "optima",
                                               "Reduce with the optima executable")
    for name, label, tip, command in ENTRIES:
        entry = unreal.ToolMenuEntry(name=name, type=unreal.MultiBlockType.MENU_ENTRY)
        entry.set_label(label)
        entry.set_tool_tip(tip)
        entry.set_string_command(unreal.ToolMenuStringCommandType.PYTHON, "", command)
        sub.add_menu_entry("optima", entry)
    menus.refresh_all_widgets()
