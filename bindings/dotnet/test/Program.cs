// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
// The C# binding against the shared library. Exits with 0 when every check holds.
using System;
using System.Collections.Generic;
using System.IO;

static class Program {
    static int failures;

    static void Check(bool condition, string what) {
        if (condition) return;
        Console.Error.WriteLine("FAIL " + what);
        ++failures;
    }

    static int Main() {
        Check(Optima.Mesh.Version.Split('.').Length == 3, "version");
        // A wavy sheet with texture coordinates and two materials, as an engine holds it.
        const int n = 40;
        var positions = new List<float>();
        var uvs = new List<float>();
        var indices = new List<uint>();
        var materials = new List<uint>();
        for (int y = 0; y <= n; ++y) {
            for (int x = 0; x <= n; ++x) {
                float u = (float)x / n, v = (float)y / n;
                positions.AddRange(new[] { u, v, 0.05f * MathF.Sin(6 * u) * MathF.Cos(5 * v) });
                uvs.AddRange(new[] { u, 1 - v });
            }
        }
        for (uint y = 0; y < n; ++y) {
            for (uint x = 0; x < n; ++x) {
                uint a = y * (n + 1) + x;
                indices.AddRange(new[] { a, a + 1, a + n + 2, a, a + n + 2, a + n + 1 });
                uint side = x < n / 2 ? 0u : 1u;
                materials.AddRange(new[] { side, side });
            }
        }
        using (var mesh = new Optima.Mesh(positions.ToArray(), indices.ToArray())) {
            mesh.SetAttribute("uv", uvs.ToArray(), 2);
            mesh.SetMaterials(materials.ToArray());
            string report = mesh.Run("{\"stages\": [{\"type\": \"simplify\", \"triangleRatio\": 0.1}]}");
            Check(report.Contains("\"simplify\""), "report");
            Check(mesh.TriangleCount >= 250 && mesh.TriangleCount <= 400, "triangles " + mesh.TriangleCount);
            float[] p = mesh.Positions(), t = mesh.Attribute("uv");
            uint[] i = mesh.Indices(), m = mesh.Materials();
            Check(mesh.Attribute("color") == null, "no colours");
            int slipped = 0, wrongSide = 0;
            for (int v = 0; v < mesh.VertexCount; ++v) {
                if (Math.Abs(t[2 * v] - p[3 * v]) > 1e-3 || Math.Abs(t[2 * v + 1] - (1 - p[3 * v + 1])) > 1e-3) ++slipped;
            }
            for (int k = 0; k < mesh.TriangleCount; ++k) {
                float x = (p[3 * i[3 * k]] + p[3 * i[3 * k + 1]] + p[3 * i[3 * k + 2]]) / 3;
                if ((x >= 0.5f ? 1u : 0u) != m[k]) ++wrongSide;
            }
            Check(slipped == 0, slipped + " texture coordinates slipped");
            Check(wrongSide == 0, wrongSide + " triangles on the wrong side");

            string path = Path.Combine(Path.GetTempPath(), "optima_dotnet_test.glb");
            mesh.Save(path);
            using (var back = Optima.Mesh.Load(path)) Check(back.TriangleCount == mesh.TriangleCount, "file");
            File.Delete(path);
            try { mesh.Run("{\"stages\": [{\"type\": \"fly\"}]}"); Check(false, "unknown stage"); }
            catch (Optima.OptimaException e) { Check(e.Message.Contains("fly"), "message: " + e.Message); }
        }
        try { Optima.Mesh.Load("/no/such/file.glb"); Check(false, "missing file"); } catch (Optima.OptimaException) {}
        Console.WriteLine(failures == 0 ? "OPTIMA_DOTNET_OK" : "OPTIMA_DOTNET_FAILED");
        return failures == 0 ? 0 : 1;
    }
}
