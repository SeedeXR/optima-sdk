# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""Headless test of the optima plugin, run by run.sh under UnrealEditor-Cmd -run=pythonscript."""
import os
import sys
import tempfile
import time
import traceback
from unittest import mock

import unreal

sys.path.insert(0, os.environ["OPTIMA_TEST_DIR"])
import optima_test as t  # noqa: E402
import optima_unreal as ou  # noqa: E402  (from the plugin's Content/Python, as the editor loads it)

editor = ou._editor()
COMMANDS = {name: command for name, _, _, command in ou.ENTRIES}


def menu(name, meshes):
    """Runs a menu entry's own Python on `meshes` as the selection; returns the text of its dialog."""
    with mock.patch.object(ou, "_selected_meshes", return_value=meshes), mock.patch.object(ou, "_show") as show:
        exec(COMMANDS[name], {})
    return show.call_args[0][0] if show.called else ""


def raises(name, call, *words):
    """Checks that `call` fails with an OptimaError whose message holds all `words`."""
    try:
        call()
        t.check(name, False, "no error")
    except ou.OptimaError as e:
        t.check(name, all(w in str(e) for w in words), e)


def no_scratch_paths(name, mesh):
    """The saved asset names neither the scratch files nor the scratch assets (Reimport would point at them)."""
    unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
    with open(t.saved_file(mesh), "rb") as f:
        data = f.read()
    found = [w for w in (tempfile.gettempdir().encode(), b"__optima_") if w in data]
    t.check(name, not found, found)


def test_installed():
    # The plugin is the copy in the project's Plugins folder, and its start-up script added the menu.
    base = unreal.PluginBlueprintLibrary.get_plugin_base_dir("Optima")
    project = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_plugins_dir())
    t.check("plugin enabled", "Optima" in unreal.PluginBlueprintLibrary.get_enabled_plugin_names())
    t.check("plugin from the project", os.path.normpath(base).startswith(os.path.normpath(project)), base)
    t.check("python from the plugin", os.path.normpath(ou.__file__).startswith(os.path.normpath(base)), ou.__file__)
    # ToolMenus keeps a menu's entries from Python, so this checks the sub-menu that holds them; the other tests run
    # each entry's own command. A commandlet has no Content Browser, so its Static Mesh menu is not registered here.
    t.check("menu registered", unreal.ToolMenus.get().find_menu(ou.MENU + ".optima") is not None)


def test_generate_lods():
    mesh = t.import_test_mesh("ball_lods")
    before, build = t.slots(mesh), t.build_settings(mesh, 0)
    text = menu("GenerateLODs", [mesh])
    counts = [mesh.get_num_triangles(i) for i in range(editor.get_lod_count(mesh))]
    unreal.log(f"OPTIMA_TEST info LOD triangles {counts}, screen sizes {editor.get_lod_screen_sizes(mesh)}")
    t.check("4 LODs", len(counts) == 4, counts)
    t.check("LOD 0 is the source", counts[0] == 9024, counts)
    t.check("triangles decrease", all(a > b for a, b in zip(counts, counts[1:])), counts)
    t.check("triangles follow the ratios", all(abs(c - r * counts[0]) <= 0.02 * counts[0] for c, r in
                                               zip(counts[1:], (0.5, 0.25, 0.1))), counts)
    sizes = list(editor.get_lod_screen_sizes(mesh))
    t.check("screen sizes", all(abs(a - b) < 1e-3 for a, b in zip(sizes, (1.0, 0.7, 0.5, 0.3))), sizes)
    t.check("material slots kept", t.slots(mesh) == before, f"{t.slots(mesh)} vs {before}")
    t.check("Nanite off and said so", not editor.get_nanite_settings(mesh).enabled and "Nanite" in text, text)
    t.check("every LOD built like LOD 0", all(t.build_settings(mesh, lod) == build for lod in range(len(counts))))
    for lod in range(len(counts)):  # LOD 0 too: the test mesh itself must be right
        t.check_like(f"LOD {lod}", mesh, lod, mesh)
    no_scratch_paths("saved mesh names no scratch path", mesh)
    again = ou.generate_lods(mesh, ratios=[0.3, 0.1], screen_sizes=[0.5, 0.2])
    t.check("second run replaces the LODs", editor.get_lod_count(mesh) == 3 and any("replaced" in n for n in again),
            again)


