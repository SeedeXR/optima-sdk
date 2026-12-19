// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE.md).
//
// Create LODs and Reduce for selected GameObjects. Each mesh goes to the optima CLI as OBJ and comes back as a new
// Mesh asset; the originals are only read. The CLI runs as a separate process while the editor keeps running, with a
// cancelable progress bar. Script reloads wait until a run ends; quitting the editor ends it. Call the async methods
// from the main thread.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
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

[InitializeOnLoad]
public static class OptimaTools {
    /// True while a menu command runs.
    public static bool Busy { get; private set; }

    // What runs now, to end it if the editor quits or reloads scripts anyway.
    static readonly HashSet<Process> Processes = new HashSet<Process>();
    static readonly HashSet<string> Folders = new HashSet<string>();

    static OptimaTools() {
        EditorApplication.quitting += StopAll;
        AssemblyReloadEvents.beforeAssemblyReload += StopAll;
    }

    // Also called by the tests.
    static void StopAll() {
        foreach (var p in Processes.ToArray()) Kill(p);
        foreach (var d in Folders.ToArray()) Delete(d);
        Processes.Clear();
        Folders.Clear();
    }

    /// The executable: OPTIMA, then Project Settings > optima, then PATH and the usual install folders.
    public static string FindExecutable() {
        var env = Environment.GetEnvironmentVariable("OPTIMA");
        if (!string.IsNullOrEmpty(env))
            return File.Exists(env) ? env : throw new OptimaException($"The OPTIMA environment variable names {env}, which does not exist.");
        var configured = OptimaUserSettings.instance.executable;
        if (!string.IsNullOrEmpty(configured))
            return File.Exists(configured) ? configured
                : throw new OptimaException($"The executable in Project Settings > optima does not exist: {configured}");
        var name = Application.platform == RuntimePlatform.WindowsEditor ? "optima.exe" : "optima";
        var home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        var usual = new[] { "/usr/local/bin", "/opt/homebrew/bin", Path.Combine(home, ".local", "bin"), @"C:\optima\bin" };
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
        var heights = OptimaSettings.instance.screenHeights.ToArray();
        var levels = await ReduceAll(source, true, token);
        var count = levels.Values.First().Length + 1;

        var folder = OutputFolder(source);
        var name = FileName(source.name);
        var assetPath = AssetDatabase.GenerateUniqueAssetPath($"{folder}/{name}_LODs.asset");
        AssetDatabase.CreateAsset(ScriptableObject.CreateInstance<OptimaMeshes>(), assetPath);
        foreach (var m in levels.Values.SelectMany(l => l)) AssetDatabase.AddObjectToAsset(m, assetPath);
        var persisted = new Dictionary<Object, Object>();
        var root = new GameObject(source.name + "_LODs");
        root.transform.SetParent(SceneParent(source), false);
        CopyTransform(source.transform, root.transform);
        var lods = new LOD[count];
        for (var level = 0; level < count; level++) {
            var copy = CopyRenderers(source.transform, root.transform,
                                     m => level == 0 ? Persist(m, assetPath, persisted) : levels[m][level - 1]);
            copy.name = "LOD" + level;
            copy.gameObject.SetActive(true);
            copy.localPosition = Vector3.zero;
            copy.localRotation = Quaternion.identity;
            copy.localScale = Vector3.one;
            // Inactive renderers are listed too: they draw nothing now, and if turned on they switch with their level.
            var renderers = copy.GetComponentsInChildren<Renderer>(true);
            foreach (var r in renderers) r.sharedMaterials = r.sharedMaterials.Select(m => Persist(m, assetPath, persisted)).ToArray();
            lods[level] = new LOD(heights[level], renderers);
        }
        var group = root.AddComponent<LODGroup>();
        group.SetLODs(lods);
        group.RecalculateBounds();
        root.SetActive(source.activeSelf);
        AssetDatabase.SaveAssets();
        var prefabPath = AssetDatabase.GenerateUniqueAssetPath($"{folder}/{name}_LODs.prefab");
        PrefabUtility.SaveAsPrefabAssetAndConnect(root, prefabPath, InteractionMode.AutomatedAction);
        Undo.RegisterCreatedObjectUndo(root, "Create LODs");
        Debug.Log($"optima: created {prefabPath} with {count} levels.", root);
        return root;
    }

    /// A reduced copy of the source next to it, with new Mesh assets that keep the share of triangles in the settings.
    public static async Task<GameObject> ReduceAsync(GameObject source, CancellationToken token = default) {
        var reduced = await ReduceAll(source, false, token);
        var assetPath = AssetDatabase.GenerateUniqueAssetPath($"{OutputFolder(source)}/{FileName(source.name)}_reduced.asset");
        AssetDatabase.CreateAsset(ScriptableObject.CreateInstance<OptimaMeshes>(), assetPath);
        foreach (var m in reduced.Values) AssetDatabase.AddObjectToAsset(m[0], assetPath);
        AssetDatabase.SaveAssets();
        var copy = CopyRenderers(source.transform, SceneParent(source), m => reduced[m][0]);
        copy.name = source.name + "_reduced";
        Undo.RegisterCreatedObjectUndo(copy.gameObject, "Reduce");
        Debug.Log($"optima: created {copy.name} with meshes in {assetPath}.", copy);
        return copy.gameObject;
    }

