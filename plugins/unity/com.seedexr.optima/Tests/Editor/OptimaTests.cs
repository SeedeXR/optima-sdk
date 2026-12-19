// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE.md).
//
// EditMode tests. They need the OPTIMA environment variable set to the optima executable (plugins/unity/tests/run.sh
// sets it). Every test removes what it created and nothing else: results of the package in Assets/Optima stay.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.TestTools;
using Object = UnityEngine.Object;

namespace Seedexr.Optima.Tests {

public class OptimaTests {
    string folder, savedEnv, savedPath, savedExecutable;
    float[] savedRatios, savedHeights;
    float savedReduce;
    GameObject sphere;
    GameObject[] sceneBefore;
    string[] outputsBefore;
    bool outputFolderExisted;
    readonly List<string> scripts = new List<string>();
    Material[] materials;

    [SetUp]
    public void SetUp() {
        savedEnv = Environment.GetEnvironmentVariable("OPTIMA");
        Assert.IsTrue(File.Exists(savedEnv), "Set OPTIMA to the optima executable.");
        savedPath = Environment.GetEnvironmentVariable("PATH");
        var s = OptimaSettings.instance;
        (savedRatios, savedHeights, savedReduce) = (s.lodRatios, s.screenHeights, s.reduceRatio);
        savedExecutable = OptimaUserSettings.instance.executable;
        folder = AssetDatabase.GUIDToAssetPath(AssetDatabase.CreateFolder("Assets", "OptimaTests_" + Guid.NewGuid().ToString("N")));
        outputsBefore = Outputs();
        outputFolderExisted = AssetDatabase.IsValidFolder("Assets/Optima");
        materials = new[] { Color.red, Color.blue }.Select((c, i) => {
            var m = new Material(Shader.Find("Standard")) { color = c, name = "m" + i };
            AssetDatabase.CreateAsset(m, $"{folder}/m{i}.mat");
            return m;
        }).ToArray();
        sceneBefore = SceneRoots();
        sphere = Sphere(64, 32, materials);
    }

    [TearDown]
    public void TearDown() {
        Environment.SetEnvironmentVariable("OPTIMA", savedEnv);
        Environment.SetEnvironmentVariable("PATH", savedPath);
        var s = OptimaSettings.instance;
        (s.lodRatios, s.screenHeights, s.reduceRatio) = (savedRatios, savedHeights, savedReduce);
        OptimaUserSettings.instance.executable = savedExecutable;
        foreach (var g in SceneRoots().Except(sceneBefore)) Object.DestroyImmediate(g);
        AssetDatabase.DeleteAsset(folder);
        foreach (var path in Outputs().Except(outputsBefore)) AssetDatabase.DeleteAsset(path);
        if (!outputFolderExisted) AssetDatabase.DeleteAsset("Assets/Optima");
        foreach (var script in scripts) File.Delete(script);
    }

    // The package compiled (or this would not run) and registered its menu items in both places.
    [Test]
    public void MenuItemsExist() {
        foreach (var root in new[] { "GameObject", "Assets" }) {
            var items = Unsupported.GetSubmenus(root);
            Assert.Contains(root + "/optima/Create LODs", items);
            Assert.Contains(root + "/optima/Reduce", items);
        }
    }

    // Without OPTIMA or a configured path, the executable is found on PATH.
    [Test]
    public void FindsExecutableOnPath() {
        Environment.SetEnvironmentVariable("OPTIMA", null);
        OptimaUserSettings.instance.executable = "";
        Environment.SetEnvironmentVariable("PATH", Path.GetDirectoryName(savedEnv));
        Assert.AreEqual(Path.GetFullPath(savedEnv), Path.GetFullPath(OptimaTools.FindExecutable()));
    }