def test_lod0_reduction():
    # LOD 0 renders half of the source: the ratios count from what it renders, in LODs and in a new asset.
    def half(mesh):
        settings = editor.get_lod_reduction_settings(mesh, 0)
        settings.percent_triangles = 0.5
        editor.set_lod_reduction_settings(mesh, 0, settings)
    mesh = t.import_test_mesh("ball_half", nanite=False, edit=half)
    ou.generate_lods(mesh)
    counts = [mesh.get_num_triangles(i) for i in range(editor.get_lod_count(mesh))]
    t.check("LODs count from what LOD 0 renders", all(abs(c - r * 4512) <= 0.02 * 4512 for c, r in
                                                       zip(counts, (1, 0.5, 0.25, 0.1))), counts)
    result, _ = ou.reduce_to_new_asset(mesh, ratio=0.25)
    tris = result.get_num_triangles(0)
    t.check("new asset counts from what LOD 0 renders", abs(tris - 0.25 * 4512) <= 0.02 * 4512, tris)


def test_lightmap():
    def generated_into_2(mesh):  # three UV channels, lightmap UVs made into channel 2
        editor.add_uv_channel(mesh, 0)
        editor.add_uv_channel(mesh, 0)
        build = editor.get_lod_build_settings(mesh, 0)
        build.generate_lightmap_u_vs, build.dst_lightmap_index = True, 2
        editor.set_lod_build_settings(mesh, 0, build)
        mesh.set_editor_property(ou.LIGHTMAP, 2)
    mesh = t.import_test_mesh("ball_lightmap", edit=generated_into_2)
    notes = ou.generate_lods(mesh)
    t.check("generated lightmap channel kept", mesh.get_editor_property(ou.LIGHTMAP) == 2,
            mesh.get_editor_property(ou.LIGHTMAP))
    t.check("LODs have the lightmap channel", all(mesh.get_num_tex_coords(lod) == 3 for lod in range(4)),
            [mesh.get_num_tex_coords(lod) for lod in range(4)])
    t.check("dropped UV channels said", any("UV channels 2 and up" in n for n in notes), notes)

    def authored_in_2(mesh):
        generated_into_2(mesh)
        build = editor.get_lod_build_settings(mesh, 0)
        build.generate_lightmap_u_vs = False
        editor.set_lod_build_settings(mesh, 0, build)
    mesh = t.import_test_mesh("ball_lightmap_authored", edit=authored_in_2)
    raises("lightmap UVs in channel 2 refused", lambda: ou.generate_lods(mesh), "channel 2")
    t.check("refused mesh untouched", editor.get_lod_count(mesh) == 1 and editor.get_nanite_settings(mesh).enabled
            and not unreal.EditorLoadingAndSavingUtils.is_package_dirty(mesh.get_package()))

    def generated_from_2(mesh):  # the LODs would have no channel 2 to make them from
        generated_into_2(mesh)
        build = editor.get_lod_build_settings(mesh, 0)
        build.src_lightmap_index, build.dst_lightmap_index = 2, 1
        editor.set_lod_build_settings(mesh, 0, build)
        mesh.set_editor_property(ou.LIGHTMAP, 1)
    mesh = t.import_test_mesh("ball_lightmap_from_2", edit=generated_from_2)
    raises("lightmap UVs made from channel 2 refused", lambda: ou.generate_lods(mesh), "from UV channel 2")