    // Every mesh under the source, reduced to each LOD ratio (lods) or to the Reduce ratio: one optima process per
    // mesh, all run before anything is read back, so a cancel leaves nothing of this object behind.
    static async Task<Dictionary<Mesh, Mesh[]>> ReduceAll(GameObject source, bool lods, CancellationToken token) {
        var settings = OptimaSettings.instance;
        var problem = settings.Problem(lods);
        if (problem != null) throw new OptimaException("Project Settings > optima: " + problem);
        var ratios = lods ? settings.lodRatios.ToArray() : new[] { settings.reduceRatio };
        var meshes = source.GetComponentsInChildren<MeshFilter>(true).Select(f => f.sharedMesh).Where(m => m != null)
                           .Distinct().ToArray();
        var name = source.name;
        if (meshes.Length == 0) throw new OptimaException($"{name} has no MeshFilter with a mesh.");
        var exe = FindExecutable();
        var dir = Path.Combine(Path.GetTempPath(), "optima-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(dir);
        Folders.Add(dir);
        EditorApplication.LockReloadAssemblies();  // a reload would lose this method half-way
        try {
            var list = string.Join(",", ratios.Select(r => r.ToString("G9", CultureInfo.InvariantCulture)));
            var logs = new string[meshes.Length];
            for (var i = 0; i < meshes.Length; i++) {
                var input = Path.Combine(dir, i + ".obj");
                ObjMesh.Write(meshes[i], input);
                logs[i] = await Run(exe, $"optima: {name}", $"{meshes[i].name} ({i + 1} of {meshes.Length})",
                                    (float)i / meshes.Length, token,
                                    "lod", input, "--ratios", list, "--prefix", Path.Combine(dir, i.ToString()), "--ext", ".obj");
                Debug.Log($"optima: {meshes[i].name}\n{logs[i]}");
                if (source == null || meshes.Any(m => m == null)) throw new OptimaException($"{name} was deleted while optima ran.");
            }
            var result = new Dictionary<Mesh, Mesh[]>();
            for (var i = 0; i < meshes.Length; i++) {
                result[meshes[i]] = new Mesh[ratios.Length];
                for (var k = 0; k < ratios.Length; k++) {
                    var file = Path.Combine(dir, $"{i}_lod{k}.obj");
                    if (!File.Exists(file)) throw new OptimaException($"optima wrote no result for {meshes[i].name}. It printed:\n{logs[i]}");
                    try {
                        result[meshes[i]][k] = ObjMesh.Read(file, meshes[i], meshes[i].name + (lods ? "_LOD" + (k + 1) : "_reduced"));
                    } catch (Exception e) when (e is FormatException || e is IndexOutOfRangeException || e is ArgumentException) {
                        throw new OptimaException($"Cannot read what optima wrote for {meshes[i].name}: {e.Message}");
                    }
                }
            }
            return result;
        } finally {
            EditorApplication.UnlockReloadAssemblies();
            Folders.Remove(dir);
            Delete(dir);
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
            Processes.Add(process);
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
                Kill(process);
                Processes.Remove(process);
            }
            lock (output) {
                if (process.ExitCode != 0)
                    throw new OptimaException($"optima {arguments[0]} failed with exit code {process.ExitCode}:\n{output.ToString().Trim()}");
                return output.ToString().Trim();
            }
        }
    }

    // Ends the process and everything it started, such as optima under a wrapper script: TERM, then KILL for what is
    // left after a second. Unity's runtime has no Process.Kill(true), so the system tools do it.
    static void Kill(Process process) {
        try {
            if (process.HasExited) return;
            if (Application.platform == RuntimePlatform.WindowsEditor) {
                Tool("taskkill", $"/T /F /PID {process.Id}");
            } else {
                var all = Descendants(process.Id).Prepend(process.Id).ToArray();  // before they lose their parent
                Tool("/bin/kill", "-TERM " + string.Join(" ", all));
                process.WaitForExit(1000);
                // KILL what still runs, with children started in the meantime; not pids that ended and may be reused
                var left = Pids(Tool("/bin/ps", "-o pid= -p " + string.Join(",", all)))
                    .SelectMany(p => Descendants(p).Prepend(p)).Distinct().ToArray();
                if (left.Length > 0) Tool("/bin/kill", "-KILL " + string.Join(" ", left));
            }
            if (!process.HasExited) process.Kill();
            process.WaitForExit(5000);  // Windows keeps the files open until it has ended
        } catch (Exception e) when (e is InvalidOperationException || e is Win32Exception) {
            // it ended by itself in between, or a system tool is missing and only the process itself ends
            try { if (!process.HasExited) process.Kill(); } catch (InvalidOperationException) {}
        }
    }

