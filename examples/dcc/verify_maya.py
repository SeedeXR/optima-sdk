#!/usr/bin/env python3
"""Headless Maya import verification for optima outputs.

Usage:
    mayapy examples/dcc/verify_maya.py <work_dir>

Expects the Wavefront OBJ files produced by the procedure in examples/dcc/README.md
and prints one `OPTIMA_MAYA` line per file. A failed import raises and exits non-zero.
"""
import os
import sys

import maya.standalone

FILES = ["suzanne_high.obj", "suzanne_25.obj"]


def main():
    work = os.path.abspath(sys.argv[1])
    maya.standalone.initialize(name="python")
    failed = False
    try:
        import maya.cmds as cmds

        print("OPTIMA_MAYA version:", cmds.about(version=True))
        for name in FILES:
            cmds.file(new=True, force=True)
            cmds.file(os.path.join(work, name), i=True, type="OBJ")
            meshes = cmds.ls(type="mesh")
            if not meshes:
                failed = True
                print(f"OPTIMA_MAYA FAIL {name}: no mesh imported")
                continue
            verts = cmds.polyEvaluate(meshes[0], vertex=True)
            faces = cmds.polyEvaluate(meshes[0], face=True)
            tris = cmds.polyEvaluate(meshes[0], triangle=True)
            bb = cmds.exactWorldBoundingBox(meshes[0])
            print(f"OPTIMA_MAYA OK {name}: verts={verts} faces={faces} tris={tris} "
                  f"bbox=({bb[0]:.2f}..{bb[3]:.2f}, {bb[1]:.2f}..{bb[4]:.2f}, "
                  f"{bb[2]:.2f}..{bb[5]:.2f})")
    finally:
        maya.standalone.uninitialize()
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
