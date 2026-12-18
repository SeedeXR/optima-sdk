// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
//
// Headless Unity import verification for optima outputs. See examples/dcc/README.md:
//   1. Copy this file into <unity_project>/Assets/Editor/.
//   2. Copy suzanne_25.obj, suzanne_normal.png, suzanne_ao.png, suzanne_height.png and suzanne_height.exr into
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
        // Grey with 16 bits: read without gamma and without compression, as a displacement needs it.
        const string heightPath = "Assets/Optima/suzanne_height.png";
        if (AssetImporter.GetAtPath(heightPath) is TextureImporter importer) {
            importer.sRGBTexture = false;
            importer.textureCompression = TextureImporterCompression.Uncompressed;
            var platform = importer.GetDefaultPlatformTextureSettings();
            platform.format = TextureImporterFormat.R16;
            importer.SetPlatformTextureSettings(platform);
            importer.SaveAndReimport();
        }
        var height = AssetDatabase.LoadAssetAtPath<Texture2D>(heightPath);
        // The distances themselves, as floats.
        var distances = AssetDatabase.LoadAssetAtPath<Texture2D>("Assets/Optima/suzanne_height.exr");
        bool floats = distances != null && (distances.format == TextureFormat.RGBAHalf || distances.format == TextureFormat.RGBAFloat
            || distances.format == TextureFormat.RHalf || distances.format == TextureFormat.RFloat || distances.format == TextureFormat.BC6H);
        if (mesh == null) {
            Debug.LogError("OPTIMA_UNITY_FAIL: mesh not imported");
            EditorApplication.Exit(2);
            return;
        }
        if (normal == null || ao == null || height == null || height.format != TextureFormat.R16 || !floats) {
            Debug.LogError("OPTIMA_UNITY_FAIL: texture not imported");
            EditorApplication.Exit(3);
            return;
        }
        Debug.Log($"OPTIMA_UNITY_OK: unity={Application.unityVersion} mesh_verts={mesh.vertexCount} "
                  + $"mesh_tris={mesh.triangles.Length / 3} uvs={mesh.uv.Length} "
                  + $"bounds_center={mesh.bounds.center} bounds_extents={mesh.bounds.extents} "
                  + $"normal={normal.width}x{normal.height} ao={ao.width}x{ao.height} "
                  + $"height={height.width}x{height.height} {height.format} distances={distances.width}x{distances.height} {distances.format}");
        EditorApplication.Exit(0);
    }
}
