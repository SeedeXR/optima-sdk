// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE.md).
//
// EditMode tests. They need the optima executable: the OPTIMA environment variable or PATH (plugins/unity/tests/run.sh
// sets it). Every test removes what it created.
using System;
using System.Collections;
using System.IO;
using System.Linq;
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
    const string Folder = "Assets/OptimaTests";
    string savedEnv, savedPath, savedExecutable;
    float[] savedRatios, savedHeights;
    float savedReduce;
    GameObject sphere;
    GameObject[] sceneBefore;
    Material[] materials;

    [SetUp]
    public void SetUp() {
        var s = OptimaSettings.instance;
        savedEnv = Environment.GetEnvironmentVariable("OPTIMA");
        savedPath = Environment.GetEnvironmentVariable("PATH");
        (savedExecutable, savedRatios, savedHeights, savedReduce) = (s.executable, s.lodRatios, s.screenHeights, s.reduceRatio);
        Assert.IsNotNull(savedEnv ?? Which("optima"), "Set OPTIMA to the optima executable.");
        AssetDatabase.CreateFolder("Assets", "OptimaTests");
        materials = new[] { Color.red, Color.blue }.Select((c, i) => {
            var m = new Material(Shader.Find("Standard")) { color = c, name = "m" + i };
            AssetDatabase.CreateAsset(m, $"{Folder}/m{i}.mat");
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
        (s.executable, s.lodRatios, s.screenHeights, s.reduceRatio) = (savedExecutable, savedRatios, savedHeights, savedReduce);
        foreach (var g in SceneRoots().Except(sceneBefore)) Object.DestroyImmediate(g);
        AssetDatabase.DeleteAsset(Folder);
        AssetDatabase.DeleteAsset("Assets/Optima");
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
        var exe = savedEnv ?? Which("optima");
        Environment.SetEnvironmentVariable("OPTIMA", null);
        OptimaSettings.instance.executable = "";
        Environment.SetEnvironmentVariable("PATH", Path.GetDirectoryName(exe));
        Assert.AreEqual(Path.GetFullPath(exe), Path.GetFullPath(OptimaTools.FindExecutable()));
    }

    // A wrong path gives a clear message, from the API and as a console error from the menu, and creates nothing.
    [UnityTest]
    public IEnumerator MissingExecutableIsReported() {
        Environment.SetEnvironmentVariable("OPTIMA", null);
        OptimaSettings.instance.executable = "/nonexistent/optima";
        var task = OptimaTools.CreateLodsAsync(sphere);
        yield return Wait(task);
        Assert.IsInstanceOf<OptimaException>(task.Exception.InnerException);
        StringAssert.Contains("/nonexistent/optima", task.Exception.InnerException.Message);

        Environment.SetEnvironmentVariable("OPTIMA", "/nonexistent/optima");
        LogAssert.Expect(LogType.Error, new Regex("OPTIMA environment variable names /nonexistent/optima"));
        Selection.activeGameObject = sphere;
        Assert.IsTrue(EditorApplication.ExecuteMenuItem("GameObject/optima/Reduce"));
        while (OptimaTools.Busy) yield return null;
        Assert.IsFalse(AssetDatabase.IsValidFolder("Assets/Optima"));
        Assert.AreEqual(1, Object.FindObjectsByType<MeshFilter>().Length);
    }

    // Cancel stops the process at once and leaves no assets.
    [UnityTest]
    public IEnumerator CancelStopsTheProcess() {
        if (Application.platform == RuntimePlatform.WindowsEditor) Assert.Ignore("Uses a shell script.");
        var script = Path.Combine(Path.GetTempPath(), "optima-sleep-" + Guid.NewGuid().ToString("N"));
        File.WriteAllText(script, "#!/bin/sh\nexec sleep 60\n");
        System.Diagnostics.Process.Start("/bin/chmod", $"+x \"{script}\"").WaitForExit();
        Environment.SetEnvironmentVariable("OPTIMA", script);
        using (var cancel = new CancellationTokenSource()) {
            var task = OptimaTools.ReduceAsync(sphere, cancel.Token);
            var clock = System.Diagnostics.Stopwatch.StartNew();
            while (clock.ElapsedMilliseconds < 500) yield return null;
            Assert.IsFalse(task.IsCompleted);
            cancel.Cancel();
            yield return Wait(task);
            Assert.IsTrue(task.IsCanceled);
            Assert.Less(clock.ElapsedMilliseconds, 10000);
        }
        File.Delete(script);
        Assert.IsFalse(AssetDatabase.IsValidFolder("Assets/Optima"));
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
            var triangles = mesh.triangles.Length / 3;
            Assert.Less(triangles, previous);
            previous = triangles;
            var ratio = level == 0 ? 1 : s.lodRatios[level - 1];
            Assert.AreEqual(ratio, (float)triangles / (original.triangles.Length / 3), 0.02, $"LOD{level} triangles");
            CheckSphere(mesh);
        }
        Assert.AreEqual(before, Snapshot(sphere), "the original is untouched");
    }

    // A hierarchy with two meshes, one used twice: each level has every renderer at its place, each mesh is reduced
    // once, and only transforms, mesh filters and renderers are copied.
    [UnityTest]
    public IEnumerator CreateLodsOnAHierarchy() {
        var root = new GameObject("Pair");
        var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
        cube.transform.SetParent(root.transform, false);
        cube.transform.localPosition = new Vector3(0, 3, 0);
        sphere.transform.SetParent(root.transform, false);
        var twin = Object.Instantiate(sphere, root.transform);
        twin.transform.localPosition = new Vector3(4, 0, 0);
        var task = OptimaTools.CreateLodsAsync(root);
        yield return Wait(task);
        var lods = task.Result.GetComponent<LODGroup>().GetLODs();
        for (var level = 0; level < lods.Length; level++) {
            var copy = task.Result.transform.GetChild(level);
            Assert.AreEqual(3, lods[level].renderers.Length);
            Assert.AreEqual(new Vector3(0, 3, 0), copy.GetChild(0).localPosition);
            Assert.AreEqual(new Vector3(4, 0, 0), copy.GetChild(2).localPosition);
            Assert.AreEqual(copy.GetChild(1).GetComponent<MeshFilter>().sharedMesh, copy.GetChild(2).GetComponent<MeshFilter>().sharedMesh);
            Assert.IsEmpty(copy.GetComponentsInChildren<Collider>());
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
        Assert.IsTrue(AssetDatabase.GetAssetPath(mesh).StartsWith("Assets/Optima/"));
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
        Assert.AreEqual($"{Folder}/ball_reduced.asset", AssetDatabase.GetAssetPath(mesh));
        Assert.AreEqual(0.5f, (float)mesh.triangles.Length / imported.triangles.Length, 0.02);
        CheckSphere(mesh);
        CollectionAssert.AreEqual(instance.GetComponentInChildren<MeshRenderer>().sharedMaterials,
                                  task.Result.GetComponentInChildren<MeshRenderer>().sharedMaterials);
        CollectionAssert.AreEqual(bytes, File.ReadAllBytes(path));
    }

    // The menu item runs the same command on the selection.
    [UnityTest]
    public IEnumerator MenuCreatesLods() {
        Selection.activeGameObject = sphere;
        Assert.IsTrue(EditorApplication.ExecuteMenuItem("GameObject/optima/Create LODs"));
        Assert.IsTrue(OptimaTools.Busy);
        while (OptimaTools.Busy) yield return null;
        var root = GameObject.Find(sphere.name + "_LODs");
        Assert.IsNotNull(root);
        Assert.AreEqual(root, Selection.activeGameObject);
        Assert.AreEqual(OptimaSettings.instance.lodRatios.Length + 1, root.GetComponent<LODGroup>().lodCount);
    }

    // Assets > optima on a model selected in the Project window: a prefab next to it, an instance in the scene.
    [UnityTest]
    public IEnumerator AssetsMenuWorksOnAModel() {
        Selection.activeObject = ImportBall(out _);
        Assert.IsTrue(EditorApplication.ExecuteMenuItem("Assets/optima/Create LODs"));
        while (OptimaTools.Busy) yield return null;
        var prefab = AssetDatabase.LoadAssetAtPath<GameObject>($"{Folder}/ball_LODs.prefab");
        Assert.AreEqual(OptimaSettings.instance.lodRatios.Length + 1, prefab.GetComponent<LODGroup>().lodCount);
        Assert.IsNotNull(GameObject.Find("ball_LODs"));
    }

    // ---------------------------------------------------------------- helpers

    // The sphere as an OBJ model with two materials, imported by Unity with Read/Write off.
    GameObject ImportBall(out string path) {
        path = $"{Folder}/ball.obj";
        File.WriteAllText($"{Folder}/ball.mtl", "newmtl m0\nKd 1 0 0\nnewmtl m1\nKd 0 0 1\n");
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

    static string Which(string name) =>
        (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator)
            .Select(d => Path.Combine(d, name)).FirstOrDefault(File.Exists);
}

}