    static IEnumerable<int> Descendants(int pid) =>
        Pids(Tool("/usr/bin/pgrep", $"-P {pid}")).SelectMany(child => Descendants(child).Prepend(child)).ToArray();

    static IEnumerable<int> Pids(string text) => text.Split((char[])null, StringSplitOptions.RemoveEmptyEntries).Select(int.Parse);

    // Runs a system tool and returns what it printed.
    static string Tool(string exe, string arguments) {
        using (var tool = Process.Start(new ProcessStartInfo(exe, arguments) {
                   UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true
               })) {
            var output = tool.StandardOutput.ReadToEnd();
            tool.WaitForExit(5000);
            return output;
        }
    }

    static void Delete(string dir) {
        try {
            if (Directory.Exists(dir)) Directory.Delete(dir, true);
        } catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) {
            Debug.LogWarning($"optima: could not delete {dir}: {e.Message}");
        }
    }

    static string OutputFolder(GameObject source) {
        var mesh = source.GetComponentsInChildren<MeshFilter>(true).Select(f => f.sharedMesh).First(m => m != null);
        var path = AssetDatabase.GetAssetPath(mesh);
        if (path.StartsWith("Assets/")) return Path.GetDirectoryName(path).Replace('\\', '/');
        if (!AssetDatabase.IsValidFolder("Assets/Optima")) AssetDatabase.CreateFolder("Assets", "Optima");
        return "Assets/Optima";
    }

    // A GameObject name as a file name on every system.
    static string FileName(string name) {
        var bad = Path.GetInvalidFileNameChars().Concat(new[] { '/', '\\', ':', '*', '?', '"', '<', '>', '|' }).ToArray();
        var clean = new string(name.Select(c => bad.Contains(c) ? '_' : c).ToArray()).Trim(' ', '.');
        return clean == "" ? "Model" : clean;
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
    // Active state, tag, layer and static flags are kept.
    static Transform CopyRenderers(Transform from, Transform parent, Func<Mesh, Mesh> mesh) {
        var source = from.gameObject;
        var to = new GameObject(from.name) { tag = source.tag, layer = source.layer };
        to.SetActive(source.activeSelf);
        GameObjectUtility.SetStaticEditorFlags(to, GameObjectUtility.GetStaticEditorFlags(source));
        to.transform.SetParent(parent, false);
        CopyTransform(from, to.transform);
        if (from.TryGetComponent<MeshFilter>(out var filter) && filter.sharedMesh != null) {
            to.AddComponent<MeshFilter>().sharedMesh = mesh(filter.sharedMesh);
            if (from.TryGetComponent<MeshRenderer>(out var renderer)) EditorUtility.CopySerialized(renderer, to.AddComponent<MeshRenderer>());
        }
        foreach (Transform child in from) CopyRenderers(child, to.transform, mesh);
        return to.transform;
    }

    // ---------------------------------------------------------------- menus

    const string GameObjectLods = "GameObject/optima/Create LODs", GameObjectReduce = "GameObject/optima/Reduce";
    const string AssetsLods = "Assets/optima/Create LODs", AssetsReduce = "Assets/optima/Reduce";

    [MenuItem(GameObjectLods, true), MenuItem(GameObjectReduce, true), MenuItem(AssetsLods, true), MenuItem(AssetsReduce, true)]
    static bool CanRun() => !Busy && Selected().Any();

    [MenuItem(GameObjectLods, false, 30), MenuItem(AssetsLods, false, 30)]
    static void CreateLodsMenu() => RunForSelection(CreateLodsAsync);

    [MenuItem(GameObjectReduce, false, 31), MenuItem(AssetsReduce, false, 31)]
    static void ReduceMenu() => RunForSelection(ReduceAsync);

    // Selected objects with a mesh, without those inside another selected object.
    static GameObject[] Selected() {
        var all = Selection.gameObjects;
        return all.Where(g => !all.Any(p => p != g && g.transform.IsChildOf(p.transform)))
                  .Where(g => g.GetComponentsInChildren<MeshFilter>(true).Any(f => f.sharedMesh != null)).ToArray();
    }

    // async void is right for a menu command: every exception ends here as a message. On cancel or failure the
    // objects finished before are kept.
    static async void RunForSelection(Func<GameObject, CancellationToken, Task<GameObject>> job) {
        if (Busy) return;
        Busy = true;
        var created = new List<Object>();
        try {
            foreach (var g in Selected()) created.Add(await job(g, CancellationToken.None));
        } catch (OperationCanceledException) {
            Debug.Log("optima: canceled.");
        } catch (Exception e) {
            Debug.LogError("optima: " + (e is OptimaException ? e.Message : e.ToString()));
            if (!Application.isBatchMode) EditorUtility.DisplayDialog("optima", e.Message, "OK");
        } finally {
            Busy = false;
        }
        if (created.Count > 0) Selection.objects = created.ToArray();
    }
}

}
