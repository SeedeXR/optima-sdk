// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE.md).
//
// Create LODs and Reduce for selected GameObjects. Each mesh goes to the optima CLI as OBJ and comes back as a new
// Mesh asset; the originals are only read. The CLI runs as a separate process while the editor keeps running, with a
// cancelable progress bar. Call the async methods from the main thread.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Seedexr.Optima {

public sealed class OptimaException : Exception {
    public OptimaException(string message) : base(message) {}
}

public static class OptimaTools {
    /// True while a menu command runs.
    public static bool Busy { get; private set; }

    /// The executable: OPTIMA, then Project Settings > optima, then PATH and the usual install folders.
    public static string FindExecutable() {
        var env = Environment.GetEnvironmentVariable("OPTIMA");
        if (!string.IsNullOrEmpty(env))
            return File.Exists(env) ? env : throw new OptimaException($"The OPTIMA environment variable names {env}, which does not exist.");
        var configured = OptimaSettings.instance.executable;
        if (!string.IsNullOrEmpty(configured))
            return File.Exists(configured) ? configured
                : throw new OptimaException($"The executable in Project Settings > optima does not exist: {configured}");
        var name = Application.platform == RuntimePlatform.WindowsEditor ? "optima.exe" : "optima";
        var home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        var programs = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
        var usual = new[] { "/usr/local/bin", "/opt/homebrew/bin", Path.Combine(home, ".local", "bin"), @"C:\optima\bin",
                            Path.Combine(programs, "optima", "bin") };
        var path = (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator);
        foreach (var dir in path.Concat(usual).Where(d => d != "")) {
            var candidate = Path.Combine(dir, name);
            if (File.Exists(candidate)) return candidate;
        }
        throw new OptimaException($"{name} was not found on PATH or in {string.Join(", ", usual)}. Install optima, " +
                                  "then set its path in Project Settings > optima or in the OPTIMA environment variable.");
    }

    /// A new GameObject, saved as a prefab next to the model, with an LODGroup: the original meshes, then one
    /// reduction for each ratio in the settings.
    public static async Task<GameObject> CreateLodsAsync(GameObject source, CancellationToken token = default) {
        var settings = OptimaSettings.instance;
        var problem = settings.Problem();
        if (problem != null) throw new OptimaException("Project Settings > optima: " + problem);
        var ratios = settings.lodRatios.ToArray();
        var heights = settings.screenHeights.ToArray();
        var levels = await ReduceAll(source, ratios, k => "_LOD" + (k + 1), token);

        var folder = OutputFolder(source);
        var assetPath = AssetDatabase.GenerateUniqueAssetPath($"{folder}/{source.name}_LODs.asset");
        var persisted = new Dictionary<Object, Object>();
        Save(levels.Values.SelectMany(l => l), assetPath);
        var root = new GameObject(source.name + "_LODs");
        root.transform.SetParent(SceneParent(source), false);
        CopyTransform(source.transform, root.transform);
        var lods = new LOD[ratios.Length + 1];
        for (var level = 0; level < lods.Length; level++) {
            var copy = CopyRenderers(source.transform, root.transform,
                                     m => level == 0 ? Persist(m, assetPath, persisted) : levels[m][level - 1]);
            copy.name = "LOD" + level;
            copy.localPosition = Vector3.zero;
            copy.localRotation = Quaternion.identity;
            copy.localScale = Vector3.one;
            var renderers = copy.GetComponentsInChildren<Renderer>();
            foreach (var r in renderers) r.sharedMaterials = r.sharedMaterials.Select(m => Persist(m, assetPath, persisted)).ToArray();
            lods[level] = new LOD(heights[level], renderers);
        }
        var group = root.AddComponent<LODGroup>();
        group.SetLODs(lods);
        group.RecalculateBounds();
        AssetDatabase.SaveAssets();
        var prefabPath = AssetDatabase.GenerateUniqueAssetPath($"{folder}/{source.name}_LODs.prefab");
        PrefabUtility.SaveAsPrefabAssetAndConnect(root, prefabPath, InteractionMode.AutomatedAction);
        Undo.RegisterCreatedObjectUndo(root, "Create LODs");
        Debug.Log($"optima: created {prefabPath} with {lods.Length} levels.", root);
        return root;
    }