def test_reduce():
    def extras(mesh):  # what a copy must keep
        editor.add_simple_collisions(mesh, unreal.ScriptCollisionShapeType.BOX)
        socket = unreal.StaticMeshSocket()
        socket.set_editor_property("socket_name", "Grip")
        mesh.add_socket(socket)
        mesh.set_editor_property("light_map_resolution", 128)
    mesh = t.import_test_mesh("ball_reduce", edit=extras)
    before = (t.slots(mesh), editor.get_lod_count(mesh), mesh.get_num_nanite_triangles(), editor.get_nanite_settings(mesh).enabled)
    text = menu("Reduce", [mesh])
    result = unreal.load_asset(f"{t.FOLDER}/ball_reduce_optima")
    t.check("new asset", result is not None and "ball_reduce_optima" in text, text)
    t.check("new asset unsaved", unreal.EditorLoadingAndSavingUtils.is_package_dirty(result.get_package())
            and not os.path.exists(t.saved_file(result)))
    tris = result.get_num_nanite_triangles()
    unreal.log(f"OPTIMA_TEST info reduced to {tris} triangles under Nanite from {before[2]}")
    t.check("reduced by the ratio", abs(tris - 0.25 * 9024) <= 0.02 * 9024, tris)
    t.check("new asset keeps the Nanite setting", editor.get_nanite_settings(result).enabled == before[3])
    t.check("new asset has the slots and materials", t.slots(result) == before[0], f"{t.slots(result)} vs {before[0]}")
    t.check("new asset built like the original", t.build_settings(result, 0) == t.build_settings(mesh, 0))
    t.check("new asset keeps collision, socket, lightmap resolution",
            editor.get_simple_collision_count(result) == 1 and result.find_socket("Grip") is not None
            and result.get_editor_property("light_map_resolution") == 128)
    t.check("new asset has one LOD and no import file", editor.get_lod_count(result) == 1
            and result.get_editor_property("asset_import_data") is None)
    after = (t.slots(mesh), editor.get_lod_count(mesh), mesh.get_num_nanite_triangles(), editor.get_nanite_settings(mesh).enabled)
    t.check("source untouched", after == before, f"{after} vs {before}")
    t.check("source not modified", not unreal.EditorLoadingAndSavingUtils.is_package_dirty(mesh.get_package()))
    scratch = [p for p in unreal.EditorAssetLibrary.list_assets("/Game", True) if "__optima_" in p]
    t.check("scratch assets removed", not scratch, scratch)
    no_scratch_paths("saved new asset names no scratch path", result)
    # Under Nanite the render data is a coarse fallback: compare the real meshes, with Nanite off.
    nanite = editor.get_nanite_settings(result)
    nanite.enabled = False
    editor.set_nanite_settings(result, nanite, apply_changes=True)
    t.check_like("new asset", result, 0, unreal.load_asset(f"{t.FOLDER}/ball_lods"))

    # The same reduction of a mesh without Nanite renders all its triangles, not a Nanite fallback.
    plain, _ = ou.reduce_to_new_asset(t.import_test_mesh("ball_plain", nanite=False), ratio=0.25)
    tris = plain.get_num_triangles(0)
    t.check("without Nanite all triangles render", abs(tris - 0.25 * 9024) <= 0.02 * 9024
            and not plain.has_valid_nanite_data(), tris)


def test_failure_before_the_mesh_changes():
    # What can fail (export, optima, import, slot names) comes before the first change to the mesh.
    mesh = t.import_test_mesh("ball_failure")
    with mock.patch.object(ou, "_source_slots", side_effect=[[1, 0], [1, 0], ou.OptimaError("unexpected slot")]):
        raises("a failing level is reported", lambda: ou.generate_lods(mesh), "unexpected slot")
    t.check("mesh untouched after a failure", editor.get_lod_count(mesh) == 1 and editor.get_nanite_settings(mesh).enabled
            and not unreal.EditorLoadingAndSavingUtils.is_package_dirty(mesh.get_package()))


def test_hires_source():
    # Nanite builds from a hi-res source, not from LOD 0: the copy leaves it out and Nanite builds from the reduction.
    dense = os.path.join(t.WORK, "ball_dense.obj")
    t.write_test_obj(dense, rings=96, segments=192)
    mesh = t.import_test_mesh("ball_hires", edit=lambda m: editor.import_nanite_hi_res_mesh(m, dense, False))
    source = mesh.get_num_nanite_triangles()
    result, notes = ou.reduce_to_new_asset(mesh, ratio=0.25)
    tris = result.get_num_nanite_triangles()
    unreal.log(f"OPTIMA_TEST info hi-res source {source} triangles under Nanite, copy {tris}")
    t.check("copy under Nanite renders the reduction", source == 36480 and abs(tris - 0.25 * 9024) <= 0.02 * 9024, tris)
    t.check("copy has no hi-res source, and says so", editor.get_nanite_source_filename(result) == ""
            and any("hi-res source" in n for n in notes), notes)
    t.check("hi-res source of the original kept", mesh.get_num_nanite_triangles() == source
            and editor.get_nanite_source_filename(mesh) != "")


