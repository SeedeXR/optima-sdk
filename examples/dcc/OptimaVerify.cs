// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
//
// Headless Unity import verification for optima outputs. See examples/dcc/README.md:
//   1. Copy this file into <unity_project>/Assets/Editor/.
//   2. Copy suzanne_25.obj, suzanne_normal.png and suzanne_ao.png into
//      <unity_project>/Assets/Optima/.
//   3. Unity -batchmode -nographics -projectPath <unity_project>
//          -executeMethod OptimaVerify.Run -logFile <log>
// The run passes when the log contains an OPTIMA_UNITY_OK line; the process exits 0 on
// success and non-zero otherwise.
using UnityEditor;
using UnityEngine;

public static class OptimaVerify {
    public static void Run() {
        var mesh = AssetDatabase.LoadAssetAtPath<Mesh>("Assets/Optima/suzanne_25.obj");
        var normal = AssetDatabase.LoadAssetAtPath<Texture2D>("Assets/Optima/suzanne_normal.png");
        var ao = AssetDatabase.LoadAssetAtPath<Texture2D>("Assets/Optima/suzanne_ao.png");
        if (mesh == null) {
            Debug.LogError("OPTIMA_UNITY_FAIL: mesh not imported");
            EditorApplication.Exit(2);
            return;
        }
        if (normal == null || ao == null) {
            Debug.LogError("OPTIMA_UNITY_FAIL: texture not imported");
            EditorApplication.Exit(3);
            return;
        }
        Debug.Log($"OPTIMA_UNITY_OK: unity={Application.unityVersion} mesh_verts={mesh.vertexCount} "
                  + $"mesh_tris={mesh.triangles.Length / 3} uvs={mesh.uv.Length} "
                  + $"bounds_center={mesh.bounds.center} bounds_extents={mesh.bounds.extents} "
                  + $"normal={normal.width}x{normal.height} ao={ao.width}x{ao.height}");
        EditorApplication.Exit(0);
    }
}
