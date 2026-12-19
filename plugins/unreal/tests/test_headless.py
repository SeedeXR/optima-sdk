# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""Headless test of the optima plugin, run by run.sh under UnrealEditor-Cmd -run=pythonscript."""
import os
import sys
import traceback

import unreal

sys.path.insert(0, os.environ["OPTIMA_TEST_DIR"])
import optima_test as t  # noqa: E402
import optima_unreal  # noqa: E402  (from the plugin's Content/Python, as the editor loads it)

ou = optima_unreal
editor = ou._editor()


def test_installed():
    # The plugin is the copy in the project's Plugins folder, and its start-up script added the menu.
    base = unreal.PluginBlueprintLibrary.get_plugin_base_dir("Optima")
    project = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_plugins_dir())
    t.check("plugin enabled", "Optima" in unreal.PluginBlueprintLibrary.get_enabled_plugin_names())
    t.check("plugin from the project", os.path.normpath(base).startswith(os.path.normpath(project)), base)
    t.check("python from the plugin", os.path.normpath(ou.__file__).startswith(os.path.normpath(base)), ou.__file__)
    # ToolMenus keeps a menu's entries from Python, so this checks the sub-menu that holds them. A commandlet has
    # no Content Browser, so its Static Mesh menu is not registered here; test_editor.py checks the real one.
    t.check("menu registered", unreal.ToolMenus.get().find_menu(ou.MENU + ".optima") is not None)


def test_generate_lods():
    mesh = t.import_test_mesh("ball_lods")
    before = t.slots(mesh)
    notes = ou.generate_lods(mesh)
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
    t.check("Nanite off and said so", not editor.get_nanite_settings(mesh).enabled and any("Nanite" in n for n in notes))
    for lod in range(len(counts)):  # LOD 0 too: the test mesh itself must be right
        t.check_like(f"LOD {lod}", mesh, lod, mesh)
    again = ou.generate_lods(mesh, ratios=[0.3, 0.1], screen_sizes=[0.5, 0.2])
    t.check("second run replaces the LODs", editor.get_lod_count(mesh) == 3 and any("replaced" in n for n in again),
            again)


def test_reduce():
    mesh = t.import_test_mesh("ball_reduce")
    before = (t.slots(mesh), editor.get_lod_count(mesh), mesh.get_num_nanite_triangles(), editor.get_nanite_settings(mesh).enabled)
    result = ou.reduce_to_new_asset(mesh, ratio=0.25)
    t.check("new asset", result.get_path_name() == f"{t.FOLDER}/ball_reduce_optima.ball_reduce_optima", result.get_path_name())
    tris = result.get_num_nanite_triangles()
    unreal.log(f"OPTIMA_TEST info reduced to {tris} triangles from {before[2]}")
    t.check("reduced by the ratio", abs(tris - 0.25 * 9024) <= 0.02 * 9024, tris)
    t.check("new asset has the slots and materials", t.slots(result) == before[0], f"{t.slots(result)} vs {before[0]}")
    t.check("new asset keeps the Nanite setting", editor.get_nanite_settings(result).enabled == before[3])
    # Under Nanite the render data is a coarse fallback: compare the real meshes, the source without Nanite.
    nanite = editor.get_nanite_settings(result)
    nanite.enabled = False
    editor.set_nanite_settings(result, nanite, apply_changes=True)
    t.check_like("new asset", result, 0, unreal.load_asset(f"{t.FOLDER}/ball_lods"))
    after = (t.slots(mesh), editor.get_lod_count(mesh), mesh.get_num_nanite_triangles(), editor.get_nanite_settings(mesh).enabled)
    t.check("source untouched", after == before, f"{after} vs {before}")
    t.check("source not modified", not unreal.EditorLoadingAndSavingUtils.is_package_dirty(mesh.get_package()))
    scratch = [p for p in unreal.EditorAssetLibrary.list_assets("/Game", True) if "__optima_scratch" in p]
    t.check("scratch assets removed", not scratch, scratch)


def test_missing_executable():
    mesh = unreal.load_asset(f"{t.FOLDER}/ball_reduce")
    saved = dict(os.environ), list(ou.USUAL_PLACES)
    ini = ou.settings_path()
    try:
        missing = os.path.join(t.WORK, "missing", "optima")
        os.environ["OPTIMA"] = missing
        try:
            ou.generate_lods(mesh)
            t.check("OPTIMA pointing nowhere is an error", False, "no error")
        except ou.OptimaError as e:
            t.check("OPTIMA pointing nowhere is an error", missing in str(e) and "OPTIMA" in str(e), e)
        t.check("mesh unchanged after the error", editor.get_lod_count(mesh) == 1)
        selected = ou._selected_meshes
        ou._selected_meshes = lambda: [mesh]  # a commandlet has no Content Browser selection
        try:
            ou.menu_generate_lods()  # logs the error and shows it in a dialog, which -unattended answers
            t.check("menu entry reports the error, raises nothing", editor.get_lod_count(mesh) == 1)
        finally:
            ou._selected_meshes = selected

        del os.environ["OPTIMA"]
        os.environ["PATH"] = ""
        ou.USUAL_PLACES[:] = []
        try:
            ou.find_optima()
            t.check("no optima anywhere is an error", False, "no error")
        except ou.OptimaError as e:
            t.check("no optima anywhere is an error", "not found on PATH" in str(e) and "Optima.ini" in str(e), e)

        with open(ini, "w") as f:
            f.write("[optima]\nlod_ratios = 0.4, 0.2\nlod_screen_sizes = 0.6\n")
        try:
            ou.load_settings()
            t.check("settings are checked", False, "no error")
        except ou.OptimaError as e:
            t.check("settings are checked", "one lod_screen_sizes value" in str(e), e)

        with open(ini, "w") as f:
            f.write(ou.SETTINGS_TEXT.replace("executable =", f"executable = {missing}"))
        try:
            ou.find_optima(ou.load_settings()["executable"])
            t.check("setting pointing nowhere is an error", False, "no error")
        except ou.OptimaError as e:
            t.check("setting pointing nowhere is an error", "Optima.ini" in str(e) and missing in str(e), e)
        os.environ["OPTIMA"] = saved[0]["OPTIMA"]
        t.check("OPTIMA wins over the setting", ou.find_optima(ou.load_settings()["executable"]) == saved[0]["OPTIMA"])
    finally:
        os.environ.clear()
        os.environ.update(saved[0])
        ou.USUAL_PLACES[:] = saved[1]
        if os.path.exists(ini):
            os.remove(ini)


for test in (test_installed, test_generate_lods, test_reduce, test_missing_executable):
    try:
        test()
    except Exception:
        t.check(test.__name__, False, traceback.format_exc())
t.finish()