def test_several_meshes():
    # A failure moves on to the next mesh; the dialog lists what was done, failed and not changed.
    a, b, c = (unreal.load_asset(f"{t.FOLDER}/{n}") for n in ("ball_plain", "ball_failure", "ball_half"))
    cube = unreal.load_asset("/Engine/BasicShapes/Cube")
    with mock.patch.object(ou, "generate_lods", side_effect=[["a: done"], ou.OptimaError("boom"), ["c: done"]]):
        text = menu("GenerateLODs", [a, cube, b, c])
    t.check("several meshes: all reported", all(w in text for w in (
        "a: done", "Not changed: /Engine/BasicShapes/Cube", "Failed: ball_failure: boom", "c: done")), text)


def test_project_assets_only():
    cube = unreal.load_asset("/Engine/BasicShapes/Cube")
    raises("engine asset refused by Generate LODs", lambda: ou.generate_lods(cube), "/Engine/BasicShapes/Cube",
           "Content folder")
    raises("engine asset refused by Reduce", lambda: ou.reduce_to_new_asset(cube), "/Engine/BasicShapes/Cube")
    t.check("engine asset untouched", editor.get_lod_count(cube) == 1
            and not unreal.EditorLoadingAndSavingUtils.is_package_dirty(cube.get_package())
            and not unreal.EditorAssetLibrary.does_asset_exist("/Engine/BasicShapes/Cube_optima"))


def test_cancel():
    class Cancelled:  # what the progress dialog reports after a click on Cancel
        def tick_progress(self):
            pass

        def should_cancel(self):
            return True

    start = time.time()
    raises("Cancel stops optima", lambda: ou._run(["/bin/sleep", "30"], Cancelled()), "cancelled")
    t.check("Cancel stops it at once", time.time() - start < 5, time.time() - start)
    mesh = unreal.load_asset(f"{t.FOLDER}/ball_plain")
    with mock.patch.object(ou, "generate_lods", side_effect=[["first: done"], ou.OptimaError("cancelled")]):
        text = menu("GenerateLODs", [mesh, mesh])
    t.check("Cancel on the second mesh reports the first", "first: done" in text
            and "Cancelled. Not changed: ball_plain" in text, text)


def test_settings():
    ini = ou.settings_path()
    with mock.patch.object(ou, "_open") as opened:
        menu("Settings", [])
    try:
        with open(ini) as f:
            t.check("Settings writes the defaults", f.read() == ou.SETTINGS_TEXT)
        t.check("Settings opens the file", opened.call_args[0][0].startswith("file:///"), opened.call_args)
    finally:
        os.remove(ini)


def test_missing_executable():
    mesh = unreal.load_asset(f"{t.FOLDER}/ball_plain")
    optima = os.environ["OPTIMA"]
    missing = os.path.join(t.WORK, "missing", "optima")
    ini = ou.settings_path()
    with mock.patch.dict(os.environ, {"OPTIMA": missing}):
        raises("OPTIMA pointing nowhere is an error", lambda: ou.generate_lods(mesh), missing, "OPTIMA")
        t.check("mesh unchanged after the error", editor.get_lod_count(mesh) == 1)
        text = menu("GenerateLODs", [mesh])
        t.check("menu entry shows the error", "optima not found" in text and editor.get_lod_count(mesh) == 1, text)
    with mock.patch.dict(os.environ, {"PATH": ""}), mock.patch.object(ou, "USUAL_PLACES", []):
        del os.environ["OPTIMA"]
        raises("no optima anywhere is an error", ou.find_optima, "not found on PATH", "Optima.ini")
    try:
        with open(ini, "w") as f:
            f.write("[optima]\nlod_ratios = 0.4, 0.2\nlod_screen_sizes = 0.6\n")
        raises("settings are checked", ou.load_settings, "one lod_screen_sizes value")
        with open(ini, "w") as f:
            f.write(ou.SETTINGS_TEXT.replace("executable =", f"executable = {missing}"))
        with mock.patch.dict(os.environ):
            del os.environ["OPTIMA"]
            raises("setting pointing nowhere is an error", lambda: ou.find_optima(ou.load_settings()["executable"]),
                   "Optima.ini", missing)
        t.check("OPTIMA wins over the setting", ou.find_optima(ou.load_settings()["executable"]) == optima)
    finally:
        os.remove(ini)


for test in (test_installed, test_generate_lods, test_lod0_reduction, test_lightmap, test_reduce,
             test_failure_before_the_mesh_changes, test_hires_source, test_several_meshes,
             test_project_assets_only, test_cancel, test_settings, test_missing_executable):
    try:
        test()
    except Exception:
        t.check(test.__name__, False, traceback.format_exc())
t.finish()
