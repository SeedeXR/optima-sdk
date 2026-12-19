# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""Test of the optima plugin with the editor window, run by run.sh as UnrealEditor -ExecutePythonScript.

Waits until the editor is ready, checks the menu, runs Generate LODs on the asset selected in the Content
Browser, puts LOD 0 to 3 side by side in a level, takes two screenshots (materials, wireframe) and quits.
"""
import os
import sys
import traceback

import unreal

sys.path.insert(0, os.environ["OPTIMA_TEST_DIR"])
import optima_test as t  # noqa: E402
import optima_unreal as ou  # noqa: E402


def frames(n):
    for _ in range(n):
        yield


def screenshot(name):
    path = os.path.join(t.WORK, name)
    unreal.AutomationLibrary.finish_loading_before_screenshot()  # textures and shaders
    unreal.AutomationLibrary.take_high_res_screenshot(1600, 900, path)
    for _ in range(600):  # written a few frames later
        if os.path.isfile(path):
            break
        yield
    t.check(f"screenshot {name}", os.path.isfile(path), path)
    unreal.log(f"OPTIMA_TEST info screenshot {path}")


def steps():
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    while registry.is_loading_assets():
        yield
    yield from frames(120)

    # The Content Browser registers its asset menus at the first right-click and merges the extensions made under
    # its names, ContentBrowser.AssetContextMenu.<class>. Python cannot right-click, so this checks the extension.
    sub = unreal.ToolMenus.get().find_menu(ou.MENU + ".optima")
    t.check("optima sub-menu under the Static Mesh menu", sub is not None, sub)

    mesh = t.import_test_mesh("ball_editor")
    unreal.EditorAssetLibrary.sync_browser_to_objects([mesh.get_path_name()])  # select it in the Content Browser
    yield from frames(10)
    t.check("asset selected", [a.get_path_name() for a in ou._selected_meshes()] == [mesh.get_path_name()])
    exec(dict((n, c) for n, _, _, c in ou.ENTRIES)["GenerateLODs"], {})  # the entry's Python; -unattended answers its dialog
    editor = ou._editor()
    counts = [mesh.get_num_triangles(i) for i in range(editor.get_lod_count(mesh))]
    unreal.log(f"OPTIMA_TEST info LOD triangles {counts}")
    t.check("Generate LODs from the menu", len(counts) == 4 and all(a > b for a, b in zip(counts, counts[1:])), counts)

    unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).new_level_from_template(
        f"{t.FOLDER}/LODs", "/Engine/Maps/Templates/Template_Default")
    yield from frames(30)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    components = []
    for lod in range(len(counts)):
        actor = actors.spawn_actor_from_object(mesh, unreal.Vector(0, (lod - 1.5) * 130, 120))
        component = actor.static_mesh_component
        component.set_forced_lod_model(lod + 1)  # 0 means automatic
        components.append(component)
    unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).set_level_viewport_camera_info(
        unreal.Vector(-520, 0, 160), unreal.Rotator(0, -4, 0))  # roll, pitch, yaw
    yield from frames(60)
    yield from screenshot("lods_materials.png")
    wire = unreal.load_asset("/Engine/EngineDebugMaterials/WireframeMaterial")
    for component in components:
        for slot in range(len(mesh.static_materials)):
            component.set_material(slot, wire)
    yield from frames(30)
    yield from screenshot("lods_wireframe.png")


def run():
    unreal.EditorPythonScripting.set_keep_python_script_alive(True)  # else the editor quits when this file ends
    gen = steps()

    def tick(_):
        try:
            next(gen)
            return
        except StopIteration:
            pass
        except Exception:
            t.check("editor test", False, traceback.format_exc())
        unreal.unregister_slate_post_tick_callback(handle)
        t.finish()
        unreal.SystemLibrary.quit_editor()

    handle = unreal.register_slate_post_tick_callback(tick)


run()