    // The path of the executable is saved for this user in UserSettings, not in the shared ProjectSettings, and can be
    // read back from the file, as after a restart of the editor.
    [Test]
    public void ExecutablePathStaysWithTheUser() {
        OptimaUserSettings.instance.executable = "/somewhere/optima";
        OptimaUserSettings.instance.Save();
        OptimaSettings.instance.Save();
        try {
            StringAssert.Contains("/somewhere/optima", File.ReadAllText("UserSettings/OptimaSettings.asset"));
            StringAssert.DoesNotContain("/somewhere/optima", File.ReadAllText("ProjectSettings/OptimaSettings.asset"));
            StringAssert.DoesNotContain("m_Script: {fileID: 0}", File.ReadAllText("UserSettings/OptimaSettings.asset"));
            var script = AssetDatabase.GetAssetPath(MonoScript.FromScriptableObject(OptimaUserSettings.instance));
            StringAssert.Contains("guid: " + AssetDatabase.AssetPathToGUID(script), File.ReadAllText("UserSettings/OptimaSettings.asset"),
                                  "the file names its script, so the next session can load it");
        } finally {
            OptimaUserSettings.instance.executable = savedExecutable;
            OptimaUserSettings.instance.Save();
        }
    }

    // A wrong path gives a clear message, from the API and as a console error from the menu, and creates nothing.
    [UnityTest]
    public IEnumerator MissingExecutableIsReported() {
        Environment.SetEnvironmentVariable("OPTIMA", null);
        OptimaUserSettings.instance.executable = "/nonexistent/optima";
        var task = OptimaTools.CreateLodsAsync(sphere);
        yield return Wait(task);
        Assert.AreEqual("The executable in Project Settings > optima does not exist: /nonexistent/optima", Error(task));

        Environment.SetEnvironmentVariable("OPTIMA", "/nonexistent/optima");
        LogAssert.Expect(LogType.Error, new Regex("OPTIMA environment variable names /nonexistent/optima"));
        Selection.activeGameObject = sphere;
        Assert.IsTrue(EditorApplication.ExecuteMenuItem("GameObject/optima/Reduce"));
        while (OptimaTools.Busy) yield return null;
        CollectionAssert.AreEqual(outputsBefore, Outputs());
        Assert.AreEqual(1, Object.FindObjectsByType<MeshFilter>().Length);
    }

    // Cancel ends the process at once and leaves no assets.
    [UnityTest]
    public IEnumerator CancelStopsTheProcess() {
        var pid = Path.Combine(Path.GetTempPath(), "optima-pid-" + Guid.NewGuid().ToString("N"));
        Environment.SetEnvironmentVariable("OPTIMA", Script($"echo $$ > '{pid}'\nexec sleep 60"));
        scripts.Add(pid);
        using (var cancel = new CancellationTokenSource()) {
            var task = OptimaTools.ReduceAsync(sphere, cancel.Token);
            while (!File.Exists(pid) || File.ReadAllText(pid) == "") yield return null;
            Assert.IsTrue(Alive(File.ReadAllText(pid)));
            cancel.Cancel();
            yield return Wait(task);
            Assert.IsTrue(task.IsCanceled);
        }
        Assert.IsFalse(Alive(File.ReadAllText(pid)), "the process has ended");
        CollectionAssert.AreEqual(outputsBefore, Outputs());
    }

    // A wrapper script that starts optima through another shell, which ignores TERM: cancel ends the grandchild too.
    [UnityTest]
    public IEnumerator CancelStopsChildProcesses() {
        var pid = Path.Combine(Path.GetTempPath(), "optima-pid-" + Guid.NewGuid().ToString("N"));
        Environment.SetEnvironmentVariable("OPTIMA", Script($"sh -c \"trap '' TERM; sleep 60 & echo \\$! > '{pid}'; wait\" &\nwait"));
        scripts.Add(pid);
        using (var cancel = new CancellationTokenSource()) {
            var task = OptimaTools.ReduceAsync(sphere, cancel.Token);
            while (!File.Exists(pid) || File.ReadAllText(pid) == "") yield return null;
            cancel.Cancel();
            yield return Wait(task);
        }
        var clock = Stopwatch.StartNew();
        while (Alive(File.ReadAllText(pid)) && clock.ElapsedMilliseconds < 2000) yield return null;
        Assert.IsFalse(Alive(File.ReadAllText(pid)), "the grandchild has ended");
    }