    /// A reduced copy of the source next to it, with new Mesh assets that keep the share of triangles in the settings.
    public static async Task<GameObject> ReduceAsync(GameObject source, CancellationToken token = default) {
        var settings = OptimaSettings.instance;
        var problem = settings.Problem();
        if (problem != null) throw new OptimaException("Project Settings > optima: " + problem);
        var reduced = await ReduceAll(source, new[] { settings.reduceRatio }, _ => "_reduced", token);
        var assetPath = AssetDatabase.GenerateUniqueAssetPath($"{OutputFolder(source)}/{source.name}_reduced.asset");
        Save(reduced.Values.Select(l => l[0]), assetPath);
        AssetDatabase.SaveAssets();
        var copy = CopyRenderers(source.transform, SceneParent(source), m => reduced[m][0]);
        copy.name = source.name + "_reduced";
        Undo.RegisterCreatedObjectUndo(copy.gameObject, "Reduce");
        Debug.Log($"optima: created {copy.name} with meshes in {assetPath}.", copy);
        return copy.gameObject;
    }

    // Every mesh under the source, reduced to each ratio: one optima process per mesh, all run before anything is
    // read back, so a cancel leaves nothing behind.
    static async Task<Dictionary<Mesh, Mesh[]>> ReduceAll(GameObject source, float[] ratios, Func<int, string> suffix,
                                                          CancellationToken token) {
        var meshes = source.GetComponentsInChildren<MeshFilter>(true).Select(f => f.sharedMesh).Where(m => m != null)
                           .Distinct().ToArray();
        if (meshes.Length == 0) throw new OptimaException($"{source.name} has no MeshFilter with a mesh.");
        var exe = FindExecutable();
        var dir = Path.Combine(Path.GetTempPath(), "optima-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(dir);
        try {
            var arguments = string.Join(",", ratios.Select(r => r.ToString("0.#####", System.Globalization.CultureInfo.InvariantCulture)));
            for (var i = 0; i < meshes.Length; i++) {
                var input = Path.Combine(dir, i + ".obj");
                ObjMesh.Write(meshes[i], input);
                var log = await Run(exe, $"optima: {source.name}", $"{meshes[i].name} ({i + 1} of {meshes.Length})",
                                    (float)i / meshes.Length, token,
                                    "lod", input, "--ratios", arguments, "--prefix", Path.Combine(dir, i.ToString()), "--ext", ".obj");
                Debug.Log($"optima: {meshes[i].name}\n{log}");
            }
            var result = new Dictionary<Mesh, Mesh[]>();
            for (var i = 0; i < meshes.Length; i++) {
                result[meshes[i]] = ratios.Select((_, k) => ObjMesh.Read(Path.Combine(dir, $"{i}_lod{k}.obj"), meshes[i],
                                                                         meshes[i].name + suffix(k))).ToArray();
            }
            return result;
        } finally {
            Directory.Delete(dir, true);
        }
    }

    // Runs optima without blocking the editor. Returns what it printed; throws when it fails or is canceled.
    static async Task<string> Run(string exe, string title, string info, float progress, CancellationToken token,
                                  params string[] arguments) {
        var start = new ProcessStartInfo(exe) {
            UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true, CreateNoWindow = true
        };
        foreach (var a in arguments) start.ArgumentList.Add(a);
        var output = new StringBuilder();
        using (var process = new Process { StartInfo = start }) {
            DataReceivedEventHandler collect = (_, e) => { if (e.Data != null) lock (output) output.AppendLine(e.Data); };
            process.OutputDataReceived += collect;
            process.ErrorDataReceived += collect;
            try {
                process.Start();
            } catch (Win32Exception e) {
                throw new OptimaException($"Cannot start {exe}: {e.Message}");
            }
            process.BeginOutputReadLine();
            process.BeginErrorReadLine();
            var clock = Stopwatch.StartNew();
            try {
                while (!process.HasExited) {
                    var cancel = EditorUtility.DisplayCancelableProgressBar(title, $"{info}, {clock.Elapsed.TotalSeconds:0} s", progress);
                    if (cancel || token.IsCancellationRequested) throw new OperationCanceledException();
                    await Task.Delay(50);
                }
                process.WaitForExit();  // the rest of the output
            } finally {
                EditorUtility.ClearProgressBar();
                try { process.Kill(); } catch (InvalidOperationException) {}  // already ended
            }
            lock (output) {
                if (process.ExitCode != 0)
                    throw new OptimaException($"optima {arguments[0]} failed with exit code {process.ExitCode}:\n{output.ToString().Trim()}");
                return output.ToString().Trim();
            }
        }
    }

    static string OutputFolder(GameObject source) {
        var mesh = source.GetComponentsInChildren<MeshFilter>(true).Select(f => f.sharedMesh).First(m => m != null);
        var path = AssetDatabase.GetAssetPath(mesh);
        if (path.StartsWith("Assets/")) return Path.GetDirectoryName(path).Replace('\\', '/');
        if (!AssetDatabase.IsValidFolder("Assets/Optima")) AssetDatabase.CreateFolder("Assets", "Optima");
        return "Assets/Optima";
    }

    // All meshes in one asset file: the first is the main asset.
    static void Save(IEnumerable<Mesh> meshes, string path) {
        var first = true;
        foreach (var m in meshes) {
            if (first) AssetDatabase.CreateAsset(m, path);
            else AssetDatabase.AddObjectToAsset(m, path);
            first = false;
        }
    }

    // A prefab can only refer to assets: objects that exist only in the scene are copied into the asset file.
    static T Persist<T>(T obj, string path, Dictionary<Object, Object> copies) where T : Object {
        if (obj == null || EditorUtility.IsPersistent(obj)) return obj;
        if (!copies.TryGetValue(obj, out var copy)) {
            copies[obj] = copy = Object.Instantiate(obj);
            copy.name = obj.name;
            AssetDatabase.AddObjectToAsset(copy, path);
        }
        return (T)copy;
    }

    // New objects go next to the source in the scene; for a model in the Project window, at the top of the scene.
    static Transform SceneParent(GameObject source) => EditorUtility.IsPersistent(source) ? null : source.transform.parent;

    static void CopyTransform(Transform from, Transform to) {
        to.localPosition = from.localPosition;
        to.localRotation = from.localRotation;
        to.localScale = from.localScale;
    }

    // The hierarchy under from, with only transforms, mesh filters and renderers; meshes are replaced by mesh(m).
    static Transform CopyRenderers(Transform from, Transform parent, Func<Mesh, Mesh> mesh) {
        var to = new GameObject(from.name).transform;
        to.SetParent(parent, false);
        CopyTransform(from, to);
        to.gameObject.layer = from.gameObject.layer;
        if (from.TryGetComponent<MeshFilter>(out var filter) && filter.sharedMesh != null) {
            to.gameObject.AddComponent<MeshFilter>().sharedMesh = mesh(filter.sharedMesh);
            if (from.TryGetComponent<MeshRenderer>(out var renderer)) EditorUtility.CopySerialized(renderer, to.gameObject.AddComponent<MeshRenderer>());
        }
        foreach (Transform child in from) CopyRenderers(child, to, mesh);
        return to;
    }

    // ---------------------------------------------------------------- menus

    const string GameObjectLods = "GameObject/optima/Create LODs", GameObjectReduce = "GameObject/optima/Reduce";
    const string AssetsLods = "Assets/optima/Create LODs", AssetsReduce = "Assets/optima/Reduce";

    [MenuItem(GameObjectLods, true), MenuItem(GameObjectReduce, true), MenuItem(AssetsLods, true), MenuItem(AssetsReduce, true)]
    static bool CanRun() => !Busy && Selection.gameObjects.Any(HasMesh);

    [MenuItem(GameObjectLods, false, 30), MenuItem(AssetsLods, false, 30)]
    static void CreateLodsMenu() => RunForSelection(CreateLodsAsync);

    [MenuItem(GameObjectReduce, false, 31), MenuItem(AssetsReduce, false, 31)]
    static void ReduceMenu() => RunForSelection(ReduceAsync);

    static bool HasMesh(GameObject g) => g.GetComponentsInChildren<MeshFilter>(true).Any(f => f.sharedMesh != null);

    // async void is right for a menu command: every exception ends here as a message.
    static async void RunForSelection(Func<GameObject, CancellationToken, Task<GameObject>> job) {
        if (Busy) return;
        Busy = true;
        EditorApplication.LockReloadAssemblies();
        var created = new List<Object>();
        try {
            foreach (var g in Selection.gameObjects.Where(HasMesh).ToArray()) created.Add(await job(g, CancellationToken.None));
        } catch (OperationCanceledException) {
            Debug.Log("optima: canceled.");
        } catch (Exception e) {
            var message = e is OptimaException ? e.Message : e.ToString();
            Debug.LogError("optima: " + message);
            if (!Application.isBatchMode) EditorUtility.DisplayDialog("optima", message, "OK");
        } finally {
            EditorApplication.UnlockReloadAssemblies();
            Busy = false;
        }
        if (created.Count > 0) Selection.objects = created.ToArray();
    }
}

}
