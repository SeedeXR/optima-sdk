# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""The optima extension in Blender with its window open, driven through the real event loop. Run by run.sh:

    blender --factory-startup --enable-event-simulate --python test_window.py -- <optima> <scratch dir>

Opens the optima sidebar tab and checks that its panel draws without errors. Starts Reduce as its button
would (INVOKE_DEFAULT from the sidebar), checks that the window keeps running while optima works, cancels one
run with a simulated Esc, finishes another, repeats it with Repeat Last, and checks that a result waits while
another object is in Edit Mode. Takes screenshots into the scratch directory, checks that the result shows in
one, and quits. Exits non-zero on any failure."""
import os
import sys
import tempfile
import time

import addon_utils
import bpy
from bpy_extras.view3d_utils import location_3d_to_region_2d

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
    """As the Reduce button of the panel does: invoked from the sidebar region."""
    window, area, region = view3d()
    sidebar = next(r for r in area.regions if r.type == "UI")
    with bpy.context.temp_override(window=window, area=area, region=sidebar):
        return bpy.ops.object.optima_reduce("INVOKE_DEFAULT")


panel_draws, panel_errors = [0], []


def watch_panel():
    """Counts the draws of the optima panel and keeps their errors, which Blender would only print."""
    cls = bpy.types.VIEW3D_PT_optima
    draw = cls.draw

    def watched(self, context):
        panel_draws[0] += 1
        try:
            draw(self, context)
        except Exception as error:
            panel_errors.append(repr(error))
            raise
    cls.draw = watched


def shows(path, obj):
    """Share of the pixels around the middle of `obj` in the screenshot at `path` that are coloured, not the
    grey of the background."""
    window, area, region = view3d()
    point = location_3d_to_region_2d(region, area.spaces.active.region_3d, obj.matrix_world.translation)
    image = bpy.data.images.load(path)
    width = image.size[0]
    x, y = int(region.x + point.x), int(region.y + point.y)  # regions are placed in pixels, as the screenshot
    pixels = image.pixels[:]
    coloured = total = 0
    for j in range(y - 10, y + 11, 2):
        for i in range(x - 10, x + 11, 2):
            r, g, b = pixels[4 * (j * width + i):4 * (j * width + i) + 3]
            total += 1
            coloured += max(r, g, b) - min(r, g, b) > 0.15
    bpy.data.images.remove(image)
    return coloured / total


def steps():
    """The test, one step per timer call, so that Blender's event loop runs in between."""
    bpy.ops.wm.read_homefile()  # closes the splash screen, which would cover the view
    yield 0.5
    addon_utils.enable(MODULE, default_set=True)
    watch_panel()
    bpy.context.preferences.addons[MODULE].preferences.executable = OPTIMA
    for obj in list(bpy.data.objects):
        if obj.type == "MESH":
            bpy.data.objects.remove(obj)
    bpy.ops.mesh.primitive_cube_add(size=0.5, location=(0, -3, 0))
    cube = bpy.context.active_object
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
    check(panel_draws[0] > 0 and not panel_errors, f"panel drawn {panel_draws[0]} times, errors {panel_errors}")

    # A run cancelled with Esc.
    check(reduce() == {"RUNNING_MODAL"}, "reduce started in the background")
    yield 0.3
    check(len(leftovers()) == 1, "run in progress")
    window.event_simulate(type="ESC", value="PRESS")
    window.event_simulate(type="ESC", value="RELEASE")
    yield 0.5
    check("Suzanne_reduced" not in bpy.data.objects and not leftovers(),
          "Esc: cancelled, nothing added, folder removed")

    # One run going and two waiting: one Esc stops them all. Only the newest run's handler sees the key.
    module = sys.modules[MODULE]
    heavy = []
    for i in range(2):
        bpy.ops.mesh.primitive_monkey_add(location=(-1.5, 3 + 3 * i, 0))
        bpy.context.active_object.modifiers.new("Subdivision", "SUBSURF").levels = 4
        heavy.append(bpy.context.active_object)
    objects = set(bpy.data.objects)
    for obj in (source, *heavy):
        select(obj)
        reduce()
    yield 0.3
    queue = list(module.jobs)
    running = sum(job.proc is not None and job.proc.poll() is None for job in queue)
    check(len(queue) == 3 and running == 1, f"three runs: {running} going, {len(queue) - running} waiting")
    window.event_simulate(type="ESC", value="PRESS")
    window.event_simulate(type="ESC", value="RELEASE")
    yield 0.5
    check(not module.jobs and all(job.proc is None or job.proc.poll() is not None for job in queue) and
          not leftovers() and set(bpy.data.objects) == objects,
          "one Esc: no optima running, no folder left, nothing added")
    for obj in heavy:
        bpy.data.objects.remove(obj)
    select(source)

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

    # Repeat Last runs the operator's execute(): it must not block the window either.
    began = time.time()
    with bpy.context.temp_override(window=window, area=area, region=region):
        bpy.ops.screen.repeat_last()
    check("Suzanne_reduced_reduced" not in bpy.data.objects, "Repeat Last runs in the background")
    while "Suzanne_reduced_reduced" not in bpy.data.objects and time.time() - start < TIMEOUT:
        yield 0.1
    check("Suzanne_reduced_reduced" in bpy.data.objects, f"Repeat Last finished ({time.time() - began:.1f} s)")
    bpy.data.objects.remove(bpy.data.objects["Suzanne_reduced_reduced"])

    # A result waits while another object is in Edit Mode, and arrives when Object Mode is back.
    select(source)
    check(reduce() == {"RUNNING_MODAL"}, "reduce started a third time")
    select(cube)
    with bpy.context.temp_override(window=window, area=area, region=region):
        bpy.ops.object.mode_set(mode="EDIT")
    yield 5.0
    check(bpy.context.mode == "EDIT_MESH" and "Suzanne_reduced.001" not in bpy.data.objects,
          "Edit Mode: still on, the result waits")
    with bpy.context.temp_override(window=window, area=area, region=region):
        bpy.ops.object.mode_set(mode="OBJECT")
    while "Suzanne_reduced.001" not in bpy.data.objects and time.time() - start < TIMEOUT:
        yield 0.1
    check("Suzanne_reduced.001" in bpy.data.objects and not leftovers(), "Object Mode: the result arrives")
    bpy.data.objects.remove(bpy.data.objects["Suzanne_reduced.001"])

    # A script in the window: each call takes the selection and settings at the time of the call, even when
    # the script changes them right after, and a script that ends in Edit Mode gets its result in Object Mode.
    spheres = []
    for name, x in (("A", 4), ("B", 6)):
        bpy.ops.mesh.primitive_uv_sphere_add(location=(x, -3, 0))
        bpy.context.active_object.name = name
        spheres.append(bpy.context.active_object)
    with bpy.context.temp_override(window=window, area=area, region=region):
        for sphere, ratio in zip(spheres, (0.5, 0.1)):
            select(sphere)
            bpy.context.scene.optima.ratio = ratio
            bpy.ops.object.optima_reduce()
        for obj in bpy.context.view_layer.objects:
            obj.select_set(False)
    while not {"A_reduced", "B_reduced"} <= set(bpy.data.objects.keys()) and time.time() - start < TIMEOUT:
        yield 0.1
    counts = [len(bpy.data.objects[n].data.polygons) if n in bpy.data.objects else 0 for n in ("A_reduced", "B_reduced")]
    check(abs(counts[0] - 480) <= 24 and abs(counts[1] - 96) <= 5,
          f"script: each call with its own selection and ratio ({counts}, targets 480 and 96)")
    with bpy.context.temp_override(window=window, area=area, region=region):
        select(spheres[0])
        bpy.ops.object.optima_reduce()
        bpy.ops.object.mode_set(mode="EDIT")
    yield 3.0
    check(bpy.context.mode == "EDIT_MESH" and "A_reduced.001" not in bpy.data.objects,
          "script then Edit Mode: still in Edit Mode, the result waits")
    with bpy.context.temp_override(window=window, area=area, region=region):
        bpy.ops.object.mode_set(mode="OBJECT")
    while "A_reduced.001" not in bpy.data.objects and time.time() - start < TIMEOUT:
        yield 0.1
    check("A_reduced.001" in bpy.data.objects and not leftovers(), "script then Edit Mode: the result arrives")
    # Disabling, or disabling and enabling, the extension between a script call and its start in the background
    # cancels the run cleanly: no folder left, no error, and the call does not come back to life.
    for reload in (False, True):
        with bpy.context.temp_override(window=window, area=area, region=region):
            select(spheres[1])
            bpy.ops.object.optima_reduce()
        addon_utils.disable(MODULE, default_set=True)
        if reload:
            addon_utils.enable(MODULE, default_set=True)
            bpy.context.preferences.addons[MODULE].preferences.executable = OPTIMA
        yield 2.0
        check(not leftovers() and "B_reduced.001" not in bpy.data.objects,
              f"{'reloaded' if reload else 'disabled'} before the run started: cancelled, no folder left")
        if not reload:
            addon_utils.enable(MODULE, default_set=True)
            bpy.context.preferences.addons[MODULE].preferences.executable = OPTIMA
    for name in ("A", "B", "A_reduced", "B_reduced", "A_reduced.001"):
        if name in bpy.data.objects:
            bpy.data.objects.remove(bpy.data.objects[name])

    result.location.x += 3  # next to the source, for the screenshot
    select(source, result)
    with bpy.context.temp_override(window=window, area=area, region=region):
        bpy.ops.view3d.view_selected()
    yield 1.0
    screenshot("optima_window.png")
    share = shows(os.path.join(SCRATCH, "optima_window.png"), result)
    check(share > 0.5, f"the result shows in the screenshot ({share:.0%} of the pixels at its middle coloured)")
    check(not panel_errors, f"panel drew without errors {panel_errors}")

    # A file loaded between a script call and its start in the background: the run is cancelled, nothing left.
    select(source)
    with bpy.context.temp_override(window=window, area=area, region=region):
        bpy.ops.object.optima_reduce()
        bpy.ops.wm.read_homefile()
    yield 1.0
    check(not leftovers(), "file loaded before the run started: cancelled, no folder left")


def select(*objects):
    for obj in bpy.context.view_layer.objects:
        obj.select_set(obj in objects)
    bpy.context.view_layer.objects.active = objects[0]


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
