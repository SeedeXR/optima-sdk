# optima for Unity

Create LODs and reduced meshes from any model in the editor. The package runs the optima command-line
tool. It keeps normals, UVs, submeshes and materials, and never changes the original assets.

Needs Unity 6000.4 and the `optima` executable. Guide: [docs/unity.md](../../../docs/unity.md).

## Install

**Window > Package Manager > + > Add package from git URL**:

```
https://github.com/SeedeXR/optima-sdk.git?path=plugins/unity/com.seedexr.optima
```

Or **Add package from disk** and choose this folder's `package.json`.

## Use

Select objects with a `MeshFilter`, in the scene or as models in the Project window, then:

- **GameObject > optima > Create LODs**: a prefab with an `LODGroup`, saved next to the model.
- **GameObject > optima > Reduce**: a reduced copy with new Mesh assets.

The same commands are in **Assets > optima** and in the context menus. Settings: **Edit > Project Settings > optima**.
