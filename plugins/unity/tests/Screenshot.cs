// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
//
// Proof in the running editor, with its window open. plugins/unity/tests/run.sh --window copies this file into the
// temporary project and calls Run. It runs the real menu item on a scene object, shows the original and each level
// side by side in wireframe, saves a picture of the editor window to the path after -screenshot, and quits with 0
// on success.
using System;
using System.IO;
using System.Linq;
using System.Reflection;
using Seedexr.Optima;
using UnityEditor;
using UnityEditorInternal;
using UnityEngine;

public static class Screenshot {
    static string path;
    static GameObject ball, result;
    static DateTime started, shown;

    public static void Run() {
        var args = Environment.GetCommandLineArgs();
        path = args[Array.IndexOf(args, "-screenshot") + 1];
        started = DateTime.Now;
        var materials = new[] { new Color(0.9f, 0.3f, 0.2f), new Color(0.2f, 0.5f, 0.9f) }
            .Select(c => new Material(Shader.Find("Standard")) { color = c }).ToArray();  // scene-only, as often
        // The sphere of the package tests: two halves, two materials, a UV seam.
        var sphere = Type.GetType("Seedexr.Optima.Tests.OptimaTests, Seedexr.Optima.Editor.Tests")
            .GetMethod("Sphere", BindingFlags.NonPublic | BindingFlags.Static);
        ball = (GameObject)sphere.Invoke(null, new object[] { 64, 32, materials });
        ball.transform.position = new Vector3(-3, 0, 0);
        Selection.activeGameObject = ball;
        if (!EditorApplication.ExecuteMenuItem("GameObject/optima/Create LODs")) Quit(1, "the menu item did not run");
        EditorApplication.update += Update;
    }

    static void Update() {
        if ((DateTime.Now - started).TotalSeconds > 120) { Quit(1, "timed out"); return; }
        if (OptimaTools.Busy) return;
        if (result == null) {
            result = Selection.activeGameObject;
            if (result == null || !result.TryGetComponent<LODGroup>(out var group)) { Quit(1, "no LODGroup was created"); return; }
            var lods = group.GetLODs();
            for (var i = 0; i < lods.Length; i++) {  // each level on its own, to the right
                var level = UnityEngine.Object.Instantiate(result.transform.GetChild(i).gameObject);
                level.name = $"LOD{i} alone";
                level.transform.position = new Vector3(i * 2.5f, 0, 0);
                var mesh = level.GetComponent<MeshFilter>().sharedMesh;
                Debug.Log($"optima screenshot: LOD{i} {mesh.triangles.Length / 3} triangles, {mesh.subMeshCount} submeshes, " +
                          $"normals {mesh.normals.Length > 0}, UVs {mesh.uv.Length > 0}");
            }
            var view = SceneView.lastActiveSceneView ?? EditorWindow.GetWindow<SceneView>();
            view.Focus();
            view.cameraMode = SceneView.GetBuiltinCameraMode(DrawCameraMode.TexturedWire);
            view.LookAt(new Vector3(2.25f, 0, 0), Quaternion.Euler(10, 0, 0), 6, false, true);  // all in a row
            view.Repaint();
            shown = DateTime.Now;
            return;
        }
        if ((DateTime.Now - shown).TotalSeconds < 3) return;  // let the windows repaint
        var scale = EditorGUIUtility.pixelsPerPoint;  // the screen is read in pixels
        var window = EditorGUIUtility.GetMainWindowPosition();
        int width = (int)(window.width * scale), height = (int)(window.height * scale);
        var pixels = InternalEditorUtility.ReadScreenPixel(window.position * scale, width, height);
        var image = new Texture2D(width, height, TextureFormat.RGBA32, false);
        image.SetPixels(pixels);
        File.WriteAllBytes(path, image.EncodeToPNG());
        Quit(0, $"saved {path} ({image.width}x{image.height}, window {window}, scale {scale})");
    }

    static void Quit(int code, string message) {
        EditorApplication.update -= Update;
        Debug.Log("optima screenshot: " + message);
        EditorApplication.Exit(code);
    }
}