    // StopAll runs when the editor quits and before scripts reload. (The reload lock in ReduceAll has no test: the test
    // runner holds its own lock, so EditorApplication.CanReloadAssemblies is false during every test.)
    [Test]
    public void StopAllIsSubscribed() {
        foreach (var (type, field) in new[] { (typeof(EditorApplication), "m_QuittingEvent"),
                                              (typeof(AssemblyReloadEvents), "m_BeforeAssemblyReloadEvent") }) {
            var info = type.GetField(field, BindingFlags.NonPublic | BindingFlags.Static);
            Assert.IsNotNull(info, $"{type.Name}.{field}; static fields: " +
                string.Join(", ", type.GetFields(BindingFlags.NonPublic | BindingFlags.Static).Select(f => f.Name)));
            Assert.IsTrue(Delegates(info.GetValue(null), 8).Any(d => d.Method.DeclaringType == typeof(OptimaTools) && d.Method.Name == "StopAll"),
                          $"StopAll is subscribed to {type.Name}.{field}");
        }
    }

    // What runs when the editor quits or reloads scripts during a run: the process ends and its folder is deleted.
    // StopAllIsSubscribed checks that it runs on quit and reload.
    [UnityTest]
    public IEnumerator StopAllEndsTheProcess() {
        var pid = Path.Combine(Path.GetTempPath(), "optima-pid-" + Guid.NewGuid().ToString("N"));
        Environment.SetEnvironmentVariable("OPTIMA", Script($"echo $$ > '{pid}'\necho \"$2\" >> '{pid}'\nexec sleep 60"));
        scripts.Add(pid);
        var task = OptimaTools.ReduceAsync(sphere);
        while (!File.Exists(pid) || File.ReadAllLines(pid).Length < 2) yield return null;
        var lines = File.ReadAllLines(pid);
        var tempFolder = Path.GetDirectoryName(lines[1]);
        Assert.IsTrue(Directory.Exists(tempFolder));
        typeof(OptimaTools).GetMethod("StopAll", BindingFlags.NonPublic | BindingFlags.Static).Invoke(null, null);
        Assert.IsFalse(Alive(lines[0]), "the process has ended");
        Assert.IsFalse(Directory.Exists(tempFolder), "the folder is gone");
        yield return Wait(task);
        Assert.IsTrue(task.IsFaulted);
    }

    // LODs of a sphere with two submeshes and two materials: the levels, the triangle counts, normals that point
    // outwards with faces that agree, the spherical UVs, and each submesh with its own half and material.
    [UnityTest]
    public IEnumerator CreateLodsKeepsNormalsUvsAndMaterials() {
        var before = Snapshot(sphere);
        var original = sphere.GetComponent<MeshFilter>().sharedMesh;
        var task = OptimaTools.CreateLodsAsync(sphere);
        yield return Wait(task);
        var root = task.Result;

        var group = root.GetComponent<LODGroup>();
        var lods = group.GetLODs();
        var s = OptimaSettings.instance;
        Assert.AreEqual(s.lodRatios.Length + 1, lods.Length);
        Assert.IsTrue(PrefabUtility.IsAnyPrefabInstanceRoot(root));
        var previous = int.MaxValue;
        for (var level = 0; level < lods.Length; level++) {
            Assert.AreEqual(s.screenHeights[level], lods[level].screenRelativeTransitionHeight, 1e-6);
            var renderer = (MeshRenderer)lods[level].renderers.Single();
            Assert.AreEqual(renderer.gameObject, root.transform.GetChild(level).gameObject);
            CollectionAssert.AreEqual(materials, renderer.sharedMaterials);
            var mesh = renderer.GetComponent<MeshFilter>().sharedMesh;
            Assert.IsTrue(EditorUtility.IsPersistent(mesh), "saved as an asset");
            Assert.AreEqual(level == 0 ? "ball" : "ball_LOD" + level, mesh.name);
            var triangles = mesh.triangles.Length / 3;
            Assert.Less(triangles, previous);
            previous = triangles;
            var ratio = level == 0 ? 1 : s.lodRatios[level - 1];
            Assert.AreEqual(ratio, (float)triangles / (original.triangles.Length / 3), 0.02, $"LOD{level} triangles");
            CheckSphere(mesh);
        }
        Assert.AreEqual(before, Snapshot(sphere), "the original is untouched");
        // The meshes keep their names in the saved file.
        var saved = AssetDatabase.LoadAllAssetsAtPath(AssetDatabase.GetAssetPath(lods[1].renderers[0].GetComponent<MeshFilter>().sharedMesh));
        CollectionAssert.IsSubsetOf(new[] { "ball", "ball_LOD1", "ball_LOD2", "ball_LOD3" }, saved.OfType<Mesh>().Select(m => m.name));
    }

