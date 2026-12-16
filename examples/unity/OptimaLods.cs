// optima for Unity: select an OBJ model in the Project window, then Assets > Optima > Create LOD Prefab.
// Writes <model>_lod0..2.obj next to it and a prefab with a configured LODGroup.
// MIT license. Copy this file into any Editor folder of the project. Guide: docs/unity.md
using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

public static class OptimaLods {
    const string PathKey = "Optima.Executable";
    static readonly string[] Ratios = { "0.5", "0.25", "0.1" };
    // Screen height, as a fraction, below which each level gives way to the next.
    static readonly float[] ScreenHeights = { 0.5f, 0.25f, 0.1f, 0.02f };

    [MenuItem("Assets/Optima/Set Executable...")]
    static void ChooseExecutable() {
        var path = EditorUtility.OpenFilePanel("Choose the optima executable", "", "");
        if (path != "") EditorPrefs.SetString(PathKey, path);
    }

    [MenuItem("Assets/Optima/Create LOD Prefab", true)]
    static bool CanCreate() => Selection.objects.Any(IsObj);

    [MenuItem("Assets/Optima/Create LOD Prefab")]
    static void CreateForSelection() {
        foreach (var asset in Selection.objects.Where(IsObj)) CreateLodPrefab(AssetDatabase.GetAssetPath(asset));
    }

    static bool IsObj(UnityEngine.Object asset) =>
        AssetDatabase.GetAssetPath(asset).EndsWith(".obj", StringComparison.OrdinalIgnoreCase);

    /// Returns the path of the prefab. Also callable from build scripts.
    public static string CreateLodPrefab(string objPath) {
        var stem = Path.ChangeExtension(objPath, null);
        Run("lod", Path.GetFullPath(objPath), "--ratios", string.Join(",", Ratios),
            "--prefix", Path.GetFullPath(stem), "--ext", ".obj");
        var levels = Ratios.Select((_, i) => $"{stem}_lod{i}.obj").ToArray();
        // The reductions keep the material names but not the reference to the .mtl file.
        var library = File.ReadLines(objPath).FirstOrDefault(line => line.StartsWith("mtllib "));
        if (library != null) {
            foreach (var level in levels) File.WriteAllText(level, library + "\n" + File.ReadAllText(level));
        }
        AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
        foreach (var level in levels) {  // same scale, normals and material assignments as the original
            var importer = AssetImporter.GetAtPath(level);
            EditorUtility.CopySerialized(AssetImporter.GetAtPath(objPath), importer);
            importer.SaveAndReimport();
        }

        var root = new GameObject(Path.GetFileName(stem));
        try {
            var paths = new[] { objPath }.Concat(levels).ToArray();
            var lods = new LOD[paths.Length];
            for (var i = 0; i < paths.Length; i++) {
                var model = AssetDatabase.LoadAssetAtPath<GameObject>(paths[i]);
                var level = (GameObject)PrefabUtility.InstantiatePrefab(model, root.transform);
                level.name = $"LOD{i}";
                lods[i] = new LOD(ScreenHeights[i], level.GetComponentsInChildren<Renderer>());
            }
            var group = root.AddComponent<LODGroup>();
            group.SetLODs(lods);
            group.RecalculateBounds();
            var prefabPath = stem + "_LODs.prefab";
            PrefabUtility.SaveAsPrefabAsset(root, prefabPath);
            return prefabPath;
        } finally {
            UnityEngine.Object.DestroyImmediate(root);
        }
    }

    static void Run(params string[] arguments) {
        var executable = Environment.GetEnvironmentVariable("OPTIMA") ?? EditorPrefs.GetString(PathKey, "optima");
        var start = new ProcessStartInfo(executable) {
            UseShellExecute = false, RedirectStandardError = true, CreateNoWindow = true
        };
        foreach (var argument in arguments) start.ArgumentList.Add(argument);
        using (var process = Process.Start(start)) {
            var errors = process.StandardError.ReadToEnd();
            process.WaitForExit();
            if (process.ExitCode != 0) throw new InvalidOperationException("optima: " + errors.Trim());
        }
    }
}
