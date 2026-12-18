// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
//
// optima from C# and .NET, through the C interface (include/optima/optima_c.h). One file, for .NET and for Unity (put it
// anywhere under Assets, and liboptima_c.dylib, liboptima_c.so or optima_c.dll under Assets/Plugins).
//
//     using (var mesh = new Optima.Mesh(positions, indices)) {
//         mesh.SetAttribute("uv", uvs, 2);
//         string report = mesh.Run("{\"stages\": [{\"type\": \"simplify\", \"triangleRatio\": 0.1}]}");
//         float[] p = mesh.Positions(); uint[] i = mesh.Indices(); float[] t = mesh.Attribute("uv");
//     }
//
// Stages are those of a pipeline file (see the manual, PIPELINE FILES). Arrays are flat: x, y, z for each vertex, three
// indices for each triangle.

using System;
using System.Runtime.InteropServices;

namespace Optima {

public sealed class OptimaException : Exception {
    public OptimaException(string message) : base(message) {}
}

/// A triangle mesh with its materials, held by the library.
public sealed class Mesh : IDisposable {
    const string Library = "optima_c";

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern IntPtr optima_version();
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern IntPtr optima_last_error();
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern void optima_free(IntPtr memory);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern IntPtr optima_mesh_create(float[] positions, uint vertexCount, uint[] indices, uint indexCount);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern IntPtr optima_mesh_load(byte[] path);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern void optima_mesh_destroy(IntPtr mesh);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern int optima_mesh_save(IntPtr mesh, byte[] path);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern int optima_mesh_set_vertex_attribute(IntPtr mesh, byte[] name, uint dimension, float[] values, UIntPtr count);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern int optima_mesh_set_materials(IntPtr mesh, uint[] materials, UIntPtr count);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern int optima_mesh_run(IntPtr mesh, byte[] stages, out IntPtr report);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern uint optima_mesh_vertex_count(IntPtr mesh);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern uint optima_mesh_index_count(IntPtr mesh);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern uint optima_mesh_attribute_dimension(IntPtr mesh, byte[] name);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern int optima_mesh_get_positions(IntPtr mesh, [Out] float[] positions, UIntPtr count);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern int optima_mesh_get_indices(IntPtr mesh, [Out] uint[] indices, UIntPtr count);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern int optima_mesh_get_vertex_attribute(IntPtr mesh, byte[] name, [Out] float[] values, UIntPtr count);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] static extern int optima_mesh_get_materials(IntPtr mesh, [Out] uint[] materials, UIntPtr count);

    IntPtr handle;

    public static string Version => Text(optima_version());

    /// A mesh of positions (x, y, z for each vertex) and indices (three for each triangle).
    public Mesh(float[] positions, uint[] indices) {
        handle = optima_mesh_create(positions, (uint)(positions.Length / 3), indices, (uint)indices.Length);
        if (handle == IntPtr.Zero) throw Failure();
    }

    Mesh(IntPtr loaded) { handle = loaded; }

    /// A mesh from a file in any format optima reads, with its materials.
    public static Mesh Load(string path) {
        IntPtr loaded = optima_mesh_load(Utf8(path));
        if (loaded == IntPtr.Zero) throw Failure();
        return new Mesh(loaded);
    }

    public void Save(string path) => Check(optima_mesh_save(Live, Utf8(path)));

    /// One value of `dimension` numbers for each vertex the mesh was made with: "normal" (3), "uv" and "uv1" (2),
    /// "color" (4). Only before the first Run, and not for loaded meshes, which bring their own.
    public void SetAttribute(string name, float[] values, int dimension) =>
        Check(optima_mesh_set_vertex_attribute(Live, Utf8(name), (uint)dimension, values, (UIntPtr)values.Length));

    /// One material number per triangle, as submeshes.
    public void SetMaterials(uint[] materials) => Check(optima_mesh_set_materials(Live, materials, (UIntPtr)materials.Length));

    /// Runs pipeline stages, given as JSON, on the mesh, which becomes the result. Returns the report as JSON.
    public string Run(string stagesJson) {
        IntPtr report;
        Check(optima_mesh_run(Live, Utf8(stagesJson), out report));
        try { return Text(report); } finally { optima_free(report); }
    }

    /// Vertices as engines take them: split where an attribute differs between corners.
    public int VertexCount => (int)optima_mesh_vertex_count(Live);
    public int TriangleCount => (int)(optima_mesh_index_count(Live) / 3);

    public float[] Positions() {
        var values = new float[3 * VertexCount];
        Check(optima_mesh_get_positions(Live, values, (UIntPtr)values.Length));
        return values;
    }

    public uint[] Indices() {
        var values = new uint[3 * TriangleCount];
        Check(optima_mesh_get_indices(Live, values, (UIntPtr)values.Length));
        return values;
    }

    /// The values of an attribute for each vertex, or null if the mesh has none of that name.
    public float[] Attribute(string name) {
        uint dimension = optima_mesh_attribute_dimension(Live, Utf8(name));
        if (dimension == 0) return null;
        var values = new float[dimension * VertexCount];
        Check(optima_mesh_get_vertex_attribute(Live, Utf8(name), values, (UIntPtr)values.Length));
        return values;
    }

    public uint[] Materials() {
        var values = new uint[TriangleCount];
        Check(optima_mesh_get_materials(Live, values, (UIntPtr)values.Length));
        return values;
    }

    public void Dispose() {
        if (handle != IntPtr.Zero) optima_mesh_destroy(handle);
        handle = IntPtr.Zero;
        GC.SuppressFinalize(this);
    }

    ~Mesh() { if (handle != IntPtr.Zero) optima_mesh_destroy(handle); }

    IntPtr Live => handle != IntPtr.Zero ? handle : throw new ObjectDisposedException(nameof(Mesh));

    static byte[] Utf8(string text) {
        byte[] bytes = System.Text.Encoding.UTF8.GetBytes(text);
        Array.Resize(ref bytes, bytes.Length + 1);  // ends in 0, as C wants
        return bytes;
    }

    static string Text(IntPtr text) {
        if (text == IntPtr.Zero) return "";
        int length = 0;
        while (Marshal.ReadByte(text, length) != 0) ++length;
        var bytes = new byte[length];
        Marshal.Copy(text, bytes, 0, length);
        return System.Text.Encoding.UTF8.GetString(bytes);
    }

    static OptimaException Failure() => new OptimaException(Text(optima_last_error()));
    static void Check(int status) { if (status != 0) throw Failure(); }
}

}  // namespace Optima