    // A hierarchy with two meshes, one used twice, an inactive part and tags and static flags: each level has every
    // renderer at its place, with the same active state, tag, layer and static flags, each mesh is reduced once, and
    // only transforms, mesh filters and renderers are copied. Inactive renderers are in their levels too.
    [UnityTest]
    public IEnumerator CreateLodsOnAHierarchy() {
        var root = new GameObject("Pair");
        var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
        cube.transform.SetParent(root.transform, false);
        cube.transform.localPosition = new Vector3(0, 3, 0);
        cube.tag = "EditorOnly";
        cube.layer = 4;
        GameObjectUtility.SetStaticEditorFlags(cube, StaticEditorFlags.BatchingStatic);
        sphere.transform.SetParent(root.transform, false);
        var twin = Object.Instantiate(sphere, root.transform);
        twin.transform.localPosition = new Vector3(4, 0, 0);
        twin.SetActive(false);
        var task = OptimaTools.CreateLodsAsync(root);
        yield return Wait(task);
        var lods = task.Result.GetComponent<LODGroup>().GetLODs();
        for (var level = 0; level < lods.Length; level++) {
            var copy = task.Result.transform.GetChild(level);
            Assert.AreEqual(3, lods[level].renderers.Length);
            Assert.AreEqual(new Vector3(0, 3, 0), copy.GetChild(0).localPosition);
            Assert.AreEqual(("EditorOnly", 4, StaticEditorFlags.BatchingStatic),
                            (copy.GetChild(0).tag, copy.GetChild(0).gameObject.layer, GameObjectUtility.GetStaticEditorFlags(copy.GetChild(0).gameObject)));
            Assert.AreEqual(new Vector3(4, 0, 0), copy.GetChild(2).localPosition);
            Assert.IsTrue(copy.GetChild(1).gameObject.activeSelf);
            Assert.IsFalse(copy.GetChild(2).gameObject.activeSelf, "inactive stays inactive");
            Assert.AreEqual(copy.GetChild(1).GetComponent<MeshFilter>().sharedMesh, copy.GetChild(2).GetComponent<MeshFilter>().sharedMesh);
            Assert.IsEmpty(copy.GetComponentsInChildren<Collider>(true));
        }
        Assert.IsNotNull(cube.GetComponent<BoxCollider>(), "the original keeps its collider");
    }

