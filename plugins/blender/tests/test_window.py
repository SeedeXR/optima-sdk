# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""The optima extension in Blender with its window open, driven through the real event loop. Run by run.sh:

    blender --factory-startup --enable-event-simulate --python test_window.py -- <optima> <scratch dir>

Opens the optima sidebar tab, starts Reduce as a click would (INVOKE_DEFAULT, a modal operator), checks that
the window keeps running while optima works, cancels one run with a simulated Esc, finishes another, takes
screenshots into the scratch directory and quits. Exits non-zero on any failure."""
import os
import sys
import tempfile
import time

import addon_utils
import bpy

MODULE = "bl_ext.user_default.optima"
OPTIMA, SCRATCH = sys.argv[sys.argv.index("--") + 1:][:2]
TIMEOUT = 180
start = time.time()
failures = []


def check(condition, message):
    print(("ok    " if condition else "FAIL  ") + message, flush=True)
    if not condition:
        failures.append(message)


def finish():
    print(f"\n{len(failures)} failure(s)" if failures else "\nall window checks passed", flush=True)
    os._exit(1 if failures else 0)  # quit_blender would always exit 0


def view3d():
    window = bpy.context.window_manager.windows[0]
    area = next(a for a in window.screen.areas if a.type == "VIEW_3D")
    return window, area, next(r for r in area.regions if r.type == "WINDOW")


def leftovers():
    return [name for name in os.listdir(tempfile.gettempdir()) if name.startswith("optima_")]


def screenshot(name):
    window, area, region = view3d()
    path = os.path.join(SCRATCH, name)
    with bpy.context.temp_override(window=window, area=area, region=region):
        bpy.ops.wm.redraw_timer(type="DRAW_WIN_SWAP", iterations=1)
        bpy.ops.screen.screenshot(filepath=path)
    check(os.path.getsize(path) > 10000, f"screenshot {path}")


def reduce():
    window, area, region = view3d()
    with bpy.context.temp_override(window=window, area=area, region=region):
        return bpy.ops.object.optima_reduce("INVOKE_DEFAULT")


def steps():
    """The test, one step per timer call, so that Blender's event loop runs in between."""
    bpy.ops.wm.read_homefile()  # closes the splash screen, which would cover the view
    yield 0.5
    addon_utils.enable(MODULE, default_set=True)
    bpy.context.preferences.addons[MODULE].preferences.executable = OPTIMA
    for obj in list(bpy.data.objects):
        if obj.type == "MESH":
            bpy.data.objects.remove(obj)
    bpy.ops.mesh.primitive_monkey_add(size=2, calc_uvs=True, location=(-1.5, 0, 0))
    source = bpy.context.active_object
    source.modifiers.new("Subdivision", "SUBSURF").levels = 4
    source.data.shade_smooth()
    for name, color in (("Red", (0.8, 0.1, 0.1, 1)), ("Blue", (0.1, 0.2, 0.8, 1))):
        material = bpy.data.materials.new(name)
        material.diffuse_color = color
        source.data.materials.append(material)
    for polygon in source.data.polygons:
        polygon.material_index = 0 if polygon.center.x < 0 else 1

    window, area, region = view3d()
    space = area.spaces.active
    space.show_region_ui = True
    space.shading.color_type = "MATERIAL"
    space.overlay.show_wireframes = True
    bpy.context.scene.optima.ratio = 0.02
    yield 0.5  # the sidebar gets its tabs when it is first drawn
    sidebar = next(r for r in area.regions if r.type == "UI")
    sidebar.active_panel_category = "optima"
    yield 0.5
    check(sidebar.active_panel_category == "optima" and sidebar.width > 1, "optima sidebar tab open")

    # A run cancelled with Esc.
    check(reduce() == {"RUNNING_MODAL"}, "reduce started in the background")
    yield 0.3
    check(len(leftovers()) == 1, "run in progress")
    window.event_simulate(type="ESC", value="PRESS")
    window.event_simulate(type="ESC", value="RELEASE")
    yield 0.5
    check("Suzanne_reduced" not in bpy.data.objects and not leftovers(),
          "Esc: cancelled, nothing added, folder removed")

    # A run to the end. The window keeps drawing while optima works: this timer keeps being called.
    check(reduce() == {"RUNNING_MODAL"}, "reduce started again")
    ticks = 0
    while "Suzanne_reduced" not in bpy.data.objects:
        if ticks == 2:
            screenshot("optima_running.png")
        if time.time() - start > TIMEOUT:
            check(False, "reduce finished in time")
            return
        ticks += 1
        yield 0.1
    check(ticks >= 3, f"window responsive during the run ({ticks} timer calls)")
    result = bpy.data.objects["Suzanne_reduced"]
    count = len(result.data.polygons)
    check(abs(count - 0.02 * 251904) < 0.05 * 0.02 * 251904, f"{result.name}: {count} triangles of 251904")
    check([m.name for m in result.data.materials] == ["Red", "Blue"], "result keeps the materials")
    check(len(result.data.uv_layers) == 1 and all(p.use_smooth for p in result.data.polygons), "UVs and smooth shading")
    check(not leftovers(), "temporary folder removed")
    result.location.x += 3  # next to the source, for the screenshot
    source.select_set(True)
    with bpy.context.temp_override(window=window, area=area, region=region):
        bpy.ops.view3d.view_selected()
    yield 1.0
    screenshot("optima_window.png")


def tick(iterator=steps()):
    try:
        return next(iterator)
    except StopIteration:
        pass
    except Exception as error:
        import traceback
        traceback.print_exc()
        check(False, f"raised {error!r}")
    finish()


bpy.app.timers.register(tick, first_interval=1.0, persistent=True)
