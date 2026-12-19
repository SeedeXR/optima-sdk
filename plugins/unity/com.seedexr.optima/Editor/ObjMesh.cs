// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE.md).
//
// Moves a Mesh to and from the optima CLI as OBJ, in Unity's own coordinates and winding, so nothing is mirrored.
// Positions, normals, the first UV set and submeshes go through; submesh i is "usemtl s<i>".
// Equal positions are written once, so seams of normals and UVs stay joined for the reduction.
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;
using UnityEngine;
using UnityEngine.Rendering;

namespace Seedexr.Optima {

static class ObjMesh {
    static readonly CultureInfo Invariant = CultureInfo.InvariantCulture;

    public static void Write(Mesh mesh, string path) {
        var positions = mesh.vertices;
        var normals = mesh.normals;
        var uvs = mesh.uv;
        var hasNormals = normals.Length == positions.Length;
        var hasUvs = uvs.Length == positions.Length;
        using (var w = new StreamWriter(path, false, new UTF8Encoding(false), 1 << 16)) {
            w.NewLine = "\n";
            var welded = new int[positions.Length];
            var first = new Dictionary<Vector3, int>();
            for (var i = 0; i < positions.Length; i++) {
                var p = positions[i];
                if (!first.TryGetValue(p, out var k)) {
                    first.Add(p, k = first.Count + 1);
                    w.WriteLine("v " + F(p.x) + " " + F(p.y) + " " + F(p.z));
                }
                welded[i] = k;
            }
            if (hasUvs) foreach (var t in uvs) w.WriteLine("vt " + F(t.x) + " " + F(t.y));
            if (hasNormals) foreach (var n in normals) w.WriteLine("vn " + F(n.x) + " " + F(n.y) + " " + F(n.z));
            for (var s = 0; s < mesh.subMeshCount; s++) {
                if (mesh.GetTopology(s) != MeshTopology.Triangles)
                    throw new OptimaException($"Submesh {s} of {mesh.name} is not made of triangles.");
                w.WriteLine("usemtl s" + s);
                var triangles = mesh.GetTriangles(s);
                for (var t = 0; t < triangles.Length; t += 3) {
                    w.Write('f');
                    for (var c = 0; c < 3; c++) {
                        var i = triangles[t + c];
                        w.Write(' ');
                        w.Write(welded[i]);
                        if (hasUvs || hasNormals) w.Write('/');
                        if (hasUvs) w.Write(i + 1);
                        if (hasNormals) { w.Write('/'); w.Write(i + 1); }
                    }
                    w.WriteLine();
                }
            }
        }
    }

    /// Reads an OBJ written by optima from a mesh written by Write. Corners with equal position,
    /// UV and normal become one vertex.
    public static Mesh Read(string path, Mesh original, string name) {
        var positions = new List<Vector3>();
        var uvs = new List<Vector2>();
        var normals = new List<Vector3>();
        var vertex = new Dictionary<(int, Vector2, Vector3), int>();
        var outPositions = new List<Vector3>();
        var outUvs = new List<Vector2>();
        var outNormals = new List<Vector3>();
        var triangles = new List<int>[original.subMeshCount];
        for (var s = 0; s < triangles.Length; s++) triangles[s] = new List<int>();
        var current = triangles[0];
        foreach (var line in File.ReadLines(path)) {
            var f = line.Split((char[])null, System.StringSplitOptions.RemoveEmptyEntries);
            if (f.Length == 0) continue;
            switch (f[0]) {
                case "v": positions.Add(new Vector3(P(f[1]), P(f[2]), P(f[3]))); break;
                case "vt": uvs.Add(new Vector2(P(f[1]), P(f[2]))); break;
                case "vn": normals.Add(new Vector3(P(f[1]), P(f[2]), P(f[3]))); break;
                case "usemtl":
                    current = f.Length > 1 && f[1].StartsWith("s") && int.TryParse(f[1].Substring(1), out var s)
                              && s < triangles.Length ? triangles[s] : triangles[0];
                    break;
                case "f":
                    var corners = new int[f.Length - 1];
                    for (var c = 0; c < corners.Length; c++) {
                        var parts = f[c + 1].Split('/');
                        var p = Index(parts[0], positions.Count);
                        var uv = parts.Length > 1 && parts[1] != "" ? uvs[Index(parts[1], uvs.Count)] : Vector2.zero;
                        var n = parts.Length > 2 && parts[2] != "" ? normals[Index(parts[2], normals.Count)] : Vector3.zero;
                        if (!vertex.TryGetValue((p, uv, n), out var v)) {
                            vertex.Add((p, uv, n), v = outPositions.Count);
                            outPositions.Add(positions[p]);
                            outUvs.Add(uv);
                            outNormals.Add(n);
                        }
                        corners[c] = v;
                    }
                    for (var c = 1; c + 1 < corners.Length; c++) current.AddRange(new[] { corners[0], corners[c], corners[c + 1] });
                    break;
            }
        }

        var mesh = new Mesh { name = name };
        if (outPositions.Count > 65535) mesh.indexFormat = IndexFormat.UInt32;
        mesh.SetVertices(outPositions);
        if (uvs.Count > 0) mesh.SetUVs(0, outUvs);
        if (normals.Count > 0) mesh.SetNormals(outNormals);
        else mesh.RecalculateNormals();
        mesh.subMeshCount = triangles.Length;
        for (var s = 0; s < triangles.Length; s++) mesh.SetTriangles(triangles[s], s);
        mesh.RecalculateBounds();
        if (original.HasVertexAttribute(VertexAttribute.Tangent) && uvs.Count > 0) mesh.RecalculateTangents();  // for normal maps
        return mesh;
    }

    static string F(float x) => x.ToString("G9", Invariant);
    static float P(string s) => float.Parse(s, Invariant);
    static int Index(string s, int count) { var i = int.Parse(s, Invariant); return i < 0 ? count + i : i - 1; }
}

}