    // Reduce makes a new object and mesh asset with the ratio of triangles, and keeps the rest.
    [UnityTest]
    public IEnumerator ReduceMakesANewMesh() {
        var before = Snapshot(sphere);
        OptimaSettings.instance.reduceRatio = 0.3f;
        var task = OptimaTools.ReduceAsync(sphere);
        yield return Wait(task);
        var copy = task.Result;
        Assert.AreNotEqual(sphere, copy);
        Assert.AreEqual(sphere.transform.position, copy.transform.position);
        var mesh = copy.GetComponent<MeshFilter>().sharedMesh;
        Assert.AreEqual("Assets/Optima/Ball_reduced.asset", AssetDatabase.GetAssetPath(mesh));
        Assert.AreEqual("ball_reduced", mesh.name);
        Assert.AreEqual(0.3f, (float)mesh.triangles.Length / sphere.GetComponent<MeshFilter>().sharedMesh.triangles.Length, 0.02);
        CollectionAssert.AreEqual(materials, copy.GetComponent<MeshRenderer>().sharedMaterials);
        CheckSphere(mesh);
        Assert.AreEqual(before, Snapshot(sphere), "the original is untouched");
    }

    // A model that Unity imported, with two materials and Read/Write off: the result goes next to it, keeps the
    // normals, UVs and materials, and the file is not changed.
    [UnityTest]
    public IEnumerator ReduceImportedModel() {
        var model = ImportBall(out var path);
        var bytes = File.ReadAllBytes(path);
        var instance = (GameObject)PrefabUtility.InstantiatePrefab(model);
        var imported = instance.GetComponentInChildren<MeshFilter>().sharedMesh;
        Assert.IsFalse(imported.isReadable);
        Assert.AreEqual(sphere.GetComponent<MeshFilter>().sharedMesh.triangles.Length, imported.triangles.Length);
        var task = OptimaTools.ReduceAsync(instance);
        yield return Wait(task);
        var mesh = task.Result.GetComponentInChildren<MeshFilter>().sharedMesh;
        Assert.AreEqual($"{folder}/ball_reduced.asset", AssetDatabase.GetAssetPath(mesh));
        Assert.AreEqual(0.5f, (float)mesh.triangles.Length / imported.triangles.Length, 0.02);
        CheckSphere(mesh);
        CollectionAssert.AreEqual(instance.GetComponentInChildren<MeshRenderer>().sharedMaterials,
                                  task.Result.GetComponentInChildren<MeshRenderer>().sharedMaterials);
        CollectionAssert.AreEqual(bytes, File.ReadAllBytes(path));
    }

    // Each command checks only its own settings: ratios must decrease, a bad screen height does not stop Reduce,
    // and a very small ratio reaches optima intact.
    [UnityTest]
    public IEnumerator SettingsAreCheckedPerCommand() {
        var s = OptimaSettings.instance;
        s.lodRatios = new[] { 0.1f, 0.5f };
        s.screenHeights = new[] { 0.5f, 0.2f, 0.01f };
        var lods = OptimaTools.CreateLodsAsync(sphere);
        yield return Wait(lods);
        Assert.AreEqual("Project Settings > optima: LOD ratios must decrease.", Error(lods));

        s.screenHeights = new[] { 2f };
        s.reduceRatio = 1e-6f;
        var reduce = OptimaTools.ReduceAsync(sphere);
        yield return Wait(reduce);
        Assert.IsNull(reduce.Exception, reduce.Exception?.ToString());
        Assert.Greater(reduce.Result.GetComponent<MeshFilter>().sharedMesh.triangles.Length, 0);
    }

    // Clear messages instead of exceptions: optima writes nothing, the object is deleted during the run; and names
    // that are not file names.
    [UnityTest]
    public IEnumerator ProblemsGiveClearMessages() {
        Environment.SetEnvironmentVariable("OPTIMA", Script("exit 0"));
        var task = OptimaTools.ReduceAsync(sphere);
        yield return Wait(task);
        StringAssert.StartsWith("optima wrote no result for ball.", Error(task));

        Environment.SetEnvironmentVariable("OPTIMA", Script("sleep 1"));
        task = OptimaTools.ReduceAsync(sphere);
        Object.DestroyImmediate(sphere);
        yield return Wait(task);
        Assert.AreEqual("Ball was deleted while optima ran.", Error(task));

        Environment.SetEnvironmentVariable("OPTIMA", savedEnv);
        sphere = Sphere(16, 8, materials);
        sphere.name = "a/b:c";
        task = OptimaTools.ReduceAsync(sphere);
        yield return Wait(task);
        Assert.AreEqual("Assets/Optima/a_b_c_reduced.asset", AssetDatabase.GetAssetPath(task.Result.GetComponent<MeshFilter>().sharedMesh));
    }

    // The menu item runs the command once for each selected object, also when its parent is selected too.
    [UnityTest]
    public IEnumerator MenuCreatesLods() {
        var parent = new GameObject("Parent");
        sphere.transform.SetParent(parent.transform, false);
        Selection.objects = new Object[] { parent, sphere };
        Assert.IsTrue(EditorApplication.ExecuteMenuItem("GameObject/optima/Create LODs"));
        Assert.IsTrue(OptimaTools.Busy);
        while (OptimaTools.Busy) yield return null;
        var root = GameObject.Find("Parent_LODs");
        Assert.IsNotNull(root);
        Assert.AreEqual(root, Selection.activeGameObject);
        Assert.AreEqual(1, Selection.objects.Length);
        Assert.IsNull(GameObject.Find("Ball_LODs"));
        Assert.AreEqual(OptimaSettings.instance.lodRatios.Length + 1, root.GetComponent<LODGroup>().lodCount);
    }

    // Assets > optima on a model selected in the Project window: a prefab next to it, an instance in the scene.
    [UnityTest]
    public IEnumerator AssetsMenuWorksOnAModel() {
        Selection.activeObject = ImportBall(out _);
        Assert.IsTrue(EditorApplication.ExecuteMenuItem("Assets/optima/Create LODs"));
        while (OptimaTools.Busy) yield return null;
        var prefab = AssetDatabase.LoadAssetAtPath<GameObject>($"{folder}/ball_LODs.prefab");
        Assert.AreEqual(OptimaSettings.instance.lodRatios.Length + 1, prefab.GetComponent<LODGroup>().lodCount);
        Assert.IsNotNull(GameObject.Find("ball_LODs"));
    }

    // ---------------------------------------------------------------- helpers for processes and assets

    // An executable shell script with this body; deleted after the test.
    string Script(string body) {
        if (Application.platform == RuntimePlatform.WindowsEditor) Assert.Ignore("Uses a shell script.");
        var path = Path.Combine(Path.GetTempPath(), "optima-script-" + Guid.NewGuid().ToString("N"));
        File.WriteAllText(path, "#!/bin/sh\n" + body + "\n");
        Process.Start("/bin/chmod", $"+x \"{path}\"").WaitForExit();
        scripts.Add(path);
        return path;
    }

    static bool Alive(string pid) {
        using (var kill = Process.Start(new ProcessStartInfo("/bin/kill", "-0 " + pid.Trim()) { UseShellExecute = false, RedirectStandardError = true })) {
            kill.WaitForExit();
            return kill.ExitCode == 0;
        }
    }

    // The delegates inside an event field, also when Unity wraps them in a tracker object or a list.
    static IEnumerable<Delegate> Delegates(object value, int depth) {
        if (value is Delegate d) return d.GetInvocationList();
        if (value == null || value is string || depth == 0) return Enumerable.Empty<Delegate>();
        if (value is IEnumerable items) return items.Cast<object>().SelectMany(x => Delegates(x, depth - 1)).ToArray();
        return value.GetType().GetFields(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)
                    .SelectMany(f => Delegates(f.GetValue(value), depth - 1)).ToArray();
    }

    static string Error(Task task) => task.Exception?.InnerException is OptimaException e ? e.Message : task.Exception?.ToString();

    // Results of the package in its folder for meshes that are not assets.
    static string[] Outputs() => AssetDatabase.IsValidFolder("Assets/Optima")
        ? AssetDatabase.FindAssets("", new[] { "Assets/Optima" }).Select(AssetDatabase.GUIDToAssetPath).OrderBy(p => p).ToArray()
        : new string[0];

    // ---------------------------------------------------------------- helpers for meshes

    // The sphere as an OBJ model with two materials, imported by Unity with Read/Write off.
    GameObject ImportBall(out string path) {
        path = $"{folder}/ball.obj";
        File.WriteAllText($"{folder}/ball.mtl", "newmtl m0\nKd 1 0 0\nnewmtl m1\nKd 0 0 1\n");
        File.WriteAllText(path, "mtllib ball.mtl\n" + Obj(sphere.GetComponent<MeshFilter>().sharedMesh));
        AssetDatabase.ImportAsset(path);
        var importer = (ModelImporter)AssetImporter.GetAtPath(path);
        importer.isReadable = false;
        importer.SaveAndReimport();
        return AssetDatabase.LoadAssetAtPath<GameObject>(path);
    }

    internal static IEnumerator Wait(Task task) {
        while (!task.IsCompleted) yield return null;
    }

    // Normals of unit length that point outwards, faces wound to match, UVs of the latitude-longitude mapping, and
    // submesh 0 on the upper half (red), submesh 1 on the lower half (blue).
    static void CheckSphere(Mesh mesh) {
        var p = mesh.vertices;
        var n = mesh.normals;
        var uv = mesh.uv;
        Assert.AreEqual(p.Length, n.Length);
        Assert.AreEqual(p.Length, uv.Length);
        Assert.AreEqual(p.Length, mesh.tangents.Length, "tangents for normal maps");
        for (var i = 0; i < p.Length; i++) {
            var d = p[i].normalized;
            Assert.AreEqual(1, n[i].magnitude, 1e-3);
            Assert.Greater(Vector3.Dot(n[i], d), 0.95f, "normal points outwards");
            Assert.AreEqual(Mathf.Acos(Mathf.Clamp(d.y, -1, 1)) / Mathf.PI, 1 - uv[i].y, 0.03, "v follows the latitude");
            if (Mathf.Abs(d.y) < 0.95f) {
                var u = Mathf.Repeat(Mathf.Atan2(d.z, d.x) / (2 * Mathf.PI), 1);
                var du = Mathf.Abs(u - uv[i].x);
                Assert.Less(Mathf.Min(du, 1 - du), 0.03, "u follows the longitude");
            }
        }
        // Closed: every edge, between welded positions, has two faces, so no crack opened along the UV seam or
        // between the submeshes.
        var edges = new System.Collections.Generic.Dictionary<(Vector3, Vector3), int>();
        var all = mesh.triangles;
        for (var k = 0; k < all.Length; k++) {
            Vector3 a = p[all[k]], b = p[all[k - k % 3 + (k + 1) % 3]];
            var key = a.x < b.x || a.x == b.x && (a.y < b.y || a.y == b.y && a.z < b.z) ? (a, b) : (b, a);
            edges[key] = edges.TryGetValue(key, out var count) ? count + 1 : 1;
        }
        Assert.IsTrue(edges.Values.All(c => c == 2), "closed surface");
        Assert.AreEqual(2, mesh.subMeshCount);
        for (var s = 0; s < 2; s++) {
            var t = mesh.GetTriangles(s);
            Assert.Greater(t.Length, 0);
            for (var k = 0; k < t.Length; k += 3) {
                var a = p[t[k]]; var b = p[t[k + 1]]; var c = p[t[k + 2]];
                var centre = (a + b + c) / 3;
                Assert.Greater(Vector3.Dot(Vector3.Cross(b - a, c - a), centre), 0, "face wound outwards");
                Assert.IsTrue(s == 0 ? centre.y > -1e-4f : centre.y < 1e-4f, $"submesh {s} keeps its half");
            }
        }
    }

    // A unit sphere: rows from the top, a UV seam at u = 0 and 1, the upper half in submesh 0, the lower in submesh 1.
    internal static GameObject Sphere(int segments, int rings, Material[] materials) {
        var p = new Vector3[(segments + 1) * (rings + 1)];
        var uv = new Vector2[p.Length];
        for (var i = 0; i <= rings; i++)
            for (var j = 0; j <= segments; j++) {
                float theta = Mathf.PI * i / rings, phi = 2 * Mathf.PI * j / segments;
                var k = i * (segments + 1) + j;
                p[k] = i == 0 || i == rings ? new Vector3(0, i == 0 ? 1 : -1, 0)  // seams and poles share exact positions
                     : j == segments ? p[k - segments]
                     : new Vector3(Mathf.Sin(theta) * Mathf.Cos(phi), Mathf.Cos(theta), Mathf.Sin(theta) * Mathf.Sin(phi));
                uv[k] = new Vector2((float)j / segments, 1 - (float)i / rings);
            }
        var halves = new[] { new System.Collections.Generic.List<int>(), new System.Collections.Generic.List<int>() };
        for (var i = 0; i < rings; i++)
            for (var j = 0; j < segments; j++) {
                int a = i * (segments + 1) + j, b = a + 1, c = a + segments + 1, d = c + 1;
                var half = halves[i < rings / 2 ? 0 : 1];
                if (i > 0) half.AddRange(new[] { a, b, c });  // no zero-area triangles at the poles
                if (i < rings - 1) half.AddRange(new[] { b, d, c });
            }
        var mesh = new Mesh { name = "ball", vertices = p, normals = p, uv = uv, subMeshCount = 2 };
        mesh.SetTriangles(halves[0], 0);
        mesh.SetTriangles(halves[1], 1);
        mesh.RecalculateTangents();
        var g = new GameObject("Ball");
        g.transform.position = new Vector3(1, 2, 3);
        g.AddComponent<MeshFilter>().sharedMesh = mesh;
        g.AddComponent<MeshRenderer>().sharedMaterials = materials;
        return g;
    }

    // The same mesh as an OBJ file, mirrored in x the way Unity's importer expects.
    static string Obj(Mesh mesh) {
        var w = new System.Text.StringBuilder();
        var inv = System.Globalization.CultureInfo.InvariantCulture;
        foreach (var v in mesh.vertices) w.AppendLine(string.Format(inv, "v {0} {1} {2}", -v.x, v.y, v.z));
        foreach (var t in mesh.uv) w.AppendLine(string.Format(inv, "vt {0} {1}", t.x, t.y));
        foreach (var n in mesh.normals) w.AppendLine(string.Format(inv, "vn {0} {1} {2}", -n.x, n.y, n.z));
        for (var s = 0; s < mesh.subMeshCount; s++) {
            w.AppendLine("usemtl m" + s);
            var t = mesh.GetTriangles(s);
            for (var k = 0; k < t.Length; k += 3)
                w.AppendLine($"f {t[k] + 1}/{t[k] + 1}/{t[k] + 1} {t[k + 2] + 1}/{t[k + 2] + 1}/{t[k + 2] + 1} {t[k + 1] + 1}/{t[k + 1] + 1}/{t[k + 1] + 1}");
        }
        return w.ToString();
    }

    // Everything about the source that a command could change.
    static string Snapshot(GameObject g) {
        var mesh = g.GetComponent<MeshFilter>().sharedMesh;
        return string.Join("|", mesh.GetEntityId(), mesh.name, R(mesh.vertices), R(mesh.normals), R(mesh.uv), string.Join(",", mesh.triangles), mesh.subMeshCount,
                           string.Join(",", g.GetComponent<MeshRenderer>().sharedMaterials.Select(m => m.GetEntityId())),
                           g.transform.position, g.transform.childCount, g.GetComponents<Component>().Length);
    }

    static string R<T>(T[] values) where T : IFormattable => string.Join(",", values.Select(v => v.ToString("R", null)));

    static GameObject[] SceneRoots() => UnityEngine.SceneManagement.SceneManager.GetActiveScene().GetRootGameObjects();

}

}
